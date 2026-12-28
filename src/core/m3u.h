#ifndef SPOTIPLAY_M3U_H
#define SPOTIPLAY_M3U_H

#include "core/playlist.h"
#include "core/types.h"

#include <stddef.h>

typedef struct {
    char **names; /* Basenames (e.g. "Road Trip.m3u8") sorted case-insensitively. */
    size_t count;
    size_t capacity;
} sp_m3u_file_list;

typedef struct {
    size_t exported;
    size_t skipped;
    char out_name[SPOTIPLAY_MAX_PATH]; /* Basename written (e.g. "My Mix (2).m3u8"). */
    char out_path[SPOTIPLAY_MAX_PATH * 2];
} sp_m3u_export_result;

typedef struct {
    size_t added;
    size_t skipped;
    size_t unmatched; /* For CSV imports: rows written to <name>-missing.txt. */
    uint32_t playlist_id; /* 0 if nothing matched and no playlist was created. */
    char playlist_name[SPOTIPLAY_MAX_TEXT];
    char missing_path[SPOTIPLAY_MAX_PATH * 2]; /* Non-empty if -missing.txt was written. */
} sp_m3u_import_result;

#define SP_IMPORT_DIR_NAME "playlists import"
#define SP_EXPORT_DIR_NAME "playlists export"

/* Build <sd_root>/playlists import in out. Returns 0 on success. */
int m3u_import_dir(const char *root, char *out, size_t out_size);

/* Build <sd_root>/playlists export in out. Returns 0 on success. */
int m3u_export_dir(const char *root, char *out, size_t out_size);

/* Sanitize a playlist name into a FAT32/UTF-8-safe filename stem (no extension). */
void m3u_sanitize_filename(const char *name, char *out, size_t out_size);

/* List .m3u / .m3u8 / .csv files inside <sd_root>/playlists import (sorted case-insensitively).
 * Missing folder succeeds with count == 0. */
int m3u_list_files(const char *music_root, sp_m3u_file_list *out_list);
void m3u_file_list_free(sp_m3u_file_list *list);

/* Export a user playlist atomically to <sd_root>/playlists export/<sanitized>.m3u8.
 * Never overwrites an existing file; appends " (2)", " (3)", ... on collision.
 * Preserves saved playlist order strictly and omits placeholder artist strings. */
int m3u_export_playlist(const sp_playlist_store *store, uint32_t playlist_id,
                        const sp_library *lib, sp_m3u_export_result *out_res);

/* Import an .m3u / .m3u8 / .csv playlist file as a NEW playlist in file order.
 * .csv files are dispatched to Exportify CSV import (see csv_import.h).
 * For .m3u / .m3u8, matching tiers are:
 *   1. Normalized relative path (rejects if both durations known & differ > 3 s).
 *   2. Title + artist case-insensitive (handles empty artist & " - " in titles;
 *      rejects if both durations known & differ > 3 s).
 *   3. Filename (basename or stem, case-insensitive; rejects if both durations
 *      known & differ > 3 s).
 * Ambiguous matches deterministically pick closest duration, then first rel_path.
 * Deduplicates tracks and counts duplicates as skipped.
 * If added == 0, creates no playlist. */
int m3u_import_file(const char *m3u_path, const sp_library *lib,
                    sp_playlist_store *store, sp_m3u_import_result *out_res);

#endif /* SPOTIPLAY_M3U_H */
