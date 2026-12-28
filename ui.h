#ifndef SPOTIPLAY_UI_H
#define SPOTIPLAY_UI_H

#include "core/browse.h"
#include "core/eq.h"
#include "core/liked.h"
#include "core/playlist.h"
#include "core/queue.h"
#include "core/settings.h"
#include "core/types.h"

#include <stdbool.h>

/* Initialize LVGL theme, fonts, library, playlists, queue, state, and screens. */
void ui_init(sp_library *lib, const char *data_dir);
void ui_shutdown(void);

/* Periodic tick invoked from the main loop (audio progress, auto-advance, keys, popups). */
void ui_poll(void);

/* Navigation helpers. */
void ui_go_home(void);
void ui_open_playlist(uint32_t playlist_id);
void ui_open_all_songs(void);
void ui_open_liked(void);
void ui_open_browse(sp_browse_mode mode);
void ui_open_browse_group(sp_browse_mode mode, const char *group_name);
void ui_back_from_filter(void);
bool ui_filter_is_from_browse(void);
const char *ui_filter_title(void);
void ui_prompt_search(void);
void ui_open_now_playing(void);
void ui_close_now_playing(void);
void ui_open_vinyl(void);
void ui_close_vinyl(void);
void ui_open_queue(void);
void ui_close_queue(void);
void ui_open_lyrics(void);
void ui_close_lyrics(void);
void ui_open_eq_editor(void);
void ui_close_eq_editor(void);
void ui_open_settings(void);
void ui_close_settings(void);

/* Virtual-aware playlist accessors (All, Liked, Filter, and user playlists). */
size_t ui_playlist_count(uint32_t playlist_id);
const sp_track *ui_playlist_resolve(uint32_t playlist_id, size_t pos);
int ui_playlist_find_pos(uint32_t playlist_id, uint64_t track_id);
const sp_track *ui_playlist_lead_cover(uint32_t playlist_id);

/* Liked songs (persisted atomically to data/liked.dat). */
const sp_liked_store *ui_get_liked(void);
bool ui_is_track_liked(uint64_t track_id);
void ui_toggle_like(const sp_track *track);

/* Sleep timer & additive on-device rescan. */
int16_t ui_get_sleep_minutes(void);
const char *ui_sleep_label(void);
void ui_set_sleep_minutes(int16_t minutes);
void ui_cycle_sleep_timer(void);
void ui_rescan_library(void);

/* Full Settings (data/settings.dat is the single source of truth). */
const sp_settings *ui_get_settings(void);
void ui_save_settings_now(void);
void ui_set_screen_off_sec(uint16_t seconds);
void ui_set_rotation(uint8_t rot_mode, bool persist);
void ui_set_sleep_action(sp_sleep_action action);
void ui_set_auto_off_min(uint16_t minutes);
void ui_set_play_mode(sp_play_mode mode);
void ui_set_resume_mode(sp_resume_mode mode);
void ui_set_gapless(bool enabled);
void ui_set_balance(int balance);
void ui_set_rescan_on_launch(bool enabled);
void ui_notify_user_activity(void);
void ui_prompt_poweroff(void);
void ui_prompt_reset_settings(void);
void ui_flush_all_saves(void);
bool ui_poweroff_requested(void);

void screen_settings_refresh(void);
void screen_settings_poll(void);
void screen_settings_scroll_top(void);
void screen_settings_show_rotation_confirm(uint8_t prev_rot, uint8_t new_rot);
bool screen_settings_is_modal_open(void);

/* Quick Settings & EQ store (persisted atomically to data/eq.dat). */
sp_eq_store *ui_get_eq_store(void);
void ui_eq_select_preset(uint32_t preset_id);
void ui_eq_apply_audio(void);
void ui_eq_save_now(void);
void ui_set_dac_filter(unsigned int filter_idx);
void ui_set_dre(bool enabled);
void ui_set_brightness(unsigned int percent);
unsigned int ui_get_volume(void);
void ui_set_volume_silent(unsigned int percent);
unsigned int ui_get_max_volume(void);
void ui_set_max_volume(unsigned int max_percent);
void ui_set_btn_action(int slot, sp_btn_action act);

void quick_settings_create(void);
void quick_settings_open(void);
void quick_settings_close(void);
void quick_settings_refresh(void);
void quick_settings_set_track(const sp_track *track, bool playing);
void quick_settings_poll(void);
bool quick_settings_is_open(void);

/* Queue actions (always persist atomically inside state.dat). */
sp_queue *ui_get_queue(void);
void ui_queue_play_next(const sp_track *track);
void ui_queue_add(const sp_track *track);
void ui_queue_play_at(size_t index);
void ui_queue_clear(void);
void ui_queue_changed(void);
const sp_track *ui_get_current_track(void);
bool ui_is_playing_from_queue(void);
const sp_track *ui_peek_next_playlist_track(void);

/* Playback actions wired to core player_logic + active playlist + platform audio. */
void ui_play_from_playlist(uint32_t playlist_id, size_t pos);
void ui_play_track_index(size_t index);
void ui_toggle_play_pause(void);
void ui_next_track(void);
void ui_prev_track(void);
void ui_seek_to_ms(uint32_t position_ms);
void ui_adjust_volume(int delta_percent);
void ui_toggle_shuffle(void);
void ui_cycle_repeat(void);

/* Playlist CRUD & editing actions (all save atomically to data/playlists.dat). */
sp_playlist_store *ui_get_playlists(void);
void ui_playlists_changed(uint32_t affected_playlist_id, bool rebuild_home);
void ui_save_playlists_now(void);
void ui_prompt_new_playlist(uint64_t optional_add_track_id);
void ui_prompt_rename_playlist(uint32_t playlist_id);
void ui_prompt_delete_playlist(uint32_t playlist_id);
void ui_share_playlist(uint32_t playlist_id);
void ui_prompt_import_playlist(void);
void ui_import_m3u_file(const char *m3u_name);
void ui_prompt_add_to_playlist(const sp_track *track);
void ui_prompt_add_songs_to_playlist(uint32_t playlist_id);

/* Physical key handler (works even when screen is off). */
void ui_handle_key(int key_event);

/* Exit signalling. */
void ui_request_exit(void);
bool ui_should_exit(void);

/* Brief top-safe status toast & volume overlay. */
void ui_show_toast(const char *message);
void ui_show_volume_popup(unsigned int percent);

/* Current active library pointer (valid for lifetime of ui_init..ui_shutdown). */
const sp_library *ui_get_library(void);

#endif /* SPOTIPLAY_UI_H */
