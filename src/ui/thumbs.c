/* thumbs.c: PNG thumbnails from Moonraker, cached (2 MB of PNG bytes) with reference counts,
 * so an entry in use by an lv_image is never freed. HTTP fetches are queued and thumbs_tick()
 * performs at most one per main-loop iteration, so a list of thumbnails never blocks in a burst. */
#include "thumbs.h"
#include "lvgl/src/misc/cache/instance/lv_image_cache.h"
#include "app/link.h"
#include "net/http_get.h"
#include "util/log.h"
#include "util/urlenc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CACHE_BYTES (2u << 20)
#define URL_MAX 1024
typedef struct entry { char url[URL_MAX]; lv_image_dsc_t dsc; int refs; uint32_t used; struct entry *next; } entry_t;
static entry_t *cache;
static size_t cache_bytes;
static uint32_t clock_;

#define RETRY_MS 3000
/* Metadata lookups: in flight, or waiting to be retried (a file just uploaded or just started may not be
 * parsed by Moonraker yet, or Moonraker may still be coming up). img is NULLed if the image dies first. */
typedef struct req { lv_obj_t *img; char path[256]; int max_w; int tries; bool inflight; uint32_t at; struct req *next; } req_t;
static req_t *pending;

typedef struct job { lv_obj_t *img; struct job *next; int tries; int max_w; char path[256]; char url[]; } job_t;
static job_t *jobs, **jobs_tail = &jobs;   /* FIFO of fetches; img NULLed when dead or superseded */

static void cancel(lv_obj_t *img) {
    for (req_t *q = pending; q; q = q->next) if (q->img == img) q->img = NULL;
    for (job_t *j = jobs; j; j = j->next) if (j->img == img) j->img = NULL;
}

static void evict(void) {
    while (cache_bytes > CACHE_BYTES) {
        entry_t **victim = NULL;
        for (entry_t **e = &cache; *e; e = &(*e)->next)
            if (!(*e)->refs && (!victim || (*e)->used < (*victim)->used)) victim = e;
        if (!victim) return;
        entry_t *v = *victim;
        *victim = v->next;
        lv_image_cache_drop(&v->dsc);
        cache_bytes -= v->dsc.data_size;
        free((void *)v->dsc.data);
        free(v);
    }
}

static entry_t *lookup(const char *url) {
    for (entry_t *e = cache; e; e = e->next) if (!strcmp(e->url, url)) { e->used = ++clock_; return e; }
    return NULL;
}

static entry_t *fetch(const char *url) {
    entry_t *hit = lookup(url);
    if (hit) return hit;
    buf_t body = {0};
    const config_t *c = link_config();
    int st = http_get(c->moonraker_host, c->moonraker_port, url, &body, 2000);
    if (st != 200 || body.len < 8 || memcmp(body.data, "\x89PNG", 4)) { buf_free(&body); LOGW("thumb %s: %d", url, st); return NULL; }
    entry_t *e = calloc(1, sizeof *e);
    snprintf(e->url, sizeof e->url, "%s", url);
    e->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    e->dsc.header.cf = LV_COLOR_FORMAT_RAW;
    e->dsc.data = (const uint8_t *)body.data;     /* ownership moves to the cache */
    e->dsc.data_size = (uint32_t)body.len;
    e->used = ++clock_;
    e->next = cache;
    cache = e;
    cache_bytes += body.len;
    e->refs++;                                    /* keep it alive across evict() */
    evict();
    e->refs--;
    return e;
}

static void unref_img(lv_obj_t *img) {
    entry_t *old = lv_obj_get_user_data(img);
    if (old) old->refs--;
    lv_obj_set_user_data(img, NULL);
}
static void on_img_delete(lv_event_t *e) {
    lv_obj_t *img = lv_event_get_target(e);
    unref_img(img);
    cancel(img);
}

static void hook(lv_obj_t *img) {
    lv_obj_remove_event_cb(img, on_img_delete);             /* hook the delete event once */
    lv_obj_add_event_cb(img, on_img_delete, LV_EVENT_DELETE, NULL);
}

static void attach(lv_obj_t *img, entry_t *e) {
    hook(img);
    unref_img(img);
    if (!e) { lv_image_set_src(img, NULL); return; }
    e->refs++;
    lv_obj_set_user_data(img, e);
    lv_image_set_src(img, &e->dsc);
}

static int item_width(const cJSON *t) {
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(t, "width");
    return cJSON_IsNumber(w) ? w->valueint : 0;
}

static void queue_req(lv_obj_t *img, const char *path, int max_w, int tries, uint32_t delay_ms);

/* true when a thumbnail was found in the metadata (cached or queued for fetch) */
static bool set_from_md(lv_obj_t *img, const char *path, const cJSON *md, int max_w, int tries) {
    const cJSON *t, *best = NULL, *smallest = NULL;
    cJSON_ArrayForEach(t, cJSON_GetObjectItemCaseSensitive(md, "thumbnails")) {
        int w = item_width(t);
        if (w <= max_w && w > (best ? item_width(best) : 0)) best = t;
        if (w > 0 && (!smallest || w < item_width(smallest))) smallest = t;
    }
    int scale = LV_SCALE_NONE;
    if (!best && smallest) {                                /* only large ones: use the smallest, scaled down */
        best = smallest;
        int target = max_w, ow = (int)lv_obj_get_style_width(img, LV_PART_MAIN);
        if (ow > 0 && ow < target) target = ow;             /* fit the image object */
        scale = 256 * target / item_width(best);
        if (scale < 1) scale = 1;
    }
    lv_image_set_scale(img, (uint32_t)scale);
    const cJSON *rel = cJSON_GetObjectItemCaseSensitive(best, "relative_path");
    if (!cJSON_IsString(rel)) { attach(img, NULL); return false; }
    char dir[256], raw[640], url[1024];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) slash[1] = 0; else dir[0] = 0;
    snprintf(raw, sizeof raw, "/server/files/gcodes/%s%s", dir, rel->valuestring);
    url_path_encode(raw, url, sizeof url);
    for (job_t *j = jobs; j; j = j->next) if (j->img == img) j->img = NULL;   /* superseded */
    entry_t *hit = lookup(url);
    if (hit) { attach(img, hit); return true; }
    attach(img, NULL);                                      /* blank until the fetch lands */
    size_t n = strlen(url);
    if (n >= URL_MAX) { LOGW("thumb url too long"); return false; }
    job_t *j = malloc(sizeof *j + n + 1);
    if (!j) return false;
    j->img = img; j->next = NULL; j->tries = tries; j->max_w = max_w;
    snprintf(j->path, sizeof j->path, "%s", path);
    memcpy(j->url, url, n + 1);
    *jobs_tail = j; jobs_tail = &j->next;
    return true;
}

void thumbs_set_from_metadata(lv_obj_t *img, const char *path, const cJSON *md, int max_w) {
    set_from_md(img, path, md, max_w, 0);
}

static void drop_req(req_t *r) {
    for (req_t **p = &pending; *p; p = &(*p)->next) if (*p == r) { *p = r->next; break; }
    free(r);
}

static void on_meta(void *ud, bool ok, const cJSON *body) {
    req_t *r = ud;
    r->inflight = false;
    bool got = false;
    if (r->img && ok) got = set_from_md(r->img, r->path, body, r->max_w, r->tries);
    if (got || !r->img || r->tries <= 0) { drop_req(r); return; }
    r->tries--;                                             /* no thumbnail yet: ask again in a few seconds */
    r->at = link_now_ms() + RETRY_MS;
}

static void send_meta(req_t *r) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "filename", r->path);
    r->inflight = true;
    if (link_mr_call("server.files.metadata", p, on_meta, r) < 0) {   /* Moonraker down: on_meta won't run */
        r->inflight = false;
        if (r->tries <= 0) { drop_req(r); return; }
        r->tries--;
        r->at = link_now_ms() + RETRY_MS;
    }
}

static void queue_req(lv_obj_t *img, const char *path, int max_w, int tries, uint32_t delay_ms) {
    req_t *r = calloc(1, sizeof *r);
    if (!r) return;
    r->img = img; r->max_w = max_w; r->tries = tries;
    snprintf(r->path, sizeof r->path, "%s", path);
    r->at = link_now_ms() + delay_ms;
    r->next = pending; pending = r;
    if (!delay_ms) send_meta(r);
}

void thumbs_tick(void) {
    while (jobs) {
        job_t *j = jobs;
        jobs = j->next;
        if (!jobs) jobs_tail = &jobs;
        lv_obj_t *img = j->img;
        if (img) {
            entry_t *e = fetch(j->url);                     /* one blocking GET at most */
            attach(img, e);
            if (!e && j->tries > 0) queue_req(img, j->path, j->max_w, j->tries - 1, RETRY_MS);
        }
        free(j);
        if (img) return;
    }
    uint32_t now = link_now_ms();
    for (req_t *r = pending, *nx; r; r = nx) {              /* retries that are due */
        nx = r->next;
        if (r->inflight) continue;
        if (!r->img) { drop_req(r); continue; }
        if ((int32_t)(now - r->at) >= 0) { send_meta(r); return; }
    }
}

void thumbs_set_retry(lv_obj_t *img, const char *path, int max_w, int tries) {
    hook(img);
    cancel(img);                                            /* drop stale lookups and fetches */
    if (!path || !*path) { attach(img, NULL); return; }
    queue_req(img, path, max_w, tries, 0);
}

void thumbs_set(lv_obj_t *img, const char *path, int max_w) { thumbs_set_retry(img, path, max_w, 0); }
