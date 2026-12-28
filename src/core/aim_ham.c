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
