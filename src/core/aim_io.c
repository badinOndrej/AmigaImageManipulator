#include "aim_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Explicit endian helpers for cross-platform m68k (BE) <-> x86 (LE) parity */
static void put_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}
static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v & 0xFF);
}
static uint16_t get_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static uint32_t get_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}
static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)(v >> 8);
}
static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}
static uint16_t get_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t get_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool has_ext_ci(const char *path, const char *ext) {
    size_t pl = strlen(path);
    size_t el = strlen(ext);
    if (pl < el) return false;
    const char *p = path + (pl - el);
    for (size_t i = 0; i < el; i++) {
        if (tolower((unsigned char)p[i]) != tolower((unsigned char)ext[i])) return false;
    }
    return true;
}

AimFileFormat aim_io_detect_format(const char *path) {
    if (!path) return AIM_FMT_AIM;
    if (has_ext_ci(path, ".aim"))  return AIM_FMT_AIM;
    if (has_ext_ci(path, ".tga"))  return AIM_FMT_TGA;
    if (has_ext_ci(path, ".bmp"))  return AIM_FMT_BMP;
    if (has_ext_ci(path, ".ppm"))  return AIM_FMT_PPM;
    if (has_ext_ci(path, ".iff") || has_ext_ci(path, ".ilbm") || has_ext_ci(path, ".lbm")) {
        return AIM_FMT_ILBM24;
    }
    if (has_ext_ci(path, ".jpg") || has_ext_ci(path, ".jpeg") || has_ext_ci(path, ".jfif")) {
        return AIM_FMT_JPEG;
    }
    if (has_ext_ci(path, ".png"))  return AIM_FMT_PNG;
    if (has_ext_ci(path, ".tif") || has_ext_ci(path, ".tiff")) return AIM_FMT_TIFF;
    if (has_ext_ci(path, ".gif"))  return AIM_FMT_GIF;
    if (has_ext_ci(path, ".psd"))  return AIM_FMT_PSD;
    if (has_ext_ci(path, ".info")) return AIM_FMT_INFO;
    return AIM_FMT_AIM;
}

/* ---------- PackBits RLE helpers for compact .AIM v3 storage ---------- */
static uint8_t *io_rle_compress(const uint8_t *src, size_t units, size_t unit_sz, size_t *out_len) {
    size_t max_out = units * unit_sz + (units / 128U) + 64U;
    uint8_t *out = (uint8_t *)malloc(max_out);
    if (!out) return NULL;

    size_t i = 0, o = 0;
    while (i < units) {
        size_t run = 1;
        while (run < 128 && i + run < units &&
               memcmp(src + i * unit_sz, src + (i + run) * unit_sz, unit_sz) == 0) {
            run++;
        }
        if (run >= 2) {
            out[o++] = (uint8_t)(0x80U | (run - 1U));
            memcpy(out + o, src + i * unit_sz, unit_sz);
            o += unit_sz;
            i += run;
        } else {
            size_t lit = 1;
            while (lit < 128 && i + lit < units) {
                if (i + lit + 1 < units &&
                    memcmp(src + (i + lit) * unit_sz, src + (i + lit + 1) * unit_sz, unit_sz) == 0) {
                    break;
                }
                lit++;
            }
            out[o++] = (uint8_t)(lit - 1U);
            memcpy(out + o, src + i * unit_sz, lit * unit_sz);
            o += lit * unit_sz;
            i += lit;
        }
    }
    *out_len = o;
    return out;
}

static bool io_rle_decompress(const uint8_t *src, size_t src_len,
                              uint8_t *dst, size_t units, size_t unit_sz) {
    size_t i = 0, o = 0;
    while (o < units && i < src_len) {
        uint8_t hdr = src[i++];
        if (hdr & 0x80U) {
            size_t cnt = (size_t)(hdr & 0x7FU) + 1U;
            if (i + unit_sz > src_len || o + cnt > units) return false;
            for (size_t k = 0; k < cnt; k++) {
                memcpy(dst + (o + k) * unit_sz, src + i, unit_sz);
            }
            i += unit_sz;
            o += cnt;
        } else {
            size_t cnt = (size_t)hdr + 1U;
            if (i + cnt * unit_sz > src_len || o + cnt > units) return false;
            memcpy(dst + o * unit_sz, src + i, cnt * unit_sz);
            i += cnt * unit_sz;
            o += cnt;
        }
    }
    return o == units;
}

/* ---------- Native .aim layered project format (v6: RLE + text + groups/clip/adj + live styles) ---------- */
static AimError save_aim(AimDocument *doc, const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return AIM_ERR_IO;

    uint8_t hdr[24];
    memcpy(hdr, "AIM1", 4);
    put_be16(hdr + 4, 6); /* format version 6: v5 + optional live layer style block (flag 0x80) */
    put_be16(hdr + 6, 0);
    put_be32(hdr + 8,  (uint32_t)doc->width);
    put_be32(hdr + 12, (uint32_t)doc->height);
    put_be32(hdr + 16, (uint32_t)doc->layer_count);
    put_be32(hdr + 20, (uint32_t)doc->active_layer);
    if (fwrite(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) {
        fclose(fp);
        return AIM_ERR_IO;
    }

    for (int32_t i = 0; i < doc->layer_count; i++) {
        const AimLayer *l = doc->layers[i];
        size_t units  = (size_t)l->width * (size_t)l->height;
        size_t nbytes = units * sizeof(AimPixel);

        size_t p_clen = 0;
        uint8_t *p_comp = io_rle_compress((const uint8_t *)l->pixels, units, sizeof(AimPixel), &p_clen);
        bool use_rle = (p_comp != NULL && p_clen + 4U < nbytes);

        size_t m_clen = 0;
        uint8_t *m_comp = NULL;
        if (l->mask && use_rle) {
            m_comp = io_rle_compress(l->mask, units, 1, &m_clen);
            if (!m_comp) use_rle = false;
        }

        uint8_t lhdr[AIM_LAYER_NAME_LEN + 20];
        memset(lhdr, 0, sizeof(lhdr));
        memcpy(lhdr, l->name, AIM_LAYER_NAME_LEN);
        put_be32(lhdr + 48, (uint32_t)l->width);
        put_be32(lhdr + 52, (uint32_t)l->height);
        put_be32(lhdr + 56, (uint32_t)l->offset_x);
        put_be32(lhdr + 60, (uint32_t)l->offset_y);
        lhdr[64] = l->opacity;
        lhdr[65] = (uint8_t)l->blend_mode;
        lhdr[66] = l->visible ? 1 : 0;
        /* flags: bit0=locked, bit1=alpha_locked, bit2=has_mask, bit3=mask_enabled, bit4=rle, bit5=text, bit6=mod4, bit7=style */
        bool has_mod4  = l->is_group || l->parent_group_id != 0 || l->clipped || (l->adj_kind != AIM_ADJ_NONE);
        bool has_style = aim_layer_has_style(l);
        uint8_t flags = 0;
        if (l->locked)        flags |= 0x01;
        if (l->alpha_locked)  flags |= 0x02;
        if (l->mask)          flags |= 0x04;
        if (l->mask_enabled)  flags |= 0x08;
        if (use_rle)          flags |= 0x10;
        if (l->is_text_layer) flags |= 0x20;
        if (has_mod4)         flags |= 0x40;
        if (has_style)        flags |= 0x80;
        lhdr[67] = flags;

        bool ok = (fwrite(lhdr, 1, sizeof(lhdr), fp) == sizeof(lhdr));
        if (ok) {
            if (use_rle) {
                uint8_t szb[4];
                put_be32(szb, (uint32_t)p_clen);
                ok = (fwrite(szb, 1, 4, fp) == 4) && (fwrite(p_comp, 1, p_clen, fp) == p_clen);
            } else {
                ok = (fwrite(l->pixels, 1, nbytes, fp) == nbytes);
            }
        }
        if (ok && l->mask) {
            if (use_rle && m_comp) {
                uint8_t szb[4];
                put_be32(szb, (uint32_t)m_clen);
                ok = (fwrite(szb, 1, 4, fp) == 4) && (fwrite(m_comp, 1, m_clen, fp) == m_clen);
            } else {
                ok = (fwrite(l->mask, 1, units, fp) == units);
            }
        }
        if (ok && l->is_text_layer) {
            size_t flen = strlen(l->text_font);
            size_t tlen = strlen(l->text_string);
            if (flen > 255U) flen = 255U;
            if (tlen > 1024U) tlen = 1024U;
            uint8_t thdr[20];
            put_be32(thdr + 0,  (uint32_t)l->text_x);
            put_be32(thdr + 4,  (uint32_t)l->text_y);
            put_be32(thdr + 8,  (uint32_t)l->text_size);
            thdr[12] = l->text_color.r;
            thdr[13] = l->text_color.g;
            thdr[14] = l->text_color.b;
            thdr[15] = l->text_color.a;
            /* Bit 7 (0x80) signals Module 6 extended typography 20-byte block follows text_string */
            thdr[16] = (uint8_t)(((uint8_t)l->text_align & 0x0FU) | 0x80U);
            thdr[17] = (uint8_t)flen;
            put_be16(thdr + 18, (uint16_t)tlen);
            ok = (fwrite(thdr, 1, sizeof(thdr), fp) == sizeof(thdr));
            if (ok && flen > 0) ok = (fwrite(l->text_font, 1, flen, fp) == flen);
            if (ok && tlen > 0) ok = (fwrite(l->text_string, 1, tlen, fp) == tlen);
            if (ok) {
                uint8_t text6[20];
                memset(text6, 0, sizeof(text6));
                put_be32(text6 + 0, (uint32_t)l->text_box_w);
                put_be32(text6 + 4, (uint32_t)l->text_box_h);
                put_be16(text6 + 8, (uint16_t)(l->text_line_spacing > 0 ? l->text_line_spacing : 120));
                put_be16(text6 + 10, (uint16_t)(int16_t)l->text_letter_spacing);
                text6[12] = l->text_style;
                text6[13] = l->text_outline_width > 0 ? l->text_outline_width : 1;
                text6[14] = l->text_outline_color.r;
                text6[15] = l->text_outline_color.g;
                text6[16] = l->text_outline_color.b;
                text6[17] = l->text_outline_color.a;
                ok = (fwrite(text6, 1, sizeof(text6), fp) == sizeof(text6));
            }
        }
        if (ok && has_mod4) {
            uint8_t m4[20];
            memset(m4, 0, sizeof(m4));
            uint8_t f4 = 0;
            if (l->is_group)        f4 |= 0x01;
            if (l->group_collapsed) f4 |= 0x02;
            if (l->clipped)         f4 |= 0x04;
            m4[0] = f4;
            m4[1] = (uint8_t)l->adj_kind;
            put_be16(m4 + 2, l->group_id);
            put_be16(m4 + 4, l->parent_group_id);
            put_be32(m4 + 8,  (uint32_t)l->adj_p0);
            put_be32(m4 + 12, (uint32_t)l->adj_p1);
            put_be32(m4 + 16, (uint32_t)l->adj_p2);
            ok = (fwrite(m4, 1, sizeof(m4), fp) == sizeof(m4));
        }
        if (ok && has_style) {
            const AimLayerStyle *st = &l->style;
            uint8_t sb[32];
            memset(sb, 0, sizeof(sb));
            uint8_t sf = 0;
            if (st->shadow_enabled) sf |= 0x01;
            if (st->glow_enabled)   sf |= 0x02;
            if (st->stroke_enabled) sf |= 0x04;
            sb[0] = sf;
            sb[1] = st->stroke_position;
            put_be16(sb + 2, (uint16_t)(int16_t)st->shadow_ox);
            put_be16(sb + 4, (uint16_t)(int16_t)st->shadow_oy);
            sb[6]  = (uint8_t)aim_clamp_u8(st->shadow_blur);
            sb[7]  = st->shadow_opacity;
            sb[8]  = st->shadow_color.r;
            sb[9]  = st->shadow_color.g;
            sb[10] = st->shadow_color.b;
            sb[11] = st->shadow_color.a;
            sb[12] = (uint8_t)aim_clamp_u8(st->glow_radius);
            sb[13] = st->glow_opacity;
            sb[14] = st->glow_color.r;
            sb[15] = st->glow_color.g;
            sb[16] = st->glow_color.b;
            sb[17] = st->glow_color.a;
            sb[18] = (uint8_t)aim_clamp_u8(st->stroke_width);
            sb[19] = st->stroke_opacity;
            sb[20] = st->stroke_color.r;
            sb[21] = st->stroke_color.g;
            sb[22] = st->stroke_color.b;
            sb[23] = st->stroke_color.a;
            ok = (fwrite(sb, 1, sizeof(sb), fp) == sizeof(sb));
        }
        free(p_comp);
        free(m_comp);
        if (!ok) {
            fclose(fp);
            return AIM_ERR_IO;
        }
    }

    fclose(fp);
    snprintf(doc->filename, sizeof(doc->filename), "%s", path);
    doc->modified = false;
    return AIM_OK;
}

static AimDocument *load_aim(const char *path, AimError *err_out) {
    FILE *fp = fopen(path, "rb");
    if (!fp) { if (err_out) *err_out = AIM_ERR_IO; return NULL; }

    uint8_t hdr[24];
    if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr) || memcmp(hdr, "AIM1", 4) != 0) {
        fclose(fp);
        if (err_out) *err_out = AIM_ERR_UNSUPPORTED;
        return NULL;
    }

    uint16_t ver = get_be16(hdr + 4);
    int32_t w = (int32_t)get_be32(hdr + 8);
    int32_t h = (int32_t)get_be32(hdr + 12);
    int32_t lcount = (int32_t)get_be32(hdr + 16);
    int32_t active = (int32_t)get_be32(hdr + 20);
    if ((ver < 1 || ver > 6) || w <= 0 || h <= 0 || lcount <= 0 || lcount > AIM_MAX_LAYERS) {
        fclose(fp);
        if (err_out) *err_out = AIM_ERR_INVALID;
        return NULL;
    }

    AimDocument *doc = aim_doc_create(w, h, false);
    if (!doc) { fclose(fp); if (err_out) *err_out = AIM_ERR_NOMEM; return NULL; }

    /* Remove initial placeholder layer */
    aim_layer_destroy(doc->layers[0]);
    doc->layers[0] = NULL;
    doc->layer_count = 0;

    for (int32_t i = 0; i < lcount; i++) {
        uint8_t lhdr[AIM_LAYER_NAME_LEN + 20];
        if (fread(lhdr, 1, sizeof(lhdr), fp) != sizeof(lhdr)) {
            fclose(fp);
            aim_doc_destroy(doc);
            if (err_out) *err_out = AIM_ERR_IO;
            return NULL;
        }
        char name[AIM_LAYER_NAME_LEN];
        memcpy(name, lhdr, AIM_LAYER_NAME_LEN);
        name[AIM_LAYER_NAME_LEN - 1] = '\0';

        int32_t lw = (int32_t)get_be32(lhdr + 48);
        int32_t lh = (int32_t)get_be32(lhdr + 52);
        AimLayer *layer = aim_layer_create(name, lw, lh, aim_rgba(0, 0, 0, 0));
        if (!layer) {
            fclose(fp);
            aim_doc_destroy(doc);
            if (err_out) *err_out = AIM_ERR_NOMEM;
            return NULL;
        }
        layer->offset_x = (int32_t)get_be32(lhdr + 56);
        layer->offset_y = (int32_t)get_be32(lhdr + 60);
        layer->opacity = lhdr[64];
        layer->blend_mode = (AimBlendMode)(lhdr[65] < AIM_BLEND_COUNT ? lhdr[65] : 0);
        layer->visible = lhdr[66] != 0;

        uint8_t flags = lhdr[67];
        layer->locked = (flags & 0x01) != 0;
        if (ver >= 2) {
            layer->alpha_locked = (flags & 0x02) != 0;
        }
        bool is_rle = (ver >= 3) && ((flags & 0x10) != 0);

        size_t units  = (size_t)lw * (size_t)lh;
        size_t nbytes = units * sizeof(AimPixel);
        bool px_ok = false;
        if (is_rle) {
            uint8_t szb[4];
            if (fread(szb, 1, 4, fp) == 4) {
                uint32_t clen = get_be32(szb);
                uint8_t *cbuf = (clen > 0 && clen <= nbytes * 2U + 64U) ? (uint8_t *)malloc(clen) : NULL;
                if (cbuf) {
                    if (fread(cbuf, 1, clen, fp) == clen) {
                        px_ok = io_rle_decompress(cbuf, clen, (uint8_t *)layer->pixels, units, sizeof(AimPixel));
                    }
                    free(cbuf);
                }
            }
        } else {
            px_ok = (fread(layer->pixels, 1, nbytes, fp) == nbytes);
        }
        if (!px_ok) {
            aim_layer_destroy(layer);
            fclose(fp);
            aim_doc_destroy(doc);
            if (err_out) *err_out = AIM_ERR_IO;
            return NULL;
        }
        if (ver >= 2 && (flags & 0x04)) {
            if (!aim_layer_add_mask(layer, 255)) {
                aim_layer_destroy(layer);
                fclose(fp);
                aim_doc_destroy(doc);
                if (err_out) *err_out = AIM_ERR_NOMEM;
                return NULL;
            }
            bool mk_ok = false;
            if (is_rle) {
                uint8_t szb[4];
                if (fread(szb, 1, 4, fp) == 4) {
                    uint32_t clen = get_be32(szb);
                    uint8_t *cbuf = (clen > 0 && clen <= units * 2U + 64U) ? (uint8_t *)malloc(clen) : NULL;
                    if (cbuf) {
                        if (fread(cbuf, 1, clen, fp) == clen) {
                            mk_ok = io_rle_decompress(cbuf, clen, layer->mask, units, 1);
                        }
                        free(cbuf);
                    }
                }
            } else {
                mk_ok = (fread(layer->mask, 1, units, fp) == units);
            }
            if (!mk_ok) {
                aim_layer_destroy(layer);
                fclose(fp);
                aim_doc_destroy(doc);
                if (err_out) *err_out = AIM_ERR_IO;
                return NULL;
            }
            layer->mask_enabled = (flags & 0x08) != 0;
        }
        if (ver >= 4 && (flags & 0x20)) {
            uint8_t thdr[20];
            if (fread(thdr, 1, sizeof(thdr), fp) != sizeof(thdr)) {
                aim_layer_destroy(layer);
                fclose(fp);
                aim_doc_destroy(doc);
                if (err_out) *err_out = AIM_ERR_IO;
                return NULL;
            }
            layer->is_text_layer = true;
            layer->text_x     = (int32_t)get_be32(thdr + 0);
            layer->text_y     = (int32_t)get_be32(thdr + 4);
            layer->text_size  = (int32_t)get_be32(thdr + 8);
            layer->text_color = aim_rgba(thdr[12], thdr[13], thdr[14], thdr[15]);
            bool has_ext_typo = (ver >= 6) && ((thdr[16] & 0x80U) != 0);
            uint8_t raw_align = (uint8_t)(thdr[16] & 0x0FU);
            layer->text_align = (AimTextAlign)(raw_align < AIM_TEXT_ALIGN_COUNT ? raw_align : 0);
            layer->text_box_w          = 0;
            layer->text_box_h          = 0;
            layer->text_line_spacing   = 120;
            layer->text_letter_spacing = 0;
            layer->text_style          = 0;
            layer->text_outline_width  = 1;
            layer->text_outline_color  = aim_rgba(0, 0, 0, 0);
            uint32_t flen = thdr[17];
            uint32_t tlen = get_be16(thdr + 18);
            memset(layer->text_font, 0, sizeof(layer->text_font));
            memset(layer->text_string, 0, sizeof(layer->text_string));
            if (flen > 0) {
                uint32_t keep = flen < (sizeof(layer->text_font) - 1) ? flen : (uint32_t)(sizeof(layer->text_font) - 1);
                if (fread(layer->text_font, 1, keep, fp) != keep) {
                    aim_layer_destroy(layer); fclose(fp); aim_doc_destroy(doc);
                    if (err_out) *err_out = AIM_ERR_IO;
                    return NULL;
                }
                if (flen > keep) fseek(fp, (long)(flen - keep), SEEK_CUR);
            }
            if (tlen > 0) {
                uint32_t keep = tlen < (sizeof(layer->text_string) - 1) ? tlen : (uint32_t)(sizeof(layer->text_string) - 1);
                if (fread(layer->text_string, 1, keep, fp) != keep) {
                    aim_layer_destroy(layer); fclose(fp); aim_doc_destroy(doc);
                    if (err_out) *err_out = AIM_ERR_IO;
                    return NULL;
                }
                if (tlen > keep) fseek(fp, (long)(tlen - keep), SEEK_CUR);
            }
            if (has_ext_typo) {
                uint8_t text6[20];
                if (fread(text6, 1, sizeof(text6), fp) != sizeof(text6)) {
                    aim_layer_destroy(layer); fclose(fp); aim_doc_destroy(doc);
                    if (err_out) *err_out = AIM_ERR_IO;
                    return NULL;
                }
                layer->text_box_w          = (int32_t)get_be32(text6 + 0);
                layer->text_box_h          = (int32_t)get_be32(text6 + 4);
                layer->text_line_spacing   = (int32_t)get_be16(text6 + 8);
                if (layer->text_line_spacing < 60 || layer->text_line_spacing > 300) layer->text_line_spacing = 120;
                layer->text_letter_spacing = (int32_t)(int16_t)get_be16(text6 + 10);
                layer->text_style          = text6[12];
                layer->text_outline_width  = text6[13] > 0 ? text6[13] : 1;
                layer->text_outline_color  = aim_rgba(text6[14], text6[15], text6[16], text6[17]);
            }
        }
        if (ver >= 5 && (flags & 0x40)) {
            uint8_t m4[20];
            if (fread(m4, 1, sizeof(m4), fp) != sizeof(m4)) {
                aim_layer_destroy(layer); fclose(fp); aim_doc_destroy(doc);
                if (err_out) *err_out = AIM_ERR_IO;
                return NULL;
            }
            layer->is_group        = (m4[0] & 0x01) != 0;
            layer->group_collapsed = (m4[0] & 0x02) != 0;
            layer->clipped         = (m4[0] & 0x04) != 0;
            layer->adj_kind        = (AimAdjKind)(m4[1] < AIM_ADJ_COUNT ? m4[1] : 0);
            layer->group_id        = get_be16(m4 + 2);
            layer->parent_group_id = get_be16(m4 + 4);
            layer->adj_p0          = (int32_t)get_be32(m4 + 8);
            layer->adj_p1          = (int32_t)get_be32(m4 + 12);
            layer->adj_p2          = (int32_t)get_be32(m4 + 16);
            if (layer->group_id >= doc->next_group_id) {
                doc->next_group_id = (uint16_t)(layer->group_id + 1U);
            }
        }
        if (ver >= 6 && (flags & 0x80)) {
            uint8_t sb[32];
            if (fread(sb, 1, sizeof(sb), fp) != sizeof(sb)) {
                aim_layer_destroy(layer); fclose(fp); aim_doc_destroy(doc);
                if (err_out) *err_out = AIM_ERR_IO;
                return NULL;
            }
            AimLayerStyle *st = &layer->style;
            aim_layer_style_defaults(st);
            st->shadow_enabled  = (sb[0] & 0x01) != 0;
            st->glow_enabled    = (sb[0] & 0x02) != 0;
            st->stroke_enabled  = (sb[0] & 0x04) != 0;
            st->stroke_position = (sb[1] <= 2) ? sb[1] : 0;
            st->shadow_ox       = (int16_t)get_be16(sb + 2);
            st->shadow_oy       = (int16_t)get_be16(sb + 4);
            st->shadow_blur     = sb[6];
            st->shadow_opacity  = sb[7];
            st->shadow_color    = aim_rgba(sb[8], sb[9], sb[10], sb[11]);
            st->glow_radius     = sb[12] > 0 ? sb[12] : 1;
            st->glow_opacity    = sb[13];
            st->glow_color      = aim_rgba(sb[14], sb[15], sb[16], sb[17]);
            st->stroke_width    = sb[18] > 0 ? sb[18] : 1;
            st->stroke_opacity  = sb[19];
            st->stroke_color    = aim_rgba(sb[20], sb[21], sb[22], sb[23]);
            layer->style_dirty  = aim_layer_has_style(layer);
        }
        doc->layers[doc->layer_count++] = layer;
    }

    fclose(fp);
    doc->active_layer = (active >= 0 && active < doc->layer_count) ? active : 0;
    snprintf(doc->filename, sizeof(doc->filename), "%s", path);
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    doc->modified = false;
    if (err_out) *err_out = AIM_OK;
    return doc;
}

/* ---------- 32-bit TGA ---------- */
static AimError save_tga(AimDocument *doc, const char *path) {
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    FILE *fp = fopen(path, "wb");
    if (!fp) return AIM_ERR_IO;

    uint8_t hdr[18];
    memset(hdr, 0, sizeof(hdr));
    hdr[2] = 2; /* Uncompressed true-color */
    put_le16(hdr + 12, (uint16_t)doc->width);
    put_le16(hdr + 14, (uint16_t)doc->height);
    hdr[16] = 32;   /* 32bpp BGRA */
    hdr[17] = 0x28; /* Top-left origin + 8-bit alpha */
    fwrite(hdr, 1, sizeof(hdr), fp);

    uint8_t *row = (uint8_t *)malloc((size_t)doc->width * 4);
    if (!row) { fclose(fp); return AIM_ERR_NOMEM; }

    for (int32_t y = 0; y < doc->height; y++) {
        const AimPixel *src = doc->composite + (size_t)y * (size_t)doc->width;
        for (int32_t x = 0; x < doc->width; x++) {
            row[x * 4 + 0] = src[x].b;
            row[x * 4 + 1] = src[x].g;
            row[x * 4 + 2] = src[x].r;
            row[x * 4 + 3] = src[x].a;
        }
        fwrite(row, 1, (size_t)doc->width * 4, fp);
    }
    free(row);
    fclose(fp);
    return AIM_OK;
}

static AimPixel *load_tga_pixels(const char *path, int32_t *out_w, int32_t *out_h) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;

    uint8_t hdr[18];
    if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr)) { fclose(fp); return NULL; }
    if (hdr[2] != 2 || (hdr[16] != 24 && hdr[16] != 32)) { fclose(fp); return NULL; }

    if (hdr[0] > 0) fseek(fp, hdr[0], SEEK_CUR);
    int32_t w = (int32_t)get_le16(hdr + 12);
    int32_t h = (int32_t)get_le16(hdr + 14);
    int bpp = hdr[16] / 8;
    bool top_down = (hdr[17] & 0x20) != 0;
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) { fclose(fp); return NULL; }

    AimPixel *pix = (AimPixel *)malloc((size_t)w * (size_t)h * sizeof(AimPixel));
    uint8_t *row = (uint8_t *)malloc((size_t)w * (size_t)bpp);
    if (!pix || !row) { free(pix); free(row); fclose(fp); return NULL; }

    for (int32_t y = 0; y < h; y++) {
        if (fread(row, 1, (size_t)w * (size_t)bpp, fp) != (size_t)w * (size_t)bpp) {
            free(pix); free(row); fclose(fp); return NULL;
        }
        int32_t dy = top_down ? y : (h - 1 - y);
        AimPixel *dst = pix + (size_t)dy * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            dst[x].b = row[x * bpp + 0];
            dst[x].g = row[x * bpp + 1];
            dst[x].r = row[x * bpp + 2];
            dst[x].a = (bpp == 4) ? row[x * bpp + 3] : 255;
        }
    }
    free(row);
    fclose(fp);
    *out_w = w;
    *out_h = h;
    return pix;
}

/* ---------- 24-bit BMP ---------- */
static AimError save_bmp(AimDocument *doc, const char *path) {
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    FILE *fp = fopen(path, "wb");
    if (!fp) return AIM_ERR_IO;

    uint32_t row_stride = ((uint32_t)doc->width * 3U + 3U) & ~3U;
    uint32_t img_size = row_stride * (uint32_t)doc->height;
    uint8_t hdr[54];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B'; hdr[1] = 'M';
    put_le32(hdr + 2, 54U + img_size);
    put_le32(hdr + 10, 54U);
    put_le32(hdr + 14, 40U);
    put_le32(hdr + 18, (uint32_t)doc->width);
    put_le32(hdr + 22, (uint32_t)doc->height);
    put_le16(hdr + 26, 1U);
    put_le16(hdr + 28, 24U);
    put_le32(hdr + 34, img_size);
    fwrite(hdr, 1, sizeof(hdr), fp);

    uint8_t *row = (uint8_t *)calloc(1, row_stride);
    if (!row) { fclose(fp); return AIM_ERR_NOMEM; }

    for (int32_t y = doc->height - 1; y >= 0; y--) {
        const AimPixel *src = doc->display + (size_t)y * (size_t)doc->width;
        for (int32_t x = 0; x < doc->width; x++) {
            row[x * 3 + 0] = src[x].b;
            row[x * 3 + 1] = src[x].g;
            row[x * 3 + 2] = src[x].r;
        }
        fwrite(row, 1, row_stride, fp);
    }
    free(row);
    fclose(fp);
    return AIM_OK;
}

static AimPixel *load_bmp_pixels(const char *path, int32_t *out_w, int32_t *out_h) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    uint8_t hdr[54];
    if (fread(hdr, 1, sizeof(hdr), fp) != sizeof(hdr) || hdr[0] != 'B' || hdr[1] != 'M') {
        fclose(fp); return NULL;
    }
    uint32_t data_off = get_le32(hdr + 10);
    int32_t w = (int32_t)get_le32(hdr + 18);
    int32_t h_raw = (int32_t)get_le32(hdr + 22);
    uint16_t bpp = get_le16(hdr + 28);
    uint32_t comp = get_le32(hdr + 30);
    bool top_down = h_raw < 0;
    int32_t h = top_down ? -h_raw : h_raw;

    if (comp != 0 || (bpp != 24 && bpp != 32) || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        fclose(fp); return NULL;
    }
    fseek(fp, (long)data_off, SEEK_SET);
    int bytes_pp = bpp / 8;
    uint32_t stride = ((uint32_t)w * (uint32_t)bytes_pp + 3U) & ~3U;

    AimPixel *pix = (AimPixel *)malloc((size_t)w * (size_t)h * sizeof(AimPixel));
    uint8_t *row = (uint8_t *)malloc(stride);
    if (!pix || !row) { free(pix); free(row); fclose(fp); return NULL; }

    for (int32_t y = 0; y < h; y++) {
        if (fread(row, 1, stride, fp) != stride) {
            free(pix); free(row); fclose(fp); return NULL;
        }
        int32_t dy = top_down ? y : (h - 1 - y);
        AimPixel *dst = pix + (size_t)dy * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            dst[x].b = row[x * bytes_pp + 0];
            dst[x].g = row[x * bytes_pp + 1];
            dst[x].r = row[x * bytes_pp + 2];
            dst[x].a = (bytes_pp == 4) ? row[x * bytes_pp + 3] : 255;
        }
    }
    free(row);
    fclose(fp);
    *out_w = w;
    *out_h = h;
    return pix;
}

/* ---------- Binary P6 PPM ---------- */
static AimError save_ppm(AimDocument *doc, const char *path) {
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    FILE *fp = fopen(path, "wb");
    if (!fp) return AIM_ERR_IO;
    fprintf(fp, "P6\n%d %d\n255\n", (int)doc->width, (int)doc->height);
    for (int32_t y = 0; y < doc->height; y++) {
        const AimPixel *src = doc->display + (size_t)y * (size_t)doc->width;
        for (int32_t x = 0; x < doc->width; x++) {
            uint8_t rgb[3] = { src[x].r, src[x].g, src[x].b };
            fwrite(rgb, 1, 3, fp);
        }
    }
    fclose(fp);
    return AIM_OK;
}

static AimPixel *load_ppm_pixels(const char *path, int32_t *out_w, int32_t *out_h) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    char magic[3] = {0};
    int w = 0, h = 0, maxv = 0;
    if (fscanf(fp, "%2s", magic) != 1 || strcmp(magic, "P6") != 0) {
        fclose(fp); return NULL;
    }
    int c;
    while ((c = fgetc(fp)) != EOF) {
        if (c == '#') { while ((c = fgetc(fp)) != EOF && c != '\n'); }
        else if (!isspace(c)) { ungetc(c, fp); break; }
    }
    if (fscanf(fp, "%d %d %d", &w, &h, &maxv) != 3 || w <= 0 || h <= 0 || maxv != 255) {
        fclose(fp); return NULL;
    }
    fgetc(fp); /* single whitespace byte after maxv */

    AimPixel *pix = (AimPixel *)malloc((size_t)w * (size_t)h * sizeof(AimPixel));
    if (!pix) { fclose(fp); return NULL; }
    for (int i = 0; i < w * h; i++) {
        uint8_t rgb[3];
        if (fread(rgb, 1, 3, fp) != 3) { free(pix); fclose(fp); return NULL; }
        pix[i] = aim_rgba(rgb[0], rgb[1], rgb[2], 255);
    }
    fclose(fp);
    *out_w = w;
    *out_h = h;
    return pix;
}

/* ---------- Classic Amiga IFF-ILBM (24-bit ByteRun1 Save + 1..8-bit Indexed & 24-bit Load) ---------- */
static size_t byterun1_pack_row(const uint8_t *src, size_t len, uint8_t *dst) {
    size_t i = 0, o = 0;
    while (i < len) {
        size_t run = 1;
        while (run < 128 && i + run < len && src[i + run] == src[i]) run++;
        if (run >= 3) {
            dst[o++] = (uint8_t)(257U - run); /* -(run - 1) as signed byte */
            dst[o++] = src[i];
            i += run;
        } else {
            size_t lit = 1;
            while (lit < 128 && i + lit < len) {
                if (i + lit + 2 < len &&
                    src[i + lit] == src[i + lit + 1] &&
                    src[i + lit] == src[i + lit + 2]) {
                    break;
                }
                lit++;
            }
            dst[o++] = (uint8_t)(lit - 1U);
            memcpy(dst + o, src + i, lit);
            o += lit;
            i += lit;
        }
    }
    return o;
}

static AimError save_ilbm24(AimDocument *doc, const char *path) {
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    FILE *fp = fopen(path, "wb");
    if (!fp) return AIM_ERR_IO;

    uint32_t row_bytes = (((uint32_t)doc->width + 15U) / 16U) * 2U;
    uint8_t *plane = (uint8_t *)malloc(row_bytes);
    uint8_t *packed = (uint8_t *)malloc(row_bytes + (row_bytes / 64U) + 16U);
    if (!plane || !packed) { free(plane); free(packed); fclose(fp); return AIM_ERR_NOMEM; }

    /* Placeholder FORM + BMHD (compression=1 ByteRun1) + BODY headers */
    uint8_t hdr[12];
    memcpy(hdr, "FORM", 4);
    put_be32(hdr + 4, 0U);
    memcpy(hdr + 8, "ILBM", 4);
    fwrite(hdr, 1, 12, fp);

    uint8_t bmhd[28];
    memset(bmhd, 0, sizeof(bmhd));
    memcpy(bmhd, "BMHD", 4);
    put_be32(bmhd + 4, 20U);
    put_be16(bmhd + 8,  (uint16_t)doc->width);
    put_be16(bmhd + 10, (uint16_t)doc->height);
    bmhd[16] = 24; /* 24 bitplanes: R0..R7, G0..G7, B0..B7 */
    bmhd[17] = 0;  /* masking: none */
    bmhd[18] = 1;  /* compression: cmpByteRun1 */
    bmhd[22] = 1;  /* xAspect */
    bmhd[23] = 1;  /* yAspect */
    put_be16(bmhd + 24, (uint16_t)doc->width);
    put_be16(bmhd + 26, (uint16_t)doc->height);
    fwrite(bmhd, 1, sizeof(bmhd), fp);

    uint8_t body_hdr[8];
    memcpy(body_hdr, "BODY", 4);
    put_be32(body_hdr + 4, 0U);
    fwrite(body_hdr, 1, 8, fp);

    uint32_t body_size = 0;
    for (int32_t y = 0; y < doc->height; y++) {
        const AimPixel *src = doc->display + (size_t)y * (size_t)doc->width;
        for (int p = 0; p < 24; p++) {
            memset(plane, 0, row_bytes);
            int ch = p / 8; /* 0=R, 1=G, 2=B */
            int bit = p & 7;
            for (int32_t x = 0; x < doc->width; x++) {
                uint8_t v = (ch == 0) ? src[x].r : (ch == 1 ? src[x].g : src[x].b);
                if (v & (1U << bit)) {
                    plane[x >> 3] |= (uint8_t)(0x80U >> (x & 7));
                }
            }
            size_t plen = byterun1_pack_row(plane, row_bytes, packed);
            fwrite(packed, 1, plen, fp);
            body_size += (uint32_t)plen;
        }
    }
    if (body_size & 1U) {
        uint8_t pad = 0;
        fwrite(&pad, 1, 1, fp);
    }

    /* Patch exact FORM & BODY chunk sizes */
    uint32_t form_size = 4U + (8U + 20U) + (8U + body_size + (body_size & 1U));
    uint8_t szb[4];
    fseek(fp, 4, SEEK_SET);
    put_be32(szb, form_size);
    fwrite(szb, 1, 4, fp);
    fseek(fp, 12 + 28 + 4, SEEK_SET);
    put_be32(szb, body_size);
    fwrite(szb, 1, 4, fp);

    free(packed);
    free(plane);
    fclose(fp);
    return AIM_OK;
}

static bool ilbm_read_plane(const uint8_t *body, uint32_t body_len, size_t *pos,
                            uint8_t *plane, uint32_t row_bytes, uint8_t comp) {
    if (comp == 0) {
        if (*pos + row_bytes > body_len) return false;
        memcpy(plane, body + *pos, row_bytes);
        *pos += row_bytes;
        return true;
    } else if (comp == 1) {
        uint32_t out = 0;
        while (out < row_bytes && *pos < body_len) {
            int8_t n = (int8_t)body[(*pos)++];
            if (n >= 0) {
                uint32_t cnt = (uint32_t)n + 1U;
                uint32_t avail = (uint32_t)(body_len - *pos);
                uint32_t take = cnt < avail ? cnt : avail;
                uint32_t copy = (out + take > row_bytes) ? (row_bytes - out) : take;
                memcpy(plane + out, body + *pos, copy);
                *pos += take;
                out += copy;
            } else if (n != -128) {
                uint32_t cnt = (uint32_t)(1 - n);
                if (*pos >= body_len) break;
                uint8_t val = body[(*pos)++];
                if (out + cnt > row_bytes) cnt = row_bytes - out;
                memset(plane + out, val, cnt);
                out += cnt;
            }
        }
        return true;
    }
    return false;
}

static AimPixel *load_ilbm24_pixels(const char *path, int32_t *out_w, int32_t *out_h) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;

    uint8_t top[12];
    if (fread(top, 1, 12, fp) != 12 || memcmp(top, "FORM", 4) != 0 || memcmp(top + 8, "ILBM", 4) != 0) {
        fclose(fp); return NULL;
    }

    int32_t w = 0, h = 0;
    uint8_t nplanes = 0, masking = 0, comp = 0;
    uint16_t trans_col = 0;
    uint32_t camg = 0;
    uint8_t *cmap = NULL;
    int32_t cmap_colors = 0;
    uint8_t *body = NULL;
    uint32_t body_len = 0;

    uint8_t chdr[8];
    while (fread(chdr, 1, 8, fp) == 8) {
        uint32_t clen = get_be32(chdr + 4);
        if (memcmp(chdr, "BMHD", 4) == 0 && clen >= 20) {
            uint8_t b[20];
            if (fread(b, 1, 20, fp) != 20) break;
            w = (int32_t)get_be16(b + 0);
            h = (int32_t)get_be16(b + 2);
            nplanes   = b[8];
            masking   = b[9];
            comp      = b[10];
            trans_col = get_be16(b + 12);
            if (clen > 20) fseek(fp, (long)(clen - 20), SEEK_CUR);
        } else if (memcmp(chdr, "CMAP", 4) == 0 && clen >= 3 && clen <= 768) {
            free(cmap);
            cmap = (uint8_t *)malloc(768);
            if (cmap) {
                memset(cmap, 0, 768);
                if (fread(cmap, 1, clen, fp) == clen) {
                    cmap_colors = (int32_t)(clen / 3U);
                }
            } else {
                fseek(fp, (long)clen, SEEK_CUR);
            }
        } else if (memcmp(chdr, "CAMG", 4) == 0 && clen >= 4) {
            uint8_t cb[4];
            if (fread(cb, 1, 4, fp) == 4) camg = get_be32(cb);
            if (clen > 4) fseek(fp, (long)(clen - 4), SEEK_CUR);
        } else if (memcmp(chdr, "BODY", 4) == 0) {
            body = (uint8_t *)malloc(clen);
            if (!body || fread(body, 1, clen, fp) != clen) { free(body); body = NULL; break; }
            body_len = clen;
        } else {
            fseek(fp, (long)clen, SEEK_CUR);
        }
        if (clen & 1U) fseek(fp, 1, SEEK_CUR);
    }
    fclose(fp);

    bool is_24 = (nplanes == 24);
    bool is_indexed = (nplanes >= 1 && nplanes <= 8);
    if (!body || (!is_24 && !is_indexed) || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        free(cmap); free(body);
        return NULL;
    }

    /* Handle OCS/ECS 4-bit CMAP scaling (if all lower nibbles are 0) & Extra-HalfBrite */
    if (is_indexed && cmap && cmap_colors > 0) {
        bool low_zero = true;
        for (int i = 0; i < cmap_colors * 3; i++) {
            if (cmap[i] & 0x0F) { low_zero = false; break; }
        }
        if (low_zero) {
            for (int i = 0; i < cmap_colors * 3; i++) cmap[i] |= (uint8_t)(cmap[i] >> 4);
        }
        if (nplanes == 6 && (camg & 0x80U) && cmap_colors <= 32) {
            for (int i = 0; i < 32; i++) {
                cmap[(32 + i) * 3 + 0] = (uint8_t)(cmap[i * 3 + 0] >> 1);
                cmap[(32 + i) * 3 + 1] = (uint8_t)(cmap[i * 3 + 1] >> 1);
                cmap[(32 + i) * 3 + 2] = (uint8_t)(cmap[i * 3 + 2] >> 1);
            }
            cmap_colors = 64;
        }
    }

    uint32_t row_bytes = (((uint32_t)w + 15U) / 16U) * 2U;
    AimPixel *pix = (AimPixel *)calloc((size_t)w * (size_t)h, sizeof(AimPixel));
    uint8_t *plane = (uint8_t *)malloc(row_bytes);
    uint8_t *idx_row = is_indexed ? (uint8_t *)malloc((size_t)w) : NULL;
    if (!pix || !plane || (is_indexed && !idx_row)) {
        free(idx_row); free(cmap); free(body); free(pix); free(plane);
        return NULL;
    }

    size_t pos = 0;
    for (int32_t y = 0; y < h; y++) {
        AimPixel *dst = pix + (size_t)y * (size_t)w;
        if (is_24) {
            for (int32_t x = 0; x < w; x++) dst[x].a = 255;
            for (int p = 0; p < 24; p++) {
                if (!ilbm_read_plane(body, body_len, &pos, plane, row_bytes, comp)) {
                    free(idx_row); free(cmap); free(body); free(pix); free(plane); return NULL;
                }
                int ch = p / 8;
                uint8_t bitmask = (uint8_t)(1U << (p & 7));
                for (int32_t x = 0; x < w; x++) {
                    if (plane[x >> 3] & (0x80U >> (x & 7))) {
                        if (ch == 0)      dst[x].r |= bitmask;
                        else if (ch == 1) dst[x].g |= bitmask;
                        else              dst[x].b |= bitmask;
                    }
                }
            }
        } else {
            memset(idx_row, 0, (size_t)w);
            for (int p = 0; p < (int)nplanes; p++) {
                if (!ilbm_read_plane(body, body_len, &pos, plane, row_bytes, comp)) {
                    free(idx_row); free(cmap); free(body); free(pix); free(plane); return NULL;
                }
                uint8_t bitmask = (uint8_t)(1U << p);
                for (int32_t x = 0; x < w; x++) {
                    if (plane[x >> 3] & (0x80U >> (x & 7))) idx_row[x] |= bitmask;
                }
            }
            bool is_ham = ((camg & 0x0800U) != 0U) && (nplanes == 6 || nplanes == 8);
            if (is_ham && cmap && cmap_colors > 0) {
                uint8_t hr = cmap[0], hg = cmap[1], hb = cmap[2];
                for (int32_t x = 0; x < w; x++) {
                    uint8_t code = idx_row[x];
                    uint8_t ctrl = (nplanes == 8) ? (code >> 6) : (code >> 4);
                    uint8_t val  = (nplanes == 8) ? (code & 0x3F) : (code & 0x0F);
                    uint8_t ch8  = (nplanes == 8) ? (uint8_t)((val << 2) | (val >> 4))
                                                  : (uint8_t)((val << 4) | val);
                    if (ctrl == 0) {
                        if (val < cmap_colors) {
                            hr = cmap[val * 3 + 0]; hg = cmap[val * 3 + 1]; hb = cmap[val * 3 + 2];
                        }
                    } else if (ctrl == 1) hb = ch8;
                    else if (ctrl == 2)   hr = ch8;
                    else                  hg = ch8;
                    dst[x] = aim_rgba(hr, hg, hb, 255);
                }
            } else {
                for (int32_t x = 0; x < w; x++) {
                    uint8_t ci = idx_row[x];
                    if (cmap && ci < cmap_colors) {
                        dst[x] = aim_rgba(cmap[ci * 3 + 0], cmap[ci * 3 + 1], cmap[ci * 3 + 2], 255);
                    } else {
                        uint8_t g = (uint8_t)((ci * 255U) / ((1U << nplanes) - 1U));
                        dst[x] = aim_rgba(g, g, g, 255);
                    }
                    if (masking == 2 && ci == trans_col) dst[x].a = 0;
                }
            }
        }

        /* Optional interleaved stencil mask plane (masking == 1) */
        if (masking == 1) {
            if (!ilbm_read_plane(body, body_len, &pos, plane, row_bytes, comp)) {
                free(idx_row); free(cmap); free(body); free(pix); free(plane); return NULL;
            }
            for (int32_t x = 0; x < w; x++) {
                if ((plane[x >> 3] & (0x80U >> (x & 7))) == 0) dst[x].a = 0;
            }
        }
    }

    free(idx_row);
    free(cmap);
    free(plane);
    free(body);
    *out_w = w;
    *out_h = h;
    return pix;
}

/* In-memory IFF-ILBM24 encode & general IFF-ILBM decode (for AmigaOS clipboard.device) */
uint8_t *aim_ilbm24_encode_mem(const AimPixel *pixels, int32_t w, int32_t h, size_t *out_len) {
    if (!pixels || !out_len || w <= 0 || h <= 0) return NULL;
    uint32_t row_bytes = (uint32_t)(((w + 15) / 16) * 2);
    size_t body_cap = (size_t)h * 24U * ((size_t)row_bytes * 2U + 8U) + 64U;
    uint8_t *out = (uint8_t *)malloc(12U + 28U + 8U + body_cap);
    uint8_t *plane = (uint8_t *)malloc(row_bytes);
    uint8_t *packed = (uint8_t *)malloc((size_t)row_bytes * 2U + 8U);
    if (!out || !plane || !packed) { free(out); free(plane); free(packed); return NULL; }

    size_t wp = 0;
    memcpy(out + wp, "FORM\0\0\0\0ILBM", 12); wp += 12;

    uint8_t bmhd[28];
    memset(bmhd, 0, sizeof(bmhd));
    memcpy(bmhd, "BMHD", 4);
    put_be32(bmhd + 4, 20);
    put_be16(bmhd + 8,  (uint16_t)w);
    put_be16(bmhd + 10, (uint16_t)h);
    bmhd[16] = 24;
    bmhd[17] = 0;
    bmhd[18] = 1; /* ByteRun1 */
    bmhd[22] = 1; bmhd[23] = 1;
    put_be16(bmhd + 24, (uint16_t)w);
    put_be16(bmhd + 26, (uint16_t)h);
    memcpy(out + wp, bmhd, 28); wp += 28;

    size_t body_hdr = wp;
    memcpy(out + wp, "BODY\0\0\0\0", 8); wp += 8;

    uint32_t body_size = 0;
    for (int32_t y = 0; y < h; y++) {
        const AimPixel *row = pixels + (size_t)y * (size_t)w;
        for (int32_t p = 0; p < 24; p++) {
            memset(plane, 0, row_bytes);
            int32_t ch = p / 8;
            uint8_t mask = (uint8_t)(1U << (p & 7));
            for (int32_t x = 0; x < w; x++) {
                uint8_t v = (ch == 0) ? row[x].r : (ch == 1 ? row[x].g : row[x].b);
                if (v & mask) plane[x >> 3] |= (uint8_t)(0x80U >> (x & 7));
            }
            size_t plen = byterun1_pack_row(plane, row_bytes, packed);
            memcpy(out + wp, packed, plen);
            wp += plen;
            body_size += (uint32_t)plen;
        }
    }
    if (body_size & 1U) out[wp++] = 0;

    put_be32(out + 4, (uint32_t)(wp - 8U));
    put_be32(out + body_hdr + 4, body_size);
    free(plane);
    free(packed);
    *out_len = wp;
    return out;
}

AimPixel *aim_ilbm_decode_mem(const uint8_t *data, size_t len, int32_t *out_w, int32_t *out_h) {
    if (!data || len < 32 || !out_w || !out_h) return NULL;
    if (memcmp(data, "FORM", 4) != 0 || memcmp(data + 8, "ILBM", 4) != 0) return NULL;

    int32_t w = 0, h = 0;
    uint8_t nplanes = 0, masking = 0, comp = 0;
    uint16_t trans_col = 0;
    uint32_t camg = 0;
    uint8_t cmap[768];
    int32_t cmap_colors = 0;
    const uint8_t *body = NULL;
    uint32_t body_len = 0;

    size_t p = 12;
    while (p + 8U <= len) {
        uint32_t clen = get_be32(data + p + 4);
        const uint8_t *cd = data + p + 8U;
        if (clen > len - p - 8U) break;
        if (memcmp(data + p, "BMHD", 4) == 0 && clen >= 20) {
            w = (int32_t)get_be16(cd + 0);
            h = (int32_t)get_be16(cd + 2);
            nplanes   = cd[8];
            masking   = cd[9];
            comp      = cd[10];
            trans_col = get_be16(cd + 12);
        } else if (memcmp(data + p, "CMAP", 4) == 0 && clen >= 3 && clen <= 768) {
            memset(cmap, 0, sizeof(cmap));
            memcpy(cmap, cd, clen);
            cmap_colors = (int32_t)(clen / 3U);
        } else if (memcmp(data + p, "CAMG", 4) == 0 && clen >= 4) {
            camg = get_be32(cd);
        } else if (memcmp(data + p, "BODY", 4) == 0) {
            body = cd;
            body_len = clen;
        }
        size_t step = 8U + (size_t)clen + ((size_t)clen & 1U);
        if (step > len - p) break;
        p += step;
    }

    if (!body || w <= 0 || h <= 0 || w > 4096 || h > 4096 ||
        (nplanes != 24 && nplanes != 32 && (nplanes < 1 || nplanes > 8))) {
        return NULL;
    }

    /* Handle OCS/ECS 4-bit CMAP scaling (when all lower nibbles are 0) */
    if (nplanes <= 8 && cmap_colors > 0) {
        bool low_zero = true;
        for (int i = 0; i < cmap_colors * 3; i++) {
            if (cmap[i] & 0x0F) { low_zero = false; break; }
        }
        if (low_zero) {
            for (int i = 0; i < cmap_colors * 3; i++) cmap[i] |= (uint8_t)(cmap[i] >> 4);
        }
    }

    bool is_ehb = (nplanes == 6) && ((camg & 0x0080U) != 0U) && ((camg & 0x0800U) == 0U);
    if (is_ehb && cmap_colors >= 32) {
        for (int i = 0; i < 32; i++) {
            cmap[(32 + i) * 3 + 0] = (uint8_t)(cmap[i * 3 + 0] >> 1);
            cmap[(32 + i) * 3 + 1] = (uint8_t)(cmap[i * 3 + 1] >> 1);
            cmap[(32 + i) * 3 + 2] = (uint8_t)(cmap[i * 3 + 2] >> 1);
        }
        cmap_colors = 64;
    }

    uint32_t row_bytes = (uint32_t)(((w + 15) / 16) * 2);
    AimPixel *pix = (AimPixel *)calloc((size_t)w * (size_t)h, sizeof(AimPixel));
    uint8_t *plane = (uint8_t *)malloc(row_bytes);
    uint8_t *idx_row = (nplanes <= 8) ? (uint8_t *)malloc((size_t)w) : NULL;
    if (!pix || !plane || (nplanes <= 8 && !idx_row)) {
        free(pix); free(plane); free(idx_row); return NULL;
    }

    size_t pos = 0;
    for (int32_t y = 0; y < h; y++) {
        AimPixel *dst = pix + (size_t)y * (size_t)w;
        if (nplanes == 24 || nplanes == 32) {
            for (int32_t x = 0; x < w; x++) dst[x] = aim_rgba(0, 0, 0, (nplanes == 32) ? 0 : 255);
            for (int32_t pl = 0; pl < (int32_t)nplanes; pl++) {
                if (!ilbm_read_plane(body, body_len, &pos, plane, row_bytes, comp)) {
                    free(idx_row); free(plane); free(pix); return NULL;
                }
                int32_t ch = pl / 8;
                uint8_t bitmask = (uint8_t)(1U << (pl & 7));
                for (int32_t x = 0; x < w; x++) {
                    if (plane[x >> 3] & (0x80U >> (x & 7))) {
                        if (ch == 0) dst[x].r |= bitmask;
                        else if (ch == 1) dst[x].g |= bitmask;
                        else if (ch == 2) dst[x].b |= bitmask;
                        else dst[x].a |= bitmask;
                    }
                }
            }
        } else {
            memset(idx_row, 0, (size_t)w);
            for (int32_t pl = 0; pl < nplanes; pl++) {
                if (!ilbm_read_plane(body, body_len, &pos, plane, row_bytes, comp)) {
                    free(idx_row); free(plane); free(pix); return NULL;
                }
                uint8_t bitmask = (uint8_t)(1U << pl);
                for (int32_t x = 0; x < w; x++) {
                    if (plane[x >> 3] & (0x80U >> (x & 7))) idx_row[x] |= bitmask;
                }
            }
            bool is_ham = ((camg & 0x0800U) != 0U) && (nplanes == 6 || nplanes == 8);
            if (is_ham && cmap_colors > 0) {
                uint8_t hr = cmap[0], hg = cmap[1], hb = cmap[2];
                for (int32_t x = 0; x < w; x++) {
                    uint8_t code = idx_row[x];
                    uint8_t ctrl = (nplanes == 8) ? (code >> 6) : (code >> 4);
                    uint8_t val  = (nplanes == 8) ? (code & 0x3F) : (code & 0x0F);
                    uint8_t ch8  = (nplanes == 8) ? (uint8_t)((val << 2) | (val >> 4))
                                                  : (uint8_t)((val << 4) | val);
                    if (ctrl == 0 && val < cmap_colors) {
                        hr = cmap[val * 3 + 0]; hg = cmap[val * 3 + 1]; hb = cmap[val * 3 + 2];
                    } else if (ctrl == 1) hb = ch8;
                    else if (ctrl == 2)   hr = ch8;
                    else                  hg = ch8;
                    dst[x] = aim_rgba(hr, hg, hb, 255);
                }
            } else {
                for (int32_t x = 0; x < w; x++) {
                    uint8_t ci = idx_row[x];
                    if (ci < cmap_colors) dst[x] = aim_rgba(cmap[ci * 3], cmap[ci * 3 + 1], cmap[ci * 3 + 2], 255);
                    else { uint8_t g = (uint8_t)((ci * 255U) / ((1U << nplanes) - 1U)); dst[x] = aim_rgba(g, g, g, 255); }
                    if (masking == 2 && ci == trans_col) dst[x].a = 0;
                }
            }
        }
        if (masking == 1) {
            if (!ilbm_read_plane(body, body_len, &pos, plane, row_bytes, comp)) {
                free(idx_row); free(plane); free(pix); return NULL;
            }
            for (int32_t x = 0; x < w; x++) {
                if ((plane[x >> 3] & (0x80U >> (x & 7))) == 0) dst[x].a = 0;
            }
        }
    }

    free(idx_row);
    free(plane);
    *out_w = w;
    *out_h = h;
    return pix;
}

static AimPixel *load_flat_pixels(const char *path, int32_t *w, int32_t *h) {
    AimPixel *pix = NULL;
    AimFileFormat fmt = aim_io_detect_format(path);
    if (fmt == AIM_FMT_PNG)         pix = aim_load_png_pixels(path, w, h);
    else if (fmt == AIM_FMT_JPEG)   pix = aim_load_jpeg_pixels(path, w, h);
    else if (fmt == AIM_FMT_TIFF)   pix = aim_load_tiff_pixels(path, w, h);
    else if (fmt == AIM_FMT_GIF)    pix = aim_load_gif_pixels(path, w, h);
    else if (fmt == AIM_FMT_TGA)    pix = load_tga_pixels(path, w, h);
    else if (fmt == AIM_FMT_BMP)    pix = load_bmp_pixels(path, w, h);
    else if (fmt == AIM_FMT_PPM)    pix = load_ppm_pixels(path, w, h);
    else if (fmt == AIM_FMT_ILBM24) pix = load_ilbm24_pixels(path, w, h);

    if (!pix) pix = aim_load_png_pixels(path, w, h);
    if (!pix) pix = aim_load_jpeg_pixels(path, w, h);
    if (!pix) pix = aim_load_tiff_pixels(path, w, h);
    if (!pix) pix = aim_load_gif_pixels(path, w, h);
    if (!pix) pix = load_tga_pixels(path, w, h);
    if (!pix) pix = load_bmp_pixels(path, w, h);
    if (!pix) pix = load_ppm_pixels(path, w, h);
    if (!pix) pix = load_ilbm24_pixels(path, w, h);
#ifdef __AMIGA__
    if (!pix) pix = aim_amiga_load_datatype(path, w, h);
#endif
    return pix;
}

AimError aim_io_save_ex(AimDocument *doc, const char *path, AimFileFormat fmt,
                        const AimExportOptions *opt) {
    if (!doc || !path || !path[0]) return AIM_ERR_INVALID;
    static AimExportOptions def;
    if (!opt) { aim_export_options_defaults(&def); opt = &def; }
    if (fmt == AIM_FMT_AUTO) fmt = aim_io_detect_format(path);
    switch (fmt) {
    case AIM_FMT_AIM:    return save_aim(doc, path);
    case AIM_FMT_PSD:    return aim_save_psd(doc, path);
    case AIM_FMT_INFO:   return aim_save_amiga_icon(doc, path, opt);
    case AIM_FMT_PNG:
        aim_doc_mark_all_dirty(doc);
        aim_doc_composite(doc);
        return aim_save_png_ex(path, doc->composite, doc->width, doc->height, opt);
    case AIM_FMT_JPEG:
        aim_doc_mark_all_dirty(doc);
        aim_doc_composite(doc);
        return aim_save_jpeg_ex(path, doc->composite, doc->width, doc->height, opt);
    case AIM_FMT_TIFF:
        aim_doc_mark_all_dirty(doc);
        aim_doc_composite(doc);
        return aim_save_tiff_ex(path, opt->tiff_rgba ? doc->composite : doc->display,
                                doc->width, doc->height, opt);
    case AIM_FMT_GIF:
        aim_doc_mark_all_dirty(doc);
        aim_doc_composite(doc);
        return aim_save_gif_ex(path, opt->gif_transparent ? doc->composite : doc->display,
                               doc->width, doc->height, opt);
    case AIM_FMT_TGA:    return save_tga(doc, path);
    case AIM_FMT_BMP:    return save_bmp(doc, path);
    case AIM_FMT_PPM:    return save_ppm(doc, path);
    case AIM_FMT_ILBM24: return save_ilbm24(doc, path);
    case AIM_FMT_HAM6:
        aim_doc_mark_all_dirty(doc);
        aim_doc_composite(doc);
        return aim_save_ilbm_ham6(path, doc->display, doc->width, doc->height);
    case AIM_FMT_HAM8:
        aim_doc_mark_all_dirty(doc);
        aim_doc_composite(doc);
        return aim_save_ilbm_ham8(path, doc->display, doc->width, doc->height);
    case AIM_FMT_EHB:
        aim_doc_mark_all_dirty(doc);
        aim_doc_composite(doc);
        return aim_save_ilbm_ehb(path, doc->display, doc->width, doc->height);
    case AIM_FMT_ILBM_IDX: {
        aim_doc_mark_all_dirty(doc);
        aim_doc_composite(doc);
        static AimPalette pal;
        if (opt->use_custom_palette && opt->palette.count >= 2) {
            pal = opt->palette;
        } else {
            aim_palette_init(&pal, opt->idx_colors);
            aim_palette_quantize(doc->display, doc->width, doc->height,
                                 opt->idx_colors, opt->gif_transparent, &pal);
        }
        return aim_save_ilbm_indexed(path, opt->gif_transparent ? doc->composite : doc->display,
                                     doc->width, doc->height, &pal, opt->dither_mode);
    }
    default:             return AIM_ERR_UNSUPPORTED;
    }
}

AimError aim_io_save(AimDocument *doc, const char *path, AimFileFormat fmt) {
    return aim_io_save_ex(doc, path, fmt, NULL);
}

AimDocument *aim_io_load(const char *path, AimError *err_out) {
    if (!path || !path[0]) { if (err_out) *err_out = AIM_ERR_INVALID; return NULL; }

    /* Try native .aim first */
    AimError aim_err = AIM_OK;
    AimDocument *doc = load_aim(path, &aim_err);
    if (doc) {
        if (err_out) *err_out = AIM_OK;
        return doc;
    }

    /* Try multi-layer Adobe Photoshop .PSD */
    doc = aim_load_psd(path, &aim_err);
    if (doc) {
        if (err_out) *err_out = AIM_OK;
        return doc;
    }

    /* Try Amiga Workbench Icon (.info: GlowIcons / NewIcons / Classic Planar) */
    doc = aim_load_amiga_icon(path, &aim_err);
    if (doc) {
        if (err_out) *err_out = AIM_OK;
        return doc;
    }

    /* Fall back to flat image loaders (+ DataTypes on AmigaOS) */
    int32_t w = 0, h = 0;
    AimPixel *pix = load_flat_pixels(path, &w, &h);
    if (!pix) {
        if (err_out) *err_out = AIM_ERR_UNSUPPORTED;
        return NULL;
    }

    doc = aim_doc_create(w, h, false);
    if (!doc) {
        free(pix);
        if (err_out) *err_out = AIM_ERR_NOMEM;
        return NULL;
    }
    memcpy(doc->layers[0]->pixels, pix, (size_t)w * (size_t)h * sizeof(AimPixel));
    snprintf(doc->layers[0]->name, sizeof(doc->layers[0]->name), "Background");
    snprintf(doc->filename, sizeof(doc->filename), "%s", path);
    free(pix);
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    doc->modified = false;
    if (err_out) *err_out = AIM_OK;
    return doc;
}

AimError aim_io_import_layer(AimDocument *doc, const char *path) {
    if (!doc || !path) return AIM_ERR_INVALID;
    int32_t w = 0, h = 0;
    AimPixel *pix = load_flat_pixels(path, &w, &h);
    if (!pix) return AIM_ERR_UNSUPPORTED;

    const char *base = strrchr(path, '/');
    if (!base) base = strrchr(path, ':');
    base = base ? base + 1 : path;

    /* Take ownership of pix directly without allocating a second w*h*4 copy */
    AimLayer *layer = (AimLayer *)calloc(1, sizeof(AimLayer));
    if (!layer) { free(pix); return AIM_ERR_NOMEM; }
    snprintf(layer->name, sizeof(layer->name), "%s", base);
    layer->width        = w;
    layer->height       = h;
    layer->opacity      = 255;
    layer->blend_mode   = AIM_BLEND_NORMAL;
    layer->visible      = true;
    layer->mask_enabled = true;
    layer->pixels       = pix;

    if (aim_doc_insert_layer(doc, doc->active_layer + 1, layer) < 0) {
        aim_layer_destroy(layer);
        return AIM_ERR_LIMIT;
    }
    return AIM_OK;
}
