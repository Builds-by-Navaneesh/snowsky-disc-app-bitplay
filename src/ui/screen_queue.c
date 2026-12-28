#include "ui.h"
#include "core/library.h"
#include "core/queue.h"
#include "ui/icons.h"
#include "ui/rim_scroll.h"
#include "ui/theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define Q_SLOT_H     60
#define Q_ROW_H_MIN  46
#define Q_ROW_H_MAX  58
#define Q_ROW_W_MIN 264
#define Q_ROW_W_MAX 304
#define Q_PITCH      60
#define Q_SWIPE_RM   48

static lv_obj_t *g_scr;
static lv_obj_t *g_clear_btn;
static lv_obj_t *g_list;
static lv_obj_t *g_q_container;
static lv_obj_t **g_q_rows;
static size_t g_q_row_count;
static lv_obj_t *g_np_row;
static lv_obj_t *g_next_row;
static int g_drag_from = -1;
static int g_drag_to = -1;
static lv_coord_t g_drag_start_y;
static lv_coord_t g_drag_row_orig_y;
static bool g_np_long_pressed;
static bool g_item_long_pressed;
static bool g_item_swiped;
static lv_point_t g_item_press_pt;

void screen_queue_reload(void);

static bool queue_rim_blocked(void)
{
    return g_drag_from >= 0 || g_item_swiped;
}

static void apply_card_focus(lv_obj_t *card, int drag_skip, bool allow_scale)
{
    if (!card || drag_skip)
        return;
    lv_coord_t mid_y = (card->coords.y1 + card->coords.y2) / 2;
    float dist = fabsf((float)(mid_y - 180));
    float norm = dist / (float)Q_PITCH;
    if (norm > 1.0f) norm = 1.0f;
    float f = 1.0f - norm * norm * (3.0f - 2.0f * norm);
    float edge_t = dist / 185.0f;
    if (edge_t > 1.0f) edge_t = 1.0f;
    lv_opa_t opa = (lv_opa_t)(255.0f - edge_t * 110.0f);
    lv_obj_set_style_opa(card, opa, 0);
    if (allow_scale) {
        lv_coord_t h = (lv_coord_t)(Q_ROW_H_MIN + (int)(f * (float)(Q_ROW_H_MAX - Q_ROW_H_MIN) + 0.5f));
        lv_coord_t w = (lv_coord_t)(Q_ROW_W_MIN + (int)(f * (float)(Q_ROW_W_MAX - Q_ROW_W_MIN) + 0.5f));
        lv_obj_set_size(card, w, h);
        lv_obj_set_style_radius(card, h / 2, 0);
        lv_obj_set_style_bg_color(card, SP_COL_SURFACE, 0);
        lv_obj_set_style_bg_opa(card, (lv_opa_t)(80.0f + f * 175.0f), 0);
    }
}

static void apply_queue_focus(void)
{
    if (!g_list)
        return;
    apply_card_focus(g_np_row, 0, true);
    apply_card_focus(g_next_row, 0, true);
    if (g_q_rows && g_q_container) {
        for (size_t i = 0; i < g_q_row_count; ++i) {
            if (!g_q_rows[i] || g_drag_from == (int)i)
                continue;
            lv_coord_t mid_y = (g_q_rows[i]->coords.y1 + g_q_rows[i]->coords.y2) / 2;
            float dist = fabsf((float)(mid_y - 180));
            float norm = dist / (float)Q_PITCH;
            if (norm > 1.0f) norm = 1.0f;
            float f = 1.0f - norm * norm * (3.0f - 2.0f * norm);
            float edge_t = dist / 185.0f;
            if (edge_t > 1.0f) edge_t = 1.0f;
            lv_obj_set_style_opa(g_q_rows[i], (lv_opa_t)(255.0f - edge_t * 110.0f), 0);
            lv_obj_set_style_bg_opa(g_q_rows[i], (lv_opa_t)(60.0f + f * 195.0f), 0);
        }
    }
}

static void on_list_scroll(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCROLL || code == LV_EVENT_SCROLL_END)
        apply_queue_focus();
}

static void on_back_click(lv_event_t *e) { (void)e; ui_close_queue(); }
static void on_clear_click(lv_event_t *e) { (void)e; ui_queue_clear(); }

static void on_np_row_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        g_np_long_pressed = false;
    } else if (code == LV_EVENT_LONG_PRESSED) {
        g_np_long_pressed = true;
        const sp_track *cur = ui_get_current_track();
        if (cur) ui_prompt_add_to_playlist(cur);
    } else if (code == LV_EVENT_CLICKED && !g_np_long_pressed) {
        ui_open_now_playing();
    }
}

/* C1: tap plays that queued song; long-press adds to playlist; swipe left removes. */
static void on_q_item_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_get_act();
    lv_point_t pt = { 0, 0 };
    if (indev) lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED) {
        g_item_long_pressed = false;
        g_item_swiped = false;
        g_item_press_pt = pt;
    } else if (code == LV_EVENT_PRESSING && !g_item_long_pressed && g_q_rows && idx < g_q_row_count) {
        int dx = pt.x - g_item_press_pt.x;
        int dy = pt.y - g_item_press_pt.y;
        if (dx <= -16 && (-dx) * 10 > abs(dy) * 14) {
            g_item_swiped = true;
            lv_obj_clear_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
            int shift = dx < -72 ? -72 : dx;
            lv_obj_set_x(g_q_rows[idx], shift);
        }
    } else if (code == LV_EVENT_LONG_PRESSED && !g_item_swiped) {
        g_item_long_pressed = true;
        const sp_track *t = queue_resolve_track(ui_get_queue(), idx, ui_get_library());
        if (t) ui_prompt_add_to_playlist(t);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_item_swiped) {
            lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
            int dx = pt.x - g_item_press_pt.x;
            if (code == LV_EVENT_RELEASED && dx <= -Q_SWIPE_RM) {
                if (queue_remove_at(ui_get_queue(), idx) == 0) {
                    ui_queue_changed();
                    ui_show_toast("Removed from queue");
                    return;
                }
            }
            if (g_q_rows && idx < g_q_row_count)
                lv_obj_set_x(g_q_rows[idx], 0);
        }
    } else if (code == LV_EVENT_CLICKED) {
        if (!g_item_long_pressed && !g_item_swiped)
            ui_queue_play_at(idx);
        g_item_swiped = false;
    }
}

static void on_q_drag_handle(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    size_t idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev || !g_q_rows || idx >= g_q_row_count)
        return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED) {
        g_drag_from = (int)idx;
        g_drag_to = (int)idx;
        g_drag_start_y = pt.y;
        g_drag_row_orig_y = (lv_coord_t)(idx * Q_PITCH);
        lv_obj_clear_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_move_foreground(g_q_rows[idx]);
        lv_obj_set_style_opa(g_q_rows[idx], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(g_q_rows[idx], LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(g_q_rows[idx], 1, 0);
        lv_obj_set_style_border_color(g_q_rows[idx], SP_COL_TEXT, 0);
    } else if (code == LV_EVENT_PRESSING && g_drag_from == (int)idx) {
        lv_coord_t dy = pt.y - g_drag_start_y;
        lv_obj_set_y(g_q_rows[idx], g_drag_row_orig_y + dy);

        int target = g_drag_from + (int)lroundf((float)dy / (float)Q_PITCH);
        if (target < 0) target = 0;
        if (target >= (int)g_q_row_count) target = (int)g_q_row_count - 1;
        g_drag_to = target;

        for (size_t i = 0; i < g_q_row_count; ++i) {
            if ((int)i == g_drag_from) continue;
            int visual = (int)i;
            if (g_drag_from < target && (int)i > g_drag_from && (int)i <= target)
                visual = (int)i - 1;
            else if (g_drag_from > target && (int)i >= target && (int)i < g_drag_from)
                visual = (int)i + 1;
            lv_obj_set_y(g_q_rows[i], (lv_coord_t)(visual * Q_PITCH));
        }
    } else if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && g_drag_from == (int)idx) {
        int from = g_drag_from;
        int to = g_drag_to;
        g_drag_from = -1;
        g_drag_to = -1;
        lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
        if (code == LV_EVENT_RELEASED && from >= 0 && to >= 0 && from != to) {
            if (queue_move(ui_get_queue(), (size_t)from, (size_t)to) == 0) {
                ui_queue_changed();
                return;
            }
        }
        screen_queue_reload();
    }
}

static void on_queue_gesture(lv_event_t *e)
{
    (void)e;
    if (g_drag_from >= 0 || g_item_swiped) return;
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_RIGHT) {
#if !UI_SCREEN_ANIM
        lv_indev_wait_release(indev);
        ui_close_queue();
#endif
    }
}

static void make_caption(lv_obj_t *parent, const char *text)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_obj_set_width(lbl, SP_ROW_W);
    lv_obj_set_style_pad_left(lbl, 16, 0);
    lv_obj_set_style_pad_top(lbl, 6, 0);
    lv_obj_set_style_text_font(lbl, theme_font_meta(), 0);
    lv_obj_set_style_text_color(lbl, SP_COL_MUTED, 0);
    lv_label_set_text(lbl, text);
}

void screen_queue_reload(void)
{
    if (!g_list)
        return;
    lv_coord_t prev_sy = lv_obj_get_scroll_y(g_list);
    free(g_q_rows);
    g_q_rows = NULL;
    g_q_row_count = 0;
    g_q_container = NULL;
    g_np_row = NULL;
    g_next_row = NULL;
    lv_obj_clean(g_list);

    const sp_library *lib = ui_get_library();
    sp_queue *q = ui_get_queue();
    const sp_track *cur = ui_get_current_track();

    if (g_clear_btn) {
        if (q && q->count > 0) {
            lv_obj_clear_state(g_clear_btn, LV_STATE_DISABLED);
            lv_obj_set_style_opa(g_clear_btn, LV_OPA_COVER, 0);
        } else {
            lv_obj_add_state(g_clear_btn, LV_STATE_DISABLED);
            lv_obj_set_style_opa(g_clear_btn, LV_OPA_40, 0);
        }
    }

    if (cur) {
        make_caption(g_list, ui_is_playing_from_queue() ? "Now playing (queue)" : "Now playing");
        lv_obj_t *holder = lv_obj_create(g_list);
        lv_obj_set_size(holder, SPOTIPLAY_SCREEN_SIZE, Q_SLOT_H);
        lv_obj_set_style_bg_opa(holder, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(holder, 0, 0);
        lv_obj_set_style_pad_all(holder, 0, 0);
        lv_obj_clear_flag(holder, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *np = lv_btn_create(holder);
        lv_obj_set_size(np, SP_ROW_W, 52);
        lv_obj_align(np, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_radius(np, 26, 0);
        lv_obj_set_style_bg_color(np, SP_COL_SURFACE, 0);
        lv_obj_set_style_bg_color(np, SP_COL_LINE, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(np, 1, 0);
        lv_obj_set_style_border_color(np, SP_COL_LINE, 0);
        lv_obj_set_style_shadow_width(np, 0, 0);
        lv_obj_set_style_pad_hor(np, 18, 0);
        lv_obj_set_style_pad_column(np, 12, 0);
        lv_obj_set_flex_flow(np, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(np, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(np, on_np_row_event, LV_EVENT_ALL, NULL);

        (void)theme_make_dot(np, 8, SP_COL_RED);

        char stem[SPOTIPLAY_MAX_TEXT];
        lv_obj_t *nl = lv_label_create(np);
        lv_obj_set_flex_grow(nl, 1);
        lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(nl, theme_font_body(), 0);
        lv_obj_set_style_text_color(nl, SP_COL_TEXT, 0);
        lv_label_set_text(nl, library_track_title(cur, stem, sizeof(stem)));
        g_np_row = np;
    }

    char hdr[48];
    snprintf(hdr, sizeof(hdr), "Up next - %u", (unsigned int)(q ? q->count : 0));
    make_caption(g_list, hdr);

    if (!q || q->count == 0) {
        lv_obj_t *empty = lv_label_create(g_list);
        lv_obj_set_width(empty, SP_ROW_W);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(empty, theme_font_body(), 0);
        lv_obj_set_style_text_color(empty, SP_COL_MUTED, 0);
        lv_obj_set_style_pad_ver(empty, 16, 0);
        lv_label_set_text(empty, "Nothing queued");
    } else {
        g_q_container = lv_obj_create(g_list);
        lv_obj_set_size(g_q_container, SP_ROW_W, (lv_coord_t)(q->count * Q_PITCH));
        lv_obj_set_style_bg_opa(g_q_container, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(g_q_container, 0, 0);
        lv_obj_set_style_pad_all(g_q_container, 0, 0);
        lv_obj_clear_flag(g_q_container, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        g_q_rows = calloc(q->count, sizeof(*g_q_rows));
        if (g_q_rows) {
            g_q_row_count = q->count;
            for (size_t i = 0; i < q->count; ++i) {
                const sp_track *t = queue_resolve_track(q, i, lib);
                char stem[SPOTIPLAY_MAX_TEXT];
                const char *title = t ? library_track_title(t, stem, sizeof(stem)) : "Missing track";

                lv_obj_t *row = lv_obj_create(g_q_container);
                lv_obj_set_size(row, SP_ROW_W, 52);
                lv_obj_set_pos(row, 0, (lv_coord_t)(i * Q_PITCH));
                lv_obj_set_style_radius(row, 26, 0);
                lv_obj_set_style_bg_color(row, SP_COL_SURFACE, 0);
                lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(row, 0, 0);
                lv_obj_set_style_pad_all(row, 0, 0);
                lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

                lv_obj_t *hit = lv_btn_create(row);
                lv_obj_set_size(hit, SP_ROW_W - 56, 52);
                lv_obj_set_pos(hit, 0, 0);
                lv_obj_set_style_bg_opa(hit, LV_OPA_TRANSP, 0);
                lv_obj_set_style_bg_color(hit, SP_COL_LINE, LV_STATE_PRESSED);
                lv_obj_set_style_bg_opa(hit, LV_OPA_COVER, LV_STATE_PRESSED);
                lv_obj_set_style_radius(hit, 26, 0);
                lv_obj_set_style_shadow_width(hit, 0, 0);
                lv_obj_set_style_border_width(hit, 0, 0);
                lv_obj_set_style_pad_left(hit, 20, 0);
                lv_obj_add_event_cb(hit, on_q_item_event, LV_EVENT_ALL, (void *)(uintptr_t)i);

                lv_obj_t *lbl = lv_label_create(hit);
                lv_obj_set_width(lbl, SP_ROW_W - 84);
                lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
                lv_obj_set_style_text_font(lbl, theme_font_body(), 0);
                lv_obj_set_style_text_color(lbl, SP_COL_TEXT, 0);
                lv_label_set_text(lbl, title);
                lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 0, 0);

                lv_obj_t *handle = lv_btn_create(row);
                lv_obj_set_size(handle, 44, 44);
                lv_obj_set_pos(handle, SP_ROW_W - 48, 4);
                lv_obj_set_style_bg_opa(handle, LV_OPA_TRANSP, 0);
                lv_obj_set_style_shadow_width(handle, 0, 0);
                lv_obj_set_style_border_width(handle, 0, 0);
                lv_obj_t *hi = lv_img_create(handle);
                lv_img_set_src(hi, &sp_icon_handle);
                lv_obj_set_style_img_recolor(hi, SP_COL_MUTED, 0);
                lv_obj_set_style_img_recolor_opa(hi, LV_OPA_COVER, 0);
                lv_obj_center(hi);
                lv_obj_add_event_cb(handle, on_q_drag_handle, LV_EVENT_ALL, (void *)(uintptr_t)i);

                g_q_rows[i] = row;
            }
        }
    }

    const sp_track *resume_next = ui_peek_next_playlist_track();
    if (resume_next) {
        make_caption(g_list, "Resumes playlist at");
        lv_obj_t *holder = lv_obj_create(g_list);
        lv_obj_set_size(holder, SPOTIPLAY_SCREEN_SIZE, Q_SLOT_H);
        lv_obj_set_style_bg_opa(holder, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(holder, 0, 0);
        lv_obj_set_style_pad_all(holder, 0, 0);
        lv_obj_clear_flag(holder, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *next_row = lv_obj_create(holder);
        lv_obj_set_size(next_row, SP_ROW_W, 48);
        lv_obj_align(next_row, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_radius(next_row, 24, 0);
        lv_obj_set_style_bg_color(next_row, SP_COL_SURFACE, 0);
        lv_obj_set_style_bg_opa(next_row, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(next_row, 0, 0);
        lv_obj_set_style_pad_hor(next_row, 20, 0);
        lv_obj_clear_flag(next_row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        char stem[SPOTIPLAY_MAX_TEXT];
        lv_obj_t *nl = lv_label_create(next_row);
        lv_obj_set_width(nl, SP_ROW_W - 40);
        lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(nl, theme_font_small(), 0);
        lv_obj_set_style_text_color(nl, SP_COL_MUTED, 0);
        lv_label_set_text(nl, library_track_title(resume_next, stem, sizeof(stem)));
        lv_obj_align(nl, LV_ALIGN_LEFT_MID, 0, 0);
        g_next_row = next_row;
    }

    lv_obj_update_layout(g_list);
    lv_obj_scroll_to_y(g_list, prev_sy, LV_ANIM_OFF);
    apply_queue_focus();
}

lv_obj_t *screen_queue_create(void)
{
    g_scr = lv_obj_create(NULL);
    theme_style_screen(g_scr);
    lv_obj_add_event_cb(g_scr, on_queue_gesture, LV_EVENT_GESTURE, NULL);

    /* Full-screen scrolling list behind floating top bar. */
    g_list = lv_obj_create(g_scr);
    lv_obj_set_size(g_list, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_list, 0, 0);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_set_style_pad_top(g_list, 92, 0);
    lv_obj_set_style_pad_bottom(g_list, 140, 0);
    lv_obj_set_style_pad_row(g_list, 4, 0);
    lv_obj_set_flex_flow(g_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_list, on_list_scroll, LV_EVENT_ALL, NULL);

    /* Floating top bar with bg-backed heading pill. */
    (void)theme_make_back_btn(g_scr, false, on_back_click, NULL);
    lv_obj_t *hdr = theme_make_heading(g_scr, "QUEUE", true);
    lv_obj_set_style_bg_color(hdr, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_80, 0);
    lv_obj_set_style_radius(hdr, 12, 0);
    lv_obj_set_style_pad_hor(hdr, 6, 0);
    lv_obj_set_style_pad_ver(hdr, 4, 0);
    lv_obj_set_pos(hdr, (SPOTIPLAY_SCREEN_SIZE - 72) / 2, SP_HEADING_Y - 4);
    g_clear_btn = theme_make_right_btn(g_scr, &sp_icon_trash, false, on_clear_click, NULL);

    screen_queue_reload();
    (void)rim_scroll_register(g_scr, g_list, queue_rim_blocked, NULL, NULL);
    return g_scr;
}

lv_obj_t *screen_queue_obj(void) { return g_scr; }

void screen_queue_destroy(void)
{
    free(g_q_rows);
    g_q_rows = NULL;
    g_q_row_count = 0;
}
