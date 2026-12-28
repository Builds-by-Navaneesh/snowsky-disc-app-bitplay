#include "platform/platform.h"

#include "disc_hw.h"
#include "evdev.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define TOUCH_NAME "cst816t"
#define DEFAULT_BRIGHTNESS 60U

extern int evdev_fd;

static int g_key_fd = -1;
static bool g_screen_off;
static bool g_touch_wake_enabled;
static bool g_swallow_until_release;
static unsigned int g_wake_brightness = DEFAULT_BRIGHTNESS;
static unsigned int g_orig_brightness = DEFAULT_BRIGHTNESS;
static bool g_has_orig_brightness;
static bool g_brightness_restored;

static void read_touch_cb(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    data->continue_reading = evdev_read(drv, data);
    if (g_swallow_until_release) {
        if (data->state == LV_INDEV_STATE_RELEASED)
            g_swallow_until_release = false;
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static bool open_touch(const char *path)
{
    if (path && path[0])
        return evdev_set_file(path);

    glob_t devs = {0};
    bool opened = false;
    if (glob("/dev/input/event*", 0, NULL, &devs) == 0) {
        for (size_t i = 0; i < devs.gl_pathc; ++i) {
            char name[64] = {0};
            int fd = open(devs.gl_pathv[i], O_RDONLY | O_CLOEXEC);
            if (fd < 0)
                continue;
            int rc = ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
            close(fd);
            if (rc > 0 && strcmp(name, TOUCH_NAME) == 0) {
                opened = evdev_set_file(devs.gl_pathv[i]);
                break;
            }
        }
    }
    globfree(&devs);
    return opened;
}

void platform_screen_init(void)
{
    unsigned int percent = 0;
    if (disc_hw_backlight_get(&percent) != 0)
        return;
    g_orig_brightness = percent;
    g_has_orig_brightness = true;
    g_brightness_restored = false;
    if (percent > 0)
        g_wake_brightness = percent;
    else
        g_screen_off = true;
    atexit(platform_screen_restore_initial);
}

void platform_screen_restore_initial(void)
{
    if (g_brightness_restored || !g_has_orig_brightness)
        return;
    g_brightness_restored = true;
    if (g_screen_off) {
        (void)disc_hw_touch_set_awake(1);
        if (g_orig_brightness > 0) {
            if (disc_hw_screen_set(g_orig_brightness) == 0)
                g_screen_off = false;
        }
    } else {
        (void)disc_hw_backlight_set(g_orig_brightness);
    }
}

unsigned int platform_backlight_get_current(void)
{
    return g_wake_brightness < 10U ? 10U : (g_wake_brightness > 100U ? 100U : g_wake_brightness);
}

unsigned int platform_backlight_get_original(void)
{
    return g_orig_brightness;
}

void platform_backlight_set(unsigned int percent)
{
    if (percent < 10U)
        percent = 10U;
    if (percent > 100U)
        percent = 100U;
    g_wake_brightness = percent;
    if (!g_screen_off)
        (void)disc_hw_backlight_set(percent);
}

bool platform_screen_is_off(void)
{
    return g_screen_off;
}

bool platform_screen_is_touch_wake(void)
{
    return g_screen_off && g_touch_wake_enabled;
}

static void save_current_brightness(void)
{
    unsigned int percent = 0;
    if (disc_hw_backlight_get(&percent) == 0 && percent > 0)
        g_wake_brightness = percent;
}

void platform_screen_sleep_pocket(void)
{
    if (g_screen_off) {
        if (g_touch_wake_enabled) {
            (void)disc_hw_touch_set_awake(0);
            g_touch_wake_enabled = false;
        }
        return;
    }
    save_current_brightness();
    /* Pocket-safe Power-key sleep: sleep touch FIRST, then LCD/backlight. Only Power wakes. */
    int rc = disc_hw_touch_set_awake(0);
    if (rc != 0) {
        fprintf(stderr, "[screen] touch sleep failed: %s\n", strerror(-rc));
        return;
    }
    rc = disc_hw_screen_set(0);
    if (rc != 0) {
        fprintf(stderr, "[screen] screen off failed: %s\n", strerror(-rc));
        (void)disc_hw_touch_set_awake(1);
        return;
    }
    g_screen_off = true;
    g_touch_wake_enabled = false;
}

void platform_screen_sleep_timeout(void)
{
    if (g_screen_off)
        return;
    save_current_brightness();
    /* Timeout sleep: turn LCD/backlight off, keep touch awake so first touch only wakes. */
    int rc = disc_hw_screen_set(0);
    if (rc != 0) {
        fprintf(stderr, "[screen] timeout screen off failed: %s\n", strerror(-rc));
        return;
    }
    g_screen_off = true;
    g_touch_wake_enabled = true;
}

void platform_screen_wake(void)
{
    if (!g_screen_off)
        return;
    bool need_touch_wake = !g_touch_wake_enabled;
    /* Order per SDK docs & wooden_fish: wake LCD/backlight FIRST, then touch. */
    int rc = disc_hw_screen_set(g_wake_brightness);
    if (rc != 0) {
        fprintf(stderr, "[screen] screen wake failed: %s\n", strerror(-rc));
        return;
    }
    g_screen_off = false;
    g_touch_wake_enabled = false;
    if (need_touch_wake) {
        rc = disc_hw_touch_set_awake(1);
        if (rc != 0)
            fprintf(stderr, "[screen] touch wake failed: %s\n", strerror(-rc));
    }
}

void platform_screen_toggle(void)
{
    if (g_screen_off)
        platform_screen_wake();
    else
        platform_screen_sleep_pocket();
}

bool platform_input_poll_wake_touch(void)
{
    if (!g_screen_off || !g_touch_wake_enabled || evdev_fd < 0)
        return false;

    bool saw_press = false;
    bool finger_down = false;
    struct input_event in;
    while (read(evdev_fd, &in, sizeof(in)) > 0) {
        if (in.type == EV_KEY && (in.code == BTN_TOUCH || in.code == BTN_MOUSE)) {
            if (in.value == 1) {
                saw_press = true;
                finger_down = true;
            } else if (in.value == 0) {
                finger_down = false;
            }
        } else if (in.type == EV_ABS && in.code == ABS_MT_TRACKING_ID) {
            if (in.value >= 0) {
                saw_press = true;
                finger_down = true;
            } else {
                finger_down = false;
            }
        }
    }
    if (!saw_press)
        return false;

    platform_screen_wake();
    g_swallow_until_release = finger_down;
    return true;
}

int platform_input_init(const char *touch_path)
{
    if (!open_touch(touch_path)) {
        fprintf(stderr, "Cannot open touch device (%s)\n", touch_path ? touch_path : TOUCH_NAME);
        return -1;
    }

    static lv_indev_drv_t touch_drv;
    lv_indev_drv_init(&touch_drv);
    touch_drv.type = LV_INDEV_TYPE_POINTER;
    touch_drv.read_cb = read_touch_cb;
    if (!lv_indev_drv_register(&touch_drv))
        return -1;

    g_key_fd = disc_hw_keys_open();
    if (g_key_fd < 0)
        fprintf(stderr, "[keys] disc_hw_keys_open failed (rc=%d); physical keys disabled\n", g_key_fd);
    return 0;
}

sp_key_event platform_input_poll_key(void)
{
    if (g_key_fd < 0)
        return SP_KEY_NONE;

    for (unsigned int i = 0; i < 16; ++i) {
        unsigned int code = 0;
        int value = 0;
        int rc = disc_hw_keys_read(g_key_fd, &code, &value);
        if (rc != 1) {
            if (rc != -EAGAIN && rc != -EINTR) {
                close(g_key_fd);
                g_key_fd = -1;
            }
            break;
        }
        if (value != 1)
            continue;
        disc_hw_key key = disc_hw_key_from_code(code);
        switch (key) {
        case DISC_HW_KEY_POWER:       return SP_KEY_POWER;
        case DISC_HW_KEY_PLAY:
            fprintf(stderr, "[keys] PLAY raw code=%u value=%d\n", code, value);
            return SP_KEY_PLAY;
        case DISC_HW_KEY_VOLUME_UP:   return SP_KEY_VOL_UP;
        case DISC_HW_KEY_VOLUME_DOWN: return SP_KEY_VOL_DOWN;
        default: break;
        }
    }
    return SP_KEY_NONE;
}

void platform_input_exit(void)
{
    if (g_key_fd >= 0) {
        close(g_key_fd);
        g_key_fd = -1;
    }
    evdev_close();
}

bool platform_battery_get(unsigned int *out_percent, bool *out_charging)
{
    static const struct {
        int mv;
        unsigned int pct;
    } curve[] = {
        { 4180, 100 }, { 4060, 90 }, { 3980, 80 }, { 3920, 70 },
        { 3870,  60 }, { 3820, 50 }, { 3780, 40 }, { 3740, 30 },
        { 3680,  20 }, { 3560, 10 }, { 3300,  0 },
    };
    int uv = 0;
    if (disc_hw_battery_voltage_uv(&uv) != 0 || uv <= 0)
        return false;

    int mv = uv / 1000;
    unsigned int pct = 0;
    if (mv >= curve[0].mv) {
        pct = 100U;
    } else if (mv <= curve[sizeof(curve) / sizeof(curve[0]) - 1].mv) {
        pct = 0U;
    } else {
        for (size_t i = 0; i + 1 < sizeof(curve) / sizeof(curve[0]); ++i) {
            if (mv >= curve[i + 1].mv) {
                int span = curve[i].mv - curve[i + 1].mv;
                int pos = mv - curve[i + 1].mv;
                pct = curve[i + 1].pct + (unsigned int)((pos * 10 + span / 2) / span);
                break;
            }
        }
    }

    int cur = 0;
    bool charging = (disc_hw_battery_current_raw(&cur) == 0 && cur > 0);
    if (out_percent)
        *out_percent = pct;
    if (out_charging)
        *out_charging = charging;
    return true;
}

void platform_read_firmware_version(char *out, size_t out_size)
{
    if (!out || out_size == 0)
        return;
    long version = 0;
    char line[128];
    FILE *fp = fopen("/etc/product_version/version.in", "r");
    if (fp) {
        while (fgets(line, sizeof(line), fp)) {
            if (strncmp(line, "MAIN_OS_VER=", 12) == 0) {
                version = strtol(line + 12, NULL, 10);
                break;
            }
        }
        fclose(fp);
    }
    if (version > 0)
        snprintf(out, out_size, "V%ld.%02ld", version / 100, version % 100);
    else
        snprintf(out, out_size, "Unknown");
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
    return access("/sbin/poweroff", X_OK) == 0 && geteuid() == 0;
}
