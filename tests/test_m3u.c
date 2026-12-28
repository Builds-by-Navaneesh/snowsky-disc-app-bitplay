#include "core/atomic_io.h"
#include "core/library.h"
#include "core/m3u.h"
#include "core/playlist.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_failures;

static void check(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL [m3u]: %s\n", msg);
        ++g_failures;
    }
}

static void add_mock_track(sp_library *lib, const char *rel, const char *title,
                           const char *artist, uint32_t dur_ms)
{
    library_add_track(lib, library_hash_path(rel), rel, title, artist, "",
                      dur_ms, 0, "", SPOTIPLAY_DEFAULT_ACCENT, "", NULL);
}

static void test_sanitize(void)
{
    char buf[256];
    m3u_sanitize_filename("My/Bad\\Mix:*?\"<>|", buf, sizeof(buf));
    check(strchr(buf, '/') == NULL && strchr(buf, '\\') == NULL &&
              strchr(buf, ':') == NULL && strchr(buf, '*') == NULL,
          "illegal FAT32 chars replaced");

    m3u_sanitize_filename("  ...Dots...  ", buf, sizeof(buf));
    check(strcmp(buf, "Dots") == 0, "leading/trailing spaces and dots trimmed");

    m3u_sanitize_filename("CON", buf, sizeof(buf));
    check(strcmp(buf, "_CON") == 0, "reserved FAT32 name prefixed");

    m3u_sanitize_filename("///", buf, sizeof(buf));
    check(strcmp(buf, "___") == 0, "slashes sanitized");

    m3u_sanitize_filename("   ...  ", buf, sizeof(buf));
    check(strcmp(buf, "playlist") == 0, "empty result falls back to playlist");

    m3u_sanitize_filename("Café Mix 日本", buf, sizeof(buf));
    check(strcmp(buf, "Café Mix 日本") == 0, "UTF-8 preserved");
}

static void test_export_collision_and_empty_artist(const char *root)
{
    sp_library lib;
    memset(&lib, 0, sizeof(lib));
    snprintf(lib.music_root, sizeof(lib.music_root), "%s", root);
    add_mock_track(&lib, "Z/Song - Live.flac", "Song - Live", "", 185000);
    add_mock_track(&lib, "A/First.mp3", "First", "Artist One", 200000);

    sp_playlist_store pls;
    playlists_init(&pls);
    uint32_t pid = 0;
    check(playlists_create(&pls, "My Mix", &pid) == 0, "create My Mix");
    /* Intentionally non-alphabetical order: Z first, A second. */
    check(playlists_add_track(&pls, pid, &lib.items[0]) == 0, "add Z first");
    check(playlists_add_track(&pls, pid, &lib.items[1]) == 0, "add A second");

    sp_m3u_export_result r1, r2;
    check(m3u_export_playlist(&pls, pid, &lib, &r1) == 0, "export #1 ok");
    check(strcmp(r1.out_name, "My Mix.m3u8") == 0, "export #1 filename");
    check(r1.exported == 2 && r1.skipped == 0, "export #1 counts");

    size_t len = 0;
    char *txt = read_entire_file(r1.out_path, 65536, &len);
    check(txt != NULL, "read exported m3u8");
    if (txt) {
        check(strstr(txt, "Unknown Artist") == NULL, "no Unknown Artist placeholder");
        const char *expected =
            "#EXTM3U\n"
            "#EXTINF:185,Song - Live\n"
            "Z/Song - Live.flac\n"
            "#EXTINF:200,Artist One - First\n"
            "A/First.mp3\n";
        check(strcmp(txt, expected) == 0, "exact export format, order, and empty artist");
        free(txt);
    }

    /* Export must land inside "playlists export/". */
    char exp_dir[512];
    m3u_export_dir(root, exp_dir, sizeof(exp_dir));
    check(strstr(r1.out_path, "/playlists export/My Mix.m3u8") != NULL,
          "export writes to playlists export/");

    /* Second export MUST NOT overwrite My Mix.m3u8; uses "My Mix (2).m3u8". */
    check(m3u_export_playlist(&pls, pid, &lib, &r2) == 0, "export #2 ok");
    check(strcmp(r2.out_name, "My Mix (2).m3u8") == 0, "export collision uses (2)");

    /* Listing reads "playlists import/", NOT "playlists export/". */
    sp_m3u_file_list list;
    check(m3u_list_files(root, &list) == 0 && list.count == 0,
          "import listing ignores playlists export/");
    m3u_file_list_free(&list);

    char imp_dir[512];
    m3u_import_dir(root, imp_dir, sizeof(imp_dir));
    mkdir(imp_dir, 0755);
    char imp_file[600];
    snprintf(imp_file, sizeof(imp_file), "%s/FromPC.csv", imp_dir);
    atomic_write_file(imp_file, "Track Name,Artist Name(s),Duration (ms)\n", 40);
    check(m3u_list_files(root, &list) == 0 && list.count == 1 &&
              strcmp(list.names[0], "FromPC.csv") == 0,
          "import listing reads playlists import/");
    m3u_file_list_free(&list);

    playlists_free(&pls);
    library_free(&lib);
}

static void test_import_matching_changes(const char *root)
{
    char pdir[512];
    m3u_import_dir(root, pdir, sizeof(pdir));
    mkdir(pdir, 0755);

    sp_library lib;
    memset(&lib, 0, sizeof(lib));
    snprintf(lib.music_root, sizeof(lib.music_root), "%s", root);

    /* Track 0: empty artist with " - " in title. */
    add_mock_track(&lib, "Indie/Part 1 - Intro.flac", "Part 1 - Intro", "", 180000);
    /* Track 1 & 2: ambiguous title+artist, different durations (200s vs 240s). */
    add_mock_track(&lib, "B/Echo.flac", "Echo", "Wave", 240000);
    add_mock_track(&lib, "A/Echo.flac", "Echo", "Wave", 200000);
    /* Track 3 & 4: ambiguous identical duration -> deterministic first rel_path (C < D). */
    add_mock_track(&lib, "D/Twin.flac", "Twin", "Duo", 210000);
    add_mock_track(&lib, "C/Twin.flac", "Twin", "Duo", 210000);
    /* Track 5: path mismatch duration (>3s), real match lives at Alt/Real.flac. */
    add_mock_track(&lib, "Wrong/Same.flac", "Wrong Song", "Other", 120000);
    add_mock_track(&lib, "Alt/Same.flac", "Right Song", "Real Artist", 250000);
    /* Track 6: filename-only match within 3s. */
    add_mock_track(&lib, "Deep/07 Harbor.mp3", "Harbor Tag", "Someone", 190000);

    char fpath[600];
    snprintf(fpath, sizeof(fpath), "%s/Shared Mix.m3u8", pdir);
    /* Includes UTF-8 BOM, CRLF, backslashes, ../ prefix, duplicate entry, missing #EXTINF, unmatched. */
    const char *content =
        "\xEF\xBB\xBF#EXTM3U\r\n"
        "#EXTINF:180,Part 1 - Intro\r\n"
        "Moved\\Part 1 - Intro.flac\r\n"
        "\r\n"
        "#EXTINF:201,wave - echo\r\n"
        "Missing/Echo.flac\r\n"
        "#EXTINF:210,Duo - Twin\r\n"
        "Missing/Twin.flac\r\n"
        "#EXTINF:250,Real Artist - Right Song\r\n"
        "Wrong\\Same.flac\r\n"
        "#EXTINF:192,Wrong Title - Wrong Artist\r\n"
        "../Elsewhere/07 Harbor.mp3\r\n"
        "A\\Echo.flac\r\n"
        "#EXTINF:999,No Such Song\r\n"
        "Nope/Missing.flac\r\n";
    check(atomic_write_file(fpath, content, strlen(content)) == 0, "write test m3u8");

    sp_playlist_store pls;
    playlists_init(&pls);
    sp_m3u_import_result res;
    check(m3u_import_file(fpath, &lib, &pls, &res) == 0, "import ok");
    /* 5 unique matches, 2 skipped (1 duplicate A/Echo.flac + 1 unmatched Missing.flac). */
    check(res.added == 5 && res.skipped == 2, "import added 5, skipped 2");
    check(strcmp(res.playlist_name, "Shared Mix") == 0, "import playlist name");

    const sp_playlist *pl = playlists_find_const(&pls, res.playlist_id);
    check(pl != NULL && pl->count == 5, "created playlist has 5 tracks");
    if (pl && pl->count == 5) {
        check(strcmp(pl->items[0].rel_path, "Indie/Part 1 - Intro.flac") == 0,
              "empty artist + ' - ' in title matched");
        check(strcmp(pl->items[1].rel_path, "A/Echo.flac") == 0,
              "ambiguous match picked closest duration (200s vs 240s for 201s)");
        check(strcmp(pl->items[2].rel_path, "C/Twin.flac") == 0,
              "tied ambiguous match picked first rel_path (C < D)");
        check(strcmp(pl->items[3].rel_path, "Alt/Same.flac") == 0,
              "path match rejected when durations differ >3s, fell through to tier 2");
        check(strcmp(pl->items[4].rel_path, "Deep/07 Harbor.mp3") == 0,
              "filename match within 3s with ../ and backslash");
    }

    /* Re-importing creates "Shared Mix (2)". */
    sp_m3u_import_result res2;
    check(m3u_import_file(fpath, &lib, &pls, &res2) == 0, "re-import ok");
    check(strcmp(res2.playlist_name, "Shared Mix (2)") == 0, "duplicate playlist name gets (2)");

    /* All-unmatched file creates NO playlist. */
    char empty_p[600];
    snprintf(empty_p, sizeof(empty_p), "%s/None.m3u", pdir);
    const char *none = "Ghost/Track1.mp3\nGhost/Track2.flac\n";
    check(atomic_write_file(empty_p, none, strlen(none)) == 0, "write unmatched m3u");
    size_t before = pls.count;
    sp_m3u_import_result res3;
    check(m3u_import_file(empty_p, &lib, &pls, &res3) == 0, "unmatched import ok");
    check(res3.added == 0 && res3.skipped == 2 && res3.playlist_id == 0 && pls.count == before,
          "nothing matched -> no playlist created");

    /* Verify playlists.dat format unchanged (SPOTIPLAY_PL 1). */
    char dat_p[512];
    snprintf(dat_p, sizeof(dat_p), "%s/playlists.dat", root);
    check(playlists_save(&pls, dat_p) == 0, "save playlists.dat");
    size_t dlen = 0;
    char *dat = read_entire_file(dat_p, 65536, &dlen);
    check(dat != NULL && strncmp(dat, "SPOTIPLAY_PL 1\n", 15) == 0,
          "playlists.dat header format unchanged");
    free(dat);

    playlists_free(&pls);
    library_free(&lib);
}

static void test_import_unknown_durations(const char *root)
{
    char pdir[512];
    m3u_import_dir(root, pdir, sizeof(pdir));
    mkdir(pdir, 0755);

    /* Simulate tracks scanned on-device without prepare.py (duration_ms == 0, empty artist). */
    sp_library lib;
    memset(&lib, 0, sizeof(lib));
    snprintf(lib.music_root, sizeof(lib.music_root), "%s", root);
    add_mock_track(&lib, "FolderA/01 Dawn.flac", "01 Dawn", "", 0);
    add_mock_track(&lib, "FolderB/02 Dusk.mp3", "02 Dusk", "", 0);

    char fpath[600];
    snprintf(fpath, sizeof(fpath), "%s/Raw Scan.m3u8", pdir);
    const char *content =
        "#EXTM3U\n"
        "#EXTINF:215,Some Artist - Dawn Song\n"
        "FolderA/01 Dawn.flac\n"
        "#EXTINF:180,Other - Dusk\n"
        "Elsewhere/02 Dusk.mp3\n";
    check(atomic_write_file(fpath, content, strlen(content)) == 0, "write raw scan m3u8");

    sp_playlist_store pls;
    playlists_init(&pls);
    sp_m3u_import_result res;
    check(m3u_import_file(fpath, &lib, &pls, &res) == 0, "import unknown durations ok");
    check(res.added == 2 && res.skipped == 0,
          "unknown library durations match via path and filename without false reject");

    playlists_free(&pls);
    library_free(&lib);
}

int run_m3u_tests(void)
{
    g_failures = 0;
    test_sanitize();

    char tmpl[] = "/tmp/bitui_m3u_test_XXXXXX";
    char *root = mkdtemp(tmpl);
    check(root != NULL, "mkdtemp");
    if (root) {
        test_export_collision_and_empty_artist(root);
        test_import_matching_changes(root);
        test_import_unknown_durations(root);
    }
    return g_failures;
}
