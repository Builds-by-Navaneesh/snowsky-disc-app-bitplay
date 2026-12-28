#include "core/eq.h"

#include "core/atomic_io.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define EQ_FILE_MAGIC "SPOTIPLAY_EQ 1"
#define EQ_MAX_BYTES  (64U * 1024U)
#define EQ_HEADROOM_DB 0.5
#define EQ_Q_OCTAVE   1.4142135623730951

static const double g_band_freqs[SP_EQ_BANDS] = {
    31.25, 62.5, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0
};

static const char *const g_band_labels[SP_EQ_BANDS] = {
    "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"
};

/* Exact names matching disc_hw_dac_filter 0..5 ("S-Slow", never unverified "NOS"). */
static const char *const g_filter_labels[SP_EQ_FILTER_COUNT] = {
    "LL Fast", "LL Slow", "Slow", "Fast", "S-Slow", "S-Fast"
};

/* Built-in read-only presets (gains in tenths of a dB, -120..+120). */
static const sp_eq_preset g_builtins[SP_EQ_BUILTIN_COUNT] = {
    {  0, "Off",         {   0,   0,   0,   0,   0,   0,   0,   0,   0,   0 } },
    {  1, "Bass",        {  60,  55,  40,  15,   0,   0,   0,   0,   0,   0 } },
    {  2, "Vocal",       { -15, -10,   0,  15,  35,  40,  30,  10,   0,  -5 } },
    {  3, "Warm",        {  25,  30,  20,  10,   0,  -5, -15, -20, -25, -30 } },
    {  4, "Bright",      { -10, -10,   0,   0,   0,  10,  25,  40,  50,  55 } },
    {  5, "Acoustic",    {  25,  20,  15,   5,  15,  15,  20,  25,  20,  15 } },
    {  6, "Rock",        {  45,  35,  15, -10, -15,   0,  20,  35,  40,  35 } },
    {  7, "Pop",         {  20,  30,  15,   0, -10, -10,  15,  25,  30,  20 } },
    {  8, "Jazz",        {  25,  15,  10,  15, -10, -10,   0,  15,  25,  30 } },
    {  9, "R&B",         {  40,  35,  20, -10, -15,   5,  15,  20,  25,  20 } },
    { 10, "Hip-hop",     {  55,  45,  25,   5, -15, -10,   5,  15,  25,  20 } },
    { 11, "Dance",       {  50,  40,  15, -10,   0,  10,  25,  20,  30,  25 } },
    { 12, "Classical",   {  20,  15,   5,   0,  -5,  -5,   0,  15,  25,  30 } },
    { 13, "Vintage",     { -15,  10,  25,  20,  10,   0, -15, -30, -45, -60 } },
    { 14, "Sibilance 1", {   0,   0,   0,   0,   0,   0, -10, -25, -35, -15 } },
    { 15, "Sibilance 2", {   0,   0,   0,   0,   0,  -5, -20, -45, -60, -30 } },
};

double eq_band_freq(size_t band)
{
    return band < SP_EQ_BANDS ? g_band_freqs[band] : 1000.0;
}

const char *eq_band_label(size_t band)
{
    return band < SP_EQ_BANDS ? g_band_labels[band] : "";
}

const char *eq_filter_label(unsigned int filter_idx)
{
    return filter_idx < SP_EQ_FILTER_COUNT ? g_filter_labels[filter_idx] : "Unknown";
}

size_t eq_builtin_count(void)
{
    return SP_EQ_BUILTIN_COUNT;
}

const sp_eq_preset *eq_builtin_at(size_t index)
{
    return index < SP_EQ_BUILTIN_COUNT ? &g_builtins[index] : NULL;
}

bool eq_is_builtin_id(uint32_t id)
{
    return id < SP_EQ_BUILTIN_COUNT;
}

static int16_t clamp_gain(int16_t v)
{
    if (v < SP_EQ_MIN_TENTH_DB)
        return SP_EQ_MIN_TENTH_DB;
    if (v > SP_EQ_MAX_TENTH_DB)
        return SP_EQ_MAX_TENTH_DB;
    return v;
}

static void trim_copy_name(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0)
        return;
    dst[0] = '\0';
    if (!src)
        return;
    while (*src == ' ' || *src == '\t' || *src == '\r' || *src == '\n')
        ++src;
    size_t len = strlen(src);
    while (len > 0 && (src[len - 1] == ' ' || src[len - 1] == '\t' ||
                       src[len - 1] == '\r' || src[len - 1] == '\n')) {
        --len;
    }
    if (len >= dst_size)
        len = dst_size - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void escape_field(const char *src, char *dst, size_t dst_size)
{
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 2 < dst_size; ++i) {
        if (src[i] == '\\' || src[i] == '\t' || src[i] == '\n' || src[i] == '\r') {
            dst[j++] = '\\';
            if (src[i] == '\t') dst[j++] = 't';
            else if (src[i] == '\n') dst[j++] = 'n';
            else if (src[i] == '\r') dst[j++] = 'r';
            else dst[j++] = '\\';
        } else {
            dst[j++] = src[i];
        }
    }
    dst[j] = '\0';
}

static void unescape_field(const char *src, char *dst, size_t dst_size)
{
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < dst_size; ++i) {
        if (src[i] == '\\' && src[i + 1]) {
            ++i;
            if (src[i] == 't') dst[j++] = '\t';
            else if (src[i] == 'n') dst[j++] = '\n';
            else if (src[i] == 'r') dst[j++] = '\r';
            else dst[j++] = src[i];
        } else {
            dst[j++] = src[i];
        }
    }
    dst[j] = '\0';
}

void eq_store_init(sp_eq_store *store)
{
    if (!store)
        return;
    memset(store, 0, sizeof(*store));
    store->active_id = SP_EQ_OFF_ID;
    store->next_custom_id = SP_EQ_FIRST_CUSTOM_ID;
    store->dac_filter = 0;
    store->dre_enabled = 0;
    store->brightness = 0;
    store->max_volume = 100;
}

const sp_eq_preset *eq_store_find(const sp_eq_store *store, uint32_t id)
{
    if (id < SP_EQ_BUILTIN_COUNT)
        return &g_builtins[id];
    if (!store)
        return NULL;
    for (size_t i = 0; i < store->custom_count; ++i) {
        if (store->custom[i].id == id)
            return &store->custom[i];
    }
    return NULL;
}

const sp_eq_preset *eq_store_active(const sp_eq_store *store)
{
    if (!store)
        return &g_builtins[0];
    const sp_eq_preset *p = eq_store_find(store, store->active_id);
    return p ? p : &g_builtins[0];
}

int eq_store_create_custom(sp_eq_store *store, const char *name,
                           const int16_t gains[SP_EQ_BANDS], uint32_t *out_id)
{
    if (!store || !name)
        return -EINVAL;
    if (store->custom_count >= SP_EQ_MAX_CUSTOM)
        return -ENOSPC;
    char clean[SP_EQ_NAME_MAX];
    trim_copy_name(clean, sizeof(clean), name);
    if (!clean[0])
        return -EINVAL;

    sp_eq_preset *p = &store->custom[store->custom_count++];
    p->id = store->next_custom_id++;
    if (p->id < SP_EQ_FIRST_CUSTOM_ID)
        p->id = SP_EQ_FIRST_CUSTOM_ID;
    snprintf(p->name, sizeof(p->name), "%s", clean);
    for (size_t i = 0; i < SP_EQ_BANDS; ++i)
        p->gain_tenth_db[i] = gains ? clamp_gain(gains[i]) : 0;
    if (out_id)
        *out_id = p->id;
    return 0;
}

int eq_store_update_custom(sp_eq_store *store, uint32_t id,
                           const int16_t gains[SP_EQ_BANDS])
{
    if (!store || !gains || eq_is_builtin_id(id))
        return -EINVAL;
    for (size_t i = 0; i < store->custom_count; ++i) {
        if (store->custom[i].id == id) {
            for (size_t b = 0; b < SP_EQ_BANDS; ++b)
                store->custom[i].gain_tenth_db[b] = clamp_gain(gains[b]);
            return 0;
        }
    }
    return -ENOENT;
}

int eq_store_rename_custom(sp_eq_store *store, uint32_t id, const char *name)
{
    if (!store || !name || eq_is_builtin_id(id))
        return -EINVAL;
    char clean[SP_EQ_NAME_MAX];
    trim_copy_name(clean, sizeof(clean), name);
    if (!clean[0])
        return -EINVAL;
    for (size_t i = 0; i < store->custom_count; ++i) {
        if (store->custom[i].id == id) {
            snprintf(store->custom[i].name, sizeof(store->custom[i].name), "%s", clean);
            return 0;
        }
    }
    return -ENOENT;
}

int eq_store_delete_custom(sp_eq_store *store, uint32_t id)
{
    if (!store || eq_is_builtin_id(id))
        return -EINVAL;
    for (size_t i = 0; i < store->custom_count; ++i) {
        if (store->custom[i].id == id) {
            for (size_t j = i + 1; j < store->custom_count; ++j)
                store->custom[j - 1] = store->custom[j];
            --store->custom_count;
            if (store->active_id == id)
                store->active_id = SP_EQ_OFF_ID;
            return 0;
        }
    }
    return -ENOENT;
}

int eq_store_save(const sp_eq_store *store, const char *path)
{
    if (!store || !path || !path[0])
        return -EINVAL;

    size_t cap = 4096;
    char *buf = malloc(cap);
    if (!buf)
        return -ENOMEM;
    size_t pos = 0;
    int n = snprintf(buf, cap,
                     EQ_FILE_MAGIC "\n"
                     "ACTIVE\t%u\n"
                     "NEXT_ID\t%u\n"
                     "FILTER\t%u\n"
                     "DRE\t%u\n"
                     "BRIGHTNESS\t%u\n"
                     "MAX_VOL\t%u\n",
                     (unsigned int)store->active_id,
                     (unsigned int)store->next_custom_id,
                     (unsigned int)(store->dac_filter < SP_EQ_FILTER_COUNT ? store->dac_filter : 0),
                     (unsigned int)(store->dre_enabled ? 1 : 0),
                     (unsigned int)store->brightness,
                     (unsigned int)(store->max_volume < 20U ? 20U :
                                    (store->max_volume > 100U ? 100U : store->max_volume)));
    if (n < 0 || (size_t)n >= cap) {
        free(buf);
        return -EIO;
    }
    pos = (size_t)n;

    for (size_t i = 0; i < store->custom_count; ++i) {
        const sp_eq_preset *p = &store->custom[i];
        char esc[SP_EQ_NAME_MAX * 2];
        escape_field(p->name, esc, sizeof(esc));
        if (pos + 256 >= cap) {
            cap *= 2;
            char *grown = realloc(buf, cap);
            if (!grown) {
                free(buf);
                return -ENOMEM;
            }
            buf = grown;
        }
        n = snprintf(buf + pos, cap - pos,
                     "PRESET\t%u\t%s\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\t%d\n",
                     (unsigned int)p->id, esc,
                     (int)p->gain_tenth_db[0], (int)p->gain_tenth_db[1],
                     (int)p->gain_tenth_db[2], (int)p->gain_tenth_db[3],
                     (int)p->gain_tenth_db[4], (int)p->gain_tenth_db[5],
                     (int)p->gain_tenth_db[6], (int)p->gain_tenth_db[7],
                     (int)p->gain_tenth_db[8], (int)p->gain_tenth_db[9]);
        if (n < 0 || pos + (size_t)n >= cap) {
            free(buf);
            return -EIO;
        }
        pos += (size_t)n;
    }

    int rc = atomic_write_file(path, buf, pos);
    free(buf);
    return rc;
}

int eq_store_load(sp_eq_store *store, const char *path)
{
    if (!store || !path || !path[0])
        return -EINVAL;
    eq_store_init(store);

    size_t len = 0;
    char *buf = read_entire_file(path, EQ_MAX_BYTES, &len);
    if (!buf)
        return -ENOENT;

    char *cur = buf;
    char *nl = strchr(cur, '\n');
    if (nl)
        *nl = '\0';
    if (strncmp(cur, EQ_FILE_MAGIC, strlen(EQ_FILE_MAGIC)) != 0) {
        free(buf);
        return -EINVAL;
    }
    cur = nl ? nl + 1 : NULL;

    while (cur && *cur) {
        nl = strchr(cur, '\n');
        if (nl)
            *nl = '\0';

        char *fields[14];
        int nf = 0;
        char *p = cur;
        while (p && nf < 14) {
            fields[nf++] = p;
            char *tab = strchr(p, '\t');
            if (!tab)
                break;
            *tab = '\0';
            p = tab + 1;
        }

        if (nf >= 2 && strcmp(fields[0], "ACTIVE") == 0) {
            store->active_id = (uint32_t)strtoul(fields[1], NULL, 10);
        } else if (nf >= 2 && strcmp(fields[0], "NEXT_ID") == 0) {
            uint32_t nid = (uint32_t)strtoul(fields[1], NULL, 10);
            if (nid >= SP_EQ_FIRST_CUSTOM_ID)
                store->next_custom_id = nid;
        } else if (nf >= 2 && strcmp(fields[0], "FILTER") == 0) {
            unsigned int f = (unsigned int)strtoul(fields[1], NULL, 10);
            if (f < SP_EQ_FILTER_COUNT)
                store->dac_filter = (uint8_t)f;
        } else if (nf >= 2 && strcmp(fields[0], "DRE") == 0) {
            store->dre_enabled = (strtoul(fields[1], NULL, 10) != 0) ? 1U : 0U;
        } else if (nf >= 2 && strcmp(fields[0], "BRIGHTNESS") == 0) {
            unsigned int b = (unsigned int)strtoul(fields[1], NULL, 10);
            if (b == 0)
                store->brightness = 0;
            else if (b < 10U)
                store->brightness = 10U;
            else if (b > 100U)
                store->brightness = 100U;
            else
                store->brightness = (uint8_t)b;
        } else if (nf >= 2 && strcmp(fields[0], "MAX_VOL") == 0) {
            unsigned int mv = (unsigned int)strtoul(fields[1], NULL, 10);
            if (mv < 20U)
                store->max_volume = 20U;
            else if (mv > 100U)
                store->max_volume = 100U;
            else
                store->max_volume = (uint8_t)mv;
        } else if (nf >= 13 && strcmp(fields[0], "PRESET") == 0 &&
                   store->custom_count < SP_EQ_MAX_CUSTOM) {
            sp_eq_preset *pr = &store->custom[store->custom_count++];
            pr->id = (uint32_t)strtoul(fields[1], NULL, 10);
            if (pr->id >= store->next_custom_id)
                store->next_custom_id = pr->id + 1U;
            unescape_field(fields[2], pr->name, sizeof(pr->name));
            for (size_t i = 0; i < SP_EQ_BANDS; ++i)
                pr->gain_tenth_db[i] = clamp_gain((int16_t)strtol(fields[3 + i], NULL, 10));
        }

        cur = nl ? nl + 1 : NULL;
    }

    free(buf);
    if (!eq_store_find(store, store->active_id))
        store->active_id = SP_EQ_OFF_ID;
    return 0;
}

/* --- Double-precision RBJ biquad design --- */
static void design_biquad(sp_eq_biquad *bq, size_t band, unsigned int sample_rate, double gain_db)
{
    bq->active = false;
    bq->b0 = 1.0; bq->b1 = 0.0; bq->b2 = 0.0;
    bq->a1 = 0.0; bq->a2 = 0.0;

    double fc = g_band_freqs[band];
    double fs = (double)sample_rate;
    if (fs <= 0.0 || fc >= fs * 0.45 || fabs(gain_db) < 0.01)
        return;

    double A = pow(10.0, gain_db / 40.0);
    double w0 = 2.0 * M_PI * fc / fs;
    double cw = cos(w0);
    double sw = sin(w0);
    double b0, b1, b2, a0, a1, a2;

    if (band == 0) {
        /* Low-shelf at 31.25 Hz (S = 1.0). */
        double alpha = sw * 0.5 * sqrt((A + 1.0 / A) * (1.0 / 1.0 - 1.0) + 2.0);
        double sq = 2.0 * sqrt(A) * alpha;
        b0 = A * ((A + 1.0) - (A - 1.0) * cw + sq);
        b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cw);
        b2 = A * ((A + 1.0) - (A - 1.0) * cw - sq);
        a0 = (A + 1.0) + (A - 1.0) * cw + sq;
        a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cw);
        a2 = (A + 1.0) + (A - 1.0) * cw - sq;
    } else if (band == SP_EQ_BANDS - 1) {
        /* High-shelf at 16 kHz (S = 1.0). */
        double alpha = sw * 0.5 * sqrt((A + 1.0 / A) * (1.0 / 1.0 - 1.0) + 2.0);
        double sq = 2.0 * sqrt(A) * alpha;
        b0 = A * ((A + 1.0) + (A - 1.0) * cw + sq);
        b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cw);
        b2 = A * ((A + 1.0) + (A - 1.0) * cw - sq);
        a0 = (A + 1.0) - (A - 1.0) * cw + sq;
        a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cw);
        a2 = (A + 1.0) - (A - 1.0) * cw - sq;
    } else {
        /* Peaking EQ with 1-octave Q. */
        double alpha = sw / (2.0 * EQ_Q_OCTAVE);
        b0 = 1.0 + alpha * A;
        b1 = -2.0 * cw;
        b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        a1 = -2.0 * cw;
        a2 = 1.0 - alpha / A;
    }

    bq->b0 = b0 / a0;
    bq->b1 = b1 / a0;
    bq->b2 = b2 / a0;
    bq->a1 = a1 / a0;
    bq->a2 = a2 / a0;
    bq->active = true;
}

static double biquad_mag(const sp_eq_biquad *bq, double w)
{
    if (!bq->active)
        return 1.0;
    double cw = cos(w);
    double sw = sin(w);
    double c2 = cos(2.0 * w);
    double s2 = sin(2.0 * w);

    double nr = bq->b0 + bq->b1 * cw + bq->b2 * c2;
    double ni = -(bq->b1 * sw + bq->b2 * s2);
    double dr = 1.0 + bq->a1 * cw + bq->a2 * c2;
    double di = -(bq->a1 * sw + bq->a2 * s2);

    double num = nr * nr + ni * ni;
    double den = dr * dr + di * di;
    return den > 0.0 ? sqrt(num / den) : 1.0;
}

static double cascade_mag_without_pregain(const sp_eq_engine *eng, double freq_hz)
{
    if (!eng || eng->sample_rate == 0)
        return 1.0;
    double w = 2.0 * M_PI * freq_hz / (double)eng->sample_rate;
    double mag = 1.0;
    for (size_t i = 0; i < SP_EQ_BANDS; ++i)
        mag *= biquad_mag(&eng->bands[i], w);
    return mag;
}

static double compute_pregain_for_engine(const sp_eq_engine *eng)
{
    if (!eng || !eng->enabled || eng->sample_rate == 0)
        return 0.0;
    double f_min = 20.0;
    double f_max = (double)eng->sample_rate * 0.49;
    if (f_max <= f_min)
        return 0.0;

    double peak = 1.0;
    double log_ratio = log(f_max / f_min);
    const int steps = 256;
    for (int i = 0; i <= steps; ++i) {
        double f = f_min * exp(log_ratio * ((double)i / (double)steps));
        double m = cascade_mag_without_pregain(eng, f);
        if (m > peak)
            peak = m;
    }
    for (size_t b = 0; b < SP_EQ_BANDS; ++b) {
        if (eng->bands[b].active) {
            double m = cascade_mag_without_pregain(eng, g_band_freqs[b]);
            if (m > peak)
                peak = m;
        }
    }
    if (peak <= 1.0001)
        return 0.0;
    return -20.0 * log10(peak) - EQ_HEADROOM_DB;
}

void eq_engine_init(sp_eq_engine *eng)
{
    if (!eng)
        return;
    memset(eng, 0, sizeof(*eng));
    eng->sample_rate = 48000;
    eng->pre_gain_lin = 1.0;
}

void eq_engine_reset_state(sp_eq_engine *eng)
{
    if (!eng)
        return;
    for (size_t i = 0; i < SP_EQ_BANDS; ++i) {
        eng->bands[i].z1[0] = 0.0;
        eng->bands[i].z1[1] = 0.0;
        eng->bands[i].z2[0] = 0.0;
        eng->bands[i].z2[1] = 0.0;
    }
}

void eq_engine_configure(sp_eq_engine *eng, unsigned int sample_rate,
                         const int16_t gains[SP_EQ_BANDS], bool enabled)
{
    if (!eng)
        return;
    bool rate_changed = (eng->sample_rate != sample_rate);
    eng->sample_rate = sample_rate > 0 ? sample_rate : 48000;

    bool any_active = false;
    if (enabled && gains) {
        for (size_t i = 0; i < SP_EQ_BANDS; ++i) {
            eng->gains[i] = clamp_gain(gains[i]);
            design_biquad(&eng->bands[i], i, eng->sample_rate, (double)eng->gains[i] / 10.0);
            if (eng->bands[i].active)
                any_active = true;
        }
    } else {
        for (size_t i = 0; i < SP_EQ_BANDS; ++i) {
            eng->gains[i] = 0;
            design_biquad(&eng->bands[i], i, eng->sample_rate, 0.0);
        }
    }

    eng->enabled = any_active;
    if (rate_changed || !any_active)
        eq_engine_reset_state(eng);

    if (any_active) {
        eng->pre_gain_db = compute_pregain_for_engine(eng);
        eng->pre_gain_lin = pow(10.0, eng->pre_gain_db / 20.0);
    } else {
        eng->pre_gain_db = 0.0;
        eng->pre_gain_lin = 1.0;
    }
}

double eq_compute_pregain_db(unsigned int sample_rate, const int16_t gains[SP_EQ_BANDS])
{
    sp_eq_engine tmp;
    eq_engine_init(&tmp);
    eq_engine_configure(&tmp, sample_rate, gains, true);
    return tmp.pre_gain_db;
}

double eq_eval_response_db(const sp_eq_engine *eng, double freq_hz)
{
    if (!eng || !eng->enabled)
        return 0.0;
    double m = cascade_mag_without_pregain(eng, freq_hz) * eng->pre_gain_lin;
    return m > 1e-12 ? 20.0 * log10(m) : -240.0;
}

void eq_process_s32(sp_eq_engine *eng, int32_t *interleaved_lr, size_t frames)
{
    if (!eng || !eng->enabled || !interleaved_lr || frames == 0)
        return;

    const double inv_scale = 1.0 / 2147483648.0;
    const double out_scale = 2147483647.0;
    const double pre = eng->pre_gain_lin;

    /* Compact list of active bands avoids checking inactive flags inside the inner loop. */
    size_t act_idx[SP_EQ_BANDS];
    size_t act_cnt = 0;
    for (size_t b = 0; b < SP_EQ_BANDS; ++b) {
        if (eng->bands[b].active)
            act_idx[act_cnt++] = b;
    }
    if (act_cnt == 0)
        return;

    for (size_t n = 0; n < frames; ++n) {
        double xl = (double)interleaved_lr[n * 2] * inv_scale * pre;
        double xr = (double)interleaved_lr[n * 2 + 1] * inv_scale * pre;

        for (size_t k = 0; k < act_cnt; ++k) {
            sp_eq_biquad *bq = &eng->bands[act_idx[k]];
            double b0 = bq->b0, b1 = bq->b1, b2 = bq->b2;
            double a1 = bq->a1, a2 = bq->a2;

            double yl = b0 * xl + bq->z1[0];
            bq->z1[0] = b1 * xl - a1 * yl + bq->z2[0];
            bq->z2[0] = b2 * xl - a2 * yl;
            xl = yl;

            double yr = b0 * xr + bq->z1[1];
            bq->z1[1] = b1 * xr - a1 * yr + bq->z2[1];
            bq->z2[1] = b2 * xr - a2 * yr;
            xr = yr;
        }

        double sl = xl * out_scale;
        double sr = xr * out_scale;
        if (sl > 2147483647.0) sl = 2147483647.0;
        else if (sl < -2147483648.0) sl = -2147483648.0;
        if (sr > 2147483647.0) sr = 2147483647.0;
        else if (sr < -2147483648.0) sr = -2147483648.0;

        interleaved_lr[n * 2] = (int32_t)sl;
        interleaved_lr[n * 2 + 1] = (int32_t)sr;
    }
}

double eq_bench_us_per_block(unsigned int sample_rate, size_t block_frames, size_t iterations)
{
    if (block_frames == 0 || iterations == 0)
        return 0.0;
    int16_t worst[SP_EQ_BANDS] = { 60, -30, 45, -20, 30, -15, 25, 40, -35, 50 };
    sp_eq_engine eng;
    eq_engine_init(&eng);
    eq_engine_configure(&eng, sample_rate, worst, true);

    int32_t *buf = malloc(block_frames * 2 * sizeof(*buf));
    if (!buf)
        return 0.0;
    for (size_t i = 0; i < block_frames * 2; ++i)
        buf[i] = (int32_t)(((int64_t)(i * 2654435761U) & 0x7FFFFFFF) - 0x40000000);

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (size_t it = 0; it < iterations; ++it)
        eq_process_s32(&eng, buf, block_frames);
    clock_gettime(CLOCK_MONOTONIC, &t1);

    free(buf);
    double us = (double)(t1.tv_sec - t0.tv_sec) * 1e6 +
                (double)(t1.tv_nsec - t0.tv_nsec) / 1e3;
    return us / (double)iterations;
}
