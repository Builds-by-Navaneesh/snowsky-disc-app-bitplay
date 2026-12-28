#ifndef SPOTIPLAY_THEME_H
#define SPOTIPLAY_THEME_H

#include "lvgl/lvgl.h"
#include "ui/fonts/sp_fonts.h"

#include <stdbool.h>
#include <stdint.h>

/* Nothing-inspired OLED black design system. Single red accent only. */
#define SP_COL_BG           lv_color_hex(0x000000)
#define SP_COL_SURFACE      lv_color_hex(0x161616)
#define SP_COL_LINE         lv_color_hex(0x3A3A3A)
#define SP_COL_LINE_COVER   lv_color_hex(0x4A4A4A)
#define SP_COL_TEXT         lv_color_hex(0xFFFFFF)
#define SP_COL_TEXT_2       lv_color_hex(0xAAAAAA)
#define SP_COL_TEXT_COVER   lv_color_hex(0xCCCCCC)
#define SP_COL_MUTED        lv_color_hex(0x8F8F8F)
#define SP_COL_FAINT        lv_color_hex(0x808080)
#define SP_COL_RED          lv_color_hex(0xFF3B3B)
#define SP_COL_PRESS_WHITE  lv_color_hex(0xDDDDDD)
#define SP_COL_DOT_OFF      lv_color_hex(0x333333)

/* Performance switch: set 0 to replace screen slides with instant cuts on slow hardware. */
#ifndef UI_SCREEN_ANIM
#define UI_SCREEN_ANIM      1
#endif

/* Animation durations (160-240 ms only; ease-out enter, ease-in leave). */
#define SP_ANIM_ROW_MS      160
#define SP_ANIM_TOAST_MS    180
#define SP_ANIM_SCREEN_MS   200
#define SP_ANIM_SHEET_MS    220

/* Layout metrics (4 px grid, 8 px gaps, usable radius 165). */
#define SP_ROW_X            30
#define SP_ROW_W            300
#define SP_ROW_H            60
#define SP_ROW_R            30
#define SP_BACK_X           98
#define SP_BACK_Y           30
#define SP_RIGHT_X          218
#define SP_RIGHT_Y          30
#define SP_HEADING_Y        42
#define SP_HANDLE_W         48
#define SP_HANDLE_H         5
#define SP_HANDLE_Y         324

typedef enum {
    SP_PILL_SURFACE = 0,
    SP_PILL_PRIMARY = 1,
    SP_PILL_DANGER  = 2,
    SP_PILL_OUTLINE = 3,
} sp_pill_style;

void theme_init(void);
void theme_shutdown(void);

/* Typography: Montserrat built-ins (with SourceHanSans fallback when FreeType active). */
const lv_font_t *theme_font_large(void);   /* 24: Now Playing title, current lyric */
const lv_font_t *theme_font_title(void);   /* 20: selected Home row */
const lv_font_t *theme_font_body(void);    /* 14-15: menus, settings, inactive lyrics */
const lv_font_t *theme_font_small(void);   /* 12-13: artist, mini player, buttons */
const lv_font_t *theme_font_meta(void);    /* 12: captions, secondary line */

/* Doto Black 900 dot-matrix fonts: numbers and fixed Latin labels ONLY. */
static inline const lv_font_t *theme_font_dot_15(void) { return &sp_font_dot_15; }
static inline const lv_font_t *theme_font_dot_18(void) { return &sp_font_dot_18; }
static inline const lv_font_t *theme_font_dot_30(void) { return &sp_font_dot_30; }
static inline const lv_font_t *theme_font_dot_80(void) { return &sp_font_dot_80; }

/* Base screen styling: OLED black, no scrollbar, no border, no padding. */
void theme_style_screen(lv_obj_t *scr);

/* Shared Nothing-style components. */
lv_obj_t *theme_make_icon_img_btn(lv_obj_t *parent, const lv_img_dsc_t *icon,
                                  lv_coord_t size, bool over_cover,
                                  lv_event_cb_t cb, void *user_data);
lv_obj_t *theme_make_primary_img_btn(lv_obj_t *parent, const lv_img_dsc_t *icon,
                                     lv_coord_t size, lv_event_cb_t cb, void *user_data);
lv_obj_t *theme_make_back_btn(lv_obj_t *parent, bool over_cover,
                              lv_event_cb_t cb, void *user_data);
lv_obj_t *theme_make_right_btn(lv_obj_t *parent, const lv_img_dsc_t *icon,
                               bool over_cover, lv_event_cb_t cb, void *user_data);
lv_obj_t *theme_make_heading(lv_obj_t *parent, const char *text, bool dot_font);
lv_obj_t *theme_make_styled_pill(lv_obj_t *parent, const char *text,
                                 lv_coord_t width, lv_coord_t height,
                                 sp_pill_style style, lv_event_cb_t cb, void *user_data);
lv_obj_t *theme_make_sheet_handle(lv_obj_t *parent, lv_coord_t bar_y,
                                  lv_event_cb_t cb, void *user_data);
lv_obj_t *theme_make_dot(lv_obj_t *parent, lv_coord_t size, lv_color_t color);

/* Motion helpers (ease-out enter, ease-in leave). */
int32_t theme_path_snappy(const lv_anim_t *a);
void theme_scr_load_anim(lv_obj_t *new_scr, lv_scr_load_anim_t anim_type, uint32_t duration_ms);
void theme_anim_opa(lv_obj_t *obj, lv_opa_t target, uint32_t duration_ms);
void theme_anim_opa_from(lv_obj_t *obj, lv_opa_t start, lv_opa_t target, uint32_t duration_ms);
void theme_anim_x_from(lv_obj_t *obj, lv_coord_t start_x, lv_coord_t target_x, uint32_t duration_ms);
void theme_anim_y_from(lv_obj_t *obj, lv_coord_t start_y, lv_coord_t target_y,
                       uint32_t duration_ms, bool ease_in);

#endif /* SPOTIPLAY_THEME_H */
