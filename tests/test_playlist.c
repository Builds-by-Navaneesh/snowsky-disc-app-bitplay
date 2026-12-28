#include "core/atomic_io.h"
#include "core/library.h"
#include "core/playlist.h"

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

static void make_test_lib(sp_library *lib, const char *tmp_dir)
{
    char idx_path[512];
    snprintf(idx_path, sizeof(idx_path), "%s/library.idx", tmp_dir);
    const char *idx =
        "SPOTIPLAY_IDX 1\n"
        "TRACK\t0000000000000001\ta.flac\tAlpha\tArt\tAlb\t1000\t44100\t\tE88D5A\t\n"
        "TRACK\t0000000000000002\tb.flac\tBeta\tArt\tAlb\t2000\t44100\tcov1\t33AAFF\t\n"
        "TRACK\t0000000000000003\tm.flac\tMiddle\tArt\tAlb\t3000\t44100\tcov2\tFF5500\t\n"
        "TRACK\t0000000000000004\tz.flac\tZebra\tArt\tAlb\t4000\t44100\t\t11CC88\t\n";
    CHECK(atomic_write_file(idx_path, idx, strlen(idx)) == 0);
    CHECK(library_load_index(lib, idx_path, tmp_dir, tmp_dir) == 0);
}

static void test_crud_and_virtual_protection(sp_playlist_store *st)
{
    uint32_t id1 = 0, id2 = 0;
    CHECK(playlists_create(st, "   ", &id1) == -EINVAL);
    CHECK(playlists_create(st, "  Night\tDrive\\Mix  ", &id1) == 0 && id1 == 1);
    CHECK(playlists_create(st, "Workout", &id2) == 0 && id2 == 2);
    CHECK(st->count == 2);

    /* Virtual ID 0 (All Songs) cannot be renamed/deleted/edited. */
    CHECK(playlists_rename(st, SP_PLAYLIST_ALL_ID, "Bad") == -EINVAL);
    CHECK(playlists_delete(st, SP_PLAYLIST_ALL_ID) == -EINVAL);
    CHECK(playlists_find(st, SP_PLAYLIST_ALL_ID) == NULL);

    CHECK(playlists_rename(st, id2, "Gym") == 0);
    CHECK(strcmp(playlists_find_const(st, id2)->name, "Gym") == 0);
    CHECK(playlists_rename(st, id2, "   ") == -EINVAL);

    CHECK(playlists_delete(st, id2) == 0);
    CHECK(playlists_delete(st, id2) == -ENOENT);
    CHECK(st->count == 1);
}

static void test_order_preservation_and_reorder(const sp_library *lib, const char *tmp_dir)
{
    sp_playlist_store st;
    playlists_init(&st);

    uint32_t pid = 0;
    CHECK(playlists_create(&st, "My\tCustom\nOrder\\", &pid) == 0);

    /* Deliberately non-alphabetical insertion order: Zebra, Alpha, Middle, Beta. */
    CHECK(playlists_add_track(&st, pid, &lib->items[3]) == 0); /* Zebra (4) */
    CHECK(playlists_add_track(&st, pid, &lib->items[0]) == 0); /* Alpha (1) */
    CHECK(playlists_add_track(&st, pid, &lib->items[2]) == 0); /* Middle (3) */
    CHECK(playlists_add_track(&st, pid, &lib->items[1]) == 0); /* Beta (2) */
    /* Reject exact duplicate in same playlist. */
    CHECK(playlists_add_track(&st, pid, &lib->items[0]) == -EEXIST);

    const sp_playlist *pl = playlists_find_const(&st, pid);
    CHECK(pl->count == 4);
    CHECK(pl->items[0].track_id == 4 && pl->items[1].track_id == 1 &&
          pl->items[2].track_id == 3 && pl->items[3].track_id == 2);

    /* Lead track with cover skips Zebra (no cover) -> Middle (cov2)! */
    const sp_track *lead = playlists_lead_track_with_cover(&st, pid, lib);
    CHECK(lead && lead->id == 3);

    /* Move forward: 0 (Zebra) -> 2 => Alpha, Middle, Zebra, Beta. */
    CHECK(playlists_move(&st, pid, 0, 2) == 0);
    CHECK(pl->items[0].track_id == 1 && pl->items[1].track_id == 3 &&
          pl->items[2].track_id == 4 && pl->items[3].track_id == 2);

    /* Move backward: 3 (Beta) -> 1 => Alpha, Beta, Middle, Zebra. */
    CHECK(playlists_move(&st, pid, 3, 1) == 0);
    CHECK(pl->items[0].track_id == 1 && pl->items[1].track_id == 2 &&
          pl->items[2].track_id == 3 && pl->items[3].track_id == 4);

    /* Up/down helpers + boundaries. */
    CHECK(playlists_move_up(&st, pid, 0) == 0);
    CHECK(playlists_move_down(&st, pid, 3) == 0);
    CHECK(playlists_move_up(&st, pid, 2) == 0); /* Middle swaps above Beta */
    CHECK(pl->items[1].track_id == 3 && pl->items[2].track_id == 2);
    CHECK(playlists_move_down(&st, pid, 0) == 0); /* Alpha swaps below Middle */
    CHECK(pl->items[0].track_id == 3 && pl->items[1].track_id == 1 &&
          pl->items[2].track_id == 2 && pl->items[3].track_id == 4);

    /* Atomic save & reload preserves exact escaped name AND exact non-alpha order. */
    char pl_path[512];
    snprintf(pl_path, sizeof(pl_path), "%s/playlists.dat", tmp_dir);
    CHECK(playlists_save(&st, pl_path) == 0);

    char tmp_path[520];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", pl_path);
    struct stat sb;
    CHECK(stat(tmp_path, &sb) != 0);
    playlists_free(&st);

    sp_playlist_store loaded;
    playlists_init(&loaded);
    CHECK(playlists_load(&loaded, pl_path, lib) == 0);
    CHECK(loaded.count == 1);
    const sp_playlist *lpl = playlists_find_const(&loaded, pid);
    CHECK(lpl != NULL);
    CHECK(strcmp(lpl->name, "My\tCustom\nOrder\\") == 0);
    CHECK(lpl->count == 4);
    CHECK(lpl->items[0].track_id == 3 && lpl->items[1].track_id == 1 &&
          lpl->items[2].track_id == 2 && lpl->items[3].track_id == 4);

    /* Remove middle item (index 1 = Alpha) preserves exact order of remaining items. */
    CHECK(playlists_remove_at(&loaded, pid, 1) == 0);
    CHECK(lpl->count == 3);
    CHECK(lpl->items[0].track_id == 3 && lpl->items[1].track_id == 2 &&
          lpl->items[2].track_id == 4);

    /* Save and reload again to test deletion persistence. */
    CHECK(playlists_save(&loaded, pl_path) == 0);
    playlists_free(&loaded);

    playlists_init(&loaded);
    CHECK(playlists_load(&loaded, pl_path, lib) == 0);
    CHECK(playlists_track_count(&loaded, pid, lib) == 3);
    CHECK(playlists_resolve_track(&loaded, pid, 0, lib)->id == 3);
    CHECK(playlists_resolve_track(&loaded, pid, 1, lib)->id == 2);
    CHECK(playlists_resolve_track(&loaded, pid, 2, lib)->id == 4);
    CHECK(playlists_find_track_pos(&loaded, pid, 4, lib) == 2);
    playlists_free(&loaded);
}

static void test_path_recovery_on_hash_mismatch(const sp_library *lib, const char *tmp_dir)
{
    char pl_path[512];
    snprintf(pl_path, sizeof(pl_path), "%s/recover.dat", tmp_dir);
    const char *raw =
        "SPOTIPLAY_PL 1\n"
        "PL\t5\tRecovered\t\n"
        "ITEM\tdeadbeefdeadbeef\tz.flac\n"
        "END\n";
    CHECK(atomic_write_file(pl_path, raw, strlen(raw)) == 0);

    sp_playlist_store st;
    playlists_init(&st);
    CHECK(playlists_load(&st, pl_path, lib) == 0);
    const sp_playlist *pl = playlists_find_const(&st, 5);
    CHECK(pl && pl->count == 1 && pl->items[0].track_id == 4);
    CHECK(playlists_resolve_track(&st, 5, 0, lib)->id == 4);
    playlists_free(&st);
}

int run_playlist_tests(void)
{
    g_failures = 0;
    char tmpl[] = "/tmp/spotiplay_pl_XXXXXX";
    char *tmp_dir = mkdtemp(tmpl);
    CHECK(tmp_dir != NULL);
    if (!tmp_dir)
        return g_failures;

    sp_library lib;
    make_test_lib(&lib, tmp_dir);

    sp_playlist_store st;
    playlists_init(&st);
    test_crud_and_virtual_protection(&st);
    playlists_free(&st);

    test_order_preservation_and_reorder(&lib, tmp_dir);
    test_path_recovery_on_hash_mismatch(&lib, tmp_dir);

    library_free(&lib);
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmp_dir);
    (void)system(cmd);
    return g_failures;
}
