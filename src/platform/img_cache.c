#include "platform/img_cache.h"

#include "core/types.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CAP_56       40
#define CAP_120      10
#define CAP_160       0
#define CAP_BG360     2
#define CAP_COVER360  1

typedef struct {
    char hash[SPOTIPLAY_COVER_HASH_LEN + 1];
    uint32_t last_use;
    bool valid;
    bool missing; /* Negative cache to avoid repeatedly hitting TF card. */
    uint8_t *pixels;
    lv_img_dsc_t dsc;
} cache_slot;

typedef struct {
    cache_slot *slots;
    int capacity;
    uint16_t size;
    uint16_t expected_cf;
    const char *filename;
} cache_bucket;

static char g_art_dir[SPOTIPLAY_MAX_PATH + 16];
static uint32_t g_use_clock;
static cache_bucket g_buckets[SP_IMG_KIND_COUNT];
static uint8_t *g_placeholders[SP_IMG_KIND_COUNT];
static lv_img_dsc_t g_placeholder_dsc[SP_IMG_KIND_COUNT];

static void build_circle_placeholder(sp_img_kind kind, uint16_t size)
{
    size_t bytes = (size_t)size * size * 4U;
    uint8_t *buf = calloc(1, bytes);
    if (!buf)
        return;

    float c = (float)(size - 1) * 0.5f;
    float outer_r = (float)size * 0.5f - 0.5f;
    float ring_r = (float)size * 0.42f;
    float groove_a = (float)size * 0.30f;
    float groove_b = (float)size * 0.22f;
    float center_r = (float)size * 0.13f;

    for (uint16_t y = 0; y < size; ++y) {
        for (uint16_t x = 0; x < size; ++x) {
            float dx = (float)x - c;
            float dy = (float)y - c;
            float d = sqrtf(dx * dx + dy * dy);
            float alpha = outer_r + 0.7f - d;
            if (alpha <= 0.0f)
                continue;
            if (alpha > 1.0f)
                alpha = 1.0f;

            /* Minimal monochrome SURFACE (#161616) circle with faint #3A3A3A ring (no orange). */
            uint8_t r = 0x16, g = 0x16, b = 0x16;
            if (fabsf(d - ring_r) < 1.0f || fabsf(d - center_r) < 0.9f) {
                r = 0x3A;
                g = 0x3A;
                b = 0x3A;
            }
            (void)groove_a;
            (void)groove_b;

            size_t idx = ((size_t)y * size + x) * 4U;
            buf[idx + 0] = b;
            buf[idx + 1] = g;
            buf[idx + 2] = r;
            buf[idx + 3] = (uint8_t)(alpha * 255.0f + 0.5f);
        }
    }

    g_placeholders[kind] = buf;
    memset(&g_placeholder_dsc[kind], 0, sizeof(g_placeholder_dsc[kind]));
    g_placeholder_dsc[kind].header.cf = LV_IMG_CF_TRUE_COLOR_ALPHA;
    g_placeholder_dsc[kind].header.w = size;
    g_placeholder_dsc[kind].header.h = size;
    g_placeholder_dsc[kind].data_size = (uint32_t)bytes;
    g_placeholder_dsc[kind].data = buf;
}

static bool load_spim_file(const char *path, uint16_t want_size,
                           uint16_t want_cf, uint8_t **out_pixels,
                           lv_img_dsc_t *out_dsc)
{
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;

    spim_header hdr;
    if (fread(&hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        fclose(fp);
        return false;
    }
    if (memcmp(hdr.magic, SPOTIPLAY_SPIM_MAGIC, 4) != 0 ||
        hdr.width != want_size || hdr.height != want_size ||
        hdr.cf != want_cf) {
        fclose(fp);
        return false;
    }

    size_t data_size = (size_t)want_size * want_size * 4U;
    uint8_t *pixels = malloc(data_size);
    if (!pixels) {
        fclose(fp);
        return false;
    }
    if (fread(pixels, 1, data_size, fp) != data_size) {
        free(pixels);
        fclose(fp);
        return false;
    }
    fclose(fp);

    memset(out_dsc, 0, sizeof(*out_dsc));
    out_dsc->header.cf = want_cf == SPOTIPLAY_SPIM_CF_TRUE_COLOR
                             ? LV_IMG_CF_TRUE_COLOR
                             : LV_IMG_CF_TRUE_COLOR_ALPHA;
    out_dsc->header.w = want_size;
    out_dsc->header.h = want_size;
    out_dsc->data_size = (uint32_t)data_size;
    out_dsc->data = pixels;
    *out_pixels = pixels;
    return true;
}

void img_cache_init(const char *data_dir)
{
    img_cache_shutdown();
    g_use_clock = 0;
    if (data_dir && data_dir[0])
        snprintf(g_art_dir, sizeof(g_art_dir), "%s/art", data_dir);
    else
        g_art_dir[0] = '\0';

    static const struct {
        int cap;
        uint16_t size;
        uint16_t cf;
        const char *filename;
    } cfg[SP_IMG_KIND_COUNT] = {
        { CAP_56,       56,  SPOTIPLAY_SPIM_CF_TRUE_COLOR_ALPHA, "c56.spim"   },
        { CAP_120,     120,  SPOTIPLAY_SPIM_CF_TRUE_COLOR_ALPHA, "c120.spim"  },
        { CAP_160,     160,  SPOTIPLAY_SPIM_CF_TRUE_COLOR_ALPHA, "c160.spim"  },
        { CAP_BG360,   360,  SPOTIPLAY_SPIM_CF_TRUE_COLOR,       "bg360.spim" },
        { CAP_COVER360,360,  SPOTIPLAY_SPIM_CF_TRUE_COLOR,       "c360.spim"  },
    };

    for (int i = 0; i < SP_IMG_KIND_COUNT; ++i) {
        g_buckets[i].capacity = cfg[i].cap;
        g_buckets[i].size = cfg[i].size;
        g_buckets[i].expected_cf = cfg[i].cf;
        g_buckets[i].filename = cfg[i].filename;
        if (cfg[i].cap > 0) {
            g_buckets[i].slots = calloc((size_t)cfg[i].cap, sizeof(cache_slot));
            if (i != SP_IMG_BG360 && i != SP_IMG_COVER360)
                build_circle_placeholder((sp_img_kind)i, cfg[i].size);
        }
    }
}

void img_cache_shutdown(void)
{
    for (int i = 0; i < SP_IMG_KIND_COUNT; ++i) {
        if (g_buckets[i].slots) {
            for (int j = 0; j < g_buckets[i].capacity; ++j)
                free(g_buckets[i].slots[j].pixels);
            free(g_buckets[i].slots);
            g_buckets[i].slots = NULL;
        }
        g_buckets[i].capacity = 0;
        free(g_placeholders[i]);
        g_placeholders[i] = NULL;
    }
}

static const lv_img_dsc_t *fallback_for(sp_img_kind kind)
{
    if (kind == SP_IMG_BG360 || kind == SP_IMG_COVER360 || !g_placeholders[kind])
        return NULL;
    return &g_placeholder_dsc[kind];
}

const lv_img_dsc_t *img_cache_get(const char *cover_hash, sp_img_kind kind)
{
    if (kind < 0 || kind >= SP_IMG_KIND_COUNT)
        return NULL;
    if (!cover_hash || !cover_hash[0] || !g_art_dir[0] || !g_buckets[kind].slots)
        return fallback_for(kind);

    cache_bucket *b = &g_buckets[kind];
    int lru_idx = 0;
    uint32_t oldest = UINT32_MAX;

    for (int i = 0; i < b->capacity; ++i) {
        cache_slot *s = &b->slots[i];
        if (s->valid && strcmp(s->hash, cover_hash) == 0) {
            s->last_use = ++g_use_clock;
            return s->missing ? fallback_for(kind) : &s->dsc;
        }
        if (!s->valid) {
            lru_idx = i;
            oldest = 0;
            break;
        }
        if (s->last_use < oldest) {
            oldest = s->last_use;
            lru_idx = i;
        }
    }

    cache_slot *victim = &b->slots[lru_idx];
    free(victim->pixels);
    memset(victim, 0, sizeof(*victim));
    strncpy(victim->hash, cover_hash, SPOTIPLAY_COVER_HASH_LEN);
    victim->hash[SPOTIPLAY_COVER_HASH_LEN] = '\0';
    victim->valid = true;
    victim->last_use = ++g_use_clock;

    char path[SPOTIPLAY_MAX_PATH + 64];
    int n = snprintf(path, sizeof(path), "%s/%s/%s", g_art_dir, cover_hash, b->filename);
    if (n <= 0 || n >= (int)sizeof(path) ||
        !load_spim_file(path, b->size, b->expected_cf, &victim->pixels, &victim->dsc)) {
        victim->missing = true;
        return fallback_for(kind);
    }

    return &victim->dsc;
}
