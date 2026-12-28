#define MAKE_NEW_FIIO_DECODER
#include "fiio_decoder.h"
#include "disc_hw.h"
#include "core/eq.h"
#include "core/player_logic.h"
#include "platform/platform.h"

#include <asoundlib.h>
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <sound/asound.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef FIIO_DECODER_PATH
#define FIIO_DECODER_PATH "/usr/lib/libfiio_decoder.so"
#endif

#define PCM_CHANNELS   2U
#define BLOCK_FRAMES   512U
#define DECODE_EOF     (-1)
#define SEEK_LOG_MAX   (64U * 1024U)

typedef struct {
    void *library;
    __typeof__(wzInitAllFileHandle) *init;
    __typeof__(WzCloseAllFileHandle) *shutdown;
    __typeof__(GetAudioMediaInfo) *info;
    __typeof__(AudioCodecOpen) *open;
    __typeof__(AudioCodecRead) *read;
    __typeof__(AudioCodecSeek) *seek;
    __typeof__(AudioCodecClose) *close;
    __typeof__(AudioCodecSetPicSkipSize) *set_pic_skip;
} decoder_api;

typedef enum {
    CMD_NONE = 0,
    CMD_LOAD = 1 << 0,
    CMD_PLAY = 1 << 1,
    CMD_PAUSE = 1 << 2,
    CMD_STOP = 1 << 3,
    CMD_SEEK = 1 << 4,
    CMD_VOLUME = 1 << 5,
    CMD_QUIT = 1 << 6,
    CMD_SET_FILTER = 1 << 7,
    CMD_SET_DRE = 1 << 8,
    CMD_SET_EQ = 1 << 9,
    CMD_PROBE = 1 << 10,
    CMD_BALANCE = 1 << 11,
} audio_cmd_bits;

static pthread_t g_worker;
static bool g_worker_started;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cond = PTHREAD_COND_INITIALIZER;
static pthread_cond_t g_probe_cond = PTHREAD_COND_INITIALIZER;
static char g_probe_req_path[SPOTIPLAY_MAX_PATH * 2];
static bool g_probe_done;
static bool g_probe_ok;
static char g_probe_title[SPOTIPLAY_MAX_TEXT];
static char g_probe_artist[SPOTIPLAY_MAX_TEXT];
static char g_probe_album[SPOTIPLAY_MAX_TEXT];
static uint32_t g_probe_dur_ms;
static uint32_t g_probe_rate_hz;
static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_log_path[SPOTIPLAY_MAX_PATH + 32];
static bool g_verbose_log;

static unsigned int g_pending_cmds;
static char g_pending_path[SPOTIPLAY_MAX_PATH * 2];
static uint32_t g_pending_start_ms;
static uint32_t g_pending_hint_dur_ms;
static bool g_pending_auto_play;
static uint32_t g_pending_seek_ms;
static unsigned int g_pending_volume = SPOTIPLAY_DEFAULT_VOLUME;
static int g_pending_balance;
static unsigned int g_pending_filter;
static bool g_pending_dre;
static int16_t g_pending_eq_gains[SP_EQ_BANDS];
static bool g_pending_eq_enabled;
static char g_next_path[SPOTIPLAY_MAX_PATH * 2];
static uint32_t g_next_hint_dur_ms;
static uint32_t g_next_seq;
static uint32_t g_gapless_seq;
static uint32_t g_gapless_committed_seq;

/* Atomic UI-visible snapshot (never blocks UI thread). */
static atomic_int g_state = SP_AUDIO_STOPPED;
static atomic_uint g_pos_ms;
static atomic_uint g_dur_ms;
static atomic_uint g_rate_hz;
static atomic_uint g_volume = SPOTIPLAY_DEFAULT_VOLUME;
static atomic_int g_error_code;
static atomic_uint g_finished_seq;
static atomic_bool g_eq_bypassed_cur;
static atomic_uint g_eq_bypassed_rate;

static void write_log_line(bool force_file, const char *fmt, va_list ap)
{
    char line[768];
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int prefix = snprintf(line, sizeof(line), "[%ld.%03ld] ",
                          (long)ts.tv_sec, (long)(ts.tv_nsec / 1000000L));
    if (prefix < 0)
        prefix = 0;

    vsnprintf(line + prefix, sizeof(line) - (size_t)prefix, fmt, ap);

    fputs(line, stderr);
    fputc('\n', stderr);

    if (!force_file && !g_verbose_log)
        return;

    pthread_mutex_lock(&g_log_lock);
    if (g_log_path[0]) {
        struct stat st;
        const char *mode = "a";
        if (stat(g_log_path, &st) == 0 && (size_t)st.st_size > SEEK_LOG_MAX)
            mode = "w";
        FILE *fp = fopen(g_log_path, mode);
        if (fp) {
            fputs(line, fp);
            fputc('\n', fp);
            fflush(fp);
            fclose(fp);
        }
    }
    pthread_mutex_unlock(&g_log_lock);
}

static void seek_log(const char *fmt, ...)
{
    if (!g_verbose_log)
        return;
    va_list ap;
    va_start(ap, fmt);
    write_log_line(false, fmt, ap);
    va_end(ap);
}

static void always_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    write_log_line(true, fmt, ap);
    va_end(ap);
}

void platform_audio_set_log_path(const char *path)
{
    pthread_mutex_lock(&g_log_lock);
    if (path && path[0]) {
        snprintf(g_log_path, sizeof(g_log_path), "%s", path);
        /* Routine seek_debug.log stays OFF unless <app_dir>/enable_debug_log exists. */
        char flag_path[SPOTIPLAY_MAX_PATH + 64];
        const char *slash = strrchr(g_log_path, '/');
        if (slash) {
            size_t dlen = (size_t)(slash - g_log_path);
            if (dlen + 18 < sizeof(flag_path)) {
                memcpy(flag_path, g_log_path, dlen);
                memcpy(flag_path + dlen, "/enable_debug_log", 18);
                g_verbose_log = (access(flag_path, F_OK) == 0);
            } else {
                g_verbose_log = false;
            }
        } else {
            g_verbose_log = (access("enable_debug_log", F_OK) == 0);
        }
    } else {
        g_log_path[0] = '\0';
        g_verbose_log = false;
    }
    pthread_mutex_unlock(&g_log_lock);
}

static bool hw_rate_supported(unsigned int rate)
{
    return rate == 44100 || rate == 48000 || rate == 88200 || rate == 96000 ||
           rate == 176400 || rate == 192000 || rate == 352800 || rate == 384000;
}

static bool load_decoder(decoder_api *dec)
{
    dec->library = dlopen(FIIO_DECODER_PATH, RTLD_NOW | RTLD_LOCAL);
    if (!dec->library) {
        seek_log("dlopen %s failed: %s", FIIO_DECODER_PATH, dlerror());
        return false;
    }
    dec->init = dlsym(dec->library, "wzInitAllFileHandle");
    dec->shutdown = dlsym(dec->library, "WzCloseAllFileHandle");
    dec->info = dlsym(dec->library, "GetAudioMediaInfo");
    dec->open = dlsym(dec->library, "AudioCodecOpen");
    dec->read = dlsym(dec->library, "AudioCodecRead");
    dec->seek = dlsym(dec->library, "AudioCodecSeek");
    dec->close = dlsym(dec->library, "AudioCodecClose");
    dec->set_pic_skip = dlsym(dec->library, "AudioCodecSetPicSkipSize");
    if (!dec->init || !dec->shutdown || !dec->info || !dec->open ||
        !dec->read || !dec->close) {
        seek_log("libfiio_decoder.so missing required symbols");
        dlclose(dec->library);
        memset(dec, 0, sizeof(*dec));
        return false;
    }
    if (!dlsym(dec->library, "GetAudioMediaInfoSimple"))
        seek_log("WARN: old libfiio_decoder detected (no GetAudioMediaInfoSimple)");
    if (!dec->seek)
        seek_log("WARN: AudioCodecSeek symbol missing");
    return true;
}

static void copy_probe_str(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0)
        return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(src);
    if (n >= dst_size)
        n = dst_size - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void free_media_info(struct MediaInfo *info)
{
    if (!info)
        return;
    free(info->title);
    free(info->artist);
    free(info->album);
    free(info->style);
    free(info->album_artist);
    free(info->data);
    free(info->disc);
    free(info->track);
    free(info->lrc);
    free(info->cue_sheet);
    free(info);
}

static void apply_dac_volume(disc_hw_audio *audio, unsigned int percent, int balance,
                             unsigned int *cached_l, unsigned int *cached_r, int *cached_muted)
{
    if (!audio)
        return;
    unsigned int att_l = 0, att_r = 0;
    player_volume_balance_attenuation(percent, balance, &att_l, &att_r);
    if (!cached_l || !cached_r || *cached_l != att_l || *cached_r != att_r) {
        int rc = disc_hw_audio_set_attenuation(audio, att_l, att_r);
        if (rc != 0)
            seek_log("set_attenuation(%u,%u) failed: %s", att_l, att_r, strerror(-rc));
        if (cached_l) *cached_l = att_l;
        if (cached_r) *cached_r = att_r;
    }
    /* Only send set_mute when mute state ACTUALLY transitions (0<->1).
     * Sending unmute(0) on every volume notch triggers the CS43131 mute ramp / audio break. */
    int want_mute = (percent == 0) ? 1 : 0;
    if (!cached_muted || *cached_muted != want_mute) {
        int rc = disc_hw_audio_set_mute(audio, want_mute);
        if (rc != 0)
            seek_log("set_mute failed: %s", strerror(-rc));
        if (cached_muted) *cached_muted = want_mute;
    }
}

static struct pcm *open_local_pcm(unsigned int rate)
{
    struct pcm_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.channels = PCM_CHANNELS;
    cfg.rate = rate;
    cfg.period_size = rate / 50U;
    cfg.period_count = 6U; /* 120 ms buffer prevents underruns during volume/UI spikes. */
    cfg.format = PCM_FORMAT_S32_LE;
    /* Buffer one full period before DMA starts to avoid immediate underrun on start/seek. */
    cfg.start_threshold = cfg.period_size;

    struct pcm *pcm = pcm_open(DISC_HW_PCM_CARD, DISC_HW_PCM_DEVICE, PCM_OUT, &cfg);
    if (pcm && pcm_is_ready(pcm))
        return pcm;
    seek_log("pcm_open hw:%u,%u @ %u Hz failed: %s",
             DISC_HW_PCM_CARD, DISC_HW_PCM_DEVICE, rate,
             pcm ? pcm_get_error(pcm) : "oom");
    if (pcm)
        pcm_close(pcm);
    return NULL;
}

static void close_local_pcm(struct pcm **pcm_p)
{
    if (pcm_p && *pcm_p) {
        (void)pcm_stop(*pcm_p);
        pcm_close(*pcm_p);
        *pcm_p = NULL;
    }
}

static int write_local_pcm(struct pcm *pcm, const int32_t *frames, unsigned int count,
                           int *out_last_rc, int *out_last_errno);

static unsigned int ramp_len_for_rate(unsigned int rate)
{
    unsigned int n = rate / 125U; /* ~8 ms smooth ramp */
    if (n < 128U) n = 128U;
    if (n > BLOCK_FRAMES) n = BLOCK_FRAMES;
    return n;
}

static void soft_close_pcm(disc_hw_audio *audio, struct pcm **pcm_p,
                           unsigned int rate, int32_t last_l, int32_t last_r,
                           bool has_last)
{
    if (!pcm_p || !*pcm_p)
        return;
    /* Short linear ramp to zero + DAC mute eliminates clicks/pops on wired IEMs. */
    if (has_last && (last_l != 0 || last_r != 0)) {
        unsigned int n = ramp_len_for_rate(rate);
        int32_t ramp[BLOCK_FRAMES * PCM_CHANNELS];
        for (unsigned int i = 0; i < n; ++i) {
            float g = 1.0f - (float)(i + 1U) / (float)n;
            ramp[i * 2] = (int32_t)((float)last_l * g);
            ramp[i * 2 + 1] = (int32_t)((float)last_r * g);
        }
        (void)write_local_pcm(*pcm_p, ramp, n, NULL, NULL);
    }
    if (audio)
        (void)disc_hw_audio_set_mute(audio, 1);
    usleep(4000);
    close_local_pcm(pcm_p);
}

static void apply_fade_in(int32_t *samples, unsigned int frames,
                          unsigned int *fade_pos, unsigned int fade_total)
{
    if (!fade_pos || *fade_pos >= fade_total || fade_total == 0)
        return;
    for (unsigned int i = 0; i < frames && *fade_pos < fade_total; ++i) {
        float g = (float)(*fade_pos + 1U) / (float)fade_total;
        samples[i * 2] = (int32_t)((float)samples[i * 2] * g);
        samples[i * 2 + 1] = (int32_t)((float)samples[i * 2 + 1] * g);
        ++(*fade_pos);
    }
}

static int drain_local_pcm(struct pcm *pcm)
{
    if (!pcm)
        return 0;
    int rc;
    do {
        rc = ioctl(pcm_get_file_descriptor(pcm), SNDRV_PCM_IOCTL_DRAIN);
    } while (rc < 0 && errno == EINTR);
    if (rc < 0)
        perror("[audio] PCM drain");
    (void)pcm_stop(pcm);
    return rc < 0 ? -1 : 0;
}

static int write_local_pcm(struct pcm *pcm, const int32_t *frames, unsigned int count,
                           int *out_last_rc, int *out_last_errno)
{
    while (count > 0) {
        errno = 0;
        int written = pcm_writei(pcm, frames, count);
        int err = errno;
        if (out_last_rc)
            *out_last_rc = written;
        if (out_last_errno)
            *out_last_errno = err;
        if (written < 0) {
            seek_log("pcm_writei failed: %s (errno=%d)", pcm_get_error(pcm), err);
            return -1;
        }
        /* tinyalsa 1.1.1 returns 0 on the first blocking write when the whole chunk succeeded. */
        if (written == 0)
            return 0;
        if ((unsigned int)written > count)
            return -1;
        frames += (unsigned int)written * PCM_CHANNELS;
        count -= (unsigned int)written;
    }
    return 0;
}

static uint32_t mono_ms_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
}

static uint32_t normalize_duration_ms(int raw_dur, uint32_t hint_ms)
{
    if (hint_ms > 0)
        return hint_ms;
    if (raw_dur <= 0)
        return 0;
    if (raw_dur < 36000)
        return (uint32_t)raw_dur * 1000U;
    return (uint32_t)raw_dur;
}

static bool configure_dac_and_pcm(disc_hw_audio *audio, unsigned int rate,
                                  unsigned int volume, int balance, struct pcm **pcm_p)
{
    close_local_pcm(pcm_p);
    int rc = disc_hw_audio_set_rate(audio, rate);
    if (rc != 0) {
        seek_log("disc_hw_audio_set_rate(%u) failed: %s", rate, strerror(-rc));
        return false;
    }
    apply_dac_volume(audio, volume, balance, NULL, NULL, NULL);
    *pcm_p = open_local_pcm(rate);
    return *pcm_p != NULL;
}

static int open_track_stream(const decoder_api *dec, disc_hw_audio *audio,
                             const char *path, uint32_t hint_dur_ms,
                             uint32_t start_ms, unsigned int volume, int balance,
                             int *out_handle, unsigned int *out_rate,
                             struct pcm **out_pcm)
{
    if (*out_handle >= 0) {
        dec->close(*out_handle);
        *out_handle = -1;
    }
    close_local_pcm(out_pcm);

    if (dec->set_pic_skip)
        dec->set_pic_skip(0);

    struct MediaInfo *info = NULL;
    int info_rc = dec->info((char *)path, &info);
    int src_rate = (info_rc > 0 && info) ? info->sampleRate : 0;
    int channels = (info_rc > 0 && info) ? info->channels : 0;
    int raw_dur = (info_rc > 0 && info) ? info->duration : 0;
    free_media_info(info);

    if (src_rate <= 0 || (channels != 1 && channels != 2)) {
        seek_log("unsupported track info: path=%s rc=%d rate=%d ch=%d",
                 path, info_rc, src_rate, channels);
        return -EINVAL;
    }

    unsigned int target_rate = (unsigned int)src_rate;
    char *open_mode = NULL;
    if (!hw_rate_supported(target_rate)) {
        open_mode = "RESAMPLE48000";
        target_rate = 48000;
    }

    bool configured = configure_dac_and_pcm(audio, target_rate, volume, balance, out_pcm);
    if (!configured && target_rate != 48000) {
        seek_log("WARN: falling back to RESAMPLE48000 for %u Hz track", target_rate);
        open_mode = "RESAMPLE48000";
        target_rate = 48000;
        configured = configure_dac_and_pcm(audio, target_rate, volume, balance, out_pcm);
    }
    if (!configured)
        return -EIO;

    int handle = dec->open((char *)path, open_mode, NULL, 0);
    if (handle < 0) {
        seek_log("AudioCodecOpen failed: path=%s mode=%s rc=%d",
                 path, open_mode ? open_mode : "native", handle);
        close_local_pcm(out_pcm);
        return -EIO;
    }

    uint32_t dur_ms = normalize_duration_ms(raw_dur, hint_dur_ms);
    if (start_ms > 0 && dec->seek) {
        /* libfiio_decoder AudioCodecSeek took seconds->0:00 (rc=0); pass milliseconds. */
        double pos_arg = (double)start_ms;
        int src = dec->seek(handle, pos_arg);
        seek_log("INITIAL_SEEK handle=%d start_ms=%u dur_ms=%u arg_ms=%.1f rc=%d",
                 handle, start_ms, dur_ms, pos_arg, src);
    }

    *out_handle = handle;
    *out_rate = target_rate;
    atomic_store(&g_rate_hz, target_rate);
    atomic_store(&g_dur_ms, dur_ms);
    atomic_store(&g_pos_ms, start_ms);
    seek_log("OPEN path=%s handle=%d src_rate=%d ch=%d raw_dur=%d hint_dur_ms=%u norm_dur_ms=%u out_rate=%u mode=%s",
             path, handle, src_rate, channels, raw_dur, hint_dur_ms, dur_ms, target_rate,
             open_mode ? open_mode : "native");
    return 0;
}

static int preopen_next_stream(const decoder_api *dec, const char *path,
                               uint32_t hint_dur_ms, unsigned int current_out_rate,
                               int *out_handle, unsigned int *out_rate,
                               uint32_t *out_dur_ms)
{
    if (*out_handle >= 0) {
        dec->close(*out_handle);
        *out_handle = -1;
    }
    if (dec->set_pic_skip)
        dec->set_pic_skip(0);

    struct MediaInfo *info = NULL;
    int info_rc = dec->info((char *)path, &info);
    int src_rate = (info_rc > 0 && info) ? info->sampleRate : 0;
    int channels = (info_rc > 0 && info) ? info->channels : 0;
    int raw_dur = (info_rc > 0 && info) ? info->duration : 0;
    free_media_info(info);

    if (src_rate <= 0 || (channels != 1 && channels != 2)) {
        seek_log("GAPLESS_SKIP_INFO path=%s rc=%d rate=%d ch=%d",
                 path, info_rc, src_rate, channels);
        return -EINVAL;
    }

    unsigned int target_rate = (unsigned int)src_rate;
    char *open_mode = NULL;
    if (!hw_rate_supported(target_rate)) {
        open_mode = "RESAMPLE48000";
        target_rate = 48000;
    }

    if (target_rate != current_out_rate) {
        seek_log("GAPLESS_SKIP_RATE path=%s src_rate=%d target=%u cur=%u",
                 path, src_rate, target_rate, current_out_rate);
        return -EXDEV;
    }

    int h = dec->open((char *)path, open_mode, NULL, 0);
    if (h < 0) {
        seek_log("GAPLESS_PREOPEN_FAIL path=%s mode=%s rc=%d",
                 path, open_mode ? open_mode : "native", h);
        return -EIO;
    }

    *out_handle = h;
    *out_rate = target_rate;
    *out_dur_ms = normalize_duration_ms(raw_dur, hint_dur_ms);
    seek_log("GAPLESS_PREOPEN path=%s handle=%d rate=%u dur_ms=%u",
             path, h, target_rate, *out_dur_ms);
    return 0;
}

static int rate_bucket_index(unsigned int rate)
{
    static const unsigned int tbl[8] = {
        44100, 48000, 88200, 96000, 176400, 192000, 352800, 384000
    };
    for (int i = 0; i < 8; ++i) {
        if (tbl[i] == rate)
            return i;
    }
    return -1;
}

static bool check_rate_eq_budget(unsigned int rate, bool tested[8], bool bypassed[8])
{
    int idx = rate_bucket_index(rate);
    if (idx < 0) {
        atomic_store(&g_eq_bypassed_cur, false);
        atomic_store(&g_eq_bypassed_rate, 0);
        return false;
    }
    if (!tested[idx]) {
        tested[idx] = true;
        double used_us = eq_bench_us_per_block(rate, BLOCK_FRAMES, 24);
        double budget_us = ((double)BLOCK_FRAMES * 1e6) / (double)rate;
        double pct = budget_us > 0.0 ? (used_us / budget_us) * 100.0 : 100.0;
        /* Keep >=50% headroom for decoder + LVGL + kernel; bypass EQ cleanly if too slow. */
        bypassed[idx] = (pct > 50.0);
        seek_log("EQ_BENCH rate=%u us_per_512f=%.1f budget_us=%.1f cpu_pct=%.2f%% bypassed=%d",
                 rate, used_us, budget_us, pct, bypassed[idx] ? 1 : 0);
    }
    atomic_store(&g_eq_bypassed_cur, bypassed[idx]);
    atomic_store(&g_eq_bypassed_rate, bypassed[idx] ? rate : 0);
    return bypassed[idx];
}

static void *audio_worker_main(void *arg)
{
    (void)arg;
    decoder_api dec;
    memset(&dec, 0, sizeof(dec));
    disc_hw_audio *audio = NULL;
    struct pcm *pcm = NULL;
    int handle = -1;
    int next_handle = -1;
    unsigned int next_rate = 0;
    uint32_t next_dur_ms = 0;
    char next_want_path[SPOTIPLAY_MAX_PATH * 2];
    uint32_t next_want_dur = 0;
    uint32_t next_loaded_seq = 0;
    bool next_open_failed = false;
    unsigned int out_rate = 48000;
    unsigned int cur_volume = atomic_load(&g_volume);
    int cur_balance = 0;
    unsigned int cur_att_l = 999U;
    unsigned int cur_att_r = 999U;
    int cur_muted = -1;
    unsigned int cur_filter = 0;
    bool cur_dre = false;
    int16_t cur_eq_gains[SP_EQ_BANDS] = { 0 };
    bool cur_eq_enabled = false;
    sp_eq_engine eq;
    bool eq_rate_tested[8] = { false };
    bool eq_rate_bypassed[8] = { false };
    bool cur_eq_rate_bypassed = false;
    eq_engine_init(&eq);
    uint64_t frames_written = 0;
    uint32_t seek_base_ms = 0;
    bool playing = false;
    bool wrote_audio = false;
    bool loaded_lazy = false;
    bool log_next_read = false;
    unsigned int post_seek_zeros = 0;
    uint32_t pace_win_start_ms = 0;
    uint64_t pace_win_frames = 0;
    int pace_first_rc = -999;
    int32_t last_l = 0, last_r = 0;
    bool has_last_sample = false;
    unsigned int fade_in_pos = 0;
    unsigned int fade_in_total = 0;
    char active_path[SPOTIPLAY_MAX_PATH * 2];
    uint32_t active_hint_dur_ms = 0;
    unsigned int empty_reads = 0;
    int32_t samples[BLOCK_FRAMES * PCM_CHANNELS];

    active_path[0] = '\0';
    next_want_path[0] = '\0';

    if (!load_decoder(&dec)) {
        atomic_store(&g_error_code, -ENOENT);
        atomic_store(&g_state, SP_AUDIO_ERROR);
    } else {
        dec.init();
    }

    int open_rc = disc_hw_audio_open(&audio, 48000);
    if (open_rc != 0) {
        seek_log("disc_hw_audio_open failed: %s", strerror(-open_rc));
        atomic_store(&g_error_code, open_rc);
        atomic_store(&g_state, SP_AUDIO_ERROR);
        audio = NULL;
    } else {
        pthread_mutex_lock(&g_lock);
        cur_filter = g_pending_filter;
        cur_dre = g_pending_dre;
        cur_balance = g_pending_balance;
        pthread_mutex_unlock(&g_lock);
        (void)disc_hw_audio_set_filter(audio, (disc_hw_dac_filter)cur_filter);
        (void)disc_hw_audio_set_dre(audio, cur_dre ? 1 : 0);
        apply_dac_volume(audio, cur_volume, cur_balance, &cur_att_l, &cur_att_r, &cur_muted);
    }

    for (;;) {
        unsigned int cmds = 0;
        char load_path[SPOTIPLAY_MAX_PATH * 2];
        uint32_t load_start_ms = 0;
        uint32_t load_hint_dur = 0;
        bool load_auto_play = false;
        uint32_t seek_ms = 0;
        unsigned int new_vol = cur_volume;
        int new_balance = cur_balance;
        unsigned int new_filter = cur_filter;
        bool new_dre = cur_dre;
        int16_t new_eq_gains[SP_EQ_BANDS];
        bool new_eq_enabled = cur_eq_enabled;
        char probe_path[SPOTIPLAY_MAX_PATH * 2];
        probe_path[0] = '\0';

        pthread_mutex_lock(&g_lock);
        while (g_pending_cmds == 0 && !playing)
            pthread_cond_wait(&g_cond, &g_lock);
        cmds = g_pending_cmds;
        g_pending_cmds = 0;
        if (cmds & CMD_PROBE)
            memcpy(probe_path, g_probe_req_path, sizeof(probe_path));
        if (cmds & CMD_LOAD) {
            memcpy(load_path, g_pending_path, sizeof(load_path));
            load_start_ms = g_pending_start_ms;
            load_hint_dur = g_pending_hint_dur_ms;
            load_auto_play = g_pending_auto_play;
        }
        if (cmds & CMD_SEEK)
            seek_ms = g_pending_seek_ms;
        if (cmds & CMD_VOLUME)
            new_vol = g_pending_volume;
        if (cmds & CMD_BALANCE)
            new_balance = g_pending_balance;
        if (cmds & CMD_SET_FILTER)
            new_filter = g_pending_filter;
        if (cmds & CMD_SET_DRE)
            new_dre = g_pending_dre;
        if (cmds & CMD_SET_EQ) {
            memcpy(new_eq_gains, g_pending_eq_gains, sizeof(new_eq_gains));
            new_eq_enabled = g_pending_eq_enabled;
        }
        pthread_mutex_unlock(&g_lock);

        if (cmds & CMD_QUIT)
            break;

        if (cmds & CMD_PROBE) {
            bool ok = false;
            char ptitle[SPOTIPLAY_MAX_TEXT] = { 0 };
            char partist[SPOTIPLAY_MAX_TEXT] = { 0 };
            char palbum[SPOTIPLAY_MAX_TEXT] = { 0 };
            uint32_t pdur = 0, prate = 0;
            if (dec.library && dec.info && probe_path[0]) {
                if (dec.set_pic_skip)
                    dec.set_pic_skip(0);
                struct MediaInfo *info = NULL;
                int irc = dec.info(probe_path, &info);
                if (irc > 0 && info) {
                    ok = true;
                    copy_probe_str(ptitle, sizeof(ptitle), info->title);
                    copy_probe_str(partist, sizeof(partist), info->artist);
                    copy_probe_str(palbum, sizeof(palbum), info->album);
                    pdur = normalize_duration_ms(info->duration, 0);
                    if (info->sampleRate > 0)
                        prate = (uint32_t)info->sampleRate;
                }
                free_media_info(info);
            }
            pthread_mutex_lock(&g_lock);
            g_probe_ok = ok;
            copy_probe_str(g_probe_title, sizeof(g_probe_title), ptitle);
            copy_probe_str(g_probe_artist, sizeof(g_probe_artist), partist);
            copy_probe_str(g_probe_album, sizeof(g_probe_album), palbum);
            g_probe_dur_ms = pdur;
            g_probe_rate_hz = prate;
            g_probe_done = true;
            pthread_cond_signal(&g_probe_cond);
            pthread_mutex_unlock(&g_lock);
        }

        if (cmds & (CMD_VOLUME | CMD_BALANCE)) {
            if (cmds & CMD_VOLUME) {
                cur_volume = new_vol;
                atomic_store(&g_volume, cur_volume);
            }
            if (cmds & CMD_BALANCE)
                cur_balance = new_balance;
            apply_dac_volume(audio, cur_volume, cur_balance, &cur_att_l, &cur_att_r, &cur_muted);
        }

        if (cmds & CMD_SET_DRE) {
            cur_dre = new_dre;
            if (audio) {
                int rc = disc_hw_audio_set_dre(audio, cur_dre ? 1 : 0);
                if (rc != 0)
                    seek_log("set_dre(%d) failed: %s", cur_dre ? 1 : 0, strerror(-rc));
                else
                    seek_log("SET_DRE %d", cur_dre ? 1 : 0);
            }
        }

        if (cmds & CMD_SET_EQ) {
            memcpy(cur_eq_gains, new_eq_gains, sizeof(cur_eq_gains));
            cur_eq_enabled = new_eq_enabled;
            eq_engine_configure(&eq, out_rate, cur_eq_gains,
                                cur_eq_enabled && !cur_eq_rate_bypassed);
        }

        if (cmds & CMD_SET_FILTER) {
            cur_filter = new_filter < SP_EQ_FILTER_COUNT ? new_filter : 0;
            if (audio) {
                /* SDK rule: DAC filter reconfigures audio path, so switch ONLY while PCM is closed. */
                bool was_playing = playing;
                if (was_playing) {
                    soft_close_pcm(audio, &pcm, out_rate, last_l, last_r, has_last_sample);
                    cur_muted = 1;
                }
                int rc = disc_hw_audio_set_filter(audio, (disc_hw_dac_filter)cur_filter);
                if (rc != 0)
                    seek_log("set_filter(%u) failed: %s", cur_filter, strerror(-rc));
                else
                    seek_log("SET_FILTER %u (%s) [PCM closed]", cur_filter, eq_filter_label(cur_filter));
                cur_att_l = 999U;
                cur_att_r = 999U;
                cur_muted = -1;
                apply_dac_volume(audio, cur_volume, cur_balance, &cur_att_l, &cur_att_r, &cur_muted);
                if (was_playing) {
                    pcm = open_local_pcm(out_rate);
                    if (pcm) {
                        has_last_sample = false;
                        fade_in_pos = 0;
                        fade_in_total = ramp_len_for_rate(out_rate);
                    } else {
                        playing = false;
                        atomic_store(&g_error_code, -EIO);
                        atomic_store(&g_state, SP_AUDIO_ERROR);
                    }
                }
            }
        }

        if (cmds & CMD_STOP) {
            playing = false;
            loaded_lazy = false;
            soft_close_pcm(audio, &pcm, out_rate, last_l, last_r, has_last_sample);
            cur_muted = 1;
            has_last_sample = false;
            if (next_handle >= 0) {
                dec.close(next_handle);
                next_handle = -1;
            }
            next_loaded_seq = 0;
            next_want_path[0] = '\0';
            next_open_failed = false;
            if (handle >= 0) {
                dec.close(handle);
                handle = -1;
            }
            frames_written = 0;
            seek_base_ms = 0;
            atomic_store(&g_pos_ms, 0);
            atomic_store(&g_state, SP_AUDIO_STOPPED);
        }

        if (cmds & CMD_LOAD) {
            playing = false;
            soft_close_pcm(audio, &pcm, out_rate, last_l, last_r, has_last_sample);
            cur_muted = 1;
            has_last_sample = false;
            if (next_handle >= 0) {
                dec.close(next_handle);
                next_handle = -1;
            }
            next_loaded_seq = 0;
            next_want_path[0] = '\0';
            next_open_failed = false;
            if (handle >= 0) {
                dec.close(handle);
                handle = -1;
            }
            memcpy(active_path, load_path, sizeof(active_path));
            active_hint_dur_ms = load_hint_dur;
            frames_written = 0;
            seek_base_ms = load_start_ms;
            wrote_audio = false;
            empty_reads = 0;
            log_next_read = false;
            post_seek_zeros = 0;
            pace_win_frames = 0;
            pace_first_rc = -999;
            atomic_store(&g_error_code, 0);
            atomic_store(&g_dur_ms, load_hint_dur);
            atomic_store(&g_pos_ms, load_start_ms);

            if (!load_auto_play) {
                loaded_lazy = true;
                atomic_store(&g_state, SP_AUDIO_PAUSED);
            } else if (!audio || !dec.library) {
                loaded_lazy = false;
                atomic_store(&g_error_code, -ENODEV);
                atomic_store(&g_state, SP_AUDIO_ERROR);
            } else {
                loaded_lazy = false;
                atomic_store(&g_state, SP_AUDIO_LOADING);
                int rc = open_track_stream(&dec, audio, active_path, active_hint_dur_ms,
                                           load_start_ms, cur_volume, cur_balance, &handle, &out_rate, &pcm);
                cur_att_l = 999U; cur_att_r = 999U; cur_muted = -1;
                if (rc == 0) {
                    apply_dac_volume(audio, cur_volume, cur_balance, &cur_att_l, &cur_att_r, &cur_muted);
                    cur_eq_rate_bypassed = check_rate_eq_budget(out_rate, eq_rate_tested, eq_rate_bypassed);
                    eq_engine_configure(&eq, out_rate, cur_eq_gains,
                                        cur_eq_enabled && !cur_eq_rate_bypassed);
                    fade_in_pos = 0;
                    fade_in_total = ramp_len_for_rate(out_rate);
                    playing = true;
                    atomic_store(&g_state, SP_AUDIO_PLAYING);
                } else {
                    atomic_store(&g_error_code, rc);
                    atomic_store(&g_state, SP_AUDIO_ERROR);
                }
            }
        }

        if ((cmds & CMD_PAUSE) && playing) {
            playing = false;
            soft_close_pcm(audio, &pcm, out_rate, last_l, last_r, has_last_sample);
            cur_muted = 1;
            has_last_sample = false;
            atomic_store(&g_state, SP_AUDIO_PAUSED);
        }

        if (cmds & CMD_PLAY) {
            if (!audio || !dec.library) {
                atomic_store(&g_error_code, -ENODEV);
                atomic_store(&g_state, SP_AUDIO_ERROR);
            } else if (loaded_lazy && active_path[0]) {
                loaded_lazy = false;
                atomic_store(&g_state, SP_AUDIO_LOADING);
                int rc = open_track_stream(&dec, audio, active_path, active_hint_dur_ms,
                                           seek_base_ms, cur_volume, cur_balance, &handle, &out_rate, &pcm);
                cur_att_l = 999U; cur_att_r = 999U; cur_muted = -1;
                if (rc == 0) {
                    apply_dac_volume(audio, cur_volume, cur_balance, &cur_att_l, &cur_att_r, &cur_muted);
                    cur_eq_rate_bypassed = check_rate_eq_budget(out_rate, eq_rate_tested, eq_rate_bypassed);
                    eq_engine_configure(&eq, out_rate, cur_eq_gains,
                                        cur_eq_enabled && !cur_eq_rate_bypassed);
                    frames_written = 0;
                    wrote_audio = false;
                    empty_reads = 0;
                    fade_in_pos = 0;
                    fade_in_total = ramp_len_for_rate(out_rate);
                    playing = true;
                    atomic_store(&g_state, SP_AUDIO_PLAYING);
                } else {
                    atomic_store(&g_error_code, rc);
                    atomic_store(&g_state, SP_AUDIO_ERROR);
                }
            } else if (handle >= 0 && !playing) {
                pcm = open_local_pcm(out_rate);
                if (pcm) {
                    cur_att_l = 999U; cur_att_r = 999U; cur_muted = -1;
                    apply_dac_volume(audio, cur_volume, cur_balance, &cur_att_l, &cur_att_r, &cur_muted);
                    has_last_sample = false;
                    fade_in_pos = 0;
                    fade_in_total = ramp_len_for_rate(out_rate);
                    playing = true;
                    atomic_store(&g_state, SP_AUDIO_PLAYING);
                } else {
                    atomic_store(&g_error_code, -EIO);
                    atomic_store(&g_state, SP_AUDIO_ERROR);
                }
            } else if (handle < 0 && active_path[0]) {
                atomic_store(&g_state, SP_AUDIO_LOADING);
                int rc = open_track_stream(&dec, audio, active_path, active_hint_dur_ms,
                                           seek_base_ms, cur_volume, cur_balance, &handle, &out_rate, &pcm);
                cur_att_l = 999U; cur_att_r = 999U; cur_muted = -1;
                if (rc == 0) {
                    apply_dac_volume(audio, cur_volume, cur_balance, &cur_att_l, &cur_att_r, &cur_muted);
                    cur_eq_rate_bypassed = check_rate_eq_budget(out_rate, eq_rate_tested, eq_rate_bypassed);
                    eq_engine_configure(&eq, out_rate, cur_eq_gains,
                                        cur_eq_enabled && !cur_eq_rate_bypassed);
                    frames_written = 0;
                    wrote_audio = false;
                    empty_reads = 0;
                    fade_in_pos = 0;
                    fade_in_total = ramp_len_for_rate(out_rate);
                    playing = true;
                    atomic_store(&g_state, SP_AUDIO_PLAYING);
                } else {
                    atomic_store(&g_error_code, rc);
                    atomic_store(&g_state, SP_AUDIO_ERROR);
                }
            }
        }

        if (cmds & CMD_SEEK) {
            uint32_t dur = atomic_load(&g_dur_ms);
            uint32_t prev_pos = atomic_load(&g_pos_ms);
            seek_base_ms = seek_ms;
            frames_written = 0;
            atomic_store(&g_pos_ms, seek_ms);
            if (handle >= 0 && dec.seek) {
                bool was_playing = playing;
                if (was_playing) {
                    soft_close_pcm(audio, &pcm, out_rate, last_l, last_r, has_last_sample);
                    cur_muted = 1;
                }
                /* Previous log showed seconds (e.g. 42.055) restarted at 0:00 with rc=0; try ms. */
                double pos_arg = (double)seek_ms;
                int src = dec.seek(handle, pos_arg);
                seek_log("SEEK path=%s handle=%d prev_pos_ms=%u target_ms=%u dur_ms=%u arg_ms=%.1f rc=%d was_playing=%d",
                         active_path, handle, prev_pos, seek_ms, dur, pos_arg, src, was_playing ? 1 : 0);
                empty_reads = 0;
                log_next_read = true;
                post_seek_zeros = 0;
                pace_win_frames = 0;
                pace_first_rc = -999;
                if (was_playing) {
                    pcm = open_local_pcm(out_rate);
                    if (pcm) {
                        cur_att_l = 999U; cur_att_r = 999U; cur_muted = -1;
                        apply_dac_volume(audio, cur_volume, cur_balance, &cur_att_l, &cur_att_r, &cur_muted);
                        has_last_sample = false;
                        fade_in_pos = 0;
                        fade_in_total = ramp_len_for_rate(out_rate);
                    } else {
                        playing = false;
                        atomic_store(&g_error_code, -EIO);
                        atomic_store(&g_state, SP_AUDIO_ERROR);
                    }
                }
            } else {
                seek_log("SEEK_DEFERRED path=%s handle=%d target_ms=%u dur_ms=%u (lazy/closed)",
                         active_path, handle, seek_ms, dur);
            }
        }

        if (!playing || handle < 0 || !pcm)
            continue;

        /* Refresh gapless lookahead target if queue/shuffle/repeat changed. */
        pthread_mutex_lock(&g_lock);
        if (g_next_seq != next_loaded_seq) {
            next_loaded_seq = g_next_seq;
            memcpy(next_want_path, g_next_path, sizeof(next_want_path));
            next_want_dur = g_next_hint_dur_ms;
            next_open_failed = false;
            pthread_mutex_unlock(&g_lock);
            if (next_handle >= 0) {
                dec.close(next_handle);
                next_handle = -1;
            }
        } else {
            pthread_mutex_unlock(&g_lock);
        }

        /* Pre-open next track ~3.5s before EOF (same sample rate only, zero DAC/PCM touch). */
        if (!next_open_failed && next_handle < 0 && next_want_path[0] != '\0') {
            uint32_t cur_pos = atomic_load(&g_pos_ms);
            uint32_t cur_dur = atomic_load(&g_dur_ms);
            if (cur_dur > 5000U && cur_pos + 3500U >= cur_dur) {
                if (preopen_next_stream(&dec, next_want_path, next_want_dur, out_rate,
                                        &next_handle, &next_rate, &next_dur_ms) != 0) {
                    next_open_failed = true;
                }
            }
        }

        int bytes = dec.read(handle, (char *)samples, (int)sizeof(samples));
        if (log_next_read) {
            if (bytes == 0) {
                ++post_seek_zeros;
            } else {
                log_next_read = false;
                seek_log("POST_SEEK_DATA handle=%d bytes=%d empty_before=%u pos_ms=%u",
                         handle, bytes, post_seek_zeros, atomic_load(&g_pos_ms));
            }
        }
        if (bytes == 0 && ++empty_reads <= 20) {
            usleep(5000);
            continue;
        }
        if (bytes == DECODE_EOF && wrote_audio) {
            uint32_t cur_pos = atomic_load(&g_pos_ms);
            uint32_t cur_dur = atomic_load(&g_dur_ms);
            bool file_gone = (active_path[0] && access(active_path, R_OK) != 0);
            bool premature_eof = (cur_dur > 10000U &&
                                  (uint64_t)cur_pos * 100ULL < (uint64_t)cur_dur * 85ULL);
            if (file_gone || premature_eof) {
                /* Mid-song SD card pull or truncated file: report error, NEVER normal EOF. */
                always_log("MID_EOF_ERROR path=%s pos_ms=%u dur_ms=%u gone=%d",
                           active_path, cur_pos, cur_dur, file_gone ? 1 : 0);
                soft_close_pcm(audio, &pcm, out_rate, last_l, last_r, has_last_sample);
                has_last_sample = false;
                if (next_handle >= 0) {
                    dec.close(next_handle);
                    next_handle = -1;
                }
                next_want_path[0] = '\0';
                next_open_failed = false;
                dec.close(handle);
                handle = -1;
                playing = false;
                atomic_store(&g_error_code, -EIO);
                atomic_store(&g_state, SP_AUDIO_ERROR);
                continue;
            }

            bool can_swap = false;
            uint32_t cseq = 0;
            pthread_mutex_lock(&g_lock);
            if (next_handle >= 0 && next_loaded_seq == g_next_seq && next_rate == out_rate &&
                !(g_pending_cmds & (CMD_LOAD | CMD_STOP | CMD_PAUSE | CMD_QUIT))) {
                can_swap = true;
                cseq = next_loaded_seq;
                g_gapless_committed_seq = cseq;
                ++g_gapless_seq;
            }
            pthread_mutex_unlock(&g_lock);

            if (can_swap) {
                /* Same-rate gapless handoff: keep PCM open & running with zero drain/reopen. */
                dec.close(handle);
                handle = next_handle;
                next_handle = -1;
                memcpy(active_path, next_want_path, sizeof(active_path));
                active_hint_dur_ms = next_dur_ms;
                next_want_path[0] = '\0';
                next_open_failed = false;
                frames_written = 0;
                seek_base_ms = 0;
                wrote_audio = false;
                empty_reads = 0;
                log_next_read = false;
                atomic_store(&g_dur_ms, next_dur_ms);
                atomic_store(&g_pos_ms, 0);
                seek_log("GAPLESS_SWAP path=%s rate=%u handle=%d seq=%u",
                         active_path, out_rate, handle, cseq);
                continue;
            }

            drain_local_pcm(pcm);
            close_local_pcm(&pcm);
            if (next_handle >= 0) {
                dec.close(next_handle);
                next_handle = -1;
            }
            next_want_path[0] = '\0';
            next_open_failed = false;
            dec.close(handle);
            handle = -1;
            playing = false;
            seek_base_ms = 0;
            frames_written = 0;
            atomic_store(&g_state, SP_AUDIO_STOPPED);
            atomic_fetch_add(&g_finished_seq, 1U);
            continue;
        }
        const int frame_bytes = (int)(PCM_CHANNELS * sizeof(samples[0]));
        if (bytes <= 0 || bytes > (int)sizeof(samples) || bytes % frame_bytes != 0) {
            seek_log("decode error bytes=%d", bytes);
            close_local_pcm(&pcm);
            dec.close(handle);
            handle = -1;
            playing = false;
            atomic_store(&g_error_code, -EIO);
            atomic_store(&g_state, SP_AUDIO_ERROR);
            continue;
        }

        unsigned int frames = (unsigned int)(bytes / frame_bytes);
        if (eq.enabled && !cur_eq_rate_bypassed)
            eq_process_s32(&eq, samples, frames);
        apply_fade_in(samples, frames, &fade_in_pos, fade_in_total);
        if (frames > 0) {
            last_l = samples[(frames - 1U) * 2U];
            last_r = samples[(frames - 1U) * 2U + 1U];
            has_last_sample = true;
        }
        int last_pcm_rc = -999;
        int last_pcm_errno = 0;
        if (write_local_pcm(pcm, samples, frames, &last_pcm_rc, &last_pcm_errno) != 0) {
            soft_close_pcm(audio, &pcm, out_rate, last_l, last_r, has_last_sample);
            has_last_sample = false;
            dec.close(handle);
            handle = -1;
            playing = false;
            atomic_store(&g_error_code, -EIO);
            atomic_store(&g_state, SP_AUDIO_ERROR);
            continue;
        }

        if (pace_win_frames == 0) {
            pace_win_start_ms = mono_ms_now();
            pace_first_rc = last_pcm_rc;
        }
        pace_win_frames += frames;
        if (pace_win_frames >= (uint64_t)(out_rate ? out_rate : 48000U)) {
            uint32_t elapsed = mono_ms_now() - pace_win_start_ms;
            if (elapsed < 400U) {
                /* Guard against ALSA/tinyalsa returning 0 without DMA blocking (seen as 6-20x FF). */
                always_log("PCM_FAST path=%s elapsed_ms=%u frames=%llu first_rc=%d last_rc=%d errno=%d err=%s rate=%u",
                           active_path, elapsed, (unsigned long long)pace_win_frames,
                           pace_first_rc, last_pcm_rc, last_pcm_errno,
                           pcm_get_error(pcm), out_rate);
                close_local_pcm(&pcm);
                usleep(10000);
                pcm = open_local_pcm(out_rate);
                if (!pcm) {
                    dec.close(handle);
                    handle = -1;
                    playing = false;
                    atomic_store(&g_error_code, -EIO);
                    atomic_store(&g_state, SP_AUDIO_ERROR);
                    continue;
                }
            }
            pace_win_frames = 0;
        }

        wrote_audio = true;
        empty_reads = 0;
        frames_written += frames;
        uint32_t pos = seek_base_ms + (uint32_t)((frames_written * 1000ULL) / (out_rate ? out_rate : 48000U));
        uint32_t dur = atomic_load(&g_dur_ms);
        if (dur > 0 && pos > dur)
            pos = dur;
        atomic_store(&g_pos_ms, pos);
    }

    /* CRITICAL hardware lifecycle invariant: fade/mute & close PCM BEFORE releasing the DAC. */
    soft_close_pcm(audio, &pcm, out_rate, last_l, last_r, has_last_sample);
    if (audio)
        (void)disc_hw_audio_set_mute(audio, 1);
    if (next_handle >= 0)
        dec.close(next_handle);
    if (handle >= 0)
        dec.close(handle);
    if (dec.library) {
        dec.shutdown();
        dlclose(dec.library);
    }
    if (audio)
        disc_hw_audio_close(audio);
    pthread_mutex_lock(&g_lock);
    g_probe_ok = false;
    g_probe_done = true;
    pthread_cond_signal(&g_probe_cond);
    pthread_mutex_unlock(&g_lock);
    atomic_store(&g_state, SP_AUDIO_STOPPED);
    return NULL;
}

int platform_audio_init(unsigned int initial_volume)
{
    if (g_worker_started)
        return 0;
    if (initial_volume > 100U)
        initial_volume = 100U;
    atomic_store(&g_volume, initial_volume);
    atomic_store(&g_state, SP_AUDIO_STOPPED);
    atomic_store(&g_pos_ms, 0);
    atomic_store(&g_dur_ms, 0);
    atomic_store(&g_rate_hz, 48000);
    atomic_store(&g_error_code, 0);
    atomic_store(&g_finished_seq, 0);

    pthread_mutex_lock(&g_lock);
    g_pending_cmds = 0;
    g_pending_volume = initial_volume;
    g_next_path[0] = '\0';
    g_next_hint_dur_ms = 0;
    g_next_seq = 0;
    g_gapless_seq = 0;
    g_gapless_committed_seq = 0;
    pthread_mutex_unlock(&g_lock);

    int rc = pthread_create(&g_worker, NULL, audio_worker_main, NULL);
    if (rc != 0)
        return -rc;
    g_worker_started = true;
    return 0;
}

void platform_audio_shutdown(void)
{
    if (!g_worker_started)
        return;
    pthread_mutex_lock(&g_lock);
    g_pending_cmds |= CMD_QUIT;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
    pthread_join(g_worker, NULL);
    g_worker_started = false;
}

int platform_audio_load(const char *abs_path, uint32_t start_ms,
                        uint32_t hint_duration_ms, bool auto_play)
{
    if (!abs_path || !abs_path[0])
        return -EINVAL;
    pthread_mutex_lock(&g_lock);
    snprintf(g_pending_path, sizeof(g_pending_path), "%s", abs_path);
    g_pending_start_ms = start_ms;
    g_pending_hint_dur_ms = hint_duration_ms;
    g_pending_auto_play = auto_play;
    g_pending_cmds = (g_pending_cmds & (CMD_VOLUME | CMD_BALANCE | CMD_QUIT | CMD_PROBE)) | CMD_LOAD;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int platform_audio_play(void)
{
    pthread_mutex_lock(&g_lock);
    g_pending_cmds = (g_pending_cmds & ~CMD_PAUSE) | CMD_PLAY;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int platform_audio_pause(void)
{
    pthread_mutex_lock(&g_lock);
    g_pending_cmds = (g_pending_cmds & ~CMD_PLAY) | CMD_PAUSE;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int platform_audio_stop(void)
{
    pthread_mutex_lock(&g_lock);
    g_pending_cmds = (g_pending_cmds & (CMD_VOLUME | CMD_BALANCE | CMD_QUIT | CMD_PROBE)) | CMD_STOP;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int platform_audio_seek(uint32_t position_ms)
{
    pthread_mutex_lock(&g_lock);
    g_pending_seek_ms = position_ms;
    g_pending_cmds |= CMD_SEEK;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
    return 0;
}

int platform_audio_set_volume(unsigned int percent)
{
    if (percent > 100U)
        percent = 100U;
    pthread_mutex_lock(&g_lock);
    g_pending_volume = percent;
    g_pending_cmds |= CMD_VOLUME;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
    atomic_store(&g_volume, percent);
    return 0;
}

void platform_audio_set_balance(int balance)
{
    if (balance < -10) balance = -10;
    if (balance > 10)  balance = 10;
    pthread_mutex_lock(&g_lock);
    g_pending_balance = balance;
    g_pending_cmds |= CMD_BALANCE;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
}

void platform_audio_get_snapshot(sp_audio_snapshot *out, uint32_t *out_finished_seq)
{
    if (out) {
        out->state = (sp_audio_state)atomic_load(&g_state);
        out->position_ms = atomic_load(&g_pos_ms);
        out->duration_ms = atomic_load(&g_dur_ms);
        out->sample_rate = atomic_load(&g_rate_hz);
        out->volume = atomic_load(&g_volume);
        out->error_code = atomic_load(&g_error_code);
    }
    if (out_finished_seq)
        *out_finished_seq = atomic_load(&g_finished_seq);
}

void platform_audio_set_filter(unsigned int filter_idx)
{
    if (filter_idx >= SP_EQ_FILTER_COUNT)
        filter_idx = 0;
    pthread_mutex_lock(&g_lock);
    g_pending_filter = filter_idx;
    g_pending_cmds |= CMD_SET_FILTER;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
}

void platform_audio_set_dre(bool enabled)
{
    pthread_mutex_lock(&g_lock);
    g_pending_dre = enabled;
    g_pending_cmds |= CMD_SET_DRE;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
}

void platform_audio_set_eq(const int16_t gains_tenth_db[10], bool enabled)
{
    pthread_mutex_lock(&g_lock);
    if (gains_tenth_db)
        memcpy(g_pending_eq_gains, gains_tenth_db, sizeof(g_pending_eq_gains));
    else
        memset(g_pending_eq_gains, 0, sizeof(g_pending_eq_gains));
    g_pending_eq_enabled = enabled;
    g_pending_cmds |= CMD_SET_EQ;
    pthread_cond_signal(&g_cond);
    pthread_mutex_unlock(&g_lock);
}

bool platform_audio_is_eq_bypassed(unsigned int *out_rate_hz)
{
    bool b = atomic_load(&g_eq_bypassed_cur);
    if (out_rate_hz)
        *out_rate_hz = b ? atomic_load(&g_eq_bypassed_rate) : 0;
    return b;
}

uint32_t platform_audio_set_next(const char *abs_path, uint32_t hint_duration_ms)
{
    pthread_mutex_lock(&g_lock);
    if (abs_path && abs_path[0]) {
        snprintf(g_next_path, sizeof(g_next_path), "%s", abs_path);
        g_next_hint_dur_ms = hint_duration_ms;
    } else {
        g_next_path[0] = '\0';
        g_next_hint_dur_ms = 0;
    }
    uint32_t seq = ++g_next_seq;
    pthread_mutex_unlock(&g_lock);
    return seq;
}

void platform_audio_get_gapless_info(uint32_t *out_gapless_seq, uint32_t *out_committed_seq)
{
    pthread_mutex_lock(&g_lock);
    if (out_gapless_seq)
        *out_gapless_seq = g_gapless_seq;
    if (out_committed_seq)
        *out_committed_seq = g_gapless_committed_seq;
    pthread_mutex_unlock(&g_lock);
}

bool platform_audio_probe_tags(const char *abs_path,
                               char *title, size_t tsz,
                               char *artist, size_t asz,
                               char *album, size_t alsz,
                               uint32_t *out_dur_ms, uint32_t *out_rate_hz)
{
    if (!abs_path || !abs_path[0])
        return false;
    pthread_mutex_lock(&g_lock);
    if (!g_worker_started) {
        pthread_mutex_unlock(&g_lock);
        return false;
    }
    copy_probe_str(g_probe_req_path, sizeof(g_probe_req_path), abs_path);
    g_probe_done = false;
    g_probe_ok = false;
    g_pending_cmds |= CMD_PROBE;
    pthread_cond_signal(&g_cond);

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 2;
    while (!g_probe_done) {
        if (pthread_cond_timedwait(&g_probe_cond, &g_lock, &ts) == ETIMEDOUT) {
            g_pending_cmds &= ~CMD_PROBE;
            pthread_mutex_unlock(&g_lock);
            return false;
        }
    }

    bool ok = g_probe_ok;
    if (ok) {
        copy_probe_str(title, tsz, g_probe_title);
        copy_probe_str(artist, asz, g_probe_artist);
        copy_probe_str(album, alsz, g_probe_album);
        if (out_dur_ms)
            *out_dur_ms = g_probe_dur_ms;
        if (out_rate_hz)
            *out_rate_hz = g_probe_rate_hz;
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}
