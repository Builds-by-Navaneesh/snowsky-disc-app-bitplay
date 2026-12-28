#include "core/queue.h"

#include "core/library.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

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

static int ensure_cap(sp_queue *q, size_t need)
{
    if (q->capacity >= need)
        return 0;
    size_t next = q->capacity == 0 ? 16 : q->capacity * 2;
    while (next < need)
        next *= 2;
    sp_queue_item *grown = realloc(q->items, next * sizeof(*grown));
    if (!grown)
        return -ENOMEM;
    q->items = grown;
    q->capacity = next;
    return 0;
}

void queue_init(sp_queue *q)
{
    if (!q)
        return;
    memset(q, 0, sizeof(*q));
}

void queue_free(sp_queue *q)
{
    if (!q)
        return;
    free(q->items);
    q->items = NULL;
    q->count = 0;
    q->capacity = 0;
}

void queue_clear(sp_queue *q)
{
    if (!q)
        return;
    q->count = 0;
}

int queue_push_front_raw(sp_queue *q, uint64_t track_id, const char *rel_path)
{
    if (!q || (track_id == 0 && (!rel_path || !rel_path[0])))
        return -EINVAL;
    int err = ensure_cap(q, q->count + 1);
    if (err != 0)
        return err;
    if (q->count > 0)
        memmove(&q->items[1], &q->items[0], q->count * sizeof(*q->items));
    q->items[0].track_id = track_id;
    copy_raw(q->items[0].rel_path, sizeof(q->items[0].rel_path), rel_path);
    ++q->count;
    return 0;
}

int queue_push_front(sp_queue *q, const sp_track *track)
{
    if (!track)
        return -EINVAL;
    return queue_push_front_raw(q, track->id, track->rel_path);
}

int queue_push_back_raw(sp_queue *q, uint64_t track_id, const char *rel_path)
{
    if (!q || (track_id == 0 && (!rel_path || !rel_path[0])))
        return -EINVAL;
    int err = ensure_cap(q, q->count + 1);
    if (err != 0)
        return err;
    q->items[q->count].track_id = track_id;
    copy_raw(q->items[q->count].rel_path, sizeof(q->items[q->count].rel_path), rel_path);
    ++q->count;
    return 0;
}

int queue_push_back(sp_queue *q, const sp_track *track)
{
    if (!track)
        return -EINVAL;
    return queue_push_back_raw(q, track->id, track->rel_path);
}

bool queue_pop_front(sp_queue *q, sp_queue_item *out)
{
    if (!q || q->count == 0)
        return false;
    if (out)
        *out = q->items[0];
    if (q->count > 1)
        memmove(&q->items[0], &q->items[1], (q->count - 1) * sizeof(*q->items));
    --q->count;
    return true;
}

int queue_remove_at(sp_queue *q, size_t index)
{
    if (!q || index >= q->count)
        return -EINVAL;
    if (index + 1 < q->count)
        memmove(&q->items[index], &q->items[index + 1], (q->count - index - 1) * sizeof(*q->items));
    --q->count;
    return 0;
}

int queue_move(sp_queue *q, size_t from_index, size_t to_index)
{
    if (!q || from_index >= q->count || to_index >= q->count)
        return -EINVAL;
    if (from_index == to_index)
        return 0;
    sp_queue_item moved = q->items[from_index];
    if (from_index < to_index) {
        memmove(&q->items[from_index], &q->items[from_index + 1],
                (to_index - from_index) * sizeof(*q->items));
    } else {
        memmove(&q->items[to_index + 1], &q->items[to_index],
                (from_index - to_index) * sizeof(*q->items));
    }
    q->items[to_index] = moved;
    return 0;
}

int queue_move_up(sp_queue *q, size_t index)
{
    if (!q || index >= q->count)
        return -EINVAL;
    if (index == 0)
        return 0;
    return queue_move(q, index, index - 1);
}

int queue_move_down(sp_queue *q, size_t index)
{
    if (!q || index >= q->count)
        return -EINVAL;
    if (index + 1 >= q->count)
        return 0;
    return queue_move(q, index, index + 1);
}

const sp_track *queue_resolve_track(const sp_queue *q, size_t index, const sp_library *lib)
{
    if (!q || !lib || index >= q->count)
        return NULL;
    const sp_track *t = library_find_by_id(lib, q->items[index].track_id);
    if (!t && q->items[index].rel_path[0])
        t = library_find_by_path(lib, q->items[index].rel_path);
    return t;
}
