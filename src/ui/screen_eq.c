#include "ui.h"
#include "core/eq.h"
#include "platform/platform.h"
#include "ui/theme.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define EQ_SL_TOP     98
#define EQ_SL_H      152
#define EQ_DOT_TOP   104
#define EQ_DOT_BOT   244
#define EQ_DOT_SPAN  (EQ_DOT_BOT - EQ_DOT_TOP)
#define EQ_DOT_COUNT  15
#define EQ_KNOB_D     22

extern void overlays_show_text_modal(const char *title, const char *initial_text,
                                     void (*cb)(const char *text, void *ud), void *ud);
extern void overlays_show_confirm(const char *message, const char *ok_label,
                                  void (*cb)(void *ud), void *ud);

static lv_obj_t *g_scr;
static lv_obj_t *g_name_lbl;
static lv_obj_t *g_sub_lbl;
static lv_obj_t *g_cols[5];
static lv_obj_t *g_freq_lbls[5];
static lv_obj_t *g_page_btn;
static lv_obj_t *g_page_lbl;

/* Full-screen preset action sheet (opened by tapping the heading). */
static lv_obj_t *g_sheet;
static lv_obj_t *g_sheet_title;
static lv_obj_t *g_sheet_ren;
static lv_obj_t *g_sheet_del;

static uint32_t g_editing_id;
static int16_t g_draft_gains[SP_EQ_BANDS];
static bool g_dirty;
static int g_page;       /* 0 = Low (31..500 Hz), 1 = High (1k..16k Hz) */
static int g_active_slot = 2;

static void refresh_editor(void);
bool screen_eq_is_sheet_open(void);
void screen_eq_back(void);

static bool is_ascii_short(const char *s)
{
    if (!s || !s[0] || strlen(s) > 7) return false;
    for (; *s; ++s) {
        if ((unsigned char)*s >= 0x80) return false;
    }
    return true;
}

static void upper_copy(char *dst, size_t sz, const char *src)
{
    size_t i = 0;
    for (; src && src[i] && i + 1 < sz; ++i)
        dst[i] = (char)toupper((unsigned char)src[i]);
    dst[i] = '\0';
}

static void close_sheet(void)
{
    if (g_sheet)
        lv_obj_add_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void on_new_submit(const char *text, void *ud)
{
    (void)ud;
    sp_eq_store *eq = ui_get_eq_store();
    if (!eq) return;
    uint32_t new_id = 0;
    if (eq_store_create_custom(eq, text, g_draft_gains, &new_id) != 0) {
        ui_show_toast("Enter a name (max 16)");
        return;
    }
    eq->active_id = new_id;
    g_editing_id = new_id;
    g_dirty = false;
    ui_eq_save_now();
    ui_eq_apply_audio();
    refresh_editor();
    ui_show_toast("Preset saved");
}

static void on_rename_submit(const char *text, void *ud)
{
    (void)ud;
    sp_eq_store *eq = ui_get_eq_store();
    if (!eq) return;
    if (eq_store_rename_custom(eq, g_editing_id, text) != 0) {
        ui_show_toast("Enter a name");
        return;
    }
    ui_eq_save_now();
    refresh_editor();
    ui_show_toast("Renamed");
}

static void on_delete_confirm(void *ud)
{
    (void)ud;
    sp_eq_store *eq = ui_get_eq_store();
    if (!eq) return;
    if (eq_store_delete_custom(eq, g_editing_id) == 0) {
        g_editing_id = eq->active_id;
        const sp_eq_preset *p = eq_store_active(eq);
        memcpy(g_draft_gains, p->gain_tenth_db, sizeof(g_draft_gains));
        g_dirty = false;
        ui_eq_save_now();
        ui_eq_apply_audio();
        refresh_editor();
        ui_show_toast("Preset deleted");
    }
}

static void update_subtitle(void)
{
    if (!g_sub_lbl) return;
    unsigned int byp_rate = 0;
    if (platform_audio_is_eq_bypassed(&byp_rate) && byp_rate > 0) {
        lv_label_set_text_fmt(g_sub_lbl, "Bypassed @ %uk", byp_rate / 1000U);
        lv_obj_set_style_text_color(g_sub_lbl, SP_COL_RED, 0);
        return;
    }
    sp_audio_snapshot snap;
    platform_audio_get_snapshot(&snap, NULL);
    unsigned int fs = snap.sample_rate > 0 ? snap.sample_rate : 48000U;
    double pre = eq_compute_pregain_db(fs, g_draft_gains);
    int tenths = (int)(pre < 0.0 ? (pre * 10.0 - 0.5) : (pre * 10.0 + 0.5));
    int whole = tenths / 10;
    int frac = tenths % 10;
    if (frac < 0) frac = -frac;
    const char *pg = (g_page == 0) ? "Low" : "High";
    if (tenths == 0)
        lv_label_set_text_fmt(g_sub_lbl, "Pre 0.0 dB - %s", pg);
    else
        lv_label_set_text_fmt(g_sub_lbl, "Pre %d.%d dB - %s", whole, frac, pg);
    lv_obj_set_style_text_color(g_sub_lbl, SP_COL_MUTED, 0);
}

static void refresh_editor(void)
{
    if (!g_scr) return;
    sp_eq_store *eq = ui_get_eq_store();
    const sp_eq_preset *p = eq_store_find(eq, g_editing_id);
    if (!p) p = eq_builtin_at(0);
    bool is_builtin = eq_is_builtin_id(p->id);

    if (is_ascii_short(p->name)) {
        char up[SP_EQ_NAME_MAX + 4];
        upper_copy(up, sizeof(up), p->name);
        lv_obj_set_style_text_font(g_name_lbl, theme_font_dot_15(), 0);
        lv_label_set_text(g_name_lbl, up);
    } else {
        lv_obj_set_style_text_font(g_name_lbl, theme_font_small(), 0);
        lv_label_set_text(g_name_lbl, p->name);
    }

    if (g_page_lbl)
        lv_label_set_text(g_page_lbl, g_page == 0 ? "High >" : "< Low");

    for (int s = 0; s < 5; ++s) {
        size_t band = (size_t)(g_page * 5 + s);
        if (g_freq_lbls[s]) {
            lv_label_set_text(g_freq_lbls[s], eq_band_label(band));
            lv_obj_set_style_text_color(g_freq_lbls[s],
                                        s == g_active_slot ? SP_COL_TEXT : SP_COL_MUTED, 0);
        }
        if (g_cols[s])
            lv_obj_invalidate(g_cols[s]);
    }

    if (g_sheet_title)
        lv_label_set_text(g_sheet_title, p->name);
    if (g_sheet_ren) {
        lv_obj_t *rl = lv_obj_get_child(g_sheet_ren, 0);
        if (is_builtin) {
            lv_obj_add_state(g_sheet_ren, LV_STATE_DISABLED);
            if (rl) lv_obj_add_state(rl, LV_STATE_DISABLED);
        } else {
            lv_obj_clear_state(g_sheet_ren, LV_STATE_DISABLED);
            if (rl) lv_obj_clear_state(rl, LV_STATE_DISABLED);
        }
        lv_obj_set_style_opa(g_sheet_ren, is_builtin ? LV_OPA_60 : LV_OPA_COVER, 0);
    }
    if (g_sheet_del) {
        lv_obj_t *dl = lv_obj_get_child(g_sheet_del, 0);
        if (is_builtin) {
            lv_obj_add_state(g_sheet_del, LV_STATE_DISABLED);
            if (dl) lv_obj_add_state(dl, LV_STATE_DISABLED);
        } else {
            lv_obj_clear_state(g_sheet_del, LV_STATE_DISABLED);
            if (dl) lv_obj_clear_state(dl, LV_STATE_DISABLED);
        }
        lv_obj_set_style_opa(g_sheet_del, is_builtin ? LV_OPA_60 : LV_OPA_COVER, 0);
    }

    update_subtitle();
}

static void on_col_draw(lv_event_t *e)
{
    int slot = (int)(uintptr_t)lv_event_get_user_data(e);
    lv_obj_t *col = lv_event_get_current_target(e);
    lv_draw_ctx_t *draw_ctx = lv_event_get_draw_ctx(e);
    if (!col || !draw_ctx) return;

    lv_coord_t cx = (col->coords.x1 + col->coords.x2) / 2;
    lv_coord_t top_y = col->coords.y1 + (EQ_DOT_TOP - EQ_SL_TOP);

    lv_draw_rect_dsc_t dot_dsc;
    lv_draw_rect_dsc_init(&dot_dsc);
    dot_dsc.radius = LV_RADIUS_CIRCLE;
    dot_dsc.bg_color = SP_COL_DOT_OFF;
    dot_dsc.bg_opa = LV_OPA_COVER;
    dot_dsc.border_width = 0;

    for (int i = 0; i < EQ_DOT_COUNT; ++i) {
        lv_coord_t dy = top_y + (lv_coord_t)((i * EQ_DOT_SPAN) / (EQ_DOT_COUNT - 1));
        lv_area_t a = { cx - 2, dy - 2, cx + 1, dy + 1 };
        lv_draw_rect(draw_ctx, &dot_dsc, &a);
    }

    size_t band = (size_t)(g_page * 5 + slot);
    int g = g_draft_gains[band]; /* -120..+120 */
    int range = SP_EQ_MAX_TENTH_DB - SP_EQ_MIN_TENTH_DB;
    lv_coord_t ky = top_y + (lv_coord_t)(((SP_EQ_MAX_TENTH_DB - g) * EQ_DOT_SPAN) / range);

    lv_draw_rect_dsc_t knob_dsc;
    lv_draw_rect_dsc_init(&knob_dsc);
    knob_dsc.radius = LV_RADIUS_CIRCLE;
    knob_dsc.bg_color = (slot == g_active_slot) ? SP_COL_RED : SP_COL_TEXT;
    knob_dsc.bg_opa = LV_OPA_COVER;
    knob_dsc.border_width = 0;
    lv_coord_t r = EQ_KNOB_D / 2;
    lv_area_t ka = { cx - r, ky - r, cx + r - 1, ky + r - 1 };
    lv_draw_rect(draw_ctx, &knob_dsc, &ka);
}

static void on_col_touch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING)
        return;
    int slot = (int)(uintptr_t)lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);

    int32_t y_rel = pt.y - EQ_DOT_TOP;
    if (y_rel < 0) y_rel = 0;
    if (y_rel > EQ_DOT_SPAN) y_rel = EQ_DOT_SPAN;

    int32_t range = SP_EQ_MAX_TENTH_DB - SP_EQ_MIN_TENTH_DB;
    int32_t raw = SP_EQ_MAX_TENTH_DB - (y_rel * range) / EQ_DOT_SPAN;
    int32_t snapped = ((raw + (raw >= 0 ? 2 : -2)) / SP_EQ_STEP_TENTH_DB) * SP_EQ_STEP_TENTH_DB;
    if (snapped < SP_EQ_MIN_TENTH_DB) snapped = SP_EQ_MIN_TENTH_DB;
    if (snapped > SP_EQ_MAX_TENTH_DB) snapped = SP_EQ_MAX_TENTH_DB;

    size_t band = (size_t)(g_page * 5 + slot);
    int prev_slot = g_active_slot;
    g_active_slot = slot;
    g_draft_gains[band] = (int16_t)snapped;
    g_dirty = true;

    if (prev_slot != g_active_slot) {
        if (g_cols[prev_slot]) lv_obj_invalidate(g_cols[prev_slot]);
        if (g_freq_lbls[prev_slot]) lv_obj_set_style_text_color(g_freq_lbls[prev_slot], SP_COL_MUTED, 0);
        if (g_freq_lbls[slot]) lv_obj_set_style_text_color(g_freq_lbls[slot], SP_COL_TEXT, 0);
    }
    if (g_cols[slot]) lv_obj_invalidate(g_cols[slot]);
    update_subtitle();
    platform_audio_set_eq(g_draft_gains, true);
}

static void on_back_click(lv_event_t *e)
{
    (void)e;
    screen_eq_back();
}

static void on_eq_gesture(lv_event_t *e)
{
    (void)e;
    if (screen_eq_is_sheet_open())
        return;
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev)
        return;
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_RIGHT) {
#if !UI_SCREEN_ANIM
        screen_eq_back();
#endif
    }
}

static void on_heading_click(lv_event_t *e)
{
    (void)e;
    if (!g_sheet) return;
    lv_obj_clear_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_sheet);
    theme_anim_y_from(g_sheet, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
}

static void on_sheet_close(lv_event_t *e) { (void)e; close_sheet(); }
static void on_sheet_new(lv_event_t *e)
{
    (void)e;
    close_sheet();
    overlays_show_text_modal("New EQ Preset", "", on_new_submit, NULL);
}
static void on_sheet_rename(lv_event_t *e)
{
    (void)e;
    const sp_eq_preset *p = eq_store_find(ui_get_eq_store(), g_editing_id);
    if (!p || eq_is_builtin_id(p->id)) return;
    close_sheet();
    overlays_show_text_modal("Rename Preset", p->name, on_rename_submit, NULL);
}
static void on_sheet_delete(lv_event_t *e)
{
    (void)e;
    const sp_eq_preset *p = eq_store_find(ui_get_eq_store(), g_editing_id);
    if (!p || eq_is_builtin_id(p->id)) return;
    close_sheet();
    char msg[SP_EQ_NAME_MAX + 24];
    snprintf(msg, sizeof(msg), "Delete \"%s\"?", p->name);
    overlays_show_confirm(msg, "Delete", on_delete_confirm, NULL);
}

static void on_page_toggle(lv_event_t *e)
{
    (void)e;
    g_page = (g_page == 0) ? 1 : 0;
    refresh_editor();
}

static void on_save_click(lv_event_t *e)
{
    (void)e;
    sp_eq_store *eq = ui_get_eq_store();
    if (!eq) return;
    if (eq_is_builtin_id(g_editing_id)) {
        const sp_eq_preset *p = eq_store_find(eq, g_editing_id);
        char suggest[SP_EQ_NAME_MAX + 16];
        snprintf(suggest, sizeof(suggest), "%s Custom", p ? p->name : "EQ");
        overlays_show_text_modal("Save As New", suggest, on_new_submit, NULL);
        return;
    }
    if (eq_store_update_custom(eq, g_editing_id, g_draft_gains) == 0) {
        eq->active_id = g_editing_id;
        g_dirty = false;
        ui_eq_save_now();
        ui_eq_apply_audio();
        ui_show_toast("EQ saved");
    }
}

static void build_sheet(void)
{
    g_sheet = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_sheet, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_sheet, 0, 0);
    lv_obj_set_style_bg_color(g_sheet, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_sheet, 0, 0);
    lv_obj_set_style_pad_all(g_sheet, 0, 0);
    lv_obj_clear_flag(g_sheet, LV_OBJ_FLAG_SCROLLABLE);

    g_sheet_title = lv_label_create(g_sheet);
    lv_obj_set_width(g_sheet_title, 220);
    lv_label_set_long_mode(g_sheet_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(g_sheet_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_sheet_title, theme_font_body(), 0);
    lv_obj_set_style_text_color(g_sheet_title, SP_COL_TEXT, 0);
    lv_obj_align(g_sheet_title, LV_ALIGN_TOP_MID, 0, 40);

    lv_obj_t *b_new = theme_make_styled_pill(g_sheet, "New preset", 276, 52,
                                             SP_PILL_SURFACE, on_sheet_new, NULL);
    lv_obj_set_pos(b_new, 42, 74);

    g_sheet_ren = theme_make_styled_pill(g_sheet, "Rename preset", 300, 52,
                                         SP_PILL_SURFACE, on_sheet_rename, NULL);
    lv_obj_set_pos(g_sheet_ren, 30, 130);

    g_sheet_del = theme_make_styled_pill(g_sheet, "Delete preset", 300, 52,
                                         SP_PILL_DANGER, on_sheet_delete, NULL);
    lv_obj_set_pos(g_sheet_del, 30, 186);

    lv_obj_t *b_close = theme_make_styled_pill(g_sheet, "Close", 248, 52,
                                               SP_PILL_SURFACE, on_sheet_close, NULL);
    lv_obj_set_pos(b_close, 56, 242);

    (void)theme_make_sheet_handle(g_sheet, SP_HANDLE_Y, on_sheet_close, NULL);
    lv_obj_add_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t *screen_eq_create(void)
{
    g_scr = lv_obj_create(NULL);
    theme_style_screen(g_scr);
    lv_obj_add_event_cb(g_scr, on_eq_gesture, LV_EVENT_GESTURE, NULL);

    (void)theme_make_back_btn(g_scr, false, on_back_click, NULL);

    /* Tappable heading between Back (98..142) and 218. */
    lv_obj_t *hdr_btn = lv_btn_create(g_scr);
    lv_obj_set_size(hdr_btn, 76, 44);
    lv_obj_set_pos(hdr_btn, 142, 30);
    lv_obj_set_style_bg_opa(hdr_btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(hdr_btn, SP_COL_SURFACE, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(hdr_btn, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(hdr_btn, 22, 0);
    lv_obj_set_style_border_width(hdr_btn, 0, 0);
    lv_obj_set_style_shadow_width(hdr_btn, 0, 0);
    lv_obj_set_style_pad_all(hdr_btn, 0, 0);
    lv_obj_set_style_anim_time(hdr_btn, 0, 0);
    lv_obj_add_event_cb(hdr_btn, on_heading_click, LV_EVENT_CLICKED, NULL);

    g_name_lbl = lv_label_create(hdr_btn);
    lv_obj_set_width(g_name_lbl, 72);
    lv_label_set_long_mode(g_name_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(g_name_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_name_lbl, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(g_name_lbl, SP_COL_TEXT, 0);
    lv_obj_center(g_name_lbl);

    /* Subtitle: "Pre -3.0 dB - Low" or "Bypassed @ 384k" cleanly below Back (y=74). */
    g_sub_lbl = lv_label_create(g_scr);
    lv_obj_set_width(g_sub_lbl, 200);
    lv_obj_set_style_text_align(g_sub_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_sub_lbl, theme_font_meta(), 0);
    lv_obj_set_style_text_color(g_sub_lbl, SP_COL_MUTED, 0);
    lv_obj_set_pos(g_sub_lbl, 80, 76);

    /* Five vertical dotted sliders at x=76,128,180,232,284; 44x152 touch columns. */
    for (int s = 0; s < 5; ++s) {
        lv_coord_t cx = (lv_coord_t)(76 + s * 52);

        lv_obj_t *col = lv_obj_create(g_scr);
        lv_obj_set_size(col, 44, EQ_SL_H);
        lv_obj_set_pos(col, cx - 22, EQ_SL_TOP);
        lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(col, 0, 0);
        lv_obj_set_style_pad_all(col, 0, 0);
        lv_obj_clear_flag(col, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(col, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(col, on_col_draw, LV_EVENT_DRAW_MAIN, (void *)(uintptr_t)s);
        lv_obj_add_event_cb(col, on_col_touch, LV_EVENT_ALL, (void *)(uintptr_t)s);
        g_cols[s] = col;

        lv_obj_t *fl = lv_label_create(g_scr);
        lv_obj_set_width(fl, 44);
        lv_obj_set_style_text_align(fl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(fl, theme_font_meta(), 0);
        lv_obj_set_style_text_color(fl, s == g_active_slot ? SP_COL_TEXT : SP_COL_MUTED, 0);
        lv_obj_set_pos(fl, cx - 22, 260);
        g_freq_lbls[s] = fl;
    }

    /* Page toggle (94, 282, 82, 44) and primary white Save (184, 282, 82, 44). */
    g_page_btn = theme_make_styled_pill(g_scr, "High >", 82, 44,
                                        SP_PILL_SURFACE, on_page_toggle, NULL);
    lv_obj_set_pos(g_page_btn, 94, 282);
    g_page_lbl = lv_obj_get_child(g_page_btn, 0);
    lv_obj_set_style_text_font(g_page_lbl, theme_font_small(), 0);

    lv_obj_t *save = theme_make_styled_pill(g_scr, "Save", 82, 44,
                                            SP_PILL_PRIMARY, on_save_click, NULL);
    lv_obj_set_pos(save, 184, 282);
    lv_obj_set_style_text_font(lv_obj_get_child(save, 0), theme_font_small(), 0);

    build_sheet();
    return g_scr;
}

lv_obj_t *screen_eq_obj(void)
{
    return g_scr;
}

bool screen_eq_is_sheet_open(void)
{
    return g_sheet && !lv_obj_has_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
}

void screen_eq_back(void)
{
    close_sheet();
    if (g_dirty)
        ui_eq_apply_audio();
    g_dirty = false;
    ui_close_eq_editor();
}

void screen_eq_load_active(void)
{
    const sp_eq_preset *p = eq_store_active(ui_get_eq_store());
    g_editing_id = p->id;
    memcpy(g_draft_gains, p->gain_tenth_db, sizeof(g_draft_gains));
    g_dirty = false;
    refresh_editor();
}
