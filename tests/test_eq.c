#include "core/eq.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int check(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL [eq]: %s\n", msg);
        return 1;
    }
    return 0;
}

/* Float-precision reference biquad solely to verify why double is required at 31/62 Hz. */
static void test_low_band_precision(int *fails)
{
    static const unsigned int rates[] = { 96000, 192000, 384000 };
    static const double freqs[] = { 31.25, 62.5 };

    for (size_t ri = 0; ri < 3; ++ri) {
        unsigned int fs = rates[ri];
        for (size_t fi = 0; fi < 2; ++fi) {
            double fc = freqs[fi];
            int16_t gains[SP_EQ_BANDS] = { 0 };
            gains[fi] = 60; /* +6.0 dB */

            sp_eq_engine eng_d;
            eq_engine_init(&eng_d);
            eq_engine_configure(&eng_d, fs, gains, true);

            /* Measure double response over exact integer cycles after settling. */
            size_t total = (size_t)(fs * 2); /* 2 seconds */
            size_t settle = (size_t)(fs * 104 / 100); /* 1.04 s */
            size_t mcnt = (size_t)(fs * 32 / 100) * 3; /* 0.96 s = exact 30 cycles @ 31.25 Hz, 60 @ 62.5 Hz */
            if (settle + mcnt > total)
                mcnt = total - settle;
            int32_t *buf = malloc(total * 2 * sizeof(*buf));
            double amp = 0.25 * 2147483647.0;
            for (size_t n = 0; n < total; ++n) {
                int32_t s = (int32_t)(amp * sin(2.0 * M_PI * fc * (double)n / (double)fs));
                buf[n * 2] = s;
                buf[n * 2 + 1] = s;
            }
            eq_process_s32(&eng_d, buf, total);

            double sum_sq = 0.0;
            double in_sq = 0.0;
            double resid_sq = 0.0;
            double sc = 0.0, cc = 0.0, ss = 0.0, cc2 = 0.0, cs = 0.0;
            for (size_t n = settle; n < settle + mcnt; ++n) {
                double y = (double)buf[n * 2] / 2147483647.0;
                double w = 2.0 * M_PI * fc * (double)n / (double)fs;
                double sw = sin(w), cw = cos(w);
                sum_sq += y * y;
                in_sq += 0.25 * 0.25 * sw * sw;
                sc += y * sw;
                cc += y * cw;
                ss += sw * sw;
                cc2 += cw * cw;
                cs += cw * sw;
            }
            double det = ss * cc2 - cs * cs;
            double a_sin = (sc * cc2 - cc * cs) / det;
            double a_cos = (cc * ss - sc * cs) / det;
            for (size_t n = settle; n < settle + mcnt; ++n) {
                double y = (double)buf[n * 2] / 2147483647.0;
                double w = 2.0 * M_PI * fc * (double)n / (double)fs;
                double fit = a_sin * sin(w) + a_cos * cos(w);
                double e = y - fit;
                resid_sq += e * e;
            }
            double meas_db = 10.0 * log10(sum_sq / in_sq);
            double exp_db = eq_eval_response_db(&eng_d, fc);
            double err_db = fabs(meas_db - exp_db);
            double snr_db = resid_sq > 0.0 ? 10.0 * log10(sum_sq / resid_sq) : 180.0;

            /* Compare naive float DF2T quantization error at the exact same fc/fs. */
            const sp_eq_biquad *bd = &eng_d.bands[fi];
            float fb0 = (float)bd->b0, fb1 = (float)bd->b1, fb2 = (float)bd->b2;
            float fa1 = (float)bd->a1, fa2 = (float)bd->a2;
            float fz1 = 0.0f, fz2 = 0.0f;
            float fpre = (float)eng_d.pre_gain_lin;
            double fsum = 0.0, f_sc = 0.0, f_cc = 0.0, f_resid = 0.0;
            for (size_t n = 0; n < settle + mcnt; ++n) {
                float x = (float)(0.25 * sin(2.0 * M_PI * fc * (double)n / (double)fs)) * fpre;
                float y = fb0 * x + fz1;
                fz1 = fb1 * x - fa1 * y + fz2;
                fz2 = fb2 * x - fa2 * y;
                if (n >= settle) {
                    double w = 2.0 * M_PI * fc * (double)n / (double)fs;
                    fsum += (double)y * (double)y;
                    f_sc += (double)y * sin(w);
                    f_cc += (double)y * cos(w);
                }
            }
            double fa_s = (f_sc * cc2 - f_cc * cs) / det;
            double fa_c = (f_cc * ss - f_sc * cs) / det;
            fz1 = 0.0f; fz2 = 0.0f;
            for (size_t n = 0; n < settle + mcnt; ++n) {
                float x = (float)(0.25 * sin(2.0 * M_PI * fc * (double)n / (double)fs)) * fpre;
                float y = fb0 * x + fz1;
                fz1 = fb1 * x - fa1 * y + fz2;
                fz2 = fb2 * x - fa2 * y;
                if (n >= settle) {
                    double w = 2.0 * M_PI * fc * (double)n / (double)fs;
                    double e = (double)y - (fa_s * sin(w) + fa_c * cos(w));
                    f_resid += e * e;
                }
            }
            double f_err = fabs(10.0 * log10(fsum / in_sq) - exp_db);
            double f_snr = f_resid > 0.0 ? 10.0 * log10(fsum / f_resid) : 180.0;

            printf("[eq-prec] %.2f Hz @ %u Hz: double err=%.4f dB SNR=%.1f dB | float err=%.4f dB SNR=%.1f dB\n",
                   fc, fs, err_db, snr_db, f_err, f_snr);

            *fails += check(err_db < 0.25, "double low-band response error < 0.25 dB");
            *fails += check(snr_db > 90.0, "double low-band SNR > 90 dB");
            free(buf);
        }
    }
}

int run_eq_tests(void)
{
    int fails = 0;

    /* 1. Built-in presets & S-Slow label (no unverified NOS label). */
    fails += check(eq_builtin_count() == 16, "16 built-in presets (Off + 15)");
    fails += check(strcmp(eq_filter_label(4), "S-Slow") == 0, "filter 4 labeled S-Slow");
    fails += check(strcmp(eq_builtin_at(8)->name, "Jazz") == 0, "preset 8 Jazz");
    fails += check(strcmp(eq_builtin_at(14)->name, "Sibilance 1") == 0, "preset 14 Sibilance 1");
    fails += check(strcmp(eq_builtin_at(15)->name, "Sibilance 2") == 0, "preset 15 Sibilance 2");

    /* 2. Bit-exact Off bypass. */
    sp_eq_engine eng;
    eq_engine_init(&eng);
    int16_t zero[SP_EQ_BANDS] = { 0 };
    eq_engine_configure(&eng, 44100, zero, false);
    int32_t orig[64], test[64];
    for (int i = 0; i < 64; ++i)
        orig[i] = test[i] = (i * 1234567) - 40000000;
    eq_process_s32(&eng, test, 32);
    fails += check(memcmp(orig, test, sizeof(orig)) == 0, "EQ Off leaves PCM bit-identical");

    /* Also zero-gain preset stays bypassed. */
    eq_engine_configure(&eng, 44100, zero, true);
    fails += check(!eng.enabled, "all-zero EQ disables processing");

    /* 3. Auto pre-gain prevents clipping even with all 10 bands at +12 dB. */
    int16_t max_boost[SP_EQ_BANDS];
    for (int i = 0; i < SP_EQ_BANDS; ++i)
        max_boost[i] = 120;
    static const unsigned int rates[] = { 44100, 48000, 96000, 192000, 384000 };
    for (size_t ri = 0; ri < 5; ++ri) {
        unsigned int fs = rates[ri];
        eq_engine_configure(&eng, fs, max_boost, true);
        fails += check(eng.pre_gain_db <= -12.0, "auto pre-gain reduces max boost >= 12 dB");

        int clipped = 0;
        int32_t blk[512 * 2];
        for (size_t n = 0; n < 512; ++n) {
            int32_t s = (n & 1) ? 2147000000 : -2147000000;
            blk[n * 2] = s;
            blk[n * 2 + 1] = -s;
        }
        eq_process_s32(&eng, blk, 512);
        for (size_t i = 0; i < 1024; ++i) {
            if (blk[i] == 2147483647 || blk[i] == (-2147483647 - 1))
                ++clipped;
        }
        fails += check(clipped == 0, "auto pre-gain prevents clipping on full-scale +12 dB");
    }

    /* 4. Preset CRUD + atomic save/load round-trip (including brightness, filter, DRE). */
    sp_eq_store store, loaded;
    eq_store_init(&store);
    int16_t custom_g[SP_EQ_BANDS] = { 30, 20, 10, 0, -5, -10, 5, 15, 25, 35 };
    uint32_t cid = 0;
    fails += check(eq_store_create_custom(&store, "Late Night", custom_g, &cid) == 0, "create custom");
    fails += check(cid >= SP_EQ_FIRST_CUSTOM_ID, "custom id >= 100");
    fails += check(eq_store_rename_custom(&store, 1, "Nope") != 0, "cannot rename built-in");
    fails += check(eq_store_delete_custom(&store, 1) != 0, "cannot delete built-in");
    fails += check(eq_store_rename_custom(&store, cid, "Night\tV2") == 0, "rename custom");
    store.active_id = cid;
    store.dac_filter = 4;
    store.dre_enabled = 1;
    store.brightness = 72;
    store.max_volume = 80;

    const char *tmp = "/tmp/spotiplay_eq_test.dat";
    fails += check(eq_store_save(&store, tmp) == 0, "save eq.dat");
    fails += check(eq_store_load(&loaded, tmp) == 0, "load eq.dat");
    unlink(tmp);
    fails += check(loaded.active_id == cid, "restored active id");
    fails += check(loaded.dac_filter == 4, "restored filter");
    fails += check(loaded.dre_enabled == 1, "restored DRE");
    fails += check(loaded.brightness == 72, "restored brightness");
    fails += check(loaded.max_volume == 80, "restored max_volume");
    const sp_eq_preset *lp = eq_store_find(&loaded, cid);
    fails += check(lp && strcmp(lp->name, "Night\tV2") == 0, "restored escaped name");
    fails += check(lp && lp->gain_tenth_db[0] == 30 && lp->gain_tenth_db[9] == 35, "restored gains");
    fails += check(eq_store_delete_custom(&loaded, cid) == 0 && loaded.active_id == 0, "delete resets active to Off");

    /* 5. Low-band precision verification (double vs float at 96k/192k/384k). */
    test_low_band_precision(&fails);

    /* 6. Host CPU benchmark readout. */
    for (size_t ri = 0; ri < 5; ++ri) {
        unsigned int fs = rates[ri];
        double block_us = (512.0 * 1e6) / (double)fs;
        double used_us = eq_bench_us_per_block(fs, 512, 200);
        printf("[eq-bench-host] %6u Hz: %.2f us / 512f (budget %.0f us, %.2f%% core)\n",
               fs, used_us, block_us, (used_us / block_us) * 100.0);
    }

    return fails;
}
