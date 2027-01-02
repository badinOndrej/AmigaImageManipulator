/*
 * aim_ham.c — Classic Amiga OCS/ECS/AGA Planar IFF-ILBM Exporters:
 *   - HAM6 (6 planes, 16-color base palette, 4-bit channels, CAMG=0x0800)
 *   - HAM8 (8 planes, 64-color base palette, 6-bit channels, CAMG=0x0800)
 *   - EHB  (6 planes, 32 base + 32 half-bright colors, CAMG=0x0080)
 *
 * Pure integer C99 (zero FPU opcodes, heap-allocated scratch buffers only),
 * featuring 15-bit median-cut palette quantization, perceptual RGB matching,
 * Floyd-Steinberg dithering, and PackBits/ByteRun1 planar compression.
 */

#include "aim_io.h"
#include "aim_transform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct ColorEntry {
    uint8_t r, g, b;
    uint32_t count;
} ColorEntry;

typedef struct ColorBox {
    int32_t start;
    int32_t count;
    uint8_t rmin, rmax;
    uint8_t gmin, gmax;
    uint8_t bmin, bmax;
    uint64_t weight;
} ColorBox;

static void write_be16(FILE *fp, uint16_t v) {
    uint8_t b[2] = { (uint8_t)(v >> 8), (uint8_t)(v & 0xFF) };
    fwrite(b, 1, 2, fp);
}

static void write_be32(FILE *fp, uint32_t v) {
    uint8_t b[4] = {
        (uint8_t)(v >> 24), (uint8_t)((v >> 16) & 0xFF),
        (uint8_t)((v >> 8) & 0xFF), (uint8_t)(v & 0xFF)
    };
    fwrite(b, 1, 4, fp);
}

static size_t byterun1_pack(const uint8_t *src, size_t len, uint8_t *dst) {
    size_t i = 0, o = 0;
    while (i < len) {
        size_t run = 1;
        while (i + run < len && run < 128 && src[i + run] == src[i]) run++;
        if (run >= 3) {
            dst[o++] = (uint8_t)(257U - run);
            dst[o++] = src[i];
            i += run;
        } else {
            size_t lit_start = i;
            size_t lit = 0;
            while (i < len && lit < 128) {
                if (i + 2 < len && src[i] == src[i + 1] && src[i] == src[i + 2]) break;
                i++;
                lit++;
            }
            if (lit == 0) { lit = 1; i++; }
            dst[o++] = (uint8_t)(lit - 1U);
            memcpy(dst + o, src + lit_start, lit);
            o += lit;
        }
    }
    return o;
}

static void box_update_bounds(ColorBox *box, const ColorEntry *entries) {
    uint8_t r0 = 255, r1 = 0, g0 = 255, g1 = 0, b0 = 255, b1 = 0;
    uint64_t w = 0;
    for (int32_t i = 0; i < box->count; i++) {
        const ColorEntry *e = &entries[box->start + i];
        if (e->r < r0) r0 = e->r;
        if (e->r > r1) r1 = e->r;
        if (e->g < g0) g0 = e->g;
        if (e->g > g1) g1 = e->g;
        if (e->b < b0) b0 = e->b;
        if (e->b > b1) b1 = e->b;
        w += e->count;
    }
    box->rmin = r0; box->rmax = r1;
    box->gmin = g0; box->gmax = g1;
    box->bmin = b0; box->bmax = b1;
    box->weight = w;
}

static int g_sort_axis = 0;
static int cmp_color_axis(const void *a, const void *b) {
    const ColorEntry *ca = (const ColorEntry *)a;
    const ColorEntry *cb = (const ColorEntry *)b;
    if (g_sort_axis == 0) return (int)ca->r - (int)cb->r;
    if (g_sort_axis == 1) return (int)ca->g - (int)cb->g;
    return (int)ca->b - (int)cb->b;
}

/* Quantize image pixels into max_colors via weighted Median Cut (15-bit histogram).
 * If ehb_mode is true, slightly favors brighter colors so the half-bright bank covers dark tones. */
static int32_t median_cut_palette(const AimPixel *pixels, int32_t w, int32_t h,
                                  uint8_t pal[][3], int32_t max_colors,
                                  int32_t bit_depth, bool ehb_mode) {
    uint32_t *hist = (uint32_t *)calloc(32768, sizeof(uint32_t));
    if (!hist) return 0;

    int32_t n_pix = w * h;
    for (int32_t i = 0; i < n_pix; i++) {
        uint8_t r = pixels[i].r, g = pixels[i].g, b = pixels[i].b;
        /* In EHB mode, fold dark pixels (<128 across all channels) up by 2x
         * so their bright base color gets chosen (and >> 1 automatically recovers them!) */
        if (ehb_mode && r < 128 && g < 128 && b < 128 && (r | g | b) > 12) {
            r = (uint8_t)(r << 1);
            g = (uint8_t)(g << 1);
            b = (uint8_t)(b << 1);
        }
        uint32_t idx = (((uint32_t)r >> 3) << 10) | (((uint32_t)g >> 3) << 5) | ((uint32_t)b >> 3);
        hist[idx]++;
    }

    int32_t n_unique = 0;
    for (int32_t i = 0; i < 32768; i++) {
        if (hist[i] > 0) n_unique++;
    }
    if (n_unique == 0) {
        free(hist);
        memset(pal, 0, (size_t)max_colors * 3U);
        return 1;
    }

    ColorEntry *entries = (ColorEntry *)malloc((size_t)n_unique * sizeof(ColorEntry));
    ColorBox *boxes = (ColorBox *)calloc((size_t)max_colors, sizeof(ColorBox));
    if (!entries || !boxes) {
        free(hist); free(entries); free(boxes);
        return 0;
    }

    int32_t ei = 0;
    for (int32_t i = 0; i < 32768; i++) {
        if (hist[i] > 0) {
            uint8_t r5 = (uint8_t)((i >> 10) & 31);
            uint8_t g5 = (uint8_t)((i >> 5) & 31);
            uint8_t b5 = (uint8_t)(i & 31);
            entries[ei].r = (uint8_t)((r5 << 3) | (r5 >> 2));
            entries[ei].g = (uint8_t)((g5 << 3) | (g5 >> 2));
            entries[ei].b = (uint8_t)((b5 << 3) | (b5 >> 2));
            entries[ei].count = hist[i];
            ei++;
        }
    }
    free(hist);

    int32_t box_cnt = 1;
    boxes[0].start = 0;
    boxes[0].count = n_unique;
    box_update_bounds(&boxes[0], entries);

    while (box_cnt < max_colors) {
        int32_t best = -1;
        uint64_t best_score = 0;
        for (int32_t i = 0; i < box_cnt; i++) {
            if (boxes[i].count < 2) continue;
            int32_t dr = (int32_t)boxes[i].rmax - (int32_t)boxes[i].rmin;
            int32_t dg = (int32_t)boxes[i].gmax - (int32_t)boxes[i].gmin;
            int32_t db = (int32_t)boxes[i].bmax - (int32_t)boxes[i].bmin;
            int32_t span = dr * 2;
            if (dg * 4 > span) span = dg * 4;
            if (db > span) span = db;
            uint64_t score = (uint64_t)(span + 1) * boxes[i].weight;
            if (score > best_score) {
                best_score = score;
                best = i;
            }
        }
        if (best < 0) break;

        ColorBox *b = &boxes[best];
        int32_t dr = (int32_t)b->rmax - (int32_t)b->rmin;
        int32_t dg = (int32_t)b->gmax - (int32_t)b->gmin;
        int32_t db = (int32_t)b->bmax - (int32_t)b->bmin;
        if (dg * 2 >= dr && dg * 2 >= db) g_sort_axis = 1;
        else if (dr >= db)                g_sort_axis = 0;
        else                              g_sort_axis = 2;

        qsort(&entries[b->start], (size_t)b->count, sizeof(ColorEntry), cmp_color_axis);

        uint64_t half_w = b->weight / 2ULL;
        uint64_t acc = 0;
        int32_t split = 1;
        for (int32_t k = 0; k < b->count - 1; k++) {
            acc += entries[b->start + k].count;
            split = k + 1;
            if (acc >= half_w) break;
        }

        ColorBox *nb = &boxes[box_cnt++];
        nb->start = b->start + split;
        nb->count = b->count - split;
        b->count = split;
        box_update_bounds(b, entries);
        box_update_bounds(nb, entries);
    }

    for (int32_t i = 0; i < box_cnt; i++) {
        uint64_t sr = 0, sg = 0, sb = 0, sw = 0;
        for (int32_t k = 0; k < boxes[i].count; k++) {
            const ColorEntry *e = &entries[boxes[i].start + k];
            sr += (uint64_t)e->r * e->count;
            sg += (uint64_t)e->g * e->count;
            sb += (uint64_t)e->b * e->count;
            sw += e->count;
        }
        uint8_t r = sw ? (uint8_t)(sr / sw) : 0;
        uint8_t g = sw ? (uint8_t)(sg / sw) : 0;
        uint8_t b = sw ? (uint8_t)(sb / sw) : 0;
        if (bit_depth == 4) {
            /* Snap to authentic OCS/ECS 12-bit 4-bit-per-channel color */
            uint8_t r4 = (uint8_t)((r + 8) / 17); if (r4 > 15) r4 = 15;
            uint8_t g4 = (uint8_t)((g + 8) / 17); if (g4 > 15) g4 = 15;
            uint8_t b4 = (uint8_t)((b + 8) / 17); if (b4 > 15) b4 = 15;
            r = (uint8_t)((r4 << 4) | r4);
            g = (uint8_t)((g4 << 4) | g4);
            b = (uint8_t)((b4 << 4) | b4);
        } else if (bit_depth == 6) {
            /* Snap to AGA HAM8 6-bit channel precision */
            uint8_t r6 = r >> 2, g6 = g >> 2, b6 = b >> 2;
            r = (uint8_t)((r6 << 2) | (r6 >> 4));
            g = (uint8_t)((g6 << 2) | (g6 >> 4));
            b = (uint8_t)((b6 << 2) | (b6 >> 4));
        }
        pal[i][0] = r; pal[i][1] = g; pal[i][2] = b;
    }
    /* Ensure color 0 is dark/black if we have spare room (nice Amiga border color) */
    for (int32_t i = box_cnt; i < max_colors; i++) {
        pal[i][0] = 0; pal[i][1] = 0; pal[i][2] = 0;
    }

    free(entries);
    free(boxes);
    return max_colors;
}

static inline uint32_t color_dist(int32_t r0, int32_t g0, int32_t b0,
                                  int32_t r1, int32_t g1, int32_t b1) {
    int32_t dr = r0 - r1, dg = g0 - g1, db = b0 - b1;
    return (uint32_t)(2 * dr * dr + 4 * dg * dg + db * db);
}

static AimError write_planar_ilbm(const char *path, int32_t w, int32_t h,
                                  uint8_t nplanes, uint32_t camg,
                                  const uint8_t pal[][3], int32_t cmap_colors,
                                  const uint8_t *codes) {
    uint32_t row_bytes = (((uint32_t)w + 15U) / 16U) * 2U;
    size_t max_packed = (size_t)h * (size_t)nplanes * (row_bytes + row_bytes / 64U + 8U);
    uint8_t *plane  = (uint8_t *)malloc(row_bytes);
    uint8_t *packed = (uint8_t *)malloc(max_packed);
    if (!plane || !packed) { free(plane); free(packed); return AIM_ERR_NOMEM; }

    size_t body_size = 0;
    for (int32_t y = 0; y < h; y++) {
        const uint8_t *row = codes + (size_t)y * (size_t)w;
        for (uint8_t p = 0; p < nplanes; p++) {
            memset(plane, 0, row_bytes);
            uint8_t mask = (uint8_t)(1U << p);
            for (int32_t x = 0; x < w; x++) {
                if (row[x] & mask) plane[x >> 3] |= (uint8_t)(0x80U >> (x & 7));
            }
            body_size += byterun1_pack(plane, row_bytes, packed + body_size);
        }
    }
    free(plane);

    uint32_t cmap_size = (uint32_t)(cmap_colors * 3);
    uint32_t cmap_pad  = cmap_size & 1U;
    uint32_t body_pad  = (uint32_t)(body_size & 1U);
    uint32_t form_size = 4U + (8U + 20U) + (8U + cmap_size + cmap_pad) +
                         (8U + 4U) + (8U + (uint32_t)body_size + body_pad);

    FILE *fp = fopen(path, "wb");
    if (!fp) { free(packed); return AIM_ERR_IO; }

    fwrite("FORM", 1, 4, fp);
    write_be32(fp, form_size);
    fwrite("ILBM", 1, 4, fp);

    /* BMHD */
    fwrite("BMHD", 1, 4, fp);
    write_be32(fp, 20);
    write_be16(fp, (uint16_t)w);
    write_be16(fp, (uint16_t)h);
    write_be16(fp, 0); write_be16(fp, 0);
    fputc(nplanes, fp);
    fputc(0, fp); /* masking = none */
    fputc(1, fp); /* compression = ByteRun1 */
    fputc(0, fp);
    write_be16(fp, 0);
    fputc(1, fp); fputc(1, fp);
    write_be16(fp, (uint16_t)w);
    write_be16(fp, (uint16_t)h);

    /* CMAP */
    fwrite("CMAP", 1, 4, fp);
    write_be32(fp, cmap_size);
    for (int32_t i = 0; i < cmap_colors; i++) {
        fwrite(pal[i], 1, 3, fp);
    }
    if (cmap_pad) fputc(0, fp);

    /* CAMG (Amiga ViewMode flags: HAM=0x0800, EHB=0x0080, plus HIRES/LACE when large) */
    uint32_t vm = camg;
    if (w > 360) vm |= 0x8000U; /* HIRES */
    if (h > 280) vm |= 0x0004U; /* LACE */
    fwrite("CAMG", 1, 4, fp);
    write_be32(fp, 4);
    write_be32(fp, vm);

    /* BODY */
    fwrite("BODY", 1, 4, fp);
    write_be32(fp, (uint32_t)body_size);
    fwrite(packed, 1, body_size, fp);
    if (body_pad) fputc(0, fp);

    fclose(fp);
    free(packed);
    return AIM_OK;
}

static AimError save_ham_common(const char *path, const AimPixel *pixels,
                                int32_t w, int32_t h, bool ham8) {
    if (!path || !pixels || w <= 0 || h <= 0) return AIM_ERR_INVALID;
    int32_t n_pal = ham8 ? 64 : 16;
    int32_t bits  = ham8 ? 6 : 4;
    uint8_t nplanes = ham8 ? 8 : 6;
    uint8_t pal[64][3];

    if (median_cut_palette(pixels, w, h, pal, n_pal, bits, false) == 0) {
        return AIM_ERR_NOMEM;
    }

    uint8_t *codes = (uint8_t *)malloc((size_t)w * (size_t)h);
    int16_t *err_cur = (int16_t *)calloc((size_t)(w + 2) * 3U, sizeof(int16_t));
    int16_t *err_nxt = (int16_t *)calloc((size_t)(w + 2) * 3U, sizeof(int16_t));
    if (!codes || !err_cur || !err_nxt) {
        free(codes); free(err_cur); free(err_nxt);
        return AIM_ERR_NOMEM;
    }

    for (int32_t y = 0; y < h; y++) {
        memset(err_nxt, 0, (size_t)(w + 2) * 3U * sizeof(int16_t));
        /* Hardware HAM holds palette color 0 at the start of every scanline */
        int32_t hr = pal[0][0], hg = pal[0][1], hb = pal[0][2];
        const AimPixel *row = pixels + (size_t)y * (size_t)w;
        uint8_t *crow = codes + (size_t)y * (size_t)w;

        for (int32_t x = 0; x < w; x++) {
            int32_t ei = (x + 1) * 3;
            int32_t tr = (int32_t)row[x].r + err_cur[ei + 0];
            int32_t tg = (int32_t)row[x].g + err_cur[ei + 1];
            int32_t tb = (int32_t)row[x].b + err_cur[ei + 2];
            if (tr < 0) tr = 0; else if (tr > 255) tr = 255;
            if (tg < 0) tg = 0; else if (tg > 255) tg = 255;
            if (tb < 0) tb = 0; else if (tb > 255) tb = 255;

            /* Option 0: Set from base palette (00xxxxxx / 00xxxx) */
            uint32_t best_d = 0xFFFFFFFFU;
            uint8_t best_code = 0;
            int32_t br = hr, bg = hg, bb = hb;

            for (int32_t i = 0; i < n_pal; i++) {
                uint32_t d = color_dist(tr, tg, tb, pal[i][0], pal[i][1], pal[i][2]);
                if (d < best_d) {
                    best_d = d;
                    best_code = (uint8_t)i;
                    br = pal[i][0]; bg = pal[i][1]; bb = pal[i][2];
                }
            }

            /* Options 1, 2, 3: Hold-and-Modify B (01), R (10), G (11) */
            int32_t qv_b, qv_r, qv_g;
            uint8_t c_b, c_r, c_g;
            if (ham8) {
                uint8_t b6 = (uint8_t)(tb >> 2), r6 = (uint8_t)(tr >> 2), g6 = (uint8_t)(tg >> 2);
                qv_b = (int32_t)((b6 << 2) | (b6 >> 4));
                qv_r = (int32_t)((r6 << 2) | (r6 >> 4));
                qv_g = (int32_t)((g6 << 2) | (g6 >> 4));
                c_b = (uint8_t)(0x40U | b6);
                c_r = (uint8_t)(0x80U | r6);
                c_g = (uint8_t)(0xC0U | g6);
            } else {
                uint8_t b4 = (uint8_t)((tb + 8) / 17); if (b4 > 15) b4 = 15;
                uint8_t r4 = (uint8_t)((tr + 8) / 17); if (r4 > 15) r4 = 15;
                uint8_t g4 = (uint8_t)((tg + 8) / 17); if (g4 > 15) g4 = 15;
                qv_b = (int32_t)((b4 << 4) | b4);
                qv_r = (int32_t)((r4 << 4) | r4);
                qv_g = (int32_t)((g4 << 4) | g4);
                c_b = (uint8_t)(0x10U | b4);
                c_r = (uint8_t)(0x20U | r4);
                c_g = (uint8_t)(0x30U | g4);
            }

            uint32_t db = color_dist(tr, tg, tb, hr, hg, qv_b);
            if (db < best_d) { best_d = db; best_code = c_b; br = hr; bg = hg; bb = qv_b; }

            uint32_t dr = color_dist(tr, tg, tb, qv_r, hg, hb);
            if (dr < best_d) { best_d = dr; best_code = c_r; br = qv_r; bg = hg; bb = hb; }

            uint32_t dg = color_dist(tr, tg, tb, hr, qv_g, hb);
            if (dg < best_d) { best_d = dg; best_code = c_g; br = hr; bg = qv_g; bb = hb; }

            crow[x] = best_code;
            hr = br; hg = bg; hb = bb;

            /* Damped Floyd-Steinberg (50% strength to keep gradients smooth without HAM fringing) */
            int32_t er = (tr - br) / 2;
            int32_t eg = (tg - bg) / 2;
            int32_t eb = (tb - bb) / 2;
            err_cur[(x + 2) * 3 + 0] = (int16_t)(err_cur[(x + 2) * 3 + 0] + (er * 7) / 16);
            err_cur[(x + 2) * 3 + 1] = (int16_t)(err_cur[(x + 2) * 3 + 1] + (eg * 7) / 16);
            err_cur[(x + 2) * 3 + 2] = (int16_t)(err_cur[(x + 2) * 3 + 2] + (eb * 7) / 16);
            err_nxt[(x + 0) * 3 + 0] = (int16_t)(err_nxt[(x + 0) * 3 + 0] + (er * 3) / 16);
            err_nxt[(x + 0) * 3 + 1] = (int16_t)(err_nxt[(x + 0) * 3 + 1] + (eg * 3) / 16);
            err_nxt[(x + 0) * 3 + 2] = (int16_t)(err_nxt[(x + 0) * 3 + 2] + (eb * 3) / 16);
            err_nxt[(x + 1) * 3 + 0] = (int16_t)(err_nxt[(x + 1) * 3 + 0] + (er * 5) / 16);
            err_nxt[(x + 1) * 3 + 1] = (int16_t)(err_nxt[(x + 1) * 3 + 1] + (eg * 5) / 16);
            err_nxt[(x + 1) * 3 + 2] = (int16_t)(err_nxt[(x + 1) * 3 + 2] + (eb * 5) / 16);
            err_nxt[(x + 2) * 3 + 0] = (int16_t)(err_nxt[(x + 2) * 3 + 0] + er / 16);
            err_nxt[(x + 2) * 3 + 1] = (int16_t)(err_nxt[(x + 2) * 3 + 1] + eg / 16);
            err_nxt[(x + 2) * 3 + 2] = (int16_t)(err_nxt[(x + 2) * 3 + 2] + eb / 16);
        }
        int16_t *tmp = err_cur; err_cur = err_nxt; err_nxt = tmp;
    }

    free(err_cur);
    free(err_nxt);
    AimError res = write_planar_ilbm(path, w, h, nplanes, 0x0800U, pal, n_pal, codes);
    free(codes);
    return res;
}

AimError aim_save_ilbm_ham6(const char *path, const AimPixel *pixels, int32_t w, int32_t h) {
    return save_ham_common(path, pixels, w, h, false);
}

AimError aim_save_ilbm_ham8(const char *path, const AimPixel *pixels, int32_t w, int32_t h) {
    return save_ham_common(path, pixels, w, h, true);
}

AimError aim_save_ilbm_ehb(const char *path, const AimPixel *pixels, int32_t w, int32_t h) {
    if (!path || !pixels || w <= 0 || h <= 0) return AIM_ERR_INVALID;
    uint8_t pal[64][3];
    if (median_cut_palette(pixels, w, h, pal, 32, 4, true) == 0) {
        return AIM_ERR_NOMEM;
    }
    /* Indices 32..63 are exact OCS/ECS hardware Extra Half-Brite (>> 1) */
    for (int32_t i = 0; i < 32; i++) {
        pal[32 + i][0] = (uint8_t)(pal[i][0] >> 1);
        pal[32 + i][1] = (uint8_t)(pal[i][1] >> 1);
        pal[32 + i][2] = (uint8_t)(pal[i][2] >> 1);
    }

    uint8_t *codes = (uint8_t *)malloc((size_t)w * (size_t)h);
    int16_t *err_cur = (int16_t *)calloc((size_t)(w + 2) * 3U, sizeof(int16_t));
    int16_t *err_nxt = (int16_t *)calloc((size_t)(w + 2) * 3U, sizeof(int16_t));
    if (!codes || !err_cur || !err_nxt) {
        free(codes); free(err_cur); free(err_nxt);
        return AIM_ERR_NOMEM;
    }

    for (int32_t y = 0; y < h; y++) {
        memset(err_nxt, 0, (size_t)(w + 2) * 3U * sizeof(int16_t));
        const AimPixel *row = pixels + (size_t)y * (size_t)w;
        uint8_t *crow = codes + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            int32_t ei = (x + 1) * 3;
            int32_t tr = (int32_t)row[x].r + err_cur[ei + 0];
            int32_t tg = (int32_t)row[x].g + err_cur[ei + 1];
            int32_t tb = (int32_t)row[x].b + err_cur[ei + 2];
            if (tr < 0) tr = 0; else if (tr > 255) tr = 255;
            if (tg < 0) tg = 0; else if (tg > 255) tg = 255;
            if (tb < 0) tb = 0; else if (tb > 255) tb = 255;

            uint32_t best_d = 0xFFFFFFFFU;
            uint8_t best_i = 0;
            for (int32_t i = 0; i < 64; i++) {
                uint32_t d = color_dist(tr, tg, tb, pal[i][0], pal[i][1], pal[i][2]);
                if (d < best_d) { best_d = d; best_i = (uint8_t)i; }
            }
            crow[x] = best_i;

            int32_t er = tr - (int32_t)pal[best_i][0];
            int32_t eg = tg - (int32_t)pal[best_i][1];
            int32_t eb = tb - (int32_t)pal[best_i][2];
            err_cur[(x + 2) * 3 + 0] = (int16_t)(err_cur[(x + 2) * 3 + 0] + (er * 7) / 16);
            err_cur[(x + 2) * 3 + 1] = (int16_t)(err_cur[(x + 2) * 3 + 1] + (eg * 7) / 16);
            err_cur[(x + 2) * 3 + 2] = (int16_t)(err_cur[(x + 2) * 3 + 2] + (eb * 7) / 16);
            err_nxt[(x + 0) * 3 + 0] = (int16_t)(err_nxt[(x + 0) * 3 + 0] + (er * 3) / 16);
            err_nxt[(x + 0) * 3 + 1] = (int16_t)(err_nxt[(x + 0) * 3 + 1] + (eg * 3) / 16);
            err_nxt[(x + 0) * 3 + 2] = (int16_t)(err_nxt[(x + 0) * 3 + 2] + (eb * 3) / 16);
            err_nxt[(x + 1) * 3 + 0] = (int16_t)(err_nxt[(x + 1) * 3 + 0] + (er * 5) / 16);
            err_nxt[(x + 1) * 3 + 1] = (int16_t)(err_nxt[(x + 1) * 3 + 1] + (eg * 5) / 16);
            err_nxt[(x + 1) * 3 + 2] = (int16_t)(err_nxt[(x + 1) * 3 + 2] + (eb * 5) / 16);
            err_nxt[(x + 2) * 3 + 0] = (int16_t)(err_nxt[(x + 2) * 3 + 0] + er / 16);
            err_nxt[(x + 2) * 3 + 1] = (int16_t)(err_nxt[(x + 2) * 3 + 1] + eg / 16);
            err_nxt[(x + 2) * 3 + 2] = (int16_t)(err_nxt[(x + 2) * 3 + 2] + eb / 16);
        }
        int16_t *tmp = err_cur; err_cur = err_nxt; err_nxt = tmp;
    }

    free(err_cur);
    free(err_nxt);
    AimError res = write_planar_ilbm(path, w, h, 6, 0x0080U, pal, 32, codes);
    free(codes);
    return res;
}

/* =========================================================================
 * Module 3: Live Indexed / AGA / OCS / HAM / EHB Soft-Proofing Cache
 * ========================================================================= */

const char *aim_softproof_mode_name(AimSoftProofMode mode) {
    switch (mode) {
        case AIM_PROOF_OFF:    return "Off";
        case AIM_PROOF_AGA256: return "AGA256";
        case AIM_PROOF_OCS32:  return "OCS32";
        case AIM_PROOF_HAM8:   return "HAM8";
        case AIM_PROOF_HAM6:   return "HAM6";
        case AIM_PROOF_EHB:    return "EHB";
        default:               return "Off";
    }
}

void aim_softproof_init(AimSoftProofCache *sp) {
    if (!sp) return;
    memset(sp, 0, sizeof(*sp));
    sp->mode = AIM_PROOF_OFF;
}

void aim_softproof_free(AimSoftProofCache *sp) {
    if (!sp) return;
    free(sp->rgb555_lut);
    sp->rgb555_lut = NULL;
    sp->valid = false;
    sp->mode = AIM_PROOF_OFF;
}

static void softproof_build_rgb555_lut(AimSoftProofCache *sp) {
    if (!sp || sp->pal_count <= 0) return;
    if (!sp->rgb555_lut) {
        sp->rgb555_lut = (uint8_t *)malloc(32768U);
        if (!sp->rgb555_lut) return;
    }
    int32_t nc = sp->pal_count;
    for (int32_t r5 = 0; r5 < 32; r5++) {
        int32_t r = (r5 << 3) | (r5 >> 2);
        for (int32_t g5 = 0; g5 < 32; g5++) {
            int32_t g = (g5 << 3) | (g5 >> 2);
            int32_t base_idx = (r5 << 10) | (g5 << 5);
            for (int32_t b5 = 0; b5 < 32; b5++) {
                int32_t b = (b5 << 3) | (b5 >> 2);
                uint32_t best_d = 0xFFFFFFFFU;
                uint8_t best_i = 0;
                for (int32_t i = 0; i < nc; i++) {
                    uint32_t d = color_dist(r, g, b, sp->pal[i][0], sp->pal[i][1], sp->pal[i][2]);
                    if (d < best_d) {
                        best_d = d;
                        best_i = (uint8_t)i;
                        if (d == 0U) break;
                    }
                }
                sp->rgb555_lut[base_idx | b5] = best_i;
            }
        }
    }
}

bool aim_softproof_rebuild(AimSoftProofCache *sp, AimSoftProofMode mode,
                           const AimPixel *pixels, int32_t w, int32_t h) {
    if (!sp) return false;
    sp->mode = mode;
    sp->valid = false;
    if (mode == AIM_PROOF_OFF || !pixels || w <= 0 || h <= 0) return true;

    if (mode == AIM_PROOF_AGA256) {
        AimPalette ap;
        aim_palette_init(&ap, 256);
        aim_palette_quantize(pixels, w, h, 256, false, &ap);
        sp->pal_count = ap.count > 0 ? ap.count : 1;
        for (int32_t i = 0; i < sp->pal_count; i++) {
            sp->pal[i][0] = ap.colors[i].r;
            sp->pal[i][1] = ap.colors[i].g;
            sp->pal[i][2] = ap.colors[i].b;
        }
    } else if (mode == AIM_PROOF_OCS32) {
        int32_t n = median_cut_palette(pixels, w, h, sp->pal, 32, 4, false);
        sp->pal_count = n > 0 ? n : 1;
    } else if (mode == AIM_PROOF_EHB) {
        int32_t n = median_cut_palette(pixels, w, h, sp->pal, 32, 4, true);
        if (n <= 0) return false;
        for (int32_t i = 0; i < 32; i++) {
            sp->pal[32 + i][0] = (uint8_t)(sp->pal[i][0] >> 1);
            sp->pal[32 + i][1] = (uint8_t)(sp->pal[i][1] >> 1);
            sp->pal[32 + i][2] = (uint8_t)(sp->pal[i][2] >> 1);
        }
        sp->pal_count = 64;
    } else if (mode == AIM_PROOF_HAM8) {
        int32_t n = median_cut_palette(pixels, w, h, sp->pal, 64, 6, false);
        sp->pal_count = n > 0 ? n : 1;
    } else if (mode == AIM_PROOF_HAM6) {
        int32_t n = median_cut_palette(pixels, w, h, sp->pal, 16, 4, false);
        sp->pal_count = n > 0 ? n : 1;
    } else {
        return false;
    }

    softproof_build_rgb555_lut(sp);
    sp->valid = (sp->rgb555_lut != NULL);
    return sp->valid;
}

void aim_softproof_map_row(const AimSoftProofCache *sp, const AimPixel *src,
                           AimPixel *dst, int32_t count, int32_t doc_y) {
    if (!src || !dst || count <= 0) return;
    if (!sp || !sp->valid || sp->mode == AIM_PROOF_OFF || !sp->rgb555_lut) {
        if (dst != src) memcpy(dst, src, (size_t)count * sizeof(AimPixel));
        return;
    }

    static const int8_t bayer4[16] = {
        -8,  0, -6,  2,
         4, -4,  6, -2,
        -5,  3, -7,  1,
         7, -1,  5, -3
    };
    const int8_t *brow = bayer4 + ((doc_y & 3) << 2);

    if (sp->mode == AIM_PROOF_HAM8 || sp->mode == AIM_PROOF_HAM6) {
        bool ham8 = (sp->mode == AIM_PROOF_HAM8);
        int32_t hr = sp->pal[0][0], hg = sp->pal[0][1], hb = sp->pal[0][2];
        for (int32_t x = 0; x < count; x++) {
            int32_t tr = src[x].r, tg = src[x].g, tb = src[x].b;
            /* Option 0: O(1) nearest base palette entry via RGB555 LUT */
            uint8_t pi = sp->rgb555_lut[((tr >> 3) << 10) | ((tg >> 3) << 5) | (tb >> 3)];
            int32_t br = sp->pal[pi][0], bg = sp->pal[pi][1], bb = sp->pal[pi][2];
            uint32_t best_d = color_dist(tr, tg, tb, br, bg, bb);

            /* Options 1..3: Hold-and-Modify B, R, G */
            int32_t qv_b, qv_r, qv_g;
            if (ham8) {
                uint8_t b6 = (uint8_t)(tb >> 2), r6 = (uint8_t)(tr >> 2), g6 = (uint8_t)(tg >> 2);
                qv_b = (int32_t)((b6 << 2) | (b6 >> 4));
                qv_r = (int32_t)((r6 << 2) | (r6 >> 4));
                qv_g = (int32_t)((g6 << 2) | (g6 >> 4));
            } else {
                uint8_t b4 = (uint8_t)((tb + 8) / 17); if (b4 > 15) b4 = 15;
                uint8_t r4 = (uint8_t)((tr + 8) / 17); if (r4 > 15) r4 = 15;
                uint8_t g4 = (uint8_t)((tg + 8) / 17); if (g4 > 15) g4 = 15;
                qv_b = (int32_t)((b4 << 4) | b4);
                qv_r = (int32_t)((r4 << 4) | r4);
                qv_g = (int32_t)((g4 << 4) | g4);
            }

            uint32_t db = color_dist(tr, tg, tb, hr, hg, qv_b);
            if (db < best_d) { best_d = db; br = hr; bg = hg; bb = qv_b; }
            uint32_t dr = color_dist(tr, tg, tb, qv_r, hg, hb);
            if (dr < best_d) { best_d = dr; br = qv_r; bg = hg; bb = hb; }
            uint32_t dg = color_dist(tr, tg, tb, hr, qv_g, hb);
            if (dg < best_d) { br = hr; bg = qv_g; bb = hb; }

            hr = br; hg = bg; hb = bb;
            dst[x] = aim_rgba((uint8_t)hr, (uint8_t)hg, (uint8_t)hb, src[x].a);
        }
        return;
    }

    /* Indexed modes (AGA256, OCS32, EHB): O(1) RGB555 LUT with gentle ordered dither */
    int32_t dshift = (sp->mode == AIM_PROOF_AGA256) ? 1 : 0; /* ±4 for 256, ±8 for OCS32/EHB */
    for (int32_t x = 0; x < count; x++) {
        int32_t d = brow[x & 3] >> dshift;
        int32_t r = (int32_t)src[x].r + d; if (r < 0) r = 0; else if (r > 255) r = 255;
        int32_t g = (int32_t)src[x].g + d; if (g < 0) g = 0; else if (g > 255) g = 255;
        int32_t b = (int32_t)src[x].b + d; if (b < 0) b = 0; else if (b > 255) b = 255;
        uint8_t pi = sp->rgb555_lut[((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)];
        dst[x] = aim_rgba(sp->pal[pi][0], sp->pal[pi][1], sp->pal[pi][2], src[x].a);
    }
}

/* =========================================================================
 * Module 3: Amiga IFF-ANIM5 (DPaint FORM ANIM / Byte-Vertical DLTA op5)
 * ========================================================================= */

typedef struct AnimBuf {
    uint8_t *data;
    size_t   len;
    size_t   cap;
} AnimBuf;

static bool abuf_reserve(AnimBuf *b, size_t add) {
    if (b->len + add <= b->cap) return true;
    size_t ncap = b->cap ? b->cap * 2 : 4096U;
    while (ncap < b->len + add) ncap *= 2;
    uint8_t *nd = (uint8_t *)realloc(b->data, ncap);
    if (!nd) return false;
    b->data = nd;
    b->cap  = ncap;
    return true;
}

static bool abuf_put(AnimBuf *b, uint8_t v) {
    if (!abuf_reserve(b, 1)) return false;
    b->data[b->len++] = v;
    return true;
}

static bool abuf_put_bytes(AnimBuf *b, const void *src, size_t n) {
    if (n == 0) return true;
    if (!abuf_reserve(b, n)) return false;
    memcpy(b->data + b->len, src, n);
    b->len += n;
    return true;
}

static bool abuf_put_be16(AnimBuf *b, uint16_t v) {
    uint8_t t[2] = { (uint8_t)(v >> 8), (uint8_t)(v & 0xFFU) };
    return abuf_put_bytes(b, t, 2);
}

static bool abuf_put_be32(AnimBuf *b, uint32_t v) {
    uint8_t t[4] = {
        (uint8_t)((v >> 24) & 0xFFU), (uint8_t)((v >> 16) & 0xFFU),
        (uint8_t)((v >>  8) & 0xFFU), (uint8_t)(v & 0xFFU)
    };
    return abuf_put_bytes(b, t, 4);
}

static void abuf_patch_be32(AnimBuf *b, size_t pos, uint32_t v) {
    b->data[pos + 0] = (uint8_t)((v >> 24) & 0xFFU);
    b->data[pos + 1] = (uint8_t)((v >> 16) & 0xFFU);
    b->data[pos + 2] = (uint8_t)((v >>  8) & 0xFFU);
    b->data[pos + 3] = (uint8_t)(v & 0xFFU);
}

/* Convert chunky indexed pixels (w x h) to non-interleaved planar array:
 * planes[p * plane_bytes + y * row_bytes + col] */
static void anim5_chunky_to_planes(const uint8_t *idx, int32_t w, int32_t h,
                                   int32_t nplanes, uint8_t *planes) {
    int32_t row_bytes = ((w + 15) / 16) * 2;
    size_t plane_bytes = (size_t)row_bytes * (size_t)h;
    memset(planes, 0, plane_bytes * (size_t)nplanes);

    for (int32_t y = 0; y < h; y++) {
        const uint8_t *srow = idx + (size_t)y * (size_t)w;
        for (int32_t p = 0; p < nplanes; p++) {
            uint8_t *prow = planes + (size_t)p * plane_bytes + (size_t)y * (size_t)row_bytes;
            uint8_t bit = (uint8_t)(1U << p);
            for (int32_t x = 0; x < w; x++) {
                if (srow[x] & bit) {
                    prow[x >> 3] |= (uint8_t)(0x80U >> (x & 7));
                }
            }
        }
    }
}

static bool anim5_append_anhd(AnimBuf *out, uint8_t op, int32_t w, int32_t h,
                              uint32_t reltime, uint8_t interleave) {
    if (!abuf_put_bytes(out, "ANHD", 4) || !abuf_put_be32(out, 40U)) return false;
    uint8_t anhd[40];
    memset(anhd, 0, sizeof(anhd));
    anhd[0] = op;
    anhd[1] = 0; /* mask */
    anhd[2] = (uint8_t)((w >> 8) & 0xFF); anhd[3] = (uint8_t)(w & 0xFF);
    anhd[4] = (uint8_t)((h >> 8) & 0xFF); anhd[5] = (uint8_t)(h & 0xFF);
    /* x=0, y=0, abstime=0 */
    anhd[14] = (uint8_t)((reltime >> 24) & 0xFFU);
    anhd[15] = (uint8_t)((reltime >> 16) & 0xFFU);
    anhd[16] = (uint8_t)((reltime >>  8) & 0xFFU);
    anhd[17] = (uint8_t)(reltime & 0xFFU);
    anhd[18] = interleave;
    /* pad0=0, bits=0 (standard byte vertical delta, replace mode) */
    return abuf_put_bytes(out, anhd, 40);
}

/* Encode one ANIM5 DLTA chunk diffing cur_planes against ref_planes */
static bool anim5_append_dlta(AnimBuf *out, const uint8_t *cur_planes,
                              const uint8_t *ref_planes, int32_t w, int32_t h,
                              int32_t nplanes) {
    int32_t row_bytes = ((w + 15) / 16) * 2;
    size_t plane_bytes = (size_t)row_bytes * (size_t)h;

    if (!abuf_put_bytes(out, "DLTA", 4)) return false;
    size_t sz_pos = out->len;
    if (!abuf_put_be32(out, 0)) return false;
    size_t payload_start = out->len;

    /* Reserve 16 big-endian plane offset pointers (64 bytes) */
    uint8_t zeros[64];
    memset(zeros, 0, sizeof(zeros));
    if (!abuf_put_bytes(out, zeros, 64)) return false;

    for (int32_t p = 0; p < nplanes; p++) {
        const uint8_t *cp = cur_planes + (size_t)p * plane_bytes;
        const uint8_t *rp = ref_planes + (size_t)p * plane_bytes;
        if (memcmp(cp, rp, plane_bytes) == 0) {
            /* Plane unchanged -> offset stays 0 */
            continue;
        }
        uint32_t rel_off = (uint32_t)(out->len - payload_start);
        abuf_patch_be32(out, payload_start + (size_t)p * 4U, rel_off);

        for (int32_t col = 0; col < row_bytes; col++) {
            size_t opcnt_pos = out->len;
            if (!abuf_put(out, 0)) return false;
            int32_t ops = 0;

            int32_t y = 0;
            while (y < h) {
                /* Count unchanged rows */
                int32_t skip = 0;
                while (y + skip < h &&
                       cp[(size_t)(y + skip) * (size_t)row_bytes + (size_t)col] ==
                       rp[(size_t)(y + skip) * (size_t)row_bytes + (size_t)col]) {
                    skip++;
                }
                if (y + skip >= h) break; /* Trailing unchanged rows need no op */
                y += skip;
                while (skip > 0) {
                    int32_t chunk = skip > 127 ? 127 : skip;
                    if (!abuf_put(out, (uint8_t)chunk)) return false;
                    ops++;
                    skip -= chunk;
                }

                /* Check for same-data vertical RLE run (>= 3 identical bytes) */
                uint8_t v0 = cp[(size_t)y * (size_t)row_bytes + (size_t)col];
                int32_t run = 1;
                while (y + run < h && run < 255 &&
                       cp[(size_t)(y + run) * (size_t)row_bytes + (size_t)col] == v0) {
                    run++;
                }
                if (run >= 3) {
                    if (!abuf_put(out, 0x00) || !abuf_put(out, (uint8_t)run) || !abuf_put(out, v0)) {
                        return false;
                    }
                    ops++;
                    y += run;
                } else {
                    /* Unique-data copy op: collect changed bytes (stop before >=2 skips or >=3 RLE) */
                    int32_t ulen = 1;
                    while (y + ulen < h && ulen < 127) {
                        uint8_t cv = cp[(size_t)(y + ulen) * (size_t)row_bytes + (size_t)col];
                        uint8_t rv = rp[(size_t)(y + ulen) * (size_t)row_bytes + (size_t)col];
                        if (cv == rv) {
                            /* Only break if at least 2 unchanged rows follow (or EOF) */
                            if (y + ulen + 1 >= h ||
                                cp[(size_t)(y + ulen + 1) * (size_t)row_bytes + (size_t)col] ==
                                rp[(size_t)(y + ulen + 1) * (size_t)row_bytes + (size_t)col]) {
                                break;
                            }
                        }
                        if (y + ulen + 2 < h &&
                            cp[(size_t)(y + ulen + 1) * (size_t)row_bytes + (size_t)col] == cv &&
                            cp[(size_t)(y + ulen + 2) * (size_t)row_bytes + (size_t)col] == cv) {
                            break;
                        }
                        ulen++;
                    }
                    if (!abuf_put(out, (uint8_t)(0x80U | (uint32_t)ulen))) return false;
                    for (int32_t k = 0; k < ulen; k++) {
                        if (!abuf_put(out, cp[(size_t)(y + k) * (size_t)row_bytes + (size_t)col])) {
                            return false;
                        }
                    }
                    ops++;
                    y += ulen;
                }

                /* Safety guard: if ops approaches 255 on ultra-tall images, dump remainder in 127-row unique ops */
                if (ops >= 230 && y < h) {
                    while (y < h && ops < 255) {
                        int32_t rem = h - y;
                        if (rem > 127) rem = 127;
                        if (!abuf_put(out, (uint8_t)(0x80U | (uint32_t)rem))) return false;
                        for (int32_t k = 0; k < rem; k++) {
                            if (!abuf_put(out, cp[(size_t)(y + k) * (size_t)row_bytes + (size_t)col])) {
                                return false;
                            }
                        }
                        ops++;
                        y += rem;
                    }
                    break;
                }
            }
            out->data[opcnt_pos] = (uint8_t)ops;
        }
    }

    uint32_t dlta_sz = (uint32_t)(out->len - payload_start);
    abuf_patch_be32(out, sz_pos, dlta_sz);
    if (dlta_sz & 1U) {
        if (!abuf_put(out, 0)) return false;
    }
    return true;
}

AimError aim_save_iff_anim5(const char *path, const AimDocument *doc,
                            int32_t fps, const AimExportOptions *opt) {
    if (!path || !doc || doc->width <= 0 || doc->height <= 0 ||
        doc->width > 4096 || doc->height > 4096) return AIM_ERR_INVALID;
    if (fps < 1) fps = 8;
    if (fps > 60) fps = 60;

    int32_t frames[AIM_MAX_LAYERS];
    int32_t nframes = 0;
    for (int32_t i = 0; i < doc->layer_count; i++) {
        const AimLayer *l = doc->layers[i];
        if (!l || !l->visible || l->is_group || l->adj_kind != AIM_ADJ_NONE) continue;
        frames[nframes++] = i;
    }
    if (nframes == 0) return AIM_ERR_INVALID;

    AimExportOptions def;
    if (!opt) { aim_export_options_defaults(&def); opt = &def; }

    int32_t w = doc->width, h = doc->height;
    size_t npix = (size_t)w * (size_t)h;
    AimPixel *fbuf = (AimPixel *)malloc(npix * sizeof(AimPixel));
    uint8_t  *idx  = (uint8_t *)malloc(npix);
    if (!fbuf || !idx) { free(fbuf); free(idx); return AIM_ERR_NOMEM; }

    /* Quantize shared palette across all frames */
    AimPalette pal;
    if (opt->use_custom_palette && opt->palette.count >= 2) {
        pal = opt->palette;
    } else {
        int32_t n = opt->idx_colors;
        if (n < 2) n = 2;
        if (n > 256) n = 256;
        int32_t sw = w > 64 ? 64 : w;
        int32_t sh = h > 64 ? 64 : h;
        size_t per_f = (size_t)sw * (size_t)sh;
        AimPixel *samples = (AimPixel *)malloc(per_f * (size_t)nframes * sizeof(AimPixel));
        if (samples) {
            for (int32_t f = 0; f < nframes; f++) {
                aim_anim_render_layer_frame(doc, frames[f], fbuf);
                AimPixel *dst = samples + (size_t)f * per_f;
                for (int32_t sy = 0; sy < sh; sy++) {
                    int32_t y = (sy * h) / sh;
                    for (int32_t sx = 0; sx < sw; sx++) {
                        int32_t x = (sx * w) / sw;
                        AimPixel p = fbuf[(size_t)y * (size_t)w + (size_t)x];
                        /* Composite over black matte for planar Amiga screen */
                        if (p.a < 255) {
                            p.r = (uint8_t)(((uint32_t)p.r * p.a + 127U) / 255U);
                            p.g = (uint8_t)(((uint32_t)p.g * p.a + 127U) / 255U);
                            p.b = (uint8_t)(((uint32_t)p.b * p.a + 127U) / 255U);
                            p.a = 255;
                        }
                        dst[(size_t)sy * (size_t)sw + (size_t)sx] = p;
                    }
                }
            }
            aim_palette_init(&pal, n);
            aim_palette_quantize(samples, sw, sh * nframes, n, false, &pal);
            free(samples);
        } else {
            aim_anim_render_layer_frame(doc, frames[0], fbuf);
            aim_palette_init(&pal, n);
            aim_palette_quantize(fbuf, w, h, n, false, &pal);
        }
    }

    int32_t nplanes = 1;
    while ((1 << nplanes) < pal.count && nplanes < 8) nplanes++;
    int32_t pal_slots = 1 << nplanes;
    int32_t row_bytes = ((w + 15) / 16) * 2;
    size_t frame_plane_bytes = (size_t)row_bytes * (size_t)h * (size_t)nplanes;

    /* Allocate planar buffers for all frames so double-buffer deltas (k vs k-2 + loop wrap) are exact */
    uint8_t **all_planes = (uint8_t **)calloc((size_t)nframes, sizeof(uint8_t *));
    if (!all_planes) { free(fbuf); free(idx); return AIM_ERR_NOMEM; }

    bool alloc_ok = true;
    for (int32_t f = 0; f < nframes; f++) {
        all_planes[f] = (uint8_t *)malloc(frame_plane_bytes);
        if (!all_planes[f]) { alloc_ok = false; break; }
        aim_anim_render_layer_frame(doc, frames[f], fbuf);
        for (size_t i = 0; i < npix; i++) {
            if (fbuf[i].a < 255) {
                fbuf[i].r = (uint8_t)(((uint32_t)fbuf[i].r * fbuf[i].a + 127U) / 255U);
                fbuf[i].g = (uint8_t)(((uint32_t)fbuf[i].g * fbuf[i].a + 127U) / 255U);
                fbuf[i].b = (uint8_t)(((uint32_t)fbuf[i].b * fbuf[i].a + 127U) / 255U);
                fbuf[i].a = 255;
            }
        }
        aim_palette_map_pixels(fbuf, w, h, &pal, opt->dither_mode, idx);
        anim5_chunky_to_planes(idx, w, h, nplanes, all_planes[f]);
    }
    free(fbuf);
    free(idx);

    if (!alloc_ok) {
        for (int32_t f = 0; f < nframes; f++) free(all_planes[f]);
        free(all_planes);
        return AIM_ERR_NOMEM;
    }

    uint32_t reltime = (uint32_t)((60 + fps / 2) / fps);
    if (reltime < 1U) reltime = 1U;

    AnimBuf anim;
    memset(&anim, 0, sizeof(anim));
    bool ok = abuf_put_bytes(&anim, "FORM", 4) &&
              abuf_put_be32(&anim, 0) &&
              abuf_put_bytes(&anim, "ANIM", 4);

    /* ---- Frame 0: Full FORM ILBM (BMHD + CMAP + CAMG + ANHD(0) + ByteRun1 BODY) ---- */
    if (ok) {
        ok = abuf_put_bytes(&anim, "FORM", 4);
        size_t f0_sz_pos = anim.len;
        ok = ok && abuf_put_be32(&anim, 0) && abuf_put_bytes(&anim, "ILBM", 4);

        /* BMHD (20 bytes) */
        ok = ok && abuf_put_bytes(&anim, "BMHD", 4) && abuf_put_be32(&anim, 20U) &&
             abuf_put_be16(&anim, (uint16_t)w) && abuf_put_be16(&anim, (uint16_t)h) &&
             abuf_put_be16(&anim, 0) && abuf_put_be16(&anim, 0) &&
             abuf_put(&anim, (uint8_t)nplanes) && abuf_put(&anim, 0) &&
             abuf_put(&anim, 1) /* ByteRun1 */ && abuf_put(&anim, 0) &&
             abuf_put_be16(&anim, 0) &&
             abuf_put(&anim, 10) && abuf_put(&anim, 11) &&
             abuf_put_be16(&anim, (uint16_t)w) && abuf_put_be16(&anim, (uint16_t)h);

        /* CMAP */
        uint32_t cmap_sz = (uint32_t)pal_slots * 3U;
        ok = ok && abuf_put_bytes(&anim, "CMAP", 4) && abuf_put_be32(&anim, cmap_sz);
        for (int32_t i = 0; i < pal_slots && ok; i++) {
            AimPixel c = (i < pal.count) ? pal.colors[i] : aim_rgba(0, 0, 0, 255);
            uint8_t rgb[3] = { c.r, c.g, c.b };
            ok = abuf_put_bytes(&anim, rgb, 3);
        }
        if (ok && (cmap_sz & 1U)) ok = abuf_put(&anim, 0);

        /* CAMG */
        uint32_t camg = 0U;
        if (w > 360) camg |= 0x8000U; /* HIRES */
        if (h > 280) camg |= 0x0004U; /* LACE */
        ok = ok && abuf_put_bytes(&anim, "CAMG", 4) && abuf_put_be32(&anim, 4U) &&
             abuf_put_be32(&anim, camg);

        /* ANHD op=0 */
        ok = ok && anim5_append_anhd(&anim, 0, w, h, reltime, 0);

        /* BODY (ByteRun1 interleaved by row, then plane) */
        ok = ok && abuf_put_bytes(&anim, "BODY", 4);
        size_t body_sz_pos = anim.len;
        ok = ok && abuf_put_be32(&anim, 0);
        size_t body_start = anim.len;

        uint8_t *rle_row = (uint8_t *)malloc((size_t)row_bytes * 2U + 16U);
        if (!rle_row) ok = false;
        size_t plane_bytes = (size_t)row_bytes * (size_t)h;
        for (int32_t y = 0; y < h && ok; y++) {
            for (int32_t p = 0; p < nplanes && ok; p++) {
                const uint8_t *prow = all_planes[0] + (size_t)p * plane_bytes + (size_t)y * (size_t)row_bytes;
                size_t clen = byterun1_pack(prow, (size_t)row_bytes, rle_row);
                ok = abuf_put_bytes(&anim, rle_row, clen);
            }
        }
        free(rle_row);

        if (ok) {
            uint32_t body_sz = (uint32_t)(anim.len - body_start);
            abuf_patch_be32(&anim, body_sz_pos, body_sz);
            if (body_sz & 1U) ok = abuf_put(&anim, 0);
            abuf_patch_be32(&anim, f0_sz_pos, (uint32_t)(anim.len - (f0_sz_pos + 4U)));
        }
    }

    /* ---- Frames 1..N-1 + 2 DPaint double-buffer loop frames ---- */
    int32_t total_deltas = (nframes >= 2) ? (nframes + 1) : 0; /* frames 1..nframes-1, then loop -> 0, loop -> 1 */
    for (int32_t step = 1; step <= total_deltas && ok; step++) {
        int32_t cur_idx = step % nframes;
        int32_t ref_idx = (step == 1) ? 0 : ((step - 2) % nframes);

        ok = abuf_put_bytes(&anim, "FORM", 4);
        size_t fk_sz_pos = anim.len;
        ok = ok && abuf_put_be32(&anim, 0) && abuf_put_bytes(&anim, "ILBM", 4);
        ok = ok && anim5_append_anhd(&anim, 5, w, h, reltime, 0);
        ok = ok && anim5_append_dlta(&anim, all_planes[cur_idx], all_planes[ref_idx], w, h, nplanes);
        if (ok) {
            abuf_patch_be32(&anim, fk_sz_pos, (uint32_t)(anim.len - (fk_sz_pos + 4U)));
        }
    }

    for (int32_t f = 0; f < nframes; f++) free(all_planes[f]);
    free(all_planes);

    if (!ok) {
        free(anim.data);
        return AIM_ERR_NOMEM;
    }

    abuf_patch_be32(&anim, 4U, (uint32_t)(anim.len - 8U));

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        free(anim.data);
        return AIM_ERR_IO;
    }
    bool wok = (fwrite(anim.data, 1, anim.len, fp) == anim.len) && !ferror(fp);
    fclose(fp);
    free(anim.data);
    return wok ? AIM_OK : AIM_ERR_IO;
}
