#include "aim_transform.h"
#include "aim_math.h"
#include <stdlib.h>
#include <string.h>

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
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

static bool reallocate_doc_surfaces(AimDocument *doc, int32_t nw, int32_t nh) {
    size_t cnt = (size_t)nw * (size_t)nh;
    AimPixel *comp = (AimPixel *)calloc(cnt, sizeof(AimPixel));
    AimPixel *disp = (AimPixel *)calloc(cnt, sizeof(AimPixel));
    uint8_t  *sm   = (uint8_t *)calloc(cnt, 1);
    if (!comp || !disp || !sm) {
        free(comp); free(disp); free(sm);
        return false;
    }
    free(doc->composite);
    free(doc->display);
    free(doc->sel_mask);
    doc->composite = comp;
    doc->display   = disp;
    doc->sel_mask  = sm;
    doc->width = nw;
    doc->height = nh;
    doc->has_selection = false;
    doc->selection = aim_rect_make(0, 0, 0, 0);
    return true;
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
