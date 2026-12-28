#include "ui.h"
#include "core/library.h"
#include "core/lyrics.h"
#include "core/m3u.h"
#include "core/player_logic.h"
#include "platform/art_baker.h"
#include "platform/platform.h"
#include "ui/rim_scroll.h"
#include "ui/theme.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define TOAST_DURATION_MS    1800U
#define VOLUME_POPUP_MS      1400U
#define VOLUME_STEP          1
#define PLAY_CLICK_WINDOW_MS 500U
#define STATE_SAVE_DELAY_MS  1200U

lv_obj_t *screen_home_create(const sp_library *lib);
lv_obj_t *screen_home_obj(void);
void screen_home_rebuild(void);
void screen_home_scroll_to_playlist(uint32_t pid);
bool screen_home_is_sheet_open(void);

lv_obj_t *screen_playlist_create(const sp_library *lib);
lv_obj_t *screen_playlist_obj(void);
void screen_playlist_show(uint32_t playlist_id, bool start_edit);
uint32_t screen_playlist_current_id(void);
bool screen_playlist_is_editing(void);
bool screen_playlist_is_sheet_open(void);
bool screen_playlist_is_busy(void);
void screen_playlist_reload(void);
void screen_playlist_set_mini_visible(bool visible);
void screen_playlist_refresh_focus(void);
void screen_playlist_destroy(void);

lv_obj_t *screen_nowplaying_create(void);
lv_obj_t *screen_nowplaying_obj(void);
void screen_nowplaying_notify_skip(int dir);
bool screen_nowplaying_is_arc_dragging(void);
bool screen_nowplaying_is_sheet_open(void);
bool screen_nowplaying_blocks_qs(lv_coord_t x, lv_coord_t y);
void screen_nowplaying_update(const sp_track *track, const sp_audio_snapshot *snap,
                              bool shuffle, sp_repeat_mode repeat);
void screen_nowplaying_poll(void);
lv_obj_t *screen_vinyl_create(void);
lv_obj_t *screen_vinyl_obj(void);
void screen_vinyl_update(const sp_track *track, bool playing);
void screen_vinyl_destroy(void);
lv_obj_t *screen_queue_create(void);
lv_obj_t *screen_queue_obj(void);
void screen_queue_reload(void);
void screen_queue_destroy(void);
lv_obj_t *screen_lyrics_create(void);
lv_obj_t *screen_lyrics_obj(void);
void screen_lyrics_set_track(const sp_track *track, const sp_lyrics *lrc);
void screen_lyrics_update(uint32_t pos_ms, bool playing);
void screen_lyrics_destroy(void);
lv_obj_t *screen_eq_create(void);
lv_obj_t *screen_eq_obj(void);
void screen_eq_load_active(void);
bool screen_eq_is_sheet_open(void);
void screen_eq_back(void);
lv_obj_t *screen_browse_create(void);
lv_obj_t *screen_browse_obj(void);
void screen_browse_show(sp_browse_mode mode);
void screen_browse_reload(void);
void screen_browse_destroy(void);
lv_obj_t *screen_settings_create(void);
lv_obj_t *screen_settings_obj(void);

typedef void (*text_submit_cb)(const char *text, void *user_data);
typedef void (*confirm_cb)(void *user_data);
void overlays_create(void);
void overlays_show_text_modal(const char *title, const char *initial_text,
                              text_submit_cb cb, void *user_data);
void overlays_show_confirm(const char *message, const char *ok_label,
                           confirm_cb cb, void *user_data);
void overlays_show_playlist_picker(uint64_t track_id);
void overlays_show_song_picker(uint32_t playlist_id);
void overlays_show_m3u_picker(const sp_m3u_file_list *files);

static sp_library *g_lib;
static sp_playlist_store g_playlists;
static sp_liked_store g_liked;
static sp_index_list g_filter_indices;
static char g_filter_title[SPOTIPLAY_MAX_TEXT];
static bool g_filter_from_browse;
static sp_browse_mode g_last_browse_mode;
static sp_settings g_settings;
static int16_t g_sleep_minutes;
static uint32_t g_sleep_deadline_ms;
static uint32_t g_last_activity_ms;
static uint32_t g_last_idle_power_ms;
static uint32_t g_init_ms;
static bool g_pending_launch_rescan;
static bool g_poweroff_requested;
static sp_queue g_queue;
static sp_lyrics g_lyrics;
static sp_eq_store g_eq;
static sp_player_logic g_player;
static char g_data_dir[SPOTIPLAY_MAX_PATH];
static char g_state_path[SPOTIPLAY_MAX_PATH + 32];
static char g_playlists_path[SPOTIPLAY_MAX_PATH + 32];
static char g_eq_path[SPOTIPLAY_MAX_PATH + 32];
static char g_settings_path[SPOTIPLAY_MAX_PATH + 32];
static char g_liked_path[SPOTIPLAY_MAX_PATH + 32];
static char g_index_path[SPOTIPLAY_MAX_PATH + 32];
static bool g_should_exit;
static lv_obj_t *g_return_scr;
static lv_obj_t *g_queue_return_scr;
static lv_obj_t *g_eq_return_scr;
static lv_obj_t *g_settings_return_scr;
static unsigned int g_last_eq_bypass_rate;
static unsigned int g_consecutive_failures;
static uint32_t g_last_finished_seq;
static uint32_t g_last_gapless_seq;
static uint32_t g_next_sent_seq;
static sp_audio_state g_last_audio_state;
static bool g_state_dirty;
static uint32_t g_state_dirty_at;
static unsigned int g_play_clicks;
static uint32_t g_play_last_ms;
static unsigned int g_volup_clicks;
static uint32_t g_volup_last_ms;
static unsigned int g_voldn_clicks;
static uint32_t g_voldn_last_ms;
static unsigned int g_pre_mute_vol = 20U;
static uint64_t g_pending_add_track_id;
static uint32_t g_rename_pid;
static uint32_t g_delete_pid;

static lv_obj_t *g_toast;
static lv_obj_t *g_toast_lbl;
static uint32_t g_toast_at;

static lv_obj_t *g_vol_popup;
static lv_obj_t *g_vol_dots;
static lv_obj_t *g_vol_value;
static unsigned int g_vol_pct_shown;
static uint32_t g_vol_popup_at;
static bool g_vol_popup_dragging;

static void vol_dots_draw_cb(lv_event_t *e)
{
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_opa = LV_OPA_COVER;

    /* Dotted arc r=123 from 135 deg to 405 deg (270 deg sweep, matching 08-volume-toast.png). */
    const int total = 30;
    int filled = (int)((g_vol_pct_shown * (unsigned int)total + 50U) / 100U);
    for (int i = 0; i <= total; ++i) {
        int a = 135 + i * 9;
        lv_coord_t x = (lv_coord_t)(180 + ((123 * lv_trigo_sin(a + 90)) >> LV_TRIGO_SHIFT));
        lv_coord_t y = (lv_coord_t)(180 + ((123 * lv_trigo_sin(a)) >> LV_TRIGO_SHIFT));
        lv_area_t r = { x - 3, y - 3, x + 3, y + 3 };
        d.bg_color = (g_vol_pct_shown >= 100U || i < filled) ? SP_COL_TEXT : SP_COL_DOT_OFF;
        lv_draw_rect(ctx, &d, &r);
    }
}

static void mark_state_dirty(void)
{
    g_state_dirty = true;
    g_state_dirty_at = lv_tick_get();
}

static void save_state_ex(bool notify)
{
    sp_audio_snapshot snap;
    platform_audio_get_snapshot(&snap, NULL);
    if (g_player.has_track)
        g_player.position_ms = snap.position_ms;
    g_player.volume = snap.volume;
    if (g_state_path[0]) {
        int rc = player_logic_save_state_ex(&g_player, &g_queue, g_state_path);
        if (rc != 0 && notify)
            ui_show_toast("Save failed (state)");
    }
    g_state_dirty = false;
}

static void save_state_now(void)
{
    save_state_ex(true);
}

void ui_save_playlists_now(void)
{
    if (g_playlists_path[0]) {
        int rc = playlists_save(&g_playlists, g_playlists_path);
        if (rc != 0)
            ui_show_toast("Save failed (playlists)");
    }
}

size_t ui_playlist_count(uint32_t playlist_id)
{
    if (playlist_id == SP_PLAYLIST_LIKED_ID)
        return g_liked.count;
    if (playlist_id == SP_PLAYLIST_FILTER_ID)
        return g_filter_indices.count;
    return playlists_track_count(&g_playlists, playlist_id, g_lib);
}

const sp_track *ui_playlist_resolve(uint32_t playlist_id, size_t pos)
{
    if (!g_lib)
        return NULL;
    if (playlist_id == SP_PLAYLIST_LIKED_ID)
        return liked_resolve_track(&g_liked, pos, g_lib);
    if (playlist_id == SP_PLAYLIST_FILTER_ID) {
        if (pos >= g_filter_indices.count)
            return NULL;
        size_t li = g_filter_indices.indices[pos];
        return li < g_lib->count ? &g_lib->items[li] : NULL;
    }
    return playlists_resolve_track(&g_playlists, playlist_id, pos, g_lib);
}

int ui_playlist_find_pos(uint32_t playlist_id, uint64_t track_id)
{
    if (!g_lib)
        return -1;
    if (playlist_id == SP_PLAYLIST_LIKED_ID) {
        for (size_t i = 0; i < g_liked.count; ++i) {
            if (g_liked.items[i].track_id == track_id)
                return (int)i;
        }
        return -1;
    }
    if (playlist_id == SP_PLAYLIST_FILTER_ID) {
        for (size_t i = 0; i < g_filter_indices.count; ++i) {
            size_t li = g_filter_indices.indices[i];
            if (li < g_lib->count && g_lib->items[li].id == track_id)
                return (int)i;
        }
        return -1;
    }
    return playlists_find_track_pos(&g_playlists, playlist_id, track_id, g_lib);
}

const sp_track *ui_playlist_lead_cover(uint32_t playlist_id)
{
    if (!g_lib)
        return NULL;
    if (playlist_id == SP_PLAYLIST_LIKED_ID)
        return liked_lead_track_with_cover(&g_liked, g_lib);
    if (playlist_id == SP_PLAYLIST_FILTER_ID)
        return g_filter_indices.count > 0 ? ui_playlist_resolve(playlist_id, 0) : NULL;
    return playlists_lead_track_with_cover(&g_playlists, playlist_id, g_lib);
}

static const sp_track *current_track(void)
{
    if (!g_lib || !g_player.has_track)
        return NULL;
    if (g_player.playing_from_queue && g_player.current_track_id != 0) {
        const sp_track *qt = library_find_by_id(g_lib, g_player.current_track_id);
        if (qt)
            return qt;
    }
    const sp_track *t = ui_playlist_resolve(g_player.playlist_id, g_player.current_index);
    if (!t && g_player.current_track_id != 0)
        t = library_find_by_id(g_lib, g_player.current_track_id);
    return t;
}

static void reload_track_lyrics(const sp_track *t)
{
    if (t && g_lib)
        (void)lyrics_load_for_track(&g_lyrics, g_lib, t);
    else
        lyrics_free(&g_lyrics);
    screen_lyrics_set_track(t, &g_lyrics);
}

static void sync_gapless_next(void)
{
    if (!g_lib || !g_settings.gapless || g_player.play_once ||
        g_player.repeat == SP_REPEAT_ONE || g_sleep_minutes == SP_SLEEP_DUR_TRACK) {
        g_next_sent_seq = platform_audio_set_next(NULL, 0);
        return;
    }

    const sp_track *nt = NULL;
    if (g_queue.count > 0) {
        for (size_t i = 0; i < g_queue.count; ++i) {
            nt = queue_resolve_track(&g_queue, i, g_lib);
            if (nt)
                break;
        }
    } else {
        nt = ui_peek_next_playlist_track();
    }

    if (!nt) {
        g_next_sent_seq = platform_audio_set_next(NULL, 0);
        return;
    }

    char abs_path[SPOTIPLAY_MAX_PATH * 2];
    if (library_track_abs_path(g_lib, nt, abs_path, sizeof(abs_path)) == 0)
        g_next_sent_seq = platform_audio_set_next(abs_path, nt->duration_ms);
    else
        g_next_sent_seq = platform_audio_set_next(NULL, 0);
}

static void commit_gapless_logical_advance(void)
{
    /* Audio worker already swapped decode handle into the live PCM stream; update UI state only. */
    sp_queue_item qi;
    while (queue_pop_front(&g_queue, &qi)) {
        const sp_track *qt = g_lib ? library_find_by_id(g_lib, qi.track_id) : NULL;
        if (!qt && g_lib && qi.rel_path[0])
            qt = library_find_by_path(g_lib, qi.rel_path);
        if (!qt)
            continue;
        g_player.has_track = true;
        g_player.playing_from_queue = true;
        g_player.current_track_id = qt->id;
        g_player.position_ms = 0;
        reload_track_lyrics(qt);
        save_state_now();
        screen_queue_reload();
        sync_gapless_next();
        return;
    }

    g_player.playing_from_queue = false;
    size_t next_pos = 0;
    if (player_logic_next(&g_player, true, &next_pos) == SP_NAV_TRACK) {
        const sp_track *t = ui_playlist_resolve(g_player.playlist_id, next_pos);
        if (t) {
            player_logic_select(&g_player, next_pos, t->id);
            g_player.position_ms = 0;
            reload_track_lyrics(t);
            save_state_now();
            screen_queue_reload();
            sync_gapless_next();
        }
    }
}

static bool advance_with_queue_ex(bool auto_advance, bool skip_repeat_one);

static void handle_track_failure(const char *msg)
{
    ++g_consecutive_failures;
    if (g_consecutive_failures >= 5U) {
        (void)platform_audio_stop();
        ui_show_toast("5 tracks failed - stopped");
        return;
    }
    ui_show_toast(msg ? msg : "Bad track - skipping");
    (void)advance_with_queue_ex(true, true);
}

static void load_playlist_pos(uint32_t playlist_id, size_t pos, uint32_t start_ms, bool auto_play)
{
    size_t cnt = ui_playlist_count(playlist_id);
    if (pos >= cnt)
        return;
    if (g_player.playlist_id != playlist_id || g_player.track_count != cnt) {
        g_player.playlist_id = playlist_id;
        player_logic_set_track_count(&g_player, cnt);
    }
    const sp_track *t = ui_playlist_resolve(playlist_id, pos);
    if (!t) {
        g_player.current_index = pos;
        g_player.has_track = true;
        g_player.playing_from_queue = false;
        handle_track_failure("Missing track - skipping");
        return;
    }
    char abs_path[SPOTIPLAY_MAX_PATH * 2];
    if (library_track_abs_path(g_lib, t, abs_path, sizeof(abs_path)) != 0) {
        g_player.current_index = pos;
        g_player.has_track = true;
        g_player.playing_from_queue = false;
        handle_track_failure("Missing track - skipping");
        return;
    }

    g_player.playing_from_queue = false;
    player_logic_select(&g_player, pos, t->id);
    g_player.position_ms = start_ms;
    (void)platform_audio_load(abs_path, start_ms, t->duration_ms, auto_play);
    reload_track_lyrics(t);
    if (auto_play)
        save_state_now();
    screen_queue_reload();
    sync_gapless_next();
}

static bool advance_with_queue_ex(bool auto_advance, bool skip_repeat_one)
{
    if (auto_advance && !skip_repeat_one && g_sleep_minutes == SP_SLEEP_DUR_TRACK) {
        g_sleep_minutes = SP_SLEEP_DUR_OFF;
        g_sleep_deadline_ms = 0;
        if (g_settings.sleep_action == SP_SLEEP_ACT_POWEROFF && platform_can_poweroff()) {
            g_poweroff_requested = true;
            g_should_exit = true;
            return false;
        }
        (void)platform_audio_pause();
        save_state_now();
        ui_show_toast("Sleep timer paused");
        quick_settings_refresh();
        screen_settings_refresh();
        sync_gapless_next();
        return false;
    }
    if (auto_advance && !skip_repeat_one && g_player.play_once && g_player.has_track) {
        (void)platform_audio_pause();
        save_state_now();
        return false;
    }
    if (auto_advance && !skip_repeat_one && g_player.repeat == SP_REPEAT_ONE && g_player.has_track) {
        (void)platform_audio_seek(0);
        (void)platform_audio_play();
        return true;
    }

    /* Queue always plays before the underlying playlist resumes where it left off. */
    sp_queue_item qi;
    while (queue_pop_front(&g_queue, &qi)) {
        const sp_track *qt = g_lib ? library_find_by_id(g_lib, qi.track_id) : NULL;
        if (!qt && g_lib && qi.rel_path[0])
            qt = library_find_by_path(g_lib, qi.rel_path);
        if (!qt)
            continue;
        char abs_path[SPOTIPLAY_MAX_PATH * 2];
        if (library_track_abs_path(g_lib, qt, abs_path, sizeof(abs_path)) != 0)
            continue;

        g_player.has_track = true;
        g_player.playing_from_queue = true;
        g_player.current_track_id = qt->id;
        g_player.position_ms = 0;
        /* Note: g_player.playlist_id & g_player.current_index stay untouched! */
        (void)platform_audio_load(abs_path, 0, qt->duration_ms, true);
        reload_track_lyrics(qt);
        save_state_now();
        screen_queue_reload();
        sync_gapless_next();
        return true;
    }

    /* Queue is empty -> resume underlying playlist cleanly. */
    g_player.playing_from_queue = false;
    size_t next_pos = 0;
    sp_nav_result nav = player_logic_next(&g_player, auto_advance, &next_pos);
    if (nav == SP_NAV_RESTART) {
        (void)platform_audio_seek(0);
        (void)platform_audio_play();
        return true;
    }
    if (nav == SP_NAV_TRACK) {
        load_playlist_pos(g_player.playlist_id, next_pos, 0, true);
        return true;
    }
    save_state_now();
    screen_queue_reload();
    sync_gapless_next();
    return false;
}

static bool advance_with_queue(bool auto_advance)
{
    return advance_with_queue_ex(auto_advance, false);
}

static void on_playlist_gesture(lv_event_t *e)
{
    (void)e;
    if (screen_playlist_is_busy())
        return;
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev)
        return;
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_RIGHT) {
#if !UI_SCREEN_ANIM
        if (screen_playlist_current_id() == SP_PLAYLIST_FILTER_ID && g_filter_from_browse)
            ui_back_from_filter();
        else
            ui_go_home();
#endif
    }
}

static void on_create_playlist_submit(const char *text, void *ud)
{
    (void)ud;
    uint32_t new_id = 0;
    int rc = playlists_create(&g_playlists, text, &new_id);
    if (rc != 0) {
        ui_show_toast("Enter a name");
        return;
    }
    if (g_pending_add_track_id != 0) {
        const sp_track *t = library_find_by_id(g_lib, g_pending_add_track_id);
        g_pending_add_track_id = 0;
        if (t)
            (void)playlists_add_track(&g_playlists, new_id, t);
    }
    ui_save_playlists_now();
    screen_home_rebuild();
    if (lv_scr_act() == screen_home_obj())
        screen_home_scroll_to_playlist(new_id);
    ui_show_toast("Playlist created");
}

static void on_rename_playlist_submit(const char *text, void *ud)
{
    (void)ud;
    if (playlists_rename(&g_playlists, g_rename_pid, text) != 0) {
        ui_show_toast("Enter a name");
        return;
    }
    ui_save_playlists_now();
    ui_playlists_changed(g_rename_pid, true);
    ui_show_toast("Renamed");
}

static void on_delete_playlist_confirm(void *ud)
{
    (void)ud;
    uint32_t pid = g_delete_pid;
    if (playlists_delete(&g_playlists, pid) != 0)
        return;
    ui_save_playlists_now();
    if (g_player.playlist_id == pid) {
        g_player.playlist_id = SP_PLAYLIST_ALL_ID;
        size_t cnt = playlists_track_count(&g_playlists, SP_PLAYLIST_ALL_ID, g_lib);
        player_logic_set_track_count(&g_player, cnt);
        if (g_player.has_track) {
            int pos = library_index_by_id(g_lib, g_player.current_track_id);
            if (pos >= 0)
                player_logic_select(&g_player, (size_t)pos, g_player.current_track_id);
        }
        save_state_now();
    }
    screen_home_rebuild();
    if (screen_playlist_current_id() == pid)
        ui_go_home();
    ui_show_toast("Playlist deleted");
}

static void on_exit_confirm(void *ud)
{
    (void)ud;
    ui_request_exit();
}

void ui_prompt_exit(void)
{
    overlays_show_confirm("Exit BitPlay?", "Exit", on_exit_confirm, NULL);
}

static void create_toast_layer(void)
{
    /* Top pill 180x44 (widens up to 220) at y=52 — never overlaps mini player (08-volume-toast.png). */
    g_toast = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_toast, LV_SIZE_CONTENT, 44);
    lv_obj_set_style_min_width(g_toast, 180, 0);
    lv_obj_set_style_max_width(g_toast, 220, 0);
    lv_obj_align(g_toast, LV_ALIGN_TOP_MID, 0, 52);
    lv_obj_set_style_radius(g_toast, 22, 0);
    lv_obj_set_style_bg_color(g_toast, SP_COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(g_toast, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_toast, 1, 0);
    lv_obj_set_style_border_color(g_toast, SP_COL_LINE, 0);
    lv_obj_set_style_pad_hor(g_toast, 18, 0);
    lv_obj_set_style_pad_ver(g_toast, 0, 0);
    lv_obj_set_flex_flow(g_toast, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g_toast, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(g_toast, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    g_toast_lbl = lv_label_create(g_toast);
    lv_obj_set_style_text_font(g_toast_lbl, theme_font_small(), 0);
    lv_obj_set_style_text_color(g_toast_lbl, SP_COL_TEXT, 0);
    lv_obj_set_style_max_width(g_toast_lbl, 184, 0);
    lv_label_set_long_mode(g_toast_lbl, LV_LABEL_LONG_DOT);
    lv_label_set_text(g_toast_lbl, "");

    lv_obj_add_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
}

static void on_vol_popup_touch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        lv_indev_t *indev = lv_indev_get_act();
        if (!indev)
            return;
        g_vol_popup_dragging = true;
        g_vol_popup_at = lv_tick_get();

        lv_point_t pt;
        lv_indev_get_point(indev, &pt);
        float dx = (float)pt.x - 180.0f;
        float dy = (float)pt.y - 180.0f;
        float r = sqrtf(dx * dx + dy * dy);
        if (r >= 55.0f) {
            float ang = atan2f(dy, dx) * (180.0f / 3.14159265f);
            /* Arc runs from 135 deg (0%) clockwise 270 deg to 45 deg (100%). */
            float rel = ang - 135.0f;
            while (rel < 0.0f) rel += 360.0f;
            if (rel > 270.0f)
                rel = (rel > 315.0f) ? 0.0f : 270.0f;
            int pct = (int)lroundf((rel * 100.0f) / 270.0f);
            if (pct < 0) pct = 0;
            unsigned int max_vol = ui_get_max_volume();
            if ((unsigned int)pct > max_vol) pct = (int)max_vol;
            ui_set_volume_silent((unsigned int)pct);
            g_vol_pct_shown = (unsigned int)pct;
            if (g_vol_value)
                lv_label_set_text_fmt(g_vol_value, "%u", g_vol_pct_shown);
            if (g_vol_dots)
                lv_obj_invalidate(g_vol_dots);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        g_vol_popup_dragging = false;
        g_vol_popup_at = lv_tick_get();
    }
}

static void create_volume_popup(void)
{
    /* Full-screen BG with interactive 270 deg dotted perimeter dial (08-volume-toast.png). */
    g_vol_popup = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_vol_popup, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_vol_popup, 0, 0);
    lv_obj_set_style_bg_color(g_vol_popup, SP_COL_BG, 0);
    lv_obj_set_style_bg_opa(g_vol_popup, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_vol_popup, 0, 0);
    lv_obj_set_style_pad_all(g_vol_popup, 0, 0);
    lv_obj_clear_flag(g_vol_popup, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_vol_popup, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_vol_popup, on_vol_popup_touch, LV_EVENT_ALL, NULL);

    g_vol_dots = lv_obj_create(g_vol_popup);
    lv_obj_set_size(g_vol_dots, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_vol_dots, 0, 0);
    lv_obj_set_style_bg_opa(g_vol_dots, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_vol_dots, 0, 0);
    lv_obj_clear_flag(g_vol_dots, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_vol_dots, vol_dots_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    g_vol_value = lv_label_create(g_vol_popup);
    lv_obj_set_width(g_vol_value, 200);
    lv_obj_set_style_text_align(g_vol_value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_vol_value, theme_font_dot_80(), 0);
    lv_obj_set_style_text_color(g_vol_value, SP_COL_TEXT, 0);
    lv_label_set_text(g_vol_value, "20");
    lv_obj_align(g_vol_value, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(g_vol_value, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *cap = lv_label_create(g_vol_popup);
    lv_obj_set_style_text_font(cap, theme_font_meta(), 0);
    lv_obj_set_style_text_color(cap, SP_COL_MUTED, 0);
    lv_label_set_text(cap, "Volume");
    lv_obj_align(cap, LV_ALIGN_CENTER, 0, 56);
    lv_obj_clear_flag(cap, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_add_flag(g_vol_popup, LV_OBJ_FLAG_HIDDEN);
}

void ui_init(sp_library *lib, const char *data_dir)
{
    g_lib = lib;
    g_should_exit = false;
    g_poweroff_requested = false;
    g_last_finished_seq = 0;
    g_last_gapless_seq = 0;
    g_next_sent_seq = 0;
    g_last_audio_state = SP_AUDIO_STOPPED;
    g_state_dirty = false;
    g_play_clicks = 0;
    g_volup_clicks = 0;
    g_voldn_clicks = 0;
    g_vol_popup_dragging = false;
    g_consecutive_failures = 0;
    g_sleep_minutes = SP_SLEEP_DUR_OFF;
    g_sleep_deadline_ms = 0;
    g_init_ms = lv_tick_get();
    g_last_activity_ms = g_init_ms;
    g_last_idle_power_ms = g_init_ms;
    g_pending_launch_rescan = false;
    g_filter_from_browse = false;
    g_filter_title[0] = '\0';

    if (data_dir && data_dir[0]) {
        (void)mkdir(data_dir, 0755);
        snprintf(g_data_dir, sizeof(g_data_dir), "%s", data_dir);
        snprintf(g_state_path, sizeof(g_state_path), "%s/state.dat", data_dir);
        snprintf(g_playlists_path, sizeof(g_playlists_path), "%s/playlists.dat", data_dir);
        snprintf(g_eq_path, sizeof(g_eq_path), "%s/eq.dat", data_dir);
        snprintf(g_settings_path, sizeof(g_settings_path), "%s/settings.dat", data_dir);
        snprintf(g_liked_path, sizeof(g_liked_path), "%s/liked.dat", data_dir);
        snprintf(g_index_path, sizeof(g_index_path), "%s/library.idx", data_dir);
    } else {
        g_data_dir[0] = '\0';
        g_state_path[0] = '\0';
        g_playlists_path[0] = '\0';
        g_eq_path[0] = '\0';
        g_settings_path[0] = '\0';
        g_liked_path[0] = '\0';
        g_index_path[0] = '\0';
    }

    /* Ensure root "playlists import" and "playlists export" folders exist on launch. */
    if (lib && lib->music_root[0]) {
        char pdir[SPOTIPLAY_MAX_PATH * 2];
        if (m3u_import_dir(lib->music_root, pdir, sizeof(pdir)) == 0)
            (void)mkdir(pdir, 0755);
        if (m3u_export_dir(lib->music_root, pdir, sizeof(pdir)) == 0)
            (void)mkdir(pdir, 0755);
    }

    liked_init(&g_liked);
    if (g_liked_path[0])
        (void)liked_load(&g_liked, g_liked_path, lib);
    index_list_init(&g_filter_indices);

    playlists_init(&g_playlists);
    if (g_playlists_path[0])
        (void)playlists_load(&g_playlists, g_playlists_path, lib);

    eq_store_init(&g_eq);
    if (g_eq_path[0])
        (void)eq_store_load(&g_eq, g_eq_path);
    g_last_eq_bypass_rate = 0;

    queue_init(&g_queue);
    lyrics_init(&g_lyrics);
    player_logic_init(&g_player, lib ? lib->count : 0);
    if (g_state_path[0])
        (void)player_logic_load_state_ex(&g_player, &g_queue, g_state_path, lib);

    /* data/settings.dat is the single source of truth. Migrate ONCE only if absent. */
    settings_init_defaults(&g_settings);
    if (g_settings_path[0] && settings_load(&g_settings, g_settings_path) != 0) {
        settings_migrate_legacy(&g_settings, &g_eq, g_player.shuffle, g_player.repeat);
        (void)settings_save(&g_settings, g_settings_path);
    }

    /* Apply settings.dat over legacy eq.dat/state.dat values so settings.dat always wins. */
    if (eq_store_find(&g_eq, g_settings.eq_active_id))
        g_eq.active_id = g_settings.eq_active_id;
    else
        g_eq.active_id = g_settings.eq_active_id = SP_EQ_OFF_ID;
    g_eq.dac_filter = g_settings.dac_filter;
    g_eq.dre_enabled = g_settings.dre_enabled;
    g_eq.brightness = g_settings.brightness;
    g_eq.max_volume = g_settings.max_volume;

    {
        bool shuf = false, once = false;
        sp_repeat_mode rep = SP_REPEAT_OFF;
        settings_play_mode_unpack((sp_play_mode)g_settings.play_mode, &shuf, &rep, &once);
        player_logic_set_shuffle(&g_player, shuf);
        g_player.repeat = rep;
        g_player.play_once = once;
    }

    if (g_settings.brightness >= SP_BRIGHTNESS_MIN && g_settings.brightness <= SP_BRIGHTNESS_MAX)
        platform_backlight_set(g_settings.brightness);
    platform_display_set_rotation(g_settings.rotation);

    /* Ensure restored playlist still exists; otherwise fall back to All Songs. */
    if (g_player.playlist_id != SP_PLAYLIST_ALL_ID &&
        g_player.playlist_id != SP_PLAYLIST_LIKED_ID &&
        !playlists_find_const(&g_playlists, g_player.playlist_id)) {
        g_player.playlist_id = SP_PLAYLIST_ALL_ID;
    }
    size_t active_cnt = ui_playlist_count(g_player.playlist_id);
    player_logic_set_track_count(&g_player, active_cnt);
    if (g_player.has_track && !g_player.playing_from_queue) {
        int pos = ui_playlist_find_pos(g_player.playlist_id, g_player.current_track_id);
        if (pos >= 0)
            g_player.current_index = (size_t)pos;
    }
    if (g_settings.resume_mode == SP_RESUME_START)
        g_player.position_ms = 0;

    /* Enforce saved maximum volume limit on resume before opening audio. */
    if (g_player.volume > g_settings.max_volume)
        player_logic_set_volume(&g_player, g_settings.max_volume);

    (void)platform_audio_init(g_player.volume);
    platform_audio_set_balance(g_settings.balance);
    platform_audio_set_filter(g_settings.dac_filter);
    platform_audio_set_dre(g_settings.dre_enabled != 0);
    ui_eq_apply_audio();

    theme_init();
    lv_obj_t *home = screen_home_create(lib);
    lv_obj_t *pl = screen_playlist_create(lib);
    (void)screen_browse_create();
    (void)screen_settings_create();
    (void)screen_nowplaying_create();
    (void)screen_vinyl_create();
    (void)screen_queue_create();
    (void)screen_lyrics_create();
    (void)screen_eq_create();
    lv_obj_add_event_cb(pl, on_playlist_gesture, LV_EVENT_GESTURE, NULL);

    quick_settings_create();
    overlays_create();
    create_toast_layer();
    create_volume_popup();

    g_return_scr = home;
    g_queue_return_scr = home;
    g_eq_return_scr = home;
    g_settings_return_scr = home;
    lv_scr_load(home);

    /* Restore last track paused (no surprise audio on launch). */
    const sp_track *resumed = current_track();
    if (resumed) {
        char abs_path[SPOTIPLAY_MAX_PATH * 2];
        if (library_track_abs_path(g_lib, resumed, abs_path, sizeof(abs_path)) == 0) {
            (void)platform_audio_load(abs_path, g_player.position_ms, resumed->duration_ms, false);
            reload_track_lyrics(resumed);
            screen_playlist_set_mini_visible(true);
        }
    } else {
        reload_track_lyrics(NULL);
    }
    screen_queue_reload();
    sync_gapless_next();
    if (g_settings.rescan_on_launch)
        g_pending_launch_rescan = true;
}

void ui_flush_all_saves(void)
{
    save_state_ex(false);
    if (g_settings_path[0])
        (void)settings_save(&g_settings, g_settings_path);
    if (g_playlists_path[0])
        (void)playlists_save(&g_playlists, g_playlists_path);
    if (g_liked_path[0])
        (void)liked_save(&g_liked, g_liked_path);
    if (g_eq_path[0])
        (void)eq_store_save(&g_eq, g_eq_path);
}

void ui_shutdown(void)
{
    if (g_poweroff_requested)
        ui_flush_all_saves();
    else
        save_state_ex(false);
    screen_browse_destroy();
    screen_vinyl_destroy();
    screen_lyrics_destroy();
    screen_queue_destroy();
    screen_playlist_destroy();
    rim_scroll_shutdown();
    lyrics_free(&g_lyrics);
    queue_free(&g_queue);
    index_list_free(&g_filter_indices);
    liked_free(&g_liked);
    playlists_free(&g_playlists);
    player_logic_free(&g_player);
    theme_shutdown();
    g_lib = NULL;
}

#if UI_SCREEN_ANIM
extern bool overlays_is_open(void);

static bool g_bd_was_pressed;
static bool g_bd_candidate;
static bool g_bd_active;
static lv_point_t g_bd_start;
static lv_point_t g_bd_last;
static uint32_t g_bd_last_ms;
static float g_bd_vx;
static lv_obj_t *g_bd_scr;

static void dispatch_back_for_screen(lv_obj_t *scr)
{
    if (scr == screen_playlist_obj()) {
        if (screen_playlist_current_id() == SP_PLAYLIST_FILTER_ID && g_filter_from_browse)
            ui_back_from_filter();
        else
            ui_go_home();
    } else if (scr == screen_browse_obj()) {
        ui_go_home();
    } else if (scr == screen_nowplaying_obj()) {
        ui_close_now_playing();
    } else if (scr == screen_vinyl_obj()) {
        ui_close_vinyl();
    } else if (scr == screen_queue_obj()) {
        ui_close_queue();
    } else if (scr == screen_lyrics_obj()) {
        ui_close_lyrics();
    } else if (scr == screen_settings_obj()) {
        ui_close_settings();
    } else if (scr == screen_eq_obj()) {
        screen_eq_back();
    }
}

static bool back_drag_blocked(lv_obj_t *scr, lv_point_t pt)
{
    if (!scr || scr == screen_home_obj() ||
        platform_screen_is_off() ||
        quick_settings_is_open() ||
        rim_scroll_is_active() ||
        overlays_is_open() ||
        screen_settings_is_modal_open() ||
        screen_eq_is_sheet_open() ||
        (g_vol_popup && !lv_obj_has_flag(g_vol_popup, LV_OBJ_FLAG_HIDDEN)))
        return true;

    if (scr == screen_nowplaying_obj()) {
        if (screen_nowplaying_is_arc_dragging() || screen_nowplaying_is_sheet_open())
            return true;
        /* Only reserve the thin outer progress ring rim (r >= 162) so swipe-right works cleanly. */
        int dx = (int)pt.x - (SPOTIPLAY_SCREEN_SIZE / 2);
        int dy = (int)pt.y - (SPOTIPLAY_SCREEN_SIZE / 2);
        return (dx * dx + dy * dy) >= (162 * 162);
    }
    if (scr == screen_playlist_obj()) {
        if (screen_playlist_is_busy())
            return true;
        if (rim_scroll_in_zone(pt))
            return true;
    }
    if ((scr == screen_browse_obj() || scr == screen_settings_obj()) && rim_scroll_in_zone(pt))
        return true;
    if (scr == screen_queue_obj() && pt.x >= 268)
        return true;
    if (scr == screen_eq_obj() && pt.y >= 98 && pt.y <= 250)
        return true;
    return false;
}

static void back_drag_poll(void)
{
    lv_indev_t *indev = lv_indev_get_next(NULL);
    while (indev && indev->driver && indev->driver->type != LV_INDEV_TYPE_POINTER)
        indev = lv_indev_get_next(indev);
    if (!indev)
        return;

    bool pressed = (indev->proc.state == LV_INDEV_STATE_PRESSED);
    lv_point_t pt = indev->proc.types.pointer.act_point;
    lv_obj_t *act = lv_scr_act();

    if (!g_bd_active && !g_bd_candidate) {
        if (!g_bd_was_pressed && pressed && !back_drag_blocked(act, pt)) {
            g_bd_candidate = true;
            g_bd_scr = act;
            g_bd_start = pt;
            g_bd_last = pt;
            g_bd_last_ms = lv_tick_get();
            g_bd_vx = 0.0f;
        }
    } else if (g_bd_candidate) {
        if (!pressed || act != g_bd_scr || back_drag_blocked(act, g_bd_start)) {
            g_bd_candidate = false;
        } else {
            int dx = pt.x - g_bd_start.x;
            int dy = pt.y - g_bd_start.y;
            if (dx >= 10 && dx * 2 > abs(dy) * 3) {
                lv_indev_reset(indev, NULL);
                indev->proc.types.pointer.gesture_sent = 1;
                g_bd_candidate = false;
                g_bd_active = true;
                g_bd_last = pt;
                g_bd_last_ms = lv_tick_get();
                g_bd_vx = 0.0f;
                lv_obj_set_x(g_bd_scr, (lv_coord_t)dx);
            } else if (abs(dy) >= 10 || dx <= -10) {
                g_bd_candidate = false;
            }
        }
    } else if (g_bd_active) {
        if (pressed) {
            uint32_t now = lv_tick_get();
            uint32_t dt = now - g_bd_last_ms;
            if (dt >= 12) {
                float inst = (float)(pt.x - g_bd_last.x) / (float)dt;
                g_bd_vx = 0.5f * g_bd_vx + 0.5f * inst;
                g_bd_last_ms = now;
                g_bd_last = pt;
            }
            int dx = pt.x - g_bd_start.x;
            lv_obj_set_x(g_bd_scr, (lv_coord_t)(dx > 0 ? dx : 0));
        } else {
            int dx = pt.x - g_bd_start.x;
            lv_obj_t *scr = g_bd_scr;
            g_bd_active = false;
            g_bd_scr = NULL;
            if (scr) {
                if (dx >= (SPOTIPLAY_SCREEN_SIZE * 35) / 100 ||
                    (dx >= 60 && g_bd_vx >= 0.45f)) {
                    lv_obj_set_x(scr, 0);
                    dispatch_back_for_screen(scr);
                } else {
                    theme_anim_x_from(scr, (lv_coord_t)(dx > 0 ? dx : 0), 0, SP_ANIM_SCREEN_MS);
                }
            }
        }
    }
    g_bd_was_pressed = pressed;
}
#else
static void back_drag_poll(void) {}
#endif

static void execute_btn_action(sp_btn_action act)
{
    switch (act) {
    case SP_BTN_PLAY_PAUSE:
        ui_toggle_play_pause();
        break;
    case SP_BTN_NEXT:
        ui_next_track();
        break;
    case SP_BTN_PREV:
        ui_prev_track();
        break;
    case SP_BTN_VOL_UP:
        ui_adjust_volume(VOLUME_STEP);
        break;
    case SP_BTN_VOL_DOWN:
        ui_adjust_volume(-VOLUME_STEP);
        break;
    case SP_BTN_VOL_UP_5:
        ui_adjust_volume(5);
        break;
    case SP_BTN_VOL_DOWN_5:
        ui_adjust_volume(-5);
        break;
    case SP_BTN_TOGGLE_LIKE: {
        const sp_track *t = current_track();
        if (t) ui_toggle_like(t);
        break;
    }
    case SP_BTN_TOGGLE_SHUFFLE:
        ui_toggle_shuffle();
        ui_show_toast(g_player.shuffle ? "Shuffle on" : "Shuffle off");
        break;
    case SP_BTN_SCREEN_OFF:
        platform_screen_toggle();
        break;
    case SP_BTN_MUTE_TOGGLE:
        if (g_player.volume > 0) {
            g_pre_mute_vol = g_player.volume;
            ui_set_volume_silent(0);
            if (!platform_screen_is_off())
                ui_show_volume_popup(0);
        } else {
            unsigned int target = g_pre_mute_vol > 0 ? g_pre_mute_vol : 20U;
            unsigned int max_vol = ui_get_max_volume();
            if (target > max_vol) target = max_vol;
            ui_set_volume_silent(target);
            if (!platform_screen_is_off())
                ui_show_volume_popup(target);
        }
        break;
    default:
        break;
    }
}

void ui_poll(void)
{
    sp_audio_snapshot snap;
    uint32_t finished_seq = 0;
    uint32_t gapless_seq = 0;
    uint32_t committed_seq = 0;
    platform_audio_get_snapshot(&snap, &finished_seq);
    platform_audio_get_gapless_info(&gapless_seq, &committed_seq);

    if (gapless_seq != g_last_gapless_seq) {
        g_last_gapless_seq = gapless_seq;
        if (committed_seq == g_next_sent_seq)
            commit_gapless_logical_advance();
        else
            (void)advance_with_queue(true);
    }

    if (finished_seq != g_last_finished_seq) {
        g_last_finished_seq = finished_seq;
        (void)advance_with_queue(true);
    }

    if (snap.state == SP_AUDIO_PLAYING && snap.position_ms >= 250U)
        g_consecutive_failures = 0;

    if (snap.state == SP_AUDIO_ERROR && g_last_audio_state != SP_AUDIO_ERROR)
        handle_track_failure("Track error - skipping");
    g_last_audio_state = snap.state;

    if (g_state_dirty && lv_tick_elaps(g_state_dirty_at) >= STATE_SAVE_DELAY_MS)
        save_state_now();

    if (g_pending_launch_rescan && lv_tick_elaps(g_init_ms) >= 400U) {
        g_pending_launch_rescan = false;
        ui_rescan_library();
    }

    /* Sleep timer countdown runs even while the screen is off. */
    if (g_sleep_minutes > 0 && (int32_t)(lv_tick_get() - g_sleep_deadline_ms) >= 0) {
        g_sleep_minutes = SP_SLEEP_DUR_OFF;
        g_sleep_deadline_ms = 0;
        if (g_settings.sleep_action == SP_SLEEP_ACT_POWEROFF && platform_can_poweroff()) {
            g_poweroff_requested = true;
            g_should_exit = true;
            return;
        }
        (void)platform_audio_pause();
        save_state_now();
        ui_show_toast("Sleep timer paused");
        quick_settings_refresh();
        screen_settings_refresh();
    }

    if (snap.state == SP_AUDIO_PLAYING || snap.state == SP_AUDIO_LOADING) {
        g_last_idle_power_ms = lv_tick_get();
    } else if (g_settings.auto_off_min > 0 &&
               lv_tick_elaps(g_last_idle_power_ms) >= (uint32_t)g_settings.auto_off_min * 60000U) {
        g_last_idle_power_ms = lv_tick_get();
        if (platform_can_poweroff()) {
            g_poweroff_requested = true;
            g_should_exit = true;
            return;
        }
    }

    /* Physical key multi-click dispatch (runs even while screen is off). */
    if (g_play_clicks > 0 && lv_tick_elaps(g_play_last_ms) >= PLAY_CLICK_WINDOW_MS) {
        unsigned int clicks = g_play_clicks;
        g_play_clicks = 0;
        if (clicks == 1)
            execute_btn_action((sp_btn_action)g_settings.btn_play_1);
        else if (clicks == 2)
            execute_btn_action((sp_btn_action)g_settings.btn_play_2);
        else
            execute_btn_action((sp_btn_action)g_settings.btn_play_3);
    }
    if (g_volup_clicks > 0 && lv_tick_elaps(g_volup_last_ms) >= PLAY_CLICK_WINDOW_MS) {
        unsigned int clicks = g_volup_clicks;
        g_volup_clicks = 0;
        execute_btn_action((sp_btn_action)(clicks >= 2 ? g_settings.btn_volup_2 : g_settings.btn_volup_1));
    }
    if (g_voldn_clicks > 0 && lv_tick_elaps(g_voldn_last_ms) >= PLAY_CLICK_WINDOW_MS) {
        unsigned int clicks = g_voldn_clicks;
        g_voldn_clicks = 0;
        execute_btn_action((sp_btn_action)(clicks >= 2 ? g_settings.btn_voldn_2 : g_settings.btn_voldn_1));
    }

    if (!platform_screen_is_off()) {
        if (lv_disp_get_inactive_time(NULL) < 200U) {
            g_last_activity_ms = lv_tick_get();
            g_last_idle_power_ms = g_last_activity_ms;
        }
        if (g_settings.screen_off_sec > 0 && !screen_settings_is_modal_open() &&
            lv_tick_elaps(g_last_activity_ms) >= (uint32_t)g_settings.screen_off_sec * 1000U) {
            platform_screen_sleep_timeout();
            return;
        }

        quick_settings_poll();
        screen_nowplaying_poll();
        rim_scroll_poll();
        back_drag_poll();
        screen_settings_poll();

        unsigned int byp_rate = 0;
        bool eq_byp = platform_audio_is_eq_bypassed(&byp_rate);
        if (eq_byp && byp_rate != g_last_eq_bypass_rate) {
            g_last_eq_bypass_rate = byp_rate;
            char bmsg[48];
            snprintf(bmsg, sizeof(bmsg), "EQ bypassed @ %uk (CPU)", byp_rate / 1000U);
            ui_show_toast(bmsg);
            quick_settings_refresh();
        } else if (!eq_byp) {
            g_last_eq_bypass_rate = 0;
        }

        const sp_track *t = current_track();
        lv_obj_t *act = lv_scr_act();
        bool on_lrc = (act == screen_lyrics_obj());
        bool is_playing = (snap.state == SP_AUDIO_PLAYING);

        screen_nowplaying_update(t, &snap, g_player.shuffle, g_player.repeat);
        screen_vinyl_update(t, is_playing);
        if (on_lrc)
            screen_lyrics_update(snap.position_ms, is_playing);
        if (quick_settings_is_open())
            quick_settings_set_track(t, is_playing);

        if (g_toast && !lv_obj_has_flag(g_toast, LV_OBJ_FLAG_HIDDEN) &&
            lv_tick_elaps(g_toast_at) >= TOAST_DURATION_MS) {
            lv_obj_add_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
        }
        if (g_vol_popup && !g_vol_popup_dragging &&
            !lv_obj_has_flag(g_vol_popup, LV_OBJ_FLAG_HIDDEN) &&
            lv_tick_elaps(g_vol_popup_at) >= VOLUME_POPUP_MS) {
            lv_obj_add_flag(g_vol_popup, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void ui_go_home(void)
{
    lv_obj_t *home = screen_home_obj();
    if (home && lv_scr_act() != home) {
        g_return_scr = home;
        theme_scr_load_anim(home, LV_SCR_LOAD_ANIM_MOVE_RIGHT, SP_ANIM_SCREEN_MS);
    }
}

void ui_open_playlist(uint32_t playlist_id)
{
    lv_obj_t *pl = screen_playlist_obj();
    if (!pl)
        return;
    g_return_scr = pl;
    screen_playlist_show(playlist_id, false);
    if (lv_scr_act() != pl)
        theme_scr_load_anim(pl, LV_SCR_LOAD_ANIM_MOVE_LEFT, SP_ANIM_SCREEN_MS);
}

void ui_open_all_songs(void)
{
    ui_open_playlist(SP_PLAYLIST_ALL_ID);
}

void ui_open_liked(void)
{
    ui_open_playlist(SP_PLAYLIST_LIKED_ID);
}

void ui_open_browse(sp_browse_mode mode)
{
    lv_obj_t *br = screen_browse_obj();
    if (!br)
        return;
    g_last_browse_mode = mode;
    screen_browse_show(mode);
    if (lv_scr_act() != br)
        theme_scr_load_anim(br, LV_SCR_LOAD_ANIM_MOVE_LEFT, SP_ANIM_SCREEN_MS);
}

void ui_open_browse_group(sp_browse_mode mode, const char *group_name)
{
    if (!group_name)
        return;
    g_last_browse_mode = mode;
    g_filter_from_browse = true;
    snprintf(g_filter_title, sizeof(g_filter_title), "%s", group_name);
    (void)browse_collect_group_tracks(g_lib, mode, group_name, &g_filter_indices);
    ui_open_playlist(SP_PLAYLIST_FILTER_ID);
}

void ui_back_from_filter(void)
{
    ui_open_browse(g_last_browse_mode);
}

bool ui_filter_is_from_browse(void)
{
    return g_filter_from_browse;
}

const char *ui_filter_title(void)
{
    return g_filter_title[0] ? g_filter_title : "Results";
}

static void on_search_submit(const char *text, void *ud)
{
    (void)ud;
    if (!text || !text[0]) {
        ui_show_toast("Enter a search term");
        return;
    }
    (void)browse_search_tracks(g_lib, text, &g_filter_indices);
    if (g_filter_indices.count == 0) {
        ui_show_toast("No matches");
        return;
    }
    g_filter_from_browse = false;
    snprintf(g_filter_title, sizeof(g_filter_title), "%s", text);
    ui_open_playlist(SP_PLAYLIST_FILTER_ID);
}

void ui_prompt_search(void)
{
    overlays_show_text_modal("Search Music", "", on_search_submit, NULL);
}

const sp_liked_store *ui_get_liked(void)
{
    return &g_liked;
}

bool ui_is_track_liked(uint64_t track_id)
{
    return liked_contains(&g_liked, track_id);
}

void ui_toggle_like(const sp_track *track)
{
    if (!track)
        return;
    bool liked = liked_toggle(&g_liked, track);
    if (g_liked_path[0]) {
        if (liked_save(&g_liked, g_liked_path) != 0)
            ui_show_toast("Save failed (liked)");
    }
    if (g_player.playlist_id == SP_PLAYLIST_LIKED_ID) {
        size_t cnt = ui_playlist_count(SP_PLAYLIST_LIKED_ID);
        player_logic_set_track_count(&g_player, cnt);
        if (g_player.has_track) {
            int pos = ui_playlist_find_pos(SP_PLAYLIST_LIKED_ID, g_player.current_track_id);
            if (pos >= 0)
                player_logic_select(&g_player, (size_t)pos, g_player.current_track_id);
        }
        sync_gapless_next();
    }
    screen_home_rebuild();
    if (screen_playlist_current_id() == SP_PLAYLIST_LIKED_ID)
        screen_playlist_reload();
    ui_show_toast(liked ? "Liked" : "Removed from Liked");
}

int16_t ui_get_sleep_minutes(void)
{
    return g_sleep_minutes;
}

const char *ui_sleep_label(void)
{
    static char buf[16];
    if (g_sleep_minutes == SP_SLEEP_DUR_TRACK)
        return "Track";
    if (g_sleep_minutes <= 0)
        return "Off";
    snprintf(buf, sizeof(buf), "%dm", (int)g_sleep_minutes);
    return buf;
}

void ui_set_sleep_minutes(int16_t minutes)
{
    g_sleep_minutes = minutes;
    if (minutes > 0)
        g_sleep_deadline_ms = lv_tick_get() + (uint32_t)minutes * 60000U;
    else
        g_sleep_deadline_ms = 0;
    sync_gapless_next();

    char msg[40];
    if (minutes == SP_SLEEP_DUR_OFF)
        snprintf(msg, sizeof(msg), "Sleep timer off");
    else if (minutes == SP_SLEEP_DUR_TRACK)
        snprintf(msg, sizeof(msg), "Sleep after track");
    else
        snprintf(msg, sizeof(msg), "Sleep in %d min", (int)minutes);
    ui_show_toast(msg);
}

void ui_cycle_sleep_timer(void)
{
    static const int16_t cycle[] = { 0, 15, 30, 45, 60, SP_SLEEP_DUR_TRACK };
    size_t next = 0;
    for (size_t i = 0; i < sizeof(cycle) / sizeof(cycle[0]); ++i) {
        if (cycle[i] == g_sleep_minutes) {
            next = (i + 1) % (sizeof(cycle) / sizeof(cycle[0]));
            break;
        }
    }
    ui_set_sleep_minutes(cycle[next]);
}

const sp_settings *ui_get_settings(void)
{
    return &g_settings;
}

void ui_save_settings_now(void)
{
    if (g_settings_path[0]) {
        if (settings_save(&g_settings, g_settings_path) != 0)
            ui_show_toast("Save failed (settings)");
    }
}

void ui_open_settings(void)
{
    lv_obj_t *s = screen_settings_obj();
    lv_obj_t *act = lv_scr_act();
    if (!s || act == s)
        return;
    g_settings_return_scr = act;
    screen_settings_refresh();
    screen_settings_scroll_top();
    theme_scr_load_anim(s, LV_SCR_LOAD_ANIM_MOVE_LEFT, SP_ANIM_SCREEN_MS);
}

void ui_close_settings(void)
{
    lv_obj_t *dst = g_settings_return_scr ? g_settings_return_scr : screen_home_obj();
    if (dst && lv_scr_act() != dst)
        theme_scr_load_anim(dst, LV_SCR_LOAD_ANIM_MOVE_RIGHT, SP_ANIM_SCREEN_MS);
}

void ui_set_screen_off_sec(uint16_t seconds)
{
    g_settings.screen_off_sec = seconds;
    g_last_activity_ms = lv_tick_get();
    ui_save_settings_now();
}

void ui_set_rotation(uint8_t rot_mode, bool persist)
{
    rot_mode &= 3U;
    platform_display_set_rotation(rot_mode);
    if (persist) {
        g_settings.rotation = rot_mode;
        ui_save_settings_now();
    }
}

void ui_set_sleep_action(sp_sleep_action action)
{
    g_settings.sleep_action = (uint8_t)(action == SP_SLEEP_ACT_POWEROFF ? 1 : 0);
    ui_save_settings_now();
}

void ui_set_auto_off_min(uint16_t minutes)
{
    g_settings.auto_off_min = minutes;
    g_last_idle_power_ms = lv_tick_get();
    ui_save_settings_now();
}

void ui_set_play_mode(sp_play_mode mode)
{
    if (mode > SP_PLAY_ONCE)
        mode = SP_PLAY_IN_ORDER;
    g_settings.play_mode = (uint8_t)mode;
    bool shuf = false, once = false;
    sp_repeat_mode rep = SP_REPEAT_OFF;
    settings_play_mode_unpack(mode, &shuf, &rep, &once);
    player_logic_set_shuffle(&g_player, shuf);
    g_player.repeat = rep;
    g_player.play_once = once;
    sync_gapless_next();
    ui_save_settings_now();
    mark_state_dirty();
}

void ui_set_resume_mode(sp_resume_mode mode)
{
    g_settings.resume_mode = (uint8_t)(mode == SP_RESUME_START ? 1 : 0);
    ui_save_settings_now();
}

void ui_set_gapless(bool enabled)
{
    g_settings.gapless = enabled ? 1U : 0U;
    sync_gapless_next();
    ui_save_settings_now();
}

void ui_set_balance(int balance)
{
    if (balance < SP_BALANCE_MIN) balance = SP_BALANCE_MIN;
    if (balance > SP_BALANCE_MAX) balance = SP_BALANCE_MAX;
    g_settings.balance = (int8_t)balance;
    platform_audio_set_balance(balance);
    ui_save_settings_now();
}

void ui_set_rescan_on_launch(bool enabled)
{
    g_settings.rescan_on_launch = enabled ? 1U : 0U;
    ui_save_settings_now();
}

void ui_notify_user_activity(void)
{
    uint32_t now = lv_tick_get();
    g_last_activity_ms = now;
    g_last_idle_power_ms = now;
}

static void on_poweroff_confirm(void *ud)
{
    (void)ud;
    if (!platform_can_poweroff()) {
        ui_show_toast("Power off unavailable");
        return;
    }
    g_poweroff_requested = true;
    g_should_exit = true;
}

void ui_prompt_poweroff(void)
{
    if (!platform_can_poweroff()) {
        ui_show_toast("Power off unavailable");
        return;
    }
    overlays_show_confirm("Turn off this DISC?", "Power off", on_poweroff_confirm, NULL);
}

static void on_reset_settings_confirm(void *ud)
{
    (void)ud;
    /* Reset settings.dat defaults while KEEPING volume limit, playlists, likes & custom EQ presets. */
    settings_reset_keep_volume_limit(&g_settings);
    g_eq.active_id = g_settings.eq_active_id;
    g_eq.dac_filter = g_settings.dac_filter;
    g_eq.dre_enabled = g_settings.dre_enabled;
    g_eq.brightness = g_settings.brightness;
    g_eq.max_volume = g_settings.max_volume;
    platform_display_set_rotation(g_settings.rotation);
    platform_audio_set_balance(0);
    platform_audio_set_filter(0);
    platform_audio_set_dre(false);
    ui_eq_apply_audio();
    player_logic_set_shuffle(&g_player, false);
    g_player.repeat = SP_REPEAT_OFF;
    g_player.play_once = false;
    g_sleep_minutes = SP_SLEEP_DUR_OFF;
    g_sleep_deadline_ms = 0;
    sync_gapless_next();
    ui_save_settings_now();
    ui_eq_save_now();
    save_state_now();
    quick_settings_refresh();
    screen_settings_refresh();
    ui_show_toast("Settings reset (limit kept)");
}

void ui_prompt_reset_settings(void)
{
    overlays_show_confirm("Reset settings?\nKeeps playlists, likes, EQ & limit.",
                          "Reset", on_reset_settings_confirm, NULL);
}

bool ui_poweroff_requested(void)
{
    return g_poweroff_requested;
}

static void rescan_meta_cb(sp_library *lib, const char *abs_path,
                           sp_track *io_track, void *user_data)
{
    (void)user_data;
    if (!lib || !abs_path || !io_track)
        return;
    char title[SPOTIPLAY_MAX_TEXT] = { 0 };
    char artist[SPOTIPLAY_MAX_TEXT] = { 0 };
    char album[SPOTIPLAY_MAX_TEXT] = { 0 };
    uint32_t dur_ms = 0, rate_hz = 0;
    if (!platform_audio_probe_tags(abs_path, title, sizeof(title),
                                   artist, sizeof(artist), album, sizeof(album),
                                   &dur_ms, &rate_hz)) {
        return;
    }
    library_track_set_meta(lib, io_track, title, artist, album);
    if (dur_ms > 0)
        io_track->duration_ms = dur_ms;
    if (rate_hz > 0)
        io_track->sample_rate = rate_hz;
}

void ui_rescan_library(void)
{
    if (!g_lib)
        return;
    if (!platform_screen_is_off()) {
        ui_show_toast("Scanning...");
        lv_refr_now(NULL);
    }

    size_t added = 0;
    int rc = library_rescan_merge(g_lib, rescan_meta_cb, NULL, &added);
    if (rc != 0) {
        ui_show_toast("Scan failed");
        return;
    }

    /* Full on-device setup: extract cover art, bake c56/c120/c360/bg360 + accent,
     * and backfill missing tags on any existing tracks without touching playlists/state. */
    size_t covers_baked = 0;
    size_t updated = 0;
    for (size_t i = 0; i < g_lib->count; ++i) {
        sp_track *t = &g_lib->items[i];
        char abs_path[SPOTIPLAY_MAX_PATH * 2];
        if (library_track_abs_path(g_lib, t, abs_path, sizeof(abs_path)) != 0)
            continue;

        if (t->duration_ms == 0 || !t->artist[0]) {
            rescan_meta_cb(g_lib, abs_path, t, NULL);
            ++updated;
        }

        if (g_data_dir[0] && (!t->cover_hash[0] || !art_baker_has_all(g_data_dir, t->cover_hash))) {
            char hash[17] = { 0 };
            uint32_t accent = t->accent_rgb;
            bool newly_baked = false;
            if (art_baker_ensure_for_track(abs_path, g_data_dir, hash, &accent, &newly_baked)) {
                if (hash[0]) {
                    library_track_set_cover(g_lib, t, hash, accent);
                    ++updated;
                }
                if (newly_baked)
                    ++covers_baked;
            }
        }
    }

    size_t pls_created = 0;
    size_t pls_added = 0;
    (void)playlists_sync_folders(&g_playlists, g_lib, &pls_created, &pls_added);

    if (added == 0 && updated == 0 && covers_baked == 0 &&
        pls_created == 0 && pls_added == 0) {
        ui_show_toast("Library up to date");
        return;
    }
    if (g_index_path[0] && (added > 0 || updated > 0 || covers_baked > 0)) {
        if (library_save_index(g_lib, g_index_path) != 0)
            ui_show_toast("Save failed (library)");
    }
    if (pls_created > 0 || pls_added > 0)
        ui_save_playlists_now();
    if (g_player.playlist_id == SP_PLAYLIST_ALL_ID) {
        player_logic_set_track_count(&g_player, g_lib->count);
        sync_gapless_next();
    }
    screen_home_rebuild();
    screen_browse_reload();
    screen_playlist_reload();
    char msg[64];
    if (added > 0 && pls_created > 0)
        snprintf(msg, sizeof(msg), "+%u songs, %u lists", (unsigned)added, (unsigned)pls_created);
    else if (added > 0 && covers_baked > 0)
        snprintf(msg, sizeof(msg), "+%u songs, %u covers", (unsigned)added, (unsigned)covers_baked);
    else if (added > 0)
        snprintf(msg, sizeof(msg), "Added %u new %s", (unsigned)added, added == 1 ? "song" : "songs");
    else if (pls_created > 0)
        snprintf(msg, sizeof(msg), "Created %u %s", (unsigned)pls_created, pls_created == 1 ? "playlist" : "playlists");
    else if (pls_added > 0)
        snprintf(msg, sizeof(msg), "+%u to folder lists", (unsigned)pls_added);
    else if (covers_baked > 0)
        snprintf(msg, sizeof(msg), "Baked %u %s", (unsigned)covers_baked, covers_baked == 1 ? "cover" : "covers");
    else
        snprintf(msg, sizeof(msg), "Updated %u %s", (unsigned)updated, updated == 1 ? "song" : "songs");
    ui_show_toast(msg);
}

void ui_open_now_playing(void)
{
    lv_obj_t *np = screen_nowplaying_obj();
    lv_obj_t *act = lv_scr_act();
    if (np && act != np) {
        g_return_scr = act;
        theme_scr_load_anim(np, LV_SCR_LOAD_ANIM_MOVE_LEFT, SP_ANIM_SCREEN_MS);
    }
}

void ui_close_now_playing(void)
{
    lv_obj_t *dst = g_return_scr ? g_return_scr : screen_home_obj();
    if (dst && lv_scr_act() != dst)
        theme_scr_load_anim(dst, LV_SCR_LOAD_ANIM_MOVE_RIGHT, SP_ANIM_SCREEN_MS);
}

void ui_open_vinyl(void)
{
    lv_obj_t *v = screen_vinyl_obj();
    if (v && lv_scr_act() != v) {
        sp_audio_snapshot snap;
        platform_audio_get_snapshot(&snap, NULL);
        screen_vinyl_update(current_track(), snap.state == SP_AUDIO_PLAYING);
        theme_scr_load_anim(v, LV_SCR_LOAD_ANIM_MOVE_LEFT, SP_ANIM_SCREEN_MS);
    }
}

void ui_close_vinyl(void)
{
    lv_obj_t *np = screen_nowplaying_obj();
    if (np && lv_scr_act() != np)
        theme_scr_load_anim(np, LV_SCR_LOAD_ANIM_MOVE_RIGHT, SP_ANIM_SCREEN_MS);
}

void ui_play_from_playlist(uint32_t playlist_id, size_t pos)
{
    size_t cnt = ui_playlist_count(playlist_id);
    if (pos >= cnt)
        return;
    g_consecutive_failures = 0;
    load_playlist_pos(playlist_id, pos, 0, true);
    screen_playlist_set_mini_visible(true);
    ui_open_now_playing();
}

void ui_play_track_index(size_t index)
{
    ui_play_from_playlist(SP_PLAYLIST_ALL_ID, index);
}

void ui_toggle_play_pause(void)
{
    sp_audio_snapshot snap;
    platform_audio_get_snapshot(&snap, NULL);
    if (!g_player.has_track) {
        if (ui_playlist_count(g_player.playlist_id) > 0)
            load_playlist_pos(g_player.playlist_id, 0, 0, true);
        return;
    }
    if (snap.state == SP_AUDIO_PLAYING || snap.state == SP_AUDIO_LOADING) {
        (void)platform_audio_pause();
        save_state_now();
    } else {
        (void)platform_audio_play();
    }
}

void ui_open_queue(void)
{
    lv_obj_t *q = screen_queue_obj();
    lv_obj_t *act = lv_scr_act();
    if (!q || act == q)
        return;
    g_queue_return_scr = act;
    screen_queue_reload();
    theme_scr_load_anim(q, LV_SCR_LOAD_ANIM_MOVE_TOP, SP_ANIM_SHEET_MS);
}

void ui_close_queue(void)
{
    lv_obj_t *dst = g_queue_return_scr ? g_queue_return_scr : screen_home_obj();
    if (dst && lv_scr_act() != dst)
        theme_scr_load_anim(dst, LV_SCR_LOAD_ANIM_MOVE_BOTTOM, SP_ANIM_SHEET_MS);
}

void ui_open_lyrics(void)
{
    lv_obj_t *lrc = screen_lyrics_obj();
    if (!lrc || lv_scr_act() == lrc)
        return;
    sp_audio_snapshot snap;
    platform_audio_get_snapshot(&snap, NULL);
    screen_lyrics_update(snap.position_ms, snap.state == SP_AUDIO_PLAYING);
    theme_scr_load_anim(lrc, LV_SCR_LOAD_ANIM_MOVE_LEFT, SP_ANIM_SCREEN_MS);
}

void ui_close_lyrics(void)
{
    lv_obj_t *np = screen_nowplaying_obj();
    if (np && lv_scr_act() != np)
        theme_scr_load_anim(np, LV_SCR_LOAD_ANIM_MOVE_RIGHT, SP_ANIM_SCREEN_MS);
}

void ui_open_eq_editor(void)
{
    lv_obj_t *eqs = screen_eq_obj();
    lv_obj_t *act = lv_scr_act();
    if (!eqs || act == eqs)
        return;
    g_eq_return_scr = act;
    screen_eq_load_active();
    theme_scr_load_anim(eqs, LV_SCR_LOAD_ANIM_MOVE_TOP, SP_ANIM_SHEET_MS);
}

void ui_close_eq_editor(void)
{
    lv_obj_t *dst = g_eq_return_scr ? g_eq_return_scr : screen_home_obj();
    if (dst && lv_scr_act() != dst)
        theme_scr_load_anim(dst, LV_SCR_LOAD_ANIM_MOVE_BOTTOM, SP_ANIM_SHEET_MS);
}

sp_eq_store *ui_get_eq_store(void)
{
    return &g_eq;
}

void ui_eq_save_now(void)
{
    if (g_eq_path[0]) {
        int rc = eq_store_save(&g_eq, g_eq_path);
        if (rc != 0)
            ui_show_toast("Save failed (settings)");
    }
}

void ui_eq_apply_audio(void)
{
    const sp_eq_preset *p = eq_store_active(&g_eq);
    bool en = (p && p->id != SP_EQ_OFF_ID);
    platform_audio_set_eq(p ? p->gain_tenth_db : NULL, en);
}

void ui_eq_select_preset(uint32_t preset_id)
{
    if (!eq_store_find(&g_eq, preset_id))
        preset_id = SP_EQ_OFF_ID;
    g_eq.active_id = preset_id;
    g_settings.eq_active_id = preset_id;
    ui_eq_apply_audio();
    ui_save_settings_now();
    ui_eq_save_now();
}

void ui_set_dac_filter(unsigned int filter_idx)
{
    if (filter_idx >= SP_EQ_FILTER_COUNT)
        return;
    g_eq.dac_filter = (uint8_t)filter_idx;
    g_settings.dac_filter = (uint8_t)filter_idx;
    platform_audio_set_filter(filter_idx);
    ui_save_settings_now();
    ui_eq_save_now();
}

void ui_set_dre(bool enabled)
{
    g_eq.dre_enabled = enabled ? 1U : 0U;
    g_settings.dre_enabled = g_eq.dre_enabled;
    platform_audio_set_dre(enabled);
    ui_save_settings_now();
    ui_eq_save_now();
}

void ui_set_brightness(unsigned int percent)
{
    if (percent < 10U) percent = 10U;
    if (percent > 100U) percent = 100U;
    g_eq.brightness = (uint8_t)percent;
    g_settings.brightness = (uint8_t)percent;
    platform_backlight_set(percent);
    ui_save_settings_now();
    ui_eq_save_now();
}

unsigned int ui_get_volume(void)
{
    return g_player.volume;
}

void ui_set_volume_silent(unsigned int percent)
{
    unsigned int max_vol = ui_get_max_volume();
    if (percent > max_vol)
        percent = max_vol;
    player_logic_set_volume(&g_player, percent);
    (void)platform_audio_set_volume(g_player.volume);
    mark_state_dirty();
}

void ui_set_btn_action(int slot, sp_btn_action act)
{
    if ((unsigned int)act >= (unsigned int)SP_BTN_ACTION_COUNT)
        return;
    switch (slot) {
    case 0: g_settings.btn_play_1 = (uint8_t)act; break;
    case 1: g_settings.btn_play_2 = (uint8_t)act; break;
    case 2: g_settings.btn_play_3 = (uint8_t)act; break;
    case 3: g_settings.btn_volup_1 = (uint8_t)act; break;
    case 4: g_settings.btn_volup_2 = (uint8_t)act; break;
    case 5: g_settings.btn_voldn_1 = (uint8_t)act; break;
    case 6: g_settings.btn_voldn_2 = (uint8_t)act; break;
    default: return;
    }
    ui_save_settings_now();
}

unsigned int ui_get_max_volume(void)
{
    return (g_settings.max_volume < 20U) ? 20U
         : (g_settings.max_volume > 100U ? 100U : g_settings.max_volume);
}

void ui_set_max_volume(unsigned int max_percent)
{
    if (max_percent < 20U) max_percent = 20U;
    if (max_percent > 100U) max_percent = 100U;
    g_eq.max_volume = (uint8_t)max_percent;
    g_settings.max_volume = (uint8_t)max_percent;
    ui_save_settings_now();
    ui_eq_save_now();
    if (g_player.volume > max_percent) {
        player_logic_set_volume(&g_player, max_percent);
        (void)platform_audio_set_volume(g_player.volume);
        save_state_now();
    }
    char msg[32];
    snprintf(msg, sizeof(msg), "Max volume: %u%%", max_percent);
    ui_show_toast(msg);
}

sp_queue *ui_get_queue(void)
{
    return &g_queue;
}

void ui_queue_play_next(const sp_track *track)
{
    if (!track)
        return;
    if (queue_push_front(&g_queue, track) == 0) {
        save_state_now();
        screen_queue_reload();
        sync_gapless_next();
        ui_show_toast("Playing next");
    }
}

void ui_queue_add(const sp_track *track)
{
    if (!track)
        return;
    if (queue_push_back(&g_queue, track) == 0) {
        save_state_now();
        screen_queue_reload();
        sync_gapless_next();
        ui_show_toast("Added to queue");
    }
}

void ui_queue_play_at(size_t index)
{
    if (!g_lib || index >= g_queue.count)
        return;
    const sp_track *qt = queue_resolve_track(&g_queue, index, g_lib);
    if (!qt) {
        (void)queue_remove_at(&g_queue, index);
        ui_queue_changed();
        ui_show_toast("Missing track removed");
        return;
    }
    char abs_path[SPOTIPLAY_MAX_PATH * 2];
    if (library_track_abs_path(g_lib, qt, abs_path, sizeof(abs_path)) != 0) {
        (void)queue_remove_at(&g_queue, index);
        ui_queue_changed();
        ui_show_toast("Missing track removed");
        return;
    }
    (void)queue_remove_at(&g_queue, index);
    g_player.has_track = true;
    g_player.playing_from_queue = true;
    g_player.current_track_id = qt->id;
    g_player.position_ms = 0;
    (void)platform_audio_load(abs_path, 0, qt->duration_ms, true);
    reload_track_lyrics(qt);
    save_state_now();
    screen_queue_reload();
    sync_gapless_next();
    ui_open_now_playing();
}

void ui_queue_clear(void)
{
    queue_clear(&g_queue);
    save_state_now();
    screen_queue_reload();
    sync_gapless_next();
    ui_show_toast("Queue cleared");
}

void ui_queue_changed(void)
{
    save_state_now();
    screen_queue_reload();
    sync_gapless_next();
}

const sp_track *ui_get_current_track(void)
{
    return current_track();
}

bool ui_is_playing_from_queue(void)
{
    return g_player.playing_from_queue;
}

const sp_track *ui_peek_next_playlist_track(void)
{
    size_t cnt = ui_playlist_count(g_player.playlist_id);
    if (cnt == 0 || !g_player.has_track)
        return NULL;
    size_t pos = g_player.shuffle ? g_player.order_pos : g_player.current_index;
    size_t next_pos;
    if (pos + 1 < cnt) {
        next_pos = pos + 1;
    } else if (g_player.repeat == SP_REPEAT_ALL) {
        next_pos = 0;
    } else {
        return NULL;
    }
    size_t resolved_idx = (g_player.shuffle && g_player.order && next_pos < g_player.order_cap)
                              ? g_player.order[next_pos]
                              : next_pos;
    return ui_playlist_resolve(g_player.playlist_id, resolved_idx);
}

void ui_next_track(void)
{
    screen_nowplaying_notify_skip(1);
    (void)advance_with_queue(false);
}

void ui_prev_track(void)
{
    sp_audio_snapshot snap;
    platform_audio_get_snapshot(&snap, NULL);
    if (g_player.playing_from_queue) {
        if (snap.position_ms > SP_PREV_RESTART_MS)
            ui_seek_to_ms(0);
        else {
            screen_nowplaying_notify_skip(-1);
            load_playlist_pos(g_player.playlist_id, g_player.current_index, 0, true);
        }
        return;
    }
    size_t pos = 0;
    sp_nav_result nav = player_logic_prev(&g_player, snap.position_ms, &pos);
    if (nav == SP_NAV_RESTART)
        ui_seek_to_ms(0);
    else if (nav == SP_NAV_TRACK) {
        screen_nowplaying_notify_skip(-1);
        load_playlist_pos(g_player.playlist_id, pos, 0, true);
    }
}

void ui_seek_to_ms(uint32_t position_ms)
{
    g_player.position_ms = position_ms;
    (void)platform_audio_seek(position_ms);
    mark_state_dirty();
}

void ui_adjust_volume(int delta_percent)
{
    unsigned int max_vol = ui_get_max_volume();
    int next = (int)g_player.volume + delta_percent;
    if (next < 0)
        next = 0;
    if ((unsigned int)next > max_vol)
        next = (int)max_vol;
    player_logic_set_volume(&g_player, (unsigned int)next);
    (void)platform_audio_set_volume(g_player.volume);
    mark_state_dirty();
    if (!platform_screen_is_off())
        ui_show_volume_popup(g_player.volume);
}

void ui_toggle_shuffle(void)
{
    g_player.play_once = false;
    player_logic_set_shuffle(&g_player, !g_player.shuffle);
    g_settings.play_mode = (uint8_t)settings_play_mode_pack(g_player.shuffle, g_player.repeat, false);
    ui_save_settings_now();
    sync_gapless_next();
    mark_state_dirty();
}

void ui_cycle_repeat(void)
{
    g_player.play_once = false;
    (void)player_logic_cycle_repeat(&g_player);
    g_settings.play_mode = (uint8_t)settings_play_mode_pack(g_player.shuffle, g_player.repeat, false);
    ui_save_settings_now();
    sync_gapless_next();
    mark_state_dirty();
}

sp_playlist_store *ui_get_playlists(void)
{
    return &g_playlists;
}

void ui_playlists_changed(uint32_t affected_playlist_id, bool rebuild_home)
{
    if (affected_playlist_id == g_player.playlist_id) {
        size_t cnt = ui_playlist_count(g_player.playlist_id);
        player_logic_set_track_count(&g_player, cnt);
        if (g_player.has_track) {
            int pos = ui_playlist_find_pos(g_player.playlist_id, g_player.current_track_id);
            if (pos >= 0)
                player_logic_select(&g_player, (size_t)pos, g_player.current_track_id);
        }
        sync_gapless_next();
        mark_state_dirty();
    }
    if (rebuild_home)
        screen_home_rebuild();
    if (screen_playlist_current_id() == affected_playlist_id)
        screen_playlist_reload();
}

void ui_prompt_new_playlist(uint64_t optional_add_track_id)
{
    g_pending_add_track_id = optional_add_track_id;
    overlays_show_text_modal("New Playlist", "", on_create_playlist_submit, NULL);
}

void ui_prompt_rename_playlist(uint32_t playlist_id)
{
    const sp_playlist *pl = playlists_find_const(&g_playlists, playlist_id);
    if (!pl)
        return;
    g_rename_pid = playlist_id;
    overlays_show_text_modal("Rename Playlist", pl->name, on_rename_playlist_submit, NULL);
}

void ui_prompt_delete_playlist(uint32_t playlist_id)
{
    const sp_playlist *pl = playlists_find_const(&g_playlists, playlist_id);
    if (!pl)
        return;
    g_delete_pid = playlist_id;
    char msg[SPOTIPLAY_MAX_TEXT + 32];
    snprintf(msg, sizeof(msg), "Delete \"%s\"?", pl->name);
    overlays_show_confirm(msg, "Delete", on_delete_playlist_confirm, NULL);
}

void ui_share_playlist(uint32_t playlist_id)
{
    if (!g_lib)
        return;
    sp_m3u_export_result res;
    int rc = m3u_export_playlist(&g_playlists, playlist_id, g_lib, &res);
    if (rc == -ENOENT) {
        ui_show_toast("Playlist is empty");
        return;
    }
    if (rc != 0) {
        ui_show_toast("Share failed");
        return;
    }
    char msg[SPOTIPLAY_MAX_TEXT];
    if (res.skipped > 0)
        snprintf(msg, sizeof(msg), "Shared (%u, %u missing)",
                 (unsigned)res.exported, (unsigned)res.skipped);
    else
        snprintf(msg, sizeof(msg), "Saved %.200s", res.out_name);
    ui_show_toast(msg);
}

void ui_prompt_import_playlist(void)
{
    if (!g_lib || !g_lib->music_root[0]) {
        ui_show_toast("No music folder");
        return;
    }
    sp_m3u_file_list files;
    if (m3u_list_files(g_lib->music_root, &files) != 0) {
        ui_show_toast("Cannot read imports");
        return;
    }
    if (files.count == 0) {
        m3u_file_list_free(&files);
        ui_show_toast("No files in imports");
        return;
    }
    overlays_show_m3u_picker(&files);
    m3u_file_list_free(&files);
}

void ui_import_m3u_file(const char *m3u_name)
{
    if (!g_lib || !m3u_name || !m3u_name[0])
        return;
    char dir_path[SPOTIPLAY_MAX_PATH * 2];
    if (m3u_import_dir(g_lib->music_root, dir_path, sizeof(dir_path)) != 0)
        return;
    char full_path[SPOTIPLAY_MAX_PATH * 2];
    int n = snprintf(full_path, sizeof(full_path), "%s/%s", dir_path, m3u_name);
    if (n < 0 || (size_t)n >= sizeof(full_path))
        return;

    sp_m3u_import_result res;
    int rc = m3u_import_file(full_path, g_lib, &g_playlists, &res);
    if (rc == -EINVAL) {
        ui_show_toast("Missing CSV columns");
        return;
    }
    if (rc != 0) {
        ui_show_toast("Import failed");
        return;
    }
    if (res.added > 0) {
        ui_save_playlists_now();
        screen_home_rebuild();
        if (lv_scr_act() == screen_home_obj())
            screen_home_scroll_to_playlist(res.playlist_id);
    }
    char msg[64];
    if (res.missing_path[0] && res.skipped == res.unmatched)
        snprintf(msg, sizeof(msg), "Added %u, %u missing",
                 (unsigned)res.added, (unsigned)res.unmatched);
    else
        snprintf(msg, sizeof(msg), "Added %u, skipped %u",
                 (unsigned)res.added, (unsigned)res.skipped);
    ui_show_toast(msg);
}

void ui_prompt_add_to_playlist(const sp_track *track)
{
    if (track)
        overlays_show_playlist_picker(track->id);
}

void ui_prompt_add_songs_to_playlist(uint32_t playlist_id)
{
    if (SP_PLAYLIST_IS_USER(playlist_id))
        overlays_show_song_picker(playlist_id);
}

void ui_handle_key(int key_event)
{
    ui_notify_user_activity();
    switch ((sp_key_event)key_event) {
    case SP_KEY_POWER:
        platform_screen_toggle();
        break;
    case SP_KEY_PLAY:
        if (g_settings.btn_play_2 == SP_BTN_NONE && g_settings.btn_play_3 == SP_BTN_NONE) {
            execute_btn_action((sp_btn_action)g_settings.btn_play_1);
        } else if (g_settings.btn_play_3 == SP_BTN_NONE) {
            if (g_play_clicks < 2)
                ++g_play_clicks;
            g_play_last_ms = lv_tick_get();
            if (g_play_clicks >= 2) {
                g_play_clicks = 0;
                execute_btn_action((sp_btn_action)g_settings.btn_play_2);
            }
        } else {
            if (g_play_clicks < 3)
                ++g_play_clicks;
            g_play_last_ms = lv_tick_get();
            if (g_play_clicks >= 3) {
                g_play_clicks = 0;
                execute_btn_action((sp_btn_action)g_settings.btn_play_3);
            }
        }
        break;
    case SP_KEY_VOL_UP:
        if (g_settings.btn_volup_2 == SP_BTN_NONE) {
            execute_btn_action((sp_btn_action)g_settings.btn_volup_1);
        } else {
            if (g_volup_clicks < 2)
                ++g_volup_clicks;
            g_volup_last_ms = lv_tick_get();
            if (g_volup_clicks >= 2) {
                g_volup_clicks = 0;
                execute_btn_action((sp_btn_action)g_settings.btn_volup_2);
            }
        }
        break;
    case SP_KEY_VOL_DOWN:
        if (g_settings.btn_voldn_2 == SP_BTN_NONE) {
            execute_btn_action((sp_btn_action)g_settings.btn_voldn_1);
        } else {
            if (g_voldn_clicks < 2)
                ++g_voldn_clicks;
            g_voldn_last_ms = lv_tick_get();
            if (g_voldn_clicks >= 2) {
                g_voldn_clicks = 0;
                execute_btn_action((sp_btn_action)g_settings.btn_voldn_2);
            }
        }
        break;
    default:
        break;
    }
}

void ui_request_exit(void)
{
    g_should_exit = true;
}

bool ui_should_exit(void)
{
    return g_should_exit;
}

void ui_show_toast(const char *message)
{
    if (!g_toast || !g_toast_lbl || !message || platform_screen_is_off())
        return;
    lv_label_set_text(g_toast_lbl, message);
    lv_obj_clear_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_toast);
    theme_anim_y_from(g_toast, -48, 52, SP_ANIM_TOAST_MS, false);
    g_toast_at = lv_tick_get();
}

void ui_show_volume_popup(unsigned int percent)
{
    if (!g_vol_popup || !g_vol_value)
        return;
    g_vol_pct_shown = percent > 100U ? 100U : percent;
    lv_label_set_text_fmt(g_vol_value, "%u", g_vol_pct_shown);
    if (g_vol_dots)
        lv_obj_invalidate(g_vol_dots);
    lv_obj_clear_flag(g_vol_popup, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_vol_popup);
    g_vol_popup_at = lv_tick_get();
}

const sp_library *ui_get_library(void)
{
    return g_lib;
}
