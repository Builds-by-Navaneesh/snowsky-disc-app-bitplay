#include "core/atomic_io.h"
#include "core/library.h"
#include "core/player_logic.h"
#include "core/queue.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int g_failures;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

static void make_lib(sp_library *lib, const char *tmp_dir)
{
    char idx_path[512];
    snprintf(idx_path, sizeof(idx_path), "%s/library.idx", tmp_dir);
    const char *idx =
        "SPOTIPLAY_IDX 1\n"
        "TRACK\t0000000000000001\ta.flac\tAlpha\tArt\tAlb\t1000\t44100\t\tE88D5A\t\n"
        "TRACK\t0000000000000002\tb.flac\tBeta\tArt\tAlb\t2000\t44100\t\t33AAFF\t\n"
        "TRACK\t0000000000000003\tc.flac\tGamma\tArt\tAlb\t3000\t44100\t\tFF5500\t\n"
        "TRACK\t0000000000000004\td.flac\tDelta\tArt\tAlb\t4000\t44100\t\t11CC88\t\n";
    CHECK(atomic_write_file(idx_path, idx, strlen(idx)) == 0);
    CHECK(library_load_index(lib, idx_path, tmp_dir, tmp_dir) == 0);
}

static void test_queue_ops_and_bounds(const sp_library *lib)
{
    sp_queue q;
    queue_init(&q);

    sp_queue_item popped;
    CHECK(!queue_pop_front(&q, &popped));
    CHECK(queue_remove_at(&q, 0) == -EINVAL);
    CHECK(queue_move(&q, 0, 0) == -EINVAL);

    /* Add to queue: A, B. Play next: D -> front => D, A, B. Add to queue: C => D, A, B, C. */
    CHECK(queue_push_back(&q, &lib->items[0]) == 0);
    CHECK(queue_push_back(&q, &lib->items[1]) == 0);
    CHECK(queue_push_front(&q, &lib->items[3]) == 0);
    CHECK(queue_push_back(&q, &lib->items[2]) == 0);
    CHECK(q.count == 4);
    CHECK(q.items[0].track_id == 4 && q.items[1].track_id == 1 &&
          q.items[2].track_id == 2 && q.items[3].track_id == 3);

    /* Move forward 0 (D) -> 2 => A, B, D, C. */
    CHECK(queue_move(&q, 0, 2) == 0);
    CHECK(q.items[0].track_id == 1 && q.items[1].track_id == 2 &&
          q.items[2].track_id == 4 && q.items[3].track_id == 3);

    /* Move backward 3 (C) -> 1 => A, C, B, D. */
    CHECK(queue_move(&q, 3, 1) == 0);
    CHECK(q.items[0].track_id == 1 && q.items[1].track_id == 3 &&
          q.items[2].track_id == 2 && q.items[3].track_id == 4);

    /* Move up/down + boundary no-ops. */
    CHECK(queue_move_up(&q, 0) == 0);
    CHECK(queue_move_down(&q, 3) == 0);
    CHECK(queue_move_up(&q, 2) == 0); /* B swaps before C => A, B, C, D */
    CHECK(q.items[1].track_id == 2 && q.items[2].track_id == 3);
    CHECK(queue_move_down(&q, 0) == 0); /* A swaps after B => B, A, C, D */
    CHECK(q.items[0].track_id == 2 && q.items[1].track_id == 1);

    /* Remove middle (index 2 = C) => B, A, D. */
    CHECK(queue_remove_at(&q, 2) == 0);
    CHECK(q.count == 3);
    CHECK(q.items[0].track_id == 2 && q.items[1].track_id == 1 && q.items[2].track_id == 4);

    /* Clear. */
    queue_clear(&q);
    CHECK(q.count == 0);
    queue_free(&q);
}

static void test_queue_interrupts_and_resumes_playlist(const sp_library *lib)
{
    /* Simulate playlist [A(0), B(1), C(2), D(3)], starting at B(1). */
    sp_player_logic pl;
    player_logic_init(&pl, lib->count);
    player_logic_select(&pl, 1, lib->items[1].id); /* Playing B */

    sp_queue q;
    queue_init(&q);
    CHECK(queue_push_back(&q, &lib->items[0]) == 0);   /* Add A to queue */
    CHECK(queue_push_front(&q, &lib->items[3]) == 0);  /* Play D next -> [D, A] */
    CHECK(queue_push_back(&q, &lib->items[2]) == 0);   /* Add C -> [D, A, C] */
    CHECK(queue_move(&q, 1, 0) == 0);                  /* Reorder -> [A, D, C] */
    CHECK(queue_remove_at(&q, 2) == 0);                /* Remove C -> [A, D] */

    sp_queue_item popped;
    /* 1. Next pops A from queue; playlist cursor stays pinned at B(1)! */
    CHECK(queue_pop_front(&q, &popped));
    CHECK(popped.track_id == lib->items[0].id);
    pl.playing_from_queue = true;
    pl.current_track_id = popped.track_id;
    CHECK(pl.current_index == 1);

    /* 2. Next pops D from queue; playlist cursor still at B(1)! */
    CHECK(queue_pop_front(&q, &popped));
    CHECK(popped.track_id == lib->items[3].id);
    pl.playing_from_queue = true;
    pl.current_track_id = popped.track_id;
    CHECK(pl.current_index == 1);

    /* 3. Queue is now empty -> resumes playlist at C(2), then D(3), then stops! */
    CHECK(!queue_pop_front(&q, &popped));
    pl.playing_from_queue = false;
    size_t next_idx = 99;
    CHECK(player_logic_next(&pl, true, &next_idx) == SP_NAV_TRACK && next_idx == 2);
    CHECK(player_logic_next(&pl, true, &next_idx) == SP_NAV_TRACK && next_idx == 3);
    CHECK(player_logic_next(&pl, true, &next_idx) == SP_NAV_NONE);

    queue_free(&q);
    player_logic_free(&pl);
}

static void test_queue_state_persistence_and_compat(const sp_library *lib, const char *tmp_dir)
{
    char state_path[512];
    snprintf(state_path, sizeof(state_path), "%s/state.dat", tmp_dir);

    sp_player_logic pl;
    player_logic_init(&pl, lib->count);
    player_logic_select(&pl, 1, lib->items[1].id);
    pl.playing_from_queue = true;
    pl.current_track_id = lib->items[3].id; /* Currently playing queued D while playlist paused at B(1) */
    pl.position_ms = 5500;
    pl.volume = 24;

    sp_queue q;
    queue_init(&q);
    CHECK(queue_push_back(&q, &lib->items[2]) == 0);
    CHECK(queue_push_back(&q, &lib->items[0]) == 0);
    CHECK(player_logic_save_state_ex(&pl, &q, state_path) == 0);
    queue_free(&q);
    player_logic_free(&pl);

    char tmp_path[520];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", state_path);
    struct stat sb;
    CHECK(stat(tmp_path, &sb) != 0);

    sp_player_logic loaded;
    sp_queue lq;
    player_logic_init(&loaded, lib->count);
    queue_init(&lq);
    CHECK(player_logic_load_state_ex(&loaded, &lq, state_path, lib) == 0);
    CHECK(loaded.has_track);
    CHECK(loaded.playing_from_queue);
    CHECK(loaded.current_index == 1); /* Underlying playlist cursor preserved! */
    CHECK(loaded.current_track_id == lib->items[3].id);
    CHECK(loaded.position_ms == 5500);
    CHECK(loaded.volume == 24);
    CHECK(lq.count == 2);
    CHECK(lq.items[0].track_id == lib->items[2].id);
    CHECK(lq.items[1].track_id == lib->items[0].id);
    queue_free(&lq);
    player_logic_free(&loaded);

    /* Backward compatibility: Phase 3 state.dat without queue_count/from_queue. */
    const char *old_state =
        "SPOTIPLAY_ST 1\n"
        "volume 20\n"
        "playlist_id 0\n"
        "playlist_index 2\n"
        "track_id 0000000000000003\n"
        "has_track 1\n"
        "position_ms 1234\n"
        "shuffle 0\n"
        "repeat 1\n";
    CHECK(atomic_write_file(state_path, old_state, strlen(old_state)) == 0);
    player_logic_init(&loaded, lib->count);
    queue_init(&lq);
    CHECK(player_logic_load_state_ex(&loaded, &lq, state_path, lib) == 0);
    CHECK(!loaded.playing_from_queue);
    CHECK(loaded.current_index == 2);
    CHECK(loaded.position_ms == 1234);
    CHECK(lq.count == 0);
    queue_free(&lq);
    player_logic_free(&loaded);

    /* Path recovery for mismatched hash in QITEM. */
    const char *recover =
        "SPOTIPLAY_ST 1\n"
        "volume 20\n"
        "playlist_id 0\n"
        "playlist_index 0\n"
        "track_id 0000000000000001\n"
        "has_track 1\n"
        "position_ms 0\n"
        "shuffle 0\n"
        "repeat 0\n"
        "queue_count 1\n"
        "QITEM deadbeefdeadbeef d.flac\n";
    CHECK(atomic_write_file(state_path, recover, strlen(recover)) == 0);
    player_logic_init(&loaded, lib->count);
    queue_init(&lq);
    CHECK(player_logic_load_state_ex(&loaded, &lq, state_path, lib) == 0);
    CHECK(lq.count == 1 && lq.items[0].track_id == lib->items[3].id);
    CHECK(queue_resolve_track(&lq, 0, lib)->id == lib->items[3].id);
    queue_free(&lq);
    player_logic_free(&loaded);
}

int run_queue_tests(void)
{
    g_failures = 0;
    char tmpl[] = "/tmp/spotiplay_q_XXXXXX";
    char *tmp_dir = mkdtemp(tmpl);
    CHECK(tmp_dir != NULL);
    if (!tmp_dir)
        return g_failures;

    sp_library lib;
    make_lib(&lib, tmp_dir);
    test_queue_ops_and_bounds(&lib);
    test_queue_interrupts_and_resumes_playlist(&lib);
    test_queue_state_persistence_and_compat(&lib, tmp_dir);
    library_free(&lib);

    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmp_dir);
    (void)system(cmd);
    return g_failures;
}
