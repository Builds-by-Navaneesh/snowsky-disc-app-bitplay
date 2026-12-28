#include "ui.h"
#include "core/eq.h"
#include "core/settings.h"
#include "core/version.h"
#include "platform/platform.h"
#include "ui/icons.h"
#include "ui/rim_scroll.h"
#include "ui/theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SL_W 288
#define SL_H  56
#define SET_SLOT_H   60
#define SET_ROW_H_MIN 46
#define SET_ROW_H_MAX 58
#define SET_ROW_W_MIN 264
#define SET_ROW_W_MAX 312
#define SET_MAX_ROWS 48

typedef enum {
    SET_CHOICE_NONE = 0,
    SET_CHOICE_SCREEN_OFF,
    SET_CHOICE_ROTATION,
    SET_CHOICE_SLEEP_DUR,
    SET_CHOICE_AUTO_OFF,
    SET_CHOICE_PLAY_MODE,
    SET_CHOICE_EQ,
    SET_CHOICE_FILTER,
    SET_CHOICE_BTN,
} set_choice_kind;

typedef enum {
    SET_SLIDER_NONE = 0,
    SET_SLIDER_BRIGHTNESS,
    SET_SLIDER_MAX_VOL,
    SET_SLIDER_BALANCE,
} set_slider_kind;

static lv_obj_t *g_scr;
static lv_obj_t *g_list;
static lv_obj_t *g_focus_holders[SET_MAX_ROWS];
static lv_obj_t *g_focus_cards[SET_MAX_ROWS];
static lv_obj_t *g_focus_lbls[SET_MAX_ROWS];
static bool g_focus_is_header[SET_MAX_ROWS];
static bool g_focus_is_danger[SET_MAX_ROWS];
static int g_focus_count;

static lv_obj_t *g_val_bri;
static lv_obj_t *g_val_scroff;
static lv_obj_t *g_val_rot;
static lv_obj_t *g_val_sleep;
static lv_obj_t *g_val_sleep_act;
static lv_obj_t *g_val_autooff;
static lv_obj_t *g_val_playmode;
static lv_obj_t *g_val_resume;
static lv_obj_t *g_val_gapless;
static lv_obj_t *g_val_maxvol;
static lv_obj_t *g_val_balance;
static lv_obj_t *g_val_eq;
static lv_obj_t *g_val_filter;
static lv_obj_t *g_val_dre;
static lv_obj_t *g_val_btn[7];
static lv_obj_t *g_val_rescan_launch;
static lv_obj_t *g_val_tracks;
static lv_obj_t *g_val_sd;
static lv_obj_t *g_val_bat;

/* Full-screen Nothing choice picker. */
static lv_obj_t *g_choice_modal;
static lv_obj_t *g_choice_title;
static lv_obj_t *g_choice_list;
static set_choice_kind g_choice_kind;
static int g_choice_btn_slot;

/* Full-screen Nothing slider modal (Quick Settings clipped white-fill style). */
static lv_obj_t *g_slider_modal;
static lv_obj_t *g_slider_title;
static lv_obj_t *g_slider_big;
static lv_obj_t *g_slider_unit;
static lv_obj_t *g_slider_lbl_w;
static lv_obj_t *g_slider_lbl_b;
static lv_obj_t *g_slider_val_w;
static lv_obj_t *g_slider_val_b;
static lv_obj_t *g_slider_fill;
static int32_t g_slider_cur;
static int32_t g_slider_min;
static int32_t g_slider_max;
static set_slider_kind g_slider_kind;

/* Full-screen rotation confirmation modal (10 s auto-revert). */
static lv_obj_t *g_rot_modal;
static lv_obj_t *g_rot_lbl;
static bool g_rot_pending;
static uint8_t g_rot_prev;
static uint8_t g_rot_new;
static uint32_t g_rot_deadline_ms;
static int g_rot_last_sec = -1;

static const uint16_t g_scroff_vals[] = { 30, 60, 120, 300, 600, 1800, 0 };
static const char *const g_scroff_lbls[] = { "30s", "1m", "2m", "5m", "10m", "30m", "Never" };

static const int16_t g_sleep_vals[] = { 0, 10, 15, 20, 30, 45, 60, 90, 120, SP_SLEEP_DUR_TRACK };
static const char *const g_sleep_lbls[] = {
    "Off", "10m", "15m", "20m", "30m", "45m", "60m", "90m", "120m", "End of track"
};

static const uint16_t g_autooff_vals[] = { 0, 5, 10, 15, 30, 60, 120 };
static const char *const g_autooff_lbls[] = { "Off", "5m", "10m", "15m", "30m", "60m", "120m" };

static const char *const g_rot_lbls[] = { "0° (Default)", "90°", "180°", "270°" };
static const char *const g_rot_short[] = { "0°", "90°", "180°", "270°" };

static const char *const g_playmode_lbls[] = {
    "In order", "Shuffle", "Repeat one", "Repeat all", "Play once"
};

static bool is_dot_value(const char *s)
{
    if (!s || !s[0]) return false;
    size_t len = strlen(s);
    if (len > 6) return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x80) return false;
    }
    return true;
}

static void set_row_value(lv_obj_t *lbl, const char *text)
{
    if (!lbl) return;
    const char *s = text ? text : "";
    lv_obj_set_style_text_font(lbl, is_dot_value(s) ? theme_font_dot_18() : theme_font_small(), 0);
    lv_label_set_text(lbl, s);
}

static const char *screen_off_text(uint16_t sec)
{
    for (size_t i = 0; i < sizeof(g_scroff_vals) / sizeof(g_scroff_vals[0]); ++i) {
        if (sec == g_scroff_vals[i])
            return g_scroff_lbls[i];
    }
    return "1m";
}

static const char *auto_off_text(uint16_t min)
{
    for (size_t i = 0; i < sizeof(g_autooff_vals) / sizeof(g_autooff_vals[0]); ++i) {
        if (min == g_autooff_vals[i])
            return g_autooff_lbls[i];
    }
    return "Off";
}

static void format_balance(int bal, char *out, size_t out_size)
{
    if (bal == 0)
        snprintf(out, out_size, "C");
    else if (bal < 0)
        snprintf(out, out_size, "L%d", -bal);
    else
        snprintf(out, out_size, "R%d", bal);
}

static void format_gb_tenths(uint64_t bytes, char *out, size_t out_size)
{
    uint64_t mb = bytes / (1024ULL * 1024ULL);
    if (mb >= 1024ULL) {
        uint64_t gb10 = (mb * 10ULL) / 1024ULL;
        snprintf(out, out_size, "%llu.%llu GB",
                 (unsigned long long)(gb10 / 10ULL),
                 (unsigned long long)(gb10 % 10ULL));
    } else {
        snprintf(out, out_size, "%llu MB", (unsigned long long)mb);
    }
}

static void close_choice_modal(void)
{
    if (g_choice_modal)
        lv_obj_add_flag(g_choice_modal, LV_OBJ_FLAG_HIDDEN);
    g_choice_kind = SET_CHOICE_NONE;
}

static void close_slider_modal(void)
{
    if (g_slider_modal)
        lv_obj_add_flag(g_slider_modal, LV_OBJ_FLAG_HIDDEN);
    g_slider_kind = SET_SLIDER_NONE;
}

static void finish_rotation(bool keep)
{
    g_rot_pending = false;
    g_rot_last_sec = -1;
    if (g_rot_modal)
        lv_obj_add_flag(g_rot_modal, LV_OBJ_FLAG_HIDDEN);
    if (keep) {
        ui_set_rotation(g_rot_new, true);
        ui_show_toast("Rotation saved");
    } else {
        platform_display_set_rotation(g_rot_prev);
        ui_show_toast("Rotation reverted");
    }
    screen_settings_refresh();
}

void screen_settings_show_rotation_confirm(uint8_t prev_rot, uint8_t new_rot)
{
    if (!g_rot_modal) return;
    g_rot_prev = prev_rot & 3U;
    g_rot_new = new_rot & 3U;
    g_rot_pending = true;
    g_rot_deadline_ms = lv_tick_get() + 10000U;
    g_rot_last_sec = 10;
    platform_display_set_rotation(g_rot_new);
    lv_label_set_text(g_rot_lbl, "Keep rotation?\nReverting in 10s");
    lv_obj_clear_flag(g_rot_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_rot_modal);
    theme_anim_y_from(g_rot_modal, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
}

bool screen_settings_is_modal_open(void)
{
    if (g_choice_modal && !lv_obj_has_flag(g_choice_modal, LV_OBJ_FLAG_HIDDEN)) return true;
    if (g_slider_modal && !lv_obj_has_flag(g_slider_modal, LV_OBJ_FLAG_HIDDEN)) return true;
    if (g_rot_modal && !lv_obj_has_flag(g_rot_modal, LV_OBJ_FLAG_HIDDEN)) return true;
    return false;
}

void screen_settings_poll(void)
{
    if (!g_rot_pending) return;
    int32_t rem_ms = (int32_t)(g_rot_deadline_ms - lv_tick_get());
    if (rem_ms <= 0) {
        finish_rotation(false);
        return;
    }
    int sec = (rem_ms + 999) / 1000;
    if (sec != g_rot_last_sec && g_rot_lbl) {
        g_rot_last_sec = sec;
        lv_label_set_text_fmt(g_rot_lbl, "Keep rotation?\nReverting in %ds", sec);
    }
}

void screen_settings_refresh(void)
{
    if (!g_scr) return;
    const sp_settings *s = ui_get_settings();
    if (!s) return;

    char buf[40];
    snprintf(buf, sizeof(buf), "%u%%", platform_backlight_get_current());
    set_row_value(g_val_bri, buf);
    set_row_value(g_val_scroff, screen_off_text(s->screen_off_sec));
    set_row_value(g_val_rot, g_rot_short[s->rotation & 3U]);
    set_row_value(g_val_sleep, ui_sleep_label());
    set_row_value(g_val_sleep_act, s->sleep_action == SP_SLEEP_ACT_POWEROFF ? "Power off" : "Pause");
    set_row_value(g_val_autooff, auto_off_text(s->auto_off_min));
    {
        uint8_t pm = s->play_mode <= SP_PLAY_ONCE ? s->play_mode : 0;
        set_row_value(g_val_playmode, g_playmode_lbls[pm]);
    }
    set_row_value(g_val_resume, s->resume_mode == SP_RESUME_START ? "Start" : "Exact");
    set_row_value(g_val_gapless, s->gapless ? "On" : "Off");
    snprintf(buf, sizeof(buf), "%u%%", ui_get_max_volume());
    set_row_value(g_val_maxvol, buf);
    format_balance(s->balance, buf, sizeof(buf));
    set_row_value(g_val_balance, buf);
    {
        const sp_eq_preset *ep = eq_store_active(ui_get_eq_store());
        set_row_value(g_val_eq, ep ? ep->name : "Off");
    }
    set_row_value(g_val_filter, eq_filter_label(s->dac_filter));
    set_row_value(g_val_dre, s->dre_enabled ? "On" : "Off");
    set_row_value(g_val_btn[0], settings_btn_action_label((sp_btn_action)s->btn_play_1));
    set_row_value(g_val_btn[1], settings_btn_action_label((sp_btn_action)s->btn_play_2));
    set_row_value(g_val_btn[2], settings_btn_action_label((sp_btn_action)s->btn_play_3));
    set_row_value(g_val_btn[3], settings_btn_action_label((sp_btn_action)s->btn_volup_1));
    set_row_value(g_val_btn[4], settings_btn_action_label((sp_btn_action)s->btn_volup_2));
    set_row_value(g_val_btn[5], settings_btn_action_label((sp_btn_action)s->btn_voldn_1));
    set_row_value(g_val_btn[6], settings_btn_action_label((sp_btn_action)s->btn_voldn_2));
    set_row_value(g_val_rescan_launch, s->rescan_on_launch ? "On" : "Off");

    const sp_library *lib = ui_get_library();
    snprintf(buf, sizeof(buf), "%u", (unsigned int)(lib ? lib->count : 0));
    set_row_value(g_val_tracks, buf);
    if (g_val_sd) {
        uint64_t free_b = 0, total_b = 0;
        if (lib && platform_sd_free_bytes(lib->music_root, &free_b, &total_b)) {
            char fb[24];
            format_gb_tenths(free_b, fb, sizeof(fb));
            set_row_value(g_val_sd, fb);
        } else {
            set_row_value(g_val_sd, "Unknown");
        }
    }
    if (g_val_bat) {
        unsigned int pct = 0;
        bool chg = false;
        if (platform_battery_get(&pct, &chg)) {
            snprintf(buf, sizeof(buf), chg ? "%u%%+" : "%u%%", pct);
            set_row_value(g_val_bat, buf);
        } else {
            set_row_value(g_val_bat, "Unknown");
        }
    }
}

static void on_back_click(lv_event_t *e)
{
    (void)e;
    close_choice_modal();
    close_slider_modal();
    ui_close_settings();
}

static void on_settings_gesture(lv_event_t *e)
{
    (void)e;
    if (screen_settings_is_modal_open())
        return;
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev)
        return;
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_RIGHT) {
#if !UI_SCREEN_ANIM
        ui_close_settings();
#endif
    }
}

static void on_choice_item_click(lv_event_t *e)
{
    int val = (int)(intptr_t)lv_event_get_user_data(e);
    set_choice_kind kind = g_choice_kind;
    close_choice_modal();

    switch (kind) {
    case SET_CHOICE_SCREEN_OFF:
        ui_set_screen_off_sec((uint16_t)val);
        break;
    case SET_CHOICE_ROTATION: {
        uint8_t cur = ui_get_settings()->rotation & 3U;
        uint8_t next = (uint8_t)(val & 3);
        if (next != cur)
            screen_settings_show_rotation_confirm(cur, next);
        break;
    }
    case SET_CHOICE_SLEEP_DUR:
        ui_set_sleep_minutes((int16_t)val);
        break;
    case SET_CHOICE_AUTO_OFF:
        ui_set_auto_off_min((uint16_t)val);
        break;
    case SET_CHOICE_PLAY_MODE:
        ui_set_play_mode((sp_play_mode)val);
        break;
    case SET_CHOICE_EQ:
        ui_eq_select_preset((uint32_t)val);
        quick_settings_refresh();
        break;
    case SET_CHOICE_FILTER:
        ui_set_dac_filter((unsigned int)val);
        quick_settings_refresh();
        break;
    case SET_CHOICE_BTN:
        ui_set_btn_action(g_choice_btn_slot, (sp_btn_action)val);
        break;
    default:
        break;
    }
    screen_settings_refresh();
}

static void add_choice_row(const char *label, bool active, intptr_t val)
{
    lv_obj_t *b = theme_make_styled_pill(g_choice_list, label, SP_ROW_W, 52,
                                         active ? SP_PILL_PRIMARY : SP_PILL_SURFACE,
                                         on_choice_item_click, (void *)val);
    lv_obj_t *lbl = lv_obj_get_child(b, 0);
    lv_obj_set_width(lbl, SP_ROW_W - 40);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
}

static void open_choice_modal(const char *title, set_choice_kind kind)
{
    if (!g_choice_modal || !g_choice_list) return;
    g_choice_kind = kind;
    lv_label_set_text(g_choice_title, title);
    lv_obj_clean(g_choice_list);

    const sp_settings *s = ui_get_settings();
    if (kind == SET_CHOICE_SCREEN_OFF) {
        for (size_t i = 0; i < sizeof(g_scroff_vals) / sizeof(g_scroff_vals[0]); ++i)
            add_choice_row(g_scroff_lbls[i], s->screen_off_sec == g_scroff_vals[i], g_scroff_vals[i]);
    } else if (kind == SET_CHOICE_ROTATION) {
        for (int i = 0; i < 4; ++i)
            add_choice_row(g_rot_lbls[i], (s->rotation & 3U) == (unsigned int)i, i);
    } else if (kind == SET_CHOICE_SLEEP_DUR) {
        int cur = ui_get_sleep_minutes();
        for (size_t i = 0; i < sizeof(g_sleep_vals) / sizeof(g_sleep_vals[0]); ++i)
            add_choice_row(g_sleep_lbls[i], cur == g_sleep_vals[i], g_sleep_vals[i]);
    } else if (kind == SET_CHOICE_AUTO_OFF) {
        for (size_t i = 0; i < sizeof(g_autooff_vals) / sizeof(g_autooff_vals[0]); ++i)
            add_choice_row(g_autooff_lbls[i], s->auto_off_min == g_autooff_vals[i], g_autooff_vals[i]);
    } else if (kind == SET_CHOICE_PLAY_MODE) {
        for (int i = 0; i <= SP_PLAY_ONCE; ++i)
            add_choice_row(g_playmode_lbls[i], s->play_mode == (uint8_t)i, i);
    } else if (kind == SET_CHOICE_EQ) {
        sp_eq_store *eq = ui_get_eq_store();
        for (size_t i = 0; i < eq_builtin_count(); ++i) {
            const sp_eq_preset *p = eq_builtin_at(i);
            add_choice_row(p->name, eq && eq->active_id == p->id, (intptr_t)p->id);
        }
        for (size_t i = 0; eq && i < eq->custom_count; ++i) {
            const sp_eq_preset *p = &eq->custom[i];
            add_choice_row(p->name, eq->active_id == p->id, (intptr_t)p->id);
        }
    } else if (kind == SET_CHOICE_FILTER) {
        for (unsigned int f = 0; f < SP_EQ_FILTER_COUNT; ++f)
            add_choice_row(eq_filter_label(f), s->dac_filter == f, (intptr_t)f);
    } else if (kind == SET_CHOICE_BTN) {
        uint8_t cur_act = 0;
        switch (g_choice_btn_slot) {
        case 0: cur_act = s->btn_play_1; break;
        case 1: cur_act = s->btn_play_2; break;
        case 2: cur_act = s->btn_play_3; break;
        case 3: cur_act = s->btn_volup_1; break;
        case 4: cur_act = s->btn_volup_2; break;
        case 5: cur_act = s->btn_voldn_1; break;
        case 6: cur_act = s->btn_voldn_2; break;
        default: break;
        }
        for (int a = 0; a < (int)SP_BTN_ACTION_COUNT; ++a)
            add_choice_row(settings_btn_action_label((sp_btn_action)a), cur_act == (uint8_t)a, a);
    }

    lv_obj_scroll_to_y(g_choice_list, 0, LV_ANIM_OFF);
    lv_obj_clear_flag(g_choice_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_choice_modal);
    theme_anim_y_from(g_choice_modal, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
}

static void apply_slider_visual(int32_t val)
{
    if (val < g_slider_min) val = g_slider_min;
    if (val > g_slider_max) val = g_slider_max;
    g_slider_cur = val;

    int32_t span = g_slider_max - g_slider_min;
    lv_coord_t fill_w = SL_H;
    if (span > 0)
        fill_w = (lv_coord_t)(SL_H + ((val - g_slider_min) * (SL_W - SL_H)) / span);
    if (g_slider_fill)
        lv_obj_set_width(g_slider_fill, fill_w);

    char vbuf[24];
    char sbuf[24];
    if (g_slider_kind == SET_SLIDER_BRIGHTNESS) {
        snprintf(vbuf, sizeof(vbuf), "%d", (int)val);
        snprintf(sbuf, sizeof(sbuf), "%d", (int)val);
        if (g_slider_big) lv_obj_set_style_text_font(g_slider_big, theme_font_dot_30(), 0);
        if (g_slider_unit) {
            lv_label_set_text(g_slider_unit, "%");
            lv_obj_clear_flag(g_slider_unit, LV_OBJ_FLAG_HIDDEN);
        }
    } else if (g_slider_kind == SET_SLIDER_MAX_VOL) {
        snprintf(vbuf, sizeof(vbuf), "%d", (int)(val * 5));
        snprintf(sbuf, sizeof(sbuf), "%d", (int)(val * 5));
        if (g_slider_big) lv_obj_set_style_text_font(g_slider_big, theme_font_dot_30(), 0);
        if (g_slider_unit) {
            lv_label_set_text(g_slider_unit, "%");
            lv_obj_clear_flag(g_slider_unit, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        format_balance((int)val, vbuf, sizeof(vbuf));
        snprintf(sbuf, sizeof(sbuf), "%s", vbuf);
        if (g_slider_big) lv_obj_set_style_text_font(g_slider_big, theme_font_dot_18(), 0);
        if (g_slider_unit) lv_obj_add_flag(g_slider_unit, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_slider_big) lv_label_set_text(g_slider_big, vbuf);
    if (g_slider_val_w) lv_label_set_text(g_slider_val_w, sbuf);
    if (g_slider_val_b) lv_label_set_text(g_slider_val_b, sbuf);
}

static void on_slider_touch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    lv_obj_t *bar = lv_event_get_current_target(e);
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        lv_coord_t rel_x = pt.x - bar->coords.x1;
        int32_t span = g_slider_max - g_slider_min;
        int32_t val = g_slider_min + (rel_x * span + SL_W / 2) / SL_W;
        apply_slider_visual(val);
        if (g_slider_kind == SET_SLIDER_BRIGHTNESS)
            platform_backlight_set((unsigned int)g_slider_cur);
        else if (g_slider_kind == SET_SLIDER_BALANCE)
            platform_audio_set_balance((int)g_slider_cur);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_slider_kind == SET_SLIDER_BRIGHTNESS) {
            ui_set_brightness((unsigned int)g_slider_cur);
            quick_settings_refresh();
        } else if (g_slider_kind == SET_SLIDER_MAX_VOL) {
            ui_set_max_volume((unsigned int)(g_slider_cur * 5));
            quick_settings_refresh();
        } else if (g_slider_kind == SET_SLIDER_BALANCE) {
            ui_set_balance((int)g_slider_cur);
        }
        screen_settings_refresh();
    }
}

static void open_slider_modal(const char *title_upper, const char *bar_label, set_slider_kind kind)
{
    if (!g_slider_modal) return;
    g_slider_kind = kind;
    lv_label_set_text(g_slider_title, title_upper);
    lv_label_set_text(g_slider_lbl_w, bar_label);
    lv_label_set_text(g_slider_lbl_b, bar_label);

    const sp_settings *s = ui_get_settings();
    if (kind == SET_SLIDER_BRIGHTNESS) {
        g_slider_min = 10;
        g_slider_max = 100;
        apply_slider_visual((int32_t)platform_backlight_get_current());
    } else if (kind == SET_SLIDER_MAX_VOL) {
        g_slider_min = 4;  /* 20% */
        g_slider_max = 20; /* 100% in 5% steps */
        apply_slider_visual((int32_t)(ui_get_max_volume() / 5U));
    } else {
        g_slider_min = SP_BALANCE_MIN;
        g_slider_max = SP_BALANCE_MAX;
        apply_slider_visual(s ? (int32_t)s->balance : 0);
    }

    lv_obj_clear_flag(g_slider_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_slider_modal);
    theme_anim_y_from(g_slider_modal, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
}

static void on_choice_close(lv_event_t *e) { (void)e; close_choice_modal(); }
static void on_slider_close(lv_event_t *e) { (void)e; close_slider_modal(); screen_settings_refresh(); }
static void on_rot_keep(lv_event_t *e) { (void)e; finish_rotation(true); }
static void on_rot_cancel(lv_event_t *e) { (void)e; finish_rotation(false); }

/* Row click handlers. */
static void on_row_bri(lv_event_t *e) { (void)e; open_slider_modal("BRIGHTNESS", "Brightness", SET_SLIDER_BRIGHTNESS); }
static void on_row_scroff(lv_event_t *e) { (void)e; open_choice_modal("SCREEN-OFF", SET_CHOICE_SCREEN_OFF); }
static void on_row_rot(lv_event_t *e) { (void)e; open_choice_modal("ROTATION", SET_CHOICE_ROTATION); }
static void on_row_sleep(lv_event_t *e) { (void)e; open_choice_modal("SLEEP TIMER", SET_CHOICE_SLEEP_DUR); }
static void on_row_sleep_act(lv_event_t *e)
{
    (void)e;
    const sp_settings *s = ui_get_settings();
    ui_set_sleep_action(s->sleep_action == SP_SLEEP_ACT_PAUSE
                            ? SP_SLEEP_ACT_POWEROFF
                            : SP_SLEEP_ACT_PAUSE);
    screen_settings_refresh();
}
static void on_row_autooff(lv_event_t *e) { (void)e; open_choice_modal("AUTO OFF", SET_CHOICE_AUTO_OFF); }
static void on_row_poweroff(lv_event_t *e) { (void)e; ui_prompt_poweroff(); }
static void on_row_playmode(lv_event_t *e) { (void)e; open_choice_modal("PLAY MODE", SET_CHOICE_PLAY_MODE); }
static void on_row_resume(lv_event_t *e)
{
    (void)e;
    const sp_settings *s = ui_get_settings();
    ui_set_resume_mode(s->resume_mode == SP_RESUME_EXACT ? SP_RESUME_START : SP_RESUME_EXACT);
    screen_settings_refresh();
}
static void on_row_gapless(lv_event_t *e)
{
    (void)e;
    ui_set_gapless(!ui_get_settings()->gapless);
    screen_settings_refresh();
}
static void on_row_maxvol(lv_event_t *e) { (void)e; open_slider_modal("VOLUME LIMIT", "Max volume", SET_SLIDER_MAX_VOL); }
static void on_row_balance(lv_event_t *e) { (void)e; open_slider_modal("BALANCE", "L / R", SET_SLIDER_BALANCE); }
static void on_row_eq(lv_event_t *e) { (void)e; open_choice_modal("EQ PRESET", SET_CHOICE_EQ); }
static void on_row_edit_eq(lv_event_t *e) { (void)e; ui_open_eq_editor(); }
static void on_row_filter(lv_event_t *e) { (void)e; open_choice_modal("DAC FILTER", SET_CHOICE_FILTER); }
static void on_row_dre(lv_event_t *e)
{
    (void)e;
    ui_set_dre(!ui_get_settings()->dre_enabled);
    quick_settings_refresh();
    screen_settings_refresh();
}
static void open_btn_picker(int slot, const char *title)
{
    g_choice_btn_slot = slot;
    open_choice_modal(title, SET_CHOICE_BTN);
}
static void on_row_btn_p1(lv_event_t *e) { (void)e; open_btn_picker(0, "PLAY 1X"); }
static void on_row_btn_p2(lv_event_t *e) { (void)e; open_btn_picker(1, "PLAY 2X"); }
static void on_row_btn_p3(lv_event_t *e) { (void)e; open_btn_picker(2, "PLAY 3X"); }
static void on_row_btn_vu1(lv_event_t *e) { (void)e; open_btn_picker(3, "VOL+ 1X"); }
static void on_row_btn_vu2(lv_event_t *e) { (void)e; open_btn_picker(4, "VOL+ 2X"); }
static void on_row_btn_vd1(lv_event_t *e) { (void)e; open_btn_picker(5, "VOL- 1X"); }
static void on_row_btn_vd2(lv_event_t *e) { (void)e; open_btn_picker(6, "VOL- 2X"); }
static void on_row_rescan_now(lv_event_t *e) { (void)e; ui_rescan_library(); screen_settings_refresh(); }
static void on_row_rescan_launch(lv_event_t *e)
{
    (void)e;
    ui_set_rescan_on_launch(!ui_get_settings()->rescan_on_launch);
    screen_settings_refresh();
}
static void on_row_reset(lv_event_t *e) { (void)e; ui_prompt_reset_settings(); }

static void apply_settings_focus(void)
{
    for (int i = 0; i < g_focus_count; ++i) {
        lv_obj_t *h = g_focus_holders[i];
        if (!h) continue;
        lv_coord_t mid_y = (h->coords.y1 + h->coords.y2) / 2;
        float dist = fabsf((float)(mid_y - 180));
        float edge_t = dist / 185.0f;
        if (edge_t > 1.0f) edge_t = 1.0f;
        lv_obj_set_style_opa(h, (lv_opa_t)(255.0f - edge_t * 115.0f), 0);

        if (g_focus_is_header[i] || !g_focus_cards[i])
            continue;
        float norm = dist / (float)SET_SLOT_H;
        if (norm > 1.0f) norm = 1.0f;
        float f = 1.0f - norm * norm * (3.0f - 2.0f * norm);
        lv_coord_t rh = (lv_coord_t)(SET_ROW_H_MIN + (int)(f * (float)(SET_ROW_H_MAX - SET_ROW_H_MIN) + 0.5f));
        lv_coord_t rw = (lv_coord_t)(SET_ROW_W_MIN + (int)(f * (float)(SET_ROW_W_MAX - SET_ROW_W_MIN) + 0.5f));
        lv_obj_set_size(g_focus_cards[i], rw, rh);
        lv_obj_set_style_radius(g_focus_cards[i], rh / 2, 0);
        lv_obj_set_style_bg_color(g_focus_cards[i], SP_COL_SURFACE, 0);
        lv_obj_set_style_bg_opa(g_focus_cards[i], (lv_opa_t)(f * 255.0f), 0);
        if (g_focus_lbls[i] && !g_focus_is_danger[i]) {
            bool sel = (f >= 0.45f);
            lv_obj_set_style_text_color(g_focus_lbls[i], sel ? SP_COL_TEXT : SP_COL_TEXT_2, 0);
        }
    }
}

static void on_settings_list_scroll(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCROLL || code == LV_EVENT_SCROLL_END)
        apply_settings_focus();
}

static bool settings_rim_blocked(void)
{
    return screen_settings_is_modal_open();
}

static void add_section_header(const char *text)
{
    lv_obj_t *lbl = lv_label_create(g_list);
    lv_obj_set_width(lbl, SP_ROW_W);
    lv_obj_set_style_text_font(lbl, theme_font_meta(), 0);
    lv_obj_set_style_text_color(lbl, SP_COL_MUTED, 0);
    lv_obj_set_style_pad_top(lbl, 12, 0);
    lv_obj_set_style_pad_bottom(lbl, 2, 0);
    lv_obj_set_style_pad_left(lbl, 22, 0);
    lv_label_set_text(lbl, text);
    if (g_focus_count < SET_MAX_ROWS) {
        g_focus_holders[g_focus_count] = lbl;
        g_focus_cards[g_focus_count] = NULL;
        g_focus_lbls[g_focus_count] = NULL;
        g_focus_is_header[g_focus_count] = true;
        g_focus_is_danger[g_focus_count] = false;
        ++g_focus_count;
    }
}

static lv_obj_t *add_setting_row(const char *label, const char *init_val,
                                 bool show_chevron, bool danger, lv_event_cb_t cb)
{
    lv_obj_t *holder = lv_obj_create(g_list);
    lv_obj_set_size(holder, SPOTIPLAY_SCREEN_SIZE, SET_SLOT_H);
    lv_obj_set_style_bg_opa(holder, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(holder, 0, 0);
    lv_obj_set_style_pad_all(holder, 0, 0);
    lv_obj_clear_flag(holder, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(holder, LV_OBJ_FLAG_GESTURE_BUBBLE);

    lv_obj_t *row = lv_btn_create(holder);
    lv_obj_set_size(row, SET_ROW_W_MIN, SET_ROW_H_MIN);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_radius(row, SET_ROW_H_MIN / 2, 0);
    lv_obj_set_style_bg_color(row, SP_COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(row, SP_COL_LINE, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_shadow_width(row, 0, 0);
    lv_obj_set_style_pad_hor(row, 20, 0);
    lv_obj_set_style_anim_time(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    if (cb)
        lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, NULL);
    else
        lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *l = lv_label_create(row);
    lv_obj_set_style_text_font(l, theme_font_body(), 0);
    lv_obj_set_style_text_color(l, danger ? SP_COL_RED : SP_COL_TEXT, 0);
    lv_label_set_text(l, label);

    if (g_focus_count < SET_MAX_ROWS) {
        g_focus_holders[g_focus_count] = holder;
        g_focus_cards[g_focus_count] = row;
        g_focus_lbls[g_focus_count] = l;
        g_focus_is_header[g_focus_count] = false;
        g_focus_is_danger[g_focus_count] = danger;
        ++g_focus_count;
    }

    if (show_chevron) {
        lv_obj_t *ch = lv_img_create(row);
        lv_img_set_src(ch, &sp_icon_chevron);
        lv_obj_set_style_img_recolor(ch, danger ? SP_COL_RED : SP_COL_MUTED, 0);
        lv_obj_set_style_img_recolor_opa(ch, LV_OPA_COVER, 0);
        lv_obj_clear_flag(ch, LV_OBJ_FLAG_CLICKABLE);
        return NULL;
    }

    lv_obj_t *v = NULL;
    if (init_val) {
        v = lv_label_create(row);
        lv_obj_set_style_max_width(v, 118, 0);
        lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_color(v, cb ? SP_COL_TEXT : SP_COL_MUTED, 0);
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
        set_row_value(v, init_val);
    }
    return v;
}

static void build_modals(void)
{
    /* Full-screen Choice Picker. */
    g_choice_modal = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_choice_modal, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_choice_modal, 0, 0);
    lv_obj_set_style_bg_color(g_choice_modal, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_choice_modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_choice_modal, 0, 0);
    lv_obj_set_style_pad_all(g_choice_modal, 0, 0);
    lv_obj_clear_flag(g_choice_modal, LV_OBJ_FLAG_SCROLLABLE);

    g_choice_title = lv_label_create(g_choice_modal);
    lv_obj_set_width(g_choice_title, 220);
    lv_obj_set_style_text_align(g_choice_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_choice_title, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(g_choice_title, SP_COL_TEXT, 0);
    lv_obj_align(g_choice_title, LV_ALIGN_TOP_MID, 0, SP_HEADING_Y);

    g_choice_list = lv_obj_create(g_choice_modal);
    lv_obj_set_size(g_choice_list, SP_ROW_W, 198);
    lv_obj_set_pos(g_choice_list, SP_ROW_X, 78);
    lv_obj_set_style_bg_opa(g_choice_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_choice_list, 0, 0);
    lv_obj_set_style_pad_all(g_choice_list, 0, 0);
    lv_obj_set_style_pad_row(g_choice_list, 6, 0);
    lv_obj_set_flex_flow(g_choice_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_choice_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(g_choice_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_choice_list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *cc = theme_make_styled_pill(g_choice_modal, "Cancel", 120, 44,
                                          SP_PILL_SURFACE, on_choice_close, NULL);
    lv_obj_set_pos(cc, 120, 286);
    lv_obj_add_flag(g_choice_modal, LV_OBJ_FLAG_HIDDEN);

    /* Full-screen Slider Modal (Quick Settings white-fill clipped style). */
    g_slider_modal = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_slider_modal, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_slider_modal, 0, 0);
    lv_obj_set_style_bg_color(g_slider_modal, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_slider_modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_slider_modal, 0, 0);
    lv_obj_set_style_pad_all(g_slider_modal, 0, 0);
    lv_obj_clear_flag(g_slider_modal, LV_OBJ_FLAG_SCROLLABLE);

    g_slider_title = lv_label_create(g_slider_modal);
    lv_obj_set_width(g_slider_title, 220);
    lv_obj_set_style_text_align(g_slider_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_slider_title, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(g_slider_title, SP_COL_TEXT, 0);
    lv_obj_align(g_slider_title, LV_ALIGN_TOP_MID, 0, SP_HEADING_Y);

    lv_obj_t *big_row = lv_obj_create(g_slider_modal);
    lv_obj_set_size(big_row, LV_SIZE_CONTENT, 40);
    lv_obj_set_style_bg_opa(big_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(big_row, 0, 0);
    lv_obj_set_style_pad_all(big_row, 0, 0);
    lv_obj_set_style_pad_column(big_row, 4, 0);
    lv_obj_set_flex_flow(big_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(big_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(big_row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(big_row, LV_ALIGN_TOP_MID, 0, 96);

    g_slider_big = lv_label_create(big_row);
    lv_obj_set_style_text_font(g_slider_big, theme_font_dot_30(), 0);
    lv_obj_set_style_text_color(g_slider_big, SP_COL_TEXT, 0);

    g_slider_unit = lv_label_create(big_row);
    lv_obj_set_style_text_font(g_slider_unit, theme_font_dot_18(), 0);
    lv_obj_set_style_text_color(g_slider_unit, SP_COL_MUTED, 0);
    lv_label_set_text(g_slider_unit, "%");

    lv_obj_t *bar = lv_obj_create(g_slider_modal);
    lv_obj_set_size(bar, SL_W, SL_H);
    lv_obj_set_pos(bar, (SPOTIPLAY_SCREEN_SIZE - SL_W) / 2, 152);
    lv_obj_set_style_radius(bar, SL_H / 2, 0);
    lv_obj_set_style_bg_color(bar, SP_COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_style_clip_corner(bar, true, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bar, on_slider_touch, LV_EVENT_ALL, NULL);

    g_slider_lbl_w = lv_label_create(bar);
    lv_obj_set_style_text_font(g_slider_lbl_w, theme_font_body(), 0);
    lv_obj_set_style_text_color(g_slider_lbl_w, SP_COL_TEXT, 0);
    lv_obj_align(g_slider_lbl_w, LV_ALIGN_LEFT_MID, 20, 0);

    g_slider_val_w = lv_label_create(bar);
    lv_obj_set_style_text_font(g_slider_val_w, theme_font_dot_18(), 0);
    lv_obj_set_style_text_color(g_slider_val_w, SP_COL_TEXT, 0);
    lv_obj_align(g_slider_val_w, LV_ALIGN_RIGHT_MID, -20, 0);

    g_slider_fill = lv_obj_create(bar);
    lv_obj_set_size(g_slider_fill, SL_W / 2, SL_H);
    lv_obj_set_pos(g_slider_fill, 0, 0);
    lv_obj_set_style_radius(g_slider_fill, SL_H / 2, 0);
    lv_obj_set_style_bg_color(g_slider_fill, SP_COL_TEXT, 0);
    lv_obj_set_style_bg_opa(g_slider_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_slider_fill, 0, 0);
    lv_obj_set_style_pad_all(g_slider_fill, 0, 0);
    lv_obj_set_style_clip_corner(g_slider_fill, true, 0);
    lv_obj_clear_flag(g_slider_fill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *inner = lv_obj_create(g_slider_fill);
    lv_obj_set_size(inner, SL_W, SL_H);
    lv_obj_set_pos(inner, 0, 0);
    lv_obj_set_style_bg_opa(inner, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(inner, 0, 0);
    lv_obj_set_style_pad_all(inner, 0, 0);
    lv_obj_clear_flag(inner, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    g_slider_lbl_b = lv_label_create(inner);
    lv_obj_set_style_text_font(g_slider_lbl_b, theme_font_body(), 0);
    lv_obj_set_style_text_color(g_slider_lbl_b, SP_COL_BG, 0);
    lv_obj_align(g_slider_lbl_b, LV_ALIGN_LEFT_MID, 20, 0);

    g_slider_val_b = lv_label_create(inner);
    lv_obj_set_style_text_font(g_slider_val_b, theme_font_dot_18(), 0);
    lv_obj_set_style_text_color(g_slider_val_b, SP_COL_BG, 0);
    lv_obj_align(g_slider_val_b, LV_ALIGN_RIGHT_MID, -20, 0);

    lv_obj_t *done = theme_make_styled_pill(g_slider_modal, "Done", 120, 44,
                                            SP_PILL_PRIMARY, on_slider_close, NULL);
    lv_obj_set_pos(done, 120, 240);
    lv_obj_add_flag(g_slider_modal, LV_OBJ_FLAG_HIDDEN);

    /* Full-screen Rotation Confirm Modal (10 s auto-revert). */
    g_rot_modal = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_rot_modal, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_rot_modal, 0, 0);
    lv_obj_set_style_bg_color(g_rot_modal, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_rot_modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_rot_modal, 0, 0);
    lv_obj_set_style_pad_all(g_rot_modal, 0, 0);
    lv_obj_clear_flag(g_rot_modal, LV_OBJ_FLAG_SCROLLABLE);

    g_rot_lbl = lv_label_create(g_rot_modal);
    lv_obj_set_width(g_rot_lbl, 260);
    lv_label_set_long_mode(g_rot_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(g_rot_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_rot_lbl, theme_font_body(), 0);
    lv_obj_set_style_text_color(g_rot_lbl, SP_COL_TEXT, 0);
    lv_obj_align(g_rot_lbl, LV_ALIGN_TOP_MID, 0, 130);

    lv_obj_t *rc = theme_make_styled_pill(g_rot_modal, "Cancel", 104, 44,
                                          SP_PILL_SURFACE, on_rot_cancel, NULL);
    lv_obj_set_pos(rc, 72, 250);
    lv_obj_t *keep = theme_make_styled_pill(g_rot_modal, "Keep", 104, 44,
                                            SP_PILL_PRIMARY, on_rot_keep, NULL);
    lv_obj_set_pos(keep, 184, 250);
    lv_obj_add_flag(g_rot_modal, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t *screen_settings_create(void)
{
    g_focus_count = 0;
    g_scr = lv_obj_create(NULL);
    theme_style_screen(g_scr);
    lv_obj_add_event_cb(g_scr, on_settings_gesture, LV_EVENT_GESTURE, NULL);

    /* Full-screen scrolling list behind floating top bar. */
    g_list = lv_obj_create(g_scr);
    lv_obj_set_size(g_list, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_list, 0, 0);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_hor(g_list, 0, 0);
    lv_obj_set_style_pad_top(g_list, 118, 0);
    lv_obj_set_style_pad_bottom(g_list, 146, 0);
    lv_obj_set_style_pad_row(g_list, 0, 0);
    lv_obj_set_flex_flow(g_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_list, on_settings_list_scroll, LV_EVENT_ALL, NULL);

    /* Floating top bar with bg-backed heading pill. */
    (void)theme_make_back_btn(g_scr, false, on_back_click, NULL);

    lv_obj_t *title = lv_label_create(g_scr);
    lv_obj_set_size(title, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(title, 72, 0);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(title, theme_font_dot_15(), 0);
    lv_obj_set_style_text_letter_space(title, -1, 0);
    lv_obj_set_style_text_color(title, SP_COL_TEXT, 0);
    lv_obj_set_style_bg_color(title, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(title, LV_OPA_80, 0);
    lv_obj_set_style_radius(title, 12, 0);
    lv_obj_set_style_pad_hor(title, 4, 0);
    lv_obj_set_style_pad_ver(title, 4, 0);
    lv_label_set_text(title, "SETTINGS");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, SP_HEADING_Y - 4);

    add_section_header("Display");
    g_val_bri = add_setting_row("Brightness", "60%", false, false, on_row_bri);
    g_val_scroff = add_setting_row("Screen-off", "1m", false, false, on_row_scroff);
    g_val_rot = add_setting_row("Rotation", "0°", false, false, on_row_rot);

    add_section_header("Power");
    g_val_sleep = add_setting_row("Sleep timer", "Off", false, false, on_row_sleep);
    g_val_sleep_act = add_setting_row("Sleep action", "Pause", false, false, on_row_sleep_act);
    g_val_autooff = add_setting_row("Auto power-off", "Off", false, false, on_row_autooff);
    (void)add_setting_row("Power off", NULL, true, true, on_row_poweroff);

    add_section_header("Playback");
    g_val_playmode = add_setting_row("Play mode", "In order", false, false, on_row_playmode);
    g_val_resume = add_setting_row("Resume", "Exact", false, false, on_row_resume);
    g_val_gapless = add_setting_row("Gapless", "On", false, false, on_row_gapless);

    add_section_header("Audio");
    g_val_maxvol = add_setting_row("Volume limit", "100%", false, false, on_row_maxvol);
    g_val_balance = add_setting_row("Balance", "C", false, false, on_row_balance);
    g_val_eq = add_setting_row("EQ preset", "Off", false, false, on_row_eq);
    (void)add_setting_row("Edit EQ", NULL, true, false, on_row_edit_eq);
    g_val_filter = add_setting_row("DAC filter", "LL Fast", false, false, on_row_filter);
    g_val_dre = add_setting_row("DRE", "Off", false, false, on_row_dre);

    add_section_header("Buttons");
    g_val_btn[0] = add_setting_row("Play 1x", "Play/Pause", false, false, on_row_btn_p1);
    g_val_btn[1] = add_setting_row("Play 2x", "Next track", false, false, on_row_btn_p2);
    g_val_btn[2] = add_setting_row("Play 3x", "Prev track", false, false, on_row_btn_p3);
    g_val_btn[3] = add_setting_row("Vol+ 1x", "Vol +1", false, false, on_row_btn_vu1);
    g_val_btn[4] = add_setting_row("Vol+ 2x", "None", false, false, on_row_btn_vu2);
    g_val_btn[5] = add_setting_row("Vol- 1x", "Vol -1", false, false, on_row_btn_vd1);
    g_val_btn[6] = add_setting_row("Vol- 2x", "None", false, false, on_row_btn_vd2);

    add_section_header("Library");
    (void)add_setting_row("Rescan now", NULL, true, false, on_row_rescan_now);
    g_val_rescan_launch = add_setting_row("Rescan on launch", "Off", false, false, on_row_rescan_launch);

    add_section_header("About");
    char fw[32];
    platform_read_firmware_version(fw, sizeof(fw));
    (void)add_setting_row("App version", SPOTIPLAY_VERSION, false, false, NULL);
    (void)add_setting_row("Firmware", fw, false, false, NULL);
    g_val_tracks = add_setting_row("Tracks", "0", false, false, NULL);
    g_val_sd = add_setting_row("SD free space", "Unknown", false, false, NULL);
    g_val_bat = add_setting_row("Battery", "Unknown", false, false, NULL);
    (void)add_setting_row("Reset settings", NULL, true, true, on_row_reset);

    build_modals();
    lv_obj_update_layout(g_list);
    apply_settings_focus();
    screen_settings_refresh();
    (void)rim_scroll_register(g_scr, g_list, settings_rim_blocked, NULL, NULL);
    return g_scr;
}

lv_obj_t *screen_settings_obj(void)
{
    return g_scr;
}

void screen_settings_scroll_top(void)
{
    if (g_list) {
        lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);
        lv_obj_update_layout(g_list);
        apply_settings_focus();
    }
}
