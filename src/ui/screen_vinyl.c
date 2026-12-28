#include "ui.h"
#include "platform/img_cache.h"
#include "platform/platform.h"
#include "ui/theme.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define VINYL_SZ          SPOTIPLAY_SCREEN_SIZE
#define VINYL_HALF        (VINYL_SZ / 2)
#define VINYL_TIMER_MS    33U    /* ~30 fps target for silky smooth spin. */
#define VINYL_DEG_PER_SEC 45.0f  /* Smooth turntable rotation speed. */

static lv_obj_t *g_scr;
static lv_obj_t *g_cover_img;
static lv_timer_t *g_spin_timer;

static uint32_t *g_src_buf;
static uint32_t *g_rot_buf;
static lv_img_dsc_t g_rot_dsc;
static int16_t g_chord_x1[VINYL_SZ];
static int16_t g_chord_x2[VINYL_SZ];
static bool g_chords_ready;

static float g_angle_ddeg_f;
static uint32_t g_last_tick_ms;
static bool g_playing;
static bool g_has_src;
static uint32_t g_shown_id_lo;
static uint32_t g_shown_id_hi;
static bool g_has_shown_track;

static void init_chords(void)
{
    if (g_chords_ready)
        return;
    const int r = VINYL_HALF - 1;
    const int r2 = r * r;
    for (int y = 0; y < VINYL_SZ; ++y) {
        int dy = y - VINYL_HALF;
        int dy2 = dy * dy;
        if (dy2 > r2) {
            g_chord_x1[y] = VINYL_SZ;
            g_chord_x2[y] = -1;
        } else {
            int dx = (int)sqrtf((float)(r2 - dy2));
            g_chord_x1[y] = (int16_t)(VINYL_HALF - dx);
            g_chord_x2[y] = (int16_t)(VINYL_HALF + dx);
        }
    }
    g_chords_ready = true;
}

static bool ensure_buffers(void)
{
    init_chords();
    size_t npx = (size_t)VINYL_SZ * VINYL_SZ;
    if (!g_src_buf)
        g_src_buf = calloc(npx, sizeof(uint32_t));
    if (!g_rot_buf)
        g_rot_buf = calloc(npx, sizeof(uint32_t));
    if (!g_src_buf || !g_rot_buf)
        return false;

    memset(&g_rot_dsc, 0, sizeof(g_rot_dsc));
    g_rot_dsc.header.cf = LV_IMG_CF_TRUE_COLOR;
    g_rot_dsc.header.w = VINYL_SZ;
    g_rot_dsc.header.h = VINYL_SZ;
    g_rot_dsc.data_size = (uint32_t)(npx * sizeof(uint32_t));
    g_rot_dsc.data = (const uint8_t *)g_rot_buf;
    return true;
}

/* Tight fixed-point 16.16 circular-chord rotation: zero floats/alpha inside pixel loop. */
static void render_rotated_frame(int angle_ddeg)
{
    if (!g_has_src || !g_src_buf || !g_rot_buf)
        return;

    float rad = (float)angle_ddeg * (3.14159265f / 1800.0f);
    int32_t cos_fp = (int32_t)lroundf(cosf(rad) * 65536.0f);
    int32_t sin_fp = (int32_t)lroundf(sinf(rad) * 65536.0f);
    const int32_t half_fp = (VINYL_HALF << 16) + 32768;
    const uint32_t *src = g_src_buf;

    for (int y = 0; y < VINYL_SZ; ++y) {
        int x1 = g_chord_x1[y];
        int x2 = g_chord_x2[y];
        if (x1 > x2)
            continue;
        int32_t dy = y - VINYL_HALF;
        int32_t dx0 = x1 - VINYL_HALF;
        int32_t u = half_fp + dx0 * cos_fp + dy * sin_fp;
        int32_t v = half_fp - dx0 * sin_fp + dy * cos_fp;
        uint32_t *dst = g_rot_buf + (size_t)y * VINYL_SZ;

        for (int x = x1; x <= x2; ++x) {
            int sx = u >> 16;
            int sy = v >> 16;
            if ((unsigned)sx < VINYL_SZ && (unsigned)sy < VINYL_SZ)
                dst[x] = src[(size_t)sy * VINYL_SZ + (size_t)sx];
            else
                dst[x] = 0xFF000000U;
            u += cos_fp;
            v -= sin_fp;
        }
    }
}

static void prepare_src_buffer(const sp_track *track)
{
    if (!ensure_buffers())
        return;
    const char *hash = track ? track->cover_hash : NULL;
    const lv_img_dsc_t *c360 = (hash && hash[0]) ? img_cache_get(hash, SP_IMG_COVER360) : NULL;
    if (c360 && c360->data && c360->header.w == VINYL_SZ && c360->header.h == VINYL_SZ) {
        memcpy(g_src_buf, c360->data, (size_t)VINYL_SZ * VINYL_SZ * sizeof(uint32_t));
        g_has_src = true;
    } else {
        const lv_img_dsc_t *c120 = img_cache_get(hash, SP_IMG_120);
        if (c120 && c120->data && c120->header.w == 120 && c120->header.h == 120) {
            const uint32_t *s120 = (const uint32_t *)c120->data;
            for (int y = 0; y < VINYL_SZ; ++y) {
                int sy = y / 3;
                uint32_t *dst = g_src_buf + (size_t)y * VINYL_SZ;
                const uint32_t *srow = s120 + (size_t)sy * 120U;
                for (int x = 0; x < VINYL_SZ; ++x) {
                    uint32_t px = srow[x / 3];
                    uint32_t a = (px >> 24) & 0xFFU;
                    if (a == 0) {
                        dst[x] = 0xFF000000U;
                    } else if (a == 255) {
                        dst[x] = px;
                    } else {
                        uint32_t b = ((px & 0xFFU) * a) / 255U;
                        uint32_t g = (((px >> 8) & 0xFFU) * a) / 255U;
                        uint32_t r = (((px >> 16) & 0xFFU) * a) / 255U;
                        dst[x] = 0xFF000000U | (r << 16) | (g << 8) | b;
                    }
                }
            }
            g_has_src = true;
        } else {
            memset(g_src_buf, 0, (size_t)VINYL_SZ * VINYL_SZ * sizeof(uint32_t));
            g_has_src = false;
        }
    }

    render_rotated_frame((int)g_angle_ddeg_f);
    if (g_cover_img) {
        lv_img_set_src(g_cover_img, &g_rot_dsc);
        lv_obj_invalidate(g_cover_img);
    }
}

static void on_spin_timer(lv_timer_t *t)
{
    (void)t;
    uint32_t now = lv_tick_get();
    if (!g_scr || lv_scr_act() != g_scr || !g_playing || !g_has_src || platform_screen_is_off()) {
        g_last_tick_ms = now;
        return;
    }
    uint32_t dt = now - g_last_tick_ms;
    g_last_tick_ms = now;
    if (dt == 0 || dt > 250U)
        dt = VINYL_TIMER_MS;

    g_angle_ddeg_f += (VINYL_DEG_PER_SEC * 10.0f) * ((float)dt / 1000.0f);
    while (g_angle_ddeg_f >= 3600.0f)
        g_angle_ddeg_f -= 3600.0f;

    render_rotated_frame((int)g_angle_ddeg_f);
    if (g_cover_img)
        lv_obj_invalidate(g_cover_img);
}

static void on_cover_click(lv_event_t *e)
{
    (void)e;
    ui_toggle_play_pause();
}

static void on_vinyl_gesture(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_RIGHT) {
#if !UI_SCREEN_ANIM
        lv_indev_wait_release(indev);
        ui_close_vinyl();
#endif
    }
}

lv_obj_t *screen_vinyl_create(void)
{
    g_scr = lv_obj_create(NULL);
    theme_style_screen(g_scr);
    lv_obj_add_event_cb(g_scr, on_vinyl_gesture, LV_EVENT_GESTURE, NULL);

    g_cover_img = lv_img_create(g_scr);
    lv_obj_set_size(g_cover_img, VINYL_SZ, VINYL_SZ);
    lv_obj_center(g_cover_img);
    lv_obj_add_flag(g_cover_img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_cover_img, on_cover_click, LV_EVENT_CLICKED, NULL);

    g_last_tick_ms = lv_tick_get();
    g_spin_timer = lv_timer_create(on_spin_timer, VINYL_TIMER_MS, NULL);
    return g_scr;
}

lv_obj_t *screen_vinyl_obj(void)
{
    return g_scr;
}

int16_t screen_vinyl_angle_ddeg(void)
{
    return (int16_t)g_angle_ddeg_f;
}

void screen_vinyl_update(const sp_track *track, bool playing)
{
    if (!g_scr)
        return;
    g_playing = playing;
    if (!track) {
        if (g_has_shown_track) {
            g_has_shown_track = false;
            prepare_src_buffer(NULL);
        }
        return;
    }

    uint32_t lo = (uint32_t)(track->id & 0xFFFFFFFFU);
    uint32_t hi = (uint32_t)(track->id >> 32);
    if (!g_has_shown_track || g_shown_id_lo != lo || g_shown_id_hi != hi) {
        g_has_shown_track = true;
        g_shown_id_lo = lo;
        g_shown_id_hi = hi;
        prepare_src_buffer(track);
    }
}

void screen_vinyl_destroy(void)
{
    if (g_spin_timer) {
        lv_timer_del(g_spin_timer);
        g_spin_timer = NULL;
    }
    free(g_src_buf);
    free(g_rot_buf);
    g_src_buf = NULL;
    g_rot_buf = NULL;
    g_has_src = false;
}
