/*
 * aim_math_int.c — Pure integer / fixed-point math backend for AIM.
 *
 * Compiled WITHOUT FPU instructions (-m68020 -msoft-float on AmigaOS) so
 * AIM runs cleanly on stock 68020/68030 systems without a math co-processor.
 */

#include "aim_math.h"
#include <stdlib.h>
#include <string.h>

/* Exact division by 255 for x in [0, 65535] */
static inline uint32_t div255_u32(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

/* 256-entry 16-bit reciprocal table: round(65536 / a) for a in 2..255 (Module 8.2).
 * Eliminates 40-cycle divu.w in semi-transparent SrcOver (verified max_q=255, err<=1). */
const uint16_t aim_recip16_lut[256] = {
        0,     0, 32768, 21845, 16384, 13107, 10923,  9362,
     8192,  7282,  6554,  5958,  5461,  5041,  4681,  4369,
     4096,  3855,  3641,  3449,  3277,  3121,  2979,  2849,
     2731,  2621,  2521,  2427,  2341,  2260,  2185,  2114,
     2048,  1986,  1928,  1872,  1820,  1771,  1725,  1680,
     1638,  1598,  1560,  1524,  1489,  1456,  1425,  1394,
     1365,  1337,  1311,  1285,  1260,  1237,  1214,  1192,
     1170,  1150,  1130,  1111,  1092,  1074,  1057,  1040,
     1024,  1008,   993,   978,   964,   950,   936,   923,
      910,   898,   886,   874,   862,   851,   840,   830,
      819,   809,   799,   790,   780,   771,   762,   753,
      745,   736,   728,   720,   712,   705,   697,   690,
      683,   676,   669,   662,   655,   649,   643,   636,
      630,   624,   618,   612,   607,   601,   596,   590,
      585,   580,   575,   570,   565,   560,   555,   551,
      546,   542,   537,   533,   529,   524,   520,   516,
      512,   508,   504,   500,   496,   493,   489,   485,
      482,   478,   475,   471,   468,   465,   462,   458,
      455,   452,   449,   446,   443,   440,   437,   434,
      431,   428,   426,   423,   420,   417,   415,   412,
      410,   407,   405,   402,   400,   397,   395,   392,
      390,   388,   386,   383,   381,   379,   377,   374,
      372,   370,   368,   366,   364,   362,   360,   358,
      356,   354,   352,   350,   349,   347,   345,   343,
      341,   340,   338,   336,   334,   333,   331,   329,
      328,   326,   324,   323,   321,   320,   318,   317,
      315,   314,   312,   311,   309,   308,   306,   305,
      303,   302,   301,   299,   298,   297,   295,   294,
      293,   291,   290,   289,   287,   286,   285,   284,
      282,   281,   280,   279,   278,   277,   275,   274,
      273,   272,   271,   270,   269,   267,   266,   265,
      264,   263,   262,   261,   260,   259,   258,   257
};

#if defined(__AMIGA__) && defined(__m68k__)
extern void aim_m68k_blend_normal_255_row(AimPixel *dst, const AimPixel *src, int32_t count);
extern void aim_m68k_blend_normal_op_row(AimPixel *dst, const AimPixel *src, const uint8_t *mask,
                                         int32_t count, uint32_t opacity);
extern void aim_m68k_checker_row(AimPixel *dst, const AimPixel *src, int32_t count, int32_t x0, int32_t y);
extern void aim_m68k_blend_multiply_row(AimPixel *dst, const AimPixel *src, int32_t count, uint32_t opacity);

/* C fallback helper called only by aim_m68k_blend_multiply_row for rare 1<=da<=254 pixels */
void aim_c_blend_multiply_pixel(AimPixel *dst, uint32_t src_rgba, uint32_t sa) {
    uint32_t sr = (src_rgba >> 24) & 255U;
    uint32_t sg = (src_rgba >> 16) & 255U;
    uint32_t sb = (src_rgba >> 8)  & 255U;
    uint32_t da = dst->a;
    uint32_t dr = dst->r, dg = dst->g, db = dst->b;
    uint32_t br = div255_u32(dr * sr);
    uint32_t bg = div255_u32(dg * sg);
    uint32_t bb = div255_u32(db * sb);
    uint32_t inv_sa = 255U - sa;
    uint32_t out_a = sa + div255_u32(da * inv_sa);
    if (out_a > 0U) {
        uint32_t ws = sa * (255U - da), wb = sa * da, wd = inv_sa * da, den = out_a * 255U;
        dst->r = (uint8_t)((ws * sr + wb * br + wd * dr + (den >> 1)) / den);
        dst->g = (uint8_t)((ws * sg + wb * bg + wd * dg + (den >> 1)) / den);
        dst->b = (uint8_t)((ws * sb + wb * bb + wd * db + (den >> 1)) / den);
        dst->a = out_a > 255U ? 255U : (uint8_t)out_a;
    }
}
#endif

static inline int32_t iabs32(int32_t v) {
    return v < 0 ? -v : v;
}

/* Integer square root of 32-bit unsigned integer */
static uint32_t isqrt_u32(uint32_t n) {
    uint32_t res = 0;
    uint32_t bit = 1U << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

/* Fixed-point exp(-x) for x >= 0 in Q16.16, returning Q16.16 in [0, 65536].
 * Uses range reduction x = k*ln(2) + r, with 4-term minimax/Taylor on r in [0, ln2]. */
static uint32_t exp_neg_q16(uint32_t x_q16) {
    const uint32_t LN2_Q16 = 45426U; /* round(0.693147 * 65536) */
    if (x_q16 >= (12U << 16)) return 0;
    uint32_t k = x_q16 / LN2_Q16;
    uint32_t r = x_q16 - k * LN2_Q16; /* in [0, 45426) */

    /* exp(-r) ~= 1 - r + r^2/2 - r^3/6 + r^4/24 in Q16.16 */
    uint32_t r2 = (uint32_t)(((uint64_t)r * r) >> 16);
    uint32_t r3 = (uint32_t)(((uint64_t)r2 * r) >> 16);
    uint32_t r4 = (uint32_t)(((uint64_t)r3 * r) >> 16);

    int32_t val = 65536 - (int32_t)r + (int32_t)(r2 >> 1)
                  - (int32_t)(r3 / 6U) + (int32_t)(r4 / 24U);
    if (val < 0) val = 0;
    if (k >= 20U) return 0;
    return ((uint32_t)val) >> k;
}

/* Integer log2(x) in Q16.16 for x > 0 (x in Q16.16). */
static int32_t log2_q16(uint32_t x) {
    if (x == 0) return -(16 * 65536);
    int32_t ipart = 0;
    while (x >= (2U << 16)) { x >>= 1; ipart++; }
    while (x < (1U << 16))  { x <<= 1; ipart--; }

    /* Now x in [1.0, 2.0) in Q16.16; compute 16 fractional bits by squaring */
    int32_t frac = 0;
    for (int i = 15; i >= 0; i--) {
        x = (uint32_t)(((uint64_t)x * x) >> 16);
        if (x >= (2U << 16)) {
            x >>= 1;
            frac |= (1 << i);
        }
    }
    return (ipart * 65536) + frac;
}

/* Integer 2^y in Q16.16 for y in Q16.16 (clamped safely for gamma curves). */
static uint32_t exp2_q16(int32_t y) {
    if (y <= -(16 * 65536)) return 0;
    if (y >= (15 * 65536)) return (1U << 31);
    int32_t ipart = (y >= 0) ? (y / 65536) : -((-y + 65535) / 65536);
    uint32_t f = (uint32_t)(y - ipart * 65536); /* in [0, 65535] */

    /* 2^f = exp(f * ln2) */
    const uint32_t LN2_Q16 = 45426U;
    uint32_t r = (uint32_t)(((uint64_t)f * LN2_Q16) >> 16);
    uint32_t r2 = (uint32_t)(((uint64_t)r * r) >> 16);
    uint32_t r3 = (uint32_t)(((uint64_t)r2 * r) >> 16);
    uint32_t r4 = (uint32_t)(((uint64_t)r3 * r) >> 16);

    uint32_t val = 65536U + r + (r2 >> 1) + (r3 / 6U) + (r4 / 24U);
    if (ipart >= 0) {
        return val << ipart;
    } else {
        int32_t sh = -ipart;
        return sh >= 31 ? 0 : (val >> sh);
    }
}

static inline uint32_t blend_channel_int(uint32_t d, uint32_t s, AimBlendMode mode) {
    switch (mode) {
    case AIM_BLEND_NORMAL:
        return s;
    case AIM_BLEND_MULTIPLY:
        return div255_u32(d * s);
    case AIM_BLEND_SCREEN:
        return 255U - div255_u32((255U - d) * (255U - s));
    case AIM_BLEND_OVERLAY:
        if (d < 128U) {
            return div255_u32(2U * d * s);
        } else {
            return 255U - div255_u32(2U * (255U - d) * (255U - s));
        }
    case AIM_BLEND_DARKEN:
        return d < s ? d : s;
    case AIM_BLEND_LIGHTEN:
        return d > s ? d : s;
    case AIM_BLEND_ADD: {
        uint32_t v = d + s;
        return v > 255U ? 255U : v;
    }
    case AIM_BLEND_SUBTRACT:
        return d > s ? (d - s) : 0U;
    case AIM_BLEND_DIFFERENCE:
        return d > s ? (d - s) : (s - d);
    case AIM_BLEND_SOFT_LIGHT: {
        /* Pegtop smooth soft light: (1-d)*d*s + d*(1-(1-d)*(1-s)) */
        uint32_t mul = div255_u32(d * s);
        uint32_t scr = 255U - div255_u32((255U - d) * (255U - s));
        return div255_u32((255U - d) * mul + d * scr);
    }
    case AIM_BLEND_HARD_LIGHT:
        if (s < 128U) {
            return div255_u32(2U * d * s);
        } else {
            return 255U - div255_u32(2U * (255U - d) * (255U - s));
        }
    case AIM_BLEND_COLOR_DODGE:
        if (d == 0U) return 0U;
        if (s >= 255U) return 255U;
        {
            uint32_t v = (d * 255U) / (255U - s);
            return v > 255U ? 255U : v;
        }
    case AIM_BLEND_COLOR_BURN:
        if (d >= 255U) return 255U;
        if (s == 0U) return 0U;
        {
            uint32_t v = ((255U - d) * 255U) / s;
            return v >= 255U ? 0U : (255U - v);
        }
    case AIM_BLEND_EXCLUSION: {
        uint32_t p2 = 2U * div255_u32(d * s);
        uint32_t sum = d + s;
        return sum > p2 ? (sum - p2) : 0U;
    }
    default:
        return s;
    }
}

/* Non-separable PDF/Photoshop HSL-Luminance blend helpers (pure 32-bit integer) */
static inline int32_t blend_lum(int32_t r, int32_t g, int32_t b) {
    return (77 * r + 151 * g + 28 * b + 128) >> 8;
}

static inline int32_t blend_sat(int32_t r, int32_t g, int32_t b) {
    int32_t mx = r > g ? r : g; if (b > mx) mx = b;
    int32_t mn = r < g ? r : g; if (b < mn) mn = b;
    return mx - mn;
}

static void blend_clip_color(int32_t *r, int32_t *g, int32_t *b) {
    int32_t l = blend_lum(*r, *g, *b);
    int32_t mn = *r < *g ? *r : *g; if (*b < mn) mn = *b;
    int32_t mx = *r > *g ? *r : *g; if (*b > mx) mx = *b;
    if (mn < 0 && l > mn) {
        int32_t d = l - mn;
        *r = l + ((*r - l) * l) / d;
        *g = l + ((*g - l) * l) / d;
        *b = l + ((*b - l) * l) / d;
    }
    if (mx > 255 && mx > l) {
        int32_t d = mx - l;
        int32_t k = 255 - l;
        *r = l + ((*r - l) * k) / d;
        *g = l + ((*g - l) * k) / d;
        *b = l + ((*b - l) * k) / d;
    }
    if (*r < 0) *r = 0; else if (*r > 255) *r = 255;
    if (*g < 0) *g = 0; else if (*g > 255) *g = 255;
    if (*b < 0) *b = 0; else if (*b > 255) *b = 255;
}

static void blend_set_lum(int32_t *r, int32_t *g, int32_t *b, int32_t l) {
    int32_t d = l - blend_lum(*r, *g, *b);
    *r += d; *g += d; *b += d;
    blend_clip_color(r, g, b);
}

static void blend_set_sat(int32_t *r, int32_t *g, int32_t *b, int32_t s) {
    int32_t *pmin = r, *pmid = g, *pmax = b;
    if (*pmin > *pmid) { int32_t *t = pmin; pmin = pmid; pmid = t; }
    if (*pmid > *pmax) { int32_t *t = pmid; pmid = pmax; pmax = t; }
    if (*pmin > *pmid) { int32_t *t = pmin; pmin = pmid; pmid = t; }
    if (*pmax > *pmin) {
        int32_t span = *pmax - *pmin;
        *pmid = ((*pmid - *pmin) * s + (span >> 1)) / span;
        *pmax = s;
    } else {
        *pmid = 0;
        *pmax = 0;
    }
    *pmin = 0;
}

static void blend_nonsep_rgb(uint32_t dr, uint32_t dg, uint32_t db,
                             uint32_t sr, uint32_t sg, uint32_t sb,
                             AimBlendMode mode,
                             uint32_t *out_r, uint32_t *out_g, uint32_t *out_b) {
    int32_t r, g, b;
    if (mode == AIM_BLEND_HUE) {
        r = (int32_t)sr; g = (int32_t)sg; b = (int32_t)sb;
        blend_set_sat(&r, &g, &b, blend_sat((int32_t)dr, (int32_t)dg, (int32_t)db));
        blend_set_lum(&r, &g, &b, blend_lum((int32_t)dr, (int32_t)dg, (int32_t)db));
    } else if (mode == AIM_BLEND_SATURATION) {
        r = (int32_t)dr; g = (int32_t)dg; b = (int32_t)db;
        blend_set_sat(&r, &g, &b, blend_sat((int32_t)sr, (int32_t)sg, (int32_t)sb));
        blend_set_lum(&r, &g, &b, blend_lum((int32_t)dr, (int32_t)dg, (int32_t)db));
    } else if (mode == AIM_BLEND_COLOR) {
        r = (int32_t)sr; g = (int32_t)sg; b = (int32_t)sb;
        blend_set_lum(&r, &g, &b, blend_lum((int32_t)dr, (int32_t)dg, (int32_t)db));
    } else { /* AIM_BLEND_LUMINOSITY */
        r = (int32_t)dr; g = (int32_t)dg; b = (int32_t)db;
        blend_set_lum(&r, &g, &b, blend_lum((int32_t)sr, (int32_t)sg, (int32_t)sb));
    }
    *out_r = (uint32_t)r;
    *out_g = (uint32_t)g;
    *out_b = (uint32_t)b;
}

static void int_blend_row(AimPixel *dst, const AimPixel *src, const uint8_t *mask_row,
                          int32_t count, AimBlendMode mode, uint8_t opacity) {
    if (opacity == 0 || count <= 0) return;

    /*
     * 68020+ Hot Loop #1: Unmasked Normal blend at full opacity.
     * Uses 32-bit longword transfers for opaque/transparent pixels (single
     * movel on m68k!) and skips the blend-mode switch completely.
     */
    if (!mask_row && mode == AIM_BLEND_NORMAL && opacity == 255U) {
#if defined(__AMIGA__) && defined(__m68k__)
        aim_m68k_blend_normal_255_row(dst, src, count);
        return;
#else
        uint32_t *d32 = (uint32_t *)dst;
        const uint32_t *s32 = (const uint32_t *)src;
        for (int32_t i = 0; i < count; i++) {
            uint32_t sa = src[i].a;
            if (sa == 0U) continue;
            if (sa == 255U || dst[i].a == 0U) {
                d32[i] = s32[i];
                continue;
            }
            uint32_t da = dst[i].a;
            uint32_t inv_sa = 255U - sa;
            if (da == 255U) {
                dst[i].r = (uint8_t)div255_u32((uint32_t)src[i].r * sa + (uint32_t)dst[i].r * inv_sa);
                dst[i].g = (uint8_t)div255_u32((uint32_t)src[i].g * sa + (uint32_t)dst[i].g * inv_sa);
                dst[i].b = (uint8_t)div255_u32((uint32_t)src[i].b * sa + (uint32_t)dst[i].b * inv_sa);
            } else {
                uint32_t wd = div255_u32(da * inv_sa);
                uint32_t out_a = sa + wd;
                if (out_a == 1U) {
                    d32[i] = s32[i];
                } else if (out_a > 1U) {
                    uint32_t rec = aim_recip16_lut[out_a > 255U ? 255U : out_a];
                    dst[i].r = (uint8_t)((((uint32_t)src[i].r * sa + (uint32_t)dst[i].r * wd) * rec + 32768U) >> 16);
                    dst[i].g = (uint8_t)((((uint32_t)src[i].g * sa + (uint32_t)dst[i].g * wd) * rec + 32768U) >> 16);
                    dst[i].b = (uint8_t)((((uint32_t)src[i].b * sa + (uint32_t)dst[i].b * wd) * rec + 32768U) >> 16);
                    dst[i].a = out_a > 255U ? 255U : (uint8_t)out_a;
                }
            }
        }
        return;
#endif
    }

#if defined(__AMIGA__) && defined(__m68k__)
    if (mode == AIM_BLEND_NORMAL) {
        aim_m68k_blend_normal_op_row(dst, src, mask_row, count, (uint32_t)opacity);
        return;
    }
#endif

    /*
     * 68020+ Hot Loop #2: Unmasked Multiply & Screen without inner switch.
     */
    if (!mask_row && (mode == AIM_BLEND_MULTIPLY || mode == AIM_BLEND_SCREEN)) {
#if defined(__AMIGA__) && defined(__m68k__)
        if (mode == AIM_BLEND_MULTIPLY) {
            aim_m68k_blend_multiply_row(dst, src, count, (uint32_t)opacity);
            return;
        }
#endif
        const bool is_mul = (mode == AIM_BLEND_MULTIPLY);
        for (int32_t i = 0; i < count; i++) {
            uint32_t sa = src[i].a;
            if (sa == 0U) continue;
            if (opacity < 255U) {
                sa = div255_u32(sa * (uint32_t)opacity);
                if (sa == 0U) continue;
            }
            uint32_t da = dst[i].a;
            if (da == 0U) {
                dst[i].r = src[i].r; dst[i].g = src[i].g; dst[i].b = src[i].b;
                dst[i].a = (uint8_t)sa;
                continue;
            }
            uint32_t dr = dst[i].r, dg = dst[i].g, db = dst[i].b;
            uint32_t sr = src[i].r, sg = src[i].g, sb = src[i].b;
            uint32_t br, bg, bb;
            if (is_mul) {
                br = div255_u32(dr * sr);
                bg = div255_u32(dg * sg);
                bb = div255_u32(db * sb);
            } else {
                br = 255U - div255_u32((255U - dr) * (255U - sr));
                bg = 255U - div255_u32((255U - dg) * (255U - sg));
                bb = 255U - div255_u32((255U - db) * (255U - sb));
            }
            if (da == 255U) {
                if (sa == 255U) {
                    dst[i].r = (uint8_t)br; dst[i].g = (uint8_t)bg; dst[i].b = (uint8_t)bb;
                } else {
                    uint32_t inv_sa = 255U - sa;
                    dst[i].r = (uint8_t)div255_u32(br * sa + dr * inv_sa);
                    dst[i].g = (uint8_t)div255_u32(bg * sa + dg * inv_sa);
                    dst[i].b = (uint8_t)div255_u32(bb * sa + db * inv_sa);
                }
                continue;
            }
            uint32_t inv_sa = 255U - sa;
            uint32_t out_a = sa + div255_u32(da * inv_sa);
            if (out_a > 0U) {
                uint32_t ws = sa * (255U - da), wb = sa * da, wd = inv_sa * da, den = out_a * 255U;
                dst[i].r = (uint8_t)((ws * sr + wb * br + wd * dr + (den >> 1)) / den);
                dst[i].g = (uint8_t)((ws * sg + wb * bg + wd * dg + (den >> 1)) / den);
                dst[i].b = (uint8_t)((ws * sb + wb * bb + wd * db + (den >> 1)) / den);
                dst[i].a = out_a > 255U ? 255U : (uint8_t)out_a;
            }
        }
        return;
    }

    for (int32_t i = 0; i < count; i++) {
        uint32_t sa = src[i].a;
        if (sa == 0U) continue;
        if (mask_row) {
            uint32_t m = mask_row[i];
            if (m == 0U) continue;
            if (m < 255U) {
                sa = div255_u32(sa * m);
                if (sa == 0U) continue;
            }
        }
        if (opacity < 255U) {
            sa = div255_u32(sa * (uint32_t)opacity);
            if (sa == 0U) continue;
        }

        uint32_t sr = src[i].r;
        uint32_t sg = src[i].g;
        uint32_t sb = src[i].b;
        uint32_t da = dst[i].a;

        /* Fast path: destination is fully transparent */
        if (da == 0U) {
            dst[i].r = (uint8_t)sr;
            dst[i].g = (uint8_t)sg;
            dst[i].b = (uint8_t)sb;
            dst[i].a = (uint8_t)sa;
            continue;
        }

        uint32_t dr = dst[i].r;
        uint32_t dg = dst[i].g;
        uint32_t db = dst[i].b;

        uint32_t br, bg, bb;
        if (mode == AIM_BLEND_NORMAL) {
            br = sr; bg = sg; bb = sb;
        } else if (mode >= AIM_BLEND_HUE && mode <= AIM_BLEND_LUMINOSITY) {
            blend_nonsep_rgb(dr, dg, db, sr, sg, sb, mode, &br, &bg, &bb);
        } else {
            br = blend_channel_int(dr, sr, mode);
            bg = blend_channel_int(dg, sg, mode);
            bb = blend_channel_int(db, sb, mode);
        }

        /* Fast path: destination is fully opaque (very common on Background layer) */
        if (da == 255U) {
            if (sa == 255U) {
                dst[i].r = (uint8_t)br;
                dst[i].g = (uint8_t)bg;
                dst[i].b = (uint8_t)bb;
                dst[i].a = 255U;
            } else {
                uint32_t inv_sa = 255U - sa;
                dst[i].r = (uint8_t)div255_u32(br * sa + dr * inv_sa);
                dst[i].g = (uint8_t)div255_u32(bg * sa + dg * inv_sa);
                dst[i].b = (uint8_t)div255_u32(bb * sa + db * inv_sa);
                dst[i].a = 255U;
            }
            continue;
        }

        /* General translucent-over-translucent Porter-Duff + blend mode */
        uint32_t inv_sa = 255U - sa;
        uint32_t inv_da = 255U - da;
        uint32_t out_a = sa + div255_u32(da * inv_sa);
        if (out_a == 0U) {
            dst[i] = aim_rgba(0, 0, 0, 0);
            continue;
        }

        uint32_t w_src_only = sa * inv_da;
        uint32_t w_both     = sa * da;
        uint32_t w_dst_only = inv_sa * da;
        uint32_t denom      = out_a * 255U;

        uint32_t or_v = (w_src_only * sr + w_both * br + w_dst_only * dr + (denom >> 1)) / denom;
        uint32_t og_v = (w_src_only * sg + w_both * bg + w_dst_only * dg + (denom >> 1)) / denom;
        uint32_t ob_v = (w_src_only * sb + w_both * bb + w_dst_only * db + (denom >> 1)) / denom;

        dst[i].r = or_v > 255U ? 255U : (uint8_t)or_v;
        dst[i].g = og_v > 255U ? 255U : (uint8_t)og_v;
        dst[i].b = ob_v > 255U ? 255U : (uint8_t)ob_v;
        dst[i].a = out_a > 255U ? 255U : (uint8_t)out_a;
    }
}

static void int_composite_checker_row(AimPixel *dst, const AimPixel *src,
                                      int32_t count, int32_t x0, int32_t y) {
#if defined(__AMIGA__) && defined(__m68k__)
    aim_m68k_checker_row(dst, src, count, x0, y);
    return;
#else
    uint32_t cy = (uint32_t)(y >> 3) & 1U;
    uint32_t *d32 = (uint32_t *)dst;
    const uint32_t *s32 = (const uint32_t *)src;
    for (int32_t i = 0; i < count; i++) {
        uint32_t a = src[i].a;
        if (a == 255U) {
            d32[i] = s32[i];
            continue;
        }
        uint32_t cx = (uint32_t)((x0 + i) >> 3) & 1U;
        uint32_t chk = (cx ^ cy) ? 184U : 228U;
        if (a == 0U) {
            dst[i].r = (uint8_t)chk;
            dst[i].g = (uint8_t)chk;
            dst[i].b = (uint8_t)chk;
            dst[i].a = 255U;
        } else {
            uint32_t inv_a = 255U - a;
            dst[i].r = (uint8_t)div255_u32(src[i].r * a + chk * inv_a);
            dst[i].g = (uint8_t)div255_u32(src[i].g * a + chk * inv_a);
            dst[i].b = (uint8_t)div255_u32(src[i].b * a + chk * inv_a);
            dst[i].a = 255U;
        }
    }
#endif
}

static void int_build_brush_dab(uint8_t *alpha_buf, int32_t diameter,
                                uint8_t hardness, uint8_t flow) {
    if (diameter <= 1) {
        alpha_buf[0] = flow;
        return;
    }

    /* Coordinates in half-pixel fixed point (x2) to avoid fractions */
    int32_t center_x2 = diameter - 1;
    /* Scale radius up by 256 for smooth falloff.
     * Quadratic hardness curve (h^2) matches Photoshop/GIMP feel:
     *   0% hardness -> pure cubic airbrush falloff (1-t)^3 from center to rim
     *  50% hardness -> 25% solid core + medium-soft feather
     * 100% hardness -> crisp solid edge */
    uint32_t rad_fp8 = (uint32_t)diameter * 128U;
    uint32_t h_sq = ((uint32_t)hardness * (uint32_t)hardness + 127U) / 255U;
    uint32_t hard_fp8 = (rad_fp8 * h_sq) / 255U;
    uint32_t span = rad_fp8 > hard_fp8 ? (rad_fp8 - hard_fp8) : 1U;
    uint32_t h_mix = (uint32_t)hardness;
    uint32_t inv_h = 255U - h_mix;

    for (int32_t y = 0; y < diameter; y++) {
        int32_t dy = (y * 2) - center_x2;
        int32_t dy2 = dy * dy;
        for (int32_t x = 0; x < diameter; x++) {
            int32_t dx = (x * 2) - center_x2;
            uint32_t dist2 = (uint32_t)(dx * dx + dy2);
            /* dist in fp8 = sqrt(dist2) * 128 */
            uint32_t dist_fp8 = isqrt_u32(dist2 << 14); /* sqrt(d2 * 16384) = 128*sqrt(d2) */
            uint32_t alpha;
            if (dist_fp8 >= rad_fp8) {
                alpha = 0U;
            } else if (hardness == 255U || dist_fp8 <= hard_fp8) {
                alpha = 255U;
            } else {
                /* t in [0..256] where 0 = inner hard edge, 256 = outer edge */
                uint32_t t = ((dist_fp8 - hard_fp8) << 8) / span;
                if (t > 256U) t = 256U;
                uint32_t u = 256U - t;
                uint32_t u2 = (u * u) >> 8;
                uint32_t u3 = (u2 * u) >> 8;
                /* Soft airbrush profile u^3 blended with smoothstep 3u^2 - 2u^3 */
                uint32_t s_soft = u3;
                uint32_t s_hard = (3U * u2 > 2U * u3) ? (3U * u2 - 2U * u3) : 0U;
                if (s_hard > 256U) s_hard = 256U;
                uint32_t s = (s_soft * inv_h + s_hard * h_mix + 127U) / 255U;
                alpha = (s * 255U) >> 8;
                if (alpha > 255U) alpha = 255U;
            }
            alpha_buf[y * diameter + x] = (uint8_t)div255_u32(alpha * (uint32_t)flow);
        }
    }
}

static int32_t build_gauss_kernel_int(int32_t radius_fp8, uint32_t *weights, int32_t max_k) {
    if (radius_fp8 < 64) radius_fp8 = 64;
    int32_t k = (radius_fp8 * 3 + 255) >> 8;
    if (k < 1) k = 1;
    if (k > max_k) k = max_k;

    /* sigma = radius_fp8 / 256.0; 2*sigma^2 in Q16.16 = (radius_fp8^2) * 2 */
    uint64_t two_sig2 = 2ULL * (uint64_t)radius_fp8 * (uint64_t)radius_fp8;
    if (two_sig2 < 1024ULL) two_sig2 = 1024ULL;

    uint32_t sum = 0;
    for (int32_t i = -k; i <= k; i++) {
        uint64_t num = ((uint64_t)(i * i) << 16) << 16; /* i^2 in Q32 */
        uint32_t arg_q16 = (uint32_t)(num / two_sig2);
        uint32_t w = exp_neg_q16(arg_q16);
        weights[i + k] = w;
        sum += w;
    }
    if (sum == 0) sum = 1;
    /* Normalize to sum ~= 65536 */
    uint32_t norm_sum = 0;
    for (int32_t i = 0; i <= 2 * k; i++) {
        weights[i] = (uint32_t)(((uint64_t)weights[i] << 16) / sum);
        norm_sum += weights[i];
    }
    if (norm_sum < 65536U) {
        weights[k] += (65536U - norm_sum);
    }
    return k;
}

/* Q14 symmetric true Gaussian kernel (sum == 16384):
 * Max weighted channel sum = 16384 * 255 * 255 = 1,065,369,600 < 2^32,
 * allowing 100% pure 32-bit math (ZERO 64-bit __muldi3/__udivdi3!) + 2x fewer multiplies! */
static int32_t build_gauss_kernel_q14(int32_t radius_fp8, uint32_t *half_w, int32_t max_k) {
    uint32_t full[65];
    int32_t k = build_gauss_kernel_int(radius_fp8, full, max_k);
    uint32_t sum = 0;
    half_w[0] = (full[k] + 2U) >> 2;
    sum += half_w[0];
    for (int32_t i = 1; i <= k; i++) {
        half_w[i] = (full[k + i] + 2U) >> 2;
        sum += half_w[i] * 2U;
    }
    if (sum < 16384U) half_w[0] += (16384U - sum);
    else if (sum > 16384U && half_w[0] > (sum - 16384U)) half_w[0] -= (sum - 16384U);
    return k;
}

static void int_gaussian_blur_h(AimPixel *dst, const AimPixel *src,
                                int32_t w, int32_t h, int32_t radius_fp8) {
    uint32_t hw[33];
    int32_t k = build_gauss_kernel_q14(radius_fp8, hw, 32);

    for (int32_t y = 0; y < h; y++) {
        const AimPixel *srow = src + (size_t)y * (size_t)w;
        AimPixel *drow = dst + (size_t)y * (size_t)w;

        bool row_opaque = true;
        for (int32_t x = 0; x < w; x++) {
            if (srow[x].a != 255U) { row_opaque = false; break; }
        }

        if (row_opaque) {
            /* True Gaussian opaque fast path: 2x fewer multiplies (symmetric), ZERO divisions,
             * branch-free interior loop! */
            int32_t x_mid0 = k < w ? k : w;
            int32_t x_mid1 = (w - k) > x_mid0 ? (w - k) : x_mid0;
            for (int32_t x = 0; x < x_mid0; x++) {
                uint32_t w0 = hw[0];
                uint32_t ar = w0 * (uint32_t)srow[x].r;
                uint32_t ag = w0 * (uint32_t)srow[x].g;
                uint32_t ab = w0 * (uint32_t)srow[x].b;
                for (int32_t i = 1; i <= k; i++) {
                    int32_t xl = x - i; if (xl < 0) xl = 0;
                    int32_t xr = x + i; if (xr >= w) xr = w - 1;
                    uint32_t wt = hw[i];
                    ar += wt * ((uint32_t)srow[xl].r + (uint32_t)srow[xr].r);
                    ag += wt * ((uint32_t)srow[xl].g + (uint32_t)srow[xr].g);
                    ab += wt * ((uint32_t)srow[xl].b + (uint32_t)srow[xr].b);
                }
                drow[x] = aim_rgba((uint8_t)((ar + 8192U) >> 14),
                                   (uint8_t)((ag + 8192U) >> 14),
                                   (uint8_t)((ab + 8192U) >> 14), 255);
            }
            for (int32_t x = x_mid0; x < x_mid1; x++) {
                const AimPixel *pc = srow + x;
                uint32_t w0 = hw[0];
                uint32_t ar = w0 * (uint32_t)pc->r;
                uint32_t ag = w0 * (uint32_t)pc->g;
                uint32_t ab = w0 * (uint32_t)pc->b;
                for (int32_t i = 1; i <= k; i++) {
                    uint32_t wt = hw[i];
                    ar += wt * ((uint32_t)pc[-i].r + (uint32_t)pc[i].r);
                    ag += wt * ((uint32_t)pc[-i].g + (uint32_t)pc[i].g);
                    ab += wt * ((uint32_t)pc[-i].b + (uint32_t)pc[i].b);
                }
                drow[x] = aim_rgba((uint8_t)((ar + 8192U) >> 14),
                                   (uint8_t)((ag + 8192U) >> 14),
                                   (uint8_t)((ab + 8192U) >> 14), 255);
            }
            for (int32_t x = x_mid1; x < w; x++) {
                uint32_t w0 = hw[0];
                uint32_t ar = w0 * (uint32_t)srow[x].r;
                uint32_t ag = w0 * (uint32_t)srow[x].g;
                uint32_t ab = w0 * (uint32_t)srow[x].b;
                for (int32_t i = 1; i <= k; i++) {
                    int32_t xl = x - i; if (xl < 0) xl = 0;
                    int32_t xr = x + i; if (xr >= w) xr = w - 1;
                    uint32_t wt = hw[i];
                    ar += wt * ((uint32_t)srow[xl].r + (uint32_t)srow[xr].r);
                    ag += wt * ((uint32_t)srow[xl].g + (uint32_t)srow[xr].g);
                    ab += wt * ((uint32_t)srow[xl].b + (uint32_t)srow[xr].b);
                }
                drow[x] = aim_rgba((uint8_t)((ar + 8192U) >> 14),
                                   (uint8_t)((ag + 8192U) >> 14),
                                   (uint8_t)((ab + 8192U) >> 14), 255);
            }
        } else {
            /* Alpha-weighted true Gaussian in pure 32-bit math (ZERO 64-bit math!) */
            for (int32_t x = 0; x < w; x++) {
                uint32_t wa0 = hw[0] * (uint32_t)srow[x].a;
                uint32_t acc_r = (uint32_t)srow[x].r * wa0;
                uint32_t acc_g = (uint32_t)srow[x].g * wa0;
                uint32_t acc_b = (uint32_t)srow[x].b * wa0;
                uint32_t acc_a = wa0;
                for (int32_t i = 1; i <= k; i++) {
                    int32_t xl = x - i; if (xl < 0) xl = 0;
                    int32_t xr = x + i; if (xr >= w) xr = w - 1;
                    uint32_t wt = hw[i];
                    AimPixel pl = srow[xl], pr = srow[xr];
                    if (pl.a) {
                        uint32_t wa = wt * (uint32_t)pl.a;
                        acc_r += (uint32_t)pl.r * wa;
                        acc_g += (uint32_t)pl.g * wa;
                        acc_b += (uint32_t)pl.b * wa;
                        acc_a += wa;
                    }
                    if (pr.a) {
                        uint32_t wa = wt * (uint32_t)pr.a;
                        acc_r += (uint32_t)pr.r * wa;
                        acc_g += (uint32_t)pr.g * wa;
                        acc_b += (uint32_t)pr.b * wa;
                        acc_a += wa;
                    }
                }
                if (acc_a == 0U) {
                    drow[x] = aim_rgba(0, 0, 0, 0);
                } else {
                    uint32_t out_a = (acc_a + 8192U) >> 14;
                    if (out_a > 255U) out_a = 255U;
                    uint32_t half_a = acc_a >> 1;
                    uint32_t r = (acc_r + half_a) / acc_a;
                    uint32_t g = (acc_g + half_a) / acc_a;
                    uint32_t b = (acc_b + half_a) / acc_a;
                    drow[x] = aim_rgba(r > 255U ? 255U : (uint8_t)r,
                                       g > 255U ? 255U : (uint8_t)g,
                                       b > 255U ? 255U : (uint8_t)b,
                                       (uint8_t)out_a);
                }
            }
        }
    }
}

static void int_gaussian_blur_v(AimPixel *dst, const AimPixel *src,
                                int32_t w, int32_t h, int32_t radius_fp8) {
    uint32_t hw[33];
    int32_t k = build_gauss_kernel_q14(radius_fp8, hw, 32);

    bool all_opaque = true;
    size_t total = (size_t)w * (size_t)h;
    for (size_t idx = 0; idx < total; idx++) {
        if (src[idx].a != 255U) { all_opaque = false; break; }
    }

    if (all_opaque) {
        /* Row-major vertical pass for L1 cache locality + symmetric kernel folding + ZERO divisions! */
        for (int32_t y = 0; y < h; y++) {
            AimPixel *drow = dst + (size_t)y * (size_t)w;
            const AimPixel *rows_l[33], *rows_r[33];
            const AimPixel *row_c = src + (size_t)y * (size_t)w;
            for (int32_t i = 1; i <= k; i++) {
                int32_t yl = y - i; if (yl < 0) yl = 0;
                int32_t yr = y + i; if (yr >= h) yr = h - 1;
                rows_l[i] = src + (size_t)yl * (size_t)w;
                rows_r[i] = src + (size_t)yr * (size_t)w;
            }
            uint32_t w0 = hw[0];
            for (int32_t x = 0; x < w; x++) {
                uint32_t ar = w0 * (uint32_t)row_c[x].r;
                uint32_t ag = w0 * (uint32_t)row_c[x].g;
                uint32_t ab = w0 * (uint32_t)row_c[x].b;
                for (int32_t i = 1; i <= k; i++) {
                    uint32_t wt = hw[i];
                    ar += wt * ((uint32_t)rows_l[i][x].r + (uint32_t)rows_r[i][x].r);
                    ag += wt * ((uint32_t)rows_l[i][x].g + (uint32_t)rows_r[i][x].g);
                    ab += wt * ((uint32_t)rows_l[i][x].b + (uint32_t)rows_r[i][x].b);
                }
                drow[x] = aim_rgba((uint8_t)((ar + 8192U) >> 14),
                                   (uint8_t)((ag + 8192U) >> 14),
                                   (uint8_t)((ab + 8192U) >> 14), 255);
            }
        }
        return;
    }

    /* Alpha-weighted vertical true Gaussian in pure 32-bit math (row-major pointers precomputed!) */
    for (int32_t y = 0; y < h; y++) {
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        const AimPixel *rows_l[33], *rows_r[33];
        const AimPixel *row_c = src + (size_t)y * (size_t)w;
        for (int32_t i = 1; i <= k; i++) {
            int32_t yl = y - i; if (yl < 0) yl = 0;
            int32_t yr = y + i; if (yr >= h) yr = h - 1;
            rows_l[i] = src + (size_t)yl * (size_t)w;
            rows_r[i] = src + (size_t)yr * (size_t)w;
        }
        uint32_t w0 = hw[0];
        for (int32_t x = 0; x < w; x++) {
            uint32_t wa0 = w0 * (uint32_t)row_c[x].a;
            uint32_t acc_r = (uint32_t)row_c[x].r * wa0;
            uint32_t acc_g = (uint32_t)row_c[x].g * wa0;
            uint32_t acc_b = (uint32_t)row_c[x].b * wa0;
            uint32_t acc_a = wa0;
            for (int32_t i = 1; i <= k; i++) {
                uint32_t wt = hw[i];
                AimPixel pl = rows_l[i][x], pr = rows_r[i][x];
                if (pl.a) {
                    uint32_t wa = wt * (uint32_t)pl.a;
                    acc_r += (uint32_t)pl.r * wa;
                    acc_g += (uint32_t)pl.g * wa;
                    acc_b += (uint32_t)pl.b * wa;
                    acc_a += wa;
                }
                if (pr.a) {
                    uint32_t wa = wt * (uint32_t)pr.a;
                    acc_r += (uint32_t)pr.r * wa;
                    acc_g += (uint32_t)pr.g * wa;
                    acc_b += (uint32_t)pr.b * wa;
                    acc_a += wa;
                }
            }
            if (acc_a == 0U) {
                drow[x] = aim_rgba(0, 0, 0, 0);
            } else {
                uint32_t out_a = (acc_a + 8192U) >> 14;
                if (out_a > 255U) out_a = 255U;
                uint32_t half_a = acc_a >> 1;
                uint32_t r = (acc_r + half_a) / acc_a;
                uint32_t g = (acc_g + half_a) / acc_a;
                uint32_t b = (acc_b + half_a) / acc_a;
                drow[x] = aim_rgba(r > 255U ? 255U : (uint8_t)r,
                                   g > 255U ? 255U : (uint8_t)g,
                                   b > 255U ? 255U : (uint8_t)b,
                                   (uint8_t)out_a);
            }
        }
    }
}

static void int_adjust_bc(AimPixel *pixels, int32_t count,
                          int32_t brightness, int32_t contrast) {
    if (brightness < -100) brightness = -100;
    if (brightness > 100)  brightness = 100;
    if (contrast < -100)   contrast = -100;
    if (contrast > 100)    contrast = 100;

    /* Contrast factor in Q8.8: ((259 * (c + 255)) / (255 * (259 - c))) */
    int32_t c_scaled = (contrast * 255) / 100;
    int32_t factor_q8 = (259 * (c_scaled + 255) * 256) / (255 * (259 - c_scaled));
    int32_t b_offset = (brightness * 255) / 100;

    uint8_t lut[256];
    for (int32_t i = 0; i < 256; i++) {
        int32_t v = (((i - 128) * factor_q8) / 256) + 128 + b_offset;
        lut[i] = aim_clamp_u8(v);
    }

    for (int32_t i = 0; i < count; i++) {
        pixels[i].r = lut[pixels[i].r];
        pixels[i].g = lut[pixels[i].g];
        pixels[i].b = lut[pixels[i].b];
    }
}

static int32_t hue_to_rgb_q12(int32_t p, int32_t q, int32_t t) {
    if (t < 0) t += 4096;
    if (t >= 4096) t -= 4096;
    if (t < 683)  return p + (((q - p) * 6 * t) / 4096);
    if (t < 2048) return q;
    if (t < 2731) return p + (((q - p) * (2731 - t) * 6) / 4096);
    return p;
}

static void int_adjust_hsl(AimPixel *pixels, int32_t count,
                           int32_t hue_deg, int32_t sat_pct, int32_t light_pct) {
    int32_t h_shift = ((hue_deg % 360) + 360) % 360;
    int32_t h_shift_q12 = (h_shift * 4096) / 360;

    for (int32_t i = 0; i < count; i++) {
        int32_t r = ((int32_t)pixels[i].r << 12) / 255;
        int32_t g = ((int32_t)pixels[i].g << 12) / 255;
        int32_t b = ((int32_t)pixels[i].b << 12) / 255;

        int32_t max_c = r > g ? (r > b ? r : b) : (g > b ? g : b);
        int32_t min_c = r < g ? (r < b ? r : b) : (g < b ? g : b);
        int32_t d = max_c - min_c;
        int32_t l = (max_c + min_c) >> 1;
        int32_t h = 0, s = 0;

        if (d > 0) {
            int32_t denom = l > 2048 ? (8192 - max_c - min_c) : (max_c + min_c);
            if (denom > 0) s = (d * 4096) / denom;
            if (max_c == r) {
                h = ((g - b) * 4096) / (6 * d);
                if (g < b) h += 4096;
            } else if (max_c == g) {
                h = ((b - r) * 4096) / (6 * d) + 1365;
            } else {
                h = ((r - g) * 4096) / (6 * d) + 2731;
            }
        }

        h = (h + h_shift_q12) % 4096;
        if (h < 0) h += 4096;
        s = s + (s * sat_pct) / 100;
        if (s < 0) s = 0;
        if (s > 4096) s = 4096;

        l = l + (light_pct * 4096) / 100;
        if (l < 0) l = 0;
        if (l > 4096) l = 4096;

        int32_t out_r, out_g, out_b;
        if (s == 0) {
            out_r = out_g = out_b = l;
        } else {
            int32_t q = l < 2048 ? ((l * (4096 + s)) / 4096)
                                 : (l + s - ((l * s) / 4096));
            int32_t p = 2 * l - q;
            out_r = hue_to_rgb_q12(p, q, h + 1365);
            out_g = hue_to_rgb_q12(p, q, h);
            out_b = hue_to_rgb_q12(p, q, h - 1365);
        }

        pixels[i].r = aim_clamp_u8((out_r * 255 + 2048) / 4096);
        pixels[i].g = aim_clamp_u8((out_g * 255 + 2048) / 4096);
        pixels[i].b = aim_clamp_u8((out_b * 255 + 2048) / 4096);
    }
}

static void int_adjust_levels(AimPixel *pixels, int32_t count,
                              uint8_t in_black, uint8_t in_white,
                              int32_t gamma_x100,
                              uint8_t out_black, uint8_t out_white) {
    if (in_white <= in_black) in_white = (uint8_t)(in_black < 255 ? in_black + 1 : 255);
    if (gamma_x100 < 10) gamma_x100 = 10;
    if (gamma_x100 > 1000) gamma_x100 = 1000;

    /* inv_gamma in Q16.16 = (100 << 16) / gamma_x100 */
    int32_t inv_gamma_q16 = (100 << 16) / gamma_x100;
    int32_t in_span = (int32_t)in_white - (int32_t)in_black;
    int32_t out_span = (int32_t)out_white - (int32_t)out_black;

    uint8_t lut[256];
    for (int32_t i = 0; i < 256; i++) {
        int32_t norm_q16;
        if (i <= in_black) {
            norm_q16 = 0;
        } else if (i >= in_white) {
            norm_q16 = 65536;
        } else {
            norm_q16 = ((i - (int32_t)in_black) << 16) / in_span;
            if (gamma_x100 != 100) {
                int32_t lg = log2_q16((uint32_t)norm_q16);
                int32_t prod = (int32_t)(((int64_t)lg * inv_gamma_q16) >> 16);
                norm_q16 = (int32_t)exp2_q16(prod);
                if (norm_q16 > 65536) norm_q16 = 65536;
            }
        }
        int32_t mapped = (int32_t)out_black + ((out_span * norm_q16 + 32768) >> 16);
        lut[i] = aim_clamp_u8(mapped);
    }

    for (int32_t i = 0; i < count; i++) {
        pixels[i].r = lut[pixels[i].r];
        pixels[i].g = lut[pixels[i].g];
        pixels[i].b = lut[pixels[i].b];
    }
}

static void int_convolve_3x3(AimPixel *dst, const AimPixel *src,
                             int32_t w, int32_t h,
                             const int32_t kernel[9], int32_t divisor, int32_t bias) {
    if (divisor == 0) divisor = 1;
    for (int32_t y = 0; y < h; y++) {
        int32_t y0 = y > 0 ? y - 1 : 0;
        int32_t y2 = y + 1 < h ? y + 1 : h - 1;
        for (int32_t x = 0; x < w; x++) {
            int32_t x0 = x > 0 ? x - 1 : 0;
            int32_t x2 = x + 1 < w ? x + 1 : w - 1;

            AimPixel p[9] = {
                src[y0 * w + x0], src[y0 * w + x], src[y0 * w + x2],
                src[y  * w + x0], src[y  * w + x], src[y  * w + x2],
                src[y2 * w + x0], src[y2 * w + x], src[y2 * w + x2]
            };

            int32_t r = 0, g = 0, b = 0;
            for (int k = 0; k < 9; k++) {
                r += (int32_t)p[k].r * kernel[k];
                g += (int32_t)p[k].g * kernel[k];
                b += (int32_t)p[k].b * kernel[k];
            }
            r = r / divisor + bias;
            g = g / divisor + bias;
            b = b / divisor + bias;
            (void)iabs32;
            dst[y * w + x] = aim_rgba(aim_clamp_u8(r), aim_clamp_u8(g),
                                      aim_clamp_u8(b), p[4].a);
        }
    }
}

static void int_gaussian_blur_u8_h(uint8_t *dst, const uint8_t *src,
                                   int32_t w, int32_t h, int32_t radius_fp8) {
    uint32_t weights[65];
    int32_t k = build_gauss_kernel_int(radius_fp8, weights, 32);

    for (int32_t y = 0; y < h; y++) {
        const uint8_t *srow = src + (size_t)y * (size_t)w;
        uint8_t *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            uint32_t acc = 0;
            for (int32_t i = -k; i <= k; i++) {
                int32_t sx = x + i;
                if (sx < 0) sx = 0;
                else if (sx >= w) sx = w - 1;
                acc += weights[i + k] * (uint32_t)srow[sx];
            }
            uint32_t v = (acc + 32768U) >> 16;
            drow[x] = v > 255U ? 255U : (uint8_t)v;
        }
    }
}

static void int_gaussian_blur_u8_v(uint8_t *dst, const uint8_t *src,
                                   int32_t w, int32_t h, int32_t radius_fp8) {
    uint32_t weights[65];
    int32_t k = build_gauss_kernel_int(radius_fp8, weights, 32);

    for (int32_t y = 0; y < h; y++) {
        uint8_t *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            uint32_t acc = 0;
            for (int32_t i = -k; i <= k; i++) {
                int32_t sy = y + i;
                if (sy < 0) sy = 0;
                else if (sy >= h) sy = h - 1;
                acc += weights[i + k] * (uint32_t)src[(size_t)sy * (size_t)w + (size_t)x];
            }
            uint32_t v = (acc + 32768U) >> 16;
            drow[x] = v > 255U ? 255U : (uint8_t)v;
        }
    }
}

/* Pure 32-bit zero-division Q16.16 sine via 362-byte 0.5-deg quarter-wave LUT (max err 1/65536 = 0.0015%) */
static const uint16_t AIM_SIN_Q16[181] = {
        0,   572,  1144,  1716,  2287,  2859,  3430,  4001,  4572,  5142,
     5712,  6281,  6850,  7419,  7987,  8554,  9121,  9687, 10252, 10817,
    11380, 11943, 12505, 13066, 13626, 14185, 14742, 15299, 15855, 16409,
    16962, 17514, 18064, 18613, 19161, 19707, 20252, 20795, 21336, 21876,
    22415, 22951, 23486, 24019, 24550, 25080, 25607, 26132, 26656, 27177,
    27697, 28214, 28729, 29242, 29753, 30261, 30767, 31271, 31772, 32271,
    32768, 33262, 33754, 34242, 34729, 35212, 35693, 36172, 36647, 37120,
    37590, 38057, 38521, 38982, 39441, 39896, 40348, 40797, 41243, 41686,
    42126, 42562, 42995, 43425, 43852, 44275, 44695, 45112, 45525, 45935,
    46341, 46744, 47143, 47538, 47930, 48318, 48703, 49084, 49461, 49834,
    50203, 50569, 50931, 51289, 51643, 51993, 52339, 52682, 53020, 53354,
    53684, 54010, 54332, 54650, 54963, 55273, 55578, 55879, 56175, 56468,
    56756, 57040, 57319, 57594, 57865, 58131, 58393, 58650, 58903, 59152,
    59396, 59635, 59870, 60100, 60326, 60547, 60764, 60976, 61183, 61386,
    61584, 61777, 61966, 62149, 62328, 62503, 62672, 62837, 62997, 63152,
    63303, 63449, 63589, 63725, 63856, 63983, 64104, 64220, 64332, 64439,
    64540, 64637, 64729, 64816, 64898, 64975, 65048, 65115, 65177, 65234,
    65287, 65334, 65376, 65414, 65446, 65474, 65496, 65514, 65526, 65534,
    65535
};

static int32_t int_sin_deg10_q16(int32_t deg_x10) {
    if (deg_x10 < 0 || deg_x10 >= 3600) {
        if (deg_x10 >= -3600 && deg_x10 < 0) deg_x10 += 3600;
        else if (deg_x10 >= 3600 && deg_x10 < 7200) deg_x10 -= 3600;
        else {
            deg_x10 %= 3600;
            if (deg_x10 < 0) deg_x10 += 3600;
        }
    }
    int32_t sign = 1;
    if (deg_x10 >= 1800) { deg_x10 -= 1800; sign = -1; }
    if (deg_x10 > 900)   { deg_x10 = 1800 - deg_x10; }
    uint32_t val;
    if (deg_x10 == 900) {
        val = 65536U;
    } else {
        uint32_t idx = ((uint32_t)deg_x10 * 13108U) >> 16;
        uint32_t rem = (uint32_t)deg_x10 - idx * 5U;
        uint32_t s0  = AIM_SIN_Q16[idx];
        uint32_t s1  = (idx + 1U >= 180U) ? 65536U : (uint32_t)AIM_SIN_Q16[idx + 1U];
        val = s0 + ((((s1 - s0) * rem) * 13107U + 32768U) >> 16);
    }
    return (sign < 0) ? -(int32_t)val : (int32_t)val;
}

static inline AimPixel bilerp_premul_int(AimPixel p00, AimPixel p10,
                                         AimPixel p01, AimPixel p11,
                                         uint32_t fx_q8, uint32_t fy_q8) {
    uint32_t ifx = 256U - fx_q8;
    uint32_t ify = 256U - fy_q8;
    uint32_t b00 = ifx * ify;
    uint32_t b10 = fx_q8 * ify;
    uint32_t b01 = ifx * fy_q8;
    uint32_t b11 = fx_q8 * fy_q8;

    /* Opaque 4-corner fast path: b00+b10+b01+b11 == 65536 exactly, zero divisions! */
    if ((p00.a & p10.a & p01.a & p11.a) == 255U) {
        uint32_t r = (p00.r * b00 + p10.r * b10 + p01.r * b01 + p11.r * b11 + 32768U) >> 16;
        uint32_t g = (p00.g * b00 + p10.g * b10 + p01.g * b01 + p11.g * b11 + 32768U) >> 16;
        uint32_t b = (p00.b * b00 + p10.b * b10 + p01.b * b01 + p11.b * b11 + 32768U) >> 16;
        return aim_rgba((uint8_t)r, (uint8_t)g, (uint8_t)b, 255);
    }

    uint32_t w00 = b00 >> 8;
    uint32_t w10 = b10 >> 8;
    uint32_t w01 = b01 >> 8;
    uint32_t w11 = b11 >> 8;
    uint32_t wa00 = w00 * p00.a;
    uint32_t wa10 = w10 * p10.a;
    uint32_t wa01 = w01 * p01.a;
    uint32_t wa11 = w11 * p11.a;
    uint32_t sum_a = wa00 + wa10 + wa01 + wa11;

    uint32_t out_a = (sum_a + 128U) >> 8;
    if (out_a > 255U) out_a = 255U;
    if (sum_a == 0U) return aim_rgba(0, 0, 0, 0);

    uint32_t r = (p00.r * wa00 + p10.r * wa10 + p01.r * wa01 + p11.r * wa11 + (sum_a >> 1)) / sum_a;
    uint32_t g = (p00.g * wa00 + p10.g * wa10 + p01.g * wa01 + p11.g * wa11 + (sum_a >> 1)) / sum_a;
    uint32_t b = (p00.b * wa00 + p10.b * wa10 + p01.b * wa01 + p11.b * wa11 + (sum_a >> 1)) / sum_a;
    return aim_rgba(r > 255U ? 255U : (uint8_t)r,
                    g > 255U ? 255U : (uint8_t)g,
                    b > 255U ? 255U : (uint8_t)b,
                    (uint8_t)out_a);
}

static inline AimPixel sample_transparent_int(const AimPixel *src, int32_t w, int32_t h, int32_t x, int32_t y) {
    if (x < 0 || y < 0 || x >= w || y >= h) return aim_rgba(0, 0, 0, 0);
    return src[(size_t)y * (size_t)w + (size_t)x];
}

static void int_rotate_bilinear(AimPixel *dst, const AimPixel *src,
                                int32_t w, int32_t h, int32_t angle_deg_x10) {
    int32_t sin_q16 = int_sin_deg10_q16(angle_deg_x10);
    int32_t cos_q16 = int_sin_deg10_q16(angle_deg_x10 + 900);

    /* Center in Q16.16 = (w - 1) / 2 */
    int64_t cx_q16 = (int64_t)(w - 1) * 32768LL;
    int64_t cy_q16 = (int64_t)(h - 1) * 32768LL;

    for (int32_t y = 0; y < h; y++) {
        int64_t dy_q16 = ((int64_t)y * 65536LL) - cy_q16;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            int64_t dx_q16 = ((int64_t)x * 65536LL) - cx_q16;
            /* Inverse rotation to find source sample coordinate */
            int64_t sx_q16 = cx_q16 + ((dx_q16 * cos_q16 + dy_q16 * sin_q16) >> 16);
            int64_t sy_q16 = cy_q16 + ((-dx_q16 * sin_q16 + dy_q16 * cos_q16) >> 16);

            int32_t x0 = (sx_q16 >= 0) ? (int32_t)(sx_q16 / 65536LL) : -(int32_t)((-sx_q16 + 65535LL) / 65536LL);
            int32_t y0 = (sy_q16 >= 0) ? (int32_t)(sy_q16 / 65536LL) : -(int32_t)((-sy_q16 + 65535LL) / 65536LL);
            if (x0 < -1 || y0 < -1 || x0 >= w || y0 >= h) {
                drow[x] = aim_rgba(0, 0, 0, 0);
                continue;
            }
            uint32_t fx = (uint32_t)((sx_q16 - (int64_t)x0 * 65536LL) >> 8);
            uint32_t fy = (uint32_t)((sy_q16 - (int64_t)y0 * 65536LL) >> 8);
            AimPixel p00 = sample_transparent_int(src, w, h, x0,     y0);
            AimPixel p10 = sample_transparent_int(src, w, h, x0 + 1, y0);
            AimPixel p01 = sample_transparent_int(src, w, h, x0,     y0 + 1);
            AimPixel p11 = sample_transparent_int(src, w, h, x0 + 1, y0 + 1);
            drow[x] = bilerp_premul_int(p00, p10, p01, p11, fx, fy);
        }
    }
}

static void int_resize_bilinear(AimPixel *dst, int32_t dst_w, int32_t dst_h,
                                const AimPixel *src, int32_t src_w, int32_t src_h) {
    if (dst_w <= 0 || dst_h <= 0 || src_w <= 0 || src_h <= 0) return;

    int64_t step_x = ((int64_t)src_w * 65536LL) / dst_w;
    int64_t step_y = ((int64_t)src_h * 65536LL) / dst_h;

    for (int32_t y = 0; y < dst_h; y++) {
        int64_t sy_q16 = (y * step_y) + (step_y / 2) - 32768LL;
        if (sy_q16 < 0) sy_q16 = 0;
        int64_t max_y = (int64_t)(src_h - 1) * 65536LL;
        if (sy_q16 > max_y) sy_q16 = max_y;

        int32_t y0 = (int32_t)(sy_q16 >> 16);
        int32_t y1 = y0 + 1 < src_h ? y0 + 1 : src_h - 1;
        uint32_t fy = (uint32_t)((sy_q16 & 65535LL) >> 8);

        const AimPixel *row0 = src + (size_t)y0 * (size_t)src_w;
        const AimPixel *row1 = src + (size_t)y1 * (size_t)src_w;
        AimPixel *drow = dst + (size_t)y * (size_t)dst_w;

        for (int32_t x = 0; x < dst_w; x++) {
            int64_t sx_q16 = (x * step_x) + (step_x / 2) - 32768LL;
            if (sx_q16 < 0) sx_q16 = 0;
            int64_t max_x = (int64_t)(src_w - 1) * 65536LL;
            if (sx_q16 > max_x) sx_q16 = max_x;

            int32_t x0 = (int32_t)(sx_q16 >> 16);
            int32_t x1 = x0 + 1 < src_w ? x0 + 1 : src_w - 1;
            uint32_t fx = (uint32_t)((sx_q16 & 65535LL) >> 8);
            drow[x] = bilerp_premul_int(row0[x0], row0[x1], row1[x0], row1[x1], fx, fy);
        }
    }
}

static void int_resize_u8_bilinear(uint8_t *dst, int32_t dst_w, int32_t dst_h,
                                   const uint8_t *src, int32_t src_w, int32_t src_h) {
    if (dst_w <= 0 || dst_h <= 0 || src_w <= 0 || src_h <= 0) return;

    int64_t step_x = ((int64_t)src_w * 65536LL) / dst_w;
    int64_t step_y = ((int64_t)src_h * 65536LL) / dst_h;

    for (int32_t y = 0; y < dst_h; y++) {
        int64_t sy_q16 = (y * step_y) + (step_y / 2) - 32768LL;
        if (sy_q16 < 0) sy_q16 = 0;
        int64_t max_y = (int64_t)(src_h - 1) * 65536LL;
        if (sy_q16 > max_y) sy_q16 = max_y;

        int32_t y0 = (int32_t)(sy_q16 >> 16);
        int32_t y1 = y0 + 1 < src_h ? y0 + 1 : src_h - 1;
        uint32_t fy = (uint32_t)((sy_q16 & 65535LL) >> 8);
        uint32_t ify = 256U - fy;

        const uint8_t *row0 = src + (size_t)y0 * (size_t)src_w;
        const uint8_t *row1 = src + (size_t)y1 * (size_t)src_w;
        uint8_t *drow = dst + (size_t)y * (size_t)dst_w;

        for (int32_t x = 0; x < dst_w; x++) {
            int64_t sx_q16 = (x * step_x) + (step_x / 2) - 32768LL;
            if (sx_q16 < 0) sx_q16 = 0;
            int64_t max_x = (int64_t)(src_w - 1) * 65536LL;
            if (sx_q16 > max_x) sx_q16 = max_x;

            int32_t x0 = (int32_t)(sx_q16 >> 16);
            int32_t x1 = x0 + 1 < src_w ? x0 + 1 : src_w - 1;
            uint32_t fx = (uint32_t)((sx_q16 & 65535LL) >> 8);
            uint32_t ifx = 256U - fx;

            uint32_t top = (row0[x0] * ifx + row0[x1] * fx) >> 8;
            uint32_t bot = (row1[x0] * ifx + row1[x1] * fx) >> 8;
            uint32_t v = (top * ify + bot * fy + 128U) >> 8;
            drow[x] = v > 255U ? 255U : (uint8_t)v;
        }
    }
}

static const int8_t BAYER4X4_INT[16] = {
    -8,  0, -6,  2,
     4, -4,  6, -2,
    -5,  3, -7,  1,
     7, -1,  5, -3
};

static void int_render_gradient(AimPixel *dst, int32_t w, int32_t h,
                                int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                AimPixel c0, AimPixel c1,
                                AimGradientType type, bool dither) {
    int32_t vx = x1 - x0;
    int32_t vy = y1 - y0;
    int64_t len2 = (int64_t)vx * vx + (int64_t)vy * vy;
    if (len2 <= 0) {
        for (int32_t i = 0; i < w * h; i++) dst[i] = c0;
        return;
    }

    /* Subpixel Q4 radius when len2 fits cleanly (< 2^23 -> radius up to ~2896px) */
    uint32_t rad_shift = (len2 < 0x00800000LL) ? 8U : 0U;
    uint32_t rad = isqrt_u32((uint32_t)(((uint64_t)len2 << rad_shift) > 0xFFFFFFFFULL
                             ? 0xFFFFFFFFULL : ((uint64_t)len2 << rad_shift)));
    if (rad == 0) rad = 1;

    int32_t dr = (int32_t)c1.r - (int32_t)c0.r;
    int32_t dg = (int32_t)c1.g - (int32_t)c0.g;
    int32_t db = (int32_t)c1.b - (int32_t)c0.b;
    int32_t da = (int32_t)c1.a - (int32_t)c0.a;

    for (int32_t y = 0; y < h; y++) {
        int32_t dy = y - y0;
        AimPixel *row = dst + (size_t)y * (size_t)w;
        int32_t by = (y & 3) << 2;
        for (int32_t x = 0; x < w; x++) {
            int32_t dx = x - x0;
            int32_t t_q12; /* 0..4096 */
            if (type == AIM_GRAD_RADIAL) {
                uint64_t d2 = (uint64_t)((int64_t)dx * dx + (int64_t)dy * dy);
                uint64_t d2s = d2 << rad_shift;
                uint32_t dist = isqrt_u32((uint32_t)(d2s > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : d2s));
                t_q12 = (int32_t)(((uint64_t)dist * 4096ULL) / rad);
            } else if (type == AIM_GRAD_REFLECTED) {
                int64_t dot = (int64_t)dx * vx + (int64_t)dy * vy;
                if (dot < 0) dot = -dot;
                t_q12 = (int32_t)((dot * 4096LL) / len2);
            } else if (type == AIM_GRAD_DIAMOND) {
                int32_t adx = dx < 0 ? -dx : dx;
                int32_t ady = dy < 0 ? -dy : dy;
                int32_t mdist = adx + ady;
                int32_t avx = vx < 0 ? -vx : vx;
                int32_t avy = vy < 0 ? -vy : vy;
                int32_t mlen = avx + avy;
                if (mlen < 1) mlen = 1;
                t_q12 = (int32_t)(((int64_t)mdist * 4096LL) / mlen);
            } else {
                int64_t dot = (int64_t)dx * vx + (int64_t)dy * vy;
                t_q12 = (int32_t)((dot * 4096LL) / len2);
            }
            if (t_q12 < 0) t_q12 = 0;
            if (t_q12 > 4096) t_q12 = 4096;

            int32_t d_off = dither ? (int32_t)BAYER4X4_INT[by | (x & 3)] * 256 : 0;
            int32_t r = ((int32_t)c0.r * 4096 + dr * t_q12 + 2048 + d_off) / 4096;
            int32_t g = ((int32_t)c0.g * 4096 + dg * t_q12 + 2048 + d_off) / 4096;
            int32_t b = ((int32_t)c0.b * 4096 + db * t_q12 + 2048 + d_off) / 4096;
            int32_t a = ((int32_t)c0.a * 4096 + da * t_q12 + 2048) / 4096;
            row[x] = aim_rgba(aim_clamp_u8(r), aim_clamp_u8(g), aim_clamp_u8(b), aim_clamp_u8(a));
        }
    }
}

/* ---------- Catmull-Rom Bicubic Resampling (Pure 32-bit Q12, Precomputed Basis Weights) ---------- */
static inline void cubic_weights_q12(int32_t t, int32_t w[4]) {
    int32_t t2 = (t * t) >> 12;
    int32_t t3 = (t2 * t) >> 12;
    w[0] = (-t3 + 2 * t2 - t) >> 1;
    w[1] = (3 * t3 - 5 * t2 + 8192) >> 1;
    w[2] = (-3 * t3 + 4 * t2 + t) >> 1;
    w[3] = (t3 - t2) >> 1;
}

static inline AimPixel sample_clamp_int(const AimPixel *src, int32_t w, int32_t h, int32_t x, int32_t y) {
    if (x < 0) x = 0; else if (x >= w) x = w - 1;
    if (y < 0) y = 0; else if (y >= h) y = h - 1;
    return src[(size_t)y * (size_t)w + (size_t)x];
}

static void int_resize_bicubic(AimPixel *dst, int32_t dst_w, int32_t dst_h,
                               const AimPixel *src, int32_t src_w, int32_t src_h) {
    if (dst_w <= 0 || dst_h <= 0 || src_w <= 0 || src_h <= 0) return;

    int32_t step_x = (int32_t)(((int64_t)src_w * 65536LL) / dst_w);
    int32_t step_y = (int32_t)(((int64_t)src_h * 65536LL) / dst_h);
    int32_t max_x = (src_w - 1) << 16;
    int32_t max_y = (src_h - 1) << 16;

    for (int32_t y = 0; y < dst_h; y++) {
        int32_t sy_q16 = (y * step_y) + (step_y >> 1) - 32768;
        if (sy_q16 < 0) sy_q16 = 0;
        if (sy_q16 > max_y) sy_q16 = max_y;
        int32_t y0 = sy_q16 >> 16;
        int32_t wy[4];
        cubic_weights_q12((sy_q16 & 65535) >> 4, wy);

        int32_t iy0 = y0 - 1; if (iy0 < 0) iy0 = 0;
        int32_t iy1 = y0;     if (iy1 >= src_h) iy1 = src_h - 1;
        int32_t iy2 = y0 + 1; if (iy2 >= src_h) iy2 = src_h - 1;
        int32_t iy3 = y0 + 2; if (iy3 >= src_h) iy3 = src_h - 1;
        const AimPixel *rows[4] = {
            src + (size_t)iy0 * (size_t)src_w,
            src + (size_t)iy1 * (size_t)src_w,
            src + (size_t)iy2 * (size_t)src_w,
            src + (size_t)iy3 * (size_t)src_w
        };
        AimPixel *drow = dst + (size_t)y * (size_t)dst_w;

        int32_t sx_q16 = (step_x >> 1) - 32768;
        for (int32_t x = 0; x < dst_w; x++, sx_q16 += step_x) {
            int32_t csx = sx_q16;
            if (csx < 0) csx = 0;
            else if (csx > max_x) csx = max_x;
            int32_t x0 = csx >> 16;
            int32_t wx[4];
            cubic_weights_q12((csx & 65535) >> 4, wx);

            int32_t ix0 = x0 - 1; if (ix0 < 0) ix0 = 0;
            int32_t ix1 = x0;     if (ix1 >= src_w) ix1 = src_w - 1;
            int32_t ix2 = x0 + 1; if (ix2 >= src_w) ix2 = src_w - 1;
            int32_t ix3 = x0 + 2; if (ix3 >= src_w) ix3 = src_w - 1;

            int32_t rr = 0, gg = 0, bb = 0, aa = 0;
            int32_t wx0 = wx[0], wx1 = wx[1], wx2 = wx[2], wx3 = wx[3];
            for (int j = 0; j < 4; j++) {
                const AimPixel *sr = rows[j];
                AimPixel p0 = sr[ix0], p1 = sr[ix1], p2 = sr[ix2], p3 = sr[ix3];
                int32_t wyj = wy[j];
                int32_t hr = (wx0 * (int32_t)p0.r + wx1 * (int32_t)p1.r + wx2 * (int32_t)p2.r + wx3 * (int32_t)p3.r + 2048) >> 12;
                int32_t hg = (wx0 * (int32_t)p0.g + wx1 * (int32_t)p1.g + wx2 * (int32_t)p2.g + wx3 * (int32_t)p3.g + 2048) >> 12;
                int32_t hb = (wx0 * (int32_t)p0.b + wx1 * (int32_t)p1.b + wx2 * (int32_t)p2.b + wx3 * (int32_t)p3.b + 2048) >> 12;
                int32_t ha = (wx0 * (int32_t)p0.a + wx1 * (int32_t)p1.a + wx2 * (int32_t)p2.a + wx3 * (int32_t)p3.a + 2048) >> 12;
                rr += wyj * hr;
                gg += wyj * hg;
                bb += wyj * hb;
                aa += wyj * ha;
            }
            drow[x] = aim_rgba(
                aim_clamp_u8((rr + 2048) >> 12),
                aim_clamp_u8((gg + 2048) >> 12),
                aim_clamp_u8((bb + 2048) >> 12),
                aim_clamp_u8((aa + 2048) >> 12));
        }
    }
}

/* ---------- Advanced Filters: Motion Blur, Radial Blur, Twirl, Wave (Pure Integer) ---------- */
static void int_motion_blur(AimPixel *dst, const AimPixel *src,
                            int32_t w, int32_t h, int32_t distance_px, int32_t angle_deg) {
    if (distance_px < 1) distance_px = 1;
    if (distance_px > 40) distance_px = 40;
    int32_t dx_q16 = int_sin_deg10_q16((angle_deg + 90) * 10);
    int32_t dy_q16 = int_sin_deg10_q16(angle_deg * 10);
    int32_t half = distance_px / 2;
    int32_t taps = half * 2 + 1;

    for (int32_t y = 0; y < h; y++) {
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            uint32_t ar = 0, ag = 0, ab = 0, aa = 0;
            for (int32_t k = -half; k <= half; k++) {
                int64_t rx = (int64_t)x * 65536LL + (int64_t)k * dx_q16 + 32768LL;
                int64_t ry = (int64_t)y * 65536LL + (int64_t)k * dy_q16 + 32768LL;
                int32_t sx = (rx >= 0) ? (int32_t)(rx >> 16) : -(int32_t)((-rx + 65535LL) >> 16);
                int32_t sy = (ry >= 0) ? (int32_t)(ry >> 16) : -(int32_t)((-ry + 65535LL) >> 16);
                AimPixel p = sample_clamp_int(src, w, h, sx, sy);
                ar += (uint32_t)p.r * p.a;
                ag += (uint32_t)p.g * p.a;
                ab += (uint32_t)p.b * p.a;
                aa += p.a;
            }
            uint32_t out_a = (aa + (uint32_t)(taps / 2)) / (uint32_t)taps;
            if (aa == 0U) drow[x] = aim_rgba(0, 0, 0, 0);
            else drow[x] = aim_rgba((uint8_t)(ar / aa), (uint8_t)(ag / aa),
                                    (uint8_t)(ab / aa), out_a > 255U ? 255U : (uint8_t)out_a);
        }
    }
}

static void int_radial_blur(AimPixel *dst, const AimPixel *src,
                            int32_t w, int32_t h, int32_t strength_pct, bool zoom_mode,
                            int32_t cx, int32_t cy) {
    if (strength_pct < 1) strength_pct = 1;
    if (strength_pct > 100) strength_pct = 100;
    const int32_t samples = 9;
    const int32_t half = samples / 2;

    int32_t sin_tbl[9], cos_tbl[9], zoom_tbl[9];
    for (int32_t k = -half; k <= half; k++) {
        zoom_tbl[k + half] = 4096 - (k * strength_pct * 5) / 2;
        int32_t ang10 = (k * strength_pct * 4) / half;
        sin_tbl[k + half] = int_sin_deg10_q16(ang10);
        cos_tbl[k + half] = int_sin_deg10_q16(ang10 + 900);
    }

    int32_t cx_q12 = cx << 12, cy_q12 = cy << 12;
    int32_t cx_q16 = cx << 16, cy_q16 = cy << 16;

    for (int32_t y = 0; y < h; y++) {
        int32_t dy = y - cy;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            int32_t dx = x - cx;
            uint32_t ar = 0, ag = 0, ab = 0, aa = 0;
            for (int32_t i = 0; i < samples; i++) {
                int32_t sx, sy;
                if (zoom_mode) {
                    int32_t sc = zoom_tbl[i];
                    int32_t rx = cx_q12 + dx * sc + 2048;
                    int32_t ry = cy_q12 + dy * sc + 2048;
                    sx = (rx >= 0) ? (rx >> 12) : -((-rx + 4095) >> 12);
                    sy = (ry >= 0) ? (ry >> 12) : -((-ry + 4095) >> 12);
                } else {
                    int32_t sn = sin_tbl[i], cs = cos_tbl[i];
                    int32_t rx = cx_q16 + (dx * cs - dy * sn) + 32768;
                    int32_t ry = cy_q16 + (dx * sn + dy * cs) + 32768;
                    sx = (rx >= 0) ? (rx >> 16) : -((-rx + 65535) >> 16);
                    sy = (ry >= 0) ? (ry >> 16) : -((-ry + 65535) >> 16);
                }
                AimPixel p = sample_clamp_int(src, w, h, sx, sy);
                ar += (uint32_t)p.r * p.a;
                ag += (uint32_t)p.g * p.a;
                ab += (uint32_t)p.b * p.a;
                aa += p.a;
            }
            uint32_t out_a = (aa + (uint32_t)half) / (uint32_t)samples;
            if (aa == 0U) drow[x] = aim_rgba(0, 0, 0, 0);
            else drow[x] = aim_rgba((uint8_t)(ar / aa), (uint8_t)(ag / aa),
                                    (uint8_t)(ab / aa), out_a > 255U ? 255U : (uint8_t)out_a);
        }
    }
}

static int32_t pivot_effective_radius(int32_t w, int32_t h, int32_t cx, int32_t cy) {
    int32_t base = (w < h ? w : h) / 2;
    int32_t ox = cx - (w / 2); if (ox < 0) ox = -ox;
    int32_t oy = cy - (h / 2); if (oy < 0) oy = -oy;
    int32_t off = ox > oy ? ox : oy;
    int32_t rad = base + off;
    if (rad < 2) rad = 2;
    if (rad > 4096) rad = 4096;
    return rad;
}

static void int_distort_twirl(AimPixel *dst, const AimPixel *src,
                              int32_t w, int32_t h, int32_t angle_deg,
                              int32_t cx, int32_t cy) {
    int32_t rad = pivot_effective_radius(w, h, cx, cy);
    uint32_t rad2 = (uint32_t)rad * (uint32_t)rad;
    uint32_t shift = (rad <= 1024) ? 12U : ((rad <= 2048) ? 8U : 4U);
    uint32_t scale = (rad <= 1024) ? 64U : ((rad <= 2048) ? 16U : 4U);
    uint32_t rad_fp = (uint32_t)rad * scale;
    int32_t ang10_full = angle_deg * 10;
    int32_t cx_q16 = cx << 16, cy_q16 = cy << 16;

    for (int32_t y = 0; y < h; y++) {
        int32_t dy = y - cy;
        uint32_t dy2 = (uint32_t)(dy * dy);
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        const AimPixel *srow = src + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            int32_t dx = x - cx;
            uint32_t d2 = (uint32_t)(dx * dx) + dy2;
            if (d2 >= rad2) {
                drow[x] = srow[x];
                continue;
            }
            uint32_t dist_fp = isqrt_u32(d2 << shift);
            if (dist_fp >= rad_fp) {
                drow[x] = srow[x];
                continue;
            }
            int32_t rem = (int32_t)(rad_fp - dist_fp);
            int32_t ang10 = (ang10_full * rem) / (int32_t)rad_fp;
            int32_t sn = int_sin_deg10_q16(ang10);
            int32_t cs = int_sin_deg10_q16(ang10 + 900);

            int32_t sx_q16 = cx_q16 + (dx * cs - dy * sn);
            int32_t sy_q16 = cy_q16 + (dx * sn + dy * cs);
            int32_t x0 = (sx_q16 >= 0) ? (sx_q16 >> 16) : -((-sx_q16 + 65535) >> 16);
            int32_t y0 = (sy_q16 >= 0) ? (sy_q16 >> 16) : -((-sy_q16 + 65535) >> 16);
            uint32_t fx = (uint32_t)((sx_q16 - (x0 << 16)) >> 8);
            uint32_t fy = (uint32_t)((sy_q16 - (y0 << 16)) >> 8);
            drow[x] = bilerp_premul_int(
                sample_clamp_int(src, w, h, x0, y0), sample_clamp_int(src, w, h, x0 + 1, y0),
                sample_clamp_int(src, w, h, x0, y0 + 1), sample_clamp_int(src, w, h, x0 + 1, y0 + 1),
                fx, fy);
        }
    }
}

static void int_distort_wave(AimPixel *dst, const AimPixel *src,
                             int32_t w, int32_t h, int32_t amp_px, int32_t wavelength_px) {
    if (wavelength_px < 4) wavelength_px = 4;
    for (int32_t y = 0; y < h; y++) {
        int32_t deg10_y = (y * 3600) / wavelength_px;
        int64_t off_x_q16 = (int64_t)amp_px * (int64_t)int_sin_deg10_q16(deg10_y);
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            int32_t deg10_x = (x * 3600) / wavelength_px;
            int64_t off_y_q16 = (int64_t)(amp_px / 2) * (int64_t)int_sin_deg10_q16(deg10_x);
            int64_t sx_q16 = ((int64_t)x * 65536LL) + off_x_q16;
            int64_t sy_q16 = ((int64_t)y * 65536LL) + off_y_q16;
            int32_t x0 = (sx_q16 >= 0) ? (int32_t)(sx_q16 >> 16) : -(int32_t)((-sx_q16 + 65535LL) >> 16);
            int32_t y0 = (sy_q16 >= 0) ? (int32_t)(sy_q16 >> 16) : -(int32_t)((-sy_q16 + 65535LL) >> 16);
            uint32_t fx = (uint32_t)((sx_q16 - ((int64_t)x0 * 65536LL)) >> 8);
            uint32_t fy = (uint32_t)((sy_q16 - ((int64_t)y0 * 65536LL)) >> 8);
            drow[x] = bilerp_premul_int(
                sample_clamp_int(src, w, h, x0, y0), sample_clamp_int(src, w, h, x0 + 1, y0),
                sample_clamp_int(src, w, h, x0, y0 + 1), sample_clamp_int(src, w, h, x0 + 1, y0 + 1),
                fx, fy);
        }
    }
}

static void int_distort_pinch(AimPixel *dst, const AimPixel *src,
                              int32_t w, int32_t h, int32_t amount_pct,
                              int32_t cx, int32_t cy) {
    if (amount_pct < -100) amount_pct = -100;
    if (amount_pct > 100)  amount_pct = 100;
    if (amount_pct == 0) {
        memcpy(dst, src, (size_t)w * (size_t)h * sizeof(AimPixel));
        return;
    }

    int32_t rad = pivot_effective_radius(w, h, cx, cy);
    uint64_t rad2 = (uint64_t)rad * (uint64_t)rad;
    uint32_t shift = (rad <= 1024) ? 12U : ((rad <= 2048) ? 8U : 4U);
    uint32_t scale_f = (rad <= 1024) ? 64U : ((rad <= 2048) ? 16U : 4U);
    uint32_t rad_fp = (uint32_t)rad * scale_f;

    for (int32_t y = 0; y < h; y++) {
        int32_t dy = y - cy;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            int32_t dx = x - cx;
            uint64_t d2 = (uint64_t)((int64_t)dx * dx + (int64_t)dy * dy);
            if (d2 >= rad2 || d2 == 0ULL) {
                drow[x] = src[(size_t)y * (size_t)w + (size_t)x];
                continue;
            }
            uint32_t dist_fp = isqrt_u32((uint32_t)(d2 << shift));
            if (dist_fp >= rad_fp) {
                drow[x] = src[(size_t)y * (size_t)w + (size_t)x];
                continue;
            }
            int32_t u_q12 = (int32_t)(((uint64_t)dist_fp * 4096ULL) / rad_fp);
            int64_t sc_q16;
            if (amount_pct > 0) {
                int32_t one_m_u2 = 4096 - ((u_q12 * u_q12) >> 12);
                sc_q16 = 65536LL - (((int64_t)amount_pct * 36045LL * one_m_u2) / (100LL * 4096LL));
            } else {
                int32_t one_m_u = 4096 - u_q12;
                sc_q16 = 65536LL + (((int64_t)(-amount_pct) * 55706LL * one_m_u) / (100LL * 4096LL));
            }

            int64_t sx_q16 = ((int64_t)cx * 65536LL) + (int64_t)dx * sc_q16;
            int64_t sy_q16 = ((int64_t)cy * 65536LL) + (int64_t)dy * sc_q16;
            int32_t x0 = (sx_q16 >= 0) ? (int32_t)(sx_q16 >> 16) : -(int32_t)((-sx_q16 + 65535LL) >> 16);
            int32_t y0 = (sy_q16 >= 0) ? (int32_t)(sy_q16 >> 16) : -(int32_t)((-sy_q16 + 65535LL) >> 16);
            uint32_t fx = (uint32_t)((sx_q16 - ((int64_t)x0 * 65536LL)) >> 8);
            uint32_t fy = (uint32_t)((sy_q16 - ((int64_t)y0 * 65536LL)) >> 8);
            drow[x] = bilerp_premul_int(
                sample_clamp_int(src, w, h, x0, y0), sample_clamp_int(src, w, h, x0 + 1, y0),
                sample_clamp_int(src, w, h, x0, y0 + 1), sample_clamp_int(src, w, h, x0 + 1, y0 + 1),
                fx, fy);
        }
    }
}

static void int_distort_ripple(AimPixel *dst, const AimPixel *src,
                               int32_t w, int32_t h, int32_t amp_px, int32_t wavelength_px,
                               int32_t cx, int32_t cy) {
    if (wavelength_px < 4) wavelength_px = 4;
    uint32_t shift = 8U, scale_f = 16U;
    int32_t mdist = pivot_effective_radius(w, h, cx, cy) * 2;
    if (mdist > 2048) { shift = 4U; scale_f = 4U; }
    if (mdist > 8192) { shift = 0U; scale_f = 1U; }

    for (int32_t y = 0; y < h; y++) {
        int32_t dy = y - cy;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            int32_t dx = x - cx;
            if (dx == 0 && dy == 0) {
                drow[x] = src[(size_t)y * (size_t)w + (size_t)x];
                continue;
            }
            uint64_t d2 = (uint64_t)((int64_t)dx * dx + (int64_t)dy * dy);
            uint32_t dist_fp = isqrt_u32((uint32_t)((d2 << shift) > 0xFFFFFFFFULL
                                         ? 0xFFFFFFFFULL : (d2 << shift)));
            if (dist_fp == 0U) dist_fp = 1U;
            int32_t deg10 = (int32_t)(((uint64_t)dist_fp * 3600ULL) / ((uint64_t)wavelength_px * scale_f));
            int64_t dr_q16 = (int64_t)amp_px * (int64_t)int_sin_deg10_q16(deg10);

            int64_t sx_q16 = ((int64_t)x * 65536LL) + (dr_q16 * (int64_t)dx * (int64_t)scale_f) / (int64_t)dist_fp;
            int64_t sy_q16 = ((int64_t)y * 65536LL) + (dr_q16 * (int64_t)dy * (int64_t)scale_f) / (int64_t)dist_fp;
            int32_t x0 = (sx_q16 >= 0) ? (int32_t)(sx_q16 >> 16) : -(int32_t)((-sx_q16 + 65535LL) >> 16);
            int32_t y0 = (sy_q16 >= 0) ? (int32_t)(sy_q16 >> 16) : -(int32_t)((-sy_q16 + 65535LL) >> 16);
            uint32_t fx = (uint32_t)((sx_q16 - ((int64_t)x0 * 65536LL)) >> 8);
            uint32_t fy = (uint32_t)((sy_q16 - ((int64_t)y0 * 65536LL)) >> 8);
            drow[x] = bilerp_premul_int(
                sample_clamp_int(src, w, h, x0, y0), sample_clamp_int(src, w, h, x0 + 1, y0),
                sample_clamp_int(src, w, h, x0, y0 + 1), sample_clamp_int(src, w, h, x0 + 1, y0 + 1),
                fx, fy);
        }
    }
}

static void int_distort_shear(AimPixel *dst, const AimPixel *src,
                              int32_t w, int32_t h, int32_t shear_x_pct, int32_t shear_y_pct,
                              int32_t cx, int32_t cy) {
    int64_t kx_q16 = (shear_x_pct >= 0) ? (((int64_t)shear_x_pct * 65536LL + 50LL) / 100LL)
                                        : -(((int64_t)(-shear_x_pct) * 65536LL + 50LL) / 100LL);
    int64_t ky_q16 = (shear_y_pct >= 0) ? (((int64_t)shear_y_pct * 65536LL + 50LL) / 100LL)
                                        : -(((int64_t)(-shear_y_pct) * 65536LL + 50LL) / 100LL);

    for (int32_t y = 0; y < h; y++) {
        int64_t off_x = -(int64_t)(y - cy) * kx_q16;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            int64_t sx_q16 = ((int64_t)x * 65536LL) + off_x;
            int64_t sy_q16 = ((int64_t)y * 65536LL) - (int64_t)(x - cx) * ky_q16;
            int32_t x0 = (sx_q16 >= 0) ? (int32_t)(sx_q16 >> 16) : -(int32_t)((-sx_q16 + 65535LL) >> 16);
            int32_t y0 = (sy_q16 >= 0) ? (int32_t)(sy_q16 >> 16) : -(int32_t)((-sy_q16 + 65535LL) >> 16);
            if (x0 < -1 || y0 < -1 || x0 >= w || y0 >= h) {
                drow[x] = aim_rgba(0, 0, 0, 0);
                continue;
            }
            uint32_t fx = (uint32_t)((sx_q16 - ((int64_t)x0 * 65536LL)) >> 8);
            uint32_t fy = (uint32_t)((sy_q16 - ((int64_t)y0 * 65536LL)) >> 8);
            drow[x] = bilerp_premul_int(
                sample_transparent_int(src, w, h, x0, y0), sample_transparent_int(src, w, h, x0 + 1, y0),
                sample_transparent_int(src, w, h, x0, y0 + 1), sample_transparent_int(src, w, h, x0 + 1, y0 + 1),
                fx, fy);
        }
    }
}

static const AimMathOps g_aim_math_int = {
    .name                  = "68020 Integer/Fixed-Point",
    .is_fpu                = false,
    .blend_row             = int_blend_row,
    .composite_checker_row = int_composite_checker_row,
    .build_brush_dab       = int_build_brush_dab,
    .gaussian_blur_h       = int_gaussian_blur_h,
    .gaussian_blur_v       = int_gaussian_blur_v,
    .gaussian_blur_u8_h    = int_gaussian_blur_u8_h,
    .gaussian_blur_u8_v    = int_gaussian_blur_u8_v,
    .adjust_bc             = int_adjust_bc,
    .adjust_hsl            = int_adjust_hsl,
    .adjust_levels         = int_adjust_levels,
    .convolve_3x3          = int_convolve_3x3,
    .rotate_bilinear       = int_rotate_bilinear,
    .resize_bilinear       = int_resize_bilinear,
    .resize_u8_bilinear    = int_resize_u8_bilinear,
    .render_gradient       = int_render_gradient,
    .resize_bicubic        = int_resize_bicubic,
    .motion_blur           = int_motion_blur,
    .radial_blur           = int_radial_blur,
    .distort_twirl         = int_distort_twirl,
    .distort_wave          = int_distort_wave,
    .distort_pinch         = int_distort_pinch,
    .distort_ripple        = int_distort_ripple,
    .distort_shear         = int_distort_shear
};

const AimMathOps *aim_math_get_int(void) {
    return &g_aim_math_int;
}
