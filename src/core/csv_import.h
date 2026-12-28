#ifndef SPOTIPLAY_CSV_IMPORT_H
#define SPOTIPLAY_CSV_IMPORT_H

#include "core/m3u.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Internal helpers shared with m3u.c (kept out of LVGL/UI). */
void m3u_copy_trimmed_slice(const char *src, size_t len, char *dst, size_t dst_size);
bool m3u_duration_compatible(const sp_track *t, bool has_ext_dur, uint32_t ext_dur_ms);
bool m3u_is_better_candidate(const sp_track *cand, const sp_track *best,
                             bool has_ext_dur, uint32_t ext_dur_ms);
void m3u_pick_unique_playlist_name(const sp_playlist_store *store, const char *stem,
                                   char *out, size_t out_size);

/* Import an Exportify-style .csv playlist file.
 * Reads Track Name, Artist Name(s), and Duration (ms) (with safe aliases) by
 * header name. Reuses M3U matching/dedupe/naming rules, adds multi-artist
 * splitting (both CSV and local tags on ';', ',', feat./ft., never '/' or '&'),
 * safe suffix-stripped retry requiring both durations known within 3 s,
 * whole-word variant keyword guards, and <csv_stem>-missing.txt output
 * (overwritten on re-import, deleted when 0 songs are unmatched). */
int csv_import_file(const char *csv_path, const sp_library *lib,
                    sp_playlist_store *store, sp_m3u_import_result *out_res);

#endif /* SPOTIPLAY_CSV_IMPORT_H */
