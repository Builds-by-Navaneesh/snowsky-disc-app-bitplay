#include "core/csv_import.h"

#include "core/atomic_io.h"
#include "core/library.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define CSV_MAX_BYTES         (4U * 1024U * 1024U)
#define CSV_DUR_TOLERANCE_MS  3000LL
#define CSV_MAX_ARTIST_TOKENS 16

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} csv_buf;

typedef struct {
    char **cols;
    size_t count;
    size_t cap;
    bool saw_comma;
} csv_row;

typedef struct {
    char *artist;
    char *title;
    bool has_dur;
    uint32_t dur_ms;
} csv_missing_item;

typedef enum {
    DUR_UNIT_MS = 0,
    DUR_UNIT_SEC,
    DUR_UNIT_AUTO
} csv_dur_unit;

static int cb_reserve(csv_buf *b, size_t add)
{
    if (b->len + add + 1 <= b->cap)
        return 0;
    size_t next = b->cap == 0 ? 128U : b->cap * 2U;
    while (next < b->len + add + 1)
        next *= 2U;
    char *grown = realloc(b->data, next);
    if (!grown)
        return -ENOMEM;
    b->data = grown;
    b->cap = next;
    return 0;
}

static int cb_push(csv_buf *b, char c)
{
    int rc = cb_reserve(b, 1);
    if (rc != 0)
        return rc;
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
    return 0;
}

static int cb_append(csv_buf *b, const char *s)
{
    size_t n = strlen(s);
    int rc = cb_reserve(b, n);
    if (rc != 0)
        return rc;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

static void csv_row_clear(csv_row *r)
{
    for (size_t i = 0; i < r->count; ++i) {
        free(r->cols[i]);
        r->cols[i] = NULL;
    }
    r->count = 0;
    r->saw_comma = false;
}

static void csv_row_free(csv_row *r)
{
    csv_row_clear(r);
    free(r->cols);
    memset(r, 0, sizeof(*r));
}

static int csv_row_push(csv_row *r, char *owned)
{
    if (r->count >= r->cap) {
        size_t next = r->cap == 0 ? 32U : r->cap * 2U;
        char **grown = realloc(r->cols, next * sizeof(*grown));
        if (!grown) {
            free(owned);
            return -ENOMEM;
        }
        r->cols = grown;
        r->cap = next;
    }
    r->cols[r->count++] = owned;
    return 0;
}

/* Parse one RFC 4180 record. Returns 1 if a row was read, 0 at EOF, <0 on error. */
static int csv_read_row(const char **pp, csv_row *out_row)
{
    csv_row_clear(out_row);
    const char *p = *pp;
    if (!p || !*p)
        return 0;

    for (;;) {
        csv_buf cell = { 0 };
        if (cb_reserve(&cell, 0) != 0)
            return -ENOMEM;
        cell.data[0] = '\0';

        if (*p == '"') {
            ++p;
            while (*p) {
                if (*p == '"') {
                    if (p[1] == '"') {
                        if (cb_push(&cell, '"') != 0) {
                            free(cell.data);
                            return -ENOMEM;
                        }
                        p += 2;
                    } else {
                        ++p;
                        break;
                    }
                } else {
                    if (cb_push(&cell, *p++) != 0) {
                        free(cell.data);
                        return -ENOMEM;
                    }
                }
            }
            /* Skip any trailing junk before delimiter or line break. */
            while (*p && *p != ',' && *p != '\r' && *p != '\n')
                ++p;
        } else {
            while (*p && *p != ',' && *p != '\r' && *p != '\n') {
                if (cb_push(&cell, *p++) != 0) {
                    free(cell.data);
                    return -ENOMEM;
                }
            }
        }

        int rc = csv_row_push(out_row, cell.data);
        if (rc != 0)
            return rc;

        if (*p == ',') {
            out_row->saw_comma = true;
            ++p;
            continue;
        }
        if (*p == '\r') {
            ++p;
            if (*p == '\n')
                ++p;
            break;
        }
        if (*p == '\n') {
            ++p;
            break;
        }
        break;
    }

    *pp = p;
    return 1;
}

static bool csv_row_is_blank(const csv_row *r)
{
    if (r->count == 0)
        return true;
    if (r->count == 1 && !r->saw_comma) {
        const char *s = r->cols[0];
        while (*s && isspace((unsigned char)*s))
            ++s;
        return *s == '\0';
    }
    return false;
}

static bool parse_duration_hms(const char *s, uint32_t *out_ms)
{
    unsigned int parts[3] = { 0, 0, 0 };
    double frac_sec = 0.0;
    size_t n = 0;
    const char *p = s;

    while (*p && n < 3) {
        char *endp = NULL;
        if (n == 0 || strchr(p, ':') != NULL) {
            unsigned long v = strtoul(p, &endp, 10);
            if (endp == p)
                return false;
            parts[n++] = (unsigned int)v;
        } else {
            double v = strtod(p, &endp);
            if (endp == p || v < 0.0)
                return false;
            frac_sec = v;
            n++;
            p = endp;
            break;
        }
        if (*endp == ':')
            p = endp + 1;
        else {
            p = endp;
            break;
        }
    }
    while (*p && isspace((unsigned char)*p))
        ++p;
    if (*p != '\0' || n < 2)
        return false;

    double total_sec = 0.0;
    if (n == 2)
        total_sec = (double)parts[0] * 60.0 + frac_sec;
    else
        total_sec = (double)parts[0] * 3600.0 + (double)parts[1] * 60.0 + frac_sec;
    if (total_sec <= 0.0 || total_sec >= 1e6)
        return false;
    *out_ms = (uint32_t)llround(total_sec * 1000.0);
    return true;
}

static void parse_csv_duration(const char *raw, csv_dur_unit unit,
                               bool *out_has_dur, uint32_t *out_dur_ms)
{
    *out_has_dur = false;
    *out_dur_ms = 0;
    if (!raw)
        return;

    char buf[64];
    m3u_copy_trimmed_slice(raw, strlen(raw), buf, sizeof(buf));
    if (!buf[0])
        return;

    if (strchr(buf, ':') != NULL) {
        uint32_t ms = 0;
        if (parse_duration_hms(buf, &ms) && ms > 0) {
            *out_has_dur = true;
            *out_dur_ms = ms;
        }
        return;
    }

    char *endp = NULL;
    double val = strtod(buf, &endp);
    while (endp && isspace((unsigned char)*endp))
        ++endp;
    if (endp == buf || !endp || *endp != '\0' || val <= 0.0)
        return;

    double ms = 0.0;
    if (unit == DUR_UNIT_MS)
        ms = val;
    else if (unit == DUR_UNIT_SEC)
        ms = val * 1000.0;
    else
        ms = (val >= 10000.0) ? val : val * 1000.0;

    if (ms > 0.0 && ms < 1e9) {
        *out_has_dur = true;
        *out_dur_ms = (uint32_t)llround(ms);
    }
}

static bool has_word_boundary(const char *start, const char *pos, size_t len)
{
    if (pos > start && isalnum((unsigned char)pos[-1]))
        return false;
    if (pos[len] != '\0' && isalnum((unsigned char)pos[len]))
        return false;
    return true;
}

static bool has_whole_phrase_ci(const char *haystack, const char *phrase)
{
    size_t plen = strlen(phrase);
    if (plen == 0)
        return false;
    for (const char *p = haystack; *p; ++p) {
        if (strncasecmp(p, phrase, plen) == 0 && has_word_boundary(haystack, p, plen))
            return true;
    }
    return false;
}

/* Whole-word variant signature so e.g. "Alive" is NEVER treated as "live". */
static uint32_t title_variant_flags(const char *title)
{
    static const struct {
        const char *phrase;
        uint32_t bit;
    } k_variants[] = {
        { "remix",        1U << 0 },
        { "remixed",      1U << 0 },
        { "rmx",          1U << 0 },
        { "live",         1U << 1 },
        { "acoustic",     1U << 2 },
        { "demo",         1U << 3 },
        { "instrumental", 1U << 4 },
        { "karaoke",      1U << 5 },
        { "unplugged",    1U << 6 },
        { "dub",          1U << 7 },
        { "bootleg",      1U << 8 },
        { "rework",       1U << 9 },
        { "mashup",       1U << 10 },
        { "edit",         1U << 11 },
        { "extended",     1U << 12 },
        { "mix",          1U << 13 },
        { "slowed",       1U << 14 },
        { "sped up",      1U << 15 },
        { "reverb",       1U << 16 },
        { "a cappella",   1U << 17 },
        { "acapella",     1U << 17 },
        { "cover",        1U << 18 },
    };

    if (!title || !title[0])
        return 0;
    uint32_t mask = 0;
    for (size_t i = 0; i < sizeof(k_variants) / sizeof(k_variants[0]); ++i) {
        if (has_whole_phrase_ci(title, k_variants[i].phrase))
            mask |= k_variants[i].bit;
    }
    return mask;
}

/* ---- Artist splitting (never splits on '/' or '&') ---- */

static size_t match_feat_sep(const char *start, const char *p)
{
    static const char *const k_words[] = { "featuring", "feat.", "feat", "ft.", "ft" };
    /* Require a non-alphanumeric boundary before feat./ft./featuring so words
     * like "Defeat" or "Left" are never split. */
    if (p == start)
        return 0;
    unsigned char prev = (unsigned char)p[-1];
    if (isalnum(prev))
        return 0;

    for (size_t i = 0; i < sizeof(k_words) / sizeof(k_words[0]); ++i) {
        size_t wlen = strlen(k_words[i]);
        if (strncasecmp(p, k_words[i], wlen) != 0)
            continue;
        unsigned char after = (unsigned char)p[wlen];
        if (isspace(after)) {
            size_t total = wlen;
            while (isspace((unsigned char)p[total]))
                ++total;
            return total;
        }
        /* For dotted forms (feat./ft.), require whitespace after dot or end. */
        if (k_words[i][wlen - 1] == '.' && after == '\0')
            return wlen;
    }
    return 0;
}

static void add_artist_token(const char *raw, size_t len,
                             char tokens[][SPOTIPLAY_MAX_TEXT], size_t *io_count)
{
    if (*io_count >= CSV_MAX_ARTIST_TOKENS)
        return;
    char tmp[SPOTIPLAY_MAX_TEXT];
    m3u_copy_trimmed_slice(raw, len, tmp, sizeof(tmp));

    /* Strip wrapping parentheses/brackets left by "A (feat. B)" splits. */
    size_t s = 0;
    size_t e = strlen(tmp);
    while (s < e && (tmp[s] == '(' || tmp[s] == '[' || isspace((unsigned char)tmp[s])))
        ++s;
    while (e > s && (tmp[e - 1] == ')' || tmp[e - 1] == ']' || isspace((unsigned char)tmp[e - 1])))
        --e;
    if (e <= s)
        return;

    size_t n = e - s;
    if (n >= SPOTIPLAY_MAX_TEXT)
        n = SPOTIPLAY_MAX_TEXT - 1;
    char clean[SPOTIPLAY_MAX_TEXT];
    memcpy(clean, tmp + s, n);
    clean[n] = '\0';

    for (size_t i = 0; i < *io_count; ++i) {
        if (strcasecmp(tokens[i], clean) == 0)
            return;
    }
    snprintf(tokens[*io_count], SPOTIPLAY_MAX_TEXT, "%s", clean);
    (*io_count)++;
}

static size_t split_artists(const char *raw, char tokens[][SPOTIPLAY_MAX_TEXT])
{
    size_t count = 0;
    if (!raw || !raw[0])
        return 0;

    char trimmed[SPOTIPLAY_MAX_TEXT * 2];
    m3u_copy_trimmed_slice(raw, strlen(raw), trimmed, sizeof(trimmed));
    if (!trimmed[0])
        return 0;

    /* Always include full string first so e.g. "Tyler, The Creator" stays intact. */
    add_artist_token(trimmed, strlen(trimmed), tokens, &count);

    const char *seg_start = trimmed;
    const char *p = trimmed;
    while (*p) {
        if (*p == ';' || *p == ',') {
            add_artist_token(seg_start, (size_t)(p - seg_start), tokens, &count);
            ++p;
            seg_start = p;
            continue;
        }
        size_t flen = match_feat_sep(trimmed, p);
        if (flen > 0) {
            const char *seg_end = p;
            while (seg_end > seg_start && (seg_end[-1] == '(' || seg_end[-1] == '[' ||
                                           isspace((unsigned char)seg_end[-1]))) {
                --seg_end;
            }
            add_artist_token(seg_start, (size_t)(seg_end - seg_start), tokens, &count);
            p += flen;
            seg_start = p;
            continue;
        }
        ++p;
    }
    add_artist_token(seg_start, (size_t)(p - seg_start), tokens, &count);
    return count;
}

static bool artists_match(const char *csv_artist, const char *local_artist)
{
    char ctrim[SPOTIPLAY_MAX_TEXT * 2];
    char ltrim[SPOTIPLAY_MAX_TEXT * 2];
    m3u_copy_trimmed_slice(csv_artist ? csv_artist : "", csv_artist ? strlen(csv_artist) : 0,
                           ctrim, sizeof(ctrim));
    m3u_copy_trimmed_slice(local_artist ? local_artist : "", local_artist ? strlen(local_artist) : 0,
                           ltrim, sizeof(ltrim));

    if (!ctrim[0] && !ltrim[0])
        return true;
    if (!ctrim[0] || !ltrim[0])
        return false;
    if (strcasecmp(ctrim, ltrim) == 0)
        return true;

    char ctok[CSV_MAX_ARTIST_TOKENS][SPOTIPLAY_MAX_TEXT];
    char ltok[CSV_MAX_ARTIST_TOKENS][SPOTIPLAY_MAX_TEXT];
    size_t nc = split_artists(ctrim, ctok);
    size_t nl = split_artists(ltrim, ltok);

    for (size_t i = 0; i < nc; ++i) {
        for (size_t j = 0; j < nl; ++j) {
            if (strcasecmp(ctok[i], ltok[j]) == 0)
                return true;
        }
    }
    return false;
}

/* ---- Safe suffix stripping (Pass 2 only) ---- */

static bool is_four_digit_year(const char *word, size_t len)
{
    if (len != 4)
        return false;
    if (!isdigit((unsigned char)word[0]) || !isdigit((unsigned char)word[1]) ||
        !isdigit((unsigned char)word[2]) || !isdigit((unsigned char)word[3])) {
        return false;
    }
    int yr = (word[0] - '0') * 1000 + (word[1] - '0') * 100 +
             (word[2] - '0') * 10 + (word[3] - '0');
    return yr >= 1900 && yr <= 2099;
}

static bool is_remaster_suffix(const char *s, size_t len)
{
    char buf[SPOTIPLAY_MAX_TEXT];
    m3u_copy_trimmed_slice(s, len, buf, sizeof(buf));
    if (!buf[0])
        return false;

    bool saw_remaster = false;
    const char *p = buf;
    while (*p) {
        while (*p && (isspace((unsigned char)*p) || *p == '-' || *p == '/'))
            ++p;
        if (!*p)
            break;
        const char *ws = p;
        while (*p && !isspace((unsigned char)*p) && *p != '-' && *p != '/')
            ++p;
        size_t wlen = (size_t)(p - ws);
        if (strncasecmp(ws, "remastered", wlen) == 0 && wlen == 10) {
            saw_remaster = true;
        } else if (strncasecmp(ws, "remaster", wlen) == 0 && wlen == 8) {
            saw_remaster = true;
        } else if (is_four_digit_year(ws, wlen)) {
            /* allowed */
        } else if ((wlen == 7 && strncasecmp(ws, "digital", 7) == 0) ||
                   (wlen == 7 && strncasecmp(ws, "version", 7) == 0) ||
                   (wlen == 7 && strncasecmp(ws, "edition", 7) == 0) ||
                   (wlen == 4 && strncasecmp(ws, "mono", 4) == 0) ||
                   (wlen == 6 && strncasecmp(ws, "stereo", 6) == 0)) {
            /* allowed modifier around remaster */
        } else {
            return false;
        }
    }
    return saw_remaster;
}

static bool is_feat_suffix(const char *s, size_t len)
{
    static const char *const k_prefixes[] = {
        "featuring ", "feat. ", "feat ", "ft. ", "ft ", "with "
    };
    char buf[SPOTIPLAY_MAX_TEXT];
    m3u_copy_trimmed_slice(s, len, buf, sizeof(buf));
    for (size_t i = 0; i < sizeof(k_prefixes) / sizeof(k_prefixes[0]); ++i) {
        size_t plen = strlen(k_prefixes[i]);
        if (strncasecmp(buf, k_prefixes[i], plen) == 0 && buf[plen] != '\0')
            return true;
    }
    return false;
}

static bool is_bonus_suffix(const char *s, size_t len)
{
    char buf[SPOTIPLAY_MAX_TEXT];
    m3u_copy_trimmed_slice(s, len, buf, sizeof(buf));
    return strcasecmp(buf, "bonus track") == 0;
}

static bool is_strippable_suffix(const char *s, size_t len)
{
    return is_remaster_suffix(s, len) || is_feat_suffix(s, len) || is_bonus_suffix(s, len);
}

static bool strip_one_suffix(char *title)
{
    size_t len = strlen(title);
    while (len > 0 && isspace((unsigned char)title[len - 1]))
        --len;
    title[len] = '\0';
    if (len == 0)
        return false;

    /* 1. Trailing (...) or [...] */
    if (title[len - 1] == ')' || title[len - 1] == ']') {
        char open_ch = (title[len - 1] == ')') ? '(' : '[';
        size_t pos = len - 1;
        while (pos > 0 && title[pos - 1] != open_ch)
            --pos;
        if (pos > 0 && title[pos - 1] == open_ch) {
            const char *inner = title + pos;
            size_t inner_len = (len - 1) - pos;
            if (is_strippable_suffix(inner, inner_len)) {
                size_t new_len = pos - 1;
                while (new_len > 0 && isspace((unsigned char)title[new_len - 1]))
                    --new_len;
                if (new_len > 0) {
                    title[new_len] = '\0';
                    return true;
                }
            }
        }
    }

    /* 2. Trailing " - <suffix>" (scan from rightmost separator) */
    for (size_t i = len; i >= 3; --i) {
        if (title[i - 3] == ' ' && title[i - 2] == '-' && title[i - 1] == ' ') {
            const char *seg = title + i;
            size_t seg_len = len - i;
            if (is_strippable_suffix(seg, seg_len)) {
                size_t new_len = i - 3;
                while (new_len > 0 && isspace((unsigned char)title[new_len - 1]))
                    --new_len;
                if (new_len > 0) {
                    title[new_len] = '\0';
                    return true;
                }
            }
            break; /* Only inspect the trailing segment after the last " - ". */
        }
    }
    return false;
}

static void strip_title_suffixes(const char *src, char *out, size_t out_size)
{
    m3u_copy_trimmed_slice(src ? src : "", src ? strlen(src) : 0, out, out_size);
    for (int guard = 0; guard < 8; ++guard) {
        if (!strip_one_suffix(out))
            break;
    }
}

static bool both_durations_within_3s(const sp_track *t, bool has_dur, uint32_t csv_dur_ms)
{
    if (!has_dur || csv_dur_ms == 0 || t->duration_ms == 0)
        return false;
    long long diff = (long long)t->duration_ms - (long long)csv_dur_ms;
    if (diff < 0)
        diff = -diff;
    return diff <= CSV_DUR_TOLERANCE_MS;
}

static const sp_track *match_csv_row(const sp_library *lib, const char *csv_title,
                                     const char *csv_artist, bool has_dur, uint32_t csv_dur_ms)
{
    char ctitle_trim[SPOTIPLAY_MAX_TEXT];
    m3u_copy_trimmed_slice(csv_title, strlen(csv_title), ctitle_trim, sizeof(ctitle_trim));
    if (!ctitle_trim[0])
        return NULL;

    /* Pass 1: exact title (case-insensitive) + multi-artist + duration compatible (<= 3 s). */
    const sp_track *best = NULL;
    for (size_t i = 0; i < lib->count; ++i) {
        const sp_track *t = &lib->items[i];
        char stem[SPOTIPLAY_MAX_TEXT];
        const char *ltitle = library_track_title(t, stem, sizeof(stem));
        if (strcasecmp(ltitle, ctitle_trim) == 0 &&
            artists_match(csv_artist, t->artist) &&
            m3u_duration_compatible(t, has_dur, csv_dur_ms)) {
            if (m3u_is_better_candidate(t, best, has_dur, csv_dur_ms))
                best = t;
        }
    }
    if (best)
        return best;

    /* Pass 2: suffix-stripped retry. Requires BOTH durations known & within 3 s,
     * and identical whole-word variant keyword sets (never remix/live -> original). */
    if (!has_dur || csv_dur_ms == 0)
        return NULL;

    char cstripped[SPOTIPLAY_MAX_TEXT];
    strip_title_suffixes(ctitle_trim, cstripped, sizeof(cstripped));
    uint32_t cvars = title_variant_flags(ctitle_trim);

    for (size_t i = 0; i < lib->count; ++i) {
        const sp_track *t = &lib->items[i];
        if (!both_durations_within_3s(t, has_dur, csv_dur_ms))
            continue;
        if (!artists_match(csv_artist, t->artist))
            continue;
        char stem[SPOTIPLAY_MAX_TEXT];
        const char *ltitle = library_track_title(t, stem, sizeof(stem));
        if (title_variant_flags(ltitle) != cvars)
            continue;
        char lstripped[SPOTIPLAY_MAX_TEXT];
        strip_title_suffixes(ltitle, lstripped, sizeof(lstripped));
        if (strcasecmp(lstripped, cstripped) == 0) {
            if (m3u_is_better_candidate(t, best, has_dur, csv_dur_ms))
                best = t;
        }
    }
    return best;
}

static int build_missing_path(const char *csv_path, char *out, size_t out_size)
{
    const char *slash = strrchr(csv_path, '/');
    size_t dir_len = slash ? (size_t)(slash - csv_path) : 0;
    char stem[SPOTIPLAY_MAX_TEXT];
    library_path_stem(csv_path, stem, sizeof(stem));
    if (!stem[0])
        snprintf(stem, sizeof(stem), "playlist");

    int n = slash
                ? snprintf(out, out_size, "%.*s/%s-missing.txt", (int)dir_len, csv_path, stem)
                : snprintf(out, out_size, "%s-missing.txt", stem);
    if (n < 0 || (size_t)n >= out_size)
        return -ENAMETOOLONG;
    return 0;
}

static int write_missing_report(const char *missing_path, const csv_missing_item *items, size_t count)
{
    if (count == 0) {
        if (unlink(missing_path) != 0 && errno != ENOENT)
            return errno ? -errno : -EIO;
        return 0;
    }

    csv_buf sb = { 0 };
    int rc = 0;
    for (size_t i = 0; i < count && rc == 0; ++i) {
        if (items[i].artist && items[i].artist[0]) {
            rc = cb_append(&sb, items[i].artist);
            if (rc == 0)
                rc = cb_append(&sb, " - ");
        }
        if (rc == 0)
            rc = cb_append(&sb, items[i].title);
        if (rc == 0 && items[i].has_dur && items[i].dur_ms > 0) {
            unsigned long total_sec = (unsigned long)((items[i].dur_ms + 500U) / 1000U);
            char dur_txt[32];
            snprintf(dur_txt, sizeof(dur_txt), " (%lu:%02lu)",
                     total_sec / 60UL, total_sec % 60UL);
            rc = cb_append(&sb, dur_txt);
        }
        if (rc == 0)
            rc = cb_append(&sb, "\n");
    }
    if (rc == 0)
        rc = atomic_write_file(missing_path, sb.data, sb.len);
    free(sb.data);
    return rc;
}

static void free_missing_items(csv_missing_item *items, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        free(items[i].artist);
        free(items[i].title);
    }
    free(items);
}

static int push_missing(csv_missing_item **items, size_t *count, size_t *cap,
                        const char *artist, const char *title, bool has_dur, uint32_t dur_ms)
{
    if (*count >= *cap) {
        size_t next = *cap == 0 ? 32U : *cap * 2U;
        csv_missing_item *grown = realloc(*items, next * sizeof(*grown));
        if (!grown)
            return -ENOMEM;
        *items = grown;
        *cap = next;
    }
    char *adup = strdup(artist ? artist : "");
    char *tdup = strdup(title ? title : "");
    if (!adup || !tdup) {
        free(adup);
        free(tdup);
        return -ENOMEM;
    }
    (*items)[*count].artist = adup;
    (*items)[*count].title = tdup;
    (*items)[*count].has_dur = has_dur;
    (*items)[*count].dur_ms = dur_ms;
    (*count)++;
    return 0;
}

static void detect_headers(const csv_row *hdr, int *track_col, int *artist_col,
                           int *dur_col, csv_dur_unit *dur_unit)
{
    *track_col = -1;
    *artist_col = -1;
    *dur_col = -1;
    *dur_unit = DUR_UNIT_AUTO;

    for (size_t i = 0; i < hdr->count; ++i) {
        char h[128];
        m3u_copy_trimmed_slice(hdr->cols[i], strlen(hdr->cols[i]), h, sizeof(h));

        if (*track_col < 0 && (strcasecmp(h, "track name") == 0 || strcasecmp(h, "title") == 0)) {
            *track_col = (int)i;
        } else if (*artist_col < 0 &&
                   (strcasecmp(h, "artist name(s)") == 0 ||
                    strcasecmp(h, "artist name") == 0 ||
                    strcasecmp(h, "artists") == 0 ||
                    strcasecmp(h, "artist") == 0)) {
            *artist_col = (int)i;
        } else if (*dur_col < 0) {
            if (strcasecmp(h, "duration (ms)") == 0 || strcasecmp(h, "duration_ms") == 0) {
                *dur_col = (int)i;
                *dur_unit = DUR_UNIT_MS;
            } else if (strcasecmp(h, "duration (s)") == 0 ||
                       strcasecmp(h, "duration (sec)") == 0 ||
                       strcasecmp(h, "duration_s") == 0) {
                *dur_col = (int)i;
                *dur_unit = DUR_UNIT_SEC;
            } else if (strcasecmp(h, "duration") == 0) {
                *dur_col = (int)i;
                *dur_unit = DUR_UNIT_AUTO;
            }
        }
    }
}

int csv_import_file(const char *csv_path, const sp_library *lib,
                    sp_playlist_store *store, sp_m3u_import_result *out_res)
{
    if (out_res)
        memset(out_res, 0, sizeof(*out_res));
    if (!csv_path || !csv_path[0] || !lib || !store)
        return -EINVAL;

    size_t len = 0;
    char *buf = read_entire_file(csv_path, CSV_MAX_BYTES, &len);
    if (!buf)
        return -ENOENT;

    const char *cur = buf;
    if (len >= 3 && (unsigned char)cur[0] == 0xEF &&
        (unsigned char)cur[1] == 0xBB && (unsigned char)cur[2] == 0xBF) {
        cur += 3;
    }

    csv_row row = { 0 };
    int rc = 0;
    int rstat = 0;
    while ((rstat = csv_read_row(&cur, &row)) == 1 && csv_row_is_blank(&row)) {
        /* Skip leading blank lines. */
    }
    if (rstat < 0) {
        csv_row_free(&row);
        free(buf);
        return rstat;
    }
    if (rstat == 0) {
        csv_row_free(&row);
        free(buf);
        return -EINVAL;
    }

    int track_col = -1;
    int artist_col = -1;
    int dur_col = -1;
    csv_dur_unit dur_unit = DUR_UNIT_AUTO;
    detect_headers(&row, &track_col, &artist_col, &dur_col, &dur_unit);
    if (track_col < 0 || artist_col < 0 || dur_col < 0) {
        csv_row_free(&row);
        free(buf);
        return -EINVAL;
    }

    const sp_track **matched = NULL;
    size_t match_count = 0;
    size_t match_cap = 0;
    csv_missing_item *missing = NULL;
    size_t missing_count = 0;
    size_t missing_cap = 0;
    size_t duplicates = 0;

    while ((rstat = csv_read_row(&cur, &row)) == 1) {
        if (csv_row_is_blank(&row))
            continue;
        const char *raw_title = ((size_t)track_col < row.count) ? row.cols[track_col] : "";
        const char *raw_artist = ((size_t)artist_col < row.count) ? row.cols[artist_col] : "";
        const char *raw_dur = ((size_t)dur_col < row.count) ? row.cols[dur_col] : "";

        char title[SPOTIPLAY_MAX_TEXT];
        char artist[SPOTIPLAY_MAX_TEXT * 2];
        m3u_copy_trimmed_slice(raw_title, strlen(raw_title), title, sizeof(title));
        m3u_copy_trimmed_slice(raw_artist, strlen(raw_artist), artist, sizeof(artist));
        if (!title[0])
            continue;

        bool has_dur = false;
        uint32_t dur_ms = 0;
        parse_csv_duration(raw_dur, dur_unit, &has_dur, &dur_ms);

        const sp_track *t = match_csv_row(lib, title, artist, has_dur, dur_ms);
        if (!t) {
            rc = push_missing(&missing, &missing_count, &missing_cap,
                              artist, title, has_dur, dur_ms);
            if (rc != 0)
                break;
            continue;
        }

        bool dup = false;
        for (size_t i = 0; i < match_count; ++i) {
            if (matched[i]->id == t->id) {
                dup = true;
                break;
            }
        }
        if (dup) {
            ++duplicates;
            continue;
        }
        if (match_count >= match_cap) {
            size_t next_cap = match_cap == 0 ? 32U : match_cap * 2U;
            const sp_track **grown = realloc(matched, next_cap * sizeof(*grown));
            if (!grown) {
                rc = -ENOMEM;
                break;
            }
            matched = grown;
            match_cap = next_cap;
        }
        matched[match_count++] = t;
    }
    if (rstat < 0 && rc == 0)
        rc = rstat;

    csv_row_free(&row);
    free(buf);
    if (rc != 0) {
        free(matched);
        free_missing_items(missing, missing_count);
        return rc;
    }

    char missing_path[SPOTIPLAY_MAX_PATH * 2];
    rc = build_missing_path(csv_path, missing_path, sizeof(missing_path));
    if (rc == 0)
        rc = write_missing_report(missing_path, missing, missing_count);
    free_missing_items(missing, missing_count);
    if (rc != 0) {
        free(matched);
        return rc;
    }

    size_t skipped = missing_count + duplicates;
    if (match_count == 0) {
        free(matched);
        if (out_res) {
            out_res->added = 0;
            out_res->skipped = skipped;
            out_res->unmatched = missing_count;
            out_res->playlist_id = 0;
            if (missing_count > 0)
                snprintf(out_res->missing_path, sizeof(out_res->missing_path), "%s", missing_path);
        }
        return 0;
    }

    char stem[SPOTIPLAY_MAX_TEXT];
    library_path_stem(csv_path, stem, sizeof(stem));
    char pl_name[SPOTIPLAY_MAX_TEXT];
    m3u_pick_unique_playlist_name(store, stem, pl_name, sizeof(pl_name));

    uint32_t new_id = 0;
    rc = playlists_create(store, pl_name, &new_id);
    if (rc != 0) {
        free(matched);
        return rc;
    }

    size_t added = 0;
    for (size_t i = 0; i < match_count; ++i) {
        int arc = playlists_add_track(store, new_id, matched[i]);
        if (arc == 0)
            ++added;
        else
            ++skipped;
    }
    free(matched);

    if (out_res) {
        out_res->added = added;
        out_res->skipped = skipped;
        out_res->unmatched = missing_count;
        out_res->playlist_id = new_id;
        snprintf(out_res->playlist_name, sizeof(out_res->playlist_name), "%s", pl_name);
        if (missing_count > 0)
            snprintf(out_res->missing_path, sizeof(out_res->missing_path), "%s", missing_path);
    }
    return 0;
}
