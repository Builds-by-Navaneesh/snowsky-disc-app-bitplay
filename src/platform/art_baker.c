#include "platform/art_baker.h"

#include "core/atomic_io.h"
#include "core/library.h"
#include "core/types.h"

#include "lvgl/src/extra/libs/png/lodepng.h"
#include "lvgl/src/extra/libs/sjpg/tjpgd.h"

#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define ART_MAX_RAW_BYTES   (4U * 1024U * 1024U)
#define ART_SPIM_BG_VER      2U
#define ART_JD_POOL_SIZE    (16U * 1024U)
#define ART_MAX_DECODE_DIM  2048U

/* ---- Pure C tag/folder cover art extractor ---- */

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static uint32_t be24(const uint8_t *p)
{
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2];
}

static uint32_t synchsafe32(const uint8_t *p)
{
    return ((uint32_t)(p[0] & 0x7F) << 21) | ((uint32_t)(p[1] & 0x7F) << 14) |
           ((uint32_t)(p[2] & 0x7F) << 7)  | (uint32_t)(p[3] & 0x7F);
}

static bool extract_flac_picture(FILE *fp, uint8_t **out_data, size_t *out_len)
{
    uint8_t magic[4];
    if (fread(magic, 1, 4, fp) != 4 || memcmp(magic, "fLaC", 4) != 0)
        return false;

    uint8_t *best = NULL;
    size_t best_len = 0;
    int best_is_front = 0;

    for (int iter = 0; iter < 128; ++iter) {
        uint8_t hdr[4];
        if (fread(hdr, 1, 4, fp) != 4)
            break;
        int is_last = (hdr[0] & 0x80) != 0;
        int btype = hdr[0] & 0x7F;
        uint32_t blen = be24(hdr + 1);

        if (btype == 6 && blen >= 32 && blen <= ART_MAX_RAW_BYTES) {
            long start = ftell(fp);
            uint8_t *blk = malloc(blen);
            if (blk && fread(blk, 1, blen, fp) == blen) {
                size_t off = 0;
                uint32_t pic_type = be32(blk + off); off += 4;
                uint32_t mime_len = be32(blk + off); off += 4;
                if (off + mime_len + 4 <= blen) {
                    off += mime_len;
                    uint32_t desc_len = be32(blk + off); off += 4;
                    if (off + desc_len + 20 <= blen) {
                        off += desc_len + 16; /* skip w, h, depth, indexed colors */
                        uint32_t data_len = be32(blk + off); off += 4;
                        if (data_len >= 16 && data_len <= ART_MAX_RAW_BYTES &&
                            off + data_len <= blen) {
                            int is_front = (pic_type == 3);
                            if (!best || (is_front && !best_is_front)) {
                                uint8_t *copy = malloc(data_len);
                                if (copy) {
                                    memcpy(copy, blk + off, data_len);
                                    free(best);
                                    best = copy;
                                    best_len = data_len;
                                    best_is_front = is_front;
                                }
                            }
                        }
                    }
                }
            }
            free(blk);
            if (start >= 0)
                fseek(fp, start + (long)blen, SEEK_SET);
        } else {
            if (fseek(fp, (long)blen, SEEK_CUR) != 0)
                break;
        }
        if (is_last || best_is_front)
            break;
    }

    if (best) {
        *out_data = best;
        *out_len = best_len;
        return true;
    }
    return false;
}

static size_t skip_encoded_str(const uint8_t *buf, size_t len, size_t off, uint8_t enc)
{
    if (enc == 1 || enc == 2) {
        while (off + 1 < len) {
            if (buf[off] == 0 && buf[off + 1] == 0)
                return off + 2;
            off += 2;
        }
        return len;
    }
    while (off < len) {
        if (buf[off] == 0)
            return off + 1;
        ++off;
    }
    return len;
}

static bool extract_id3_apic(FILE *fp, uint8_t **out_data, size_t *out_len)
{
    uint8_t hdr[10];
    if (fread(hdr, 1, 10, fp) != 10 || memcmp(hdr, "ID3", 3) != 0)
        return false;

    uint8_t ver = hdr[3];
    uint8_t flags = hdr[5];
    uint32_t tag_size = synchsafe32(hdr + 6);
    if (tag_size < 10 || tag_size > 16U * 1024U * 1024U)
        return false;

    long pos = 10;
    long end = 10 + (long)tag_size;
    if (flags & 0x40) { /* extended header */
        uint8_t eh[4];
        if (fread(eh, 1, 4, fp) != 4)
            return false;
        uint32_t ehs = (ver == 4) ? synchsafe32(eh) : be32(eh);
        pos += (ver == 4) ? (long)ehs : (long)(4 + ehs);
        if (pos >= end)
            return false;
        fseek(fp, pos, SEEK_SET);
    }

    uint8_t *best = NULL;
    size_t best_len = 0;
    int best_is_front = 0;

    while (pos < end) {
        fseek(fp, pos, SEEK_SET);
        size_t fhdr_sz = (ver == 2) ? 6 : 10;
        if (pos + (long)fhdr_sz > end)
            break;
        uint8_t fh[10];
        if (fread(fh, 1, fhdr_sz, fp) != fhdr_sz)
            break;
        if (fh[0] == 0)
            break;

        uint32_t fsize = 0;
        bool is_apic = false;
        if (ver == 2) {
            fsize = be24(fh + 3);
            is_apic = (memcmp(fh, "PIC", 3) == 0);
        } else if (ver == 3) {
            fsize = be32(fh + 4);
            is_apic = (memcmp(fh, "APIC", 4) == 0);
        } else {
            fsize = synchsafe32(fh + 4);
            is_apic = (memcmp(fh, "APIC", 4) == 0);
        }
        if (fsize == 0 || pos + (long)fhdr_sz + (long)fsize > end)
            break;

        if (is_apic && fsize >= 8 && fsize <= ART_MAX_RAW_BYTES) {
            uint8_t *fb = malloc(fsize);
            if (fb && fread(fb, 1, fsize, fp) == fsize) {
                size_t off = 0;
                uint8_t enc = fb[off++];
                if (ver == 2) {
                    if (off + 3 <= fsize) off += 3; /* image format */
                } else {
                    off = skip_encoded_str(fb, fsize, off, 0); /* MIME is ASCII */
                }
                if (off + 1 < fsize) {
                    uint8_t pic_type = fb[off++];
                    off = skip_encoded_str(fb, fsize, off, enc);
                    if (off + 16 <= fsize) {
                        size_t dlen = fsize - off;
                        int is_front = (pic_type == 3);
                        if (!best || (is_front && !best_is_front)) {
                            uint8_t *copy = malloc(dlen);
                            if (copy) {
                                memcpy(copy, fb + off, dlen);
                                free(best);
                                best = copy;
                                best_len = dlen;
                                best_is_front = is_front;
                            }
                        }
                    }
                }
            }
            free(fb);
            if (best_is_front)
                break;
        }
        pos += (long)fhdr_sz + (long)fsize;
    }

    if (best) {
        *out_data = best;
        *out_len = best_len;
        return true;
    }
    return false;
}

static bool read_folder_cover(const char *abs_audio_path, uint8_t **out_data, size_t *out_len)
{
    static const char *const cands[] = {
        "cover.jpg", "cover.jpeg", "cover.png", "folder.jpg", "folder.png"
    };
    const char *slash = strrchr(abs_audio_path, '/');
    if (!slash || slash == abs_audio_path)
        return false;

    size_t dlen = (size_t)(slash - abs_audio_path);
    char dir_path[SPOTIPLAY_MAX_PATH * 2];
    if (dlen >= sizeof(dir_path))
        return false;
    memcpy(dir_path, abs_audio_path, dlen);
    dir_path[dlen] = '\0';

    DIR *d = opendir(dir_path);
    if (!d)
        return false;

    char matched[SPOTIPLAY_MAX_PATH * 2] = { 0 };
    int best_rank = 999;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.')
            continue;
        for (int i = 0; i < (int)(sizeof(cands) / sizeof(cands[0])); ++i) {
            if (i < best_rank && strcasecmp(ent->d_name, cands[i]) == 0) {
                if (snprintf(matched, sizeof(matched), "%s/%s", dir_path, ent->d_name) <
                    (int)sizeof(matched)) {
                    best_rank = i;
                }
            }
        }
    }
    closedir(d);

    if (!matched[0])
        return false;
    size_t len = 0;
    char *buf = read_entire_file(matched, ART_MAX_RAW_BYTES, &len);
    if (!buf || len < 16) {
        free(buf);
        return false;
    }
    *out_data = (uint8_t *)buf;
    *out_len = len;
    return true;
}

static bool extract_cover_bytes(const char *abs_path, uint8_t **out_data, size_t *out_len)
{
    FILE *fp = fopen(abs_path, "rb");
    if (fp) {
        bool ok = false;
        const char *dot = strrchr(abs_path, '.');
        if (dot && strcasecmp(dot, ".flac") == 0)
            ok = extract_flac_picture(fp, out_data, out_len);
        else if (dot && strcasecmp(dot, ".mp3") == 0)
            ok = extract_id3_apic(fp, out_data, out_len);
        fclose(fp);
        if (ok)
            return true;
    }
    return read_folder_cover(abs_path, out_data, out_len);
}

/* ---- JPEG / PNG decoders (using LVGL's built-in tjpgd & lodepng) ---- */

typedef struct {
    const uint8_t *src;
    size_t size;
    size_t pos;
    uint8_t *rgb;
    uint32_t out_w;
    uint32_t out_h;
} jd_ctx;

static size_t jd_input_cb(JDEC *jd, uint8_t *buf, size_t n)
{
    jd_ctx *c = (jd_ctx *)jd->device;
    if (c->pos >= c->size)
        return 0;
    size_t avail = c->size - c->pos;
    if (n > avail) n = avail;
    if (buf)
        memcpy(buf, c->src + c->pos, n);
    c->pos += n;
    return n;
}

static int jd_output_cb(JDEC *jd, void *bitmap, JRECT *rect)
{
    jd_ctx *c = (jd_ctx *)jd->device;
    const uint8_t *src = (const uint8_t *)bitmap;
    uint32_t rw = (uint32_t)(rect->right - rect->left + 1);
    for (uint32_t y = rect->top; y <= rect->bottom; ++y) {
        if (y >= c->out_h) {
            src += rw * 3U;
            continue;
        }
        uint8_t *dst = c->rgb + ((size_t)y * c->out_w + rect->left) * 3U;
        uint32_t copy_w = rw;
        if (rect->left + copy_w > c->out_w)
            copy_w = c->out_w - rect->left;
        memcpy(dst, src, copy_w * 3U);
        src += rw * 3U;
    }
    return 1;
}

static bool decode_jpeg_rgb(const uint8_t *data, size_t len,
                            uint8_t **out_rgb, uint32_t *out_w, uint32_t *out_h)
{
    void *pool = malloc(ART_JD_POOL_SIZE);
    if (!pool)
        return false;

    jd_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.src = data;
    ctx.size = len;

    JDEC jd;
    JRESULT res = jd_prepare(&jd, jd_input_cb, pool, ART_JD_POOL_SIZE, &ctx);
    if (res != JDR_OK || jd.width == 0 || jd.height == 0) {
        free(pool);
        return false;
    }

    uint8_t scale = 0;
    while (scale < 3 && ((jd.width >> scale) > 720 || (jd.height >> scale) > 720))
        ++scale;

    ctx.out_w = (uint32_t)(jd.width >> scale);
    ctx.out_h = (uint32_t)(jd.height >> scale);
    if (ctx.out_w == 0 || ctx.out_h == 0 ||
        ctx.out_w > ART_MAX_DECODE_DIM || ctx.out_h > ART_MAX_DECODE_DIM) {
        free(pool);
        return false;
    }

    ctx.rgb = malloc((size_t)ctx.out_w * ctx.out_h * 3U);
    if (!ctx.rgb) {
        free(pool);
        return false;
    }

    res = jd_decomp(&jd, jd_output_cb, scale);
    free(pool);
    if (res != JDR_OK) {
        free(ctx.rgb);
        return false;
    }

    *out_rgb = ctx.rgb;
    *out_w = ctx.out_w;
    *out_h = ctx.out_h;
    return true;
}

static bool decode_png_rgb(const uint8_t *data, size_t len,
                           uint8_t **out_rgb, uint32_t *out_w, uint32_t *out_h)
{
    unsigned char *rgba = NULL;
    unsigned w = 0, h = 0;
    if (lodepng_decode32(&rgba, &w, &h, data, len) != 0 || !rgba ||
        w == 0 || h == 0 || w > ART_MAX_DECODE_DIM || h > ART_MAX_DECODE_DIM) {
        free(rgba);
        return false;
    }
    size_t npx = (size_t)w * h;
    uint8_t *rgb = malloc(npx * 3U);
    if (!rgb) {
        free(rgba);
        return false;
    }
    for (size_t i = 0; i < npx; ++i) {
        uint8_t a = rgba[i * 4 + 3];
        rgb[i * 3 + 0] = (uint8_t)(((unsigned)rgba[i * 4 + 0] * a) / 255U);
        rgb[i * 3 + 1] = (uint8_t)(((unsigned)rgba[i * 4 + 1] * a) / 255U);
        rgb[i * 3 + 2] = (uint8_t)(((unsigned)rgba[i * 4 + 2] * a) / 255U);
    }
    free(rgba);
    *out_rgb = rgb;
    *out_w = w;
    *out_h = h;
    return true;
}

static bool decode_image_rgb(const uint8_t *data, size_t len,
                             uint8_t **out_rgb, uint32_t *out_w, uint32_t *out_h)
{
    if (len >= 8 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G')
        return decode_png_rgb(data, len, out_rgb, out_w, out_h);
    if (len >= 3 && data[0] == 0xFF && data[1] == 0xD8)
        return decode_jpeg_rgb(data, len, out_rgb, out_w, out_h);
    return false;
}

/* ---- Resize, mask, accent, and SPIM writer ---- */

static void fit_square_rgb(const uint8_t *src, uint32_t sw, uint32_t sh,
                           uint8_t *dst, uint32_t ds)
{
    uint32_t side = sw < sh ? sw : sh;
    float x0 = (float)(sw - side) * 0.5f;
    float y0 = (float)(sh - side) * 0.5f;
    float step = (float)side / (float)ds;

    for (uint32_t y = 0; y < ds; ++y) {
        float fy = y0 + ((float)y + 0.5f) * step - 0.5f;
        if (fy < 0.0f) fy = 0.0f;
        if (fy > (float)(sh - 1)) fy = (float)(sh - 1);
        uint32_t iy0 = (uint32_t)fy;
        uint32_t iy1 = iy0 + 1 < sh ? iy0 + 1 : iy0;
        float wy = fy - (float)iy0;

        for (uint32_t x = 0; x < ds; ++x) {
            float fx = x0 + ((float)x + 0.5f) * step - 0.5f;
            if (fx < 0.0f) fx = 0.0f;
            if (fx > (float)(sw - 1)) fx = (float)(sw - 1);
            uint32_t ix0 = (uint32_t)fx;
            uint32_t ix1 = ix0 + 1 < sw ? ix0 + 1 : ix0;
            float wx = fx - (float)ix0;

            const uint8_t *p00 = src + ((size_t)iy0 * sw + ix0) * 3U;
            const uint8_t *p10 = src + ((size_t)iy0 * sw + ix1) * 3U;
            const uint8_t *p01 = src + ((size_t)iy1 * sw + ix0) * 3U;
            const uint8_t *p11 = src + ((size_t)iy1 * sw + ix1) * 3U;
            uint8_t *o = dst + ((size_t)y * ds + x) * 3U;
            for (int c = 0; c < 3; ++c) {
                float top = (float)p00[c] + ((float)p10[c] - (float)p00[c]) * wx;
                float bot = (float)p01[c] + ((float)p11[c] - (float)p01[c]) * wx;
                float v = top + (bot - top) * wy;
                if (v < 0.0f) v = 0.0f;
                if (v > 255.0f) v = 255.0f;
                o[c] = (uint8_t)(v + 0.5f);
            }
        }
    }
}

static bool write_spim(const char *path, uint16_t size, uint16_t cf, uint16_t flags,
                       const uint8_t *bgra)
{
    size_t px_bytes = (size_t)size * size * 4U;
    size_t total = sizeof(spim_header) + px_bytes;
    uint8_t *buf = malloc(total);
    if (!buf)
        return false;

    spim_header hdr;
    memcpy(hdr.magic, SPOTIPLAY_SPIM_MAGIC, 4);
    hdr.width = size;
    hdr.height = size;
    hdr.cf = cf;
    hdr.flags = flags;
    memcpy(buf, &hdr, sizeof(hdr));
    memcpy(buf + sizeof(hdr), bgra, px_bytes);

    int rc = atomic_write_file(path, buf, total);
    free(buf);
    return rc == 0;
}

static bool bake_circle_spim(const uint8_t *sq_rgb, uint32_t sq_sz, uint16_t out_sz,
                             uint16_t cf, const char *path)
{
    uint8_t *resized = (sq_sz == out_sz) ? (uint8_t *)sq_rgb : malloc((size_t)out_sz * out_sz * 3U);
    if (!resized)
        return false;
    if (sq_sz != out_sz)
        fit_square_rgb(sq_rgb, sq_sz, sq_sz, resized, out_sz);

    uint8_t *bgra = malloc((size_t)out_sz * out_sz * 4U);
    if (!bgra) {
        if (resized != sq_rgb) free(resized);
        return false;
    }

    float c = (float)(out_sz - 1) * 0.5f;
    float outer_r = (float)out_sz * 0.5f - 0.5f;
    for (uint16_t y = 0; y < out_sz; ++y) {
        float dy = (float)y - c;
        for (uint16_t x = 0; x < out_sz; ++x) {
            float dx = (float)x - c;
            float d = sqrtf(dx * dx + dy * dy);
            float alpha = outer_r + 0.7f - d;
            if (alpha < 0.0f) alpha = 0.0f;
            if (alpha > 1.0f) alpha = 1.0f;

            const uint8_t *s = resized + ((size_t)y * out_sz + x) * 3U;
            uint8_t *o = bgra + ((size_t)y * out_sz + x) * 4U;
            if (cf == SPOTIPLAY_SPIM_CF_TRUE_COLOR) {
                o[0] = (uint8_t)((float)s[2] * alpha + 0.5f);
                o[1] = (uint8_t)((float)s[1] * alpha + 0.5f);
                o[2] = (uint8_t)((float)s[0] * alpha + 0.5f);
                o[3] = 0xFF;
            } else {
                o[0] = s[2];
                o[1] = s[1];
                o[2] = s[0];
                o[3] = (uint8_t)(alpha * 255.0f + 0.5f);
            }
        }
    }

    bool ok = write_spim(path, out_sz, cf, 0, bgra);
    free(bgra);
    if (resized != sq_rgb)
        free(resized);
    return ok;
}

static bool bake_dimmed_bg_spim(const uint8_t *sq360, const char *path)
{
    const uint16_t size = 360;
    uint8_t *bgra = malloc((size_t)size * size * 4U);
    if (!bgra)
        return false;

    float cx = (float)(size - 1) * 0.5f;
    float max_r = (float)size * 0.50f;
    for (uint16_t y = 0; y < size; ++y) {
        float yf = (float)y / (float)(size - 1);
        float band = 0.0f;
        if (yf >= 0.22f && yf <= 0.90f) {
            float t = (yf - 0.56f) / 0.34f;
            float b = 1.0f - t * t;
            if (b > 0.0f) band = b * 0.26f;
        }
        float dy = (float)y - cx;
        for (uint16_t x = 0; x < size; ++x) {
            float dx = (float)x - cx;
            float dist = sqrtf(dx * dx + dy * dy);
            float edge_t = (dist / max_r - 0.62f) / 0.38f;
            if (edge_t < 0.0f) edge_t = 0.0f;
            if (edge_t > 1.0f) edge_t = 1.0f;
            float keep = 1.0f - band - 0.42f * edge_t * edge_t;
            if (keep < 0.28f) keep = 0.28f;
            if (keep > 1.0f) keep = 1.0f;

            const uint8_t *s = sq360 + ((size_t)y * size + x) * 3U;
            uint8_t *o = bgra + ((size_t)y * size + x) * 4U;
            /* Match prepare.py: dimmed 0.38 + smooth dark scrim toward (8, 9, 12). */
            float r = (float)s[0] * 0.38f * keep + 8.0f * (1.0f - keep);
            float g = (float)s[1] * 0.38f * keep + 9.0f * (1.0f - keep);
            float b = (float)s[2] * 0.38f * keep + 12.0f * (1.0f - keep);
            o[0] = (uint8_t)(b < 255.0f ? b : 255.0f);
            o[1] = (uint8_t)(g < 255.0f ? g : 255.0f);
            o[2] = (uint8_t)(r < 255.0f ? r : 255.0f);
            o[3] = 0xFF;
        }
    }

    bool ok = write_spim(path, size, SPOTIPLAY_SPIM_CF_TRUE_COLOR, ART_SPIM_BG_VER, bgra);
    free(bgra);
    return ok;
}

static uint32_t sample_accent(const uint8_t *sq360)
{
    uint64_t rsum = 0, gsum = 0, bsum = 0, cnt = 0;
    for (uint32_t y = 20; y < 340; y += 16) {
        for (uint32_t x = 20; x < 340; x += 16) {
            const uint8_t *p = sq360 + ((size_t)y * 360U + x) * 3U;
            int mx = p[0] > p[1] ? (p[0] > p[2] ? p[0] : p[2]) : (p[1] > p[2] ? p[1] : p[2]);
            int mn = p[0] < p[1] ? (p[0] < p[2] ? p[0] : p[2]) : (p[1] < p[2] ? p[1] : p[2]);
            if (mx >= 48 && (mx - mn) >= 40) {
                rsum += p[0];
                gsum += p[1];
                bsum += p[2];
                ++cnt;
            }
        }
    }
    if (cnt == 0)
        return SPOTIPLAY_DEFAULT_ACCENT;
    uint32_t r = (uint32_t)(rsum / cnt);
    uint32_t g = (uint32_t)(gsum / cnt);
    uint32_t b = (uint32_t)(bsum / cnt);
    return (r << 16) | (g << 8) | b;
}

static bool file_exists(const char *path, off_t min_bytes)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= min_bytes;
}

static void mkdir_p_one(const char *path)
{
    if (mkdir(path, 0755) != 0 && errno != EEXIST)
        (void)0;
}

bool art_baker_has_all(const char *data_dir, const char *cover_hash)
{
    if (!data_dir || !data_dir[0] || !cover_hash || !cover_hash[0])
        return false;
    char p[SPOTIPLAY_MAX_PATH + 96];
    static const char *const files[] = { "c56.spim", "c120.spim", "c360.spim", "bg360.spim" };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
        if (snprintf(p, sizeof(p), "%s/art/%s/%s", data_dir, cover_hash, files[i]) >= (int)sizeof(p))
            return false;
        if (!file_exists(p, 13))
            return false;
    }
    return true;
}

static void hash_bytes_hex16(const uint8_t *data, size_t len, char out[17])
{
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint64_t)data[i];
        h *= 0x100000001B3ULL;
    }
    snprintf(out, 17, "%016llx", (unsigned long long)h);
}

bool art_baker_ensure_for_track(const char *abs_audio_path, const char *data_dir,
                                char out_cover_hash[17], uint32_t *out_accent_rgb,
                                bool *out_newly_baked)
{
    if (out_newly_baked) *out_newly_baked = false;
    if (!abs_audio_path || !abs_audio_path[0] || !data_dir || !data_dir[0])
        return false;

    uint8_t *raw = NULL;
    size_t raw_len = 0;
    if (!extract_cover_bytes(abs_audio_path, &raw, &raw_len))
        return false;

    char hash[17];
    hash_bytes_hex16(raw, raw_len, hash);
    if (out_cover_hash)
        memcpy(out_cover_hash, hash, 17);

    char art_dir[SPOTIPLAY_MAX_PATH + 32];
    char cov_dir[SPOTIPLAY_MAX_PATH + 64];
    snprintf(art_dir, sizeof(art_dir), "%s/art", data_dir);
    snprintf(cov_dir, sizeof(cov_dir), "%s/%s", art_dir, hash);
    mkdir_p_one(data_dir);
    mkdir_p_one(art_dir);
    mkdir_p_one(cov_dir);

    char p56[SPOTIPLAY_MAX_PATH + 96];
    char p120[SPOTIPLAY_MAX_PATH + 96];
    char p360[SPOTIPLAY_MAX_PATH + 96];
    char pbg[SPOTIPLAY_MAX_PATH + 96];
    char pacc[SPOTIPLAY_MAX_PATH + 96];
    snprintf(p56,  sizeof(p56),  "%s/c56.spim",   cov_dir);
    snprintf(p120, sizeof(p120), "%s/c120.spim",  cov_dir);
    snprintf(p360, sizeof(p360), "%s/c360.spim",  cov_dir);
    snprintf(pbg,  sizeof(pbg),  "%s/bg360.spim", cov_dir);
    snprintf(pacc, sizeof(pacc), "%s/accent.txt", cov_dir);

    bool have_56  = file_exists(p56, 13);
    bool have_120 = file_exists(p120, 13);
    bool have_360 = file_exists(p360, 13);
    bool have_bg  = file_exists(pbg, 13);
    bool have_acc = file_exists(pacc, 6);
    if (have_56 && have_120 && have_360 && have_bg && have_acc) {
        free(raw);
        if (out_accent_rgb)
            *out_accent_rgb = SPOTIPLAY_DEFAULT_ACCENT;
        return true;
    }

    uint8_t *rgb = NULL;
    uint32_t w = 0, h = 0;
    bool decoded = decode_image_rgb(raw, raw_len, &rgb, &w, &h);
    free(raw);
    if (!decoded)
        return false;

    uint8_t *sq360 = malloc(360U * 360U * 3U);
    if (!sq360) {
        free(rgb);
        return false;
    }
    fit_square_rgb(rgb, w, h, sq360, 360);
    free(rgb);

    uint32_t accent = sample_accent(sq360);
    bool ok = true;
    if (!have_56)  ok &= bake_circle_spim(sq360, 360, 56,  SPOTIPLAY_SPIM_CF_TRUE_COLOR_ALPHA, p56);
    if (!have_120) ok &= bake_circle_spim(sq360, 360, 120, SPOTIPLAY_SPIM_CF_TRUE_COLOR_ALPHA, p120);
    if (!have_360) ok &= bake_circle_spim(sq360, 360, 360, SPOTIPLAY_SPIM_CF_TRUE_COLOR,       p360);
    if (!have_bg)  ok &= bake_dimmed_bg_spim(sq360, pbg);
    if (!have_acc) {
        char abuf[16];
        int al = snprintf(abuf, sizeof(abuf), "%06X\n", (unsigned int)(accent & 0xFFFFFFU));
        if (al > 0) (void)atomic_write_file(pacc, abuf, (size_t)al);
    }
    free(sq360);

    if (out_accent_rgb)
        *out_accent_rgb = accent;
    if (ok && out_newly_baked)
        *out_newly_baked = true;
    return ok;
}
