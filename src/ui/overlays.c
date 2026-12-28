#include "ui.h"
#include "core/library.h"
#include "core/m3u.h"
#include "ui/theme.h"

#include <ctype.h>
#include <errno.h>
#include <string.h>

typedef void (*text_submit_cb)(const char *text, void *user_data);
typedef void (*confirm_cb)(void *user_data);

static lv_obj_t *g_text_modal;
static lv_obj_t *g_text_title;
static lv_obj_t *g_text_area;
static lv_obj_t *g_text_save_lbl;
static lv_obj_t *g_keyboard;
static text_submit_cb g_text_cb;
static void *g_text_ud;

static lv_obj_t *g_confirm_modal;
static lv_obj_t *g_confirm_title;
static lv_obj_t *g_confirm_ok_lbl;
static confirm_cb g_confirm_cb;
static void *g_confirm_ud;

static lv_obj_t *g_picker_modal;
static lv_obj_t *g_picker_title;
static lv_obj_t *g_picker_list;
static uint64_t g_picker_track_id;
static uint32_t g_picker_playlist_id;

static bool is_ascii_str(const char *s)
{
    for (; s && *s; ++s) {
        if ((unsigned char)*s >= 0x80)
            return false;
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

static void close_text_modal(void)
{
    if (g_text_modal) lv_obj_add_flag(g_text_modal, LV_OBJ_FLAG_HIDDEN);
    g_text_cb = NULL;
    g_text_ud = NULL;
}

static void submit_text_modal(void)
{
    if (!g_text_area || !g_text_cb) { close_text_modal(); return; }
    const char *txt = lv_textarea_get_text(g_text_area);
    text_submit_cb cb = g_text_cb;
    void *ud = g_text_ud;
    close_text_modal();
    cb(txt, ud);
}

static void on_text_cancel(lv_event_t *e) { (void)e; close_text_modal(); }
static void on_text_save(lv_event_t *e) { (void)e; submit_text_modal(); }
static void on_kb_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) submit_text_modal();
    else if (code == LV_EVENT_CANCEL) close_text_modal();
}

static void close_confirm_modal(void)
{
    if (g_confirm_modal) lv_obj_add_flag(g_confirm_modal, LV_OBJ_FLAG_HIDDEN);
    g_confirm_cb = NULL;
    g_confirm_ud = NULL;
}

static void on_confirm_cancel(lv_event_t *e) { (void)e; close_confirm_modal(); }
static void on_confirm_ok(lv_event_t *e)
{
    (void)e;
    confirm_cb cb = g_confirm_cb;
    void *ud = g_confirm_ud;
    close_confirm_modal();
    if (cb) cb(ud);
}

static void close_picker_modal(void)
{
    if (g_picker_modal) lv_obj_add_flag(g_picker_modal, LV_OBJ_FLAG_HIDDEN);
}

static void on_picker_close(lv_event_t *e) { (void)e; close_picker_modal(); }

static void on_picker_new_playlist(lv_event_t *e)
{
    (void)e;
    uint64_t tid = g_picker_track_id;
    close_picker_modal();
    ui_prompt_new_playlist(tid);
}

static void on_picker_choose_playlist(lv_event_t *e)
{
    uint32_t pid = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    const sp_library *lib = ui_get_library();
    const sp_track *t = lib ? library_find_by_id(lib, g_picker_track_id) : NULL;
    close_picker_modal();
    if (!t) return;

    int rc = playlists_add_track(ui_get_playlists(), pid, t);
    if (rc == 0) {
        ui_save_playlists_now();
        ui_playlists_changed(pid, true);
        ui_show_toast("Added to playlist");
    } else if (rc == -EEXIST) {
        ui_show_toast("Already in playlist");
    } else {
        ui_show_toast("Could not add track");
    }
}

static void on_picker_choose_song(lv_event_t *e)
{
    size_t lib_idx = (size_t)(uintptr_t)lv_event_get_user_data(e);
    const sp_library *lib = ui_get_library();
    if (!lib || lib_idx >= lib->count) return;
    const sp_track *t = &lib->items[lib_idx];
    uint32_t pid = g_picker_playlist_id;
    int rc = playlists_add_track(ui_get_playlists(), pid, t);
    if (rc == 0) {
        ui_save_playlists_now();
        ui_playlists_changed(pid, true);
        lv_obj_t *btn = lv_event_get_target(e);
        if (btn) {
            lv_obj_t *lbl = lv_obj_get_child(btn, 0);
            lv_obj_add_state(btn, LV_STATE_DISABLED);
            if (lbl) {
                lv_obj_add_state(lbl, LV_STATE_DISABLED);
                lv_obj_set_style_text_color(lbl, SP_COL_FAINT, 0);
            }
        }
        ui_show_toast("Added");
    } else if (rc == -EEXIST) {
        ui_show_toast("Already added");
    }
}

void overlays_create(void)
{
    /* --- Search / Text Input Modal (10-search.png) --- */
    g_text_modal = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_text_modal, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_text_modal, 0, 0);
    lv_obj_set_style_bg_color(g_text_modal, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_text_modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_text_modal, 0, 0);
    lv_obj_set_style_pad_all(g_text_modal, 0, 0);
    lv_obj_clear_flag(g_text_modal, LV_OBJ_FLAG_SCROLLABLE);

    g_text_title = lv_label_create(g_text_modal);
    lv_obj_set_width(g_text_title, 220);
    lv_obj_set_style_text_align(g_text_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_text_title, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(g_text_title, SP_COL_TEXT, 0);
    lv_obj_align(g_text_title, LV_ALIGN_TOP_MID, 0, 40);

    g_text_area = lv_textarea_create(g_text_modal);
    lv_obj_set_size(g_text_area, 240, 48);
    lv_obj_set_pos(g_text_area, 60, 74);
    lv_textarea_set_one_line(g_text_area, true);
    lv_textarea_set_max_length(g_text_area, 48);
    lv_textarea_set_placeholder_text(g_text_area, "");
    lv_obj_set_style_bg_color(g_text_area, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_text_area, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_text_area, 2, 0);
    lv_obj_set_style_border_side(g_text_area, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(g_text_area, SP_COL_TEXT, 0);
    lv_obj_set_style_radius(g_text_area, 0, 0);
    lv_obj_set_style_text_color(g_text_area, SP_COL_TEXT, 0);
    lv_obj_set_style_text_font(g_text_area, theme_font_title(), 0);
    lv_obj_set_style_text_align(g_text_area, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_ver(g_text_area, 10, 0);

    g_keyboard = lv_keyboard_create(g_text_modal);
    lv_obj_set_size(g_keyboard, 268, 140);
    lv_obj_align(g_keyboard, LV_ALIGN_TOP_LEFT, 46, 134);
    lv_keyboard_set_textarea(g_keyboard, g_text_area);
    lv_obj_set_style_bg_color(g_keyboard, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_keyboard, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_keyboard, 0, 0);
    lv_obj_set_style_pad_all(g_keyboard, 0, 0);
    lv_obj_set_style_pad_gap(g_keyboard, 2, 0);
    lv_obj_set_style_bg_color(g_keyboard, SP_COL_BG, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(g_keyboard, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(g_keyboard, SP_COL_SURFACE, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(g_keyboard, SP_COL_LINE, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_font(g_keyboard, &lv_font_montserrat_12, LV_PART_ITEMS);
    lv_obj_set_style_text_color(g_keyboard, SP_COL_TEXT, LV_PART_ITEMS);
    lv_obj_set_style_text_color(g_keyboard, SP_COL_TEXT, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_border_width(g_keyboard, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(g_keyboard, 0, LV_PART_ITEMS);
    lv_obj_set_style_radius(g_keyboard, 8, LV_PART_ITEMS);
    lv_obj_add_event_cb(g_keyboard, on_kb_event, LV_EVENT_ALL, NULL);

    lv_obj_t *cancel = theme_make_styled_pill(g_text_modal, "Cancel", 82, 44,
                                              SP_PILL_SURFACE, on_text_cancel, NULL);
    lv_obj_set_pos(cancel, 94, 280);
    lv_obj_set_style_text_font(lv_obj_get_child(cancel, 0), theme_font_small(), 0);

    lv_obj_t *save = theme_make_styled_pill(g_text_modal, "Save", 82, 44,
                                            SP_PILL_PRIMARY, on_text_save, NULL);
    lv_obj_set_pos(save, 184, 280);
    g_text_save_lbl = lv_obj_get_child(save, 0);
    lv_obj_set_style_text_font(g_text_save_lbl, theme_font_small(), 0);

    lv_obj_add_flag(g_text_modal, LV_OBJ_FLAG_HIDDEN);

    /* --- Confirm Dialog (full-screen BG, msg y=130, pills y=250) --- */
    g_confirm_modal = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_confirm_modal, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_confirm_modal, 0, 0);
    lv_obj_set_style_bg_color(g_confirm_modal, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_confirm_modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_confirm_modal, 0, 0);
    lv_obj_set_style_pad_all(g_confirm_modal, 0, 0);
    lv_obj_clear_flag(g_confirm_modal, LV_OBJ_FLAG_SCROLLABLE);

    g_confirm_title = lv_label_create(g_confirm_modal);
    lv_obj_set_width(g_confirm_title, 260);
    lv_label_set_long_mode(g_confirm_title, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(g_confirm_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_confirm_title, theme_font_body(), 0);
    lv_obj_set_style_text_color(g_confirm_title, SP_COL_TEXT, 0);
    lv_obj_align(g_confirm_title, LV_ALIGN_TOP_MID, 0, 130);

    lv_obj_t *cc = theme_make_styled_pill(g_confirm_modal, "Cancel", 104, 44,
                                          SP_PILL_SURFACE, on_confirm_cancel, NULL);
    lv_obj_set_pos(cc, 72, 250);

    lv_obj_t *ok = theme_make_styled_pill(g_confirm_modal, "Delete", 104, 44,
                                          SP_PILL_DANGER, on_confirm_ok, NULL);
    lv_obj_set_pos(ok, 184, 250);
    g_confirm_ok_lbl = lv_obj_get_child(ok, 0);

    lv_obj_add_flag(g_confirm_modal, LV_OBJ_FLAG_HIDDEN);

    /* --- Playlist / Song Picker (full-screen BG, standard list rows) --- */
    g_picker_modal = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_picker_modal, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_picker_modal, 0, 0);
    lv_obj_set_style_bg_color(g_picker_modal, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_picker_modal, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_picker_modal, 0, 0);
    lv_obj_set_style_pad_all(g_picker_modal, 0, 0);
    lv_obj_clear_flag(g_picker_modal, LV_OBJ_FLAG_SCROLLABLE);

    g_picker_title = lv_label_create(g_picker_modal);
    lv_obj_set_width(g_picker_title, 220);
    lv_obj_set_style_text_align(g_picker_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_picker_title, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(g_picker_title, SP_COL_TEXT, 0);
    lv_obj_align(g_picker_title, LV_ALIGN_TOP_MID, 0, 42);

    g_picker_list = lv_obj_create(g_picker_modal);
    lv_obj_set_size(g_picker_list, SP_ROW_W, 198);
    lv_obj_set_pos(g_picker_list, SP_ROW_X, 78);
    lv_obj_set_style_bg_opa(g_picker_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_picker_list, 0, 0);
    lv_obj_set_style_pad_all(g_picker_list, 0, 0);
    lv_obj_set_style_pad_row(g_picker_list, 6, 0);
    lv_obj_set_flex_flow(g_picker_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_picker_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(g_picker_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_picker_list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *done = theme_make_styled_pill(g_picker_modal, "Done", 120, 44,
                                            SP_PILL_SURFACE, on_picker_close, NULL);
    lv_obj_set_pos(done, 120, 286);

    lv_obj_add_flag(g_picker_modal, LV_OBJ_FLAG_HIDDEN);
}

void overlays_show_text_modal(const char *title, const char *initial_text,
                              text_submit_cb cb, void *user_data)
{
    if (!g_text_modal) return;
    g_text_cb = cb;
    g_text_ud = user_data;
    const char *raw = title ? title : "Name";
    if (is_ascii_str(raw)) {
        char up[64];
        upper_copy(up, sizeof(up), raw);
        lv_obj_set_style_text_font(g_text_title, theme_font_dot_15(), 0);
        lv_label_set_text(g_text_title, up);
    } else {
        lv_obj_set_style_text_font(g_text_title, theme_font_body(), 0);
        lv_label_set_text(g_text_title, raw);
    }
    if (g_text_save_lbl)
        lv_label_set_text(g_text_save_lbl, (raw && strstr(raw, "Search")) ? "Search" : "Save");
    lv_textarea_set_text(g_text_area, initial_text ? initial_text : "");
    lv_obj_clear_flag(g_text_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_text_modal);
    theme_anim_y_from(g_text_modal, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
}

void overlays_show_confirm(const char *message, const char *ok_label,
                           confirm_cb cb, void *user_data)
{
    if (!g_confirm_modal) return;
    g_confirm_cb = cb;
    g_confirm_ud = user_data;
    lv_label_set_text(g_confirm_title, message ? message : "Confirm?");
    lv_label_set_text(g_confirm_ok_lbl, ok_label ? ok_label : "OK");
    lv_obj_clear_flag(g_confirm_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_confirm_modal);
}

void overlays_show_playlist_picker(uint64_t track_id)
{
    if (!g_picker_modal) return;
    g_picker_track_id = track_id;
    lv_label_set_text(g_picker_title, "ADD TO PLAYLIST");
    lv_obj_clean(g_picker_list);

    (void)theme_make_styled_pill(g_picker_list, "New playlist", SP_ROW_W, 52,
                                 SP_PILL_PRIMARY, on_picker_new_playlist, NULL);

    sp_playlist_store *pls = ui_get_playlists();
    for (size_t i = 0; pls && i < pls->count; ++i) {
        const sp_playlist *pl = &pls->items[i];
        lv_obj_t *btn = theme_make_styled_pill(g_picker_list, pl->name, SP_ROW_W, 52,
                                               SP_PILL_SURFACE, on_picker_choose_playlist,
                                               (void *)(uintptr_t)pl->id);
        lv_obj_t *lbl = lv_obj_get_child(btn, 0);
        lv_obj_set_width(lbl, 256);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    }

    lv_obj_scroll_to_y(g_picker_list, 0, LV_ANIM_OFF);
    lv_obj_clear_flag(g_picker_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_picker_modal);
    theme_anim_y_from(g_picker_modal, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
}

void overlays_show_song_picker(uint32_t playlist_id)
{
    if (!g_picker_modal) return;
    const sp_library *lib = ui_get_library();
    sp_playlist_store *pls = ui_get_playlists();
    g_picker_playlist_id = playlist_id;
    lv_label_set_text(g_picker_title, "ADD SONGS");
    lv_obj_clean(g_picker_list);

    for (size_t i = 0; lib && i < lib->count; ++i) {
        const sp_track *t = &lib->items[i];
        char stem[SPOTIPLAY_MAX_TEXT];
        const char *title = library_track_title(t, stem, sizeof(stem));
        bool already = playlists_contains(pls, playlist_id, t->id);
        lv_obj_t *btn = theme_make_styled_pill(g_picker_list, title, SP_ROW_W, 52,
                                               SP_PILL_SURFACE, on_picker_choose_song,
                                               (void *)(uintptr_t)i);
        lv_obj_t *lbl = lv_obj_get_child(btn, 0);
        lv_obj_set_width(lbl, 256);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        if (already) {
            lv_obj_add_state(btn, LV_STATE_DISABLED);
            lv_obj_add_state(lbl, LV_STATE_DISABLED);
            lv_obj_set_style_text_color(lbl, SP_COL_FAINT, 0);
        }
    }

    lv_obj_scroll_to_y(g_picker_list, 0, LV_ANIM_OFF);
    lv_obj_clear_flag(g_picker_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_picker_modal);
    theme_anim_y_from(g_picker_modal, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
}

static void on_picker_choose_m3u(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    const char *name = btn ? lv_label_get_text(lv_obj_get_child(btn, 0)) : NULL;
    char copy[SPOTIPLAY_MAX_PATH];
    copy[0] = '\0';
    if (name) {
        size_t n = strlen(name);
        if (n >= sizeof(copy)) n = sizeof(copy) - 1;
        memcpy(copy, name, n);
        copy[n] = '\0';
    }
    close_picker_modal();
    if (copy[0])
        ui_import_m3u_file(copy);
}

void overlays_show_m3u_picker(const sp_m3u_file_list *files)
{
    if (!g_picker_modal || !files) return;
    lv_label_set_text(g_picker_title, "IMPORT PLAYLIST");
    lv_obj_clean(g_picker_list);

    for (size_t i = 0; i < files->count; ++i) {
        lv_obj_t *btn = theme_make_styled_pill(g_picker_list, files->names[i], SP_ROW_W, 52,
                                               SP_PILL_SURFACE, on_picker_choose_m3u, NULL);
        lv_obj_t *lbl = lv_obj_get_child(btn, 0);
        lv_obj_set_width(lbl, 256);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    }

    lv_obj_scroll_to_y(g_picker_list, 0, LV_ANIM_OFF);
    lv_obj_clear_flag(g_picker_modal, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_picker_modal);
    theme_anim_y_from(g_picker_modal, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
}

bool overlays_is_open(void)
{
    if (g_text_modal && !lv_obj_has_flag(g_text_modal, LV_OBJ_FLAG_HIDDEN)) return true;
    if (g_confirm_modal && !lv_obj_has_flag(g_confirm_modal, LV_OBJ_FLAG_HIDDEN)) return true;
    if (g_picker_modal && !lv_obj_has_flag(g_picker_modal, LV_OBJ_FLAG_HIDDEN)) return true;
    return false;
}
