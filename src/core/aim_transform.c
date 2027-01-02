#include "aim_transform.h"
#include "aim_math.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static inline uint32_t div255(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

void aim_clip_init(AimClipboard *clip) {
    if (!clip) return;
    memset(clip, 0, sizeof(*clip));
}

void aim_clip_free(AimClipboard *clip) {
    if (!clip) return;
    free(clip->pixels);
    memset(clip, 0, sizeof(*clip));
}

bool aim_clip_has_data(const AimClipboard *clip) {
    return clip && clip->pixels && clip->width > 0 && clip->height > 0;
}

static bool copy_impl(const AimDocument *doc, AimClipboard *clip, bool merged) {
    if (!doc || !clip) return false;
    const AimLayer *act = (doc->active_layer >= 0 && doc->active_layer < doc->layer_count)
                          ? doc->layers[doc->active_layer] : NULL;
    if (!merged && !act) return false;

    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return false;

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *buf = (AimPixel *)calloc(count, sizeof(AimPixel));
    if (!buf) return false;

    for (int32_t y = 0; y < r.h; y++) {
        int32_t dy = r.y + y;
        for (int32_t x = 0; x < r.w; x++) {
            int32_t dx = r.x + x;
            uint32_t sel_a = aim_doc_sel_alpha_at(doc, dx, dy);
            if (sel_a == 0U) continue;

            AimPixel p = aim_rgba(0, 0, 0, 0);
            if (merged) {
                p = aim_doc_sample_pixel(doc, dx, dy);
            } else {
                aim_layer_get_pixel(act, dx, dy, &p);
                if (act->mask && act->mask_enabled) {
                    uint8_t mv = 255;
                    if (aim_layer_get_mask(act, dx, dy, &mv)) {
                        p.a = (uint8_t)div255((uint32_t)p.a * (uint32_t)mv);
                    }
                }
            }
            if (sel_a < 255U) {
                p.a = (uint8_t)div255((uint32_t)p.a * sel_a);
            }
            buf[(size_t)y * (size_t)r.w + (size_t)x] = p;
        }
    }

    aim_clip_free(clip);
    clip->width  = r.w;
    clip->height = r.h;
    clip->orig_x = r.x;
    clip->orig_y = r.y;
    clip->pixels = buf;
    return true;
}

bool aim_clip_copy(const AimDocument *doc, AimClipboard *clip) {
    return copy_impl(doc, clip, false);
}

bool aim_clip_copy_merged(AimDocument *doc, AimClipboard *clip) {
    if (!doc) return false;
    aim_doc_composite(doc);
    return copy_impl(doc, clip, true);
}

bool aim_clip_cut(AimDocument *doc, AimClipboard *clip) {
    if (!doc || !clip) return false;
    AimLayer *act = aim_doc_active_layer(doc);
    if (!act || act->locked) return false;
    if (!aim_clip_copy(doc, clip)) return false;

    AimRect r = aim_doc_effective_clip(doc);
    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Cut");
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        for (int32_t x = r.x; x < r.x + r.w; x++) {
            uint32_t sel_a = aim_doc_sel_alpha_at(doc, x, y);
            if (sel_a == 0U) continue;
            if (sel_a == 255U) {
                aim_layer_set_pixel(act, x, y, aim_rgba(0, 0, 0, 0));
            } else {
                AimPixel p = aim_rgba(0, 0, 0, 0);
                if (aim_layer_get_pixel(act, x, y, &p)) {
                    p.a = (uint8_t)div255((uint32_t)p.a * (255U - sel_a));
                    aim_layer_set_pixel(act, x, y, p);
                }
            }
        }
    }
    aim_doc_undo_commit(doc);
    aim_doc_mark_dirty(doc, r);
    return true;
}

int32_t aim_clip_paste(AimDocument *doc, const AimClipboard *clip) {
    if (!doc || !aim_clip_has_data(clip) || doc->layer_count >= AIM_MAX_LAYERS) return -1;

    AimLayer *layer = aim_layer_create("Pasted Layer", doc->width, doc->height, aim_rgba(0, 0, 0, 0));
    if (!layer) return -1;

    int32_t ox = clip->orig_x;
    int32_t oy = clip->orig_y;
    if (ox + clip->width <= 0 || ox >= doc->width)   ox = (doc->width - clip->width) / 2;
    if (oy + clip->height <= 0 || oy >= doc->height) oy = (doc->height - clip->height) / 2;

    for (int32_t y = 0; y < clip->height; y++) {
        int32_t dy = oy + y;
        if (dy < 0 || dy >= doc->height) continue;
        for (int32_t x = 0; x < clip->width; x++) {
            int32_t dx = ox + x;
            if (dx < 0 || dx >= doc->width) continue;
            layer->pixels[(size_t)dy * (size_t)doc->width + (size_t)dx] =
                clip->pixels[(size_t)y * (size_t)clip->width + (size_t)x];
        }
    }

    int32_t idx = aim_doc_insert_layer(doc, doc->active_layer + 1, layer);
    if (idx < 0) aim_layer_destroy(layer);
    return idx;
}

/* ---------- Geometric Transforms ---------- */
static void flip_layer_inplace(AimLayer *l, bool horiz, bool vert) {
    if (!l) return;
    int32_t w = l->width, h = l->height;
    if (horiz) {
        for (int32_t y = 0; y < h; y++) {
            AimPixel *row = l->pixels + (size_t)y * (size_t)w;
            for (int32_t x = 0; x < w / 2; x++) {
                AimPixel t = row[x];
                row[x] = row[w - 1 - x];
                row[w - 1 - x] = t;
            }
            if (l->mask) {
                uint8_t *mrow = l->mask + (size_t)y * (size_t)w;
                for (int32_t x = 0; x < w / 2; x++) {
                    uint8_t t = mrow[x];
                    mrow[x] = mrow[w - 1 - x];
                    mrow[w - 1 - x] = t;
                }
            }
        }
    }
    if (vert) {
        for (int32_t y = 0; y < h / 2; y++) {
            AimPixel *r0 = l->pixels + (size_t)y * (size_t)w;
            AimPixel *r1 = l->pixels + (size_t)(h - 1 - y) * (size_t)w;
            for (int32_t x = 0; x < w; x++) {
                AimPixel t = r0[x];
                r0[x] = r1[x];
                r1[x] = t;
            }
            if (l->mask) {
                uint8_t *m0 = l->mask + (size_t)y * (size_t)w;
                uint8_t *m1 = l->mask + (size_t)(h - 1 - y) * (size_t)w;
                for (int32_t x = 0; x < w; x++) {
                    uint8_t t = m0[x];
                    m0[x] = m1[x];
                    m1[x] = t;
                }
            }
        }
    }
}

bool aim_transform_flip_layer(AimDocument *doc, int32_t layer_index, bool horiz, bool vert) {
    if (!doc || layer_index < 0 || layer_index >= doc->layer_count) return false;
    AimLayer *l = doc->layers[layer_index];
    if (!l || l->locked) return false;

    bool rec = aim_doc_undo_begin_snapshot(doc, horiz ? "Flip Layer H" : "Flip Layer V");
    flip_layer_inplace(l, horiz, vert);
    doc->modified = true;
    if (layer_index != doc->active_layer) aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_transform_flip_doc(AimDocument *doc, bool horiz, bool vert) {
    if (!doc) return false;
    bool rec = aim_doc_undo_begin_snapshot(doc, horiz ? "Flip Canvas H" : "Flip Canvas V");
    for (int32_t i = 0; i < doc->layer_count; i++) {
        AimLayer *l = doc->layers[i];
        flip_layer_inplace(l, horiz, vert);
        if (horiz) l->offset_x = doc->width - l->offset_x - l->width;
        if (vert)  l->offset_y = doc->height - l->offset_y - l->height;
    }
    aim_doc_clear_selection(doc);
    doc->modified = true;
    aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

static bool reallocate_doc_surfaces(AimDocument *doc, int32_t nw, int32_t nh) {
    return aim_doc_resize_surfaces(doc, nw, nh);
}

bool aim_transform_rotate_90(AimDocument *doc, bool clockwise) {
    if (!doc) return false;
    int32_t old_w = doc->width, old_h = doc->height;
    int32_t new_w = old_h, new_h = old_w;

    bool rec = aim_doc_undo_begin_snapshot(doc, clockwise ? "Rotate 90 CW" : "Rotate 90 CCW");

    for (int32_t i = 0; i < doc->layer_count; i++) {
        AimLayer *l = doc->layers[i];
        int32_t lw = l->width, lh = l->height;
        size_t cnt = (size_t)lw * (size_t)lh;
        AimPixel *np = (AimPixel *)malloc(cnt * sizeof(AimPixel));
        uint8_t  *nm = l->mask ? (uint8_t *)malloc(cnt) : NULL;
        if (!np || (l->mask && !nm)) {
            free(np); free(nm);
            return false;
        }
        for (int32_t y = 0; y < lh; y++) {
            for (int32_t x = 0; x < lw; x++) {
                int32_t dx = clockwise ? (lh - 1 - y) : y;
                int32_t dy = clockwise ? x : (lw - 1 - x);
                size_t si = (size_t)y * (size_t)lw + (size_t)x;
                size_t di = (size_t)dy * (size_t)lh + (size_t)dx;
                np[di] = l->pixels[si];
                if (nm) nm[di] = l->mask[si];
            }
        }
        free(l->pixels);
        l->pixels = np;
        if (l->mask) { free(l->mask); l->mask = nm; }

        int32_t ox = l->offset_x, oy = l->offset_y;
        l->width = lh;
        l->height = lw;
        if (clockwise) {
            l->offset_x = old_h - oy - lh;
            l->offset_y = ox;
        } else {
            l->offset_x = oy;
            l->offset_y = old_w - ox - lw;
        }
    }

    if (!reallocate_doc_surfaces(doc, new_w, new_h)) return false;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_transform_rotate_180(AimDocument *doc) {
    return aim_transform_flip_doc(doc, true, true);
}

bool aim_transform_rotate_layer_free(AimDocument *doc, int32_t layer_index, int32_t angle_deg_x10) {
    if (!doc || layer_index < 0 || layer_index >= doc->layer_count) return false;
    AimLayer *l = doc->layers[layer_index];
    if (!l || l->locked) return false;

    size_t cnt = (size_t)l->width * (size_t)l->height;
    AimPixel *dst = (AimPixel *)malloc(cnt * sizeof(AimPixel));
    if (!dst) return false;

    bool rec = aim_doc_undo_begin_snapshot(doc, "Free Rotate");
    aim_math_get()->rotate_bilinear(dst, l->pixels, l->width, l->height, angle_deg_x10);
    free(l->pixels);
    l->pixels = dst;

    /* Rotate mask identically if present (using temporary RGBA pack) */
    if (l->mask) {
        AimPixel *msrc = (AimPixel *)malloc(cnt * sizeof(AimPixel));
        AimPixel *mdst = (AimPixel *)malloc(cnt * sizeof(AimPixel));
        if (msrc && mdst) {
            for (size_t i = 0; i < cnt; i++) {
                msrc[i] = aim_rgba(l->mask[i], l->mask[i], l->mask[i], 255);
            }
            aim_math_get()->rotate_bilinear(mdst, msrc, l->width, l->height, angle_deg_x10);
            for (size_t i = 0; i < cnt; i++) {
                l->mask[i] = (uint8_t)div255((uint32_t)mdst[i].r * (uint32_t)mdst[i].a);
            }
        }
        free(msrc);
        free(mdst);
    }

    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_transform_scale_layer(AimDocument *doc, int32_t layer_index,
                               int32_t new_w, int32_t new_h, bool bicubic) {
    if (!doc || layer_index < 0 || layer_index >= doc->layer_count) return false;
    if (new_w < 1 || new_h < 1 || new_w > 4096 || new_h > 4096) return false;
    AimLayer *l = doc->layers[layer_index];
    if (!l || l->locked) return false;
    if (l->width == new_w && l->height == new_h) return true;

    size_t ncnt = (size_t)new_w * (size_t)new_h;
    AimPixel *np = (AimPixel *)malloc(ncnt * sizeof(AimPixel));
    uint8_t  *nm = l->mask ? (uint8_t *)malloc(ncnt) : NULL;
    if (!np || (l->mask && !nm)) {
        free(np); free(nm);
        return false;
    }

    bool rec = aim_doc_undo_begin_snapshot(doc, bicubic ? "Scale Layer (Bicubic)" : "Scale Layer");
    const AimMathOps *ops = aim_math_get();
    if (bicubic) ops->resize_bicubic(np, new_w, new_h, l->pixels, l->width, l->height);
    else         ops->resize_bilinear(np, new_w, new_h, l->pixels, l->width, l->height);

    if (nm) {
        ops->resize_u8_bilinear(nm, new_w, new_h, l->mask, l->width, l->height);
        free(l->mask);
        l->mask = nm;
    }

    free(l->pixels);
    l->pixels = np;
    l->offset_x += (l->width  - new_w) / 2;
    l->offset_y += (l->height - new_h) / 2;
    l->width  = new_w;
    l->height = new_h;

    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

static bool resize_image_impl(AimDocument *doc, int32_t new_w, int32_t new_h, bool bicubic) {
    if (!doc || new_w <= 0 || new_h <= 0 || new_w > 4096 || new_h > 4096) return false;
    if (new_w == doc->width && new_h == doc->height) return true;

    bool rec = aim_doc_undo_begin_snapshot(doc, bicubic ? "Bicubic Resize" : "Resize Image");
    const AimMathOps *ops = aim_math_get();
    int32_t old_w = doc->width, old_h = doc->height;

    for (int32_t i = 0; i < doc->layer_count; i++) {
        AimLayer *l = doc->layers[i];
        int32_t nlw = (l->width * new_w + old_w / 2) / old_w;
        int32_t nlh = (l->height * new_h + old_h / 2) / old_h;
        if (nlw < 1) nlw = 1;
        if (nlh < 1) nlh = 1;

        size_t ncnt = (size_t)nlw * (size_t)nlh;
        AimPixel *np = (AimPixel *)malloc(ncnt * sizeof(AimPixel));
        uint8_t  *nm = l->mask ? (uint8_t *)malloc(ncnt) : NULL;
        if (!np || (l->mask && !nm)) {
            free(np); free(nm);
            return false;
        }
        if (bicubic) ops->resize_bicubic(np, nlw, nlh, l->pixels, l->width, l->height);
        else         ops->resize_bilinear(np, nlw, nlh, l->pixels, l->width, l->height);
        if (nm) {
            ops->resize_u8_bilinear(nm, nlw, nlh, l->mask, l->width, l->height);
            free(l->mask);
            l->mask = nm;
        }
        free(l->pixels);
        l->pixels = np;
        l->offset_x = (l->offset_x * new_w) / old_w;
        l->offset_y = (l->offset_y * new_h) / old_h;
        l->width = nlw;
        l->height = nlh;
    }

    if (!reallocate_doc_surfaces(doc, new_w, new_h)) return false;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_transform_resize_image(AimDocument *doc, int32_t new_w, int32_t new_h) {
    return resize_image_impl(doc, new_w, new_h, false);
}

bool aim_transform_resize_image_bicubic(AimDocument *doc, int32_t new_w, int32_t new_h) {
    return resize_image_impl(doc, new_w, new_h, true);
}

bool aim_transform_resize_canvas(AimDocument *doc, int32_t new_w, int32_t new_h,
                                 int32_t anchor_x, int32_t anchor_y) {
    if (!doc || new_w <= 0 || new_h <= 0 || new_w > 4096 || new_h > 4096) return false;
    if (new_w == doc->width && new_h == doc->height) return true;

    bool rec = aim_doc_undo_begin_snapshot(doc, "Resize Canvas");
    /* anchor_x/y: -1 = left/top, 0 = center, +1 = right/bottom */
    int32_t dx = 0, dy = 0;
    if (anchor_x == 0)      dx = (new_w - doc->width) / 2;
    else if (anchor_x > 0)  dx = (new_w - doc->width);
    if (anchor_y == 0)      dy = (new_h - doc->height) / 2;
    else if (anchor_y > 0)  dy = (new_h - doc->height);

    for (int32_t i = 0; i < doc->layer_count; i++) {
        doc->layers[i]->offset_x += dx;
        doc->layers[i]->offset_y += dy;
    }

    if (!reallocate_doc_surfaces(doc, new_w, new_h)) return false;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

static bool crop_single_layer_inplace(AimLayer *l, AimRect doc_rect) {
    if (!l || aim_rect_empty(doc_rect)) return false;
    AimRect layer_box = aim_rect_make(l->offset_x, l->offset_y, l->width, l->height);
    AimRect keep = aim_rect_intersect(layer_box, doc_rect);
    if (aim_rect_empty(keep)) {
        /* Layer lies completely outside crop rect: reduce to 1x1 transparent at doc_rect origin */
        AimPixel *np = (AimPixel *)calloc(1, sizeof(AimPixel));
        uint8_t  *nm = l->mask ? (uint8_t *)calloc(1, 1) : NULL;
        if (!np || (l->mask && !nm)) { free(np); free(nm); return false; }
        free(l->pixels);
        l->pixels = np;
        if (l->mask) { free(l->mask); l->mask = nm; }
        l->width = 1;
        l->height = 1;
        l->offset_x = doc_rect.x;
        l->offset_y = doc_rect.y;
        return true;
    }
    if (keep.x == l->offset_x && keep.y == l->offset_y &&
        keep.w == l->width && keep.h == l->height) {
        return true; /* Already inside crop rect */
    }

    size_t ncnt = (size_t)keep.w * (size_t)keep.h;
    AimPixel *np = (AimPixel *)malloc(ncnt * sizeof(AimPixel));
    uint8_t  *nm = l->mask ? (uint8_t *)malloc(ncnt) : NULL;
    if (!np || (l->mask && !nm)) { free(np); free(nm); return false; }

    int32_t sx0 = keep.x - l->offset_x;
    int32_t sy0 = keep.y - l->offset_y;
    for (int32_t y = 0; y < keep.h; y++) {
        memcpy(np + (size_t)y * (size_t)keep.w,
               l->pixels + (size_t)(sy0 + y) * (size_t)l->width + (size_t)sx0,
               (size_t)keep.w * sizeof(AimPixel));
        if (nm) {
            memcpy(nm + (size_t)y * (size_t)keep.w,
                   l->mask + (size_t)(sy0 + y) * (size_t)l->width + (size_t)sx0,
                   (size_t)keep.w);
        }
    }

    free(l->pixels);
    l->pixels = np;
    if (l->mask) { free(l->mask); l->mask = nm; }
    l->offset_x = keep.x;
    l->offset_y = keep.y;
    l->width    = keep.w;
    l->height   = keep.h;
    return true;
}

bool aim_transform_crop_canvas(AimDocument *doc, AimRect rect, bool delete_pixels) {
    if (!doc) return false;
    AimRect r = aim_rect_clip(rect, doc->width, doc->height);
    if (aim_rect_empty(r)) return false;
    if (r.x == 0 && r.y == 0 && r.w == doc->width && r.h == doc->height && !delete_pixels) {
        return true;
    }

    bool rec = aim_doc_undo_begin_snapshot(doc, "Crop Canvas");
    for (int32_t i = 0; i < doc->layer_count; i++) {
        AimLayer *l = doc->layers[i];
        if (delete_pixels) {
            if (!crop_single_layer_inplace(l, r)) return false;
        }
        l->offset_x -= r.x;
        l->offset_y -= r.y;
    }

    if (!reallocate_doc_surfaces(doc, r.w, r.h)) return false;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_transform_crop_layer(AimDocument *doc, int32_t layer_index, AimRect doc_rect) {
    if (!doc || layer_index < 0 || layer_index >= doc->layer_count) return false;
    AimLayer *l = doc->layers[layer_index];
    if (!l || l->locked || aim_rect_empty(doc_rect)) return false;

    bool rec = aim_doc_undo_begin_snapshot(doc, "Crop Layer");
    if (!crop_single_layer_inplace(l, doc_rect)) return false;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_transform_crop_layer_to_image(AimDocument *doc, int32_t layer_index) {
    if (!doc || layer_index < 0 || layer_index >= doc->layer_count) return false;
    return aim_transform_crop_layer(doc, layer_index, aim_rect_make(0, 0, doc->width, doc->height));
}

bool aim_transform_crop_to_selection(AimDocument *doc) {
    if (!doc || !doc->has_selection || aim_rect_empty(doc->selection)) return false;
    return aim_transform_crop_canvas(doc, doc->selection, true);
}

bool aim_transform_trim_transparent(AimDocument *doc, uint8_t alpha_thresh) {
    if (!doc || !doc->composite) return false;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    int32_t min_x = doc->width, min_y = doc->height, max_x = -1, max_y = -1;
    for (int32_t y = 0; y < doc->height; y++) {
        const AimPixel *row = doc->composite + (size_t)y * (size_t)doc->width;
        for (int32_t x = 0; x < doc->width; x++) {
            if (row[x].a > alpha_thresh) {
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
                if (y < min_y) min_y = y;
                if (y > max_y) max_y = y;
            }
        }
    }
    if (max_x < min_x || max_y < min_y) return false;
    AimRect tight = aim_rect_make(min_x, min_y, max_x - min_x + 1, max_y - min_y + 1);
    if (tight.x == 0 && tight.y == 0 && tight.w == doc->width && tight.h == doc->height) {
        return false;
    }
    return aim_transform_crop_canvas(doc, tight, true);
}

/* ==================== Module 5: Free Transform / 4-Corner Perspective Warp ==================== */

static inline int64_t i64_abs(int64_t v) { return v < 0 ? -v : v; }

static inline AimPixel xfm_sample_trans(const AimPixel *src, int32_t w, int32_t h, int32_t x, int32_t y) {
    if (x < 0 || y < 0 || x >= w || y >= h) return aim_rgba(0, 0, 0, 0);
    return src[(size_t)y * (size_t)w + (size_t)x];
}

static AimPixel xfm_bilerp_premul(AimPixel p00, AimPixel p10, AimPixel p01, AimPixel p11,
                                  uint32_t fx, uint32_t fy) {
    uint32_t ifx = 256U - fx, ify = 256U - fy;
    uint32_t w00 = (ifx * ify) >> 8;
    uint32_t w10 = (fx  * ify) >> 8;
    uint32_t w01 = (ifx * fy)  >> 8;
    uint32_t w11 = (fx  * fy)  >> 8;
    uint32_t a00 = w00 * p00.a, a10 = w10 * p10.a;
    uint32_t a01 = w01 * p01.a, a11 = w11 * p11.a;
    uint32_t sa = a00 + a10 + a01 + a11;
    uint32_t out_a = (sa + 128U) >> 8;
    if (out_a == 0U || sa == 0U) return aim_rgba(0, 0, 0, 0);
    uint32_t sr = p00.r * a00 + p10.r * a10 + p01.r * a01 + p11.r * a11;
    uint32_t sg = p00.g * a00 + p10.g * a10 + p01.g * a01 + p11.g * a11;
    uint32_t sb = p00.b * a00 + p10.b * a10 + p01.b * a01 + p11.b * a11;
    return aim_rgba((uint8_t)(sr / sa), (uint8_t)(sg / sa), (uint8_t)(sb / sa),
                    out_a > 255U ? 255U : (uint8_t)out_a);
}

bool aim_transform_quad_warp(AimDocument *doc, int32_t layer_index,
                             const AimPoint dst_corners[4], bool bilinear) {
    if (!doc || !dst_corners || layer_index < 0 || layer_index >= doc->layer_count) return false;
    AimLayer *l = doc->layers[layer_index];
    if (!l || l->locked || l->is_group || l->adj_kind != AIM_ADJ_NONE) return false;

    /* Compute tight destination bounding box */
    int32_t min_x = dst_corners[0].x, max_x = dst_corners[0].x;
    int32_t min_y = dst_corners[0].y, max_y = dst_corners[0].y;
    for (int k = 1; k < 4; k++) {
        if (dst_corners[k].x < min_x) min_x = dst_corners[k].x;
        if (dst_corners[k].x > max_x) max_x = dst_corners[k].x;
        if (dst_corners[k].y < min_y) min_y = dst_corners[k].y;
        if (dst_corners[k].y > max_y) max_y = dst_corners[k].y;
    }
    int32_t nw = max_x - min_x;
    int32_t nh = max_y - min_y;
    if (nw < 2 || nh < 2 || nw > 4096 || nh > 4096) return false;

    /* Quad corners relative to destination buffer origin (min_x, min_y) */
    int64_t x0 = (int64_t)(dst_corners[0].x - min_x);
    int64_t y0 = (int64_t)(dst_corners[0].y - min_y);
    int64_t x1 = (int64_t)(dst_corners[1].x - min_x);
    int64_t y1 = (int64_t)(dst_corners[1].y - min_y);
    int64_t x2 = (int64_t)(dst_corners[2].x - min_x);
    int64_t y2 = (int64_t)(dst_corners[2].y - min_y);
    int64_t x3 = (int64_t)(dst_corners[3].x - min_x);
    int64_t y3 = (int64_t)(dst_corners[3].y - min_y);

    /* Exact closed-form square-to-quad projective homography H (pure 64-bit integer!) */
    int64_t dx1 = x1 - x2, dy1 = y1 - y2;
    int64_t dx2 = x3 - x2, dy2 = y3 - y2;
    int64_t sx  = x0 - x1 + x2 - x3;
    int64_t sy  = y0 - y1 + y2 - y3;
    int64_t den = dx1 * dy2 - dx2 * dy1;
    if (den == 0) return false;

    const int64_t S = 65536LL;
    int64_t g = ((sx * dy2 - dx2 * sy) * S) / den;
    int64_t h = ((dx1 * sy - sx * dy1) * S) / den;
    int64_t a = (x1 - x0) * S + g * x1;
    int64_t b = (x3 - x0) * S + h * x3;
    int64_t c = x0 * S;
    int64_t d = (y1 - y0) * S + g * y1;
    int64_t e = (y3 - y0) * S + h * y3;
    int64_t f = y0 * S;
    int64_t ii = S;

    /* Normalize H so max(|H|) <= 2^27 -> cofactors strictly < 2^55 (zero int64 overflow!) */
    int64_t mH = i64_abs(a);
    int64_t valsH[8] = { b, c, d, e, f, g, h, ii };
    for (int k = 0; k < 8; k++) { int64_t av = i64_abs(valsH[k]); if (av > mH) mH = av; }
    while (mH > (1LL << 27)) {
        a >>= 1; b >>= 1; c >>= 1;
        d >>= 1; e >>= 1; f >>= 1;
        g >>= 1; h >>= 1; ii >>= 1;
        mH >>= 1;
    }

    /* Inverse projective matrix M = adj(H): maps dst (x,y,1) -> unit square (u/w, v/w) */
    int64_t A = e * ii - f * h;
    int64_t B = c * h  - b * ii;
    int64_t C = b * f  - c * e;
    int64_t D = f * g  - d * ii;
    int64_t E = a * ii - c * g;
    int64_t F = c * d  - a * f;
    int64_t G = d * h  - e * g;
    int64_t H_ = b * g - a * h;
    int64_t I = a * e  - b * d;

    int64_t mM = i64_abs(A);
    int64_t valsM[8] = { B, C, D, E, F, G, H_, I };
    for (int k = 0; k < 8; k++) { int64_t av = i64_abs(valsM[k]); if (av > mM) mM = av; }
    if (mM == 0) return false;
    while (mM > (1LL << 27)) {
        A >>= 1; B >>= 1; C >>= 1;
        D >>= 1; E >>= 1; F >>= 1;
        G >>= 1; H_ >>= 1; I >>= 1;
        mM >>= 1;
    }

    size_t ncnt = (size_t)nw * (size_t)nh;
    AimPixel *np = (AimPixel *)calloc(ncnt, sizeof(AimPixel));
    uint8_t  *nm = l->mask ? (uint8_t *)calloc(ncnt, 1) : NULL;
    if (!np || (l->mask && !nm)) { free(np); free(nm); return false; }

    bool rec = aim_doc_undo_begin_snapshot(doc, "Free Transform");
    if (l->is_text_layer) aim_layer_rasterize(l);

    int32_t sw = l->width, sh = l->height;
    int64_t sw_q8 = (int64_t)sw << 8;
    int64_t sh_q8 = (int64_t)sh << 8;

    for (int32_t y = 0; y < nh; y++) {
        /* Sample at pixel center (x + 0.5, y + 0.5) using 2x coordinates to avoid half-pixel shift */
        int64_t num_u0 = B * (2LL * y + 1LL) + 2LL * C;
        int64_t num_v0 = E * (2LL * y + 1LL) + 2LL * F;
        int64_t num_w0 = H_ * (2LL * y + 1LL) + 2LL * I;
        AimPixel *drow = np + (size_t)y * (size_t)nw;
        uint8_t  *mrow = nm ? (nm + (size_t)y * (size_t)nw) : NULL;

        for (int32_t x = 0; x < nw; x++) {
            int64_t xx = 2LL * x + 1LL;
            int64_t w_val = G * xx + num_w0;
            if (w_val == 0) continue;
            int64_t u_num = A * xx + num_u0;
            int64_t v_num = D * xx + num_v0;

            /* Ensure u/w in [0, 1] and v/w in [0, 1] cleanly for either sign of w_val */
            if (w_val > 0) {
                if (u_num < 0 || u_num > w_val || v_num < 0 || v_num > w_val) continue;
            } else {
                if (u_num > 0 || u_num < w_val || v_num > 0 || v_num < w_val) continue;
            }

            /* Source pixel coordinates in Q8 centered: (u/w)*sw - 0.5 */
            int64_t sx_q8 = (u_num * sw_q8) / w_val - 128LL;
            int64_t sy_q8 = (v_num * sh_q8) / w_val - 128LL;

            if (!bilinear) {
                int32_t sx = (int32_t)((sx_q8 + 128LL) >> 8);
                int32_t sy = (int32_t)((sy_q8 + 128LL) >> 8);
                if (sx >= 0 && sx < sw && sy >= 0 && sy < sh) {
                    drow[x] = l->pixels[(size_t)sy * (size_t)sw + (size_t)sx];
                    if (mrow) mrow[x] = l->mask[(size_t)sy * (size_t)sw + (size_t)sx];
                }
            } else {
                int32_t sx0 = (sx_q8 >= 0) ? (int32_t)(sx_q8 >> 8) : -(int32_t)((-sx_q8 + 255LL) >> 8);
                int32_t sy0 = (sy_q8 >= 0) ? (int32_t)(sy_q8 >> 8) : -(int32_t)((-sy_q8 + 255LL) >> 8);
                uint32_t fx = (uint32_t)(sx_q8 - ((int64_t)sx0 << 8));
                uint32_t fy = (uint32_t)(sy_q8 - ((int64_t)sy0 << 8));
                drow[x] = xfm_bilerp_premul(
                    xfm_sample_trans(l->pixels, sw, sh, sx0,     sy0),
                    xfm_sample_trans(l->pixels, sw, sh, sx0 + 1, sy0),
                    xfm_sample_trans(l->pixels, sw, sh, sx0,     sy0 + 1),
                    xfm_sample_trans(l->pixels, sw, sh, sx0 + 1, sy0 + 1),
                    fx, fy);
                if (mrow) {
                    uint32_t ifx = 256U - fx, ify = 256U - fy;
                    uint8_t m00 = (sx0 >= 0 && sx0 < sw && sy0 >= 0 && sy0 < sh) ? l->mask[(size_t)sy0 * sw + sx0] : 0;
                    uint8_t m10 = (sx0 + 1 >= 0 && sx0 + 1 < sw && sy0 >= 0 && sy0 < sh) ? l->mask[(size_t)sy0 * sw + sx0 + 1] : 0;
                    uint8_t m01 = (sx0 >= 0 && sx0 < sw && sy0 + 1 >= 0 && sy0 + 1 < sh) ? l->mask[(size_t)(sy0 + 1) * sw + sx0] : 0;
                    uint8_t m11 = (sx0 + 1 >= 0 && sx0 + 1 < sw && sy0 + 1 >= 0 && sy0 + 1 < sh) ? l->mask[(size_t)(sy0 + 1) * sw + sx0 + 1] : 0;
                    uint32_t top = (m00 * ifx + m10 * fx) >> 8;
                    uint32_t bot = (m01 * ifx + m11 * fx) >> 8;
                    uint32_t mv  = (top * ify + bot * fy + 128U) >> 8;
                    mrow[x] = mv > 255U ? 255U : (uint8_t)mv;
                }
            }
        }
    }

    free(l->pixels);
    l->pixels = np;
    if (l->mask) { free(l->mask); l->mask = nm; }
    l->offset_x = min_x;
    l->offset_y = min_y;
    l->width    = nw;
    l->height   = nh;

    doc->modified = true;
    aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

/* =========================================================================
 * Module 3: Sprite Sheet Import/Export & Flipbook Animation Frame Rendering
 * ========================================================================= */

void aim_anim_render_layer_frame(const AimDocument *doc, int32_t layer_index,
                                 AimPixel *out_buf) {
    if (!doc || !out_buf) return;
    size_t npix = (size_t)doc->width * (size_t)doc->height;
    memset(out_buf, 0, npix * sizeof(AimPixel));
    if (layer_index < 0 || layer_index >= doc->layer_count) return;
    const AimLayer *l = doc->layers[layer_index];
    if (!l || !l->pixels || l->is_group || l->adj_kind != AIM_ADJ_NONE) return;

    int32_t x0 = l->offset_x < 0 ? 0 : l->offset_x;
    int32_t y0 = l->offset_y < 0 ? 0 : l->offset_y;
    int32_t x1 = l->offset_x + l->width;  if (x1 > doc->width)  x1 = doc->width;
    int32_t y1 = l->offset_y + l->height; if (y1 > doc->height) y1 = doc->height;
    if (x1 <= x0 || y1 <= y0) return;

    uint32_t lop = l->opacity;
    bool use_mask = (l->mask != NULL && l->mask_enabled);

    for (int32_t dy = y0; dy < y1; dy++) {
        int32_t ly = dy - l->offset_y;
        const AimPixel *srow = l->pixels + (size_t)ly * (size_t)l->width;
        const uint8_t  *mrow = use_mask ? (l->mask + (size_t)ly * (size_t)l->width) : NULL;
        AimPixel *drow = out_buf + (size_t)dy * (size_t)doc->width;
        for (int32_t dx = x0; dx < x1; dx++) {
            int32_t lx = dx - l->offset_x;
            AimPixel p = srow[lx];
            uint32_t a = p.a;
            if (lop < 255U) a = (a * lop + 127U) / 255U;
            if (mrow)       a = (a * (uint32_t)mrow[lx] + 127U) / 255U;
            p.a = (uint8_t)a;
            drow[dx] = p;
        }
    }
}

static void blend_onion_tint(AimPixel *dst, const AimPixel *src, size_t npix,
                             uint8_t tr, uint8_t tg, uint8_t tb, uint32_t strength) {
    for (size_t i = 0; i < npix; i++) {
        uint32_t a = ((uint32_t)src[i].a * strength + 127U) / 255U;
        if (a == 0U) continue;
        /* Blend tinted ghost over checkerboard dst */
        uint32_t gr = ((uint32_t)src[i].r + (uint32_t)tr * 2U) / 3U;
        uint32_t gg = ((uint32_t)src[i].g + (uint32_t)tg * 2U) / 3U;
        uint32_t gb = ((uint32_t)src[i].b + (uint32_t)tb * 2U) / 3U;
        uint32_t inv = 255U - a;
        dst[i].r = (uint8_t)((gr * a + (uint32_t)dst[i].r * inv + 127U) / 255U);
        dst[i].g = (uint8_t)((gg * a + (uint32_t)dst[i].g * inv + 127U) / 255U);
        dst[i].b = (uint8_t)((gb * a + (uint32_t)dst[i].b * inv + 127U) / 255U);
        dst[i].a = 255;
    }
}

void aim_anim_render_flipbook_frame(const AimDocument *doc,
                                    const int32_t *frame_layers, int32_t frame_count,
                                    int32_t frame_idx, bool onion_skin,
                                    AimPixel *out_buf) {
    if (!doc || !out_buf) return;
    int32_t w = doc->width, h = doc->height;
    size_t npix = (size_t)w * (size_t)h;

    /* Draw neutral checkerboard backdrop */
    for (int32_t y = 0; y < h; y++) {
        AimPixel *row = out_buf + (size_t)y * (size_t)w;
        int32_t cy = (y >> 3) & 1;
        for (int32_t x = 0; x < w; x++) {
            uint8_t c = (((x >> 3) & 1) ^ cy) ? 176 : 212;
            row[x] = aim_rgba(c, c, c, 255);
        }
    }

    if (!frame_layers || frame_count <= 0) return;
    if (frame_idx < 0) frame_idx = 0;
    if (frame_idx >= frame_count) frame_idx = frame_count - 1;

    AimPixel *tmp = (AimPixel *)malloc(npix * sizeof(AimPixel));
    if (!tmp) return;

    if (onion_skin && frame_count >= 2) {
        if (frame_idx > 0) {
            aim_anim_render_layer_frame(doc, frame_layers[frame_idx - 1], tmp);
            blend_onion_tint(out_buf, tmp, npix, 40, 170, 255, 92); /* Previous = cool cyan */
        }
        if (frame_idx + 1 < frame_count) {
            aim_anim_render_layer_frame(doc, frame_layers[frame_idx + 1], tmp);
            blend_onion_tint(out_buf, tmp, npix, 255, 110, 50, 72); /* Next = warm orange */
        }
    }

    /* Composite active frame over backdrop + onion ghosts */
    aim_anim_render_layer_frame(doc, frame_layers[frame_idx], tmp);
    for (size_t i = 0; i < npix; i++) {
        uint32_t a = tmp[i].a;
        if (a == 0U) continue;
        if (a == 255U) {
            out_buf[i] = tmp[i];
        } else {
            uint32_t inv = 255U - a;
            out_buf[i].r = (uint8_t)(((uint32_t)tmp[i].r * a + (uint32_t)out_buf[i].r * inv + 127U) / 255U);
            out_buf[i].g = (uint8_t)(((uint32_t)tmp[i].g * a + (uint32_t)out_buf[i].g * inv + 127U) / 255U);
            out_buf[i].b = (uint8_t)(((uint32_t)tmp[i].b * a + (uint32_t)out_buf[i].b * inv + 127U) / 255U);
            out_buf[i].a = 255;
        }
    }
    free(tmp);
}

AimDocument *aim_spritesheet_import(const AimPixel *sheet_pixels, int32_t sheet_w, int32_t sheet_h,
                                    int32_t tile_w, int32_t tile_h, bool skip_empty) {
    if (!sheet_pixels || sheet_w <= 0 || sheet_h <= 0 || tile_w <= 0 || tile_h <= 0) return NULL;
    if (tile_w > 2048 || tile_h > 2048) return NULL;

    int32_t cols = sheet_w / tile_w;
    int32_t rows = sheet_h / tile_h;
    if (cols <= 0 || rows <= 0) return NULL;

    AimDocument *doc = aim_doc_create(tile_w, tile_h, false);
    if (!doc) return NULL;
    /* Remove initial blank Layer 1 once we add sliced frames */
    bool first_used = false;
    int32_t frame_num = 0;

    for (int32_t r = 0; r < rows && frame_num < AIM_MAX_LAYERS; r++) {
        for (int32_t c = 0; c < cols && frame_num < AIM_MAX_LAYERS; c++) {
            int32_t sx0 = c * tile_w;
            int32_t sy0 = r * tile_h;
            if (skip_empty) {
                bool any_opaque = false;
                for (int32_t y = 0; y < tile_h && !any_opaque; y++) {
                    const AimPixel *srow = sheet_pixels + (size_t)(sy0 + y) * (size_t)sheet_w + (size_t)sx0;
                    for (int32_t x = 0; x < tile_w; x++) {
                        if (srow[x].a != 0) { any_opaque = true; break; }
                    }
                }
                if (!any_opaque) continue;
            }

            char lname[AIM_LAYER_NAME_LEN];
            snprintf(lname, sizeof(lname), "Frame %03ld", (long)(frame_num + 1));

            AimLayer *dst_layer = NULL;
            if (!first_used) {
                dst_layer = doc->layers[0];
                snprintf(dst_layer->name, sizeof(dst_layer->name), "%s", lname);
                first_used = true;
            } else {
                int32_t idx = aim_doc_add_layer(doc, lname, aim_rgba(0, 0, 0, 0));
                if (idx < 0) break;
                dst_layer = doc->layers[idx];
            }

            for (int32_t y = 0; y < tile_h; y++) {
                memcpy(dst_layer->pixels + (size_t)y * (size_t)tile_w,
                       sheet_pixels + (size_t)(sy0 + y) * (size_t)sheet_w + (size_t)sx0,
                       (size_t)tile_w * sizeof(AimPixel));
            }
            aim_layer_occ_invalidate_all(dst_layer);
            frame_num++;
        }
    }

    doc->active_layer = 0;
    aim_doc_undo_clear(doc);
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    doc->modified = true;
    snprintf(doc->filename, sizeof(doc->filename), "SpriteSheet.aim");
    return doc;
}

AimDocument *aim_spritesheet_export_doc(const AimDocument *src_doc, int32_t columns,
                                        int32_t padding_px, bool visible_only) {
    if (!src_doc || src_doc->layer_count <= 0) return NULL;
    if (padding_px < 0) padding_px = 0;
    if (padding_px > 64) padding_px = 64;

    int32_t frames[AIM_MAX_LAYERS];
    int32_t nframes = 0;
    for (int32_t i = 0; i < src_doc->layer_count; i++) {
        const AimLayer *l = src_doc->layers[i];
        if (!l || l->is_group || l->adj_kind != AIM_ADJ_NONE) continue;
        if (visible_only && !l->visible) continue;
        frames[nframes++] = i;
    }
    if (nframes == 0) return NULL;

    if (columns <= 0) {
        /* Auto near-square column count */
        columns = 1;
        while (columns * columns < nframes) columns++;
    }
    if (columns > nframes) columns = nframes;
    int32_t rows = (nframes + columns - 1) / columns;

    int32_t fw = src_doc->width;
    int32_t fh = src_doc->height;
    int32_t sw = columns * fw + (columns - 1) * padding_px;
    int32_t sh = rows * fh + (rows - 1) * padding_px;
    if (sw <= 0 || sh <= 0 || sw > 4096 || sh > 4096) return NULL;

    AimDocument *sheet = aim_doc_create(sw, sh, false);
    if (!sheet) return NULL;
    snprintf(sheet->layers[0]->name, sizeof(sheet->layers[0]->name), "Sprite Sheet");
    snprintf(sheet->filename, sizeof(sheet->filename), "SpriteSheet.aim");

    AimPixel *fbuf = (AimPixel *)malloc((size_t)fw * (size_t)fh * sizeof(AimPixel));
    if (!fbuf) {
        aim_doc_destroy(sheet);
        return NULL;
    }

    for (int32_t f = 0; f < nframes; f++) {
        aim_anim_render_layer_frame(src_doc, frames[f], fbuf);
        int32_t col = f % columns;
        int32_t row = f / columns;
        int32_t dx0 = col * (fw + padding_px);
        int32_t dy0 = row * (fh + padding_px);
        for (int32_t y = 0; y < fh; y++) {
            memcpy(sheet->layers[0]->pixels + (size_t)(dy0 + y) * (size_t)sw + (size_t)dx0,
                   fbuf + (size_t)y * (size_t)fw,
                   (size_t)fw * sizeof(AimPixel));
        }
    }

    free(fbuf);
    aim_layer_occ_invalidate_all(sheet->layers[0]);
    aim_doc_undo_clear(sheet);
    aim_doc_mark_all_dirty(sheet);
    aim_doc_composite(sheet);
    sheet->modified = true;
    return sheet;
}
