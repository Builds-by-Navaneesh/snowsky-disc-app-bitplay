#include "ui.h"
#include "core/eq.h"
#include "core/library.h"
#include "platform/platform.h"
#include "ui/icons.h"
#include "ui/theme.h"

#include <stdio.h>
#include <stdlib.h>

#define QS_TOP_ZONE_PX     60
#define QS_OPEN_COMMIT     14
#define QS_STAGE_COMMIT    18
#define QS_OPEN_THRESH   (-240)
#define QS_CLOSE_THRESH   (-70)
#define BAR_W             280
#define BAR_H              50
#define BAR_X              40
#define NP_BAR_W          264
#define NP_BAR_H           50
#define NP_BAR_X           48
#define NP_BAR_Y          234
#define TILE_SIZE          54
#define TILE_X0            57
#define TILE_DX            64
#define TILE_ROW1_Y        88
#define TILE_ROW2_Y       176

typedef enum {
    QS_CLOSED = 0,
    QS_CANDIDATE_OPEN1,
    QS_PULL_P1_OPEN,
    QS_STAGE1,
    QS_CANDIDATE_S1,
    QS_PULL_P1_CLOSE,
    QS_PULL_P2_OPEN,
    QS_STAGE2,
    QS_CANDIDATE_S2,
    QS_PULL_P2_CLOSE,
} qs_state;

extern lv_obj_t *screen_nowplaying_obj(void);
extern bool screen_nowplaying_blocks_qs(lv_coord_t x, lv_coord_t y);
extern lv_obj_t *screen_eq_obj(void);
extern bool overlays_is_open(void);
extern bool screen_settings_is_modal_open(void);

static qs_state g_state = QS_CLOSED;
static bool g_was_pressed;
static lv_point_t g_start_pt;
static lv_point_t g_last_pt;
static uint32_t g_last_tick_ms;
static float g_drag_vy;
static lv_coord_t g_p1_y = -SPOTIPLAY_SCREEN_SIZE;
static lv_coord_t g_p2_y = -SPOTIPLAY_SCREEN_SIZE;

static lv_obj_t *g_panel;
static lv_obj_t *g_p1;
static lv_obj_t *g_p2;
static lv_obj_t *g_bat_lbl;
static lv_obj_t *g_bat_bolt;

static lv_obj_t *g_bri_fill;
static lv_obj_t *g_bri_val_w;
static lv_obj_t *g_bri_val_b;
static unsigned int g_bri_pre;
static bool g_bri_moved;
static lv_point_t g_bri_start;

static lv_obj_t *g_vol_fill;
static lv_obj_t *g_vol_val_w;
static lv_obj_t *g_vol_val_b;
static unsigned int g_vol_pre;
static bool g_vol_moved;
static lv_point_t g_vol_start;

static lv_obj_t *g_np_dot;
static lv_obj_t *g_np_title;
static lv_obj_t *g_np_play_btn;
static lv_obj_t *g_np_play_img;
static bool g_np_has_track;
static bool g_np_shown_playing;
static bool g_np_has_shown_playing;

static lv_obj_t *g_eq_tile;
static lv_obj_t *g_eq_txt;
static lv_obj_t *g_eq_cap;
static lv_obj_t *g_flt_tile;
static lv_obj_t *g_flt_txt;
static lv_obj_t *g_sleep_tile;
static lv_obj_t *g_sleep_txt;
static lv_obj_t *g_dre_tile;
static lv_obj_t *g_dre_txt;
static lv_obj_t *g_dre_cap;

static uint32_t g_last_bat_ms;
static bool g_eq_long_pressed;
static unsigned int g_bri_val = 60U;
static unsigned int g_vol_val = 20U;

static const char *filter_short(unsigned int f)
{
    static const char *const tbl[SP_EQ_FILTER_COUNT] = {
        "LL-F", "LL-S", "SLW", "FST", "S-S", "S-F"
    };
    return f < SP_EQ_FILTER_COUNT ? tbl[f] : "LL-F";
}

static void anim_p1_y_cb(void *obj, int32_t v)
{
    g_p1_y = (lv_coord_t)v;
    lv_obj_set_y((lv_obj_t *)obj, g_p1_y);
}

static void anim_p2_y_cb(void *obj, int32_t v)
{
    g_p2_y = (lv_coord_t)v;
    lv_obj_set_y((lv_obj_t *)obj, g_p2_y);
}

static void on_close_anim_ready(lv_anim_t *a)
{
    (void)a;
    if (g_state == QS_CLOSED && g_panel) {
        if (g_p2) {
            g_p2_y = -SPOTIPLAY_SCREEN_SIZE;
            lv_obj_set_y(g_p2, g_p2_y);
        }
        lv_obj_clear_flag(g_panel, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
    }
}

static void set_p1_y_immediate(lv_coord_t y)
{
    if (y < -SPOTIPLAY_SCREEN_SIZE) y = -SPOTIPLAY_SCREEN_SIZE;
    if (y > 0) y = 0;
    g_p1_y = y;
    if (g_p1) {
        lv_anim_del(g_p1, anim_p1_y_cb);
        lv_obj_set_y(g_p1, y);
    }
}

static void set_p2_y_immediate(lv_coord_t y)
{
    if (y < -SPOTIPLAY_SCREEN_SIZE) y = -SPOTIPLAY_SCREEN_SIZE;
    if (y > 0) y = 0;
    g_p2_y = y;
    if (g_p2) {
        lv_anim_del(g_p2, anim_p2_y_cb);
        lv_obj_set_y(g_p2, y);
    }
}

static void animate_p1_to(lv_coord_t target_y, qs_state next_state, uint32_t ms)
{
    g_state = next_state;
    if (!g_panel || !g_p1)
        return;
    lv_anim_del(g_p1, anim_p1_y_cb);
    lv_obj_clear_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_panel);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_p1);
    lv_anim_set_exec_cb(&a, anim_p1_y_cb);
    lv_anim_set_values(&a, g_p1_y, target_y);
    lv_anim_set_time(&a, ms);
    lv_anim_set_path_cb(&a, next_state == QS_CLOSED ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    if (next_state == QS_CLOSED)
        lv_anim_set_ready_cb(&a, on_close_anim_ready);
    lv_anim_start(&a);
}

static void animate_p2_to(lv_coord_t target_y, qs_state next_state, uint32_t ms)
{
    g_state = next_state;
    if (!g_panel || !g_p2)
        return;
    lv_anim_del(g_p2, anim_p2_y_cb);
    lv_obj_clear_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_panel);
    lv_obj_move_foreground(g_p2);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_p2);
    lv_anim_set_exec_cb(&a, anim_p2_y_cb);
    lv_anim_set_values(&a, g_p2_y, target_y);
    lv_anim_set_time(&a, ms);
    lv_anim_set_path_cb(&a, next_state == QS_STAGE1 || next_state == QS_CLOSED
                                ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    if (next_state == QS_CLOSED)
        lv_anim_set_ready_cb(&a, on_close_anim_ready);
    lv_anim_start(&a);
}

static void update_battery(void)
{
    g_last_bat_ms = lv_tick_get();
    if (!g_bat_lbl)
        return;
    unsigned int pct = 0;
    bool chg = false;
    if (!platform_battery_get(&pct, &chg)) {
        lv_label_set_text(g_bat_lbl, "--");
        if (g_bat_bolt) lv_obj_add_flag(g_bat_bolt, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_label_set_text_fmt(g_bat_lbl, "%u%%", pct);
    if (g_bat_bolt) {
        if (chg) lv_obj_clear_flag(g_bat_bolt, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_bat_bolt, LV_OBJ_FLAG_HIDDEN);
    }
}

static void apply_brightness_visual(unsigned int pct)
{
    if (pct < 10U) pct = 10U;
    if (pct > 100U) pct = 100U;
    g_bri_val = pct;
    lv_coord_t fill_w = (lv_coord_t)(BAR_H + ((pct - 10U) * (BAR_W - BAR_H)) / 90U);
    if (g_bri_fill)
        lv_obj_set_width(g_bri_fill, fill_w);
    char vbuf[16];
    snprintf(vbuf, sizeof(vbuf), "%u", pct);
    if (g_bri_val_w) lv_label_set_text(g_bri_val_w, vbuf);
    if (g_bri_val_b) lv_label_set_text(g_bri_val_b, vbuf);
}

static void apply_volume_visual(unsigned int pct)
{
    unsigned int max_vol = ui_get_max_volume();
    if (pct > max_vol) pct = max_vol;
    g_vol_val = pct;
    lv_coord_t fill_w = (lv_coord_t)(BAR_H + (pct * (BAR_W - BAR_H)) / 100U);
    if (g_vol_fill)
        lv_obj_set_width(g_vol_fill, fill_w);
    char vbuf[16];
    snprintf(vbuf, sizeof(vbuf), "%u", pct);
    if (g_vol_val_w) lv_label_set_text(g_vol_val_w, vbuf);
    if (g_vol_val_b) lv_label_set_text(g_vol_val_b, vbuf);
}

static void on_bri_touch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    lv_obj_t *bar = lv_event_get_current_target(e);
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED) {
        g_bri_pre = g_bri_val;
        g_bri_moved = false;
        g_bri_start = pt;
    } else if (code == LV_EVENT_PRESSING) {
        int dx = pt.x - g_bri_start.x;
        int dy = pt.y - g_bri_start.y;
        if (!g_bri_moved) {
            if (abs(dx) < 8 || abs(dx) < abs(dy))
                return;
            g_bri_moved = true;
        }
        lv_coord_t rel_x = pt.x - bar->coords.x1;
        int pct = 10 + (rel_x * 90) / BAR_W;
        if (pct < 10) pct = 10;
        if (pct > 100) pct = 100;
        apply_brightness_visual((unsigned int)pct);
        platform_backlight_set((unsigned int)pct);
    } else if (code == LV_EVENT_RELEASED) {
        if (g_bri_moved) {
            ui_set_brightness(g_bri_val);
        } else {
            lv_coord_t rel_x = pt.x - bar->coords.x1;
            int pct = 10 + (rel_x * 90) / BAR_W;
            if (pct < 10) pct = 10;
            if (pct > 100) pct = 100;
            apply_brightness_visual((unsigned int)pct);
            ui_set_brightness((unsigned int)pct);
        }
        g_bri_moved = false;
    } else if (code == LV_EVENT_PRESS_LOST) {
        if (!g_bri_moved) {
            apply_brightness_visual(g_bri_pre);
            platform_backlight_set(g_bri_pre);
        } else {
            ui_set_brightness(g_bri_val);
        }
        g_bri_moved = false;
    }
}

static void on_vol_touch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    lv_obj_t *bar = lv_event_get_current_target(e);
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED) {
        g_vol_pre = g_vol_val;
        g_vol_moved = false;
        g_vol_start = pt;
    } else if (code == LV_EVENT_PRESSING) {
        int dx = pt.x - g_vol_start.x;
        int dy = pt.y - g_vol_start.y;
        if (!g_vol_moved) {
            if (abs(dx) < 8 || abs(dx) < abs(dy))
                return;
            g_vol_moved = true;
        }
        lv_coord_t rel_x = pt.x - bar->coords.x1;
        int pct = (rel_x * 100) / BAR_W;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        unsigned int max_vol = ui_get_max_volume();
        if ((unsigned int)pct > max_vol) pct = (int)max_vol;
        apply_volume_visual((unsigned int)pct);
        ui_set_volume_silent((unsigned int)pct);
    } else if (code == LV_EVENT_RELEASED) {
        if (!g_vol_moved) {
            lv_coord_t rel_x = pt.x - bar->coords.x1;
            int pct = (rel_x * 100) / BAR_W;
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            unsigned int max_vol = ui_get_max_volume();
            if ((unsigned int)pct > max_vol) pct = (int)max_vol;
            apply_volume_visual((unsigned int)pct);
            ui_set_volume_silent((unsigned int)pct);
        }
        g_vol_moved = false;
    } else if (code == LV_EVENT_PRESS_LOST) {
        if (!g_vol_moved) {
            apply_volume_visual(g_vol_pre);
            ui_set_volume_silent(g_vol_pre);
        }
        g_vol_moved = false;
    }
}

static void on_home_click(lv_event_t *e) { (void)e; quick_settings_close(); ui_go_home(); }
static void on_settings_click(lv_event_t *e) { (void)e; quick_settings_close(); ui_open_settings(); }
static void on_close_handle(lv_event_t *e) { (void)e; quick_settings_close(); }

static void on_np_bar_click(lv_event_t *e)
{
    (void)e;
    if (!g_np_has_track)
        return;
    quick_settings_close();
    ui_open_now_playing();
}

static void on_np_play_click(lv_event_t *e)
{
    (void)e;
    if (!g_np_has_track)
        return;
    ui_toggle_play_pause();
}

static void on_eq_tile_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        g_eq_long_pressed = false;
    } else if (code == LV_EVENT_LONG_PRESSED) {
        g_eq_long_pressed = true;
        quick_settings_close();
        ui_open_eq_editor();
    } else if (code == LV_EVENT_CLICKED && !g_eq_long_pressed) {
        sp_eq_store *eq = ui_get_eq_store();
        if (!eq) return;
        size_t total = eq_builtin_count() + eq->custom_count;
        if (total == 0) return;
        size_t cur_idx = 0;
        for (size_t i = 0; i < eq_builtin_count(); ++i) {
            if (eq_builtin_at(i)->id == eq->active_id) { cur_idx = i; break; }
        }
        for (size_t i = 0; i < eq->custom_count; ++i) {
            if (eq->custom[i].id == eq->active_id) { cur_idx = eq_builtin_count() + i; break; }
        }
        size_t nxt = (cur_idx + 1) % total;
        uint32_t next_id = nxt < eq_builtin_count()
                               ? eq_builtin_at(nxt)->id
                               : eq->custom[nxt - eq_builtin_count()].id;
        ui_eq_select_preset(next_id);
        quick_settings_refresh();
    }
}

static void on_flt_tile_click(lv_event_t *e)
{
    (void)e;
    sp_audio_snapshot snap;
    platform_audio_get_snapshot(&snap, NULL);
    /* DAC filter switches ONLY while PCM is closed; warn cleanly when playing. */
    if (snap.state == SP_AUDIO_PLAYING || snap.state == SP_AUDIO_LOADING) {
        ui_show_toast("Pause to change filter");
        return;
    }
    const sp_settings *s = ui_get_settings();
    unsigned int nxt = s ? ((s->dac_filter + 1U) % SP_EQ_FILTER_COUNT) : 0U;
    ui_set_dac_filter(nxt);
    quick_settings_refresh();
}

static void on_sleep_tile_click(lv_event_t *e)
{
    (void)e;
    ui_cycle_sleep_timer();
    quick_settings_refresh();
}

static void on_dre_tile_click(lv_event_t *e)
{
    (void)e;
    const sp_settings *s = ui_get_settings();
    ui_set_dre(s ? !s->dre_enabled : true);
    quick_settings_refresh();
}

static void on_scan_tile_click(lv_event_t *e)
{
    (void)e;
    ui_rescan_library();
    quick_settings_refresh();
}

static void on_wifi_tile_click(lv_event_t *e)
{
    (void)e;
    ui_show_toast("WiFi coming soon");
}

static void on_bt_tile_click(lv_event_t *e)
{
    (void)e;
    ui_show_toast("Bluetooth coming soon");
}

static void on_xfer_tile_click(lv_event_t *e)
{
    (void)e;
    ui_show_toast("File transfer coming soon");
}

static void make_inverted_slider(lv_obj_t *parent, lv_coord_t y, const char *label,
                                 lv_event_cb_t touch_cb,
                                 lv_obj_t **out_fill, lv_obj_t **out_val_w, lv_obj_t **out_val_b)
{
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_set_size(bar, BAR_W, BAR_H);
    lv_obj_set_pos(bar, BAR_X, y);
    lv_obj_set_style_radius(bar, BAR_H / 2, 0);
    lv_obj_set_style_bg_color(bar, SP_COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_style_clip_corner(bar, true, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bar, touch_cb, LV_EVENT_ALL, NULL);

    lv_obj_t *lw = lv_label_create(bar);
    lv_obj_set_style_text_font(lw, theme_font_body(), 0);
    lv_obj_set_style_text_color(lw, SP_COL_TEXT, 0);
    lv_label_set_text(lw, label);
    lv_obj_align(lw, LV_ALIGN_LEFT_MID, 20, 0);
    lv_obj_clear_flag(lw, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *vw = lv_label_create(bar);
    lv_obj_set_style_text_font(vw, theme_font_dot_18(), 0);
    lv_obj_set_style_text_color(vw, SP_COL_TEXT, 0);
    lv_label_set_text(vw, "0");
    lv_obj_align(vw, LV_ALIGN_RIGHT_MID, -20, 0);
    lv_obj_clear_flag(vw, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *fill = lv_obj_create(bar);
    lv_obj_set_size(fill, BAR_H, BAR_H);
    lv_obj_set_pos(fill, 0, 0);
    lv_obj_set_style_radius(fill, BAR_H / 2, 0);
    lv_obj_set_style_bg_color(fill, SP_COL_TEXT, 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(fill, 0, 0);
    lv_obj_set_style_pad_all(fill, 0, 0);
    lv_obj_set_style_clip_corner(fill, true, 0);
    lv_obj_clear_flag(fill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *inner = lv_obj_create(fill);
    lv_obj_set_size(inner, BAR_W, BAR_H);
    lv_obj_set_pos(inner, 0, 0);
    lv_obj_set_style_bg_opa(inner, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(inner, 0, 0);
    lv_obj_set_style_pad_all(inner, 0, 0);
    lv_obj_clear_flag(inner, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *lb = lv_label_create(inner);
    lv_obj_set_style_text_font(lb, theme_font_body(), 0);
    lv_obj_set_style_text_color(lb, SP_COL_BG, 0);
    lv_label_set_text(lb, label);
    lv_obj_align(lb, LV_ALIGN_LEFT_MID, 20, 0);

    lv_obj_t *vb = lv_label_create(inner);
    lv_obj_set_style_text_font(vb, theme_font_dot_18(), 0);
    lv_obj_set_style_text_color(vb, SP_COL_BG, 0);
    lv_label_set_text(vb, "0");
    lv_obj_align(vb, LV_ALIGN_RIGHT_MID, -20, 0);

    *out_fill = fill;
    *out_val_w = vw;
    *out_val_b = vb;
}

static lv_obj_t *make_tile(lv_obj_t *parent, lv_coord_t x, lv_coord_t y, const char *txt,
                           const char *cap, lv_obj_t **out_txt, lv_obj_t **out_cap,
                           bool is_dot18, lv_event_cb_t cb, bool all_events)
{
    lv_obj_t *tile = lv_btn_create(parent);
    lv_obj_set_size(tile, TILE_SIZE, TILE_SIZE);
    lv_obj_set_pos(tile, x, y);
    lv_obj_set_style_radius(tile, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(tile, SP_COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(tile, SP_COL_LINE, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(tile, 0, 0);
    lv_obj_set_style_shadow_width(tile, 0, 0);
    lv_obj_set_style_pad_all(tile, 0, 0);
    lv_obj_set_style_anim_time(tile, 0, 0);
    lv_obj_add_event_cb(tile, cb, all_events ? LV_EVENT_ALL : LV_EVENT_CLICKED, NULL);

    lv_obj_t *tl = lv_label_create(tile);
    lv_obj_set_style_text_font(tl, is_dot18 ? theme_font_dot_18() : theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(tl, SP_COL_TEXT, 0);
    lv_label_set_text(tl, txt);
    lv_obj_center(tl);
    if (out_txt) *out_txt = tl;

    lv_obj_t *cl = lv_label_create(parent);
    lv_obj_set_width(cl, TILE_SIZE + 10);
    lv_label_set_long_mode(cl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(cl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(cl, theme_font_meta(), 0);
    lv_obj_set_style_text_color(cl, SP_COL_MUTED, 0);
    lv_label_set_text(cl, cap);
    lv_obj_set_pos(cl, x - 5, y + TILE_SIZE + 5);
    if (out_cap) *out_cap = cl;

    return tile;
}

static void add_side_page_dots(lv_obj_t *parent, int active_idx)
{
    lv_obj_t *col = lv_obj_create(parent);
    lv_obj_set_size(col, 12, LV_SIZE_CONTENT);
    lv_obj_set_pos(col, 330, 169);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(col, 0, 0);
    lv_obj_set_style_pad_all(col, 0, 0);
    lv_obj_set_style_pad_row(col, 8, 0);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    (void)theme_make_dot(col, 6, active_idx == 0 ? SP_COL_TEXT : SP_COL_DOT_OFF);
    (void)theme_make_dot(col, 6, active_idx == 1 ? SP_COL_TEXT : SP_COL_DOT_OFF);
}

void quick_settings_set_track(const sp_track *track, bool playing)
{
    if (!g_np_title || !g_np_dot || !g_np_play_btn || !g_np_play_img)
        return;
    g_np_has_track = (track != NULL);
    if (!track) {
        lv_label_set_text(g_np_title, "Not playing");
        lv_obj_set_style_text_color(g_np_title, SP_COL_MUTED, 0);
        lv_obj_set_style_bg_color(g_np_dot, SP_COL_DOT_OFF, 0);
        lv_obj_add_flag(g_np_play_btn, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char stem[SPOTIPLAY_MAX_TEXT];
    lv_label_set_text(g_np_title, library_track_title(track, stem, sizeof(stem)));
    lv_obj_set_style_text_color(g_np_title, SP_COL_TEXT, 0);
    lv_obj_set_style_bg_color(g_np_dot, playing ? SP_COL_RED : SP_COL_MUTED, 0);
    lv_obj_clear_flag(g_np_play_btn, LV_OBJ_FLAG_HIDDEN);
    if (!g_np_has_shown_playing || g_np_shown_playing != playing) {
        g_np_has_shown_playing = true;
        g_np_shown_playing = playing;
        lv_img_set_src(g_np_play_img, playing ? &sp_icon_pause : &sp_icon_play);
    }
}

void quick_settings_refresh(void)
{
    if (!g_panel)
        return;
    update_battery();
    apply_brightness_visual(platform_backlight_get_current());
    apply_volume_visual(ui_get_volume());

    sp_audio_snapshot snap;
    platform_audio_get_snapshot(&snap, NULL);
    quick_settings_set_track(ui_get_current_track(), snap.state == SP_AUDIO_PLAYING);

    sp_eq_store *eq = ui_get_eq_store();
    const sp_settings *s = ui_get_settings();
    unsigned int byp_rate = 0;
    bool bypassed = platform_audio_is_eq_bypassed(&byp_rate);
    const sp_eq_preset *ep = eq_store_active(eq);
    bool eq_active = (ep && ep->id != SP_EQ_OFF_ID && !bypassed);

    if (g_eq_tile && g_eq_txt && g_eq_cap) {
        lv_obj_set_style_bg_color(g_eq_tile, eq_active ? SP_COL_TEXT : SP_COL_SURFACE, 0);
        lv_obj_set_style_text_color(g_eq_txt, eq_active ? SP_COL_BG : SP_COL_TEXT, 0);
        lv_label_set_text(g_eq_cap, bypassed ? "Bypassed" : (ep ? ep->name : "Off"));
    }

    if (g_flt_txt && s)
        lv_label_set_text(g_flt_txt, filter_short(s->dac_filter));

    if (g_sleep_tile && g_sleep_txt) {
        int16_t sm = ui_get_sleep_minutes();
        bool sl_on = (sm != SP_SLEEP_DUR_OFF);
        lv_obj_set_style_bg_color(g_sleep_tile, sl_on ? SP_COL_RED : SP_COL_SURFACE, 0);
        lv_obj_set_style_text_color(g_sleep_txt, sl_on ? SP_COL_BG : SP_COL_TEXT, 0);
        lv_label_set_text(g_sleep_txt, sm == SP_SLEEP_DUR_TRACK ? "Trk" : ui_sleep_label());
    }

    if (g_dre_tile && g_dre_txt && g_dre_cap && s) {
        bool dre_on = (s->dre_enabled != 0);
        lv_obj_set_style_bg_color(g_dre_tile, dre_on ? SP_COL_RED : SP_COL_SURFACE, 0);
        lv_obj_set_style_text_color(g_dre_txt, dre_on ? SP_COL_BG : SP_COL_TEXT, 0);
        lv_label_set_text(g_dre_cap, dre_on ? "On" : "Off");
    }
}

void quick_settings_create(void)
{
    g_panel = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_panel, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_panel, 0, 0);
    lv_obj_set_style_bg_opa(g_panel, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_panel, 0, 0);
    lv_obj_set_style_pad_all(g_panel, 0, 0);
    lv_obj_clear_flag(g_panel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    /* --- STAGE 1: Battery, Home, Settings, Brightness, Volume, Now Playing bar --- */
    g_p1 = lv_obj_create(g_panel);
    lv_obj_set_size(g_p1, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_p1, 0, -SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_style_bg_color(g_p1, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_p1, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_p1, 0, 0);
    lv_obj_set_style_pad_all(g_p1, 0, 0);
    lv_obj_clear_flag(g_p1, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_p1, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *bat_row = lv_obj_create(g_p1);
    lv_obj_set_size(bat_row, LV_SIZE_CONTENT, 24);
    lv_obj_align(bat_row, LV_ALIGN_TOP_MID, 0, 22);
    lv_obj_set_style_bg_opa(bat_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bat_row, 0, 0);
    lv_obj_set_style_pad_all(bat_row, 0, 0);
    lv_obj_set_style_pad_column(bat_row, 4, 0);
    lv_obj_set_flex_flow(bat_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bat_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(bat_row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    g_bat_lbl = lv_label_create(bat_row);
    lv_obj_set_style_text_font(g_bat_lbl, theme_font_dot_18(), 0);
    lv_obj_set_style_text_color(g_bat_lbl, SP_COL_TEXT, 0);
    lv_label_set_text(g_bat_lbl, "82%");

    g_bat_bolt = lv_img_create(bat_row);
    lv_img_set_src(g_bat_bolt, &sp_icon_bolt);
    lv_obj_set_style_img_recolor(g_bat_bolt, SP_COL_TEXT, 0);
    lv_obj_set_style_img_recolor_opa(g_bat_bolt, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_bat_bolt, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *home_b = theme_make_styled_pill(g_p1, "Home", 102, 44,
                                              SP_PILL_SURFACE, on_home_click, NULL);
    lv_obj_set_pos(home_b, 74, 52);
    lv_obj_set_style_text_font(lv_obj_get_child(home_b, 0), theme_font_small(), 0);

    lv_obj_t *set_b = theme_make_styled_pill(g_p1, "Settings", 102, 44,
                                             SP_PILL_SURFACE, on_settings_click, NULL);
    lv_obj_set_pos(set_b, 184, 52);
    lv_obj_set_style_text_font(lv_obj_get_child(set_b, 0), theme_font_small(), 0);

    make_inverted_slider(g_p1, 108, "Brightness", on_bri_touch,
                         &g_bri_fill, &g_bri_val_w, &g_bri_val_b);
    make_inverted_slider(g_p1, 170, "Volume", on_vol_touch,
                         &g_vol_fill, &g_vol_val_w, &g_vol_val_b);

    /* Currently playing bar moved inside Quick Settings right below Volume slider. */
    lv_obj_t *np_bar = lv_obj_create(g_p1);
    lv_obj_set_size(np_bar, NP_BAR_W, NP_BAR_H);
    lv_obj_set_pos(np_bar, NP_BAR_X, NP_BAR_Y);
    lv_obj_set_style_radius(np_bar, NP_BAR_H / 2, 0);
    lv_obj_set_style_bg_color(np_bar, SP_COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(np_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(np_bar, 1, 0);
    lv_obj_set_style_border_color(np_bar, SP_COL_LINE, 0);
    lv_obj_set_style_shadow_width(np_bar, 0, 0);
    lv_obj_set_style_pad_left(np_bar, 16, 0);
    lv_obj_set_style_pad_right(np_bar, 3, 0);
    lv_obj_set_style_pad_ver(np_bar, 0, 0);
    lv_obj_set_style_pad_column(np_bar, 10, 0);
    lv_obj_set_flex_flow(np_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(np_bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(np_bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(np_bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(np_bar, on_np_bar_click, LV_EVENT_CLICKED, NULL);

    g_np_dot = theme_make_dot(np_bar, 8, SP_COL_DOT_OFF);

    g_np_title = lv_label_create(np_bar);
    lv_obj_set_flex_grow(g_np_title, 1);
    lv_label_set_long_mode(g_np_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(g_np_title, theme_font_small(), 0);
    lv_obj_set_style_text_color(g_np_title, SP_COL_MUTED, 0);
    lv_label_set_text(g_np_title, "Not playing");
    lv_obj_clear_flag(g_np_title, LV_OBJ_FLAG_CLICKABLE);

    g_np_play_btn = theme_make_primary_img_btn(np_bar, &sp_icon_play, 44, on_np_play_click, NULL);
    g_np_play_img = lv_obj_get_child(g_np_play_btn, 0);
    lv_obj_add_flag(g_np_play_btn, LV_OBJ_FLAG_HIDDEN);

    add_side_page_dots(g_p1, 0);
    (void)theme_make_sheet_handle(g_p1, 314, on_close_handle, NULL);

    /* --- STAGE 2: EQ, DAC Filter, Sleep, DRE tiles (pulls down over Stage 1) --- */
    g_p2 = lv_obj_create(g_panel);
    lv_obj_set_size(g_p2, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_p2, 0, -SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_style_bg_color(g_p2, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_p2, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_p2, 0, 0);
    lv_obj_set_style_pad_all(g_p2, 0, 0);
    lv_obj_clear_flag(g_p2, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_p2, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *p2_title = lv_label_create(g_p2);
    lv_obj_set_width(p2_title, 160);
    lv_obj_set_style_text_align(p2_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(p2_title, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(p2_title, SP_COL_TEXT, 0);
    lv_label_set_text(p2_title, "CONTROLS");
    lv_obj_align(p2_title, LV_ALIGN_TOP_MID, 0, 48);

    g_eq_tile = make_tile(g_p2, TILE_X0 + TILE_DX * 0, TILE_ROW1_Y, "EQ", "Off",
                          &g_eq_txt, &g_eq_cap, true, on_eq_tile_event, true);
    g_flt_tile = make_tile(g_p2, TILE_X0 + TILE_DX * 1, TILE_ROW1_Y, "LL-F", "Filter",
                           &g_flt_txt, NULL, false, on_flt_tile_click, false);
    g_sleep_tile = make_tile(g_p2, TILE_X0 + TILE_DX * 2, TILE_ROW1_Y, "Off", "Sleep",
                             &g_sleep_txt, NULL, false, on_sleep_tile_click, false);
    g_dre_tile = make_tile(g_p2, TILE_X0 + TILE_DX * 3, TILE_ROW1_Y, "DRE", "Off",
                           &g_dre_txt, &g_dre_cap, false, on_dre_tile_click, false);

    (void)make_tile(g_p2, TILE_X0 + TILE_DX * 0, TILE_ROW2_Y, "SCN", "Scan",
                    NULL, NULL, false, on_scan_tile_click, false);
    lv_obj_t *t_wifi = make_tile(g_p2, TILE_X0 + TILE_DX * 1, TILE_ROW2_Y, "WiFi", "WiFi",
                                 NULL, NULL, false, on_wifi_tile_click, false);
    lv_obj_t *t_bt = make_tile(g_p2, TILE_X0 + TILE_DX * 2, TILE_ROW2_Y, "BT", "Bluetooth",
                               NULL, NULL, false, on_bt_tile_click, false);
    lv_obj_t *t_xfer = make_tile(g_p2, TILE_X0 + TILE_DX * 3, TILE_ROW2_Y, "XFR", "Transfer",
                                 NULL, NULL, false, on_xfer_tile_click, false);
    /* Dim future placeholders slightly so active controls stand out cleanly. */
    lv_obj_set_style_opa(t_wifi, LV_OPA_60, 0);
    lv_obj_set_style_opa(t_bt, LV_OPA_60, 0);
    lv_obj_set_style_opa(t_xfer, LV_OPA_60, 0);

    add_side_page_dots(g_p2, 1);
    (void)theme_make_sheet_handle(g_p2, 314, on_close_handle, NULL);

    lv_obj_add_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
    quick_settings_refresh();
}

void quick_settings_open(void)
{
    if (!g_panel) return;
    set_p2_y_immediate(-SPOTIPLAY_SCREEN_SIZE);
    quick_settings_refresh();
    lv_obj_add_flag(g_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
    animate_p1_to(0, QS_STAGE1, SP_ANIM_SHEET_MS);
}

void quick_settings_close(void)
{
    if (!g_panel || g_state == QS_CLOSED) return;
    if (g_p2 && g_p2_y > -SPOTIPLAY_SCREEN_SIZE) {
        set_p1_y_immediate(-SPOTIPLAY_SCREEN_SIZE);
        animate_p2_to(-SPOTIPLAY_SCREEN_SIZE, QS_CLOSED, SP_ANIM_SHEET_MS);
    } else {
        animate_p1_to(-SPOTIPLAY_SCREEN_SIZE, QS_CLOSED, SP_ANIM_SHEET_MS);
    }
}

bool quick_settings_is_open(void)
{
    return g_state != QS_CLOSED && g_state != QS_CANDIDATE_OPEN1;
}

static void record_velocity(lv_point_t pt)
{
    uint32_t now = lv_tick_get();
    uint32_t dt = now - g_last_tick_ms;
    if (dt >= 10) {
        g_drag_vy = (float)(pt.y - g_last_pt.y) / (float)dt;
        g_last_tick_ms = now;
        g_last_pt = pt;
    }
}

void quick_settings_poll(void)
{
    if (!g_panel) return;
    lv_indev_t *indev = lv_indev_get_next(NULL);
    while (indev && indev->driver && indev->driver->type != LV_INDEV_TYPE_POINTER)
        indev = lv_indev_get_next(indev);
    if (!indev) return;

    bool pressed = (indev->proc.state == LV_INDEV_STATE_PRESSED);
    lv_point_t pt = indev->proc.types.pointer.act_point;

    switch (g_state) {
    case QS_CLOSED:
        if (!g_was_pressed && pressed) {
            bool blocked = platform_screen_is_off() ||
                           overlays_is_open() ||
                           screen_settings_is_modal_open() ||
                           lv_scr_act() == screen_eq_obj() ||
                           pt.y >= QS_TOP_ZONE_PX;
            if (!blocked && lv_scr_act() == screen_nowplaying_obj())
                blocked = screen_nowplaying_blocks_qs(pt.x, pt.y);
            if (!blocked) {
                g_state = QS_CANDIDATE_OPEN1;
                g_start_pt = pt;
                g_last_pt = pt;
                g_last_tick_ms = lv_tick_get();
                g_drag_vy = 0.0f;
            }
        }
        break;

    case QS_CANDIDATE_OPEN1:
        if (!pressed) {
            g_state = QS_CLOSED;
        } else {
            int dx = pt.x - g_start_pt.x;
            int dy = pt.y - g_start_pt.y;
            if (dy >= QS_OPEN_COMMIT && dy * 10 > abs(dx) * 14) {
                /* Shield underlying screen immediately so drag never leaks onto NP seek arc. */
                lv_obj_add_flag(g_panel, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(g_panel);
                lv_indev_reset(indev, NULL);
                indev->proc.types.pointer.gesture_sent = 1;
                set_p2_y_immediate(-SPOTIPLAY_SCREEN_SIZE);
                quick_settings_refresh();
                g_state = QS_PULL_P1_OPEN;
                set_p1_y_immediate(-SPOTIPLAY_SCREEN_SIZE + dy);
            } else if (abs(dx) >= QS_OPEN_COMMIT || dy <= -14) {
                g_state = QS_CLOSED;
            }
        }
        break;

    case QS_PULL_P1_OPEN:
        if (pressed) {
            record_velocity(pt);
            int dy = pt.y - g_start_pt.y;
            set_p1_y_immediate(-SPOTIPLAY_SCREEN_SIZE + (dy > 0 ? dy : 0));
        } else {
            if (g_p1_y >= QS_OPEN_THRESH || g_drag_vy > 0.30f)
                animate_p1_to(0, QS_STAGE1, SP_ANIM_SHEET_MS);
            else
                animate_p1_to(-SPOTIPLAY_SCREEN_SIZE, QS_CLOSED, SP_ANIM_ROW_MS);
        }
        break;

    case QS_STAGE1:
        if (!g_was_pressed && pressed) {
            g_state = QS_CANDIDATE_S1;
            g_start_pt = pt;
            g_last_pt = pt;
            g_last_tick_ms = lv_tick_get();
            g_drag_vy = 0.0f;
        }
        break;

    case QS_CANDIDATE_S1:
        if (!pressed) {
            g_state = QS_STAGE1;
        } else {
            int dx = pt.x - g_start_pt.x;
            int dy = pt.y - g_start_pt.y;
            if (dy >= QS_STAGE_COMMIT && dy * 10 > abs(dx) * 14) {
                lv_indev_reset(indev, NULL);
                lv_obj_move_foreground(g_p2);
                g_state = QS_PULL_P2_OPEN;
                set_p2_y_immediate(-SPOTIPLAY_SCREEN_SIZE + dy);
            } else if (dy <= -QS_STAGE_COMMIT && (-dy) * 10 > abs(dx) * 14) {
                lv_indev_reset(indev, NULL);
                g_state = QS_PULL_P1_CLOSE;
                set_p1_y_immediate((lv_coord_t)dy);
            } else if (abs(dx) >= 12) {
                g_state = QS_STAGE1;
            }
        }
        break;

    case QS_PULL_P1_CLOSE:
        if (pressed) {
            record_velocity(pt);
            int dy = pt.y - g_start_pt.y;
            set_p1_y_immediate(dy > 0 ? 0 : (lv_coord_t)dy);
        } else {
            if (g_p1_y <= QS_CLOSE_THRESH || g_drag_vy < -0.30f)
                animate_p1_to(-SPOTIPLAY_SCREEN_SIZE, QS_CLOSED, SP_ANIM_SHEET_MS);
            else
                animate_p1_to(0, QS_STAGE1, SP_ANIM_ROW_MS);
        }
        break;

    case QS_PULL_P2_OPEN:
        if (pressed) {
            record_velocity(pt);
            int dy = pt.y - g_start_pt.y;
            set_p2_y_immediate(-SPOTIPLAY_SCREEN_SIZE + (dy > 0 ? dy : 0));
        } else {
            if (g_p2_y >= QS_OPEN_THRESH || g_drag_vy > 0.30f)
                animate_p2_to(0, QS_STAGE2, SP_ANIM_SHEET_MS);
            else
                animate_p2_to(-SPOTIPLAY_SCREEN_SIZE, QS_STAGE1, SP_ANIM_ROW_MS);
        }
        break;

    case QS_STAGE2:
        if (!g_was_pressed && pressed) {
            g_state = QS_CANDIDATE_S2;
            g_start_pt = pt;
            g_last_pt = pt;
            g_last_tick_ms = lv_tick_get();
            g_drag_vy = 0.0f;
        }
        break;

    case QS_CANDIDATE_S2:
        if (!pressed) {
            g_state = QS_STAGE2;
        } else {
            int dx = pt.x - g_start_pt.x;
            int dy = pt.y - g_start_pt.y;
            if (dy <= -QS_STAGE_COMMIT && (-dy) * 10 > abs(dx) * 14) {
                lv_indev_reset(indev, NULL);
                g_state = QS_PULL_P2_CLOSE;
                set_p2_y_immediate((lv_coord_t)dy);
            } else if (abs(dx) >= 12 || dy >= 24) {
                g_state = QS_STAGE2;
            }
        }
        break;

    case QS_PULL_P2_CLOSE:
        if (pressed) {
            record_velocity(pt);
            int dy = pt.y - g_start_pt.y;
            set_p2_y_immediate(dy > 0 ? 0 : (lv_coord_t)dy);
        } else {
            if (g_p2_y <= QS_CLOSE_THRESH || g_drag_vy < -0.30f)
                animate_p2_to(-SPOTIPLAY_SCREEN_SIZE, QS_STAGE1, SP_ANIM_SHEET_MS);
            else
                animate_p2_to(0, QS_STAGE2, SP_ANIM_ROW_MS);
        }
        break;
    }

    g_was_pressed = pressed;
    if ((g_state == QS_STAGE1 || g_state == QS_STAGE2) && lv_tick_elaps(g_last_bat_ms) >= 10000U)
        update_battery();
}
