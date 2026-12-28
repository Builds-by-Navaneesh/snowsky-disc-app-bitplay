#ifndef SPOTIPLAY_TYPES_H
#define SPOTIPLAY_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SPOTIPLAY_SCREEN_SIZE     360
#define SPOTIPLAY_SAFE_RADIUS     165
#define SPOTIPLAY_MIN_TOUCH       44
#define SPOTIPLAY_DEFAULT_VOLUME  20
#define SPOTIPLAY_DEFAULT_ACCENT  0xE88D5AU

#define SPOTIPLAY_MAX_PATH        512
#define SPOTIPLAY_MAX_TEXT        256
#define SPOTIPLAY_COVER_HASH_LEN  16

#define SPOTIPLAY_SPIM_MAGIC      "SPIM"
#define SPOTIPLAY_SPIM_CF_TRUE_COLOR       4U
#define SPOTIPLAY_SPIM_CF_TRUE_COLOR_ALPHA 5U

typedef struct {
    char magic[4];
    uint16_t width;
    uint16_t height;
    uint16_t cf;
    uint16_t flags;
} spim_header;

typedef struct {
    uint64_t id;
    char rel_path[SPOTIPLAY_MAX_PATH];
    char title[SPOTIPLAY_MAX_TEXT];
    char artist[SPOTIPLAY_MAX_TEXT];
    char album[SPOTIPLAY_MAX_TEXT];
    uint32_t duration_ms;
    uint32_t sample_rate;
    char cover_hash[SPOTIPLAY_COVER_HASH_LEN + 1];
    uint32_t accent_rgb;
    char lrc_rel_path[SPOTIPLAY_MAX_PATH];
} sp_track;

typedef struct {
    sp_track *items;
    size_t count;
    size_t capacity;
    char music_root[SPOTIPLAY_MAX_PATH];
    char data_dir[SPOTIPLAY_MAX_PATH];
    bool loaded_from_index;
} sp_library;

typedef enum {
    SP_AUDIO_STOPPED = 0,
    SP_AUDIO_LOADING,
    SP_AUDIO_PLAYING,
    SP_AUDIO_PAUSED,
    SP_AUDIO_ERROR,
} sp_audio_state;

typedef enum {
    SP_REPEAT_OFF = 0,
    SP_REPEAT_ALL = 1,
    SP_REPEAT_ONE = 2,
} sp_repeat_mode;

typedef struct {
    sp_audio_state state;
    uint32_t position_ms;
    uint32_t duration_ms;
    uint32_t sample_rate;
    unsigned int volume;
    int error_code;
} sp_audio_snapshot;

#endif /* SPOTIPLAY_TYPES_H */
