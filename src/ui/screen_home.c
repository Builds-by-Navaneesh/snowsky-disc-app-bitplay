#include "ui.h"
#include "core/playlist.h"
#include "ui/icons.h"
#include "ui/rim_scroll.h"
#include "ui/theme.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define POOL_SIZE          7
#define VIEW_CENTER_Y    (SPOTIPLAY_SCREEN_SIZE / 2)
#define HOME_ROW_PITCH    70
#define HOME_ROW_H_MIN    56
#define HOME_ROW_H_MAX    74
#define HOME_ROW_W_MIN   264
#define HOME_ROW_W_MAX   312
#define HOME_ICON_SLOT_W  18
#define HOME_ICON_PAD_L   22
#define HOME_ICON_GAP     14
#define HOME_TEXT_X       (HOME_ICON_PAD_L + HOME_ICON_SLOT_W + HOME_ICON_GAP)

#define HOME_ID_ARTISTS    0xFFFFFF11U
#define HOME_ID_ALBUMS     0xFFFFFF12U
#define HOME_ID_NEW_PL     0xFFFFFF14U
#define HOME_ID_IMPORT     0xFFFFFF16U
#define HOME_ID_EXIT       0xFFFFFF15U

extern void ui_prompt_exit(void);

typedef struct {
    uint32_t pid;
    const lv_img_dsc_t *marker;
    lv_color_t marker_col;
    char name[SPOTIPLAY_MAX_TEXT];
    char sub[48];
    int count_val;
    bool show_count;
} home_item;

typedef struct {
    lv_obj_t *row;
    lv_obj_t *ic;
    lv_obj_t *title;
    lv_obj_t *sub;
    lv_obj_t *count;
    bool hidden;
    int bound_idx;
    uint32_t bound_pid;
    lv_coord_t last_x;
    lv_coord_t last_y;
    lv_coord_t last_w;
    lv_coord_t last_h;
    lv_coord_t last_rad;
    lv_opa_t last_bg_opa;
    lv_opa_t last_row_opa;
    bool last_is_sel;
    bool last_is_exit;
    bool last_has_sub;
    bool last_has_count;
    lv_coord_t last_count_w;
    const lv_img_dsc_t *last_marker;
    lv_color_t last_marker_col;
    bool last_marker_col_valid;
} home_slot;

static lv_obj_t *g_home_scr;
static lv_obj_t *g_viewport;
static lv_obj_t *g_scroller;
static lv_obj_t *g_spacer;
static lv_obj_t *g_sheet;
static lv_obj_t *g_sheet_title;
static uint32_t g_sheet_pid;
static home_slot g_slots[POOL_SIZE];
static home_item *g_items;
static size_t g_item_count;
static bool g_built_once;
static bool g_long_pressed;
static bool g_dragging_scroll;
static int g_press_idx = -1;
static int g_pressed_slot = -1;

static void update_virtual_rows(void);

static void hide_sheet(void)
{
    if (g_sheet)
        lv_obj_add_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
}

static bool home_rim_blocked(void)
{
    return g_sheet && !lv_obj_has_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void anim_snap_y_cb(void *obj, int32_t v)
{
    lv_obj_scroll_to_y((lv_obj_t *)obj, (lv_coord_t)v, LV_ANIM_OFF);
}

static void stop_snap_anim(void)
{
    if (g_scroller)
        lv_anim_del(g_scroller, anim_snap_y_cb);
}

static void start_snap_to_y(lv_coord_t target_y)
{
    if (!g_scroller || g_item_count == 0)
        return;
    lv_coord_t max_y = (lv_coord_t)((g_item_count - 1) * HOME_ROW_PITCH);
    if (target_y < 0) target_y = 0;
    if (target_y > max_y) target_y = max_y;

    lv_coord_t sy = lv_obj_get_scroll_y(g_scroller);
    stop_snap_anim();
    if (abs(target_y - sy) <= 1) {
        lv_obj_scroll_to_y(g_scroller, target_y, LV_ANIM_OFF);
        update_virtual_rows();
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

static void start_snap_to_nearest(void)
{
    if (!g_scroller || g_item_count == 0)
        return;
    lv_coord_t sy = lv_obj_get_scroll_y(g_scroller);
    int idx = (int)lroundf((float)sy / (float)HOME_ROW_PITCH);
    if (idx < 0) idx = 0;
    if ((size_t)idx >= g_item_count) idx = (int)g_item_count - 1;
    start_snap_to_y((lv_coord_t)(idx * HOME_ROW_PITCH));
}

static void home_rim_snap(lv_obj_t *list)
{
    (void)list;
    start_snap_to_nearest();
}

static void home_rim_label(lv_coord_t scroll_y, lv_coord_t max_y, char *out, size_t out_size)
{
    (void)max_y;
    if (g_item_count == 0) {
        snprintf(out, out_size, "0 / 0");
        return;
    }
    int idx = (int)lroundf((float)scroll_y / (float)HOME_ROW_PITCH);
    if (idx < 0) idx = 0;
    if ((size_t)idx >= g_item_count) idx = (int)g_item_count - 1;
    snprintf(out, out_size, "%d / %u", idx + 1, (unsigned int)g_item_count);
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

static void set_pressed_slot(int slot_idx, bool pressed)
{
    if (g_pressed_slot >= 0 && g_pressed_slot < POOL_SIZE &&
        g_slots[g_pressed_slot].row && (!pressed || g_pressed_slot != slot_idx)) {
        lv_obj_clear_state(g_slots[g_pressed_slot].row, LV_STATE_PRESSED);
        g_pressed_slot = -1;
    }
    if (pressed && slot_idx >= 0 && slot_idx < POOL_SIZE && g_slots[slot_idx].row) {
        lv_obj_add_state(g_slots[slot_idx].row, LV_STATE_PRESSED);
        g_pressed_slot = slot_idx;
    }
}

static int find_slot_for_idx(int item_idx)
{
    if (item_idx < 0)
        return -1;
    for (int s = 0; s < POOL_SIZE; ++s) {
        if (!g_slots[s].hidden && g_slots[s].bound_idx == item_idx)
            return s;
    }
    return -1;
}

static int hit_test_row_idx(lv_point_t pt)
{
    for (int s = 0; s < POOL_SIZE; ++s) {
        home_slot *slot = &g_slots[s];
        if (!slot->row || slot->hidden)
            continue;
        lv_area_t ra;
        lv_obj_get_coords(slot->row, &ra);
        if (pt.x >= ra.x1 && pt.x <= ra.x2 && pt.y >= ra.y1 && pt.y <= ra.y2)
            return slot->bound_idx;
    }
    return -1;
}

static void open_playlist_sheet(uint32_t pid)
{
    if (!SP_PLAYLIST_IS_USER(pid) || !g_sheet)
        return;
    g_sheet_pid = pid;
    const sp_playlist *pl = playlists_find_const(ui_get_playlists(), pid);
    lv_label_set_text(g_sheet_title, pl ? pl->name : "Playlist");
    lv_obj_clear_flag(g_sheet, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_sheet);
    theme_anim_y_from(g_sheet, SPOTIPLAY_SCREEN_SIZE, 0, SP_ANIM_SHEET_MS, false);
}

static void layout_slot_contents(home_slot *slot, const home_item *item,
                                 lv_coord_t rw, lv_coord_t rh, bool is_sel)
{
    if (item->marker) {
        lv_coord_t ix = HOME_ICON_PAD_L + (HOME_ICON_SLOT_W - (lv_coord_t)item->marker->header.w) / 2;
        lv_coord_t iy = (rh - (lv_coord_t)item->marker->header.h) / 2;
        lv_obj_set_pos(slot->ic, ix, iy);
    }

    lv_coord_t right_pad = HOME_ICON_PAD_L;
    if (item->show_count) {
        lv_coord_t ch = lv_font_get_line_height(theme_font_dot_18());
        lv_obj_set_pos(slot->count, rw - HOME_ICON_PAD_L - slot->last_count_w, (rh - ch) / 2);
        right_pad += slot->last_count_w + 10;
    }

    lv_coord_t text_w = rw - HOME_TEXT_X - right_pad;
    if (text_w < 40)
        text_w = 40;

    const lv_font_t *tfont = is_sel ? theme_font_title() : theme_font_body();
    lv_coord_t th = lv_font_get_line_height(tfont);
    if (item->sub[0]) {
        lv_coord_t sh = lv_font_get_line_height(theme_font_meta());
        lv_coord_t top_y = (rh - (th + sh)) / 2;
        lv_obj_set_width(slot->title, text_w);
        lv_obj_set_pos(slot->title, HOME_TEXT_X, top_y);
        lv_obj_set_width(slot->sub, text_w);
        lv_obj_set_pos(slot->sub, HOME_TEXT_X, top_y + th);
    } else {
        lv_obj_set_width(slot->title, text_w);
        lv_obj_set_pos(slot->title, HOME_TEXT_X, (rh - th) / 2);
    }
}

static void update_virtual_rows(void)
{
    if (!g_scroller)
        return;

    size_t count = g_item_count;
    if (count == 0 || !g_items) {
        for (int s = 0; s < POOL_SIZE; ++s) {
            if (g_slots[s].row && !g_slots[s].hidden) {
                lv_obj_add_flag(g_slots[s].row, LV_OBJ_FLAG_HIDDEN);
                g_slots[s].hidden = true;
            }
        }
        return;
    }

    lv_coord_t sy = lv_obj_get_scroll_y(g_scroller);
    int center_idx = (sy + HOME_ROW_PITCH / 2) / HOME_ROW_PITCH;
    if (center_idx < 0) center_idx = 0;
    if ((size_t)center_idx >= count) center_idx = (int)count - 1;

    for (int s = 0; s < POOL_SIZE; ++s) {
        home_slot *slot = &g_slots[s];
        if (!slot->row)
            continue;
        int pos = center_idx + (s - (POOL_SIZE / 2));
        if (pos < 0 || (size_t)pos >= count) {
            if (!slot->hidden) {
                lv_obj_add_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
                slot->hidden = true;
                if (g_pressed_slot == s)
                    set_pressed_slot(-1, false);
            }
            continue;
        }
        if (slot->hidden) {
            lv_obj_clear_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
            slot->hidden = false;
        }

        const home_item *item = &g_items[pos];
        int32_t dist = (int32_t)pos * HOME_ROW_PITCH - sy;
        float abs_d = fabsf((float)dist);
        float norm = abs_d / (float)HOME_ROW_PITCH;
        if (norm > 1.0f) norm = 1.0f;
        float f = 1.0f - norm * norm * (3.0f - 2.0f * norm);

        lv_coord_t rh = (lv_coord_t)(HOME_ROW_H_MIN + (int)(f * (float)(HOME_ROW_H_MAX - HOME_ROW_H_MIN) + 0.5f));
        lv_coord_t rw = (lv_coord_t)(HOME_ROW_W_MIN + (int)(f * (float)(HOME_ROW_W_MAX - HOME_ROW_W_MIN) + 0.5f));
        lv_coord_t rx = (lv_coord_t)((SPOTIPLAY_SCREEN_SIZE - rw) / 2);
        lv_coord_t ry = (lv_coord_t)(VIEW_CENTER_Y + dist - (rh / 2));
        lv_coord_t rad = rh / 2;
        lv_opa_t bg_opa = (lv_opa_t)(f * 255.0f);

        float edge_t = abs_d / 185.0f;
        if (edge_t > 1.0f) edge_t = 1.0f;
        lv_opa_t row_opa = (lv_opa_t)(255.0f - edge_t * 110.0f);

        bool is_sel = (f >= 0.55f);
        bool is_exit = (item->pid == HOME_ID_EXIT);
        bool rebound = (slot->bound_idx != pos || slot->bound_pid != item->pid);
        bool size_changed = (rw != slot->last_w || rh != slot->last_h);
        bool sel_changed = (is_sel != slot->last_is_sel);
        bool exit_changed = (is_exit != slot->last_is_exit);

        if (size_changed) {
            lv_obj_set_size(slot->row, rw, rh);
            slot->last_w = rw;
            slot->last_h = rh;
        }
        if (rad != slot->last_rad) {
            lv_obj_set_style_radius(slot->row, rad, 0);
            slot->last_rad = rad;
        }
        if (rx != slot->last_x || ry != slot->last_y) {
            lv_obj_set_pos(slot->row, rx, ry);
            slot->last_x = rx;
            slot->last_y = ry;
        }
        if (bg_opa != slot->last_bg_opa) {
            lv_obj_set_style_bg_opa(slot->row, bg_opa, 0);
            slot->last_bg_opa = bg_opa;
        }
        if (row_opa != slot->last_row_opa) {
            lv_obj_set_style_opa(slot->row, row_opa, 0);
            slot->last_row_opa = row_opa;
        }

        if (rebound) {
            slot->bound_idx = pos;
            slot->bound_pid = item->pid;

            if (item->marker) {
                if (slot->last_marker != item->marker) {
                    lv_img_set_src(slot->ic, item->marker);
                    slot->last_marker = item->marker;
                }
                if (!slot->last_marker_col_valid || slot->last_marker_col.full != item->marker_col.full) {
                    lv_obj_set_style_img_recolor(slot->ic, item->marker_col, 0);
                    slot->last_marker_col = item->marker_col;
                    slot->last_marker_col_valid = true;
                }
                lv_obj_clear_flag(slot->ic, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(slot->ic, LV_OBJ_FLAG_HIDDEN);
                slot->last_marker = NULL;
            }

            lv_label_set_text(slot->title, item->name);

            bool has_sub = (item->sub[0] != '\0');
            if (has_sub) {
                lv_label_set_text(slot->sub, item->sub);
                if (!slot->last_has_sub)
                    lv_obj_clear_flag(slot->sub, LV_OBJ_FLAG_HIDDEN);
            } else if (slot->last_has_sub) {
                lv_obj_add_flag(slot->sub, LV_OBJ_FLAG_HIDDEN);
            }
            slot->last_has_sub = has_sub;

            if (item->show_count) {
                char cbuf[16];
                snprintf(cbuf, sizeof(cbuf), "%d", item->count_val);
                lv_label_set_text(slot->count, cbuf);
                lv_point_t sz;
                lv_txt_get_size(&sz, cbuf, theme_font_dot_18(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
                slot->last_count_w = sz.x;
                if (!slot->last_has_count)
                    lv_obj_clear_flag(slot->count, LV_OBJ_FLAG_HIDDEN);
            } else {
                slot->last_count_w = 0;
                if (slot->last_has_count)
                    lv_obj_add_flag(slot->count, LV_OBJ_FLAG_HIDDEN);
            }
            slot->last_has_count = item->show_count;
        }

        if (rebound || sel_changed || exit_changed) {
            lv_obj_set_style_text_color(slot->title,
                                        is_exit ? SP_COL_RED : (is_sel ? SP_COL_TEXT : SP_COL_TEXT_2), 0);
            slot->last_is_exit = is_exit;
        }
        if (rebound || sel_changed) {
            lv_obj_set_style_text_font(slot->title,
                                       is_sel ? theme_font_title() : theme_font_body(), 0);
            lv_obj_set_style_text_color(slot->count, is_sel ? SP_COL_TEXT : SP_COL_MUTED, 0);
            slot->last_is_sel = is_sel;
        }
        if (rebound || size_changed || sel_changed) {
            layout_slot_contents(slot, item, rw, rh, is_sel);
        }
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
        g_press_idx = indev ? hit_test_row_idx(pt) : -1;
        set_pressed_slot(find_slot_for_idx(g_press_idx), true);
    } else if (code == LV_EVENT_SCROLL_BEGIN) {
        if (lv_indev_get_act() != NULL) {
            g_dragging_scroll = true;
            g_press_idx = -1;
            stop_snap_anim();
            set_pressed_slot(-1, false);
        }
    } else if (code == LV_EVENT_SCROLL) {
        update_virtual_rows();
    } else if (code == LV_EVENT_LONG_PRESSED) {
        if (!g_dragging_scroll && !rim_scroll_is_active() &&
            g_press_idx >= 0 && (size_t)g_press_idx < g_item_count) {
            uint32_t pid = g_items[g_press_idx].pid;
            if (SP_PLAYLIST_IS_USER(pid)) {
                g_long_pressed = true;
                set_pressed_slot(-1, false);
                open_playlist_sheet(pid);
            }
        }
    } else if (code == LV_EVENT_RELEASED) {
        set_pressed_slot(-1, false);
    } else if (code == LV_EVENT_PRESS_LOST) {
        set_pressed_slot(-1, false);
        g_press_idx = -1;
    } else if (code == LV_EVENT_SCROLL_END) {
        update_virtual_rows();
        if (!rim_scroll_is_active() && g_item_count > 0) {
            g_dragging_scroll = false;
            start_snap_to_nearest();
        }
    } else if (code == LV_EVENT_CLICKED) {
        set_pressed_slot(-1, false);
        if (!g_dragging_scroll && !g_long_pressed && !rim_scroll_is_active() &&
            g_press_idx >= 0 && (size_t)g_press_idx < g_item_count) {
            open_row_id(g_items[g_press_idx].pid);
        }
        g_press_idx = -1;
    }
}

static void create_pool(lv_obj_t *parent)
{
    for (int s = 0; s < POOL_SIZE; ++s) {
        home_slot *slot = &g_slots[s];
        memset(slot, 0, sizeof(*slot));
        slot->bound_idx = -1;
        slot->hidden = true;
        slot->last_x = -1;
        slot->last_y = -1;
        slot->last_w = -1;
        slot->last_h = -1;
        slot->last_rad = -1;
        slot->last_bg_opa = 0;
        slot->last_row_opa = LV_OPA_COVER;
        slot->last_marker_col_valid = false;

        lv_obj_t *row = lv_obj_create(parent);
        lv_obj_set_size(row, HOME_ROW_W_MIN, HOME_ROW_H_MIN);
        lv_obj_set_style_radius(row, HOME_ROW_H_MIN / 2, 0);
        lv_obj_set_style_bg_color(row, SP_COL_SURFACE, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(row, SP_COL_LINE, LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_set_style_anim_time(row, 0, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);

        lv_obj_t *ic = lv_img_create(row);
        lv_obj_set_style_img_recolor_opa(ic, LV_OPA_COVER, 0);
        lv_obj_clear_flag(ic, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *title = lv_label_create(row);
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(title, theme_font_body(), 0);
        lv_obj_set_style_text_color(title, SP_COL_TEXT_2, 0);
        lv_obj_clear_flag(title, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *sub = lv_label_create(row);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(sub, theme_font_meta(), 0);
        lv_obj_set_style_text_color(sub, SP_COL_MUTED, 0);
        lv_obj_clear_flag(sub, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(sub, LV_OBJ_FLAG_HIDDEN);

        lv_obj_t *cnt_lbl = lv_label_create(row);
        lv_obj_set_style_text_font(cnt_lbl, theme_font_dot_18(), 0);
        lv_obj_set_style_text_color(cnt_lbl, SP_COL_MUTED, 0);
        lv_obj_clear_flag(cnt_lbl, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(cnt_lbl, LV_OBJ_FLAG_HIDDEN);

        slot->row = row;
        slot->ic = ic;
        slot->title = title;
        slot->sub = sub;
        slot->count = cnt_lbl;
    }
}

static void set_home_item(size_t slot, uint32_t pid, const lv_img_dsc_t *marker,
                          lv_color_t marker_col, const char *name,
                          const char *sub_text, int count_val, bool show_count)
{
    home_item *it = &g_items[slot];
    it->pid = pid;
    it->marker = marker;
    it->marker_col = marker_col;
    snprintf(it->name, sizeof(it->name), "%s", name ? name : "");
    snprintf(it->sub, sizeof(it->sub), "%s", sub_text ? sub_text : "");
    it->count_val = count_val;
    it->show_count = show_count;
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
    if (!g_scroller)
        return;
    const sp_playlist_store *pls = ui_get_playlists();
    lv_coord_t prev_scroll = lv_obj_get_scroll_y(g_scroller);
    bool first_build = !g_built_once;

    stop_snap_anim();
    set_pressed_slot(-1, false);
    g_press_idx = -1;
    g_dragging_scroll = false;

    free(g_items);
    g_items = NULL;
    g_item_count = 0;

    size_t pl_cnt = pls ? pls->count : 0;
    size_t total = 7 + pl_cnt; /* Liked, All songs, playlists..., Artists, Albums, New, Import, Exit */
    g_items = calloc(total, sizeof(*g_items));
    if (!g_items)
        return;
    g_item_count = total;
    g_built_once = true;

    size_t s = 0;
    size_t liked_cnt = ui_playlist_count(SP_PLAYLIST_LIKED_ID);
    set_home_item(s++, SP_PLAYLIST_LIKED_ID, &sp_icon_dot12, SP_COL_RED,
                  "Liked", liked_cnt == 0 ? "Tap heart to save" : NULL,
                  (int)liked_cnt, true);

    size_t all_cnt = ui_playlist_count(SP_PLAYLIST_ALL_ID);
    set_home_item(s++, SP_PLAYLIST_ALL_ID, &sp_icon_ring12, SP_COL_TEXT,
                  "All songs", all_cnt == 0 ? "No music found" : NULL,
                  (int)all_cnt, true);

    for (size_t i = 0; i < pl_cnt; ++i) {
        const sp_playlist *pl = &pls->items[i];
        set_home_item(s++, pl->id, &sp_icon_square12, SP_COL_TEXT_2,
                      pl->name, NULL, (int)pl->count, true);
    }

    set_home_item(s++, HOME_ID_ARTISTS, &sp_icon_artist, SP_COL_TEXT_2,
                  "Artists", NULL, 0, false);
    set_home_item(s++, HOME_ID_ALBUMS, &sp_icon_album, SP_COL_TEXT_2,
                  "Albums", NULL, 0, false);
    set_home_item(s++, HOME_ID_NEW_PL, &sp_icon_plus, SP_COL_TEXT_2,
                  "New playlist", NULL, 0, false);
    set_home_item(s++, HOME_ID_IMPORT, &sp_icon_chevron, SP_COL_TEXT_2,
                  "Import", NULL, 0, false);
    set_home_item(s++, HOME_ID_EXIT, &sp_icon_close, SP_COL_RED,
                  "Exit BitPlay", NULL, 0, false);

    if (g_spacer)
        lv_obj_set_height(g_spacer, SPOTIPLAY_SCREEN_SIZE + (lv_coord_t)((total - 1) * HOME_ROW_PITCH));
    lv_obj_update_layout(g_scroller);

    lv_coord_t max_y = (lv_coord_t)((total - 1) * HOME_ROW_PITCH);
    lv_coord_t target_y = first_build ? HOME_ROW_PITCH : prev_scroll;
    if (target_y < 0) target_y = 0;
    if (target_y > max_y) target_y = max_y;
    lv_obj_scroll_to_y(g_scroller, target_y, LV_ANIM_OFF);

    for (int i = 0; i < POOL_SIZE; ++i) {
        g_slots[i].bound_idx = -1;
        g_slots[i].bound_pid = 0;
    }
    update_virtual_rows();
}

void screen_home_scroll_to_playlist(uint32_t pid)
{
    if (!g_scroller || !g_items)
        return;
    for (size_t i = 0; i < g_item_count; ++i) {
        if (g_items[i].pid == pid) {
            start_snap_to_y((lv_coord_t)(i * HOME_ROW_PITCH));
            break;
        }
    }
}

lv_obj_t *screen_home_create(const sp_library *lib)
{
    (void)lib;
    g_home_scr = lv_obj_create(NULL);
    theme_style_screen(g_home_scr);

    /* Full-screen virtualized viewport + 1-child scroller (matches screen_playlist.c). */
    g_viewport = lv_obj_create(g_home_scr);
    lv_obj_set_size(g_viewport, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_viewport, 0, 0);
    lv_obj_set_style_bg_opa(g_viewport, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_viewport, 0, 0);
    lv_obj_set_style_pad_all(g_viewport, 0, 0);
    lv_obj_clear_flag(g_viewport, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    create_pool(g_viewport);

    g_scroller = lv_obj_create(g_home_scr);
    lv_obj_set_size(g_scroller, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_scroller, 0, 0);
    lv_obj_set_style_bg_opa(g_scroller, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_scroller, 0, 0);
    lv_obj_set_style_pad_all(g_scroller, 0, 0);
    lv_obj_set_scroll_dir(g_scroller, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(g_scroller, LV_SCROLL_SNAP_NONE);
    lv_obj_set_scrollbar_mode(g_scroller, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_scroller, LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_GESTURE_BUBBLE);

    g_spacer = lv_obj_create(g_scroller);
    lv_obj_set_size(g_spacer, 1, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_spacer, 0, 0);
    lv_obj_set_style_bg_opa(g_spacer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_spacer, 0, 0);
    lv_obj_clear_flag(g_spacer, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_scroller, on_scroller_event, LV_EVENT_ALL, NULL);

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
    (void)rim_scroll_register(g_home_scr, g_scroller, home_rim_blocked, home_rim_snap, home_rim_label);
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
