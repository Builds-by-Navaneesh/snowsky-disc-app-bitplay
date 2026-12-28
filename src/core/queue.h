#ifndef SPOTIPLAY_QUEUE_H
#define SPOTIPLAY_QUEUE_H

#include "core/types.h"

typedef struct {
    uint64_t track_id;
    char rel_path[SPOTIPLAY_MAX_PATH];
} sp_queue_item;

typedef struct {
    sp_queue_item *items;
    size_t count;
    size_t capacity;
} sp_queue;

void queue_init(sp_queue *q);
void queue_free(sp_queue *q);
void queue_clear(sp_queue *q);

/* "Play next": insert at front (index 0). */
int queue_push_front(sp_queue *q, const sp_track *track);
int queue_push_front_raw(sp_queue *q, uint64_t track_id, const char *rel_path);

/* "Add to queue": append to end. */
int queue_push_back(sp_queue *q, const sp_track *track);
int queue_push_back_raw(sp_queue *q, uint64_t track_id, const char *rel_path);

/* Pop front item into *out. Returns true if an item was popped, false if empty. */
bool queue_pop_front(sp_queue *q, sp_queue_item *out);

/* Order-preserving editing (never sorts alphabetically). */
int queue_remove_at(sp_queue *q, size_t index);
int queue_move(sp_queue *q, size_t from_index, size_t to_index);
int queue_move_up(sp_queue *q, size_t index);
int queue_move_down(sp_queue *q, size_t index);

/* Resolve queue entry against library (by track_id, falling back to rel_path). */
const sp_track *queue_resolve_track(const sp_queue *q, size_t index, const sp_library *lib);

#endif /* SPOTIPLAY_QUEUE_H */
