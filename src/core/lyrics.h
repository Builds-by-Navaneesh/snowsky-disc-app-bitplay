#ifndef SPOTIPLAY_LYRICS_H
#define SPOTIPLAY_LYRICS_H

#include "core/types.h"

typedef struct {
    uint32_t time_ms;
    char *text;
} sp_lyric_line;

typedef struct {
    sp_lyric_line *lines;
    size_t count;
    size_t capacity;
    int32_t offset_ms;
    bool loaded;
} sp_lyrics;

void lyrics_init(sp_lyrics *lrc);
void lyrics_free(sp_lyrics *lrc);

/* Parse LRC text from memory (handles UTF-8 BOM, CRLF, multi-timestamp, [offset:ms]). */
int lyrics_parse(sp_lyrics *lrc, const char *content, size_t len);

/* Load an explicit .lrc file path. */
int lyrics_load_file(sp_lyrics *lrc, const char *abs_path);

/* Load matching .lrc for track inside music_root (uses track->lrc_rel_path if set,
 * otherwise checks sibling <stem>.lrc case-insensitively). */
int lyrics_load_for_track(sp_lyrics *lrc, const sp_library *lib, const sp_track *track);

/* Binary search returning index of active line for position_ms, or -1 if before first/empty. */
int lyrics_find_active(const sp_lyrics *lrc, uint32_t position_ms);

#endif /* SPOTIPLAY_LYRICS_H */
