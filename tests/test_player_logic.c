#include "core/atomic_io.h"
#include "core/library.h"
#include "core/player_logic.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

static void test_defaults_and_repeat_off(void)
{
    sp_player_logic pl;
    player_logic_init(&pl, 3);
    CHECK(pl.volume == 20);
    CHECK(pl.repeat == SP_REPEAT_OFF);
    CHECK(!pl.shuffle);

    size_t idx = 99;
    CHECK(player_logic_select(&pl, 0, 100));
    CHECK(player_logic_next(&pl, true, &idx) == SP_NAV_TRACK && idx == 1);
    CHECK(player_logic_next(&pl, true, &idx) == SP_NAV_TRACK && idx == 2);
    CHECK(player_logic_next(&pl, true, &idx) == SP_NAV_NONE);
    player_logic_free(&pl);
}

static void test_prev_3s_rule(void)
{
    sp_player_logic pl;
    player_logic_init(&pl, 3);
    size_t idx = 99;
    player_logic_select(&pl, 1, 200);

    CHECK(player_logic_prev(&pl, 3001, &idx) == SP_NAV_RESTART && idx == 1);
    CHECK(player_logic_prev(&pl, 2999, &idx) == SP_NAV_TRACK && idx == 0);
    CHECK(player_logic_prev(&pl, 0, &idx) == SP_NAV_RESTART && idx == 0);

    player_logic_cycle_repeat(&pl); /* REPEAT_ALL */
    CHECK(pl.repeat == SP_REPEAT_ALL);
    CHECK(player_logic_prev(&pl, 500, &idx) == SP_NAV_TRACK && idx == 2);
    CHECK(player_logic_next(&pl, true, &idx) == SP_NAV_TRACK && idx == 0);

    player_logic_cycle_repeat(&pl); /* REPEAT_ONE */
    CHECK(pl.repeat == SP_REPEAT_ONE);
    CHECK(player_logic_next(&pl, true, &idx) == SP_NAV_RESTART && idx == 0);
    CHECK(player_logic_next(&pl, false, &idx) == SP_NAV_TRACK && idx == 1);

    player_logic_cycle_repeat(&pl); /* BACK TO OFF */
    CHECK(pl.repeat == SP_REPEAT_OFF);
    player_logic_free(&pl);
}

static void test_shuffle_covers_all_once(void)
{
    sp_player_logic pl;
    const size_t n = 10;
    player_logic_init(&pl, n);
    player_logic_select(&pl, 4, 444);
    player_logic_set_shuffle(&pl, true);
    CHECK(pl.order[0] == 4);

    int seen[10] = {0};
    seen[4] = 1;
    size_t idx = 0;
    for (size_t i = 1; i < n; ++i) {
        CHECK(player_logic_next(&pl, true, &idx) == SP_NAV_TRACK);
        CHECK(idx < n);
        seen[idx]++;
    }
    for (size_t i = 0; i < n; ++i)
        CHECK(seen[i] == 1);
    CHECK(player_logic_next(&pl, true, &idx) == SP_NAV_NONE);
    player_logic_free(&pl);
}

static void test_state_roundtrip(void)
{
    char tmpl[] = "/tmp/spotiplay_state_XXXXXX";
    char *tmp_dir = mkdtemp(tmpl);
    CHECK(tmp_dir != NULL);
    if (!tmp_dir)
        return;

    char idx_path[512];
    char state_path[512];
    snprintf(idx_path, sizeof(idx_path), "%s/library.idx", tmp_dir);
    snprintf(state_path, sizeof(state_path), "%s/state.dat", tmp_dir);

    const char *idx =
        "SPOTIPLAY_IDX 1\n"
        "TRACK\t000000000000000a\ta.flac\tA\tArt\tAlb\t10000\t44100\t\tE88D5A\t\n"
        "TRACK\t000000000000000b\tb.flac\tB\tArt\tAlb\t20000\t48000\t\t33AAFF\t\n";
    CHECK(atomic_write_file(idx_path, idx, strlen(idx)) == 0);

    sp_library lib;
    CHECK(library_load_index(&lib, idx_path, tmp_dir, tmp_dir) == 0);

    sp_player_logic pl;
    player_logic_init(&pl, lib.count);
    player_logic_select(&pl, 1, 0x0bULL);
    pl.position_ms = 12345;
    player_logic_set_volume(&pl, 35);
    player_logic_set_shuffle(&pl, true);
    player_logic_cycle_repeat(&pl);
    CHECK(player_logic_save_state(&pl, state_path) == 0);
    player_logic_free(&pl);

    sp_player_logic loaded;
    player_logic_init(&loaded, lib.count);
    CHECK(player_logic_load_state(&loaded, state_path, &lib) == 0);
    CHECK(loaded.has_track);
    CHECK(loaded.current_index == 1);
    CHECK(loaded.current_track_id == 0x0bULL);
    CHECK(loaded.position_ms == 12345);
    CHECK(loaded.volume == 35);
    CHECK(loaded.shuffle);
    CHECK(loaded.repeat == SP_REPEAT_ALL);
    player_logic_free(&loaded);
    library_free(&lib);

    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmp_dir);
    (void)system(cmd);
}

static void test_volume_curve_strict_monotonic(void)
{
    unsigned int prev = player_volume_to_attenuation(0);
    CHECK(prev == 255U);
    for (unsigned int v = 1; v <= 100; ++v) {
        unsigned int cur = player_volume_to_attenuation(v);
        CHECK(cur < prev); /* ZERO dead presses across 0..100 */
        prev = cur;
    }
    CHECK(player_volume_to_attenuation(20) == 88U);
    CHECK(player_volume_to_attenuation(50) == 50U);
    CHECK(player_volume_to_attenuation(80) == 20U);
    CHECK(player_volume_to_attenuation(100) == 0U);
}

int run_player_logic_tests(void)
{
    g_failures = 0;
    test_defaults_and_repeat_off();
    test_prev_3s_rule();
    test_shuffle_covers_all_once();
    test_volume_curve_strict_monotonic();
    test_state_roundtrip();
    return g_failures;
}
