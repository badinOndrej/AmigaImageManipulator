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
