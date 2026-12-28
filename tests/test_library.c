#include "core/atomic_io.h"
#include "core/library.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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

    /* Best-effort cleanup. */
    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmp_dir);
    (void)system(cmd);
    return g_failures;
}
