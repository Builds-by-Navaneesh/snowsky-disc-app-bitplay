#ifndef SPOTIPLAY_ART_BAKER_H
#define SPOTIPLAY_ART_BAKER_H

#include <stdbool.h>
#include <stdint.h>

/* Check whether all baked cover assets (c56, c120, c360, bg360) exist for cover_hash. */
bool art_baker_has_all(const char *data_dir, const char *cover_hash);

/* Extract embedded cover art (FLAC PICTURE / ID3v2 APIC/PIC) or sibling folder cover
 * (cover.jpg/png, folder.jpg/png), decode JPEG/PNG via built-in tjpgd/lodepng, and
 * atomically bake c56.spim, c120.spim, c360.spim, bg360.spim, and accent.txt into
 * <data_dir>/art/<cover_hash>/.
 *
 * Returns true if a cover was found & ready (either newly baked or already cached).
 * If out_cover_hash is non-NULL, receives the 16-hex cover hash.
 * If out_accent_rgb is non-NULL, receives the 0xRRGGBB accent colour.
 * If out_newly_baked is non-NULL, set to true only when new files were written. */
bool art_baker_ensure_for_track(const char *abs_audio_path, const char *data_dir,
                                char out_cover_hash[17], uint32_t *out_accent_rgb,
                                bool *out_newly_baked);

#endif /* SPOTIPLAY_ART_BAKER_H */
