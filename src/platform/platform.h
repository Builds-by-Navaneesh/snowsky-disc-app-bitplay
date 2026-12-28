#ifndef SPOTIPLAY_PLATFORM_H
#define SPOTIPLAY_PLATFORM_H

#include "core/types.h"
#include "lvgl/lvgl.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SP_KEY_NONE = 0,
    SP_KEY_POWER,
    SP_KEY_PLAY,
    SP_KEY_VOL_UP,
    SP_KEY_VOL_DOWN,
} sp_key_event;

/* Display lifecycle (Disc uses fbdev + default LV_DISP_ROT_180). */
int platform_display_init(void);
bool platform_display_ready(void);
void platform_display_set_rotation(unsigned int rot_mode);
unsigned int platform_display_get_rotation(void);
void platform_display_exit(void);

/* Screen sleep/wake:
 * - Power key sleeps touch too (pocket-safe; only Power wakes).
 * - Timeout keeps touch awake (first touch or Power wakes; wake touch is swallowed). */
void platform_screen_init(void);
void platform_screen_sleep_pocket(void);
void platform_screen_sleep_timeout(void);
void platform_screen_toggle(void);
void platform_screen_wake(void);
void platform_screen_restore_initial(void);
bool platform_screen_is_off(void);
bool platform_screen_is_touch_wake(void);
unsigned int platform_backlight_get_current(void);
unsigned int platform_backlight_get_original(void);
void platform_backlight_set(unsigned int percent);

/* Touch & physical keys. */
int platform_input_init(const char *touch_path);
bool platform_input_poll_wake_touch(void);
sp_key_event platform_input_poll_key(void);
void platform_input_exit(void);

/* Audio backend (persistent thread on Disc; silent stub in simulator). */
void platform_audio_set_log_path(const char *path);
int platform_audio_init(unsigned int initial_volume);
void platform_audio_shutdown(void);
int platform_audio_load(const char *abs_path, uint32_t start_ms,
                        uint32_t hint_duration_ms, bool auto_play);
int platform_audio_play(void);
int platform_audio_pause(void);
int platform_audio_stop(void);
int platform_audio_seek(uint32_t position_ms);
int platform_audio_set_volume(unsigned int percent);
void platform_audio_set_balance(int balance);
void platform_audio_set_filter(unsigned int filter_idx);
void platform_audio_set_dre(bool enabled);
void platform_audio_set_eq(const int16_t gains_tenth_db[10], bool enabled);
bool platform_audio_is_eq_bypassed(unsigned int *out_rate_hz);
void platform_audio_get_snapshot(sp_audio_snapshot *out, uint32_t *out_finished_seq);

/* Optional gapless lookahead: pre-open next track ~3.5s before EOF.
 * Returns a monotonic token seq; pass NULL/"" to clear any preloaded track. */
uint32_t platform_audio_set_next(const char *abs_path, uint32_t hint_duration_ms);
void platform_audio_get_gapless_info(uint32_t *out_gapless_seq, uint32_t *out_committed_seq);

/* Battery readout (Li-ion voltage curve + CW2217 charging current when supported). */
bool platform_battery_get(unsigned int *out_percent, bool *out_charging);

/* Thread-safe decoder tag probe (dispatched to the audio worker thread on Disc). */
bool platform_audio_probe_tags(const char *abs_path,
                               char *title, size_t tsz,
                               char *artist, size_t asz,
                               char *album, size_t alsz,
                               uint32_t *out_dur_ms, uint32_t *out_rate_hz);

/* Read-only system info & safe poweroff availability. */
void platform_read_firmware_version(char *out, size_t out_size);
bool platform_sd_free_bytes(const char *path, uint64_t *out_free, uint64_t *out_total);
bool platform_can_poweroff(void);

#endif /* SPOTIPLAY_PLATFORM_H */
