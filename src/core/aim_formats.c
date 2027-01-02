#include "aim_io.h"
#include "aim_layer.h"
#include "aim_transform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Native Zero-Dependency Codecs for Module 6:
 *   1. TIFF (Load & Save: Uncompressed, PackBits RLE, Deflate; RGB24 / RGBA32; BE/LE)
 *   2. GIF89a (Load & Save: 2..256 colors, LZW, transparency, 4-pass interlacing)
 *   3. Adobe Photoshop .PSD (Multi-layer Import & Export: 8BPS RGB/RGBA + PackBits RLE)
 * Pure C99 integer, zero FPU opcodes, Amiga stack-safe.
 */

static uint16_t rd_u16(const uint8_t *p, bool be) {
    return be ? (uint16_t)(((uint16_t)p[0] << 8) | p[1])
              : (uint16_t)(((uint16_t)p[1] << 8) | p[0]);
}
static uint32_t rd_u32(const uint8_t *p, bool be) {
    return be ? (((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3])
              : (((uint32_t)p[3] << 24) | ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | p[0]);
}
static void wr_u16(uint8_t *p, uint16_t v, bool be) {
    if (be) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xFF); }
    else    { p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8); }
}
static void wr_u32(uint8_t *p, uint32_t v, bool be) {
    if (be) {
        p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
        p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)(v & 0xFF);
    } else {
        p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8);
        p[2] = (uint8_t)(v >> 16);  p[3] = (uint8_t)(v >> 24);
    }
}

/* Shared PackBits RLE (used by TIFF & PSD) */
static size_t packbits_encode(const uint8_t *src, size_t len, uint8_t *dst) {
    size_t i = 0, o = 0;
    while (i < len) {
        size_t run = 1;
        while (i + run < len && run < 128 && src[i + run] == src[i]) run++;
        if (run >= 3) {
            dst[o++] = (uint8_t)(257U - run);
            dst[o++] = src[i];
            i += run;
        } else {
            size_t start = i, lit = 1;
            i++;
            while (i < len && lit < 128) {
                if (i + 2 < len && src[i] == src[i + 1] && src[i] == src[i + 2]) break;
                lit++; i++;
            }
            dst[o++] = (uint8_t)(lit - 1U);
            memcpy(dst + o, src + start, lit);
            o += lit;
        }
    }
    return o;
}

static size_t packbits_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t dcap) {
    size_t i = 0, o = 0;
    while (i < slen && o < dcap) {
        int8_t n = (int8_t)src[i++];
        if (n >= 0) {
            size_t cnt = (size_t)n + 1U;
            if (i + cnt > slen) cnt = slen - i;
            if (o + cnt > dcap) cnt = dcap - o;
            memcpy(dst + o, src + i, cnt);
            i += cnt; o += cnt;
        } else if (n != -128) {
            size_t cnt = (size_t)(1 - (int32_t)n);
            if (i >= slen) break;
            uint8_t v = src[i++];
            if (o + cnt > dcap) cnt = dcap - o;
            memset(dst + o, v, cnt);
            o += cnt;
        }
    }
    return o;
}

/* ==================== 1. TIFF Save & Load ==================== */

static void tiff_put_tag(uint8_t *p, uint16_t tag, uint16_t type, uint32_t count,
                         uint32_t val, bool be) {
    wr_u16(p + 0, tag, be);
    wr_u16(p + 2, type, be);
    wr_u32(p + 4, count, be);
    if (type == 3 && count == 1) {
        wr_u16(p + 8, (uint16_t)val, be);
        p[10] = 0; p[11] = 0;
    } else {
        wr_u32(p + 8, val, be);
    }
}

AimError aim_save_tiff_ex(const char *path, const AimPixel *pixels,
                          int32_t w, int32_t h, const AimExportOptions *opt) {
    if (!path || !pixels || w <= 0 || h <= 0) return AIM_ERR_INVALID;
    AimExportOptions def;
    if (!opt) { aim_export_options_defaults(&def); opt = &def; }

    bool be   = opt->tiff_big_endian;
    bool rgba = opt->tiff_rgba;
    int32_t spp = rgba ? 4 : 3;
    int32_t comp_mode = opt->tiff_comp; /* 0=None, 1=PackBits, 2=Deflate */

    size_t row_bytes = (size_t)w * (size_t)spp;
    size_t raw_sz = row_bytes * (size_t)h;
    uint8_t *raw = (uint8_t *)malloc(raw_sz);
    if (!raw) return AIM_ERR_NOMEM;

    for (int32_t y = 0; y < h; y++) {
        const AimPixel *srow = pixels + (size_t)y * (size_t)w;
        uint8_t *drow = raw + (size_t)y * row_bytes;
        if (rgba) {
            memcpy(drow, srow, row_bytes);
        } else {
            for (int32_t x = 0; x < w; x++) {
                AimPixel p = srow[x];
                drow[x * 3 + 0] = p.r;
                drow[x * 3 + 1] = p.g;
                drow[x * 3 + 2] = p.b;
            }
        }
    }

    uint8_t *payload = raw;
    size_t payload_sz = raw_sz;
    uint16_t tiff_comp_id = 1; /* Uncompressed */
    uint8_t *comp_buf = NULL;

    if (comp_mode == 1) {
        /* PackBits RLE (encoded per scanline per TIFF 6.0 spec) */
        comp_buf = (uint8_t *)malloc(raw_sz + (size_t)h * (row_bytes / 64U + 16U));
        if (comp_buf) {
            size_t wp = 0;
            for (int32_t y = 0; y < h; y++) {
                wp += packbits_encode(raw + (size_t)y * row_bytes, row_bytes, comp_buf + wp);
            }
            payload = comp_buf;
            payload_sz = wp;
            tiff_comp_id = 32773;
        }
    } else if (comp_mode == 2) {
        size_t zlen = 0;
        comp_buf = aim_zlib_compress(raw, raw_sz, 1, &zlen);
        if (comp_buf && zlen > 0) {
            payload = comp_buf;
            payload_sz = zlen;
            tiff_comp_id = 8; /* Adobe Deflate */
        }
    }

    FILE *fp = fopen(path, "wb");
    if (!fp) { free(raw); free(comp_buf); return AIM_ERR_IO; }

    /* Layout: 8-byte header | BPS array (8 bytes) | IFD (2 + N*12 + 4) | Strip Data */
    uint16_t ntags = rgba ? 11 : 10;
    uint32_t bps_off = 8U;
    uint32_t ifd_off = 16U;
    uint32_t data_off = ifd_off + 2U + (uint32_t)ntags * 12U + 4U;

    uint8_t hdr[8];
    hdr[0] = be ? 'M' : 'I';
    hdr[1] = be ? 'M' : 'I';
    wr_u16(hdr + 2, 42, be);
    wr_u32(hdr + 4, ifd_off, be);
    fwrite(hdr, 1, 8, fp);

    uint8_t bps[8];
    wr_u16(bps + 0, 8, be); wr_u16(bps + 2, 8, be);
    wr_u16(bps + 4, 8, be); wr_u16(bps + 6, 8, be);
    fwrite(bps, 1, 8, fp);

    uint8_t ifd[2 + 12 * 12 + 4];
    wr_u16(ifd, ntags, be);
    int ti = 0;
    tiff_put_tag(ifd + 2 + ti++ * 12, 256, 4, 1, (uint32_t)w, be);           /* ImageWidth */
    tiff_put_tag(ifd + 2 + ti++ * 12, 257, 4, 1, (uint32_t)h, be);           /* ImageLength */
    tiff_put_tag(ifd + 2 + ti++ * 12, 258, 3, (uint32_t)spp, bps_off, be);   /* BitsPerSample */
    tiff_put_tag(ifd + 2 + ti++ * 12, 259, 3, 1, tiff_comp_id, be);          /* Compression */
    tiff_put_tag(ifd + 2 + ti++ * 12, 262, 3, 1, 2, be);                     /* Photometric: RGB */
    tiff_put_tag(ifd + 2 + ti++ * 12, 273, 4, 1, data_off, be);              /* StripOffsets */
    tiff_put_tag(ifd + 2 + ti++ * 12, 277, 3, 1, (uint32_t)spp, be);         /* SamplesPerPixel */
    tiff_put_tag(ifd + 2 + ti++ * 12, 278, 4, 1, (uint32_t)h, be);           /* RowsPerStrip */
    tiff_put_tag(ifd + 2 + ti++ * 12, 279, 4, 1, (uint32_t)payload_sz, be);  /* StripByteCounts */
    tiff_put_tag(ifd + 2 + ti++ * 12, 284, 3, 1, 1, be);                     /* PlanarConfig: Chunky */
    if (rgba) {
        tiff_put_tag(ifd + 2 + ti++ * 12, 338, 3, 1, 2, be);                 /* ExtraSamples: Unassoc Alpha */
    }
    wr_u32(ifd + 2 + ti * 12, 0, be); /* Next IFD = 0 */
    fwrite(ifd, 1, (size_t)(2 + ti * 12 + 4), fp);
    fwrite(payload, 1, payload_sz, fp);

    bool ok = !ferror(fp);
    fclose(fp);
    free(raw);
    free(comp_buf);
    return ok ? AIM_OK : AIM_ERR_IO;
}

static uint32_t tiff_read_val(const uint8_t *data, size_t fsz, uint16_t type, uint32_t count,
                              const uint8_t *vptr, uint32_t idx, bool be) {
    size_t esz = (type == 1 || type == 2) ? 1U : (type == 3 ? 2U : 4U);
    const uint8_t *p = vptr;
    if (count * esz > 4U) {
        uint32_t off = rd_u32(vptr, be);
        if ((size_t)off + (size_t)(idx + 1U) * esz > fsz) return 0U;
        p = data + off + (size_t)idx * esz;
    } else {
        p = vptr + (size_t)idx * esz;
    }
    if (type == 1 || type == 2) return p[0];
    if (type == 3) return rd_u16(p, be);
    return rd_u32(p, be);
}

AimPixel *aim_load_tiff_pixels(const char *path, int32_t *out_w, int32_t *out_h) {
    if (!path || !out_w || !out_h) return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long lsz = ftell(fp);
    if (lsz < 16 || lsz > 32 * 1024 * 1024) { fclose(fp); return NULL; }
    fseek(fp, 0, SEEK_SET);
    size_t fsz = (size_t)lsz;
    uint8_t *data = (uint8_t *)malloc(fsz);
    if (!data || fread(data, 1, fsz, fp) != fsz) { free(data); fclose(fp); return NULL; }
    fclose(fp);

    bool be;
    if (data[0] == 'M' && data[1] == 'M') be = true;
    else if (data[0] == 'I' && data[1] == 'I') be = false;
    else { free(data); return NULL; }
    if (rd_u16(data + 2, be) != 42) { free(data); return NULL; }

    uint32_t ifd_off = rd_u32(data + 4, be);
    if (ifd_off + 2U > fsz) { free(data); return NULL; }
    uint16_t ntags = rd_u16(data + ifd_off, be);
    if (ifd_off + 2U + (size_t)ntags * 12U > fsz) { free(data); return NULL; }

    int32_t w = 0, h = 0, spp = 1, comp = 1, photo = 2, rps = 0, planar = 1;
    uint32_t so_off = 0, so_cnt = 0; uint16_t so_type = 4;
    uint32_t sb_off = 0, sb_cnt = 0; uint16_t sb_type = 4;
    uint32_t cm_off = 0, cm_cnt = 0;

    for (uint16_t i = 0; i < ntags; i++) {
        const uint8_t *e = data + ifd_off + 2U + (size_t)i * 12U;
        uint16_t tag = rd_u16(e + 0, be);
        uint16_t typ = rd_u16(e + 2, be);
        uint32_t cnt = rd_u32(e + 4, be);
        uint32_t v0  = tiff_read_val(data, fsz, typ, cnt, e + 8, 0, be);
        if (tag == 256) w = (int32_t)v0;
        else if (tag == 257) h = (int32_t)v0;
        else if (tag == 259) comp = (int32_t)v0;
        else if (tag == 262) photo = (int32_t)v0;
        else if (tag == 277) spp = (int32_t)v0;
        else if (tag == 278) rps = (int32_t)v0;
        else if (tag == 284) planar = (int32_t)v0;
        else if (tag == 273) { so_off = (uint32_t)(e + 8 - data); so_cnt = cnt; so_type = typ; }
        else if (tag == 279) { sb_off = (uint32_t)(e + 8 - data); sb_cnt = cnt; sb_type = typ; }
        else if (tag == 320) { cm_off = rd_u32(e + 8, be); cm_cnt = cnt; }
    }

    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || planar != 1 || so_cnt == 0) {
        free(data); return NULL;
    }
    if (rps <= 0) rps = h;

    AimPixel *out = (AimPixel *)calloc((size_t)w * (size_t)h, sizeof(AimPixel));
    size_t row_bytes = (size_t)w * (size_t)spp;
    size_t strip_cap = row_bytes * (size_t)(rps < h ? rps : h);
    uint8_t *sbuf = (uint8_t *)malloc(strip_cap);
    if (!out || !sbuf) { free(out); free(sbuf); free(data); return NULL; }

    int32_t y_cur = 0;
    for (uint32_t si = 0; si < so_cnt && y_cur < h; si++) {
        uint32_t soff = tiff_read_val(data, fsz, so_type, so_cnt, data + so_off, si, be);
        uint32_t sbc  = sb_cnt ? tiff_read_val(data, fsz, sb_type, sb_cnt, data + sb_off, si, be)
                               : (uint32_t)(fsz - soff);
        if ((size_t)soff + (size_t)sbc > fsz) break;
        int32_t rows = rps;
        if (y_cur + rows > h) rows = h - y_cur;
        size_t need = (size_t)rows * row_bytes;

        if (comp == 1) {
            if (sbc < need) need = sbc;
            memcpy(sbuf, data + soff, need);
        } else if (comp == 32773) {
            packbits_decode(data + soff, sbc, sbuf, need);
        } else if (comp == 8 || comp == 32946) {
            size_t got = 0;
            if (!aim_zlib_decompress(data + soff, sbc, sbuf, need, &got)) {
                free(sbuf); free(out); free(data); return NULL;
            }
        } else {
            free(sbuf); free(out); free(data); return NULL;
        }

        for (int32_t r = 0; r < rows; r++) {
            const uint8_t *sr = sbuf + (size_t)r * row_bytes;
            AimPixel *dr = out + (size_t)(y_cur + r) * (size_t)w;
            for (int32_t x = 0; x < w; x++) {
                if (photo == 3 && cm_cnt >= 768U && (size_t)cm_off + cm_cnt * 2U <= fsz) {
                    uint32_t idx = sr[x];
                    uint32_t n = cm_cnt / 3U;
                    uint8_t cr = (uint8_t)(rd_u16(data + cm_off + (idx) * 2U, be) >> 8);
                    uint8_t cg = (uint8_t)(rd_u16(data + cm_off + (n + idx) * 2U, be) >> 8);
                    uint8_t cb = (uint8_t)(rd_u16(data + cm_off + (2U * n + idx) * 2U, be) >> 8);
                    dr[x] = aim_rgba(cr, cg, cb, 255);
                } else if (spp == 1 || spp == 2) {
                    uint8_t g = sr[x * spp];
                    if (photo == 0) g = (uint8_t)(255 - g);
                    uint8_t a = (spp == 2) ? sr[x * spp + 1] : 255;
                    dr[x] = aim_rgba(g, g, g, a);
                } else if (spp >= 4) {
                    dr[x] = aim_rgba(sr[x * spp], sr[x * spp + 1], sr[x * spp + 2], sr[x * spp + 3]);
                } else {
                    dr[x] = aim_rgba(sr[x * 3], sr[x * 3 + 1], sr[x * 3 + 2], 255);
                }
            }
        }
        y_cur += rows;
    }

    free(sbuf);
    free(data);
    *out_w = w;
    *out_h = h;
    return out;
}

/* ==================== 2. GIF89a LZW Save & Load ==================== */

typedef struct {
    FILE    *fp;
    uint8_t  sub[255];
    int32_t  sub_len;
    uint32_t bit_buf;
    int32_t  bit_cnt;
} GifWriter;

static void gif_flush_sub(GifWriter *gw) {
    if (gw->sub_len > 0) {
        fputc((int)gw->sub_len, gw->fp);
        fwrite(gw->sub, 1, (size_t)gw->sub_len, gw->fp);
        gw->sub_len = 0;
    }
}

static void gif_put_code(GifWriter *gw, int32_t code, int32_t bits) {
    gw->bit_buf |= ((uint32_t)code << gw->bit_cnt);
    gw->bit_cnt += bits;
    while (gw->bit_cnt >= 8) {
        gw->sub[gw->sub_len++] = (uint8_t)(gw->bit_buf & 0xFFU);
        if (gw->sub_len == 255) gif_flush_sub(gw);
        gw->bit_buf >>= 8;
        gw->bit_cnt -= 8;
    }
}

AimError aim_save_gif_ex(const char *path, const AimPixel *pixels,
                         int32_t w, int32_t h, const AimExportOptions *opt) {
    if (!path || !pixels || w <= 0 || h <= 0 || w > 65535 || h > 65535) return AIM_ERR_INVALID;
    AimExportOptions def;
    if (!opt) { aim_export_options_defaults(&def); opt = &def; }

    AimPalette pal;
    if (opt->use_custom_palette && opt->palette.count >= 2) {
        pal = opt->palette;
    } else {
        int32_t n = opt->idx_colors;
        if (n < 2) n = 2;
        if (n > 256) n = 256;
        aim_palette_init(&pal, n);
        aim_palette_quantize(pixels, w, h, n, opt->gif_transparent, &pal);
    }

    int32_t gct_bits = 1;
    while ((1 << gct_bits) < pal.count && gct_bits < 8) gct_bits++;
    int32_t gct_size = 1 << gct_bits;
    int32_t min_code_sz = gct_bits < 2 ? 2 : gct_bits;

    size_t npix = (size_t)w * (size_t)h;
    uint8_t *idx = (uint8_t *)malloc(npix);
    uint8_t *stream = opt->gif_interlaced ? (uint8_t *)malloc(npix) : NULL;
    if (!idx || (opt->gif_interlaced && !stream)) {
        free(idx); free(stream); return AIM_ERR_NOMEM;
    }

    aim_palette_map_pixels(pixels, w, h, &pal, opt->dither_mode, idx);

    const uint8_t *src_idx = idx;
    if (opt->gif_interlaced) {
        static const int32_t pass_start[4] = { 0, 4, 2, 1 };
        static const int32_t pass_step[4]  = { 8, 8, 4, 2 };
        size_t wp = 0;
        for (int p = 0; p < 4; p++) {
            for (int32_t y = pass_start[p]; y < h; y += pass_step[p]) {
                memcpy(stream + wp, idx + (size_t)y * (size_t)w, (size_t)w);
                wp += (size_t)w;
            }
        }
        src_idx = stream;
    }

    /* Hash table for LZW (5003 prime slots, heap-allocated) */
    int32_t *ht_key = (int32_t *)malloc(5003U * sizeof(int32_t));
    int16_t *ht_val = (int16_t *)malloc(5003U * sizeof(int16_t));
    if (!ht_key || !ht_val) {
        free(idx); free(stream); free(ht_key); free(ht_val);
        return AIM_ERR_NOMEM;
    }

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        free(idx); free(stream); free(ht_key); free(ht_val);
        return AIM_ERR_IO;
    }

    /* Header + Logical Screen Descriptor */
    uint8_t hdr[13];
    memcpy(hdr, "GIF89a", 6);
    wr_u16(hdr + 6, (uint16_t)w, false);
    wr_u16(hdr + 8, (uint16_t)h, false);
    hdr[10] = (uint8_t)(0x80U | (7U << 4) | (uint32_t)(gct_bits - 1));
    hdr[11] = pal.has_transparent ? (uint8_t)pal.trans_index : 0;
    hdr[12] = 0;
    fwrite(hdr, 1, 13, fp);

    /* Global Color Table */
    for (int32_t i = 0; i < gct_size; i++) {
        AimPixel c = (i < pal.count) ? pal.colors[i] : aim_rgba(0, 0, 0, 255);
        uint8_t rgb[3] = { c.r, c.g, c.b };
        fwrite(rgb, 1, 3, fp);
    }

    /* Graphic Control Extension (when transparency is active) */
    if (pal.has_transparent) {
        uint8_t gce[8] = { 0x21, 0xF9, 0x04, 0x01, 0x00, 0x00, (uint8_t)pal.trans_index, 0x00 };
        fwrite(gce, 1, 8, fp);
    }

    /* Image Descriptor */
    uint8_t idesc[10];
    idesc[0] = 0x2C;
    wr_u16(idesc + 1, 0, false);
    wr_u16(idesc + 3, 0, false);
    wr_u16(idesc + 5, (uint16_t)w, false);
    wr_u16(idesc + 7, (uint16_t)h, false);
    idesc[9] = opt->gif_interlaced ? 0x40 : 0x00;
    fwrite(idesc, 1, 10, fp);

    fputc((int)min_code_sz, fp);

    /* Variable-width LZW encoder (clear_code = 1 << min_code_sz, max 4096) */
    GifWriter gw;
    memset(&gw, 0, sizeof(gw));
    gw.fp = fp;

    int32_t clear_code = 1 << min_code_sz;
    int32_t eoi_code   = clear_code + 1;
    int32_t next_code  = clear_code + 2;
    int32_t code_bits  = min_code_sz + 1;

    for (int i = 0; i < 5003; i++) ht_key[i] = -1;
    gif_put_code(&gw, clear_code, code_bits);

    int32_t prefix = (int32_t)src_idx[0];
    for (size_t i = 1; i < npix; i++) {
        int32_t ch = (int32_t)src_idx[i];
        int32_t key = (prefix << 8) | ch;
        int32_t slot = (int32_t)(((uint32_t)key * 2654435761U) % 5003U);
        int32_t found = -1;
        while (ht_key[slot] != -1) {
            if (ht_key[slot] == key) { found = ht_val[slot]; break; }
            slot++; if (slot >= 5003) slot = 0;
        }
        if (found >= 0) {
            prefix = found;
        } else {
            gif_put_code(&gw, prefix, code_bits);
            if (next_code < 4096) {
                ht_key[slot] = key;
                ht_val[slot] = (int16_t)next_code++;
                if (next_code > (1 << code_bits) && code_bits < 12) {
                    code_bits++;
                }
            } else {
                gif_put_code(&gw, clear_code, code_bits);
                for (int j = 0; j < 5003; j++) ht_key[j] = -1;
                next_code = clear_code + 2;
                code_bits = min_code_sz + 1;
            }
            prefix = ch;
        }
    }
    gif_put_code(&gw, prefix, code_bits);
    gif_put_code(&gw, eoi_code, code_bits);
    if (gw.bit_cnt > 0) {
        gw.sub[gw.sub_len++] = (uint8_t)(gw.bit_buf & 0xFFU);
    }
    gif_flush_sub(&gw);
    fputc(0x00, fp); /* Block terminator */
    fputc(0x3B, fp); /* GIF Trailer */

    bool ok = !ferror(fp);
    fclose(fp);
    free(ht_key); free(ht_val);
    free(idx); free(stream);
    return ok ? AIM_OK : AIM_ERR_IO;
}

static void gif_write_lzw_stream(FILE *fp, const uint8_t *src_idx, size_t npix,
                                 int32_t min_code_sz, int32_t *ht_key, int16_t *ht_val) {
    fputc((int)min_code_sz, fp);

    GifWriter gw;
    memset(&gw, 0, sizeof(gw));
    gw.fp = fp;

    int32_t clear_code = 1 << min_code_sz;
    int32_t eoi_code   = clear_code + 1;
    int32_t next_code  = clear_code + 2;
    int32_t code_bits  = min_code_sz + 1;

    for (int i = 0; i < 5003; i++) ht_key[i] = -1;
    gif_put_code(&gw, clear_code, code_bits);

    if (npix > 0) {
        int32_t prefix = (int32_t)src_idx[0];
        for (size_t i = 1; i < npix; i++) {
            int32_t ch = (int32_t)src_idx[i];
            int32_t key = (prefix << 8) | ch;
            int32_t slot = (int32_t)(((uint32_t)key * 2654435761U) % 5003U);
            int32_t found = -1;
            while (ht_key[slot] != -1) {
                if (ht_key[slot] == key) { found = ht_val[slot]; break; }
                slot++; if (slot >= 5003) slot = 0;
            }
            if (found >= 0) {
                prefix = found;
            } else {
                gif_put_code(&gw, prefix, code_bits);
                if (next_code < 4096) {
                    ht_key[slot] = key;
                    ht_val[slot] = (int16_t)next_code++;
                    if (next_code > (1 << code_bits) && code_bits < 12) code_bits++;
                } else {
                    gif_put_code(&gw, clear_code, code_bits);
                    for (int j = 0; j < 5003; j++) ht_key[j] = -1;
                    next_code = clear_code + 2;
                    code_bits = min_code_sz + 1;
                }
                prefix = ch;
            }
        }
        gif_put_code(&gw, prefix, code_bits);
    }
    gif_put_code(&gw, eoi_code, code_bits);
    if (gw.bit_cnt > 0) {
        gw.sub[gw.sub_len++] = (uint8_t)(gw.bit_buf & 0xFFU);
    }
    gif_flush_sub(&gw);
    fputc(0x00, fp); /* Block terminator */
}

AimError aim_save_gif_anim(const char *path, const AimDocument *doc,
                           int32_t fps, bool loop, const AimExportOptions *opt) {
    if (!path || !doc || doc->width <= 0 || doc->height <= 0 ||
        doc->width > 65535 || doc->height > 65535) return AIM_ERR_INVALID;
    if (fps < 1) fps = 8;
    if (fps > 50) fps = 50;

    int32_t frames[AIM_MAX_LAYERS];
    int32_t nframes = 0;
    for (int32_t i = 0; i < doc->layer_count; i++) {
        const AimLayer *l = doc->layers[i];
        if (!l || !l->visible || l->is_group || l->adj_kind != AIM_ADJ_NONE) continue;
        frames[nframes++] = i;
    }
    if (nframes == 0) return AIM_ERR_INVALID;

    AimExportOptions def;
    if (!opt) { aim_export_options_defaults(&def); opt = &def; }

    int32_t w = doc->width, h = doc->height;
    size_t npix = (size_t)w * (size_t)h;
    AimPixel *fbuf = (AimPixel *)malloc(npix * sizeof(AimPixel));
    uint8_t  *idx  = (uint8_t *)malloc(npix);
    int32_t  *ht_key = (int32_t *)malloc(5003U * sizeof(int32_t));
    int16_t  *ht_val = (int16_t *)malloc(5003U * sizeof(int16_t));
    if (!fbuf || !idx || !ht_key || !ht_val) {
        free(fbuf); free(idx); free(ht_key); free(ht_val);
        return AIM_ERR_NOMEM;
    }

    /* Build shared Global Color Table across a compact sample of ALL frames */
    AimPalette pal;
    if (opt->use_custom_palette && opt->palette.count >= 2) {
        pal = opt->palette;
    } else {
        int32_t n = opt->idx_colors;
        if (n < 2) n = 2;
        if (n > 256) n = 256;
        int32_t sw = w > 64 ? 64 : w;
        int32_t sh = h > 64 ? 64 : h;
        size_t per_f = (size_t)sw * (size_t)sh;
        AimPixel *samples = (AimPixel *)malloc(per_f * (size_t)nframes * sizeof(AimPixel));
        bool any_trans = false;
        if (samples) {
            for (int32_t f = 0; f < nframes; f++) {
                aim_anim_render_layer_frame(doc, frames[f], fbuf);
                AimPixel *dst = samples + (size_t)f * per_f;
                for (int32_t sy = 0; sy < sh; sy++) {
                    int32_t y = (sy * h) / sh;
                    for (int32_t sx = 0; sx < sw; sx++) {
                        int32_t x = (sx * w) / sw;
                        AimPixel p = fbuf[(size_t)y * (size_t)w + (size_t)x];
                        if (p.a < 128) any_trans = true;
                        dst[(size_t)sy * (size_t)sw + (size_t)sx] = p;
                    }
                }
            }
            aim_palette_init(&pal, n);
            aim_palette_quantize(samples, sw, sh * nframes, n,
                                 opt->gif_transparent || any_trans, &pal);
            free(samples);
        } else {
            aim_anim_render_layer_frame(doc, frames[0], fbuf);
            aim_palette_init(&pal, n);
            aim_palette_quantize(fbuf, w, h, n, opt->gif_transparent, &pal);
        }
    }

    int32_t gct_bits = 1;
    while ((1 << gct_bits) < pal.count && gct_bits < 8) gct_bits++;
    int32_t gct_size = 1 << gct_bits;
    int32_t min_code_sz = gct_bits < 2 ? 2 : gct_bits;

    FILE *fp = fopen(path, "wb");
    if (!fp) {
        free(fbuf); free(idx); free(ht_key); free(ht_val);
        return AIM_ERR_IO;
    }

    /* GIF89a Header + Logical Screen Descriptor */
    uint8_t hdr[13];
    memcpy(hdr, "GIF89a", 6);
    wr_u16(hdr + 6, (uint16_t)w, false);
    wr_u16(hdr + 8, (uint16_t)h, false);
    hdr[10] = (uint8_t)(0x80U | (7U << 4) | (uint32_t)(gct_bits - 1));
    hdr[11] = pal.has_transparent ? (uint8_t)pal.trans_index : 0;
    hdr[12] = 0;
    fwrite(hdr, 1, 13, fp);

    /* Global Color Table */
    for (int32_t i = 0; i < gct_size; i++) {
        AimPixel c = (i < pal.count) ? pal.colors[i] : aim_rgba(0, 0, 0, 255);
        uint8_t rgb[3] = { c.r, c.g, c.b };
        fwrite(rgb, 1, 3, fp);
    }

    /* NETSCAPE2.0 Infinite Loop Application Extension */
    if (loop && nframes > 1) {
        static const uint8_t netscape[19] = {
            0x21, 0xFF, 0x0B,
            'N','E','T','S','C','A','P','E','2','.','0',
            0x03, 0x01, 0x00, 0x00, 0x00
        };
        fwrite(netscape, 1, 19, fp);
    }

    uint16_t delay_cs = (uint16_t)((100 + fps / 2) / fps);
    if (delay_cs < 2) delay_cs = 2;

    for (int32_t f = 0; f < nframes; f++) {
        aim_anim_render_layer_frame(doc, frames[f], fbuf);
        aim_palette_map_pixels(fbuf, w, h, &pal, opt->dither_mode, idx);

        /* Graphic Control Extension: disposal=2 (restore to bg) + delay + transparency */
        uint8_t gce[8];
        gce[0] = 0x21;
        gce[1] = 0xF9;
        gce[2] = 0x04;
        gce[3] = (uint8_t)((2U << 2) | (pal.has_transparent ? 0x01U : 0x00U));
        wr_u16(gce + 4, delay_cs, false);
        gce[6] = pal.has_transparent ? (uint8_t)pal.trans_index : 0;
        gce[7] = 0x00;
        fwrite(gce, 1, 8, fp);

        /* Image Descriptor */
        uint8_t idesc[10];
        idesc[0] = 0x2C;
        wr_u16(idesc + 1, 0, false);
        wr_u16(idesc + 3, 0, false);
        wr_u16(idesc + 5, (uint16_t)w, false);
        wr_u16(idesc + 7, (uint16_t)h, false);
        idesc[9] = 0x00;
        fwrite(idesc, 1, 10, fp);

        gif_write_lzw_stream(fp, idx, npix, min_code_sz, ht_key, ht_val);
    }

    fputc(0x3B, fp); /* GIF Trailer */
    bool ok = !ferror(fp);
    fclose(fp);
    free(fbuf); free(idx); free(ht_key); free(ht_val);
    return ok ? AIM_OK : AIM_ERR_IO;
}

AimPixel *aim_load_gif_pixels(const char *path, int32_t *out_w, int32_t *out_h) {
    if (!path || !out_w || !out_h) return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long lsz = ftell(fp);
    if (lsz < 14 || lsz > 16 * 1024 * 1024) { fclose(fp); return NULL; }
    fseek(fp, 0, SEEK_SET);
    size_t fsz = (size_t)lsz;
    uint8_t *data = (uint8_t *)malloc(fsz);
    if (!data || fread(data, 1, fsz, fp) != fsz) { free(data); fclose(fp); return NULL; }
    fclose(fp);

    if (memcmp(data, "GIF87a", 6) != 0 && memcmp(data, "GIF89a", 6) != 0) {
        free(data); return NULL;
    }

    int32_t sw = (int32_t)rd_u16(data + 6, false);
    int32_t sh = (int32_t)rd_u16(data + 8, false);
    if (sw <= 0 || sh <= 0 || sw > 4096 || sh > 4096) { free(data); return NULL; }

    size_t pos = 13;
    AimPixel gct[256];
    memset(gct, 0, sizeof(gct));
    if (data[10] & 0x80) {
        int32_t n = 1 << ((data[10] & 7) + 1);
        if (pos + (size_t)n * 3U > fsz) { free(data); return NULL; }
        for (int32_t i = 0; i < n; i++) {
            gct[i] = aim_rgba(data[pos + i * 3], data[pos + i * 3 + 1], data[pos + i * 3 + 2], 255);
        }
        pos += (size_t)n * 3U;
    }

    bool has_trans = false;
    int32_t trans_idx = -1;
    AimPixel *out = (AimPixel *)calloc((size_t)sw * (size_t)sh, sizeof(AimPixel));
    if (!out) { free(data); return NULL; }

    bool got_frame = false;
    while (pos < fsz && !got_frame) {
        uint8_t sep = data[pos++];
        if (sep == 0x3B) break;
        if (sep == 0x21) {
            if (pos >= fsz) break;
            uint8_t label = data[pos++];
            if (label == 0xF9 && pos + 5 <= fsz && data[pos] == 4) {
                has_trans = (data[pos + 1] & 1) != 0;
                trans_idx = data[pos + 4];
            }
            while (pos < fsz && data[pos] > 0) {
                pos += (size_t)data[pos] + 1U;
            }
            if (pos < fsz) pos++;
            continue;
        }
        if (sep != 0x2C) break;
        if (pos + 9 > fsz) break;

        int32_t fx = (int32_t)rd_u16(data + pos + 0, false);
        int32_t fy = (int32_t)rd_u16(data + pos + 2, false);
        int32_t fw = (int32_t)rd_u16(data + pos + 4, false);
        int32_t fh = (int32_t)rd_u16(data + pos + 6, false);
        uint8_t flags = data[pos + 8];
        pos += 9;

        AimPixel pal[256];
        memcpy(pal, gct, sizeof(pal));
        if (flags & 0x80) {
            int32_t n = 1 << ((flags & 7) + 1);
            if (pos + (size_t)n * 3U > fsz) break;
            for (int32_t i = 0; i < n; i++) {
                pal[i] = aim_rgba(data[pos + i * 3], data[pos + i * 3 + 1], data[pos + i * 3 + 2], 255);
            }
            pos += (size_t)n * 3U;
        }
        if (pos >= fsz) break;

        int32_t min_cs = data[pos++];
        if (min_cs < 2 || min_cs > 11) break;

        /* Gather LZW sub-blocks into contiguous buffer */
        size_t lzw_cap = 0, tmp_p = pos;
        while (tmp_p < fsz && data[tmp_p] > 0) {
            size_t bl = data[tmp_p];
            if (tmp_p + 1U + bl > fsz) break;
            lzw_cap += bl;
            tmp_p += 1U + bl;
        }
        uint8_t *lzw = (uint8_t *)malloc(lzw_cap + 4U);
        uint8_t *idx_out = (uint8_t *)calloc((size_t)fw * (size_t)fh, 1);
        int16_t *pref = (int16_t *)malloc(4096U * sizeof(int16_t));
        uint8_t *suff = (uint8_t *)malloc(4096U);
        uint8_t *stk  = (uint8_t *)malloc(4096U);
        if (!lzw || !idx_out || !pref || !suff || !stk) {
            free(lzw); free(idx_out); free(pref); free(suff); free(stk);
            break;
        }
        size_t lp = 0;
        while (pos < fsz && data[pos] > 0) {
            size_t bl = data[pos++];
            if (pos + bl > fsz) bl = fsz - pos;
            memcpy(lzw + lp, data + pos, bl);
            lp += bl; pos += bl;
        }
        if (pos < fsz) pos++;

        /* LZW Decompression */
        int32_t clear_code = 1 << min_cs;
        int32_t eoi_code   = clear_code + 1;
        int32_t next_code  = clear_code + 2;
        int32_t code_bits  = min_cs + 1;
        int32_t old_code   = -1;
        uint8_t first_char = 0;
        uint32_t bit_buf = 0;
        int32_t bit_cnt = 0;
        size_t byte_p = 0, out_p = 0, out_lim = (size_t)fw * (size_t)fh;

        for (int32_t i = 0; i < clear_code; i++) { pref[i] = -1; suff[i] = (uint8_t)i; }

        while (out_p < out_lim) {
            while (bit_cnt < code_bits && byte_p < lp) {
                bit_buf |= ((uint32_t)lzw[byte_p++] << bit_cnt);
                bit_cnt += 8;
            }
            if (bit_cnt < code_bits) break;
            int32_t code = (int32_t)(bit_buf & ((1U << code_bits) - 1U));
            bit_buf >>= code_bits;
            bit_cnt -= code_bits;

            if (code == clear_code) {
                next_code = clear_code + 2;
                code_bits = min_cs + 1;
                old_code = -1;
                continue;
            }
            if (code == eoi_code) break;

            int32_t in_code = code;
            int32_t sp = 0;
            if (code >= next_code) {
                if (old_code < 0) break;
                stk[sp++] = first_char;
                code = old_code;
            }
            while (code >= clear_code && sp < 4096) {
                stk[sp++] = suff[code];
                code = pref[code];
                if (code < 0) break;
            }
            if (code < 0 || sp >= 4096) break;
            first_char = suff[code];
            stk[sp++] = first_char;

            while (sp > 0 && out_p < out_lim) {
                idx_out[out_p++] = stk[--sp];
            }

            if (old_code >= 0 && next_code < 4096) {
                pref[next_code] = (int16_t)old_code;
                suff[next_code] = first_char;
                next_code++;
                if (next_code >= (1 << code_bits) && code_bits < 12) code_bits++;
            }
            old_code = in_code;
        }

        /* Write decoded indices to RGBA output (handling 4-pass interlacing) */
        bool interlaced = (flags & 0x40) != 0;
        static const int32_t pstart[4] = { 0, 4, 2, 1 };
        static const int32_t pstep[4]  = { 8, 8, 4, 2 };
        int32_t src_y = 0;
        for (int pass = 0; pass < (interlaced ? 4 : 1); pass++) {
            int32_t y0 = interlaced ? pstart[pass] : 0;
            int32_t ys = interlaced ? pstep[pass]  : 1;
            for (int32_t y = y0; y < fh; y += ys) {
                int32_t dy = fy + y;
                if (dy >= 0 && dy < sh) {
                    const uint8_t *ir = idx_out + (size_t)src_y * (size_t)fw;
                    AimPixel *dr = out + (size_t)dy * (size_t)sw;
                    for (int32_t x = 0; x < fw; x++) {
                        int32_t dx = fx + x;
                        if (dx < 0 || dx >= sw) continue;
                        uint8_t ci = ir[x];
                        if (has_trans && (int32_t)ci == trans_idx) {
                            dr[dx] = aim_rgba(0, 0, 0, 0);
                        } else {
                            dr[dx] = pal[ci];
                        }
                    }
                }
                src_y++;
            }
        }

        free(lzw); free(idx_out); free(pref); free(suff); free(stk);
        got_frame = true;
    }

    free(data);
    if (!got_frame) { free(out); return NULL; }
    *out_w = sw;
    *out_h = sh;
    return out;
}

/* ==================== 3. Basic Multi-Layer Adobe Photoshop .PSD Import & Export ==================== */

static const char *aim_blend_to_psd_key(AimBlendMode m) {
    switch (m) {
    case AIM_BLEND_MULTIPLY:    return "mul ";
    case AIM_BLEND_SCREEN:      return "scrn";
    case AIM_BLEND_OVERLAY:     return "over";
    case AIM_BLEND_DARKEN:      return "dark";
    case AIM_BLEND_LIGHTEN:     return "lite";
    case AIM_BLEND_ADD:         return "lddg";
    case AIM_BLEND_SUBTRACT:    return "fsub";
    case AIM_BLEND_DIFFERENCE:  return "diff";
    case AIM_BLEND_SOFT_LIGHT:  return "sLit";
    case AIM_BLEND_HARD_LIGHT:  return "hLit";
    case AIM_BLEND_COLOR_DODGE: return "div ";
    case AIM_BLEND_COLOR_BURN:  return "idiv";
    case AIM_BLEND_EXCLUSION:   return "smud";
    case AIM_BLEND_HUE:         return "hue ";
    case AIM_BLEND_SATURATION:  return "sat ";
    case AIM_BLEND_COLOR:       return "colr";
    case AIM_BLEND_LUMINOSITY:  return "lum ";
    default:                    return "norm";
    }
}

static AimBlendMode psd_key_to_aim_blend(const uint8_t k[4]) {
    if (memcmp(k, "mul ", 4) == 0) return AIM_BLEND_MULTIPLY;
    if (memcmp(k, "scrn", 4) == 0) return AIM_BLEND_SCREEN;
    if (memcmp(k, "over", 4) == 0) return AIM_BLEND_OVERLAY;
    if (memcmp(k, "dark", 4) == 0) return AIM_BLEND_DARKEN;
    if (memcmp(k, "lite", 4) == 0) return AIM_BLEND_LIGHTEN;
    if (memcmp(k, "lddg", 4) == 0) return AIM_BLEND_ADD;
    if (memcmp(k, "fsub", 4) == 0) return AIM_BLEND_SUBTRACT;
    if (memcmp(k, "diff", 4) == 0) return AIM_BLEND_DIFFERENCE;
    if (memcmp(k, "sLit", 4) == 0) return AIM_BLEND_SOFT_LIGHT;
    if (memcmp(k, "hLit", 4) == 0) return AIM_BLEND_HARD_LIGHT;
    if (memcmp(k, "div ", 4) == 0) return AIM_BLEND_COLOR_DODGE;
    if (memcmp(k, "idiv", 4) == 0) return AIM_BLEND_COLOR_BURN;
    if (memcmp(k, "smud", 4) == 0) return AIM_BLEND_EXCLUSION;
    if (memcmp(k, "hue ", 4) == 0) return AIM_BLEND_HUE;
    if (memcmp(k, "sat ", 4) == 0) return AIM_BLEND_SATURATION;
    if (memcmp(k, "colr", 4) == 0) return AIM_BLEND_COLOR;
    if (memcmp(k, "lum ", 4) == 0) return AIM_BLEND_LUMINOSITY;
    return AIM_BLEND_NORMAL;
}

typedef struct {
    uint8_t *data;
    size_t   len;
    size_t   cap;
} DynBuf;

static bool db_append(DynBuf *db, const void *src, size_t n) {
    if (db->len + n > db->cap) {
        size_t ncap = db->cap ? (db->cap * 2U) : 8192U;
        while (ncap < db->len + n) ncap *= 2U;
        uint8_t *nb = (uint8_t *)realloc(db->data, ncap);
        if (!nb) return false;
        db->data = nb;
        db->cap = ncap;
    }
    memcpy(db->data + db->len, src, n);
    db->len += n;
    return true;
}

static bool db_put_u16(DynBuf *db, uint16_t v) { uint8_t b[2]; wr_u16(b, v, true); return db_append(db, b, 2); }
static bool db_put_u32(DynBuf *db, uint32_t v) { uint8_t b[4]; wr_u32(b, v, true); return db_append(db, b, 4); }
static bool db_put_u8(DynBuf *db, uint8_t v)   { return db_append(db, &v, 1); }

AimError aim_save_psd(AimDocument *doc, const char *path) {
    if (!doc || !path) return AIM_ERR_INVALID;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    /* Collect exportable pixel layers (skip group headers & adjustment layers cleanly) */
    const AimLayer *exp[AIM_MAX_LAYERS];
    int32_t nexp = 0;
    for (int32_t i = 0; i < doc->layer_count; i++) {
        const AimLayer *l = doc->layers[i];
        if (!l || l->is_group || l->adj_kind != AIM_ADJ_NONE) continue;
        exp[nexp++] = l;
    }
    if (nexp == 0) return AIM_ERR_INVALID;

    /* Pre-encode each layer's 4 channels (A, R, G, B) with PackBits RLE */
    typedef struct { uint8_t *buf; size_t sz; } ChData;
    ChData *chd = (ChData *)calloc((size_t)nexp * 4U, sizeof(ChData));
    if (!chd) return AIM_ERR_NOMEM;

    bool mem_ok = true;
    for (int32_t i = 0; i < nexp && mem_ok; i++) {
        const AimLayer *l = exp[i];
        int32_t lw = l->width, lh = l->height;
        uint8_t *plane = (uint8_t *)malloc((size_t)lw);
        uint8_t *rle_row = (uint8_t *)malloc((size_t)lw * 2U + 16U);
        if (!plane || !rle_row) { free(plane); free(rle_row); mem_ok = false; break; }

        for (int c = 0; c < 4 && mem_ok; c++) {
            /* c: 0=Alpha(-1), 1=Red(0), 2=Green(1), 3=Blue(2) */
            DynBuf cb = { NULL, 0, 0 };
            mem_ok = db_put_u16(&cb, 1); /* Compression = 1 (PackBits RLE) */
            size_t lens_off = cb.len;
            uint8_t z2[2] = { 0, 0 };
            for (int32_t y = 0; y < lh && mem_ok; y++) mem_ok = db_append(&cb, z2, 2);

            for (int32_t y = 0; y < lh && mem_ok; y++) {
                const AimPixel *srow = l->pixels + (size_t)y * (size_t)lw;
                const uint8_t  *mrow = (l->mask && l->mask_enabled) ? (l->mask + (size_t)y * (size_t)lw) : NULL;
                for (int32_t x = 0; x < lw; x++) {
                    if (c == 0) {
                        uint32_t a = srow[x].a;
                        if (mrow) a = (a * mrow[x] + 128U) / 255U;
                        plane[x] = (uint8_t)a;
                    } else if (c == 1) plane[x] = srow[x].r;
                    else if (c == 2)   plane[x] = srow[x].g;
                    else               plane[x] = srow[x].b;
                }
                size_t clen = packbits_encode(plane, (size_t)lw, rle_row);
                wr_u16(cb.data + lens_off + (size_t)y * 2U, (uint16_t)clen, true);
                mem_ok = db_append(&cb, rle_row, clen);
            }
            chd[i * 4 + c].buf = cb.data;
            chd[i * 4 + c].sz  = cb.len;
        }
        free(plane);
        free(rle_row);
    }

    if (!mem_ok) {
        for (int32_t k = 0; k < nexp * 4; k++) free(chd[k].buf);
        free(chd);
        return AIM_ERR_NOMEM;
    }

    /* Build Layer Info block in memory */
    DynBuf linfo = { NULL, 0, 0 };
    mem_ok = db_put_u16(&linfo, (uint16_t)nexp);

    static const int16_t ch_ids[4] = { -1, 0, 1, 2 };
    for (int32_t i = 0; i < nexp && mem_ok; i++) {
        const AimLayer *l = exp[i];
        int32_t top = l->offset_y, left = l->offset_x;
        int32_t bot = top + l->height, right = left + l->width;
        db_put_u32(&linfo, (uint32_t)top);
        db_put_u32(&linfo, (uint32_t)left);
        db_put_u32(&linfo, (uint32_t)bot);
        db_put_u32(&linfo, (uint32_t)right);
        db_put_u16(&linfo, 4); /* 4 channels: A, R, G, B */
        for (int c = 0; c < 4; c++) {
            db_put_u16(&linfo, (uint16_t)ch_ids[c]);
            db_put_u32(&linfo, (uint32_t)chd[i * 4 + c].sz);
        }
        db_append(&linfo, "8BIM", 4);
        db_append(&linfo, aim_blend_to_psd_key(l->blend_mode), 4);
        db_put_u8(&linfo, l->opacity);
        db_put_u8(&linfo, l->clipped ? 1 : 0);
        db_put_u8(&linfo, l->visible ? 0 : 2); /* bit 1 = hidden */
        db_put_u8(&linfo, 0);

        size_t nlen = strlen(l->name);
        if (nlen > 255U) nlen = 255U;
        size_t pname_sz = (1U + nlen + 3U) & ~3U; /* Pascal string padded to multiple of 4 */
        uint32_t extra_sz = (uint32_t)(4U + 4U + pname_sz);
        db_put_u32(&linfo, extra_sz);
        db_put_u32(&linfo, 0); /* Mask data length = 0 */
        db_put_u32(&linfo, 0); /* Blending ranges length = 0 */
        db_put_u8(&linfo, (uint8_t)nlen);
        if (nlen > 0) db_append(&linfo, l->name, nlen);
        for (size_t p = 1U + nlen; p < pname_sz; p++) db_put_u8(&linfo, 0);
    }

    for (int32_t i = 0; i < nexp && mem_ok; i++) {
        for (int c = 0; c < 4 && mem_ok; c++) {
            mem_ok = db_append(&linfo, chd[i * 4 + c].buf, chd[i * 4 + c].sz);
        }
    }
    if (linfo.len & 1U) db_put_u8(&linfo, 0);

    for (int32_t k = 0; k < nexp * 4; k++) free(chd[k].buf);
    free(chd);

    FILE *fp = mem_ok ? fopen(path, "wb") : NULL;
    if (!fp) { free(linfo.data); return mem_ok ? AIM_ERR_IO : AIM_ERR_NOMEM; }

    /* 1. PSD File Header (26 bytes) */
    uint8_t hdr[26];
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "8BPS", 4);
    wr_u16(hdr + 4, 1, true);               /* Version 1 */
    wr_u16(hdr + 12, 4, true);              /* 4 channels (RGBA) */
    wr_u32(hdr + 14, (uint32_t)doc->height, true);
    wr_u32(hdr + 18, (uint32_t)doc->width, true);
    wr_u16(hdr + 22, 8, true);              /* 8 bits/channel */
    wr_u16(hdr + 24, 3, true);              /* RGB Color mode */
    fwrite(hdr, 1, 26, fp);

    /* 2. Color Mode Data (0) + 3. Image Resources (0) */
    uint8_t z4[4] = { 0, 0, 0, 0 };
    fwrite(z4, 1, 4, fp);
    fwrite(z4, 1, 4, fp);

    /* 4. Layer & Mask Information section */
    uint8_t szb[4];
    uint32_t lm_total = (uint32_t)(4U + linfo.len + 4U);
    wr_u32(szb, lm_total, true);
    fwrite(szb, 1, 4, fp);
    wr_u32(szb, (uint32_t)linfo.len, true);
    fwrite(szb, 1, 4, fp);
    fwrite(linfo.data, 1, linfo.len, fp);
    fwrite(z4, 1, 4, fp); /* Global layer mask info = 0 */
    free(linfo.data);

    /* 5. Flattened Composite Image Data (Compression = 0 Raw, planar R, G, B, A) */
    uint8_t raw_c[2] = { 0, 0 };
    fwrite(raw_c, 1, 2, fp);
    size_t npix = (size_t)doc->width * (size_t)doc->height;
    uint8_t *ch_row = (uint8_t *)malloc((size_t)doc->width);
    if (ch_row) {
        for (int c = 0; c < 4; c++) {
            for (int32_t y = 0; y < doc->height; y++) {
                const AimPixel *sr = doc->composite + (size_t)y * (size_t)doc->width;
                for (int32_t x = 0; x < doc->width; x++) {
                    ch_row[x] = (c == 0) ? sr[x].r : (c == 1 ? sr[x].g : (c == 2 ? sr[x].b : sr[x].a));
                }
                fwrite(ch_row, 1, (size_t)doc->width, fp);
            }
        }
        free(ch_row);
    } else {
        (void)npix;
        fclose(fp);
        return AIM_ERR_NOMEM;
    }

    bool ok = !ferror(fp);
    fclose(fp);
    return ok ? AIM_OK : AIM_ERR_IO;
}

static bool psd_decode_channel(const uint8_t *src, size_t slen, uint8_t *dst,
                               int32_t w, int32_t h) {
    if (slen < 2U || w <= 0 || h <= 0) return false;
    uint16_t comp = rd_u16(src, true);
    size_t raw_n = (size_t)w * (size_t)h;
    if (comp == 0) {
        if (slen - 2U < raw_n) return false;
        memcpy(dst, src + 2U, raw_n);
        return true;
    }
    if (comp == 1) {
        size_t p = 2U + (size_t)h * 2U;
        if (p > slen) return false;
        for (int32_t y = 0; y < h; y++) {
            uint16_t rlen = rd_u16(src + 2U + (size_t)y * 2U, true);
            if (p + rlen > slen) return false;
            packbits_decode(src + p, rlen, dst + (size_t)y * (size_t)w, (size_t)w);
            p += rlen;
        }
        return true;
    }
    if (comp == 2 || comp == 3) {
        size_t dec_len = 0;
        if (!aim_zlib_decompress(src + 2U, slen - 2U, dst, raw_n, &dec_len) || dec_len < raw_n) {
            return false;
        }
        if (comp == 3) {
            /* Horizontal delta prediction (8-bit per channel) */
            for (int32_t y = 0; y < h; y++) {
                uint8_t *row = dst + (size_t)y * (size_t)w;
                for (int32_t x = 1; x < w; x++) {
                    row[x] = (uint8_t)(row[x] + row[x - 1]);
                }
            }
        }
        return true;
    }
    return false;
}

static bool psd_read_exact(FILE *fp, void *buf, size_t n) {
    return n == 0 || fread(buf, 1, n, fp) == n;
}

static void psd_blend_over_layer(AimLayer *dst, const AimLayer *src) {
    if (!dst || !src || !dst->pixels || !src->pixels) return;
    int32_t sx0 = src->offset_x, sy0 = src->offset_y;
    int32_t dx0 = dst->offset_x, dy0 = dst->offset_y;
    uint32_t op = src->opacity;
    if (op == 0U) return;
    for (int32_t y = 0; y < src->height; y++) {
        int32_t ty = (sy0 + y) - dy0;
        if (ty < 0 || ty >= dst->height) continue;
        const AimPixel *srow = src->pixels + (size_t)y * (size_t)src->width;
        AimPixel *drow = dst->pixels + (size_t)ty * (size_t)dst->width;
        const uint8_t *smask = (src->mask && src->mask_enabled) ? (src->mask + (size_t)y * (size_t)src->width) : NULL;
        for (int32_t x = 0; x < src->width; x++) {
            int32_t tx = (sx0 + x) - dx0;
            if (tx < 0 || tx >= dst->width) continue;
            uint32_t sa = srow[x].a;
            if (smask) sa = (sa * smask[x] + 127U) / 255U;
            if (op < 255U) sa = (sa * op + 127U) / 255U;
            if (sa == 0U) continue;
            if (sa == 255U) {
                drow[tx] = aim_rgba(srow[x].r, srow[x].g, srow[x].b, 255);
            } else {
                AimPixel d = drow[tx];
                uint32_t inv = 255U - sa;
                uint32_t out_a = sa + (d.a * inv + 127U) / 255U;
                if (out_a == 0U) {
                    drow[tx] = aim_rgba(0, 0, 0, 0);
                } else {
                    uint32_t d_wt = (d.a * inv + 127U) / 255U;
                    uint8_t r = (uint8_t)((srow[x].r * sa + d.r * d_wt + out_a / 2U) / out_a);
                    uint8_t g = (uint8_t)((srow[x].g * sa + d.g * d_wt + out_a / 2U) / out_a);
                    uint8_t b = (uint8_t)((srow[x].b * sa + d.b * d_wt + out_a / 2U) / out_a);
                    drow[tx] = aim_rgba(r, g, b, (uint8_t)(out_a > 255U ? 255U : out_a));
                }
            }
        }
    }
}

AimDocument *aim_load_psd(const char *path, AimError *err_out) {
    if (!path) { if (err_out) *err_out = AIM_ERR_INVALID; return NULL; }
    FILE *fp = fopen(path, "rb");
    if (!fp) { if (err_out) *err_out = AIM_ERR_IO; return NULL; }
    fseek(fp, 0, SEEK_END);
    long lsz = ftell(fp);
    if (lsz < 38 || lsz > 128L * 1024L * 1024L) {
        fclose(fp); if (err_out) *err_out = AIM_ERR_UNSUPPORTED; return NULL;
    }
    size_t fsz = (size_t)lsz;
    fseek(fp, 0, SEEK_SET);

    uint8_t hdr[26];
    if (!psd_read_exact(fp, hdr, 26) || memcmp(hdr, "8BPS", 4) != 0 || rd_u16(hdr + 4, true) != 1) {
        fclose(fp); if (err_out) *err_out = AIM_ERR_UNSUPPORTED; return NULL;
    }
    uint16_t channels = rd_u16(hdr + 12, true);
    int32_t h         = (int32_t)rd_u32(hdr + 14, true);
    int32_t w         = (int32_t)rd_u32(hdr + 18, true);
    uint16_t depth    = rd_u16(hdr + 22, true);
    uint16_t mode     = rd_u16(hdr + 24, true);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || depth != 8 || (mode != 3 && mode != 1)) {
        fclose(fp); if (err_out) *err_out = AIM_ERR_UNSUPPORTED; return NULL;
    }

    uint8_t lenb[4];
    size_t pos = 26;
    if (!psd_read_exact(fp, lenb, 4)) { fclose(fp); return NULL; }
    uint32_t cm_len = rd_u32(lenb, true); pos += 4U + cm_len;
    if (pos + 4U > fsz || fseek(fp, (long)pos, SEEK_SET) != 0) { fclose(fp); return NULL; }

    if (!psd_read_exact(fp, lenb, 4)) { fclose(fp); return NULL; }
    uint32_t ir_len = rd_u32(lenb, true); pos += 4U + ir_len;
    if (pos + 4U > fsz || fseek(fp, (long)pos, SEEK_SET) != 0) { fclose(fp); return NULL; }

    if (!psd_read_exact(fp, lenb, 4)) { fclose(fp); return NULL; }
    uint32_t lm_len = rd_u32(lenb, true); pos += 4U;
    size_t lm_end = pos + lm_len;
    if (lm_end > fsz) { fclose(fp); return NULL; }

    AimDocument *doc = aim_doc_create(w, h, false);
    if (!doc) { fclose(fp); if (err_out) *err_out = AIM_ERR_NOMEM; return NULL; }

    bool loaded_layers = false;
    if (lm_len >= 6U) {
        uint8_t li_hdr[6];
        if (psd_read_exact(fp, li_hdr, 6)) {
            uint32_t linfo_len = rd_u32(li_hdr, true);
            int16_t lcnt_raw   = (int16_t)rd_u16(li_hdr + 4, true);
            int32_t lcnt       = lcnt_raw < 0 ? -lcnt_raw : lcnt_raw;
            if (linfo_len >= 2U && pos + 4U + linfo_len <= lm_end && lcnt > 0 && lcnt <= 2048) {
                typedef struct {
                    int32_t top, left, bot, right;
                    int32_t ch_cnt;
                    int16_t *ch_id;
                    uint32_t *ch_len;
                    AimBlendMode blend;
                    uint8_t opacity;
                    uint8_t eff_opacity;
                    bool visible;
                    bool eff_visible;
                    bool clipped;
                    int32_t lsct_type; /* 0=normal, 1=open group, 2=closed group, 3=group end */
                    bool has_mask;
                    int32_t m_top, m_left, m_bot, m_right;
                    uint8_t m_default;
                    uint8_t m_flags;
                    char name[AIM_LAYER_NAME_LEN];
                } PsdLayerRec;

                PsdLayerRec *recs = (PsdLayerRec *)calloc((size_t)lcnt, sizeof(PsdLayerRec));
                bool ok_rec = (recs != NULL);

                /* Parse ALL lcnt layer records (even when lcnt > AIM_MAX_LAYERS) so channel offsets stay 100% aligned */
                for (int32_t i = 0; i < lcnt && ok_rec; i++) {
                    uint8_t lb[18];
                    if (!psd_read_exact(fp, lb, 18)) { ok_rec = false; break; }
                    recs[i].top   = (int32_t)rd_u32(lb + 0, true);
                    recs[i].left  = (int32_t)rd_u32(lb + 4, true);
                    recs[i].bot   = (int32_t)rd_u32(lb + 8, true);
                    recs[i].right = (int32_t)rd_u32(lb + 12, true);
                    uint16_t cc   = rd_u16(lb + 16, true);
                    recs[i].ch_cnt = (int32_t)cc;
                    if (cc > 0) {
                        recs[i].ch_id  = (int16_t *)malloc((size_t)cc * sizeof(int16_t));
                        recs[i].ch_len = (uint32_t *)malloc((size_t)cc * sizeof(uint32_t));
                        if (!recs[i].ch_id || !recs[i].ch_len) { ok_rec = false; break; }
                        for (uint16_t c = 0; c < cc; c++) {
                            uint8_t cb[6];
                            if (!psd_read_exact(fp, cb, 6)) { ok_rec = false; break; }
                            recs[i].ch_id[c]  = (int16_t)rd_u16(cb, true);
                            recs[i].ch_len[c] = rd_u32(cb + 2, true);
                        }
                    }
                    if (!ok_rec) break;

                    uint8_t eb[16];
                    if (!psd_read_exact(fp, eb, 16)) { ok_rec = false; break; }
                    recs[i].blend   = psd_key_to_aim_blend(eb + 4);
                    recs[i].opacity = eb[8];
                    recs[i].clipped = (eb[9] != 0);
                    recs[i].visible = ((eb[10] & 2) == 0);
                    recs[i].eff_visible = recs[i].visible;
                    recs[i].eff_opacity = recs[i].opacity;
                    uint32_t extra_len = rd_u32(eb + 12, true);
                    long extra_start = ftell(fp);
                    if (extra_start < 0 || (size_t)extra_start + extra_len > lm_end) { ok_rec = false; break; }

                    snprintf(recs[i].name, sizeof(recs[i].name), "Layer %d", (int)(i + 1));
                    uint8_t *extra = (extra_len > 0 && extra_len <= 4U * 1024U * 1024U)
                                     ? (uint8_t *)malloc(extra_len) : NULL;
                    if (extra && psd_read_exact(fp, extra, extra_len)) {
                        size_t ep = 0;
                        if (ep + 4U <= extra_len) {
                            uint32_t mlen = rd_u32(extra + ep, true);
                            ep += 4U;
                            if (mlen >= 20U && ep + mlen <= extra_len) {
                                recs[i].has_mask  = true;
                                recs[i].m_top     = (int32_t)rd_u32(extra + ep + 0, true);
                                recs[i].m_left    = (int32_t)rd_u32(extra + ep + 4, true);
                                recs[i].m_bot     = (int32_t)rd_u32(extra + ep + 8, true);
                                recs[i].m_right   = (int32_t)rd_u32(extra + ep + 12, true);
                                recs[i].m_default = extra[ep + 16];
                                recs[i].m_flags   = extra[ep + 17];
                            }
                            ep += mlen;
                        }
                        if (ep + 4U <= extra_len) {
                            uint32_t blen = rd_u32(extra + ep, true);
                            ep += 4U + blen;
                        }
                        if (ep < extra_len) {
                            uint8_t nlen = extra[ep];
                            if (nlen > 0 && ep + 1U + nlen <= extra_len) {
                                size_t cp = nlen < (AIM_LAYER_NAME_LEN - 1) ? nlen : (AIM_LAYER_NAME_LEN - 1);
                                bool ascii_ok = true;
                                for (size_t k = 0; k < cp; k++) {
                                    uint8_t ch = extra[ep + 1U + k];
                                    if (ch < 0x20 || ch > 0x7E) { ascii_ok = false; break; }
                                }
                                if (ascii_ok) {
                                    memcpy(recs[i].name, extra + ep + 1U, cp);
                                    recs[i].name[cp] = '\0';
                                } else {
                                    snprintf(recs[i].name, sizeof(recs[i].name), "PSD Layer %d", (int)(i + 1));
                                }
                            }
                            /* Pascal name padded to 4-byte boundary */
                            ep += ((size_t)nlen + 4U) & ~3U;
                        }
                        /* Scan 8BIM/8B64 Additional Layer Information blocks for lsct/lsdk */
                        while (ep + 12U <= extra_len) {
                            if (memcmp(extra + ep, "8BIM", 4) != 0 && memcmp(extra + ep, "8B64", 4) != 0) break;
                            uint32_t tlen = rd_u32(extra + ep + 8, true);
                            if (ep + 12U + tlen > extra_len) break;
                            if ((memcmp(extra + ep + 4, "lsct", 4) == 0 ||
                                 memcmp(extra + ep + 4, "lsdk", 4) == 0) && tlen >= 4U) {
                                recs[i].lsct_type = (int32_t)rd_u32(extra + ep + 12, true);
                            }
                            ep += 12U + (((size_t)tlen + 1U) & ~1U);
                        }
                    } else {
                        fseek(fp, extra_start + (long)extra_len, SEEK_SET);
                    }
                    free(extra);
                }

                if (ok_rec) {
                    /* Propagate Photoshop folder visibility & opacity top-to-bottom:
                     * In PSD, folder header (lsct 1/2) sits ABOVE its children,
                     * and closing divider (lsct 3) sits BELOW its children. */
                    bool gvis_stack[32];
                    uint8_t gop_stack[32];
                    int32_t gdepth = 0;
                    int32_t non_empty_total = 0;
                    int32_t non_empty_vis   = 0;

                    for (int32_t i = lcnt - 1; i >= 0; i--) {
                        if (recs[i].lsct_type == 1 || recs[i].lsct_type == 2) {
                            bool parent_vis = (gdepth > 0) ? gvis_stack[gdepth - 1] : true;
                            uint8_t parent_op = (gdepth > 0) ? gop_stack[gdepth - 1] : 255;
                            bool cur_vis = parent_vis && recs[i].visible;
                            uint8_t cur_op = (uint8_t)(((uint32_t)parent_op * (uint32_t)recs[i].opacity + 127U) / 255U);
                            if (gdepth < 32) {
                                gvis_stack[gdepth] = cur_vis;
                                gop_stack[gdepth]  = cur_op;
                            }
                            gdepth++;
                        } else if (recs[i].lsct_type == 3) {
                            if (gdepth > 0) gdepth--;
                        } else {
                            bool parent_vis = (gdepth > 0) ? gvis_stack[gdepth - 1] : true;
                            uint8_t parent_op = (gdepth > 0) ? gop_stack[gdepth - 1] : 255;
                            recs[i].eff_visible = parent_vis && recs[i].visible;
                            recs[i].eff_opacity = (uint8_t)(((uint32_t)parent_op * (uint32_t)recs[i].opacity + 127U) / 255U);
                            int32_t lw = recs[i].right - recs[i].left;
                            int32_t lh = recs[i].bot   - recs[i].top;
                            if (lw > 0 && lh > 0 && lw <= 4096 && lh <= 4096) {
                                non_empty_total++;
                                if (recs[i].eff_visible) non_empty_vis++;
                            }
                        }
                    }

                    /* If total raster layers exceed AIM_MAX_LAYERS (64), skip hidden layers
                     * first so all visible artwork is preserved individually; if even visible
                     * layers exceed AIM_MAX_LAYERS, composite overflow onto the top layer. */
                    bool skip_hidden = (non_empty_total > AIM_MAX_LAYERS);

                    uint8_t *raw_buf = NULL;
                    size_t raw_cap = 0;
                    uint8_t *ch_buf = NULL;
                    size_t ch_cap = 0;
                    int32_t added = 0;

                    for (int32_t i = 0; i < lcnt; i++) {
                        int32_t lw = recs[i].right - recs[i].left;
                        int32_t lh = recs[i].bot   - recs[i].top;
                        bool want_layer = (recs[i].lsct_type == 0) &&
                                          (lw > 0 && lh > 0 && lw <= 4096 && lh <= 4096) &&
                                          (!skip_hidden || recs[i].eff_visible);

                        AimLayer *nl = NULL;
                        size_t np = 0;
                        if (want_layer) {
                            np = (size_t)lw * (size_t)lh;
                            nl = aim_layer_create(recs[i].name, lw, lh, aim_rgba(0, 0, 0, 255));
                            if (nl) {
                                nl->offset_x   = recs[i].left;
                                nl->offset_y   = recs[i].top;
                                nl->opacity    = recs[i].eff_opacity;
                                nl->blend_mode = recs[i].blend;
                                nl->visible    = recs[i].eff_visible;
                                nl->clipped    = recs[i].clipped;
                                if (np > ch_cap) {
                                    uint8_t *nb = (uint8_t *)realloc(ch_buf, np);
                                    if (nb) { ch_buf = nb; ch_cap = np; }
                                    else { aim_layer_destroy(nl); nl = NULL; }
                                }
                            }
                        }

                        /* Stream every channel for this layer from FILE* */
                        for (int32_t c = 0; c < recs[i].ch_cnt; c++) {
                            uint32_t clen = recs[i].ch_len[c];
                            int16_t cid   = recs[i].ch_id[c];
                            bool want_ch  = (nl != NULL) &&
                                            (cid == -1 || cid == 0 || cid == 1 || cid == 2 ||
                                             (cid == -2 && recs[i].has_mask && (recs[i].m_flags & 2) == 0));
                            if (!want_ch || clen < 2U) {
                                fseek(fp, (long)clen, SEEK_CUR);
                                continue;
                            }
                            if (clen > raw_cap) {
                                uint8_t *nb = (uint8_t *)realloc(raw_buf, clen);
                                if (!nb) { fseek(fp, (long)clen, SEEK_CUR); continue; }
                                raw_buf = nb;
                                raw_cap = clen;
                            }
                            if (!psd_read_exact(fp, raw_buf, clen)) break;

                            if (cid == -2) {
                                int32_t mw = recs[i].m_right - recs[i].m_left;
                                int32_t mh = recs[i].m_bot   - recs[i].m_top;
                                if (mw > 0 && mh > 0 && mw <= 4096 && mh <= 4096) {
                                    size_t mnp = (size_t)mw * (size_t)mh;
                                    uint8_t *mb = (uint8_t *)malloc(mnp);
                                    if (mb && psd_decode_channel(raw_buf, clen, mb, mw, mh)) {
                                        uint8_t defv = recs[i].m_default;
                                        if (recs[i].m_flags & 4) defv = (uint8_t)(255 - defv);
                                        if (aim_layer_add_mask(nl, defv)) {
                                            for (int32_t my = 0; my < mh; my++) {
                                                int32_t ly = (recs[i].m_top + my) - recs[i].top;
                                                if (ly < 0 || ly >= lh) continue;
                                                for (int32_t mx = 0; mx < mw; mx++) {
                                                    int32_t lx = (recs[i].m_left + mx) - recs[i].left;
                                                    if (lx < 0 || lx >= lw) continue;
                                                    uint8_t mv = mb[(size_t)my * (size_t)mw + (size_t)mx];
                                                    if (recs[i].m_flags & 4) mv = (uint8_t)(255 - mv);
                                                    nl->mask[(size_t)ly * (size_t)lw + (size_t)lx] = mv;
                                                }
                                            }
                                        }
                                    }
                                    free(mb);
                                }
                            } else if (psd_decode_channel(raw_buf, clen, ch_buf, lw, lh)) {
                                if (mode == 1 && cid == 0) {
                                    for (size_t k = 0; k < np; k++) {
                                        uint8_t g = ch_buf[k];
                                        nl->pixels[k].r = g; nl->pixels[k].g = g; nl->pixels[k].b = g;
                                    }
                                } else if (cid == 0) {
                                    for (size_t k = 0; k < np; k++) nl->pixels[k].r = ch_buf[k];
                                } else if (cid == 1) {
                                    for (size_t k = 0; k < np; k++) nl->pixels[k].g = ch_buf[k];
                                } else if (cid == 2) {
                                    for (size_t k = 0; k < np; k++) nl->pixels[k].b = ch_buf[k];
                                } else if (cid == -1) {
                                    for (size_t k = 0; k < np; k++) nl->pixels[k].a = ch_buf[k];
                                }
                            }
                        }

                        if (nl) {
                            if (added == 0) {
                                aim_layer_destroy(doc->layers[0]);
                                doc->layers[0] = nl;
                                doc->layer_count = 1;
                                doc->active_layer = 0;
                            } else if (doc->layer_count < AIM_MAX_LAYERS) {
                                doc->layers[doc->layer_count++] = nl;
                                doc->active_layer = doc->layer_count - 1;
                            } else {
                                /* Visible overflow beyond AIM_MAX_LAYERS: composite onto top layer */
                                if (nl->visible) {
                                    psd_blend_over_layer(doc->layers[doc->layer_count - 1], nl);
                                }
                                aim_layer_destroy(nl);
                            }
                            added++;
                        }
                    }

                    free(raw_buf);
                    free(ch_buf);
                    loaded_layers = (added > 0);
                    (void)non_empty_vis;
                }

                if (recs) {
                    for (int32_t i = 0; i < lcnt; i++) {
                        free(recs[i].ch_id);
                        free(recs[i].ch_len);
                    }
                    free(recs);
                }
            }
        }
    }

    /* Fallback for flat PSDs with no layer records: decode Section 5 merged image data */
    if (!loaded_layers && lm_end + 2U < fsz && fseek(fp, (long)lm_end, SEEK_SET) == 0) {
        uint8_t cb[2];
        if (psd_read_exact(fp, cb, 2)) {
            uint16_t comp = rd_u16(cb, true);
            size_t np = (size_t)w * (size_t)h;
            int32_t nch = channels > 4 ? 4 : (int32_t)channels;
            uint8_t *ch_buf = (uint8_t *)malloc(np);
            AimLayer *base = doc->layers[0];
            for (size_t k = 0; k < np; k++) base->pixels[k] = aim_rgba(0, 0, 0, 255);

            if (ch_buf && comp == 0) {
                for (int c = 0; c < nch; c++) {
                    if (!psd_read_exact(fp, ch_buf, np)) break;
                    for (size_t k = 0; k < np; k++) {
                        if (mode == 1 && c == 0) {
                            base->pixels[k].r = base->pixels[k].g = base->pixels[k].b = ch_buf[k];
                        } else if (mode == 1 && c == 1) {
                            base->pixels[k].a = ch_buf[k];
                        } else if (c == 0) base->pixels[k].r = ch_buf[k];
                        else if (c == 1)   base->pixels[k].g = ch_buf[k];
                        else if (c == 2)   base->pixels[k].b = ch_buf[k];
                        else if (c == 3)   base->pixels[k].a = ch_buf[k];
                    }
                }
            } else if (ch_buf && comp == 1) {
                size_t rtbl_n = (size_t)channels * (size_t)h;
                uint8_t *rtbl = (uint8_t *)malloc(rtbl_n * 2U);
                uint8_t *row_raw = NULL;
                size_t row_cap = 0;
                if (rtbl && psd_read_exact(fp, rtbl, rtbl_n * 2U)) {
                    for (int c = 0; c < (int)channels; c++) {
                        for (int32_t y = 0; y < h; y++) {
                            uint16_t rlen = rd_u16(rtbl + ((size_t)c * (size_t)h + (size_t)y) * 2U, true);
                            if (c < nch) {
                                if (rlen > row_cap) {
                                    uint8_t *nb = (uint8_t *)realloc(row_raw, rlen);
                                    if (nb) { row_raw = nb; row_cap = rlen; }
                                }
                                if (row_raw && psd_read_exact(fp, row_raw, rlen)) {
                                    packbits_decode(row_raw, rlen, ch_buf + (size_t)y * (size_t)w, (size_t)w);
                                } else {
                                    fseek(fp, (long)rlen, SEEK_CUR);
                                }
                            } else {
                                fseek(fp, (long)rlen, SEEK_CUR);
                            }
                        }
                        if (c < nch) {
                            for (size_t k = 0; k < np; k++) {
                                if (mode == 1 && c == 0) {
                                    base->pixels[k].r = base->pixels[k].g = base->pixels[k].b = ch_buf[k];
                                } else if (mode == 1 && c == 1) {
                                    base->pixels[k].a = ch_buf[k];
                                } else if (c == 0) base->pixels[k].r = ch_buf[k];
                                else if (c == 1)   base->pixels[k].g = ch_buf[k];
                                else if (c == 2)   base->pixels[k].b = ch_buf[k];
                                else if (c == 3)   base->pixels[k].a = ch_buf[k];
                            }
                        }
                    }
                }
                free(row_raw);
                free(rtbl);
            }
            free(ch_buf);
        }
    }

    fclose(fp);
    snprintf(doc->filename, sizeof(doc->filename), "%s", path);
    doc->modified = false;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    if (err_out) *err_out = AIM_OK;
    return doc;
}
