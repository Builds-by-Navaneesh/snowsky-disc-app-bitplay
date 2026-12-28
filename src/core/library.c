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
#include <unistd.h>

#define INDEX_HEADER       "SPOTIPLAY_IDX 1"
#define SCAN_MAX_TRACKS    500000U
#define SCAN_MAX_DEPTH     12
#define STR_CHUNK_SIZE     (64U * 1024U)
#define HASH_MIN_CAP       128U

static const char *const k_empty_str = "";

/* ---- Immutable chunked string pool (pointers never invalidate on growth) ---- */

typedef struct sp_str_chunk {
    struct sp_str_chunk *next;
    size_t used;
    size_t cap;
    char data[];
} sp_str_chunk;

typedef struct {
    sp_str_chunk *head;
} sp_str_pool;

static const char *pool_intern(sp_library *lib, const char *s)
{
    if (!lib || !s || !s[0])
        return k_empty_str;

    size_t need = strlen(s) + 1;
    sp_str_pool *pool = (sp_str_pool *)lib->str_pool;
    if (!pool) {
        pool = calloc(1, sizeof(*pool));
        if (!pool)
            return k_empty_str;
        lib->str_pool = pool;
    }

    sp_str_chunk *ch = pool->head;
    if (!ch || ch->used + need > ch->cap) {
        size_t cap = (need > STR_CHUNK_SIZE) ? need : STR_CHUNK_SIZE;
        sp_str_chunk *nc = malloc(sizeof(*nc) + cap);
        if (!nc)
            return k_empty_str;
        nc->next = ch;
        nc->used = 0;
        nc->cap = cap;
        pool->head = nc;
        ch = nc;
    }

    char *dst = ch->data + ch->used;
    memcpy(dst, s, need);
    ch->used += need;
    return dst;
}

static void pool_free(sp_library *lib)
{
    sp_str_pool *pool = (sp_str_pool *)lib->str_pool;
    if (!pool)
        return;
    sp_str_chunk *ch = pool->head;
    while (ch) {
        sp_str_chunk *next = ch->next;
        free(ch);
        ch = next;
    }
    free(pool);
    lib->str_pool = NULL;
}

/* ---- Open-addressing hash tables for O(1) id and rel_path lookup ----
 * Slot values store (track_index + 1); 0 means empty slot. */

typedef struct {
    uint32_t *id_slots;
    uint32_t *path_slots;
    size_t cap; /* Always power of 2 when > 0. */
} sp_lib_index;

static size_t next_pow2(size_t x)
{
    size_t p = HASH_MIN_CAP;
    while (p < x) {
        if (p > ((size_t)-1) / 2)
            return p;
        p *= 2;
    }
    return p;
}

static uint64_t mix_u64(uint64_t h)
{
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ULL;
    h ^= h >> 33;
    return h;
}

static void index_insert_raw(sp_lib_index *ix, const sp_library *lib, size_t idx)
{
    size_t mask = ix->cap - 1;
    const sp_track *t = &lib->items[idx];

    /* Insert into id table. */
    size_t pos = (size_t)(mix_u64(t->id) & mask);
    while (ix->id_slots[pos] != 0)
        pos = (pos + 1) & mask;
    ix->id_slots[pos] = (uint32_t)(idx + 1);

    /* Insert into rel_path table. */
    uint64_t ph = library_hash_path(t->rel_path ? t->rel_path : k_empty_str);
    pos = (size_t)(mix_u64(ph) & mask);
    while (ix->path_slots[pos] != 0)
        pos = (pos + 1) & mask;
    ix->path_slots[pos] = (uint32_t)(idx + 1);
}

static int index_rebuild(sp_library *lib, size_t target_count)
{
    size_t want = target_count < 64 ? HASH_MIN_CAP : target_count * 2U;
    size_t cap = next_pow2(want);

    uint32_t *id_slots = calloc(cap, sizeof(*id_slots));
    uint32_t *path_slots = calloc(cap, sizeof(*path_slots));
    if (!id_slots || !path_slots) {
        free(id_slots);
        free(path_slots);
        return -ENOMEM;
    }

    sp_lib_index *ix = (sp_lib_index *)lib->index_map;
    if (!ix) {
        ix = calloc(1, sizeof(*ix));
        if (!ix) {
            free(id_slots);
            free(path_slots);
            return -ENOMEM;
        }
        lib->index_map = ix;
    } else {
        free(ix->id_slots);
        free(ix->path_slots);
    }
    ix->id_slots = id_slots;
    ix->path_slots = path_slots;
    ix->cap = cap;

    for (size_t i = 0; i < lib->count; ++i)
        index_insert_raw(ix, lib, i);
    return 0;
}

static int index_ensure_room(sp_library *lib)
{
    sp_lib_index *ix = (sp_lib_index *)lib->index_map;
    /* Keep load factor <= 60% for fast O(1) lookups. */
    if (!ix || ix->cap == 0 || (lib->count + 1) * 10U >= ix->cap * 6U)
        return index_rebuild(lib, (lib->count + 1) * 2U);
    return 0;
}

static void index_free(sp_library *lib)
{
    sp_lib_index *ix = (sp_lib_index *)lib->index_map;
    if (!ix)
        return;
    free(ix->id_slots);
    free(ix->path_slots);
    free(ix);
    lib->index_map = NULL;
}

/* ---- Core string & path helpers ---- */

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

static void library_init_meta(sp_library *lib, const char *data_dir, const char *music_root)
{
    memset(lib, 0, sizeof(*lib));
    copy_str(lib->data_dir, sizeof(lib->data_dir), data_dir);
    copy_str(lib->music_root, sizeof(lib->music_root), music_root);
}

const char *library_intern_str(sp_library *lib, const char *s)
{
    return pool_intern(lib, s);
}

int library_add_track(sp_library *lib, uint64_t id, const char *rel_path,
                      const char *title, const char *artist, const char *album,
                      uint32_t duration_ms, uint32_t sample_rate,
                      const char *cover_hash, uint32_t accent_rgb,
                      const char *lrc_rel_path, sp_track **out_track)
{
    if (!lib || !rel_path || !rel_path[0])
        return -EINVAL;

    if (lib->count >= lib->capacity) {
        size_t next_cap = lib->capacity == 0 ? 128U : lib->capacity * 2U;
        sp_track *grown = realloc(lib->items, next_cap * sizeof(*grown));
        if (!grown)
            return -ENOMEM;
        lib->items = grown;
        lib->capacity = next_cap;
    }

    int irc = index_ensure_room(lib);
    if (irc != 0)
        return irc;

    const char *p_rel = pool_intern(lib, rel_path);
    if (p_rel == k_empty_str && rel_path[0])
        return -ENOMEM;

    char stem[SPOTIPLAY_MAX_TEXT];
    const char *use_title = (title && title[0]) ? title : NULL;
    if (!use_title) {
        library_path_stem(rel_path, stem, sizeof(stem));
        use_title = stem;
    }

    size_t idx = lib->count++;
    sp_track *t = &lib->items[idx];
    t->id = id ? id : library_hash_path(rel_path);
    t->rel_path = p_rel;
    t->title = pool_intern(lib, use_title);
    t->artist = pool_intern(lib, artist);
    t->album = pool_intern(lib, album);
    t->cover_hash = pool_intern(lib, cover_hash);
    t->lrc_rel_path = pool_intern(lib, lrc_rel_path);
    t->duration_ms = duration_ms;
    t->sample_rate = sample_rate;
    t->accent_rgb = accent_rgb ? accent_rgb : SPOTIPLAY_DEFAULT_ACCENT;

    index_insert_raw((sp_lib_index *)lib->index_map, lib, idx);
    if (out_track)
        *out_track = t;
    return 0;
}

void library_track_set_meta(sp_library *lib, sp_track *track,
                            const char *title, const char *artist, const char *album)
{
    if (!lib || !track)
        return;
    if (title && title[0])
        track->title = pool_intern(lib, title);
    if (artist && artist[0])
        track->artist = pool_intern(lib, artist);
    if (album && album[0])
        track->album = pool_intern(lib, album);
}

void library_track_set_cover(sp_library *lib, sp_track *track,
                             const char *cover_hash, uint32_t accent_rgb)
{
    if (!lib || !track)
        return;
    if (cover_hash && cover_hash[0])
        track->cover_hash = pool_intern(lib, cover_hash);
    track->accent_rgb = accent_rgb;
}

void library_track_set_lrc(sp_library *lib, sp_track *track, const char *lrc_rel_path)
{
    if (!lib || !track)
        return;
    track->lrc_rel_path = pool_intern(lib, lrc_rel_path);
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

    char rel_path[SPOTIPLAY_MAX_PATH];
    char title[SPOTIPLAY_MAX_TEXT];
    char artist[SPOTIPLAY_MAX_TEXT];
    char album[SPOTIPLAY_MAX_TEXT];
    char lrc[SPOTIPLAY_MAX_PATH];
    rel_path[0] = title[0] = artist[0] = album[0] = lrc[0] = '\0';

    unescape_field(fields[2], rel_path, sizeof(rel_path));
    if (!rel_path[0])
        return 0;

    uint64_t id = 0;
    if (parse_hex_u64(fields[1], &id) != 0)
        id = library_hash_path(rel_path);

    if (nf > 3) unescape_field(fields[3], title, sizeof(title));
    if (nf > 4) unescape_field(fields[4], artist, sizeof(artist));
    if (nf > 5) unescape_field(fields[5], album, sizeof(album));
    uint32_t dur_ms = (nf > 6 && fields[6][0]) ? (uint32_t)strtoul(fields[6], NULL, 10) : 0;
    uint32_t rate_hz = (nf > 7 && fields[7][0]) ? (uint32_t)strtoul(fields[7], NULL, 10) : 0;
    const char *cover = (nf > 8) ? fields[8] : "";
    uint32_t accent = (nf > 9) ? parse_accent(fields[9]) : SPOTIPLAY_DEFAULT_ACCENT;
    if (nf > 10) unescape_field(fields[10], lrc, sizeof(lrc));

    return library_add_track(lib, id, rel_path, title, artist, album,
                             dur_ms, rate_hz, cover, accent, lrc, NULL);
}

/* Stream library.idx line-by-line via getline() so huge indexes never allocate a
 * giant whole-file buffer in RAM. */
int library_load_index(sp_library *lib, const char *index_path,
                       const char *data_dir, const char *music_root)
{
    if (!lib || !index_path)
        return -EINVAL;
    library_init_meta(lib, data_dir, music_root);

    FILE *fp = fopen(index_path, "rb");
    if (!fp)
        return -ENOENT;

    char *line = NULL;
    size_t line_cap = 0;
    ssize_t nread = getline(&line, &line_cap, fp);
    if (nread < 0) {
        free(line);
        fclose(fp);
        return -EINVAL;
    }

    char *hdr = line;
    if ((size_t)nread >= 3 && (unsigned char)hdr[0] == 0xEF &&
        (unsigned char)hdr[1] == 0xBB && (unsigned char)hdr[2] == 0xBF) {
        hdr += 3;
    }
    size_t hl = strlen(hdr);
    while (hl > 0 && (hdr[hl - 1] == '\n' || hdr[hl - 1] == '\r'))
        hdr[--hl] = '\0';

    if (strcmp(hdr, INDEX_HEADER) != 0) {
        free(line);
        fclose(fp);
        return -EINVAL;
    }

    int rc = 0;
    while ((nread = getline(&line, &line_cap, fp)) >= 0) {
        size_t l = (size_t)nread;
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r'))
            line[--l] = '\0';
        if (l == 0)
            continue;
        rc = parse_index_line(lib, line);
        if (rc != 0)
            break;
    }

    free(line);
    fclose(fp);

    if (rc != 0) {
        library_free(lib);
        return rc;
    }
    lib->loaded_from_index = true;
    return 0;
}

static bool is_skipped_dir(const char *name, int depth)
{
    if (name[0] == '.' || strcasecmp(name, "System Volume Information") == 0)
        return true;
    if (depth == 0) {
        return strcasecmp(name, "apps") == 0 ||
               strcasecmp(name, "playlists import") == 0 ||
               strcasecmp(name, "playlists export") == 0 ||
               strcasecmp(name, "$RECYCLE.BIN") == 0 ||
               strcasecmp(name, "LOST.DIR") == 0;
    }
    return false;
}

static int compare_track_rel_path(const void *a, const void *b)
{
    const sp_track *ta = a;
    const sp_track *tb = b;
    return strcasecmp(ta->rel_path ? ta->rel_path : "",
                      tb->rel_path ? tb->rel_path : "");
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
                          const char *rel_dir, int depth,
                          bool merge_mode, sp_track_meta_cb meta_cb,
                          void *user_data, size_t *out_added)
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
            if (!is_skipped_dir(ent->d_name, depth)) {
                int rc = scan_recursive(lib, child_abs, child_rel, depth + 1,
                                        merge_mode, meta_cb, user_data, out_added);
                if (rc != 0) {
                    closedir(d);
                    return rc;
                }
            }
        } else if (S_ISREG(st.st_mode) && library_is_audio_ext(ent->d_name)) {
            if (merge_mode && library_find_by_path(lib, child_rel) != NULL)
                continue;

            char lrc[SPOTIPLAY_MAX_PATH];
            detect_sibling_lrc(abs_dir, rel_dir, ent->d_name, lrc, sizeof(lrc));

            sp_track *nt = NULL;
            int err = library_add_track(lib, library_hash_path(child_rel),
                                        child_rel, NULL, "", "",
                                        0, 0, "", SPOTIPLAY_DEFAULT_ACCENT,
                                        lrc, &nt);
            if (err != 0) {
                closedir(d);
                return err;
            }
            if (meta_cb && nt)
                meta_cb(lib, child_abs, nt, user_data);
            if (out_added)
                ++(*out_added);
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
    int err = scan_recursive(lib, music_root, "", 0, false, NULL, NULL, NULL);
    if (err != 0) {
        library_free(lib);
        return err;
    }
    if (lib->count > 1) {
        qsort(lib->items, lib->count, sizeof(*lib->items), compare_track_rel_path);
        err = index_rebuild(lib, lib->count * 2U);
        if (err != 0) {
            library_free(lib);
            return err;
        }
    }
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

static void fputs_escaped(FILE *fp, const char *s)
{
    for (const char *p = s ? s : ""; *p; ++p) {
        if (*p == '\\') fputs("\\\\", fp);
        else if (*p == '\t') fputs("\\t", fp);
        else if (*p == '\n') fputs("\\n", fp);
        else if (*p == '\r') continue;
        else fputc(*p, fp);
    }
}

/* Stream library.idx straight to a temp file + fsync + atomic rename so saving
 * 100k+ tracks uses O(1) RAM instead of building a giant string buffer. */
int library_save_index(const sp_library *lib, const char *index_path)
{
    if (!lib || !index_path || !index_path[0])
        return -EINVAL;

    size_t plen = strlen(index_path);
    char *tmp_path = malloc(plen + 8);
    if (!tmp_path)
        return -ENOMEM;
    snprintf(tmp_path, plen + 8, "%s.tmp", index_path);

    FILE *fp = fopen(tmp_path, "wb");
    if (!fp && errno == ENOENT) {
        const char *slash = strrchr(tmp_path, '/');
        if (slash && slash > tmp_path) {
            char dir_buf[SPOTIPLAY_MAX_PATH * 2];
            size_t dl = (size_t)(slash - tmp_path);
            if (dl < sizeof(dir_buf)) {
                memcpy(dir_buf, tmp_path, dl);
                dir_buf[dl] = '\0';
                for (char *p = dir_buf + 1; *p; ++p) {
                    if (*p == '/') {
                        *p = '\0';
                        (void)mkdir(dir_buf, 0755);
                        *p = '/';
                    }
                }
                (void)mkdir(dir_buf, 0755);
            }
        }
        fp = fopen(tmp_path, "wb");
    }
    if (!fp) {
        int err = errno ? -errno : -EIO;
        free(tmp_path);
        return err;
    }

    fputs(INDEX_HEADER "\n", fp);
    for (size_t i = 0; i < lib->count; ++i) {
        const sp_track *t = &lib->items[i];
        fprintf(fp, "TRACK\t%016llx\t", (unsigned long long)t->id);
        fputs_escaped(fp, t->rel_path);
        fputc('\t', fp);
        fputs_escaped(fp, t->title);
        fputc('\t', fp);
        fputs_escaped(fp, t->artist);
        fputc('\t', fp);
        fputs_escaped(fp, t->album);
        fprintf(fp, "\t%u\t%u\t%s\t%06X\t",
                t->duration_ms, t->sample_rate,
                t->cover_hash ? t->cover_hash : "",
                (unsigned int)(t->accent_rgb & 0xFFFFFFU));
        fputs_escaped(fp, t->lrc_rel_path);
        fputc('\n', fp);
        if (ferror(fp)) {
            int err = errno ? -errno : -EIO;
            fclose(fp);
            unlink(tmp_path);
            free(tmp_path);
            return err;
        }
    }

    if (fflush(fp) != 0 || ferror(fp)) {
        int err = errno ? -errno : -EIO;
        fclose(fp);
        unlink(tmp_path);
        free(tmp_path);
        return err;
    }
    if (fsync(fileno(fp)) != 0) {
        int err = errno ? -errno : -EIO;
        fclose(fp);
        unlink(tmp_path);
        free(tmp_path);
        return err;
    }
    if (fclose(fp) != 0) {
        int err = errno ? -errno : -EIO;
        unlink(tmp_path);
        free(tmp_path);
        return err;
    }
    if (rename(tmp_path, index_path) != 0) {
        int err = errno ? -errno : -EIO;
        unlink(tmp_path);
        free(tmp_path);
        return err;
    }
    free(tmp_path);
    return 0;
}

/* Single-pass additive rescan: walks music_root directly against lib's O(1) path
 * hash table — zero second full library copy allocated in RAM. */
int library_rescan_merge(sp_library *lib, sp_track_meta_cb meta_cb, void *user_data,
                         size_t *out_added)
{
    if (out_added)
        *out_added = 0;
    if (!lib || !lib->music_root[0])
        return -EINVAL;

    if (!lib->index_map && lib->count > 0) {
        int irc = index_rebuild(lib, lib->count * 2U);
        if (irc != 0)
            return irc;
    }

    size_t added = 0;
    int rc = scan_recursive(lib, lib->music_root, "", 0, true, meta_cb, user_data, &added);
    if (out_added)
        *out_added = added;
    return rc;
}

void library_free(sp_library *lib)
{
    if (!lib)
        return;
    index_free(lib);
    pool_free(lib);
    free(lib->items);
    lib->items = NULL;
    lib->count = 0;
    lib->capacity = 0;
    lib->loaded_from_index = false;
}

int library_index_by_id(const sp_library *lib, uint64_t id)
{
    if (!lib || lib->count == 0)
        return -1;
    const sp_lib_index *ix = (const sp_lib_index *)lib->index_map;
    if (ix && ix->cap > 0 && ix->id_slots) {
        size_t mask = ix->cap - 1;
        size_t pos = (size_t)(mix_u64(id) & mask);
        while (ix->id_slots[pos] != 0) {
            size_t idx = (size_t)(ix->id_slots[pos] - 1U);
            if (idx < lib->count && lib->items[idx].id == id)
                return (int)idx;
            pos = (pos + 1) & mask;
        }
        return -1;
    }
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
    if (!lib || !rel_path || lib->count == 0)
        return NULL;
    const sp_lib_index *ix = (const sp_lib_index *)lib->index_map;
    if (ix && ix->cap > 0 && ix->path_slots) {
        size_t mask = ix->cap - 1;
        uint64_t ph = library_hash_path(rel_path);
        size_t pos = (size_t)(mix_u64(ph) & mask);
        while (ix->path_slots[pos] != 0) {
            size_t idx = (size_t)(ix->path_slots[pos] - 1U);
            if (idx < lib->count && lib->items[idx].rel_path &&
                strcmp(lib->items[idx].rel_path, rel_path) == 0) {
                return &lib->items[idx];
            }
            pos = (pos + 1) & mask;
        }
        return NULL;
    }
    for (size_t i = 0; i < lib->count; ++i) {
        if (lib->items[i].rel_path && strcmp(lib->items[i].rel_path, rel_path) == 0)
            return &lib->items[i];
    }
    return NULL;
}

const char *library_track_title(const sp_track *track, char *buf, size_t buf_size)
{
    if (!track)
        return "Unknown Title";
    if (track->title && track->title[0])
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
    if (!track || !track->artist || !track->artist[0])
        return "Unknown Artist";
    return track->artist;
}

int library_track_abs_path(const sp_library *lib, const sp_track *track,
                           char *out, size_t out_size)
{
    if (!lib || !track || !track->rel_path || !out || out_size == 0)
        return -EINVAL;
    int n = snprintf(out, out_size, "%s/%s", lib->music_root, track->rel_path);
    if (n < 0 || n >= (int)out_size)
        return -ENAMETOOLONG;
    return 0;
}
