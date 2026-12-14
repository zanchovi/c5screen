#include "app/link.h"
#include "bridge.h"
#include "strings.h"
#include "tabs.h"
#include "theme.h"
#include "widgets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/stat.h>
#include "util/config.h"

static lv_obj_t *sect[3], *maint_list, *maint_none, *bake_box, *bake_none, *bake_state;
static lv_obj_t *bake_lbl[3], *ver_lbl;
static double bake_val[3] = { 70, 50, 240 };          /* bed °C, chamber °C, minutes */
static const struct { const char *key, *label; } ITEM_NAMES[] = {
    { "xy_lube", STR_M_XY_LUBE }, { "z_lube", STR_M_Z_LUBE }, { "nozzle", STR_M_NOZZLE },
    { "extruder_clean", STR_M_EXTRUDER }, { "air_filter", STR_M_AIR_FILTER }, { "fans_clean", STR_M_FANS },
};
const char *maint_label(const char *k) {
    for (size_t i = 0; i < sizeof ITEM_NAMES / sizeof ITEM_NAMES[0]; i++) if (!strcmp(ITEM_NAMES[i].key, k)) return ITEM_NAMES[i].label;
    return k;
}

static void seg_changed(lv_event_t *e) {
    uint32_t i = lv_buttonmatrix_get_selected_button(lv_event_get_target(e));
    if (i == LV_BUTTONMATRIX_BUTTON_NONE) return;
    for (uint32_t k = 0; k < 3; k++) lv_obj_set_hidden(sect[k], k != i);
}

/* ---- maintenance ---- */
static char reset_item[24];
static void do_reset(void *ud) { (void)ud; link_gcode("MAINTENANCE_RESET ITEM=%s", reset_item); }
static void done_click(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    const pr_maint_t *m = &link_printer()->maint[i];
    snprintf(reset_item, sizeof reset_item, "%s", m->name);
    char q[128];
    snprintf(q, sizeof q, STR_RESET_ASK, maint_label(m->name));
    ui_confirm(q, STR_DONE, do_reset, NULL);
}
/* rows are rebuilt only when the item set changes; status updates edit them in place */
static int built_n;
static char built_name[PR_MAX_MAINT][sizeof ((pr_maint_t *)0)->name];
static lv_obj_t *m_name[PR_MAX_MAINT], *m_bar[PR_MAX_MAINT], *m_hours[PR_MAX_MAINT];

static bool maint_set_changed(const printer_t *p) {
    if (p->n_maint != built_n) return true;
    for (int i = 0; i < p->n_maint; i++) if (strcmp(p->maint[i].name, built_name[i])) return true;
    return false;
}
static void maint_build(const printer_t *p) {
    lv_obj_clean(maint_list);
    built_n = p->n_maint;
    for (int i = 0; i < p->n_maint; i++) {
        const pr_maint_t *m = &p->maint[i];
        snprintf(built_name[i], sizeof built_name[i], "%s", m->name);
        lv_obj_t *r = ui_card(maint_list);
        lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_t *col = lv_obj_create(r);
        lv_obj_remove_style_all(col);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        m_name[i] = ui_label(col, maint_label(m->name), font_m, C_TEXT());
        m_bar[i] = lv_bar_create(col);
        lv_obj_set_size(m_bar[i], LV_PCT(100), 10);
        lv_bar_set_range(m_bar[i], 0, 1000);
        m_hours[i] = ui_label(col, "", font_s, C_MUTED());
        ui_btn(r, STR_DONE, done_click, (void *)(intptr_t)i);
    }
}
static void maint_update(lv_observer_t *o, lv_subject_t *s) {
    (void)o; (void)s;
    const printer_t *p = link_printer();
    lv_obj_set_hidden(maint_none, p->maint_present);
    if (maint_set_changed(p)) maint_build(p);
    for (int i = 0; i < p->n_maint; i++) {
        const pr_maint_t *m = &p->maint[i];
        lv_obj_set_style_text_color(m_name[i], m->due ? C_WARN() : C_TEXT(), 0);
        lv_bar_set_value(m_bar[i], m->interval > 0 ? (int)(1000 * (m->hours > m->interval ? 1 : m->hours / m->interval)) : 0, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(m_bar[i], m->due ? C_WARN() : C_ACCENT(), LV_PART_INDICATOR);
        lv_label_set_text_fmt(m_hours[i], STR_HOURS, m->hours, m->interval);
    }
}

/* ---- bed bake ---- */
static void bake_refresh_labels(void) {
    static const char *const f[3] = { STR_BAKE_BED, STR_BAKE_CHAMBER, STR_BAKE_TIME };
    for (int i = 0; i < 3; i++) lv_label_set_text_fmt(lv_obj_get_child(bake_lbl[i], 0), f[i], bake_val[i]);
}
static void bake_set(double v, void *ud) { bake_val[(int)(intptr_t)ud] = v; bake_refresh_labels(); }
static void bake_edit(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    static const double mx[3] = { 110, 65, 720 }, mn[3] = { 30, 0, 10 };
    static const char *const t[3] = { STR_BED, STR_CHAMBER, STR_MINUTES };
    ui_keypad(t[i], bake_val[i], mn[i], mx[i], 0, bake_set, (void *)(intptr_t)i);
}
static void bake_start(lv_event_t *e) { (void)e; link_gcode("C5_BED_DRY BED=%.0f CHAMBER=%.0f MINUTES=%.0f", bake_val[0], bake_val[1], bake_val[2]); }
static void bake_stop(lv_event_t *e) { (void)e; link_gcode("C5_BED_DRY_STOP"); }
static void bake_update(lv_observer_t *o, lv_subject_t *s) {
    (void)o; (void)s;
    const printer_t *p = link_printer();
    lv_obj_set_hidden(bake_none, p->bake_present);
    lv_obj_set_hidden(bake_box, !p->bake_present);
    char d[32];
    fmt_duration(d, sizeof d, p->bake_remaining);
    if (p->bake_remaining > 0) lv_label_set_text_fmt(bake_state, STR_BAKE_LEFT, d);
    else lv_label_set_text(bake_state, STR_BAKE_IDLE);
}

/* ---- system ---- */
static const int SLEEP_S[] = { 0, 60, 300, 600, 1800 };
static void sleep_changed(lv_event_t *e) {
    uint32_t i = lv_buttonmatrix_get_selected_button(lv_event_get_target(e));
    if (i >= sizeof SLEEP_S / sizeof SLEEP_S[0]) return;   /* also rejects LV_BUTTONMATRIX_BUTTON_NONE */
    config_t *c = link_config();
    c->sleep_sec = SLEEP_S[i];
    const char *path = getenv("CONFIG_FILE");
    if (path && config_save(c, path) != 0) ui_error(STR_SAVE_FAILED);
}
static void restart(lv_event_t *e) { (void)e; link_klipper_method("gcode/restart"); }
static void fw_restart(lv_event_t *e) { (void)e; link_klipper_method("gcode/firmware_restart"); }
/* OpenCreator marks tunneled mode by making tunneled.sh executable (755); SoC mode leaves it non-executable. */
#define TUNNELED_MARKER "/usr/data/opencreator/tunneled/tunneled.sh"
static const char *run_mode(void) {
    const char *f = getenv("C5SCREEN_MODE_FILE");
    struct stat st;
    if (stat(f && *f ? f : TUNNELED_MARKER, &st) != 0) return STR_MODE_UNKNOWN;
    return (st.st_mode & 0111) ? STR_MODE_TUNNELED : STR_MODE_SOC;
}
/* Tunneled: the SBC runs Klipper, so show its address (the Moonraker host). SoC: the printer's own address. */
static void own_ip(char *out, size_t n) {
    snprintf(out, n, "%s", "-");
    struct ifaddrs *ifa, *i;
    if (getifaddrs(&ifa) != 0) return;
    for (i = ifa; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP)) continue;
        inet_ntop(AF_INET, &((struct sockaddr_in *)(void *)i->ifa_addr)->sin_addr, out, (socklen_t)n);
        if (!strncmp(i->ifa_name, "wlan", 4) || !strncmp(i->ifa_name, "eth", 3)) break;   /* prefer the LAN interface */
    }
    freeifaddrs(ifa);
}
static void sys_update(lv_observer_t *o, lv_subject_t *s) {
    (void)o; (void)s;
    const char *mode = run_mode();
    char ip[64];
    if (!strcmp(mode, STR_MODE_TUNNELED)) snprintf(ip, sizeof ip, "%s", link_config()->moonraker_host);
    else own_ip(ip, sizeof ip);
    lv_label_set_text_fmt(ver_lbl, STR_VERSIONS, C5SCREEN_VERSION, link_printer()->klipper_version,
                          link_mr_up() ? STR_UP_TXT : STR_DOWN_TXT, mode, ip);
}

static lv_obj_t *section(lv_obj_t *parent) {
    lv_obj_t *s = lv_obj_create(parent);
    lv_obj_remove_style_all(s);
    lv_obj_set_width(s, LV_PCT(100));
    lv_obj_set_flex_grow(s, 1);
    lv_obj_set_flex_flow(s, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(s, 8, 0);
    return s;
}

void more_create(lv_obj_t *parent) {
    lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
    static const char *const segs[] = { STR_MAINTENANCE, STR_BAKE, STR_SYSTEM };
    ui_segmented(parent, segs, 3, seg_changed);

    sect[0] = section(parent);
    maint_none = ui_label(sect[0], STR_NO_MAINT, font_m, C_MUTED());
    maint_list = section(sect[0]);
    lv_obj_set_scrollable(maint_list, true);

    sect[1] = section(parent);
    bake_none = ui_label(sect[1], STR_NO_BAKE, font_m, C_MUTED());
    bake_box = section(sect[1]);
    lv_obj_t *r = ui_row(bake_box);
    for (int i = 0; i < 3; i++) bake_lbl[i] = ui_btn(r, "", bake_edit, (void *)(intptr_t)i);
    bake_refresh_labels();
    r = ui_row(bake_box);
    ui_btn(r, LV_SYMBOL_PLAY " " STR_DRY_START, bake_start, NULL);
    ui_btn(r, LV_SYMBOL_STOP " " STR_DRY_STOP, bake_stop, NULL);
    bake_state = ui_label(bake_box, "", font_m, C_MUTED());

    sect[2] = section(parent);
    ui_label(sect[2], STR_SLEEP, font_m, C_TEXT());
    static const char *const sl[] = { STR_NEVER, STR_MIN_1, STR_MIN_5, STR_MIN_10, STR_MIN_30 };
    lv_obj_t *m = ui_segmented(sect[2], sl, 5, sleep_changed);
    int cur = 0;
    for (int i = 0; i < 5; i++) if (SLEEP_S[i] == link_config()->sleep_sec) cur = i;
    lv_buttonmatrix_clear_button_ctrl(m, 0, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_buttonmatrix_set_button_ctrl(m, (uint32_t)cur, LV_BUTTONMATRIX_CTRL_CHECKED);
    r = ui_row(sect[2]);
    ui_btn(r, STR_RESTART, restart, NULL);
    ui_btn(r, STR_FW_RESTART, fw_restart, NULL);
    ver_lbl = ui_label(sect[2], "", font_s, C_MUTED());

    lv_obj_set_hidden(sect[1], true);
    lv_obj_set_hidden(sect[2], true);
    lv_subject_add_observer_obj(&pr_subj[PRB_MAINT], maint_update, maint_list, NULL);
    lv_subject_add_observer_obj(&pr_subj[PRB_KLIPPY], maint_update, maint_list, NULL);
    lv_subject_add_observer_obj(&pr_subj[PRB_BAKE], bake_update, bake_box, NULL);
    lv_subject_add_observer_obj(&pr_subj[PRB_KLIPPY], bake_update, bake_box, NULL);
    lv_subject_add_observer_obj(&pr_subj[PRB_KLIPPY], sys_update, ver_lbl, NULL);
    lv_subject_add_observer_obj(&mr_subj, sys_update, ver_lbl, NULL);
}
