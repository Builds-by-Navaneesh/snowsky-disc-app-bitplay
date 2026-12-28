#include "ui.h"
#include "core/library.h"
#include "core/playlist.h"
#include "platform/img_cache.h"
#include "ui/icons.h"
#include "ui/theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* Full-screen virtualized row list with smooth gradual center focus emphasis. */
#define POOL_SIZE         7
#define ROW_H_MIN        56
#define ROW_H_MAX        74
#define ROW_W_MIN       264
#define ROW_W_MAX       312
#define ROW_H            60
#define ROW_PITCH        70
#define LIST_TOP_Y        0
#define LIST_H          360
#define VIEW_CENTER_Y   180

#define SCREEN_CX       180.0f
#define SCREEN_CY       180.0f
#define WHEEL_INNER_R   136.0f
#define WHEEL_LOCK_RAD    0.08f
#define SWIPE_Q_START    16
#define SWIPE_Q_COMMIT   48
#define SWIPE_Q_MAX      68
#define SP_PI_F           3.14159265f

#define EDIT_ROW_H       52
#define EDIT_PITCH       58

typedef struct {
    lv_obj_t *row;
    lv_obj_t *img;
    lv_obj_t *title;
    lv_obj_t *artist;
    lv_obj_t *play_dot;
    int bound_pos;
    uint64_t bound_id;
} pool_slot;

static lv_obj_t *g_scr;
static lv_obj_t *g_wheel_bg;
static lv_obj_t *g_wheel_dots;
static lv_obj_t *g_wheel_pill;
static lv_obj_t *g_wheel_lbl;
static lv_obj_t *g_swipe_badge;
static lv_obj_t *g_viewport;
static lv_obj_t *g_scroller;
static lv_obj_t *g_spacer;
static lv_obj_t *g_empty_lbl;
static lv_obj_t *g_title_lbl;
static lv_obj_t *g_more_btn;
static lv_obj_t *g_more_img;

static lv_obj_t *g_more_sheet;
static lv_obj_t *g_more_edit_btn;
static lv_obj_t *g_more_add_btn;
static lv_obj_t *g_track_sheet;
static lv_obj_t *g_track_sheet_title;
static lv_obj_t *g_track_remove_btn;

static lv_obj_t *g_edit_list;
static lv_obj_t **g_edit_rows;
static size_t g_edit_row_count;
static int g_drag_from = -1;
static int g_drag_to = -1;
static lv_coord_t g_drag_start_y;
static lv_coord_t g_drag_row_orig_y;

static pool_slot g_slots[POOL_SIZE];
static uint32_t g_playlist_id = SP_PLAYLIST_ALL_ID;
static size_t g_track_count;
static int g_centered_idx = -1;
static bool g_edit_mode;
static bool g_dragging_scroll;
static bool g_long_pressed;
static bool g_has_mini;
static int g_press_pos = -1;
static lv_point_t g_press_pt;
static int g_sheet_pos = -1;
static lv_point_t g_sheet_drag_pt;
static bool g_sheet_dragging;

static bool g_wheel_candidate;
static bool g_wheel_active;
static int g_wheel_idx;
static float g_wheel_prev_angle;
static float g_wheel_accum;
static float g_wheel_scroll_y;

static bool g_swipe_q_active;
static bool g_swipe_q_done;

static void rebuild_edit_rows(void);
static void update_virtual_rows(void);

static void anim_snap_y_cb(void *obj, int32_t v)
{
    lv_obj_scroll_to_y((lv_obj_t *)obj, (lv_coord_t)v, LV_ANIM_OFF);
}

static void stop_snap_anim(void)
{
    if (g_scroller)
        lv_anim_del(g_scroller, anim_snap_y_cb);
}

static void start_snap_to_nearest(void)
{
    if (!g_scroller || g_track_count == 0)
        return;
    lv_coord_t sy = lv_obj_get_scroll_y(g_scroller);
    int target_idx = (int)lroundf((float)sy / (float)ROW_PITCH);
    if (target_idx < 0) target_idx = 0;
    if ((size_t)target_idx >= g_track_count) target_idx = (int)g_track_count - 1;
    lv_coord_t target_y = (lv_coord_t)(target_idx * ROW_PITCH);
    stop_snap_anim();
    if (abs(target_y - sy) <= 1) {
        lv_obj_scroll_to_y(g_scroller, target_y, LV_ANIM_OFF);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_scroller);
    lv_anim_set_exec_cb(&a, anim_snap_y_cb);
    lv_anim_set_values(&a, sy, target_y);
    lv_anim_set_time(&a, SP_ANIM_ROW_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static pool_slot *find_slot_for_pos(int pos)
{
    if (pos < 0)
        return NULL;
    for (int s = 0; s < POOL_SIZE; ++s) {
        if (g_slots[s].row && !lv_obj_has_flag(g_slots[s].row, LV_OBJ_FLAG_HIDDEN) &&
            g_slots[s].bound_pos == pos) {
            return &g_slots[s];
        }
    }
    return NULL;
}

static void wheel_dots_draw_cb(lv_event_t *e)
{
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_opa = LV_OPA_COVER;

    int active_step = 0;
    if (g_track_count > 1)
        active_step = (g_wheel_idx * 18) / (int)(g_track_count - 1);

    /* Right-side dotted rim arc (matching 02-songs.png). */
    for (int i = 0; i <= 18; ++i) {
        int a = -45 + i * 5;
        lv_coord_t x = (lv_coord_t)(180 + ((166 * lv_trigo_sin(a + 90)) >> LV_TRIGO_SHIFT));
        lv_coord_t y = (lv_coord_t)(180 + ((166 * lv_trigo_sin(a)) >> LV_TRIGO_SHIFT));
        lv_coord_t rad = (i == active_step) ? 4 : 2;
        lv_area_t r = { x - rad, y - rad, x + rad, y + rad };
        d.bg_color = (i == active_step) ? SP_COL_TEXT : SP_COL_DOT_OFF;
        lv_draw_rect(ctx, &d, &r);
    }
}

static void hide_wheel_hud(void)
{
    if (g_wheel_dots)
        lv_obj_add_flag(g_wheel_dots, LV_OBJ_FLAG_HIDDEN);
    if (g_wheel_pill)
        lv_obj_add_flag(g_wheel_pill, LV_OBJ_FLAG_HIDDEN);
}

static void show_wheel_hud(int idx)
{
    if (!g_wheel_dots || !g_wheel_pill || !g_wheel_lbl || g_track_count == 0)
        return;
    g_wheel_idx = idx;
    lv_label_set_text_fmt(g_wheel_lbl, "%d / %u", idx + 1, (unsigned int)g_track_count);
    lv_obj_clear_flag(g_wheel_dots, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_wheel_pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(g_wheel_dots);
    lv_obj_move_foreground(g_wheel_dots);
    lv_obj_move_foreground(g_wheel_pill);
}

static float wheel_angle(lv_point_t pt)
{
    return atan2f((float)pt.y - SCREEN_CY, (float)pt.x - SCREEN_CX);
}

static float wheel_radius(lv_point_t pt)
{
    float dx = (float)pt.x - SCREEN_CX;
    float dy = (float)pt.y - SCREEN_CY;
    return sqrtf(dx * dx + dy * dy);
}

/* C6: fast-scroll drag works on the right rim ONLY (r >= 136 && x > 180). */
static bool is_right_rim(lv_point_t pt)
{
    return pt.y >= 72 && pt.x > (SPOTIPLAY_SCREEN_SIZE / 2) &&
           wheel_radius(pt) >= WHEEL_INNER_R;
}

static void wheel_begin(lv_point_t pt)
{
    g_wheel_candidate = true;
    g_wheel_active = false;
    g_wheel_prev_angle = wheel_angle(pt);
    g_wheel_accum = 0.0f;
    g_wheel_scroll_y = g_scroller ? (float)lv_obj_get_scroll_y(g_scroller) : 0.0f;
}

static bool wheel_step(lv_point_t pt)
{
    if (!g_wheel_candidate || !g_scroller || g_track_count <= 1)
        return false;
    float ang = wheel_angle(pt);
    float da = ang - g_wheel_prev_angle;
    if (da > SP_PI_F) da -= 2.0f * SP_PI_F;
    else if (da < -SP_PI_F) da += 2.0f * SP_PI_F;
    g_wheel_prev_angle = ang;

    if (!g_wheel_active) {
        g_wheel_accum += da;
        if (fabsf(g_wheel_accum) < WHEEL_LOCK_RAD)
            return false;
        g_wheel_active = true;
        g_dragging_scroll = true;
        stop_snap_anim();
        lv_obj_clear_flag(g_scroller, LV_OBJ_FLAG_SCROLLABLE);
        da = g_wheel_accum;
    }

    float tracks_per_turn = (float)g_track_count * 0.8f;
    if (tracks_per_turn < 12.0f) tracks_per_turn = 12.0f;
    if (tracks_per_turn > 80.0f) tracks_per_turn = 80.0f;
    float px_per_rad = (tracks_per_turn * (float)ROW_PITCH) / (2.0f * SP_PI_F);
    float max_y = (float)((g_track_count - 1) * ROW_PITCH);

    g_wheel_scroll_y += da * px_per_rad;
    if (g_wheel_scroll_y < 0.0f) g_wheel_scroll_y = 0.0f;
    if (g_wheel_scroll_y > max_y) g_wheel_scroll_y = max_y;

    lv_obj_scroll_to_y(g_scroller, (lv_coord_t)lroundf(g_wheel_scroll_y), LV_ANIM_OFF);
    int idx = (int)lroundf(g_wheel_scroll_y / (float)ROW_PITCH);
    if (idx < 0) idx = 0;
    if ((size_t)idx >= g_track_count) idx = (int)g_track_count - 1;
    show_wheel_hud(idx);
    return true;
}

static void wheel_finish(void)
{
    bool was_active = g_wheel_active;
    g_wheel_candidate = false;
    g_wheel_active = false;
    if (g_scroller)
        lv_obj_add_flag(g_scroller, LV_OBJ_FLAG_SCROLLABLE);
    if (was_active) {
        hide_wheel_hud();
        start_snap_to_nearest();
    }
}

static void reset_swipe_row(int pos, bool animate)
{
    if (g_swipe_badge)
        lv_obj_add_flag(g_swipe_badge, LV_OBJ_FLAG_HIDDEN);
    pool_slot *slot = find_slot_for_pos(pos);
    if (!slot || !slot->row)
        return;
    lv_coord_t cur_x = lv_obj_get_x(slot->row);
    if (animate && cur_x != 0)
        theme_anim_x_from(slot->row, cur_x, 0, SP_ANIM_ROW_MS);
    else
        lv_obj_set_x(slot->row, 0);
}

static void hide_sheets(void)
{
    if (g_more_sheet)
        lv_obj_add_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN);
    if (g_track_sheet)
        lv_obj_add_flag(g_track_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void on_sheet_drag(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev)
        return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    if (code == LV_EVENT_PRESSED) {
        g_sheet_drag_pt = pt;
        g_sheet_dragging = true;
    } else if (code == LV_EVENT_RELEASED && g_sheet_dragging) {
        g_sheet_dragging = false;
        int dx = pt.x - g_sheet_drag_pt.x;
        int dy = pt.y - g_sheet_drag_pt.y;
        if (dy >= 48 || dx >= 56)
            hide_sheets();
    }
}

static void set_edit_mode(bool enabled)
{
    if (enabled && !SP_PLAYLIST_IS_USER(g_playlist_id)) {
        ui_show_toast("Create a playlist to edit");
        return;
    }
    g_edit_mode = enabled;
    if (g_more_img)
        lv_img_set_src(g_more_img, enabled ? &sp_icon_check : &sp_icon_dots);

    if (enabled) {
        stop_snap_anim();
        wheel_finish();
        reset_swipe_row(g_press_pos, false);
        g_swipe_q_active = false;
        lv_obj_add_flag(g_viewport, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_scroller, LV_OBJ_FLAG_HIDDEN);
        if (g_wheel_bg)
            lv_obj_add_flag(g_wheel_bg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(g_edit_list, LV_OBJ_FLAG_HIDDEN);
        rebuild_edit_rows();
    } else {
        lv_obj_add_flag(g_edit_list, LV_OBJ_FLAG_HIDDEN);
        if (g_wheel_bg)
            lv_obj_clear_flag(g_wheel_bg, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(g_viewport, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(g_scroller, LV_OBJ_FLAG_HIDDEN);
        for (int s = 0; s < POOL_SIZE; ++s)
            g_slots[s].bound_pos = -1;
        update_virtual_rows();
    }
}

static void on_back_click(lv_event_t *e)
{
    (void)e;
    hide_sheets();
    if (g_edit_mode) {
        set_edit_mode(false);
        return;
    }
    if (g_playlist_id == SP_PLAYLIST_FILTER_ID && ui_filter_is_from_browse())
        ui_back_from_filter();
    else
        ui_go_home();
}

static void on_more_click(lv_event_t *e)
{
    (void)e;
    if (g_edit_mode) {
        set_edit_mode(false);
        return;
    }
    if (!g_more_sheet)
        return;
    if (lv_obj_has_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN)) {
        bool is_user = SP_PLAYLIST_IS_USER(g_playlist_id);
        if (g_more_edit_btn) {
            if (is_user) lv_obj_clear_flag(g_more_edit_btn, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g_more_edit_btn, LV_OBJ_FLAG_HIDDEN);
        }
        if (g_more_add_btn) {
            if (is_user) lv_obj_clear_flag(g_more_add_btn, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g_more_add_btn, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_clear_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_more_sheet);
        theme_anim_y_from(g_more_sheet, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
    } else {
        hide_sheets();
    }
}

static void on_more_edit_click(lv_event_t *e) { (void)e; hide_sheets(); set_edit_mode(true); }
static void on_more_add_songs_click(lv_event_t *e)
{
    (void)e;
    hide_sheets();
    if (SP_PLAYLIST_IS_USER(g_playlist_id))
        ui_prompt_add_songs_to_playlist(g_playlist_id);
}
static void on_more_queue_click(lv_event_t *e) { (void)e; hide_sheets(); ui_open_queue(); }
static void on_sheet_close(lv_event_t *e) { (void)e; hide_sheets(); }

static void on_track_play_next(lv_event_t *e)
{
    (void)e;
    int pos = g_sheet_pos;
    hide_sheets();
    const sp_track *t = ui_playlist_resolve(g_playlist_id, (size_t)pos);
    if (t) ui_queue_play_next(t);
}

static void on_track_add_queue(lv_event_t *e)
{
    (void)e;
    int pos = g_sheet_pos;
    hide_sheets();
    const sp_track *t = ui_playlist_resolve(g_playlist_id, (size_t)pos);
    if (t) ui_queue_add(t);
}

static void on_track_add_to_pl(lv_event_t *e)
{
    (void)e;
    int pos = g_sheet_pos;
    hide_sheets();
    const sp_track *t = ui_playlist_resolve(g_playlist_id, (size_t)pos);
    if (t) ui_prompt_add_to_playlist(t);
}

static void on_track_remove(lv_event_t *e)
{
    (void)e;
    int pos = g_sheet_pos;
    hide_sheets();
    if (pos < 0)
        return;
    if (g_playlist_id == SP_PLAYLIST_LIKED_ID) {
        const sp_track *t = ui_playlist_resolve(g_playlist_id, (size_t)pos);
        if (t) ui_toggle_like(t);
        return;
    }
    if (!SP_PLAYLIST_IS_USER(g_playlist_id))
        return;
    if (playlists_remove_at(ui_get_playlists(), g_playlist_id, (size_t)pos) == 0) {
        ui_save_playlists_now();
        ui_playlists_changed(g_playlist_id, true);
        ui_show_toast("Removed");
    }
}

static void open_track_sheet(int pos)
{
    const sp_track *t = ui_playlist_resolve(g_playlist_id, (size_t)pos);
    if (!t || !g_track_sheet)
        return;
    g_sheet_pos = pos;
    char stem[SPOTIPLAY_MAX_TEXT];
    lv_label_set_text(g_track_sheet_title, library_track_title(t, stem, sizeof(stem)));
    if (g_track_remove_btn) {
        if (SP_PLAYLIST_IS_USER(g_playlist_id) || g_playlist_id == SP_PLAYLIST_LIKED_ID) {
            lv_label_set_text(lv_obj_get_child(g_track_remove_btn, 0),
                              g_playlist_id == SP_PLAYLIST_LIKED_ID ? "Unlike" : "Remove");
            lv_obj_clear_flag(g_track_remove_btn, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g_track_remove_btn, LV_OBJ_FLAG_HIDDEN);
        }
    }
    lv_obj_clear_flag(g_track_sheet, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_track_sheet);
    theme_anim_y_from(g_track_sheet, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
}

static void update_virtual_rows(void)
{
    size_t count = ui_playlist_count(g_playlist_id);
    g_track_count = count;

    if (!g_scroller || count == 0) {
        for (int s = 0; s < POOL_SIZE; ++s)
            if (g_slots[s].row)
                lv_obj_add_flag(g_slots[s].row, LV_OBJ_FLAG_HIDDEN);
        if (g_empty_lbl) {
            const char *emsg = "Empty playlist.\nTap ... to add songs.";
            if (g_playlist_id == SP_PLAYLIST_ALL_ID) emsg = "No music found";
            else if (g_playlist_id == SP_PLAYLIST_LIKED_ID) emsg = "Tap heart to save";
            else if (g_playlist_id == SP_PLAYLIST_FILTER_ID) emsg = "No matching tracks";
            lv_label_set_text(g_empty_lbl, emsg);
            lv_obj_clear_flag(g_empty_lbl, LV_OBJ_FLAG_HIDDEN);
        }
        if (g_spacer)
            lv_obj_set_height(g_spacer, LIST_H);
        return;
    }

    if (g_empty_lbl)
        lv_obj_add_flag(g_empty_lbl, LV_OBJ_FLAG_HIDDEN);
    if (g_spacer)
        lv_obj_set_height(g_spacer, LIST_H + (lv_coord_t)((count - 1) * ROW_PITCH));

    lv_coord_t sy = lv_obj_get_scroll_y(g_scroller);
    int center_idx = (sy + ROW_PITCH / 2) / ROW_PITCH;
    if (center_idx < 0) center_idx = 0;
    if ((size_t)center_idx >= count) center_idx = (int)count - 1;
    g_centered_idx = center_idx;

    const sp_track *cur_playing = ui_get_current_track();
    uint64_t cur_id = cur_playing ? cur_playing->id : 0;

    for (int s = 0; s < POOL_SIZE; ++s) {
        int d = s - (POOL_SIZE / 2);
        int pos = center_idx + d;
        pool_slot *slot = &g_slots[s];
        if (!slot->row)
            continue;
        if (pos < 0 || (size_t)pos >= count) {
            lv_obj_add_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(slot->row, LV_OBJ_FLAG_HIDDEN);

        /* Smooth gradual emphasis: center row expands taller & wider with crisp white title. */
        int32_t dist = (int32_t)pos * ROW_PITCH - sy;
        float abs_d = fabsf((float)dist);
        float norm = abs_d / (float)ROW_PITCH;
        if (norm > 1.0f) norm = 1.0f;
        float f = 1.0f - norm * norm * (3.0f - 2.0f * norm); /* Smoothstep 1.0 at center -> 0.0 at >=1 row away. */

        lv_coord_t rh = (lv_coord_t)(ROW_H_MIN + (int)(f * (float)(ROW_H_MAX - ROW_H_MIN) + 0.5f));
        lv_coord_t rw = (lv_coord_t)(ROW_W_MIN + (int)(f * (float)(ROW_W_MAX - ROW_W_MIN) + 0.5f));
        lv_coord_t rx = (lv_coord_t)((SPOTIPLAY_SCREEN_SIZE - rw) / 2);
        lv_coord_t row_y = (lv_coord_t)(VIEW_CENTER_Y + dist - (rh / 2));

        lv_obj_set_size(slot->row, rw, rh);
        lv_obj_set_style_radius(slot->row, rh / 2, 0);
        lv_obj_set_style_pad_left(slot->row, (lv_coord_t)(2 + (int)(f * 6.0f + 0.5f)), 0);
        if (!(g_swipe_q_active && pos == g_press_pos))
            lv_obj_set_x(slot->row, rx);
        lv_obj_set_y(slot->row, row_y);

        float edge_t = abs_d / 185.0f;
        if (edge_t > 1.0f) edge_t = 1.0f;
        lv_opa_t row_opa = (lv_opa_t)(255.0f - edge_t * 110.0f);
        lv_obj_set_style_opa(slot->row, row_opa, 0);

        lv_opa_t pill_opa = (lv_opa_t)(f * 255.0f);
        lv_obj_set_style_bg_color(slot->row, SP_COL_SURFACE, 0);
        lv_obj_set_style_bg_opa(slot->row, pill_opa, 0);

        bool is_sel = (f >= 0.55f);
        lv_obj_set_style_text_font(slot->title, is_sel ? theme_font_title() : theme_font_body(), 0);
        lv_obj_set_style_text_color(slot->title, is_sel ? SP_COL_TEXT : SP_COL_TEXT_2, 0);
        lv_obj_set_style_text_color(slot->artist, is_sel ? SP_COL_TEXT_2 : SP_COL_MUTED, 0);

        const sp_track *t = ui_playlist_resolve(g_playlist_id, (size_t)pos);
        uint64_t tid = t ? t->id : 0;
        if (slot->bound_pos != pos || slot->bound_id != tid) {
            slot->bound_pos = pos;
            slot->bound_id = tid;
            const lv_img_dsc_t *dsc = img_cache_get(t ? t->cover_hash : NULL, SP_IMG_56);
            if (dsc)
                lv_img_set_src(slot->img, dsc);
            char stem[SPOTIPLAY_MAX_TEXT];
            lv_label_set_text(slot->title, t ? library_track_title(t, stem, sizeof(stem))
                                             : "Missing track");
            lv_label_set_text(slot->artist, t ? library_track_artist(t) : "");
        }

        if (slot->play_dot) {
            if (cur_id != 0 && tid == cur_id)
                lv_obj_clear_flag(slot->play_dot, LV_OBJ_FLAG_HIDDEN);
            else
                lv_obj_add_flag(slot->play_dot, LV_OBJ_FLAG_HIDDEN);
        }
    }
    (void)g_has_mini;
}

static int hit_test_row_pos(lv_point_t pt)
{
    for (int s = 0; s < POOL_SIZE; ++s) {
        pool_slot *slot = &g_slots[s];
        if (!slot->row || lv_obj_has_flag(slot->row, LV_OBJ_FLAG_HIDDEN))
            continue;
        lv_area_t ra;
        lv_obj_get_coords(slot->row, &ra);
        if (pt.x >= ra.x1 && pt.x <= ra.x2 && pt.y >= ra.y1 && pt.y <= ra.y2)
            return slot->bound_pos;
    }
    return -1;
}

static void on_wheel_bg_event(lv_event_t *e)
{
    if (g_edit_mode || g_track_count <= 1)
        return;
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev)
        return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_PRESSED) {
        if (is_right_rim(pt))
            wheel_begin(pt);
    } else if (code == LV_EVENT_PRESSING) {
        (void)wheel_step(pt);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        wheel_finish();
    }
}

static void on_scroller_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t pt = { 0, 0 };
    if (indev)
        lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED) {
        stop_snap_anim();
        g_dragging_scroll = false;
        g_long_pressed = false;
        g_swipe_q_active = false;
        g_swipe_q_done = false;
        g_wheel_candidate = false;
        g_wheel_active = false;
        g_press_pt = pt;
        if (indev && is_right_rim(pt) && g_track_count > 1) {
            g_press_pos = -1;
            wheel_begin(pt);
        } else if (indev) {
            g_press_pos = hit_test_row_pos(pt);
        } else {
            g_press_pos = -1;
        }
    } else if (code == LV_EVENT_PRESSING) {
        if (g_wheel_candidate && indev) {
            if (wheel_step(pt))
                return;
        }
        if (indev && !g_wheel_active && !g_dragging_scroll && !g_long_pressed &&
            g_press_pos >= 0 && (size_t)g_press_pos < g_track_count) {
            int dx = pt.x - g_press_pt.x;
            int dy = pt.y - g_press_pt.y;
            if (!g_swipe_q_active && dx <= -SWIPE_Q_START && (-dx) * 10 > abs(dy) * 14) {
                g_swipe_q_active = true;
                stop_snap_anim();
                lv_obj_clear_flag(g_scroller, LV_OBJ_FLAG_SCROLLABLE);
            }
            if (g_swipe_q_active) {
                pool_slot *slot = find_slot_for_pos(g_press_pos);
                int shift = dx < -SWIPE_Q_MAX ? -SWIPE_Q_MAX : (dx > 0 ? 0 : dx);
                if (slot && slot->row) {
                    lv_coord_t base_x = (lv_coord_t)((SPOTIPLAY_SCREEN_SIZE - lv_obj_get_width(slot->row)) / 2);
                    lv_obj_set_x(slot->row, (lv_coord_t)(base_x + shift));
                    if (g_swipe_badge) {
                        lv_coord_t ry = lv_obj_get_y(slot->row) + (lv_obj_get_height(slot->row) - 44) / 2;
                        lv_obj_set_pos(g_swipe_badge, SPOTIPLAY_SCREEN_SIZE - 78, ry);
                        bool armed = (dx <= -SWIPE_Q_COMMIT);
                        lv_obj_set_style_bg_color(g_swipe_badge,
                                                  armed ? SP_COL_TEXT : SP_COL_SURFACE, 0);
                        lv_obj_t *ic = lv_obj_get_child(g_swipe_badge, 0);
                        if (ic)
                            lv_obj_set_style_img_recolor(ic, armed ? SP_COL_BG : SP_COL_MUTED, 0);
                        lv_obj_clear_flag(g_swipe_badge, LV_OBJ_FLAG_HIDDEN);
                    }
                }
            }
        }
    } else if (code == LV_EVENT_SCROLL_BEGIN) {
        if (lv_indev_get_act() != NULL && !g_swipe_q_active) {
            g_dragging_scroll = true;
            stop_snap_anim();
        }
    } else if (code == LV_EVENT_SCROLL) {
        update_virtual_rows();
    } else if (code == LV_EVENT_LONG_PRESSED) {
        if (!g_dragging_scroll && !g_wheel_active && !g_swipe_q_active &&
            g_press_pos >= 0 && (size_t)g_press_pos < g_track_count) {
            g_long_pressed = true;
            open_track_sheet(g_press_pos);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_wheel_candidate) {
            bool was_wheel = g_wheel_active;
            wheel_finish();
            if (was_wheel)
                return;
        }
        if (g_swipe_q_active) {
            int dx = pt.x - g_press_pt.x;
            int pos = g_press_pos;
            g_swipe_q_active = false;
            g_swipe_q_done = true;
            lv_obj_add_flag(g_scroller, LV_OBJ_FLAG_SCROLLABLE);
            reset_swipe_row(pos, true);
            if (code == LV_EVENT_RELEASED && dx <= -SWIPE_Q_COMMIT &&
                pos >= 0 && (size_t)pos < g_track_count) {
                const sp_track *t = ui_playlist_resolve(g_playlist_id, (size_t)pos);
                if (t) ui_queue_add(t);
            }
            return;
        }
    } else if (code == LV_EVENT_SCROLL_END) {
        update_virtual_rows();
        if (!g_wheel_active && !g_swipe_q_active && g_track_count > 0) {
            g_dragging_scroll = false;
            start_snap_to_nearest();
        }
    } else if (code == LV_EVENT_CLICKED) {
        if (!g_dragging_scroll && !g_long_pressed && !g_wheel_active && !g_swipe_q_done &&
            g_press_pos >= 0 && (size_t)g_press_pos < g_track_count) {
            ui_play_from_playlist(g_playlist_id, (size_t)g_press_pos);
        }
        g_swipe_q_done = false;
    }
}

/* --- Edit Mode (C2): drag handle + red remove button ONLY (no up/down arrows) --- */
static void on_edit_remove(lv_event_t *e)
{
    size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
    if (playlists_remove_at(ui_get_playlists(), g_playlist_id, idx) == 0) {
        ui_save_playlists_now();
        ui_playlists_changed(g_playlist_id, true);
    }
}

static void on_drag_handle_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev || idx >= g_edit_row_count || !g_edit_rows)
        return;

    lv_point_t pt;
    lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED) {
        g_drag_from = (int)idx;
        g_drag_to = (int)idx;
        g_drag_start_y = pt.y;
        g_drag_row_orig_y = (lv_coord_t)(idx * EDIT_PITCH + 4);
        lv_obj_clear_flag(g_edit_list, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_move_foreground(g_edit_rows[idx]);
        lv_obj_set_style_border_width(g_edit_rows[idx], 1, 0);
        lv_obj_set_style_border_color(g_edit_rows[idx], SP_COL_TEXT, 0);
    } else if (code == LV_EVENT_PRESSING && g_drag_from == (int)idx) {
        lv_coord_t dy = pt.y - g_drag_start_y;
        lv_obj_set_y(g_edit_rows[idx], g_drag_row_orig_y + dy);

        int target = g_drag_from + (int)lroundf((float)dy / (float)EDIT_PITCH);
        if (target < 0) target = 0;
        if (target >= (int)g_edit_row_count) target = (int)g_edit_row_count - 1;
        g_drag_to = target;

        for (size_t i = 0; i < g_edit_row_count; ++i) {
            if ((int)i == g_drag_from)
                continue;
            int visual = (int)i;
            if (g_drag_from < target && (int)i > g_drag_from && (int)i <= target)
                visual = (int)i - 1;
            else if (g_drag_from > target && (int)i >= target && (int)i < g_drag_from)
                visual = (int)i + 1;
            lv_obj_set_y(g_edit_rows[i], (lv_coord_t)(visual * EDIT_PITCH + 4));
        }
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && g_drag_from == (int)idx) {
        int from = g_drag_from;
        int to = g_drag_to;
        g_drag_from = -1;
        g_drag_to = -1;
        lv_obj_add_flag(g_edit_list, LV_OBJ_FLAG_SCROLLABLE);

        if (code == LV_EVENT_RELEASED && from >= 0 && to >= 0 && from != to) {
            if (playlists_move(ui_get_playlists(), g_playlist_id, (size_t)from, (size_t)to) == 0) {
                ui_save_playlists_now();
                ui_playlists_changed(g_playlist_id, true);
                return;
            }
        }
        rebuild_edit_rows();
    }
}

static void rebuild_edit_rows(void)
{
    if (!g_edit_list)
        return;
    lv_coord_t prev_sy = lv_obj_get_scroll_y(g_edit_list);
    free(g_edit_rows);
    g_edit_rows = NULL;
    g_edit_row_count = 0;
    lv_obj_clean(g_edit_list);

    size_t count = ui_playlist_count(g_playlist_id);
    if (count == 0) {
        lv_obj_t *empty = lv_label_create(g_edit_list);
        lv_obj_set_width(empty, 220);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(empty, SP_COL_MUTED, 0);
        lv_label_set_text(empty, "Playlist is empty.");
        lv_obj_center(empty);
        return;
    }

    g_edit_rows = calloc(count, sizeof(*g_edit_rows));
    if (!g_edit_rows)
        return;
    g_edit_row_count = count;

    for (size_t i = 0; i < count; ++i) {
        const sp_track *t = ui_playlist_resolve(g_playlist_id, i);
        char stem[SPOTIPLAY_MAX_TEXT];
        const char *title = t ? library_track_title(t, stem, sizeof(stem)) : "Missing track";

        lv_obj_t *row = lv_obj_create(g_edit_list);
        lv_obj_set_size(row, SP_ROW_W, EDIT_ROW_H);
        lv_obj_set_pos(row, 0, (lv_coord_t)(i * EDIT_PITCH + 4));
        lv_obj_set_style_radius(row, EDIT_ROW_H / 2, 0);
        lv_obj_set_style_bg_color(row, SP_COL_SURFACE, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *handle = lv_btn_create(row);
        lv_obj_set_size(handle, 44, 44);
        lv_obj_set_pos(handle, 4, 4);
        lv_obj_set_style_bg_opa(handle, LV_OPA_TRANSP, 0);
        lv_obj_set_style_shadow_width(handle, 0, 0);
        lv_obj_set_style_border_width(handle, 0, 0);
        lv_obj_t *hi = lv_img_create(handle);
        lv_img_set_src(hi, &sp_icon_handle);
        lv_obj_set_style_img_recolor(hi, SP_COL_MUTED, 0);
        lv_obj_set_style_img_recolor_opa(hi, LV_OPA_COVER, 0);
        lv_obj_center(hi);
        lv_obj_add_event_cb(handle, on_drag_handle_event, LV_EVENT_ALL, (void *)(uintptr_t)i);

        lv_obj_t *lbl = lv_label_create(row);
        lv_obj_set_width(lbl, 198);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(lbl, theme_font_body(), 0);
        lv_obj_set_style_text_color(lbl, SP_COL_TEXT, 0);
        lv_label_set_text(lbl, title);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 50, 0);

        lv_obj_t *rm = theme_make_icon_img_btn(row, &sp_icon_close, 44, true,
                                               on_edit_remove, (void *)(uintptr_t)i);
        lv_obj_set_pos(rm, SP_ROW_W - 48, 4);
        lv_obj_set_style_img_recolor(lv_obj_get_child(rm, 0), SP_COL_RED, 0);

        g_edit_rows[i] = row;
    }

    lv_obj_scroll_to_y(g_edit_list, prev_sy, LV_ANIM_OFF);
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
    lv_label_set_text(title, "Playlist");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 40);

    g_more_edit_btn = theme_make_styled_pill(g_more_sheet, "Edit order", 276, 52,
                                             SP_PILL_SURFACE, on_more_edit_click, NULL);
    lv_obj_set_pos(g_more_edit_btn, 42, 74);

    g_more_add_btn = theme_make_styled_pill(g_more_sheet, "Add songs", 300, 52,
                                            SP_PILL_SURFACE, on_more_add_songs_click, NULL);
    lv_obj_set_pos(g_more_add_btn, 30, 130);

    lv_obj_t *q = theme_make_styled_pill(g_more_sheet, "Queue", 300, 52,
                                         SP_PILL_SURFACE, on_more_queue_click, NULL);
    lv_obj_set_pos(q, 30, 186);

    lv_obj_t *c = theme_make_styled_pill(g_more_sheet, "Close", 248, 52,
                                         SP_PILL_SURFACE, on_sheet_close, NULL);
    lv_obj_set_pos(c, 56, 242);

    (void)theme_make_sheet_handle(g_more_sheet, SP_HANDLE_Y, on_sheet_close, NULL);
    lv_obj_add_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void build_track_sheet(lv_obj_t *parent)
{
    /* Matches 07-track-actions.png and screens.md exact coordinates. */
    g_track_sheet = lv_obj_create(parent);
    lv_obj_set_size(g_track_sheet, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_track_sheet, 0, 0);
    lv_obj_set_style_bg_color(g_track_sheet, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_track_sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_track_sheet, 0, 0);
    lv_obj_set_style_pad_all(g_track_sheet, 0, 0);
    lv_obj_clear_flag(g_track_sheet, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_track_sheet, on_sheet_drag, LV_EVENT_ALL, NULL);

    g_track_sheet_title = lv_label_create(g_track_sheet);
    lv_obj_set_width(g_track_sheet_title, 220);
    lv_label_set_long_mode(g_track_sheet_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(g_track_sheet_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_track_sheet_title, theme_font_body(), 0);
    lv_obj_set_style_text_color(g_track_sheet_title, SP_COL_TEXT, 0);
    lv_obj_align(g_track_sheet_title, LV_ALIGN_TOP_MID, 0, 40);

    lv_obj_t *b;
    b = theme_make_styled_pill(g_track_sheet, "Play next", 276, 52,
                               SP_PILL_SURFACE, on_track_play_next, NULL);
    lv_obj_set_pos(b, 42, 74);

    b = theme_make_styled_pill(g_track_sheet, "Add to queue", 300, 52,
                               SP_PILL_SURFACE, on_track_add_queue, NULL);
    lv_obj_set_pos(b, 30, 130);

    b = theme_make_styled_pill(g_track_sheet, "Add to playlist", 300, 52,
                               SP_PILL_SURFACE, on_track_add_to_pl, NULL);
    lv_obj_set_pos(b, 30, 186);

    g_track_remove_btn = theme_make_styled_pill(g_track_sheet, "Remove", 248, 52,
                                                SP_PILL_DANGER, on_track_remove, NULL);
    lv_obj_set_pos(g_track_remove_btn, 56, 242);

    (void)theme_make_sheet_handle(g_track_sheet, SP_HANDLE_Y, on_sheet_close, NULL);
    lv_obj_add_flag(g_track_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void create_pool(lv_obj_t *parent)
{
    for (int s = 0; s < POOL_SIZE; ++s) {
        pool_slot *slot = &g_slots[s];
        slot->bound_pos = -1;
        slot->bound_id = 0;

        lv_obj_t *row = lv_obj_create(parent);
        lv_obj_set_size(row, SP_ROW_W, ROW_H);
        lv_obj_set_x(row, 0);
        lv_obj_set_style_radius(row, SP_ROW_R, 0);
        lv_obj_set_style_bg_color(row, SP_COL_BG, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_pad_left(row, 2, 0);
        lv_obj_set_style_pad_right(row, 18, 0);
        lv_obj_set_style_pad_ver(row, 2, 0);
        lv_obj_set_style_pad_column(row, 10, 0);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);

        lv_obj_t *img = lv_img_create(row);
        lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *box = lv_obj_create(row);
        lv_obj_set_flex_grow(box, 1);
        lv_obj_set_height(box, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(box, 0, 0);
        lv_obj_set_style_pad_all(box, 0, 0);
        lv_obj_set_style_pad_row(box, 1, 0);
        lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *title = lv_label_create(box);
        lv_obj_set_width(title, LV_PCT(100));
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(title, theme_font_body(), 0);
        lv_obj_set_style_text_color(title, SP_COL_TEXT_2, 0);

        lv_obj_t *artist = lv_label_create(box);
        lv_obj_set_width(artist, LV_PCT(100));
        lv_label_set_long_mode(artist, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(artist, theme_font_meta(), 0);
        lv_obj_set_style_text_color(artist, SP_COL_MUTED, 0);

        lv_obj_t *dot = theme_make_dot(row, 8, SP_COL_RED);
        lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);

        slot->row = row;
        slot->img = img;
        slot->title = title;
        slot->artist = artist;
        slot->play_dot = dot;
    }
}

lv_obj_t *screen_playlist_create(const sp_library *lib)
{
    (void)lib;
    g_scr = lv_obj_create(NULL);
    theme_style_screen(g_scr);

    /* Right-rim fast-scroll capture area behind top bar. */
    g_wheel_bg = lv_obj_create(g_scr);
    lv_obj_set_size(g_wheel_bg, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_center(g_wheel_bg);
    lv_obj_set_style_bg_opa(g_wheel_bg, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_wheel_bg, 0, 0);
    lv_obj_set_style_pad_all(g_wheel_bg, 0, 0);
    lv_obj_clear_flag(g_wheel_bg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_wheel_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_wheel_bg, on_wheel_bg_event, LV_EVENT_ALL, NULL);

    /* Full-screen viewport & scroller so songs visibly scroll behind floating top/bottom buttons. */
    g_viewport = lv_obj_create(g_scr);
    lv_obj_set_size(g_viewport, SPOTIPLAY_SCREEN_SIZE, LIST_H);
    lv_obj_set_pos(g_viewport, 0, LIST_TOP_Y);
    lv_obj_set_style_bg_opa(g_viewport, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_viewport, 0, 0);
    lv_obj_set_style_pad_all(g_viewport, 0, 0);
    lv_obj_clear_flag(g_viewport, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    g_swipe_badge = lv_obj_create(g_viewport);
    lv_obj_set_size(g_swipe_badge, 44, 44);
    lv_obj_set_style_radius(g_swipe_badge, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g_swipe_badge, SP_COL_SURFACE, 0);
    lv_obj_set_style_border_width(g_swipe_badge, 0, 0);
    lv_obj_set_style_pad_all(g_swipe_badge, 0, 0);
    lv_obj_clear_flag(g_swipe_badge, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *si = lv_img_create(g_swipe_badge);
    lv_img_set_src(si, &sp_icon_plus);
    lv_obj_set_style_img_recolor(si, SP_COL_MUTED, 0);
    lv_obj_set_style_img_recolor_opa(si, LV_OPA_COVER, 0);
    lv_obj_center(si);
    lv_obj_add_flag(g_swipe_badge, LV_OBJ_FLAG_HIDDEN);

    create_pool(g_viewport);

    g_empty_lbl = lv_label_create(g_viewport);
    lv_obj_set_width(g_empty_lbl, 220);
    lv_obj_set_style_text_align(g_empty_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_empty_lbl, theme_font_body(), 0);
    lv_obj_set_style_text_color(g_empty_lbl, SP_COL_MUTED, 0);
    lv_obj_align(g_empty_lbl, LV_ALIGN_CENTER, 0, 0);

    g_scroller = lv_obj_create(g_scr);
    lv_obj_set_size(g_scroller, SPOTIPLAY_SCREEN_SIZE, LIST_H);
    lv_obj_set_pos(g_scroller, 0, LIST_TOP_Y);
    lv_obj_set_style_bg_opa(g_scroller, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_scroller, 0, 0);
    lv_obj_set_style_pad_all(g_scroller, 0, 0);
    lv_obj_set_scroll_dir(g_scroller, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(g_scroller, LV_SCROLL_SNAP_NONE);
    lv_obj_set_scrollbar_mode(g_scroller, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_scroller, LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_GESTURE_BUBBLE);

    g_spacer = lv_obj_create(g_scroller);
    lv_obj_set_width(g_spacer, 1);
    lv_obj_set_pos(g_spacer, 0, 0);
    lv_obj_set_style_bg_opa(g_spacer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_spacer, 0, 0);
    lv_obj_clear_flag(g_spacer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_scroller, on_scroller_event, LV_EVENT_ALL, NULL);

    /* Floating top bar above the full-screen song list. */
    (void)theme_make_back_btn(g_scr, false, on_back_click, NULL);
    g_title_lbl = theme_make_heading(g_scr, "SONGS", true);
    lv_obj_set_style_bg_color(g_title_lbl, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_title_lbl, LV_OPA_80, 0);
    lv_obj_set_style_radius(g_title_lbl, 12, 0);
    lv_obj_set_style_pad_hor(g_title_lbl, 6, 0);
    lv_obj_set_style_pad_ver(g_title_lbl, 4, 0);
    lv_obj_set_pos(g_title_lbl, (SPOTIPLAY_SCREEN_SIZE - 72) / 2, SP_HEADING_Y - 4);
    g_more_btn = theme_make_right_btn(g_scr, &sp_icon_dots, false, on_more_click, NULL);
    g_more_img = lv_obj_get_child(g_more_btn, 0);

    g_edit_list = lv_obj_create(g_scr);
    lv_obj_set_size(g_edit_list, SP_ROW_W, 276 - 16);
    lv_obj_set_pos(g_edit_list, SP_ROW_X, 84 + 4);
    lv_obj_set_style_bg_opa(g_edit_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_edit_list, 0, 0);
    lv_obj_set_style_pad_all(g_edit_list, 0, 0);
    lv_obj_set_style_pad_bottom(g_edit_list, 56, 0);
    lv_obj_set_scroll_dir(g_edit_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_edit_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_edit_list, LV_OBJ_FLAG_HIDDEN);

    build_more_sheet(g_scr);
    build_track_sheet(g_scr);

    /* Dotted rim arc + N / M pill shown only during right-rim fast-scroll. */
    g_wheel_dots = lv_obj_create(g_scr);
    lv_obj_set_size(g_wheel_dots, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_wheel_dots, 0, 0);
    lv_obj_set_style_bg_opa(g_wheel_dots, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_wheel_dots, 0, 0);
    lv_obj_clear_flag(g_wheel_dots, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_wheel_dots, wheel_dots_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_flag(g_wheel_dots, LV_OBJ_FLAG_HIDDEN);

    g_wheel_pill = lv_obj_create(g_scr);
    lv_obj_set_size(g_wheel_pill, LV_SIZE_CONTENT, 32);
    lv_obj_align(g_wheel_pill, LV_ALIGN_TOP_MID, 0, 88);
    lv_obj_set_style_radius(g_wheel_pill, 16, 0);
    lv_obj_set_style_bg_color(g_wheel_pill, SP_COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(g_wheel_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_wheel_pill, 1, 0);
    lv_obj_set_style_border_color(g_wheel_pill, SP_COL_LINE, 0);
    lv_obj_set_style_pad_hor(g_wheel_pill, 14, 0);
    lv_obj_clear_flag(g_wheel_pill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    g_wheel_lbl = lv_label_create(g_wheel_pill);
    lv_obj_set_style_text_font(g_wheel_lbl, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(g_wheel_lbl, SP_COL_TEXT, 0);
    lv_label_set_text(g_wheel_lbl, "1 / 1");
    lv_obj_center(g_wheel_lbl);
    lv_obj_add_flag(g_wheel_pill, LV_OBJ_FLAG_HIDDEN);

    g_playlist_id = SP_PLAYLIST_ALL_ID;
    g_centered_idx = -1;
    update_virtual_rows();
    return g_scr;
}

lv_obj_t *screen_playlist_obj(void) { return g_scr; }

void screen_playlist_show(uint32_t playlist_id, bool start_edit)
{
    bool same_pl = (g_playlist_id == playlist_id);
    g_playlist_id = playlist_id;

    const char *title = "SONGS";
    bool use_dot = true;
    if (playlist_id == SP_PLAYLIST_LIKED_ID) {
        title = "LIKED";
    } else if (playlist_id == SP_PLAYLIST_FILTER_ID) {
        title = ui_filter_title();
        use_dot = false;
    } else if (SP_PLAYLIST_IS_USER(playlist_id)) {
        const sp_playlist *pl = playlists_find_const(ui_get_playlists(), playlist_id);
        title = pl ? pl->name : "Playlist";
        use_dot = false;
    }
    lv_obj_set_style_text_font(g_title_lbl, use_dot ? theme_font_dot_15() : theme_font_body(), 0);
    lv_label_set_text(g_title_lbl, title);

    if (!same_pl && g_scroller)
        lv_obj_scroll_to_y(g_scroller, 0, LV_ANIM_OFF);

    for (int s = 0; s < POOL_SIZE; ++s) {
        g_slots[s].bound_pos = -1;
        g_slots[s].bound_id = 0;
    }
    g_centered_idx = -1;

    set_edit_mode(start_edit && SP_PLAYLIST_IS_USER(playlist_id));
    if (!g_edit_mode)
        update_virtual_rows();
}

uint32_t screen_playlist_current_id(void) { return g_playlist_id; }
bool screen_playlist_is_editing(void) { return g_edit_mode; }
bool screen_playlist_is_sheet_open(void)
{
    return (g_more_sheet && !lv_obj_has_flag(g_more_sheet, LV_OBJ_FLAG_HIDDEN)) ||
           (g_track_sheet && !lv_obj_has_flag(g_track_sheet, LV_OBJ_FLAG_HIDDEN));
}

bool screen_playlist_is_busy(void)
{
    return g_edit_mode || g_wheel_active || g_swipe_q_active || screen_playlist_is_sheet_open();
}

void screen_playlist_reload(void)
{
    if (g_edit_mode) {
        rebuild_edit_rows();
    } else {
        for (int s = 0; s < POOL_SIZE; ++s) {
            g_slots[s].bound_pos = -1;
            g_slots[s].bound_id = 0;
        }
        g_centered_idx = -1;
        update_virtual_rows();
    }
}

void screen_playlist_set_mini_visible(bool visible)
{
    g_has_mini = visible;
    /* Keep list full-screen (360x360) so songs flow behind the floating mini player pill. */
    if (!g_edit_mode)
        update_virtual_rows();
}

void screen_playlist_refresh_focus(void)
{
    if (!g_edit_mode)
        update_virtual_rows();
}

void screen_playlist_destroy(void)
{
    free(g_edit_rows);
    g_edit_rows = NULL;
    g_edit_row_count = 0;
    g_track_count = 0;
    g_centered_idx = -1;
}
