#include "ui.h"
#include "core/library.h"
#include "platform/img_cache.h"
#include "ui/icons.h"
#include "ui/theme.h"

#include <stdio.h>
#include <stdlib.h>

#define SEEK_HOLD_MS 600U

static lv_obj_t *g_scr;
static lv_obj_t *g_bg_img;
static lv_obj_t *g_arc;
static lv_obj_t *g_elapsed_lbl;
static lv_obj_t *g_rem_lbl;
static lv_obj_t *g_title_lbl;
static lv_obj_t *g_artist_lbl;
static lv_obj_t *g_play_img;
static lv_obj_t *g_heart_img;
static lv_obj_t *g_more_sheet;
static lv_obj_t *g_shuffle_lbl;
static lv_obj_t *g_repeat_lbl;

static bool g_arc_dragging;
static bool g_arc_committed;
static lv_point_t g_arc_press_pt;
static int32_t g_arc_pre_val;
static uint32_t g_arc_pre_pos_ms;
static uint32_t g_last_pos_ms;
static bool g_q_was_pressed;
static bool g_q_candidate;
static lv_point_t g_q_start_pt;
static bool g_seek_holding;
static uint32_t g_seek_hold_at;
static uint32_t g_seek_hold_ms;
static uint32_t g_duration_ms;
static uint32_t g_rate_hz;
static uint32_t g_shown_id_lo;
static uint32_t g_shown_id_hi;
static bool g_has_shown_track;
static bool g_shown_liked;
static bool g_has_shown_liked;
static bool g_shown_playing;
static bool g_has_shown_playing;
static lv_point_t g_sheet_pt;
static bool g_sheet_drag;

static void format_mmss(uint32_t ms, char *out, size_t out_size)
{
    uint32_t sec = ms / 1000U;
    snprintf(out, out_size, "%u:%02u", sec / 60U, sec % 60U);
}

static void update_time_labels(uint32_t pos_ms, uint32_t dur_ms, uint32_t rate_hz)
{
    char el[16], rem[16], line[64];
    format_mmss(pos_ms, el, sizeof(el));
    lv_label_set_text(g_elapsed_lbl, el);

    uint32_t rem_ms = dur_ms > pos_ms ? (dur_ms - pos_ms) : 0U;
    format_mmss(rem_ms, rem, sizeof(rem));
    if (rate_hz > 0) {
        uint32_t khz_whole = rate_hz / 1000U;
        uint32_t khz_frac = (rate_hz % 1000U) / 100U;
        if (khz_frac > 0)
            snprintf(line, sizeof(line), "-%s \xC2\xB7 %u.%uK", rem, khz_whole, khz_frac);
        else
            snprintf(line, sizeof(line), "-%s \xC2\xB7 %uK", rem, khz_whole);
    } else {
        snprintf(line, sizeof(line), "-%s", rem);
    }
    lv_label_set_text(g_rem_lbl, line);
}

static void hide_more_sheet(void)
{
    if (g_more_sheet)
        lv_obj_add_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void on_sheet_drag(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    if (code == LV_EVENT_PRESSED) {
        g_sheet_pt = pt;
        g_sheet_drag = true;
    } else if (code == LV_EVENT_RELEASED && g_sheet_drag) {
        g_sheet_drag = false;
        if ((pt.y - g_sheet_pt.y) >= 48 || (pt.x - g_sheet_pt.x) >= 56)
            hide_more_sheet();
    }
}

static void on_more_click(lv_event_t *e)
{
    (void)e;
    if (!g_more_sheet)
        return;
    if (lv_obj_has_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_clear_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_more_sheet);
        theme_anim_y_from(g_more_sheet, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
    } else {
        hide_more_sheet();
    }
}

static void on_heart_click(lv_event_t *e)
{
    (void)e;
    const sp_track *t = ui_get_current_track();
    if (t) ui_toggle_like(t);
}

static void on_lyrics_click(lv_event_t *e) { (void)e; hide_more_sheet(); ui_open_lyrics(); }
static void on_shuffle_click(lv_event_t *e) { (void)e; ui_toggle_shuffle(); }
static void on_repeat_click(lv_event_t *e) { (void)e; ui_cycle_repeat(); }
static void on_queue_click(lv_event_t *e) { (void)e; hide_more_sheet(); ui_open_queue(); }
static void on_close_more(lv_event_t *e) { (void)e; hide_more_sheet(); }
static void on_add_to_pl_click(lv_event_t *e)
{
    (void)e;
    hide_more_sheet();
    const sp_track *t = ui_get_current_track();
    if (t) ui_prompt_add_to_playlist(t);
}

static void on_back_click(lv_event_t *e) { (void)e; hide_more_sheet(); ui_close_now_playing(); }
static void on_vinyl_click(lv_event_t *e) { (void)e; hide_more_sheet(); ui_open_vinyl(); }
static void on_prev_click(lv_event_t *e) { (void)e; ui_prev_track(); }
static void on_play_click(lv_event_t *e) { (void)e; ui_toggle_play_pause(); }
static void on_next_click(lv_event_t *e) { (void)e; ui_next_track(); }

static void on_arc_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (quick_settings_is_open()) {
        if (g_arc_dragging) {
            g_arc_dragging = false;
            g_arc_committed = false;
            lv_arc_set_value(g_arc, g_arc_pre_val);
            update_time_labels(g_arc_pre_pos_ms, g_duration_ms, g_rate_hz);
        }
        return;
    }
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t pt = { 0, 0 };
    if (indev)
        lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED) {
        g_arc_dragging = true;
        g_arc_press_pt = pt;
        g_arc_pre_val = lv_arc_get_value(g_arc);
        g_arc_pre_pos_ms = g_last_pos_ms;
        /* Top QS zone (y < 64) and bottom Queue swipe zone (y >= 260): require horizontal drag. */
        g_arc_committed = (pt.y >= 64 && pt.y < 260);
    } else if (code == LV_EVENT_VALUE_CHANGED && g_arc_dragging) {
        if (!g_arc_committed) {
            int dx = abs(pt.x - g_arc_press_pt.x);
            int dy = abs(pt.y - g_arc_press_pt.y);
            if (dx >= 14 && dx > dy) {
                g_arc_committed = true;
            } else {
                lv_arc_set_value(g_arc, g_arc_pre_val);
                return;
            }
        }
        if (g_duration_ms > 0) {
            int32_t v = lv_arc_get_value(g_arc);
            uint32_t target_ms = (uint32_t)(((uint64_t)v * g_duration_ms) / 1000ULL);
            update_time_labels(target_ms, g_duration_ms, g_rate_hz);
        }
    } else if (code == LV_EVENT_RELEASED && g_arc_dragging) {
        bool did_commit = g_arc_committed;
        g_arc_dragging = false;
        g_arc_committed = false;
        if (did_commit && g_duration_ms > 0) {
            int32_t v = lv_arc_get_value(g_arc);
            uint32_t target_ms = (uint32_t)(((uint64_t)v * g_duration_ms) / 1000ULL);
            g_seek_holding = true;
            g_seek_hold_at = lv_tick_get();
            g_seek_hold_ms = target_ms;
            ui_seek_to_ms(target_ms);
        } else {
            lv_arc_set_value(g_arc, g_arc_pre_val);
            update_time_labels(g_arc_pre_pos_ms, g_duration_ms, g_rate_hz);
        }
    } else if (code == LV_EVENT_PRESS_LOST) {
        /* Quick Settings pull-down stole touch: revert knob and labels immediately. */
        g_arc_dragging = false;
        g_arc_committed = false;
        lv_arc_set_value(g_arc, g_arc_pre_val);
        update_time_labels(g_arc_pre_pos_ms, g_duration_ms, g_rate_hz);
    }
}

/* C3: NO swipe to skip, NO swipe down to close. Swipe right = back, swipe up = Queue. */
static void on_scr_gesture(lv_event_t *e)
{
    (void)e;
    if (g_arc_dragging || (g_more_sheet && !lv_obj_has_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN)))
        return;
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev)
        return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_RIGHT) {
#if !UI_SCREEN_ANIM
        lv_indev_wait_release(indev);
        ui_close_now_playing();
#endif
    } else if (dir == LV_DIR_TOP) {
        lv_indev_wait_release(indev);
        ui_open_queue();
    }
}

static void build_more_sheet(lv_obj_t *parent)
{
    g_more_sheet = lv_obj_create(parent);
    lv_obj_set_size(g_more_sheet, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_more_sheet, 0, 0);
    lv_obj_set_style_bg_color(g_more_sheet, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_more_sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_more_sheet, 0, 0);
    lv_obj_set_style_pad_all(g_more_sheet, 0, 0);
    lv_obj_clear_flag(g_more_sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_more_sheet, on_sheet_drag, LV_EVENT_ALL, NULL);

    lv_obj_t *title = lv_label_create(g_more_sheet);
    lv_obj_set_style_text_font(title, theme_font_body(), 0);
    lv_obj_set_style_text_color(title, SP_COL_TEXT, 0);
    lv_label_set_text(title, "Options");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 32);

    lv_obj_t *list = lv_obj_create(g_more_sheet);
    lv_obj_set_size(list, 300, 240);
    lv_obj_set_pos(list, 30, 62);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 0, 0);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *shuf = theme_make_styled_pill(list, "Shuffle: Off", 276, 48, SP_PILL_SURFACE,
                                            on_shuffle_click, NULL);
    g_shuffle_lbl = lv_obj_get_child(shuf, 0);

    lv_obj_t *rep = theme_make_styled_pill(list, "Repeat: Off", 296, 48, SP_PILL_SURFACE,
                                           on_repeat_click, NULL);
    g_repeat_lbl = lv_obj_get_child(rep, 0);

    (void)theme_make_styled_pill(list, "Add to playlist", 296, 48, SP_PILL_SURFACE,
                                 on_add_to_pl_click, NULL);
    (void)theme_make_styled_pill(list, "Queue", 276, 48, SP_PILL_SURFACE,
                                 on_queue_click, NULL);
    (void)theme_make_styled_pill(list, "Close", 220, 48, SP_PILL_SURFACE,
                                 on_close_more, NULL);

    (void)theme_make_sheet_handle(g_more_sheet, SP_HANDLE_Y, on_close_more, NULL);
    lv_obj_add_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t *screen_nowplaying_create(void)
{
    g_scr = lv_obj_create(NULL);
    theme_style_screen(g_scr);
    lv_obj_add_event_cb(g_scr, on_scr_gesture, LV_EVENT_GESTURE, NULL);

    /* Full-round pre-dimmed cover background (instant cut on track change). */
    g_bg_img = lv_img_create(g_scr);
    lv_obj_set_size(g_bg_img, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_center(g_bg_img);
    lv_obj_clear_flag(g_bg_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);

    /* Progress ring placed behind buttons so Back and bottom controls always win taps. */
    g_arc = lv_arc_create(g_scr);
    lv_obj_set_size(g_arc, 344, 344);
    lv_obj_center(g_arc);
    lv_arc_set_rotation(g_arc, 270);
    lv_arc_set_bg_angles(g_arc, 0, 360);
    lv_arc_set_range(g_arc, 0, 1000);
    lv_arc_set_value(g_arc, 0);
    lv_arc_set_mode(g_arc, LV_ARC_MODE_NORMAL);
    lv_obj_set_style_arc_width(g_arc, 2, LV_PART_MAIN);
    lv_obj_set_style_arc_color(g_arc, SP_COL_LINE_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(g_arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_arc, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_arc, SP_COL_RED, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g_arc, true, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_arc, SP_COL_TEXT, LV_PART_KNOB);
    lv_obj_set_style_pad_all(g_arc, 5, LV_PART_KNOB);
    lv_obj_set_ext_click_area(g_arc, 4);
    lv_obj_add_event_cb(g_arc, on_arc_event, LV_EVENT_ALL, NULL);

    /* Transparent Back (98,30) and Vinyl (218,30) matching bottom Like/Lyrics icons. */
    (void)theme_make_back_btn(g_scr, true, on_back_click, NULL);
    (void)theme_make_right_btn(g_scr, &sp_icon_album, true, on_vinyl_click, NULL);

    /* Elapsed dot_30 at y=72, remaining·rate dot_15 at y=102 (clears Back button & colon cleanly). */
    g_elapsed_lbl = lv_label_create(g_scr);
    lv_obj_set_width(g_elapsed_lbl, 200);
    lv_obj_set_style_text_align(g_elapsed_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_elapsed_lbl, theme_font_dot_30(), 0);
    lv_obj_set_style_text_color(g_elapsed_lbl, SP_COL_TEXT, 0);
    lv_label_set_text(g_elapsed_lbl, "0:00");
    lv_obj_set_pos(g_elapsed_lbl, 80, 72);

    g_rem_lbl = lv_label_create(g_scr);
    lv_obj_set_width(g_rem_lbl, 240);
    lv_obj_set_style_text_align(g_rem_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_rem_lbl, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(g_rem_lbl, SP_COL_TEXT_2, 0);
    lv_label_set_text(g_rem_lbl, "-0:00");
    lv_obj_set_pos(g_rem_lbl, 60, 102);

    /* Title (40,124,280 one line ellipsis), Artist (50,154,260). */
    g_title_lbl = lv_label_create(g_scr);
    lv_obj_set_width(g_title_lbl, 280);
    lv_label_set_long_mode(g_title_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(g_title_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_title_lbl, theme_font_large(), 0);
    lv_obj_set_style_text_color(g_title_lbl, SP_COL_TEXT, 0);
    lv_label_set_text(g_title_lbl, "Not Playing");
    lv_obj_set_pos(g_title_lbl, 40, 124);

    g_artist_lbl = lv_label_create(g_scr);
    lv_obj_set_width(g_artist_lbl, 260);
    lv_label_set_long_mode(g_artist_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(g_artist_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_artist_lbl, theme_font_body(), 0);
    lv_obj_set_style_text_color(g_artist_lbl, SP_COL_TEXT_COVER, 0);
    lv_label_set_text(g_artist_lbl, "");
    lv_obj_set_pos(g_artist_lbl, 50, 154);

    /* Transport: Previous (62,192,60), white Play/Pause (142,184,76), Next (238,192,60). */
    lv_obj_t *prev = theme_make_icon_img_btn(g_scr, &sp_icon_prev, 60, true, on_prev_click, NULL);
    lv_obj_set_pos(prev, 62, 192);

    lv_obj_t *play = theme_make_primary_img_btn(g_scr, &sp_icon_play, 76, on_play_click, NULL);
    lv_obj_set_pos(play, 142, 184);
    g_play_img = lv_obj_get_child(play, 0);

    lv_obj_t *next = theme_make_icon_img_btn(g_scr, &sp_icon_next, 60, true, on_next_click, NULL);
    lv_obj_set_pos(next, 238, 192);

    /* Bottom row: Like (102,276,44), Lyrics (158,276,44), More (214,276,44). */
    lv_obj_t *heart = theme_make_icon_img_btn(g_scr, &sp_icon_heart_outline, 44, true,
                                              on_heart_click, NULL);
    lv_obj_set_pos(heart, 102, 276);
    g_heart_img = lv_obj_get_child(heart, 0);

    lv_obj_t *lrc = theme_make_icon_img_btn(g_scr, &sp_icon_lyrics, 44, true,
                                            on_lyrics_click, NULL);
    lv_obj_set_pos(lrc, 158, 276);

    lv_obj_t *more = theme_make_icon_img_btn(g_scr, &sp_icon_dots, 44, true,
                                             on_more_click, NULL);
    lv_obj_set_pos(more, 214, 276);

    build_more_sheet(g_scr);
    return g_scr;
}

lv_obj_t *screen_nowplaying_obj(void) { return g_scr; }
bool screen_nowplaying_is_arc_dragging(void) { return g_arc_dragging; }
bool screen_nowplaying_is_sheet_open(void)
{
    return g_more_sheet && !lv_obj_has_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN);
}

bool screen_nowplaying_blocks_qs(lv_coord_t x, lv_coord_t y)
{
    (void)x;
    (void)y;
    /* Do NOT block on g_arc_dragging: LVGL fires arc PRESSED before quick_settings_poll()
     * sees the touch start! Only block while the Options sheet is open. */
    return screen_nowplaying_is_sheet_open();
}

void screen_nowplaying_poll(void)
{
    if (!g_scr || lv_scr_act() != g_scr || quick_settings_is_open() ||
        screen_nowplaying_is_sheet_open()) {
        g_q_candidate = false;
        g_q_was_pressed = false;
        return;
    }

    lv_indev_t *indev = lv_indev_get_next(NULL);
    while (indev && indev->driver && indev->driver->type != LV_INDEV_TYPE_POINTER)
        indev = lv_indev_get_next(indev);
    if (!indev)
        return;

    bool pressed = (indev->proc.state == LV_INDEV_STATE_PRESSED);
    lv_point_t pt = indev->proc.types.pointer.act_point;

    if (!g_q_was_pressed && pressed && pt.y >= 260) {
        g_q_candidate = true;
        g_q_start_pt = pt;
    } else if (g_q_candidate) {
        if (!pressed) {
            g_q_candidate = false;
        } else {
            int dx = pt.x - g_q_start_pt.x;
            int dy = pt.y - g_q_start_pt.y;
            if (dy <= -20 && (-dy) * 10 > abs(dx) * 14) {
                /* Vertical swipe-up wins cleanly over arc seek and bottom buttons. */
                g_q_candidate = false;
                g_arc_dragging = false;
                g_arc_committed = false;
                lv_arc_set_value(g_arc, g_arc_pre_val);
                update_time_labels(g_arc_pre_pos_ms, g_duration_ms, g_rate_hz);
                lv_indev_reset(indev, NULL);
                indev->proc.types.pointer.gesture_sent = 1;
                lv_indev_wait_release(indev);
                ui_open_queue();
            } else if (abs(dx) >= 14 || dy >= 20) {
                g_q_candidate = false;
            }
        }
    }
    g_q_was_pressed = pressed;
}

void screen_nowplaying_notify_skip(int dir)
{
    (void)dir; /* Instant cut on track change per motion.md. */
}

void screen_nowplaying_update(const sp_track *track, const sp_audio_snapshot *snap,
                              bool shuffle, sp_repeat_mode repeat)
{
    if (!g_scr)
        return;

    if (track) {
        uint32_t lo = (uint32_t)(track->id & 0xFFFFFFFFU);
        uint32_t hi = (uint32_t)(track->id >> 32);
        if (!g_has_shown_track || g_shown_id_lo != lo || g_shown_id_hi != hi) {
            g_has_shown_track = true;
            g_shown_id_lo = lo;
            g_shown_id_hi = hi;
            g_seek_holding = false;

            const lv_img_dsc_t *bg = track->cover_hash[0]
                                         ? img_cache_get(track->cover_hash, SP_IMG_BG360)
                                         : NULL;
            if (bg) {
                lv_img_set_src(g_bg_img, bg);
                lv_obj_clear_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
            }

            char stem[SPOTIPLAY_MAX_TEXT];
            lv_label_set_text(g_title_lbl, library_track_title(track, stem, sizeof(stem)));
            lv_label_set_text(g_artist_lbl, library_track_artist(track));
        }
    }

    if (snap) {
        g_duration_ms = snap->duration_ms > 0 ? snap->duration_ms
                                              : (track ? track->duration_ms : 0);
        g_rate_hz = snap->sample_rate;
        if (g_seek_holding && lv_tick_elaps(g_seek_hold_at) >= SEEK_HOLD_MS)
            g_seek_holding = false;

        if (!g_arc_dragging || !g_arc_committed) {
            uint32_t shown_pos = g_seek_holding ? g_seek_hold_ms : snap->position_ms;
            g_last_pos_ms = shown_pos;
            int32_t val = 0;
            if (g_duration_ms > 0) {
                val = (int32_t)(((uint64_t)shown_pos * 1000ULL) / g_duration_ms);
                if (val > 1000) val = 1000;
            }
            lv_arc_set_value(g_arc, val);
            update_time_labels(shown_pos, g_duration_ms, g_rate_hz);
        }

        bool playing = (snap->state == SP_AUDIO_PLAYING);
        if (!g_has_shown_playing || g_shown_playing != playing) {
            g_has_shown_playing = true;
            g_shown_playing = playing;
            lv_img_set_src(g_play_img, playing ? &sp_icon_pause : &sp_icon_play);
        }
    }

    if (g_heart_img) {
        bool liked = (track && ui_is_track_liked(track->id));
        if (!g_has_shown_liked || g_shown_liked != liked) {
            g_has_shown_liked = true;
            g_shown_liked = liked;
            lv_img_set_src(g_heart_img, liked ? &sp_icon_heart_filled : &sp_icon_heart_outline);
            lv_obj_set_style_img_recolor(g_heart_img, liked ? SP_COL_RED : SP_COL_TEXT, 0);
        }
    }

    if (g_shuffle_lbl)
        lv_label_set_text(g_shuffle_lbl, shuffle ? "Shuffle: On" : "Shuffle: Off");
    if (g_repeat_lbl) {
        const char *rt = repeat == SP_REPEAT_ONE ? "Repeat: One"
                         : repeat == SP_REPEAT_ALL ? "Repeat: All"
                                                   : "Repeat: Off";
        lv_label_set_text(g_repeat_lbl, rt);
    }
}
