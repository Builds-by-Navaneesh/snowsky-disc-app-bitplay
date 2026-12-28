#include "core/atomic_io.h"
#include "core/library.h"
#include "core/lyrics.h"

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

static void test_parse_formats_multi_and_sort(void)
{
    /* Includes UTF-8 BOM, CRLF, metadata tags, out-of-order multi-timestamps, CJK UTF-8. */
    const char *sample =
        "\xEF\xBB\xBF"
        "[ti:Test Song]\r\n"
        "[ar:Artist]\r\n"
        "[al:Album]\r\n"
        "[00:20.5]Line two\r\n"
        "[00:05.25][00:40.125]Chorus\r\n"
        "[00:10]Line one\r\n"
        "[00:15.00]   \r\n"
        "[01:02.04]夜明けの歌\r\n";

    sp_lyrics lrc;
    lyrics_init(&lrc);
    CHECK(lyrics_parse(&lrc, sample, strlen(sample)) == 0);
    CHECK(lrc.loaded);
    CHECK(lrc.count == 6);

    CHECK(lrc.lines[0].time_ms == 5250 && strcmp(lrc.lines[0].text, "Chorus") == 0);
    CHECK(lrc.lines[1].time_ms == 10000 && strcmp(lrc.lines[1].text, "Line one") == 0);
    CHECK(lrc.lines[2].time_ms == 15000 && strcmp(lrc.lines[2].text, "") == 0);
    CHECK(lrc.lines[3].time_ms == 20500 && strcmp(lrc.lines[3].text, "Line two") == 0);
    CHECK(lrc.lines[4].time_ms == 40125 && strcmp(lrc.lines[4].text, "Chorus") == 0);
    CHECK(lrc.lines[5].time_ms == 62040 && strcmp(lrc.lines[5].text, "夜明けの歌") == 0);

    /* Binary search lookup across all boundaries. */
    CHECK(lyrics_find_active(&lrc, 0) == -1);
    CHECK(lyrics_find_active(&lrc, 5249) == -1);
    CHECK(lyrics_find_active(&lrc, 5250) == 0);
    CHECK(lyrics_find_active(&lrc, 9999) == 0);
    CHECK(lyrics_find_active(&lrc, 10000) == 1);
    CHECK(lyrics_find_active(&lrc, 25000) == 3);
    CHECK(lyrics_find_active(&lrc, 40125) == 4);
    CHECK(lyrics_find_active(&lrc, 999999) == 5);

    lyrics_free(&lrc);
}

static void test_offset_and_clamp(void)
{
    const char *pos_ofs = "[offset:+1500]\n[00:01.00]Early\n[00:05.00]Later\n";
    sp_lyrics lrc;
    lyrics_init(&lrc);
    CHECK(lyrics_parse(&lrc, pos_ofs, strlen(pos_ofs)) == 0);
    CHECK(lrc.offset_ms == 1500);
    CHECK(lrc.lines[0].time_ms == 0);    /* Clamped from -500 ms -> 0 */
    CHECK(lrc.lines[1].time_ms == 3500);
    lyrics_free(&lrc);

    const char *neg_ofs = "[offset:-500]\n[00:02.00]Delayed\n";
    lyrics_init(&lrc);
    CHECK(lyrics_parse(&lrc, neg_ofs, strlen(neg_ofs)) == 0);
    CHECK(lrc.offset_ms == -500);
    CHECK(lrc.lines[0].time_ms == 2500);
    lyrics_free(&lrc);
}

static void test_empty_and_sibling_fallback(void)
{
    sp_lyrics lrc;
    lyrics_init(&lrc);
    CHECK(lyrics_parse(&lrc, "", 0) == 0);
    CHECK(lrc.count == 0);
    CHECK(lyrics_find_active(&lrc, 1000) == -1);
    lyrics_free(&lrc);

    char tmpl[] = "/tmp/spotiplay_lrc_XXXXXX";
    char *tmp_dir = mkdtemp(tmpl);
    CHECK(tmp_dir != NULL);
    if (!tmp_dir)
        return;

    char lrc_path[512];
    snprintf(lrc_path, sizeof(lrc_path), "%s/MySong.LRC", tmp_dir);
    const char *body = "[00:01.00]First line\n[00:03.00]Second line\n";
    CHECK(atomic_write_file(lrc_path, body, strlen(body)) == 0);

    sp_library lib;
    memset(&lib, 0, sizeof(lib));
    strncpy(lib.music_root, tmp_dir, sizeof(lib.music_root) - 1);

    sp_track t;
    memset(&t, 0, sizeof(t));
    strncpy(t.rel_path, "MySong.flac", sizeof(t.rel_path) - 1);
    /* lrc_rel_path intentionally empty to test sibling case-insensitive fallback. */

    lyrics_init(&lrc);
    CHECK(lyrics_load_for_track(&lrc, &lib, &t) == 0);
    CHECK(lrc.count == 2);
    CHECK(strcmp(lrc.lines[1].text, "Second line") == 0);
    lyrics_free(&lrc);

    /* Missing .lrc returns -ENOENT cleanly. */
    strncpy(t.rel_path, "NoLyrics.flac", sizeof(t.rel_path) - 1);
    CHECK(lyrics_load_for_track(&lrc, &lib, &t) == -ENOENT);
    lyrics_free(&lrc);

    char cmd[256];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", tmp_dir);
    (void)system(cmd);
}

int run_lyrics_tests(void)
{
    g_failures = 0;
    test_parse_formats_multi_and_sort();
    test_offset_and_clamp();
    test_empty_and_sibling_fallback();
    return g_failures;
}
