#include "ui.h"
#include "core/library.h"
#include "core/lyrics.h"
#include "platform/img_cache.h"
#include "ui/icons.h"
#include "ui/theme.h"

#include <stdlib.h>

#define LRC_LIST_W        300
#define LRC_LIST_H        196
#define LRC_TOP_Y         82
#define LRC_PAD_TOP       76
#define LRC_PAD_BOTTOM    82
#define LRC_MAX_UI_LINES  400U
#define LRC_MANUAL_PAUSE  3000U
#define LRC_SEEK_HOLD_MS  600U

static lv_obj_t *g_scr;
static lv_obj_t *g_bg_img;
static lv_obj_t *g_title_lbl;
static lv_obj_t *g_play_img;
static lv_obj_t *g_list;
static lv_obj_t *g_empty_lbl;

static lv_obj_t **g_row_objs;
static lv_obj_t **g_row_lbls;
static uint32_t *g_row_times;
static size_t g_row_count;

static int g_active_idx = -2;
static bool g_snap_next_scroll = true;
static bool g_manual_paused;
static uint32_t g_manual_pause_at;
static bool g_seek_holding;
static uint32_t g_seek_hold_at;
static uint32_t g_seek_hold_ms;
static bool g_shown_playing;
static bool g_has_shown_playing;

void screen_lyrics_update(uint32_t pos_ms, bool playing);

static void anim_scroll_y_cb(void *obj, int32_t v)
{
    lv_obj_scroll_to_y((lv_obj_t *)obj, (lv_coord_t)v, LV_ANIM_OFF);
}

static void stop_scroll_anim(void)
{
    if (g_list)
        lv_anim_del(g_list, anim_scroll_y_cb);
}

static void free_rows(void)
{
    stop_scroll_anim();
    free(g_row_objs);
    free(g_row_lbls);
    free(g_row_times);
    g_row_objs = NULL;
    g_row_lbls = NULL;
    g_row_times = NULL;
    g_row_count = 0;
    g_active_idx = -2;
    if (g_list)
        lv_obj_clean(g_list);
}

static int find_row_active(uint32_t pos_ms)
{
    if (!g_row_times || g_row_count == 0 || pos_ms < g_row_times[0])
        return -1;
    size_t lo = 0, hi = g_row_count;
    while (lo + 1 < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (g_row_times[mid] <= pos_ms) lo = mid;
        else hi = mid;
    }
    return (int)lo;
}

static void apply_row_style(size_t idx, int active)
{
    if (!g_row_lbls || idx >= g_row_count || !g_row_lbls[idx])
        return;
    lv_obj_t *lbl = g_row_lbls[idx];
    if (active >= 0 && (int)idx == active) {
        lv_obj_set_style_text_font(lbl, theme_font_large(), 0);
        lv_obj_set_style_text_color(lbl, SP_COL_TEXT, 0);
    } else {
        lv_obj_set_style_text_font(lbl, theme_font_body(), 0);
        lv_obj_set_style_text_color(lbl, SP_COL_FAINT, 0);
    }
}

static void scroll_to_row(int idx, bool animate)
{
    if (!g_list || !g_row_objs || g_row_count == 0)
        return;
    if (idx < 0) idx = 0;
    if ((size_t)idx >= g_row_count) idx = (int)g_row_count - 1;

    lv_obj_update_layout(g_list);
    lv_obj_t *row = g_row_objs[idx];
    lv_coord_t cur = lv_obj_get_scroll_y(g_list);
    lv_coord_t row_mid = (row->coords.y1 + row->coords.y2) / 2;
    lv_coord_t list_mid = (g_list->coords.y1 + g_list->coords.y2) / 2;
    lv_coord_t target = cur + (row_mid - list_mid);
    lv_coord_t max_scroll = cur + lv_obj_get_scroll_bottom(g_list);
    if (target < 0) target = 0;
    if (max_scroll >= 0 && target > max_scroll) target = max_scroll;

    stop_scroll_anim();
    if (!animate || abs((int)(target - cur)) < 2) {
        lv_obj_scroll_to_y(g_list, target, LV_ANIM_OFF);
        return;
    }

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_list);
    lv_anim_set_exec_cb(&a, anim_scroll_y_cb);
    lv_anim_set_values(&a, cur, target);
    lv_anim_set_time(&a, SP_ANIM_SHEET_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void on_back_click(lv_event_t *e) { (void)e; ui_close_lyrics(); }
static void on_play_click(lv_event_t *e) { (void)e; ui_toggle_play_pause(); }

static void on_lyrics_gesture(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_RIGHT) {
#if !UI_SCREEN_ANIM
        lv_indev_wait_release(indev);
        ui_close_lyrics();
#endif
    }
}

static void on_list_scroll_begin(lv_event_t *e)
{
    (void)e;
    if (lv_indev_get_act() != NULL) {
        stop_scroll_anim();
        g_manual_paused = true;
        g_manual_pause_at = lv_tick_get();
    }
}

static void on_line_click(lv_event_t *e)
{
    size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
    if (!g_row_times || idx >= g_row_count) return;
    uint32_t target_ms = g_row_times[idx];
    g_manual_paused = false;
    g_seek_holding = true;
    g_seek_hold_at = lv_tick_get();
    g_seek_hold_ms = target_ms;
    ui_seek_to_ms(target_ms);
    screen_lyrics_update(target_ms, true);
}

void screen_lyrics_set_track(const sp_track *track, const sp_lyrics *lrc)
{
    if (!g_scr) return;
    g_manual_paused = false;
    g_seek_holding = false;
    g_snap_next_scroll = true;

    if (track) {
        char stem[SPOTIPLAY_MAX_TEXT];
        lv_obj_set_style_text_font(g_title_lbl, theme_font_body(), 0);
        lv_label_set_text(g_title_lbl, library_track_title(track, stem, sizeof(stem)));
        const lv_img_dsc_t *bg = track->cover_hash[0]
                                     ? img_cache_get(track->cover_hash, SP_IMG_BG360)
                                     : NULL;
        if (bg) {
            lv_img_set_src(g_bg_img, bg);
            lv_obj_clear_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_set_style_text_font(g_title_lbl, theme_font_dot_15(), 0);
        lv_label_set_text(g_title_lbl, "LYRICS");
        lv_obj_add_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
    }

    free_rows();
    if (!lrc || lrc->count == 0) {
        lv_obj_add_flag(g_list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(g_empty_lbl, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    size_t n = lrc->count > LRC_MAX_UI_LINES ? LRC_MAX_UI_LINES : lrc->count;
    g_row_objs = calloc(n, sizeof(*g_row_objs));
    g_row_lbls = calloc(n, sizeof(*g_row_lbls));
    g_row_times = calloc(n, sizeof(*g_row_times));
    if (!g_row_objs || !g_row_lbls || !g_row_times) {
        free_rows();
        lv_obj_add_flag(g_list, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(g_empty_lbl, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    lv_obj_add_flag(g_empty_lbl, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_list, LV_OBJ_FLAG_HIDDEN);
    g_row_count = n;

    for (size_t i = 0; i < n; ++i) {
        g_row_times[i] = lrc->lines[i].time_ms;
        lv_obj_t *row = lv_obj_create(g_list);
        lv_obj_set_size(row, LRC_LIST_W, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_pad_hor(row, 0, 0);
        lv_obj_set_style_pad_ver(row, 6, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ON_FOCUS);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, on_line_click, LV_EVENT_CLICKED, (void *)(uintptr_t)i);

        lv_obj_t *lbl = lv_label_create(row);
        lv_obj_set_width(lbl, LRC_LIST_W);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_clear_flag(lbl, LV_OBJ_FLAG_CLICKABLE);
        lv_label_set_text(lbl, (lrc->lines[i].text && lrc->lines[i].text[0])
                                   ? lrc->lines[i].text : ". . .");
        lv_obj_center(lbl);

        g_row_objs[i] = row;
        g_row_lbls[i] = lbl;
        apply_row_style(i, -1);
    }
    lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);
    g_active_idx = -1;
}

void screen_lyrics_update(uint32_t pos_ms, bool playing)
{
    if (!g_scr) return;
    if (g_play_img && (!g_has_shown_playing || g_shown_playing != playing)) {
        g_has_shown_playing = true;
        g_shown_playing = playing;
        lv_img_set_src(g_play_img, playing ? &sp_icon_pause : &sp_icon_play);
    }
    if (g_row_count == 0) return;
    if (g_manual_paused && lv_tick_elaps(g_manual_pause_at) >= LRC_MANUAL_PAUSE)
        g_manual_paused = false;
    if (g_seek_holding && lv_tick_elaps(g_seek_hold_at) >= LRC_SEEK_HOLD_MS)
        g_seek_holding = false;

    int active = find_row_active(g_seek_holding ? g_seek_hold_ms : pos_ms);
    if (active != g_active_idx) {
        int prev = g_active_idx;
        g_active_idx = active;
        if (prev >= 0 && (size_t)prev < g_row_count)
            apply_row_style((size_t)prev, active);
        if (active >= 0 && (size_t)active < g_row_count)
            apply_row_style((size_t)active, active);
        if (!g_manual_paused) {
            scroll_to_row(active, !g_snap_next_scroll);
            g_snap_next_scroll = false;
        }
    } else if (g_snap_next_scroll && !g_manual_paused) {
        scroll_to_row(active, false);
        g_snap_next_scroll = false;
    }
}

lv_obj_t *screen_lyrics_create(void)
{
    g_scr = lv_obj_create(NULL);
    theme_style_screen(g_scr);
    lv_obj_add_event_cb(g_scr, on_lyrics_gesture, LV_EVENT_GESTURE, NULL);

    /* Pre-dimmed cover background (no extra runtime scrim per lvgl.md). */
    g_bg_img = lv_img_create(g_scr);
    lv_obj_set_size(g_bg_img, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_center(g_bg_img);
    lv_obj_clear_flag(g_bg_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);

    g_list = lv_obj_create(g_scr);
    lv_obj_set_size(g_list, LRC_LIST_W, LRC_LIST_H);
    lv_obj_set_pos(g_list, (SPOTIPLAY_SCREEN_SIZE - LRC_LIST_W) / 2, LRC_TOP_Y);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_set_style_pad_top(g_list, LRC_PAD_TOP, 0);
    lv_obj_set_style_pad_bottom(g_list, LRC_PAD_BOTTOM, 0);
    lv_obj_set_style_pad_row(g_list, 10, 0);
    lv_obj_set_flex_flow(g_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_list, on_list_scroll_begin, LV_EVENT_SCROLL_BEGIN, NULL);

    g_empty_lbl = lv_label_create(g_scr);
    lv_obj_set_width(g_empty_lbl, 260);
    lv_obj_set_style_text_align(g_empty_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_empty_lbl, theme_font_body(), 0);
    lv_obj_set_style_text_color(g_empty_lbl, SP_COL_MUTED, 0);
    lv_label_set_text(g_empty_lbl, "No synced lyrics found");
    lv_obj_align(g_empty_lbl, LV_ALIGN_CENTER, 0, 0);

    /* Top bar: Back (98,30) transparent over cover, track title at y=42. */
    (void)theme_make_back_btn(g_scr, true, on_back_click, NULL);
    g_title_lbl = lv_label_create(g_scr);
    lv_obj_set_size(g_title_lbl, 114, 22);
    lv_label_set_long_mode(g_title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(g_title_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_title_lbl, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(g_title_lbl, SP_COL_TEXT, 0);
    lv_label_set_text(g_title_lbl, "LYRICS");
    lv_obj_set_pos(g_title_lbl, 148, 42);

    /* White Play/Pause 48x48 at (156, 286). */
    lv_obj_t *play = theme_make_primary_img_btn(g_scr, &sp_icon_play, 48, on_play_click, NULL);
    lv_obj_set_pos(play, 156, 286);
    g_play_img = lv_obj_get_child(play, 0);

    lv_obj_add_flag(g_list, LV_OBJ_FLAG_HIDDEN);
    return g_scr;
}

lv_obj_t *screen_lyrics_obj(void) { return g_scr; }
void screen_lyrics_destroy(void) { free_rows(); }
