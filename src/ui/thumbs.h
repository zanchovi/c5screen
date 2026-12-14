#ifndef THUMBS_H
#define THUMBS_H
#include "lvgl.h"
#include "cjson/cJSON.h"
void thumbs_set(lv_obj_t *img, const char *gcode_path, int max_w);
/* like thumbs_set, but asks Moonraker again every few seconds (up to `tries` times) while it has no thumbnail yet */
void thumbs_set_retry(lv_obj_t *img, const char *gcode_path, int max_w, int tries);
void thumbs_set_from_metadata(lv_obj_t *img, const char *gcode_path, const cJSON *metadata, int max_w);
void thumbs_tick(void);   /* main loop: performs at most one queued thumbnail fetch */
#endif
