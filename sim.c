#include "core/library.h"
#include "platform/img_cache.h"
#include "platform/platform.h"
#include "ui.h"

#include "lvgl/lvgl.h"

#include <SDL2/SDL.h>
#include <getopt.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIM_WIN_SIZE   400
#define SIM_SCR_SIZE   SPOTIPLAY_SCREEN_SIZE
#define SIM_OFFSET     ((SIM_WIN_SIZE - SIM_SCR_SIZE) / 2)

static uint32_t g_fb[SIM_SCR_SIZE * SIM_SCR_SIZE];
static uint32_t g_win_buf[SIM_WIN_SIZE * SIM_WIN_SIZE];
static lv_color_t g_draw_buf[SIM_SCR_SIZE * SIM_SCR_SIZE];

static bool g_mouse_down;
static int g_mouse_x = SIM_SCR_SIZE / 2;
static int g_mouse_y = SIM_SCR_SIZE / 2;
static bool g_show_guide = true;

static void sim_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_p)
{
    for (int32_t y = area->y1; y <= area->y2; ++y) {
        if (y < 0 || y >= SIM_SCR_SIZE)
            continue;
        for (int32_t x = area->x1; x <= area->x2; ++x) {
            if (x < 0 || x >= SIM_SCR_SIZE)
                continue;
            g_fb[y * SIM_SCR_SIZE + x] = color_p->full | 0xFF000000U;
            ++color_p;
        }
    }
    lv_disp_flush_ready(drv);
}

static void sim_pointer_read(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    (void)drv;
    data->state = g_mouse_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->point.x = (lv_coord_t)g_mouse_x;
    data->point.y = (lv_coord_t)g_mouse_y;
}

static void compose_bezel_frame(void)
{
    const float cx = (float)(SIM_WIN_SIZE - 1) * 0.5f;
    const float cy = (float)(SIM_WIN_SIZE - 1) * 0.5f;
    const float r_disp = (float)SIM_SCR_SIZE * 0.5f;
    const float r_safe = (float)SPOTIPLAY_SAFE_RADIUS;
    bool off = platform_screen_is_off();

    for (int y = 0; y < SIM_WIN_SIZE; ++y) {
        for (int x = 0; x < SIM_WIN_SIZE; ++x) {
            float dx = (float)x - cx;
            float dy = (float)y - cy;
            float d = sqrtf(dx * dx + dy * dy);
            uint32_t out = 0xFF07080AU;

            if (d <= r_disp) {
                if (off) {
                    out = 0xFF000000U;
                } else {
                    int sx = x - SIM_OFFSET;
                    int sy = y - SIM_OFFSET;
                    if (sx >= 0 && sx < SIM_SCR_SIZE && sy >= 0 && sy < SIM_SCR_SIZE)
                        out = g_fb[sy * SIM_SCR_SIZE + sx];
                    if (g_show_guide && fabsf(d - r_safe) < 0.7f)
                        out = 0xFF3E4554U;
                }
            } else if (d <= r_disp + 3.0f) {
                out = 0xFF282C36U;
            }
            g_win_buf[y * SIM_WIN_SIZE + x] = out;
        }
    }
}

static int save_bmp(const char *path)
{
    compose_bezel_frame();
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormatFrom(
        g_win_buf, SIM_WIN_SIZE, SIM_WIN_SIZE, 32,
        SIM_WIN_SIZE * 4, SDL_PIXELFORMAT_ARGB8888);
    if (!surf)
        return -1;
    int rc = SDL_SaveBMP(surf, path);
    SDL_FreeSurface(surf);
    return rc;
}

extern void screen_playlist_show(uint32_t playlist_id, bool start_edit);
extern lv_obj_t *screen_playlist_obj(void);

static void usage(FILE *fp)
{
    fputs("Usage: spotiplay_sim [--music-dir DIR] [--data-dir DIR]\n"
          "                     [--screen home|playlist|nowplaying|edit|keyboard|queue|lyrics|quicksettings|eq|artists|albums|liked|settings|rotconfirm|volume] [--frames N]\n"
          "                     [--seek-ms MS] [--screenshot FILE.bmp] [--no-guide]\n"
          "Keys: Space=Play/Pause (1/2/3x), Up/+=Vol+, Down/-=Vol-, P=Power,\n"
          "      B/Esc=Back, G=safe-circle guide, Q=Quit\n", fp);
}

int main(int argc, char **argv)
{
    static const struct option opts[] = {
        { "music-dir",  required_argument, NULL, 'm' },
        { "data-dir",   required_argument, NULL, 'd' },
        { "screen",     required_argument, NULL, 's' },
        { "frames",     required_argument, NULL, 'f' },
        { "seek-ms",    required_argument, NULL, 'k' },
        { "screenshot", required_argument, NULL, 'o' },
        { "no-guide",   no_argument,       NULL, 'n' },
        { "help",       no_argument,       NULL, 'h' },
        { 0 }
    };

    const char *music_dir = "./sample_music";
    const char *data_dir = "./data";
    const char *start_screen = "home";
    const char *screenshot = NULL;
    int max_frames = 0;
    uint32_t seek_ms = 0;
    int ch;

    while ((ch = getopt_long(argc, argv, "", opts, NULL)) != -1) {
        switch (ch) {
        case 'm': music_dir = optarg; break;
        case 'd': data_dir = optarg; break;
        case 's': start_screen = optarg; break;
        case 'f': max_frames = atoi(optarg); break;
        case 'k': seek_ms = (uint32_t)strtoul(optarg, NULL, 10); break;
        case 'o': screenshot = optarg; break;
        case 'n': g_show_guide = false; break;
        case 'h': usage(stdout); return 0;
        default:  usage(stderr); return 2;
        }
    }

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    SDL_Window *win = SDL_CreateWindow(
        "BitPlay Simulator (360x360 round)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        SIM_WIN_SIZE, SIM_WIN_SIZE, SDL_WINDOW_SHOWN);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE) : NULL;
    SDL_Texture *tex = ren ? SDL_CreateTexture(
        ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
        SIM_WIN_SIZE, SIM_WIN_SIZE) : NULL;
    if (!win || !ren || !tex) {
        fprintf(stderr, "SDL create failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    sp_library lib;
    if (library_load(&lib, data_dir, music_dir) != 0) {
        fprintf(stderr, "library_load failed\n");
        return 1;
    }

    lv_init();

    static lv_disp_draw_buf_t draw_buf;
    static lv_disp_drv_t disp_drv;
    lv_disp_draw_buf_init(&draw_buf, g_draw_buf, NULL, SIM_SCR_SIZE * SIM_SCR_SIZE);
    lv_disp_drv_init(&disp_drv);
    disp_drv.draw_buf = &draw_buf;
    disp_drv.flush_cb = sim_flush_cb;
    disp_drv.hor_res = SIM_SCR_SIZE;
    disp_drv.ver_res = SIM_SCR_SIZE;
    lv_disp_drv_register(&disp_drv);

    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = sim_pointer_read;
    lv_indev_drv_register(&indev_drv);

    platform_screen_init();
    img_cache_init(data_dir);
    ui_init(&lib, data_dir);

    if (strcmp(start_screen, "playlist") == 0) {
        ui_open_all_songs();
    } else if (strcmp(start_screen, "nowplaying") == 0) {
        if (lib.count > 0)
            ui_play_track_index(0);
        else
            ui_open_now_playing();
    } else if (strcmp(start_screen, "keyboard") == 0) {
        ui_prompt_new_playlist(0);
    } else if (strcmp(start_screen, "edit") == 0) {
        sp_playlist_store *pls = ui_get_playlists();
        if (pls && pls->count > 0) {
            ui_open_playlist(pls->items[0].id);
            screen_playlist_show(pls->items[0].id, true);
        } else {
            ui_open_all_songs();
        }
    } else if (strcmp(start_screen, "queue") == 0) {
        if (lib.count > 0)
            ui_play_track_index(0);
        if (lib.count > 2)
            ui_queue_add(&lib.items[2]);
        if (lib.count > 3)
            ui_queue_play_next(&lib.items[3]);
        ui_open_queue();
    } else if (strcmp(start_screen, "lyrics") == 0) {
        if (lib.count > 0)
            ui_play_track_index(0);
        if (seek_ms > 0)
            ui_seek_to_ms(seek_ms);
        ui_open_lyrics();
    } else if (strcmp(start_screen, "quicksettings") == 0) {
        if (lib.count > 0)
            ui_play_track_index(0);
        ui_eq_select_preset(1); /* Bass highlighted for visual verification */
        quick_settings_open();
    } else if (strcmp(start_screen, "eq") == 0) {
        ui_eq_select_preset(1);
        ui_open_eq_editor();
    } else if (strcmp(start_screen, "artists") == 0) {
        ui_open_browse(SP_BROWSE_ARTISTS);
    } else if (strcmp(start_screen, "albums") == 0) {
        ui_open_browse(SP_BROWSE_ALBUMS);
    } else if (strcmp(start_screen, "liked") == 0) {
        if (lib.count > 0 && !ui_is_track_liked(lib.items[0].id))
            ui_toggle_like(&lib.items[0]);
        ui_open_liked();
    } else if (strcmp(start_screen, "settings") == 0) {
        ui_open_settings();
    } else if (strcmp(start_screen, "rotconfirm") == 0) {
        ui_open_settings();
        screen_settings_show_rotation_confirm(0, 1);
    } else if (strcmp(start_screen, "volume") == 0) {
        if (lib.count > 0)
            ui_play_track_index(0);
        ui_show_volume_popup(24);
    }

    bool running = true;
    uint32_t last_ticks = SDL_GetTicks();
    int frames = 0;

    while (running && !ui_should_exit()) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                g_mouse_down = true;
                g_mouse_x = ev.button.x - SIM_OFFSET;
                g_mouse_y = ev.button.y - SIM_OFFSET;
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                g_mouse_down = false;
                g_mouse_x = ev.button.x - SIM_OFFSET;
                g_mouse_y = ev.button.y - SIM_OFFSET;
            } else if (ev.type == SDL_MOUSEMOTION) {
                g_mouse_x = ev.motion.x - SIM_OFFSET;
                g_mouse_y = ev.motion.y - SIM_OFFSET;
            } else if (ev.type == SDL_KEYDOWN) {
                switch (ev.key.keysym.sym) {
                case SDLK_q:
                    running = false;
                    break;
                case SDLK_g:
                    g_show_guide = !g_show_guide;
                    break;
                case SDLK_SPACE:
                    ui_handle_key((int)SP_KEY_PLAY);
                    break;
                case SDLK_UP:
                case SDLK_EQUALS:
                case SDLK_PLUS:
                    ui_handle_key((int)SP_KEY_VOL_UP);
                    break;
                case SDLK_DOWN:
                case SDLK_MINUS:
                    ui_handle_key((int)SP_KEY_VOL_DOWN);
                    break;
                case SDLK_p:
                    ui_handle_key((int)SP_KEY_POWER);
                    break;
                case SDLK_ESCAPE:
                case SDLK_b:
                    ui_go_home();
                    break;
                default:
                    break;
                }
            }
        }

        uint32_t now = SDL_GetTicks();
        lv_tick_inc(now - last_ticks);
        last_ticks = now;

        ui_poll();
        if (!platform_screen_is_off())
            lv_timer_handler();

        compose_bezel_frame();
        SDL_UpdateTexture(tex, NULL, g_win_buf, SIM_WIN_SIZE * 4);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);

        ++frames;
        if (max_frames > 0 && frames >= max_frames)
            break;
        SDL_Delay(16);
    }

    if (screenshot && save_bmp(screenshot) != 0)
        fprintf(stderr, "Failed to save screenshot: %s\n", screenshot);

    ui_shutdown();
    img_cache_shutdown();
    platform_audio_shutdown();
    library_free(&lib);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
