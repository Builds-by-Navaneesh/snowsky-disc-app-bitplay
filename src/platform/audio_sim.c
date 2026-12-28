#include "platform/platform.h"

#include <stdio.h>
#include <sys/statvfs.h>
#include <time.h>

static sp_audio_state g_state = SP_AUDIO_STOPPED;
static uint32_t g_base_pos_ms;
static uint32_t g_duration_ms = 180000;
static uint32_t g_play_started_ms;
static unsigned int g_volume = SPOTIPLAY_DEFAULT_VOLUME;
static unsigned int g_brightness = 60;
static unsigned int g_rot_mode;
static uint32_t g_finished_seq;
static bool g_screen_off;
static bool g_touch_wake_enabled;

static uint32_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
}

void platform_display_set_rotation(unsigned int rot_mode)
{
    g_rot_mode = rot_mode & 3U;
}
unsigned int platform_display_get_rotation(void) { return g_rot_mode; }

void platform_screen_init(void) { g_screen_off = false; g_touch_wake_enabled = false; }
void platform_screen_sleep_pocket(void) { g_screen_off = true; g_touch_wake_enabled = false; }
void platform_screen_sleep_timeout(void) { g_screen_off = true; g_touch_wake_enabled = true; }
void platform_screen_toggle(void)
{
    if (g_screen_off)
        platform_screen_wake();
    else
        platform_screen_sleep_pocket();
}
void platform_screen_wake(void) { g_screen_off = false; g_touch_wake_enabled = false; }
void platform_screen_restore_initial(void) {}
bool platform_screen_is_off(void) { return g_screen_off; }
bool platform_screen_is_touch_wake(void) { return g_screen_off && g_touch_wake_enabled; }
bool platform_input_poll_wake_touch(void) { return false; }
unsigned int platform_backlight_get_current(void) { return g_brightness; }
unsigned int platform_backlight_get_original(void) { return 60; }
void platform_backlight_set(unsigned int percent)
{
    if (percent < 10U) percent = 10U;
    if (percent > 100U) percent = 100U;
    g_brightness = percent;
}

void platform_audio_set_log_path(const char *path) { (void)path; }

int platform_audio_init(unsigned int initial_volume)
{
    g_volume = initial_volume > 100 ? 100 : initial_volume;
    g_state = SP_AUDIO_STOPPED;
    g_base_pos_ms = 0;
    g_finished_seq = 0;
    return 0;
}

void platform_audio_shutdown(void)
{
    g_state = SP_AUDIO_STOPPED;
}

int platform_audio_load(const char *abs_path, uint32_t start_ms,
                        uint32_t hint_duration_ms, bool auto_play)
{
    (void)abs_path;
    g_duration_ms = hint_duration_ms > 0 ? hint_duration_ms : 180000;
    g_base_pos_ms = start_ms > g_duration_ms ? 0 : start_ms;
    if (auto_play) {
        g_play_started_ms = mono_ms();
        g_state = SP_AUDIO_PLAYING;
    } else {
        g_state = SP_AUDIO_PAUSED;
    }
    return 0;
}

int platform_audio_play(void)
{
    if (g_state != SP_AUDIO_PLAYING) {
        g_play_started_ms = mono_ms();
        g_state = SP_AUDIO_PLAYING;
    }
    return 0;
}

int platform_audio_pause(void)
{
    if (g_state == SP_AUDIO_PLAYING) {
        g_base_pos_ms += mono_ms() - g_play_started_ms;
        if (g_base_pos_ms > g_duration_ms)
            g_base_pos_ms = g_duration_ms;
        g_state = SP_AUDIO_PAUSED;
    }
    return 0;
}

int platform_audio_stop(void)
{
    g_base_pos_ms = 0;
    g_state = SP_AUDIO_STOPPED;
    return 0;
}

int platform_audio_seek(uint32_t position_ms)
{
    g_base_pos_ms = position_ms > g_duration_ms ? g_duration_ms : position_ms;
    if (g_state == SP_AUDIO_PLAYING)
        g_play_started_ms = mono_ms();
    return 0;
}

int platform_audio_set_volume(unsigned int percent)
{
    g_volume = percent > 100 ? 100 : percent;
    return 0;
}

void platform_audio_set_balance(int balance) { (void)balance; }

void platform_audio_set_filter(unsigned int filter_idx) { (void)filter_idx; }
void platform_audio_set_dre(bool enabled) { (void)enabled; }
void platform_audio_set_eq(const int16_t gains_tenth_db[10], bool enabled)
{
    (void)gains_tenth_db;
    (void)enabled;
}
bool platform_audio_is_eq_bypassed(unsigned int *out_rate_hz)
{
    if (out_rate_hz)
        *out_rate_hz = 0;
    return false;
}

void platform_audio_get_snapshot(sp_audio_snapshot *out, uint32_t *out_finished_seq)
{
    uint32_t pos = g_base_pos_ms;
    if (g_state == SP_AUDIO_PLAYING) {
        pos += mono_ms() - g_play_started_ms;
        if (g_duration_ms > 0 && pos >= g_duration_ms) {
            pos = g_duration_ms;
            g_base_pos_ms = 0;
            g_state = SP_AUDIO_STOPPED;
            ++g_finished_seq;
        }
    }
    if (out) {
        out->state = g_state;
        out->position_ms = pos;
        out->duration_ms = g_duration_ms;
        out->sample_rate = 44100;
        out->volume = g_volume;
        out->error_code = 0;
    }
    if (out_finished_seq)
        *out_finished_seq = g_finished_seq;
}

uint32_t platform_audio_set_next(const char *abs_path, uint32_t hint_duration_ms)
{
    static uint32_t sim_next_seq;
    (void)abs_path;
    (void)hint_duration_ms;
    return ++sim_next_seq;
}

void platform_audio_get_gapless_info(uint32_t *out_gapless_seq, uint32_t *out_committed_seq)
{
    if (out_gapless_seq)
        *out_gapless_seq = 0;
    if (out_committed_seq)
        *out_committed_seq = 0;
}

bool platform_battery_get(unsigned int *out_percent, bool *out_charging)
{
    if (out_percent)
        *out_percent = 82U;
    if (out_charging)
        *out_charging = false;
    return true;
}

bool platform_audio_probe_tags(const char *abs_path,
                               char *title, size_t tsz,
                               char *artist, size_t asz,
                               char *album, size_t alsz,
                               uint32_t *out_dur_ms, uint32_t *out_rate_hz)
{
    (void)abs_path; (void)title; (void)tsz; (void)artist; (void)asz;
    (void)album; (void)alsz; (void)out_dur_ms; (void)out_rate_hz;
    return false;
}

void platform_read_firmware_version(char *out, size_t out_size)
{
    if (!out || out_size == 0)
        return;
    snprintf(out, out_size, "Simulator");
}

bool platform_sd_free_bytes(const char *path, uint64_t *out_free, uint64_t *out_total)
{
    if (!path || !path[0])
        return false;
    struct statvfs st;
    if (statvfs(path, &st) != 0 || st.f_frsize == 0)
        return false;
    if (out_free)
        *out_free = (uint64_t)st.f_bavail * (uint64_t)st.f_frsize;
    if (out_total)
        *out_total = (uint64_t)st.f_blocks * (uint64_t)st.f_frsize;
    return true;
}

bool platform_can_poweroff(void)
{
    return false;
}
