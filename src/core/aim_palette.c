#include "aim_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Pure-integer 2..256-color Median-Cut Quantizer, Dither Mapper
 * (None / Bayer 4x4 / Floyd-Steinberg / Atkinson), and Classic Amiga
 * ECS/AGA Indexed IFF-ILBM (1..8 bitplanes, ByteRun1) Exporter.
 */

const char *aim_dither_mode_name(AimDitherMode mode) {
    static const char *names[AIM_DITHER_COUNT] = {
        "None", "Bayer 4x4", "Floyd-Steinberg", "Atkinson"
    };
    if ((int)mode < 0 || mode >= AIM_DITHER_COUNT) return "None";
    return names[mode];
}

void aim_export_options_defaults(AimExportOptions *opt) {
    if (!opt) return;
    memset(opt, 0, sizeof(*opt));
    opt->jpg_quality     = 90;
    opt->jpg_sub420      = false;
    opt->jpg_grayscale   = false;
    opt->jpg_matte       = aim_rgba(255, 255, 255, 255);
    opt->png_level       = 1; /* Balanced */
    opt->png_color_mode  = 0; /* RGBA 32-bit */
    opt->png_filter      = 1; /* Sub */
    opt->tiff_comp       = 1; /* PackBits RLE */
    opt->tiff_rgba       = true;
    opt->tiff_big_endian = true; /* Classic Amiga/Motorola MM default */
    opt->idx_colors      = 256;
    opt->gif_transparent = true;
    opt->gif_interlaced  = false;
    opt->dither_mode     = AIM_DITHER_FLOYD;
    opt->use_custom_palette = false;
    aim_palette_init(&opt->palette, 256);
    opt->icon_style         = AIM_ICON_GLOWICON;
    opt->icon_wb_type       = AIM_WB_TOOL;
    opt->icon_auto_selected = true;
}

void aim_palette_init(AimPalette *pal, int32_t count) {
    if (!pal) return;
    if (count < 2) count = 2;
    if (count > 256) count = 256;
    memset(pal, 0, sizeof(*pal));
    pal->count = count;
    pal->has_transparent = false;
    pal->trans_index = count - 1;
    for (int32_t i = 0; i < count; i++) {
        uint8_t v = (count > 1) ? (uint8_t)((i * 255) / (count - 1)) : 0;
        pal->colors[i] = aim_rgba(v, v, v, 255);
    }
}

typedef struct {
    uint16_t hist_idx;
    uint32_t count;
    uint8_t  r, g, b;
} QuantBin;

typedef struct {
    int32_t start;
    int32_t count;
    uint8_t rmin, rmax, gmin, gmax, bmin, bmax;
    uint32_t weight;
} QuantBox;

static void box_bounds(QuantBox *box, const QuantBin *bins) {
    uint8_t r0 = 255, r1 = 0, g0 = 255, g1 = 0, b0 = 255, b1 = 0;
    uint32_t w = 0;
    for (int32_t i = box->start; i < box->start + box->count; i++) {
        const QuantBin *q = &bins[i];
        if (q->r < r0) r0 = q->r;
        if (q->r > r1) r1 = q->r;
        if (q->g < g0) g0 = q->g;
        if (q->g > g1) g1 = q->g;
        if (q->b < b0) b0 = q->b;
        if (q->b > b1) b1 = q->b;
        w += q->count;
    }
    box->rmin = r0; box->rmax = r1;
    box->gmin = g0; box->gmax = g1;
    box->bmin = b0; box->bmax = b1;
    box->weight = w;
}

static int32_t g_sort_ch = 0;
static int cmp_qbin(const void *pa, const void *pb) {
    const QuantBin *a = (const QuantBin *)pa;
    const QuantBin *b = (const QuantBin *)pb;
    int va = (g_sort_ch == 0) ? a->r : (g_sort_ch == 1 ? a->g : a->b);
    int vb = (g_sort_ch == 0) ? b->r : (g_sort_ch == 1 ? b->g : b->b);
    return va - vb;
}

void aim_palette_quantize(const AimPixel *pixels, int32_t w, int32_t h,
                          int32_t max_colors, bool reserve_trans, AimPalette *pal) {
    if (!pixels || !pal || w <= 0 || h <= 0) return;
    if (max_colors < 2) max_colors = 2;
    if (max_colors > 256) max_colors = 256;

    /* Preserve any user-locked palette entries */
    AimPixel locked_cols[256];
    uint8_t  locked_flags[256];
    int32_t  locked_cnt = 0;
    for (int32_t i = 0; i < max_colors; i++) {
        locked_flags[i] = pal->locked[i];
        locked_cols[i]  = pal->colors[i];
        if (locked_flags[i]) locked_cnt++;
    }

    size_t npix = (size_t)w * (size_t)h;
    bool found_trans = false;
    uint32_t *hist = (uint32_t *)calloc(32768U, sizeof(uint32_t));
    if (!hist) return;

    for (size_t i = 0; i < npix; i++) {
        AimPixel p = pixels[i];
        if (reserve_trans && p.a < 128) {
            found_trans = true;
            continue;
        }
        uint32_t key = (((uint32_t)p.r >> 3) << 10) | (((uint32_t)p.g >> 3) << 5) | ((uint32_t)p.b >> 3);
        hist[key]++;
    }

    int32_t trans_slot = -1;
    if (reserve_trans && found_trans) {
        for (int32_t i = max_colors - 1; i >= 0; i--) {
            if (!locked_flags[i]) { trans_slot = i; break; }
        }
        if (trans_slot < 0) trans_slot = max_colors - 1;
    }

    int32_t avail_slots = max_colors - locked_cnt - (trans_slot >= 0 ? 1 : 0);
    if (avail_slots < 1) avail_slots = 1;

    int32_t nbins = 0;
    for (int32_t k = 0; k < 32768; k++) {
        if (hist[k] > 0U) nbins++;
    }

    AimPixel gen_cols[256];
    int32_t gen_cnt = 0;

    if (nbins == 0) {
        gen_cols[0] = aim_rgba(0, 0, 0, 255);
        gen_cnt = 1;
    } else {
        QuantBin *bins = (QuantBin *)malloc((size_t)nbins * sizeof(QuantBin));
        QuantBox *boxes = (QuantBox *)calloc(256U, sizeof(QuantBox));
        if (bins && boxes) {
            int32_t bi = 0;
            for (int32_t k = 0; k < 32768; k++) {
                if (hist[k] > 0U) {
                    uint8_t r5 = (uint8_t)((k >> 10) & 31);
                    uint8_t g5 = (uint8_t)((k >> 5)  & 31);
                    uint8_t b5 = (uint8_t)(k & 31);
                    bins[bi].hist_idx = (uint16_t)k;
                    bins[bi].count = hist[k];
                    bins[bi].r = (uint8_t)((r5 << 3) | (r5 >> 2));
                    bins[bi].g = (uint8_t)((g5 << 3) | (g5 >> 2));
                    bins[bi].b = (uint8_t)((b5 << 3) | (b5 >> 2));
                    bi++;
                }
            }

            int32_t nboxes = 1;
            boxes[0].start = 0;
            boxes[0].count = nbins;
            box_bounds(&boxes[0], bins);

            while (nboxes < avail_slots) {
                int32_t best = -1;
                uint64_t best_score = 0;
                for (int32_t i = 0; i < nboxes; i++) {
                    if (boxes[i].count <= 1) continue;
                    uint32_t dr = (uint32_t)(boxes[i].rmax - boxes[i].rmin);
                    uint32_t dg = (uint32_t)(boxes[i].gmax - boxes[i].gmin);
                    uint32_t db = (uint32_t)(boxes[i].bmax - boxes[i].bmin);
                    uint32_t span = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
                    uint64_t score = (uint64_t)span * (uint64_t)boxes[i].weight;
                    if (score > best_score) { best_score = score; best = i; }
                }
                if (best < 0 || best_score == 0ULL) break;

                QuantBox *bx = &boxes[best];
                uint32_t dr = (uint32_t)(bx->rmax - bx->rmin);
                uint32_t dg = (uint32_t)(bx->gmax - bx->gmin);
                uint32_t db = (uint32_t)(bx->bmax - bx->bmin);
                g_sort_ch = (dg >= dr && dg >= db) ? 1 : (dr >= db ? 0 : 2);
                qsort(&bins[bx->start], (size_t)bx->count, sizeof(QuantBin), cmp_qbin);

                uint32_t half = bx->weight >> 1;
                uint32_t acc = 0;
                int32_t split = 1;
                for (int32_t i = 0; i < bx->count - 1; i++) {
                    acc += bins[bx->start + i].count;
                    if (acc >= half) { split = i + 1; break; }
                }

                boxes[nboxes].start = bx->start + split;
                boxes[nboxes].count = bx->count - split;
                bx->count = split;
                box_bounds(bx, bins);
                box_bounds(&boxes[nboxes], bins);
                nboxes++;
            }

            for (int32_t i = 0; i < nboxes && gen_cnt < 256; i++) {
                uint64_t sr = 0, sg = 0, sb = 0, sw = 0;
                for (int32_t j = boxes[i].start; j < boxes[i].start + boxes[i].count; j++) {
                    uint64_t wt = bins[j].count;
                    sr += (uint64_t)bins[j].r * wt;
                    sg += (uint64_t)bins[j].g * wt;
                    sb += (uint64_t)bins[j].b * wt;
                    sw += wt;
                }
                if (sw > 0ULL) {
                    gen_cols[gen_cnt++] = aim_rgba((uint8_t)(sr / sw), (uint8_t)(sg / sw),
                                                   (uint8_t)(sb / sw), 255);
                }
            }
        }
        free(bins);
        free(boxes);
    }
    free(hist);

    /* Merge locked colors + generated colors + optional transparent index */
    pal->count = max_colors;
    pal->has_transparent = (trans_slot >= 0);
    pal->trans_index = (trans_slot >= 0) ? trans_slot : (max_colors - 1);

    int32_t gi = 0;
    for (int32_t i = 0; i < max_colors; i++) {
        pal->locked[i] = locked_flags[i];
        if (locked_flags[i]) {
            pal->colors[i] = locked_cols[i];
        } else if (i == trans_slot) {
            pal->colors[i] = aim_rgba(0, 0, 0, 0);
        } else if (gi < gen_cnt) {
            pal->colors[i] = gen_cols[gi++];
        } else {
            pal->colors[i] = aim_rgba(0, 0, 0, 255);
        }
    }
}

static inline uint8_t find_nearest_pal(int32_t r, int32_t g, int32_t b,
                                       const AimPalette *pal) {
    uint32_t best_d = 0xFFFFFFFFU;
    uint8_t best_i = 0;
    for (int32_t i = 0; i < pal->count; i++) {
        if (pal->has_transparent && i == pal->trans_index) continue;
        int32_t dr = r - (int32_t)pal->colors[i].r;
        int32_t dg = g - (int32_t)pal->colors[i].g;
        int32_t db = b - (int32_t)pal->colors[i].b;
        /* Perceptually weighted RGB distance (2:4:1) */
        uint32_t d = (uint32_t)(dr * dr * 2 + dg * dg * 4 + db * db);
        if (d < best_d) {
            best_d = d;
            best_i = (uint8_t)i;
            if (d == 0U) break;
        }
    }
    return best_i;
}

void aim_palette_map_pixels(const AimPixel *pixels, int32_t w, int32_t h,
                            const AimPalette *pal, AimDitherMode dither, uint8_t *out_indices) {
    if (!pixels || !pal || !out_indices || w <= 0 || h <= 0 || pal->count < 2) return;

    static const int8_t BAYER4[16] = {
        -8,  0, -6,  2,
         4, -4,  6, -2,
        -5,  3, -7,  1,
         7, -1,  5, -3
    };

    /* Fast RGB555 nearest-color cache (32 KB heap) for None & Bayer modes */
    uint8_t *lut = NULL;
    if (dither == AIM_DITHER_NONE || dither == AIM_DITHER_BAYER) {
        lut = (uint8_t *)malloc(32768U);
        if (lut) memset(lut, 0xFF, 32768U);
    }

    if (dither == AIM_DITHER_NONE || dither == AIM_DITHER_BAYER) {
        int32_t d_scale = (pal->count <= 4) ? 6 : (pal->count <= 16 ? 4 : (pal->count <= 64 ? 3 : 2));
        for (int32_t y = 0; y < h; y++) {
            const AimPixel *srow = pixels + (size_t)y * (size_t)w;
            uint8_t *drow = out_indices + (size_t)y * (size_t)w;
            int32_t by = (y & 3) << 2;
            for (int32_t x = 0; x < w; x++) {
                AimPixel p = srow[x];
                if (pal->has_transparent && p.a < 128) {
                    drow[x] = (uint8_t)pal->trans_index;
                    continue;
                }
                int32_t r = p.r, g = p.g, b = p.b;
                if (dither == AIM_DITHER_BAYER) {
                    int32_t d = (int32_t)BAYER4[by | (x & 3)] * d_scale;
                    r = aim_clamp_u8(r + d);
                    g = aim_clamp_u8(g + d);
                    b = aim_clamp_u8(b + d);
                }
                if (lut) {
                    uint32_t key = (((uint32_t)r >> 3) << 10) | (((uint32_t)g >> 3) << 5) | ((uint32_t)b >> 3);
                    uint8_t idx = lut[key];
                    if (idx == 0xFF && !(pal->count == 256 && (!pal->has_transparent || pal->trans_index != 255))) {
                        idx = find_nearest_pal(r, g, b, pal);
                        lut[key] = idx;
                    } else if (idx == 0xFF) {
                        idx = find_nearest_pal(r, g, b, pal);
                        if (idx != 0xFF) lut[key] = idx;
                    }
                    drow[x] = idx;
                } else {
                    drow[x] = find_nearest_pal(r, g, b, pal);
                }
            }
        }
        free(lut);
        return;
    }

    /* Error-diffusion dithering: Floyd-Steinberg or Atkinson (3-row rolling buffer) */
    int32_t stride = (w + 4) * 3;
    int16_t *err0 = (int16_t *)calloc((size_t)stride, sizeof(int16_t));
    int16_t *err1 = (int16_t *)calloc((size_t)stride, sizeof(int16_t));
    int16_t *err2 = (int16_t *)calloc((size_t)stride, sizeof(int16_t));
    if (!err0 || !err1 || !err2) {
        free(err0); free(err1); free(err2);
        aim_palette_map_pixels(pixels, w, h, pal, AIM_DITHER_NONE, out_indices);
        return;
    }

    for (int32_t y = 0; y < h; y++) {
        const AimPixel *srow = pixels + (size_t)y * (size_t)w;
        uint8_t *drow = out_indices + (size_t)y * (size_t)w;

        for (int32_t x = 0; x < w; x++) {
            AimPixel p = srow[x];
            if (pal->has_transparent && p.a < 128) {
                drow[x] = (uint8_t)pal->trans_index;
                continue;
            }
            int32_t ei = (x + 2) * 3;
            int32_t r = aim_clamp_u8((int32_t)p.r + err0[ei + 0]);
            int32_t g = aim_clamp_u8((int32_t)p.g + err0[ei + 1]);
            int32_t b = aim_clamp_u8((int32_t)p.b + err0[ei + 2]);

            uint8_t idx = find_nearest_pal(r, g, b, pal);
            drow[x] = idx;
            AimPixel q = pal->colors[idx];
            int32_t er = r - (int32_t)q.r;
            int32_t eg = g - (int32_t)q.g;
            int32_t eb = b - (int32_t)q.b;

            if (dither == AIM_DITHER_ATKINSON) {
                /* Classic Macintosh/Amiga Atkinson dither: 1/8 to 6 neighbors (6/8 total -> crisp!) */
                int32_t ar = er / 8, ag = eg / 8, ab = eb / 8;
                err0[ei + 3] += (int16_t)ar; err0[ei + 4] += (int16_t)ag; err0[ei + 5] += (int16_t)ab;
                err0[ei + 6] += (int16_t)ar; err0[ei + 7] += (int16_t)ag; err0[ei + 8] += (int16_t)ab;
                err1[ei - 3] += (int16_t)ar; err1[ei - 2] += (int16_t)ag; err1[ei - 1] += (int16_t)ab;
                err1[ei + 0] += (int16_t)ar; err1[ei + 1] += (int16_t)ag; err1[ei + 2] += (int16_t)ab;
                err1[ei + 3] += (int16_t)ar; err1[ei + 4] += (int16_t)ag; err1[ei + 5] += (int16_t)ab;
                err2[ei + 0] += (int16_t)ar; err2[ei + 1] += (int16_t)ag; err2[ei + 2] += (int16_t)ab;
            } else {
                /* Floyd-Steinberg (7/16, 3/16, 5/16, 1/16) */
                err0[ei + 3] += (int16_t)((er * 7) / 16);
                err0[ei + 4] += (int16_t)((eg * 7) / 16);
                err0[ei + 5] += (int16_t)((eb * 7) / 16);
                err1[ei - 3] += (int16_t)((er * 3) / 16);
                err1[ei - 2] += (int16_t)((eg * 3) / 16);
                err1[ei - 1] += (int16_t)((eb * 3) / 16);
                err1[ei + 0] += (int16_t)((er * 5) / 16);
                err1[ei + 1] += (int16_t)((eg * 5) / 16);
                err1[ei + 2] += (int16_t)((eb * 5) / 16);
                err1[ei + 3] += (int16_t)(er / 16);
                err1[ei + 4] += (int16_t)(eg / 16);
                err1[ei + 5] += (int16_t)(eb / 16);
            }
        }

        int16_t *tmp = err0;
        err0 = err1;
        err1 = err2;
        err2 = tmp;
        memset(err2, 0, (size_t)stride * sizeof(int16_t));
    }

    free(err0);
    free(err1);
    free(err2);
}

/* ==================== Classic Amiga ECS/AGA 2..256-Color Indexed IFF-ILBM ==================== */

static void pal_put_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xFF);
}
static void pal_put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)(v & 0xFF);
}

static size_t byterun1_row(const uint8_t *src, size_t len, uint8_t *dst) {
    size_t i = 0, o = 0;
    while (i < len) {
        size_t run = 1;
        while (i + run < len && run < 128 && src[i + run] == src[i]) run++;
        if (run >= 3) {
            dst[o++] = (uint8_t)(257U - run);
            dst[o++] = src[i];
            i += run;
        } else {
            size_t start = i;
            size_t lit = 1;
            i++;
            while (i < len && lit < 128) {
                if (i + 2 < len && src[i] == src[i + 1] && src[i] == src[i + 2]) break;
                lit++;
                i++;
            }
            dst[o++] = (uint8_t)(lit - 1U);
            memcpy(dst + o, src + start, lit);
            o += lit;
        }
    }
    return o;
}

AimError aim_save_ilbm_indexed(const char *path, const AimPixel *pixels, int32_t w, int32_t h,
                               const AimPalette *pal_in, AimDitherMode dither) {
    if (!path || !pixels || w <= 0 || h <= 0) return AIM_ERR_INVALID;

    AimPalette local_pal;
    const AimPalette *pal = pal_in;
    if (!pal || pal->count < 2) {
        aim_palette_init(&local_pal, 256);
        aim_palette_quantize(pixels, w, h, 256, false, &local_pal);
        pal = &local_pal;
    }

    int32_t nplanes = 1;
    while ((1 << nplanes) < pal->count && nplanes < 8) nplanes++;
    int32_t cmap_n = 1 << nplanes;

    uint8_t *indices = (uint8_t *)malloc((size_t)w * (size_t)h);
    if (!indices) return AIM_ERR_NOMEM;
    aim_palette_map_pixels(pixels, w, h, pal, dither, indices);

    int32_t row_bytes = ((w + 15) / 16) * 2;
    uint8_t *plane_row = (uint8_t *)malloc((size_t)row_bytes);
    uint8_t *rle_row   = (uint8_t *)malloc((size_t)row_bytes * 2U + 16U);
    if (!plane_row || !rle_row) {
        free(indices); free(plane_row); free(rle_row);
        return AIM_ERR_NOMEM;
    }

    FILE *fp = fopen(path, "wb");
    if (!fp) { free(indices); free(plane_row); free(rle_row); return AIM_ERR_IO; }

    /* FORM header (size patched at end) */
    uint8_t form_hdr[12] = { 'F','O','R','M', 0,0,0,0, 'I','L','B','M' };
    fwrite(form_hdr, 1, 12, fp);

    /* BMHD chunk (20 bytes) */
    uint8_t bmhd[28];
    memcpy(bmhd, "BMHD", 4);
    pal_put_be32(bmhd + 4, 20);
    pal_put_be16(bmhd + 8,  (uint16_t)w);
    pal_put_be16(bmhd + 10, (uint16_t)h);
    pal_put_be16(bmhd + 12, 0);
    pal_put_be16(bmhd + 14, 0);
    bmhd[16] = (uint8_t)nplanes;
    bmhd[17] = pal->has_transparent ? 2 : 0; /* mskHasTransparentColor */
    bmhd[18] = 1; /* cmpByteRun1 */
    bmhd[19] = 0;
    pal_put_be16(bmhd + 20, pal->has_transparent ? (uint16_t)pal->trans_index : 0);
    bmhd[22] = 1; bmhd[23] = 1;
    pal_put_be16(bmhd + 24, (uint16_t)w);
    pal_put_be16(bmhd + 26, (uint16_t)h);
    fwrite(bmhd, 1, sizeof(bmhd), fp);

    /* CMAP chunk (3 * cmap_n bytes) */
    uint32_t cmap_sz = (uint32_t)(cmap_n * 3);
    uint8_t chdr[8];
    memcpy(chdr, "CMAP", 4);
    pal_put_be32(chdr + 4, cmap_sz);
    fwrite(chdr, 1, 8, fp);
    for (int32_t i = 0; i < cmap_n; i++) {
        AimPixel c = (i < pal->count) ? pal->colors[i] : aim_rgba(0, 0, 0, 255);
        uint8_t rgb[3] = { c.r, c.g, c.b };
        fwrite(rgb, 1, 3, fp);
    }
    if (cmap_sz & 1U) fputc(0, fp);

    /* CAMG chunk (HIRES/LACE flags for AGA/ECS compatibility) */
    uint8_t camg[12];
    memcpy(camg, "CAMG", 4);
    pal_put_be32(camg + 4, 4);
    uint32_t mode_id = 0;
    if (w >= 640) mode_id |= 0x8000U; /* HIRES */
    if (h >= 400) mode_id |= 0x0004U; /* LACE */
    pal_put_be32(camg + 8, mode_id);
    fwrite(camg, 1, 12, fp);

    /* BODY chunk */
    long body_hdr_pos = ftell(fp);
    memcpy(chdr, "BODY", 4);
    pal_put_be32(chdr + 4, 0);
    fwrite(chdr, 1, 8, fp);

    uint32_t body_sz = 0;
    for (int32_t y = 0; y < h; y++) {
        const uint8_t *irow = indices + (size_t)y * (size_t)w;
        for (int32_t p = 0; p < nplanes; p++) {
            memset(plane_row, 0, (size_t)row_bytes);
            uint8_t bit = (uint8_t)(1U << p);
            for (int32_t x = 0; x < w; x++) {
                if (irow[x] & bit) {
                    plane_row[x >> 3] |= (uint8_t)(0x80U >> (x & 7));
                }
            }
            size_t clen = byterun1_row(plane_row, (size_t)row_bytes, rle_row);
            fwrite(rle_row, 1, clen, fp);
            body_sz += (uint32_t)clen;
        }
    }
    if (body_sz & 1U) fputc(0, fp);

    long end_pos = ftell(fp);
    uint8_t szb[4];
    fseek(fp, body_hdr_pos + 4, SEEK_SET);
    pal_put_be32(szb, body_sz);
    fwrite(szb, 1, 4, fp);

    fseek(fp, 4, SEEK_SET);
    pal_put_be32(szb, (uint32_t)(end_pos - 8));
    fwrite(szb, 1, 4, fp);

    bool ok = !ferror(fp);
    fclose(fp);
    free(indices);
    free(plane_row);
    free(rle_row);
    return ok ? AIM_OK : AIM_ERR_IO;
}
