#ifndef SPOTIPLAY_SETTINGS_H
#define SPOTIPLAY_SETTINGS_H

#include "core/eq.h"
#include "core/types.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    SP_ROT_0 = 0,     /* Current default look (LV_DISP_ROT_180 on Disc) */
    SP_ROT_90 = 1,
    SP_ROT_180 = 2,
    SP_ROT_270 = 3,
} sp_rotation_mode;

typedef enum {
    SP_SLEEP_ACT_PAUSE = 0,
    SP_SLEEP_ACT_POWEROFF = 1,
} sp_sleep_action;

typedef enum {
    SP_PLAY_IN_ORDER = 0,
    SP_PLAY_SHUFFLE = 1,
    SP_PLAY_REPEAT_ONE = 2,
    SP_PLAY_REPEAT_ALL = 3,
    SP_PLAY_ONCE = 4,
} sp_play_mode;

typedef enum {
    SP_RESUME_EXACT = 0,
    SP_RESUME_START = 1,
} sp_resume_mode;

typedef enum {
    SP_BTN_NONE = 0,
    SP_BTN_PLAY_PAUSE = 1,
    SP_BTN_NEXT = 2,
    SP_BTN_PREV = 3,
    SP_BTN_VOL_UP = 4,
    SP_BTN_VOL_DOWN = 5,
    SP_BTN_VOL_UP_5 = 6,
    SP_BTN_VOL_DOWN_5 = 7,
    SP_BTN_TOGGLE_LIKE = 8,
    SP_BTN_TOGGLE_SHUFFLE = 9,
    SP_BTN_SCREEN_OFF = 10,
    SP_BTN_MUTE_TOGGLE = 11,
    SP_BTN_ACTION_COUNT
} sp_btn_action;

/* Sleep timer duration value: 0 = Off, >0 = minutes (10..120), -1 = End of track. */
#define SP_SLEEP_DUR_OFF    0
#define SP_SLEEP_DUR_TRACK (-1)

#define SP_BALANCE_MIN     (-10)
#define SP_BALANCE_MAX     10
#define SP_MAX_VOL_MIN     20U
#define SP_MAX_VOL_MAX     100U
#define SP_BRIGHTNESS_MIN  10U
#define SP_BRIGHTNESS_MAX  100U

typedef struct {
    uint8_t brightness;          /* 0 = unset (use system), else 10..100 */
    uint16_t screen_off_sec;     /* 0 = Never, else 30/60/120/300/600/1800 */
    uint8_t rotation;            /* sp_rotation_mode (0..3, default SP_ROT_0) */
    int16_t sleep_minutes;       /* 0 = Off, -1 = Track, else 10..120 */
    uint8_t sleep_action;        /* sp_sleep_action (Pause / Power off) */
    uint16_t auto_off_min;       /* 0 = Off, else 5..120 */
    uint8_t play_mode;           /* sp_play_mode (0..4) */
    uint8_t resume_mode;         /* sp_resume_mode (Exact / Start) */
    uint8_t gapless;             /* 0 or 1 (default 1) */
    uint8_t max_volume;          /* 20..100 (default 100) */
    int8_t balance;              /* -10..+10 (0 = center, 0.5 dB/step on opposite channel) */
    uint8_t dac_filter;          /* 0..5 matching disc_hw_dac_filter */
    uint8_t dre_enabled;         /* 0 or 1 */
    uint8_t rescan_on_launch;    /* 0 or 1 */
    uint32_t eq_active_id;       /* Active built-in or custom preset ID */
    uint8_t btn_play_1;          /* sp_btn_action for Play single click */
    uint8_t btn_play_2;          /* sp_btn_action for Play double click */
    uint8_t btn_play_3;          /* sp_btn_action for Play triple click */
    uint8_t btn_volup_1;         /* sp_btn_action for Vol+ single click */
    uint8_t btn_volup_2;         /* sp_btn_action for Vol+ double click */
    uint8_t btn_voldn_1;         /* sp_btn_action for Vol- single click */
    uint8_t btn_voldn_2;         /* sp_btn_action for Vol- double click */
} sp_settings;

const char *settings_btn_action_label(sp_btn_action act);

void settings_init_defaults(sp_settings *s);

/* Reset all settings to defaults while preserving volume limit (max_volume). */
void settings_reset_keep_volume_limit(sp_settings *s);

/* Atomic persistence to data/settings.dat (SPOTIPLAY_SET 1).
 * settings.dat is the single source of truth when present. */
int settings_load(sp_settings *s, const char *path);
int settings_save(const sp_settings *s, const char *path);

/* One-time migration when settings.dat does not exist yet. */
void settings_migrate_legacy(sp_settings *s, const sp_eq_store *legacy_eq,
                             bool legacy_shuffle, sp_repeat_mode legacy_repeat);

/* Convert between unified sp_play_mode and (shuffle, repeat, play_once). */
void settings_play_mode_unpack(sp_play_mode mode, bool *out_shuffle,
                               sp_repeat_mode *out_repeat, bool *out_play_once);
sp_play_mode settings_play_mode_pack(bool shuffle, sp_repeat_mode repeat, bool play_once);

#endif /* SPOTIPLAY_SETTINGS_H */
