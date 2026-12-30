#include "aim_layer.h"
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
    copy->is_group        = src->is_group;
    copy->group_collapsed = src->group_collapsed;
    copy->group_id        = src->group_id;
    copy->parent_group_id = src->parent_group_id;
    copy->clipped         = src->clipped;
    copy->adj_kind        = src->adj_kind;
    copy->adj_p0          = src->adj_p0;
    copy->adj_p1          = src->adj_p1;
    copy->adj_p2          = src->adj_p2;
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
}

void aim_layer_occ_invalidate_rect(AimLayer *layer, AimRect doc_rect) {
    if (!layer || !layer->occ_tiles || layer->occ_cols <= 0 || layer->occ_rows <= 0) return;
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
