#include "core/library.h"
#include "platform/img_cache.h"
#include "platform/platform.h"
#include "ui.h"

#include "lvgl/lvgl.h"

#include <getopt.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_MUSIC_DIR "/tmp/sdcard/Music"

static volatile sig_atomic_t g_signal_exit;

static void on_signal(int sig)
{
    (void)sig;
    g_signal_exit = 1;
}

static uint32_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL);
}

static void resolve_default_data_dir(char *out, size_t out_size)
{
    char exe[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) {
        exe[n] = '\0';
        char *slash = strrchr(exe, '/');
        if (slash) {
            size_t dir_len = (size_t)(slash - exe);
            if (dir_len + 6 <= out_size) {
                memcpy(out, exe, dir_len);
                memcpy(out + dir_len, "/data", 6);
                return;
            }
        }
    }
    snprintf(out, out_size, "./data");
}

static void usage(FILE *fp)
{
    fputs("Usage: BitPlay [--music-dir DIR] [--data-dir DIR] [--touch /dev/input/eventN]\n", fp);
}

int main(int argc, char **argv)
{
    static const struct option opts[] = {
        { "music-dir", required_argument, NULL, 'm' },
        { "data-dir",  required_argument, NULL, 'd' },
        { "touch",     required_argument, NULL, 't' },
        { "help",      no_argument,       NULL, 'h' },
        { 0 }
    };

    const char *music_dir = DEFAULT_MUSIC_DIR;
    const char *data_arg = NULL;
    const char *touch_path = NULL;
    int ch;
    while ((ch = getopt_long(argc, argv, "", opts, NULL)) != -1) {
        switch (ch) {
        case 'm': music_dir = optarg; break;
        case 'd': data_arg = optarg; break;
        case 't': touch_path = optarg; break;
        case 'h': usage(stdout); return 0;
        default:  usage(stderr); return 2;
        }
    }

    const char *audio_mode = getenv("FIIO_APP_AUDIO_MODE");
    if (audio_mode && strcmp(audio_mode, "managed") == 0) {
        fprintf(stderr, "Reinstall app.json to enable self-managed DISC audio\n");
        return 1;
    }

    char data_dir[PATH_MAX];
    if (data_arg && data_arg[0])
        snprintf(data_dir, sizeof(data_dir), "%s", data_arg);
    else
        resolve_default_data_dir(data_dir, sizeof(data_dir));

    /* Set diagnostic seek log path in app folder (outside playlists.dat / state.dat). */
    char log_path[PATH_MAX];
    size_t dl = strlen(data_dir);
    if (dl >= 5 && strcmp(data_dir + dl - 5, "/data") == 0) {
        size_t base_len = dl - 5;
        if (base_len + 16 <= sizeof(log_path)) {
            memcpy(log_path, data_dir, base_len);
            memcpy(log_path + base_len, "/seek_debug.log", 16);
            platform_audio_set_log_path(log_path);
        }
    } else if (dl + 16 <= sizeof(log_path)) {
        memcpy(log_path, data_dir, dl);
        memcpy(log_path + dl, "/seek_debug.log", 16);
        platform_audio_set_log_path(log_path);
    }

    signal(SIGPIPE, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    sp_library lib;
    if (library_load(&lib, data_dir, music_dir) != 0) {
        fprintf(stderr, "Failed to initialize library\n");
        return 1;
    }

    lv_init();
    if (platform_display_init() != 0) {
        library_free(&lib);
        return 1;
    }
    if (platform_input_init(touch_path) != 0) {
        platform_display_exit();
        library_free(&lib);
        return 1;
    }

    platform_screen_init();
    img_cache_init(data_dir);
    ui_init(&lib, data_dir);

    uint32_t prev = monotonic_ms();
    while (!g_signal_exit && !ui_should_exit() && platform_display_ready()) {
        uint32_t now = monotonic_ms();
        lv_tick_inc(now - prev);
        prev = now;

        for (int i = 0; i < 8; ++i) {
            sp_key_event k = platform_input_poll_key();
            if (k == SP_KEY_NONE)
                break;
            ui_handle_key((int)k);
        }

        ui_poll();
        if (!platform_screen_is_off()) {
            lv_timer_handler();
        } else if (platform_input_poll_wake_touch()) {
            ui_notify_user_activity();
        }
        usleep(5000);
    }

    bool do_poweroff = ui_poweroff_requested();
    int rc = platform_display_ready() ? 0 : 1;
    ui_shutdown();
    img_cache_shutdown();
    /* Audio worker fades out, mutes, closes PCM BEFORE releasing the DAC. */
    platform_audio_shutdown();
    /* Restore system's original brightness on exit (including SIGTERM/hold-Power/poweroff). */
    platform_screen_restore_initial();
    platform_input_exit();
    platform_display_exit();
    library_free(&lib);
    if (do_poweroff && platform_can_poweroff()) {
        sync();
        execl("/sbin/poweroff", "poweroff", (char *)NULL);
        perror("poweroff");
        return 1;
    }
    return rc;
}
