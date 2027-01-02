/*
 * aim_icon.c — Native Amiga Workbench Icon (.info) Codec for AIM.
 *
 * Supports loading & saving all 3 Amiga icon eras directly as two-state
 * ("Normal" / "Selected") multi-layer RGBA documents:
 *   1. AmigaOS 3.5+ GlowIcons (IFF FORM ICON: FACE + RLE/Raw IMAG chunks, up to 256x256, 256c)
 *   2. NewIcons (IM1= / IM2= 7-bit RLE ToolTypes, up to 93x93, 256c)
 *   3. Classic AmigaOS Planar DiskObject Icons (OS 2.x/3.x 4-color & MagicWB 8-color)
 *
 * Zero external library dependencies; pure 32-bit integer C99 (zero FPU / zero 68060 ISP traps).
 */

#include "aim_io.h"
#include "aim_transform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Classic AmigaOS 3.x / MagicWB 8-color Workbench palette (color 0 = transparent backdrop) */
static const uint8_t WB_PALETTE_8[8][3] = {
    { 149, 149, 149 }, /* 0: WB Gray (transparent background in icons) */
    {   0,   0,   0 }, /* 1: Black */
    { 255, 255, 255 }, /* 2: White */
    {  59, 103, 162 }, /* 3: Workbench Blue */
    { 123, 123, 123 }, /* 4: MagicWB Dark Gray */
    { 175, 175, 175 }, /* 5: MagicWB Light Gray */
    { 170, 144, 124 }, /* 6: MagicWB Warm Tan */
    { 255, 169, 151 }  /* 7: MagicWB Peach/Highlight */
};

const char *aim_icon_style_name(AimIconStyle style) {
    static const char *names[AIM_ICON_STYLE_COUNT] = {
        "OS 3.5+ GlowIcon (256c)",
        "NewIcons (IM1/IM2)",
        "Classic OS3 Planar (4c)",
        "Classic MagicWB (8c)"
    };
    if ((int)style < 0 || style >= AIM_ICON_STYLE_COUNT) return names[0];
    return names[style];
}

const char *aim_icon_wb_type_name(AimIconWbType t) {
    switch (t) {
    case AIM_WB_DISK:    return "Disk";
    case AIM_WB_DRAWER:  return "Drawer";
    case AIM_WB_TOOL:    return "Tool";
    case AIM_WB_PROJECT: return "Project";
    case AIM_WB_GARBAGE: return "Trashcan";
    default:             return "Tool";
    }
}

/* ---------- Big-Endian & Growable Buffer Helpers ---------- */

static uint16_t rd_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
static uint32_t rd_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}
static void wr_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFU);
}
static void wr_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v & 0xFFU);
}

typedef struct IconBuf {
    uint8_t *data;
    size_t   len;
    size_t   cap;
} IconBuf;

static bool ibuf_reserve(IconBuf *b, size_t extra) {
    if (b->len + extra <= b->cap) return true;
    size_t ncap = b->cap ? b->cap * 2U : 4096U;
    while (ncap < b->len + extra) ncap *= 2U;
    uint8_t *nb = (uint8_t *)realloc(b->data, ncap);
    if (!nb) return false;
    b->data = nb;
    b->cap = ncap;
    return true;
}

static bool ibuf_put(IconBuf *b, const void *src, size_t n) {
    if (n == 0) return true;
    if (!ibuf_reserve(b, n)) return false;
    memcpy(b->data + b->len, src, n);
    b->len += n;
    return true;
}

static bool ibuf_u8(IconBuf *b, uint8_t v) { return ibuf_put(b, &v, 1); }
static bool ibuf_be16(IconBuf *b, uint16_t v) { uint8_t t[2]; wr_be16(t, v); return ibuf_put(b, t, 2); }
static bool ibuf_be32(IconBuf *b, uint32_t v) { uint8_t t[4]; wr_be32(t, v); return ibuf_put(b, t, 4); }
static bool ibuf_zeros(IconBuf *b, size_t n) {
    if (!ibuf_reserve(b, n)) return false;
    memset(b->data + b->len, 0, n);
    b->len += n;
    return true;
}

static bool str_eq_ci_icon(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

/* ---------- Bitstream Readers/Writers for GlowIcons & NewIcons ---------- */

typedef struct BitReader {
    const uint8_t *data;
    size_t   len;
    size_t   byte_pos;
    uint32_t acc;
    int32_t  bits;
} BitReader;

static void br_init(BitReader *r, const uint8_t *data, size_t len) {
    r->data = data; r->len = len; r->byte_pos = 0; r->acc = 0; r->bits = 0;
}

static uint32_t br_read(BitReader *r, int32_t n) {
    while (r->bits < n && r->byte_pos < r->len) {
        r->acc = (r->acc << 8) | r->data[r->byte_pos++];
        r->bits += 8;
    }
    if (r->bits < n) {
        uint32_t v = (r->bits > 0) ? (r->acc << (n - r->bits)) : 0U;
        r->bits = 0; r->acc = 0;
        return v & ((1U << n) - 1U);
    }
    r->bits -= n;
    uint32_t mask = (n >= 32) ? 0xFFFFFFFFU : ((1U << n) - 1U);
    return (r->acc >> r->bits) & mask;
}

typedef struct BitWriter {
    IconBuf *out;
    uint32_t acc;
    int32_t  bits;
} BitWriter;

static void bw_init(BitWriter *w, IconBuf *out) {
    w->out = out; w->acc = 0; w->bits = 0;
}

static bool bw_write(BitWriter *w, uint32_t val, int32_t n) {
    uint32_t mask = (n >= 32) ? 0xFFFFFFFFU : ((1U << n) - 1U);
    w->acc = (w->acc << n) | (val & mask);
    w->bits += n;
    while (w->bits >= 8) {
        w->bits -= 8;
        if (!ibuf_u8(w->out, (uint8_t)((w->acc >> w->bits) & 0xFFU))) return false;
    }
    return true;
}

static bool bw_flush(BitWriter *w) {
    if (w->bits > 0) {
        uint8_t b = (uint8_t)((w->acc << (8 - w->bits)) & 0xFFU);
        w->bits = 0; w->acc = 0;
        return ibuf_u8(w->out, b);
    }
    return true;
}

/* ---------- OS 3.5+ GlowIcons (FORM ICON) Decoder & Encoder ---------- */

static bool glow_rle_decode(const uint8_t *src, size_t src_len, int32_t nbits,
                            uint8_t *dst, size_t count) {
    BitReader br;
    br_init(&br, src, src_len);
    size_t o = 0;
    while (o < count) {
        if (br.byte_pos >= br.len && br.bits < 8) break;
        uint32_t c = br_read(&br, 8);
        if (c <= 127U) {
            size_t lit = (size_t)c + 1U;
            for (size_t k = 0; k < lit && o < count; k++) {
                dst[o++] = (uint8_t)br_read(&br, nbits);
            }
        } else if (c >= 129U) {
            size_t run = 257U - (size_t)c;
            uint8_t val = (uint8_t)br_read(&br, nbits);
            for (size_t k = 0; k < run && o < count; k++) {
                dst[o++] = val;
            }
        }
        /* c == 128 is PackBits no-op */
    }
    while (o < count) dst[o++] = 0;
    return true;
}

static bool glow_rle_encode(const uint8_t *src, size_t count, int32_t nbits, IconBuf *out) {
    BitWriter bw;
    bw_init(&bw, out);
    size_t i = 0;
    while (i < count) {
        size_t run = 1;
        while (i + run < count && run < 128U && src[i + run] == src[i]) run++;
        if (run >= 3U) {
            if (!bw_write(&bw, (uint32_t)(257U - run), 8)) return false;
            if (!bw_write(&bw, src[i], nbits)) return false;
            i += run;
        } else {
            size_t start = i;
            size_t lit = 1;
            i++;
            while (i < count && lit < 128U) {
                if (i + 2 < count && src[i] == src[i + 1] && src[i] == src[i + 2]) break;
                i++;
                lit++;
            }
            if (!bw_write(&bw, (uint32_t)(lit - 1U), 8)) return false;
            for (size_t k = 0; k < lit; k++) {
                if (!bw_write(&bw, src[start + k], nbits)) return false;
            }
        }
    }
    return bw_flush(&bw);
}

static bool decode_glow_icon(const uint8_t *data, size_t len, size_t search_from,
                             AimPixel **out_img1, AimPixel **out_img2,
                             int32_t *out_w, int32_t *out_h) {
    /* Scan for IFF "FORM" <be32> "ICON" */
    size_t form_pos = len;
    for (size_t p = search_from; p + 12 <= len; p++) {
        if (data[p] == 'F' && data[p + 1] == 'O' && data[p + 2] == 'R' && data[p + 3] == 'M' &&
            data[p + 8] == 'I' && data[p + 9] == 'C' && data[p + 10] == 'O' && data[p + 11] == 'N') {
            form_pos = p;
            break;
        }
    }
    if (form_pos + 12 > len) return false;

    uint32_t form_sz = rd_be32(data + form_pos + 4);
    size_t form_end = form_pos + 8U + (size_t)form_sz;
    if (form_end > len) form_end = len;

    int32_t w = 0, h = 0;
    uint8_t shared_pal[256 * 3];
    int32_t shared_pal_n = 0;
    memset(shared_pal, 0, sizeof(shared_pal));

    AimPixel *imgs[2] = { NULL, NULL };
    int32_t img_idx = 0;

    size_t pos = form_pos + 12U;
    while (pos + 8U <= form_end) {
        const uint8_t *ch = data + pos;
        uint32_t csz = rd_be32(ch + 4);
        const uint8_t *cd = ch + 8;
        if (pos + 8U + csz > form_end) break;

        if (memcmp(ch, "FACE", 4) == 0 && csz >= 6U) {
            w = (int32_t)cd[0] + 1;
            h = (int32_t)cd[1] + 1;
        } else if (memcmp(ch, "IMAG", 4) == 0 && csz >= 10U && w > 0 && h > 0 && img_idx < 2) {
            uint8_t trans_col = cd[0];
            int32_t num_cols  = (int32_t)cd[1] + 1;
            uint8_t flags     = cd[2];
            uint8_t img_fmt   = cd[3];
            uint8_t pal_fmt   = cd[4];
            int32_t depth     = cd[5];
            if (depth < 1) depth = 1;
            if (depth > 8) depth = 8;
            size_t img_sz = (size_t)rd_be16(cd + 6) + 1U;
            size_t pal_sz = (flags & 0x02U) ? ((size_t)rd_be16(cd + 8) + 1U) : 0U;

            size_t npix = (size_t)w * (size_t)h;
            uint8_t *indices = (uint8_t *)calloc(npix, 1);
            if (!indices) break;

            const uint8_t *idata = cd + 10U;
            size_t avail_i = (10U + img_sz <= csz) ? img_sz : (csz - 10U);
            if (img_fmt == 0U) {
                size_t copy_n = avail_i < npix ? avail_i : npix;
                memcpy(indices, idata, copy_n);
            } else {
                glow_rle_decode(idata, avail_i, depth, indices, npix);
            }

            uint8_t pal[256 * 3];
            memcpy(pal, shared_pal, sizeof(pal));
            int32_t pal_n = shared_pal_n;

            if ((flags & 0x02U) && pal_sz > 0 && 10U + img_sz < csz) {
                const uint8_t *pdata = cd + 10U + img_sz;
                size_t avail_p = csz - (10U + img_sz);
                if (avail_p > pal_sz) avail_p = pal_sz;
                size_t need_p = (size_t)num_cols * 3U;
                memset(pal, 0, sizeof(pal));
                if (pal_fmt == 0U) {
                    size_t copy_p = avail_p < need_p ? avail_p : need_p;
                    memcpy(pal, pdata, copy_p);
                } else {
                    glow_rle_decode(pdata, avail_p, 8, pal, need_p);
                }
                pal_n = num_cols;
                if (img_idx == 0) {
                    memcpy(shared_pal, pal, sizeof(pal));
                    shared_pal_n = pal_n;
                }
            }

            AimPixel *pix = (AimPixel *)calloc(npix, sizeof(AimPixel));
            if (pix) {
                bool has_trans = (flags & 0x01U) != 0U;
                for (size_t i = 0; i < npix; i++) {
                    uint8_t ci = indices[i];
                    if (has_trans && ci == trans_col) {
                        pix[i] = aim_rgba(0, 0, 0, 0);
                    } else if ((int32_t)ci < pal_n) {
                        pix[i] = aim_rgba(pal[ci * 3 + 0], pal[ci * 3 + 1], pal[ci * 3 + 2], 255);
                    } else {
                        pix[i] = aim_rgba(0, 0, 0, 255);
                    }
                }
                imgs[img_idx++] = pix;
            }
            free(indices);
        }

        pos += 8U + (size_t)csz + (csz & 1U);
    }

    if (!imgs[0] || w <= 0 || h <= 0) {
        free(imgs[0]); free(imgs[1]);
        return false;
    }
    *out_img1 = imgs[0];
    *out_img2 = imgs[1];
    *out_w = w;
    *out_h = h;
    return true;
}

/* ---------- NewIcons (IM1= / IM2= ToolTypes) Decoder & Encoder ---------- */

static int32_t bits_for_colors(int32_t n_colors) {
    int32_t d = 1;
    while (d < 8 && (1 << d) < n_colors) d++;
    return d;
}

static AimPixel *decode_newicon_stream(const uint8_t *raw, size_t raw_len,
                                       int32_t *out_w, int32_t *out_h) {
    if (!raw || raw_len < 6U) return NULL;
    bool trans = (raw[0] == 'B');
    int32_t w = (int32_t)raw[1] - 0x21;
    int32_t h = (int32_t)raw[2] - 0x21;
    int32_t n_col = (((int32_t)raw[3] - 0x21) << 6) + ((int32_t)raw[4] - 0x21);
    if (w <= 0 || h <= 0 || w > 93 || h > 93 || n_col < 1 || n_col > 256) return NULL;

    /* Expand 7-bit RLE stream into 7-bit symbols */
    size_t max_syms = (size_t)n_col * 4U + (size_t)w * (size_t)h * 2U + 64U;
    uint8_t *syms = (uint8_t *)malloc(max_syms);
    if (!syms) return NULL;
    size_t nsyms = 0;

    for (size_t i = 5; i < raw_len && nsyms < max_syms; i++) {
        uint8_t c = raw[i];
        if (c >= 0x20U && c <= 0x6FU) {
            syms[nsyms++] = (uint8_t)(c - 0x20U);
        } else if (c >= 0xA1U && c <= 0xD0U) {
            syms[nsyms++] = (uint8_t)(c - 0xA1U + 80U);
        } else if (c >= 0xD1U) {
            size_t zcnt = (size_t)(c - 0xD0U);
            for (size_t k = 0; k < zcnt && nsyms < max_syms; k++) {
                syms[nsyms++] = 0;
            }
        }
    }

    /* Read n_col * 3 palette bytes (8 bits each) from MSB-first 7-bit symbols */
    uint8_t pal[256 * 3];
    memset(pal, 0, sizeof(pal));
    size_t sp = 0;
    uint32_t acc = 0;
    int32_t bits = 0;
    for (int32_t i = 0; i < n_col * 3; i++) {
        while (bits < 8 && sp < nsyms) {
            acc = (acc << 7) | (syms[sp++] & 0x7FU);
            bits += 7;
        }
        if (bits >= 8) {
            bits -= 8;
            pal[i] = (uint8_t)((acc >> bits) & 0xFFU);
        }
    }
    /* Discard padding bits between palette and pixel stream */
    acc = 0;
    bits = 0;

    int32_t depth = bits_for_colors(n_col);
    uint32_t dmask = (1U << depth) - 1U;
    size_t npix = (size_t)w * (size_t)h;
    AimPixel *pix = (AimPixel *)calloc(npix, sizeof(AimPixel));
    if (!pix) { free(syms); return NULL; }

    for (size_t i = 0; i < npix; i++) {
        while (bits < depth && sp < nsyms) {
            acc = (acc << 7) | (syms[sp++] & 0x7FU);
            bits += 7;
        }
        uint32_t ci = 0;
        if (bits >= depth) {
            bits -= depth;
            ci = (acc >> bits) & dmask;
        }
        if (trans && ci == 0U) {
            pix[i] = aim_rgba(0, 0, 0, 0);
        } else if ((int32_t)ci < n_col) {
            pix[i] = aim_rgba(pal[ci * 3 + 0], pal[ci * 3 + 1], pal[ci * 3 + 2], 255);
        } else {
            pix[i] = aim_rgba(0, 0, 0, 255);
        }
    }

    free(syms);
    *out_w = w;
    *out_h = h;
    return pix;
}

static bool encode_newicon_lines(const AimPixel *pix, int32_t w, int32_t h,
                                 const AimPalette *pal, AimDitherMode dither,
                                 const char *prefix, char ***lines_out, int32_t *line_cnt) {
    if (!pix || w <= 0 || h <= 0 || w > 93 || h > 93 || !pal || pal->count < 1) return false;
    size_t npix = (size_t)w * (size_t)h;
    uint8_t *indices = (uint8_t *)malloc(npix);
    if (!indices) return false;

    /* For NewIcons transparency, index 0 is ALWAYS transparent when has_transparent is true! */
    AimPalette npal = *pal;
    if (npal.has_transparent && npal.trans_index != 0) {
        AimPixel tmp = npal.colors[0];
        npal.colors[0] = npal.colors[npal.trans_index];
        npal.colors[npal.trans_index] = tmp;
        npal.trans_index = 0;
    }
    aim_palette_map_pixels(pix, w, h, &npal, dither, indices);

    int32_t n_col = npal.count;
    int32_t depth = bits_for_colors(n_col);

    /* Pack palette (8-bit RGB) + pixel indices (depth-bit) into 7-bit symbols */
    size_t max_syms = (size_t)n_col * 4U + npix * 2U + 32U;
    uint8_t *syms = (uint8_t *)malloc(max_syms);
    if (!syms) { free(indices); return false; }
    size_t nsyms = 0;

    uint32_t acc = 0;
    int32_t bits = 0;
    for (int32_t i = 0; i < n_col; i++) {
        uint8_t rgb[3] = { npal.colors[i].r, npal.colors[i].g, npal.colors[i].b };
        for (int c = 0; c < 3; c++) {
            acc = (acc << 8) | rgb[c];
            bits += 8;
            while (bits >= 7 && nsyms < max_syms) {
                bits -= 7;
                syms[nsyms++] = (uint8_t)((acc >> bits) & 0x7FU);
            }
        }
    }
    if (bits > 0 && nsyms < max_syms) {
        syms[nsyms++] = (uint8_t)((acc << (7 - bits)) & 0x7FU);
    }

    /* Reset bit buffer before pixel stream */
    acc = 0;
    bits = 0;
    uint32_t dmask = (1U << depth) - 1U;
    for (size_t i = 0; i < npix; i++) {
        acc = (acc << depth) | (indices[i] & dmask);
        bits += depth;
        while (bits >= 7 && nsyms < max_syms) {
            bits -= 7;
            syms[nsyms++] = (uint8_t)((acc >> bits) & 0x7FU);
        }
    }
    if (bits > 0 && nsyms < max_syms) {
        syms[nsyms++] = (uint8_t)((acc << (7 - bits)) & 0x7FU);
    }
    free(indices);

    /* RLE-encode 7-bit symbols into printable NewIcon bytes */
    IconBuf enc = { NULL, 0, 0 };
    ibuf_u8(&enc, npal.has_transparent ? 'B' : 'C');
    ibuf_u8(&enc, (uint8_t)(w + 0x21));
    ibuf_u8(&enc, (uint8_t)(h + 0x21));
    ibuf_u8(&enc, (uint8_t)(((n_col >> 6) & 0x3F) + 0x21));
    ibuf_u8(&enc, (uint8_t)((n_col & 0x3F) + 0x21));

    size_t i = 0;
    while (i < nsyms) {
        if (syms[i] == 0U) {
            size_t z = 1;
            while (i + z < nsyms && z < 47U && syms[i + z] == 0U) z++;
            if (z >= 2U) {
                ibuf_u8(&enc, (uint8_t)(0xD0U + z));
                i += z;
                continue;
            }
        }
        uint8_t v = syms[i++];
        if (v < 80U) ibuf_u8(&enc, (uint8_t)(0x20U + v));
        else         ibuf_u8(&enc, (uint8_t)(0xA1U + (v - 80U)));
    }
    free(syms);

    /* Split encoded payload into <= 116-char "IM1=..." / "IM2=..." ToolType lines */
    const size_t chunk = 116U;
    size_t pos = 0;
    while (pos < enc.len) {
        size_t take = enc.len - pos;
        if (take > chunk) take = chunk;
        char *line = (char *)malloc(4U + take + 1U);
        if (!line) { free(enc.data); return false; }
        memcpy(line, prefix, 4);
        memcpy(line + 4, enc.data + pos, take);
        line[4U + take] = '\0';
        char **nl = (char **)realloc(*lines_out, (size_t)(*line_cnt + 1) * sizeof(char *));
        if (!nl) { free(line); free(enc.data); return false; }
        *lines_out = nl;
        (*lines_out)[(*line_cnt)++] = line;
        pos += take;
    }
    free(enc.data);
    return true;
}

/* ---------- Classic Planar DiskObject Image Decoder & Encoder ---------- */

static AimPixel *decode_planar_image(const uint8_t *data, size_t len, size_t *pos_io,
                                     int32_t *out_w, int32_t *out_h) {
    size_t pos = *pos_io;
    if (pos + 20U > len) return NULL;
    int32_t w     = (int32_t)rd_be16(data + pos + 4);
    int32_t h     = (int32_t)rd_be16(data + pos + 6);
    int32_t depth = (int32_t)rd_be16(data + pos + 8);
    pos += 20U;
    if (w <= 0 || h <= 0 || w > 512 || h > 512 || depth < 1 || depth > 8) return NULL;

    int32_t row_bytes = ((w + 15) / 16) * 2;
    size_t plane_sz = (size_t)row_bytes * (size_t)h;
    size_t total_sz = plane_sz * (size_t)depth;
    if (pos + total_sz > len) return NULL;

    AimPixel *pix = (AimPixel *)calloc((size_t)w * (size_t)h, sizeof(AimPixel));
    if (!pix) return NULL;

    for (int32_t y = 0; y < h; y++) {
        AimPixel *drow = pix + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            uint32_t ci = 0;
            int32_t byte_x = x >> 3;
            uint8_t bit_m  = (uint8_t)(0x80U >> (x & 7));
            for (int32_t p = 0; p < depth; p++) {
                uint8_t b = data[pos + (size_t)p * plane_sz + (size_t)y * (size_t)row_bytes + (size_t)byte_x];
                if (b & bit_m) ci |= (1U << p);
            }
            if (ci == 0U) {
                drow[x] = aim_rgba(0, 0, 0, 0); /* Color 0 = Workbench backdrop transparency */
            } else if (ci < 8U) {
                drow[x] = aim_rgba(WB_PALETTE_8[ci][0], WB_PALETTE_8[ci][1], WB_PALETTE_8[ci][2], 255);
            } else {
                uint8_t g = (uint8_t)((ci * 255U) / ((1U << depth) - 1U));
                drow[x] = aim_rgba(g, g, g, 255);
            }
        }
    }

    *pos_io = pos + total_sz;
    *out_w = w;
    *out_h = h;
    return pix;
}

static bool encode_planar_image(IconBuf *out, const AimPixel *pix, int32_t w, int32_t h,
                                int32_t depth, bool magicwb) {
    int32_t max_c = magicwb ? 8 : 4;
    if (depth < 1) depth = 2;
    if (depth > 3) depth = 3;
    int32_t row_bytes = ((w + 15) / 16) * 2;
    size_t plane_sz = (size_t)row_bytes * (size_t)h;
    size_t total_sz = plane_sz * (size_t)depth;

    /* 20-byte Intuition struct Image */
    ibuf_be16(out, 0);                  /* LeftEdge */
    ibuf_be16(out, 0);                  /* TopEdge */
    ibuf_be16(out, (uint16_t)w);        /* Width */
    ibuf_be16(out, (uint16_t)h);        /* Height */
    ibuf_be16(out, (uint16_t)depth);    /* Depth */
    ibuf_be32(out, 1U);                 /* ImageData (non-zero placeholder) */
    ibuf_u8(out, (uint8_t)((1U << depth) - 1U)); /* PlanePick */
    ibuf_u8(out, 0);                    /* PlaneOnOff */
    ibuf_be32(out, 0U);                 /* NextImage */

    uint8_t *planes = (uint8_t *)calloc(total_sz, 1);
    if (!planes) return false;

    for (int32_t y = 0; y < h; y++) {
        const AimPixel *srow = pix + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            uint8_t best_ci = 0;
            if (srow[x].a >= 128U) {
                uint32_t best_d = 0xFFFFFFFFU;
                for (int32_t ci = 1; ci < max_c; ci++) {
                    int32_t dr = (int32_t)srow[x].r - (int32_t)WB_PALETTE_8[ci][0];
                    int32_t dg = (int32_t)srow[x].g - (int32_t)WB_PALETTE_8[ci][1];
                    int32_t db = (int32_t)srow[x].b - (int32_t)WB_PALETTE_8[ci][2];
                    uint32_t d = (uint32_t)(dr * dr * 2 + dg * dg * 4 + db * db);
                    if (d < best_d) { best_d = d; best_ci = (uint8_t)ci; }
                }
            }
            if (best_ci != 0U) {
                int32_t byte_x = x >> 3;
                uint8_t bit_m  = (uint8_t)(0x80U >> (x & 7));
                for (int32_t p = 0; p < depth; p++) {
                    if (best_ci & (1U << p)) {
                        planes[(size_t)p * plane_sz + (size_t)y * (size_t)row_bytes + (size_t)byte_x] |= bit_m;
                    }
                }
            }
        }
    }

    bool ok = ibuf_put(out, planes, total_sz);
    free(planes);
    return ok;
}

/* ---------- Public Amiga .info Loader ---------- */

AimDocument *aim_load_amiga_icon(const char *path, AimError *err_out) {
    if (!path || !path[0]) { if (err_out) *err_out = AIM_ERR_INVALID; return NULL; }
    FILE *fp = fopen(path, "rb");
    if (!fp) { if (err_out) *err_out = AIM_ERR_IO; return NULL; }
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (fsz < 78L || fsz > 4L * 1024L * 1024L) {
        fclose(fp);
        if (err_out) *err_out = AIM_ERR_UNSUPPORTED;
        return NULL;
    }

    uint8_t *data = (uint8_t *)malloc((size_t)fsz);
    if (!data) { fclose(fp); if (err_out) *err_out = AIM_ERR_NOMEM; return NULL; }
    if (fread(data, 1, (size_t)fsz, fp) != (size_t)fsz) {
        free(data); fclose(fp);
        if (err_out) *err_out = AIM_ERR_IO;
        return NULL;
    }
    fclose(fp);
    size_t len = (size_t)fsz;

    /* Verify Amiga Workbench DiskObject magic 0xE310, version 1 */
    if (rd_be16(data) != 0xE310U || rd_be16(data + 2) != 1U) {
        free(data);
        if (err_out) *err_out = AIM_ERR_UNSUPPORTED;
        return NULL;
    }

    uint32_t has_img1     = rd_be32(data + 22); /* do_Gadget.GadgetRender */
    uint32_t has_img2     = rd_be32(data + 26); /* do_Gadget.SelectRender */
    uint32_t user_rev     = rd_be32(data + 44) & 0xFFFFU;
    uint32_t has_deftool  = rd_be32(data + 50);
    uint32_t has_tooltype = rd_be32(data + 54);
    uint32_t has_drawer   = rd_be32(data + 66);
    uint32_t has_toolwin  = rd_be32(data + 70);

    size_t pos = 78U;
    if (has_drawer) {
        if (pos + 56U > len) { free(data); if (err_out) *err_out = AIM_ERR_INVALID; return NULL; }
        pos += 56U;
    }

    AimPixel *planar1 = NULL, *planar2 = NULL;
    int32_t pw1 = 0, ph1 = 0, pw2 = 0, ph2 = 0;
    if (has_img1) {
        planar1 = decode_planar_image(data, len, &pos, &pw1, &ph1);
    }
    if (has_img2) {
        planar2 = decode_planar_image(data, len, &pos, &pw2, &ph2);
    }

    /* Skip DefaultTool string */
    if (has_deftool && pos + 4U <= len) {
        uint32_t slen = rd_be32(data + pos); pos += 4U;
        if (pos + slen <= len) pos += slen;
    }

    /* Parse ToolTypes & collect any NewIcons IM1= / IM2= streams */
    IconBuf ni1 = { NULL, 0, 0 };
    IconBuf ni2 = { NULL, 0, 0 };
    if (has_tooltype && pos + 4U <= len) {
        uint32_t raw_cnt = rd_be32(data + pos); pos += 4U;
        uint32_t n_tt = (raw_cnt >= 4U) ? ((raw_cnt / 4U) - 1U) : 0U;
        for (uint32_t t = 0; t < n_tt && pos + 4U <= len; t++) {
            uint32_t slen = rd_be32(data + pos); pos += 4U;
            if (pos + slen > len) break;
            if (slen > 4U) {
                size_t text_len = slen;
                while (text_len > 0 && data[pos + text_len - 1] == 0) text_len--;
                if (text_len > 4U && memcmp(data + pos, "IM1=", 4) == 0) {
                    ibuf_put(&ni1, data + pos + 4, text_len - 4U);
                } else if (text_len > 4U && memcmp(data + pos, "IM2=", 4) == 0) {
                    ibuf_put(&ni2, data + pos + 4, text_len - 4U);
                }
            }
            pos += slen;
        }
    }

    /* Skip ToolWindow string & optional DrawerData2 (6 bytes) */
    if (has_toolwin && pos + 4U <= len) {
        uint32_t slen = rd_be32(data + pos); pos += 4U;
        if (pos + slen <= len) pos += slen;
    }
    if (has_drawer && user_rev >= 1U && pos + 6U <= len) {
        pos += 6U;
    }

    /* Priority 1: AmigaOS 3.5+ GlowIcons (FORM ICON) */
    AimPixel *best1 = NULL, *best2 = NULL;
    int32_t bw = 0, bh = 0;
    bool got_glow = decode_glow_icon(data, len, pos > 78U ? 78U : pos, &best1, &best2, &bw, &bh);

    /* Priority 2: NewIcons (IM1= / IM2=) */
    if (!got_glow && ni1.len > 5U) {
        best1 = decode_newicon_stream(ni1.data, ni1.len, &bw, &bh);
        if (best1 && ni2.len > 5U) {
            int32_t nw2 = 0, nh2 = 0;
            AimPixel *n2 = decode_newicon_stream(ni2.data, ni2.len, &nw2, &nh2);
            if (n2 && nw2 == bw && nh2 == bh) best2 = n2;
            else free(n2);
        }
    }

    /* Priority 3: Classic Planar DiskObject bitplanes */
    if (!best1 && planar1 && pw1 > 0 && ph1 > 0) {
        best1 = planar1; planar1 = NULL;
        bw = pw1; bh = ph1;
        if (planar2 && pw2 == bw && ph2 == bh) {
            best2 = planar2; planar2 = NULL;
        }
    }

    free(planar1); free(planar2);
    free(ni1.data); free(ni2.data);
    free(data);

    if (!best1 || bw <= 0 || bh <= 0) {
        free(best1); free(best2);
        if (err_out) *err_out = AIM_ERR_UNSUPPORTED;
        return NULL;
    }

    AimDocument *doc = aim_doc_create(bw, bh, false);
    if (!doc) {
        free(best1); free(best2);
        if (err_out) *err_out = AIM_ERR_NOMEM;
        return NULL;
    }

    size_t npix = (size_t)bw * (size_t)bh;
    snprintf(doc->layers[0]->name, sizeof(doc->layers[0]->name), "Normal");
    memcpy(doc->layers[0]->pixels, best1, npix * sizeof(AimPixel));
    free(best1);

    if (best2) {
        int32_t si = aim_doc_add_layer(doc, "Selected", aim_rgba(0, 0, 0, 0));
        if (si >= 0) {
            memcpy(doc->layers[si]->pixels, best2, npix * sizeof(AimPixel));
            doc->layers[si]->visible = false; /* Show Normal state by default; toggle Selected to edit */
            doc->active_layer = 0;
        }
        free(best2);
    }

    snprintf(doc->filename, sizeof(doc->filename), "%s", path);
    aim_doc_undo_clear(doc);
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    doc->modified = false;
    if (err_out) *err_out = AIM_OK;
    return doc;
}

/* ---------- Helper: Extract Normal & Selected States + Optional Downscale ---------- */

static AimPixel *resample_box_rgba(const AimPixel *src, int32_t sw, int32_t sh,
                                   int32_t dw, int32_t dh) {
    AimPixel *dst = (AimPixel *)calloc((size_t)dw * (size_t)dh, sizeof(AimPixel));
    if (!dst) return NULL;
    for (int32_t y = 0; y < dh; y++) {
        int32_t sy = (y * sh) / dh;
        if (sy >= sh) sy = sh - 1;
        const AimPixel *srow = src + (size_t)sy * (size_t)sw;
        AimPixel *drow = dst + (size_t)y * (size_t)dw;
        for (int32_t x = 0; x < dw; x++) {
            int32_t sx = (x * sw) / dw;
            if (sx >= sw) sx = sw - 1;
            drow[x] = srow[sx];
        }
    }
    return dst;
}

static AimPixel *make_auto_selected_state(const AimPixel *norm, size_t npix) {
    AimPixel *sel = (AimPixel *)malloc(npix * sizeof(AimPixel));
    if (!sel) return NULL;
    for (size_t i = 0; i < npix; i++) {
        if (norm[i].a == 0U) {
            sel[i] = aim_rgba(0, 0, 0, 0);
        } else {
            int32_t r = (int32_t)norm[i].r + 42; if (r > 255) r = 255;
            int32_t g = (int32_t)norm[i].g + 42; if (g > 255) g = 255;
            int32_t b = (int32_t)norm[i].b + 56; if (b > 255) b = 255;
            sel[i] = aim_rgba((uint8_t)r, (uint8_t)g, (uint8_t)b, norm[i].a);
        }
    }
    return sel;
}

static bool extract_icon_states(AimDocument *doc, int32_t max_dim, bool auto_sel,
                                AimPixel **out_norm, AimPixel **out_sel,
                                int32_t *out_w, int32_t *out_h) {
    int32_t sw = doc->width, sh = doc->height;
    size_t spix = (size_t)sw * (size_t)sh;
    AimPixel *norm_raw = (AimPixel *)calloc(spix, sizeof(AimPixel));
    AimPixel *sel_raw  = NULL;
    if (!norm_raw) return false;

    int32_t norm_idx = -1, sel_idx = -1;
    for (int32_t i = 0; i < doc->layer_count; i++) {
        const AimLayer *l = doc->layers[i];
        if (!l || l->is_group || l->adj_kind != AIM_ADJ_NONE) continue;
        if (str_eq_ci_icon(l->name, "Normal"))        norm_idx = i;
        else if (str_eq_ci_icon(l->name, "Selected")) sel_idx  = i;
    }

    if (sel_idx >= 0) {
        sel_raw = (AimPixel *)calloc(spix, sizeof(AimPixel));
        if (!sel_raw) { free(norm_raw); return false; }
        aim_anim_render_layer_frame(doc, sel_idx, sel_raw);
        if (norm_idx >= 0) {
            aim_anim_render_layer_frame(doc, norm_idx, norm_raw);
        } else {
            /* Composite all layers except Selected */
            bool saved_vis = doc->layers[sel_idx]->visible;
            doc->layers[sel_idx]->visible = false;
            aim_doc_mark_all_dirty(doc);
            aim_doc_composite(doc);
            memcpy(norm_raw, doc->composite, spix * sizeof(AimPixel));
            doc->layers[sel_idx]->visible = saved_vis;
            aim_doc_mark_all_dirty(doc);
            aim_doc_composite(doc);
        }
    } else if (doc->layer_count == 2 && !doc->layers[0]->is_group && !doc->layers[1]->is_group &&
               doc->layers[0]->adj_kind == AIM_ADJ_NONE && doc->layers[1]->adj_kind == AIM_ADJ_NONE) {
        /* 2-layer convention: Layer 0 = Normal, Layer 1 = Selected */
        aim_anim_render_layer_frame(doc, 0, norm_raw);
        sel_raw = (AimPixel *)calloc(spix, sizeof(AimPixel));
        if (sel_raw) aim_anim_render_layer_frame(doc, 1, sel_raw);
    } else {
        /* Flatten visible canvas as Normal state */
        aim_doc_mark_all_dirty(doc);
        aim_doc_composite(doc);
        memcpy(norm_raw, doc->composite, spix * sizeof(AimPixel));
        if (auto_sel) {
            sel_raw = make_auto_selected_state(norm_raw, spix);
        }
    }

    /* Scale down cleanly only if exceeding format limit (256px for GlowIcon, 93px for NewIcons) */
    int32_t dw = sw, dh = sh;
    if (dw > max_dim || dh > max_dim) {
        if (dw >= dh) {
            dh = (dh * max_dim) / dw;
            dw = max_dim;
        } else {
            dw = (dw * max_dim) / dh;
            dh = max_dim;
        }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        AimPixel *rn = resample_box_rgba(norm_raw, sw, sh, dw, dh);
        free(norm_raw);
        norm_raw = rn;
        if (sel_raw) {
            AimPixel *rs = resample_box_rgba(sel_raw, sw, sh, dw, dh);
            free(sel_raw);
            sel_raw = rs;
        }
    }

    if (!norm_raw) { free(sel_raw); return false; }
    *out_norm = norm_raw;
    *out_sel  = sel_raw;
    *out_w = dw;
    *out_h = dh;
    return true;
}

static bool append_glow_imag_chunk(IconBuf *form, const AimPixel *pix, int32_t w, int32_t h,
                                   const AimPalette *pal, AimDitherMode dither) {
    size_t npix = (size_t)w * (size_t)h;
    uint8_t *indices = (uint8_t *)malloc(npix);
    if (!indices) return false;
    aim_palette_map_pixels(pix, w, h, pal, dither, indices);

    int32_t n_col = pal->count;
    if (n_col < 2) n_col = 2;
    if (n_col > 256) n_col = 256;
    int32_t depth = bits_for_colors(n_col);

    IconBuf img_rle = { NULL, 0, 0 };
    bool ok = glow_rle_encode(indices, npix, depth, &img_rle);
    uint8_t img_fmt = 1;
    const uint8_t *idata = img_rle.data;
    size_t isz = img_rle.len;
    if (!ok || isz >= npix) {
        img_fmt = 0;
        idata = indices;
        isz = npix;
    }

    uint8_t pal_raw[256 * 3];
    for (int32_t i = 0; i < n_col; i++) {
        pal_raw[i * 3 + 0] = pal->colors[i].r;
        pal_raw[i * 3 + 1] = pal->colors[i].g;
        pal_raw[i * 3 + 2] = pal->colors[i].b;
    }
    size_t psz = (size_t)n_col * 3U;

    uint32_t chunk_sz = (uint32_t)(10U + isz + psz);
    uint8_t hdr[10];
    hdr[0] = pal->has_transparent ? (uint8_t)pal->trans_index : 0U;
    hdr[1] = (uint8_t)(n_col - 1);
    hdr[2] = (uint8_t)((pal->has_transparent ? 0x01U : 0x00U) | 0x02U);
    hdr[3] = img_fmt;
    hdr[4] = 0U; /* Uncompressed RGB palette (always <= 768 bytes, fast on classic m68k) */
    hdr[5] = (uint8_t)depth;
    wr_be16(hdr + 6, (uint16_t)(isz - 1U));
    wr_be16(hdr + 8, (uint16_t)(psz - 1U));

    bool w_ok = ibuf_put(form, "IMAG", 4) &&
                ibuf_be32(form, chunk_sz) &&
                ibuf_put(form, hdr, 10) &&
                ibuf_put(form, idata, isz) &&
                ibuf_put(form, pal_raw, psz);
    if (w_ok && (chunk_sz & 1U)) w_ok = ibuf_u8(form, 0);

    free(img_rle.data);
    free(indices);
    return w_ok;
}

/* ---------- Public Amiga .info Saver ---------- */

AimError aim_save_amiga_icon(AimDocument *doc, const char *path, const AimExportOptions *opt) {
    if (!doc || !path || !path[0]) return AIM_ERR_INVALID;
    static AimExportOptions def;
    if (!opt) { aim_export_options_defaults(&def); opt = &def; }

    AimIconStyle style = opt->icon_style;
    int32_t max_dim = (style == AIM_ICON_NEWICON) ? 93 : 256;
    AimPixel *norm = NULL, *sel = NULL;
    int32_t w = 0, h = 0;
    if (!extract_icon_states(doc, max_dim, opt->icon_auto_selected, &norm, &sel, &w, &h)) {
        return AIM_ERR_NOMEM;
    }

    /* Prepare NewIcons ToolType strings if style == AIM_ICON_NEWICON */
    char **tt_lines = NULL;
    int32_t tt_cnt = 0;
    int32_t max_cols = opt->idx_colors;
    if (max_cols < 2) max_cols = 2;
    if (max_cols > 256) max_cols = 256;

    static AimPalette pal1, pal2;
    if (style == AIM_ICON_NEWICON || style == AIM_ICON_GLOWICON) {
        if (opt->use_custom_palette && opt->palette.count >= 2) {
            pal1 = opt->palette;
            pal2 = opt->palette;
        } else {
            aim_palette_init(&pal1, max_cols);
            aim_palette_quantize(norm, w, h, max_cols, true, &pal1);
            if (sel) {
                aim_palette_init(&pal2, max_cols);
                aim_palette_quantize(sel, w, h, max_cols, true, &pal2);
            }
        }
    }

    if (style == AIM_ICON_NEWICON) {
        const char *hdr0 = " ";
        const char *hdr1 = "*** DON'T EDIT THE FOLLOWING LINES!! ***";
        tt_lines = (char **)malloc(2 * sizeof(char *));
        if (tt_lines) {
            tt_lines[0] = (char *)malloc(strlen(hdr0) + 1); strcpy(tt_lines[0], hdr0);
            tt_lines[1] = (char *)malloc(strlen(hdr1) + 1); strcpy(tt_lines[1], hdr1);
            tt_cnt = 2;
            encode_newicon_lines(norm, w, h, &pal1, opt->dither_mode, "IM1=", &tt_lines, &tt_cnt);
            if (sel) {
                encode_newicon_lines(sel, w, h, &pal2, opt->dither_mode, "IM2=", &tt_lines, &tt_cnt);
            }
        }
    }

    IconBuf out = { NULL, 0, 0 };
    uint8_t wb_type = (uint8_t)opt->icon_wb_type;
    if (wb_type < 1 || wb_type > 5) wb_type = (uint8_t)AIM_WB_TOOL;
    bool has_drawer = (wb_type == AIM_WB_DISK || wb_type == AIM_WB_DRAWER || wb_type == AIM_WB_GARBAGE);

    /* 1. 78-byte Amiga Workbench DiskObject header */
    ibuf_be16(&out, 0xE310U);           /* do_Magic */
    ibuf_be16(&out, 1U);                /* do_Version */
    /* do_Gadget (44 bytes) */
    ibuf_be32(&out, 0U);                /* NextGadget */
    ibuf_be16(&out, 0U);                /* LeftEdge */
    ibuf_be16(&out, 0U);                /* TopEdge */
    ibuf_be16(&out, (uint16_t)w);       /* Width */
    ibuf_be16(&out, (uint16_t)h);       /* Height */
    ibuf_be16(&out, sel ? 0x0006U : 0x0004U); /* GFLG_GADGIMAGE | (GFLG_GADGHIMAGE if sel) */
    ibuf_be16(&out, 0x0003U);           /* GACT_RELVERIFY | GACT_IMMEDIATE */
    ibuf_be16(&out, 0x0001U);           /* GTYP_BOOLGADGET */
    ibuf_be32(&out, 1U);                /* GadgetRender (Image 1 present) */
    ibuf_be32(&out, sel ? 1U : 0U);     /* SelectRender (Image 2 present) */
    ibuf_be32(&out, 0U);                /* GadgetText */
    ibuf_be32(&out, 0U);                /* MutualExclude */
    ibuf_be32(&out, 0U);                /* SpecialInfo */
    ibuf_be16(&out, 0U);                /* GadgetID */
    ibuf_be32(&out, 1U);                /* UserData = OS 2.x/3.x revision 1 */
    /* DiskObject fields (30 bytes) */
    ibuf_u8(&out, wb_type);             /* do_Type */
    ibuf_u8(&out, 0U);                  /* pad */
    ibuf_be32(&out, 0U);                /* do_DefaultTool */
    ibuf_be32(&out, tt_cnt > 0 ? 1U : 0U); /* do_ToolTypes */
    ibuf_be32(&out, 0x80000000U);       /* do_CurrentX = NO_ICON_POSITION */
    ibuf_be32(&out, 0x80000000U);       /* do_CurrentY = NO_ICON_POSITION */
    ibuf_be32(&out, has_drawer ? 1U : 0U); /* do_DrawerData */
    ibuf_be32(&out, 0U);                /* do_ToolWindow */
    ibuf_be32(&out, 4096U);             /* do_StackSize */

    /* 2. Optional 56-byte DrawerData */
    if (has_drawer) {
        uint8_t dd[56];
        memset(dd, 0, sizeof(dd));
        wr_be16(dd + 0, 50);  /* NewWindow.LeftEdge */
        wr_be16(dd + 2, 50);  /* NewWindow.TopEdge */
        wr_be16(dd + 4, 320); /* NewWindow.Width */
        wr_be16(dd + 6, 180); /* NewWindow.Height */
        dd[8] = 0xFF; dd[9] = 0xFF;
        ibuf_put(&out, dd, sizeof(dd));
    }

    /* 3. Classic Planar Image 1 & Image 2 (always included as OS 3.0/3.1 fallback!) */
    bool is_mwb = (style == AIM_ICON_CLASSIC_MWB);
    int32_t pdepth = is_mwb ? 3 : 2;
    encode_planar_image(&out, norm, w, h, pdepth, is_mwb);
    if (sel) {
        encode_planar_image(&out, sel, w, h, pdepth, is_mwb);
    }

    /* 4. Optional ToolTypes (NewIcons IM1=/IM2=) */
    if (tt_cnt > 0) {
        ibuf_be32(&out, (uint32_t)((tt_cnt + 1) * 4));
        for (int32_t i = 0; i < tt_cnt; i++) {
            uint32_t slen = (uint32_t)(strlen(tt_lines[i]) + 1U);
            ibuf_be32(&out, slen);
            ibuf_put(&out, tt_lines[i], slen);
            free(tt_lines[i]);
        }
        free(tt_lines);
        tt_lines = NULL;
    }

    /* 5. Optional DrawerData2 (6 bytes) */
    if (has_drawer) {
        ibuf_zeros(&out, 6);
    }

    /* 6. AmigaOS 3.5+ GlowIcons IFF FORM ICON chunk */
    if (style == AIM_ICON_GLOWICON) {
        IconBuf form = { NULL, 0, 0 };
        ibuf_put(&form, "ICON", 4);
        /* FACE chunk (6 bytes) */
        int32_t max_pbytes = pal1.count * 3;
        if (sel && pal2.count * 3 > max_pbytes) max_pbytes = pal2.count * 3;
        if (max_pbytes < 3) max_pbytes = 3;
        uint8_t face[6];
        face[0] = (uint8_t)(w - 1);
        face[1] = (uint8_t)(h - 1);
        face[2] = 0x01U; /* Frameless modern OS 3.5+ icon */
        face[3] = 0x11U; /* 1:1 square pixels */
        wr_be16(face + 4, (uint16_t)(max_pbytes - 1));
        ibuf_put(&form, "FACE", 4);
        ibuf_be32(&form, 6U);
        ibuf_put(&form, face, 6);

        /* IMAG 1 (Normal) & optional IMAG 2 (Selected) */
        append_glow_imag_chunk(&form, norm, w, h, &pal1, opt->dither_mode);
        if (sel) {
            append_glow_imag_chunk(&form, sel, w, h, &pal2, opt->dither_mode);
        }

        ibuf_put(&out, "FORM", 4);
        ibuf_be32(&out, (uint32_t)form.len);
        ibuf_put(&out, form.data, form.len);
        if (form.len & 1U) ibuf_u8(&out, 0);
        free(form.data);
    }

    free(norm);
    free(sel);

    FILE *fp = fopen(path, "wb");
    if (!fp) { free(out.data); return AIM_ERR_IO; }
    bool ok = (fwrite(out.data, 1, out.len, fp) == out.len);
    if (fclose(fp) != 0) ok = false;
    free(out.data);
    return ok ? AIM_OK : AIM_ERR_IO;
}
