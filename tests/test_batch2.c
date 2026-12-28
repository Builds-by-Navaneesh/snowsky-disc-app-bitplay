#include "core/browse.h"
#include "core/library.h"
#include "core/liked.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int check(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL [batch2]: %s\n", msg);
        return 1;
    }
    return 0;
}

static void fake_meta(sp_library *lib, const char *abs_path, sp_track *t, void *ud)
{
    (void)abs_path;
    (void)ud;
    if (strstr(t->rel_path, "new_song.wav")) {
        library_track_set_meta(lib, t, "New Title", "New Artist", "New Album");
        t->duration_ms = 12345;
        t->sample_rate = 44100;
    }
}

int run_batch2_tests(void)
{
    int fails = 0;

    /* 1. Build a small in-memory library. */
    sp_library lib;
    memset(&lib, 0, sizeof(lib));
    strcpy(lib.music_root, "/tmp/sp_b2_music");

    library_add_track(&lib, library_hash_path("a/01.flac"), "a/01.flac",
                      "Midnight Drift", "Aurora", "Night Tales", 0, 0,
                      "1111111111111111", SPOTIPLAY_DEFAULT_ACCENT, "", NULL);
    library_add_track(&lib, library_hash_path("a/02.flac"), "a/02.flac",
                      "Quiet Harbor", "Aurora", "Night Tales", 0, 0,
                      "", SPOTIPLAY_DEFAULT_ACCENT, "", NULL);
    library_add_track(&lib, library_hash_path("b/01.mp3"), "b/01.mp3",
                      "Solar Flare", "Beacon", "Daybreak", 0, 0,
                      "", SPOTIPLAY_DEFAULT_ACCENT, "", NULL);

    /* 2. Liked toggle + atomic save/load. */
    sp_liked_store liked, liked2;
    liked_init(&liked);
    liked_init(&liked2);
    fails += check(!liked_contains(&liked, lib.items[0].id), "initially unliked");
    fails += check(liked_toggle(&liked, &lib.items[0]) == true, "toggle likes track 0");
    fails += check(liked_toggle(&liked, &lib.items[2]) == true, "toggle likes track 2");
    fails += check(liked.count == 2, "liked count == 2");
    const char *lp = "/tmp/sp_b2_liked.dat";
    fails += check(liked_save(&liked, lp) == 0, "save liked.dat");
    fails += check(liked_load(&liked2, lp, &lib) == 0, "load liked.dat");
    unlink(lp);
    fails += check(liked2.count == 2 && liked2.items[0].track_id == lib.items[0].id, "liked order preserved");
    fails += check(liked_toggle(&liked2, &lib.items[0]) == false && liked2.count == 1, "toggle unlikes");
    liked_free(&liked);
    liked_free(&liked2);

    /* 3. Browse by artist & album + search. */
    sp_browse_list groups;
    browse_list_init(&groups);
    fails += check(browse_build_groups(&lib, SP_BROWSE_ARTISTS, &groups) == 0, "group artists");
    fails += check(groups.count == 2, "2 artists");
    fails += check(strcmp(groups.items[0].name, "Aurora") == 0 && groups.items[0].track_count == 2, "Aurora x2");
    fails += check(strcmp(groups.items[0].cover_hash, "1111111111111111") == 0, "artist cover preserved");

    sp_index_list idxs;
    index_list_init(&idxs);
    fails += check(browse_collect_group_tracks(&lib, SP_BROWSE_ALBUMS, "night tales", &idxs) == 0 && idxs.count == 2, "collect album CI");
    fails += check(browse_search_tracks(&lib, "beacon", &idxs) == 0 && idxs.count == 1 && idxs.indices[0] == 2, "search artist CI");
    fails += check(browse_search_tracks(&lib, "HARBOR", &idxs) == 0 && idxs.count == 1 && idxs.indices[0] == 1, "search title CI");
    fails += check(browse_search_tracks(&lib, "daybreak", &idxs) == 0 && idxs.count == 1 && idxs.indices[0] == 2, "search album CI");
    fails += check(browse_search_tracks(&lib, "nonexistent", &idxs) == 0 && idxs.count == 0, "search no hit");
    index_list_free(&idxs);
    browse_list_free(&groups);
    library_free(&lib);

    /* 4. Non-destructive rescan merge preserving existing cover/accent & probing new file tags. */
    const char *dir = "/tmp/sp_b2_rescan";
    mkdir(dir, 0755);
    char f1[128], f2[128], idxf[128];
    snprintf(f1, sizeof(f1), "%s/existing.wav", dir);
    snprintf(f2, sizeof(f2), "%s/new_song.wav", dir);
    snprintf(idxf, sizeof(idxf), "%s/library.idx", dir);
    FILE *fp = fopen(f1, "wb"); if (fp) fclose(fp);
    fp = fopen(f2, "wb"); if (fp) fclose(fp);

    sp_library merged;
    memset(&merged, 0, sizeof(merged));
    strcpy(merged.music_root, dir);
    strcpy(merged.data_dir, dir);
    library_add_track(&merged, library_hash_path("existing.wav"), "existing.wav",
                      "Baked Title", "", "", 0, 0, "abcdef0123456789", 0x112233U, "", NULL);

    size_t added = 0;
    fails += check(library_rescan_merge(&merged, fake_meta, NULL, &added) == 0, "rescan merge");
    fails += check(added == 1 && merged.count == 2, "added exactly 1 new song");
    fails += check(strcmp(merged.items[0].title, "Baked Title") == 0 &&
                   strcmp(merged.items[0].cover_hash, "abcdef0123456789") == 0,
                   "existing track untouched");
    fails += check(strcmp(merged.items[1].title, "New Title") == 0 &&
                   strcmp(merged.items[1].artist, "New Artist") == 0 &&
                   strcmp(merged.items[1].album, "New Album") == 0,
                   "new track got probed metadata");
    fails += check(library_save_index(&merged, idxf) == 0, "save merged library.idx");
    library_free(&merged);

    sp_library reloaded;
    fails += check(library_load_index(&reloaded, idxf, dir, dir) == 0 && reloaded.count == 2, "reload merged index");
    library_free(&reloaded);

    unlink(f1); unlink(f2); unlink(idxf); rmdir(dir);
    return fails;
}
