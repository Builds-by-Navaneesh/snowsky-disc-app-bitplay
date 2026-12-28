#include "core/atomic_io.h"
#include "core/library.h"
#include "core/playlist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int g_failures;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

static void test_path_stem(void)
{
    char buf[128];
    library_path_stem("Album/01 - Hello.flac", buf, sizeof(buf));
    CHECK(strcmp(buf, "01 - Hello") == 0);

    library_path_stem("track.name.mp3", buf, sizeof(buf));
    CHECK(strcmp(buf, "track.name") == 0);

    library_path_stem("noext", buf, sizeof(buf));
    CHECK(strcmp(buf, "noext") == 0);

    library_path_stem(".hidden", buf, sizeof(buf));
    CHECK(strcmp(buf, ".hidden") == 0);
}

static void test_audio_ext(void)
{
    CHECK(library_is_audio_ext("song.flac"));
    CHECK(library_is_audio_ext("song.MP3"));
    CHECK(library_is_audio_ext("song.WaV"));
    CHECK(!library_is_audio_ext("cover.jpg"));
    CHECK(!library_is_audio_ext("notes.lrc"));
    CHECK(!library_is_audio_ext(".mp3"));
}

static void test_atomic_io_roundtrip(const char *tmp_dir)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/atomic_test.txt", tmp_dir);

    const char *first = "hello world";
    CHECK(atomic_write_file(path, first, strlen(first)) == 0);
    size_t len = 0;
    char *got = read_entire_file(path, 1024, &len);
    CHECK(got != NULL && len == strlen(first) && strcmp(got, first) == 0);
    free(got);

    const char *second = "updated payload";
    CHECK(atomic_write_file(path, second, strlen(second)) == 0);
    got = read_entire_file(path, 1024, &len);
    CHECK(got != NULL && len == strlen(second) && strcmp(got, second) == 0);
    free(got);

    /* Temp file should not remain after rename. */
    char tmp_path[520];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    struct stat st;
    CHECK(stat(tmp_path, &st) != 0);

    /* Fresh install: atomic_write_file auto-creates missing parent directories. */
    char nested[600];
    snprintf(nested, sizeof(nested), "%s/fresh/data/state.dat", tmp_dir);
    CHECK(atomic_write_file(nested, "ok", 2) == 0);
    got = read_entire_file(nested, 64, &len);
    CHECK(got != NULL && len == 2 && strcmp(got, "ok") == 0);
    free(got);
}

static void test_index_load_and_fallbacks(const char *tmp_dir)
{
    char idx_path[512];
    snprintf(idx_path, sizeof(idx_path), "%s/library.idx", tmp_dir);

    const char *idx =
        "SPOTIPLAY_IDX 1\n"
        "TRACK\t0123456789abcdef\tRock/Song\\tOne.flac\tSong One\tThe Band\tFirst Album\t215000\t44100\tabcdef0123456789\t33AAFF\tRock/Song\\tOne.lrc\n"
        "TRACK\tnothex\tNoTag/Demo Song.mp3\t\t\t\t0\t0\t\tBAD\t\n";
    CHECK(atomic_write_file(idx_path, idx, strlen(idx)) == 0);

    sp_library lib;
    CHECK(library_load_index(&lib, idx_path, tmp_dir, "/tmp/sdcard/Music") == 0);
    CHECK(lib.loaded_from_index);
    CHECK(lib.count == 2);

    const sp_track *t0 = &lib.items[0];
    CHECK(t0->id == 0x0123456789abcdefULL);
    CHECK(strcmp(t0->rel_path, "Rock/Song\tOne.flac") == 0);
    CHECK(strcmp(t0->title, "Song One") == 0);
    CHECK(strcmp(t0->artist, "The Band") == 0);
    CHECK(strcmp(t0->album, "First Album") == 0);
    CHECK(t0->duration_ms == 215000);
    CHECK(t0->sample_rate == 44100);
    CHECK(strcmp(t0->cover_hash, "abcdef0123456789") == 0);
    CHECK(t0->accent_rgb == 0x33AAFFU);
    CHECK(strcmp(t0->lrc_rel_path, "Rock/Song\tOne.lrc") == 0);
    CHECK(library_find_by_id(&lib, t0->id) == t0);
    CHECK(library_find_by_path(&lib, t0->rel_path) == t0);

    const sp_track *t1 = &lib.items[1];
    CHECK(t1->id == library_hash_path("NoTag/Demo Song.mp3"));
    CHECK(strcmp(t1->title, "Demo Song") == 0);
    CHECK(strcmp(library_track_artist(t1), "Unknown Artist") == 0);
    CHECK(t1->accent_rgb == SPOTIPLAY_DEFAULT_ACCENT);

    library_free(&lib);
}

static void touch_file(const char *path)
{
    FILE *fp = fopen(path, "wb");
    if (fp)
        fclose(fp);
}

static void test_scan_dir_fallback(const char *tmp_dir)
{
    char music_dir[512];
    char sub_dir[540];
    char hidden_dir[540];
    char p[600];
    snprintf(music_dir, sizeof(music_dir), "%s/Music", tmp_dir);
    snprintf(sub_dir, sizeof(sub_dir), "%s/Album", music_dir);
    snprintf(hidden_dir, sizeof(hidden_dir), "%s/.trash", music_dir);
    CHECK(mkdir(music_dir, 0755) == 0);
    CHECK(mkdir(sub_dir, 0755) == 0);
    CHECK(mkdir(hidden_dir, 0755) == 0);

    snprintf(p, sizeof(p), "%s/02 Two.mp3", sub_dir);
    touch_file(p);
    snprintf(p, sizeof(p), "%s/02 Two.lrc", sub_dir);
    touch_file(p);
    snprintf(p, sizeof(p), "%s/01 One.flac", music_dir);
    touch_file(p);
    snprintf(p, sizeof(p), "%s/cover.jpg", sub_dir);
    touch_file(p);
    snprintf(p, sizeof(p), "%s/ignored.mp3", hidden_dir);
    touch_file(p);

    sp_library lib;
    CHECK(library_scan_dir(&lib, tmp_dir, music_dir) == 0);
    CHECK(!lib.loaded_from_index);
    CHECK(lib.count == 2);
    CHECK(strcmp(lib.items[0].title, "01 One") == 0);
    CHECK(strcmp(lib.items[1].title, "02 Two") == 0);
    CHECK(strcmp(lib.items[1].lrc_rel_path, "Album/02 Two.lrc") == 0);
    library_free(&lib);
}

static void test_root_scan_and_folder_playlists(const char *tmp_dir)
{
    char sd[512], fa[560], fb[560], apps[560], imp[560], exp[560], p[640];
    snprintf(sd, sizeof(sd), "%s/sdroot", tmp_dir);
    snprintf(fa, sizeof(fa), "%s/Folder A", sd);
    snprintf(fb, sizeof(fb), "%s/Folder B", sd);
    snprintf(apps, sizeof(apps), "%s/apps", sd);
    snprintf(imp, sizeof(imp), "%s/playlists import", sd);
    snprintf(exp, sizeof(exp), "%s/playlists export", sd);
    mkdir(sd, 0755);
    mkdir(fa, 0755);
    mkdir(fb, 0755);
    mkdir(apps, 0755);
    mkdir(imp, 0755);
    mkdir(exp, 0755);

    snprintf(p, sizeof(p), "%s/a1.flac", fa); touch_file(p);
    snprintf(p, sizeof(p), "%s/a2.mp3", fa); touch_file(p);
    snprintf(p, sizeof(p), "%s/b1.wav", fb); touch_file(p);
    snprintf(p, sizeof(p), "%s/loose.flac", sd); touch_file(p);
    snprintf(p, sizeof(p), "%s/ignore_app.mp3", apps); touch_file(p);
    snprintf(p, sizeof(p), "%s/ignore_imp.mp3", imp); touch_file(p);
    snprintf(p, sizeof(p), "%s/ignore_exp.mp3", exp); touch_file(p);

    sp_library lib;
    CHECK(library_scan_dir(&lib, tmp_dir, sd) == 0);
    CHECK(lib.count == 4); /* a1, a2, b1, loose — apps/imports/exports skipped */

    sp_playlist_store pls;
    playlists_init(&pls);
    size_t created = 0, added = 0;
    CHECK(playlists_sync_folders(&pls, &lib, &created, &added) == 0);
    CHECK(created == 2);
    CHECK(added == 3); /* loose.flac stays in All songs only */
    CHECK(pls.count == 2);
    CHECK(strcmp(pls.items[0].name, "Folder A") == 0 && pls.items[0].count == 2);
    CHECK(strcmp(pls.items[1].name, "Folder B") == 0 && pls.items[1].count == 1);

    /* Reorder Folder A, add a3.flac, rescan -> preserves custom order, appends a3, no dupes. */
    CHECK(playlists_move(&pls, pls.items[0].id, 1, 0) == 0);
    snprintf(p, sizeof(p), "%s/a3.flac", fa); touch_file(p);
    size_t new_tracks = 0;
    CHECK(library_rescan_merge(&lib, NULL, NULL, &new_tracks) == 0 && new_tracks == 1);
    CHECK(playlists_sync_folders(&pls, &lib, &created, &added) == 0);
    CHECK(created == 0);
    CHECK(added == 1);
    CHECK(pls.items[0].count == 3);
    CHECK(strcmp(pls.items[0].items[0].rel_path, "Folder A/a2.mp3") == 0);
    CHECK(strcmp(pls.items[0].items[1].rel_path, "Folder A/a1.flac") == 0);
    CHECK(strcmp(pls.items[0].items[2].rel_path, "Folder A/a3.flac") == 0);

    playlists_free(&pls);
    library_free(&lib);
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static void test_large_scale_60k(const char *tmp_dir)
{
    enum { N_FOLDERS = 1000, PER_FOLDER = 60, TOTAL = N_FOLDERS * PER_FOLDER };
    sp_library lib;
    memset(&lib, 0, sizeof(lib));
    snprintf(lib.music_root, sizeof(lib.music_root), "%s/sd60k", tmp_dir);
    snprintf(lib.data_dir, sizeof(lib.data_dir), "%s", tmp_dir);

    double t0 = now_ms();
    char rel[128], title[64], artist[64], album[64];
    for (int f = 0; f < N_FOLDERS; ++f) {
        snprintf(artist, sizeof(artist), "Artist %04d", f);
        snprintf(album, sizeof(album), "Album %04d", f);
        for (int s = 0; s < PER_FOLDER; ++s) {
            snprintf(rel, sizeof(rel), "Folder_%04d/track_%02d.flac", f, s);
            snprintf(title, sizeof(title), "Track %02d of %04d", s, f);
            int rc = library_add_track(&lib, library_hash_path(rel), rel, title,
                                       artist, album, 210000U + (uint32_t)s, 48000U,
                                       "0123456789abcdef", 0xFF3B3BU, "", NULL);
            if (rc != 0) {
                CHECK(rc == 0);
                library_free(&lib);
                return;
            }
        }
    }
    double t_build = now_ms() - t0;
    CHECK(lib.count == TOTAL);

    /* Streaming save + streaming reload. */
    char idx_path[512];
    snprintf(idx_path, sizeof(idx_path), "%s/library_60k.idx", tmp_dir);
    double t1 = now_ms();
    CHECK(library_save_index(&lib, idx_path) == 0);
    double t_save = now_ms() - t1;

    sp_library loaded;
    double t2 = now_ms();
    CHECK(library_load_index(&loaded, idx_path, tmp_dir, lib.music_root) == 0);
    double t_load = now_ms() - t2;
    CHECK(loaded.count == TOTAL);

    /* Verify O(1) lookups across boundaries + missing keys. */
    const int probes[] = { 0, 1, 12345, 33333, 59998, 59999 };
    double t3 = now_ms();
    for (size_t i = 0; i < sizeof(probes) / sizeof(probes[0]); ++i) {
        int idx = probes[i];
        const sp_track *orig = &lib.items[idx];
        const sp_track *by_id = library_find_by_id(&loaded, orig->id);
        const sp_track *by_p = library_find_by_path(&loaded, orig->rel_path);
        CHECK(by_id != NULL && by_p == by_id);
        CHECK(strcmp(by_id->title, orig->title) == 0);
        CHECK(strcmp(by_id->artist, orig->artist) == 0);
        CHECK(strcmp(by_id->album, orig->album) == 0);
        CHECK(by_id->duration_ms == orig->duration_ms);
        CHECK(library_index_by_id(&loaded, orig->id) == idx);
    }
    CHECK(library_find_by_id(&loaded, 0xDEADBEEFULL) == NULL);
    CHECK(library_find_by_path(&loaded, "NoSuchFolder/nope.flac") == NULL);
    double t_lookup = now_ms() - t3;

    /* Folder playlist sync on 60k tracks / 1,000 folders (run twice -> idempotent). */
    sp_playlist_store pls;
    playlists_init(&pls);
    size_t created = 0, added = 0;
    double t4 = now_ms();
    CHECK(playlists_sync_folders(&pls, &loaded, &created, &added) == 0);
    double t_sync1 = now_ms() - t4;
    CHECK(created == N_FOLDERS);
    CHECK(added == TOTAL);
    CHECK(pls.count == N_FOLDERS);

    double t5 = now_ms();
    CHECK(playlists_sync_folders(&pls, &loaded, &created, &added) == 0);
    double t_sync2 = now_ms() - t5;
    CHECK(created == 0 && added == 0 && pls.count == N_FOLDERS);

    printf("[scale-60k] sizeof(sp_track)=%zu B | build=%.1f ms save=%.1f ms load=%.1f ms lookup=%.3f ms sync1=%.1f ms sync2=%.1f ms\n",
           sizeof(sp_track), t_build, t_save, t_load, t_lookup, t_sync1, t_sync2);

    playlists_free(&pls);
    library_free(&loaded);
    library_free(&lib);
}

int run_library_tests(void)
{
    g_failures = 0;
    char tmpl[] = "/tmp/spotiplay_test_XXXXXX";
    char *tmp_dir = mkdtemp(tmpl);
    CHECK(tmp_dir != NULL);
    if (!tmp_dir)
        return g_failures;

    test_path_stem();
    test_audio_ext();
    test_atomic_io_roundtrip(tmp_dir);
    test_index_load_and_fallbacks(tmp_dir);
    test_scan_dir_fallback(tmp_dir);
    test_root_scan_and_folder_playlists(tmp_dir);
    test_large_scale_60k(tmp_dir);

    /* Best-effort cleanup. */
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmp_dir);
    (void)system(cmd);
    return g_failures;
}
