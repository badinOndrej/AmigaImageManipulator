#include "aim_layer.h"
#include "aim_math.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static inline uint32_t div255(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

AimLayer *aim_layer_create(const char *name, int32_t w, int32_t h, AimPixel fill) {
    if (w <= 0 || h <= 0) return NULL;
    AimLayer *layer = (AimLayer *)calloc(1, sizeof(AimLayer));
    if (!layer) return NULL;

    size_t count = (size_t)w * (size_t)h;
    layer->pixels = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!layer->pixels) {
        free(layer);
        return NULL;
    }

    snprintf(layer->name, sizeof(layer->name), "%s", name ? name : "Layer");
    layer->width = w;
    layer->height = h;
    layer->offset_x = 0;
    layer->offset_y = 0;
    layer->opacity = 255;
    layer->blend_mode = AIM_BLEND_NORMAL;
    layer->visible = true;
    layer->locked = false;
    layer->alpha_locked = false;
    layer->mask = NULL;
    layer->mask_enabled = false;
    layer->editing_mask = false;
    layer->text_line_spacing = 120;
    layer->text_outline_width = 1;
    layer->text_outline_color = aim_rgba(0, 0, 0, 0);
    aim_layer_style_defaults(&layer->style);
    layer->style_dirty = false;

    layer->occ_cols = (w + AIM_OCC_TILE_SIZE - 1) >> AIM_OCC_TILE_SHIFT;
    layer->occ_rows = (h + AIM_OCC_TILE_SIZE - 1) >> AIM_OCC_TILE_SHIFT;
    size_t occ_cnt = (size_t)layer->occ_cols * (size_t)layer->occ_rows;
    layer->occ_tiles = (uint8_t *)malloc(occ_cnt > 0 ? occ_cnt : 1U);

    aim_layer_fill(layer, fill);
    return layer;
}

AimLayer *aim_layer_clone(const AimLayer *src, const char *new_name) {
    if (!src) return NULL;
    AimLayer *copy = aim_layer_create(new_name ? new_name : src->name,
                                      src->width, src->height, aim_rgba(0, 0, 0, 0));
    if (!copy) return NULL;
    copy->offset_x = src->offset_x;
    copy->offset_y = src->offset_y;
    copy->opacity = src->opacity;
    copy->blend_mode = src->blend_mode;
    copy->visible = src->visible;
    copy->locked = src->locked;
    copy->alpha_locked = src->alpha_locked;
    copy->mask_enabled = src->mask_enabled;
    copy->editing_mask = src->editing_mask;
    copy->is_text_layer = src->is_text_layer;
    memcpy(copy->text_string, src->text_string, sizeof(copy->text_string));
    memcpy(copy->text_font, src->text_font, sizeof(copy->text_font));
    copy->text_size  = src->text_size;
    copy->text_x     = src->text_x;
    copy->text_y     = src->text_y;
    copy->text_color = src->text_color;
    copy->text_align = src->text_align;
    copy->text_box_w          = src->text_box_w;
    copy->text_box_h          = src->text_box_h;
    copy->text_line_spacing   = src->text_line_spacing;
    copy->text_letter_spacing = src->text_letter_spacing;
    copy->text_style          = src->text_style;
    copy->text_outline_width  = src->text_outline_width;
    copy->text_outline_color  = src->text_outline_color;
    copy->is_group        = src->is_group;
    copy->group_collapsed = src->group_collapsed;
    copy->group_id        = src->group_id;
    copy->parent_group_id = src->parent_group_id;
    copy->clipped         = src->clipped;
    copy->adj_kind        = src->adj_kind;
    copy->adj_p0          = src->adj_p0;
    copy->adj_p1          = src->adj_p1;
    copy->adj_p2          = src->adj_p2;
    copy->style           = src->style;
    copy->style_dirty     = aim_layer_has_style(copy);
    size_t count = (size_t)src->width * (size_t)src->height;
    memcpy(copy->pixels, src->pixels, count * sizeof(AimPixel));
    if (copy->occ_tiles) {
        size_t occ_cnt = (size_t)copy->occ_cols * (size_t)copy->occ_rows;
        if (src->occ_tiles && src->occ_cols == copy->occ_cols && src->occ_rows == copy->occ_rows) {
            memcpy(copy->occ_tiles, src->occ_tiles, occ_cnt);
        } else {
            memset(copy->occ_tiles, 2, occ_cnt);
        }
    }
    if (src->mask) {
        copy->mask = (uint8_t *)malloc(count);
        if (!copy->mask) {
            aim_layer_destroy(copy);
            return NULL;
        }
        memcpy(copy->mask, src->mask, count);
    }
    return copy;
}

void aim_layer_destroy(AimLayer *layer) {
    if (!layer) return;
    aim_layer_free_style_cache(layer);
    free(layer->pixels);
    free(layer->mask);
    free(layer->occ_tiles);
    free(layer);
}

void aim_layer_rasterize(AimLayer *layer) {
    if (!layer) return;
    layer->is_text_layer = false;
}

void aim_layer_fill(AimLayer *layer, AimPixel color) {
    if (!layer || !layer->pixels) return;
    size_t count = (size_t)layer->width * (size_t)layer->height;
    if (color.r == 0 && color.g == 0 && color.b == 0 && color.a == 0) {
        memset(layer->pixels, 0, count * sizeof(AimPixel));
    } else {
        for (size_t i = 0; i < count; i++) {
            layer->pixels[i] = color;
        }
    }
    if (layer->occ_tiles && layer->occ_cols > 0 && layer->occ_rows > 0) {
        memset(layer->occ_tiles, color.a == 0 ? 0 : 1,
               (size_t)layer->occ_cols * (size_t)layer->occ_rows);
    }
    if (aim_layer_has_style(layer)) layer->style_dirty = true;
}

void aim_layer_fill_rect(AimLayer *layer, AimRect rect, AimPixel color) {
    if (!layer || !layer->pixels || layer->locked) return;
    AimRect local = aim_rect_make(rect.x - layer->offset_x, rect.y - layer->offset_y,
                                  rect.w, rect.h);
    local = aim_rect_clip(local, layer->width, layer->height);
    if (aim_rect_empty(local)) return;

    for (int32_t y = local.y; y < local.y + local.h; y++) {
        AimPixel *row = layer->pixels + (size_t)y * (size_t)layer->width;
        for (int32_t x = local.x; x < local.x + local.w; x++) {
            if (layer->alpha_locked) {
                uint8_t old_a = row[x].a;
                if (old_a == 0) continue;
                row[x] = aim_rgba(color.r, color.g, color.b, old_a);
            } else {
                row[x] = color;
            }
        }
    }
    aim_layer_occ_invalidate_rect(layer, rect);
}

void aim_layer_clear(AimLayer *layer) {
    aim_layer_fill(layer, aim_rgba(0, 0, 0, 0));
}

bool aim_layer_get_pixel(const AimLayer *layer, int32_t doc_x, int32_t doc_y, AimPixel *out) {
    if (!layer || !layer->pixels || !out) return false;
    int32_t lx = doc_x - layer->offset_x;
    int32_t ly = doc_y - layer->offset_y;
    if (lx < 0 || ly < 0 || lx >= layer->width || ly >= layer->height) return false;
    *out = layer->pixels[(size_t)ly * (size_t)layer->width + (size_t)lx];
    return true;
}

void aim_layer_set_pixel(AimLayer *layer, int32_t doc_x, int32_t doc_y, AimPixel color) {
    if (!layer || !layer->pixels || layer->locked) return;
    int32_t lx = doc_x - layer->offset_x;
    int32_t ly = doc_y - layer->offset_y;
    if (lx < 0 || ly < 0 || lx >= layer->width || ly >= layer->height) return;
    AimPixel *dst = &layer->pixels[(size_t)ly * (size_t)layer->width + (size_t)lx];
    if (layer->alpha_locked) {
        if (dst->a == 0) return;
        dst->r = color.r;
        dst->g = color.g;
        dst->b = color.b;
    } else {
        *dst = color;
        if (layer->occ_tiles) {
            int32_t tx = lx >> AIM_OCC_TILE_SHIFT;
            int32_t ty = ly >> AIM_OCC_TILE_SHIFT;
            if (tx >= 0 && tx < layer->occ_cols && ty >= 0 && ty < layer->occ_rows) {
                layer->occ_tiles[(size_t)ty * (size_t)layer->occ_cols + (size_t)tx] =
                    (color.a > 0) ? 1 : 2;
            }
        }
        if (aim_layer_has_style(layer)) layer->style_dirty = true;
    }
}

bool aim_layer_add_mask(AimLayer *layer, uint8_t initial_val) {
    if (!layer || layer->mask) return false;
    size_t count = (size_t)layer->width * (size_t)layer->height;
    layer->mask = (uint8_t *)malloc(count);
    if (!layer->mask) return false;
    memset(layer->mask, initial_val, count);
    layer->mask_enabled = true;
    layer->editing_mask = false;
    return true;
}

void aim_layer_remove_mask(AimLayer *layer) {
    if (!layer) return;
    free(layer->mask);
    layer->mask = NULL;
    layer->mask_enabled = false;
    layer->editing_mask = false;
    if (aim_layer_has_style(layer)) layer->style_dirty = true;
}

bool aim_layer_apply_mask(AimLayer *layer) {
    if (!layer || !layer->mask) return false;
    size_t count = (size_t)layer->width * (size_t)layer->height;
    for (size_t i = 0; i < count; i++) {
        uint32_t a = div255((uint32_t)layer->pixels[i].a * (uint32_t)layer->mask[i]);
        layer->pixels[i].a = (uint8_t)a;
        if (a == 0U) {
            layer->pixels[i].r = layer->pixels[i].g = layer->pixels[i].b = 0;
        }
    }
    aim_layer_remove_mask(layer);
    aim_layer_occ_invalidate_all(layer);
    return true;
}

void aim_layer_invert_mask(AimLayer *layer) {
    if (!layer || !layer->mask) return;
    size_t count = (size_t)layer->width * (size_t)layer->height;
    for (size_t i = 0; i < count; i++) {
        layer->mask[i] = (uint8_t)(255U - layer->mask[i]);
    }
    if (aim_layer_has_style(layer)) layer->style_dirty = true;
}

bool aim_layer_get_mask(const AimLayer *layer, int32_t doc_x, int32_t doc_y, uint8_t *out) {
    if (!layer || !layer->mask || !out) return false;
    int32_t lx = doc_x - layer->offset_x;
    int32_t ly = doc_y - layer->offset_y;
    if (lx < 0 || ly < 0 || lx >= layer->width || ly >= layer->height) return false;
    *out = layer->mask[(size_t)ly * (size_t)layer->width + (size_t)lx];
    return true;
}

void aim_layer_set_mask(AimLayer *layer, int32_t doc_x, int32_t doc_y, uint8_t val) {
    if (!layer || !layer->mask || layer->locked) return;
    int32_t lx = doc_x - layer->offset_x;
    int32_t ly = doc_y - layer->offset_y;
    if (lx < 0 || ly < 0 || lx >= layer->width || ly >= layer->height) return;
    layer->mask[(size_t)ly * (size_t)layer->width + (size_t)lx] = val;
    if (aim_layer_has_style(layer)) layer->style_dirty = true;
}

/* ---------- Sparse 32x32 Local Tile Occupancy Map (Module 8.2) ---------- */

void aim_layer_occ_invalidate_all(AimLayer *layer) {
    if (!layer) return;
    int32_t cols = (layer->width  + AIM_OCC_TILE_SIZE - 1) >> AIM_OCC_TILE_SHIFT;
    int32_t rows = (layer->height + AIM_OCC_TILE_SIZE - 1) >> AIM_OCC_TILE_SHIFT;
    if (cols <= 0 || rows <= 0) return;
    size_t cnt = (size_t)cols * (size_t)rows;
    if (!layer->occ_tiles || layer->occ_cols != cols || layer->occ_rows != rows) {
        free(layer->occ_tiles);
        layer->occ_tiles = (uint8_t *)malloc(cnt);
        layer->occ_cols  = layer->occ_tiles ? cols : 0;
        layer->occ_rows  = layer->occ_tiles ? rows : 0;
    }
    if (layer->occ_tiles) {
        memset(layer->occ_tiles, 2, cnt);
    }
    if (aim_layer_has_style(layer)) layer->style_dirty = true;
}

void aim_layer_occ_invalidate_rect(AimLayer *layer, AimRect doc_rect) {
    if (!layer) return;
    if (aim_layer_has_style(layer)) layer->style_dirty = true;
    if (!layer->occ_tiles || layer->occ_cols <= 0 || layer->occ_rows <= 0) return;
    int32_t cols = (layer->width  + AIM_OCC_TILE_SIZE - 1) >> AIM_OCC_TILE_SHIFT;
    int32_t rows = (layer->height + AIM_OCC_TILE_SIZE - 1) >> AIM_OCC_TILE_SHIFT;
    if (cols != layer->occ_cols || rows != layer->occ_rows) {
        aim_layer_occ_invalidate_all(layer);
        return;
    }
    AimRect loc = aim_rect_clip(aim_rect_make(doc_rect.x - layer->offset_x,
                                              doc_rect.y - layer->offset_y,
                                              doc_rect.w, doc_rect.h),
                                layer->width, layer->height);
    if (aim_rect_empty(loc)) return;
    int32_t tx0 = loc.x >> AIM_OCC_TILE_SHIFT;
    int32_t ty0 = loc.y >> AIM_OCC_TILE_SHIFT;
    int32_t tx1 = (loc.x + loc.w - 1) >> AIM_OCC_TILE_SHIFT;
    int32_t ty1 = (loc.y + loc.h - 1) >> AIM_OCC_TILE_SHIFT;
    for (int32_t ty = ty0; ty <= ty1; ty++) {
        memset(layer->occ_tiles + (size_t)ty * (size_t)layer->occ_cols + (size_t)tx0,
               2, (size_t)(tx1 - tx0 + 1));
    }
}

static bool scan_local_tile_non_empty(const AimLayer *layer, int32_t tx, int32_t ty) {
    int32_t x0 = tx << AIM_OCC_TILE_SHIFT;
    int32_t y0 = ty << AIM_OCC_TILE_SHIFT;
    int32_t x1 = x0 + AIM_OCC_TILE_SIZE;
    int32_t y1 = y0 + AIM_OCC_TILE_SIZE;
    if (x1 > layer->width)  x1 = layer->width;
    if (y1 > layer->height) y1 = layer->height;
    for (int32_t y = y0; y < y1; y++) {
        const AimPixel *row = layer->pixels + (size_t)y * (size_t)layer->width;
        for (int32_t x = x0; x < x1; x++) {
            if (row[x].a != 0U) return true;
        }
    }
    return false;
}

bool aim_layer_rect_has_pixels(AimLayer *layer, AimRect doc_rect) {
    if (!layer || !layer->pixels) return false;
    if (!layer->occ_tiles || layer->occ_cols <= 0 || layer->occ_rows <= 0) return true;
    int32_t cols = (layer->width  + AIM_OCC_TILE_SIZE - 1) >> AIM_OCC_TILE_SHIFT;
    int32_t rows = (layer->height + AIM_OCC_TILE_SIZE - 1) >> AIM_OCC_TILE_SHIFT;
    if (cols != layer->occ_cols || rows != layer->occ_rows) {
        aim_layer_occ_invalidate_all(layer);
        if (!layer->occ_tiles) return true;
    }

    AimRect loc = aim_rect_clip(aim_rect_make(doc_rect.x - layer->offset_x,
                                              doc_rect.y - layer->offset_y,
                                              doc_rect.w, doc_rect.h),
                                layer->width, layer->height);
    if (aim_rect_empty(loc)) return false;

    int32_t tx0 = loc.x >> AIM_OCC_TILE_SHIFT;
    int32_t ty0 = loc.y >> AIM_OCC_TILE_SHIFT;
    int32_t tx1 = (loc.x + loc.w - 1) >> AIM_OCC_TILE_SHIFT;
    int32_t ty1 = (loc.y + loc.h - 1) >> AIM_OCC_TILE_SHIFT;

    for (int32_t ty = ty0; ty <= ty1; ty++) {
        uint8_t *orow = layer->occ_tiles + (size_t)ty * (size_t)layer->occ_cols;
        for (int32_t tx = tx0; tx <= tx1; tx++) {
            uint8_t st = orow[tx];
            if (st == 1) return true;
            if (st == 2) {
                bool has = scan_local_tile_non_empty(layer, tx, ty);
                orow[tx] = has ? 1 : 0;
                if (has) return true;
            }
        }
    }
    return false;
}

/* =========================================================================
 * Module 4: Non-Destructive Live Layer Effects (.AIM v6)
 * ========================================================================= */

void aim_layer_style_defaults(AimLayerStyle *st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->shadow_enabled  = false;
    st->shadow_ox       = 4;
    st->shadow_oy       = 4;
    st->shadow_blur     = 4;
    st->shadow_opacity  = 160;
    st->shadow_color    = aim_rgba(0, 0, 0, 255);

    st->glow_enabled    = false;
    st->glow_radius     = 6;
    st->glow_opacity    = 200;
    st->glow_color      = aim_rgba(255, 220, 80, 255);

    st->stroke_enabled  = false;
    st->stroke_width    = 2;
    st->stroke_position = 0; /* Outside */
    st->stroke_opacity  = 255;
    st->stroke_color    = aim_rgba(0, 0, 0, 255);
}

bool aim_layer_has_style(const AimLayer *layer) {
    if (!layer || layer->is_group || layer->adj_kind != AIM_ADJ_NONE) return false;
    return layer->style.shadow_enabled || layer->style.glow_enabled || layer->style.stroke_enabled;
}

void aim_layer_free_style_cache(AimLayer *layer) {
    if (!layer) return;
    free(layer->fx_behind); layer->fx_behind = NULL;
    free(layer->fx_above);  layer->fx_above  = NULL;
    layer->fx_pad_l = layer->fx_pad_t = layer->fx_pad_r = layer->fx_pad_b = 0;
    layer->fx_w = layer->fx_h = 0;
}

void aim_layer_invalidate_style(AimLayer *layer) {
    if (!layer) return;
    if (!aim_layer_has_style(layer)) {
        aim_layer_free_style_cache(layer);
        layer->style_dirty = false;
    } else {
        layer->style_dirty = true;
    }
}

void aim_layer_style_padding(const AimLayer *layer,
                             int32_t *pl, int32_t *pt, int32_t *pr, int32_t *pb) {
    int32_t l = 0, t = 0, r = 0, b = 0;
    if (layer && aim_layer_has_style(layer)) {
        const AimLayerStyle *st = &layer->style;
        if (st->shadow_enabled) {
            int32_t sb = st->shadow_blur;
            if (sb < 0) sb = 0;
            if (sb > 32) sb = 32;
            int32_t bpad = sb * 2 + 2;
            int32_t ox = st->shadow_ox;
            int32_t oy = st->shadow_oy;
            int32_t sl = (ox < 0 ? -ox : 0) + bpad;
            int32_t sr = (ox > 0 ?  ox : 0) + bpad;
            int32_t s_t = (oy < 0 ? -oy : 0) + bpad;
            int32_t s_b = (oy > 0 ?  oy : 0) + bpad;
            if (sl > l) l = sl;
            if (sr > r) r = sr;
            if (s_t > t) t = s_t;
            if (s_b > b) b = s_b;
        }
        if (st->glow_enabled) {
            int32_t gr = st->glow_radius;
            if (gr < 1) gr = 1;
            if (gr > 32) gr = 32;
            int32_t gpad = gr * 2 + 2;
            if (gpad > l) l = gpad;
            if (gpad > r) r = gpad;
            if (gpad > t) t = gpad;
            if (gpad > b) b = gpad;
        }
        if (st->stroke_enabled && st->stroke_position != 2) {
            int32_t sw = st->stroke_width;
            if (sw < 1) sw = 1;
            if (sw > 32) sw = 32;
            int32_t spad = (st->stroke_position == 0) ? (sw + 1) : ((sw + 1) / 2 + 1);
            if (spad > l) l = spad;
            if (spad > r) r = spad;
            if (spad > t) t = spad;
            if (spad > b) b = spad;
        }
    }
    if (pl) *pl = l;
    if (pt) *pt = t;
    if (pr) *pr = r;
    if (pb) *pb = b;
}

/* Circular (r<=5) or separable (r>5) morphological dilate / erode on 8-bit alpha map */
static void alpha_morph(uint8_t *dst, const uint8_t *src, int32_t w, int32_t h,
                        int32_t rad, bool dilate) {
    if (rad <= 0) {
        memcpy(dst, src, (size_t)w * (size_t)h);
        return;
    }
    if (rad <= 5) {
        int32_t r2 = rad * rad;
        int32_t dx_off[128], dy_off[128], n_off = 0;
        for (int32_t dy = -rad; dy <= rad; dy++) {
            for (int32_t dx = -rad; dx <= rad; dx++) {
                if (dx * dx + dy * dy <= r2 && n_off < 128) {
                    dx_off[n_off] = dx;
                    dy_off[n_off] = dy;
                    n_off++;
                }
            }
        }
        for (int32_t y = 0; y < h; y++) {
            uint8_t *drow = dst + (size_t)y * (size_t)w;
            const uint8_t *srow = src + (size_t)y * (size_t)w;
            for (int32_t x = 0; x < w; x++) {
                uint8_t cur = srow[x];
                if (dilate && cur == 255U) { drow[x] = 255; continue; }
                if (!dilate && cur == 0U)  { drow[x] = 0;   continue; }
                uint8_t best = cur;
                for (int32_t k = 0; k < n_off; k++) {
                    int32_t nx = x + dx_off[k];
                    int32_t ny = y + dy_off[k];
                    uint8_t v = (nx >= 0 && ny >= 0 && nx < w && ny < h)
                                ? src[(size_t)ny * (size_t)w + (size_t)nx] : 0U;
                    if (dilate) {
                        if (v > best) { best = v; if (best == 255U) break; }
                    } else {
                        if (v < best) { best = v; if (best == 0U) break; }
                    }
                }
                drow[x] = best;
            }
        }
        return;
    }

    uint8_t *tmp = (uint8_t *)malloc((size_t)w * (size_t)h);
    if (!tmp) { memcpy(dst, src, (size_t)w * (size_t)h); return; }
    for (int32_t y = 0; y < h; y++) {
        const uint8_t *srow = src + (size_t)y * (size_t)w;
        uint8_t *trow = tmp + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            int32_t x0 = x - rad; if (x0 < 0) x0 = 0;
            int32_t x1 = x + rad; if (x1 >= w) x1 = w - 1;
            uint8_t best = dilate ? 0 : 255;
            if (!dilate && (x - rad < 0 || x + rad >= w)) best = 0;
            for (int32_t k = x0; k <= x1; k++) {
                if (dilate) { if (srow[k] > best) best = srow[k]; }
                else        { if (srow[k] < best) best = srow[k]; }
            }
            trow[x] = best;
        }
    }
    for (int32_t y = 0; y < h; y++) {
        uint8_t *drow = dst + (size_t)y * (size_t)w;
        int32_t y0 = y - rad; if (y0 < 0) y0 = 0;
        int32_t y1 = y + rad; if (y1 >= h) y1 = h - 1;
        bool oob_y = (!dilate && (y - rad < 0 || y + rad >= h));
        for (int32_t x = 0; x < w; x++) {
            uint8_t best = (dilate || oob_y) ? 0 : 255;
            if (!oob_y) {
                for (int32_t k = y0; k <= y1; k++) {
                    uint8_t v = tmp[(size_t)k * (size_t)w + (size_t)x];
                    if (dilate) { if (v > best) best = v; }
                    else        { if (v < best) best = v; }
                }
            }
            drow[x] = best;
        }
    }
    free(tmp);
}

static void fx_blend_solid_over(AimPixel *dst, const uint8_t *alpha_map, size_t cnt,
                                AimPixel col, uint8_t opacity) {
    if (!dst || !alpha_map || opacity == 0) return;
    for (size_t i = 0; i < cnt; i++) {
        uint32_t sa = alpha_map[i];
        if (sa == 0U) continue;
        if (opacity < 255U) {
            sa = div255(sa * (uint32_t)opacity);
            if (sa == 0U) continue;
        }
        uint32_t da = dst[i].a;
        if (da == 0U || sa == 255U) {
            dst[i] = aim_rgba(col.r, col.g, col.b, (uint8_t)sa);
        } else {
            uint32_t inv = 255U - sa;
            uint32_t wd = div255(da * inv);
            uint32_t oa = sa + wd;
            if (oa > 0U) {
                dst[i].r = (uint8_t)((col.r * sa + dst[i].r * wd + (oa >> 1)) / oa);
                dst[i].g = (uint8_t)((col.g * sa + dst[i].g * wd + (oa >> 1)) / oa);
                dst[i].b = (uint8_t)((col.b * sa + dst[i].b * wd + (oa >> 1)) / oa);
                dst[i].a = oa > 255U ? 255U : (uint8_t)oa;
            }
        }
    }
}

bool aim_layer_rebuild_style_cache(AimLayer *layer) {
    if (!layer) return false;
    if (!aim_layer_has_style(layer)) {
        aim_layer_free_style_cache(layer);
        layer->style_dirty = false;
        return true;
    }

    int32_t pl = 0, pt = 0, pr = 0, pb = 0;
    aim_layer_style_padding(layer, &pl, &pt, &pr, &pb);
    int32_t fw = layer->width  + pl + pr;
    int32_t fh = layer->height + pt + pb;
    if (fw <= 0 || fh <= 0) {
        aim_layer_free_style_cache(layer);
        layer->style_dirty = false;
        return false;
    }

    const AimLayerStyle *st = &layer->style;
    bool need_behind = st->shadow_enabled || st->glow_enabled ||
                       (st->stroke_enabled && st->stroke_position == 0);
    bool need_above  = st->stroke_enabled && (st->stroke_position == 1 || st->stroke_position == 2);
    size_t fcnt = (size_t)fw * (size_t)fh;

    if (layer->fx_w != fw || layer->fx_h != fh ||
        (need_behind && !layer->fx_behind) || (!need_behind && layer->fx_behind) ||
        (need_above  && !layer->fx_above)  || (!need_above  && layer->fx_above)) {
        aim_layer_free_style_cache(layer);
        if (need_behind) {
            layer->fx_behind = (AimPixel *)calloc(fcnt, sizeof(AimPixel));
            if (!layer->fx_behind) return false;
        }
        if (need_above) {
            layer->fx_above = (AimPixel *)calloc(fcnt, sizeof(AimPixel));
            if (!layer->fx_above) { aim_layer_free_style_cache(layer); return false; }
        }
    } else {
        if (layer->fx_behind) memset(layer->fx_behind, 0, fcnt * sizeof(AimPixel));
        if (layer->fx_above)  memset(layer->fx_above,  0, fcnt * sizeof(AimPixel));
    }

    layer->fx_pad_l = pl; layer->fx_pad_t = pt;
    layer->fx_pad_r = pr; layer->fx_pad_b = pb;
    layer->fx_w = fw;     layer->fx_h = fh;

    uint8_t *alpha = (uint8_t *)calloc(fcnt, 1);
    uint8_t *tmp1  = (uint8_t *)malloc(fcnt);
    uint8_t *tmp2  = (uint8_t *)malloc(fcnt);
    if (!alpha || !tmp1 || !tmp2) {
        free(alpha); free(tmp1); free(tmp2);
        return false;
    }

    /* Extract effective layer alpha (pixels alpha * optional enabled mask) into padded canvas */
    bool use_mask = (layer->mask != NULL) && layer->mask_enabled;
    for (int32_t y = 0; y < layer->height; y++) {
        const AimPixel *srow = layer->pixels + (size_t)y * (size_t)layer->width;
        const uint8_t  *mrow = use_mask ? (layer->mask + (size_t)y * (size_t)layer->width) : NULL;
        uint8_t *drow = alpha + (size_t)(y + pt) * (size_t)fw + (size_t)pl;
        for (int32_t x = 0; x < layer->width; x++) {
            uint32_t a = srow[x].a;
            if (mrow && a > 0U) a = div255(a * mrow[x]);
            drow[x] = (uint8_t)a;
        }
    }

    const AimMathOps *ops = aim_math_get();

    /* 1. Drop Shadow (furthest behind) */
    if (st->shadow_enabled && layer->fx_behind) {
        memset(tmp1, 0, fcnt);
        int32_t ox = st->shadow_ox;
        int32_t oy = st->shadow_oy;
        for (int32_t y = 0; y < fh; y++) {
            int32_t sy = y - oy;
            if (sy < 0 || sy >= fh) continue;
            const uint8_t *sr = alpha + (size_t)sy * (size_t)fw;
            uint8_t *dr = tmp1 + (size_t)y * (size_t)fw;
            int32_t x0 = ox > 0 ? ox : 0;
            int32_t x1 = ox < 0 ? (fw + ox) : fw;
            if (x1 > x0) {
                memcpy(dr + x0, sr + (x0 - ox), (size_t)(x1 - x0));
            }
        }
        int32_t sb = st->shadow_blur;
        if (sb > 0) {
            if (sb > 32) sb = 32;
            ops->gaussian_blur_u8_h(tmp2, tmp1, fw, fh, sb * 256);
            ops->gaussian_blur_u8_v(tmp1, tmp2, fw, fh, sb * 256);
        }
        fx_blend_solid_over(layer->fx_behind, tmp1, fcnt, st->shadow_color, st->shadow_opacity);
    }

    /* 2. Outer Glow (between shadow and stroke/pixels) */
    if (st->glow_enabled && layer->fx_behind) {
        int32_t gr = st->glow_radius;
        if (gr < 1) gr = 1;
        if (gr > 32) gr = 32;
        ops->gaussian_blur_u8_h(tmp2, alpha, fw, fh, gr * 256);
        ops->gaussian_blur_u8_v(tmp1, tmp2,  fw, fh, gr * 256);
        /* Boost blurred halo softly so outer glow looks luminous outside the edge */
        for (size_t i = 0; i < fcnt; i++) {
            uint32_t g = (uint32_t)tmp1[i] * 2U;
            if (g > 255U) g = 255U;
            tmp1[i] = (uint8_t)g;
        }
        fx_blend_solid_over(layer->fx_behind, tmp1, fcnt, st->glow_color, st->glow_opacity);
    }

    /* 3. Stroke / Outline (0=Outside behind, 1=Center above, 2=Inside above) */
    if (st->stroke_enabled) {
        int32_t sw = st->stroke_width;
        if (sw < 1) sw = 1;
        if (sw > 32) sw = 32;
        if (st->stroke_position == 0 && layer->fx_behind) {
            alpha_morph(tmp1, alpha, fw, fh, sw, true);
            fx_blend_solid_over(layer->fx_behind, tmp1, fcnt, st->stroke_color, st->stroke_opacity);
        } else if (st->stroke_position == 1 && layer->fx_above) {
            int32_t r_out = (sw + 1) / 2;
            int32_t r_in  = sw / 2;
            alpha_morph(tmp1, alpha, fw, fh, r_out, true);
            if (r_in > 0) alpha_morph(tmp2, alpha, fw, fh, r_in, false);
            else          memcpy(tmp2, alpha, fcnt);
            for (size_t i = 0; i < fcnt; i++) {
                tmp1[i] = (tmp1[i] > tmp2[i]) ? (uint8_t)(tmp1[i] - tmp2[i]) : 0U;
            }
            fx_blend_solid_over(layer->fx_above, tmp1, fcnt, st->stroke_color, st->stroke_opacity);
        } else if (st->stroke_position == 2 && layer->fx_above) {
            alpha_morph(tmp2, alpha, fw, fh, sw, false);
            for (size_t i = 0; i < fcnt; i++) {
                tmp1[i] = (alpha[i] > tmp2[i]) ? (uint8_t)(alpha[i] - tmp2[i]) : 0U;
            }
            fx_blend_solid_over(layer->fx_above, tmp1, fcnt, st->stroke_color, st->stroke_opacity);
        }
    }

    free(alpha);
    free(tmp1);
    free(tmp2);
    layer->style_dirty = false;
    return true;
}
