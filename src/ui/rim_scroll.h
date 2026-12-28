#ifndef SPOTIPLAY_RIM_SCROLL_H
#define SPOTIPLAY_RIM_SCROLL_H

#include "lvgl/lvgl.h"

#include <stdbool.h>

typedef bool (*sp_rim_blocked_cb)(void);
typedef void (*sp_rim_snap_cb)(lv_obj_t *list);
typedef void (*sp_rim_label_cb)(lv_coord_t scroll_y, lv_coord_t max_y, char *out, size_t out_size);

/* Register a scrollable vertical list screen for right-rim rotary fast-scroll.
 * Returns an index/handle (>= 0) or -1 if full. */
int rim_scroll_register(lv_obj_t *scr, lv_obj_t *list,
                        sp_rim_blocked_cb blocked_cb,
                        sp_rim_snap_cb snap_cb,
                        sp_rim_label_cb label_cb);

/* Poll active pointer input for any registered screen (call from ui_poll). */
void rim_scroll_poll(void);

/* True while a rim fast-scroll drag is actively locked on any screen. */
bool rim_scroll_is_active(void);

/* True if point is in the right-rim fast-scroll zone (x > 180, y >= 72, r >= 136). */
bool rim_scroll_in_zone(lv_point_t pt);

/* Cleanup HUD objects (safe on shutdown). */
void rim_scroll_shutdown(void);

#endif /* SPOTIPLAY_RIM_SCROLL_H */
