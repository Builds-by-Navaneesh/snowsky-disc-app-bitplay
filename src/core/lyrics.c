#include "core/lyrics.h"

#include "core/atomic_io.h"
#include "core/library.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define LRC_MAX_BYTES  (512U * 1024U)
#define LRC_MAX_LINES  4000U
#define LRC_MAX_STAMPS 16

typedef struct {
    int64_t raw_ms;
    size_t order;
    char *text;
} parsed_entry;

static char *dup_trimmed(const char *s)
{
    while (*s && (*s == ' ' || *s == '\t'))
        ++s;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r'))
        --len;
    char *copy = malloc(len + 1);
    if (!copy)
        return NULL;
    memcpy(copy, s, len);
    copy[len] = '\0';
    return copy;
}

static int parse_timestamp(const char *p, const char **out_end, int64_t *out_ms)
{
    if (*p != '[')
        return -1;
    ++p;
    if (!isdigit((unsigned char)*p))
        return -1;

    long min = 0;
    while (isdigit((unsigned char)*p)) {
        min = min * 10 + (*p - '0');
        ++p;
    }
    if (*p != ':')
        return -1;
    ++p;
    if (!isdigit((unsigned char)*p))
        return -1;

    long sec = 0;
    int sec_digits = 0;
    while (isdigit((unsigned char)*p) && sec_digits < 2) {
        sec = sec * 10 + (*p - '0');
        ++p;
        ++sec_digits;
    }
    if (sec_digits == 0)
        return -1;

    long ms = 0;
    if (*p == '.' || *p == ':') {
        ++p;
        int frac_digits = 0;
        long mult = 100;
        while (isdigit((unsigned char)*p)) {
            if (frac_digits < 3) {
                ms += (*p - '0') * mult;
                mult /= 10;
            }
            ++p;
            ++frac_digits;
        }
    }
    if (*p != ']')
        return -1;
    *out_end = p + 1;
    *out_ms = (int64_t)min * 60000LL + (int64_t)sec * 1000LL + (int64_t)ms;
    return 0;
}

static int cmp_parsed_entry(const void *a, const void *b)
{
    const parsed_entry *ea = a;
    const parsed_entry *eb = b;
    if (ea->raw_ms < eb->raw_ms)
        return -1;
    if (ea->raw_ms > eb->raw_ms)
        return 1;
    if (ea->order < eb->order)
        return -1;
    if (ea->order > eb->order)
        return 1;
    return 0;
}

void lyrics_init(sp_lyrics *lrc)
{
    if (!lrc)
        return;
    memset(lrc, 0, sizeof(*lrc));
}

void lyrics_free(sp_lyrics *lrc)
{
    if (!lrc)
        return;
    for (size_t i = 0; i < lrc->count; ++i)
        free(lrc->lines[i].text);
    free(lrc->lines);
    lrc->lines = NULL;
    lrc->count = 0;
    lrc->capacity = 0;
    lrc->offset_ms = 0;
    lrc->loaded = false;
}

int lyrics_parse(sp_lyrics *lrc, const char *content, size_t len)
{
    if (!lrc || !content)
        return -EINVAL;
    lyrics_free(lrc);

    char *copy = malloc(len + 1);
    if (!copy)
        return -ENOMEM;
    memcpy(copy, content, len);
    copy[len] = '\0';

    char *cur = copy;
    if (len >= 3 && (unsigned char)cur[0] == 0xEF &&
        (unsigned char)cur[1] == 0xBB && (unsigned char)cur[2] == 0xBF) {
        cur += 3;
    }

    parsed_entry *entries = NULL;
    size_t ent_count = 0;
    size_t ent_cap = 0;
    int32_t offset_ms = 0;
    int err = 0;

    while (cur && *cur && err == 0) {
        char *next = strchr(cur, '\n');
        if (next)
            *next = '\0';
        size_t line_len = strlen(cur);
        if (line_len > 0 && cur[line_len - 1] == '\r')
            cur[line_len - 1] = '\0';

        const char *p = cur;
        while (*p == ' ' || *p == '\t')
            ++p;

        if (strncasecmp(p, "[offset:", 8) == 0) {
            offset_ms = (int32_t)strtol(p + 8, NULL, 10);
            cur = next ? next + 1 : NULL;
            continue;
        }

        int64_t stamps[LRC_MAX_STAMPS];
        int stamp_count = 0;
        while (*p == '[' && stamp_count < LRC_MAX_STAMPS) {
            const char *after = NULL;
            int64_t ms = 0;
            if (parse_timestamp(p, &after, &ms) != 0)
                break;
            stamps[stamp_count++] = ms;
            p = after;
        }

        if (stamp_count > 0) {
            for (int i = 0; i < stamp_count && ent_count < LRC_MAX_LINES; ++i) {
                char *txt = dup_trimmed(p);
                if (!txt) {
                    err = -ENOMEM;
                    break;
                }
                if (ent_count >= ent_cap) {
                    size_t next_cap = ent_cap == 0 ? 64 : ent_cap * 2;
                    parsed_entry *grown = realloc(entries, next_cap * sizeof(*grown));
                    if (!grown) {
                        free(txt);
                        err = -ENOMEM;
                        break;
                    }
                    entries = grown;
                    ent_cap = next_cap;
                }
                entries[ent_count].raw_ms = stamps[i];
                entries[ent_count].order = ent_count;
                entries[ent_count].text = txt;
                ++ent_count;
            }
        }

        cur = next ? next + 1 : NULL;
    }

    free(copy);

    if (err != 0) {
        for (size_t i = 0; i < ent_count; ++i)
            free(entries[i].text);
        free(entries);
        return err;
    }

    if (ent_count > 1)
        qsort(entries, ent_count, sizeof(*entries), cmp_parsed_entry);

    if (ent_count > 0) {
        lrc->lines = malloc(ent_count * sizeof(*lrc->lines));
        if (!lrc->lines) {
            for (size_t i = 0; i < ent_count; ++i)
                free(entries[i].text);
            free(entries);
            return -ENOMEM;
        }
        for (size_t i = 0; i < ent_count; ++i) {
            /* Standard LRC convention: positive [offset:+N] shifts lyrics earlier by N ms. */
            int64_t adj = entries[i].raw_ms - (int64_t)offset_ms;
            if (adj < 0)
                adj = 0;
            lrc->lines[i].time_ms = (uint32_t)adj;
            lrc->lines[i].text = entries[i].text;
        }
        lrc->count = ent_count;
        lrc->capacity = ent_count;
    }
    free(entries);
    lrc->offset_ms = offset_ms;
    lrc->loaded = true;
    return 0;
}

int lyrics_load_file(sp_lyrics *lrc, const char *abs_path)
{
    if (!lrc || !abs_path || !abs_path[0])
        return -EINVAL;
    lyrics_free(lrc);

    size_t len = 0;
    char *buf = read_entire_file(abs_path, LRC_MAX_BYTES, &len);
    if (!buf)
        return -ENOENT;
    int rc = lyrics_parse(lrc, buf, len);
    free(buf);
    return rc;
}

static bool find_sibling_lrc(const char *abs_track_path, char *out_path, size_t out_size)
{
    out_path[0] = '\0';
    const char *slash = strrchr(abs_track_path, '/');
    char dir[SPOTIPLAY_MAX_PATH * 2];
    const char *fname = abs_track_path;
    if (slash) {
        size_t dlen = (size_t)(slash - abs_track_path);
        if (dlen >= sizeof(dir))
            return false;
        memcpy(dir, abs_track_path, dlen);
        dir[dlen] = '\0';
        fname = slash + 1;
    } else {
        strcpy(dir, ".");
    }

    char stem[SPOTIPLAY_MAX_TEXT];
    library_path_stem(fname, stem, sizeof(stem));
    if (!stem[0])
        return false;

    char want[SPOTIPLAY_MAX_TEXT + 8];
    int wn = snprintf(want, sizeof(want), "%s.lrc", stem);
    if (wn < 0 || wn >= (int)sizeof(want))
        return false;

    DIR *d = opendir(dir);
    if (!d)
        return false;
    bool found = false;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.')
            continue;
        if (strcasecmp(ent->d_name, want) == 0) {
            int n = snprintf(out_path, out_size, "%s/%s", dir, ent->d_name);
            found = (n > 0 && n < (int)out_size);
            break;
        }
    }
    closedir(d);
    return found;
}

int lyrics_load_for_track(sp_lyrics *lrc, const sp_library *lib, const sp_track *track)
{
    if (!lrc || !lib || !track)
        return -EINVAL;
    lyrics_free(lrc);

    char path[SPOTIPLAY_MAX_PATH * 2];
    if (track->lrc_rel_path && track->lrc_rel_path[0]) {
        int n = snprintf(path, sizeof(path), "%s/%s", lib->music_root, track->lrc_rel_path);
        if (n > 0 && n < (int)sizeof(path) && lyrics_load_file(lrc, path) == 0)
            return 0;
    }

    char abs_track[SPOTIPLAY_MAX_PATH * 2];
    if (library_track_abs_path(lib, track, abs_track, sizeof(abs_track)) != 0)
        return -ENOENT;

    if (find_sibling_lrc(abs_track, path, sizeof(path)))
        return lyrics_load_file(lrc, path);
    return -ENOENT;
}

int lyrics_find_active(const sp_lyrics *lrc, uint32_t position_ms)
{
    if (!lrc || lrc->count == 0)
        return -1;
    if (position_ms < lrc->lines[0].time_ms)
        return -1;

    size_t lo = 0;
    size_t hi = lrc->count;
    while (lo + 1 < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (lrc->lines[mid].time_ms <= position_ms)
            lo = mid;
        else
            hi = mid;
    }
    return (int)lo;
}
