#include "ui/rim_scroll.h"

#include "core/types.h"
#include "platform/platform.h"
#include "ui/theme.h"

#include <math.h>
#include <stdio.h>

#define RIM_MAX_REGS      8
#define RIM_CX            180.0f
#define RIM_CY            180.0f
#define RIM_INNER_R       136.0f
#define RIM_LOCK_RAD      0.08f
#define RIM_PI_F          3.14159265f

typedef struct {
    lv_obj_t *scr;
    lv_obj_t *list;
    sp_rim_blocked_cb blocked_cb;
    sp_rim_snap_cb snap_cb;
    sp_rim_label_cb label_cb;
} rim_reg;

extern bool quick_settings_is_open(void);
extern bool overlays_is_open(void);
extern bool screen_settings_is_modal_open(void);

static rim_reg g_regs[RIM_MAX_REGS];
static int g_reg_count;

static lv_obj_t *g_hud_dots;
static lv_obj_t *g_hud_pill;
static lv_obj_t *g_hud_lbl;

static bool g_was_pressed;
static bool g_candidate;
static bool g_active;
static int g_active_reg = -1;
static float g_prev_angle;
static float g_accum;
static float g_scroll_y;
static lv_coord_t g_max_y;
static int g_dot_step;

static void hud_dots_draw_cb(lv_event_t *e)
{
    lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_opa = LV_OPA_COVER;

    for (int i = 0; i <= 18; ++i) {
        int a = -45 + i * 5;
        lv_coord_t x = (lv_coord_t)(180 + ((166 * lv_trigo_sin(a + 90)) >> LV_TRIGO_SHIFT));
        lv_coord_t y = (lv_coord_t)(180 + ((166 * lv_trigo_sin(a)) >> LV_TRIGO_SHIFT));
        lv_coord_t rad = (i == g_dot_step) ? 4 : 2;
        lv_area_t r = { x - rad, y - rad, x + rad, y + rad };
        d.bg_color = (i == g_dot_step) ? SP_COL_TEXT : SP_COL_DOT_OFF;
        lv_draw_rect(ctx, &d, &r);
    }
}

static void ensure_hud(void)
{
    if (g_hud_dots)
        return;
    g_hud_dots = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_hud_dots, SPOTIPLAY_SCREEN_SIZE, SPOTIPLAY_SCREEN_SIZE);
    lv_obj_set_pos(g_hud_dots, 0, 0);
    lv_obj_set_style_bg_opa(g_hud_dots, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_hud_dots, 0, 0);
    lv_obj_clear_flag(g_hud_dots, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_hud_dots, hud_dots_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_flag(g_hud_dots, LV_OBJ_FLAG_HIDDEN);

    g_hud_pill = lv_obj_create(lv_layer_top());
    lv_obj_set_size(g_hud_pill, LV_SIZE_CONTENT, 32);
    lv_obj_align(g_hud_pill, LV_ALIGN_TOP_MID, 0, 88);
    lv_obj_set_style_radius(g_hud_pill, 16, 0);
    lv_obj_set_style_bg_color(g_hud_pill, SP_COL_SURFACE, 0);
    lv_obj_set_style_bg_opa(g_hud_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_hud_pill, 1, 0);
    lv_obj_set_style_border_color(g_hud_pill, SP_COL_LINE, 0);
    lv_obj_set_style_pad_hor(g_hud_pill, 14, 0);
    lv_obj_set_style_pad_ver(g_hud_pill, 0, 0);
    lv_obj_clear_flag(g_hud_pill, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    g_hud_lbl = lv_label_create(g_hud_pill);
    lv_obj_set_style_text_font(g_hud_lbl, theme_font_dot_15(), 0);
    lv_obj_set_style_text_color(g_hud_lbl, SP_COL_TEXT, 0);
    lv_label_set_text(g_hud_lbl, "0%");
    lv_obj_center(g_hud_lbl);
    lv_obj_add_flag(g_hud_pill, LV_OBJ_FLAG_HIDDEN);
}

static void hide_hud(void)
{
    if (g_hud_dots)
        lv_obj_add_flag(g_hud_dots, LV_OBJ_FLAG_HIDDEN);
    if (g_hud_pill)
        lv_obj_add_flag(g_hud_pill, LV_OBJ_FLAG_HIDDEN);
}

static void show_hud(const rim_reg *r, lv_coord_t sy, lv_coord_t max_y)
{
    ensure_hud();
    int pct = max_y > 0 ? (int)lroundf(((float)sy * 100.0f) / (float)max_y) : 0;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    g_dot_step = max_y > 0 ? (int)(((int32_t)sy * 18) / max_y) : 0;
    if (g_dot_step < 0) g_dot_step = 0;
    if (g_dot_step > 18) g_dot_step = 18;

    char buf[32];
    if (r->label_cb) {
        r->label_cb(sy, max_y, buf, sizeof(buf));
    } else {
        snprintf(buf, sizeof(buf), "%d%%", pct);
    }
    lv_label_set_text(g_hud_lbl, buf);
    lv_obj_clear_flag(g_hud_dots, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_hud_pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(g_hud_dots);
    lv_obj_move_foreground(g_hud_dots);
    lv_obj_move_foreground(g_hud_pill);
}

static float point_angle(lv_point_t pt)
{
    return atan2f((float)pt.y - RIM_CY, (float)pt.x - RIM_CX);
}

bool rim_scroll_in_zone(lv_point_t pt)
{
    if (pt.y < 72 || pt.x <= (SPOTIPLAY_SCREEN_SIZE / 2))
        return false;
    float dx = (float)pt.x - RIM_CX;
    float dy = (float)pt.y - RIM_CY;
    return (dx * dx + dy * dy) >= (RIM_INNER_R * RIM_INNER_R);
}

int rim_scroll_register(lv_obj_t *scr, lv_obj_t *list,
                        sp_rim_blocked_cb blocked_cb,
                        sp_rim_snap_cb snap_cb,
                        sp_rim_label_cb label_cb)
{
    if (!scr || !list || g_reg_count >= RIM_MAX_REGS)
        return -1;
    int idx = g_reg_count++;
    g_regs[idx].scr = scr;
    g_regs[idx].list = list;
    g_regs[idx].blocked_cb = blocked_cb;
    g_regs[idx].snap_cb = snap_cb;
    g_regs[idx].label_cb = label_cb;
    return idx;
}

static int find_reg_for_screen(lv_obj_t *scr)
{
    for (int i = 0; i < g_reg_count; ++i) {
        if (g_regs[i].scr == scr)
            return i;
    }
    return -1;
}

static lv_coord_t list_max_scroll_y(lv_obj_t *list)
{
    lv_coord_t sy = lv_obj_get_scroll_y(list);
    lv_coord_t rem = lv_obj_get_scroll_bottom(list);
    lv_coord_t max_y = sy + rem;
    return max_y > 0 ? max_y : 0;
}

void rim_scroll_poll(void)
{
    lv_indev_t *indev = lv_indev_get_next(NULL);
    while (indev && indev->driver && indev->driver->type != LV_INDEV_TYPE_POINTER)
        indev = lv_indev_get_next(indev);
    if (!indev)
        return;

    bool pressed = (indev->proc.state == LV_INDEV_STATE_PRESSED);
    lv_point_t pt = indev->proc.types.pointer.act_point;
    lv_obj_t *act = lv_scr_act();

    if (!g_candidate && !g_active) {
        if (!g_was_pressed && pressed && rim_scroll_in_zone(pt)) {
            int idx = find_reg_for_screen(act);
            if (idx >= 0) {
                const rim_reg *r = &g_regs[idx];
                bool blocked = platform_screen_is_off() ||
                               quick_settings_is_open() ||
                               overlays_is_open() ||
                               screen_settings_is_modal_open() ||
                               (r->blocked_cb && r->blocked_cb());
                if (!blocked) {
                    lv_coord_t max_y = list_max_scroll_y(r->list);
                    if (max_y > 0) {
                        g_candidate = true;
                        g_active_reg = idx;
                        g_prev_angle = point_angle(pt);
                        g_accum = 0.0f;
                        g_scroll_y = (float)lv_obj_get_scroll_y(r->list);
                        g_max_y = max_y;
                    }
                }
            }
        }
    } else if (g_candidate) {
        const rim_reg *r = (g_active_reg >= 0 && g_active_reg < g_reg_count)
                               ? &g_regs[g_active_reg] : NULL;
        if (!pressed || !r || act != r->scr || quick_settings_is_open() ||
            (r->blocked_cb && r->blocked_cb())) {
            g_candidate = false;
            g_active_reg = -1;
        } else {
            float ang = point_angle(pt);
            float da = ang - g_prev_angle;
            if (da > RIM_PI_F) da -= 2.0f * RIM_PI_F;
            else if (da < -RIM_PI_F) da += 2.0f * RIM_PI_F;
            g_prev_angle = ang;
            g_accum += da;
            if (fabsf(g_accum) >= RIM_LOCK_RAD) {
                lv_indev_reset(indev, NULL);
                indev->proc.types.pointer.gesture_sent = 1;
                g_candidate = false;
                g_active = true;
                lv_obj_clear_flag(r->list, LV_OBJ_FLAG_SCROLLABLE);
                g_max_y = list_max_scroll_y(r->list);
                g_scroll_y = (float)lv_obj_get_scroll_y(r->list);
                float px_per_rad = ((float)g_max_y * 0.9f) / (1.5f * RIM_PI_F);
                if (px_per_rad < 120.0f) px_per_rad = 120.0f;
                g_scroll_y += g_accum * px_per_rad;
                if (g_scroll_y < 0.0f) g_scroll_y = 0.0f;
                if (g_scroll_y > (float)g_max_y) g_scroll_y = (float)g_max_y;
                lv_coord_t sy = (lv_coord_t)lroundf(g_scroll_y);
                lv_obj_scroll_to_y(r->list, sy, LV_ANIM_OFF);
                show_hud(r, sy, g_max_y);
            }
        }
    } else if (g_active) {
        const rim_reg *r = (g_active_reg >= 0 && g_active_reg < g_reg_count)
                               ? &g_regs[g_active_reg] : NULL;
        if (pressed && r && act == r->scr) {
            float ang = point_angle(pt);
            float da = ang - g_prev_angle;
            if (da > RIM_PI_F) da -= 2.0f * RIM_PI_F;
            else if (da < -RIM_PI_F) da += 2.0f * RIM_PI_F;
            g_prev_angle = ang;

            float px_per_rad = ((float)g_max_y * 0.9f) / (1.5f * RIM_PI_F);
            if (px_per_rad < 120.0f) px_per_rad = 120.0f;
            g_scroll_y += da * px_per_rad;
            if (g_scroll_y < 0.0f) g_scroll_y = 0.0f;
            if (g_scroll_y > (float)g_max_y) g_scroll_y = (float)g_max_y;
            lv_coord_t sy = (lv_coord_t)lroundf(g_scroll_y);
            lv_obj_scroll_to_y(r->list, sy, LV_ANIM_OFF);
            show_hud(r, sy, g_max_y);
        } else {
            g_active = false;
            g_active_reg = -1;
            hide_hud();
            if (r) {
                lv_obj_add_flag(r->list, LV_OBJ_FLAG_SCROLLABLE);
                if (r->snap_cb)
                    r->snap_cb(r->list);
            }
        }
    }

    g_was_pressed = pressed;
}

bool rim_scroll_is_active(void)
{
    return g_active;
}

void rim_scroll_shutdown(void)
{
    g_reg_count = 0;
    g_candidate = false;
    g_active = false;
    g_active_reg = -1;
    g_hud_dots = NULL;
    g_hud_pill = NULL;
    g_hud_lbl = NULL;
}
