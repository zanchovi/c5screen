#include "app/link.h"
#include "bridge.h"
#include "shell.h"
#include "strings.h"
#include "tabs.h"
#include "theme.h"
#include "thumbs.h"
#include "widgets.h"
#include <stdio.h>
#include <string.h>

static lv_obj_t *idle, *busy, *tiles, *tile_lbl[PR_MAX_TOOLS + 2], *maint_banner;
static lv_obj_t *thumb, *fname, *bar, *elapsed, *remaining, *toolname, *pause_btn, *pause_lbl, *light_btn;
static char last_file[256];

/* ---- heater tiles: index 0..3 tools, 4 bed, 5 chamber ---- */
static const char *tile_heater(int i) {
    if (i < PR_MAX_TOOLS) return printer_tool_heater(i);
    return i == PR_MAX_TOOLS ? "heater_bed" : "chamber_heater";
}
static const pr_heater_t *tile_data(const printer_t *p, int i) {
    return i < PR_MAX_TOOLS ? &p->tool[i] : i == PR_MAX_TOOLS ? &p->bed : &p->chamber;
}
static void set_temp(double v, void *ud) {
    link_gcode("SET_HEATER_TEMPERATURE HEATER=%s TARGET=%.0f", tile_heater((int)(intptr_t)ud), v);
}
static void tile_click(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    const pr_heater_t *h = tile_data(link_printer(), i);
    char title[64], name[16];
    if (i < PR_MAX_TOOLS) snprintf(name, sizeof name, "T%d", i);
    else snprintf(name, sizeof name, "%s", i == PR_MAX_TOOLS ? STR_BED : STR_CHAMBER);
    snprintf(title, sizeof title, STR_SET_TEMP, name);
    double max = i < PR_MAX_TOOLS ? 300 : i == PR_MAX_TOOLS ? 120 : 70;
    ui_keypad(title, h->target, 0, max, 0, set_temp, (void *)(intptr_t)i);
}

static void temps_update(lv_observer_t *o, lv_subject_t *s) {
    (void)o; (void)s;
    const printer_t *p = link_printer();
    for (int i = 0; i < PR_MAX_TOOLS + 2; i++) {
        const pr_heater_t *h = tile_data(p, i);
        lv_obj_t *tile = lv_obj_get_parent(tile_lbl[i]);
        if (!h->present) { lv_obj_set_hidden(tile, true); continue; }
        lv_obj_set_hidden(tile, false);
        char name[16];
        if (i < PR_MAX_TOOLS) snprintf(name, sizeof name, "T%d", i);
        else snprintf(name, sizeof name, "%s", i == PR_MAX_TOOLS ? STR_BED : STR_CHAMBER);
        lv_label_set_text_fmt(tile_lbl[i], "%s\n%.0f° / %.0f°", name, h->temp, h->target);
        lv_obj_set_style_text_color(tile_lbl[i], h->target > 0 ? C_WARN() : C_TEXT(), 0);
    }
}

static void home_all(lv_event_t *e) { (void)e; link_gcode("G28"); }
static void light(lv_event_t *e) {
    (void)e;
    double v = link_printer()->light > 0 ? 0 : 1;
    link_gcode("SET_LED LED=chamber_led RED=%g GREEN=%g BLUE=%g WHITE=%g", v, v, v, v);
}
static void goto_more(lv_event_t *e) { (void)e; shell_select(TAB_MORE); }

static void maint_update(lv_observer_t *o, lv_subject_t *s) {
    (void)o; (void)s;
    const printer_t *p = link_printer();
    for (int i = 0; i < p->n_maint; i++)
        if (p->maint[i].due) {
            lv_label_set_text_fmt(lv_obj_get_child(maint_banner, 0), STR_MAINT_DUE, maint_label(p->maint[i].name));
            lv_obj_set_hidden(maint_banner, false);
            return;
        }
    lv_obj_set_hidden(maint_banner, true);
}

/* ---- printing view ---- */
static void do_cancel(void *ud) { (void)ud; link_gcode("CANCEL_PRINT"); }
static void cancel_click(lv_event_t *e) { (void)e; ui_confirm(STR_CANCEL_ASK, STR_CANCEL_PRINT, do_cancel, NULL); }
static void pause_click(lv_event_t *e) {
    (void)e;
    link_gcode("%s", strcmp(link_printer()->print_state, "paused") ? "PAUSE" : "RESUME");
}

static void set_speed(double v, void *ud) { (void)ud; link_gcode("M220 S%.0f", v); }
static void set_flow(double v, void *ud) { (void)ud; link_gcode("M221 S%.0f", v); }
static void set_fan(double v, void *ud) { (void)ud; link_gcode("M106 S%.0f", v * 255 / 100); }
static void tune_speed(lv_event_t *e) { (void)e; ui_keypad(STR_SPEED, link_printer()->speed_factor * 100, 10, 300, 0, set_speed, NULL); }
static void tune_flow(lv_event_t *e) { (void)e; ui_keypad(STR_FLOW, link_printer()->extrude_factor * 100, 50, 150, 0, set_flow, NULL); }
static void tune_fan(lv_event_t *e) { (void)e; ui_keypad(STR_FAN, link_printer()->part_fan * 100, 0, 100, 0, set_fan, NULL); }
static lv_obj_t *z_lbl;
static void z_adj(lv_event_t *e) {
    double d = *(const double *)lv_event_get_user_data(e);
    link_gcode("SET_GCODE_OFFSET Z_ADJUST=%.3f MOVE=1", d);
}
static void z_update(lv_observer_t *o, lv_subject_t *s) { (void)o; (void)s; lv_label_set_text_fmt(z_lbl, STR_ZOFFSET, link_printer()->z_offset); }
static lv_obj_t *tune_bg;
static void tune_close(lv_event_t *e) { (void)e; if (tune_bg) lv_obj_delete_async(tune_bg); tune_bg = NULL; }

static void tune_click(lv_event_t *e) {
    (void)e;
    static const double steps[] = { -0.05, -0.01, 0.01, 0.05 };
    static const char *const step_lbl[] = { STR_Z_M005, STR_Z_M001, STR_Z_P001, STR_Z_P005 };
    lv_obj_t *bg = tune_bg = ui_modal_backdrop();
    lv_obj_t *box = ui_card(bg);
    lv_obj_set_size(box, 560, 380);
    lv_obj_center(box);
    ui_label(box, STR_TUNE, font_l, C_TEXT());
    lv_obj_t *r = ui_row(box);
    ui_btn(r, STR_SPEED, tune_speed, NULL);
    ui_btn(r, STR_FLOW, tune_flow, NULL);
    ui_btn(r, STR_FAN, tune_fan, NULL);
    z_lbl = ui_label(box, "", font_m, C_MUTED());
    lv_subject_add_observer_obj(&pr_subj[PRB_MOTION], z_update, z_lbl, NULL);
    r = ui_row(box);
    for (int i = 0; i < 4; i++) ui_btn(r, step_lbl[i], z_adj, (void *)&steps[i]);
    r = ui_row(box);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    ui_btn(r, STR_CLOSE, tune_close, NULL);
}

static void light_update(lv_observer_t *o, lv_subject_t *s) {
    (void)o; (void)s;
    lv_obj_set_hidden(light_btn, !link_printer()->light_present);
}

static void print_update(lv_observer_t *o, lv_subject_t *s) {
    (void)o; (void)s;
    const printer_t *p = link_printer();
    bool printing = printer_is_printing(p);
    lv_obj_set_hidden(idle, printing);
    lv_obj_set_hidden(busy, !printing);
    if (!printing) return;
    if (strcmp(last_file, p->filename)) {
        snprintf(last_file, sizeof last_file, "%s", p->filename);
        thumbs_set_retry(thumb, p->filename, 300, 10);   /* metadata may not be parsed yet: retry for ~30 s */
    }
    const char *base = strrchr(p->filename, '/');
    lv_label_set_text(fname, base ? base + 1 : p->filename);
    lv_bar_set_value(bar, (int)(p->progress * 1000), LV_ANIM_OFF);
    char a[32], b[32];
    fmt_duration(a, sizeof a, p->print_duration);
    fmt_duration(b, sizeof b, printer_remaining_s(p));
    lv_label_set_text_fmt(elapsed, STR_ELAPSED, a);
    lv_label_set_text_fmt(remaining, STR_REMAINING, b);
    lv_label_set_text_fmt(toolname, STR_TOOL_N, p->active_tool >= 0 ? p->active_tool : 0);
    lv_label_set_text(pause_lbl, strcmp(p->print_state, "paused") ? LV_SYMBOL_PAUSE " " STR_PAUSE : LV_SYMBOL_PLAY " " STR_RESUME);
}

/* Moonraker (re)connected: fetch the print thumbnail again (the first request may have failed) */
static void mr_changed(lv_observer_t *o, lv_subject_t *s) {
    if (!lv_subject_get_int(s)) return;
    last_file[0] = 0;
    print_update(o, s);
}

void home_create(lv_obj_t *parent) {
    idle = lv_obj_create(parent);
    lv_obj_remove_style_all(idle);
    lv_obj_set_size(idle, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(idle, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(idle, 10, 0);
    maint_banner = lv_button_create(idle);
    lv_obj_set_width(maint_banner, LV_PCT(100));
    lv_obj_set_style_bg_color(maint_banner, C_WARN(), 0);
    lv_label_create(maint_banner);
    lv_obj_add_event_cb(maint_banner, goto_more, LV_EVENT_CLICKED, NULL);
    tiles = ui_row(idle);
    for (int i = 0; i < PR_MAX_TOOLS + 2; i++) {
        lv_obj_t *t = lv_button_create(tiles);
        lv_obj_set_size(t, 160, 100);
        lv_obj_set_style_bg_color(t, C_PANEL(), 0);
        tile_lbl[i] = ui_label(t, "", font_m, C_TEXT());
        lv_obj_set_style_text_align(tile_lbl[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(tile_lbl[i]);
        lv_obj_add_event_cb(t, tile_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_obj_t *r = ui_row(idle);
    ui_btn(r, LV_SYMBOL_HOME " " STR_HOME_ALL, home_all, NULL);
    light_btn = ui_btn(r, LV_SYMBOL_CHARGE " " STR_LIGHT, light, NULL);

    busy = lv_obj_create(parent);
    lv_obj_remove_style_all(busy);
    lv_obj_set_size(busy, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_flow(busy, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_gap(busy, 16, 0);
    thumb = lv_image_create(busy);
    lv_obj_set_size(thumb, 300, 300);
    lv_obj_t *col = lv_obj_create(busy);
    lv_obj_remove_style_all(col);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_height(col, LV_PCT(100));
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_gap(col, 10, 0);
    fname = ui_label(col, "", font_m, C_TEXT());
    lv_label_set_long_mode(fname, LV_LABEL_LONG_DOT);
    lv_obj_set_width(fname, LV_PCT(100));
    bar = lv_bar_create(col);
    lv_bar_set_range(bar, 0, 1000);
    lv_obj_set_size(bar, LV_PCT(100), 20);
    elapsed = ui_label(col, "", font_m, C_MUTED());
    remaining = ui_label(col, "", font_m, C_MUTED());
    toolname = ui_label(col, "", font_m, C_MUTED());
    r = ui_row(col);
    pause_btn = ui_btn(r, "", pause_click, NULL);
    pause_lbl = lv_obj_get_child(pause_btn, 0);
    lv_obj_t *c = ui_btn(r, LV_SYMBOL_STOP " " STR_CANCEL_PRINT, cancel_click, NULL);
    lv_obj_set_style_bg_color(c, C_ERR(), 0);
    ui_btn(r, LV_SYMBOL_SETTINGS " " STR_TUNE, tune_click, NULL);

    lv_subject_add_observer_obj(&pr_subj[PRB_TEMPS], temps_update, tiles, NULL);
    lv_subject_add_observer_obj(&pr_subj[PRB_KLIPPY], temps_update, tiles, NULL);
    lv_subject_add_observer_obj(&pr_subj[PRB_PRINT], print_update, busy, NULL);
    lv_subject_add_observer_obj(&pr_subj[PRB_TOOLS], print_update, busy, NULL);
    lv_subject_add_observer_obj(&pr_subj[PRB_MAINT], maint_update, maint_banner, NULL);
    lv_subject_add_observer_obj(&pr_subj[PRB_KLIPPY], light_update, light_btn, NULL);
    lv_subject_add_observer_obj(&mr_subj, mr_changed, busy, NULL);
}
