#ifndef SPOTIPLAY_EQ_H
#define SPOTIPLAY_EQ_H

#include "core/types.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SP_EQ_BANDS            10
#define SP_EQ_OFF_ID           0U
#define SP_EQ_BUILTIN_COUNT    16U  /* Off (0) + 15 musical/utility presets (1..15) */
#define SP_EQ_FIRST_CUSTOM_ID  100U
#define SP_EQ_MAX_CUSTOM       16U
#define SP_EQ_NAME_MAX         48
#define SP_EQ_MIN_TENTH_DB     (-120)
#define SP_EQ_MAX_TENTH_DB     120
#define SP_EQ_STEP_TENTH_DB    5
#define SP_EQ_FILTER_COUNT     6U

typedef struct {
    uint32_t id;
    char name[SP_EQ_NAME_MAX];
    int16_t gain_tenth_db[SP_EQ_BANDS];
} sp_eq_preset;

typedef struct {
    uint32_t active_id;
    uint32_t next_custom_id;
    uint8_t dac_filter;      /* 0..5 matching disc_hw_dac_filter */
    uint8_t dre_enabled;     /* 0 or 1 */
    uint8_t brightness;      /* 0 = unset (use system), else 10..100 */
    uint8_t max_volume;      /* 20..100 (default 100) */
    sp_eq_preset custom[SP_EQ_MAX_CUSTOM];
    size_t custom_count;
} sp_eq_store;

typedef struct {
    double b0, b1, b2, a1, a2;
    double z1[2];
    double z2[2];
    bool active;
} sp_eq_biquad;

typedef struct {
    sp_eq_biquad bands[SP_EQ_BANDS];
    int16_t gains[SP_EQ_BANDS];
    unsigned int sample_rate;
    double pre_gain_db;
    double pre_gain_lin;
    bool enabled;            /* false when Off or all bands are 0 dB */
} sp_eq_engine;

/* Metadata helpers. */
double eq_band_freq(size_t band);
const char *eq_band_label(size_t band);
const char *eq_filter_label(unsigned int filter_idx);

/* Preset store lifecycle & atomic persistence (data/eq.dat). */
void eq_store_init(sp_eq_store *store);
int eq_store_load(sp_eq_store *store, const char *path);
int eq_store_save(const sp_eq_store *store, const char *path);

size_t eq_builtin_count(void);
const sp_eq_preset *eq_builtin_at(size_t index);
const sp_eq_preset *eq_store_find(const sp_eq_store *store, uint32_t id);
const sp_eq_preset *eq_store_active(const sp_eq_store *store);

/* Custom preset CRUD (returns negative errno on error). */
int eq_store_create_custom(sp_eq_store *store, const char *name,
                           const int16_t gains[SP_EQ_BANDS], uint32_t *out_id);
int eq_store_update_custom(sp_eq_store *store, uint32_t id,
                           const int16_t gains[SP_EQ_BANDS]);
int eq_store_rename_custom(sp_eq_store *store, uint32_t id, const char *name);
int eq_store_delete_custom(sp_eq_store *store, uint32_t id);
bool eq_is_builtin_id(uint32_t id);

/* DSP engine (double-precision biquad cascade for clean 31/62 Hz at 96k-384k). */
void eq_engine_init(sp_eq_engine *eng);
void eq_engine_reset_state(sp_eq_engine *eng);
void eq_engine_configure(sp_eq_engine *eng, unsigned int sample_rate,
                         const int16_t gains[SP_EQ_BANDS], bool enabled);
double eq_compute_pregain_db(unsigned int sample_rate, const int16_t gains[SP_EQ_BANDS]);
double eq_eval_response_db(const sp_eq_engine *eng, double freq_hz);

/* Process interleaved stereo S32_LE frames in place. Bit-exact no-op when !enabled. */
void eq_process_s32(sp_eq_engine *eng, int32_t *interleaved_lr, size_t frames);

/* Benchmark worst-case 10-band active EQ in microseconds per block. */
double eq_bench_us_per_block(unsigned int sample_rate, size_t block_frames, size_t iterations);

#endif /* SPOTIPLAY_EQ_H */
