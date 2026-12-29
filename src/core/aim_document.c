#include "aim_document.h"
#include "aim_math.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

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
        uint8_t meta[10] = {
            cl->opacity, (uint8_t)cl->blend_mode,
            cl->visible ? 1 : 0, cl->locked ? 1 : 0, cl->alpha_locked ? 1 : 0,
            cl->has_mask ? 1 : 0, cl->mask_enabled ? 1 : 0, cl->editing_mask ? 1 : 0,
            cl->is_text_layer ? 1 : 0, (uint8_t)cl->text_align
        };
        if (fwrite(meta, 1, 10, fp) != 10) return false;
        if (cl->is_text_layer) {
            int32_t tdims[3] = { cl->text_size, cl->text_x, cl->text_y };
            if (fwrite(tdims, sizeof(int32_t), 3, fp) != 3) return false;
            if (fwrite(&cl->text_color, sizeof(AimPixel), 1, fp) != 1) return false;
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
        uint8_t meta[10];
        if (fread(meta, 1, 10, fp) != 10) { snapshot_free(s); return false; }
        cl->opacity = meta[0]; cl->blend_mode = (AimBlendMode)meta[1];
        cl->visible = meta[2] != 0; cl->locked = meta[3] != 0; cl->alpha_locked = meta[4] != 0;
        cl->has_mask = meta[5] != 0; cl->mask_enabled = meta[6] != 0; cl->editing_mask = meta[7] != 0;
        cl->is_text_layer = meta[8] != 0;
        cl->text_align = (AimTextAlign)(meta[9] < AIM_TEXT_ALIGN_COUNT ? meta[9] : 0);
        if (cl->is_text_layer) {
            int32_t tdims[3];
            if (fread(tdims, sizeof(int32_t), 3, fp) != 3) { snapshot_free(s); return false; }
            cl->text_size = tdims[0]; cl->text_x = tdims[1]; cl->text_y = tdims[2];
            if (fread(&cl->text_color, sizeof(AimPixel), 1, fp) != 1) { snapshot_free(s); return false; }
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

static void undo_entry_free(AimUndoEntry *e) {
    if (!e) return;
    if (e->swap_path[0]) {
        remove(e->swap_path);
    }
    rle_free(&e->before_rle);
    rle_free(&e->after_rle);
    free(e->pending_raw);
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

int32_t aim_doc_insert_layer(AimDocument *doc, int32_t index, AimLayer *layer) {
    if (!doc || !layer || doc->layer_count >= AIM_MAX_LAYERS) return -1;
    if (index < 0) index = 0;
    if (index > doc->layer_count) index = doc->layer_count;

    bool rec = doc->layer_count > 0 && aim_doc_undo_begin_snapshot(doc, "Add Layer");

    for (int32_t i = doc->layer_count; i > index; i--) {
        doc->layers[i] = doc->layers[i - 1];
    }
    doc->layers[index] = layer;
    doc->layer_count++;
    doc->active_layer = index;
    doc->modified = true;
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
    if (from_index < to_index) {
        for (int32_t i = from_index; i < to_index; i++) {
            doc->layers[i] = doc->layers[i + 1];
        }
    } else {
        for (int32_t i = from_index; i > to_index; i--) {
            doc->layers[i] = doc->layers[i - 1];
        }
    }
    doc->layers[to_index] = moving;
    doc->active_layer = to_index;
    doc->modified = true;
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

void aim_doc_set_layer_visible(AimDocument *doc, int32_t index, bool visible) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    if (doc->layers[index]->visible == visible) return;
    doc->layers[index]->visible = visible;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
}

void aim_doc_set_layer_opacity(AimDocument *doc, int32_t index, uint8_t opacity) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    if (doc->layers[index]->opacity == opacity) return;
    doc->layers[index]->opacity = opacity;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
}

void aim_doc_set_layer_blend(AimDocument *doc, int32_t index, AimBlendMode mode) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    if ((int)mode < 0 || mode >= AIM_BLEND_COUNT) return;
    if (doc->layers[index]->blend_mode == mode) return;
    doc->layers[index]->blend_mode = mode;
    doc->modified = true;
    aim_doc_mark_all_dirty(doc);
}

void aim_doc_set_layer_offset_tight(AimDocument *doc, int32_t index, int32_t ox, int32_t oy, AimRect local_bbox) {
    if (!doc || index < 0 || index >= doc->layer_count) return;
    AimLayer *l = doc->layers[index];
    if (l->locked) return;
    if (l->offset_x == ox && l->offset_y == oy) return;
    AimRect old_r = aim_rect_make(l->offset_x + local_bbox.x, l->offset_y + local_bbox.y,
                                  local_bbox.w, local_bbox.h);
    l->offset_x = ox;
    l->offset_y = oy;
    AimRect new_r = aim_rect_make(l->offset_x + local_bbox.x, l->offset_y + local_bbox.y,
                                  local_bbox.w, local_bbox.h);
    doc->modified = true;
    if (!aim_rect_empty(old_r)) aim_doc_mark_dirty(doc, old_r);
    if (!aim_rect_empty(new_r)) aim_doc_mark_dirty(doc, new_r);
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

bool aim_doc_layer_add_mask(AimDocument *doc, int32_t index, bool from_selection, uint8_t fill_val) {
    if (!doc || index < 0 || index >= doc->layer_count) return false;
    AimLayer *layer = doc->layers[index];
    if (layer->mask) return false;

    bool rec = aim_doc_undo_begin_snapshot(doc, "Add Layer Mask");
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

void aim_doc_mark_dirty(AimDocument *doc, AimRect rect) {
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

void aim_doc_mark_all_dirty(AimDocument *doc) {
    if (!doc) return;
    doc->dirty = aim_rect_make(0, 0, doc->width, doc->height);
    if (doc->tile_dirty && doc->tile_cols > 0 && doc->tile_rows > 0) {
        memset(doc->tile_dirty, 1, (size_t)doc->tile_cols * (size_t)doc->tile_rows);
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
                         ((uint32_t)(l->mask_enabled ? 1U : 0U) << 17);
        h = (h ^ props) * 16777619U;
        h = (h ^ (uint32_t)(uintptr_t)l->mask) * 16777619U;
    }
    return h;
}

static void composite_layer_range_ex(AimPixel *dst_buf, int32_t dst_stride,
                                     const AimDocument *doc, int32_t lo, int32_t hi,
                                     AimRect r, const AimMathOps *ops, bool clear_first,
                                     int32_t y_step) {
    int32_t start_li = lo;
    bool seeded = false;

    if (clear_first) {
        for (int32_t li = lo; li < hi; li++) {
            const AimLayer *layer = doc->layers[li];
            if (!layer || !layer->visible || layer->opacity == 0) continue;
            bool use_mask = (layer->mask != NULL) && layer->mask_enabled;
            if (!use_mask && layer->opacity == 255U &&
                layer->offset_x <= r.x && layer->offset_y <= r.y &&
                layer->offset_x + layer->width  >= r.x + r.w &&
                layer->offset_y + layer->height >= r.y + r.h) {
                for (int32_t y = r.y; y < r.y + r.h; y += y_step) {
                    AimPixel *dst_row = dst_buf + (size_t)y * (size_t)dst_stride + (size_t)r.x;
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
                AimPixel *row = dst_buf + (size_t)y * (size_t)dst_stride + (size_t)r.x;
                memset(row, 0, (size_t)r.w * sizeof(AimPixel));
            }
        }
    }

    for (int32_t li = start_li; li < hi; li++) {
        const AimLayer *layer = doc->layers[li];
        if (!layer || !layer->visible || layer->opacity == 0) continue;

        AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y,
                                      layer->width, layer->height);
        AimRect isect = aim_rect_intersect(r, lrect);
        if (aim_rect_empty(isect)) continue;

        bool use_mask = (layer->mask != NULL) && layer->mask_enabled;
        int32_t y_start = isect.y;
        if (y_step == 2 && ((y_start - r.y) & 1)) y_start++;
        for (int32_t y = y_start; y < isect.y + isect.h; y += y_step) {
            AimPixel *dst_row = dst_buf + (size_t)y * (size_t)dst_stride + (size_t)isect.x;
            size_t loff = (size_t)(y - layer->offset_y) * (size_t)layer->width
                        + (size_t)(isect.x - layer->offset_x);
            const AimPixel *src_row = layer->pixels + loff;
            const uint8_t *m_row = use_mask ? (layer->mask + loff) : NULL;
            ops->blend_row(dst_row, src_row, m_row, isect.w, layer->blend_mode, layer->opacity);
        }
    }
}

static void composite_layer_range(AimPixel *dst_buf, int32_t dst_stride,
                                  const AimDocument *doc, int32_t lo, int32_t hi,
                                  AimRect r, const AimMathOps *ops, bool clear_first) {
    composite_layer_range_ex(dst_buf, dst_stride, doc, lo, hi, r, ops, clear_first, 1);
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

AimRect aim_doc_composite_viewport(AimDocument *doc, AimRect clip_rect, bool half_y) {
    if (!doc) return aim_rect_make(0, 0, 0, 0);
    AimRect full_dirty = aim_rect_clip(doc->dirty, doc->width, doc->height);
    if (aim_rect_empty(full_dirty)) return aim_rect_make(0, 0, 0, 0);

    bool is_clipped = !aim_rect_empty(clip_rect);
    AimRect r = is_clipped ? aim_rect_intersect(full_dirty, aim_rect_clip(clip_rect, doc->width, doc->height))
                           : full_dirty;
    if (aim_rect_empty(r)) return aim_rect_make(0, 0, 0, 0);
    int32_t y_step = half_y ? 2 : 1;

    const AimMathOps *ops = aim_math_get();
    int32_t act = doc->active_layer;
    size_t tcnt = (size_t)doc->tile_cols * (size_t)doc->tile_rows;
    bool use_split = (!doc->disable_cache && doc->layer_count >= 2 &&
                      act >= 0 && act < doc->layer_count &&
                      doc->tile_dirty != NULL && tcnt > 0);

    bool use_below = false;
    bool use_above = false;

    if (use_split) {
        size_t px_cnt = (size_t)doc->width * (size_t)doc->height;
        uint32_t bsig = (act > 0) ? hash_layer_range(doc, 0, act) : 0U;
        uint32_t asig = (act + 1 < doc->layer_count) ? hash_layer_range(doc, act + 1, doc->layer_count) : 0U;

        if (doc->cache_w != doc->width || doc->cache_h != doc->height ||
            doc->cache_active_layer != act || doc->cache_layer_count != doc->layer_count) {
            if (doc->below_tile_valid) memset(doc->below_tile_valid, 0, tcnt);
            if (doc->above_tile_state) memset(doc->above_tile_state, 0, tcnt);
            doc->cache_w = doc->width;
            doc->cache_h = doc->height;
            doc->cache_active_layer = act;
            doc->cache_layer_count = doc->layer_count;
            doc->below_sig = bsig;
            doc->above_sig = asig;

            /* Above-cache is exact & beneficial when >= 2 visible Normal layers sit above active */
            int32_t vis_above = 0;
            bool all_normal = true;
            for (int32_t li = act + 1; li < doc->layer_count; li++) {
                const AimLayer *l = doc->layers[li];
                if (!l || !l->visible || l->opacity == 0) continue;
                vis_above++;
                if (l->blend_mode != AIM_BLEND_NORMAL) { all_normal = false; break; }
            }
            doc->above_can_cache = (vis_above >= 2 && all_normal);
        } else {
            if (bsig != doc->below_sig) {
                if (doc->below_tile_valid) memset(doc->below_tile_valid, 0, tcnt);
                doc->below_sig = bsig;
            }
            if (asig != doc->above_sig) {
                if (doc->above_tile_state) memset(doc->above_tile_state, 0, tcnt);
                doc->above_sig = asig;
                int32_t vis_above = 0;
                bool all_normal = true;
                for (int32_t li = act + 1; li < doc->layer_count; li++) {
                    const AimLayer *l = doc->layers[li];
                    if (!l || !l->visible || l->opacity == 0) continue;
                    vis_above++;
                    if (l->blend_mode != AIM_BLEND_NORMAL) { all_normal = false; break; }
                }
                doc->above_can_cache = (vis_above >= 2 && all_normal);
            }
        }

        if (act > 0) {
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
            AimRect tr = aim_rect_intersect(tr_full, r);
            if (aim_rect_empty(tr)) continue;

            /* Clear tile_dirty for tiles we just rendered so consecutive drag frames
             * never snowball an ever-growing dirty bounding box! */
            if (doc->tile_dirty) {
                doc->tile_dirty[ti] = 0;
            }

            if (use_split) {
                /* 1. Seed tile from below_cache [0 .. act - 1] (or clear if act == 0) */
                if (use_below) {
                    if (!doc->below_tile_valid[ti]) {
                        composite_layer_range(doc->below_cache, doc->width, doc, 0, act,
                                              tr_full, ops, true);
                        doc->below_tile_valid[ti] = 1;
                        doc->cache_misses++;
                    } else {
                        doc->cache_hits++;
                    }
                    for (int32_t y = tr.y; y < tr.y + tr.h; y += y_step) {
                        AimPixel *dst_row = doc->composite + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                        const AimPixel *src_row = doc->below_cache + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                        memcpy(dst_row, src_row, (size_t)tr.w * sizeof(AimPixel));
                    }
                } else {
                    composite_layer_range_ex(doc->composite, doc->width, doc, 0, act,
                                             tr, ops, true, y_step);
                }

                /* 2. Blend active layer */
                composite_layer_range_ex(doc->composite, doc->width, doc, act, act + 1,
                                         tr, ops, false, y_step);

                /* 3. Blend layers above active (using above_cache when >=2 Normal layers) */
                if (act + 1 < doc->layer_count) {
                    if (use_above) {
                        if (doc->above_tile_state[ti] == 0) {
                            composite_layer_range(doc->above_cache, doc->width, doc,
                                                  act + 1, doc->layer_count, tr_full, ops, true);
                            doc->above_tile_state[ti] =
                                rect_is_transparent(doc->above_cache, doc->width, tr_full) ? 2 : 1;
                        }
                        if (doc->above_tile_state[ti] == 1) {
                            for (int32_t y = tr.y; y < tr.y + tr.h; y += y_step) {
                                AimPixel *dst_row = doc->composite + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                                const AimPixel *src_row = doc->above_cache + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                                ops->blend_row(dst_row, src_row, NULL, tr.w, AIM_BLEND_NORMAL, 255);
                            }
                        }
                    } else {
                        composite_layer_range_ex(doc->composite, doc->width, doc,
                                                 act + 1, doc->layer_count, tr, ops, false, y_step);
                    }
                }
            } else {
                composite_layer_range_ex(doc->composite, doc->width, doc, 0, doc->layer_count,
                                         tr, ops, true, y_step);
            }

            /* 4. Update display buffer for this tile only */
            for (int32_t y = tr.y; y < tr.y + tr.h; y += y_step) {
                const AimPixel *comp_row = doc->composite + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                AimPixel *disp_row = doc->display + (size_t)y * (size_t)doc->width + (size_t)tr.x;
                if (doc->show_checkerboard) {
                    ops->composite_checker_row(disp_row, comp_row, tr.w, tr.x, y);
                } else {
                    for (int32_t x = 0; x < tr.w; x++) disp_row[x] = doc->backdrop_color;
                    ops->blend_row(disp_row, comp_row, NULL, tr.w, AIM_BLEND_NORMAL, 255);
                }
                if (y_step == 2 && y + 1 < tr.y + tr.h) {
                    AimPixel *next_disp = doc->display + (size_t)(y + 1) * (size_t)doc->width + (size_t)tr.x;
                    memcpy(next_disp, disp_row, (size_t)tr.w * sizeof(AimPixel));
                }
            }
        }
    }

    if (!is_clipped ||
        (r.x <= full_dirty.x && r.y <= full_dirty.y &&
         r.x + r.w >= full_dirty.x + full_dirty.w &&
         r.y + r.h >= full_dirty.y + full_dirty.h)) {
        doc->dirty = aim_rect_make(0, 0, 0, 0);
    }
    return r;
}

AimRect aim_doc_composite(AimDocument *doc) {
    return aim_doc_composite_viewport(doc, aim_rect_make(0, 0, 0, 0), false);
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
    AimRect clipped = aim_rect_clip(rect, doc->width, doc->height);
    if (aim_rect_empty(clipped)) return false;

    AimLayer *layer = doc->layers[layer_index];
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

static bool extract_tight_diff_and_rle(const uint8_t *before_full, const uint8_t *after_full,
                                       AimRect full_rect, size_t item_sz,
                                       AimRect *out_rect, AimRleBuf *out_b, AimRleBuf *out_a) {
    int32_t fw = full_rect.w, fh = full_rect.h;
    int32_t min_x = fw, min_y = fh, max_x = -1, max_y = -1;

    if (item_sz == 4U) {
        const uint32_t *b32 = (const uint32_t *)before_full;
        const uint32_t *a32 = (const uint32_t *)after_full;
        for (int32_t y = 0; y < fh; y++) {
            size_t roff = (size_t)y * (size_t)fw;
            if (memcmp(b32 + roff, a32 + roff, (size_t)fw * 4U) == 0) continue;
            if (y < min_y) min_y = y;
            if (y > max_y) max_y = y;
            for (int32_t x = 0; x < fw; x++) {
                if (b32[roff + (size_t)x] != a32[roff + (size_t)x]) {
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                }
            }
        }
    } else {
        for (int32_t y = 0; y < fh; y++) {
            size_t roff = (size_t)y * (size_t)fw;
            if (memcmp(before_full + roff, after_full + roff, (size_t)fw) == 0) continue;
            if (y < min_y) min_y = y;
            if (y > max_y) max_y = y;
            for (int32_t x = 0; x < fw; x++) {
                if (before_full[roff + (size_t)x] != after_full[roff + (size_t)x]) {
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                }
            }
        }
    }

    /* If nothing changed, still store a 1x1 patch so undo/commit succeeds cleanly */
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

    for (int32_t y = 0; y < th; y++) {
        size_t soff = ((size_t)(min_y + y) * (size_t)fw + (size_t)min_x) * item_sz;
        size_t doff = (size_t)y * (size_t)tw * item_sz;
        memcpy(tb + doff, before_full + soff, (size_t)tw * item_sz);
        memcpy(ta + doff, after_full  + soff, (size_t)tw * item_sz);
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

    if (e->kind == AIM_UNDO_PIXEL_REGION) {
        if (!e->pending_raw || e->layer_index < 0 || e->layer_index >= doc->layer_count) return false;
        AimPixel *after = snapshot_layer_rect(doc->layers[e->layer_index], e->rect);
        if (!after) { undo_entry_free(e); return false; }
        AimRect tight;
        bool ok = extract_tight_diff_and_rle(e->pending_raw, (const uint8_t *)after,
                                             e->rect, sizeof(AimPixel),
                                             &tight, &e->before_rle, &e->after_rle);
        free(after);
        free(e->pending_raw);
        e->pending_raw = NULL;
        if (!ok) { undo_entry_free(e); return false; }
        e->rect = tight;
    } else if (e->kind == AIM_UNDO_MASK_REGION) {
        if (!e->pending_raw || e->layer_index < 0 || e->layer_index >= doc->layer_count) return false;
        uint8_t *after = snapshot_mask_rect(doc->layers[e->layer_index], e->rect);
        if (!after) { undo_entry_free(e); return false; }
        AimRect tight;
        bool ok = extract_tight_diff_and_rle(e->pending_raw, after,
                                             e->rect, 1,
                                             &tight, &e->before_rle, &e->after_rle);
        free(after);
        free(e->pending_raw);
        e->pending_raw = NULL;
        if (!ok) { undo_entry_free(e); return false; }
        e->rect = tight;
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
