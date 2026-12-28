#ifndef SPOTIPLAY_PLAYER_LOGIC_H
#define SPOTIPLAY_PLAYER_LOGIC_H

#include "core/queue.h"
#include "core/types.h"

#define SP_PREV_RESTART_MS 3000U

typedef enum {
    SP_NAV_NONE = 0,     /* End of list (repeat off) or empty */
    SP_NAV_TRACK = 1,    /* Switch to out_index */
    SP_NAV_RESTART = 2,  /* Restart current track at 0 ms */
} sp_nav_result;

typedef struct {
    size_t track_count;
    bool has_track;
    bool playing_from_queue;
    size_t current_index;      /* Index inside track list (0..track_count-1) */
    uint64_t current_track_id;
    uint32_t playlist_id;      /* 0 = virtual All Songs */
    uint32_t position_ms;
    unsigned int volume;       /* 0..100, default SPOTIPLAY_DEFAULT_VOLUME (20) */
    bool shuffle;
    sp_repeat_mode repeat;
    bool play_once;            /* Stop/pause at EOF after the current track */
    /* Shuffle permutation over 0..track_count-1 */
    size_t *order;
    size_t order_cap;
    size_t order_pos;
    uint32_t rng_state;
} sp_player_logic;

void player_logic_init(sp_player_logic *pl, size_t track_count);
void player_logic_free(sp_player_logic *pl);
void player_logic_set_track_count(sp_player_logic *pl, size_t track_count);

/* Select an explicit track index (updates current_index, current_track_id, order_pos). */
bool player_logic_select(sp_player_logic *pl, size_t index, uint64_t track_id);

/* Advance to next track. auto_advance=true honors REPEAT_ONE; manual=false skips to next. */
sp_nav_result player_logic_next(sp_player_logic *pl, bool auto_advance, size_t *out_index);

/* Previous track. If position_ms > 3000 ms, returns SP_NAV_RESTART (seek to 0). */
sp_nav_result player_logic_prev(sp_player_logic *pl, uint32_t position_ms, size_t *out_index);

/* Toggle or set shuffle (Fisher-Yates keeping current_index anchored at order_pos 0). */
void player_logic_set_shuffle(sp_player_logic *pl, bool enabled);
sp_repeat_mode player_logic_cycle_repeat(sp_player_logic *pl);

/* Clamp and update volume (0..100). */
void player_logic_set_volume(sp_player_logic *pl, unsigned int volume);

/* Strictly monotonic 0..100 -> CS43131 attenuation (0..255, higher = quieter).
 * 0 -> 255 (muted), 20 -> 88 (-44 dB), 50 -> 50 (-25 dB), 80 -> 20 (-10 dB), 100 -> 0 (0 dB). */
unsigned int player_volume_to_attenuation(unsigned int percent);

/* Channel balance (-10..+10, 0.5 dB/step): ONLY adds attenuation to the opposite channel.
 * Neither channel is ever louder than player_volume_to_attenuation(percent). */
void player_volume_balance_attenuation(unsigned int percent, int balance,
                                       unsigned int *out_left, unsigned int *out_right);

/* Atomic save/load of resume state (<data_dir>/state.dat).
 * Never creates or touches playlists.dat. Always restores paused state. */
int player_logic_save_state(const sp_player_logic *pl, const char *path);
int player_logic_load_state(sp_player_logic *pl, const char *path, const sp_library *lib);
int player_logic_save_state_ex(const sp_player_logic *pl, const sp_queue *queue, const char *path);
int player_logic_load_state_ex(sp_player_logic *pl, sp_queue *queue,
                               const char *path, const sp_library *lib);

#endif /* SPOTIPLAY_PLAYER_LOGIC_H */
