#ifndef SPOTIPLAY_IMG_CACHE_H
#define SPOTIPLAY_IMG_CACHE_H

#include "lvgl/lvgl.h"

typedef enum {
    SP_IMG_56 = 0,
    SP_IMG_120 = 1,
    SP_IMG_160 = 2,
    SP_IMG_BG360 = 3,
    SP_IMG_COVER360 = 4,
    SP_IMG_KIND_COUNT = 5,
} sp_img_kind;

/* Initialize cache pointing at <data_dir>/art (may be empty/missing). */
void img_cache_init(const char *data_dir);

/* Free all cached image buffers and placeholders. */
void img_cache_shutdown(void);

/* Get an LVGL image descriptor for cover_hash and size kind.
 * Falls back to a clean pre-rendered circular placeholder (or NULL for bg360)
 * when cover_hash is empty or the .spim file is missing/invalid.
 * Note: returned pointer stays valid until evicted; callers should use images
 * immediately or ensure only viewport items hold references. */
const lv_img_dsc_t *img_cache_get(const char *cover_hash, sp_img_kind kind);

#endif /* SPOTIPLAY_IMG_CACHE_H */
