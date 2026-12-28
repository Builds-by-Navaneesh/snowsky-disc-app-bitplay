#include "core/player_logic.h"

#include "core/atomic_io.h"
#include "core/library.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STATE_HEADER "SPOTIPLAY_ST 1"
#define STATE_MAX_BYTES (64U * 1024U)

static uint32_t xorshift32(uint32_t *state)
{
    uint32_t x = *state ? *state : 0xA3C59AC3U;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void rebuild_shuffle_order(sp_player_logic *pl)
{
    if (!pl || pl->track_count == 0) {
        if (pl)
            pl->order_pos = 0;
        return;
    }
    if (pl->order_cap < pl->track_count) {
        size_t *grown = realloc(pl->order, pl->track_count * sizeof(*grown));
        if (!grown)
            return;
        pl->order = grown;
        pl->order_cap = pl->track_count;
    }

    for (size_t i = 0; i < pl->track_count; ++i)
        pl->order[i] = i;

    if (pl->shuffle && pl->track_count > 1) {
        /* Anchor current track at slot 0 so shuffle starts cleanly from here. */
        size_t start = 0;
        if (pl->has_track && pl->current_index < pl->track_count) {
            size_t tmp = pl->order[0];
            pl->order[0] = pl->order[pl->current_index];
            pl->order[pl->current_index] = tmp;
            start = 1;
        }
        for (size_t i = pl->track_count - 1; i > start; --i) {
            size_t j = start + (size_t)(xorshift32(&pl->rng_state) % (uint32_t)(i - start + 1));
            size_t tmp = pl->order[i];
            pl->order[i] = pl->order[j];
            pl->order[j] = tmp;
        }
        pl->order_pos = 0;
    } else {
        pl->order_pos = (pl->has_track && pl->current_index < pl->track_count)
                            ? pl->current_index
                            : 0;
    }
}

void player_logic_init(sp_player_logic *pl, size_t track_count)
{
    if (!pl)
        return;
    memset(pl, 0, sizeof(*pl));
    pl->track_count = track_count;
    pl->volume = SPOTIPLAY_DEFAULT_VOLUME;
    pl->repeat = SP_REPEAT_OFF;
    pl->rng_state = 0x517CC1B7U;
    rebuild_shuffle_order(pl);
}

void player_logic_free(sp_player_logic *pl)
{
    if (!pl)
        return;
    free(pl->order);
    pl->order = NULL;
    pl->order_cap = 0;
    pl->order_pos = 0;
}

void player_logic_set_track_count(sp_player_logic *pl, size_t track_count)
{
    if (!pl)
        return;
    pl->track_count = track_count;
    if (track_count == 0) {
        pl->has_track = false;
        pl->current_index = 0;
        pl->order_pos = 0;
        return;
    }
    if (pl->current_index >= track_count)
        pl->current_index = track_count - 1;
    rebuild_shuffle_order(pl);
}

bool player_logic_select(sp_player_logic *pl, size_t index, uint64_t track_id)
{
    if (!pl || index >= pl->track_count)
        return false;
    pl->has_track = true;
    pl->current_index = index;
    pl->current_track_id = track_id;
    pl->position_ms = 0;

    if (pl->order && pl->order_cap >= pl->track_count) {
        if (pl->shuffle) {
            bool found = false;
            for (size_t i = 0; i < pl->track_count; ++i) {
                if (pl->order[i] == index) {
                    pl->order_pos = i;
                    found = true;
                    break;
                }
            }
            if (!found)
                rebuild_shuffle_order(pl);
        } else {
            pl->order_pos = index;
        }
    }
    return true;
}

sp_nav_result player_logic_next(sp_player_logic *pl, bool auto_advance, size_t *out_index)
{
    if (!pl || pl->track_count == 0)
        return SP_NAV_NONE;

    if (auto_advance && pl->play_once && pl->has_track)
        return SP_NAV_NONE;

    if (auto_advance && pl->repeat == SP_REPEAT_ONE && pl->has_track) {
        if (out_index)
            *out_index = pl->current_index;
        return SP_NAV_RESTART;
    }

    if (!pl->has_track) {
        size_t first = (pl->shuffle && pl->order) ? pl->order[0] : 0;
        pl->order_pos = 0;
        pl->current_index = first;
        pl->has_track = true;
        if (out_index)
            *out_index = first;
        return SP_NAV_TRACK;
    }

    size_t pos = pl->shuffle ? pl->order_pos : pl->current_index;
    if (pos + 1 < pl->track_count) {
        pos += 1;
    } else if (pl->repeat == SP_REPEAT_ALL || (!auto_advance && pl->track_count > 0 && pl->repeat == SP_REPEAT_ONE)) {
        if (pl->shuffle)
            rebuild_shuffle_order(pl);
        pos = 0;
    } else {
        return SP_NAV_NONE;
    }

    size_t next_idx = (pl->shuffle && pl->order) ? pl->order[pos] : pos;
    pl->order_pos = pos;
    pl->current_index = next_idx;
    pl->position_ms = 0;
    if (out_index)
        *out_index = next_idx;
    return SP_NAV_TRACK;
}

sp_nav_result player_logic_prev(sp_player_logic *pl, uint32_t position_ms, size_t *out_index)
{
    if (!pl || pl->track_count == 0)
        return SP_NAV_NONE;

    if (pl->has_track && position_ms > SP_PREV_RESTART_MS) {
        pl->position_ms = 0;
        if (out_index)
            *out_index = pl->current_index;
        return SP_NAV_RESTART;
    }

    if (!pl->has_track) {
        if (out_index)
            *out_index = 0;
        pl->current_index = 0;
        pl->has_track = true;
        return SP_NAV_TRACK;
    }

    size_t pos = pl->shuffle ? pl->order_pos : pl->current_index;
    if (pos > 0) {
        pos -= 1;
    } else if (pl->repeat == SP_REPEAT_ALL) {
        pos = pl->track_count - 1;
    } else {
        pl->position_ms = 0;
        if (out_index)
            *out_index = pl->current_index;
        return SP_NAV_RESTART;
    }

    size_t prev_idx = (pl->shuffle && pl->order) ? pl->order[pos] : pos;
    pl->order_pos = pos;
    pl->current_index = prev_idx;
    pl->position_ms = 0;
    if (out_index)
        *out_index = prev_idx;
    return SP_NAV_TRACK;
}

void player_logic_set_shuffle(sp_player_logic *pl, bool enabled)
{
    if (!pl || pl->shuffle == enabled)
        return;
    pl->shuffle = enabled;
    rebuild_shuffle_order(pl);
}

sp_repeat_mode player_logic_cycle_repeat(sp_player_logic *pl)
{
    if (!pl)
        return SP_REPEAT_OFF;
    pl->repeat = (sp_repeat_mode)(((int)pl->repeat + 1) % 3);
    return pl->repeat;
}

void player_logic_set_volume(sp_player_logic *pl, unsigned int volume)
{
    if (!pl)
        return;
    pl->volume = volume > 100U ? 100U : volume;
}

unsigned int player_volume_to_attenuation(unsigned int percent)
{
    if (percent == 0U)
        return 255U;
    if (percent >= 100U)
        return 0U;
    if (percent <= 28U)
        return 128U - 2U * percent; /* 1..28 -> 126..72 (1.0 dB/step; 20 -> 88) */
    return 100U - percent;           /* 29..100 -> 71..0 (0.5 dB/step; 50 -> 50, 80 -> 20, 100 -> 0) */
}

void player_volume_balance_attenuation(unsigned int percent, int balance,
                                       unsigned int *out_left, unsigned int *out_right)
{
    unsigned int base = player_volume_to_attenuation(percent);
    unsigned int att_l = base;
    unsigned int att_r = base;

    if (percent > 0U) {
        if (balance < -10) balance = -10;
        if (balance > 10)  balance = 10;
        if (balance < 0) {
            unsigned int add = (unsigned int)(-balance);
            att_r = (base + add > 255U) ? 255U : (base + add);
        } else if (balance > 0) {
            unsigned int add = (unsigned int)balance;
            att_l = (base + add > 255U) ? 255U : (base + add);
        }
    }

    if (out_left)  *out_left = att_l;
    if (out_right) *out_right = att_r;
}

static int append_buf(char **buf, size_t *len, size_t *cap, const char *s)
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

static int append_escaped(char **buf, size_t *len, size_t *cap, const char *s)
{
    for (const char *p = s ? s : ""; *p; ++p) {
        char tmp[3];
        if (*p == '\\') { tmp[0] = '\\'; tmp[1] = '\\'; tmp[2] = '\0'; }
        else if (*p == '\t') { tmp[0] = '\\'; tmp[1] = 't'; tmp[2] = '\0'; }
        else if (*p == '\n') { tmp[0] = '\\'; tmp[1] = 'n'; tmp[2] = '\0'; }
        else if (*p == '\r') continue;
        else { tmp[0] = *p; tmp[1] = '\0'; }
        int err = append_buf(buf, len, cap, tmp);
        if (err != 0)
            return err;
    }
    return 0;
}

static void unescape_path(const char *src, char *dst, size_t dst_size)
{
    if (!dst || dst_size == 0)
        return;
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

int player_logic_save_state_ex(const sp_player_logic *pl, const sp_queue *queue, const char *path)
{
    if (!pl || !path || !path[0])
        return -EINVAL;

    char head[512];
    int n = snprintf(head, sizeof(head),
                     "%s\n"
                     "volume %u\n"
                     "playlist_id %u\n"
                     "playlist_index %lu\n"
                     "track_id %016llx\n"
                     "has_track %d\n"
                     "from_queue %d\n"
                     "position_ms %u\n"
                     "shuffle %d\n"
                     "repeat %d\n"
                     "queue_count %lu\n",
                     STATE_HEADER,
                     pl->volume,
                     pl->playlist_id,
                     (unsigned long)pl->current_index,
                     (unsigned long long)pl->current_track_id,
                     pl->has_track ? 1 : 0,
                     pl->playing_from_queue ? 1 : 0,
                     pl->position_ms,
                     pl->shuffle ? 1 : 0,
                     (int)pl->repeat,
                     (unsigned long)(queue ? queue->count : 0));
    if (n < 0 || n >= (int)sizeof(head))
        return -ENOSPC;

    char *buf = NULL;
    size_t len = 0;
    size_t cap = 0;
    int err = append_buf(&buf, &len, &cap, head);

    for (size_t i = 0; queue && i < queue->count && err == 0; ++i) {
        char qhdr[48];
        snprintf(qhdr, sizeof(qhdr), "QITEM %016llx ", (unsigned long long)queue->items[i].track_id);
        err = append_buf(&buf, &len, &cap, qhdr);
        if (err == 0) err = append_escaped(&buf, &len, &cap, queue->items[i].rel_path);
        if (err == 0) err = append_buf(&buf, &len, &cap, "\n");
    }

    if (err == 0)
        err = atomic_write_file(path, buf, len);
    free(buf);
    return err;
}

int player_logic_save_state(const sp_player_logic *pl, const char *path)
{
    return player_logic_save_state_ex(pl, NULL, path);
}

int player_logic_load_state_ex(sp_player_logic *pl, sp_queue *queue,
                               const char *path, const sp_library *lib)
{
    if (!pl || !path || !path[0])
        return -EINVAL;

    size_t len = 0;
    char *buf = read_entire_file(path, STATE_MAX_BYTES, &len);
    if (!buf)
        return -ENOENT;

    char *eol = strchr(buf, '\n');
    if (eol)
        *eol = '\0';
    size_t hdr_len = strlen(buf);
    if (hdr_len > 0 && buf[hdr_len - 1] == '\r')
        buf[hdr_len - 1] = '\0';

    if (strcmp(buf, STATE_HEADER) != 0) {
        free(buf);
        return -EINVAL;
    }

    unsigned int vol = SPOTIPLAY_DEFAULT_VOLUME;
    unsigned int pid = 0;
    unsigned long p_idx = 0;
    unsigned long long tid = 0;
    int has_track = 0;
    int from_queue = 0;
    unsigned int pos_ms = 0;
    int shuffle = 0;
    int repeat = 0;
    if (queue)
        queue_clear(queue);

    char *cur = eol ? eol + 1 : NULL;
    while (cur && *cur) {
        char *next = strchr(cur, '\n');
        if (next)
            *next = '\0';
        size_t l = strlen(cur);
        if (l > 0 && cur[l - 1] == '\r')
            cur[l - 1] = '\0';

        if (strncmp(cur, "volume ", 7) == 0)
            vol = (unsigned int)strtoul(cur + 7, NULL, 10);
        else if (strncmp(cur, "playlist_id ", 12) == 0)
            pid = (unsigned int)strtoul(cur + 12, NULL, 10);
        else if (strncmp(cur, "playlist_index ", 15) == 0)
            p_idx = strtoul(cur + 15, NULL, 10);
        else if (strncmp(cur, "track_id ", 9) == 0)
            tid = strtoull(cur + 9, NULL, 16);
        else if (strncmp(cur, "has_track ", 10) == 0)
            has_track = atoi(cur + 10);
        else if (strncmp(cur, "from_queue ", 11) == 0)
            from_queue = atoi(cur + 11);
        else if (strncmp(cur, "position_ms ", 12) == 0)
            pos_ms = (unsigned int)strtoul(cur + 12, NULL, 10);
        else if (strncmp(cur, "shuffle ", 8) == 0)
            shuffle = atoi(cur + 8);
        else if (strncmp(cur, "repeat ", 7) == 0)
            repeat = atoi(cur + 7);
        else if (queue && strncmp(cur, "QITEM ", 6) == 0) {
            char *sp = strchr(cur + 6, ' ');
            unsigned long long qid = 0;
            char rel[SPOTIPLAY_MAX_PATH];
            rel[0] = '\0';
            if (sp) {
                *sp = '\0';
                qid = strtoull(cur + 6, NULL, 16);
                unescape_path(sp + 1, rel, sizeof(rel));
            } else {
                qid = strtoull(cur + 6, NULL, 16);
            }
            if (lib) {
                const sp_track *qt = library_find_by_id(lib, (uint64_t)qid);
                if (!qt && rel[0]) {
                    qt = library_find_by_path(lib, rel);
                    if (qt)
                        qid = (unsigned long long)qt->id;
                }
            }
            (void)queue_push_back_raw(queue, (uint64_t)qid, rel);
        }

        cur = next ? next + 1 : NULL;
    }
    free(buf);

    player_logic_set_volume(pl, vol);
    pl->playlist_id = pid;
    pl->playing_from_queue = (from_queue != 0);
    pl->repeat = (repeat >= 0 && repeat <= 2) ? (sp_repeat_mode)repeat : SP_REPEAT_OFF;
    pl->shuffle = (shuffle != 0);

    if (has_track && lib && lib->count > 0) {
        if (pl->playing_from_queue) {
            pl->has_track = (library_find_by_id(lib, (uint64_t)tid) != NULL);
            pl->current_index = p_idx < lib->count ? p_idx : 0;
            pl->current_track_id = (uint64_t)tid;
            pl->position_ms = pl->has_track ? pos_ms : 0;
        } else {
            int found = library_index_by_id(lib, (uint64_t)tid);
            if (found >= 0) {
                pl->has_track = true;
                pl->current_index = (size_t)found;
                pl->current_track_id = (uint64_t)tid;
                pl->position_ms = pos_ms;
            } else if (p_idx < lib->count) {
                pl->has_track = true;
                pl->current_index = p_idx;
                pl->current_track_id = lib->items[p_idx].id;
                pl->position_ms = 0;
            }
        }
    }
    rebuild_shuffle_order(pl);
    return 0;
}

int player_logic_load_state(sp_player_logic *pl, const char *path, const sp_library *lib)
{
    return player_logic_load_state_ex(pl, NULL, path, lib);
}
