#include "core/library.h"

#include "core/atomic_io.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define INDEX_HEADER "SPOTIPLAY_IDX 1"
#define INDEX_MAX_BYTES (16U * 1024U * 1024U)
#define SCAN_MAX_TRACKS 10000U
#define SCAN_MAX_DEPTH 12

static void copy_str(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0)
        return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_size)
        len = dst_size - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

uint64_t library_hash_path(const char *rel_path)
{
    uint64_t h = 0xCBF29CE484222325ULL;
    if (!rel_path)
        return h;
    for (const unsigned char *p = (const unsigned char *)rel_path; *p; ++p) {
        h ^= (uint64_t)(*p);
        h *= 0x100000001B3ULL;
    }
    return h;
}

void library_path_stem(const char *rel_path, char *out, size_t out_size)
{
    if (!out || out_size == 0)
        return;
    out[0] = '\0';
    if (!rel_path || !rel_path[0])
        return;

    const char *base = strrchr(rel_path, '/');
    base = base ? base + 1 : rel_path;
    const char *dot = strrchr(base, '.');
    size_t len = (dot && dot > base) ? (size_t)(dot - base) : strlen(base);
    if (len >= out_size)
        len = out_size - 1;
    memcpy(out, base, len);
    out[len] = '\0';
}

bool library_is_audio_ext(const char *name)
{
    if (!name)
        return false;
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name)
        return false;
    return strcasecmp(dot, ".flac") == 0 ||
           strcasecmp(dot, ".mp3") == 0 ||
           strcasecmp(dot, ".wav") == 0;
}

static void unescape_field(const char *src, char *dst, size_t dst_size)
{
    if (!dst || dst_size == 0)
        return;
    size_t o = 0;
    for (size_t i = 0; src && src[i] && o + 1 < dst_size; ++i) {
        if (src[i] == '\\' && src[i + 1]) {
            ++i;
            if (src[i] == 't')
                dst[o++] = '\t';
            else if (src[i] == 'n')
                dst[o++] = '\n';
            else
                dst[o++] = src[i];
        } else {
            dst[o++] = src[i];
        }
    }
    dst[o] = '\0';
}

static int parse_hex_u64(const char *s, uint64_t *out)
{
    if (!s || !s[0] || !out)
        return -1;
    uint64_t val = 0;
    for (const char *p = s; *p; ++p) {
        uint64_t digit;
        if (*p >= '0' && *p <= '9')
            digit = (uint64_t)(*p - '0');
        else if (*p >= 'a' && *p <= 'f')
            digit = (uint64_t)(*p - 'a' + 10);
        else if (*p >= 'A' && *p <= 'F')
            digit = (uint64_t)(*p - 'A' + 10);
        else
            return -1;
        val = (val << 4) | digit;
    }
    *out = val;
    return 0;
}

static uint32_t parse_accent(const char *s)
{
    if (!s || strlen(s) != 6)
        return SPOTIPLAY_DEFAULT_ACCENT;
    uint64_t val = 0;
    if (parse_hex_u64(s, &val) != 0)
        return SPOTIPLAY_DEFAULT_ACCENT;
    return (uint32_t)(val & 0xFFFFFFU);
}

static int library_push(sp_library *lib, const sp_track *track)
{
    if (lib->count >= lib->capacity) {
        size_t next_cap = lib->capacity == 0 ? 64 : lib->capacity * 2;
        sp_track *grown = realloc(lib->items, next_cap * sizeof(*grown));
        if (!grown)
            return -ENOMEM;
        lib->items = grown;
        lib->capacity = next_cap;
    }
    lib->items[lib->count++] = *track;
    return 0;
}

static void library_init_meta(sp_library *lib, const char *data_dir, const char *music_root)
{
    memset(lib, 0, sizeof(*lib));
    copy_str(lib->data_dir, sizeof(lib->data_dir), data_dir);
    copy_str(lib->music_root, sizeof(lib->music_root), music_root);
}

static int parse_index_line(sp_library *lib, char *line)
{
    char *fields[12];
    int nf = 0;
    fields[nf++] = line;
    for (char *p = line; *p && nf < 12; ++p) {
        if (*p == '\t') {
            *p = '\0';
            fields[nf++] = p + 1;
        }
    }
    if (nf < 3 || strcmp(fields[0], "TRACK") != 0)
        return 0;

    sp_track t;
    memset(&t, 0, sizeof(t));
    t.accent_rgb = SPOTIPLAY_DEFAULT_ACCENT;

    unescape_field(fields[2], t.rel_path, sizeof(t.rel_path));
    if (!t.rel_path[0])
        return 0;

    if (parse_hex_u64(fields[1], &t.id) != 0)
        t.id = library_hash_path(t.rel_path);

    if (nf > 3)
        unescape_field(fields[3], t.title, sizeof(t.title));
    if (!t.title[0])
        library_path_stem(t.rel_path, t.title, sizeof(t.title));

    if (nf > 4)
        unescape_field(fields[4], t.artist, sizeof(t.artist));
    if (nf > 5)
        unescape_field(fields[5], t.album, sizeof(t.album));
    if (nf > 6 && fields[6][0])
        t.duration_ms = (uint32_t)strtoul(fields[6], NULL, 10);
    if (nf > 7 && fields[7][0])
        t.sample_rate = (uint32_t)strtoul(fields[7], NULL, 10);
    if (nf > 8)
        copy_str(t.cover_hash, sizeof(t.cover_hash), fields[8]);
    if (nf > 9)
        t.accent_rgb = parse_accent(fields[9]);
    if (nf > 10)
        unescape_field(fields[10], t.lrc_rel_path, sizeof(t.lrc_rel_path));

    return library_push(lib, &t);
}

int library_load_index(sp_library *lib, const char *index_path,
                       const char *data_dir, const char *music_root)
{
    if (!lib || !index_path)
        return -EINVAL;
    library_init_meta(lib, data_dir, music_root);

    size_t len = 0;
    char *buf = read_entire_file(index_path, INDEX_MAX_BYTES, &len);
    if (!buf)
        return -ENOENT;

    /* Strip optional UTF-8 BOM. */
    char *cur = buf;
    if (len >= 3 && (unsigned char)cur[0] == 0xEF &&
        (unsigned char)cur[1] == 0xBB && (unsigned char)cur[2] == 0xBF) {
        cur += 3;
    }

    char *eol = strchr(cur, '\n');
    if (eol)
        *eol = '\0';
    size_t hdr_len = strlen(cur);
    if (hdr_len > 0 && cur[hdr_len - 1] == '\r')
        cur[hdr_len - 1] = '\0';

    if (strcmp(cur, INDEX_HEADER) != 0) {
        free(buf);
        return -EINVAL;
    }

    int err = 0;
    cur = eol ? eol + 1 : NULL;
    while (cur && *cur) {
        char *next = strchr(cur, '\n');
        if (next)
            *next = '\0';
        size_t line_len = strlen(cur);
        if (line_len > 0 && cur[line_len - 1] == '\r')
            cur[line_len - 1] = '\0';
        if (cur[0] != '\0') {
            err = parse_index_line(lib, cur);
            if (err != 0)
                break;
        }
        cur = next ? next + 1 : NULL;
    }

    free(buf);
    if (err != 0) {
        library_free(lib);
        return err;
    }
    lib->loaded_from_index = true;
    return 0;
}

static bool is_skipped_dir(const char *name)
{
    return name[0] == '.' || strcasecmp(name, "System Volume Information") == 0;
}

static int compare_track_rel_path(const void *a, const void *b)
{
    const sp_track *ta = a;
    const sp_track *tb = b;
    return strcasecmp(ta->rel_path, tb->rel_path);
}

static void detect_sibling_lrc(const char *abs_dir, const char *rel_dir,
                               const char *filename, char *out_lrc, size_t out_size)
{
    out_lrc[0] = '\0';
    char stem[SPOTIPLAY_MAX_TEXT];
    library_path_stem(filename, stem, sizeof(stem));
    if (!stem[0])
        return;

    char want[SPOTIPLAY_MAX_TEXT + 8];
    int wn = snprintf(want, sizeof(want), "%s.lrc", stem);
    if (wn < 0 || wn >= (int)sizeof(want))
        return;

    DIR *d = opendir(abs_dir);
    if (!d)
        return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.')
            continue;
        if (strcasecmp(ent->d_name, want) == 0) {
            if (rel_dir && rel_dir[0])
                snprintf(out_lrc, out_size, "%s/%s", rel_dir, ent->d_name);
            else
                copy_str(out_lrc, out_size, ent->d_name);
            break;
        }
    }
    closedir(d);
}

static int scan_recursive(sp_library *lib, const char *abs_dir,
                          const char *rel_dir, int depth)
{
    if (depth > SCAN_MAX_DEPTH || lib->count >= SCAN_MAX_TRACKS)
        return 0;

    DIR *d = opendir(abs_dir);
    if (!d)
        return 0;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && lib->count < SCAN_MAX_TRACKS) {
        if (ent->d_name[0] == '.')
            continue;

        char child_abs[SPOTIPLAY_MAX_PATH * 2];
        int an = snprintf(child_abs, sizeof(child_abs), "%s/%s", abs_dir, ent->d_name);
        if (an < 0 || an >= (int)sizeof(child_abs))
            continue;

        char child_rel[SPOTIPLAY_MAX_PATH];
        int rn = (rel_dir && rel_dir[0])
                     ? snprintf(child_rel, sizeof(child_rel), "%s/%s", rel_dir, ent->d_name)
                     : snprintf(child_rel, sizeof(child_rel), "%s", ent->d_name);
        if (rn < 0 || rn >= (int)sizeof(child_rel))
            continue;

        struct stat st;
        if (lstat(child_abs, &st) != 0)
            continue;

        if (S_ISDIR(st.st_mode)) {
            if (!is_skipped_dir(ent->d_name))
                (void)scan_recursive(lib, child_abs, child_rel, depth + 1);
        } else if (S_ISREG(st.st_mode) && library_is_audio_ext(ent->d_name)) {
            sp_track t;
            memset(&t, 0, sizeof(t));
            t.id = library_hash_path(child_rel);
            copy_str(t.rel_path, sizeof(t.rel_path), child_rel);
            library_path_stem(child_rel, t.title, sizeof(t.title));
            t.accent_rgb = SPOTIPLAY_DEFAULT_ACCENT;
            detect_sibling_lrc(abs_dir, rel_dir, ent->d_name,
                               t.lrc_rel_path, sizeof(t.lrc_rel_path));
            int err = library_push(lib, &t);
            if (err != 0) {
                closedir(d);
                return err;
            }
        }
    }

    closedir(d);
    return 0;
}

int library_scan_dir(sp_library *lib, const char *data_dir, const char *music_root)
{
    if (!lib || !music_root)
        return -EINVAL;
    library_init_meta(lib, data_dir, music_root);
    int err = scan_recursive(lib, music_root, "", 0);
    if (err != 0) {
        library_free(lib);
        return err;
    }
    if (lib->count > 1)
        qsort(lib->items, lib->count, sizeof(*lib->items), compare_track_rel_path);
    lib->loaded_from_index = false;
    return 0;
}

int library_load(sp_library *lib, const char *data_dir, const char *music_root)
{
    if (!lib || !music_root)
        return -EINVAL;

    if (data_dir && data_dir[0]) {
        char index_path[SPOTIPLAY_MAX_PATH * 2];
        int n = snprintf(index_path, sizeof(index_path), "%s/library.idx", data_dir);
        if (n > 0 && n < (int)sizeof(index_path)) {
            int res = library_load_index(lib, index_path, data_dir, music_root);
            if (res == 0)
                return 0;
        }
    }
    return library_scan_dir(lib, data_dir, music_root);
}

static int append_idx_str(char **buf, size_t *len, size_t *cap, const char *s)
{
    size_t n = strlen(s);
    if (*len + n + 1 > *cap) {
        size_t next = (*cap == 0) ? 4096 : (*cap * 2);
        while (next < *len + n + 1)
            next *= 2;
        char *grown = realloc(*buf, next);
        if (!grown)
            return -ENOMEM;
        *buf = grown;
        *cap = next;
    }
    memcpy(*buf + *len, s, n);
    *len += n;
    (*buf)[*len] = '\0';
    return 0;
}

static int append_idx_escaped(char **buf, size_t *len, size_t *cap, const char *s)
{
    for (const char *p = s ? s : ""; *p; ++p) {
        char tmp[3];
        if (*p == '\\') { tmp[0] = '\\'; tmp[1] = '\\'; tmp[2] = '\0'; }
        else if (*p == '\t') { tmp[0] = '\\'; tmp[1] = 't'; tmp[2] = '\0'; }
        else if (*p == '\n') { tmp[0] = '\\'; tmp[1] = 'n'; tmp[2] = '\0'; }
        else if (*p == '\r') continue;
        else { tmp[0] = *p; tmp[1] = '\0'; }
        int rc = append_idx_str(buf, len, cap, tmp);
        if (rc != 0)
            return rc;
    }
    return 0;
}

int library_save_index(const sp_library *lib, const char *index_path)
{
    if (!lib || !index_path || !index_path[0])
        return -EINVAL;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    int err = append_idx_str(&buf, &len, &cap, INDEX_HEADER "\n");
    for (size_t i = 0; i < lib->count && err == 0; ++i) {
        const sp_track *t = &lib->items[i];
        char id_s[32];
        char num_s[64];
        snprintf(id_s, sizeof(id_s), "TRACK\t%016llx\t", (unsigned long long)t->id);
        err = append_idx_str(&buf, &len, &cap, id_s);
        if (err == 0) err = append_idx_escaped(&buf, &len, &cap, t->rel_path);
        if (err == 0) err = append_idx_str(&buf, &len, &cap, "\t");
        if (err == 0) err = append_idx_escaped(&buf, &len, &cap, t->title);
        if (err == 0) err = append_idx_str(&buf, &len, &cap, "\t");
        if (err == 0) err = append_idx_escaped(&buf, &len, &cap, t->artist);
        if (err == 0) err = append_idx_str(&buf, &len, &cap, "\t");
        if (err == 0) err = append_idx_escaped(&buf, &len, &cap, t->album);
        if (err == 0) {
            snprintf(num_s, sizeof(num_s), "\t%u\t%u\t%s\t%06X\t",
                     t->duration_ms, t->sample_rate,
                     t->cover_hash, (unsigned int)(t->accent_rgb & 0xFFFFFFU));
            err = append_idx_str(&buf, &len, &cap, num_s);
        }
        if (err == 0) err = append_idx_escaped(&buf, &len, &cap, t->lrc_rel_path);
        if (err == 0) err = append_idx_str(&buf, &len, &cap, "\n");
    }
    if (err == 0)
        err = atomic_write_file(index_path, buf, len);
    free(buf);
    return err;
}

int library_rescan_merge(sp_library *lib, sp_track_meta_cb meta_cb, void *user_data,
                         size_t *out_added)
{
    if (out_added)
        *out_added = 0;
    if (!lib || !lib->music_root[0])
        return -EINVAL;

    sp_library scanned;
    int rc = library_scan_dir(&scanned, lib->data_dir, lib->music_root);
    if (rc != 0)
        return rc;

    size_t added = 0;
    for (size_t i = 0; i < scanned.count; ++i) {
        sp_track nt = scanned.items[i];
        if (library_find_by_path(lib, nt.rel_path) != NULL)
            continue;
        if (meta_cb) {
            char abs_path[SPOTIPLAY_MAX_PATH * 2];
            if (library_track_abs_path(lib, &nt, abs_path, sizeof(abs_path)) == 0)
                meta_cb(abs_path, &nt, user_data);
        }
        if (!nt.title[0])
            library_path_stem(nt.rel_path, nt.title, sizeof(nt.title));
        rc = library_push(lib, &nt);
        if (rc != 0) {
            library_free(&scanned);
            return rc;
        }
        ++added;
    }

    library_free(&scanned);
    if (out_added)
        *out_added = added;
    return 0;
}

void library_free(sp_library *lib)
{
    if (!lib)
        return;
    free(lib->items);
    lib->items = NULL;
    lib->count = 0;
    lib->capacity = 0;
    lib->loaded_from_index = false;
}

int library_index_by_id(const sp_library *lib, uint64_t id)
{
    if (!lib)
        return -1;
    for (size_t i = 0; i < lib->count; ++i) {
        if (lib->items[i].id == id)
            return (int)i;
    }
    return -1;
}

const sp_track *library_find_by_id(const sp_library *lib, uint64_t id)
{
    int idx = library_index_by_id(lib, id);
    return idx >= 0 ? &lib->items[idx] : NULL;
}

const sp_track *library_find_by_path(const sp_library *lib, const char *rel_path)
{
    if (!lib || !rel_path)
        return NULL;
    for (size_t i = 0; i < lib->count; ++i) {
        if (strcmp(lib->items[i].rel_path, rel_path) == 0)
            return &lib->items[i];
    }
    return NULL;
}

const char *library_track_title(const sp_track *track, char *buf, size_t buf_size)
{
    if (!track)
        return "Unknown Title";
    if (track->title[0])
        return track->title;
    if (buf && buf_size > 0) {
        library_path_stem(track->rel_path, buf, buf_size);
        if (buf[0])
            return buf;
    }
    return "Unknown Title";
}

const char *library_track_artist(const sp_track *track)
{
    if (!track || !track->artist[0])
        return "Unknown Artist";
    return track->artist;
}

int library_track_abs_path(const sp_library *lib, const sp_track *track,
                           char *out, size_t out_size)
{
    if (!lib || !track || !out || out_size == 0)
        return -EINVAL;
    int n = snprintf(out, out_size, "%s/%s", lib->music_root, track->rel_path);
    if (n < 0 || n >= (int)out_size)
        return -ENAMETOOLONG;
    return 0;
}
