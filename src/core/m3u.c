#include "core/m3u.h"

#include "core/atomic_io.h"
#include "core/csv_import.h"
#include "core/library.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define M3U_MAX_BYTES        (2U * 1024U * 1024U)
#define M3U_MAX_NAME_BYTES   120U
#define M3U_DUR_TOLERANCE_MS 3000LL

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} str_buf;

static int sb_reserve(str_buf *sb, size_t add)
{
    if (sb->len + add + 1 <= sb->cap)
        return 0;
    size_t next = sb->cap == 0 ? 1024U : sb->cap * 2U;
    while (next < sb->len + add + 1)
        next *= 2U;
    char *grown = realloc(sb->data, next);
    if (!grown)
        return -ENOMEM;
    sb->data = grown;
    sb->cap = next;
    return 0;
}

static int sb_append(str_buf *sb, const char *s)
{
    size_t n = strlen(s);
    int rc = sb_reserve(sb, n);
    if (rc != 0)
        return rc;
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
    return 0;
}

static int sb_append_fmt_line(str_buf *sb, const sp_track *t)
{
    char stem[SPOTIPLAY_MAX_TEXT];
    const char *title = library_track_title(t, stem, sizeof(stem));
    long sec = (t->duration_ms > 0) ? (long)(t->duration_ms / 1000U) : -1L;
    char head[48];
    snprintf(head, sizeof(head), "#EXTINF:%ld,", sec);

    int rc = sb_append(sb, head);
    if (rc == 0 && t->artist && t->artist[0]) {
        rc = sb_append(sb, t->artist);
        if (rc == 0)
            rc = sb_append(sb, " - ");
    }
    if (rc == 0) rc = sb_append(sb, title);
    if (rc == 0) rc = sb_append(sb, "\n");
    if (rc == 0) rc = sb_append(sb, t->rel_path);
    if (rc == 0) rc = sb_append(sb, "\n");
    return rc;
}

void m3u_copy_trimmed_slice(const char *src, size_t len, char *dst, size_t dst_size)
{
    if (!dst || dst_size == 0)
        return;
    dst[0] = '\0';
    if (!src || len == 0)
        return;
    size_t s = 0;
    while (s < len && isspace((unsigned char)src[s]))
        ++s;
    size_t e = len;
    while (e > s && isspace((unsigned char)src[e - 1]))
        --e;
    size_t n = e - s;
    if (n >= dst_size)
        n = dst_size - 1;
    memcpy(dst, src + s, n);
    dst[n] = '\0';
}

static bool is_reserved_name(const char *stem)
{
    static const char *const exact[] = { "CON", "PRN", "AUX", "NUL" };
    for (size_t i = 0; i < sizeof(exact) / sizeof(exact[0]); ++i) {
        if (strcasecmp(stem, exact[i]) == 0)
            return true;
    }
    if ((strncasecmp(stem, "COM", 3) == 0 || strncasecmp(stem, "LPT", 3) == 0) &&
        stem[3] >= '1' && stem[3] <= '9' && stem[4] == '\0') {
        return true;
    }
    return false;
}

void m3u_sanitize_filename(const char *name, char *out, size_t out_size)
{
    if (!out || out_size == 0)
        return;
    size_t limit = out_size - 1;
    if (limit > M3U_MAX_NAME_BYTES)
        limit = M3U_MAX_NAME_BYTES;

    char tmp[SPOTIPLAY_MAX_PATH];
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)(name ? name : "");
         *p && o < sizeof(tmp) - 1; ++p) {
        unsigned char c = *p;
        if (c < 0x20 || c == 0x7F)
            continue;
        if (c == '/' || c == '\\' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            tmp[o++] = '_';
        } else {
            tmp[o++] = (char)c;
        }
    }
    tmp[o] = '\0';

    /* Trim leading/trailing spaces and dots (FAT32 forbids trailing dots/spaces). */
    size_t s = 0;
    while (tmp[s] == ' ' || tmp[s] == '.')
        ++s;
    size_t e = o;
    while (e > s && (tmp[e - 1] == ' ' || tmp[e - 1] == '.'))
        --e;

    size_t n = e - s;
    if (n > limit) {
        n = limit;
        /* Avoid slicing inside a UTF-8 multi-byte sequence. */
        while (n > 0 && ((unsigned char)tmp[s + n] & 0xC0) == 0x80)
            --n;
    }
    /* Re-trim trailing spaces/dots after truncation. */
    while (n > 0 && (tmp[s + n - 1] == ' ' || tmp[s + n - 1] == '.'))
        --n;

    if (n == 0) {
        snprintf(out, out_size, "playlist");
        return;
    }
    memcpy(out, tmp + s, n);
    out[n] = '\0';

    if (is_reserved_name(out)) {
        char prefixed[SPOTIPLAY_MAX_PATH];
        snprintf(prefixed, sizeof(prefixed), "_%s", out);
        snprintf(out, out_size, "%s", prefixed);
    }
}

static int join_root_subdir(const char *root, const char *subdir, char *out, size_t out_size)
{
    if (!root || !root[0] || !subdir || !out || out_size == 0)
        return -EINVAL;
    size_t len = strlen(root);
    while (len > 1 && root[len - 1] == '/')
        --len;
    int n = snprintf(out, out_size, "%.*s/%s", (int)len, root, subdir);
    if (n < 0 || (size_t)n >= out_size)
        return -ENAMETOOLONG;
    return 0;
}

int m3u_import_dir(const char *root, char *out, size_t out_size)
{
    return join_root_subdir(root, SP_IMPORT_DIR_NAME, out, out_size);
}

int m3u_export_dir(const char *root, char *out, size_t out_size)
{
    return join_root_subdir(root, SP_EXPORT_DIR_NAME, out, out_size);
}

static bool has_ext_ci(const char *name, const char *ext)
{
    if (!name || !ext)
        return false;
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name)
        return false;
    return strcasecmp(dot, ext) == 0;
}

static bool is_import_ext(const char *name)
{
    return has_ext_ci(name, ".m3u") ||
           has_ext_ci(name, ".m3u8") ||
           has_ext_ci(name, ".csv");
}

static int cmp_str_ci(const void *a, const void *b)
{
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    int c = strcasecmp(sa, sb);
    return c != 0 ? c : strcmp(sa, sb);
}

int m3u_list_files(const char *music_root, sp_m3u_file_list *out_list)
{
    if (!out_list)
        return -EINVAL;
    memset(out_list, 0, sizeof(*out_list));

    char dir_path[SPOTIPLAY_MAX_PATH * 2];
    int rc = m3u_import_dir(music_root, dir_path, sizeof(dir_path));
    if (rc != 0)
        return rc;

    DIR *d = opendir(dir_path);
    if (!d)
        return 0; /* Missing folder simply means no playlists to import yet. */

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.' || !is_import_ext(ent->d_name))
            continue;
        char full[SPOTIPLAY_MAX_PATH * 2];
        int fn = snprintf(full, sizeof(full), "%s/%s", dir_path, ent->d_name);
        if (fn < 0 || (size_t)fn >= sizeof(full))
            continue;
        struct stat st;
        if (stat(full, &st) != 0 || !S_ISREG(st.st_mode))
            continue;

        if (out_list->count >= out_list->capacity) {
            size_t next = out_list->capacity == 0 ? 16 : out_list->capacity * 2;
            char **grown = realloc(out_list->names, next * sizeof(*grown));
            if (!grown) {
                closedir(d);
                m3u_file_list_free(out_list);
                return -ENOMEM;
            }
            out_list->names = grown;
            out_list->capacity = next;
        }
        char *dup = strdup(ent->d_name);
        if (!dup) {
            closedir(d);
            m3u_file_list_free(out_list);
            return -ENOMEM;
        }
        out_list->names[out_list->count++] = dup;
    }
    closedir(d);

    if (out_list->count > 1)
        qsort(out_list->names, out_list->count, sizeof(*out_list->names), cmp_str_ci);
    return 0;
}

void m3u_file_list_free(sp_m3u_file_list *list)
{
    if (!list)
        return;
    for (size_t i = 0; i < list->count; ++i)
        free(list->names[i]);
    free(list->names);
    memset(list, 0, sizeof(*list));
}

static bool path_exists_any(const char *path)
{
    struct stat st;
    return lstat(path, &st) == 0;
}

int m3u_export_playlist(const sp_playlist_store *store, uint32_t playlist_id,
                        const sp_library *lib, sp_m3u_export_result *out_res)
{
    if (out_res)
        memset(out_res, 0, sizeof(*out_res));
    if (!store || !lib || !lib->music_root[0])
        return -EINVAL;
    if (!SP_PLAYLIST_IS_USER(playlist_id))
        return -EINVAL;
    const sp_playlist *pl = playlists_find_const(store, playlist_id);
    if (!pl)
        return -ENOENT;

    str_buf sb = { 0 };
    int rc = sb_append(&sb, "#EXTM3U\n");
    size_t exported = 0;
    size_t skipped = 0;

    for (size_t i = 0; i < pl->count && rc == 0; ++i) {
        const sp_track *t = playlists_resolve_track(store, playlist_id, i, lib);
        if (!t) {
            ++skipped;
            continue;
        }
        rc = sb_append_fmt_line(&sb, t);
        if (rc == 0)
            ++exported;
    }

    if (rc != 0) {
        free(sb.data);
        return rc;
    }
    if (exported == 0) {
        free(sb.data);
        return -ENOENT;
    }

    char dir_path[SPOTIPLAY_MAX_PATH * 2];
    rc = m3u_export_dir(lib->music_root, dir_path, sizeof(dir_path));
    if (rc != 0) {
        free(sb.data);
        return rc;
    }
    if (mkdir(dir_path, 0755) != 0 && errno != EEXIST) {
        int err = errno ? -errno : -EIO;
        free(sb.data);
        return err;
    }

    char base[SPOTIPLAY_MAX_PATH];
    m3u_sanitize_filename(pl->name, base, sizeof(base));

    char chosen_name[SPOTIPLAY_MAX_PATH];
    char chosen_path[SPOTIPLAY_MAX_PATH * 2];
    bool found_free = false;
    for (int idx = 1; idx <= 999; ++idx) {
        int nn = (idx == 1)
                     ? snprintf(chosen_name, sizeof(chosen_name), "%s.m3u8", base)
                     : snprintf(chosen_name, sizeof(chosen_name), "%s (%d).m3u8", base, idx);
        if (nn < 0 || (size_t)nn >= sizeof(chosen_name)) {
            free(sb.data);
            return -ENAMETOOLONG;
        }
        int np = snprintf(chosen_path, sizeof(chosen_path), "%s/%s", dir_path, chosen_name);
        if (np < 0 || (size_t)np >= sizeof(chosen_path)) {
            free(sb.data);
            return -ENAMETOOLONG;
        }
        if (!path_exists_any(chosen_path)) {
            found_free = true;
            break;
        }
    }
    if (!found_free) {
        free(sb.data);
        return -EEXIST;
    }

    rc = atomic_write_file(chosen_path, sb.data, sb.len);
    free(sb.data);
    if (rc != 0)
        return rc;

    if (out_res) {
        out_res->exported = exported;
        out_res->skipped = skipped;
        snprintf(out_res->out_name, sizeof(out_res->out_name), "%s", chosen_name);
        snprintf(out_res->out_path, sizeof(out_res->out_path), "%s", chosen_path);
    }
    return 0;
}

/* ---- Import parsing & matching helpers ---- */

static void normalize_entry_path(const char *raw, char *out, size_t out_size)
{
    if (!out || out_size == 0)
        return;
    out[0] = '\0';
    if (!raw)
        return;

    /* Trim whitespace and normalize '\' -> '/'. */
    char tmp[SPOTIPLAY_MAX_PATH * 2];
    size_t len = strlen(raw);
    m3u_copy_trimmed_slice(raw, len, tmp, sizeof(tmp));
    for (size_t i = 0; tmp[i]; ++i) {
        if (tmp[i] == '\\')
            tmp[i] = '/';
    }

    /* Collapse "//", drop leading "./", and resolve "../" relative to Music/Playlists/. */
    char clean[SPOTIPLAY_MAX_PATH * 2];
    size_t o = 0;
    for (size_t i = 0; tmp[i] && o + 1 < sizeof(clean); ++i) {
        if (tmp[i] == '/' && o > 0 && clean[o - 1] == '/')
            continue;
        clean[o++] = tmp[i];
    }
    clean[o] = '\0';

    const char *p = clean;
    while (p[0] == '.' && p[1] == '/')
        p += 2;
    /* Paths written relative to Music/Playlists/ like "../Artist/Song.flac" map to "Artist/Song.flac". */
    while (strncmp(p, "../", 3) == 0)
        p += 3;

    snprintf(out, out_size, "%s", p);
}

static bool parse_extinf(const char *line, bool *out_has_dur, uint32_t *out_dur_ms,
                         char *out_display, size_t display_size)
{
    *out_has_dur = false;
    *out_dur_ms = 0;
    out_display[0] = '\0';

    const char *p = line + 8; /* after "#EXTINF:" */
    while (*p == ' ' || *p == '\t')
        ++p;

    const char *comma = strchr(p, ',');
    size_t dur_len = comma ? (size_t)(comma - p) : strlen(p);
    if (dur_len > 0) {
        char dbuf[64];
        m3u_copy_trimmed_slice(p, dur_len, dbuf, sizeof(dbuf));
        if (dbuf[0]) {
            char *endp = NULL;
            double sec = strtod(dbuf, &endp);
            if (endp != dbuf && sec >= 0.0 && sec < 1e7) {
                *out_has_dur = true;
                *out_dur_ms = (uint32_t)llround(sec * 1000.0);
            }
        }
    }

    if (comma)
        m3u_copy_trimmed_slice(comma + 1, strlen(comma + 1), out_display, display_size);
    return true;
}

bool m3u_duration_compatible(const sp_track *t, bool has_ext_dur, uint32_t ext_dur_ms)
{
    if (!has_ext_dur || ext_dur_ms == 0 || t->duration_ms == 0)
        return true;
    long long diff = (long long)t->duration_ms - (long long)ext_dur_ms;
    if (diff < 0)
        diff = -diff;
    return diff <= M3U_DUR_TOLERANCE_MS;
}

bool m3u_is_better_candidate(const sp_track *cand, const sp_track *best,
                             bool has_ext_dur, uint32_t ext_dur_ms)
{
    if (!best)
        return true;
    if (has_ext_dur && ext_dur_ms > 0) {
        bool c_has = (cand->duration_ms > 0);
        bool b_has = (best->duration_ms > 0);
        if (c_has && !b_has)
            return true;
        if (!c_has && b_has)
            return false;
        if (c_has && b_has) {
            long long cd = llabs((long long)cand->duration_ms - (long long)ext_dur_ms);
            long long bd = llabs((long long)best->duration_ms - (long long)ext_dur_ms);
            if (cd != bd)
                return cd < bd;
        }
    }
    int c = strcasecmp(cand->rel_path, best->rel_path);
    if (c != 0)
        return c < 0;
    return strcmp(cand->rel_path, best->rel_path) < 0;
}

static bool matches_title_artist(const sp_track *t, const char *display)
{
    if (!display || !display[0])
        return false;
    char stem[SPOTIPLAY_MAX_TEXT];
    const char *title = library_track_title(t, stem, sizeof(stem));

    /* Empty artist case: "#EXTINF:<sec>,<title>" (even when title contains " - "). */
    if (!t->artist || !t->artist[0]) {
        if (strcasecmp(title, display) == 0)
            return true;
        /* Also accept explicit empty artist prefix " - <title>". */
        if (strncmp(display, "- ", 2) == 0) {
            char rhs[SPOTIPLAY_MAX_TEXT];
            m3u_copy_trimmed_slice(display + 2, strlen(display + 2), rhs, sizeof(rhs));
            if (rhs[0] && strcasecmp(title, rhs) == 0)
                return true;
        }
        return false;
    }

    /* Non-empty artist: test every " - " separator so artists or titles containing " - " match. */
    const char *p = display;
    while ((p = strstr(p, " - ")) != NULL) {
        char lhs[SPOTIPLAY_MAX_TEXT];
        char rhs[SPOTIPLAY_MAX_TEXT];
        m3u_copy_trimmed_slice(display, (size_t)(p - display), lhs, sizeof(lhs));
        m3u_copy_trimmed_slice(p + 3, strlen(p + 3), rhs, sizeof(rhs));
        if (lhs[0] && rhs[0] &&
            strcasecmp(t->artist, lhs) == 0 &&
            strcasecmp(title, rhs) == 0) {
            return true;
        }
        p += 3;
    }
    return false;
}

static const char *path_basename(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static const sp_track *match_entry(const sp_library *lib, const char *norm_path,
                                   bool has_ext_dur, uint32_t ext_dur_ms,
                                   const char *ext_display)
{
    const sp_track *best = NULL;

    /* Tier 1: Relative path (exact match first, then case-insensitive).
     * Reject any candidate where both durations are known and differ > 3 s. */
    for (size_t i = 0; i < lib->count; ++i) {
        const sp_track *t = &lib->items[i];
        if (strcmp(t->rel_path, norm_path) == 0 &&
            m3u_duration_compatible(t, has_ext_dur, ext_dur_ms)) {
            if (m3u_is_better_candidate(t, best, has_ext_dur, ext_dur_ms))
                best = t;
        }
    }
    if (!best) {
        for (size_t i = 0; i < lib->count; ++i) {
            const sp_track *t = &lib->items[i];
            if (strcasecmp(t->rel_path, norm_path) == 0 &&
                m3u_duration_compatible(t, has_ext_dur, ext_dur_ms)) {
                if (m3u_is_better_candidate(t, best, has_ext_dur, ext_dur_ms))
                    best = t;
            }
        }
    }
    if (best)
        return best;

    /* Tier 2: Title + artist (or title with empty artist) case-insensitive, dur <= 3 s. */
    if (ext_display && ext_display[0]) {
        for (size_t i = 0; i < lib->count; ++i) {
            const sp_track *t = &lib->items[i];
            if (matches_title_artist(t, ext_display) &&
                m3u_duration_compatible(t, has_ext_dur, ext_dur_ms)) {
                if (m3u_is_better_candidate(t, best, has_ext_dur, ext_dur_ms))
                    best = t;
            }
        }
        if (best)
            return best;
    }

    /* Tier 3: Filename (exact basename first, else stem) case-insensitive, dur <= 3 s. */
    const char *entry_base = path_basename(norm_path);
    if (entry_base && entry_base[0]) {
        for (size_t i = 0; i < lib->count; ++i) {
            const sp_track *t = &lib->items[i];
            const char *tbase = path_basename(t->rel_path);
            if (strcasecmp(tbase, entry_base) == 0 &&
                m3u_duration_compatible(t, has_ext_dur, ext_dur_ms)) {
                if (m3u_is_better_candidate(t, best, has_ext_dur, ext_dur_ms))
                    best = t;
            }
        }
        if (!best) {
            char estem[SPOTIPLAY_MAX_TEXT];
            library_path_stem(entry_base, estem, sizeof(estem));
            if (estem[0]) {
                for (size_t i = 0; i < lib->count; ++i) {
                    const sp_track *t = &lib->items[i];
                    char tstem[SPOTIPLAY_MAX_TEXT];
                    library_path_stem(t->rel_path, tstem, sizeof(tstem));
                    if (strcasecmp(tstem, estem) == 0 &&
                        m3u_duration_compatible(t, has_ext_dur, ext_dur_ms)) {
                        if (m3u_is_better_candidate(t, best, has_ext_dur, ext_dur_ms))
                            best = t;
                    }
                }
            }
        }
    }
    return best;
}

static bool playlist_name_exists(const sp_playlist_store *store, const char *name)
{
    for (size_t i = 0; i < store->count; ++i) {
        if (strcmp(store->items[i].name, name) == 0)
            return true;
    }
    return false;
}

void m3u_pick_unique_playlist_name(const sp_playlist_store *store, const char *stem,
                                   char *out, size_t out_size)
{
    char base[SPOTIPLAY_MAX_TEXT];
    m3u_copy_trimmed_slice(stem, strlen(stem), base, sizeof(base));
    if (!base[0])
        snprintf(base, sizeof(base), "Imported");

    if (!playlist_name_exists(store, base)) {
        snprintf(out, out_size, "%s", base);
        return;
    }
    for (int i = 2; i <= 999; ++i) {
        char cand[SPOTIPLAY_MAX_TEXT];
        int n = snprintf(cand, sizeof(cand), "%.*s (%d)",
                         (int)(sizeof(cand) - 12), base, i);
        if (n > 0 && !playlist_name_exists(store, cand)) {
            snprintf(out, out_size, "%s", cand);
            return;
        }
    }
    snprintf(out, out_size, "%s", base);
}

int m3u_import_file(const char *m3u_path, const sp_library *lib,
                    sp_playlist_store *store, sp_m3u_import_result *out_res)
{
    if (has_ext_ci(m3u_path, ".csv"))
        return csv_import_file(m3u_path, lib, store, out_res);

    if (out_res)
        memset(out_res, 0, sizeof(*out_res));
    if (!m3u_path || !m3u_path[0] || !lib || !store)
        return -EINVAL;

    size_t len = 0;
    char *buf = read_entire_file(m3u_path, M3U_MAX_BYTES, &len);
    if (!buf)
        return -ENOENT;

    char *cur = buf;
    if (len >= 3 && (unsigned char)cur[0] == 0xEF &&
        (unsigned char)cur[1] == 0xBB && (unsigned char)cur[2] == 0xBF) {
        cur += 3;
    }

    const sp_track **matched = NULL;
    size_t match_count = 0;
    size_t match_cap = 0;
    size_t skipped = 0;

    bool has_ext_dur = false;
    uint32_t ext_dur_ms = 0;
    char ext_display[SPOTIPLAY_MAX_TEXT * 2] = { 0 };

    while (cur && *cur) {
        char *next = strchr(cur, '\n');
        if (next)
            *next = '\0';
        size_t l = strlen(cur);
        if (l > 0 && cur[l - 1] == '\r')
            cur[l - 1] = '\0';

        char trimmed[SPOTIPLAY_MAX_PATH * 2];
        m3u_copy_trimmed_slice(cur, strlen(cur), trimmed, sizeof(trimmed));

        if (trimmed[0] == '\0') {
            /* Ignore blank lines without dropping pending #EXTINF. */
        } else if (strncasecmp(trimmed, "#EXTINF:", 8) == 0) {
            (void)parse_extinf(trimmed, &has_ext_dur, &ext_dur_ms,
                               ext_display, sizeof(ext_display));
        } else if (trimmed[0] == '#') {
            /* Ignore #EXTM3U and other comment/directive lines. */
        } else {
            char norm[SPOTIPLAY_MAX_PATH * 2];
            normalize_entry_path(trimmed, norm, sizeof(norm));
            const sp_track *t = norm[0]
                                    ? match_entry(lib, norm, has_ext_dur, ext_dur_ms, ext_display)
                                    : NULL;
            /* Always reset pending #EXTINF after consuming a path line. */
            has_ext_dur = false;
            ext_dur_ms = 0;
            ext_display[0] = '\0';

            if (!t) {
                ++skipped;
            } else {
                bool dup = false;
                for (size_t i = 0; i < match_count; ++i) {
                    if (matched[i]->id == t->id) {
                        dup = true;
                        break;
                    }
                }
                if (dup) {
                    ++skipped;
                } else {
                    if (match_count >= match_cap) {
                        size_t next_cap = match_cap == 0 ? 32 : match_cap * 2;
                        const sp_track **grown = realloc(matched, next_cap * sizeof(*grown));
                        if (!grown) {
                            free(matched);
                            free(buf);
                            return -ENOMEM;
                        }
                        matched = grown;
                        match_cap = next_cap;
                    }
                    matched[match_count++] = t;
                }
            }
        }

        cur = next ? next + 1 : NULL;
    }
    free(buf);

    if (match_count == 0) {
        free(matched);
        if (out_res) {
            out_res->added = 0;
            out_res->skipped = skipped;
            out_res->playlist_id = 0;
        }
        return 0;
    }

    char stem[SPOTIPLAY_MAX_TEXT];
    library_path_stem(m3u_path, stem, sizeof(stem));
    char pl_name[SPOTIPLAY_MAX_TEXT];
    m3u_pick_unique_playlist_name(store, stem, pl_name, sizeof(pl_name));

    uint32_t new_id = 0;
    int rc = playlists_create(store, pl_name, &new_id);
    if (rc != 0) {
        free(matched);
        return rc;
    }

    size_t added = 0;
    for (size_t i = 0; i < match_count; ++i) {
        int arc = playlists_add_track(store, new_id, matched[i]);
        if (arc == 0)
            ++added;
        else
            ++skipped;
    }
    free(matched);

    if (out_res) {
        out_res->added = added;
        out_res->skipped = skipped;
        out_res->playlist_id = new_id;
        snprintf(out_res->playlist_name, sizeof(out_res->playlist_name), "%s", pl_name);
    }
    return 0;
}
