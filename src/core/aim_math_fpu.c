/*
 * aim_math_fpu.c — Hardware FPU math backend for AIM.
 *
 * On AmigaOS m68k, ONLY this translation unit is compiled with -m68881.
 * All public entry points take strictly integer/pointer parameters so the
 * calling convention is 100% ABI-compatible with -msoft-float callers.
 *
 * Furthermore, only native 68881/68882/68040/68060 hardware instructions
 * (fadd, fsub, fmul, fdiv, fsqrt) are used — avoiding transcendental 68881
 * opcodes like fetox/flogn that trap to software FPSP on 68040/68060.
 */

#include "aim_math.h"
#include <stdint.h>
#include <string.h>

static inline float fpu_sqrtf(float x) {
    if (x <= 0.0f) return 0.0f;
#if defined(__m68k__) && defined(__HAVE_68881__)
    float res;
    __asm__ volatile("fsqrt.x %1,%0" : "=f"(res) : "f"(x));
    return res;
#else
    /* Fast Newton-Raphson fallback on non-m68k hosts (compiles to sqrtss on x86) */
    float g = x * 0.5f + 0.5f;
    for (int i = 0; i < 6; i++) {
        g = 0.5f * (g + x / g);
    }
    return g;
#endif
}

/* Self-contained exp(-x) for x >= 0 using pure fmul/fadd (zero FPSP traps!) */
static float fpu_exp_negf(float x) {
    if (x <= 0.0f) return 1.0f;
    if (x > 20.0f) return 0.0f;
    /* Range reduction: x = k * ln(2) + r */
    const float INV_LN2 = 1.44269504f;
    const float LN2     = 0.69314718f;
    int32_t k = (int32_t)(x * INV_LN2);
    float r = x - (float)k * LN2;

    /* Degree-5 Taylor polynomial on r in [0, ln2) */
    float r2 = r * r;
    float p = 1.0f - r + r2 * (0.5f + r * (-0.16666667f + r * (0.04166667f - r * 0.00833333f)));
    if (p < 0.0f) p = 0.0f;

    /* Scale by 2^-k */
    float scale = 1.0f;
    while (k >= 4) { scale *= 0.0625f; k -= 4; }
    while (k > 0)  { scale *= 0.5f;    k -= 1; }
    return p * scale;
}

/* Self-contained ln(x) for x in (0, 1] using pure fmul/fadd/fdiv */
static float fpu_lnf(float x) {
    if (x <= 0.0f) return -20.0f;
    int32_t e = 0;
    while (x < 0.70710678f) { x *= 2.0f; e--; }
    while (x > 1.41421356f) { x *= 0.5f; e++; }
    /* ln(x) = 2 * (y + y^3/3 + y^5/5 + y^7/7) where y = (x-1)/(x+1) */
    float y = (x - 1.0f) / (x + 1.0f);
    float y2 = y * y;
    float series = y * (2.0f + y2 * (0.66666667f + y2 * (0.4f + y2 * 0.28571429f)));
    return series + (float)e * 0.69314718f;
}

/* Self-contained pow(x, y) for x in [0, 1], y > 0 */
static float fpu_powf(float x, float y) {
    if (x <= 0.0f) return 0.0f;
    if (x >= 1.0f) return 1.0f;
    float neg_arg = -y * fpu_lnf(x);
    if (neg_arg < 0.0f) return 1.0f;
    return fpu_exp_negf(neg_arg);
}

static inline uint8_t fpu_to_u8(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return (uint8_t)(v + 0.5f);
}

static inline float blend_channel_fpu(float d, float s, AimBlendMode mode) {
    switch (mode) {
    case AIM_BLEND_NORMAL:
        return s;
    case AIM_BLEND_MULTIPLY:
        return d * s;
    case AIM_BLEND_SCREEN:
        return 1.0f - (1.0f - d) * (1.0f - s);
    case AIM_BLEND_OVERLAY:
        return (d < 0.5f) ? (2.0f * d * s) : (1.0f - 2.0f * (1.0f - d) * (1.0f - s));
    case AIM_BLEND_DARKEN:
        return d < s ? d : s;
    case AIM_BLEND_LIGHTEN:
        return d > s ? d : s;
    case AIM_BLEND_ADD: {
        float v = d + s;
        return v > 1.0f ? 1.0f : v;
    }
    case AIM_BLEND_SUBTRACT: {
        float v = d - s;
        return v < 0.0f ? 0.0f : v;
    }
    case AIM_BLEND_DIFFERENCE:
        return d > s ? (d - s) : (s - d);
    case AIM_BLEND_SOFT_LIGHT: {
        float mul = d * s;
        float scr = 1.0f - (1.0f - d) * (1.0f - s);
        return (1.0f - d) * mul + d * scr;
    }
    case AIM_BLEND_HARD_LIGHT:
        return (s < 0.5f) ? (2.0f * d * s) : (1.0f - 2.0f * (1.0f - d) * (1.0f - s));
    case AIM_BLEND_COLOR_DODGE:
        if (d <= 0.0f) return 0.0f;
        if (s >= 1.0f) return 1.0f;
        {
            float v = d / (1.0f - s);
            return v > 1.0f ? 1.0f : v;
        }
    default:
        return s;
    }
}

static inline uint32_t fpu_div255_u32(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

static void fpu_blend_row(AimPixel *dst, const AimPixel *src, const uint8_t *mask_row,
                          int32_t count, AimBlendMode mode, uint8_t opacity) {
    if (opacity == 0 || count <= 0) return;

    /* Fast 32-bit longword path for unmasked Normal blend at full opacity (avoids int<->FP stalls!) */
    if (!mask_row && mode == AIM_BLEND_NORMAL && opacity == 255U) {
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
                dst[i].r = (uint8_t)fpu_div255_u32((uint32_t)src[i].r * sa + (uint32_t)dst[i].r * inv_sa);
                dst[i].g = (uint8_t)fpu_div255_u32((uint32_t)src[i].g * sa + (uint32_t)dst[i].g * inv_sa);
                dst[i].b = (uint8_t)fpu_div255_u32((uint32_t)src[i].b * sa + (uint32_t)dst[i].b * inv_sa);
            } else {
                uint32_t out_a = sa + fpu_div255_u32(da * inv_sa);
                if (out_a > 0U) {
                    uint32_t wd = fpu_div255_u32(da * inv_sa);
                    dst[i].r = (uint8_t)(((uint32_t)src[i].r * sa + (uint32_t)dst[i].r * wd + (out_a >> 1)) / out_a);
                    dst[i].g = (uint8_t)(((uint32_t)src[i].g * sa + (uint32_t)dst[i].g * wd + (out_a >> 1)) / out_a);
                    dst[i].b = (uint8_t)(((uint32_t)src[i].b * sa + (uint32_t)dst[i].b * wd + (out_a >> 1)) / out_a);
                    dst[i].a = out_a > 255U ? 255U : (uint8_t)out_a;
                }
            }
        }
        return;
    }

    const float INV255 = 1.0f / 255.0f;
    const float op_f = (float)opacity * INV255;

    for (int32_t i = 0; i < count; i++) {
        if (src[i].a == 0) continue;
        float sa = (float)src[i].a * INV255 * op_f;
        if (mask_row) {
            if (mask_row[i] == 0) continue;
            if (mask_row[i] < 255) sa *= (float)mask_row[i] * INV255;
        }
        if (sa <= 0.0f) continue;

        if (dst[i].a == 0) {
            dst[i].r = src[i].r;
            dst[i].g = src[i].g;
            dst[i].b = src[i].b;
            dst[i].a = fpu_to_u8(sa * 255.0f);
            continue;
        }

        float sr = (float)src[i].r * INV255;
        float sg = (float)src[i].g * INV255;
        float sb = (float)src[i].b * INV255;

        float dr = (float)dst[i].r * INV255;
        float dg = (float)dst[i].g * INV255;
        float db = (float)dst[i].b * INV255;

        float br, bg, bb;
        if (mode == AIM_BLEND_NORMAL) {
            br = sr; bg = sg; bb = sb;
        } else {
            br = blend_channel_fpu(dr, sr, mode);
            bg = blend_channel_fpu(dg, sg, mode);
            bb = blend_channel_fpu(db, sb, mode);
        }

        if (dst[i].a == 255) {
            float inv_sa = 1.0f - sa;
            dst[i].r = fpu_to_u8((br * sa + dr * inv_sa) * 255.0f);
            dst[i].g = fpu_to_u8((bg * sa + dg * inv_sa) * 255.0f);
            dst[i].b = fpu_to_u8((bb * sa + db * inv_sa) * 255.0f);
            dst[i].a = 255;
            continue;
        }

        float da = (float)dst[i].a * INV255;
        float inv_sa = 1.0f - sa;
        float inv_da = 1.0f - da;
        float out_a = sa + da * inv_sa;
        if (out_a <= 0.0f) {
            dst[i] = aim_rgba(0, 0, 0, 0);
            continue;
        }

        float inv_oa = 255.0f / out_a;
        float w_s = sa * inv_da;
        float w_b = sa * da;
        float w_d = inv_sa * da;

        dst[i].r = fpu_to_u8((w_s * sr + w_b * br + w_d * dr) * inv_oa);
        dst[i].g = fpu_to_u8((w_s * sg + w_b * bg + w_d * dg) * inv_oa);
        dst[i].b = fpu_to_u8((w_s * sb + w_b * bb + w_d * db) * inv_oa);
        dst[i].a = fpu_to_u8(out_a * 255.0f);
    }
}

static void fpu_composite_checker_row(AimPixel *dst, const AimPixel *src,
                                      int32_t count, int32_t x0, int32_t y) {
    uint32_t cy = (uint32_t)(y >> 3) & 1U;
    uint32_t *d32 = (uint32_t *)dst;
    const uint32_t *s32 = (const uint32_t *)src;
    const uint32_t dark_px  = ((uint32_t)184U << 24) | ((uint32_t)184U << 16) | ((uint32_t)184U << 8) | 255U;
    const uint32_t light_px = ((uint32_t)228U << 24) | ((uint32_t)228U << 16) | ((uint32_t)228U << 8) | 255U;

    for (int32_t i = 0; i < count; i++) {
        uint32_t a = src[i].a;
        if (a == 255U) {
            d32[i] = s32[i];
            continue;
        }
        uint32_t cx = (uint32_t)((x0 + i) >> 3) & 1U;
        if (a == 0U) {
            uint8_t c = (cx ^ cy) ? 184U : 228U;
            dst[i] = aim_rgba(c, c, c, 255);
            (void)dark_px; (void)light_px;
        } else {
            uint32_t chk = (cx ^ cy) ? 184U : 228U;
            uint32_t inv = 255U - a;
            dst[i].r = (uint8_t)fpu_div255_u32((uint32_t)src[i].r * a + chk * inv);
            dst[i].g = (uint8_t)fpu_div255_u32((uint32_t)src[i].g * a + chk * inv);
            dst[i].b = (uint8_t)fpu_div255_u32((uint32_t)src[i].b * a + chk * inv);
            dst[i].a = 255;
        }
    }
}

static void fpu_build_brush_dab(uint8_t *alpha_buf, int32_t diameter,
                                uint8_t hardness, uint8_t flow) {
    if (diameter <= 1) {
        alpha_buf[0] = flow;
        return;
    }

    float radius = (float)diameter * 0.5f;
    float center = radius - 0.5f;
    float h = (float)hardness / 255.0f;
    float hard_r = radius * (h * h);
    float inv_span = (radius > hard_r) ? (1.0f / (radius - hard_r)) : 0.0f;
    float flow_f = (float)flow;

    for (int32_t y = 0; y < diameter; y++) {
        float dy = (float)y - center;
        float dy2 = dy * dy;
        for (int32_t x = 0; x < diameter; x++) {
            float dx = (float)x - center;
            float dist = fpu_sqrtf(dx * dx + dy2);
            float alpha;
            if (dist >= radius) {
                alpha = 0.0f;
            } else if (hardness == 255 || dist <= hard_r) {
                alpha = 1.0f;
            } else {
                float t = (dist - hard_r) * inv_span;
                if (t > 1.0f) t = 1.0f;
                float u = 1.0f - t;
                float u2 = u * u;
                float u3 = u2 * u;
                float s_soft = u3;
                float s_hard = u2 * (3.0f - 2.0f * u);
                alpha = s_soft * (1.0f - h) + s_hard * h;
            }
            alpha_buf[y * diameter + x] = fpu_to_u8(alpha * flow_f);
        }
    }
}

static int32_t build_gauss_kernel_fpu(int32_t radius_fp8, float *weights, int32_t max_k) {
    float sigma = (float)radius_fp8 / 256.0f;
    if (sigma < 0.25f) sigma = 0.25f;
    int32_t k = (int32_t)(sigma * 3.0f + 0.999f);
    if (k < 1) k = 1;
    if (k > max_k) k = max_k;

    float inv_2s2 = 1.0f / (2.0f * sigma * sigma);
    float sum = 0.0f;
    for (int32_t i = -k; i <= k; i++) {
        float w = fpu_exp_negf((float)(i * i) * inv_2s2);
        weights[i + k] = w;
        sum += w;
    }
    float inv_sum = (sum > 0.0f) ? (1.0f / sum) : 1.0f;
    for (int32_t i = 0; i <= 2 * k; i++) {
        weights[i] *= inv_sum;
    }
    return k;
}

static void fpu_gaussian_blur_h(AimPixel *dst, const AimPixel *src,
                                int32_t w, int32_t h, int32_t radius_fp8) {
    float weights[65];
    int32_t k = build_gauss_kernel_fpu(radius_fp8, weights, 32);

    for (int32_t y = 0; y < h; y++) {
        const AimPixel *srow = src + y * w;
        AimPixel *drow = dst + y * w;
        for (int32_t x = 0; x < w; x++) {
            float acc_r = 0.0f, acc_g = 0.0f, acc_b = 0.0f, acc_a = 0.0f;
            for (int32_t i = -k; i <= k; i++) {
                int32_t sx = x + i;
                if (sx < 0) sx = 0;
                else if (sx >= w) sx = w - 1;
                AimPixel p = srow[sx];
                float wa = weights[i + k] * (float)p.a;
                acc_r += (float)p.r * wa;
                acc_g += (float)p.g * wa;
                acc_b += (float)p.b * wa;
                acc_a += wa;
            }
            if (acc_a <= 0.0001f) {
                drow[x] = aim_rgba(0, 0, 0, 0);
            } else {
                float inv_a = 1.0f / acc_a;
                drow[x] = aim_rgba(fpu_to_u8(acc_r * inv_a),
                                   fpu_to_u8(acc_g * inv_a),
                                   fpu_to_u8(acc_b * inv_a),
                                   fpu_to_u8(acc_a));
            }
        }
    }
}

static void fpu_gaussian_blur_v(AimPixel *dst, const AimPixel *src,
                                int32_t w, int32_t h, int32_t radius_fp8) {
    float weights[65];
    int32_t k = build_gauss_kernel_fpu(radius_fp8, weights, 32);

    for (int32_t y = 0; y < h; y++) {
        AimPixel *drow = dst + y * w;
        for (int32_t x = 0; x < w; x++) {
            float acc_r = 0.0f, acc_g = 0.0f, acc_b = 0.0f, acc_a = 0.0f;
            for (int32_t i = -k; i <= k; i++) {
                int32_t sy = y + i;
                if (sy < 0) sy = 0;
                else if (sy >= h) sy = h - 1;
                AimPixel p = src[sy * w + x];
                float wa = weights[i + k] * (float)p.a;
                acc_r += (float)p.r * wa;
                acc_g += (float)p.g * wa;
                acc_b += (float)p.b * wa;
                acc_a += wa;
            }
            if (acc_a <= 0.0001f) {
                drow[x] = aim_rgba(0, 0, 0, 0);
            } else {
                float inv_a = 1.0f / acc_a;
                drow[x] = aim_rgba(fpu_to_u8(acc_r * inv_a),
                                   fpu_to_u8(acc_g * inv_a),
                                   fpu_to_u8(acc_b * inv_a),
                                   fpu_to_u8(acc_a));
            }
        }
    }
}

static void fpu_adjust_bc(AimPixel *pixels, int32_t count,
                          int32_t brightness, int32_t contrast) {
    if (brightness < -100) brightness = -100;
    if (brightness > 100)  brightness = 100;
    if (contrast < -100)   contrast = -100;
    if (contrast > 100)    contrast = 100;

    float c = (float)contrast * 2.55f;
    float factor = (259.0f * (c + 255.0f)) / (255.0f * (259.0f - c));
    float b = (float)brightness * 2.55f;

    uint8_t lut[256];
    for (int32_t i = 0; i < 256; i++) {
        lut[i] = fpu_to_u8(factor * ((float)i - 128.0f) + 128.0f + b);
    }

    for (int32_t i = 0; i < count; i++) {
        pixels[i].r = lut[pixels[i].r];
        pixels[i].g = lut[pixels[i].g];
        pixels[i].b = lut[pixels[i].b];
    }
}

static float hue_to_rgb_fpu(float p, float q, float t) {
    if (t < 0.0f) t += 1.0f;
    if (t > 1.0f) t -= 1.0f;
    if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
    if (t < 0.5f)        return q;
    if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
    return p;
}

static void fpu_adjust_hsl(AimPixel *pixels, int32_t count,
                           int32_t hue_deg, int32_t sat_pct, int32_t light_pct) {
    const float INV255 = 1.0f / 255.0f;
    float h_shift = (float)(((hue_deg % 360) + 360) % 360) / 360.0f;
    float s_scale = 1.0f + (float)sat_pct * 0.01f;
    float l_delta = (float)light_pct * 0.01f;

    for (int32_t i = 0; i < count; i++) {
        float r = (float)pixels[i].r * INV255;
        float g = (float)pixels[i].g * INV255;
        float b = (float)pixels[i].b * INV255;

        float max_c = r > g ? (r > b ? r : b) : (g > b ? g : b);
        float min_c = r < g ? (r < b ? r : b) : (g < b ? g : b);
        float d = max_c - min_c;
        float l = 0.5f * (max_c + min_c);
        float h = 0.0f, s = 0.0f;

        if (d > 0.00001f) {
            s = (l > 0.5f) ? (d / (2.0f - max_c - min_c)) : (d / (max_c + min_c));
            if (max_c == r) {
                h = (g - b) / d + (g < b ? 6.0f : 0.0f);
            } else if (max_c == g) {
                h = (b - r) / d + 2.0f;
            } else {
                h = (r - g) / d + 4.0f;
            }
            h /= 6.0f;
        }

        h += h_shift;
        if (h >= 1.0f) h -= 1.0f;
        s *= s_scale;
        if (s < 0.0f) s = 0.0f;
        if (s > 1.0f) s = 1.0f;
        l += l_delta;
        if (l < 0.0f) l = 0.0f;
        if (l > 1.0f) l = 1.0f;

        float out_r, out_g, out_b;
        if (s <= 0.00001f) {
            out_r = out_g = out_b = l;
        } else {
            float q = (l < 0.5f) ? (l * (1.0f + s)) : (l + s - l * s);
            float p = 2.0f * l - q;
            out_r = hue_to_rgb_fpu(p, q, h + 1.0f / 3.0f);
            out_g = hue_to_rgb_fpu(p, q, h);
            out_b = hue_to_rgb_fpu(p, q, h - 1.0f / 3.0f);
        }

        pixels[i].r = fpu_to_u8(out_r * 255.0f);
        pixels[i].g = fpu_to_u8(out_g * 255.0f);
        pixels[i].b = fpu_to_u8(out_b * 255.0f);
    }
}

static void fpu_adjust_levels(AimPixel *pixels, int32_t count,
                              uint8_t in_black, uint8_t in_white,
                              int32_t gamma_x100,
                              uint8_t out_black, uint8_t out_white) {
    if (in_white <= in_black) in_white = (uint8_t)(in_black < 255 ? in_black + 1 : 255);
    if (gamma_x100 < 10) gamma_x100 = 10;
    if (gamma_x100 > 1000) gamma_x100 = 1000;

    float inv_span = 1.0f / (float)((int32_t)in_white - (int32_t)in_black);
    float inv_gamma = 100.0f / (float)gamma_x100;
    float out_b = (float)out_black;
    float out_span = (float)((int32_t)out_white - (int32_t)out_black);

    uint8_t lut[256];
    for (int32_t i = 0; i < 256; i++) {
        float norm;
        if (i <= in_black) norm = 0.0f;
        else if (i >= in_white) norm = 1.0f;
        else {
            norm = (float)(i - (int32_t)in_black) * inv_span;
            if (gamma_x100 != 100) norm = fpu_powf(norm, inv_gamma);
        }
        lut[i] = fpu_to_u8(out_b + norm * out_span);
    }

    for (int32_t i = 0; i < count; i++) {
        pixels[i].r = lut[pixels[i].r];
        pixels[i].g = lut[pixels[i].g];
        pixels[i].b = lut[pixels[i].b];
    }
}

static void fpu_convolve_3x3(AimPixel *dst, const AimPixel *src,
                             int32_t w, int32_t h,
                             const int32_t kernel[9], int32_t divisor, int32_t bias) {
    float inv_div = (divisor != 0) ? (1.0f / (float)divisor) : 1.0f;
    float fbias = (float)bias;
    float fk[9];
    for (int k = 0; k < 9; k++) fk[k] = (float)kernel[k] * inv_div;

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

            float r = fbias, g = fbias, b = fbias;
            for (int k = 0; k < 9; k++) {
                r += (float)p[k].r * fk[k];
                g += (float)p[k].g * fk[k];
                b += (float)p[k].b * fk[k];
            }
            dst[y * w + x] = aim_rgba(fpu_to_u8(r), fpu_to_u8(g),
                                      fpu_to_u8(b), p[4].a);
        }
    }
}

static void fpu_gaussian_blur_u8_h(uint8_t *dst, const uint8_t *src,
                                   int32_t w, int32_t h, int32_t radius_fp8) {
    float weights[65];
    int32_t k = build_gauss_kernel_fpu(radius_fp8, weights, 32);

    for (int32_t y = 0; y < h; y++) {
        const uint8_t *srow = src + (size_t)y * (size_t)w;
        uint8_t *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            float acc = 0.0f;
            for (int32_t i = -k; i <= k; i++) {
                int32_t sx = x + i;
                if (sx < 0) sx = 0;
                else if (sx >= w) sx = w - 1;
                acc += weights[i + k] * (float)srow[sx];
            }
            drow[x] = fpu_to_u8(acc);
        }
    }
}

static void fpu_gaussian_blur_u8_v(uint8_t *dst, const uint8_t *src,
                                   int32_t w, int32_t h, int32_t radius_fp8) {
    float weights[65];
    int32_t k = build_gauss_kernel_fpu(radius_fp8, weights, 32);

    for (int32_t y = 0; y < h; y++) {
        uint8_t *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            float acc = 0.0f;
            for (int32_t i = -k; i <= k; i++) {
                int32_t sy = y + i;
                if (sy < 0) sy = 0;
                else if (sy >= h) sy = h - 1;
                acc += weights[i + k] * (float)src[(size_t)sy * (size_t)w + (size_t)x];
            }
            drow[x] = fpu_to_u8(acc);
        }
    }
}

/* Pure fmul/fadd sin(deg_x10) — zero 68040/060 FPSP fsin traps! */
static float fpu_sin_deg10(int32_t deg_x10) {
    deg_x10 %= 3600;
    if (deg_x10 < 0) deg_x10 += 3600;
    float sign = 1.0f;
    if (deg_x10 >= 1800) { deg_x10 -= 1800; sign = -1.0f; }
    if (deg_x10 > 900)   { deg_x10 = 1800 - deg_x10; }
    float x = (float)deg_x10 * 0.00174532925f; /* pi / 1800 */
    float x2 = x * x;
    float s = x * (1.0f + x2 * (-0.16666667f + x2 * (0.008333333f - x2 * 0.0001984127f)));
    return sign * s;
}

static inline AimPixel bilerp_premul_fpu(AimPixel p00, AimPixel p10,
                                         AimPixel p01, AimPixel p11,
                                         float fx, float fy) {
    float ifx = 1.0f - fx;
    float ify = 1.0f - fy;
    float w00 = ifx * ify * (float)p00.a;
    float w10 = fx  * ify * (float)p10.a;
    float w01 = ifx * fy  * (float)p01.a;
    float w11 = fx  * fy  * (float)p11.a;
    float sum_a = w00 + w10 + w01 + w11;
    if (sum_a <= 0.0001f) return aim_rgba(0, 0, 0, 0);

    float inv_a = 1.0f / sum_a;
    float r = ((float)p00.r * w00 + (float)p10.r * w10 + (float)p01.r * w01 + (float)p11.r * w11) * inv_a;
    float g = ((float)p00.g * w00 + (float)p10.g * w10 + (float)p01.g * w01 + (float)p11.g * w11) * inv_a;
    float b = ((float)p00.b * w00 + (float)p10.b * w10 + (float)p01.b * w01 + (float)p11.b * w11) * inv_a;
    return aim_rgba(fpu_to_u8(r), fpu_to_u8(g), fpu_to_u8(b), fpu_to_u8(sum_a));
}

static inline AimPixel sample_transparent_fpu(const AimPixel *src, int32_t w, int32_t h, int32_t x, int32_t y) {
    if (x < 0 || y < 0 || x >= w || y >= h) return aim_rgba(0, 0, 0, 0);
    return src[(size_t)y * (size_t)w + (size_t)x];
}

static void fpu_rotate_bilinear(AimPixel *dst, const AimPixel *src,
                                int32_t w, int32_t h, int32_t angle_deg_x10) {
    float s = fpu_sin_deg10(angle_deg_x10);
    float c = fpu_sin_deg10(angle_deg_x10 + 900);
    float cx = (float)(w - 1) * 0.5f;
    float cy = (float)(h - 1) * 0.5f;

    for (int32_t y = 0; y < h; y++) {
        float dy = (float)y - cy;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            float dx = (float)x - cx;
            float sx = cx + dx * c + dy * s;
            float sy = cy - dx * s + dy * c;

            int32_t x0 = (int32_t)sx; if ((float)x0 > sx) x0--;
            int32_t y0 = (int32_t)sy; if ((float)y0 > sy) y0--;
            if (x0 < -1 || y0 < -1 || x0 >= w || y0 >= h) {
                drow[x] = aim_rgba(0, 0, 0, 0);
                continue;
            }
            float fx = sx - (float)x0;
            float fy = sy - (float)y0;
            if (fx < 0.0f) fx = 0.0f; else if (fx > 1.0f) fx = 1.0f;
            if (fy < 0.0f) fy = 0.0f; else if (fy > 1.0f) fy = 1.0f;

            AimPixel p00 = sample_transparent_fpu(src, w, h, x0,     y0);
            AimPixel p10 = sample_transparent_fpu(src, w, h, x0 + 1, y0);
            AimPixel p01 = sample_transparent_fpu(src, w, h, x0,     y0 + 1);
            AimPixel p11 = sample_transparent_fpu(src, w, h, x0 + 1, y0 + 1);
            drow[x] = bilerp_premul_fpu(p00, p10, p01, p11, fx, fy);
        }
    }
}

static void fpu_resize_bilinear(AimPixel *dst, int32_t dst_w, int32_t dst_h,
                                const AimPixel *src, int32_t src_w, int32_t src_h) {
    if (dst_w <= 0 || dst_h <= 0 || src_w <= 0 || src_h <= 0) return;

    float scale_x = (float)src_w / (float)dst_w;
    float scale_y = (float)src_h / (float)dst_h;
    float max_x = (float)(src_w - 1);
    float max_y = (float)(src_h - 1);

    for (int32_t y = 0; y < dst_h; y++) {
        float sy = ((float)y + 0.5f) * scale_y - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        if (sy > max_y) sy = max_y;
        int32_t y0 = (int32_t)sy;
        int32_t y1 = y0 + 1 < src_h ? y0 + 1 : src_h - 1;
        float fy = sy - (float)y0;

        const AimPixel *row0 = src + (size_t)y0 * (size_t)src_w;
        const AimPixel *row1 = src + (size_t)y1 * (size_t)src_w;
        AimPixel *drow = dst + (size_t)y * (size_t)dst_w;

        for (int32_t x = 0; x < dst_w; x++) {
            float sx = ((float)x + 0.5f) * scale_x - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            if (sx > max_x) sx = max_x;
            int32_t x0 = (int32_t)sx;
            int32_t x1 = x0 + 1 < src_w ? x0 + 1 : src_w - 1;
            float fx = sx - (float)x0;
            drow[x] = bilerp_premul_fpu(row0[x0], row0[x1], row1[x0], row1[x1], fx, fy);
        }
    }
}

static void fpu_resize_u8_bilinear(uint8_t *dst, int32_t dst_w, int32_t dst_h,
                                   const uint8_t *src, int32_t src_w, int32_t src_h) {
    if (dst_w <= 0 || dst_h <= 0 || src_w <= 0 || src_h <= 0) return;

    float scale_x = (float)src_w / (float)dst_w;
    float scale_y = (float)src_h / (float)dst_h;
    float max_x = (float)(src_w - 1);
    float max_y = (float)(src_h - 1);

    for (int32_t y = 0; y < dst_h; y++) {
        float sy = ((float)y + 0.5f) * scale_y - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        if (sy > max_y) sy = max_y;
        int32_t y0 = (int32_t)sy;
        int32_t y1 = y0 + 1 < src_h ? y0 + 1 : src_h - 1;
        float fy = sy - (float)y0;
        float ify = 1.0f - fy;

        const uint8_t *row0 = src + (size_t)y0 * (size_t)src_w;
        const uint8_t *row1 = src + (size_t)y1 * (size_t)src_w;
        uint8_t *drow = dst + (size_t)y * (size_t)dst_w;

        for (int32_t x = 0; x < dst_w; x++) {
            float sx = ((float)x + 0.5f) * scale_x - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            if (sx > max_x) sx = max_x;
            int32_t x0 = (int32_t)sx;
            int32_t x1 = x0 + 1 < src_w ? x0 + 1 : src_w - 1;
            float fx = sx - (float)x0;
            float ifx = 1.0f - fx;

            float top = (float)row0[x0] * ifx + (float)row0[x1] * fx;
            float bot = (float)row1[x0] * ifx + (float)row1[x1] * fx;
            drow[x] = fpu_to_u8(top * ify + bot * fy);
        }
    }
}

static const float BAYER4X4_FPU[16] = {
    -0.5000f,  0.0000f, -0.3750f,  0.1250f,
     0.2500f, -0.2500f,  0.3750f, -0.1250f,
    -0.3125f,  0.1875f, -0.4375f,  0.0625f,
     0.4375f, -0.0625f,  0.3125f, -0.1875f
};

static void fpu_render_gradient(AimPixel *dst, int32_t w, int32_t h,
                                int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                AimPixel c0, AimPixel c1,
                                AimGradientType type, bool dither) {
    float vx = (float)(x1 - x0);
    float vy = (float)(y1 - y0);
    float len2 = vx * vx + vy * vy;
    if (len2 <= 0.0001f) {
        for (int32_t i = 0; i < w * h; i++) dst[i] = c0;
        return;
    }

    float inv_len2 = 1.0f / len2;
    float inv_rad  = 1.0f / fpu_sqrtf(len2);

    float r0 = (float)c0.r, g0 = (float)c0.g, b0 = (float)c0.b, a0 = (float)c0.a;
    float dr = (float)c1.r - r0;
    float dg = (float)c1.g - g0;
    float db = (float)c1.b - b0;
    float da = (float)c1.a - a0;

    for (int32_t y = 0; y < h; y++) {
        float dy = (float)(y - y0);
        float dy2 = dy * dy;
        AimPixel *row = dst + (size_t)y * (size_t)w;
        int32_t by = (y & 3) << 2;
        for (int32_t x = 0; x < w; x++) {
            float dx = (float)(x - x0);
            float t;
            if (type == AIM_GRAD_RADIAL) {
                t = fpu_sqrtf(dx * dx + dy2) * inv_rad;
            } else if (type == AIM_GRAD_REFLECTED) {
                t = (dx * vx + dy * vy) * inv_len2;
                if (t < 0.0f) t = -t;
            } else if (type == AIM_GRAD_DIAMOND) {
                float adx = dx < 0.0f ? -dx : dx;
                float ady = dy < 0.0f ? -dy : dy;
                float avx = vx < 0.0f ? -vx : vx;
                float avy = vy < 0.0f ? -vy : vy;
                float mlen = avx + avy;
                t = (mlen > 0.0001f) ? ((adx + ady) / mlen) : 0.0f;
            } else {
                t = (dx * vx + dy * vy) * inv_len2;
            }
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;

            float d_off = dither ? BAYER4X4_FPU[by | (x & 3)] : 0.0f;
            row[x] = aim_rgba(fpu_to_u8(r0 + dr * t + d_off),
                              fpu_to_u8(g0 + dg * t + d_off),
                              fpu_to_u8(b0 + db * t + d_off),
                              fpu_to_u8(a0 + da * t));
        }
    }
}

/* ---------- Catmull-Rom Bicubic Resampling (Hardware FPU!) ---------- */
static inline float cubic_fpu(float p0, float p1, float p2, float p3, float t) {
    float a0 = -0.5f * p0 + 1.5f * p1 - 1.5f * p2 + 0.5f * p3;
    float a1 =  p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3;
    float a2 = -0.5f * p0 + 0.5f * p2;
    return ((a0 * t + a1) * t + a2) * t + p1;
}

static inline AimPixel sample_clamp_fpu(const AimPixel *src, int32_t w, int32_t h, int32_t x, int32_t y) {
    if (x < 0) x = 0; else if (x >= w) x = w - 1;
    if (y < 0) y = 0; else if (y >= h) y = h - 1;
    return src[(size_t)y * (size_t)w + (size_t)x];
}

static void fpu_resize_bicubic(AimPixel *dst, int32_t dst_w, int32_t dst_h,
                               const AimPixel *src, int32_t src_w, int32_t src_h) {
    if (dst_w <= 0 || dst_h <= 0 || src_w <= 0 || src_h <= 0) return;

    float scale_x = (float)src_w / (float)dst_w;
    float scale_y = (float)src_h / (float)dst_h;
    float max_x = (float)(src_w - 1);
    float max_y = (float)(src_h - 1);

    for (int32_t y = 0; y < dst_h; y++) {
        float sy = ((float)y + 0.5f) * scale_y - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        if (sy > max_y) sy = max_y;
        int32_t y0 = (int32_t)sy;
        float ty = sy - (float)y0;
        AimPixel *drow = dst + (size_t)y * (size_t)dst_w;

        for (int32_t x = 0; x < dst_w; x++) {
            float sx = ((float)x + 0.5f) * scale_x - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            if (sx > max_x) sx = max_x;
            int32_t x0 = (int32_t)sx;
            float tx = sx - (float)x0;

            float rr[4], gg[4], bb[4], aa[4];
            for (int j = 0; j < 4; j++) {
                AimPixel p0 = sample_clamp_fpu(src, src_w, src_h, x0 - 1, y0 + j - 1);
                AimPixel p1 = sample_clamp_fpu(src, src_w, src_h, x0,     y0 + j - 1);
                AimPixel p2 = sample_clamp_fpu(src, src_w, src_h, x0 + 1, y0 + j - 1);
                AimPixel p3 = sample_clamp_fpu(src, src_w, src_h, x0 + 2, y0 + j - 1);
                rr[j] = cubic_fpu((float)p0.r, (float)p1.r, (float)p2.r, (float)p3.r, tx);
                gg[j] = cubic_fpu((float)p0.g, (float)p1.g, (float)p2.g, (float)p3.g, tx);
                bb[j] = cubic_fpu((float)p0.b, (float)p1.b, (float)p2.b, (float)p3.b, tx);
                aa[j] = cubic_fpu((float)p0.a, (float)p1.a, (float)p2.a, (float)p3.a, tx);
            }
            drow[x] = aim_rgba(
                fpu_to_u8(cubic_fpu(rr[0], rr[1], rr[2], rr[3], ty)),
                fpu_to_u8(cubic_fpu(gg[0], gg[1], gg[2], gg[3], ty)),
                fpu_to_u8(cubic_fpu(bb[0], bb[1], bb[2], bb[3], ty)),
                fpu_to_u8(cubic_fpu(aa[0], aa[1], aa[2], aa[3], ty)));
        }
    }
}

/* ---------- Hardware FPU Advanced Filters: Motion Blur, Radial Blur, Twirl, Wave ---------- */
static void fpu_motion_blur(AimPixel *dst, const AimPixel *src,
                            int32_t w, int32_t h, int32_t distance_px, int32_t angle_deg) {
    if (distance_px < 1) distance_px = 1;
    if (distance_px > 40) distance_px = 40;
    float vx = fpu_sin_deg10((angle_deg + 90) * 10);
    float vy = fpu_sin_deg10(angle_deg * 10);
    int32_t half = distance_px / 2;
    float inv_taps = 1.0f / (float)(half * 2 + 1);

    for (int32_t y = 0; y < h; y++) {
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            float ar = 0.0f, ag = 0.0f, ab = 0.0f, aa = 0.0f;
            for (int32_t k = -half; k <= half; k++) {
                float fk = (float)k;
                float fx = (float)x + fk * vx + 0.5f;
                float fy = (float)y + fk * vy + 0.5f;
                int32_t sx = (fx >= 0.0f) ? (int32_t)fx : ((int32_t)fx - 1);
                int32_t sy = (fy >= 0.0f) ? (int32_t)fy : ((int32_t)fy - 1);
                AimPixel p = sample_clamp_fpu(src, w, h, sx, sy);
                float fa = (float)p.a;
                ar += (float)p.r * fa;
                ag += (float)p.g * fa;
                ab += (float)p.b * fa;
                aa += fa;
            }
            if (aa <= 0.0001f) drow[x] = aim_rgba(0, 0, 0, 0);
            else {
                float inv_a = 1.0f / aa;
                drow[x] = aim_rgba(fpu_to_u8(ar * inv_a), fpu_to_u8(ag * inv_a),
                                   fpu_to_u8(ab * inv_a), fpu_to_u8(aa * inv_taps));
            }
        }
    }
}

static void fpu_radial_blur(AimPixel *dst, const AimPixel *src,
                            int32_t w, int32_t h, int32_t strength_pct, bool zoom_mode,
                            int32_t cx_i, int32_t cy_i) {
    if (strength_pct < 1) strength_pct = 1;
    if (strength_pct > 100) strength_pct = 100;
    const int32_t samples = 9;
    const int32_t half = samples / 2;
    const float inv_s = 1.0f / (float)samples;
    float cx = (float)cx_i, cy = (float)cy_i;

    float cos_tbl[9], sin_tbl[9], zoom_tbl[9];
    for (int32_t k = -half; k <= half; k++) {
        zoom_tbl[k + half] = (float)(4096 - (k * strength_pct * 5) / 2) * (1.0f / 4096.0f);
        int32_t ang10 = (k * strength_pct * 4) / half;
        sin_tbl[k + half] = fpu_sin_deg10(ang10);
        cos_tbl[k + half] = fpu_sin_deg10(ang10 + 900);
    }

    for (int32_t y = 0; y < h; y++) {
        float dy = (float)y - cy;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            float dx = (float)x - cx;
            float ar = 0.0f, ag = 0.0f, ab = 0.0f, aa = 0.0f;
            for (int32_t i = 0; i < samples; i++) {
                float fx, fy;
                if (zoom_mode) {
                    float sc = zoom_tbl[i];
                    fx = cx + dx * sc + 0.5f;
                    fy = cy + dy * sc + 0.5f;
                } else {
                    float cs = cos_tbl[i], sn = sin_tbl[i];
                    fx = cx + dx * cs - dy * sn + 0.5f;
                    fy = cy + dx * sn + dy * cs + 0.5f;
                }
                int32_t sx = (fx >= 0.0f) ? (int32_t)fx : ((int32_t)fx - 1);
                int32_t sy = (fy >= 0.0f) ? (int32_t)fy : ((int32_t)fy - 1);
                AimPixel p = sample_clamp_fpu(src, w, h, sx, sy);
                float fa = (float)p.a;
                ar += (float)p.r * fa;
                ag += (float)p.g * fa;
                ab += (float)p.b * fa;
                aa += fa;
            }
            if (aa <= 0.0001f) drow[x] = aim_rgba(0, 0, 0, 0);
            else {
                float inv_a = 1.0f / aa;
                drow[x] = aim_rgba(fpu_to_u8(ar * inv_a), fpu_to_u8(ag * inv_a),
                                   fpu_to_u8(ab * inv_a), fpu_to_u8(aa * inv_s));
            }
        }
    }
}

static float fpu_pivot_effective_radius(int32_t w, int32_t h, int32_t cx, int32_t cy) {
    int32_t base = (w < h ? w : h) / 2;
    int32_t ox = cx - (w / 2); if (ox < 0) ox = -ox;
    int32_t oy = cy - (h / 2); if (oy < 0) oy = -oy;
    int32_t off = ox > oy ? ox : oy;
    int32_t rad = base + off;
    if (rad < 2) rad = 2;
    if (rad > 4096) rad = 4096;
    return (float)rad;
}

static void fpu_distort_twirl(AimPixel *dst, const AimPixel *src,
                              int32_t w, int32_t h, int32_t angle_deg,
                              int32_t cx_i, int32_t cy_i) {
    float cx = (float)cx_i, cy = (float)cy_i;
    float rad = fpu_pivot_effective_radius(w, h, cx_i, cy_i);
    float inv_rad = 1.0f / rad;
    float ang10_max = (float)angle_deg * 10.0f;

    for (int32_t y = 0; y < h; y++) {
        float dy = (float)y - cy;
        float dy2 = dy * dy;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            float dx = (float)x - cx;
            float dist = fpu_sqrtf(dx * dx + dy2);
            if (dist >= rad) {
                drow[x] = src[(size_t)y * (size_t)w + (size_t)x];
                continue;
            }
            float t = (rad - dist) * inv_rad;
            int32_t ang10 = (int32_t)(ang10_max * t);
            float sn = fpu_sin_deg10(ang10);
            float cs = fpu_sin_deg10(ang10 + 900);

            float sx = cx + dx * cs - dy * sn;
            float sy = cy + dx * sn + dy * cs;
            int32_t x0 = (sx >= 0.0f) ? (int32_t)sx : ((int32_t)sx - 1);
            int32_t y0 = (sy >= 0.0f) ? (int32_t)sy : ((int32_t)sy - 1);
            float fx = sx - (float)x0; if (fx < 0.0f) fx = 0.0f; else if (fx > 1.0f) fx = 1.0f;
            float fy = sy - (float)y0; if (fy < 0.0f) fy = 0.0f; else if (fy > 1.0f) fy = 1.0f;
            drow[x] = bilerp_premul_fpu(
                sample_clamp_fpu(src, w, h, x0, y0), sample_clamp_fpu(src, w, h, x0 + 1, y0),
                sample_clamp_fpu(src, w, h, x0, y0 + 1), sample_clamp_fpu(src, w, h, x0 + 1, y0 + 1),
                fx, fy);
        }
    }
}

static void fpu_distort_wave(AimPixel *dst, const AimPixel *src,
                             int32_t w, int32_t h, int32_t amp_px, int32_t wavelength_px) {
    if (wavelength_px < 4) wavelength_px = 4;
    float famp = (float)amp_px;
    float famp_y = (float)(amp_px / 2);
    float inv_wl = 3600.0f / (float)wavelength_px;

    for (int32_t y = 0; y < h; y++) {
        float off_x = famp * fpu_sin_deg10((int32_t)((float)y * inv_wl));
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            float off_y = famp_y * fpu_sin_deg10((int32_t)((float)x * inv_wl));
            float sx = (float)x + off_x;
            float sy = (float)y + off_y;
            int32_t x0 = (sx >= 0.0f) ? (int32_t)sx : ((int32_t)sx - 1);
            int32_t y0 = (sy >= 0.0f) ? (int32_t)sy : ((int32_t)sy - 1);
            float fx = sx - (float)x0; if (fx < 0.0f) fx = 0.0f; else if (fx > 1.0f) fx = 1.0f;
            float fy = sy - (float)y0; if (fy < 0.0f) fy = 0.0f; else if (fy > 1.0f) fy = 1.0f;
            drow[x] = bilerp_premul_fpu(
                sample_clamp_fpu(src, w, h, x0, y0), sample_clamp_fpu(src, w, h, x0 + 1, y0),
                sample_clamp_fpu(src, w, h, x0, y0 + 1), sample_clamp_fpu(src, w, h, x0 + 1, y0 + 1),
                fx, fy);
        }
    }
}

static void fpu_distort_pinch(AimPixel *dst, const AimPixel *src,
                              int32_t w, int32_t h, int32_t amount_pct,
                              int32_t cx_i, int32_t cy_i) {
    if (amount_pct < -100) amount_pct = -100;
    if (amount_pct > 100)  amount_pct = 100;
    if (amount_pct == 0) {
        memcpy(dst, src, (size_t)w * (size_t)h * sizeof(AimPixel));
        return;
    }

    float cx = (float)cx_i, cy = (float)cy_i;
    float rad = fpu_pivot_effective_radius(w, h, cx_i, cy_i);
    float inv_rad = 1.0f / rad;
    float k = (float)(amount_pct > 0 ? amount_pct : -amount_pct) * 0.01f;

    for (int32_t y = 0; y < h; y++) {
        float dy = (float)y - cy;
        float dy2 = dy * dy;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            float dx = (float)x - cx;
            float d2 = dx * dx + dy2;
            if (d2 <= 0.0f) {
                drow[x] = src[(size_t)y * (size_t)w + (size_t)x];
                continue;
            }
            float dist = fpu_sqrtf(d2);
            if (dist >= rad) {
                drow[x] = src[(size_t)y * (size_t)w + (size_t)x];
                continue;
            }
            float u = dist * inv_rad;
            float sc = (amount_pct > 0)
                       ? (1.0f - 0.55f * k * (1.0f - u * u))
                       : (1.0f + 0.85f * k * (1.0f - u));
            float sx = cx + dx * sc;
            float sy = cy + dy * sc;
            int32_t x0 = (sx >= 0.0f) ? (int32_t)sx : ((int32_t)sx - 1);
            int32_t y0 = (sy >= 0.0f) ? (int32_t)sy : ((int32_t)sy - 1);
            float fx = sx - (float)x0; if (fx < 0.0f) fx = 0.0f; else if (fx > 1.0f) fx = 1.0f;
            float fy = sy - (float)y0; if (fy < 0.0f) fy = 0.0f; else if (fy > 1.0f) fy = 1.0f;
            drow[x] = bilerp_premul_fpu(
                sample_clamp_fpu(src, w, h, x0, y0), sample_clamp_fpu(src, w, h, x0 + 1, y0),
                sample_clamp_fpu(src, w, h, x0, y0 + 1), sample_clamp_fpu(src, w, h, x0 + 1, y0 + 1),
                fx, fy);
        }
    }
}

static void fpu_distort_ripple(AimPixel *dst, const AimPixel *src,
                               int32_t w, int32_t h, int32_t amp_px, int32_t wavelength_px,
                               int32_t cx_i, int32_t cy_i) {
    if (wavelength_px < 4) wavelength_px = 4;
    float cx = (float)cx_i, cy = (float)cy_i;
    float famp = (float)amp_px;
    float inv_wl = 3600.0f / (float)wavelength_px;

    for (int32_t y = 0; y < h; y++) {
        float dy = (float)y - cy;
        float dy2 = dy * dy;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            float dx = (float)x - cx;
            float d2 = dx * dx + dy2;
            if (d2 <= 0.0001f) {
                drow[x] = src[(size_t)y * (size_t)w + (size_t)x];
                continue;
            }
            float dist = fpu_sqrtf(d2);
            float dr = famp * fpu_sin_deg10((int32_t)(dist * inv_wl));
            float inv_d = dr / dist;
            float sx = (float)x + dx * inv_d;
            float sy = (float)y + dy * inv_d;
            int32_t x0 = (sx >= 0.0f) ? (int32_t)sx : ((int32_t)sx - 1);
            int32_t y0 = (sy >= 0.0f) ? (int32_t)sy : ((int32_t)sy - 1);
            float fx = sx - (float)x0; if (fx < 0.0f) fx = 0.0f; else if (fx > 1.0f) fx = 1.0f;
            float fy = sy - (float)y0; if (fy < 0.0f) fy = 0.0f; else if (fy > 1.0f) fy = 1.0f;
            drow[x] = bilerp_premul_fpu(
                sample_clamp_fpu(src, w, h, x0, y0), sample_clamp_fpu(src, w, h, x0 + 1, y0),
                sample_clamp_fpu(src, w, h, x0, y0 + 1), sample_clamp_fpu(src, w, h, x0 + 1, y0 + 1),
                fx, fy);
        }
    }
}

static void fpu_distort_shear(AimPixel *dst, const AimPixel *src,
                              int32_t w, int32_t h, int32_t shear_x_pct, int32_t shear_y_pct,
                              int32_t cx_i, int32_t cy_i) {
    float cx = (float)cx_i, cy = (float)cy_i;
    float kx = (float)shear_x_pct * 0.01f;
    float ky = (float)shear_y_pct * 0.01f;

    for (int32_t y = 0; y < h; y++) {
        float off_x = -((float)y - cy) * kx;
        AimPixel *drow = dst + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            float sx = (float)x + off_x;
            float sy = (float)y - ((float)x - cx) * ky;
            int32_t x0 = (int32_t)sx; if ((float)x0 > sx) x0--;
            int32_t y0 = (int32_t)sy; if ((float)y0 > sy) y0--;
            if (x0 < -1 || y0 < -1 || x0 >= w || y0 >= h) {
                drow[x] = aim_rgba(0, 0, 0, 0);
                continue;
            }
            float fx = sx - (float)x0; if (fx < 0.0f) fx = 0.0f; else if (fx > 1.0f) fx = 1.0f;
            float fy = sy - (float)y0; if (fy < 0.0f) fy = 0.0f; else if (fy > 1.0f) fy = 1.0f;
            drow[x] = bilerp_premul_fpu(
                sample_transparent_fpu(src, w, h, x0, y0), sample_transparent_fpu(src, w, h, x0 + 1, y0),
                sample_transparent_fpu(src, w, h, x0, y0 + 1), sample_transparent_fpu(src, w, h, x0 + 1, y0 + 1),
                fx, fy);
        }
    }
}

static const AimMathOps g_aim_math_fpu = {
    .name                  = "68881/68882/040/060 Hardware FPU",
    .is_fpu                = true,
    .blend_row             = fpu_blend_row,
    .composite_checker_row = fpu_composite_checker_row,
    .build_brush_dab       = fpu_build_brush_dab,
    .gaussian_blur_h       = fpu_gaussian_blur_h,
    .gaussian_blur_v       = fpu_gaussian_blur_v,
    .gaussian_blur_u8_h    = fpu_gaussian_blur_u8_h,
    .gaussian_blur_u8_v    = fpu_gaussian_blur_u8_v,
    .adjust_bc             = fpu_adjust_bc,
    .adjust_hsl            = fpu_adjust_hsl,
    .adjust_levels         = fpu_adjust_levels,
    .convolve_3x3          = fpu_convolve_3x3,
    .rotate_bilinear       = fpu_rotate_bilinear,
    .resize_bilinear       = fpu_resize_bilinear,
    .resize_u8_bilinear    = fpu_resize_u8_bilinear,
    .render_gradient       = fpu_render_gradient,
    .resize_bicubic        = fpu_resize_bicubic,
    .motion_blur           = fpu_motion_blur,
    .radial_blur           = fpu_radial_blur,
    .distort_twirl         = fpu_distort_twirl,
    .distort_wave          = fpu_distort_wave,
    .distort_pinch         = fpu_distort_pinch,
    .distort_ripple        = fpu_distort_ripple,
    .distort_shear         = fpu_distort_shear
};

const AimMathOps *aim_math_get_fpu(void) {
    return &g_aim_math_fpu;
}
