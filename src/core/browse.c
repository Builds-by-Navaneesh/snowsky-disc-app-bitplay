#include "core/browse.h"

#include "core/library.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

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

static const char *group_key(const sp_track *t, sp_browse_mode mode)
{
    if (mode == SP_BROWSE_ARTISTS)
        return (t->artist && t->artist[0]) ? t->artist : "Unknown Artist";
    return (t->album && t->album[0]) ? t->album : "Unknown Album";
}

static int cmp_group(const void *a, const void *b)
{
    const sp_browse_group *ga = a;
    const sp_browse_group *gb = b;
    return strcasecmp(ga->name, gb->name);
}

static bool contains_ci(const char *haystack, const char *needle)
{
    if (!needle || !needle[0])
        return true;
    if (!haystack || !haystack[0])
        return false;
    size_t nlen = strlen(needle);
    for (const char *h = haystack; *h; ++h) {
        size_t i = 0;
        while (i < nlen && h[i] &&
               tolower((unsigned char)h[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen)
            return true;
    }
    return false;
}

void browse_list_init(sp_browse_list *list)
{
    if (!list)
        return;
    memset(list, 0, sizeof(*list));
}

void browse_list_free(sp_browse_list *list)
{
    if (!list)
        return;
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

void index_list_init(sp_index_list *list)
{
    if (!list)
        return;
    memset(list, 0, sizeof(*list));
}

void index_list_free(sp_index_list *list)
{
    if (!list)
        return;
    free(list->indices);
    list->indices = NULL;
    list->count = 0;
    list->capacity = 0;
}

static int push_index(sp_index_list *list, size_t idx)
{
    if (list->count >= list->capacity) {
        size_t next = list->capacity == 0 ? 16 : list->capacity * 2;
        size_t *grown = realloc(list->indices, next * sizeof(*grown));
        if (!grown)
            return -ENOMEM;
        list->indices = grown;
        list->capacity = next;
    }
    list->indices[list->count++] = idx;
    return 0;
}

int browse_build_groups(const sp_library *lib, sp_browse_mode mode, sp_browse_list *out)
{
    if (!out)
        return -EINVAL;
    browse_list_free(out);
    if (!lib || lib->count == 0)
        return 0;

    for (size_t i = 0; i < lib->count; ++i) {
        const sp_track *t = &lib->items[i];
        const char *key = group_key(t, mode);
        size_t found = out->count;
        for (size_t g = 0; g < out->count; ++g) {
            if (strcasecmp(out->items[g].name, key) == 0) {
                found = g;
                break;
            }
        }
        if (found < out->count) {
            ++out->items[found].track_count;
            if (!out->items[found].cover_hash[0] && t->cover_hash && t->cover_hash[0])
                copy_str(out->items[found].cover_hash, sizeof(out->items[found].cover_hash), t->cover_hash);
        } else {
            if (out->count >= out->capacity) {
                size_t next = out->capacity == 0 ? 16 : out->capacity * 2;
                sp_browse_group *grown = realloc(out->items, next * sizeof(*grown));
                if (!grown) {
                    browse_list_free(out);
                    return -ENOMEM;
                }
                out->items = grown;
                out->capacity = next;
            }
            sp_browse_group *ng = &out->items[out->count++];
            memset(ng, 0, sizeof(*ng));
            copy_str(ng->name, sizeof(ng->name), key);
            ng->track_count = 1;
            if (t->cover_hash && t->cover_hash[0])
                copy_str(ng->cover_hash, sizeof(ng->cover_hash), t->cover_hash);
        }
    }

    if (out->count > 1)
        qsort(out->items, out->count, sizeof(*out->items), cmp_group);
    return 0;
}

int browse_collect_group_tracks(const sp_library *lib, sp_browse_mode mode,
                                const char *group_name, sp_index_list *out)
{
    if (!out || !group_name)
        return -EINVAL;
    index_list_free(out);
    if (!lib)
        return 0;
    for (size_t i = 0; i < lib->count; ++i) {
        if (strcasecmp(group_key(&lib->items[i], mode), group_name) == 0) {
            int rc = push_index(out, i);
            if (rc != 0) {
                index_list_free(out);
                return rc;
            }
        }
    }
    return 0;
}

int browse_search_tracks(const sp_library *lib, const char *query, sp_index_list *out)
{
    if (!out)
        return -EINVAL;
    index_list_free(out);
    if (!lib || !query)
        return 0;

    while (*query == ' ' || *query == '\t')
        ++query;
    if (!query[0])
        return 0;

    char clean[SPOTIPLAY_MAX_TEXT];
    copy_str(clean, sizeof(clean), query);
    size_t len = strlen(clean);
    while (len > 0 && (clean[len - 1] == ' ' || clean[len - 1] == '\t'))
        clean[--len] = '\0';
    if (!clean[0])
        return 0;

    for (size_t i = 0; i < lib->count; ++i) {
        const sp_track *t = &lib->items[i];
        char stem[SPOTIPLAY_MAX_TEXT];
        library_path_stem(t->rel_path, stem, sizeof(stem));
        if (contains_ci(t->title, clean) ||
            contains_ci(stem, clean) ||
            contains_ci(t->artist, clean) ||
            contains_ci(t->album, clean)) {
            int rc = push_index(out, i);
            if (rc != 0) {
                index_list_free(out);
                return rc;
            }
        }
    }
    return 0;
}
