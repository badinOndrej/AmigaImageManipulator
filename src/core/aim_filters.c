#include "aim_filters.h"
#include "aim_math.h"
#include <stdlib.h>
#include <string.h>

static inline uint32_t div255(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

static AimPixel *extract_region(const AimLayer *layer, AimRect r) {
    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *buf = (AimPixel *)calloc(count, sizeof(AimPixel));
    if (!buf) return NULL;
    for (int32_t y = 0; y < r.h; y++) {
        for (int32_t x = 0; x < r.w; x++) {
            AimPixel p = aim_rgba(0, 0, 0, 0);
            aim_layer_get_pixel(layer, r.x + x, r.y + y, &p);
            buf[(size_t)y * (size_t)r.w + (size_t)x] = p;
        }
    }
    return buf;
}

/* Write filtered buffer back respecting 8-bit feathered selection mask & alpha_locked */
static void write_region_masked(const AimDocument *doc, AimLayer *layer, AimRect r, const AimPixel *buf) {
    for (int32_t y = 0; y < r.h; y++) {
        int32_t dy = r.y + y;
        for (int32_t x = 0; x < r.w; x++) {
            int32_t dx = r.x + x;
            uint32_t sel_a = aim_doc_sel_alpha_at(doc, dx, dy);
            if (sel_a == 0U) continue;

            AimPixel np = buf[(size_t)y * (size_t)r.w + (size_t)x];
            if (sel_a == 255U) {
                aim_layer_set_pixel(layer, dx, dy, np);
            } else {
                AimPixel op = aim_rgba(0, 0, 0, 0);
                aim_layer_get_pixel(layer, dx, dy, &op);
                uint32_t inv = 255U - sel_a;
                AimPixel blended = aim_rgba(
                    (uint8_t)div255(np.r * sel_a + op.r * inv),
                    (uint8_t)div255(np.g * sel_a + op.g * inv),
                    (uint8_t)div255(np.b * sel_a + op.b * inv),
                    (uint8_t)div255(np.a * sel_a + op.a * inv));
                aim_layer_set_pixel(layer, dx, dy, blended);
            }
        }
    }
}

bool aim_filter_brightness_contrast(AimDocument *doc, int32_t brightness, int32_t contrast) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Brightness/Contrast");
    aim_math_get()->adjust_bc(buf, r.w * r.h, brightness, contrast);
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_hsl(AimDocument *doc, int32_t hue_deg, int32_t sat_pct, int32_t light_pct) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Hue/Saturation");
    aim_math_get()->adjust_hsl(buf, r.w * r.h, hue_deg, sat_pct, light_pct);
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_levels(AimDocument *doc, uint8_t in_black, uint8_t in_white,
                       int32_t gamma_x100, uint8_t out_black, uint8_t out_white) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Levels");
    aim_math_get()->adjust_levels(buf, r.w * r.h, in_black, in_white,
                                  gamma_x100, out_black, out_white);
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_invert(AimDocument *doc) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    if (layer->editing_mask && layer->mask) {
        aim_doc_undo_begin_region(doc, doc->active_layer, r, "Invert Mask");
        for (int32_t y = r.y; y < r.y + r.h; y++) {
            for (int32_t x = r.x; x < r.x + r.w; x++) {
                uint32_t sel_a = aim_doc_sel_alpha_at(doc, x, y);
                if (sel_a == 0U) continue;
                uint8_t v = 0;
                if (aim_layer_get_mask(layer, x, y, &v)) {
                    uint8_t inv_v = (uint8_t)(255U - v);
                    uint8_t out = (sel_a == 255U) ? inv_v
                                  : (uint8_t)div255(inv_v * sel_a + v * (255U - sel_a));
                    aim_layer_set_mask(layer, x, y, out);
                }
            }
        }
        aim_doc_undo_commit(doc);
        aim_doc_mark_dirty(doc, r);
        return true;
    }

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Invert");
    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        buf[i].r = (uint8_t)(255 - buf[i].r);
        buf[i].g = (uint8_t)(255 - buf[i].g);
        buf[i].b = (uint8_t)(255 - buf[i].b);
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_grayscale(AimDocument *doc) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Grayscale");
    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        uint8_t lum = (uint8_t)((54U * buf[i].r + 183U * buf[i].g + 19U * buf[i].b + 128U) >> 8);
        buf[i].r = lum;
        buf[i].g = lum;
        buf[i].b = lum;
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_gaussian_blur(AimDocument *doc, int32_t radius_fp8) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    const AimMathOps *ops = aim_math_get();
    size_t count = (size_t)r.w * (size_t)r.h;

    if (layer->editing_mask && layer->mask) {
        uint8_t *src = (uint8_t *)calloc(count, 1);
        uint8_t *tmp = (uint8_t *)malloc(count);
        if (!src || !tmp) { free(src); free(tmp); return false; }
        for (int32_t y = 0; y < r.h; y++) {
            for (int32_t x = 0; x < r.w; x++) {
                uint8_t v = 0;
                aim_layer_get_mask(layer, r.x + x, r.y + y, &v);
                src[(size_t)y * (size_t)r.w + (size_t)x] = v;
            }
        }
        aim_doc_undo_begin_region(doc, doc->active_layer, r, "Blur Mask");
        ops->gaussian_blur_u8_h(tmp, src, r.w, r.h, radius_fp8);
        ops->gaussian_blur_u8_v(src, tmp, r.w, r.h, radius_fp8);
        for (int32_t y = 0; y < r.h; y++) {
            for (int32_t x = 0; x < r.w; x++) {
                uint32_t sel_a = aim_doc_sel_alpha_at(doc, r.x + x, r.y + y);
                if (sel_a == 0U) continue;
                uint8_t nv = src[(size_t)y * (size_t)r.w + (size_t)x];
                if (sel_a == 255U) {
                    aim_layer_set_mask(layer, r.x + x, r.y + y, nv);
                } else {
                    uint8_t ov = 0;
                    aim_layer_get_mask(layer, r.x + x, r.y + y, &ov);
                    aim_layer_set_mask(layer, r.x + x, r.y + y,
                                       (uint8_t)div255(nv * sel_a + ov * (255U - sel_a)));
                }
            }
        }
        aim_doc_undo_commit(doc);
        aim_doc_mark_dirty(doc, r);
        free(src); free(tmp);
        return true;
    }

    AimPixel *src = extract_region(layer, r);
    AimPixel *tmp = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !tmp) {
        free(src); free(tmp);
        return false;
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Gaussian Blur");
    ops->gaussian_blur_h(tmp, src, r.w, r.h, radius_fp8);
    ops->gaussian_blur_v(src, tmp, r.w, r.h, radius_fp8);
    write_region_masked(doc, layer, r, src);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);

    free(src);
    free(tmp);
    return true;
}

static bool apply_convolve(AimDocument *doc, const char *label,
                           const int32_t kernel[9], int32_t divisor, int32_t bias) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) {
        free(src); free(dst);
        return false;
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, label);
    aim_math_get()->convolve_3x3(dst, src, r.w, r.h, kernel, divisor, bias);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);

    free(src);
    free(dst);
    return true;
}

bool aim_filter_sharpen(AimDocument *doc, int32_t strength_pct) {
    if (strength_pct < 10) strength_pct = 10;
    if (strength_pct > 200) strength_pct = 200;
    int32_t s = (strength_pct + 25) / 50;
    if (s < 1) s = 1;
    int32_t kernel[9] = {
         0, -s,  0,
        -s, 1 + 4 * s, -s,
         0, -s,  0
    };
    return apply_convolve(doc, "Sharpen", kernel, 1, 0);
}

bool aim_filter_edge_detect(AimDocument *doc) {
    static const int32_t kernel[9] = {
        -1, -1, -1,
        -1,  8, -1,
        -1, -1, -1
    };
    return apply_convolve(doc, "Edge Detect", kernel, 1, 0);
}

bool aim_filter_emboss(AimDocument *doc) {
    static const int32_t kernel[9] = {
        -2, -1,  0,
        -1,  1,  1,
         0,  1,  2
    };
    return apply_convolve(doc, "Emboss", kernel, 1, 128);
}

bool aim_filter_unsharp_mask(AimDocument *doc, int32_t radius_fp8,
                             int32_t amount_pct, uint8_t threshold) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *orig = extract_region(layer, r);
    AimPixel *tmp  = (AimPixel *)malloc(count * sizeof(AimPixel));
    AimPixel *blur = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!orig || !tmp || !blur) {
        free(orig); free(tmp); free(blur);
        return false;
    }

    const AimMathOps *ops = aim_math_get();
    ops->gaussian_blur_h(tmp, orig, r.w, r.h, radius_fp8);
    ops->gaussian_blur_v(blur, tmp, r.w, r.h, radius_fp8);

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Unsharp Mask");
    for (size_t i = 0; i < count; i++) {
        int32_t dr = (int32_t)orig[i].r - (int32_t)blur[i].r;
        int32_t dg = (int32_t)orig[i].g - (int32_t)blur[i].g;
        int32_t db = (int32_t)orig[i].b - (int32_t)blur[i].b;
        int32_t ar = dr < 0 ? -dr : dr;
        int32_t ag = dg < 0 ? -dg : dg;
        int32_t ab = db < 0 ? -db : db;
        if (ar >= threshold) orig[i].r = aim_clamp_u8((int32_t)orig[i].r + (dr * amount_pct) / 100);
        if (ag >= threshold) orig[i].g = aim_clamp_u8((int32_t)orig[i].g + (dg * amount_pct) / 100);
        if (ab >= threshold) orig[i].b = aim_clamp_u8((int32_t)orig[i].b + (db * amount_pct) / 100);
    }
    write_region_masked(doc, layer, r, orig);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);

    free(orig); free(tmp); free(blur);
    return true;
}

bool aim_filter_motion_blur(AimDocument *doc, int32_t distance_px, int32_t angle_deg) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Motion Blur");
    aim_math_get()->motion_blur(dst, src, r.w, r.h, distance_px, angle_deg);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_radial_blur(AimDocument *doc, int32_t strength_pct, bool zoom_mode) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, zoom_mode ? "Zoom Blur" : "Spin Blur");
    aim_math_get()->radial_blur(dst, src, r.w, r.h, strength_pct, zoom_mode);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_twirl(AimDocument *doc, int32_t angle_deg) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Twirl");
    aim_math_get()->distort_twirl(dst, src, r.w, r.h, angle_deg);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_wave(AimDocument *doc, int32_t amp_px, int32_t wavelength_px) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Wave");
    aim_math_get()->distort_wave(dst, src, r.w, r.h, amp_px, wavelength_px);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

/* ==================== Milestone 7 ("GIMP-ify") Filters ==================== */

static uint32_t isqrt_flt(uint32_t n) {
    uint32_t res = 0, bit = 1U << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= res + bit) { n -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return res;
}

static int32_t isin_deg_q8(int32_t deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    int32_t sign = 1;
    if (deg >= 180) { deg -= 180; sign = -1; }
    if (deg > 90)   { deg = 180 - deg; }
    int32_t p = deg * (180 - deg);
    int32_t val = (4 * p * 256) / (40500 - p);
    return sign * val;
}

static inline uint32_t xorshift32(uint32_t *state) {
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

bool aim_filter_color_to_alpha(AimDocument *doc, AimPixel key_color,
                               uint8_t trans_thresh, uint8_t opaq_thresh) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    if (trans_thresh >= 255) trans_thresh = 254;
    if (opaq_thresh <= trans_thresh) opaq_thresh = (uint8_t)(trans_thresh + 1);
    int32_t t_span = (int32_t)opaq_thresh - (int32_t)trans_thresh;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    int32_t kr = key_color.r, kg = key_color.g, kb = key_color.b;
    size_t count = (size_t)r.w * (size_t)r.h;

    for (size_t i = 0; i < count; i++) {
        AimPixel p = buf[i];
        if (p.a == 0) continue;

        int32_t pr = p.r, pg = p.g, pb = p.b;
        int32_t ar = 0, ag = 0, ab = 0;

        if (pr > kr && kr < 255)      ar = ((pr - kr) * 255 + (255 - kr) / 2) / (255 - kr);
        else if (pr < kr && kr > 0)   ar = ((kr - pr) * 255 + kr / 2) / kr;

        if (pg > kg && kg < 255)      ag = ((pg - kg) * 255 + (255 - kg) / 2) / (255 - kg);
        else if (pg < kg && kg > 0)   ag = ((kg - pg) * 255 + kg / 2) / kg;

        if (pb > kb && kb < 255)      ab = ((pb - kb) * 255 + (255 - kb) / 2) / (255 - kb);
        else if (pb < kb && kb > 0)   ab = ((kb - pb) * 255 + kb / 2) / kb;

        int32_t a_min = ar > ag ? ar : ag;
        if (ab > a_min) a_min = ab;
        if (a_min > 255) a_min = 255;

        int32_t nf;
        if (a_min <= trans_thresh)      nf = 0;
        else if (a_min >= opaq_thresh)  nf = 255;
        else                            nf = ((a_min - trans_thresh) * 255 + t_span / 2) / t_span;

        if (nf <= 0) {
            buf[i] = aim_rgba(0, 0, 0, 0);
        } else {
            int32_t nr = kr + ((pr - kr) * 255) / nf;
            int32_t ng = kg + ((pg - kg) * 255) / nf;
            int32_t nb = kb + ((pb - kb) * 255) / nf;
            uint8_t na = (uint8_t)div255((uint32_t)p.a * (uint32_t)nf);
            buf[i] = aim_rgba(aim_clamp_u8(nr), aim_clamp_u8(ng), aim_clamp_u8(nb), na);
        }
    }

    bool saved_alock = layer->alpha_locked;
    layer->alpha_locked = false;
    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Color to Alpha");
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    layer->alpha_locked = saved_alock;
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_add_noise(AimDocument *doc, int32_t strength,
                          bool monochrome, bool gaussian) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    if (strength < 1) strength = 1;
    if (strength > 128) strength = 128;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    uint32_t rng = 0x243F6A88U ^ ((uint32_t)r.w * 2654435761U) ^ ((uint32_t)r.h * 2246822519U);
    if (rng == 0U) rng = 0xDEADBEEFU;
    int32_t range = strength * 2 + 1;
    size_t count = (size_t)r.w * (size_t)r.h;

    for (size_t i = 0; i < count; i++) {
        if (buf[i].a == 0) continue;
        int32_t dr, dg, db;
        if (gaussian) {
            int32_t u1 = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
            int32_t u2 = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
            int32_t u3 = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
            dr = (u1 + u2 + u3) * 2 / 3;
            if (monochrome) {
                dg = dr; db = dr;
            } else {
                int32_t v1 = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
                int32_t v2 = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
                int32_t v3 = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
                dg = (v1 + v2 + v3) * 2 / 3;
                int32_t w1 = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
                int32_t w2 = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
                int32_t w3 = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
                db = (w1 + w2 + w3) * 2 / 3;
            }
        } else {
            dr = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
            if (monochrome) {
                dg = dr; db = dr;
            } else {
                dg = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
                db = (int32_t)(xorshift32(&rng) % (uint32_t)range) - strength;
            }
        }
        buf[i].r = aim_clamp_u8((int32_t)buf[i].r + dr);
        buf[i].g = aim_clamp_u8((int32_t)buf[i].g + dg);
        buf[i].b = aim_clamp_u8((int32_t)buf[i].b + db);
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Add Noise");
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_lens_flare(AimDocument *doc, int32_t cx_pct, int32_t cy_pct,
                           int32_t radius_pct, int32_t intensity_pct) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    if (cx_pct < 0) cx_pct = 0; else if (cx_pct > 100) cx_pct = 100;
    if (cy_pct < 0) cy_pct = 0; else if (cy_pct > 100) cy_pct = 100;
    if (radius_pct < 5) radius_pct = 5; else if (radius_pct > 150) radius_pct = 150;
    if (intensity_pct < 10) intensity_pct = 10; else if (intensity_pct > 200) intensity_pct = 200;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    int32_t cx = (r.w * cx_pct) / 100;
    int32_t cy = (r.h * cy_pct) / 100;
    int32_t mx = r.w / 2, my = r.h / 2;
    int32_t rad = ((r.w < r.h ? r.w : r.h) * radius_pct) / 100;
    if (rad < 12) rad = 12;

    /* 3 secondary chromatic bokeh ghosts along the optical axis through center */
    int32_t gx[3], gy[3], gr[3];
    static const int32_t g_pos[3] = { 65, 135, 175 }; /* percent along flare->center ray */
    static const int32_t g_rad[3] = { 18, 28, 14 };
    static const uint8_t g_col[3][3] = {
        { 90, 210, 255 },  /* Cyan ring */
        { 255, 190, 95 },  /* Warm amber disc */
        { 180, 120, 255 }  /* Violet ghost */
    };
    for (int g = 0; g < 3; g++) {
        gx[g] = cx + ((mx - cx) * g_pos[g]) / 100;
        gy[g] = cy + ((my - cy) * g_pos[g]) / 100;
        gr[g] = (rad * g_rad[g]) / 100;
        if (gr[g] < 4) gr[g] = 4;
    }

    for (int32_t y = 0; y < r.h; y++) {
        int32_t dy = y - cy;
        AimPixel *row = buf + (size_t)y * (size_t)r.w;
        for (int32_t x = 0; x < r.w; x++) {
            int32_t dx = x - cx;
            uint32_t d = isqrt_flt((uint32_t)((int64_t)dx * dx + (int64_t)dy * dy));
            int32_t fr = 0, fg = 0, fb = 0;

            /* 1. Bright core + soft radial halo */
            if ((int32_t)d < rad) {
                int32_t t = 256 - ((int32_t)d * 256) / rad; /* 256 at center -> 0 at edge */
                int32_t t2 = (t * t) >> 8;
                int32_t t4 = (t2 * t2) >> 8;
                /* Hot core (white) + golden-orange outer glow */
                fr += (t4 * 255 + t2 * 145) >> 8;
                fg += (t4 * 250 + t2 * 105) >> 8;
                fb += (t4 * 235 + t2 * 55)  >> 8;

                /* Subtle chromatic rainbow ring around 55% of radius */
                int32_t ring_d = (int32_t)d - (rad * 55) / 100;
                int32_t ring_w = rad / 8;
                if (ring_w < 3) ring_w = 3;
                if (ring_d < 0) ring_d = -ring_d;
                if (ring_d < ring_w) {
                    int32_t rt = ((ring_w - ring_d) * 75) / ring_w;
                    fr += (rt * 210) >> 8;
                    fg += (rt * 170) >> 8;
                    fb += (rt * 255) >> 8;
                }

                /* 6-point diffraction starburst along 3 axes (0, 60, 120 deg) */
                if (d > 0) {
                    int32_t p0 = dy < 0 ? -dy : dy;
                    int32_t p1 = (dx * 222 - dy * 128) >> 8; if (p1 < 0) p1 = -p1;
                    int32_t p2 = (dx * 222 + dy * 128) >> 8; if (p2 < 0) p2 = -p2;
                    int32_t mp = p0 < p1 ? p0 : p1;
                    if (p2 < mp) mp = p2;
                    /* Sharp spike falloff when perpendicular distance mp is small */
                    int32_t spike_w = 2 + (int32_t)d / 18;
                    if (mp < spike_w) {
                        int32_t s = ((spike_w - mp) * t) / spike_w;
                        int32_t ray = (s * 170) >> 8;
                        fr += ray;
                        fg += (ray * 240) >> 8;
                        fb += (ray * 200) >> 8;
                    }
                }
            }

            /* 2. Secondary bokeh ghosts along optical axis */
            for (int g = 0; g < 3; g++) {
                int32_t gdx = x - gx[g], gdy = y - gy[g];
                int32_t gr2 = gr[g] * gr[g];
                int32_t gd2 = gdx * gdx + gdy * gdy;
                if (gd2 < gr2) {
                    int32_t gd = (int32_t)isqrt_flt((uint32_t)gd2);
                    int32_t gt = (g == 0)
                                 ? (gd * 100) / gr[g] /* ring brighter near rim */
                                 : ((gr[g] - gd) * 80) / gr[g];
                    fr += (gt * g_col[g][0]) >> 8;
                    fg += (gt * g_col[g][1]) >> 8;
                    fb += (gt * g_col[g][2]) >> 8;
                }
            }

            if (fr > 0 || fg > 0 || fb > 0) {
                fr = (fr * intensity_pct) / 100;
                fg = (fg * intensity_pct) / 100;
                fb = (fb * intensity_pct) / 100;
                if (fr > 255) fr = 255;
                if (fg > 255) fg = 255;
                if (fb > 255) fb = 255;

                /* Screen-like additive blend so dark regions glow cleanly without harsh clipping */
                AimPixel p = row[x];
                int32_t nr = p.r + fr - ((p.r * fr) >> 8);
                int32_t ng = p.g + fg - ((p.g * fg) >> 8);
                int32_t nb = p.b + fb - ((p.b * fb) >> 8);
                int32_t fmax = fr > fg ? (fr > fb ? fr : fb) : (fg > fb ? fg : fb);
                int32_t na = p.a + fmax - ((p.a * fmax) >> 8);
                row[x] = aim_rgba(aim_clamp_u8(nr), aim_clamp_u8(ng),
                                  aim_clamp_u8(nb), aim_clamp_u8(na));
            }
        }
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Lens Flare");
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_drop_shadow(AimDocument *doc, int32_t off_x, int32_t off_y,
                            int32_t blur_radius_fp8, uint8_t opacity,
                            AimPixel color, bool new_layer) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || (!new_layer && layer->locked)) return false;
    if (new_layer && doc->layer_count >= AIM_MAX_LAYERS) return false;

    int32_t w = doc->width, h = doc->height;
    size_t cnt = (size_t)w * (size_t)h;
    uint8_t *sh_a = (uint8_t *)calloc(cnt, 1);
    uint8_t *tmp  = (uint8_t *)malloc(cnt);
    if (!sh_a || !tmp) { free(sh_a); free(tmp); return false; }

    /* Extract active layer alpha shifted by (off_x, off_y) */
    for (int32_t y = 0; y < h; y++) {
        int32_t sy = y - off_y;
        if (sy < 0 || sy >= h) continue;
        uint8_t *drow = sh_a + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            int32_t sx = x - off_x;
            if (sx < 0 || sx >= w) continue;
            uint32_t sel_a = aim_doc_sel_alpha_at(doc, sx, sy);
            if (sel_a == 0U) continue;
            AimPixel p = aim_rgba(0, 0, 0, 0);
            if (!aim_layer_get_pixel(layer, sx, sy, &p) || p.a == 0) continue;
            uint32_t a = p.a;
            if (layer->mask && layer->mask_enabled) {
                uint8_t mv = 255;
                if (aim_layer_get_mask(layer, sx, sy, &mv)) {
                    a = div255(a * (uint32_t)mv);
                }
            }
            if (sel_a < 255U) a = div255(a * sel_a);
            drow[x] = (uint8_t)a;
        }
    }

    if (blur_radius_fp8 > 0) {
        const AimMathOps *ops = aim_math_get();
        ops->gaussian_blur_u8_h(tmp, sh_a, w, h, blur_radius_fp8);
        ops->gaussian_blur_u8_v(sh_a, tmp, w, h, blur_radius_fp8);
    }
    free(tmp);

    if (opacity < 255) {
        for (size_t i = 0; i < cnt; i++) {
            sh_a[i] = (uint8_t)div255((uint32_t)sh_a[i] * (uint32_t)opacity);
        }
    }

    if (new_layer) {
        AimLayer *sh_layer = aim_layer_create("Drop Shadow", w, h, aim_rgba(0, 0, 0, 0));
        if (!sh_layer) { free(sh_a); return false; }
        for (size_t i = 0; i < cnt; i++) {
            if (sh_a[i] > 0) {
                sh_layer->pixels[i] = aim_rgba(color.r, color.g, color.b, sh_a[i]);
            }
        }
        free(sh_a);

        bool rec = aim_doc_undo_begin_snapshot(doc, "Drop Shadow");
        int32_t ins = doc->active_layer;
        for (int32_t i = doc->layer_count; i > ins; i--) {
            doc->layers[i] = doc->layers[i - 1];
        }
        doc->layers[ins] = sh_layer;
        doc->layer_count++;
        doc->active_layer = ins + 1; /* Keep original layer active */
        doc->modified = true;
        aim_doc_mark_all_dirty(doc);
        if (rec) aim_doc_undo_commit(doc);
        return true;
    }

    /* In-place Destination-Over behind active layer pixels */
    AimRect full = aim_rect_make(0, 0, w, h);
    AimPixel *buf = extract_region(layer, full);
    if (!buf) { free(sh_a); return false; }

    for (size_t i = 0; i < cnt; i++) {
        uint32_t da = sh_a[i];
        if (da == 0U) continue;
        AimPixel src = buf[i];
        uint32_t sa = src.a;
        if (sa == 255U) continue;
        uint32_t inv_sa = 255U - sa;
        uint32_t da_eff = div255(da * inv_sa);
        uint32_t out_a = sa + da_eff;
        if (out_a == 0U) continue;
        uint32_t nr = (src.r * sa + color.r * da_eff + out_a / 2U) / out_a;
        uint32_t ng = (src.g * sa + color.g * da_eff + out_a / 2U) / out_a;
        uint32_t nb = (src.b * sa + color.b * da_eff + out_a / 2U) / out_a;
        buf[i] = aim_rgba(nr > 255U ? 255U : (uint8_t)nr,
                          ng > 255U ? 255U : (uint8_t)ng,
                          nb > 255U ? 255U : (uint8_t)nb,
                          out_a > 255U ? 255U : (uint8_t)out_a);
    }

    bool saved_alock = layer->alpha_locked;
    layer->alpha_locked = false;
    aim_doc_undo_begin_region(doc, doc->active_layer, full, "Drop Shadow");
    for (int32_t y = 0; y < h; y++) {
        for (int32_t x = 0; x < w; x++) {
            aim_layer_set_pixel(layer, x, y, buf[(size_t)y * (size_t)w + (size_t)x]);
        }
    }
    aim_doc_undo_commit(doc);
    layer->alpha_locked = saved_alock;
    aim_doc_mark_all_dirty(doc);
    free(buf);
    free(sh_a);
    return true;
}

bool aim_filter_bevel_chamfer(AimDocument *doc, int32_t width_px, int32_t depth_pct,
                              int32_t angle_deg, int32_t style) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    if (width_px < 1) width_px = 1;
    if (width_px > 24) width_px = 24;
    if (depth_pct < 10) depth_pct = 10;
    if (depth_pct > 200) depth_pct = 200;
    if (style < 0) style = 0;
    if (style > 2) style = 2;

    size_t cnt = (size_t)r.w * (size_t)r.h;
    AimPixel *buf = extract_region(layer, r);
    uint16_t *dist = (uint16_t *)malloc(cnt * sizeof(uint16_t));
    uint8_t  *hmap = (uint8_t *)malloc(cnt);
    uint8_t  *hsm  = (uint8_t *)malloc(cnt);
    if (!buf || !dist || !hmap || !hsm) {
        free(buf); free(dist); free(hmap); free(hsm);
        return false;
    }

    /* Check whether the layer/region has transparency (shape/text) or is fully opaque */
    bool has_alpha_edges = false;
    for (size_t i = 0; i < cnt; i++) {
        if (buf[i].a < 128) { has_alpha_edges = true; break; }
    }

    int32_t max_d = width_px * 3;
    if (has_alpha_edges) {
        /* Initialize Chamfer 3-4 distance transform */
        for (size_t i = 0; i < cnt; i++) {
            bool inside = (buf[i].a >= 128);
            if (style == 1) {
                /* Outer chamfer: distance outside opaque pixels */
                dist[i] = inside ? 0U : (uint16_t)max_d;
            } else {
                /* Inner bevel / Emboss: distance inside opaque pixels */
                dist[i] = inside ? (uint16_t)max_d : 0U;
            }
        }
        /* Forward pass */
        for (int32_t y = 0; y < r.h; y++) {
            for (int32_t x = 0; x < r.w; x++) {
                size_t idx = (size_t)y * (size_t)r.w + (size_t)x;
                uint16_t d = dist[idx];
                if (d == 0) continue;
                if (x > 0) {
                    uint16_t v = (uint16_t)(dist[idx - 1] + 3);
                    if (v < d) d = v;
                }
                if (y > 0) {
                    size_t up = idx - (size_t)r.w;
                    uint16_t v = (uint16_t)(dist[up] + 3);
                    if (v < d) d = v;
                    if (x > 0) {
                        uint16_t vd = (uint16_t)(dist[up - 1] + 4);
                        if (vd < d) d = vd;
                    }
                    if (x + 1 < r.w) {
                        uint16_t vd = (uint16_t)(dist[up + 1] + 4);
                        if (vd < d) d = vd;
                    }
                }
                dist[idx] = d;
            }
        }
        /* Backward pass */
        for (int32_t y = r.h - 1; y >= 0; y--) {
            for (int32_t x = r.w - 1; x >= 0; x--) {
                size_t idx = (size_t)y * (size_t)r.w + (size_t)x;
                uint16_t d = dist[idx];
                if (d == 0) continue;
                if (x + 1 < r.w) {
                    uint16_t v = (uint16_t)(dist[idx + 1] + 3);
                    if (v < d) d = v;
                }
                if (y + 1 < r.h) {
                    size_t dn = idx + (size_t)r.w;
                    uint16_t v = (uint16_t)(dist[dn] + 3);
                    if (v < d) d = v;
                    if (x > 0) {
                        uint16_t vd = (uint16_t)(dist[dn - 1] + 4);
                        if (vd < d) d = vd;
                    }
                    if (x + 1 < r.w) {
                        uint16_t vd = (uint16_t)(dist[dn + 1] + 4);
                        if (vd < d) d = vd;
                    }
                }
                dist[idx] = d;
            }
        }
        for (size_t i = 0; i < cnt; i++) {
            uint32_t d = dist[i] > (uint16_t)max_d ? (uint32_t)max_d : (uint32_t)dist[i];
            if (style == 1) {
                hmap[i] = (uint8_t)(255U - (d * 255U) / (uint32_t)max_d);
            } else {
                hmap[i] = (uint8_t)((d * 255U) / (uint32_t)max_d);
            }
        }
    } else {
        /* Fully opaque layer/selection: create 3D beveled button border frame */
        for (int32_t y = 0; y < r.h; y++) {
            int32_t dy = y < (r.h - 1 - y) ? y : (r.h - 1 - y);
            for (int32_t x = 0; x < r.w; x++) {
                int32_t dx = x < (r.w - 1 - x) ? x : (r.w - 1 - x);
                int32_t bd = dx < dy ? dx : dy;
                if (bd > width_px) bd = width_px;
                hmap[(size_t)y * (size_t)r.w + (size_t)x] = (uint8_t)((bd * 255) / width_px);
            }
        }
    }
    free(dist);

    /* 1-pass 3x3 smoothing for clean anti-aliased bevel normals */
    for (int32_t y = 0; y < r.h; y++) {
        int32_t ym = y > 0 ? y - 1 : 0;
        int32_t yp = y + 1 < r.h ? y + 1 : r.h - 1;
        for (int32_t x = 0; x < r.w; x++) {
            int32_t xm = x > 0 ? x - 1 : 0;
            int32_t xp = x + 1 < r.w ? x + 1 : r.w - 1;
            uint32_t s = (uint32_t)hmap[(size_t)ym * (size_t)r.w + (size_t)xm] +
                         (uint32_t)hmap[(size_t)ym * (size_t)r.w + (size_t)x] * 2U +
                         (uint32_t)hmap[(size_t)ym * (size_t)r.w + (size_t)xp] +
                         (uint32_t)hmap[(size_t)y  * (size_t)r.w + (size_t)xm] * 2U +
                         (uint32_t)hmap[(size_t)y  * (size_t)r.w + (size_t)x] * 4U +
                         (uint32_t)hmap[(size_t)y  * (size_t)r.w + (size_t)xp] * 2U +
                         (uint32_t)hmap[(size_t)yp * (size_t)r.w + (size_t)xm] +
                         (uint32_t)hmap[(size_t)yp * (size_t)r.w + (size_t)x] * 2U +
                         (uint32_t)hmap[(size_t)yp * (size_t)r.w + (size_t)xp];
            hsm[(size_t)y * (size_t)r.w + (size_t)x] = (uint8_t)((s + 8U) >> 4);
        }
    }
    free(hmap);

    /* Directional light vector in Q8 */
    int32_t lx = isin_deg_q8(angle_deg + 90);
    int32_t ly = isin_deg_q8(angle_deg);

    for (int32_t y = 0; y < r.h; y++) {
        int32_t ym = y > 0 ? y - 1 : 0;
        int32_t yp = y + 1 < r.h ? y + 1 : r.h - 1;
        for (int32_t x = 0; x < r.w; x++) {
            size_t idx = (size_t)y * (size_t)r.w + (size_t)x;
            AimPixel p = buf[idx];
            if (style != 1 && p.a == 0) continue;

            int32_t xm = x > 0 ? x - 1 : 0;
            int32_t xp = x + 1 < r.w ? x + 1 : r.w - 1;
            int32_t gx = (int32_t)hsm[(size_t)y * (size_t)r.w + (size_t)xp] -
                         (int32_t)hsm[(size_t)y * (size_t)r.w + (size_t)xm];
            int32_t gy = (int32_t)hsm[(size_t)yp * (size_t)r.w + (size_t)x] -
                         (int32_t)hsm[(size_t)ym * (size_t)r.w + (size_t)x];
            if (style == 2) { gx = -gx; gy = -gy; } /* Emboss flips slope */

            int32_t shade = ((gx * lx + gy * ly) * depth_pct) / (256 * 35);
            if (shade == 0) continue;

            if (style == 1 && p.a == 0) {
                /* Outer chamfer renders a shaded rim around transparent edge */
                uint8_t rim_a = hsm[idx];
                if (rim_a > 4) {
                    int32_t v = 128 + shade;
                    uint8_t cv = aim_clamp_u8(v);
                    buf[idx] = aim_rgba(cv, cv, cv, rim_a);
                }
            } else if (shade > 0) {
                int32_t s = shade > 255 ? 255 : shade;
                p.r = aim_clamp_u8((int32_t)p.r + (((255 - (int32_t)p.r) * s) >> 8));
                p.g = aim_clamp_u8((int32_t)p.g + (((255 - (int32_t)p.g) * s) >> 8));
                p.b = aim_clamp_u8((int32_t)p.b + (((255 - (int32_t)p.b) * s) >> 8));
                buf[idx] = p;
            } else {
                int32_t s = -shade;
                if (s > 255) s = 255;
                int32_t keep = 256 - s;
                p.r = (uint8_t)(((int32_t)p.r * keep) >> 8);
                p.g = (uint8_t)(((int32_t)p.g * keep) >> 8);
                p.b = (uint8_t)(((int32_t)p.b * keep) >> 8);
                buf[idx] = p;
            }
        }
    }
    free(hsm);

    bool saved_alock = layer->alpha_locked;
    if (style == 1) layer->alpha_locked = false;
    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Bevel & Chamfer");
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    layer->alpha_locked = saved_alock;
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_pixelate(AimDocument *doc, int32_t block_px) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    if (block_px < 2) block_px = 2;
    if (block_px > 64) block_px = 64;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    for (int32_t by = 0; by < r.h; by += block_px) {
        int32_t y1 = by + block_px; if (y1 > r.h) y1 = r.h;
        for (int32_t bx = 0; bx < r.w; bx += block_px) {
            int32_t x1 = bx + block_px; if (x1 > r.w) x1 = r.w;
            uint32_t sr = 0, sg = 0, sb = 0, sa = 0, n = 0;
            for (int32_t y = by; y < y1; y++) {
                AimPixel *row = buf + (size_t)y * (size_t)r.w;
                for (int32_t x = bx; x < x1; x++) {
                    AimPixel p = row[x];
                    sr += (uint32_t)p.r * p.a;
                    sg += (uint32_t)p.g * p.a;
                    sb += (uint32_t)p.b * p.a;
                    sa += p.a;
                    n++;
                }
            }
            AimPixel avg = aim_rgba(0, 0, 0, 0);
            if (sa > 0U && n > 0U) {
                uint32_t out_a = (sa + n / 2U) / n;
                avg = aim_rgba((uint8_t)(sr / sa), (uint8_t)(sg / sa),
                               (uint8_t)(sb / sa), out_a > 255U ? 255U : (uint8_t)out_a);
            }
            for (int32_t y = by; y < y1; y++) {
                AimPixel *row = buf + (size_t)y * (size_t)r.w;
                for (int32_t x = bx; x < x1; x++) row[x] = avg;
            }
        }
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Pixelate");
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_pinch(AimDocument *doc, int32_t amount_pct) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Pinch / Spherize");
    aim_math_get()->distort_pinch(dst, src, r.w, r.h, amount_pct);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_ripple(AimDocument *doc, int32_t amp_px, int32_t wavelength_px) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Concentric Ripple");
    aim_math_get()->distort_ripple(dst, src, r.w, r.h, amp_px, wavelength_px);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_shear(AimDocument *doc, int32_t shear_x_pct, int32_t shear_y_pct) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Shear");
    aim_math_get()->distort_shear(dst, src, r.w, r.h, shear_x_pct, shear_y_pct);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}
