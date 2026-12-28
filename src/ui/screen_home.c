#include "ui.h"
#include "core/playlist.h"
#include "ui/icons.h"
#include "ui/rim_scroll.h"
#include "ui/theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define HOME_ROW_PITCH     70
#define HOME_ROW_H_MIN     56
#define HOME_ROW_H_MAX     74
#define HOME_ROW_W_MIN    264
#define HOME_ROW_W_MAX    312
#define HOME_PAD_Y        ((SPOTIPLAY_SCREEN_SIZE - HOME_ROW_PITCH) / 2)

#define HOME_ID_ARTISTS    0xFFFFFF11U
#define HOME_ID_ALBUMS     0xFFFFFF12U
#define HOME_ID_NEW_PL     0xFFFFFF14U
#define HOME_ID_IMPORT     0xFFFFFF16U
#define HOME_ID_EXIT       0xFFFFFF15U

extern void ui_prompt_exit(void);

typedef struct {
    lv_obj_t *holder;
    lv_obj_t *row;
    lv_obj_t *title;
    lv_obj_t *count;
    uint32_t pid;
    bool is_sel;
} home_row_ref;

static lv_obj_t *g_home_scr;
static lv_obj_t *g_list;
static lv_obj_t *g_sheet;
static lv_obj_t *g_sheet_title;
static uint32_t g_sheet_pid;
static home_row_ref *g_rows;
static size_t g_row_count;
static bool g_long_pressed;

static void hide_sheet(void)
{
    if (g_sheet)
        lv_obj_add_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
}

static bool home_rim_blocked(void)
{
    return g_sheet && !lv_obj_has_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void home_rim_snap(lv_obj_t *list)
{
    if (!list || g_row_count == 0)
        return;
    lv_coord_t sy = lv_obj_get_scroll_y(list);
    int idx = (int)lroundf((float)sy / (float)HOME_ROW_PITCH);
    if (idx < 0) idx = 0;
    if ((size_t)idx >= g_row_count) idx = (int)g_row_count - 1;
    lv_obj_scroll_to_y(list, (lv_coord_t)(idx * HOME_ROW_PITCH), LV_ANIM_ON);
}

static void home_rim_label(lv_coord_t scroll_y, lv_coord_t max_y, char *out, size_t out_size)
{
    (void)max_y;
    if (g_row_count == 0) {
        snprintf(out, out_size, "0 / 0");
        return;
    }
    int idx = (int)lroundf((float)scroll_y / (float)HOME_ROW_PITCH);
    if (idx < 0) idx = 0;
    if ((size_t)idx >= g_row_count) idx = (int)g_row_count - 1;
    snprintf(out, out_size, "%d / %u", idx + 1, (unsigned int)g_row_count);
}

static void open_row_id(uint32_t pid)
{
    if (pid == SP_PLAYLIST_LIKED_ID)
        ui_open_liked();
    else if (pid == SP_PLAYLIST_ALL_ID)
        ui_open_all_songs();
    else if (pid == HOME_ID_ARTISTS)
        ui_open_browse(SP_BROWSE_ARTISTS);
    else if (pid == HOME_ID_ALBUMS)
        ui_open_browse(SP_BROWSE_ALBUMS);
    else if (pid == HOME_ID_NEW_PL)
        ui_prompt_new_playlist(0);
    else if (pid == HOME_ID_IMPORT)
        ui_prompt_import_playlist();
    else if (pid == HOME_ID_EXIT)
        ui_prompt_exit();
    else
        ui_open_playlist(pid);
}

static void on_search_click(lv_event_t *e) { (void)e; hide_sheet(); ui_prompt_search(); }
static void on_settings_click(lv_event_t *e) { (void)e; hide_sheet(); ui_open_settings(); }
static void on_sheet_open(lv_event_t *e) { (void)e; uint32_t p = g_sheet_pid; hide_sheet(); open_row_id(p); }
static void on_sheet_share(lv_event_t *e) { (void)e; uint32_t p = g_sheet_pid; hide_sheet(); ui_share_playlist(p); }
static void on_sheet_rename(lv_event_t *e) { (void)e; uint32_t p = g_sheet_pid; hide_sheet(); ui_prompt_rename_playlist(p); }
static void on_sheet_delete(lv_event_t *e) { (void)e; uint32_t p = g_sheet_pid; hide_sheet(); ui_prompt_delete_playlist(p); }
static void on_sheet_close(lv_event_t *e) { (void)e; hide_sheet(); }

static void on_row_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    uint32_t pid = (uint32_t)(uintptr_t)lv_event_get_user_data(e);

    if (code == LV_EVENT_PRESSED) {
        g_long_pressed = false;
    } else if (code == LV_EVENT_LONG_PRESSED) {
        if (!SP_PLAYLIST_IS_USER(pid))
            return;
        g_long_pressed = true;
        g_sheet_pid = pid;
        if (g_sheet) {
            const sp_playlist *pl = playlists_find_const(ui_get_playlists(), pid);
            lv_label_set_text(g_sheet_title, pl ? pl->name : "Playlist");
            lv_obj_clear_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_sheet);
            theme_anim_y_from(g_sheet, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
        }
    } else if (code == LV_EVENT_CLICKED) {
        if (!g_long_pressed)
            open_row_id(pid);
    }
}

static void apply_focus_visuals(bool force_font)
{
    if (!g_list || !g_rows || g_row_count == 0)
        return;
    lv_coord_t sy = lv_obj_get_scroll_y(g_list);
    for (size_t i = 0; i < g_row_count; ++i) {
        float dist = fabsf((float)((int32_t)i * HOME_ROW_PITCH - sy));
        float norm = dist / (float)HOME_ROW_PITCH;
        if (norm > 1.0f) norm = 1.0f;
        float f = 1.0f - norm * norm * (3.0f - 2.0f * norm);

        lv_coord_t rh = (lv_coord_t)(HOME_ROW_H_MIN + (int)(f * (float)(HOME_ROW_H_MAX - HOME_ROW_H_MIN) + 0.5f));
        lv_coord_t rw = (lv_coord_t)(HOME_ROW_W_MIN + (int)(f * (float)(HOME_ROW_W_MAX - HOME_ROW_W_MIN) + 0.5f));

        lv_obj_set_size(g_rows[i].row, rw, rh);
        lv_obj_set_style_radius(g_rows[i].row, rh / 2, 0);
        lv_obj_set_style_bg_color(g_rows[i].row, SP_COL_SURFACE, 0);
        lv_obj_set_style_bg_opa(g_rows[i].row, (lv_opa_t)(f * 255.0f), 0);

        float edge_t = dist / 185.0f;
        if (edge_t > 1.0f) edge_t = 1.0f;
        lv_obj_set_style_opa(g_rows[i].holder, (lv_opa_t)(255.0f - edge_t * 110.0f), 0);

        bool is_sel = (f >= 0.55f);
        bool is_exit = (g_rows[i].pid == HOME_ID_EXIT);
        lv_obj_set_style_text_color(g_rows[i].title,
                                    is_exit ? SP_COL_RED : (is_sel ? SP_COL_TEXT : SP_COL_TEXT_2), 0);
        if (g_rows[i].count)
            lv_obj_set_style_text_color(g_rows[i].count, is_sel ? SP_COL_TEXT : SP_COL_MUTED, 0);
        if (force_font || is_sel != g_rows[i].is_sel) {
            g_rows[i].is_sel = is_sel;
            lv_obj_set_style_text_font(g_rows[i].title,
                                       is_sel ? theme_font_title() : theme_font_body(), 0);
        }
    }
}

static void on_list_scroll(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCROLL || code == LV_EVENT_SCROLL_END)
        apply_focus_visuals(false);
}

static void add_home_row(size_t slot, uint32_t pid, const lv_img_dsc_t *marker,
                         lv_color_t marker_col, const char *name,
                         const char *sub_text, int count_val, bool show_count)
{
    /* Fixed-pitch transparent holder keeps flex scroll_y completely jitter-free while pill scales. */
    lv_obj_t *holder = lv_obj_create(g_list);
    lv_obj_set_size(holder, SPOTIPLAY_SCREEN_SIZE, HOME_ROW_PITCH);
    lv_obj_set_style_bg_opa(holder, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(holder, 0, 0);
    lv_obj_set_style_pad_all(holder, 0, 0);
    lv_obj_clear_flag(holder, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(holder, LV_OBJ_FLAG_SCROLL_ON_FOCUS);

    lv_obj_t *row = lv_btn_create(holder);
    lv_obj_set_size(row, HOME_ROW_W_MIN, HOME_ROW_H_MIN);
    lv_obj_align(row, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_radius(row, HOME_ROW_H_MIN / 2, 0);
    lv_obj_set_style_bg_color(row, SP_COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(row, SP_COL_LINE, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_shadow_width(row, 0, 0);
    lv_obj_set_style_pad_hor(row, 22, 0);
    lv_obj_set_style_pad_column(row, 14, 0);
    lv_obj_set_style_anim_time(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(row, on_row_event, LV_EVENT_ALL, (void *)(uintptr_t)pid);

    lv_obj_t *ic_box = lv_obj_create(row);
    lv_obj_set_size(ic_box, 18, 18);
    lv_obj_set_style_bg_opa(ic_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ic_box, 0, 0);
    lv_obj_set_style_pad_all(ic_box, 0, 0);
    lv_obj_clear_flag(ic_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    if (marker) {
        lv_obj_t *ic = lv_img_create(ic_box);
        lv_img_set_src(ic, marker);
        lv_obj_set_style_img_recolor(ic, marker_col, 0);
        lv_obj_set_style_img_recolor_opa(ic, LV_OPA_COVER, 0);
        lv_obj_clear_flag(ic, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_center(ic);
    }

    lv_obj_t *text_col = lv_obj_create(row);
    lv_obj_set_flex_grow(text_col, 1);
    lv_obj_set_height(text_col, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(text_col, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(text_col, 0, 0);
    lv_obj_set_style_pad_all(text_col, 0, 0);
    lv_obj_set_style_pad_row(text_col, 0, 0);
    lv_obj_set_flex_flow(text_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(text_col, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *title = lv_label_create(text_col);
    lv_obj_set_width(title, LV_PCT(100));
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(title, theme_font_body(), 0);
    lv_obj_set_style_text_color(title, pid == HOME_ID_EXIT ? SP_COL_RED : SP_COL_TEXT_2, 0);
    lv_label_set_text(title, name);

    if (sub_text && sub_text[0]) {
        lv_obj_t *sub = lv_label_create(text_col);
        lv_obj_set_width(sub, LV_PCT(100));
        lv_label_set_long_mode(sub, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(sub, theme_font_meta(), 0);
        lv_obj_set_style_text_color(sub, SP_COL_MUTED, 0);
        lv_label_set_text(sub, sub_text);
    }

    lv_obj_t *cnt_lbl = NULL;
    if (show_count) {
        cnt_lbl = lv_label_create(row);
        lv_obj_set_style_text_font(cnt_lbl, theme_font_dot_18(), 0);
        lv_obj_set_style_text_color(cnt_lbl, SP_COL_MUTED, 0);
        char cbuf[16];
        snprintf(cbuf, sizeof(cbuf), "%d", count_val);
        lv_label_set_text(cnt_lbl, cbuf);
    }

    g_rows[slot].holder = holder;
    g_rows[slot].row = row;
    g_rows[slot].title = title;
    g_rows[slot].count = cnt_lbl;
    g_rows[slot].pid = pid;
    g_rows[slot].is_sel = false;
}

static void build_playlist_sheet(lv_obj_t *parent)
{
    g_sheet = lv_obj_create(parent);
    lv_obj_set_size(g_sheet, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_sheet, 0, 0);
    lv_obj_set_style_bg_color(g_sheet, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_sheet, 0, 0);
    lv_obj_set_style_pad_all(g_sheet, 0, 0);
    lv_obj_clear_flag(g_sheet, LV_OBJ_FLAG_SCROLLABLE);

    g_sheet_title = lv_label_create(g_sheet);
    lv_obj_set_width(g_sheet_title, 200);
    lv_label_set_long_mode(g_sheet_title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(g_sheet_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_sheet_title, theme_font_body(), 0);
    lv_obj_set_style_text_color(g_sheet_title, SP_COL_TEXT, 0);
    lv_obj_align(g_sheet_title, LV_ALIGN_TOP_MID, 0, 32);

    lv_obj_t *list = lv_obj_create(g_sheet);
    lv_obj_set_size(list, 300, 246);
    lv_obj_set_pos(list, 30, 62);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 0, 0);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(list, LV_OBJ_FLAG_SCROLLABLE);

    (void)theme_make_styled_pill(list, "Open", 228, 44, SP_PILL_SURFACE, on_sheet_open, NULL);
    (void)theme_make_styled_pill(list, "Share", 268, 44, SP_PILL_SURFACE, on_sheet_share, NULL);
    (void)theme_make_styled_pill(list, "Rename", 284, 44, SP_PILL_SURFACE, on_sheet_rename, NULL);
    (void)theme_make_styled_pill(list, "Delete", 268, 44, SP_PILL_DANGER, on_sheet_delete, NULL);
    (void)theme_make_styled_pill(list, "Close", 216, 44, SP_PILL_SURFACE, on_sheet_close, NULL);

    (void)theme_make_sheet_handle(g_sheet, SP_HANDLE_Y, on_sheet_close, NULL);
    lv_obj_add_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
}

void screen_home_rebuild(void)
{
    if (!g_list)
        return;
    const sp_playlist_store *pls = ui_get_playlists();
    lv_coord_t prev_scroll = lv_obj_get_scroll_y(g_list);
    bool first_build = (g_row_count == 0);

    free(g_rows);
    g_rows = NULL;
    g_row_count = 0;
    lv_obj_clean(g_list);

    size_t pl_cnt = pls ? pls->count : 0;
    size_t total = 7 + pl_cnt; /* Liked, All songs, playlists..., Artists, Albums, New, Import, Exit */
    g_rows = calloc(total, sizeof(*g_rows));
    if (!g_rows)
        return;
    g_row_count = total;

    size_t s = 0;
    size_t liked_cnt = ui_playlist_count(SP_PLAYLIST_LIKED_ID);
    add_home_row(s++, SP_PLAYLIST_LIKED_ID, &sp_icon_dot12, SP_COL_RED,
                 "Liked", liked_cnt == 0 ? "Tap heart to save" : NULL,
                 (int)liked_cnt, true);

    size_t all_cnt = ui_playlist_count(SP_PLAYLIST_ALL_ID);
    add_home_row(s++, SP_PLAYLIST_ALL_ID, &sp_icon_ring12, SP_COL_TEXT,
                 "All songs", all_cnt == 0 ? "No music found" : NULL,
                 (int)all_cnt, true);

    for (size_t i = 0; i < pl_cnt; ++i) {
        const sp_playlist *pl = &pls->items[i];
        add_home_row(s++, pl->id, &sp_icon_square12, SP_COL_TEXT_2,
                     pl->name, NULL, (int)pl->count, true);
    }

    add_home_row(s++, HOME_ID_ARTISTS, &sp_icon_artist, SP_COL_TEXT_2,
                 "Artists", NULL, 0, false);
    add_home_row(s++, HOME_ID_ALBUMS, &sp_icon_album, SP_COL_TEXT_2,
                 "Albums", NULL, 0, false);
    add_home_row(s++, HOME_ID_NEW_PL, &sp_icon_plus, SP_COL_TEXT_2,
                 "New playlist", NULL, 0, false);
    add_home_row(s++, HOME_ID_IMPORT, &sp_icon_chevron, SP_COL_TEXT_2,
                 "Import", NULL, 0, false);
    add_home_row(s++, HOME_ID_EXIT, &sp_icon_close, SP_COL_RED,
                 "Exit BitPlay", NULL, 0, false);

    lv_obj_update_layout(g_list);
    lv_coord_t target_y = first_build ? HOME_ROW_PITCH : prev_scroll;
    lv_obj_scroll_to_y(g_list, target_y, LV_ANIM_OFF);
    apply_focus_visuals(true);
}

void screen_home_scroll_to_playlist(uint32_t pid)
{
    if (!g_list || !g_rows)
        return;
    for (size_t i = 0; i < g_row_count; ++i) {
        if (g_rows[i].pid == pid) {
            lv_obj_scroll_to_y(g_list, (lv_coord_t)(i * HOME_ROW_PITCH), LV_ANIM_ON);
            apply_focus_visuals(false);
            break;
        }
    }
}

lv_obj_t *screen_home_create(const sp_library *lib)
{
    (void)lib;
    g_home_scr = lv_obj_create(NULL);
    theme_style_screen(g_home_scr);

    /* Full-screen scrolling list behind floating top buttons. */
    g_list = lv_obj_create(g_home_scr);
    lv_obj_set_size(g_list, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_list, 0, 0);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_set_style_pad_top(g_list, HOME_PAD_Y, 0);
    lv_obj_set_style_pad_bottom(g_list, HOME_PAD_Y, 0);
    lv_obj_set_style_pad_row(g_list, 0, 0);
    lv_obj_set_flex_flow(g_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(g_list, LV_SCROLL_SNAP_CENTER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(g_list, on_list_scroll, LV_EVENT_ALL, NULL);

    /* Floating top bar above the full-screen Home list. */
    lv_obj_t *search_btn = theme_make_icon_img_btn(g_home_scr, &sp_icon_search, 44, false,
                                                   on_search_click, NULL);
    lv_obj_set_pos(search_btn, SP_BACK_X, SP_BACK_Y);

    lv_obj_t *red_dot = theme_make_dot(g_home_scr, 8, SP_COL_RED);
    lv_obj_set_pos(red_dot, 176, 48);

    lv_obj_t *set_btn = theme_make_icon_img_btn(g_home_scr, &sp_icon_settings, 44, false,
                                                on_settings_click, NULL);
    lv_obj_set_pos(set_btn, SP_RIGHT_X, SP_RIGHT_Y);

    build_playlist_sheet(g_home_scr);
    screen_home_rebuild();
    (void)rim_scroll_register(g_home_scr, g_list, home_rim_blocked, home_rim_snap, home_rim_label);
    return g_home_scr;
}

lv_obj_t *screen_home_obj(void)
{
    return g_home_scr;
}

bool screen_home_is_sheet_open(void)
{
    return g_sheet && !lv_obj_has_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
}
