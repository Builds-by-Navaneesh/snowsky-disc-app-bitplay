#ifndef SPOTIPLAY_LIKED_H
#define SPOTIPLAY_LIKED_H

#include "core/types.h"

typedef struct {
    uint64_t track_id;
    char rel_path[SPOTIPLAY_MAX_PATH];
} sp_liked_item;

typedef struct {
    sp_liked_item *items;
    size_t count;
    size_t capacity;
} sp_liked_store;

void liked_init(sp_liked_store *store);
void liked_free(sp_liked_store *store);

/* Atomic save/load (data/liked.dat, SPOTIPLAY_LIKED 1). Preserves added order. */
int liked_load(sp_liked_store *store, const char *path, const sp_library *lib);
int liked_save(const sp_liked_store *store, const char *path);

bool liked_contains(const sp_liked_store *store, uint64_t track_id);
/* Returns true if track is now liked, false if unliked. */
bool liked_toggle(sp_liked_store *store, const sp_track *track);
const sp_track *liked_resolve_track(const sp_liked_store *store, size_t pos, const sp_library *lib);
const sp_track *liked_lead_track_with_cover(const sp_liked_store *store, const sp_library *lib);

#endif /* SPOTIPLAY_LIKED_H */
