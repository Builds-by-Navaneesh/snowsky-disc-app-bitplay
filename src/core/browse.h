#ifndef SPOTIPLAY_BROWSE_H
#define SPOTIPLAY_BROWSE_H

#include "core/types.h"

typedef enum {
    SP_BROWSE_ARTISTS = 0,
    SP_BROWSE_ALBUMS = 1,
} sp_browse_mode;

typedef struct {
    char name[SPOTIPLAY_MAX_TEXT];
    size_t track_count;
    char cover_hash[SPOTIPLAY_COVER_HASH_LEN + 1];
} sp_browse_group;

typedef struct {
    sp_browse_group *items;
    size_t count;
    size_t capacity;
} sp_browse_list;

typedef struct {
    size_t *indices;
    size_t count;
    size_t capacity;
} sp_index_list;

void browse_list_init(sp_browse_list *list);
void browse_list_free(sp_browse_list *list);
int browse_build_groups(const sp_library *lib, sp_browse_mode mode, sp_browse_list *out);

void index_list_init(sp_index_list *list);
void index_list_free(sp_index_list *list);
int browse_collect_group_tracks(const sp_library *lib, sp_browse_mode mode,
                                const char *group_name, sp_index_list *out);
int browse_search_tracks(const sp_library *lib, const char *query, sp_index_list *out);

#endif /* SPOTIPLAY_BROWSE_H */
