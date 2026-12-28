#include "ui.h"
#include "core/browse.h"
#include "platform/img_cache.h"
#include "ui/icons.h"
#include "ui/rim_scroll.h"
#include "ui/theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define BROWSE_PITCH     70
#define BROWSE_H_MIN     56
#define BROWSE_H_MAX     74
#define BROWSE_W_MIN    264
#define BROWSE_W_MAX    312
#define BROWSE_PAD_Y    ((SPOTIPLAY_SCREEN_SIZE - BROWSE_PITCH) / 2)

typedef struct {
    lv_obj_t *holder;
    lv_obj_t *row;
    lv_obj_t *name;
    lv_obj_t *cnt;
    bool is_sel;
} browse_row_ref;

static lv_obj_t *g_scr;
static lv_obj_t *g_title_lbl;
static lv_obj_t *g_list;
static sp_browse_mode g_mode = SP_BROWSE_ARTISTS;
static sp_browse_list g_groups;
static browse_row_ref *g_rows;
static size_t g_row_count;

static void on_back_click(lv_event_t *e)
{
    (void)e;
    ui_go_home();
}

static void on_browse_gesture(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev)
        return;
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_RIGHT) {
#if !UI_SCREEN_ANIM
        ui_go_home();
#endif
    }
}

static void on_search_click(lv_event_t *e)
{
    (void)e;
    ui_prompt_search();
}

static void on_group_click(lv_event_t *e)
{
    size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
    if (idx >= g_groups.count)
        return;
    ui_open_browse_group(g_mode, g_groups.items[idx].name);
}

static void browse_rim_snap(lv_obj_t *list)
{
    if (!list || g_row_count == 0)
        return;
    lv_coord_t sy = lv_obj_get_scroll_y(list);
    int idx = (int)lroundf((float)sy / (float)BROWSE_PITCH);
    if (idx < 0) idx = 0;
    if ((size_t)idx >= g_row_count) idx = (int)g_row_count - 1;
    lv_obj_scroll_to_y(list, (lv_coord_t)(idx * BROWSE_PITCH), LV_ANIM_ON);
}

static void browse_rim_label(lv_coord_t scroll_y, lv_coord_t max_y, char *out, size_t out_size)
{
    (void)max_y;
    if (g_row_count == 0) {
        snprintf(out, out_size, "0 / 0");
        return;
    }
    int idx = (int)lroundf((float)scroll_y / (float)BROWSE_PITCH);
    if (idx < 0) idx = 0;
    if ((size_t)idx >= g_row_count) idx = (int)g_row_count - 1;
    snprintf(out, out_size, "%d / %u", idx + 1, (unsigned int)g_row_count);
}

static void apply_focus_visuals(bool force_font)
{
    if (!g_list || !g_rows || g_row_count == 0)
        return;
    lv_coord_t sy = lv_obj_get_scroll_y(g_list);
    for (size_t i = 0; i < g_row_count; ++i) {
        float dist = fabsf((float)((int32_t)i * BROWSE_PITCH - sy));
        float norm = dist / (float)BROWSE_PITCH;
        if (norm > 1.0f) norm = 1.0f;
        float f = 1.0f - norm * norm * (3.0f - 2.0f * norm);

        lv_coord_t rh = (lv_coord_t)(BROWSE_H_MIN + (int)(f * (float)(BROWSE_H_MAX - BROWSE_H_MIN) + 0.5f));
        lv_coord_t rw = (lv_coord_t)(BROWSE_W_MIN + (int)(f * (float)(BROWSE_W_MAX - BROWSE_W_MIN) + 0.5f));

        lv_obj_set_size(g_rows[i].row, rw, rh);
        lv_obj_set_style_radius(g_rows[i].row, rh / 2, 0);
        lv_obj_set_style_bg_color(g_rows[i].row, SP_COL_SURFACE, 0);
        lv_obj_set_style_bg_opa(g_rows[i].row, (lv_opa_t)(f * 255.0f), 0);
        lv_obj_set_style_pad_left(g_rows[i].row, (lv_coord_t)(2 + (int)(f * 6.0f + 0.5f)), 0);

        float edge_t = dist / 185.0f;
        if (edge_t > 1.0f) edge_t = 1.0f;
        lv_obj_set_style_opa(g_rows[i].holder, (lv_opa_t)(255.0f - edge_t * 110.0f), 0);

        bool sel = (f >= 0.55f);
        lv_obj_set_style_text_color(g_rows[i].name, sel ? SP_COL_TEXT : SP_COL_TEXT_2, 0);
        lv_obj_set_style_text_color(g_rows[i].cnt, sel ? SP_COL_TEXT : SP_COL_MUTED, 0);
        if (force_font || sel != g_rows[i].is_sel) {
            g_rows[i].is_sel = sel;
            lv_obj_set_style_text_font(g_rows[i].name,
                                       sel ? theme_font_title() : theme_font_body(), 0);
        }
    }
}

static void on_list_scroll(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCROLL || code == LV_EVENT_SCROLL_END)
        apply_focus_visuals(false);
}

static void populate_groups(void)
{
    if (!g_list)
        return;
    free(g_rows);
    g_rows = NULL;
    g_row_count = 0;
    lv_obj_clean(g_list);
    lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);

    (void)browse_build_groups(ui_get_library(), g_mode, &g_groups);
    if (g_groups.count == 0) {
        lv_obj_t *empty = lv_label_create(g_list);
        lv_obj_set_width(empty, SP_ROW_W);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(empty, theme_font_body(), 0);
        lv_obj_set_style_text_color(empty, SP_COL_MUTED, 0);
        lv_label_set_text(empty, "No tracks in library");
        return;
    }

    g_rows = calloc(g_groups.count, sizeof(*g_rows));
    if (!g_rows)
        return;
    g_row_count = g_groups.count;

    for (size_t i = 0; i < g_groups.count; ++i) {
        const sp_browse_group *g = &g_groups.items[i];

        lv_obj_t *holder = lv_obj_create(g_list);
        lv_obj_set_size(holder, SPOTIPLAY_SCREEN_SIZE, BROWSE_PITCH);
        lv_obj_set_style_bg_opa(holder, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(holder, 0, 0);
        lv_obj_set_style_pad_all(holder, 0, 0);
        lv_obj_clear_flag(holder, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(holder, LV_OBJ_FLAG_GESTURE_BUBBLE);

        lv_obj_t *row = lv_btn_create(holder);
        lv_obj_set_size(row, BROWSE_W_MIN, BROWSE_H_MIN);
        lv_obj_align(row, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_radius(row, BROWSE_H_MIN / 2, 0);
        lv_obj_set_style_bg_color(row, SP_COL_SURFACE, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(row, SP_COL_LINE, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_pad_left(row, 2, 0);
        lv_obj_set_style_pad_right(row, 20, 0);
        lv_obj_set_style_pad_ver(row, 0, 0);
        lv_obj_set_style_pad_column(row, 12, 0);
        lv_obj_set_style_anim_time(row, 0, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, on_group_click, LV_EVENT_CLICKED, (void *)(uintptr_t)i);

        const lv_img_dsc_t *c56 = g->cover_hash[0] ? img_cache_get(g->cover_hash, SP_IMG_56) : NULL;
        if (c56) {
            lv_obj_t *img = lv_img_create(row);
            lv_img_set_src(img, c56);
            lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_t *badge = lv_obj_create(row);
            lv_obj_set_size(badge, 56, 56);
            lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(badge, SP_COL_SURFACE, 0);
            lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(badge, 0, 0);
            lv_obj_set_style_pad_all(badge, 0, 0);
            lv_obj_clear_flag(badge, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
            lv_obj_t *ic = lv_img_create(badge);
            lv_img_set_src(ic, g_mode == SP_BROWSE_ARTISTS ? &sp_icon_artist : &sp_icon_album);
            lv_obj_set_style_img_recolor(ic, SP_COL_MUTED, 0);
            lv_obj_set_style_img_recolor_opa(ic, LV_OPA_COVER, 0);
            lv_obj_center(ic);
        }

        lv_obj_t *name = lv_label_create(row);
        lv_obj_set_flex_grow(name, 1);
        lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(name, theme_font_body(), 0);
        lv_obj_set_style_text_color(name, SP_COL_TEXT_2, 0);
        lv_label_set_text(name, g->name);

        lv_obj_t *cnt = lv_label_create(row);
        lv_obj_set_style_text_font(cnt, theme_font_dot_18(), 0);
        lv_obj_set_style_text_color(cnt, SP_COL_MUTED, 0);
        lv_label_set_text_fmt(cnt, "%u", (unsigned int)g->track_count);

        g_rows[i].holder = holder;
        g_rows[i].row = row;
        g_rows[i].name = name;
        g_rows[i].cnt = cnt;
        g_rows[i].is_sel = false;
    }

    lv_obj_update_layout(g_list);
    int init_sel = g_groups.count > 1 ? 1 : 0;
    if (init_sel > 0)
        lv_obj_scroll_to_y(g_list, (lv_coord_t)(init_sel * BROWSE_PITCH), LV_ANIM_OFF);
    apply_focus_visuals(true);
}

lv_obj_t *screen_browse_create(void)
{
    browse_list_init(&g_groups);

    g_scr = lv_obj_create(NULL);
    theme_style_screen(g_scr);
    lv_obj_add_event_cb(g_scr, on_browse_gesture, LV_EVENT_GESTURE, NULL);

    /* Full-screen scrolling list behind floating top bar and Search button. */
    g_list = lv_obj_create(g_scr);
    lv_obj_set_size(g_list, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_list, 0, 0);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_hor(g_list, 0, 0);
    lv_obj_set_style_pad_top(g_list, BROWSE_PAD_Y, 0);
    lv_obj_set_style_pad_bottom(g_list, BROWSE_PAD_Y, 0);
    lv_obj_set_style_pad_row(g_list, 0, 0);
    lv_obj_set_flex_flow(g_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(g_list, LV_SCROLL_SNAP_CENTER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_list, on_list_scroll, LV_EVENT_ALL, NULL);

    /* Floating top bar with bg-backed heading pill. */
    (void)theme_make_back_btn(g_scr, false, on_back_click, NULL);

    g_title_lbl = lv_label_create(g_scr);
    lv_obj_set_size(g_title_lbl, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(g_title_lbl, 72, 0);
    lv_label_set_long_mode(g_title_lbl, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(g_title_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_title_lbl, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(g_title_lbl, SP_COL_TEXT, 0);
    lv_obj_set_style_text_letter_space(g_title_lbl, -1, 0);
    lv_obj_set_style_bg_color(g_title_lbl, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_title_lbl, LV_OPA_80, 0);
    lv_obj_set_style_radius(g_title_lbl, 12, 0);
    lv_obj_set_style_pad_hor(g_title_lbl, 4, 0);
    lv_obj_set_style_pad_ver(g_title_lbl, 4, 0);
    lv_label_set_text(g_title_lbl, "ARTISTS");
    lv_obj_align(g_title_lbl, LV_ALIGN_TOP_MID, 0, SP_HEADING_Y - 4);

    /* Floating bottom Search button (156, 286, 48x48). */
    lv_obj_t *search_btn = theme_make_icon_img_btn(g_scr, &sp_icon_search, 48, false,
                                                   on_search_click, NULL);
    lv_obj_set_pos(search_btn, 156, 286);

    (void)rim_scroll_register(g_scr, g_list, NULL, browse_rim_snap, browse_rim_label);
    return g_scr;
}

lv_obj_t *screen_browse_obj(void)
{
    return g_scr;
}

void screen_browse_show(sp_browse_mode mode)
{
    g_mode = mode;
    if (g_title_lbl)
        lv_label_set_text(g_title_lbl, mode == SP_BROWSE_ARTISTS ? "ARTISTS" : "ALBUMS");
    populate_groups();
}

void screen_browse_reload(void)
{
    if (g_list)
        populate_groups();
}

void screen_browse_destroy(void)
{
    free(g_rows);
    g_rows = NULL;
    g_row_count = 0;
    browse_list_free(&g_groups);
}
