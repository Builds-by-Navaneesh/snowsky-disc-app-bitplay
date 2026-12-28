#include "ui/theme.h"

#include "core/types.h"
#include "ui/icons.h"

#include <stdlib.h>
#include <unistd.h>

#define SYSTEM_CJK_FONT "/usr/project/config/fonts/SourceHanSans-Regular.ttc"

#if LV_USE_FREETYPE
static lv_ft_info_t g_ft_large;
static lv_ft_info_t g_ft_title;
static lv_ft_info_t g_ft_body;
static lv_ft_info_t g_ft_small;
static bool g_has_ft_large;
static bool g_has_ft_title;
static bool g_has_ft_body;
static bool g_has_ft_small;
#endif

static void anim_set_opa_cb(void *obj, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *)obj, (lv_opa_t)v, 0);
}

static void anim_set_x_cb(void *obj, int32_t v)
{
    lv_obj_set_x((lv_obj_t *)obj, (lv_coord_t)v);
}

static void anim_set_y_cb(void *obj, int32_t v)
{
    lv_obj_set_y((lv_obj_t *)obj, (lv_coord_t)v);
}

void theme_init(void)
{
    /* Ensure the default display background behind sliding screens is pure black (never white). */
    lv_disp_t *disp = lv_disp_get_default();
    if (disp) {
        lv_disp_set_bg_color(disp, SP_COL_BG);
        lv_disp_set_bg_opa(disp, LV_OPA_COVER);
    }
#if LV_USE_FREETYPE
    if (access(SYSTEM_CJK_FONT, R_OK) == 0) {
        g_ft_large.name = SYSTEM_CJK_FONT;
        g_ft_large.weight = 24;
        g_ft_large.style = FT_FONT_STYLE_NORMAL;
        g_has_ft_large = lv_ft_font_init(&g_ft_large);

        g_ft_title.name = SYSTEM_CJK_FONT;
        g_ft_title.weight = 20;
        g_ft_title.style = FT_FONT_STYLE_NORMAL;
        g_has_ft_title = lv_ft_font_init(&g_ft_title);

        g_ft_body.name = SYSTEM_CJK_FONT;
        g_ft_body.weight = 15;
        g_ft_body.style = FT_FONT_STYLE_NORMAL;
        g_has_ft_body = lv_ft_font_init(&g_ft_body);

        g_ft_small.name = SYSTEM_CJK_FONT;
        g_ft_small.weight = 13;
        g_ft_small.style = FT_FONT_STYLE_NORMAL;
        g_has_ft_small = lv_ft_font_init(&g_ft_small);
    }
#endif
}

void theme_shutdown(void)
{
#if LV_USE_FREETYPE
    if (g_has_ft_large && g_ft_large.font) {
        lv_ft_font_destroy(g_ft_large.font);
        g_ft_large.font = NULL;
        g_has_ft_large = false;
    }
    if (g_has_ft_title && g_ft_title.font) {
        lv_ft_font_destroy(g_ft_title.font);
        g_ft_title.font = NULL;
        g_has_ft_title = false;
    }
    if (g_has_ft_body && g_ft_body.font) {
        lv_ft_font_destroy(g_ft_body.font);
        g_ft_body.font = NULL;
        g_has_ft_body = false;
    }
    if (g_has_ft_small && g_ft_small.font) {
        lv_ft_font_destroy(g_ft_small.font);
        g_ft_small.font = NULL;
        g_has_ft_small = false;
    }
#endif
}

const lv_font_t *theme_font_large(void)
{
#if LV_USE_FREETYPE
    if (g_has_ft_large && g_ft_large.font)
        return g_ft_large.font;
#endif
    return &lv_font_montserrat_24;
}

const lv_font_t *theme_font_title(void)
{
#if LV_USE_FREETYPE
    if (g_has_ft_title && g_ft_title.font)
        return g_ft_title.font;
#endif
    return &lv_font_montserrat_20;
}

const lv_font_t *theme_font_body(void)
{
#if LV_USE_FREETYPE
    if (g_has_ft_body && g_ft_body.font)
        return g_ft_body.font;
#endif
    return &lv_font_montserrat_14;
}

const lv_font_t *theme_font_small(void)
{
#if LV_USE_FREETYPE
    if (g_has_ft_small && g_ft_small.font)
        return g_ft_small.font;
#endif
    return &lv_font_montserrat_12;
}

const lv_font_t *theme_font_meta(void)
{
#if LV_USE_FREETYPE
    if (g_has_ft_small && g_ft_small.font)
        return g_ft_small.font;
#endif
    return &lv_font_montserrat_12;
}

void theme_style_screen(lv_obj_t *scr)
{
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(scr, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(scr, SP_COL_TEXT, 0);
    lv_obj_set_style_text_font(scr, theme_font_body(), 0);
    lv_obj_set_style_pad_all(scr, 0, 0);
    lv_obj_set_style_border_width(scr, 0, 0);
    lv_obj_set_style_radius(scr, 0, 0);
}

lv_obj_t *theme_make_icon_img_btn(lv_obj_t *parent, const lv_img_dsc_t *icon,
                                  lv_coord_t size, bool over_cover,
                                  lv_event_cb_t cb, void *user_data)
{
    if (size < SPOTIPLAY_MIN_TOUCH)
        size = SPOTIPLAY_MIN_TOUCH;
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_set_size(btn, size, size);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn, SP_COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(btn, over_cover ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, SP_COL_LINE, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(btn, over_cover ? LV_OPA_40 : LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_set_style_anim_time(btn, 0, 0);
    if (cb)
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);

    lv_obj_t *img = lv_img_create(btn);
    if (icon)
        lv_img_set_src(img, icon);
    lv_obj_set_style_img_recolor(img, SP_COL_TEXT, 0);
    lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(img);
    return btn;
}

lv_obj_t *theme_make_primary_img_btn(lv_obj_t *parent, const lv_img_dsc_t *icon,
                                     lv_coord_t size, lv_event_cb_t cb, void *user_data)
{
    if (size < SPOTIPLAY_MIN_TOUCH)
        size = SPOTIPLAY_MIN_TOUCH;
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_set_size(btn, size, size);
    lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(btn, SP_COL_TEXT, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, SP_COL_PRESS_WHITE, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_set_style_anim_time(btn, 0, 0);
    if (cb)
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);

    lv_obj_t *img = lv_img_create(btn);
    if (icon)
        lv_img_set_src(img, icon);
    lv_obj_set_style_img_recolor(img, SP_COL_BG, 0);
    lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(img);
    return btn;
}

lv_obj_t *theme_make_back_btn(lv_obj_t *parent, bool over_cover,
                              lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *btn = theme_make_icon_img_btn(parent, &sp_icon_back, 44, over_cover, cb, user_data);
    lv_obj_set_pos(btn, SP_BACK_X, SP_BACK_Y);
    return btn;
}

lv_obj_t *theme_make_right_btn(lv_obj_t *parent, const lv_img_dsc_t *icon,
                               bool over_cover, lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *btn = theme_make_icon_img_btn(parent, icon, 44, over_cover, cb, user_data);
    lv_obj_set_pos(btn, SP_RIGHT_X, SP_RIGHT_Y);
    return btn;
}

lv_obj_t *theme_make_heading(lv_obj_t *parent, const char *text, bool dot_font)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_obj_set_width(lbl, 72);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(lbl, dot_font ? theme_font_dot_15() : theme_font_body(), 0);
    lv_obj_set_style_text_color(lbl, SP_COL_TEXT, 0);
    lv_label_set_text(lbl, text ? text : "");
    lv_obj_set_pos(lbl, (SPOTIPLAY_SCREEN_SIZE - 72) / 2, SP_HEADING_Y);
    return lbl;
}

lv_obj_t *theme_make_styled_pill(lv_obj_t *parent, const char *text,
                                 lv_coord_t width, lv_coord_t height,
                                 sp_pill_style style, lv_event_cb_t cb, void *user_data)
{
    if (height < SPOTIPLAY_MIN_TOUCH)
        height = SPOTIPLAY_MIN_TOUCH;
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_set_size(btn, width, height);
    lv_obj_set_style_radius(btn, height / 2, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_pad_hor(btn, 12, 0);
    lv_obj_set_style_anim_time(btn, 0, 0);

    lv_color_t bg = SP_COL_SURFACE;
    lv_color_t bg_pr = SP_COL_LINE;
    lv_color_t fg = SP_COL_TEXT;
    lv_coord_t bw = 0;

    if (style == SP_PILL_PRIMARY) {
        bg = SP_COL_TEXT;
        bg_pr = SP_COL_PRESS_WHITE;
        fg = SP_COL_BG;
    } else if (style == SP_PILL_DANGER) {
        fg = SP_COL_RED;
    } else if (style == SP_PILL_OUTLINE) {
        bg = SP_COL_BG;
        bg_pr = SP_COL_SURFACE;
        bw = 1;
    }

    lv_obj_set_style_bg_color(btn, bg, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(btn, bg_pr, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(btn, SP_COL_SURFACE, LV_STATE_DISABLED);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_STATE_DISABLED);
    lv_obj_set_style_color_filter_opa(btn, LV_OPA_TRANSP, LV_STATE_DISABLED);
    lv_obj_set_style_border_width(btn, bw, 0);
    lv_obj_set_style_border_color(btn, SP_COL_LINE, 0);
    if (cb)
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_obj_set_style_text_font(lbl, theme_font_body(), 0);
    lv_obj_set_style_text_color(lbl, fg, 0);
    lv_obj_set_style_text_color(lbl, SP_COL_MUTED, LV_STATE_DISABLED);
    lv_label_set_text(lbl, text ? text : "");
    lv_obj_center(lbl);
    return btn;
}

lv_obj_t *theme_make_sheet_handle(lv_obj_t *parent, lv_coord_t bar_y,
                                  lv_event_cb_t cb, void *user_data)
{
    lv_obj_t *hit = lv_obj_create(parent);
    lv_obj_set_size(hit, 120, 44);
    lv_obj_set_pos(hit, (SPOTIPLAY_SCREEN_SIZE - 120) / 2, bar_y - 19);
    lv_obj_set_style_bg_opa(hit, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(hit, 0, 0);
    lv_obj_set_style_pad_all(hit, 0, 0);
    lv_obj_clear_flag(hit, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    if (cb)
        lv_obj_add_event_cb(hit, cb, LV_EVENT_CLICKED, user_data);

    lv_obj_t *bar = lv_obj_create(hit);
    lv_obj_set_size(bar, SP_HANDLE_W, SP_HANDLE_H);
    lv_obj_center(bar);
    lv_obj_set_style_radius(bar, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(bar, SP_COL_LINE, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return hit;
}

lv_obj_t *theme_make_dot(lv_obj_t *parent, lv_coord_t size, lv_color_t color)
{
    lv_obj_t *dot = lv_obj_create(parent);
    lv_obj_set_size(dot, size, size);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, color, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(dot, 0, 0);
    lv_obj_set_style_pad_all(dot, 0, 0);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return dot;
}

int32_t theme_path_snappy(const lv_anim_t *a)
{
    return lv_anim_path_ease_out(a);
}

void theme_scr_load_anim(lv_obj_t *new_scr, lv_scr_load_anim_t anim_type, uint32_t duration_ms)
{
    if (!new_scr)
        return;
#if UI_SCREEN_ANIM
    lv_obj_t *old_scr = lv_scr_act();
    lv_scr_load_anim(new_scr, anim_type, duration_ms, 0, false);
    lv_anim_t *a_new = lv_anim_get(new_scr, NULL);
    if (a_new)
        a_new->path_cb = lv_anim_path_ease_out;
    if (old_scr && old_scr != new_scr) {
        lv_anim_t *a_old = lv_anim_get(old_scr, NULL);
        if (a_old)
            a_old->path_cb = lv_anim_path_ease_out;
    }
#else
    (void)anim_type;
    (void)duration_ms;
    lv_scr_load(new_scr);
#endif
}

void theme_anim_opa(lv_obj_t *obj, lv_opa_t target, uint32_t duration_ms)
{
    if (!obj)
        return;
    theme_anim_opa_from(obj, lv_obj_get_style_opa(obj, 0), target, duration_ms);
}

void theme_anim_opa_from(lv_obj_t *obj, lv_opa_t start, lv_opa_t target, uint32_t duration_ms)
{
    if (!obj)
        return;
    lv_anim_del(obj, anim_set_opa_cb);
    lv_obj_set_style_opa(obj, start, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, anim_set_opa_cb);
    lv_anim_set_values(&a, start, target);
    lv_anim_set_time(&a, duration_ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void theme_anim_x_from(lv_obj_t *obj, lv_coord_t start_x, lv_coord_t target_x, uint32_t duration_ms)
{
    if (!obj)
        return;
    lv_anim_del(obj, anim_set_x_cb);
    lv_obj_set_x(obj, start_x);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, anim_set_x_cb);
    lv_anim_set_values(&a, start_x, target_x);
    lv_anim_set_time(&a, duration_ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void theme_anim_y_from(lv_obj_t *obj, lv_coord_t start_y, lv_coord_t target_y,
                       uint32_t duration_ms, bool ease_in)
{
    if (!obj)
        return;
    lv_anim_del(obj, anim_set_y_cb);
    lv_obj_set_y(obj, start_y);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, anim_set_y_cb);
    lv_anim_set_values(&a, start_y, target_y);
    lv_anim_set_time(&a, duration_ms);
    lv_anim_set_path_cb(&a, ease_in ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    lv_anim_start(&a);
}
