#include "core/atomic_io.h"
#include "core/library.h"
#include "core/m3u.h"
#include "core/playlist.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_failures;

static void check(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL [csv]: %s\n", msg);
        ++g_failures;
    }
}

static void add_mock_track(sp_library *lib, const char *rel, const char *title,
                           const char *artist, uint32_t dur_ms)
{
    sp_track *grown = realloc(lib->items, (lib->count + 1) * sizeof(*grown));
    if (!grown) return;
    lib->items = grown;
    sp_track *t = &lib->items[lib->count++];
    memset(t, 0, sizeof(*t));
    snprintf(t->rel_path, sizeof(t->rel_path), "%s", rel);
    snprintf(t->title, sizeof(t->title), "%s", title ? title : "");
    snprintf(t->artist, sizeof(t->artist), "%s", artist ? artist : "");
    t->id = library_hash_path(t->rel_path);
    t->duration_ms = dur_ms;
}

static int write_text(const char *path, const char *text)
{
    return atomic_write_file(path, text, strlen(text));
}

static char *read_text(const char *path)
{
    size_t n = 0;
    return read_entire_file(path, 65536, &n);
}

static void test_picker_lists_csv_with_m3u(const char *music_dir, const char *pl_dir)
{
    char p1[640], p2[640], p3[640];
    snprintf(p1, sizeof(p1), "%s/alpha.m3u8", pl_dir);
    snprintf(p2, sizeof(p2), "%s/Beta.csv", pl_dir);
    snprintf(p3, sizeof(p3), "%s/gamma.m3u", pl_dir);
    write_text(p1, "#EXTM3U\n");
    write_text(p2, "Track Name,Artist Name(s),Duration (ms)\n");
    write_text(p3, "#EXTM3U\n");

    sp_m3u_file_list files;
    check(m3u_list_files(music_dir, &files) == 0, "m3u_list_files succeeds");
    check(files.count == 3, "lists .csv alongside .m3u and .m3u8");
    if (files.count == 3) {
        check(strcmp(files.names[0], "alpha.m3u8") == 0, "sorted item 0 alpha.m3u8");
        check(strcmp(files.names[1], "Beta.csv") == 0, "sorted item 1 Beta.csv");
        check(strcmp(files.names[2], "gamma.m3u") == 0, "sorted item 2 gamma.m3u");
    }
    m3u_file_list_free(&files);
}

static void test_headers_rfc4180_and_artists(const char *pl_dir)
{
    sp_library lib = { 0 };
    add_mock_track(&lib, "a.flac", "São Paulo", "The Weeknd", 301000);
    add_mock_track(&lib, "b.flac", "Overtaken - Epic Version (from \"One Piece\")",
                   "Samuel Kim", 141146);
    add_mock_track(&lib, "c.flac", "FE!N", "Travis Scott ft. Playboi Carti", 191700);
    add_mock_track(&lib, "d.flac", "Thunderstruck", "AC/DC", 292000);
    add_mock_track(&lib, "e.flac", "The Boxer", "Simon & Garfunkel", 308000);
    add_mock_track(&lib, "f.flac", "Alive", "Pearl Jam", 340000);
    add_mock_track(&lib, "g.flac", "Roses", "SAINt JHN", 176840);
    add_mock_track(&lib, "h.flac", "Neon Song", "Artist One", 200000);
    add_mock_track(&lib, "i.flac", "Live at Wembley", "Queen", 250000);
    add_mock_track(&lib, "j.flac", "Explicit Track", "Singer", 180000);
    add_mock_track(&lib, "k.flac", "Unknown Dur Song", "Someone", 0);
    add_mock_track(&lib, "l.flac", "Comma Artist Song", "Tyler, The Creator", 210000);
    add_mock_track(&lib, "m.flac", "Bonus Song", "Band", 205000);

    /* Reordered headers, UTF-8 BOM, CRLF, quoted commas, doubled quotes, multiline unused cell. */
    const char *csv =
        "\xEF\xBB\xBF"
        "Duration (ms),Notes,Artist Name(s),Album Name,Track Name\r\n"
        /* Multi-artist Exportify ';' + feat. suffix stripped (Pass 2, within 3 s). */
        "301623,\"Line 1\nLine 2\",\"The Weeknd;Anitta\",\"Hurry Up Tomorrow\",\"São Paulo (feat. Anitta)\"\r\n"
        /* Doubled quotes inside quoted title + commas inside Album Name. */
        "141146,\"\",\"Samuel Kim\",\"Vol. 1, Pt. II\",\"Overtaken - Epic Version (from \"\"One Piece\"\")\"\r\n"
        /* Local tag uses 'ft.'; CSV lists only second artist. */
        "191700,\"\",\"Playboi Carti\",\"UTOPIA\",\"FE!N\"\r\n"
        /* '/' and '&' must NOT split. */
        "292000,\"\",\"AC\",\"Razors Edge\",\"Thunderstruck\"\r\n"
        "308000,\"\",\"Simon\",\"Bridge\",\"The Boxer\"\r\n"
        "292000,\"\",\"AC/DC\",\"Razors Edge\",\"Thunderstruck\"\r\n"
        "308000,\"\",\"Simon & Garfunkel\",\"Bridge\",\"The Boxer\"\r\n"
        /* Whole-word variant guard: "Alive" must NOT be treated as "live"! */
        "340500,\"\",\"Pearl Jam\",\"Ten\",\"Alive - Remastered 2011\"\r\n"
        /* Variant guard: Remix must NOT match original even with same duration. */
        "176840,\"\",\"SAINt JHN;Imanbek\",\"Roses\",\"Roses - Imanbek Remix\"\r\n"
        /* Variant guard: Live must NOT match original. */
        "200000,\"\",\"Artist One\",\"Live\",\"Neon Song (Live)\"\r\n"
        /* Both sides have "live" -> stripping Remastered 2011 STILL matches! */
        "251000,\"\",\"Queen\",\"Wembley\",\"Live at Wembley - Remastered 2011\"\r\n"
        /* Explicit must NOT be stripped. */
        "180000,\"\",\"Singer\",\"Alb\",\"Explicit Track (Explicit)\"\r\n"
        /* Pass 2 requires BOTH durations known -> local duration_ms == 0 rejected! */
        "200000,\"\",\"Someone\",\"Alb\",\"Unknown Dur Song - Remastered 2011\"\r\n"
        /* Full artist string checked before splitting preserves "Tyler, The Creator". */
        "210000,\"\",\"Tyler, The Creator\",\"Igor\",\"Comma Artist Song\"\r\n"
        /* Bonus Track stripped (Pass 2, within 3 s). */
        "204000,\"\",\"Band\",\"Alb\",\"Bonus Song (Bonus Track)\"\r\n"
        /* Duplicate of São Paulo -> counted in skipped, NOT in -missing.txt. */
        "301623,\"\",\"The Weeknd;Anitta\",\"Hurry Up Tomorrow\",\"São Paulo (feat. Anitta)\"\r\n"
        /* Suffix matches title but duration off by 5 s (> 3 s) -> rejected! */
        "210000,\"\",\"Band\",\"Alb\",\"Bonus Song - Bonus Track\"\r\n";

    char csv_path[640], miss_path[640];
    snprintf(csv_path, sizeof(csv_path), "%s/Mix.csv", pl_dir);
    snprintf(miss_path, sizeof(miss_path), "%s/Mix-missing.txt", pl_dir);
    check(write_text(csv_path, csv) == 0, "wrote Mix.csv");

    sp_playlist_store store;
    playlists_init(&store);
    sp_m3u_import_result res;
    int rc = m3u_import_file(csv_path, &lib, &store, &res);
    check(rc == 0, "Mix.csv import succeeds");
    check(store.count == 1, "created exactly 1 playlist");
    check(strcmp(res.playlist_name, "Mix") == 0, "playlist named Mix");
    /* Expected matched (9):
     *   a (São Paulo), b (Overtaken), c (FE!N), d (AC/DC), e (Simon & Garfunkel),
     *   f (Alive), i (Live at Wembley), l (Comma Artist Song), m (Bonus Song).
     * Expected unmatched (7):
     *   AC Thunderstruck, Simon The Boxer, Roses Remix, Neon Song (Live),
     *   Explicit Track (Explicit), Unknown Dur Song - Remastered 2011,
     *   Bonus Song - Bonus Track (5s off).
     * Expected duplicate (1): São Paulo duplicate. => skipped = 8. */
    check(res.added == 9, "added == 9");
    check(res.unmatched == 7, "unmatched == 7");
    check(res.skipped == 8, "skipped == 8 (7 unmatched + 1 dup)");
    check(res.missing_path[0] != '\0', "missing_path populated");

    if (store.count == 1) {
        const sp_playlist *pl = &store.items[0];
        const char *expected_order[9] = {
            "a.flac", "b.flac", "c.flac", "d.flac", "e.flac",
            "f.flac", "i.flac", "l.flac", "m.flac"
        };
        check(pl->count == 9, "playlist count == 9");
        for (size_t k = 0; k < 9 && k < pl->count; ++k) {
            check(strcmp(pl->items[k].rel_path, expected_order[k]) == 0,
                  "CSV row order preserved");
        }
    }

    char *miss_txt = read_text(miss_path);
    check(miss_txt != NULL, "Mix-missing.txt created");
    if (miss_txt) {
        check(strstr(miss_txt, "AC - Thunderstruck") != NULL, "missing includes AC");
        check(strstr(miss_txt, "Simon - The Boxer") != NULL, "missing includes Simon");
        check(strstr(miss_txt, "Roses - Imanbek Remix") != NULL, "missing includes Remix");
        check(strstr(miss_txt, "Neon Song (Live)") != NULL, "missing includes Live");
        check(strstr(miss_txt, "Explicit Track (Explicit)") != NULL, "missing includes Explicit");
        check(strstr(miss_txt, "Unknown Dur Song - Remastered 2011") != NULL,
              "missing includes unknown-dur Pass 2 reject");
        check(strstr(miss_txt, "Bonus Song - Bonus Track") != NULL,
              "missing includes >3s Pass 2 reject");
        check(strstr(miss_txt, "São Paulo") == NULL, "duplicate NOT listed in missing");
        free(miss_txt);
    }

    /* Missing header -> -EINVAL */
    char bad_path[640];
    snprintf(bad_path, sizeof(bad_path), "%s/Bad.csv", pl_dir);
    write_text(bad_path, "Track URI,Artist Name(s),Duration (ms)\n1,A,1000\n");
    check(m3u_import_file(bad_path, &lib, &store, &res) == -EINVAL,
          "missing Track Name header returns -EINVAL");

    /* Re-import with 0 missing songs -> deletes old Mix-missing.txt and appends (2). */
    write_text(csv_path,
               "Track Name,Artist Name(s),Duration (ms)\n"
               "Alive,Pearl Jam,340000\n");
    check(m3u_import_file(csv_path, &lib, &store, &res) == 0, "re-import succeeds");
    check(res.added == 1 && res.unmatched == 0 && res.skipped == 0,
          "re-import added 1, unmatched 0");
    check(strcmp(res.playlist_name, "Mix (2)") == 0, "duplicate playlist named Mix (2)");
    check(res.missing_path[0] == '\0', "missing_path empty when 0 unmatched");
    struct stat st;
    check(stat(miss_path, &st) != 0 && errno == ENOENT,
          "old Mix-missing.txt deleted when re-import has no missing songs");

    /* All-unmatched CSV -> creates NO playlist, writes -missing.txt (and overwrites). */
    char none_path[640], none_miss[640];
    snprintf(none_path, sizeof(none_path), "%s/None.csv", pl_dir);
    snprintf(none_miss, sizeof(none_miss), "%s/None-missing.txt", pl_dir);
    write_text(none_miss, "OLD STALE CONTENT\n");
    write_text(none_path,
               "Track Name,Artist Name(s),Duration (ms)\n"
               "Ghost Song,Nobody,123000\n");
    size_t prev_cnt = store.count;
    check(m3u_import_file(none_path, &lib, &store, &res) == 0, "all-unmatched succeeds");
    check(store.count == prev_cnt && res.playlist_id == 0, "no playlist created when 0 match");
    check(res.added == 0 && res.unmatched == 1, "added 0, unmatched 1");
    char *nm = read_text(none_miss);
    check(nm != NULL && strstr(nm, "OLD STALE") == NULL &&
              strstr(nm, "Nobody - Ghost Song (2:03)") != NULL,
          "existing -missing.txt overwritten with new missing report");
    free(nm);

    /* Confirm playlists.dat format header stays SPOTIPLAY_PL 1. */
    char pl_dat[640];
    snprintf(pl_dat, sizeof(pl_dat), "%s/playlists.dat", pl_dir);
    check(playlists_save(&store, pl_dat) == 0, "playlists_save succeeds");
    char *pd = read_text(pl_dat);
    check(pd != NULL && strncmp(pd, "SPOTIPLAY_PL 1\n", 15) == 0,
          "playlists.dat format remains SPOTIPLAY_PL 1");
    free(pd);

    playlists_free(&store);
    library_free(&lib);
}

int run_csv_tests(void)
{
    g_failures = 0;

    char tmpl[] = "/tmp/bitui_csv_test_XXXXXX";
    char *root = mkdtemp(tmpl);
    if (!root) {
        fprintf(stderr, "FAIL [csv]: mkdtemp failed\n");
        return 1;
    }
    char music_dir[512], pl_dir[600];
    snprintf(music_dir, sizeof(music_dir), "%s/Music", root);
    snprintf(pl_dir, sizeof(pl_dir), "%s/Playlists", music_dir);
    mkdir(music_dir, 0755);
    mkdir(pl_dir, 0755);

    test_picker_lists_csv_with_m3u(music_dir, pl_dir);
    test_headers_rfc4180_and_artists(pl_dir);

    return g_failures;
}
