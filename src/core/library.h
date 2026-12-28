#ifndef SPOTIPLAY_LIBRARY_H
#define SPOTIPLAY_LIBRARY_H

#include "core/types.h"

/* Stable 64-bit FNV-1a hash matching tools/prepare.py. */
uint64_t library_hash_path(const char *rel_path);

/* Extract filename stem (without directory or extension). */
void library_path_stem(const char *rel_path, char *out, size_t out_size);

/* Returns true if path ends with .flac, .mp3, or .wav (case-insensitive). */
bool library_is_audio_ext(const char *name);

/* Load library.idx if present; otherwise recursively scan music_root.
 * Returns 0 on success (including empty library), negative errno on fatal error. */
int library_load(sp_library *lib, const char *data_dir, const char *music_root);

/* Load explicitly from an index file path. */
int library_load_index(sp_library *lib, const char *index_path,
                       const char *data_dir, const char *music_root);

/* Recursive fallback directory scan (for when library.idx is absent). */
int library_scan_dir(sp_library *lib, const char *data_dir, const char *music_root);

/* Non-destructive additive rescan: walks music_root directly against the existing
 * O(1) path hash table (no second full library copy in RAM) and appends only new files.
 * Optional meta_cb fills tags on newly discovered files. */
typedef void (*sp_track_meta_cb)(sp_library *lib, const char *abs_path,
                                 sp_track *io_track, void *user_data);
int library_rescan_merge(sp_library *lib, sp_track_meta_cb meta_cb, void *user_data,
                         size_t *out_added);
int library_save_index(const sp_library *lib, const char *index_path);

/* Intern a UTF-8 string into the library's immutable chunked string pool.
 * Empty/NULL strings return a shared static "". */
const char *library_intern_str(sp_library *lib, const char *s);

/* Append a track with all strings interned and register it in the O(1) hash tables. */
int library_add_track(sp_library *lib, uint64_t id, const char *rel_path,
                      const char *title, const char *artist, const char *album,
                      uint32_t duration_ms, uint32_t sample_rate,
                      const char *cover_hash, uint32_t accent_rgb,
                      const char *lrc_rel_path, sp_track **out_track);

/* Update track strings via the library string pool (never mutates arena in place). */
void library_track_set_meta(sp_library *lib, sp_track *track,
                            const char *title, const char *artist, const char *album);
void library_track_set_cover(sp_library *lib, sp_track *track,
                             const char *cover_hash, uint32_t accent_rgb);
void library_track_set_lrc(sp_library *lib, sp_track *track, const char *lrc_rel_path);

void library_free(sp_library *lib);

/* O(1) hash-indexed lookups (safe fallbacks if hash table is absent). */
const sp_track *library_find_by_id(const sp_library *lib, uint64_t id);
const sp_track *library_find_by_path(const sp_library *lib, const char *rel_path);
int library_index_by_id(const sp_library *lib, uint64_t id);

/* Build display title/artist with safe fallback to filename stem / "Unknown Artist". */
const char *library_track_title(const sp_track *track, char *buf, size_t buf_size);
const char *library_track_artist(const sp_track *track);

/* Format an absolute path to a track inside music_root. Returns 0 on success. */
int library_track_abs_path(const sp_library *lib, const sp_track *track,
                           char *out, size_t out_size);

#endif /* SPOTIPLAY_LIBRARY_H */
