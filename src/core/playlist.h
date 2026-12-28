#ifndef SPOTIPLAY_PLAYLIST_H
#define SPOTIPLAY_PLAYLIST_H

#include "core/types.h"

#define SP_PLAYLIST_ALL_ID    0U
#define SP_PLAYLIST_LIKED_ID  0xFFFFFF01U
#define SP_PLAYLIST_FILTER_ID 0xFFFFFF02U
#define SP_PLAYLIST_IS_USER(id) ((id) != SP_PLAYLIST_ALL_ID && (id) < 0xFFFFFF00U)

typedef struct {
    uint64_t track_id;
    char rel_path[SPOTIPLAY_MAX_PATH];
} sp_playlist_item;

typedef struct {
    uint32_t id; /* Always >= 1 for user playlists (0 is virtual All Songs). */
    char name[SPOTIPLAY_MAX_TEXT];
    char cover_override_hash[SPOTIPLAY_COVER_HASH_LEN + 1];
    sp_playlist_item *items;
    size_t count;
    size_t capacity;
} sp_playlist;

typedef struct {
    sp_playlist *items;
    size_t count;
    size_t capacity;
    uint32_t next_id;
} sp_playlist_store;

void playlists_init(sp_playlist_store *store);
void playlists_free(sp_playlist_store *store);

/* Atomic load/save (SPOTIPLAY_PL 1). Strictly preserves saved order; NEVER sorts. */
int playlists_load(sp_playlist_store *store, const char *path, const sp_library *lib);
int playlists_save(const sp_playlist_store *store, const char *path);

/* Lookup user playlist by non-zero ID (returns NULL for 0 or missing). */
sp_playlist *playlists_find(sp_playlist_store *store, uint32_t id);
const sp_playlist *playlists_find_const(const sp_playlist_store *store, uint32_t id);

/* CRUD on user playlists. Returns 0 on success, negative errno on error. */
int playlists_create(sp_playlist_store *store, const char *name, uint32_t *out_id);
int playlists_rename(sp_playlist_store *store, uint32_t id, const char *new_name);
int playlists_delete(sp_playlist_store *store, uint32_t id);

/* Track membership & order-preserving editing (never sorts alphabetically). */
bool playlists_contains(const sp_playlist_store *store, uint32_t id, uint64_t track_id);
int playlists_add_track(sp_playlist_store *store, uint32_t id, const sp_track *track);
int playlists_remove_at(sp_playlist_store *store, uint32_t id, size_t index);
int playlists_move(sp_playlist_store *store, uint32_t id, size_t from_index, size_t to_index);
int playlists_move_up(sp_playlist_store *store, uint32_t id, size_t index);
int playlists_move_down(sp_playlist_store *store, uint32_t id, size_t index);

/* Helpers supporting both virtual All Songs (id == 0) and user playlists (id >= 1). */
size_t playlists_track_count(const sp_playlist_store *store, uint32_t id, const sp_library *lib);
const sp_track *playlists_resolve_track(const sp_playlist_store *store, uint32_t id,
                                        size_t pos, const sp_library *lib);
int playlists_find_track_pos(const sp_playlist_store *store, uint32_t id,
                             uint64_t track_id, const sp_library *lib);
const sp_track *playlists_lead_track_with_cover(const sp_playlist_store *store,
                                                uint32_t id, const sp_library *lib);

/* Create/sync playlists from immediate parent folder names of tracks in lib.
 * Tracks at the SD root (no '/' in rel_path) remain in All Songs only.
 * Existing playlists matching a folder name (case-insensitive) preserve their
 * saved order and only append newly discovered tracks (deduplicated). */
int playlists_sync_folders(sp_playlist_store *store, const sp_library *lib,
                           size_t *out_created, size_t *out_added);

#endif /* SPOTIPLAY_PLAYLIST_H */
