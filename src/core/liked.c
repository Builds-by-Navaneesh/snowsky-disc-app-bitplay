#include "core/liked.h"

#include "core/atomic_io.h"
#include "core/library.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIKED_HEADER    "SPOTIPLAY_LIKED 1"
#define LIKED_MAX_BYTES (1024U * 1024U)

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

static int parse_hex_u64(const char *s, uint64_t *out)
{
    if (!s || !s[0] || !out)
        return -1;
    uint64_t v = 0;
    for (const char *p = s; *p; ++p) {
        uint64_t d;
        if (*p >= '0' && *p <= '9') d = (uint64_t)(*p - '0');
        else if (*p >= 'a' && *p <= 'f') d = (uint64_t)(*p - 'a' + 10);
        else if (*p >= 'A' && *p <= 'F') d = (uint64_t)(*p - 'A' + 10);
        else return -1;
        v = (v << 4) | d;
    }
    *out = v;
    return 0;
}

static void unescape_str(const char *src, char *dst, size_t dst_size)
{
    size_t o = 0;
    for (size_t i = 0; src && src[i] && o + 1 < dst_size; ++i) {
        if (src[i] == '\\' && src[i + 1]) {
            ++i;
            if (src[i] == 't') dst[o++] = '\t';
            else if (src[i] == 'n') dst[o++] = '\n';
            else dst[o++] = src[i];
        } else {
            dst[o++] = src[i];
        }
    }
    dst[o] = '\0';
}

static int append_str(char **buf, size_t *len, size_t *cap, const char *s)
{
    size_t n = strlen(s);
    if (*len + n + 1 > *cap) {
        size_t next = (*cap == 0) ? 512 : (*cap * 2);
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

static int append_escaped(char **buf, size_t *len, size_t *cap, const char *s)
{
    for (const char *p = s ? s : ""; *p; ++p) {
        char tmp[3];
        if (*p == '\\') { tmp[0] = '\\'; tmp[1] = '\\'; tmp[2] = '\0'; }
        else if (*p == '\t') { tmp[0] = '\\'; tmp[1] = 't'; tmp[2] = '\0'; }
        else if (*p == '\n') { tmp[0] = '\\'; tmp[1] = 'n'; tmp[2] = '\0'; }
        else if (*p == '\r') continue;
        else { tmp[0] = *p; tmp[1] = '\0'; }
        int rc = append_str(buf, len, cap, tmp);
        if (rc != 0)
            return rc;
    }
    return 0;
}

static int push_item(sp_liked_store *store, uint64_t track_id, const char *rel_path)
{
    if (store->count >= store->capacity) {
        size_t next = store->capacity == 0 ? 16 : store->capacity * 2;
        sp_liked_item *grown = realloc(store->items, next * sizeof(*grown));
        if (!grown)
            return -ENOMEM;
        store->items = grown;
        store->capacity = next;
    }
    store->items[store->count].track_id = track_id;
    copy_raw(store->items[store->count].rel_path, sizeof(store->items[store->count].rel_path), rel_path);
    ++store->count;
    return 0;
}

void liked_init(sp_liked_store *store)
{
    if (!store)
        return;
    memset(store, 0, sizeof(*store));
}

void liked_free(sp_liked_store *store)
{
    if (!store)
        return;
    free(store->items);
    store->items = NULL;
    store->count = 0;
    store->capacity = 0;
}

bool liked_contains(const sp_liked_store *store, uint64_t track_id)
{
    if (!store || track_id == 0)
        return false;
    for (size_t i = 0; i < store->count; ++i) {
        if (store->items[i].track_id == track_id)
            return true;
    }
    return false;
}

bool liked_toggle(sp_liked_store *store, const sp_track *track)
{
    if (!store || !track)
        return false;
    for (size_t i = 0; i < store->count; ++i) {
        if (store->items[i].track_id == track->id) {
            if (i + 1 < store->count) {
                memmove(&store->items[i], &store->items[i + 1],
                        (store->count - i - 1) * sizeof(*store->items));
            }
            --store->count;
            return false;
        }
    }
    (void)push_item(store, track->id, track->rel_path);
    return true;
}

const sp_track *liked_resolve_track(const sp_liked_store *store, size_t pos, const sp_library *lib)
{
    if (!store || !lib || pos >= store->count)
        return NULL;
    const sp_track *t = library_find_by_id(lib, store->items[pos].track_id);
    if (!t && store->items[pos].rel_path[0])
        t = library_find_by_path(lib, store->items[pos].rel_path);
    return t;
}

const sp_track *liked_lead_track_with_cover(const sp_liked_store *store, const sp_library *lib)
{
    if (!store || !lib)
        return NULL;
    for (size_t i = 0; i < store->count; ++i) {
        const sp_track *t = liked_resolve_track(store, i, lib);
        if (t && t->cover_hash && t->cover_hash[0])
            return t;
    }
    return store->count > 0 ? liked_resolve_track(store, 0, lib) : NULL;
}

int liked_save(const sp_liked_store *store, const char *path)
{
    if (!store || !path || !path[0])
        return -EINVAL;
    char *buf = NULL;
    size_t len = 0, cap = 0;
    int err = append_str(&buf, &len, &cap, LIKED_HEADER "\n");
    for (size_t i = 0; i < store->count && err == 0; ++i) {
        char hdr[48];
        snprintf(hdr, sizeof(hdr), "LIKE\t%016llx\t", (unsigned long long)store->items[i].track_id);
        err = append_str(&buf, &len, &cap, hdr);
        if (err == 0) err = append_escaped(&buf, &len, &cap, store->items[i].rel_path);
        if (err == 0) err = append_str(&buf, &len, &cap, "\n");
    }
    if (err == 0)
        err = atomic_write_file(path, buf, len);
    free(buf);
    return err;
}

int liked_load(sp_liked_store *store, const char *path, const sp_library *lib)
{
    if (!store || !path || !path[0])
        return -EINVAL;
    liked_free(store);

    size_t len = 0;
    char *buf = read_entire_file(path, LIKED_MAX_BYTES, &len);
    if (!buf)
        return -ENOENT;

    char *eol = strchr(buf, '\n');
    if (eol) *eol = '\0';
    size_t hl = strlen(buf);
    if (hl > 0 && buf[hl - 1] == '\r') buf[hl - 1] = '\0';
    if (strcmp(buf, LIKED_HEADER) != 0) {
        free(buf);
        return -EINVAL;
    }

    char *cur = eol ? eol + 1 : NULL;
    while (cur && *cur) {
        char *next = strchr(cur, '\n');
        if (next) *next = '\0';
        size_t l = strlen(cur);
        if (l > 0 && cur[l - 1] == '\r') cur[l - 1] = '\0';

        if (strncmp(cur, "LIKE\t", 5) == 0) {
            char *id_s = cur + 5;
            char *tab = strchr(id_s, '\t');
            char rel[SPOTIPLAY_MAX_PATH] = { 0 };
            if (tab) {
                *tab = '\0';
                unescape_str(tab + 1, rel, sizeof(rel));
            }
            uint64_t tid = 0;
            bool ok = (parse_hex_u64(id_s, &tid) == 0);
            if (lib) {
                const sp_track *t = ok ? library_find_by_id(lib, tid) : NULL;
                if (!t && rel[0]) {
                    t = library_find_by_path(lib, rel);
                    if (t) tid = t->id;
                } else if (t && !rel[0]) {
                    copy_raw(rel, sizeof(rel), t->rel_path);
                }
            } else if (!ok && rel[0]) {
                tid = library_hash_path(rel);
            }
            if ((ok || rel[0]) && !liked_contains(store, tid))
                (void)push_item(store, tid, rel);
        }
        cur = next ? next + 1 : NULL;
    }

    free(buf);
    return 0;
}
