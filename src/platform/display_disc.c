#include "platform/platform.h"

#include "fbdev.h"

#include <fcntl.h>
#include <linux/fb.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

static lv_color_t g_draw_buf[SPOTIPLAY_SCREEN_SIZE * SPOTIPLAY_SCREEN_SIZE];
static int g_fb_fd = -1;
static struct fb_var_screeninfo g_orig_vinfo;
static bool g_fb_initialized;
static unsigned int g_cur_rot_mode;

static lv_disp_rot_t mode_to_lv_rot(unsigned int mode)
{
    /* Relative to current look (LV_DISP_ROT_180 is default 0°). */
    switch (mode & 3U) {
    case 1:  return LV_DISP_ROT_270;
    case 2:  return LV_DISP_ROT_NONE;
    case 3:  return LV_DISP_ROT_90;
    default: return LV_DISP_ROT_180;
    }
}

int platform_display_init(void)
{
    g_fb_fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (g_fb_fd < 0) {
        perror("open /dev/fb0");
        return -1;
    }
    if (ioctl(g_fb_fd, FBIOGET_VSCREENINFO, &g_orig_vinfo) < 0) {
        perror("FBIOGET_VSCREENINFO");
        close(g_fb_fd);
        g_fb_fd = -1;
        return -1;
    }
    if (g_orig_vinfo.xres != SPOTIPLAY_SCREEN_SIZE ||
        g_orig_vinfo.yres != SPOTIPLAY_SCREEN_SIZE ||
        g_orig_vinfo.bits_per_pixel != 32 ||
        g_orig_vinfo.yres_virtual < 2 * SPOTIPLAY_SCREEN_SIZE) {
        fprintf(stderr, "Expected 360x360 32-bpp double-buffered framebuffer\n");
        close(g_fb_fd);
        g_fb_fd = -1;
        return -1;
    }

    fbdev_init();
    if (!fbdev_is_ready()) {
        fprintf(stderr, "fbdev_init failed or page flipping unavailable\n");
        close(g_fb_fd);
        g_fb_fd = -1;
        return -1;
    }
    g_fb_initialized = true;

    static lv_disp_draw_buf_t draw_buf;
    static lv_disp_drv_t disp_drv;
    lv_disp_draw_buf_init(&draw_buf, g_draw_buf, NULL,
                          SPOTIPLAY_SCREEN_SIZE * SPOTIPLAY_SCREEN_SIZE);
    lv_disp_drv_init(&disp_drv);
    disp_drv.draw_buf = &draw_buf;
    disp_drv.flush_cb = fbdev_flush;
    disp_drv.hor_res = SPOTIPLAY_SCREEN_SIZE;
    disp_drv.ver_res = SPOTIPLAY_SCREEN_SIZE;
    /* Default 180-degree rotation matches examples/myapp; user can change in Settings. */
    g_cur_rot_mode = 0;
    disp_drv.rotated = mode_to_lv_rot(g_cur_rot_mode);
    disp_drv.sw_rotate = 1;
    if (!lv_disp_drv_register(&disp_drv)) {
        platform_display_exit();
        return -1;
    }
    return 0;
}

void platform_display_set_rotation(unsigned int rot_mode)
{
    g_cur_rot_mode = rot_mode & 3U;
    lv_disp_t *disp = lv_disp_get_default();
    if (!disp)
        return;
    lv_disp_set_rotation(disp, mode_to_lv_rot(g_cur_rot_mode));
    if (lv_scr_act())
        lv_obj_invalidate(lv_scr_act());
    if (lv_layer_top())
        lv_obj_invalidate(lv_layer_top());
}

unsigned int platform_display_get_rotation(void)
{
    return g_cur_rot_mode;
}

bool platform_display_ready(void)
{
    return g_fb_initialized && fbdev_is_ready();
}

void platform_display_exit(void)
{
    if (g_fb_initialized) {
        fbdev_exit();
        g_fb_initialized = false;
    }
    if (g_fb_fd >= 0) {
        if (ioctl(g_fb_fd, FBIOPAN_DISPLAY, &g_orig_vinfo) < 0)
            perror("restore framebuffer page");
        close(g_fb_fd);
        g_fb_fd = -1;
    }
}
