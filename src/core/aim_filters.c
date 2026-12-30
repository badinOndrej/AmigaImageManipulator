#include "aim_filters.h"
#include "aim_math.h"
#include <stdlib.h>
#include <string.h>

static inline uint32_t div255(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

/* Target filter rectangle in document coordinates:
 * - When a selection is active: the selection bounds (clipped to document).
 * - When no selection is active: the active layer's own bounds (offset + size)
 *   so center-based filters (Twirl, Pinch, Ripple, Wave, Shear, Radial Blur,
 *   Lens Flare, Bevel, etc.) always apply around the layer's center and full
 *   extent — matching live draft previews and preserving off-canvas layer pixels! */
static AimRect filter_target_rect(const AimDocument *doc, const AimLayer *layer) {
    if (!doc || !layer) return aim_rect_make(0, 0, 0, 0);
    if (doc->has_selection && !aim_rect_empty(doc->selection)) {
        return aim_rect_clip(doc->selection, doc->width, doc->height);
    }
    return aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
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
    if (layer && layer->is_text_layer) aim_layer_rasterize(layer);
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
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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

bool aim_filter_radial_blur_at(AimDocument *doc, int32_t strength_pct, bool zoom_mode,
                               int32_t pivot_doc_x, int32_t pivot_doc_y) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, zoom_mode ? "Zoom Blur" : "Spin Blur");
    aim_math_get()->radial_blur(dst, src, r.w, r.h, strength_pct, zoom_mode,
                                pivot_doc_x - r.x, pivot_doc_y - r.y);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_radial_blur(AimDocument *doc, int32_t strength_pct, bool zoom_mode) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer) return false;
    AimRect r = filter_target_rect(doc, layer);
    return aim_filter_radial_blur_at(doc, strength_pct, zoom_mode, r.x + r.w / 2, r.y + r.h / 2);
}

bool aim_filter_twirl_at(AimDocument *doc, int32_t angle_deg,
                         int32_t pivot_doc_x, int32_t pivot_doc_y) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Twirl");
    aim_math_get()->distort_twirl(dst, src, r.w, r.h, angle_deg,
                                  pivot_doc_x - r.x, pivot_doc_y - r.y);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_twirl(AimDocument *doc, int32_t angle_deg) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer) return false;
    AimRect r = filter_target_rect(doc, layer);
    return aim_filter_twirl_at(doc, angle_deg, r.x + r.w / 2, r.y + r.h / 2);
}

bool aim_filter_wave(AimDocument *doc, int32_t amp_px, int32_t wavelength_px) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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

bool aim_filter_lens_flare_at(AimDocument *doc, int32_t pivot_doc_x, int32_t pivot_doc_y,
                              int32_t radius_pct, int32_t intensity_pct) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    if (radius_pct < 5) radius_pct = 5; else if (radius_pct > 150) radius_pct = 150;
    if (intensity_pct < 10) intensity_pct = 10; else if (intensity_pct > 200) intensity_pct = 200;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    int32_t cx = pivot_doc_x - r.x;
    int32_t cy = pivot_doc_y - r.y;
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

bool aim_filter_lens_flare(AimDocument *doc, int32_t cx_pct, int32_t cy_pct,
                           int32_t radius_pct, int32_t intensity_pct) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (cx_pct < 0) cx_pct = 0; else if (cx_pct > 100) cx_pct = 100;
    if (cy_pct < 0) cy_pct = 0; else if (cy_pct > 100) cy_pct = 100;
    return aim_filter_lens_flare_at(doc, r.x + (r.w * cx_pct) / 100, r.y + (r.h * cy_pct) / 100,
                                    radius_pct, intensity_pct);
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
    AimRect r = filter_target_rect(doc, layer);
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
    AimRect r = filter_target_rect(doc, layer);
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

bool aim_filter_pinch_at(AimDocument *doc, int32_t amount_pct,
                         int32_t pivot_doc_x, int32_t pivot_doc_y) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Pinch / Spherize");
    aim_math_get()->distort_pinch(dst, src, r.w, r.h, amount_pct,
                                  pivot_doc_x - r.x, pivot_doc_y - r.y);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_pinch(AimDocument *doc, int32_t amount_pct) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer) return false;
    AimRect r = filter_target_rect(doc, layer);
    return aim_filter_pinch_at(doc, amount_pct, r.x + r.w / 2, r.y + r.h / 2);
}

bool aim_filter_ripple_at(AimDocument *doc, int32_t amp_px, int32_t wavelength_px,
                          int32_t pivot_doc_x, int32_t pivot_doc_y) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Concentric Ripple");
    aim_math_get()->distort_ripple(dst, src, r.w, r.h, amp_px, wavelength_px,
                                   pivot_doc_x - r.x, pivot_doc_y - r.y);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_ripple(AimDocument *doc, int32_t amp_px, int32_t wavelength_px) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer) return false;
    AimRect r = filter_target_rect(doc, layer);
    return aim_filter_ripple_at(doc, amp_px, wavelength_px, r.x + r.w / 2, r.y + r.h / 2);
}

bool aim_filter_shear_at(AimDocument *doc, int32_t shear_x_pct, int32_t shear_y_pct,
                         int32_t pivot_doc_x, int32_t pivot_doc_y) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Shear");
    aim_math_get()->distort_shear(dst, src, r.w, r.h, shear_x_pct, shear_y_pct,
                                  pivot_doc_x - r.x, pivot_doc_y - r.y);
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_shear(AimDocument *doc, int32_t shear_x_pct, int32_t shear_y_pct) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer) return false;
    AimRect r = filter_target_rect(doc, layer);
    return aim_filter_shear_at(doc, shear_x_pct, shear_y_pct, r.x + r.w / 2, r.y + r.h / 2);
}

/* ==================== Module 3: Color & Tone Adjustments ==================== */

void aim_curves_init(AimCurvesParams *p) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
    for (int c = 0; c < AIM_CURVE_CHANNEL_COUNT; c++) {
        p->ch[c].count = 2;
        p->ch[c].pts[0] = (AimCurvePoint){   0,   0 };
        p->ch[c].pts[1] = (AimCurvePoint){ 255, 255 };
    }
}

void aim_curve_sort_points(AimCurveChannelData *cd) {
    if (!cd || cd->count < 2) return;
    if (cd->count > AIM_MAX_CURVE_PTS) cd->count = AIM_MAX_CURVE_PTS;
    for (int32_t i = 1; i < cd->count; i++) {
        AimCurvePoint key = cd->pts[i];
        int32_t j = i - 1;
        while (j >= 0 && cd->pts[j].x > key.x) {
            cd->pts[j + 1] = cd->pts[j];
            j--;
        }
        cd->pts[j + 1] = key;
    }
}

/* Pure-integer Fritsch-Carlson monotone cubic Hermite spline -> 256-entry LUT */
void aim_curve_build_lut(const AimCurveChannelData *cd, uint8_t lut[256]) {
    if (!lut) return;
    if (!cd || cd->count <= 0) {
        for (int i = 0; i < 256; i++) lut[i] = (uint8_t)i;
        return;
    }
    AimCurveChannelData s = *cd;
    if (s.count > AIM_MAX_CURVE_PTS) s.count = AIM_MAX_CURVE_PTS;
    aim_curve_sort_points(&s);

    if (s.count == 1) {
        memset(lut, s.pts[0].y, 256);
        return;
    }

    int32_t n = s.count;
    int32_t sec[AIM_MAX_CURVE_PTS]; /* segment secant slopes in Q8 */
    int32_t tan[AIM_MAX_CURVE_PTS]; /* node tangents in Q8 */
    memset(sec, 0, sizeof(sec));
    memset(tan, 0, sizeof(tan));

    for (int32_t i = 0; i < n - 1; i++) {
        int32_t dx = (int32_t)s.pts[i + 1].x - (int32_t)s.pts[i].x;
        int32_t dy = (int32_t)s.pts[i + 1].y - (int32_t)s.pts[i].y;
        sec[i] = (dx > 0) ? ((dy * 256) / dx) : 0;
    }

    tan[0] = sec[0];
    tan[n - 1] = sec[n - 2];
    for (int32_t i = 1; i < n - 1; i++) {
        int32_t d0 = sec[i - 1];
        int32_t d1 = sec[i];
        if ((d0 <= 0 && d1 >= 0) || (d0 >= 0 && d1 <= 0)) {
            tan[i] = 0;
        } else {
            int32_t m = (d0 + d1) / 2;
            int32_t a0 = d0 < 0 ? -d0 : d0;
            int32_t a1 = d1 < 0 ? -d1 : d1;
            int32_t lim = 3 * (a0 < a1 ? a0 : a1);
            if (m > lim) m = lim;
            if (m < -lim) m = -lim;
            tan[i] = m;
        }
    }

    for (int32_t x = 0; x <= s.pts[0].x; x++) lut[x] = s.pts[0].y;
    for (int32_t x = s.pts[n - 1].x; x < 256; x++) lut[x] = s.pts[n - 1].y;

    for (int32_t i = 0; i < n - 1; i++) {
        int32_t x0 = s.pts[i].x, x1 = s.pts[i + 1].x;
        int32_t y0 = s.pts[i].y, y1 = s.pts[i + 1].y;
        int32_t dx = x1 - x0;
        if (dx <= 0) continue;
        int64_t dx2 = (int64_t)dx * dx;
        int64_t dx3 = dx2 * dx;
        int64_t denom = dx3 * 256LL;
        int64_t m0 = tan[i];
        int64_t m1 = tan[i + 1];

        for (int32_t x = x0; x <= x1; x++) {
            int64_t ds = x - x0;
            int64_t du = dx - ds;
            /* Exact integer cubic Hermite numerator over (dx^3 * 256) */
            int64_t num = du * du * (2 * ds + dx) * y0 * 256LL
                        + ds * ds * (2 * du + dx) * y1 * 256LL
                        + ds * du * du * dx * m0
                        - ds * ds * du * dx * m1;
            int32_t v = (int32_t)((num >= 0 ? (num + denom / 2) : (num - denom / 2)) / denom);
            lut[x] = aim_clamp_u8(v);
        }
    }
}

bool aim_filter_curves(AimDocument *doc, const AimCurvesParams *params) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !params) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    uint8_t lut_rgb[256], lut_r[256], lut_g[256], lut_b[256], lut_a[256];
    aim_curve_build_lut(&params->ch[AIM_CURVE_RGB],   lut_rgb);
    aim_curve_build_lut(&params->ch[AIM_CURVE_RED],   lut_r);
    aim_curve_build_lut(&params->ch[AIM_CURVE_GREEN], lut_g);
    aim_curve_build_lut(&params->ch[AIM_CURVE_BLUE],  lut_b);
    aim_curve_build_lut(&params->ch[AIM_CURVE_ALPHA], lut_a);

    uint8_t cr[256], cg[256], cb[256];
    bool alpha_changed = false;
    for (int i = 0; i < 256; i++) {
        cr[i] = lut_rgb[lut_r[i]];
        cg[i] = lut_rgb[lut_g[i]];
        cb[i] = lut_rgb[lut_b[i]];
        if (lut_a[i] != (uint8_t)i) alpha_changed = true;
    }

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Curves");
    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        buf[i].r = cr[buf[i].r];
        buf[i].g = cg[buf[i].g];
        buf[i].b = cb[buf[i].b];
        if (alpha_changed) buf[i].a = lut_a[buf[i].a];
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

void aim_color_balance_init(AimColorBalanceParams *p) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
    p->preserve_luma = true;
}

bool aim_filter_color_balance(AimDocument *doc, const AimColorBalanceParams *params) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !params) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    uint8_t lut[3][256];
    for (int v = 0; v < 256; v++) {
        int32_t sw = (v < 170) ? (((170 - v) * (170 - v) * 256) / (170 * 170)) : 0;
        int32_t hw = (v > 85)  ? (((v - 85) * (v - 85) * 256) / (170 * 170)) : 0;
        int32_t dm = v - 128; if (dm < 0) dm = -dm;
        int32_t mw = (dm < 128) ? (((128 - dm) * (128 - dm) * 256) / (128 * 128)) : 0;

        for (int c = 0; c < 3; c++) {
            int32_t ds   = (params->shadows[c]    * sw * 178) / (100 * 256);
            int32_t dm_v = (params->midtones[c]   * mw * 178) / (100 * 256);
            int32_t dh   = (params->highlights[c] * hw * 178) / (100 * 256);
            lut[c][v] = aim_clamp_u8(v + ds + dm_v + dh);
        }
    }

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Color Balance");
    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        uint8_t or_v = buf[i].r, og_v = buf[i].g, ob_v = buf[i].b;
        uint8_t nr = lut[0][or_v];
        uint8_t ng = lut[1][og_v];
        uint8_t nb = lut[2][ob_v];
        if (params->preserve_luma) {
            int32_t ol = (int32_t)((54U * or_v + 183U * og_v + 19U * ob_v + 128U) >> 8);
            int32_t nl = (int32_t)((54U * nr   + 183U * ng   + 19U * nb   + 128U) >> 8);
            int32_t dl = ol - nl;
            nr = aim_clamp_u8((int32_t)nr + dl);
            ng = aim_clamp_u8((int32_t)ng + dl);
            nb = aim_clamp_u8((int32_t)nb + dl);
        }
        buf[i].r = nr;
        buf[i].g = ng;
        buf[i].b = nb;
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

static void find_hist_bounds(const uint32_t hist[256], uint32_t total,
                             uint8_t *out_lo, uint8_t *out_hi) {
    uint32_t clip = total / 200U; /* 0.5% low & high clip */
    uint32_t acc = 0;
    uint8_t lo = 0, hi = 255;
    for (int i = 0; i < 256; i++) {
        acc += hist[i];
        if (acc > clip) { lo = (uint8_t)i; break; }
    }
    acc = 0;
    for (int i = 255; i >= 0; i--) {
        acc += hist[i];
        if (acc > clip) { hi = (uint8_t)i; break; }
    }
    if (hi <= lo) { lo = 0; hi = 255; }
    *out_lo = lo;
    *out_hi = hi;
}

static void build_stretch_lut(uint8_t lut[256], uint8_t lo, uint8_t hi) {
    if (hi <= lo) {
        for (int i = 0; i < 256; i++) lut[i] = (uint8_t)i;
        return;
    }
    int32_t span = (int32_t)hi - (int32_t)lo;
    for (int i = 0; i < 256; i++) {
        if (i <= lo)      lut[i] = 0;
        else if (i >= hi) lut[i] = 255;
        else              lut[i] = aim_clamp_u8(((i - (int32_t)lo) * 255 + (span >> 1)) / span);
    }
}

bool aim_filter_auto_levels(AimDocument *doc) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    uint32_t hr[256], hg[256], hb[256];
    memset(hr, 0, sizeof(hr));
    memset(hg, 0, sizeof(hg));
    memset(hb, 0, sizeof(hb));
    uint32_t total = 0;
    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        if (buf[i].a == 0) continue;
        hr[buf[i].r]++; hg[buf[i].g]++; hb[buf[i].b]++;
        total++;
    }
    if (total == 0) { free(buf); return false; }

    uint8_t lor, hir, log_v, hig, lob, hib;
    find_hist_bounds(hr, total, &lor, &hir);
    find_hist_bounds(hg, total, &log_v, &hig);
    find_hist_bounds(hb, total, &lob, &hib);

    uint8_t lr[256], lg[256], lb[256];
    build_stretch_lut(lr, lor, hir);
    build_stretch_lut(lg, log_v, hig);
    build_stretch_lut(lb, lob, hib);

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Auto Levels");
    for (int32_t i = 0; i < count; i++) {
        buf[i].r = lr[buf[i].r];
        buf[i].g = lg[buf[i].g];
        buf[i].b = lb[buf[i].b];
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_auto_contrast(AimDocument *doc) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    uint32_t hlum[256];
    memset(hlum, 0, sizeof(hlum));
    uint32_t total = 0;
    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        if (buf[i].a == 0) continue;
        uint8_t l = (uint8_t)((54U * buf[i].r + 183U * buf[i].g + 19U * buf[i].b + 128U) >> 8);
        hlum[l]++;
        total++;
    }
    if (total == 0) { free(buf); return false; }

    uint8_t lo, hi;
    find_hist_bounds(hlum, total, &lo, &hi);
    uint8_t lut[256];
    build_stretch_lut(lut, lo, hi);

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Auto Contrast");
    for (int32_t i = 0; i < count; i++) {
        buf[i].r = lut[buf[i].r];
        buf[i].g = lut[buf[i].g];
        buf[i].b = lut[buf[i].b];
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_auto_white_balance(AimDocument *doc) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    uint64_t sum_r = 0, sum_g = 0, sum_b = 0;
    uint32_t total = 0;
    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        if (buf[i].a == 0) continue;
        sum_r += buf[i].r;
        sum_g += buf[i].g;
        sum_b += buf[i].b;
        total++;
    }
    if (total == 0) { free(buf); return false; }

    uint32_t ar = (uint32_t)(sum_r / total);
    uint32_t ag = (uint32_t)(sum_g / total);
    uint32_t ab = (uint32_t)(sum_b / total);
    if (ar < 1U) ar = 1U;
    if (ag < 1U) ag = 1U;
    if (ab < 1U) ab = 1U;
    uint32_t avg_gray = (ar + ag + ab + 1U) / 3U;

    uint32_t gr = (avg_gray << 8) / ar;
    uint32_t gg = (avg_gray << 8) / ag;
    uint32_t gb = (avg_gray << 8) / ab;
    if (gr < 128U) gr = 128U;
    if (gr > 512U) gr = 512U;
    if (gg < 128U) gg = 128U;
    if (gg > 512U) gg = 512U;
    if (gb < 128U) gb = 128U;
    if (gb > 512U) gb = 512U;

    uint8_t lr[256], lg[256], lb[256];
    for (int i = 0; i < 256; i++) {
        lr[i] = aim_clamp_u8((int32_t)(((uint32_t)i * gr + 128U) >> 8));
        lg[i] = aim_clamp_u8((int32_t)(((uint32_t)i * gg + 128U) >> 8));
        lb[i] = aim_clamp_u8((int32_t)(((uint32_t)i * gb + 128U) >> 8));
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Auto White Balance");
    for (int32_t i = 0; i < count; i++) {
        buf[i].r = lr[buf[i].r];
        buf[i].g = lg[buf[i].g];
        buf[i].b = lb[buf[i].b];
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_threshold(AimDocument *doc, uint8_t level) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Threshold");
    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        uint8_t lum = (uint8_t)((54U * buf[i].r + 183U * buf[i].g + 19U * buf[i].b + 128U) >> 8);
        uint8_t v = (lum >= level) ? 255 : 0;
        buf[i].r = v; buf[i].g = v; buf[i].b = v;
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_posterize(AimDocument *doc, int32_t levels) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    if (levels < 2) levels = 2;
    if (levels > 32) levels = 32;
    uint8_t lut[256];
    for (int i = 0; i < 256; i++) {
        int32_t bin = (i * levels) / 256;
        if (bin >= levels) bin = levels - 1;
        lut[i] = (uint8_t)((bin * 255) / (levels - 1));
    }

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Posterize");
    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        buf[i].r = lut[buf[i].r];
        buf[i].g = lut[buf[i].g];
        buf[i].b = lut[buf[i].b];
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_channel_mixer(AimDocument *doc,
                              const int32_t r_mix[4],
                              const int32_t g_mix[4],
                              const int32_t b_mix[4],
                              bool monochrome) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !r_mix || !g_mix || !b_mix) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Channel Mixer");
    int32_t rc = (r_mix[3] * 255) / 100;
    int32_t gc = (g_mix[3] * 255) / 100;
    int32_t bc = (b_mix[3] * 255) / 100;

    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        int32_t pr = buf[i].r, pg = buf[i].g, pb = buf[i].b;
        int32_t nr = (pr * r_mix[0] + pg * r_mix[1] + pb * r_mix[2]) / 100 + rc;
        uint8_t or_u = aim_clamp_u8(nr);
        if (monochrome) {
            buf[i].r = or_u;
            buf[i].g = or_u;
            buf[i].b = or_u;
        } else {
            int32_t ng = (pr * g_mix[0] + pg * g_mix[1] + pb * g_mix[2]) / 100 + gc;
            int32_t nb = (pr * b_mix[0] + pg * b_mix[1] + pb * b_mix[2]) / 100 + bc;
            buf[i].r = or_u;
            buf[i].g = aim_clamp_u8(ng);
            buf[i].b = aim_clamp_u8(nb);
        }
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_gradient_map(AimDocument *doc, const AimGradientRamp *ramp, bool reverse) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !ramp || ramp->count < 1) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    AimGradientRamp sorted = *ramp;
    aim_grad_ramp_sort(&sorted);
    AimPixel lut[256];
    for (int i = 0; i < 256; i++) {
        uint8_t t = reverse ? (uint8_t)(255 - i) : (uint8_t)i;
        lut[i] = aim_grad_ramp_sample(&sorted, t);
    }

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Gradient Map");
    int32_t count = r.w * r.h;
    for (int32_t i = 0; i < count; i++) {
        uint8_t lum = (uint8_t)((54U * buf[i].r + 183U * buf[i].g + 19U * buf[i].b + 128U) >> 8);
        AimPixel mp = lut[lum];
        if (mp.a == 255) {
            buf[i].r = mp.r; buf[i].g = mp.g; buf[i].b = mp.b;
        } else if (mp.a > 0) {
            uint32_t a = mp.a, inv = 255U - a;
            buf[i].r = (uint8_t)div255(mp.r * a + buf[i].r * inv);
            buf[i].g = (uint8_t)div255(mp.g * a + buf[i].g * inv);
            buf[i].b = (uint8_t)div255(mp.b * a + buf[i].b * inv);
        }
    }
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

/* ==================== Module 5: New Filters & Generators ==================== */

static inline AimPixel flt_sample_clamp(const AimPixel *src, int32_t w, int32_t h, int32_t x, int32_t y) {
    if (x < 0) x = 0; else if (x >= w) x = w - 1;
    if (y < 0) y = 0; else if (y >= h) y = h - 1;
    return src[(size_t)y * (size_t)w + (size_t)x];
}

/* 1. Lens Blur (Bokeh): circular disc aperture kernel with specular highlight bloom */
bool aim_filter_lens_blur(AimDocument *doc, int32_t radius_px,
                          int32_t bloom_pct, uint8_t threshold) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    if (radius_px < 1) radius_px = 1;
    if (radius_px > 12) radius_px = 12;
    if (bloom_pct < 0) bloom_pct = 0;
    if (bloom_pct > 200) bloom_pct = 200;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    static int8_t ox[512], oy[512];
    int32_t ntap = 0;
    int32_t r2 = radius_px * radius_px;
    for (int32_t dy = -radius_px; dy <= radius_px; dy++) {
        for (int32_t dx = -radius_px; dx <= radius_px; dx++) {
            if (dx * dx + dy * dy <= r2 && ntap < 512) {
                ox[ntap] = (int8_t)dx;
                oy[ntap] = (int8_t)dy;
                ntap++;
            }
        }
    }

    uint16_t *pw = (uint16_t *)malloc(count * sizeof(uint16_t));
    if (!pw) { free(src); free(dst); return false; }
    for (size_t i = 0; i < count; i++) {
        AimPixel p = src[i];
        uint32_t lum = (54U * p.r + 183U * p.g + 19U * p.b) >> 8;
        uint32_t w_val = 16U;
        if (bloom_pct > 0 && lum > threshold) {
            uint32_t ex = lum - threshold;
            w_val += (ex * ex * (uint32_t)bloom_pct) / (255U * 12U);
            if (w_val > 1024U) w_val = 1024U;
        }
        pw[i] = (uint16_t)w_val;
    }

    for (int32_t y = 0; y < r.h; y++) {
        AimPixel *drow = dst + (size_t)y * (size_t)r.w;
        for (int32_t x = 0; x < r.w; x++) {
            uint64_t sr = 0, sg = 0, sb = 0, sw = 0;
            uint32_t sa = 0;
            for (int32_t t = 0; t < ntap; t++) {
                int32_t sx = x + ox[t]; if (sx < 0) sx = 0; else if (sx >= r.w) sx = r.w - 1;
                int32_t sy = y + oy[t]; if (sy < 0) sy = 0; else if (sy >= r.h) sy = r.h - 1;
                size_t si = (size_t)sy * (size_t)r.w + (size_t)sx;
                AimPixel p = src[si];
                uint32_t wt = (uint32_t)pw[si] * (uint32_t)p.a;
                sr += (uint64_t)p.r * wt;
                sg += (uint64_t)p.g * wt;
                sb += (uint64_t)p.b * wt;
                sw += wt;
                sa += p.a;
            }
            uint32_t out_a = (sa + (uint32_t)(ntap / 2)) / (uint32_t)ntap;
            if (sw == 0ULL) {
                drow[x] = aim_rgba(0, 0, 0, 0);
            } else {
                drow[x] = aim_rgba(aim_clamp_u8((int32_t)(sr / sw)),
                                   aim_clamp_u8((int32_t)(sg / sw)),
                                   aim_clamp_u8((int32_t)(sb / sw)),
                                   out_a > 255U ? 255U : (uint8_t)out_a);
            }
        }
    }

    free(pw);
    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Lens Blur");
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

/* 2. Selective Gaussian Blur (Edge-preserving bilateral filter with precomputed LUTs) */
bool aim_filter_selective_blur(AimDocument *doc, int32_t radius_px, uint8_t threshold) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    if (radius_px < 1) radius_px = 1;
    if (radius_px > 8) radius_px = 8;
    if (threshold < 4) threshold = 4;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    uint8_t sp_w[17][17];
    int32_t s2 = radius_px * radius_px;
    if (s2 < 1) s2 = 1;
    for (int32_t dy = -radius_px; dy <= radius_px; dy++) {
        for (int32_t dx = -radius_px; dx <= radius_px; dx++) {
            int32_t d2 = dx * dx + dy * dy;
            int32_t num = 64 * (2 * s2);
            int32_t den = 2 * s2 + d2 * 2;
            int32_t wv = (d2 <= s2 + radius_px) ? (num / den) : 0;
            sp_w[dy + 8][dx + 8] = (uint8_t)(wv > 0 ? wv : 0);
        }
    }

    static uint8_t rng_w[766];
    int32_t t_sum = (int32_t)threshold * 3;
    int32_t t2 = t_sum * t_sum;
    for (int32_t d = 0; d <= 765; d++) {
        if (d > t_sum * 2) {
            rng_w[d] = 0;
        } else {
            int32_t d2 = d * d;
            rng_w[d] = (uint8_t)((64 * t2) / (t2 + d2 * 4));
        }
    }

    for (int32_t y = 0; y < r.h; y++) {
        AimPixel *drow = dst + (size_t)y * (size_t)r.w;
        for (int32_t x = 0; x < r.w; x++) {
            AimPixel c = src[(size_t)y * (size_t)r.w + (size_t)x];
            if (c.a == 0) { drow[x] = c; continue; }
            uint32_t sr = 0, sg = 0, sb = 0, sw = 0;
            for (int32_t dy = -radius_px; dy <= radius_px; dy++) {
                int32_t sy = y + dy; if (sy < 0) sy = 0; else if (sy >= r.h) sy = r.h - 1;
                const AimPixel *srow = src + (size_t)sy * (size_t)r.w;
                for (int32_t dx = -radius_px; dx <= radius_px; dx++) {
                    uint32_t sw_s = sp_w[dy + 8][dx + 8];
                    if (sw_s == 0U) continue;
                    int32_t sx = x + dx; if (sx < 0) sx = 0; else if (sx >= r.w) sx = r.w - 1;
                    AimPixel p = srow[sx];
                    if (p.a == 0) continue;
                    int32_t dr = (int32_t)p.r - (int32_t)c.r; if (dr < 0) dr = -dr;
                    int32_t dg = (int32_t)p.g - (int32_t)c.g; if (dg < 0) dg = -dg;
                    int32_t db = (int32_t)p.b - (int32_t)c.b; if (db < 0) db = -db;
                    uint32_t rw = rng_w[dr + dg + db];
                    if (rw == 0U) continue;
                    uint32_t wt = (sw_s * rw) >> 4;
                    if (wt == 0U) continue;
                    sr += (uint32_t)p.r * wt;
                    sg += (uint32_t)p.g * wt;
                    sb += (uint32_t)p.b * wt;
                    sw += wt;
                }
            }
            if (sw == 0U) drow[x] = c;
            else drow[x] = aim_rgba((uint8_t)((sr + sw / 2U) / sw),
                                    (uint8_t)((sg + sw / 2U) / sw),
                                    (uint8_t)((sb + sw / 2U) / sw), c.a);
        }
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Selective Blur");
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

/* 3. Median / Smart Denoise (histogram-based median with optional edge threshold) */
static uint8_t hist_median(const uint16_t h[256], uint32_t half) {
    uint32_t acc = 0;
    for (int i = 0; i < 256; i++) {
        acc += h[i];
        if (acc > half) return (uint8_t)i;
    }
    return 255;
}

bool aim_filter_median_denoise(AimDocument *doc, int32_t radius_px, uint8_t threshold) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    if (radius_px < 1) radius_px = 1;
    if (radius_px > 4) radius_px = 4;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    static uint16_t hr[256], hg[256], hb[256];
    uint32_t win_n = (uint32_t)((radius_px * 2 + 1) * (radius_px * 2 + 1));
    uint32_t half = win_n >> 1;

    for (int32_t y = 0; y < r.h; y++) {
        AimPixel *drow = dst + (size_t)y * (size_t)r.w;
        memset(hr, 0, sizeof(hr));
        memset(hg, 0, sizeof(hg));
        memset(hb, 0, sizeof(hb));

        for (int32_t dy = -radius_px; dy <= radius_px; dy++) {
            int32_t sy = y + dy; if (sy < 0) sy = 0; else if (sy >= r.h) sy = r.h - 1;
            const AimPixel *srow = src + (size_t)sy * (size_t)r.w;
            for (int32_t dx = -radius_px; dx <= radius_px; dx++) {
                int32_t sx = dx < 0 ? 0 : (dx >= r.w ? r.w - 1 : dx);
                AimPixel p = srow[sx];
                hr[p.r]++; hg[p.g]++; hb[p.b]++;
            }
        }

        for (int32_t x = 0; x < r.w; x++) {
            AimPixel orig = src[(size_t)y * (size_t)r.w + (size_t)x];
            uint8_t mr = hist_median(hr, half);
            uint8_t mg = hist_median(hg, half);
            uint8_t mb = hist_median(hb, half);

            if (threshold == 0) {
                drow[x] = aim_rgba(mr, mg, mb, orig.a);
            } else {
                int32_t dr = (int32_t)orig.r - (int32_t)mr; if (dr < 0) dr = -dr;
                int32_t dg = (int32_t)orig.g - (int32_t)mg; if (dg < 0) dg = -dg;
                int32_t db = (int32_t)orig.b - (int32_t)mb; if (db < 0) db = -db;
                int32_t md = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
                if (md >= (int32_t)threshold) drow[x] = aim_rgba(mr, mg, mb, orig.a);
                else                          drow[x] = orig;
            }

            if (x + 1 < r.w) {
                int32_t rem_x = x - radius_px; if (rem_x < 0) rem_x = 0;
                int32_t add_x = x + radius_px + 1; if (add_x >= r.w) add_x = r.w - 1;
                for (int32_t dy = -radius_px; dy <= radius_px; dy++) {
                    int32_t sy = y + dy; if (sy < 0) sy = 0; else if (sy >= r.h) sy = r.h - 1;
                    const AimPixel *srow = src + (size_t)sy * (size_t)r.w;
                    AimPixel pr = srow[rem_x];
                    AimPixel pa = srow[add_x];
                    hr[pr.r]--; hg[pr.g]--; hb[pr.b]--;
                    hr[pa.r]++; hg[pa.g]++; hb[pa.b]++;
                }
            }
        }
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Median Denoise");
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

/* 4. Vignette (radial edge darkening/brightening around movable pivot) */
bool aim_filter_vignette_at(AimDocument *doc, int32_t strength_pct, int32_t softness_pct,
                            int32_t pivot_doc_x, int32_t pivot_doc_y) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    if (strength_pct < -100) strength_pct = -100;
    if (strength_pct > 100)  strength_pct = 100;
    if (softness_pct < 5)    softness_pct = 5;
    if (softness_pct > 100)  softness_pct = 100;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    int32_t cx = pivot_doc_x - r.x;
    int32_t cy = pivot_doc_y - r.y;
    int32_t rx = r.w / 2; if (rx < 1) rx = 1;
    int32_t ry = r.h / 2; if (ry < 1) ry = 1;
    int32_t inner_q8 = ((100 - softness_pct) * 256) / 100;
    int32_t span_q8  = 256 - inner_q8; if (span_q8 < 1) span_q8 = 1;
    int32_t abs_str  = strength_pct < 0 ? -strength_pct : strength_pct;

    for (int32_t y = 0; y < r.h; y++) {
        int64_t ny_q8 = ((int64_t)(y - cy) * 256LL) / ry;
        int64_t ny2 = ny_q8 * ny_q8;
        AimPixel *row = buf + (size_t)y * (size_t)r.w;
        for (int32_t x = 0; x < r.w; x++) {
            int64_t nx_q8 = ((int64_t)(x - cx) * 256LL) / rx;
            uint64_t d2 = (uint64_t)(nx_q8 * nx_q8 + ny2);
            uint32_t d_q8 = isqrt_flt((uint32_t)(d2 > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : d2));
            int32_t t = (int32_t)d_q8 - inner_q8;
            if (t <= 0) continue;
            int32_t u = (t * 256) / (span_q8 + 106);
            if (u > 256) u = 256;
            int32_t u2 = (u * u) >> 8;
            int32_t sm = (u2 * (768 - 2 * u)) >> 8;
            int32_t amt = (sm * abs_str) / 100;
            if (amt > 256) amt = 256;

            AimPixel p = row[x];
            if (strength_pct > 0) {
                int32_t keep = 256 - amt;
                p.r = (uint8_t)(((int32_t)p.r * keep) >> 8);
                p.g = (uint8_t)(((int32_t)p.g * keep) >> 8);
                p.b = (uint8_t)(((int32_t)p.b * keep) >> 8);
            } else {
                p.r = aim_clamp_u8((int32_t)p.r + (((255 - (int32_t)p.r) * amt) >> 8));
                p.g = aim_clamp_u8((int32_t)p.g + (((255 - (int32_t)p.g) * amt) >> 8));
                p.b = aim_clamp_u8((int32_t)p.b + (((255 - (int32_t)p.b) * amt) >> 8));
            }
            row[x] = p;
        }
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Vignette");
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

bool aim_filter_vignette(AimDocument *doc, int32_t strength_pct, int32_t softness_pct) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer) return false;
    AimRect r = filter_target_rect(doc, layer);
    return aim_filter_vignette_at(doc, strength_pct, softness_pct, r.x + r.w / 2, r.y + r.h / 2);
}

/* 5. Chromatic Aberration (radial R/B channel dispersion around movable pivot) */
static uint8_t sample_ch_bilerp(const AimPixel *src, int32_t w, int32_t h,
                                int64_t sx_q8, int64_t sy_q8, int ch) {
    int32_t x0 = (sx_q8 >= 0) ? (int32_t)(sx_q8 >> 8) : -(int32_t)((-sx_q8 + 255LL) >> 8);
    int32_t y0 = (sy_q8 >= 0) ? (int32_t)(sy_q8 >> 8) : -(int32_t)((-sy_q8 + 255LL) >> 8);
    uint32_t fx = (uint32_t)(sx_q8 - ((int64_t)x0 << 8));
    uint32_t fy = (uint32_t)(sy_q8 - ((int64_t)y0 << 8));
    uint32_t ifx = 256U - fx, ify = 256U - fy;
    AimPixel p00 = flt_sample_clamp(src, w, h, x0,     y0);
    AimPixel p10 = flt_sample_clamp(src, w, h, x0 + 1, y0);
    AimPixel p01 = flt_sample_clamp(src, w, h, x0,     y0 + 1);
    AimPixel p11 = flt_sample_clamp(src, w, h, x0 + 1, y0 + 1);
    uint32_t v00 = (ch == 0) ? p00.r : p00.b;
    uint32_t v10 = (ch == 0) ? p10.r : p10.b;
    uint32_t v01 = (ch == 0) ? p01.r : p01.b;
    uint32_t v11 = (ch == 0) ? p11.r : p11.b;
    uint32_t top = (v00 * ifx + v10 * fx) >> 8;
    uint32_t bot = (v01 * ifx + v11 * fx) >> 8;
    uint32_t out = (top * ify + bot * fy + 128U) >> 8;
    return out > 255U ? 255U : (uint8_t)out;
}

bool aim_filter_chromatic_aberration_at(AimDocument *doc, int32_t strength_px,
                                        int32_t pivot_doc_x, int32_t pivot_doc_y) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    if (strength_px < -30) strength_px = -30;
    if (strength_px > 30)  strength_px = 30;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    int32_t cx = pivot_doc_x - r.x;
    int32_t cy = pivot_doc_y - r.y;
    int32_t max_r = (r.w > r.h ? r.w : r.h) / 2;
    if (max_r < 1) max_r = 1;

    for (int32_t y = 0; y < r.h; y++) {
        int32_t dy = y - cy;
        int64_t off_y_q8 = ((int64_t)dy * (int64_t)strength_px * 256LL) / max_r;
        AimPixel *drow = dst + (size_t)y * (size_t)r.w;
        const AimPixel *srow = src + (size_t)y * (size_t)r.w;
        for (int32_t x = 0; x < r.w; x++) {
            int32_t dx = x - cx;
            int64_t off_x_q8 = ((int64_t)dx * (int64_t)strength_px * 256LL) / max_r;
            AimPixel g_px = srow[x];
            uint8_t nr = sample_ch_bilerp(src, r.w, r.h, ((int64_t)x << 8) - off_x_q8,
                                          ((int64_t)y << 8) - off_y_q8, 0);
            uint8_t nb = sample_ch_bilerp(src, r.w, r.h, ((int64_t)x << 8) + off_x_q8,
                                          ((int64_t)y << 8) + off_y_q8, 2);
            drow[x] = aim_rgba(nr, g_px.g, nb, g_px.a);
        }
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Chromatic Aberration");
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

bool aim_filter_chromatic_aberration(AimDocument *doc, int32_t strength_px) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer) return false;
    AimRect r = filter_target_rect(doc, layer);
    return aim_filter_chromatic_aberration_at(doc, strength_px, r.x + r.w / 2, r.y + r.h / 2);
}

/* 6. Halftone / Newsprint Dots & Retro Ordered Bayer Dither */
bool aim_filter_halftone(AimDocument *doc, int32_t cell_size, int32_t angle_deg, int32_t mode) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    if (cell_size < 2) cell_size = 2;
    if (cell_size > 24) cell_size = 24;

    AimPixel *buf = extract_region(layer, r);
    if (!buf) return false;

    static const uint8_t BAYER4[16] = {
         0,  8,  2, 10,
        12,  4, 14,  6,
         3, 11,  1,  9,
        15,  7, 13,  5
    };

    if (mode == 2) {
        int32_t levels = (cell_size <= 4) ? 4 : (cell_size <= 8 ? 3 : 2);
        int32_t step = 255 / (levels - 1);
        int32_t px_sc = cell_size / 2;
        if (px_sc < 1) px_sc = 1;
        for (int32_t y = 0; y < r.h; y++) {
            AimPixel *row = buf + (size_t)y * (size_t)r.w;
            int32_t by = ((y / px_sc) & 3) << 2;
            for (int32_t x = 0; x < r.w; x++) {
                int32_t bx = (x / px_sc) & 3;
                int32_t d = (((int32_t)BAYER4[by | bx] - 8) * step) / 16;
                AimPixel p = row[x];
                int32_t qr = (((int32_t)p.r + d) * (levels - 1) + 127) / 255;
                int32_t qg = (((int32_t)p.g + d) * (levels - 1) + 127) / 255;
                int32_t qb = (((int32_t)p.b + d) * (levels - 1) + 127) / 255;
                if (qr < 0) qr = 0; else if (qr >= levels) qr = levels - 1;
                if (qg < 0) qg = 0; else if (qg >= levels) qg = levels - 1;
                if (qb < 0) qb = 0; else if (qb >= levels) qb = levels - 1;
                row[x] = aim_rgba((uint8_t)(qr * step), (uint8_t)(qg * step),
                                  (uint8_t)(qb * step), p.a);
            }
        }
    } else {
        int32_t cs = isin_deg_q8(angle_deg + 90);
        int32_t sn = isin_deg_q8(angle_deg);
        int32_t cell_q8 = cell_size * 256;
        int32_t half_q8 = cell_q8 / 2;
        int32_t max_r2 = (half_q8 >> 4) * (half_q8 >> 4) * 2;
        if (max_r2 < 1) max_r2 = 1;

        for (int32_t y = 0; y < r.h; y++) {
            AimPixel *row = buf + (size_t)y * (size_t)r.w;
            for (int32_t x = 0; x < r.w; x++) {
                AimPixel p = row[x];
                int32_t u = x * cs - y * sn;
                int32_t v = x * sn + y * cs;
                int32_t mu = u % cell_q8; if (mu < 0) mu += cell_q8;
                int32_t mv = v % cell_q8; if (mv < 0) mv += cell_q8;
                int32_t du = (mu - half_q8) >> 4;
                int32_t dv = (mv - half_q8) >> 4;
                int32_t d2 = du * du + dv * dv;
                int32_t thresh = (d2 * 255) / max_r2;
                if (thresh > 255) thresh = 255;

                if (mode == 0) {
                    uint8_t lum = (uint8_t)((54U * p.r + 183U * p.g + 19U * p.b + 128U) >> 8);
                    uint8_t vout = (lum > (uint8_t)thresh) ? 255 : 0;
                    row[x] = aim_rgba(vout, vout, vout, p.a);
                } else {
                    row[x] = aim_rgba(p.r > (uint8_t)thresh ? 255 : 0,
                                      p.g > (uint8_t)thresh ? 255 : 0,
                                      p.b > (uint8_t)thresh ? 255 : 0, p.a);
                }
            }
        }
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Halftone / Dither");
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

/* 7. Seamless Tile Offset (wrap-around or transparent edge fill for game textures!) */
bool aim_filter_tile_offset(AimDocument *doc, int32_t off_x, int32_t off_y, bool wrap) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    for (int32_t y = 0; y < r.h; y++) {
        int32_t sy = y - off_y;
        bool y_ok = true;
        if (wrap) {
            sy %= r.h;
            if (sy < 0) sy += r.h;
        } else if (sy < 0 || sy >= r.h) {
            y_ok = false;
        }
        AimPixel *drow = dst + (size_t)y * (size_t)r.w;
        if (!y_ok) {
            memset(drow, 0, (size_t)r.w * sizeof(AimPixel));
            continue;
        }
        const AimPixel *srow = src + (size_t)sy * (size_t)r.w;
        for (int32_t x = 0; x < r.w; x++) {
            int32_t sx = x - off_x;
            if (wrap) {
                sx %= r.w;
                if (sx < 0) sx += r.w;
                drow[x] = srow[sx];
            } else if (sx < 0 || sx >= r.w) {
                drow[x] = aim_rgba(0, 0, 0, 0);
            } else {
                drow[x] = srow[sx];
            }
        }
    }

    bool saved_alock = layer->alpha_locked;
    if (!wrap) layer->alpha_locked = false;
    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Tile Offset");
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    layer->alpha_locked = saved_alock;
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}

/* 8. Perlin / Plasma Clouds Generator */
static inline uint32_t cloud_hash(int32_t x, int32_t y, uint32_t seed) {
    uint32_t h = (uint32_t)x * 374761393U + (uint32_t)y * 668265263U + seed * 1442695041U;
    h = (h ^ (h >> 13)) * 1274126177U;
    return (h ^ (h >> 16)) & 255U;
}

static uint32_t smooth_noise_2d(int32_t x_q8, int32_t y_q8, int32_t period, uint32_t seed) {
    int32_t ix = x_q8 >> 8;
    int32_t iy = y_q8 >> 8;
    uint32_t fx = (uint32_t)(x_q8 & 255);
    uint32_t fy = (uint32_t)(y_q8 & 255);
    uint32_t ux = (fx * fx * (768U - 2U * fx)) >> 16;
    uint32_t uy = (fy * fy * (768U - 2U * fy)) >> 16;

    int32_t x0 = ix % period; if (x0 < 0) x0 += period;
    int32_t y0 = iy % period; if (y0 < 0) y0 += period;
    int32_t x1 = (x0 + 1) % period;
    int32_t y1 = (y0 + 1) % period;

    uint32_t v00 = cloud_hash(x0, y0, seed);
    uint32_t v10 = cloud_hash(x1, y0, seed);
    uint32_t v01 = cloud_hash(x0, y1, seed);
    uint32_t v11 = cloud_hash(x1, y1, seed);

    uint32_t top = (v00 * (256U - ux) + v10 * ux) >> 8;
    uint32_t bot = (v01 * (256U - ux) + v11 * ux) >> 8;
    return (top * (256U - uy) + bot * uy) >> 8;
}

bool aim_filter_clouds(AimDocument *doc, int32_t scale_px, int32_t octaves, int32_t seed,
                       AimPixel fg_color, AimPixel bg_color, int32_t mode) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    if (scale_px < 4) scale_px = 4;
    if (scale_px > 256) scale_px = 256;
    if (octaves < 1) octaves = 1;
    if (octaves > 6) octaves = 6;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *buf = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!buf) return false;

    uint32_t s_base = (uint32_t)seed + 1U;
    int32_t base_px = (r.w + scale_px - 1) / scale_px; if (base_px < 2) base_px = 2;
    int32_t base_py = (r.h + scale_px - 1) / scale_px; if (base_py < 2) base_py = 2;
    int32_t base_per = base_px > base_py ? base_px : base_py;

    for (int32_t y = 0; y < r.h; y++) {
        AimPixel *row = buf + (size_t)y * (size_t)r.w;
        for (int32_t x = 0; x < r.w; x++) {
            uint32_t acc = 0, wsum = 0;
            uint32_t amp = 128U;
            int32_t sc = scale_px;
            int32_t per = base_per;
            for (int32_t o = 0; o < octaves; o++) {
                int32_t xq = (x * 256) / sc;
                int32_t yq = (y * 256) / sc;
                uint32_t nv = smooth_noise_2d(xq, yq, per, s_base + (uint32_t)o * 31U);
                if (mode == 2) {
                    int32_t d = (int32_t)nv * 2 - 255;
                    nv = (uint32_t)(d < 0 ? -d : d);
                }
                acc += nv * amp;
                wsum += amp;
                amp >>= 1;
                sc >>= 1; if (sc < 2) sc = 2;
                per <<= 1;
            }
            uint32_t t = (wsum > 0U) ? (acc / wsum) : 128U;
            if (t > 255U) t = 255U;

            if (mode == 1) {
                int32_t deg = (int32_t)((t * 360U) >> 8);
                uint8_t pr = (uint8_t)(128 + (isin_deg_q8(deg) * 127) / 256);
                uint8_t pg = (uint8_t)(128 + (isin_deg_q8(deg + 120) * 127) / 256);
                uint8_t pb = (uint8_t)(128 + (isin_deg_q8(deg + 240) * 127) / 256);
                row[x] = aim_rgba(pr, pg, pb, 255);
            } else {
                uint32_t inv = 255U - t;
                row[x] = aim_rgba(
                    (uint8_t)div255((uint32_t)fg_color.r * t + (uint32_t)bg_color.r * inv),
                    (uint8_t)div255((uint32_t)fg_color.g * t + (uint32_t)bg_color.g * inv),
                    (uint8_t)div255((uint32_t)fg_color.b * t + (uint32_t)bg_color.b * inv),
                    255);
            }
        }
    }

    bool saved_alock = layer->alpha_locked;
    layer->alpha_locked = false;
    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Clouds / Plasma");
    write_region_masked(doc, layer, r, buf);
    aim_doc_undo_commit(doc);
    layer->alpha_locked = saved_alock;
    aim_doc_mark_dirty(doc, r);
    free(buf);
    return true;
}

/* 9. Oil Paint / Kuwahara Painterly Filter */
bool aim_filter_oil_paint(AimDocument *doc, int32_t radius_px, int32_t levels) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;
    AimRect r = filter_target_rect(doc, layer);
    if (aim_rect_empty(r)) return false;

    if (radius_px < 1) radius_px = 1;
    if (radius_px > 6) radius_px = 6;
    if (levels < 0) levels = 0;
    if (levels > 32) levels = 32;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *src = extract_region(layer, r);
    AimPixel *dst = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!src || !dst) { free(src); free(dst); return false; }

    int32_t q_off[4][4] = {
        { -radius_px, 0, -radius_px, 0 },
        {  0, radius_px, -radius_px, 0 },
        { -radius_px, 0,  0, radius_px },
        {  0, radius_px,  0, radius_px }
    };

    for (int32_t y = 0; y < r.h; y++) {
        AimPixel *drow = dst + (size_t)y * (size_t)r.w;
        for (int32_t x = 0; x < r.w; x++) {
            uint8_t orig_a = src[(size_t)y * (size_t)r.w + (size_t)x].a;
            uint32_t best_var = 0xFFFFFFFFU;
            uint8_t best_r = 0, best_g = 0, best_b = 0;

            for (int q = 0; q < 4; q++) {
                uint32_t sr = 0, sg = 0, sb = 0, sl = 0, sl2 = 0, n = 0;
                for (int32_t dy = q_off[q][2]; dy <= q_off[q][3]; dy++) {
                    int32_t sy = y + dy; if (sy < 0) sy = 0; else if (sy >= r.h) sy = r.h - 1;
                    const AimPixel *srow = src + (size_t)sy * (size_t)r.w;
                    for (int32_t dx = q_off[q][0]; dx <= q_off[q][1]; dx++) {
                        int32_t sx = x + dx; if (sx < 0) sx = 0; else if (sx >= r.w) sx = r.w - 1;
                        AimPixel p = srow[sx];
                        uint32_t lum = (54U * p.r + 183U * p.g + 19U * p.b) >> 8;
                        sr += p.r; sg += p.g; sb += p.b;
                        sl += lum; sl2 += lum * lum;
                        n++;
                    }
                }
                if (n == 0U) continue;
                uint32_t mean_l = sl / n;
                uint32_t var = (sl2 / n) - (mean_l * mean_l);
                if (var < best_var) {
                    best_var = var;
                    best_r = (uint8_t)(sr / n);
                    best_g = (uint8_t)(sg / n);
                    best_b = (uint8_t)(sb / n);
                }
            }

            if (levels >= 2) {
                int32_t step = 255 / (levels - 1);
                best_r = (uint8_t)((((int32_t)best_r * (levels - 1) + 127) / 255) * step);
                best_g = (uint8_t)((((int32_t)best_g * (levels - 1) + 127) / 255) * step);
                best_b = (uint8_t)((((int32_t)best_b * (levels - 1) + 127) / 255) * step);
            }
            drow[x] = aim_rgba(best_r, best_g, best_b, orig_a);
        }
    }

    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Oil Paint");
    write_region_masked(doc, layer, r, dst);
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    free(src); free(dst);
    return true;
}
