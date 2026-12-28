#include "core/playlist.h"

#include "core/atomic_io.h"
#include "core/library.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define PL_HEADER    "SPOTIPLAY_PL 1"
#define PL_MAX_BYTES (4U * 1024U * 1024U)

static void copy_trimmed(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0)
        return;
    dst[0] = '\0';
    if (!src)
        return;
    while (*src && isspace((unsigned char)*src))
        ++src;
    size_t len = strlen(src);
    while (len > 0 && isspace((unsigned char)src[len - 1]))
        --len;
    if (len >= dst_size)
        len = dst_size - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void copy_raw(char *dst, size_t dst_size, const char *src)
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

static int append_escaped(char **buf, size_t *len, size_t *cap, const char *s)
{
    for (const char *p = s ? s : ""; *p; ++p) {
        char tmp[2];
        size_t n = 1;
        if (*p == '\\') {
            tmp[0] = '\\';
            tmp[1] = '\\';
            n = 2;
        } else if (*p == '\t') {
            tmp[0] = '\\';
            tmp[1] = 't';
            n = 2;
        } else if (*p == '\n') {
            tmp[0] = '\\';
            tmp[1] = 'n';
            n = 2;
        } else if (*p == '\r') {
            continue;
        } else {
            tmp[0] = *p;
        }
        if (*len + n + 1 > *cap) {
            size_t next = (*cap == 0) ? 1024 : (*cap * 2);
            while (next < *len + n + 1)
                next *= 2;
            char *grown = realloc(*buf, next);
            if (!grown)
                return -ENOMEM;
            *buf = grown;
            *cap = next;
        }
        memcpy(*buf + *len, tmp, n);
        *len += n;
    }
    return 0;
}

static int append_str(char **buf, size_t *len, size_t *cap, const char *s)
{
    size_t n = strlen(s);
    if (*len + n + 1 > *cap) {
        size_t next = (*cap == 0) ? 1024 : (*cap * 2);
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

static void unescape_str(const char *src, char *dst, size_t dst_size)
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
    uint64_t v = 0;
    for (const char *p = s; *p; ++p) {
        uint64_t d;
        if (*p >= '0' && *p <= '9')
            d = (uint64_t)(*p - '0');
        else if (*p >= 'a' && *p <= 'f')
            d = (uint64_t)(*p - 'a' + 10);
        else if (*p >= 'A' && *p <= 'F')
            d = (uint64_t)(*p - 'A' + 10);
        else
            return -1;
        v = (v << 4) | d;
    }
    *out = v;
    return 0;
}

static int push_item(sp_playlist *pl, uint64_t track_id, const char *rel_path)
{
    if (pl->count >= pl->capacity) {
        size_t next = pl->capacity == 0 ? 16 : pl->capacity * 2;
        sp_playlist_item *grown = realloc(pl->items, next * sizeof(*grown));
        if (!grown)
            return -ENOMEM;
        pl->items = grown;
        pl->capacity = next;
    }
    sp_playlist_item *it = &pl->items[pl->count++];
    it->track_id = track_id;
    copy_raw(it->rel_path, sizeof(it->rel_path), rel_path);
    return 0;
}

static int push_playlist(sp_playlist_store *store, uint32_t id, const char *name,
                         const char *cover_override, sp_playlist **out_pl)
{
    if (store->count >= store->capacity) {
        size_t next = store->capacity == 0 ? 8 : store->capacity * 2;
        sp_playlist *grown = realloc(store->items, next * sizeof(*grown));
        if (!grown)
            return -ENOMEM;
        store->items = grown;
        store->capacity = next;
    }
    sp_playlist *pl = &store->items[store->count++];
    memset(pl, 0, sizeof(*pl));
    pl->id = id;
    copy_raw(pl->name, sizeof(pl->name), name);
    copy_raw(pl->cover_override_hash, sizeof(pl->cover_override_hash), cover_override);
    if (id >= store->next_id)
        store->next_id = id + 1U;
    if (out_pl)
        *out_pl = pl;
    return 0;
}

void playlists_init(sp_playlist_store *store)
{
    if (!store)
        return;
    memset(store, 0, sizeof(*store));
    store->next_id = 1U;
}

void playlists_free(sp_playlist_store *store)
{
    if (!store)
        return;
    for (size_t i = 0; i < store->count; ++i)
        free(store->items[i].items);
    free(store->items);
    store->items = NULL;
    store->count = 0;
    store->capacity = 0;
    store->next_id = 1U;
}

sp_playlist *playlists_find(sp_playlist_store *store, uint32_t id)
{
    if (!store || id == SP_PLAYLIST_ALL_ID)
        return NULL;
    for (size_t i = 0; i < store->count; ++i) {
        if (store->items[i].id == id)
            return &store->items[i];
    }
    return NULL;
}

const sp_playlist *playlists_find_const(const sp_playlist_store *store, uint32_t id)
{
    if (!store || id == SP_PLAYLIST_ALL_ID)
        return NULL;
    for (size_t i = 0; i < store->count; ++i) {
        if (store->items[i].id == id)
            return &store->items[i];
    }
    return NULL;
}

int playlists_load(sp_playlist_store *store, const char *path, const sp_library *lib)
{
    if (!store || !path || !path[0])
        return -EINVAL;
    playlists_free(store);

    size_t len = 0;
    char *buf = read_entire_file(path, PL_MAX_BYTES, &len);
    if (!buf)
        return -ENOENT;

    char *eol = strchr(buf, '\n');
    if (eol)
        *eol = '\0';
    size_t hdr_len = strlen(buf);
    if (hdr_len > 0 && buf[hdr_len - 1] == '\r')
        buf[hdr_len - 1] = '\0';

    if (strcmp(buf, PL_HEADER) != 0) {
        free(buf);
        return -EINVAL;
    }

    sp_playlist *cur_pl = NULL;
    char *cur = eol ? eol + 1 : NULL;
    int err = 0;

    while (cur && *cur && err == 0) {
        char *next = strchr(cur, '\n');
        if (next)
            *next = '\0';
        size_t l = strlen(cur);
        if (l > 0 && cur[l - 1] == '\r')
            cur[l - 1] = '\0';

        if (cur[0] != '\0') {
            char *fields[6];
            int nf = 0;
            fields[nf++] = cur;
            for (char *p = cur; *p && nf < 6; ++p) {
                if (*p == '\t') {
                    *p = '\0';
                    fields[nf++] = p + 1;
                }
            }

            if (strcmp(fields[0], "PL") == 0 && nf >= 3) {
                uint32_t id = (uint32_t)strtoul(fields[1], NULL, 10);
                if (id == SP_PLAYLIST_ALL_ID || playlists_find(store, id))
                    id = store->next_id;
                char name[SPOTIPLAY_MAX_TEXT];
                unescape_str(fields[2], name, sizeof(name));
                const char *cov = (nf >= 4) ? fields[3] : "";
                if (name[0])
                    err = push_playlist(store, id, name, cov, &cur_pl);
                else
                    cur_pl = NULL;
            } else if (strcmp(fields[0], "ITEM") == 0 && cur_pl && nf >= 2) {
                uint64_t tid = 0;
                char rel[SPOTIPLAY_MAX_PATH];
                rel[0] = '\0';
                bool have_id = parse_hex_u64(fields[1], &tid) == 0;
                if (nf >= 3)
                    unescape_str(fields[2], rel, sizeof(rel));
                if (lib) {
                    const sp_track *t = have_id ? library_find_by_id(lib, tid) : NULL;
                    if (!t && rel[0]) {
                        t = library_find_by_path(lib, rel);
                        if (t)
                            tid = t->id;
                    } else if (t && !rel[0]) {
                        copy_raw(rel, sizeof(rel), t->rel_path);
                    }
                } else if (!have_id && rel[0]) {
                    tid = library_hash_path(rel);
                }
                if (have_id || rel[0])
                    err = push_item(cur_pl, tid, rel);
            } else if (strcmp(fields[0], "END") == 0) {
                cur_pl = NULL;
            }
        }
        cur = next ? next + 1 : NULL;
    }

    free(buf);
    if (err != 0)
        playlists_free(store);
    return err;
}

int playlists_save(const sp_playlist_store *store, const char *path)
{
    if (!store || !path || !path[0])
        return -EINVAL;

    char *buf = NULL;
    size_t len = 0;
    size_t cap = 0;
    int err = append_str(&buf, &len, &cap, PL_HEADER "\n");

    for (size_t i = 0; i < store->count && err == 0; ++i) {
        const sp_playlist *pl = &store->items[i];
        char hdr[64];
        snprintf(hdr, sizeof(hdr), "PL\t%u\t", pl->id);
        err = append_str(&buf, &len, &cap, hdr);
        if (err == 0) err = append_escaped(&buf, &len, &cap, pl->name);
        if (err == 0) err = append_str(&buf, &len, &cap, "\t");
        if (err == 0) err = append_escaped(&buf, &len, &cap, pl->cover_override_hash);
        if (err == 0) err = append_str(&buf, &len, &cap, "\n");

        for (size_t j = 0; j < pl->count && err == 0; ++j) {
            const sp_playlist_item *it = &pl->items[j];
            char ihdr[48];
            snprintf(ihdr, sizeof(ihdr), "ITEM\t%016llx\t", (unsigned long long)it->track_id);
            err = append_str(&buf, &len, &cap, ihdr);
            if (err == 0) err = append_escaped(&buf, &len, &cap, it->rel_path);
            if (err == 0) err = append_str(&buf, &len, &cap, "\n");
        }
        if (err == 0) err = append_str(&buf, &len, &cap, "END\n");
    }

    if (err == 0)
        err = atomic_write_file(path, buf, len);
    free(buf);
    return err;
}

int playlists_create(sp_playlist_store *store, const char *name, uint32_t *out_id)
{
    if (!store || !name)
        return -EINVAL;
    char clean[SPOTIPLAY_MAX_TEXT];
    copy_trimmed(clean, sizeof(clean), name);
    if (!clean[0])
        return -EINVAL;

    uint32_t id = store->next_id ? store->next_id : 1U;
    while (id == SP_PLAYLIST_ALL_ID || playlists_find(store, id) != NULL)
        ++id;

    int err = push_playlist(store, id, clean, "", NULL);
    if (err == 0 && out_id)
        *out_id = id;
    return err;
}

int playlists_rename(sp_playlist_store *store, uint32_t id, const char *new_name)
{
    sp_playlist *pl = playlists_find(store, id);
    if (!pl || !new_name)
        return -EINVAL;
    char clean[SPOTIPLAY_MAX_TEXT];
    copy_trimmed(clean, sizeof(clean), new_name);
    if (!clean[0])
        return -EINVAL;
    copy_raw(pl->name, sizeof(pl->name), clean);
    return 0;
}

int playlists_delete(sp_playlist_store *store, uint32_t id)
{
    if (!store || id == SP_PLAYLIST_ALL_ID)
        return -EINVAL;
    for (size_t i = 0; i < store->count; ++i) {
        if (store->items[i].id == id) {
            free(store->items[i].items);
            if (i + 1 < store->count) {
                memmove(&store->items[i], &store->items[i + 1],
                        (store->count - i - 1) * sizeof(*store->items));
            }
            --store->count;
            return 0;
        }
    }
    return -ENOENT;
}

bool playlists_contains(const sp_playlist_store *store, uint32_t id, uint64_t track_id)
{
    const sp_playlist *pl = playlists_find_const(store, id);
    if (!pl)
        return false;
    for (size_t i = 0; i < pl->count; ++i) {
        if (pl->items[i].track_id == track_id)
            return true;
    }
    return false;
}

int playlists_add_track(sp_playlist_store *store, uint32_t id, const sp_track *track)
{
    sp_playlist *pl = playlists_find(store, id);
    if (!pl || !track)
        return -EINVAL;
    if (playlists_contains(store, id, track->id))
        return -EEXIST;
    return push_item(pl, track->id, track->rel_path);
}

int playlists_remove_at(sp_playlist_store *store, uint32_t id, size_t index)
{
    sp_playlist *pl = playlists_find(store, id);
    if (!pl || index >= pl->count)
        return -EINVAL;
    if (index + 1 < pl->count) {
        memmove(&pl->items[index], &pl->items[index + 1],
                (pl->count - index - 1) * sizeof(*pl->items));
    }
    --pl->count;
    return 0;
}

int playlists_move(sp_playlist_store *store, uint32_t id, size_t from_index, size_t to_index)
{
    sp_playlist *pl = playlists_find(store, id);
    if (!pl || from_index >= pl->count || to_index >= pl->count)
        return -EINVAL;
    if (from_index == to_index)
        return 0;

    sp_playlist_item moved = pl->items[from_index];
    if (from_index < to_index) {
        memmove(&pl->items[from_index], &pl->items[from_index + 1],
                (to_index - from_index) * sizeof(*pl->items));
    } else {
        memmove(&pl->items[to_index + 1], &pl->items[to_index],
                (from_index - to_index) * sizeof(*pl->items));
    }
    pl->items[to_index] = moved;
    return 0;
}

int playlists_move_up(sp_playlist_store *store, uint32_t id, size_t index)
{
    if (index == 0)
        return 0;
    return playlists_move(store, id, index, index - 1);
}

int playlists_move_down(sp_playlist_store *store, uint32_t id, size_t index)
{
    const sp_playlist *pl = playlists_find_const(store, id);
    if (!pl || index >= pl->count)
        return -EINVAL;
    if (index + 1 >= pl->count)
        return 0;
    return playlists_move(store, id, index, index + 1);
}

size_t playlists_track_count(const sp_playlist_store *store, uint32_t id, const sp_library *lib)
{
    if (id == SP_PLAYLIST_ALL_ID)
        return lib ? lib->count : 0;
    const sp_playlist *pl = playlists_find_const(store, id);
    return pl ? pl->count : 0;
}

const sp_track *playlists_resolve_track(const sp_playlist_store *store, uint32_t id,
                                        size_t pos, const sp_library *lib)
{
    if (!lib)
        return NULL;
    if (id == SP_PLAYLIST_ALL_ID)
        return pos < lib->count ? &lib->items[pos] : NULL;
    const sp_playlist *pl = playlists_find_const(store, id);
    if (!pl || pos >= pl->count)
        return NULL;
    const sp_track *t = library_find_by_id(lib, pl->items[pos].track_id);
    if (!t && pl->items[pos].rel_path[0])
        t = library_find_by_path(lib, pl->items[pos].rel_path);
    return t;
}

int playlists_find_track_pos(const sp_playlist_store *store, uint32_t id,
                             uint64_t track_id, const sp_library *lib)
{
    if (id == SP_PLAYLIST_ALL_ID)
        return library_index_by_id(lib, track_id);
    const sp_playlist *pl = playlists_find_const(store, id);
    if (!pl)
        return -1;
    for (size_t i = 0; i < pl->count; ++i) {
        if (pl->items[i].track_id == track_id)
            return (int)i;
    }
    return -1;
}

const sp_track *playlists_lead_track_with_cover(const sp_playlist_store *store,
                                                uint32_t id, const sp_library *lib)
{
    if (!lib)
        return NULL;
    size_t n = playlists_track_count(store, id, lib);
    for (size_t i = 0; i < n; ++i) {
        const sp_track *t = playlists_resolve_track(store, id, i, lib);
        if (t && t->cover_hash && t->cover_hash[0])
            return t;
    }
    return n > 0 ? playlists_resolve_track(store, id, 0, lib) : NULL;
}

static bool track_parent_folder(const char *rel_path, char *out, size_t out_size)
{
    if (!rel_path || !out || out_size == 0)
        return false;
    out[0] = '\0';
    const char *slash = strrchr(rel_path, '/');
    if (!slash || slash == rel_path)
        return false;
    const char *prev = slash;
    while (prev > rel_path && prev[-1] != '/')
        --prev;
    size_t len = (size_t)(slash - prev);
    if (len == 0)
        return false;
    if (len >= out_size)
        len = out_size - 1;
    memcpy(out, prev, len);
    out[len] = '\0';
    return true;
}

static sp_playlist *find_playlist_by_name_ci(sp_playlist_store *store, const char *name)
{
    if (!store || !name)
        return NULL;
    for (size_t i = 0; i < store->count; ++i) {
        if (strcasecmp(store->items[i].name, name) == 0)
            return &store->items[i];
    }
    return NULL;
}

typedef struct {
    uint64_t *keys;
    uint8_t *used;
    size_t cap;
} id_hash_set;

static uint64_t pl_mix_u64(uint64_t h)
{
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ULL;
    h ^= h >> 33;
    return h;
}

static size_t pl_pow2(size_t n)
{
    size_t p = 64U;
    while (p < n) p *= 2U;
    return p;
}

static uint64_t hash_str_ci(const char *s)
{
    uint64_t h = 0xCBF29CE484222325ULL;
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; ++p) {
        h ^= (uint64_t)tolower(*p);
        h *= 0x100000001B3ULL;
    }
    return h;
}

static int idset_init(id_hash_set *s, size_t expected)
{
    size_t cap = pl_pow2(expected < 32U ? 64U : expected * 2U);
    s->keys = calloc(cap, sizeof(*s->keys));
    s->used = calloc(cap, sizeof(*s->used));
    if (!s->keys || !s->used) {
        free(s->keys);
        free(s->used);
        s->keys = NULL;
        s->used = NULL;
        s->cap = 0;
        return -ENOMEM;
    }
    s->cap = cap;
    return 0;
}

static void idset_free(id_hash_set *s)
{
    free(s->keys);
    free(s->used);
    s->keys = NULL;
    s->used = NULL;
    s->cap = 0;
}

static bool idset_contains(const id_hash_set *s, uint64_t k)
{
    if (!s->cap) return false;
    size_t mask = s->cap - 1U;
    size_t pos = (size_t)(pl_mix_u64(k) & mask);
    while (s->used[pos]) {
        if (s->keys[pos] == k) return true;
        pos = (pos + 1U) & mask;
    }
    return false;
}

static void idset_insert(id_hash_set *s, uint64_t k)
{
    if (!s->cap) return;
    size_t mask = s->cap - 1U;
    size_t pos = (size_t)(pl_mix_u64(k) & mask);
    while (s->used[pos]) {
        if (s->keys[pos] == k) return;
        pos = (pos + 1U) & mask;
    }
    s->used[pos] = 1;
    s->keys[pos] = k;
}

typedef struct {
    char name[SPOTIPLAY_MAX_TEXT];
    size_t *track_idxs;
    size_t count;
    size_t cap;
} folder_bucket;

static int bucket_push(folder_bucket *b, size_t ti)
{
    if (b->count >= b->cap) {
        size_t next = b->cap == 0 ? 16U : b->cap * 2U;
        size_t *grown = realloc(b->track_idxs, next * sizeof(*grown));
        if (!grown) return -ENOMEM;
        b->track_idxs = grown;
        b->cap = next;
    }
    b->track_idxs[b->count++] = ti;
    return 0;
}

static int cmp_bucket_ci(const void *a, const void *b)
{
    const folder_bucket *ba = a;
    const folder_bucket *bb = b;
    int c = strcasecmp(ba->name, bb->name);
    return c != 0 ? c : strcmp(ba->name, bb->name);
}

/* O(N) folder bucketing + O(1) duplicate checks so syncing 100k+ tracks stays instant. */
int playlists_sync_folders(sp_playlist_store *store, const sp_library *lib,
                           size_t *out_created, size_t *out_added)
{
    if (out_created)
        *out_created = 0;
    if (out_added)
        *out_added = 0;
    if (!store || !lib)
        return -EINVAL;
    if (lib->count == 0)
        return 0;

    folder_bucket *buckets = NULL;
    size_t bcount = 0;
    size_t bcap = 0;

    /* Open-addressing map: folder_name_lower -> (bucket_index + 1). */
    size_t map_cap = 256U;
    uint32_t *map_slots = calloc(map_cap, sizeof(*map_slots));
    if (!map_slots)
        return -ENOMEM;

    int rc = 0;
    for (size_t i = 0; i < lib->count; ++i) {
        char fname[SPOTIPLAY_MAX_TEXT];
        if (!track_parent_folder(lib->items[i].rel_path, fname, sizeof(fname)))
            continue;

        if ((bcount + 1U) * 10U >= map_cap * 6U) {
            size_t new_cap = map_cap * 2U;
            uint32_t *new_slots = calloc(new_cap, sizeof(*new_slots));
            if (!new_slots) { rc = -ENOMEM; break; }
            size_t nmask = new_cap - 1U;
            for (size_t bi = 0; bi < bcount; ++bi) {
                uint64_t h = hash_str_ci(buckets[bi].name);
                size_t p = (size_t)(pl_mix_u64(h) & nmask);
                while (new_slots[p] != 0) p = (p + 1U) & nmask;
                new_slots[p] = (uint32_t)(bi + 1U);
            }
            free(map_slots);
            map_slots = new_slots;
            map_cap = new_cap;
        }

        size_t mask = map_cap - 1U;
        uint64_t h = hash_str_ci(fname);
        size_t pos = (size_t)(pl_mix_u64(h) & mask);
        size_t found = (size_t)-1;
        while (map_slots[pos] != 0) {
            size_t bi = (size_t)(map_slots[pos] - 1U);
            if (strcasecmp(buckets[bi].name, fname) == 0) {
                found = bi;
                break;
            }
            pos = (pos + 1U) & mask;
        }
        if (found == (size_t)-1) {
            if (bcount >= bcap) {
                size_t next = bcap == 0 ? 32U : bcap * 2U;
                folder_bucket *grown = realloc(buckets, next * sizeof(*grown));
                if (!grown) { rc = -ENOMEM; break; }
                buckets = grown;
                bcap = next;
            }
            found = bcount++;
            memset(&buckets[found], 0, sizeof(buckets[found]));
            copy_raw(buckets[found].name, sizeof(buckets[found].name), fname);
            map_slots[pos] = (uint32_t)(found + 1U);
        }
        rc = bucket_push(&buckets[found], i);
        if (rc != 0)
            break;
    }
    free(map_slots);

    if (rc == 0 && bcount > 1)
        qsort(buckets, bcount, sizeof(*buckets), cmp_bucket_ci);

    size_t created = 0;
    size_t added = 0;

    for (size_t bi = 0; bi < bcount && rc == 0; ++bi) {
        folder_bucket *b = &buckets[bi];
        sp_playlist *pl = find_playlist_by_name_ci(store, b->name);
        uint32_t pid = 0;
        if (!pl) {
            rc = playlists_create(store, b->name, &pid);
            if (rc != 0) break;
            ++created;
            pl = playlists_find(store, pid);
        } else {
            pid = pl->id;
        }
        if (!pl)
            continue;

        id_hash_set seen = { 0 };
        rc = idset_init(&seen, pl->count + b->count);
        if (rc != 0) break;
        for (size_t k = 0; k < pl->count; ++k)
            idset_insert(&seen, pl->items[k].track_id);

        for (size_t ti = 0; ti < b->count; ++ti) {
            const sp_track *t = &lib->items[b->track_idxs[ti]];
            if (idset_contains(&seen, t->id))
                continue;
            if (pl->count >= pl->capacity) {
                size_t next = pl->capacity == 0 ? 16U : pl->capacity * 2U;
                sp_playlist_item *grown = realloc(pl->items, next * sizeof(*grown));
                if (!grown) { rc = -ENOMEM; break; }
                pl->items = grown;
                pl->capacity = next;
            }
            sp_playlist_item *it = &pl->items[pl->count++];
            it->track_id = t->id;
            copy_raw(it->rel_path, sizeof(it->rel_path), t->rel_path);
            idset_insert(&seen, t->id);
            ++added;
        }
        idset_free(&seen);
    }

    for (size_t bi = 0; bi < bcount; ++bi)
        free(buckets[bi].track_idxs);
    free(buckets);

    if (out_created)
        *out_created = created;
    if (out_added)
        *out_added = added;
    return rc;
}
