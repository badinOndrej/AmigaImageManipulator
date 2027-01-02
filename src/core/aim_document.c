#include "aim_document.h"
#include "aim_math.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static inline uint32_t div255_doc(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

/* ---------- Lossless RLE Compression for Fast RAM-Friendly Undo ---------- */
/* Byte-stream PackBits RLE: header byte b:
 *   b < 128  : copy (b + 1) literal items
 *   b >= 128 : repeat next 1 item (b - 126) times (run length 2..129)
 * Works on either 1-byte items (masks) or 4-byte items (RGBA pixels). */
static void rle_free(AimRleBuf *rle) {
    if (!rle) return;
    free(rle->data);
    rle->data = NULL;
    rle->comp_size = 0;
    rle->raw_size = 0;
}

static bool rle_compress(const uint8_t *src, size_t item_count, size_t item_sz, AimRleBuf *out) {
    if (!src || !out || item_count == 0) return false;
    size_t raw_bytes = item_count * item_sz;
    /* Worst-case PackBits size: raw + ceil(item_count / 128) + 8 */
    size_t cap = raw_bytes + (item_count / 128) + 16;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) return false;

    size_t i = 0, wp = 0;
    if (item_sz == 4U) {
        const uint32_t *s32 = (const uint32_t *)src;
        while (i < item_count) {
            uint32_t v = s32[i];
            size_t run = 1;
            while (i + run < item_count && run < 129 && s32[i + run] == v) run++;
            if (run >= 2) {
                buf[wp++] = (uint8_t)(126 + run);
                memcpy(buf + wp, &v, 4);
                wp += 4;
                i += run;
            } else {
                size_t lit_start = i;
                size_t lit = 1;
                i++;
                while (i < item_count && lit < 128) {
                    if (i + 1 < item_count && s32[i] == s32[i + 1]) break;
                    lit++;
                    i++;
                }
                buf[wp++] = (uint8_t)(lit - 1);
                memcpy(buf + wp, s32 + lit_start, lit * 4U);
                wp += lit * 4U;
            }
        }
    } else if (item_sz == 1U) {
        while (i < item_count) {
            uint8_t v = src[i];
            size_t run = 1;
            while (i + run < item_count && run < 129 && src[i + run] == v) run++;
            if (run >= 2) {
                buf[wp++] = (uint8_t)(126 + run);
                buf[wp++] = v;
                i += run;
            } else {
                size_t lit_start = i;
                size_t lit = 1;
                i++;
                while (i < item_count && lit < 128) {
                    if (i + 1 < item_count && src[i] == src[i + 1]) break;
                    lit++;
                    i++;
                }
                buf[wp++] = (uint8_t)(lit - 1);
                memcpy(buf + wp, src + lit_start, lit);
                wp += lit;
            }
        }
    } else {
        while (i < item_count) {
            size_t run = 1;
            while (i + run < item_count && run < 129 &&
                   memcmp(src + i * item_sz, src + (i + run) * item_sz, item_sz) == 0) {
                run++;
            }
            if (run >= 2) {
                buf[wp++] = (uint8_t)(126 + run);
                memcpy(buf + wp, src + i * item_sz, item_sz);
                wp += item_sz;
                i += run;
            } else {
                size_t lit_start = i;
                size_t lit = 1;
                i++;
                while (i < item_count && lit < 128) {
                    if (i + 1 < item_count &&
                        memcmp(src + i * item_sz, src + (i + 1) * item_sz, item_sz) == 0) {
                        break;
                    }
                    lit++;
                    i++;
                }
                buf[wp++] = (uint8_t)(lit - 1);
                memcpy(buf + wp, src + lit_start * item_sz, lit * item_sz);
                wp += lit * item_sz;
            }
        }
    }

    uint8_t *shrunk = (uint8_t *)realloc(buf, wp > 0 ? wp : 1);
    out->data = shrunk ? shrunk : buf;
    out->comp_size = wp;
    out->raw_size = raw_bytes;
    return true;
}

static bool rle_decompress(const AimRleBuf *rle, uint8_t *dst, size_t item_sz) {
    if (!rle || !rle->data || !dst || rle->raw_size == 0) return false;
    size_t rp = 0, wp = 0;
    while (rp < rle->comp_size && wp < rle->raw_size) {
        uint8_t hdr = rle->data[rp++];
        if (hdr < 128U) {
            size_t cnt = ((size_t)hdr + 1U) * item_sz;
            if (rp + cnt > rle->comp_size) cnt = rle->comp_size - rp;
            if (wp + cnt > rle->raw_size)  cnt = rle->raw_size - wp;
            memcpy(dst + wp, rle->data + rp, cnt);
            rp += cnt;
            wp += cnt;
        } else {
            size_t reps = (size_t)hdr - 126U;
            if (rp + item_sz > rle->comp_size) break;
            const uint8_t *item = rle->data + rp;
            rp += item_sz;
            for (size_t k = 0; k < reps && wp + item_sz <= rle->raw_size; k++) {
                memcpy(dst + wp, item, item_sz);
                wp += item_sz;
            }
        }
    }
    return wp == rle->raw_size;
}

static void comp_layer_free(AimCompressedLayer *cl) {
    if (!cl) return;
    rle_free(&cl->pixels_rle);
    rle_free(&cl->mask_rle);
    free(cl);
}

static AimCompressedLayer *comp_layer_capture(const AimLayer *src) {
    if (!src) return NULL;
    AimCompressedLayer *cl = (AimCompressedLayer *)calloc(1, sizeof(AimCompressedLayer));
    if (!cl) return NULL;
    memcpy(cl->name, src->name, sizeof(cl->name));
    cl->width = src->width; cl->height = src->height;
    cl->offset_x = src->offset_x; cl->offset_y = src->offset_y;
    cl->opacity = src->opacity;
    cl->blend_mode = src->blend_mode;
    cl->visible = src->visible;
    cl->locked = src->locked;
    cl->alpha_locked = src->alpha_locked;
    cl->has_mask = (src->mask != NULL);
    cl->mask_enabled = src->mask_enabled;
    cl->editing_mask = src->editing_mask;
    cl->is_text_layer = src->is_text_layer;
    memcpy(cl->text_string, src->text_string, sizeof(cl->text_string));
    memcpy(cl->text_font, src->text_font, sizeof(cl->text_font));
    cl->text_size  = src->text_size;
    cl->text_x     = src->text_x;
    cl->text_y     = src->text_y;
    cl->text_color = src->text_color;
    cl->text_align = src->text_align;
    cl->text_box_w          = src->text_box_w;
    cl->text_box_h          = src->text_box_h;
    cl->text_line_spacing   = src->text_line_spacing;
    cl->text_letter_spacing = src->text_letter_spacing;
    cl->text_style          = src->text_style;
    cl->text_outline_width  = src->text_outline_width;
    cl->text_outline_color  = src->text_outline_color;
    cl->is_group        = src->is_group;
    cl->group_collapsed = src->group_collapsed;
    cl->clipped         = src->clipped;
    cl->group_id        = src->group_id;
    cl->parent_group_id = src->parent_group_id;
    cl->adj_kind        = src->adj_kind;
    cl->adj_p0          = src->adj_p0;
    cl->adj_p1          = src->adj_p1;
    cl->adj_p2          = src->adj_p2;
    cl->style           = src->style;

    size_t cnt = (size_t)src->width * (size_t)src->height;
    if (!rle_compress((const uint8_t *)src->pixels, cnt, sizeof(AimPixel), &cl->pixels_rle)) {
        comp_layer_free(cl);
        return NULL;
    }
    if (src->mask) {
        if (!rle_compress(src->mask, cnt, 1, &cl->mask_rle)) {
            comp_layer_free(cl);
            return NULL;
        }
    }
    return cl;
}

static AimLayer *comp_layer_restore(const AimCompressedLayer *cl) {
    if (!cl) return NULL;
    AimLayer *l = aim_layer_create(cl->name, cl->width, cl->height, aim_rgba(0, 0, 0, 0));
    if (!l) return NULL;
    l->offset_x = cl->offset_x; l->offset_y = cl->offset_y;
    l->opacity = cl->opacity;
    l->blend_mode = cl->blend_mode;
    l->visible = cl->visible;
    l->locked = cl->locked;
    l->alpha_locked = cl->alpha_locked;
    l->is_text_layer = cl->is_text_layer;
    memcpy(l->text_string, cl->text_string, sizeof(l->text_string));
    memcpy(l->text_font, cl->text_font, sizeof(l->text_font));
    l->text_size  = cl->text_size;
    l->text_x     = cl->text_x;
    l->text_y     = cl->text_y;
    l->text_color = cl->text_color;
    l->text_align = cl->text_align;
    l->text_box_w          = cl->text_box_w;
    l->text_box_h          = cl->text_box_h;
    l->text_line_spacing   = cl->text_line_spacing > 0 ? cl->text_line_spacing : 120;
    l->text_letter_spacing = cl->text_letter_spacing;
    l->text_style          = cl->text_style;
    l->text_outline_width  = cl->text_outline_width > 0 ? cl->text_outline_width : 1;
    l->text_outline_color  = cl->text_outline_color;
    l->is_group        = cl->is_group;
    l->group_collapsed = cl->group_collapsed;
    l->clipped         = cl->clipped;
    l->group_id        = cl->group_id;
    l->parent_group_id = cl->parent_group_id;
    l->adj_kind        = cl->adj_kind;
    l->adj_p0          = cl->adj_p0;
    l->adj_p1          = cl->adj_p1;
    l->adj_p2          = cl->adj_p2;
    l->style           = cl->style;
    l->style_dirty     = aim_layer_has_style(l);
    if (!rle_decompress(&cl->pixels_rle, (uint8_t *)l->pixels, sizeof(AimPixel))) {
        aim_layer_destroy(l);
        return NULL;
    }
    if (cl->has_mask) {
        if (!aim_layer_add_mask(l, 255) || !rle_decompress(&cl->mask_rle, l->mask, 1)) {
            aim_layer_destroy(l);
            return NULL;
        }
        l->mask_enabled = cl->mask_enabled;
        l->editing_mask = cl->editing_mask;
    }
    return l;
}

static void snapshot_free(AimDocSnapshot *snap) {
    if (!snap) return;
    for (int32_t i = 0; i < snap->layer_count; i++) {
        comp_layer_free(snap->layers[i]);
    }
    free(snap);
}

static AimDocSnapshot *snapshot_capture(const AimDocument *doc) {
    if (!doc) return NULL;
    AimDocSnapshot *snap = (AimDocSnapshot *)calloc(1, sizeof(AimDocSnapshot));
    if (!snap) return NULL;
    snap->width = doc->width;
    snap->height = doc->height;
    snap->layer_count = doc->layer_count;
    snap->active_layer = doc->active_layer;
    for (int32_t i = 0; i < doc->layer_count; i++) {
        snap->layers[i] = comp_layer_capture(doc->layers[i]);
        if (!snap->layers[i]) {
            snapshot_free(snap);
            return NULL;
        }
    }
    return snap;
}

static uint32_t g_undo_swap_seq = 0;

static void make_swap_path(char *buf, size_t sz, const AimDocument *doc) {
    g_undo_swap_seq++;
    unsigned long tag = ((unsigned long)(uintptr_t)doc >> 4) & 0xFFFFUL;
#ifdef __AMIGA__
    snprintf(buf, sz, "T:AIM_u%04lx_%lu.tmp", tag, (unsigned long)g_undo_swap_seq);
#else
    snprintf(buf, sz, "/tmp/aim_u%04lx_%lu.tmp", tag, (unsigned long)g_undo_swap_seq);
#endif
}

static bool write_rle_fp(FILE *fp, const AimRleBuf *rle) {
    uint32_t csz = (uint32_t)rle->comp_size;
    uint32_t rsz = (uint32_t)rle->raw_size;
    if (fwrite(&csz, sizeof(csz), 1, fp) != 1 ||
        fwrite(&rsz, sizeof(rsz), 1, fp) != 1) return false;
    if (csz > 0 && (!rle->data || fwrite(rle->data, 1, csz, fp) != csz)) return false;
    return true;
}

static bool read_rle_fp(FILE *fp, AimRleBuf *rle) {
    uint32_t csz = 0, rsz = 0;
    if (fread(&csz, sizeof(csz), 1, fp) != 1 ||
        fread(&rsz, sizeof(rsz), 1, fp) != 1) return false;
    rle_free(rle);
    rle->comp_size = csz;
    rle->raw_size  = rsz;
    if (csz > 0) {
        rle->data = (uint8_t *)malloc(csz);
        if (!rle->data || fread(rle->data, 1, csz, fp) != csz) {
            rle_free(rle);
            return false;
        }
    }
    return true;
}

static bool write_snap_fp(FILE *fp, const AimDocSnapshot *s) {
    uint8_t present = (s != NULL) ? 1 : 0;
    if (fwrite(&present, 1, 1, fp) != 1) return false;
    if (!s) return true;
    int32_t hdr[4] = { s->width, s->height, s->layer_count, s->active_layer };
    if (fwrite(hdr, sizeof(int32_t), 4, fp) != 4) return false;
    for (int32_t i = 0; i < s->layer_count; i++) {
        const AimCompressedLayer *cl = s->layers[i];
        if (!cl) return false;
        if (fwrite(cl->name, 1, sizeof(cl->name), fp) != sizeof(cl->name)) return false;
        int32_t dims[4] = { cl->width, cl->height, cl->offset_x, cl->offset_y };
        if (fwrite(dims, sizeof(int32_t), 4, fp) != 4) return false;
        uint8_t meta[14] = {
            cl->opacity, (uint8_t)cl->blend_mode,
            cl->visible ? 1 : 0, cl->locked ? 1 : 0, cl->alpha_locked ? 1 : 0,
            cl->has_mask ? 1 : 0, cl->mask_enabled ? 1 : 0, cl->editing_mask ? 1 : 0,
            cl->is_text_layer ? 1 : 0, (uint8_t)cl->text_align,
            cl->is_group ? 1 : 0, cl->group_collapsed ? 1 : 0, cl->clipped ? 1 : 0,
            (uint8_t)cl->adj_kind
        };
        if (fwrite(meta, 1, 14, fp) != 14) return false;
        uint16_t gids[2] = { cl->group_id, cl->parent_group_id };
        int32_t adjp[3] = { cl->adj_p0, cl->adj_p1, cl->adj_p2 };
        if (fwrite(gids, sizeof(uint16_t), 2, fp) != 2) return false;
        if (fwrite(adjp, sizeof(int32_t), 3, fp) != 3) return false;
        if (fwrite(&cl->style, sizeof(AimLayerStyle), 1, fp) != 1) return false;
        if (cl->is_text_layer) {
            int32_t tdims[7] = {
                cl->text_size, cl->text_x, cl->text_y,
                cl->text_box_w, cl->text_box_h,
                cl->text_line_spacing, cl->text_letter_spacing
            };
            uint8_t tstyle[2] = { cl->text_style, cl->text_outline_width };
            if (fwrite(tdims, sizeof(int32_t), 7, fp) != 7) return false;
            if (fwrite(tstyle, 1, 2, fp) != 2) return false;
            if (fwrite(&cl->text_color, sizeof(AimPixel), 1, fp) != 1) return false;
            if (fwrite(&cl->text_outline_color, sizeof(AimPixel), 1, fp) != 1) return false;
            if (fwrite(cl->text_font, 1, sizeof(cl->text_font), fp) != sizeof(cl->text_font)) return false;
            if (fwrite(cl->text_string, 1, sizeof(cl->text_string), fp) != sizeof(cl->text_string)) return false;
        }
        if (!write_rle_fp(fp, &cl->pixels_rle)) return false;
        if (cl->has_mask && !write_rle_fp(fp, &cl->mask_rle)) return false;
    }
    return true;
}

static bool read_snap_fp(FILE *fp, AimDocSnapshot **out_s) {
    uint8_t present = 0;
    if (fread(&present, 1, 1, fp) != 1) return false;
    *out_s = NULL;
    if (!present) return true;
    int32_t hdr[4];
    if (fread(hdr, sizeof(int32_t), 4, fp) != 4) return false;
    if (hdr[2] < 0 || hdr[2] > AIM_MAX_LAYERS) return false;
    AimDocSnapshot *s = (AimDocSnapshot *)calloc(1, sizeof(AimDocSnapshot));
    if (!s) return false;
    s->width = hdr[0]; s->height = hdr[1]; s->layer_count = hdr[2]; s->active_layer = hdr[3];
    for (int32_t i = 0; i < s->layer_count; i++) {
        AimCompressedLayer *cl = (AimCompressedLayer *)calloc(1, sizeof(AimCompressedLayer));
        if (!cl) { snapshot_free(s); return false; }
        s->layers[i] = cl;
        if (fread(cl->name, 1, sizeof(cl->name), fp) != sizeof(cl->name)) { snapshot_free(s); return false; }
        int32_t dims[4];
        if (fread(dims, sizeof(int32_t), 4, fp) != 4) { snapshot_free(s); return false; }
        cl->width = dims[0]; cl->height = dims[1]; cl->offset_x = dims[2]; cl->offset_y = dims[3];
        uint8_t meta[14];
        if (fread(meta, 1, 14, fp) != 14) { snapshot_free(s); return false; }
        cl->opacity = meta[0]; cl->blend_mode = (AimBlendMode)meta[1];
        cl->visible = meta[2] != 0; cl->locked = meta[3] != 0; cl->alpha_locked = meta[4] != 0;
        cl->has_mask = meta[5] != 0; cl->mask_enabled = meta[6] != 0; cl->editing_mask = meta[7] != 0;
        cl->is_text_layer = meta[8] != 0;
        cl->text_align = (AimTextAlign)(meta[9] < AIM_TEXT_ALIGN_COUNT ? meta[9] : 0);
        cl->is_group = meta[10] != 0; cl->group_collapsed = meta[11] != 0; cl->clipped = meta[12] != 0;
        cl->adj_kind = (AimAdjKind)(meta[13] < AIM_ADJ_COUNT ? meta[13] : 0);
        uint16_t gids[2];
        int32_t adjp[3];
        if (fread(gids, sizeof(uint16_t), 2, fp) != 2) { snapshot_free(s); return false; }
        if (fread(adjp, sizeof(int32_t), 3, fp) != 3) { snapshot_free(s); return false; }
        if (fread(&cl->style, sizeof(AimLayerStyle), 1, fp) != 1) { snapshot_free(s); return false; }
        cl->group_id = gids[0]; cl->parent_group_id = gids[1];
        cl->adj_p0 = adjp[0]; cl->adj_p1 = adjp[1]; cl->adj_p2 = adjp[2];
        if (cl->is_text_layer) {
            int32_t tdims[7];
            uint8_t tstyle[2];
            if (fread(tdims, sizeof(int32_t), 7, fp) != 7) { snapshot_free(s); return false; }
            if (fread(tstyle, 1, 2, fp) != 2) { snapshot_free(s); return false; }
            cl->text_size           = tdims[0];
            cl->text_x              = tdims[1];
            cl->text_y              = tdims[2];
            cl->text_box_w          = tdims[3];
            cl->text_box_h          = tdims[4];
            cl->text_line_spacing   = tdims[5];
            cl->text_letter_spacing = tdims[6];
            cl->text_style          = tstyle[0];
            cl->text_outline_width  = tstyle[1];
            if (fread(&cl->text_color, sizeof(AimPixel), 1, fp) != 1) { snapshot_free(s); return false; }
            if (fread(&cl->text_outline_color, sizeof(AimPixel), 1, fp) != 1) { snapshot_free(s); return false; }
            if (fread(cl->text_font, 1, sizeof(cl->text_font), fp) != sizeof(cl->text_font)) { snapshot_free(s); return false; }
            if (fread(cl->text_string, 1, sizeof(cl->text_string), fp) != sizeof(cl->text_string)) { snapshot_free(s); return false; }
        }
        if (!read_rle_fp(fp, &cl->pixels_rle)) { snapshot_free(s); return false; }
        if (cl->has_mask && !read_rle_fp(fp, &cl->mask_rle)) { snapshot_free(s); return false; }
    }
    *out_s = s;
    return true;
}

static size_t snap_bytes_internal(const AimDocSnapshot *s, bool raw) {
    if (!s) return 0;
    size_t sum = 0;
    for (int32_t i = 0; i < s->layer_count; i++) {
        if (!s->layers[i]) continue;
        sum += raw ? s->layers[i]->pixels_rle.raw_size : s->layers[i]->pixels_rle.comp_size;
        sum += raw ? s->layers[i]->mask_rle.raw_size   : s->layers[i]->mask_rle.comp_size;
    }
    return sum;
}

static size_t undo_entry_ram_bytes(const AimUndoEntry *e) {
    if (!e || e->swapped) return 0;
    return e->before_rle.comp_size + e->after_rle.comp_size +
           snap_bytes_internal(e->before_snap, false) + snap_bytes_internal(e->after_snap, false);
}

static bool undo_entry_swap_out(AimDocument *doc, AimUndoEntry *e) {
    if (!e || e->swapped || e->pending_raw) return false;
    if (e->kind != AIM_UNDO_PIXEL_REGION && e->kind != AIM_UNDO_MASK_REGION &&
        e->kind != AIM_UNDO_DOC_SNAPSHOT) return false;
    size_t mem = undo_entry_ram_bytes(e);
    if (mem == 0) return false;

    char path[64];
    make_swap_path(path, sizeof(path), doc);
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;

    bool ok = false;
    if (e->kind == AIM_UNDO_PIXEL_REGION || e->kind == AIM_UNDO_MASK_REGION) {
        ok = write_rle_fp(fp, &e->before_rle) && write_rle_fp(fp, &e->after_rle);
    } else if (e->kind == AIM_UNDO_DOC_SNAPSHOT) {
        ok = write_snap_fp(fp, e->before_snap) && write_snap_fp(fp, e->after_snap);
    }
    if (fclose(fp) != 0) ok = false;
    if (!ok) {
        remove(path);
        return false;
    }

    rle_free(&e->before_rle);
    rle_free(&e->after_rle);
    snapshot_free(e->before_snap); e->before_snap = NULL;
    snapshot_free(e->after_snap);  e->after_snap  = NULL;
    e->swapped = true;
    e->swap_bytes = mem;
    snprintf(e->swap_path, sizeof(e->swap_path), "%s", path);
    return true;
}

static bool undo_entry_swap_in(AimUndoEntry *e) {
    if (!e || !e->swapped) return true;
    if (!e->swap_path[0]) return false;
    FILE *fp = fopen(e->swap_path, "rb");
    if (!fp) return false;

    bool ok = false;
    if (e->kind == AIM_UNDO_PIXEL_REGION || e->kind == AIM_UNDO_MASK_REGION) {
        ok = read_rle_fp(fp, &e->before_rle) && read_rle_fp(fp, &e->after_rle);
    } else if (e->kind == AIM_UNDO_DOC_SNAPSHOT) {
        ok = read_snap_fp(fp, &e->before_snap) && read_snap_fp(fp, &e->after_snap);
    }
    fclose(fp);
    if (!ok) {
        rle_free(&e->before_rle);
        rle_free(&e->after_rle);
        snapshot_free(e->before_snap); e->before_snap = NULL;
        snapshot_free(e->after_snap);  e->after_snap  = NULL;
        return false;
    }
    remove(e->swap_path);
    e->swap_path[0] = '\0';
    e->swapped = false;
    e->swap_bytes = 0;
    return true;
}

static void doc_free_caches(AimDocument *doc) {
    if (!doc) return;
    free(doc->below_cache);      doc->below_cache = NULL;
    free(doc->below_tile_valid); doc->below_tile_valid = NULL;
    free(doc->above_cache);      doc->above_cache = NULL;
    free(doc->above_tile_state); doc->above_tile_state = NULL;
    doc->cache_active_layer = -1;
    doc->cache_layer_count  = -1;
    doc->cache_w = doc->cache_h = 0;
    doc->below_sig = doc->above_sig = 0;
    doc->above_can_cache = false;
}

static bool doc_realloc_buffers(AimDocument *doc, int32_t new_w, int32_t new_h) {
    size_t count = (size_t)new_w * (size_t)new_h;
    int32_t tcols = (new_w + AIM_TILE_SIZE - 1) >> AIM_TILE_SHIFT;
    int32_t trows = (new_h + AIM_TILE_SIZE - 1) >> AIM_TILE_SHIFT;
    size_t tcnt = (size_t)tcols * (size_t)trows;

    AimPixel *comp = (AimPixel *)calloc(count, sizeof(AimPixel));
    AimPixel *disp = (AimPixel *)calloc(count, sizeof(AimPixel));
    uint8_t  *sm   = (uint8_t *)calloc(count, 1);
    uint8_t  *td   = (uint8_t *)calloc(tcnt > 0 ? tcnt : 1, 1);
    if (!comp || !disp || !sm || !td) {
        free(comp); free(disp); free(sm); free(td);
        return false;
    }
    doc_free_caches(doc);
    free(doc->composite);
    free(doc->display);
    free(doc->native_display);
    doc->native_display = NULL;
    free(doc->sel_mask);
    free(doc->tile_dirty);
    doc->composite  = comp;
    doc->display    = disp;
    doc->sel_mask   = sm;
    doc->tile_dirty = td;
    doc->tile_cols  = tcols;
    doc->tile_rows  = trows;
    doc->width  = new_w;
    doc->height = new_h;
    if (doc->native_fmt != AIM_PIXFMT_NONE && doc->native_fmt != AIM_PIXFMT_RGBA32) {
        int32_t bpp = aim_native_pixfmt_bpp(doc->native_fmt);
        if (bpp > 0) {
            doc->native_bpp     = bpp;
            doc->native_stride  = new_w * bpp;
            doc->native_display = (uint8_t *)calloc(count, (size_t)bpp);
        }
    }
    doc->has_selection = false;
    doc->selection = aim_rect_make(0, 0, 0, 0);
    return true;
}

static bool snapshot_restore(AimDocument *doc, const AimDocSnapshot *snap) {
    if (!doc || !snap) return false;
    if (doc->width != snap->width || doc->height != snap->height) {
        if (!doc_realloc_buffers(doc, snap->width, snap->height)) return false;
    }
    AimLayer *new_layers[AIM_MAX_LAYERS];
    memset(new_layers, 0, sizeof(new_layers));
    for (int32_t i = 0; i < snap->layer_count; i++) {
        new_layers[i] = comp_layer_restore(snap->layers[i]);
        if (!new_layers[i]) {
            for (int32_t j = 0; j < i; j++) aim_layer_destroy(new_layers[j]);
            return false;
        }
    }
    for (int32_t i = 0; i < doc->layer_count; i++) {
        aim_layer_destroy(doc->layers[i]);
        doc->layers[i] = NULL;
    }
    for (int32_t i = 0; i < snap->layer_count; i++) {
        doc->layers[i] = new_layers[i];
    }
    doc->layer_count = snap->layer_count;
    doc->active_layer = snap->active_layer;
    aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);
    return true;
}

static void undo_free_lazy_tiles(AimUndoEntry *e) {
    if (!e || !e->lazy_tiles) return;
    size_t n = (size_t)e->lazy_cols * (size_t)e->lazy_rows;
    for (size_t i = 0; i < n; i++) {
        free(e->lazy_tiles[i]);
    }
    free(e->lazy_tiles);
    e->lazy_tiles = NULL;
    e->lazy_cols = 0;
    e->lazy_rows = 0;
}

static void undo_entry_free(AimUndoEntry *e) {
    if (!e) return;
    if (e->swap_path[0]) {
        remove(e->swap_path);
    }
    rle_free(&e->before_rle);
    rle_free(&e->after_rle);
    free(e->pending_raw);
    undo_free_lazy_tiles(e);
    snapshot_free(e->before_snap);
    snapshot_free(e->after_snap);
    memset(e, 0, sizeof(*e));
}

static void enforce_undo_budget(AimDocument *doc) {
    if (!doc || doc->undo_mem_limit == 0) return;

    /* 1. If disk swap is enabled, spill oldest in-RAM entries (keep newest undo step hot) */
    if (doc->undo_disk_swap) {
        for (int32_t i = 0; i < doc->undo_count &&
                            aim_doc_undo_memory_bytes(doc) > doc->undo_mem_limit; i++) {
            if (i == doc->undo_pos - 1) continue; /* Keep most recent step in RAM */
            if (!doc->undo_stack[i].swapped) {
                undo_entry_swap_out(doc, &doc->undo_stack[i]);
            }
        }
    }

    /* 2. If still over budget, evict oldest IN-RAM entries (never evict disk-swapped
     *    entries since they use 0 RAM, and always preserve the newest undo step) */
    while (aim_doc_undo_memory_bytes(doc) > doc->undo_mem_limit) {
        int32_t evict_idx = -1;
        for (int32_t i = 0; i < doc->undo_count; i++) {
            if (i == doc->undo_pos - 1) continue;
            if (undo_entry_ram_bytes(&doc->undo_stack[i]) > 0) {
                evict_idx = i;
                break;
            }
        }
        if (evict_idx < 0) break; /* Only newest step (or disk-swapped steps) remain */
        undo_entry_free(&doc->undo_stack[evict_idx]);
        for (int32_t i = evict_idx; i < doc->undo_count - 1; i++) {
            doc->undo_stack[i] = doc->undo_stack[i + 1];
        }
        memset(&doc->undo_stack[doc->undo_count - 1], 0, sizeof(AimUndoEntry));
        doc->undo_count--;
        if (evict_idx < doc->undo_pos) doc->undo_pos--;
    }
}

static AimUndoEntry *undo_prepare_slot(AimDocument *doc) {
    /* Truncate any redo entries ahead of undo_pos */
    for (int32_t i = doc->undo_pos; i < doc->undo_count; i++) {
        undo_entry_free(&doc->undo_stack[i]);
    }
    doc->undo_count = doc->undo_pos;

    /* Drop oldest if full */
    if (doc->undo_count >= AIM_MAX_UNDO) {
        undo_entry_free(&doc->undo_stack[0]);
        for (int32_t i = 0; i < AIM_MAX_UNDO - 1; i++) {
            doc->undo_stack[i] = doc->undo_stack[i + 1];
        }
        memset(&doc->undo_stack[AIM_MAX_UNDO - 1], 0, sizeof(AimUndoEntry));
        doc->undo_count = AIM_MAX_UNDO - 1;
        doc->undo_pos = doc->undo_count;
    }
    return &doc->undo_stack[doc->undo_pos];
}

static AimPixel *snapshot_layer_rect(const AimLayer *layer, AimRect doc_rect) {
    if (!layer || aim_rect_empty(doc_rect)) return NULL;
    size_t count = (size_t)doc_rect.w * (size_t)doc_rect.h;
    AimPixel *buf = (AimPixel *)calloc(count, sizeof(AimPixel));
    if (!buf) return NULL;
    AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
    AimRect isect = aim_rect_intersect(doc_rect, lrect);
    if (!aim_rect_empty(isect)) {
        for (int32_t y = isect.y; y < isect.y + isect.h; y++) {
            const AimPixel *s = layer->pixels + (size_t)(y - layer->offset_y) * (size_t)layer->width
                              + (size_t)(isect.x - layer->offset_x);
            AimPixel *d = buf + (size_t)(y - doc_rect.y) * (size_t)doc_rect.w
                        + (size_t)(isect.x - doc_rect.x);
            memcpy(d, s, (size_t)isect.w * sizeof(AimPixel));
        }
    }
    return buf;
}

static void restore_layer_rect(AimLayer *layer, AimRect doc_rect, const AimPixel *buf) {
    if (!layer || !buf || aim_rect_empty(doc_rect)) return;
    AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
    AimRect isect = aim_rect_intersect(doc_rect, lrect);
    if (!aim_rect_empty(isect)) {
        for (int32_t y = isect.y; y < isect.y + isect.h; y++) {
            AimPixel *d = layer->pixels + (size_t)(y - layer->offset_y) * (size_t)layer->width
                        + (size_t)(isect.x - layer->offset_x);
            const AimPixel *s = buf + (size_t)(y - doc_rect.y) * (size_t)doc_rect.w
                              + (size_t)(isect.x - doc_rect.x);
            memcpy(d, s, (size_t)isect.w * sizeof(AimPixel));
        }
    }
}

static uint8_t *snapshot_mask_rect(const AimLayer *layer, AimRect doc_rect) {
    if (!layer || !layer->mask || aim_rect_empty(doc_rect)) return NULL;
    size_t count = (size_t)doc_rect.w * (size_t)doc_rect.h;
    uint8_t *buf = (uint8_t *)calloc(count, 1);
    if (!buf) return NULL;
    AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
    AimRect isect = aim_rect_intersect(doc_rect, lrect);
    if (!aim_rect_empty(isect)) {
        for (int32_t y = isect.y; y < isect.y + isect.h; y++) {
            const uint8_t *s = layer->mask + (size_t)(y - layer->offset_y) * (size_t)layer->width
                             + (size_t)(isect.x - layer->offset_x);
            uint8_t *d = buf + (size_t)(y - doc_rect.y) * (size_t)doc_rect.w
                       + (size_t)(isect.x - doc_rect.x);
            memcpy(d, s, (size_t)isect.w);
        }
    }
    return buf;
}

static void restore_mask_rect(AimLayer *layer, AimRect doc_rect, const uint8_t *buf) {
    if (!layer || !layer->mask || !buf || aim_rect_empty(doc_rect)) return;
    AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
    AimRect isect = aim_rect_intersect(doc_rect, lrect);
    if (!aim_rect_empty(isect)) {
        for (int32_t y = isect.y; y < isect.y + isect.h; y++) {
            uint8_t *d = layer->mask + (size_t)(y - layer->offset_y) * (size_t)layer->width
                       + (size_t)(isect.x - layer->offset_x);
            const uint8_t *s = buf + (size_t)(y - doc_rect.y) * (size_t)doc_rect.w
                             + (size_t)(isect.x - doc_rect.x);
            memcpy(d, s, (size_t)isect.w);
        }
    }
}

/* Recompute tight bounding box of doc->sel_mask */
static void sel_recompute_bounds(AimDocument *doc) {
    int32_t min_x = doc->width, min_y = doc->height, max_x = -1, max_y = -1;
    for (int32_t y = 0; y < doc->height; y++) {
        const uint8_t *row = doc->sel_mask + (size_t)y * (size_t)doc->width;
        for (int32_t x = 0; x < doc->width; x++) {
            if (row[x] > 0) {
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
                if (y < min_y) min_y = y;
                if (y > max_y) max_y = y;
            }
        }
    }
    if (max_x < min_x || max_y < min_y) {
        doc->has_selection = false;
        doc->selection = aim_rect_make(0, 0, 0, 0);
    } else {
        doc->has_selection = true;
        doc->selection = aim_rect_make(min_x, min_y, max_x - min_x + 1, max_y - min_y + 1);
    }
}

AimDocument *aim_doc_create(int32_t width, int32_t height, bool white_background) {
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) return NULL;
    AimDocument *doc = (AimDocument *)calloc(1, sizeof(AimDocument));
    if (!doc) return NULL;

    snprintf(doc->filename, sizeof(doc->filename), "Untitled.aim");
    doc->show_checkerboard = true;
    doc->backdrop_color = aim_rgba(48, 48, 56, 255);
    doc->cache_active_layer = -1;
    doc->cache_layer_count = -1;
    doc->undo_mem_limit = 8U * 1024U * 1024U; /* 8 MB default Fast RAM undo budget */
    doc->undo_disk_swap = false;
    doc->next_group_id = 1;

    if (!doc_realloc_buffers(doc, width, height)) {
        aim_doc_destroy(doc);
        return NULL;
    }

    AimPixel bg = white_background ? aim_rgba(255, 255, 255, 255) : aim_rgba(0, 0, 0, 0);
    AimLayer *base = aim_layer_create(white_background ? "Background" : "Layer 1", width, height, bg);
    if (!base) {
        aim_doc_destroy(doc);
        return NULL;
    }
    doc->layers[0] = base;
    doc->layer_count = 1;
    doc->active_layer = 0;

    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    doc->modified = false;
    return doc;
}

void aim_doc_destroy(AimDocument *doc) {
    if (!doc) return;
    aim_doc_undo_clear(doc);
    doc_free_caches(doc);
    for (int32_t i = 0; i < doc->layer_count; i++) {
        aim_layer_destroy(doc->layers[i]);
    }
    free(doc->composite);
    free(doc->display);
    free(doc->native_display);
    free(doc->sel_mask);
    free(doc->tile_dirty);
    free(doc);
}

int32_t aim_doc_add_layer(AimDocument *doc, const char *name, AimPixel fill) {
    if (!doc || doc->layer_count >= AIM_MAX_LAYERS) return -1;
    char auto_name[AIM_LAYER_NAME_LEN];
    if (!name || !name[0]) {
        snprintf(auto_name, sizeof(auto_name), "Layer %d", (int)(doc->layer_count + 1));
        name = auto_name;
    }
    AimLayer *layer = aim_layer_create(name, doc->width, doc->height, fill);
    if (!layer) return -1;

    int32_t insert_at = doc->layer_count == 0 ? 0 : (doc->active_layer + 1);
    if (insert_at > doc->layer_count) insert_at = doc->layer_count;
    return aim_doc_insert_layer(doc, insert_at, layer);
}

static int32_t find_group_header_index(const AimDocument *doc, uint16_t gid) {
    if (!doc || gid == 0U) return -1;
    for (int32_t i = 0; i < doc->layer_count; i++) {
        if (doc->layers[i] && doc->layers[i]->is_group && doc->layers[i]->group_id == gid) {
            return i;
        }
    }
    return -1;
}

int32_t aim_doc_insert_layer(AimDocument *doc, int32_t index, AimLayer *layer) {
    if (!doc || !layer || doc->layer_count >= AIM_MAX_LAYERS) return -1;
    if (index < 0) index = 0;
    if (index > doc->layer_count) index = doc->layer_count;

    /* Keep group blocks contiguous and consistent:
     * - Inserting a non-group layer inside an existing group block (between a child
     *   of group G and G's header) automatically makes it a member of group G.
     * - Inserting a new group header while inside an existing group block places it
     *   cleanly ABOVE that group's header instead of splitting the group. */
    if (index > 0 && index < doc->layer_count) {
        const AimLayer *below = doc->layers[index - 1];
        const AimLayer *above = doc->layers[index];
        uint16_t enclose_gid = 0U;
        if (below && !below->is_group && below->parent_group_id != 0U) {
            uint16_t bgid = below->parent_group_id;
            if (above && ((above->is_group && above->group_id == bgid) ||
                          (!above->is_group && above->parent_group_id == bgid))) {
                enclose_gid = bgid;
            }
        }
        if (enclose_gid != 0U) {
            if (layer->is_group) {
                int32_t gidx = find_group_header_index(doc, enclose_gid);
                if (gidx >= 0) index = gidx + 1;
            } else if (layer->parent_group_id == 0U) {
                layer->parent_group_id = enclose_gid;
            }
        }
    }

    bool rec = doc->layer_count > 0 && aim_doc_undo_begin_snapshot(doc, "Add Layer");

    for (int32_t i = doc->layer_count; i > index; i--) {
        doc->layers[i] = doc->layers[i - 1];
    }
    doc->layers[index] = layer;
    doc->layer_count++;
    doc->active_layer = index;
    doc->modified = true;
    aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);

    if (rec) aim_doc_undo_commit(doc);
    return index;
}

int32_t aim_doc_duplicate_layer(AimDocument *doc, int32_t index) {
    if (!doc || index < 0 || index >= doc->layer_count) return -1;
    if (doc->layer_count >= AIM_MAX_LAYERS) return -1;
    char new_name[AIM_LAYER_NAME_LEN];
    snprintf(new_name, sizeof(new_name), "%.38s copy", doc->layers[index]->name);
    AimLayer *dup = aim_layer_clone(doc->layers[index], new_name);
    if (!dup) return -1;
    return aim_doc_insert_layer(doc, index + 1, dup);
}

bool aim_doc_delete_layer(AimDocument *doc, int32_t index) {
    if (!doc || doc->layer_count <= 1) return false;
    if (index < 0 || index >= doc->layer_count) return false;

    bool rec = aim_doc_undo_begin_snapshot(doc, "Delete Layer");
    aim_layer_destroy(doc->layers[index]);
    for (int32_t i = index; i < doc->layer_count - 1; i++) {
        doc->layers[i] = doc->layers[i + 1];
    }
    doc->layers[doc->layer_count - 1] = NULL;
    doc->layer_count--;

    if (doc->active_layer >= doc->layer_count) {
        doc->active_layer = doc->layer_count - 1;
    }
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_doc_move_layer(AimDocument *doc, int32_t from_index, int32_t to_index) {
    if (!doc) return false;
    if (from_index < 0 || from_index >= doc->layer_count) return false;
    if (to_index < 0 || to_index >= doc->layer_count) return false;
    if (from_index == to_index) return true;

    bool rec = aim_doc_undo_begin_snapshot(doc, "Reorder Layer");
    AimLayer *moving = doc->layers[from_index];
    AimLayer *target = doc->layers[to_index];

    if (moving->is_group) {
        /* Move the group header together with all of its child layers as one contiguous block */
        uint16_t gid = moving->group_id;
        AimLayer *grp_block[AIM_MAX_LAYERS];
        AimLayer *others[AIM_MAX_LAYERS];
        int32_t gcnt = 0, ocnt = 0;
        int32_t insert_other = 0;
        for (int32_t i = 0; i < doc->layer_count; i++) {
            AimLayer *l = doc->layers[i];
            if (l->is_group && l->group_id == gid) continue;
            if (!l->is_group && l->parent_group_id == gid) {
                grp_block[gcnt++] = l;
            } else {
                if (i < to_index) insert_other++;
                else if (i == to_index && to_index > from_index) insert_other++;
                others[ocnt++] = l;
            }
        }
        grp_block[gcnt++] = moving; /* Header always sits at the top of its block */
        /* Do not split another group's contiguous block */
        if (insert_other > 0 && insert_other < ocnt) {
            uint16_t bgid = others[insert_other - 1]->parent_group_id;
            if (bgid != 0U &&
                ((others[insert_other]->is_group && others[insert_other]->group_id == bgid) ||
                 others[insert_other]->parent_group_id == bgid)) {
                while (insert_other < ocnt &&
                       !(others[insert_other]->is_group && others[insert_other]->group_id == bgid)) {
                    insert_other++;
                }
                if (insert_other < ocnt) insert_other++;
            }
        }
        int32_t out = 0;
        for (int32_t i = 0; i < insert_other; i++) doc->layers[out++] = others[i];
        for (int32_t i = 0; i < gcnt; i++) doc->layers[out++] = grp_block[i];
        int32_t new_hdr_idx = out - 1;
        for (int32_t i = insert_other; i < ocnt; i++) doc->layers[out++] = others[i];
        doc->active_layer = new_hdr_idx;
    } else {
        /* Update group membership automatically when dragging into/out of a group */
        uint16_t new_gid = moving->parent_group_id;
        if (target->is_group) {
            if (from_index > to_index) {
                /* Dragged down from above onto a group header -> place inside top of group */
                new_gid = target->group_id;
            } else {
                /* Dragged up from below past/onto group header -> place above group (ungrouped) */
                new_gid = 0U;
            }
        } else {
            new_gid = target->parent_group_id;
        }

        if (from_index < to_index) {
            for (int32_t i = from_index; i < to_index; i++) {
                doc->layers[i] = doc->layers[i + 1];
            }
        } else {
            for (int32_t i = from_index; i > to_index; i--) {
                doc->layers[i] = doc->layers[i - 1];
            }
        }
        moving->parent_group_id = new_gid;
        doc->layers[to_index] = moving;
        doc->active_layer = to_index;
    }

    doc->modified = true;
    aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_doc_merge_down(AimDocument *doc, int32_t index) {
    if (!doc || index <= 0 || index >= doc->layer_count) return false;
    bool rec = aim_doc_undo_begin_snapshot(doc, "Merge Down");

    AimLayer *top = doc->layers[index];
    AimLayer *bot = doc->layers[index - 1];
    const AimMathOps *ops = aim_math_get();

    if (top->visible && top->opacity > 0) {
        int32_t bx0 = bot->offset_x, by0 = bot->offset_y;
        int32_t bx1 = bx0 + bot->width, by1 = by0 + bot->height;
        int32_t tx0 = top->offset_x, ty0 = top->offset_y;
        int32_t tx1 = tx0 + top->width, ty1 = ty0 + top->height;

        int32_t x0 = bx0 > tx0 ? bx0 : tx0;
        int32_t y0 = by0 > ty0 ? by0 : ty0;
        int32_t x1 = bx1 < tx1 ? bx1 : tx1;
        int32_t y1 = by1 < ty1 ? by1 : ty1;

        if (x1 > x0 && y1 > y0) {
            int32_t span = x1 - x0;
            bool use_mask = top->mask && top->mask_enabled;
            for (int32_t y = y0; y < y1; y++) {
                AimPixel *dst_row = bot->pixels + (size_t)(y - by0) * (size_t)bot->width + (size_t)(x0 - bx0);
                const AimPixel *src_row = top->pixels + (size_t)(y - ty0) * (size_t)top->width + (size_t)(x0 - tx0);
                const uint8_t *m_row = use_mask
                    ? (top->mask + (size_t)(y - ty0) * (size_t)top->width + (size_t)(x0 - tx0))
                    : NULL;
                ops->blend_row(dst_row, src_row, m_row, span, top->blend_mode, top->opacity);
            }
        }
    }

    /* Remove merged top layer directly (already covered by snapshot) */
    aim_layer_destroy(doc->layers[index]);
    for (int32_t i = index; i < doc->layer_count - 1; i++) {
        doc->layers[i] = doc->layers[i + 1];
    }
    doc->layers[doc->layer_count - 1] = NULL;
    doc->layer_count--;
    doc->active_layer = index - 1;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_doc_flatten(AimDocument *doc) {
    if (!doc || doc->layer_count <= 0) return false;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    AimLayer *flat = aim_layer_create("Flattened", doc->width, doc->height, aim_rgba(0, 0, 0, 0));
    if (!flat) return false;
    memcpy(flat->pixels, doc->composite,
           (size_t)doc->width * (size_t)doc->height * sizeof(AimPixel));

    bool rec = aim_doc_undo_begin_snapshot(doc, "Flatten Image");
    for (int32_t i = 0; i < doc->layer_count; i++) {
        aim_layer_destroy(doc->layers[i]);
        doc->layers[i] = NULL;
    }
    doc->layers[0] = flat;
    doc->layer_count = 1;
    doc->active_layer = 0;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

AimLayer *aim_doc_active_layer(AimDocument *doc) {
    if (!doc || doc->active_layer < 0 || doc->active_layer >= doc->layer_count) return NULL;
    return doc->layers[doc->active_layer];
}

void aim_doc_rename_layer(AimDocument *doc, int32_t index, const char *new_name) {
    if (!doc || !new_name || !new_name[0] || index < 0 || index >= doc->layer_count) return;
    if (strcmp(doc->layers[index]->name, new_name) == 0) return;
    bool rec = aim_doc_undo_begin_snapshot(doc, "Rename Layer");
    snprintf(doc->layers[index]->name, sizeof(doc->layers[index]->name), "%s", new_name);
    doc->modified = true;
    if (rec) aim_doc_undo_commit(doc);
}

static void doc_mark_dirty_only(AimDocument *doc, AimRect rect);
static void doc_mark_all_dirty_only(AimDocument *doc);

void aim_doc_set_layer_visible(AimDocument *doc, int32_t index, bool visible) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    if (doc->layers[index]->visible == visible) return;
    doc->layers[index]->visible = visible;
    doc->modified = true;
    doc_mark_all_dirty_only(doc);
}

void aim_doc_set_layer_opacity(AimDocument *doc, int32_t index, uint8_t opacity) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    if (doc->layers[index]->opacity == opacity) return;
    doc->layers[index]->opacity = opacity;
    doc->modified = true;
    doc_mark_all_dirty_only(doc);
}

void aim_doc_set_layer_blend(AimDocument *doc, int32_t index, AimBlendMode mode) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    if ((int)mode < 0 || mode >= AIM_BLEND_COUNT) return;
    if (doc->layers[index]->blend_mode == mode) return;
    doc->layers[index]->blend_mode = mode;
    doc->modified = true;
    doc_mark_all_dirty_only(doc);
}

void aim_doc_set_layer_offset_tight(AimDocument *doc, int32_t index, int32_t ox, int32_t oy, AimRect local_bbox) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    AimLayer *l = doc->layers[index];
    if (l->locked) return;
    if (l->offset_x == ox && l->offset_y == oy) return;
    int32_t pl = 0, pt = 0, pr = 0, pb = 0;
    if (aim_layer_has_style(l)) {
        aim_layer_style_padding(l, &pl, &pt, &pr, &pb);
    }
    AimRect old_r = aim_rect_make(l->offset_x + local_bbox.x - pl, l->offset_y + local_bbox.y - pt,
                                  local_bbox.w + pl + pr, local_bbox.h + pt + pb);
    l->offset_x = ox;
    l->offset_y = oy;
    AimRect new_r = aim_rect_make(l->offset_x + local_bbox.x - pl, l->offset_y + local_bbox.y - pt,
                                  local_bbox.w + pl + pr, local_bbox.h + pt + pb);
    doc->modified = true;
    if (!aim_rect_empty(old_r)) doc_mark_dirty_only(doc, old_r);
    if (!aim_rect_empty(new_r)) doc_mark_dirty_only(doc, new_r);
}

void aim_doc_set_layer_offset(AimDocument *doc, int32_t index, int32_t ox, int32_t oy) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    AimLayer *l = doc->layers[index];
    aim_doc_set_layer_offset_tight(doc, index, ox, oy, aim_rect_make(0, 0, l->width, l->height));
}

void aim_doc_set_layer_locked(AimDocument *doc, int32_t index, bool locked) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    doc->layers[index]->locked = locked;
}

void aim_doc_set_layer_alpha_lock(AimDocument *doc, int32_t index, bool alpha_locked) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    doc->layers[index]->alpha_locked = alpha_locked;
}

const char *aim_adj_kind_name(AimAdjKind kind) {
    static const char *names[AIM_ADJ_COUNT] = {
        "None", "Brightness/Contrast", "Hue/Saturation", "Levels", "Invert"
    };
    if ((int)kind < 0 || kind >= AIM_ADJ_COUNT) return "None";
    return names[kind];
}

void aim_doc_set_layer_clipped(AimDocument *doc, int32_t index, bool clipped) {
    if (!doc || index <= 0 || index >= doc->layer_count) return;
    AimLayer *l = doc->layers[index];
    if (!l || l->is_group || l->clipped == clipped) return;
    l->clipped = clipped;
    doc->modified = true;
    aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);
}

int32_t aim_doc_add_group(AimDocument *doc, const char *name) {
    if (!doc || doc->layer_count >= AIM_MAX_LAYERS) return -1;
    uint16_t gid = doc->next_group_id ? doc->next_group_id : 1U;
    doc->next_group_id = (uint16_t)(gid + 1U);
    char gname[AIM_LAYER_NAME_LEN];
    if (name && name[0]) snprintf(gname, sizeof(gname), "%s", name);
    else                 snprintf(gname, sizeof(gname), "Group %u", (unsigned)gid);

    AimLayer *g = aim_layer_create(gname, 1, 1, aim_rgba(0, 0, 0, 0));
    if (!g) return -1;
    g->is_group = true;
    g->group_id = gid;
    g->group_collapsed = false;

    int32_t insert_at = doc->layer_count == 0 ? 0 : (doc->active_layer + 1);
    if (insert_at > doc->layer_count) insert_at = doc->layer_count;
    int32_t idx = aim_doc_insert_layer(doc, insert_at, g);
    if (idx < 0) aim_layer_destroy(g);
    return idx;
}

void aim_doc_set_layer_group(AimDocument *doc, int32_t index, uint16_t parent_group_id) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    AimLayer *l = doc->layers[index];
    if (!l || l->is_group) return;
    uint16_t old_gid = l->parent_group_id;
    if (old_gid == parent_group_id) return;

    bool rec = aim_doc_undo_begin_snapshot(doc, parent_group_id ? "Group Layer" : "Ungroup Layer");
    l->parent_group_id = parent_group_id;

    if (parent_group_id == 0U && old_gid != 0U) {
        /* If ungrouping from inside a group block, move cleanly above its group header */
        int32_t gidx = find_group_header_index(doc, old_gid);
        if (gidx >= 0 && index < gidx) {
            for (int32_t i = index; i < gidx; i++) doc->layers[i] = doc->layers[i + 1];
            doc->layers[gidx] = l;
            if (doc->active_layer == index) doc->active_layer = gidx;
        }
    } else if (parent_group_id != 0U) {
        /* Keep grouped layers physically below their group header */
        int32_t gidx = find_group_header_index(doc, parent_group_id);
        if (gidx >= 0 && index > gidx) {
            for (int32_t i = index; i > gidx; i--) doc->layers[i] = doc->layers[i - 1];
            doc->layers[gidx] = l;
            if (doc->active_layer == index) doc->active_layer = gidx;
        }
    }

    doc->modified = true;
    aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
}

void aim_doc_toggle_group_collapse(AimDocument *doc, int32_t index) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    AimLayer *l = doc->layers[index];
    if (!l || !l->is_group) return;
    l->group_collapsed = !l->group_collapsed;
}

int32_t aim_doc_add_adjustment_layer(AimDocument *doc, AimAdjKind kind,
                                     int32_t p0, int32_t p1, int32_t p2) {
    if (!doc || doc->layer_count >= AIM_MAX_LAYERS || kind <= AIM_ADJ_NONE || kind >= AIM_ADJ_COUNT) {
        return -1;
    }
    char aname[AIM_LAYER_NAME_LEN];
    snprintf(aname, sizeof(aname), "Adj: %.38s", aim_adj_kind_name(kind));
    /* Compact 1x1 pixel storage; optional mask matches full doc size when added */
    AimLayer *a = aim_layer_create(aname, doc->width, doc->height, aim_rgba(0, 0, 0, 0));
    if (!a) return -1;
    a->adj_kind = kind;
    a->adj_p0 = p0;
    a->adj_p1 = p1;
    a->adj_p2 = p2;

    int32_t insert_at = doc->layer_count == 0 ? 0 : (doc->active_layer + 1);
    if (insert_at > doc->layer_count) insert_at = doc->layer_count;
    int32_t idx = aim_doc_insert_layer(doc, insert_at, a);
    if (idx < 0) aim_layer_destroy(a);
    return idx;
}

bool aim_doc_update_adjustment_layer(AimDocument *doc, int32_t index,
                                     int32_t p0, int32_t p1, int32_t p2) {
    if (!doc || index < 0 || index >= doc->layer_count) return false;
    AimLayer *a = doc->layers[index];
    if (!a || a->adj_kind == AIM_ADJ_NONE) return false;
    bool rec = aim_doc_undo_begin_snapshot(doc, "Edit Adjustment");
    a->adj_p0 = p0;
    a->adj_p1 = p1;
    a->adj_p2 = p2;
    doc->modified = true;
    aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_doc_layer_add_mask(AimDocument *doc, int32_t index, bool from_selection, uint8_t fill_val) {
    if (!doc || index < 0 || index >= doc->layer_count) return false;
    AimLayer *layer = doc->layers[index];
    if (layer->mask) return false;

    bool rec = aim_doc_undo_begin_snapshot(doc, "Add Layer Mask");
    if (layer->is_group && (layer->width != doc->width || layer->height != doc->height)) {
        AimPixel *np = (AimPixel *)calloc((size_t)doc->width * (size_t)doc->height, sizeof(AimPixel));
        if (!np) return false;
        free(layer->pixels);
        layer->pixels = np;
        layer->width = doc->width;
        layer->height = doc->height;
        layer->offset_x = 0;
        layer->offset_y = 0;
    }
    if (!aim_layer_add_mask(layer, from_selection ? 0 : fill_val)) return false;

    if (from_selection && doc->has_selection) {
        for (int32_t y = 0; y < layer->height; y++) {
            int32_t dy = y + layer->offset_y;
            for (int32_t x = 0; x < layer->width; x++) {
                int32_t dx = x + layer->offset_x;
                layer->mask[(size_t)y * (size_t)layer->width + (size_t)x] =
                    aim_doc_sel_alpha_at(doc, dx, dy);
            }
        }
    }
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_doc_layer_remove_mask(AimDocument *doc, int32_t index) {
    if (!doc || index < 0 || index >= doc->layer_count) return false;
    AimLayer *layer = doc->layers[index];
    if (!layer->mask) return false;

    bool rec = aim_doc_undo_begin_snapshot(doc, "Delete Layer Mask");
    aim_layer_remove_mask(layer);
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_doc_layer_apply_mask(AimDocument *doc, int32_t index) {
    if (!doc || index < 0 || index >= doc->layer_count) return false;
    AimLayer *layer = doc->layers[index];
    if (!layer->mask) return false;

    bool rec = aim_doc_undo_begin_snapshot(doc, "Apply Layer Mask");
    aim_layer_apply_mask(layer);
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_doc_layer_invert_mask(AimDocument *doc, int32_t index) {
    if (!doc || index < 0 || index >= doc->layer_count) return false;
    AimLayer *layer = doc->layers[index];
    if (!layer->mask) return false;

    bool rec = aim_doc_undo_begin_snapshot(doc, "Invert Layer Mask");
    aim_layer_invert_mask(layer);
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

void aim_doc_layer_set_mask_enabled(AimDocument *doc, int32_t index, bool enabled) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    AimLayer *layer = doc->layers[index];
    if (!layer->mask || layer->mask_enabled == enabled) return;
    layer->mask_enabled = enabled;
    if (aim_layer_has_style(layer)) layer->style_dirty = true;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
}

void aim_doc_layer_set_editing_mask(AimDocument *doc, int32_t index, bool editing) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    AimLayer *layer = doc->layers[index];
    layer->editing_mask = (layer->mask != NULL) && editing;
}

bool aim_doc_resize_surfaces(AimDocument *doc, int32_t new_w, int32_t new_h) {
    if (!doc || new_w <= 0 || new_h <= 0 || new_w > 4096 || new_h > 4096) return false;
    return doc_realloc_buffers(doc, new_w, new_h);
}

void aim_doc_invalidate_caches(AimDocument *doc) {
    if (!doc) return;
    size_t tcnt = (size_t)doc->tile_cols * (size_t)doc->tile_rows;
    if (doc->below_tile_valid && tcnt > 0) memset(doc->below_tile_valid, 0, tcnt);
    if (doc->above_tile_state && tcnt > 0) memset(doc->above_tile_state, 0, tcnt);
    doc->cache_active_layer = -1;
}

void aim_doc_get_cache_stats(const AimDocument *doc, uint32_t *hits, uint32_t *misses) {
    if (hits)   *hits   = doc ? doc->cache_hits   : 0;
    if (misses) *misses = doc ? doc->cache_misses : 0;
}

static void doc_mark_dirty_only(AimDocument *doc, AimRect rect) {
    if (!doc) return;
    AimRect clipped = aim_rect_clip(rect, doc->width, doc->height);
    if (aim_rect_empty(clipped)) return;
    doc->dirty = aim_rect_union(doc->dirty, clipped);
    if (doc->tile_dirty && doc->tile_cols > 0 && doc->tile_rows > 0) {
        int32_t tx0 = clipped.x >> AIM_TILE_SHIFT;
        int32_t ty0 = clipped.y >> AIM_TILE_SHIFT;
        int32_t tx1 = (clipped.x + clipped.w - 1) >> AIM_TILE_SHIFT;
        int32_t ty1 = (clipped.y + clipped.h - 1) >> AIM_TILE_SHIFT;
        if (tx0 < 0) tx0 = 0;
        if (ty0 < 0) ty0 = 0;
        if (tx1 >= doc->tile_cols) tx1 = doc->tile_cols - 1;
        if (ty1 >= doc->tile_rows) ty1 = doc->tile_rows - 1;
        for (int32_t ty = ty0; ty <= ty1; ty++) {
            memset(doc->tile_dirty + (size_t)ty * (size_t)doc->tile_cols + (size_t)tx0,
                   1, (size_t)(tx1 - tx0 + 1));
        }
    }
}

static void doc_mark_all_dirty_only(AimDocument *doc) {
    if (!doc) return;
    doc->dirty = aim_rect_make(0, 0, doc->width, doc->height);
    if (doc->tile_dirty && doc->tile_cols > 0 && doc->tile_rows > 0) {
        memset(doc->tile_dirty, 1, (size_t)doc->tile_cols * (size_t)doc->tile_rows);
    }
}

void aim_doc_mark_dirty(AimDocument *doc, AimRect rect) {
    if (!doc) return;
    AimRect eff = rect;
    if (doc->active_layer >= 0 && doc->active_layer < doc->layer_count &&
        doc->layers[doc->active_layer]) {
        AimLayer *al = doc->layers[doc->active_layer];
        aim_layer_occ_invalidate_rect(al, rect);
        if (aim_layer_has_style(al) && !aim_rect_empty(eff)) {
            int32_t pl = 0, pt = 0, pr = 0, pb = 0;
            aim_layer_style_padding(al, &pl, &pt, &pr, &pb);
            eff = aim_rect_make(eff.x - pl, eff.y - pt, eff.w + pl + pr, eff.h + pt + pb);
            al->style_dirty = true;
        }
    }
    doc_mark_dirty_only(doc, eff);
}

void aim_doc_mark_all_dirty(AimDocument *doc) {
    if (!doc) return;
    doc_mark_all_dirty_only(doc);
    for (int32_t i = 0; i < doc->layer_count; i++) {
        if (doc->layers[i]) aim_layer_occ_invalidate_all(doc->layers[i]);
    }
}

static uint32_t hash_layer_range(const AimDocument *doc, int32_t lo, int32_t hi) {
    uint32_t h = 2166136261U;
    for (int32_t i = lo; i < hi; i++) {
        const AimLayer *l = doc->layers[i];
        uintptr_t lp = (uintptr_t)l;
        h = (h ^ (uint32_t)lp) * 16777619U;
        if (!l) continue;
        h = (h ^ (uint32_t)(l->width << 16 | (l->height & 0xFFFF))) * 16777619U;
        h = (h ^ (uint32_t)(l->offset_x ^ (l->offset_y << 11))) * 16777619U;
        uint32_t props = ((uint32_t)l->opacity) |
                         ((uint32_t)l->blend_mode << 8) |
                         ((uint32_t)(l->visible ? 1U : 0U) << 16) |
                         ((uint32_t)(l->mask_enabled ? 1U : 0U) << 17) |
                         ((uint32_t)(l->clipped ? 1U : 0U) << 18) |
                         ((uint32_t)(l->is_group ? 1U : 0U) << 19) |
                         ((uint32_t)l->adj_kind << 20);
        h = (h ^ props) * 16777619U;
        h = (h ^ (uint32_t)l->parent_group_id) * 16777619U;
        h = (h ^ (uint32_t)(l->adj_p0 ^ (l->adj_p1 << 7) ^ (l->adj_p2 << 15))) * 16777619U;
        h = (h ^ (uint32_t)(uintptr_t)l->mask) * 16777619U;
        if (aim_layer_has_style(l)) {
            const uint8_t *sb = (const uint8_t *)&l->style;
            for (size_t k = 0; k < sizeof(AimLayerStyle); k++) {
                h = (h ^ sb[k]) * 16777619U;
            }
        }
    }
    return h;
}

/* Static off-stack compositing staging buffers for Module 4 (Clipping, Adjustments, Groups) */
static uint8_t  g_clip_mask_row[4096];
static AimPixel g_adj_row[4096];
static AimPixel g_group_tile_buf[AIM_TILE_SIZE * AIM_TILE_SIZE];

static const AimLayer *find_group_header(const AimDocument *doc, uint16_t gid) {
    if (!doc || gid == 0U) return NULL;
    for (int32_t i = 0; i < doc->layer_count; i++) {
        const AimLayer *l = doc->layers[i];
        if (l && l->is_group && l->group_id == gid) return l;
    }
    return NULL;
}

static bool layer_is_eff_visible(const AimDocument *doc, int32_t li) {
    const AimLayer *l = doc->layers[li];
    if (!l || !l->visible || l->opacity == 0) return false;
    if (l->parent_group_id != 0U) {
        const AimLayer *g = find_group_header(doc, l->parent_group_id);
        if (g && (!g->visible || g->opacity == 0)) return false;
    }
    return true;
}

static const AimLayer *find_clip_base(const AimDocument *doc, int32_t li) {
    uint16_t my_gid = (doc->layers[li]) ? doc->layers[li]->parent_group_id : 0U;
    for (int32_t j = li - 1; j >= 0; j--) {
        const AimLayer *b = doc->layers[j];
        if (!b) continue;
        if (b->is_group || b->parent_group_id != my_gid) return NULL;
        if (b->adj_kind != AIM_ADJ_NONE) continue;
        if (!b->clipped) return b;
    }
    return NULL;
}

static void build_clip_row_mask(uint8_t *out, const AimLayer *base,
                                const uint8_t *layer_mask, int32_t x0, int32_t y, int32_t w) {
    bool base_masked = (base->mask != NULL) && base->mask_enabled;
    int32_t by = y - base->offset_y;
    if (by < 0 || by >= base->height) {
        memset(out, 0, (size_t)w);
        return;
    }
    const AimPixel *bpx = base->pixels + (size_t)by * (size_t)base->width;
    const uint8_t  *bmk = base_masked ? (base->mask + (size_t)by * (size_t)base->width) : NULL;
    uint32_t bop = base->opacity;
    for (int32_t i = 0; i < w; i++) {
        int32_t bx = (x0 + i) - base->offset_x;
        if (bx < 0 || bx >= base->width) {
            out[i] = 0;
            continue;
        }
        uint32_t a = bpx[bx].a;
        if (a == 0U) { out[i] = 0; continue; }
        if (bop < 255U) a = div255_doc(a * bop);
        if (bmk) a = div255_doc(a * bmk[bx]);
        if (layer_mask) a = div255_doc(a * layer_mask[i]);
        out[i] = (uint8_t)a;
    }
}

static void apply_adj_layer_row(AimPixel *dst_row, int32_t x0, int32_t y, int32_t w,
                                const AimLayer *layer, const AimLayer *clip_base,
                                const AimMathOps *ops) {
    if (w <= 0 || w > 4096) return;
    memcpy(g_adj_row, dst_row, (size_t)w * sizeof(AimPixel));
    switch (layer->adj_kind) {
    case AIM_ADJ_BC:
        ops->adjust_bc(g_adj_row, w, layer->adj_p0, layer->adj_p1);
        break;
    case AIM_ADJ_HSL:
        ops->adjust_hsl(g_adj_row, w, layer->adj_p0, layer->adj_p1, layer->adj_p2);
        break;
    case AIM_ADJ_LEVELS:
        ops->adjust_levels(g_adj_row, w,
                           (uint8_t)aim_clamp_u8(layer->adj_p0),
                           (uint8_t)aim_clamp_u8(layer->adj_p1),
                           layer->adj_p2 > 0 ? layer->adj_p2 : 100, 0, 255);
        break;
    case AIM_ADJ_INVERT:
        for (int32_t i = 0; i < w; i++) {
            g_adj_row[i].r = (uint8_t)(255 - g_adj_row[i].r);
            g_adj_row[i].g = (uint8_t)(255 - g_adj_row[i].g);
            g_adj_row[i].b = (uint8_t)(255 - g_adj_row[i].b);
        }
        break;
    default:
        return;
    }

    bool use_mask = (layer->mask != NULL) && layer->mask_enabled;
    int32_t ly = y - layer->offset_y;
    const uint8_t *m_row = NULL;
    if (use_mask && ly >= 0 && ly < layer->height &&
        x0 >= layer->offset_x && x0 + w <= layer->offset_x + layer->width) {
        m_row = layer->mask + (size_t)ly * (size_t)layer->width + (size_t)(x0 - layer->offset_x);
    }

    const uint8_t *eff_m = m_row;
    if (clip_base) {
        build_clip_row_mask(g_clip_mask_row, clip_base, m_row, x0, y, w);
        eff_m = g_clip_mask_row;
    }

    uint32_t op = layer->opacity;
    for (int32_t i = 0; i < w; i++) {
        if (dst_row[i].a == 0U) continue;
        uint32_t a = op;
        if (eff_m) a = div255_doc(a * eff_m[i]);
        if (a == 0U) continue;
        if (a == 255U) {
            dst_row[i].r = g_adj_row[i].r;
            dst_row[i].g = g_adj_row[i].g;
            dst_row[i].b = g_adj_row[i].b;
        } else {
            uint32_t inv = 255U - a;
            dst_row[i].r = (uint8_t)div255_doc(g_adj_row[i].r * a + dst_row[i].r * inv);
            dst_row[i].g = (uint8_t)div255_doc(g_adj_row[i].g * a + dst_row[i].g * inv);
            dst_row[i].b = (uint8_t)div255_doc(g_adj_row[i].b * a + dst_row[i].b * inv);
        }
    }
}

/* Compute the minimal contiguous dependency block [block_lo, block_hi) around
 * active layer `act` so split-stack caching (below_cache + above_cache) stays
 * 100% exact even when Layer Groups, Clipping Masks, or Adjustment Layers exist! */
static void compute_active_cache_block(const AimDocument *doc, int32_t act,
                                       int32_t *out_lo, int32_t *out_hi) {
    int32_t lo = act;
    int32_t hi = act + 1;
    if (!doc || act < 0 || act >= doc->layer_count) {
        *out_lo = 0; *out_hi = doc ? doc->layer_count : 0;
        return;
    }

    const AimLayer *al = doc->layers[act];
    if (al) {
        /* 1. If active layer is a group header or belongs to an isolated group, include whole group */
        uint16_t gid = al->is_group ? al->group_id : al->parent_group_id;
        if (gid != 0U) {
            const AimLayer *grp = find_group_header(doc, gid);
            bool need_grp = al->is_group;
            if (!need_grp && grp) {
                need_grp = (grp->opacity < 255U) || (grp->blend_mode != AIM_BLEND_NORMAL) ||
                           (grp->mask != NULL && grp->mask_enabled);
                if (!need_grp) {
                    for (int32_t i = 0; i < doc->layer_count; i++) {
                        const AimLayer *cl = doc->layers[i];
                        if (cl && !cl->is_group && cl->parent_group_id == gid &&
                            cl->adj_kind != AIM_ADJ_NONE && layer_is_eff_visible(doc, i)) {
                            need_grp = true;
                            break;
                        }
                    }
                }
            }
            if (need_grp) {
                for (int32_t i = 0; i < doc->layer_count; i++) {
                    const AimLayer *cl = doc->layers[i];
                    if (!cl) continue;
                    if ((cl->is_group && cl->group_id == gid) || cl->parent_group_id == gid) {
                        if (i < lo) lo = i;
                        if (i + 1 > hi) hi = i + 1;
                    }
                }
            }
        }

        /* 2. If block starts on a clipped layer, expand down to its unclipped clip base */
        while (lo > 0 && doc->layers[lo] && doc->layers[lo]->clipped) {
            lo--;
        }
        /* 3. If layers immediately above block are clipped to it, include them too */
        while (hi < doc->layer_count && doc->layers[hi] && doc->layers[hi]->clipped) {
            hi++;
        }
    }

    *out_lo = lo;
    *out_hi = hi;
}

/* Check whether [above_lo .. layer_count) can be pre-flattened into above_cache */
static bool can_cache_above_range(const AimDocument *doc, int32_t above_lo) {
    int32_t vis_above = 0;
    for (int32_t li = above_lo; li < doc->layer_count; li++) {
        const AimLayer *l = doc->layers[li];
        if (!l) continue;
        if (l->is_group) {
            /* Group headers are fine only if pass-through normal without mask/opacity; skip complex groups */
            if (l->opacity < 255U || l->blend_mode != AIM_BLEND_NORMAL ||
                (l->mask != NULL && l->mask_enabled)) return false;
            continue;
        }
        if (!layer_is_eff_visible(doc, li)) continue;
        if (l->adj_kind != AIM_ADJ_NONE || l->clipped || l->blend_mode != AIM_BLEND_NORMAL ||
            aim_layer_has_style(l)) {
            return false;
        }
        if (l->parent_group_id != 0U) {
            /* Ensure this layer's group doesn't straddle above_lo */
            const AimLayer *grp = find_group_header(doc, l->parent_group_id);
            if (!grp || grp->opacity < 255U || grp->blend_mode != AIM_BLEND_NORMAL ||
                (grp->mask != NULL && grp->mask_enabled)) return false;
        }
        vis_above++;
    }
    return (vis_above >= 2);
}

static void composite_single_layer_ex(AimPixel *dst_buf, int32_t dst_stride,
                                      int32_t buf_ox, int32_t buf_oy,
                                      const AimDocument *doc, int32_t li,
                                      AimRect r, const AimMathOps *ops, int32_t y_step) {
    const AimLayer *layer = doc->layers[li];
    if (!layer || layer->is_group || !layer_is_eff_visible(doc, li)) return;

    const AimLayer *clip_base = NULL;
    if (layer->clipped) {
        clip_base = find_clip_base(doc, li);
        if (!clip_base || !clip_base->visible || clip_base->opacity == 0) return;
    }

    if (layer->adj_kind != AIM_ADJ_NONE) {
        for (int32_t y = r.y; y < r.y + r.h; y += y_step) {
            AimPixel *dst_row = dst_buf + (size_t)(y - buf_oy) * (size_t)dst_stride + (size_t)(r.x - buf_ox);
            apply_adj_layer_row(dst_row, r.x, y, r.w, layer, clip_base, ops);
        }
        return;
    }

    /* Live Layer Style behind buffer (Drop Shadow, Outer Glow, Outside Stroke) */
    if (layer->fx_behind && layer->fx_w > 0 && layer->fx_h > 0) {
        int32_t fx_ox = layer->offset_x - layer->fx_pad_l;
        int32_t fx_oy = layer->offset_y - layer->fx_pad_t;
        AimRect fx_rect = aim_rect_make(fx_ox, fx_oy, layer->fx_w, layer->fx_h);
        AimRect fx_is = aim_rect_intersect(r, fx_rect);
        if (!aim_rect_empty(fx_is)) {
            int32_t ys = fx_is.y;
            if (y_step == 2 && ((ys - r.y) & 1)) ys++;
            for (int32_t y = ys; y < fx_is.y + fx_is.h; y += y_step) {
                AimPixel *dst_row = dst_buf + (size_t)(y - buf_oy) * (size_t)dst_stride + (size_t)(fx_is.x - buf_ox);
                const AimPixel *src_row = layer->fx_behind
                                        + (size_t)(y - fx_oy) * (size_t)layer->fx_w
                                        + (size_t)(fx_is.x - fx_ox);
                const uint8_t *m_row = NULL;
                if (clip_base && fx_is.w <= 4096) {
                    build_clip_row_mask(g_clip_mask_row, clip_base, NULL, fx_is.x, y, fx_is.w);
                    m_row = g_clip_mask_row;
                }
                ops->blend_row(dst_row, src_row, m_row, fx_is.w, AIM_BLEND_NORMAL, layer->opacity);
            }
        }
    }

    AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
    AimRect isect = aim_rect_intersect(r, lrect);
    if (!aim_rect_empty(isect)) {
        bool skip_pix = false;
        if (li != doc->active_layer) {
            if (!aim_layer_rect_has_pixels((AimLayer *)layer, isect)) skip_pix = true;
        } else if (layer->occ_tiles && layer->occ_cols > 0 && layer->occ_rows > 0) {
            AimRect loc = aim_rect_clip(aim_rect_make(isect.x - layer->offset_x,
                                                      isect.y - layer->offset_y,
                                                      isect.w, isect.h),
                                        layer->width, layer->height);
            if (!aim_rect_empty(loc)) {
                int32_t ltx0 = loc.x >> AIM_OCC_TILE_SHIFT;
                int32_t lty0 = loc.y >> AIM_OCC_TILE_SHIFT;
                int32_t ltx1 = (loc.x + loc.w - 1) >> AIM_OCC_TILE_SHIFT;
                int32_t lty1 = (loc.y + loc.h - 1) >> AIM_OCC_TILE_SHIFT;
                bool all_zero = true;
                for (int32_t lty = lty0; lty <= lty1 && all_zero; lty++) {
                    const uint8_t *orow = layer->occ_tiles + (size_t)lty * (size_t)layer->occ_cols;
                    for (int32_t ltx = ltx0; ltx <= ltx1; ltx++) {
                        if (orow[ltx] != 0) { all_zero = false; break; }
                    }
                }
                if (all_zero) skip_pix = true;
            }
        }

        if (!skip_pix) {
            bool use_mask = (layer->mask != NULL) && layer->mask_enabled;
            int32_t y_start = isect.y;
            if (y_step == 2 && ((y_start - r.y) & 1)) y_start++;
            for (int32_t y = y_start; y < isect.y + isect.h; y += y_step) {
                AimPixel *dst_row = dst_buf + (size_t)(y - buf_oy) * (size_t)dst_stride + (size_t)(isect.x - buf_ox);
                size_t loff = (size_t)(y - layer->offset_y) * (size_t)layer->width
                            + (size_t)(isect.x - layer->offset_x);
                const AimPixel *src_row = layer->pixels + loff;
                const uint8_t *m_row = use_mask ? (layer->mask + loff) : NULL;
                if (clip_base && isect.w <= 4096) {
                    build_clip_row_mask(g_clip_mask_row, clip_base, m_row, isect.x, y, isect.w);
                    m_row = g_clip_mask_row;
                }
                ops->blend_row(dst_row, src_row, m_row, isect.w, layer->blend_mode, layer->opacity);
            }
        }
    }

    /* Live Layer Style above buffer (Center / Inside Stroke) */
    if (layer->fx_above && layer->fx_w > 0 && layer->fx_h > 0) {
        int32_t fx_ox = layer->offset_x - layer->fx_pad_l;
        int32_t fx_oy = layer->offset_y - layer->fx_pad_t;
        AimRect fx_rect = aim_rect_make(fx_ox, fx_oy, layer->fx_w, layer->fx_h);
        AimRect fx_is = aim_rect_intersect(r, fx_rect);
        if (!aim_rect_empty(fx_is)) {
            int32_t ys = fx_is.y;
            if (y_step == 2 && ((ys - r.y) & 1)) ys++;
            for (int32_t y = ys; y < fx_is.y + fx_is.h; y += y_step) {
                AimPixel *dst_row = dst_buf + (size_t)(y - buf_oy) * (size_t)dst_stride + (size_t)(fx_is.x - buf_ox);
                const AimPixel *src_row = layer->fx_above
                                        + (size_t)(y - fx_oy) * (size_t)layer->fx_w
                                        + (size_t)(fx_is.x - fx_ox);
                const uint8_t *m_row = NULL;
                if (clip_base && fx_is.w <= 4096) {
                    build_clip_row_mask(g_clip_mask_row, clip_base, NULL, fx_is.x, y, fx_is.w);
                    m_row = g_clip_mask_row;
                }
                ops->blend_row(dst_row, src_row, m_row, fx_is.w, AIM_BLEND_NORMAL, layer->opacity);
            }
        }
    }
}

static void composite_layer_range_ex(AimPixel *dst_buf, int32_t dst_stride,
                                     int32_t buf_ox, int32_t buf_oy,
                                     const AimDocument *doc, int32_t lo, int32_t hi,
                                     AimRect r, const AimMathOps *ops, bool clear_first,
                                     int32_t y_step) {
    int32_t start_li = lo;
    bool seeded = false;

    if (clear_first) {
        for (int32_t li = lo; li < hi; li++) {
            const AimLayer *layer = doc->layers[li];
            if (!layer || layer->is_group || !layer_is_eff_visible(doc, li)) continue;
            /* This is the FIRST visible layer in [lo..hi). Only fast-seed via memcpy if it
             * is an ungrouped, unclipped, unmasked, full-rect opaque pixel layer; otherwise
             * break immediately so we NEVER skip past a visible grouped/clipped layer! */
            bool use_mask = (layer->mask != NULL) && layer->mask_enabled;
            if (layer->adj_kind == AIM_ADJ_NONE && !layer->clipped && layer->parent_group_id == 0U &&
                !use_mask && !aim_layer_has_style(layer) && layer->opacity == 255U &&
                layer->offset_x <= r.x && layer->offset_y <= r.y &&
                layer->offset_x + layer->width  >= r.x + r.w &&
                layer->offset_y + layer->height >= r.y + r.h) {
                for (int32_t y = r.y; y < r.y + r.h; y += y_step) {
                    AimPixel *dst_row = dst_buf + (size_t)(y - buf_oy) * (size_t)dst_stride + (size_t)(r.x - buf_ox);
                    const AimPixel *src_row = layer->pixels + (size_t)(y - layer->offset_y) * (size_t)layer->width
                                            + (size_t)(r.x - layer->offset_x);
                    memcpy(dst_row, src_row, (size_t)r.w * sizeof(AimPixel));
                }
                start_li = li + 1;
                seeded = true;
            }
            break;
        }
        if (!seeded) {
            for (int32_t y = r.y; y < r.y + r.h; y += y_step) {
                AimPixel *row = dst_buf + (size_t)(y - buf_oy) * (size_t)dst_stride + (size_t)(r.x - buf_ox);
                memset(row, 0, (size_t)r.w * sizeof(AimPixel));
            }
        }
    }

    int32_t li = start_li;
    while (li < hi) {
        const AimLayer *layer = doc->layers[li];
        if (!layer || layer->is_group) { li++; continue; }

        /* Isolated Group Blending: contiguous block of children whose parent group
         * has opacity < 255, non-Normal blend mode, an active group mask, OR contains
         * any visible Adjustment Layer (so adjustment layers stay constrained to the group!) */
        if (layer->parent_group_id != 0U && r.w <= AIM_TILE_SIZE && r.h <= AIM_TILE_SIZE) {
            const AimLayer *grp = find_group_header(doc, layer->parent_group_id);
            if (grp) {
                if (!grp->visible || grp->opacity == 0) { li++; continue; }
                uint16_t gid = layer->parent_group_id;
                int32_t end = li;
                bool has_adj = false;
                while (end < hi && doc->layers[end] && !doc->layers[end]->is_group &&
                       doc->layers[end]->parent_group_id == gid) {
                    if (doc->layers[end]->adj_kind != AIM_ADJ_NONE && layer_is_eff_visible(doc, end)) {
                        has_adj = true;
                    }
                    end++;
                }
                bool iso = has_adj || (grp->opacity < 255U) || (grp->blend_mode != AIM_BLEND_NORMAL) ||
                           (grp->mask != NULL && grp->mask_enabled);
                if (iso) {
                    memset(g_group_tile_buf, 0, (size_t)r.w * (size_t)r.h * sizeof(AimPixel));
                    for (int32_t gi = li; gi < end; gi++) {
                        composite_single_layer_ex(g_group_tile_buf, r.w, r.x, r.y,
                                                  doc, gi, r, ops, y_step);
                    }
                    bool gmask = (grp->mask != NULL) && grp->mask_enabled;
                    for (int32_t y = r.y; y < r.y + r.h; y += y_step) {
                        AimPixel *dst_row = dst_buf + (size_t)(y - buf_oy) * (size_t)dst_stride + (size_t)(r.x - buf_ox);
                        const AimPixel *src_row = g_group_tile_buf + (size_t)(y - r.y) * (size_t)r.w;
                        const uint8_t *m_row = NULL;
                        if (gmask && y >= grp->offset_y && y < grp->offset_y + grp->height &&
                            r.x >= grp->offset_x && r.x + r.w <= grp->offset_x + grp->width) {
                            m_row = grp->mask + (size_t)(y - grp->offset_y) * (size_t)grp->width
                                  + (size_t)(r.x - grp->offset_x);
                        }
                        ops->blend_row(dst_row, src_row, m_row, r.w, grp->blend_mode, grp->opacity);
                    }
                    li = end;
                    continue;
                }
            }
        }

        composite_single_layer_ex(dst_buf, dst_stride, buf_ox, buf_oy, doc, li, r, ops, y_step);
        li++;
    }
}

static void composite_layer_range(AimPixel *dst_buf, int32_t dst_stride,
                                  const AimDocument *doc, int32_t lo, int32_t hi,
                                  AimRect r, const AimMathOps *ops, bool clear_first) {
    composite_layer_range_ex(dst_buf, dst_stride, 0, 0, doc, lo, hi, r, ops, clear_first, 1);
}

static bool rect_is_transparent(const AimPixel *buf, int32_t stride, AimRect r) {
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        const AimPixel *row = buf + (size_t)y * (size_t)stride + (size_t)r.x;
        for (int32_t x = 0; x < r.w; x++) {
            if (row[x].a != 0U) return false;
        }
    }
    return true;
}

#define AIM_L1_BAND_H 16

AimRect aim_doc_composite_viewport_ex(AimDocument *doc, AimRect clip_rect, bool half_x, bool half_y) {
    if (!doc) return aim_rect_make(0, 0, 0, 0);
    AimRect full_dirty = aim_rect_clip(doc->dirty, doc->width, doc->height);
    if (aim_rect_empty(full_dirty)) return aim_rect_make(0, 0, 0, 0);

    bool is_clipped = !aim_rect_empty(clip_rect);
    AimRect r = is_clipped ? aim_rect_intersect(full_dirty, aim_rect_clip(clip_rect, doc->width, doc->height))
                           : full_dirty;
    if (aim_rect_empty(r)) return aim_rect_make(0, 0, 0, 0);
    int32_t y_step = half_y ? 2 : 1;

    /* Ensure any visible styled layer has up-to-date live effect buffers before compositing */
    for (int32_t li = 0; li < doc->layer_count; li++) {
        AimLayer *l = doc->layers[li];
        if (l && layer_is_eff_visible(doc, li) && aim_layer_has_style(l) &&
            (l->style_dirty || (!l->fx_behind && !l->fx_above))) {
            aim_layer_rebuild_style_cache(l);
        }
    }

    /* 2x2 half-res proxy is used for plain raster stacks (no groups/clipping/adjustments/styles) */
    bool can_half_xy = half_x && half_y;
    if (can_half_xy) {
        for (int32_t li = 0; li < doc->layer_count; li++) {
            const AimLayer *l = doc->layers[li];
            if (!l) continue;
            if (l->is_group || l->parent_group_id != 0U || l->clipped ||
                l->adj_kind != AIM_ADJ_NONE || aim_layer_has_style(l)) {
                can_half_xy = false;
                break;
            }
        }
    }

    const AimMathOps *ops = aim_math_get();
    int32_t act = doc->active_layer;
    size_t tcnt = (size_t)doc->tile_cols * (size_t)doc->tile_rows;
    bool use_split = (!doc->disable_cache && doc->layer_count >= 2 &&
                      act >= 0 && act < doc->layer_count &&
                      doc->tile_dirty != NULL && tcnt > 0);

    int32_t block_lo = 0, block_hi = doc->layer_count;
    bool use_below = false;
    bool use_above = false;

    if (use_split) {
        compute_active_cache_block(doc, act, &block_lo, &block_hi);
        if (block_lo == 0 && block_hi >= doc->layer_count) {
            use_split = false;
        }
    }

    if (use_split) {
        size_t px_cnt = (size_t)doc->width * (size_t)doc->height;
        uint32_t bsig = (block_lo > 0) ? hash_layer_range(doc, 0, block_lo) : 0U;
        uint32_t asig = (block_hi < doc->layer_count) ? hash_layer_range(doc, block_hi, doc->layer_count) : 0U;

        if (doc->cache_w != doc->width || doc->cache_h != doc->height ||
            doc->cache_active_layer != act || doc->cache_layer_count != doc->layer_count ||
            doc->cache_block_lo != block_lo || doc->cache_block_hi != block_hi) {
            if (doc->below_tile_valid) memset(doc->below_tile_valid, 0, tcnt);
            if (doc->above_tile_state) memset(doc->above_tile_state, 0, tcnt);
            doc->cache_w = doc->width;
            doc->cache_h = doc->height;
            doc->cache_active_layer = act;
            doc->cache_block_lo = block_lo;
            doc->cache_block_hi = block_hi;
            doc->cache_layer_count = doc->layer_count;
            doc->below_sig = bsig;
            doc->above_sig = asig;
            doc->above_can_cache = can_cache_above_range(doc, block_hi);
        } else {
            if (bsig != doc->below_sig) {
                if (doc->below_tile_valid) memset(doc->below_tile_valid, 0, tcnt);
                doc->below_sig = bsig;
            }
            if (asig != doc->above_sig) {
                if (doc->above_tile_state) memset(doc->above_tile_state, 0, tcnt);
                doc->above_sig = asig;
                doc->above_can_cache = can_cache_above_range(doc, block_hi);
            }
        }

        if (block_lo > 0) {
            if (!doc->below_cache) {
                doc->below_cache = (AimPixel *)malloc(px_cnt * sizeof(AimPixel));
            }
            if (!doc->below_tile_valid) {
                doc->below_tile_valid = (uint8_t *)calloc(tcnt, 1);
            }
            use_below = (doc->below_cache != NULL && doc->below_tile_valid != NULL);
        }
        if (doc->above_can_cache) {
            if (!doc->above_cache) {
                doc->above_cache = (AimPixel *)malloc(px_cnt * sizeof(AimPixel));
            }
            if (!doc->above_tile_state) {
                doc->above_tile_state = (uint8_t *)calloc(tcnt, 1);
            }
            use_above = (doc->above_cache != NULL && doc->above_tile_state != NULL);
        }
    }

    int32_t tx0 = r.x >> AIM_TILE_SHIFT;
    int32_t ty0 = r.y >> AIM_TILE_SHIFT;
    int32_t tx1 = (r.x + r.w - 1) >> AIM_TILE_SHIFT;
    int32_t ty1 = (r.y + r.h - 1) >> AIM_TILE_SHIFT;

    /* 2 KB L1-cache-resident micro-tile buffer (32x16 RGBA) for multi-layer blending */
    AimPixel l1_scratch[AIM_TILE_SIZE * AIM_L1_BAND_H];

    for (int32_t ty = ty0; ty <= ty1; ty++) {
        int32_t tile_y = ty << AIM_TILE_SHIFT;
        int32_t tile_h = doc->height - tile_y;
        if (tile_h > AIM_TILE_SIZE) tile_h = AIM_TILE_SIZE;

        for (int32_t tx = tx0; tx <= tx1; tx++) {
            size_t ti = (size_t)ty * (size_t)doc->tile_cols + (size_t)tx;
            if (doc->tile_dirty && !doc->tile_dirty[ti]) continue;

            int32_t tile_x = tx << AIM_TILE_SHIFT;
            int32_t tile_w = doc->width - tile_x;
            if (tile_w > AIM_TILE_SIZE) tile_w = AIM_TILE_SIZE;

            AimRect tr_full = aim_rect_make(tile_x, tile_y, tile_w, tile_h);
            AimRect tr_vis  = aim_rect_intersect(tr_full, r);
            if (aim_rect_empty(tr_vis)) continue;

            /* When full-res (!half_y), always composite the ENTIRE dirty part of this tile
             * (tr_full ∩ full_dirty) before clearing tile_dirty[ti], so panning/viewport
             * strips that clip mid-tile NEVER leave stale uncomposited slivers!
             * In draft half_y mode, only clear tile_dirty for fully-covered interior tiles. */
            AimRect tr_tile_dirty = aim_rect_intersect(tr_full, full_dirty);
            AimRect tr = half_y ? tr_vis : tr_tile_dirty;
            if (aim_rect_empty(tr)) continue;

            if (doc->tile_dirty) {
                if (!half_y ||
                    (tr.x <= tr_tile_dirty.x && tr.y <= tr_tile_dirty.y &&
                     tr.x + tr.w >= tr_tile_dirty.x + tr_tile_dirty.w &&
                     tr.y + tr.h >= tr_tile_dirty.y + tr_tile_dirty.h)) {
                    doc->tile_dirty[ti] = 0;
                }
            }

            /* Lazily populate split-stack caches for this 32x32 tile once */
            if (use_split) {
                if (use_below) {
                    if (!doc->below_tile_valid[ti]) {
                        composite_layer_range(doc->below_cache, doc->width, doc, 0, block_lo,
                                              tr_full, ops, true);
                        doc->below_tile_valid[ti] = 1;
                        doc->cache_misses++;
                    } else {
                        doc->cache_hits++;
                    }
                }
                if (use_above && block_hi < doc->layer_count && doc->above_tile_state[ti] == 0) {
                    composite_layer_range(doc->above_cache, doc->width, doc,
                                          block_hi, doc->layer_count, tr_full, ops, true);
                    doc->above_tile_state[ti] =
                        rect_is_transparent(doc->above_cache, doc->width, tr_full) ? 2 : 1;
                }
            }

            /* 2x2 Half-Resolution Proxy (4x fewer pixels blended/checkerboarded/packed!) */
            if (can_half_xy && tr.w >= 2) {
                int32_t hw = (tr.w + 1) >> 1;
                AimPixel half_dst[AIM_TILE_SIZE / 2 + 1];
                AimPixel half_src[AIM_TILE_SIZE / 2 + 1];
                AimPixel half_disp[AIM_TILE_SIZE / 2 + 1];
                uint8_t  half_msk[AIM_TILE_SIZE / 2 + 1];
                uint8_t  half_nat[(AIM_TILE_SIZE / 2 + 1) * 4];
                int32_t comp_lo = (use_split && use_below) ? block_lo : 0;
                int32_t comp_hi = (use_split && use_above) ? block_hi : doc->layer_count;

                for (int32_t y = tr.y; y < tr.y + tr.h; y += 2) {
                    if (use_split && use_below) {
                        const AimPixel *brow = doc->below_cache + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                        for (int32_t i = 0; i < hw; i++) half_dst[i] = brow[i * 2];
                    } else {
                        memset(half_dst, 0, (size_t)hw * sizeof(AimPixel));
                    }

                    for (int32_t li = comp_lo; li < comp_hi; li++) {
                        const AimLayer *layer = doc->layers[li];
                        if (!layer || !layer->visible || layer->opacity == 0) continue;
                        if (y < layer->offset_y || y >= layer->offset_y + layer->height) continue;
                        AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
                        AimRect isect = aim_rect_intersect(tr, lrect);
                        if (aim_rect_empty(isect)) continue;
                        if (li != doc->active_layer && !aim_layer_rect_has_pixels((AimLayer *)layer, isect)) continue;

                        int32_t dx_min = layer->offset_x - tr.x;
                        int32_t dx_max = (layer->offset_x + layer->width - 1) - tr.x;
                        int32_t i0 = (dx_min <= 0) ? 0 : ((dx_min + 1) >> 1);
                        int32_t i1 = (dx_max < 0) ? -1 : (dx_max >> 1);
                        if (i1 >= hw) i1 = hw - 1;
                        if (i0 > i1) continue;

                        int32_t cnt = i1 - i0 + 1;
                        const AimPixel *lrow = layer->pixels + (size_t)(y - layer->offset_y) * (size_t)layer->width;
                        int32_t base_lx = (tr.x - layer->offset_x) + i0 * 2;
                        for (int32_t k = 0; k < cnt; k++) half_src[k] = lrow[base_lx + k * 2];
                        bool use_m = (layer->mask != NULL && layer->mask_enabled);
                        if (use_m) {
                            const uint8_t *mrow = layer->mask + (size_t)(y - layer->offset_y) * (size_t)layer->width;
                            for (int32_t k = 0; k < cnt; k++) half_msk[k] = mrow[base_lx + k * 2];
                        }
                        ops->blend_row(half_dst + i0, half_src, use_m ? half_msk : NULL,
                                       cnt, layer->blend_mode, layer->opacity);
                    }

                    if (use_split && use_above && block_hi < doc->layer_count && doc->above_tile_state[ti] == 1) {
                        const AimPixel *arow = doc->above_cache + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                        for (int32_t i = 0; i < hw; i++) half_src[i] = arow[i * 2];
                        ops->blend_row(half_dst, half_src, NULL, hw, AIM_BLEND_NORMAL, 255);
                    }

                    if (doc->show_checkerboard) {
                        uint32_t cy = ((uint32_t)y >> 3) & 1U;
                        for (int32_t i = 0; i < hw; i++) {
                            AimPixel s = half_dst[i];
                            if (s.a == 255U) {
                                half_disp[i] = s;
                            } else {
                                uint32_t chk = ((((uint32_t)(tr.x + i * 2) >> 3) ^ cy) & 1U) ? 184U : 228U;
                                if (s.a == 0U) {
                                    half_disp[i] = aim_rgba((uint8_t)chk, (uint8_t)chk, (uint8_t)chk, 255);
                                } else {
                                    uint32_t inv = 255U - (uint32_t)s.a;
                                    half_disp[i] = aim_rgba(
                                        (uint8_t)div255_doc((uint32_t)s.r * s.a + chk * inv),
                                        (uint8_t)div255_doc((uint32_t)s.g * s.a + chk * inv),
                                        (uint8_t)div255_doc((uint32_t)s.b * s.a + chk * inv), 255);
                                }
                            }
                        }
                    } else {
                        for (int32_t i = 0; i < hw; i++) half_disp[i] = doc->backdrop_color;
                        ops->blend_row(half_disp, half_dst, NULL, hw, AIM_BLEND_NORMAL, 255);
                    }

                    if (doc->quick_mask && doc->sel_mask) {
                        const uint8_t *qm = doc->sel_mask + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                        for (int32_t i = 0; i < hw; i++) {
                            uint32_t masked = 255U - (uint32_t)qm[i * 2];
                            if (masked > 0U) {
                                uint32_t ta = div255_doc(masked * 140U);
                                uint32_t inv = 255U - ta;
                                half_disp[i].r = (uint8_t)div255_doc(220U * ta + half_disp[i].r * inv);
                                half_disp[i].g = (uint8_t)div255_doc( 28U * ta + half_disp[i].g * inv);
                                half_disp[i].b = (uint8_t)div255_doc( 36U * ta + half_disp[i].b * inv);
                            }
                        }
                    }

                    AimPixel *comp_row = doc->composite + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                    AimPixel *disp_row = doc->display   + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                    for (int32_t i = 0; i < hw; i++) {
                        int32_t x2 = i * 2;
                        comp_row[x2] = half_dst[i];
                        disp_row[x2] = half_disp[i];
                        if (x2 + 1 < tr.w) {
                            comp_row[x2 + 1] = half_dst[i];
                            disp_row[x2 + 1] = half_disp[i];
                        }
                    }

                    if (doc->native_display) {
                        aim_pack_rgba_row(half_nat, half_disp, hw, doc->native_fmt);
                        uint8_t *nrow = doc->native_display + (size_t)y * (size_t)doc->native_stride
                                      + (size_t)tr.x * (size_t)doc->native_bpp;
                        if (doc->native_bpp == 4) {
                            const uint32_t *s32 = (const uint32_t *)half_nat;
                            uint32_t *d32 = (uint32_t *)nrow;
                            for (int32_t i = 0; i < hw; i++) {
                                int32_t x2 = i * 2;
                                d32[x2] = s32[i];
                                if (x2 + 1 < tr.w) d32[x2 + 1] = s32[i];
                            }
                        } else if (doc->native_bpp == 2) {
                            const uint16_t *s16 = (const uint16_t *)half_nat;
                            uint16_t *d16 = (uint16_t *)nrow;
                            for (int32_t i = 0; i < hw; i++) {
                                int32_t x2 = i * 2;
                                d16[x2] = s16[i];
                                if (x2 + 1 < tr.w) d16[x2 + 1] = s16[i];
                            }
                        } else {
                            int32_t bpp = doc->native_bpp;
                            for (int32_t i = 0; i < hw; i++) {
                                int32_t x2 = i * 2;
                                memcpy(nrow + x2 * bpp, half_nat + i * bpp, (size_t)bpp);
                                if (x2 + 1 < tr.w) {
                                    memcpy(nrow + (x2 + 1) * bpp, half_nat + i * bpp, (size_t)bpp);
                                }
                            }
                        }
                    }

                    if (y + 1 < tr.y + tr.h) {
                        AimPixel *next_comp = doc->composite + (size_t)(y + 1) * (size_t)doc->width + (size_t)tr.x;
                        AimPixel *next_disp = doc->display   + (size_t)(y + 1) * (size_t)doc->width + (size_t)tr.x;
                        memcpy(next_comp, comp_row, (size_t)tr.w * sizeof(AimPixel));
                        memcpy(next_disp, disp_row, (size_t)tr.w * sizeof(AimPixel));
                        if (doc->native_display) {
                            uint8_t *nrow = doc->native_display + (size_t)y * (size_t)doc->native_stride
                                          + (size_t)tr.x * (size_t)doc->native_bpp;
                            uint8_t *next_nrow = doc->native_display + (size_t)(y + 1) * (size_t)doc->native_stride
                                               + (size_t)tr.x * (size_t)doc->native_bpp;
                            memcpy(next_nrow, nrow, (size_t)tr.w * (size_t)doc->native_bpp);
                        }
                    }
                }
                continue;
            }

            /* Fast direct path when split-cache reduces this tile to 1 active layer
             * (avoids extra scratch->composite copy), else use 2 KB L1 micro-bands
             * so multi-layer blending never thrashes Fast RAM. */
            bool has_above_work = (block_hi < doc->layer_count) &&
                                  (!use_above || doc->above_tile_state[ti] == 1);
            bool direct_fast = use_split && use_below &&
                               (block_hi - block_lo == 1) && !has_above_work;

            if (direct_fast) {
                for (int32_t y = tr.y; y < tr.y + tr.h; y += y_step) {
                    AimPixel *dst_row = doc->composite + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                    const AimPixel *src_row = doc->below_cache + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                    memcpy(dst_row, src_row, (size_t)tr.w * sizeof(AimPixel));
                }
                composite_single_layer_ex(doc->composite, doc->width, 0, 0,
                                          doc, block_lo, tr, ops, y_step);

                for (int32_t y = tr.y; y < tr.y + tr.h; y += y_step) {
                    const AimPixel *comp_row = doc->composite + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                    AimPixel *disp_row = doc->display + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                    if (doc->show_checkerboard) {
                        ops->composite_checker_row(disp_row, comp_row, tr.w, tr.x, y);
                    } else {
                        for (int32_t x = 0; x < tr.w; x++) disp_row[x] = doc->backdrop_color;
                        ops->blend_row(disp_row, comp_row, NULL, tr.w, AIM_BLEND_NORMAL, 255);
                    }
                    if (doc->quick_mask && doc->sel_mask) {
                        const uint8_t *qm = doc->sel_mask + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                        for (int32_t x = 0; x < tr.w; x++) {
                            uint32_t masked = 255U - (uint32_t)qm[x];
                            if (masked > 0U) {
                                uint32_t ta = div255_doc(masked * 140U);
                                uint32_t inv = 255U - ta;
                                disp_row[x].r = (uint8_t)div255_doc(220U * ta + disp_row[x].r * inv);
                                disp_row[x].g = (uint8_t)div255_doc( 28U * ta + disp_row[x].g * inv);
                                disp_row[x].b = (uint8_t)div255_doc( 36U * ta + disp_row[x].b * inv);
                            }
                        }
                    }
                    if (doc->native_display) {
                        uint8_t *nrow = doc->native_display + (size_t)y * (size_t)doc->native_stride
                                      + (size_t)tr.x * (size_t)doc->native_bpp;
                        aim_pack_rgba_row(nrow, disp_row, tr.w, doc->native_fmt);
                    }
                    if (y_step == 2 && y + 1 < tr.y + tr.h) {
                        AimPixel *next_comp = doc->composite + (size_t)(y + 1) * (size_t)doc->width + (size_t)tr.x;
                        AimPixel *next_disp = doc->display + (size_t)(y + 1) * (size_t)doc->width + (size_t)tr.x;
                        memcpy(next_comp, comp_row, (size_t)tr.w * sizeof(AimPixel));
                        memcpy(next_disp, disp_row, (size_t)tr.w * sizeof(AimPixel));
                        if (doc->native_display) {
                            uint8_t *nrow = doc->native_display + (size_t)y * (size_t)doc->native_stride
                                          + (size_t)tr.x * (size_t)doc->native_bpp;
                            uint8_t *next_nrow = doc->native_display + (size_t)(y + 1) * (size_t)doc->native_stride
                                               + (size_t)tr.x * (size_t)doc->native_bpp;
                            memcpy(next_nrow, nrow, (size_t)tr.w * (size_t)doc->native_bpp);
                        }
                    }
                }
            } else {
                /* Composite in 32x16 (2 KB) L1-resident bands so intermediate blends never touch Fast RAM */
                for (int32_t by = tr.y; by < tr.y + tr.h; by += AIM_L1_BAND_H) {
                    int32_t bh = (tr.y + tr.h) - by;
                    if (bh > AIM_L1_BAND_H) bh = AIM_L1_BAND_H;
                    AimRect sub = aim_rect_make(tr.x, by, tr.w, bh);
                    int32_t sw = sub.w;

                    if (use_split) {
                        if (use_below) {
                            for (int32_t y = sub.y; y < sub.y + sub.h; y += y_step) {
                                AimPixel *drow = l1_scratch + (size_t)(y - sub.y) * (size_t)sw;
                                const AimPixel *srow = doc->below_cache + (size_t)y * (size_t)doc->width + (size_t)sub.x;
                                memcpy(drow, srow, (size_t)sw * sizeof(AimPixel));
                            }
                        } else {
                            composite_layer_range_ex(l1_scratch, sw, sub.x, sub.y, doc,
                                                     0, block_lo, sub, ops, true, y_step);
                        }

                        /* Active dependency block [block_lo .. block_hi) */
                        composite_layer_range_ex(l1_scratch, sw, sub.x, sub.y, doc,
                                                 block_lo, block_hi, sub, ops, false, y_step);

                        /* Layers above active block [block_hi .. layer_count) */
                        if (block_hi < doc->layer_count) {
                            if (use_above) {
                                if (doc->above_tile_state[ti] == 1) {
                                    for (int32_t y = sub.y; y < sub.y + sub.h; y += y_step) {
                                        AimPixel *drow = l1_scratch + (size_t)(y - sub.y) * (size_t)sw;
                                        const AimPixel *srow = doc->above_cache + (size_t)y * (size_t)doc->width + (size_t)sub.x;
                                        ops->blend_row(drow, srow, NULL, sw, AIM_BLEND_NORMAL, 255);
                                    }
                                }
                            } else {
                                composite_layer_range_ex(l1_scratch, sw, sub.x, sub.y, doc,
                                                         block_hi, doc->layer_count, sub, ops, false, y_step);
                            }
                        }
                    } else {
                        composite_layer_range_ex(l1_scratch, sw, sub.x, sub.y, doc,
                                                 0, doc->layer_count, sub, ops, true, y_step);
                    }

                    /* Flush L1 micro-band once to composite, display, and native_display */
                    for (int32_t y = sub.y; y < sub.y + sub.h; y += y_step) {
                        const AimPixel *src_row = l1_scratch + (size_t)(y - sub.y) * (size_t)sw;
                        AimPixel *comp_row = doc->composite + (size_t)y * (size_t)doc->width + (size_t)sub.x;
                        memcpy(comp_row, src_row, (size_t)sw * sizeof(AimPixel));

                        AimPixel *disp_row = doc->display + (size_t)y * (size_t)doc->width + (size_t)sub.x;
                        if (doc->show_checkerboard) {
                            ops->composite_checker_row(disp_row, src_row, sw, sub.x, y);
                        } else {
                            for (int32_t x = 0; x < sw; x++) disp_row[x] = doc->backdrop_color;
                            ops->blend_row(disp_row, src_row, NULL, sw, AIM_BLEND_NORMAL, 255);
                        }
                        if (doc->quick_mask && doc->sel_mask) {
                            const uint8_t *qm = doc->sel_mask + (size_t)y * (size_t)doc->width + (size_t)sub.x;
                            for (int32_t x = 0; x < sw; x++) {
                                uint32_t masked = 255U - (uint32_t)qm[x];
                                if (masked > 0U) {
                                    uint32_t ta = div255_doc(masked * 140U);
                                    uint32_t inv = 255U - ta;
                                    disp_row[x].r = (uint8_t)div255_doc(220U * ta + disp_row[x].r * inv);
                                    disp_row[x].g = (uint8_t)div255_doc( 28U * ta + disp_row[x].g * inv);
                                    disp_row[x].b = (uint8_t)div255_doc( 36U * ta + disp_row[x].b * inv);
                                }
                            }
                        }
                        if (doc->native_display) {
                            uint8_t *nrow = doc->native_display + (size_t)y * (size_t)doc->native_stride
                                          + (size_t)sub.x * (size_t)doc->native_bpp;
                            aim_pack_rgba_row(nrow, disp_row, sw, doc->native_fmt);
                        }
                        if (y_step == 2 && y + 1 < sub.y + sub.h) {
                            AimPixel *next_comp = doc->composite + (size_t)(y + 1) * (size_t)doc->width + (size_t)sub.x;
                            AimPixel *next_disp = doc->display + (size_t)(y + 1) * (size_t)doc->width + (size_t)sub.x;
                            memcpy(next_comp, src_row, (size_t)sw * sizeof(AimPixel));
                            memcpy(next_disp, disp_row, (size_t)sw * sizeof(AimPixel));
                            if (doc->native_display) {
                                uint8_t *nrow = doc->native_display + (size_t)y * (size_t)doc->native_stride
                                              + (size_t)sub.x * (size_t)doc->native_bpp;
                                uint8_t *next_nrow = doc->native_display + (size_t)(y + 1) * (size_t)doc->native_stride
                                                   + (size_t)sub.x * (size_t)doc->native_bpp;
                                memcpy(next_nrow, nrow, (size_t)sw * (size_t)doc->native_bpp);
                            }
                        }
                    }
                }
            }
        }
    }

    if (!is_clipped ||
        (r.x <= full_dirty.x && r.y <= full_dirty.y &&
         r.x + r.w >= full_dirty.x + full_dirty.w &&
         r.y + r.h >= full_dirty.y + full_dirty.h)) {
        doc->dirty = aim_rect_make(0, 0, 0, 0);
    } else if (doc->tile_dirty && tcnt > 0) {
        bool any_dirty = false;
        for (size_t i = 0; i < tcnt; i++) {
            if (doc->tile_dirty[i]) { any_dirty = true; break; }
        }
        if (!any_dirty) {
            doc->dirty = aim_rect_make(0, 0, 0, 0);
        }
    }
    return r;
}

AimRect aim_doc_composite_viewport(AimDocument *doc, AimRect clip_rect, bool half_y) {
    return aim_doc_composite_viewport_ex(doc, clip_rect, false, half_y);
}

AimRect aim_doc_composite(AimDocument *doc) {
    return aim_doc_composite_viewport_ex(doc, aim_rect_make(0, 0, 0, 0), false, false);
}

/* ---------- Screen-Native RTG Pixel Format Packing (Module 8.1) ---------- */
#if defined(__mc68000__) || defined(__m68k__)
extern void aim_m68k_pack_argb32_row(uint8_t *dst, const AimPixel *src, int32_t count);
extern void aim_m68k_pack_bgra32_row(uint8_t *dst, const AimPixel *src, int32_t count);
extern void aim_m68k_pack_rgb16_row(uint8_t *dst, const AimPixel *src, int32_t count);
extern void aim_m68k_pack_rgb16pc_row(uint8_t *dst, const AimPixel *src, int32_t count);
#endif

int32_t aim_native_pixfmt_bpp(AimNativePixFmt fmt) {
    switch (fmt) {
        case AIM_PIXFMT_RGBA32:
        case AIM_PIXFMT_ARGB32:
        case AIM_PIXFMT_BGRA32:
            return 4;
        case AIM_PIXFMT_RGB24:
        case AIM_PIXFMT_BGR24:
            return 3;
        case AIM_PIXFMT_RGB16:
        case AIM_PIXFMT_RGB16PC:
        case AIM_PIXFMT_BGR16:
        case AIM_PIXFMT_BGR16PC:
        case AIM_PIXFMT_RGB15:
        case AIM_PIXFMT_RGB15PC:
        case AIM_PIXFMT_BGR15:
        case AIM_PIXFMT_BGR15PC:
            return 2;
        default:
            return 0;
    }
}

const char *aim_native_pixfmt_name(AimNativePixFmt fmt) {
    switch (fmt) {
        case AIM_PIXFMT_RGBA32:  return "RGBA32";
        case AIM_PIXFMT_ARGB32:  return "ARGB32";
        case AIM_PIXFMT_BGRA32:  return "BGRA32";
        case AIM_PIXFMT_RGB24:   return "RGB24";
        case AIM_PIXFMT_BGR24:   return "BGR24";
        case AIM_PIXFMT_RGB16:   return "RGB16";
        case AIM_PIXFMT_RGB16PC: return "RGB16PC";
        case AIM_PIXFMT_BGR16:   return "BGR16";
        case AIM_PIXFMT_BGR16PC: return "BGR16PC";
        case AIM_PIXFMT_RGB15:   return "RGB15";
        case AIM_PIXFMT_RGB15PC: return "RGB15PC";
        case AIM_PIXFMT_BGR15:   return "BGR15";
        case AIM_PIXFMT_BGR15PC: return "BGR15PC";
        default:                 return "None (Fallback)";
    }
}

void aim_pack_rgba_row(uint8_t *dst, const AimPixel *src, int32_t count, AimNativePixFmt fmt) {
    if (!dst || !src || count <= 0) return;

#if defined(__mc68000__) || defined(__m68k__)
    if (fmt == AIM_PIXFMT_ARGB32)  { aim_m68k_pack_argb32_row(dst, src, count);  return; }
    if (fmt == AIM_PIXFMT_BGRA32)  { aim_m68k_pack_bgra32_row(dst, src, count);  return; }
    if (fmt == AIM_PIXFMT_RGB16)   { aim_m68k_pack_rgb16_row(dst, src, count);   return; }
    if (fmt == AIM_PIXFMT_RGB16PC) { aim_m68k_pack_rgb16pc_row(dst, src, count); return; }
#endif

    switch (fmt) {
        case AIM_PIXFMT_RGBA32:
            memcpy(dst, src, (size_t)count * 4U);
            break;
        case AIM_PIXFMT_ARGB32:
            for (int32_t i = 0; i < count; i++) {
                dst[0] = src[i].a;
                dst[1] = src[i].r;
                dst[2] = src[i].g;
                dst[3] = src[i].b;
                dst += 4;
            }
            break;
        case AIM_PIXFMT_BGRA32:
            for (int32_t i = 0; i < count; i++) {
                dst[0] = src[i].b;
                dst[1] = src[i].g;
                dst[2] = src[i].r;
                dst[3] = src[i].a;
                dst += 4;
            }
            break;
        case AIM_PIXFMT_RGB24:
            for (int32_t i = 0; i < count; i++) {
                dst[0] = src[i].r;
                dst[1] = src[i].g;
                dst[2] = src[i].b;
                dst += 3;
            }
            break;
        case AIM_PIXFMT_BGR24:
            for (int32_t i = 0; i < count; i++) {
                dst[0] = src[i].b;
                dst[1] = src[i].g;
                dst[2] = src[i].r;
                dst += 3;
            }
            break;
        case AIM_PIXFMT_RGB16:
            for (int32_t i = 0; i < count; i++) {
                uint16_t v = (uint16_t)((((uint16_t)src[i].r & 0xF8U) << 8) |
                                        (((uint16_t)src[i].g & 0xFCU) << 3) |
                                        ((uint16_t)src[i].b >> 3));
                dst[0] = (uint8_t)(v >> 8);
                dst[1] = (uint8_t)(v & 0xFFU);
                dst += 2;
            }
            break;
        case AIM_PIXFMT_RGB16PC:
            for (int32_t i = 0; i < count; i++) {
                uint16_t v = (uint16_t)((((uint16_t)src[i].r & 0xF8U) << 8) |
                                        (((uint16_t)src[i].g & 0xFCU) << 3) |
                                        ((uint16_t)src[i].b >> 3));
                dst[0] = (uint8_t)(v & 0xFFU);
                dst[1] = (uint8_t)(v >> 8);
                dst += 2;
            }
            break;
        case AIM_PIXFMT_BGR16:
            for (int32_t i = 0; i < count; i++) {
                uint16_t v = (uint16_t)((((uint16_t)src[i].b & 0xF8U) << 8) |
                                        (((uint16_t)src[i].g & 0xFCU) << 3) |
                                        ((uint16_t)src[i].r >> 3));
                dst[0] = (uint8_t)(v >> 8);
                dst[1] = (uint8_t)(v & 0xFFU);
                dst += 2;
            }
            break;
        case AIM_PIXFMT_BGR16PC:
            for (int32_t i = 0; i < count; i++) {
                uint16_t v = (uint16_t)((((uint16_t)src[i].b & 0xF8U) << 8) |
                                        (((uint16_t)src[i].g & 0xFCU) << 3) |
                                        ((uint16_t)src[i].r >> 3));
                dst[0] = (uint8_t)(v & 0xFFU);
                dst[1] = (uint8_t)(v >> 8);
                dst += 2;
            }
            break;
        case AIM_PIXFMT_RGB15:
            for (int32_t i = 0; i < count; i++) {
                uint16_t v = (uint16_t)((((uint16_t)src[i].r & 0xF8U) << 7) |
                                        (((uint16_t)src[i].g & 0xF8U) << 2) |
                                        ((uint16_t)src[i].b >> 3));
                dst[0] = (uint8_t)(v >> 8);
                dst[1] = (uint8_t)(v & 0xFFU);
                dst += 2;
            }
            break;
        case AIM_PIXFMT_RGB15PC:
            for (int32_t i = 0; i < count; i++) {
                uint16_t v = (uint16_t)((((uint16_t)src[i].r & 0xF8U) << 7) |
                                        (((uint16_t)src[i].g & 0xF8U) << 2) |
                                        ((uint16_t)src[i].b >> 3));
                dst[0] = (uint8_t)(v & 0xFFU);
                dst[1] = (uint8_t)(v >> 8);
                dst += 2;
            }
            break;
        case AIM_PIXFMT_BGR15:
            for (int32_t i = 0; i < count; i++) {
                uint16_t v = (uint16_t)((((uint16_t)src[i].b & 0xF8U) << 7) |
                                        (((uint16_t)src[i].g & 0xF8U) << 2) |
                                        ((uint16_t)src[i].r >> 3));
                dst[0] = (uint8_t)(v >> 8);
                dst[1] = (uint8_t)(v & 0xFFU);
                dst += 2;
            }
            break;
        case AIM_PIXFMT_BGR15PC:
            for (int32_t i = 0; i < count; i++) {
                uint16_t v = (uint16_t)((((uint16_t)src[i].b & 0xF8U) << 7) |
                                        (((uint16_t)src[i].g & 0xF8U) << 2) |
                                        ((uint16_t)src[i].r >> 3));
                dst[0] = (uint8_t)(v & 0xFFU);
                dst[1] = (uint8_t)(v >> 8);
                dst += 2;
            }
            break;
        default:
            break;
    }
}

bool aim_doc_set_native_format(AimDocument *doc, AimNativePixFmt fmt) {
    if (!doc) return false;
    if (fmt == AIM_PIXFMT_NONE || fmt == AIM_PIXFMT_RGBA32) {
        free(doc->native_display);
        doc->native_display = NULL;
        doc->native_fmt     = fmt;
        doc->native_bpp     = aim_native_pixfmt_bpp(fmt);
        doc->native_stride  = doc->width * doc->native_bpp;
        return true;
    }
    int32_t bpp = aim_native_pixfmt_bpp(fmt);
    if (bpp <= 0) return false;
    if (doc->native_fmt == fmt && doc->native_display &&
        doc->native_bpp == bpp && doc->native_stride == doc->width * bpp) {
        return true;
    }
    size_t sz = (size_t)doc->width * (size_t)doc->height * (size_t)bpp;
    uint8_t *buf = (uint8_t *)malloc(sz > 0 ? sz : 1U);
    if (!buf) {
        free(doc->native_display);
        doc->native_display = NULL;
        doc->native_fmt     = fmt; /* Remember requested fmt so caller doesn't retry malloc every frame */
        doc->native_bpp     = 0;
        doc->native_stride  = 0;
        return false;
    }
    free(doc->native_display);
    doc->native_display = buf;
    doc->native_fmt     = fmt;
    doc->native_bpp     = bpp;
    doc->native_stride  = doc->width * bpp;
    if (doc->display && doc->width > 0 && doc->height > 0) {
        /* Pack only clean tiles; dirty tiles pack themselves row-by-row lazily when composited */
        if (doc->tile_dirty && doc->tile_cols > 0 && doc->tile_rows > 0) {
            for (int32_t ty = 0; ty < doc->tile_rows; ty++) {
                int32_t y0 = ty << AIM_TILE_SHIFT;
                int32_t y1 = y0 + AIM_TILE_SIZE;
                if (y1 > doc->height) y1 = doc->height;
                for (int32_t tx = 0; tx < doc->tile_cols; tx++) {
                    if (doc->tile_dirty[(size_t)ty * (size_t)doc->tile_cols + (size_t)tx]) continue;
                    int32_t x0 = tx << AIM_TILE_SHIFT;
                    int32_t tw = doc->width - x0;
                    if (tw > AIM_TILE_SIZE) tw = AIM_TILE_SIZE;
                    for (int32_t y = y0; y < y1; y++) {
                        aim_pack_rgba_row(doc->native_display + (size_t)y * (size_t)doc->native_stride
                                                              + (size_t)x0 * (size_t)bpp,
                                          doc->display + (size_t)y * (size_t)doc->width + (size_t)x0,
                                          tw, fmt);
                    }
                }
            }
        } else {
            for (int32_t y = 0; y < doc->height; y++) {
                aim_pack_rgba_row(doc->native_display + (size_t)y * (size_t)doc->native_stride,
                                  doc->display + (size_t)y * (size_t)doc->width,
                                  doc->width, fmt);
            }
        }
    }
    return true;
}

/* ---------- Selection Mask Operations ---------- */
void aim_doc_clear_selection(AimDocument *doc) {
    if (!doc) return;
    if (doc->sel_mask) {
        memset(doc->sel_mask, 0, (size_t)doc->width * (size_t)doc->height);
    }
    doc->has_selection = false;
    doc->selection = aim_rect_make(0, 0, 0, 0);
}

void aim_doc_set_selection(AimDocument *doc, AimRect rect) {
    if (!doc || !doc->sel_mask) return;
    AimRect c = aim_rect_clip(rect, doc->width, doc->height);
    memset(doc->sel_mask, 0, (size_t)doc->width * (size_t)doc->height);
    if (aim_rect_empty(c)) {
        doc->has_selection = false;
        doc->selection = aim_rect_make(0, 0, 0, 0);
        return;
    }
    for (int32_t y = c.y; y < c.y + c.h; y++) {
        memset(doc->sel_mask + (size_t)y * (size_t)doc->width + (size_t)c.x, 255, (size_t)c.w);
    }
    doc->has_selection = true;
    doc->selection = c;
}

void aim_doc_sel_all(AimDocument *doc) {
    if (!doc) return;
    aim_doc_set_selection(doc, aim_rect_make(0, 0, doc->width, doc->height));
}

void aim_doc_sel_ellipse(AimDocument *doc, AimRect bounds) {
    if (!doc || !doc->sel_mask) return;
    if (bounds.w < 0) { bounds.x += bounds.w; bounds.w = -bounds.w; }
    if (bounds.h < 0) { bounds.y += bounds.h; bounds.h = -bounds.h; }
    memset(doc->sel_mask, 0, (size_t)doc->width * (size_t)doc->height);
    if (bounds.w < 2 || bounds.h < 2) {
        doc->has_selection = false;
        doc->selection = aim_rect_make(0, 0, 0, 0);
        return;
    }

    AimRect c = aim_rect_clip(bounds, doc->width, doc->height);
    if (aim_rect_empty(c)) {
        doc->has_selection = false;
        doc->selection = aim_rect_make(0, 0, 0, 0);
        return;
    }

    /* Integer fixed-point ellipse test: ((2x - cx2)/w)^2 + ((2y - cy2)/h)^2 <= 1 */
    int64_t cx2 = (int64_t)bounds.x * 2 + bounds.w - 1;
    int64_t cy2 = (int64_t)bounds.y * 2 + bounds.h - 1;
    int64_t rw = bounds.w;
    int64_t rh = bounds.h;
    int64_t rw2 = rw * rw;
    int64_t rh2 = rh * rh;
    int64_t rhs = rw2 * rh2;

    for (int32_t y = c.y; y < c.y + c.h; y++) {
        int64_t dy = (int64_t)y * 2 - cy2;
        int64_t term_y = dy * dy * rw2;
        uint8_t *row = doc->sel_mask + (size_t)y * (size_t)doc->width;
        for (int32_t x = c.x; x < c.x + c.w; x++) {
            int64_t dx = (int64_t)x * 2 - cx2;
            int64_t lhs = dx * dx * rh2 + term_y;
            if (lhs <= rhs) {
                row[x] = 255;
            }
        }
    }
    sel_recompute_bounds(doc);
}

void aim_doc_sel_polygon(AimDocument *doc, const AimPoint *pts, int32_t count) {
    if (!doc || !doc->sel_mask || !pts || count < 3) {
        if (doc) aim_doc_clear_selection(doc);
        return;
    }
    memset(doc->sel_mask, 0, (size_t)doc->width * (size_t)doc->height);

    int32_t min_y = doc->height, max_y = -1;
    for (int32_t i = 0; i < count; i++) {
        if (pts[i].y < min_y) min_y = pts[i].y;
        if (pts[i].y > max_y) max_y = pts[i].y;
    }
    if (min_y < 0) min_y = 0;
    if (max_y >= doc->height) max_y = doc->height - 1;
    if (max_y < min_y) {
        doc->has_selection = false;
        doc->selection = aim_rect_make(0, 0, 0, 0);
        return;
    }

    int32_t *nodes = (int32_t *)malloc((size_t)count * sizeof(int32_t));
    if (!nodes) return;

    /* Even-odd scanline polygon fill (pure integer!) */
    for (int32_t y = min_y; y <= max_y; y++) {
        int32_t n = 0;
        for (int32_t i = 0, j = count - 1; i < count; j = i++) {
            int32_t yi = pts[i].y, yj = pts[j].y;
            if ((yi < y && yj >= y) || (yj < y && yi >= y)) {
                int32_t xi = pts[i].x, xj = pts[j].x;
                int32_t ix = xi + ((y - yi) * (xj - xi)) / (yj - yi);
                nodes[n++] = ix;
            }
        }
        /* Insertion sort intersections */
        for (int32_t i = 1; i < n; i++) {
            int32_t key = nodes[i], k = i - 1;
            while (k >= 0 && nodes[k] > key) {
                nodes[k + 1] = nodes[k];
                k--;
            }
            nodes[k + 1] = key;
        }
        uint8_t *row = doc->sel_mask + (size_t)y * (size_t)doc->width;
        for (int32_t i = 0; i + 1 < n; i += 2) {
            int32_t x0 = nodes[i];
            int32_t x1 = nodes[i + 1];
            if (x0 < 0) x0 = 0;
            if (x1 >= doc->width) x1 = doc->width - 1;
            for (int32_t x = x0; x <= x1; x++) row[x] = 255;
        }
    }
    free(nodes);
    sel_recompute_bounds(doc);
}

static bool pix_within_tol(AimPixel a, AimPixel b, uint8_t tol) {
    int32_t dr = (int32_t)a.r - (int32_t)b.r; if (dr < 0) dr = -dr;
    int32_t dg = (int32_t)a.g - (int32_t)b.g; if (dg < 0) dg = -dg;
    int32_t db = (int32_t)a.b - (int32_t)b.b; if (db < 0) db = -db;
    int32_t da = (int32_t)a.a - (int32_t)b.a; if (da < 0) da = -da;
    return dr <= tol && dg <= tol && db <= tol && da <= tol;
}

void aim_doc_sel_magic_wand(AimDocument *doc, int32_t x, int32_t y,
                            uint8_t tolerance, bool sample_merged) {
    if (!doc || !doc->sel_mask) return;
    if (x < 0 || y < 0 || x >= doc->width || y >= doc->height) return;

    AimLayer *act = aim_doc_active_layer(doc);
    if (!sample_merged && !act) return;

    AimPixel seed = aim_rgba(0, 0, 0, 0);
    if (sample_merged) {
        aim_doc_composite(doc);
        seed = aim_doc_sample_pixel(doc, x, y);
    } else {
        aim_layer_get_pixel(act, x, y, &seed);
    }

    size_t count = (size_t)doc->width * (size_t)doc->height;
    memset(doc->sel_mask, 0, count);

    int32_t *sx = (int32_t *)malloc(count * sizeof(int32_t));
    int32_t *sy = (int32_t *)malloc(count * sizeof(int32_t));
    if (!sx || !sy) { free(sx); free(sy); return; }

    size_t sp = 0;
    sx[sp] = x; sy[sp] = y; sp++;
    doc->sel_mask[(size_t)y * (size_t)doc->width + (size_t)x] = 255;

    while (sp > 0) {
        sp--;
        int32_t cx = sx[sp], cy = sy[sp];
        const int32_t nx[4] = { cx - 1, cx + 1, cx, cx };
        const int32_t ny[4] = { cy, cy, cy - 1, cy + 1 };
        for (int k = 0; k < 4; k++) {
            int32_t px = nx[k], py = ny[k];
            if (px < 0 || py < 0 || px >= doc->width || py >= doc->height) continue;
            size_t idx = (size_t)py * (size_t)doc->width + (size_t)px;
            if (doc->sel_mask[idx]) continue;

            AimPixel cur = aim_rgba(0, 0, 0, 0);
            if (sample_merged) cur = aim_doc_sample_pixel(doc, px, py);
            else aim_layer_get_pixel(act, px, py, &cur);

            if (!pix_within_tol(cur, seed, tolerance)) continue;
            doc->sel_mask[idx] = 255;
            sx[sp] = px; sy[sp] = py; sp++;
        }
    }

    free(sx);
    free(sy);
    sel_recompute_bounds(doc);
}

void aim_doc_sel_invert(AimDocument *doc) {
    if (!doc || !doc->sel_mask) return;
    size_t count = (size_t)doc->width * (size_t)doc->height;
    for (size_t i = 0; i < count; i++) {
        doc->sel_mask[i] = (uint8_t)(255U - doc->sel_mask[i]);
    }
    sel_recompute_bounds(doc);
}

void aim_doc_sel_feather(AimDocument *doc, int32_t radius_fp8) {
    if (!doc || !doc->sel_mask || !doc->has_selection || radius_fp8 <= 0) return;
    size_t count = (size_t)doc->width * (size_t)doc->height;
    uint8_t *tmp = (uint8_t *)malloc(count);
    if (!tmp) return;
    const AimMathOps *ops = aim_math_get();
    ops->gaussian_blur_u8_h(tmp, doc->sel_mask, doc->width, doc->height, radius_fp8);
    ops->gaussian_blur_u8_v(doc->sel_mask, tmp, doc->width, doc->height, radius_fp8);
    free(tmp);
    sel_recompute_bounds(doc);
}

void aim_doc_sel_recompute_bounds(AimDocument *doc) {
    if (!doc || !doc->sel_mask) return;
    sel_recompute_bounds(doc);
}

void aim_doc_sel_combine(AimDocument *doc, const uint8_t *base_mask, AimSelOp op) {
    if (!doc || !doc->sel_mask || !base_mask || op == AIM_SEL_REPLACE) return;
    size_t count = (size_t)doc->width * (size_t)doc->height;
    uint8_t *cur = doc->sel_mask;
    if (op == AIM_SEL_ADD) {
        for (size_t i = 0; i < count; i++) {
            if (base_mask[i] > cur[i]) cur[i] = base_mask[i];
        }
    } else if (op == AIM_SEL_SUBTRACT) {
        for (size_t i = 0; i < count; i++) {
            cur[i] = (base_mask[i] > cur[i]) ? (uint8_t)(base_mask[i] - cur[i]) : 0U;
        }
    } else if (op == AIM_SEL_INTERSECT) {
        for (size_t i = 0; i < count; i++) {
            cur[i] = (base_mask[i] < cur[i]) ? base_mask[i] : cur[i];
        }
    }
    sel_recompute_bounds(doc);
}

static void sel_morph_pass(uint8_t *dst, const uint8_t *src, int32_t w, int32_t h,
                           int32_t rad, bool dilate) {
    /* Separable horizontal + vertical morphological max (dilate) / min (erode) */
    uint8_t *tmp = (uint8_t *)malloc((size_t)w * (size_t)h);
    if (!tmp) return;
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

void aim_doc_sel_grow(AimDocument *doc, int32_t px) {
    if (!doc || !doc->sel_mask || !doc->has_selection || px <= 0) return;
    if (px > 64) px = 64;
    size_t cnt = (size_t)doc->width * (size_t)doc->height;
    uint8_t *src = (uint8_t *)malloc(cnt);
    if (!src) return;
    memcpy(src, doc->sel_mask, cnt);
    sel_morph_pass(doc->sel_mask, src, doc->width, doc->height, px, true);
    free(src);
    sel_recompute_bounds(doc);
}

void aim_doc_sel_shrink(AimDocument *doc, int32_t px) {
    if (!doc || !doc->sel_mask || !doc->has_selection || px <= 0) return;
    if (px > 64) px = 64;
    size_t cnt = (size_t)doc->width * (size_t)doc->height;
    uint8_t *src = (uint8_t *)malloc(cnt);
    if (!src) return;
    memcpy(src, doc->sel_mask, cnt);
    sel_morph_pass(doc->sel_mask, src, doc->width, doc->height, px, false);
    free(src);
    sel_recompute_bounds(doc);
}

void aim_doc_sel_border(AimDocument *doc, int32_t width_px) {
    if (!doc || !doc->sel_mask || !doc->has_selection || width_px <= 0) return;
    if (width_px > 64) width_px = 64;
    size_t cnt = (size_t)doc->width * (size_t)doc->height;
    uint8_t *outer = (uint8_t *)malloc(cnt);
    uint8_t *inner = (uint8_t *)malloc(cnt);
    if (!outer || !inner) { free(outer); free(inner); return; }
    int32_t r_out = (width_px + 1) / 2;
    int32_t r_in  = width_px / 2;
    if (r_in < 1) r_in = 1;
    sel_morph_pass(outer, doc->sel_mask, doc->width, doc->height, r_out, true);
    sel_morph_pass(inner, doc->sel_mask, doc->width, doc->height, r_in, false);
    for (size_t i = 0; i < cnt; i++) {
        doc->sel_mask[i] = (outer[i] > inner[i]) ? (uint8_t)(outer[i] - inner[i]) : 0U;
    }
    free(outer);
    free(inner);
    sel_recompute_bounds(doc);
}

bool aim_doc_set_layer_style(AimDocument *doc, int32_t index, const AimLayerStyle *style, bool record_undo) {
    if (!doc || !style || index < 0 || index >= doc->layer_count) return false;
    AimLayer *l = doc->layers[index];
    if (!l || l->is_group || l->adj_kind != AIM_ADJ_NONE) return false;

    bool rec = record_undo ? aim_doc_undo_begin_snapshot(doc, "Layer Style") : false;
    l->style = *style;
    aim_layer_invalidate_style(l);
    doc->modified = true;
    aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);
    if (rec) aim_doc_undo_commit(doc);
    return true;
}

bool aim_doc_stroke_selection(AimDocument *doc, int32_t width_px, uint8_t position,
                              AimPixel color, uint8_t opacity) {
    if (!doc || !doc->has_selection || !doc->sel_mask || width_px < 1 || opacity == 0) return false;
    AimLayer *l = aim_doc_active_layer(doc);
    if (!l || l->locked || l->is_group || l->adj_kind != AIM_ADJ_NONE) return false;
    if (width_px > 64) width_px = 64;

    int32_t dw = doc->width, dh = doc->height;
    size_t cnt = (size_t)dw * (size_t)dh;
    uint8_t *ring = (uint8_t *)calloc(cnt, 1);
    uint8_t *outer = (uint8_t *)malloc(cnt);
    uint8_t *inner = (uint8_t *)malloc(cnt);
    if (!ring || !outer || !inner) {
        free(ring); free(outer); free(inner);
        return false;
    }

    if (position == 0) { /* Outside */
        sel_morph_pass(outer, doc->sel_mask, dw, dh, width_px, true);
        for (size_t i = 0; i < cnt; i++) {
            ring[i] = (outer[i] > doc->sel_mask[i]) ? (uint8_t)(outer[i] - doc->sel_mask[i]) : 0U;
        }
    } else if (position == 2) { /* Inside */
        sel_morph_pass(inner, doc->sel_mask, dw, dh, width_px, false);
        for (size_t i = 0; i < cnt; i++) {
            ring[i] = (doc->sel_mask[i] > inner[i]) ? (uint8_t)(doc->sel_mask[i] - inner[i]) : 0U;
        }
    } else { /* Center */
        int32_t r_out = (width_px + 1) / 2;
        int32_t r_in  = width_px / 2;
        sel_morph_pass(outer, doc->sel_mask, dw, dh, r_out, true);
        if (r_in > 0) sel_morph_pass(inner, doc->sel_mask, dw, dh, r_in, false);
        else          memcpy(inner, doc->sel_mask, cnt);
        for (size_t i = 0; i < cnt; i++) {
            ring[i] = (outer[i] > inner[i]) ? (uint8_t)(outer[i] - inner[i]) : 0U;
        }
    }
    free(outer);
    free(inner);

    /* Compute tight dirty bounds of the stroke ring */
    int32_t min_x = dw, min_y = dh, max_x = -1, max_y = -1;
    for (int32_t y = 0; y < dh; y++) {
        const uint8_t *rrow = ring + (size_t)y * (size_t)dw;
        for (int32_t x = 0; x < dw; x++) {
            if (rrow[x] > 0U) {
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
                if (y < min_y) min_y = y;
                if (y > max_y) max_y = y;
            }
        }
    }
    if (max_x < min_x || max_y < min_y) {
        free(ring);
        return false;
    }

    AimRect dirty = aim_rect_make(min_x, min_y, max_x - min_x + 1, max_y - min_y + 1);
    aim_doc_undo_begin_region(doc, doc->active_layer, dirty, "Stroke Selection");
    for (int32_t y = dirty.y; y < dirty.y + dirty.h; y++) {
        int32_t ly = y - l->offset_y;
        if (ly < 0 || ly >= l->height) continue;
        AimPixel *drow = l->pixels + (size_t)ly * (size_t)l->width;
        const uint8_t *rrow = ring + (size_t)y * (size_t)dw;
        for (int32_t x = dirty.x; x < dirty.x + dirty.w; x++) {
            uint32_t sa = rrow[x];
            if (sa == 0U) continue;
            int32_t lx = x - l->offset_x;
            if (lx < 0 || lx >= l->width) continue;
            if (opacity < 255U) sa = div255_doc(sa * (uint32_t)opacity);
            if (color.a < 255U) sa = div255_doc(sa * (uint32_t)color.a);
            if (sa == 0U) continue;

            AimPixel *dst = &drow[lx];
            if (l->alpha_locked && dst->a == 0U) continue;
            uint32_t da = dst->a;
            if (da == 0U || sa == 255U) {
                uint8_t oa = l->alpha_locked ? dst->a : (uint8_t)sa;
                *dst = aim_rgba(color.r, color.g, color.b, oa);
            } else {
                uint32_t inv = 255U - sa;
                uint32_t wd = div255_doc(da * inv);
                uint32_t oa = sa + wd;
                if (oa > 0U) {
                    dst->r = (uint8_t)((color.r * sa + dst->r * wd + (oa >> 1)) / oa);
                    dst->g = (uint8_t)((color.g * sa + dst->g * wd + (oa >> 1)) / oa);
                    dst->b = (uint8_t)((color.b * sa + dst->b * wd + (oa >> 1)) / oa);
                    if (!l->alpha_locked) dst->a = oa > 255U ? 255U : (uint8_t)oa;
                }
            }
        }
    }
    free(ring);
    aim_doc_undo_commit(doc);
    doc->modified = true;
    aim_doc_mark_dirty(doc, dirty);
    return true;
}

void aim_doc_sel_smooth(AimDocument *doc, int32_t radius_px) {
    if (!doc || !doc->sel_mask || !doc->has_selection || radius_px <= 0) return;
    if (radius_px > 16) radius_px = 16;
    /* Gaussian blur + high-contrast S-curve rounds jagged corners cleanly */
    aim_doc_sel_feather(doc, radius_px * 256);
    size_t cnt = (size_t)doc->width * (size_t)doc->height;
    for (size_t i = 0; i < cnt; i++) {
        int32_t v = ((int32_t)doc->sel_mask[i] - 128) * 3 + 128;
        doc->sel_mask[i] = aim_clamp_u8(v);
    }
    sel_recompute_bounds(doc);
}

bool aim_doc_sel_from_layer_alpha(AimDocument *doc, int32_t layer_index, AimSelOp op) {
    if (!doc || !doc->sel_mask || layer_index < 0 || layer_index >= doc->layer_count) return false;
    const AimLayer *l = doc->layers[layer_index];
    if (!l || l->is_group || l->adj_kind != AIM_ADJ_NONE) return false;

    size_t cnt = (size_t)doc->width * (size_t)doc->height;
    uint8_t *base = NULL;
    if (op != AIM_SEL_REPLACE) {
        base = (uint8_t *)malloc(cnt);
        if (!base) return false;
        if (doc->has_selection) memcpy(base, doc->sel_mask, cnt);
        else                    memset(base, 0, cnt);
    }

    memset(doc->sel_mask, 0, cnt);
    bool use_mask = (l->mask != NULL) && l->mask_enabled;
    for (int32_t y = 0; y < doc->height; y++) {
        int32_t ly = y - l->offset_y;
        if (ly < 0 || ly >= l->height) continue;
        uint8_t *drow = doc->sel_mask + (size_t)y * (size_t)doc->width;
        const AimPixel *srow = l->pixels + (size_t)ly * (size_t)l->width;
        const uint8_t  *mrow = use_mask ? (l->mask + (size_t)ly * (size_t)l->width) : NULL;
        for (int32_t x = 0; x < doc->width; x++) {
            int32_t lx = x - l->offset_x;
            if (lx < 0 || lx >= l->width) continue;
            uint32_t a = srow[lx].a;
            if (mrow) a = div255_doc(a * mrow[lx]);
            drow[x] = (uint8_t)a;
        }
    }
    if (base) {
        aim_doc_sel_combine(doc, base, op);
        free(base);
    } else {
        sel_recompute_bounds(doc);
    }
    return true;
}

void aim_doc_set_quick_mask(AimDocument *doc, bool enabled) {
    if (!doc || !doc->sel_mask || doc->quick_mask == enabled) return;
    size_t cnt = (size_t)doc->width * (size_t)doc->height;
    if (enabled) {
        if (!doc->has_selection) {
            /* Start fully unmasked (255) so painting black paints red rubylith mask */
            memset(doc->sel_mask, 255, cnt);
        }
        doc->quick_mask = true;
    } else {
        doc->quick_mask = false;
        /* If every pixel is 255 (nothing masked out), clear selection cleanly */
        bool all_255 = true;
        for (size_t i = 0; i < cnt; i++) {
            if (doc->sel_mask[i] != 255U) { all_255 = false; break; }
        }
        if (all_255) {
            aim_doc_clear_selection(doc);
        } else {
            sel_recompute_bounds(doc);
        }
    }
    aim_doc_mark_all_dirty(doc);
}

uint8_t aim_doc_sel_alpha_at(const AimDocument *doc, int32_t x, int32_t y) {
    if (!doc) return 0;
    if (!doc->has_selection) return 255;
    if (x < 0 || y < 0 || x >= doc->width || y >= doc->height) return 0;
    return doc->sel_mask[(size_t)y * (size_t)doc->width + (size_t)x];
}

AimRect aim_doc_effective_clip(const AimDocument *doc) {
    if (!doc) return aim_rect_make(0, 0, 0, 0);
    if (doc->has_selection && !aim_rect_empty(doc->selection)) {
        return aim_rect_clip(doc->selection, doc->width, doc->height);
    }
    return aim_rect_make(0, 0, doc->width, doc->height);
}

/* ---------- Structural & Pixel Undo / Redo ---------- */
void aim_doc_undo_clear(AimDocument *doc) {
    if (!doc) return;
    for (int32_t i = 0; i < AIM_MAX_UNDO; i++) {
        undo_entry_free(&doc->undo_stack[i]);
    }
    doc->undo_count = 0;
    doc->undo_pos = 0;
}

bool aim_doc_undo_begin_region(AimDocument *doc, int32_t layer_index, AimRect rect, const char *label) {
    if (!doc || layer_index < 0 || layer_index >= doc->layer_count) return false;
    AimLayer *layer = doc->layers[layer_index];
    if (!layer) return false;
    AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
    AimRect clipped = aim_rect_intersect(rect, lrect);
    if (aim_rect_empty(clipped)) return false;

    AimUndoEntry *e = undo_prepare_slot(doc);
    e->layer_index = layer_index;
    e->rect = clipped;
    snprintf(e->label, sizeof(e->label), "%s", label ? label : "Edit");

    /* Defer RLE until commit so mouse-down is instant and only the exact
     * changed sub-rectangle is compressed & stored in Fast RAM! */
    if (layer->editing_mask && layer->mask) {
        e->kind = AIM_UNDO_MASK_REGION;
        e->pending_raw = snapshot_mask_rect(layer, clipped);
        return e->pending_raw != NULL;
    } else {
        e->kind = AIM_UNDO_PIXEL_REGION;
        e->pending_raw = (uint8_t *)snapshot_layer_rect(layer, clipped);
        return e->pending_raw != NULL;
    }
}

bool aim_doc_undo_begin_lazy_region(AimDocument *doc, int32_t layer_index, const char *label) {
    if (!doc || layer_index < 0 || layer_index >= doc->layer_count) return false;
    AimLayer *layer = doc->layers[layer_index];
    if (!layer || layer->width <= 0 || layer->height <= 0) return false;

    AimUndoEntry *e = undo_prepare_slot(doc);
    e->layer_index = layer_index;
    snprintf(e->label, sizeof(e->label), "%s", label ? label : "Brush");

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    e->kind = edit_mask ? AIM_UNDO_MASK_REGION : AIM_UNDO_PIXEL_REGION;
    e->lazy_cols = (layer->width  + AIM_TILE_SIZE - 1) >> AIM_TILE_SHIFT;
    e->lazy_rows = (layer->height + AIM_TILE_SIZE - 1) >> AIM_TILE_SHIFT;
    e->lazy_layer_w = layer->width;
    e->lazy_layer_h = layer->height;
    e->lazy_ox = layer->offset_x;
    e->lazy_oy = layer->offset_y;
    e->lazy_item_sz = edit_mask ? 1U : sizeof(AimPixel);
    e->rect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);

    size_t n = (size_t)e->lazy_cols * (size_t)e->lazy_rows;
    e->lazy_tiles = (uint8_t **)calloc(n > 0 ? n : 1U, sizeof(uint8_t *));
    return e->lazy_tiles != NULL;
}

void aim_doc_undo_touch_rect(AimDocument *doc, AimRect doc_rect) {
    if (!doc || doc->undo_pos < 0 || doc->undo_pos >= AIM_MAX_UNDO) return;
    AimUndoEntry *e = &doc->undo_stack[doc->undo_pos];
    if (!e->lazy_tiles || e->layer_index < 0 || e->layer_index >= doc->layer_count) return;
    AimLayer *layer = doc->layers[e->layer_index];
    if (!layer || layer->width != e->lazy_layer_w || layer->height != e->lazy_layer_h) return;

    AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
    AimRect isect = aim_rect_intersect(doc_rect, lrect);
    if (aim_rect_empty(isect)) return;

    int32_t lx0 = isect.x - layer->offset_x;
    int32_t ly0 = isect.y - layer->offset_y;
    int32_t lx1 = lx0 + isect.w - 1;
    int32_t ly1 = ly0 + isect.h - 1;
    int32_t tx0 = lx0 >> AIM_TILE_SHIFT;
    int32_t ty0 = ly0 >> AIM_TILE_SHIFT;
    int32_t tx1 = lx1 >> AIM_TILE_SHIFT;
    int32_t ty1 = ly1 >> AIM_TILE_SHIFT;
    if (tx0 < 0) tx0 = 0;
    if (ty0 < 0) ty0 = 0;
    if (tx1 >= e->lazy_cols) tx1 = e->lazy_cols - 1;
    if (ty1 >= e->lazy_rows) ty1 = e->lazy_rows - 1;

    const uint8_t *src_base = (e->kind == AIM_UNDO_MASK_REGION)
                              ? layer->mask : (const uint8_t *)layer->pixels;
    if (!src_base) return;
    size_t item_sz = e->lazy_item_sz;
    size_t src_stride = (size_t)layer->width * item_sz;

    for (int32_t ty = ty0; ty <= ty1; ty++) {
        int32_t y0 = ty << AIM_TILE_SHIFT;
        int32_t th = layer->height - y0;
        if (th > AIM_TILE_SIZE) th = AIM_TILE_SIZE;
        for (int32_t tx = tx0; tx <= tx1; tx++) {
            size_t ti = (size_t)ty * (size_t)e->lazy_cols + (size_t)tx;
            if (e->lazy_tiles[ti]) continue;
            int32_t x0 = tx << AIM_TILE_SHIFT;
            int32_t tw = layer->width - x0;
            if (tw > AIM_TILE_SIZE) tw = AIM_TILE_SIZE;
            uint8_t *buf = (uint8_t *)malloc((size_t)tw * (size_t)th * item_sz);
            if (!buf) continue;
            size_t row_bytes = (size_t)tw * item_sz;
            for (int32_t y = 0; y < th; y++) {
                memcpy(buf + (size_t)y * row_bytes,
                       src_base + (size_t)(y0 + y) * src_stride + (size_t)x0 * item_sz,
                       row_bytes);
            }
            e->lazy_tiles[ti] = buf;
        }
    }
}

bool aim_doc_undo_begin_snapshot(AimDocument *doc, const char *label) {
    if (!doc) return false;
    AimUndoEntry *e = undo_prepare_slot(doc);
    e->kind = AIM_UNDO_DOC_SNAPSHOT;
    e->before_snap = snapshot_capture(doc);
    snprintf(e->label, sizeof(e->label), "%s", label ? label : "Layer Op");
    return e->before_snap != NULL;
}

bool aim_doc_undo_begin_offset(AimDocument *doc, int32_t layer_index, const char *label) {
    if (!doc || layer_index < 0 || layer_index >= doc->layer_count) return false;
    AimUndoEntry *e = undo_prepare_slot(doc);
    e->kind = AIM_UNDO_LAYER_OFFSET;
    e->layer_index = layer_index;
    e->old_ox = doc->layers[layer_index]->offset_x;
    e->old_oy = doc->layers[layer_index]->offset_y;
    e->new_ox = e->old_ox;
    e->new_oy = e->old_oy;
    snprintf(e->label, sizeof(e->label), "%s", label ? label : "Move Layer");
    return true;
}

/* Zero-copy diff directly against layer->pixels / layer->mask (no 2nd full-layer malloc/memcpy!) */
static bool extract_tight_diff_and_rle_direct(const uint8_t *before_buf,
                                              const uint8_t *layer_base,
                                              int32_t layer_w, int32_t layer_ox, int32_t layer_oy,
                                              AimRect full_rect, size_t item_sz,
                                              AimRect *out_rect, AimRleBuf *out_b, AimRleBuf *out_a) {
    int32_t fw = full_rect.w, fh = full_rect.h;
    int32_t min_x = fw, min_y = fh, max_x = -1, max_y = -1;
    int32_t base_lx = full_rect.x - layer_ox;
    int32_t base_ly = full_rect.y - layer_oy;
    size_t row_bytes = (size_t)fw * item_sz;

    if (item_sz == 4U) {
        const uint32_t *b32 = (const uint32_t *)before_buf;
        const uint32_t *l32 = (const uint32_t *)layer_base;
        for (int32_t y = 0; y < fh; y++) {
            const uint32_t *br = b32 + (size_t)y * (size_t)fw;
            const uint32_t *ar = l32 + (size_t)(base_ly + y) * (size_t)layer_w + (size_t)base_lx;
            if (memcmp(br, ar, row_bytes) == 0) continue;
            if (y < min_y) min_y = y;
            if (y > max_y) max_y = y;
            for (int32_t x = 0; x < fw; x++) {
                if (br[x] != ar[x]) {
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                }
            }
        }
    } else {
        for (int32_t y = 0; y < fh; y++) {
            const uint8_t *br = before_buf + (size_t)y * (size_t)fw;
            const uint8_t *ar = layer_base + (size_t)(base_ly + y) * (size_t)layer_w + (size_t)base_lx;
            if (memcmp(br, ar, row_bytes) == 0) continue;
            if (y < min_y) min_y = y;
            if (y > max_y) max_y = y;
            for (int32_t x = 0; x < fw; x++) {
                if (br[x] != ar[x]) {
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                }
            }
        }
    }

    if (max_x < min_x || max_y < min_y) {
        min_x = 0; min_y = 0; max_x = 0; max_y = 0;
    }

    int32_t tw = max_x - min_x + 1;
    int32_t th = max_y - min_y + 1;
    *out_rect = aim_rect_make(full_rect.x + min_x, full_rect.y + min_y, tw, th);

    size_t tcnt = (size_t)tw * (size_t)th;
    uint8_t *tb = (uint8_t *)malloc(tcnt * item_sz);
    uint8_t *ta = (uint8_t *)malloc(tcnt * item_sz);
    if (!tb || !ta) { free(tb); free(ta); return false; }

    size_t copy_bytes = (size_t)tw * item_sz;
    for (int32_t y = 0; y < th; y++) {
        size_t boff = ((size_t)(min_y + y) * (size_t)fw + (size_t)min_x) * item_sz;
        size_t aoff = ((size_t)(base_ly + min_y + y) * (size_t)layer_w + (size_t)(base_lx + min_x)) * item_sz;
        size_t doff = (size_t)y * copy_bytes;
        memcpy(tb + doff, before_buf + boff, copy_bytes);
        memcpy(ta + doff, layer_base + aoff, copy_bytes);
    }

    bool ok = rle_compress(tb, tcnt, item_sz, out_b) &&
              rle_compress(ta, tcnt, item_sz, out_a);
    free(tb);
    free(ta);
    return ok;
}

bool aim_doc_undo_commit(AimDocument *doc) {
    if (!doc || doc->undo_pos >= AIM_MAX_UNDO) return false;
    AimUndoEntry *e = &doc->undo_stack[doc->undo_pos];

    if (e->kind == AIM_UNDO_PIXEL_REGION || e->kind == AIM_UNDO_MASK_REGION) {
        if (e->layer_index < 0 || e->layer_index >= doc->layer_count) return false;
        AimLayer *layer = doc->layers[e->layer_index];
        if (!layer) return false;
        size_t item_sz = (e->kind == AIM_UNDO_MASK_REGION) ? 1U : sizeof(AimPixel);
        const uint8_t *layer_base = (e->kind == AIM_UNDO_MASK_REGION)
                                    ? layer->mask : (const uint8_t *)layer->pixels;
        if (!layer_base) { undo_entry_free(e); return false; }

        if (e->lazy_tiles) {
            /* Find tight tile bounding box of tiles actually modified during this stroke */
            int32_t min_tx = e->lazy_cols, min_ty = e->lazy_rows, max_tx = -1, max_ty = -1;
            for (int32_t ty = 0; ty < e->lazy_rows; ty++) {
                for (int32_t tx = 0; tx < e->lazy_cols; tx++) {
                    if (e->lazy_tiles[(size_t)ty * (size_t)e->lazy_cols + (size_t)tx]) {
                        if (tx < min_tx) min_tx = tx;
                        if (tx > max_tx) max_tx = tx;
                        if (ty < min_ty) min_ty = ty;
                        if (ty > max_ty) max_ty = ty;
                    }
                }
            }
            if (max_tx < min_tx || max_ty < min_ty) {
                AimRect r1 = aim_rect_make(layer->offset_x, layer->offset_y, 1, 1);
                bool ok = rle_compress(layer_base, 1U, item_sz, &e->before_rle) &&
                          rle_compress(layer_base, 1U, item_sz, &e->after_rle);
                undo_free_lazy_tiles(e);
                if (!ok) { undo_entry_free(e); return false; }
                e->rect = r1;
            } else {
                int32_t bx0 = min_tx << AIM_TILE_SHIFT;
                int32_t by0 = min_ty << AIM_TILE_SHIFT;
                int32_t bx1 = (max_tx + 1) << AIM_TILE_SHIFT;
                int32_t by1 = (max_ty + 1) << AIM_TILE_SHIFT;
                if (bx1 > layer->width)  bx1 = layer->width;
                if (by1 > layer->height) by1 = layer->height;
                int32_t bw = bx1 - bx0;
                int32_t bh = by1 - by0;
                AimRect bb = aim_rect_make(layer->offset_x + bx0, layer->offset_y + by0, bw, bh);

                uint8_t *before_bb = (uint8_t *)malloc((size_t)bw * (size_t)bh * item_sz);
                if (!before_bb) { undo_entry_free(e); return false; }
                size_t bb_stride = (size_t)bw * item_sz;
                size_t l_stride  = (size_t)layer->width * item_sz;
                for (int32_t ty = min_ty; ty <= max_ty; ty++) {
                    int32_t y0 = ty << AIM_TILE_SHIFT;
                    int32_t th = layer->height - y0;
                    if (th > AIM_TILE_SIZE) th = AIM_TILE_SIZE;
                    for (int32_t tx = min_tx; tx <= max_tx; tx++) {
                        int32_t x0 = tx << AIM_TILE_SHIFT;
                        int32_t tw = layer->width - x0;
                        if (tw > AIM_TILE_SIZE) tw = AIM_TILE_SIZE;
                        size_t rbytes = (size_t)tw * item_sz;
                        const uint8_t *tbuf = e->lazy_tiles[(size_t)ty * (size_t)e->lazy_cols + (size_t)tx];
                        if (tbuf) {
                            for (int32_t y = 0; y < th; y++) {
                                memcpy(before_bb + (size_t)(y0 - by0 + y) * bb_stride + (size_t)(x0 - bx0) * item_sz,
                                       tbuf + (size_t)y * rbytes, rbytes);
                            }
                        } else {
                            for (int32_t y = 0; y < th; y++) {
                                memcpy(before_bb + (size_t)(y0 - by0 + y) * bb_stride + (size_t)(x0 - bx0) * item_sz,
                                       layer_base + (size_t)(y0 + y) * l_stride + (size_t)x0 * item_sz, rbytes);
                            }
                        }
                    }
                }
                undo_free_lazy_tiles(e);
                AimRect tight;
                bool ok = extract_tight_diff_and_rle_direct(before_bb, layer_base,
                                                            layer->width, layer->offset_x, layer->offset_y,
                                                            bb, item_sz, &tight,
                                                            &e->before_rle, &e->after_rle);
                free(before_bb);
                if (!ok) { undo_entry_free(e); return false; }
                e->rect = tight;
            }
        } else {
            if (!e->pending_raw) return false;
            AimRect tight;
            bool ok = extract_tight_diff_and_rle_direct(e->pending_raw, layer_base,
                                                        layer->width, layer->offset_x, layer->offset_y,
                                                        e->rect, item_sz, &tight,
                                                        &e->before_rle, &e->after_rle);
            free(e->pending_raw);
            e->pending_raw = NULL;
            if (!ok) { undo_entry_free(e); return false; }
            e->rect = tight;
        }
    } else if (e->kind == AIM_UNDO_DOC_SNAPSHOT) {
        if (!e->before_snap) return false;
        e->after_snap = snapshot_capture(doc);
        if (!e->after_snap) { undo_entry_free(e); return false; }
    } else if (e->kind == AIM_UNDO_LAYER_OFFSET) {
        if (e->layer_index < 0 || e->layer_index >= doc->layer_count) { undo_entry_free(e); return false; }
        e->new_ox = doc->layers[e->layer_index]->offset_x;
        e->new_oy = doc->layers[e->layer_index]->offset_y;
    } else {
        return false;
    }

    doc->undo_pos++;
    doc->undo_count = doc->undo_pos;
    doc->modified = true;
    enforce_undo_budget(doc);
    return true;
}

bool aim_doc_undo(AimDocument *doc) {
    if (!doc || doc->undo_pos <= 0) return false;
    doc->undo_pos--;
    AimUndoEntry *e = &doc->undo_stack[doc->undo_pos];
    if (e->swapped && !undo_entry_swap_in(e)) {
        doc->undo_pos++;
        return false;
    }

    if (e->kind == AIM_UNDO_PIXEL_REGION) {
        if (e->layer_index < 0 || e->layer_index >= doc->layer_count) return false;
        AimPixel *tmp = (AimPixel *)malloc(e->before_rle.raw_size);
        if (!tmp) return false;
        bool ok = rle_decompress(&e->before_rle, (uint8_t *)tmp, sizeof(AimPixel));
        if (ok) {
            restore_layer_rect(doc->layers[e->layer_index], e->rect, tmp);
            aim_layer_occ_invalidate_rect(doc->layers[e->layer_index], e->rect);
            if (e->layer_index != doc->active_layer) aim_doc_invalidate_caches(doc);
            aim_doc_mark_dirty(doc, e->rect);
        }
        free(tmp);
        return ok;
    } else if (e->kind == AIM_UNDO_MASK_REGION) {
        if (e->layer_index < 0 || e->layer_index >= doc->layer_count) return false;
        uint8_t *tmp = (uint8_t *)malloc(e->before_rle.raw_size);
        if (!tmp) return false;
        bool ok = rle_decompress(&e->before_rle, tmp, 1);
        if (ok) {
            restore_mask_rect(doc->layers[e->layer_index], e->rect, tmp);
            if (e->layer_index != doc->active_layer) aim_doc_invalidate_caches(doc);
            aim_doc_mark_dirty(doc, e->rect);
        }
        free(tmp);
        return ok;
    } else if (e->kind == AIM_UNDO_DOC_SNAPSHOT) {
        return snapshot_restore(doc, e->before_snap);
    } else if (e->kind == AIM_UNDO_LAYER_OFFSET) {
        if (e->layer_index < 0 || e->layer_index >= doc->layer_count) return false;
        doc->layers[e->layer_index]->offset_x = e->old_ox;
        doc->layers[e->layer_index]->offset_y = e->old_oy;
        if (e->layer_index != doc->active_layer) aim_doc_invalidate_caches(doc);
        aim_doc_mark_all_dirty(doc);
        return true;
    }
    return false;
}

bool aim_doc_redo(AimDocument *doc) {
    if (!doc || doc->undo_pos >= doc->undo_count) return false;
    AimUndoEntry *e = &doc->undo_stack[doc->undo_pos];
    if (e->swapped && !undo_entry_swap_in(e)) return false;
    bool ok = false;

    if (e->kind == AIM_UNDO_PIXEL_REGION) {
        if (e->layer_index >= 0 && e->layer_index < doc->layer_count) {
            AimPixel *tmp = (AimPixel *)malloc(e->after_rle.raw_size);
            if (tmp && rle_decompress(&e->after_rle, (uint8_t *)tmp, sizeof(AimPixel))) {
                restore_layer_rect(doc->layers[e->layer_index], e->rect, tmp);
                if (e->layer_index != doc->active_layer) aim_doc_invalidate_caches(doc);
                aim_doc_mark_dirty(doc, e->rect);
                ok = true;
            }
            free(tmp);
        }
    } else if (e->kind == AIM_UNDO_MASK_REGION) {
        if (e->layer_index >= 0 && e->layer_index < doc->layer_count) {
            uint8_t *tmp = (uint8_t *)malloc(e->after_rle.raw_size);
            if (tmp && rle_decompress(&e->after_rle, tmp, 1)) {
                restore_mask_rect(doc->layers[e->layer_index], e->rect, tmp);
                if (e->layer_index != doc->active_layer) aim_doc_invalidate_caches(doc);
                aim_doc_mark_dirty(doc, e->rect);
                ok = true;
            }
            free(tmp);
        }
    } else if (e->kind == AIM_UNDO_DOC_SNAPSHOT) {
        ok = snapshot_restore(doc, e->after_snap);
    } else if (e->kind == AIM_UNDO_LAYER_OFFSET) {
        if (e->layer_index >= 0 && e->layer_index < doc->layer_count) {
            doc->layers[e->layer_index]->offset_x = e->new_ox;
            doc->layers[e->layer_index]->offset_y = e->new_oy;
            if (e->layer_index != doc->active_layer) aim_doc_invalidate_caches(doc);
            aim_doc_mark_all_dirty(doc);
            ok = true;
        }
    }

    if (ok) doc->undo_pos++;
    return ok;
}

bool aim_doc_undo_jump(AimDocument *doc, int32_t target_pos) {
    if (!doc) return false;
    if (target_pos < 0) target_pos = 0;
    if (target_pos > doc->undo_count) target_pos = doc->undo_count;
    bool moved = false;
    while (doc->undo_pos > target_pos) {
        if (!aim_doc_undo(doc)) break;
        moved = true;
    }
    while (doc->undo_pos < target_pos) {
        if (!aim_doc_redo(doc)) break;
        moved = true;
    }
    return moved;
}

bool aim_doc_can_undo(const AimDocument *doc) {
    return doc && doc->undo_pos > 0;
}

bool aim_doc_can_redo(const AimDocument *doc) {
    return doc && doc->undo_pos < doc->undo_count;
}

const char *aim_doc_undo_label(const AimDocument *doc) {
    if (!doc || doc->undo_pos <= 0) return "";
    return doc->undo_stack[doc->undo_pos - 1].label;
}

const char *aim_doc_undo_step_label(const AimDocument *doc, int32_t index) {
    if (!doc) return "";
    if (index == 0) return "Initial State";
    if (index < 1 || index > doc->undo_count) return "";
    const char *lbl = doc->undo_stack[index - 1].label;
    return (lbl && lbl[0]) ? lbl : "Edit";
}

int32_t aim_doc_add_guide(AimDocument *doc, bool vertical, int32_t pos) {
    if (!doc || doc->guide_count >= AIM_MAX_GUIDES) return -1;
    int32_t max_c = vertical ? doc->width : doc->height;
    if (pos < 0) pos = 0;
    if (pos > max_c) pos = max_c;
    int32_t idx = doc->guide_count++;
    doc->guides[idx].vertical = vertical;
    doc->guides[idx].pos      = pos;
    return idx;
}

bool aim_doc_remove_guide(AimDocument *doc, int32_t index) {
    if (!doc || index < 0 || index >= doc->guide_count) return false;
    for (int32_t i = index; i + 1 < doc->guide_count; i++) {
        doc->guides[i] = doc->guides[i + 1];
    }
    doc->guide_count--;
    return true;
}

void aim_doc_clear_guides(AimDocument *doc) {
    if (!doc) return;
    doc->guide_count = 0;
}

int32_t aim_doc_find_guide(const AimDocument *doc, bool vertical, int32_t pos, int32_t tol) {
    if (!doc || tol < 0) return -1;
    int32_t best = -1;
    int32_t best_d = tol + 1;
    for (int32_t i = 0; i < doc->guide_count; i++) {
        if (doc->guides[i].vertical != vertical) continue;
        int32_t d = doc->guides[i].pos - pos;
        if (d < 0) d = -d;
        if (d <= tol && d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return best;
}

void aim_doc_snap_point(const AimDocument *doc, int32_t *x, int32_t *y, int32_t tol) {
    if (!doc || tol <= 0) return;
    if (x) {
        int32_t gi = aim_doc_find_guide(doc, true, *x, tol);
        if (gi >= 0) *x = doc->guides[gi].pos;
    }
    if (y) {
        int32_t gi = aim_doc_find_guide(doc, false, *y, tol);
        if (gi >= 0) *y = doc->guides[gi].pos;
    }
}

size_t aim_doc_undo_memory_bytes(const AimDocument *doc) {
    if (!doc) return 0;
    size_t total = 0;
    for (int32_t i = 0; i < doc->undo_count; i++) {
        total += undo_entry_ram_bytes(&doc->undo_stack[i]);
    }
    return total;
}

size_t aim_doc_undo_raw_bytes(const AimDocument *doc) {
    if (!doc) return 0;
    size_t total = 0;
    for (int32_t i = 0; i < doc->undo_count; i++) {
        const AimUndoEntry *e = &doc->undo_stack[i];
        total += e->before_rle.raw_size + e->after_rle.raw_size;
        total += snap_bytes_internal(e->before_snap, true) + snap_bytes_internal(e->after_snap, true);
    }
    return total;
}

size_t aim_doc_undo_disk_bytes(const AimDocument *doc) {
    if (!doc) return 0;
    size_t total = 0;
    for (int32_t i = 0; i < doc->undo_count; i++) {
        if (doc->undo_stack[i].swapped) total += doc->undo_stack[i].swap_bytes;
    }
    return total;
}

void aim_doc_set_undo_budget(AimDocument *doc, size_t max_ram_bytes, bool disk_swap) {
    if (!doc) return;
    doc->undo_mem_limit = max_ram_bytes;
    doc->undo_disk_swap = disk_swap;
    enforce_undo_budget(doc);
}

AimPixel aim_doc_sample_pixel(const AimDocument *doc, int32_t x, int32_t y) {
    if (!doc || x < 0 || y < 0 || x >= doc->width || y >= doc->height) {
        return aim_rgba(0, 0, 0, 0);
    }
    return doc->composite[(size_t)y * (size_t)doc->width + (size_t)x];
}
