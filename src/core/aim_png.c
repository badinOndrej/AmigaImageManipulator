/*
 * aim_png.c — Compact, Pure-Integer C99 PNG Decoder (with RFC 1950/1951 Inflater).
 *
 * Designed for AmigaOS 3 (68020+, zero FPU opcodes, heap-allocated state with
 * < 512 bytes stack usage) and Linux portability.
 *
 * Supports:
 *   - Color types: Grayscale (0), Truecolor RGB (2), Indexed PLTE (3),
 *     Grayscale+Alpha (4), Truecolor RGBA (6)
 *   - Bit depths: 1, 2, 4, 8, 16
 *   - tRNS transparency chunk (indexed alpha table + Gray/RGB transparent key)
 *   - Non-interlaced and Adam7 interlaced PNGs
 *   - All 5 PNG scanline filters (None, Sub, Up, Average, Paeth)
 *   - All 3 DEFLATE block types (Stored, Fixed Huffman, Dynamic Huffman)
 */

#include "aim_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t png_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static uint16_t png_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

/* ==================== RFC 1951 DEFLATE Inflater ==================== */

typedef struct {
    uint16_t count[16];     /* number of symbols of each bit length 1..15 */
    uint16_t symbol[288];   /* symbols sorted by length then value */
    int32_t  first_code[16];
    int32_t  first_sym[16];
    int32_t  max_len;
} DefHuff;

typedef struct {
    const uint8_t *src;
    size_t         src_len;
    size_t         src_pos;
    uint32_t       bit_buf;
    int32_t        bit_cnt;

    DefHuff        lit_huff;
    DefHuff        dist_huff;
    DefHuff        cl_huff;
    uint8_t        lengths[288 + 32];
} DefState;

static inline uint32_t def_get_bits(DefState *s, int32_t n) {
    while (s->bit_cnt < n) {
        if (s->src_pos >= s->src_len) return 0;
        s->bit_buf |= ((uint32_t)s->src[s->src_pos++]) << s->bit_cnt;
        s->bit_cnt += 8;
    }
    uint32_t val = s->bit_buf & ((1U << n) - 1U);
    s->bit_buf >>= n;
    s->bit_cnt -= n;
    return val;
}

static bool def_build_huff(DefHuff *h, const uint8_t *lens, int32_t num_syms) {
    memset(h, 0, sizeof(*h));
    if (num_syms > 288) return false;
    for (int32_t i = 0; i < num_syms; i++) {
        if (lens[i] > 15) return false;
        h->count[lens[i]]++;
        if (lens[i] > h->max_len) h->max_len = lens[i];
    }
    if (h->count[0] == (uint16_t)num_syms) return true; /* empty table allowed for dist */

    int32_t offs[16];
    int32_t code = 0;
    int32_t sym_off = 0;
    for (int32_t len = 1; len <= 15; len++) {
        code <<= 1;
        h->first_code[len] = code;
        h->first_sym[len]  = sym_off;
        offs[len]          = sym_off;
        code    += h->count[len];
        sym_off += h->count[len];
    }
    for (int32_t i = 0; i < num_syms; i++) {
        uint8_t l = lens[i];
        if (l != 0) {
            h->symbol[offs[l]++] = (uint16_t)i;
        }
    }
    return true;
}

static int32_t def_decode_sym(DefState *s, const DefHuff *h) {
    int32_t code = 0;
    for (int32_t len = 1; len <= h->max_len; len++) {
        if (s->bit_cnt < 1) {
            if (s->src_pos >= s->src_len) return -1;
            s->bit_buf |= ((uint32_t)s->src[s->src_pos++]) << s->bit_cnt;
            s->bit_cnt += 8;
        }
        code = (code << 1) | (int32_t)(s->bit_buf & 1U);
        s->bit_buf >>= 1;
        s->bit_cnt--;
        int32_t cnt = h->count[len];
        if (code - h->first_code[len] < cnt) {
            return (int32_t)h->symbol[h->first_sym[len] + (code - h->first_code[len])];
        }
    }
    return -1;
}

static bool zlib_inflate(const uint8_t *src, size_t src_len,
                         uint8_t *dst, size_t dst_cap, size_t *out_len) {
    if (!src || !dst || src_len < 6) return false;

    /* Validate 2-byte zlib header (RFC 1950) */
    uint8_t cmf = src[0];
    uint8_t flg = src[1];
    if ((cmf & 0x0F) != 8) return false;          /* must be DEFLATE */
    if (((cmf * 256U + flg) % 31U) != 0) return false;
    if (flg & 0x20) return false;                 /* preset dict not allowed in PNG */

    DefState *s = (DefState *)calloc(1, sizeof(DefState));
    if (!s) return false;
    s->src     = src + 2;
    s->src_len = src_len - 2;
    s->src_pos = 0;

    static const uint16_t LEN_BASE[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
        35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static const uint8_t LEN_EXTRA[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
        3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static const uint16_t DIST_BASE[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
        257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static const uint8_t DIST_EXTRA[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
        7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };
    static const uint8_t CL_ORDER[19] = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    };

    size_t out_pos = 0;
    bool bfinal = false;

    while (!bfinal) {
        bfinal = def_get_bits(s, 1) != 0;
        uint32_t btype = def_get_bits(s, 2);

        if (btype == 0) {
            /* Stored (uncompressed) block */
            s->bit_buf = 0;
            s->bit_cnt = 0;
            if (s->src_pos + 4 > s->src_len) { free(s); return false; }
            uint16_t len  = (uint16_t)(s->src[s->src_pos] | ((uint16_t)s->src[s->src_pos + 1] << 8));
            uint16_t nlen = (uint16_t)(s->src[s->src_pos + 2] | ((uint16_t)s->src[s->src_pos + 3] << 8));
            s->src_pos += 4;
            if ((uint16_t)(len ^ nlen) != 0xFFFFU) { free(s); return false; }
            if (s->src_pos + len > s->src_len || out_pos + len > dst_cap) { free(s); return false; }
            memcpy(dst + out_pos, s->src + s->src_pos, len);
            s->src_pos += len;
            out_pos    += len;
        } else if (btype == 1 || btype == 2) {
            if (btype == 1) {
                /* Fixed Huffman tables */
                for (int i = 0;   i <= 143; i++) s->lengths[i] = 8;
                for (int i = 144; i <= 255; i++) s->lengths[i] = 9;
                for (int i = 256; i <= 279; i++) s->lengths[i] = 7;
                for (int i = 280; i <= 287; i++) s->lengths[i] = 8;
                def_build_huff(&s->lit_huff, s->lengths, 288);
                for (int i = 0; i < 32; i++) s->lengths[i] = 5;
                def_build_huff(&s->dist_huff, s->lengths, 32);
            } else {
                /* Dynamic Huffman tables */
                int32_t hlit  = (int32_t)def_get_bits(s, 5) + 257;
                int32_t hdist = (int32_t)def_get_bits(s, 5) + 1;
                int32_t hclen = (int32_t)def_get_bits(s, 4) + 4;
                if (hlit > 286 || hdist > 30 || hclen > 19) { free(s); return false; }

                uint8_t cl_lens[19];
                memset(cl_lens, 0, sizeof(cl_lens));
                for (int32_t i = 0; i < hclen; i++) {
                    cl_lens[CL_ORDER[i]] = (uint8_t)def_get_bits(s, 3);
                }
                if (!def_build_huff(&s->cl_huff, cl_lens, 19)) { free(s); return false; }

                int32_t total = hlit + hdist;
                int32_t idx = 0;
                while (idx < total) {
                    int32_t sym = def_decode_sym(s, &s->cl_huff);
                    if (sym < 0) { free(s); return false; }
                    if (sym < 16) {
                        s->lengths[idx++] = (uint8_t)sym;
                    } else if (sym == 16) {
                        if (idx == 0) { free(s); return false; }
                        int32_t rep = (int32_t)def_get_bits(s, 2) + 3;
                        uint8_t prev = s->lengths[idx - 1];
                        if (idx + rep > total) { free(s); return false; }
                        while (rep--) s->lengths[idx++] = prev;
                    } else if (sym == 17) {
                        int32_t rep = (int32_t)def_get_bits(s, 3) + 3;
                        if (idx + rep > total) { free(s); return false; }
                        while (rep--) s->lengths[idx++] = 0;
                    } else if (sym == 18) {
                        int32_t rep = (int32_t)def_get_bits(s, 7) + 11;
                        if (idx + rep > total) { free(s); return false; }
                        while (rep--) s->lengths[idx++] = 0;
                    } else {
                        free(s); return false;
                    }
                }
                if (!def_build_huff(&s->lit_huff, s->lengths, hlit) ||
                    !def_build_huff(&s->dist_huff, s->lengths + hlit, hdist)) {
                    free(s); return false;
                }
            }

            /* Decode Huffman-coded literals and LZ77 matches */
            for (;;) {
                int32_t sym = def_decode_sym(s, &s->lit_huff);
                if (sym < 0) { free(s); return false; }
                if (sym < 256) {
                    if (out_pos >= dst_cap) { free(s); return false; }
                    dst[out_pos++] = (uint8_t)sym;
                } else if (sym == 256) {
                    break;
                } else {
                    int32_t li = sym - 257;
                    if (li < 0 || li >= 29) { free(s); return false; }
                    size_t length = (size_t)LEN_BASE[li] + (size_t)def_get_bits(s, LEN_EXTRA[li]);
                    int32_t di = def_decode_sym(s, &s->dist_huff);
                    if (di < 0 || di >= 30) { free(s); return false; }
                    size_t dist = (size_t)DIST_BASE[di] + (size_t)def_get_bits(s, DIST_EXTRA[di]);
                    if (dist == 0 || dist > out_pos || out_pos + length > dst_cap) {
                        free(s); return false;
                    }
                    for (size_t k = 0; k < length; k++) {
                        dst[out_pos] = dst[out_pos - dist];
                        out_pos++;
                    }
                }
            }
        } else {
            free(s);
            return false;
        }
    }

    free(s);
    if (out_len) *out_len = out_pos;
    return true;
}

/* ==================== PNG Unfiltering & Pixel Unpacking ==================== */

static inline uint8_t paeth_pred(int32_t a, int32_t b, int32_t c) {
    int32_t p  = a + b - c;
    int32_t pa = p >= a ? (p - a) : (a - p);
    int32_t pb = p >= b ? (p - b) : (b - p);
    int32_t pc = p >= c ? (p - c) : (c - p);
    if (pa <= pb && pa <= pc) return (uint8_t)a;
    if (pb <= pc)             return (uint8_t)b;
    return (uint8_t)c;
}

static bool unfilter_scanlines(uint8_t *raw, int32_t h, size_t stride, size_t bpp) {
    for (int32_t y = 0; y < h; y++) {
        uint8_t *row  = raw + (size_t)y * (stride + 1U);
        uint8_t ftype = row[0];
        uint8_t *cur  = row + 1;
        const uint8_t *prev = (y > 0) ? (raw + (size_t)(y - 1) * (stride + 1U) + 1U) : NULL;

        if (ftype == 0) {
            continue;
        } else if (ftype == 1) {
            for (size_t i = bpp; i < stride; i++) {
                cur[i] = (uint8_t)(cur[i] + cur[i - bpp]);
            }
        } else if (ftype == 2) {
            if (prev) {
                for (size_t i = 0; i < stride; i++) {
                    cur[i] = (uint8_t)(cur[i] + prev[i]);
                }
            }
        } else if (ftype == 3) {
            for (size_t i = 0; i < stride; i++) {
                uint32_t a = (i >= bpp) ? cur[i - bpp] : 0U;
                uint32_t b = prev ? prev[i] : 0U;
                cur[i] = (uint8_t)(cur[i] + ((a + b) >> 1));
            }
        } else if (ftype == 4) {
            for (size_t i = 0; i < stride; i++) {
                int32_t a = (i >= bpp) ? (int32_t)cur[i - bpp] : 0;
                int32_t b = prev ? (int32_t)prev[i] : 0;
                int32_t c = (prev && i >= bpp) ? (int32_t)prev[i - bpp] : 0;
                cur[i] = (uint8_t)(cur[i] + paeth_pred(a, b, c));
            }
        } else {
            return false;
        }
    }
    return true;
}

typedef struct {
    int32_t  w, h;
    uint8_t  depth;
    uint8_t  ctype;
    uint8_t  interlace;
    uint8_t  palette[256][3];
    int32_t  pal_count;
    uint8_t  trns_alpha[256];
    int32_t  trns_count;
    bool     has_trns_key;
    uint16_t trns_r, trns_g, trns_b;
} PngInfo;

static uint8_t scale_subbyte(uint32_t val, uint8_t depth) {
    if (depth == 1) return val ? 255 : 0;
    if (depth == 2) return (uint8_t)(val * 85U);
    if (depth == 4) return (uint8_t)(val * 17U);
    return (uint8_t)val;
}

static uint32_t read_subbyte(const uint8_t *row, int32_t x, uint8_t depth) {
    if (depth == 1) return (row[x >> 3] >> (7 - (x & 7))) & 1U;
    if (depth == 2) return (row[x >> 2] >> (6 - ((x & 3) * 2))) & 3U;
    if (depth == 4) return (row[x >> 1] >> (4 - ((x & 1) * 4))) & 15U;
    return row[x];
}

static void unpack_row(const PngInfo *info, const uint8_t *src,
                       AimPixel *dst, int32_t x0, int32_t xstep, int32_t count) {
    uint8_t d = info->depth;
    uint8_t ct = info->ctype;

    for (int32_t i = 0; i < count; i++) {
        int32_t dx = x0 + i * xstep;
        AimPixel p = aim_rgba(0, 0, 0, 255);

        if (ct == 0) {
            /* Grayscale */
            uint16_t raw_v = (d == 16) ? png_be16(src + (size_t)i * 2U)
                                       : (uint16_t)read_subbyte(src, i, d);
            uint8_t g = (d == 16) ? (uint8_t)(raw_v >> 8) : scale_subbyte(raw_v, d);
            uint8_t a = (info->has_trns_key && raw_v == info->trns_r) ? 0 : 255;
            p = aim_rgba(g, g, g, a);
        } else if (ct == 2) {
            /* Truecolor RGB */
            if (d == 16) {
                uint16_t r16 = png_be16(src + (size_t)i * 6U + 0);
                uint16_t g16 = png_be16(src + (size_t)i * 6U + 2);
                uint16_t b16 = png_be16(src + (size_t)i * 6U + 4);
                uint8_t a = (info->has_trns_key && r16 == info->trns_r &&
                             g16 == info->trns_g && b16 == info->trns_b) ? 0 : 255;
                p = aim_rgba((uint8_t)(r16 >> 8), (uint8_t)(g16 >> 8), (uint8_t)(b16 >> 8), a);
            } else {
                const uint8_t *s = src + (size_t)i * 3U;
                uint8_t a = (info->has_trns_key && s[0] == info->trns_r &&
                             s[1] == info->trns_g && s[2] == info->trns_b) ? 0 : 255;
                p = aim_rgba(s[0], s[1], s[2], a);
            }
        } else if (ct == 3) {
            /* Indexed palette */
            uint32_t idx = read_subbyte(src, i, d);
            if ((int32_t)idx < info->pal_count) {
                uint8_t a = ((int32_t)idx < info->trns_count) ? info->trns_alpha[idx] : 255;
                p = aim_rgba(info->palette[idx][0], info->palette[idx][1], info->palette[idx][2], a);
            }
        } else if (ct == 4) {
            /* Grayscale + Alpha */
            if (d == 16) {
                uint8_t g = src[(size_t)i * 4U + 0];
                uint8_t a = src[(size_t)i * 4U + 2];
                p = aim_rgba(g, g, g, a);
            } else {
                uint8_t g = src[(size_t)i * 2U + 0];
                uint8_t a = src[(size_t)i * 2U + 1];
                p = aim_rgba(g, g, g, a);
            }
        } else if (ct == 6) {
            /* Truecolor RGBA */
            if (d == 16) {
                p = aim_rgba(src[(size_t)i * 8U + 0], src[(size_t)i * 8U + 2],
                             src[(size_t)i * 8U + 4], src[(size_t)i * 8U + 6]);
            } else {
                const uint8_t *s = src + (size_t)i * 4U;
                p = aim_rgba(s[0], s[1], s[2], s[3]);
            }
        }

        dst[dx] = p;
    }
}

static int32_t png_channels(uint8_t ctype) {
    switch (ctype) {
    case 0: return 1;
    case 2: return 3;
    case 3: return 1;
    case 4: return 2;
    case 6: return 4;
    default: return 0;
    }
}

static size_t png_row_bytes(int32_t w, int32_t ch, uint8_t depth) {
    return ((size_t)w * (size_t)ch * (size_t)depth + 7U) / 8U;
}

AimPixel *aim_load_png_pixels(const char *path, int32_t *out_w, int32_t *out_h) {
    if (!path || !out_w || !out_h) return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;

    static const uint8_t SIG[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    uint8_t sig[8];
    if (fread(sig, 1, 8, fp) != 8 || memcmp(sig, SIG, 8) != 0) {
        fclose(fp);
        return NULL;
    }

    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
    long fsz = ftell(fp);
    if (fsz < 33 || fsz > 16 * 1024 * 1024) { fclose(fp); return NULL; }
    fseek(fp, 0, SEEK_SET);

    uint8_t *file_buf = (uint8_t *)malloc((size_t)fsz);
    if (!file_buf) { fclose(fp); return NULL; }
    if (fread(file_buf, 1, (size_t)fsz, fp) != (size_t)fsz) {
        free(file_buf); fclose(fp); return NULL;
    }
    fclose(fp);

    PngInfo *info = (PngInfo *)calloc(1, sizeof(PngInfo));
    if (!info) { free(file_buf); return NULL; }

    /* First pass: parse metadata chunks and measure total IDAT length */
    size_t pos = 8;
    size_t idat_total = 0;
    bool got_ihdr = false;

    while (pos + 12 <= (size_t)fsz) {
        uint32_t clen = png_be32(file_buf + pos);
        const uint8_t *ctype = file_buf + pos + 4;
        if (clen > (size_t)fsz - pos - 12U) break;
        const uint8_t *cdata = file_buf + pos + 8;

        if (memcmp(ctype, "IHDR", 4) == 0 && clen >= 13) {
            info->w         = (int32_t)png_be32(cdata + 0);
            info->h         = (int32_t)png_be32(cdata + 4);
            info->depth     = cdata[8];
            info->ctype     = cdata[9];
            uint8_t comp    = cdata[10];
            uint8_t filt    = cdata[11];
            info->interlace = cdata[12];
            if (info->w <= 0 || info->h <= 0 || info->w > 4096 || info->h > 4096 ||
                comp != 0 || filt != 0 || info->interlace > 1 ||
                png_channels(info->ctype) == 0) {
                free(info); free(file_buf); return NULL;
            }
            bool ok_depth = (info->depth == 8) ||
                            (info->depth == 16 && info->ctype != 3) ||
                            ((info->depth == 1 || info->depth == 2 || info->depth == 4) &&
                             (info->ctype == 0 || info->ctype == 3));
            if (!ok_depth) { free(info); free(file_buf); return NULL; }
            got_ihdr = true;
        } else if (memcmp(ctype, "PLTE", 4) == 0 && clen >= 3 && (clen % 3U) == 0) {
            int32_t cnt = (int32_t)(clen / 3U);
            if (cnt > 256) cnt = 256;
            info->pal_count = cnt;
            for (int32_t i = 0; i < cnt; i++) {
                info->palette[i][0] = cdata[i * 3 + 0];
                info->palette[i][1] = cdata[i * 3 + 1];
                info->palette[i][2] = cdata[i * 3 + 2];
            }
        } else if (memcmp(ctype, "tRNS", 4) == 0) {
            if (info->ctype == 3) {
                int32_t cnt = (int32_t)(clen > 256 ? 256 : clen);
                info->trns_count = cnt;
                memcpy(info->trns_alpha, cdata, (size_t)cnt);
            } else if (info->ctype == 0 && clen >= 2) {
                info->has_trns_key = true;
                info->trns_r = png_be16(cdata);
            } else if (info->ctype == 2 && clen >= 6) {
                info->has_trns_key = true;
                info->trns_r = png_be16(cdata + 0);
                info->trns_g = png_be16(cdata + 2);
                info->trns_b = png_be16(cdata + 4);
            }
        } else if (memcmp(ctype, "IDAT", 4) == 0) {
            idat_total += clen;
        } else if (memcmp(ctype, "IEND", 4) == 0) {
            break;
        }
        pos += 12U + clen;
    }

    if (!got_ihdr || idat_total < 6) {
        free(info); free(file_buf); return NULL;
    }

    /* Gather concatenated IDAT bytes */
    uint8_t *idat = (uint8_t *)malloc(idat_total);
    if (!idat) { free(info); free(file_buf); return NULL; }
    size_t idat_off = 0;
    pos = 8;
    while (pos + 12 <= (size_t)fsz) {
        uint32_t clen = png_be32(file_buf + pos);
        const uint8_t *ctype = file_buf + pos + 4;
        if (clen > (size_t)fsz - pos - 12U) break;
        if (memcmp(ctype, "IDAT", 4) == 0) {
            memcpy(idat + idat_off, file_buf + pos + 8, clen);
            idat_off += clen;
        } else if (memcmp(ctype, "IEND", 4) == 0) {
            break;
        }
        pos += 12U + clen;
    }
    free(file_buf);

    int32_t ch = png_channels(info->ctype);
    size_t bpp = ((size_t)ch * (size_t)info->depth + 7U) / 8U;
    if (bpp < 1) bpp = 1;

    /* Compute exact expected inflated scanline size (non-interlaced or Adam7) */
    static const int32_t A7_X0[7] = { 0, 4, 0, 2, 0, 1, 0 };
    static const int32_t A7_Y0[7] = { 0, 0, 4, 0, 2, 0, 1 };
    static const int32_t A7_XS[7] = { 8, 8, 4, 4, 2, 2, 1 };
    static const int32_t A7_YS[7] = { 8, 8, 8, 4, 4, 2, 2 };

    size_t raw_size = 0;
    if (info->interlace == 0) {
        size_t stride = png_row_bytes(info->w, ch, info->depth);
        raw_size = (size_t)info->h * (stride + 1U);
    } else {
        for (int p = 0; p < 7; p++) {
            int32_t pw = (info->w - A7_X0[p] + A7_XS[p] - 1) / A7_XS[p];
            int32_t ph = (info->h - A7_Y0[p] + A7_YS[p] - 1) / A7_YS[p];
            if (pw > 0 && ph > 0) {
                raw_size += (size_t)ph * (png_row_bytes(pw, ch, info->depth) + 1U);
            }
        }
    }

    uint8_t *raw = (uint8_t *)malloc(raw_size > 0 ? raw_size : 1U);
    if (!raw) { free(idat); free(info); return NULL; }

    size_t inflated = 0;
    bool ok = zlib_inflate(idat, idat_total, raw, raw_size, &inflated);
    free(idat);
    if (!ok || inflated != raw_size) {
        free(raw); free(info); return NULL;
    }

    AimPixel *pix = (AimPixel *)calloc((size_t)info->w * (size_t)info->h, sizeof(AimPixel));
    if (!pix) { free(raw); free(info); return NULL; }

    if (info->interlace == 0) {
        size_t stride = png_row_bytes(info->w, ch, info->depth);
        if (!unfilter_scanlines(raw, info->h, stride, bpp)) {
            free(pix); free(raw); free(info); return NULL;
        }
        for (int32_t y = 0; y < info->h; y++) {
            const uint8_t *srow = raw + (size_t)y * (stride + 1U) + 1U;
            unpack_row(info, srow, pix + (size_t)y * (size_t)info->w, 0, 1, info->w);
        }
    } else {
        size_t off = 0;
        for (int p = 0; p < 7; p++) {
            int32_t pw = (info->w - A7_X0[p] + A7_XS[p] - 1) / A7_XS[p];
            int32_t ph = (info->h - A7_Y0[p] + A7_YS[p] - 1) / A7_YS[p];
            if (pw <= 0 || ph <= 0) continue;
            size_t stride = png_row_bytes(pw, ch, info->depth);
            if (!unfilter_scanlines(raw + off, ph, stride, bpp)) {
                free(pix); free(raw); free(info); return NULL;
            }
            for (int32_t py = 0; py < ph; py++) {
                int32_t dy = A7_Y0[p] + py * A7_YS[p];
                const uint8_t *srow = raw + off + (size_t)py * (stride + 1U) + 1U;
                unpack_row(info, srow, pix + (size_t)dy * (size_t)info->w,
                           A7_X0[p], A7_XS[p], pw);
            }
            off += (size_t)ph * (stride + 1U);
        }
    }

    *out_w = info->w;
    *out_h = info->h;
    free(raw);
    free(info);
    return pix;
}

/* ==================== Native Pure-Integer PNG Encoder ==================== */

static void png_put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v & 0xFF);
}

static uint32_t png_crc32_update(uint32_t crc, const uint8_t *buf, size_t len) {
    static uint32_t tbl[256];
    static bool tbl_init = false;
    if (!tbl_init) {
        for (uint32_t n = 0; n < 256; n++) {
            uint32_t c = n;
            for (int k = 0; k < 8; k++) {
                c = (c & 1U) ? (0xEDB88320U ^ (c >> 1)) : (c >> 1);
            }
            tbl[n] = c;
        }
        tbl_init = true;
    }
    for (size_t i = 0; i < len; i++) {
        crc = tbl[(crc ^ buf[i]) & 0xFFU] ^ (crc >> 8);
    }
    return crc;
}

static bool png_write_chunk(FILE *fp, const char type[4], const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    png_put_be32(hdr, len);
    memcpy(hdr + 4, type, 4);
    if (fwrite(hdr, 1, 8, fp) != 8) return false;
    if (len > 0 && fwrite(data, 1, len, fp) != len) return false;
    uint32_t crc = 0xFFFFFFFFU;
    crc = png_crc32_update(crc, (const uint8_t *)type, 4);
    if (len > 0) crc = png_crc32_update(crc, data, len);
    crc ^= 0xFFFFFFFFU;
    uint8_t cbuf[4];
    png_put_be32(cbuf, crc);
    return fwrite(cbuf, 1, 4, fp) == 4;
}

typedef struct {
    uint8_t *buf;
    size_t   len;
    size_t   cap;
    uint32_t bit_buf;
    int32_t  bit_cnt;
    bool     oom;
} DefWriter;

static void dw_push_byte(DefWriter *w, uint8_t b) {
    if (w->oom) return;
    if (w->len >= w->cap) {
        size_t ncap = w->cap ? (w->cap * 2U) : 4096U;
        uint8_t *nb = (uint8_t *)realloc(w->buf, ncap);
        if (!nb) { w->oom = true; return; }
        w->buf = nb;
        w->cap = ncap;
    }
    w->buf[w->len++] = b;
}

static void dw_put_bits(DefWriter *w, uint32_t bits, int32_t n) {
    w->bit_buf |= (bits << w->bit_cnt);
    w->bit_cnt += n;
    while (w->bit_cnt >= 8) {
        dw_push_byte(w, (uint8_t)(w->bit_buf & 0xFFU));
        w->bit_buf >>= 8;
        w->bit_cnt -= 8;
    }
}

static void dw_put_huff_msb(DefWriter *w, uint32_t code, int32_t n) {
    uint32_t rev = 0;
    for (int32_t i = 0; i < n; i++) {
        rev = (rev << 1) | ((code >> i) & 1U);
    }
    dw_put_bits(w, rev, n);
}

static void dw_emit_litlen(DefWriter *w, uint32_t sym) {
    if (sym <= 143U)      dw_put_huff_msb(w, 0x30U + sym, 8);
    else if (sym <= 255U) dw_put_huff_msb(w, 0x190U + (sym - 144U), 9);
    else if (sym <= 279U) dw_put_huff_msb(w, sym - 256U, 7);
    else                  dw_put_huff_msb(w, 0xC0U + (sym - 280U), 8);
}

static uint8_t *zlib_compress_fixed(const uint8_t *src, size_t src_len, size_t *out_len) {
    static const uint16_t LBASE[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
        35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static const uint8_t LEXT[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
        3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static const uint16_t DBASE[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
        257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static const uint8_t DEXT[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
        7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };

    int32_t *htab = (int32_t *)malloc(4096U * sizeof(int32_t));
    if (!htab) return NULL;
    for (int i = 0; i < 4096; i++) htab[i] = -1;

    DefWriter w;
    memset(&w, 0, sizeof(w));
    w.cap = src_len / 2U + 1024U;
    w.buf = (uint8_t *)malloc(w.cap);
    if (!w.buf) { free(htab); return NULL; }

    /* Zlib 2-byte header (DEFLATE 32K window, fastest level, FCHECK=1) */
    dw_push_byte(&w, 0x78);
    dw_push_byte(&w, 0x01);

    /* Single BFINAL=1, BTYPE=01 (Fixed Huffman) block */
    dw_put_bits(&w, 1U, 1); /* BFINAL */
    dw_put_bits(&w, 1U, 2); /* BTYPE=01 */

    size_t i = 0;
    while (i < src_len && !w.oom) {
        size_t best_len = 0;
        size_t best_dist = 0;
        if (i + 3 <= src_len) {
            uint32_t h = (((uint32_t)src[i] << 10) ^ ((uint32_t)src[i + 1] << 5) ^ (uint32_t)src[i + 2]) & 4095U;
            int32_t prev = htab[h];
            htab[h] = (int32_t)i;
            if (prev >= 0) {
                size_t dist = i - (size_t)prev;
                if (dist >= 1 && dist <= 32768U) {
                    size_t max_l = src_len - i;
                    if (max_l > 258U) max_l = 258U;
                    size_t ml = 0;
                    while (ml < max_l && src[(size_t)prev + ml] == src[i + ml]) ml++;
                    if (ml >= 3U) {
                        best_len = ml;
                        best_dist = dist;
                    }
                }
            }
        }

        if (best_len >= 3U) {
            /* Emit length code */
            int li = 28;
            for (int k = 0; k < 28; k++) {
                if (best_len < LBASE[k + 1]) { li = k; break; }
            }
            dw_emit_litlen(&w, (uint32_t)(257 + li));
            if (LEXT[li] > 0) {
                dw_put_bits(&w, (uint32_t)(best_len - LBASE[li]), LEXT[li]);
            }
            /* Emit distance code */
            int di = 29;
            for (int k = 0; k < 29; k++) {
                if (best_dist < DBASE[k + 1]) { di = k; break; }
            }
            dw_put_huff_msb(&w, (uint32_t)di, 5);
            if (DEXT[di] > 0) {
                dw_put_bits(&w, (uint32_t)(best_dist - DBASE[di]), DEXT[di]);
            }
            i += best_len;
        } else {
            dw_emit_litlen(&w, src[i]);
            i++;
        }
    }

    /* End-of-block symbol 256 */
    dw_emit_litlen(&w, 256U);
    if (w.bit_cnt > 0) {
        dw_push_byte(&w, (uint8_t)(w.bit_buf & 0xFFU));
        w.bit_buf = 0;
        w.bit_cnt = 0;
    }

    /* Adler-32 checksum (big-endian) */
    uint32_t s1 = 1U, s2 = 0U;
    for (size_t k = 0; k < src_len; k++) {
        s1 += src[k];
        if (s1 >= 65521U) s1 -= 65521U;
        s2 += s1;
        if (s2 >= 65521U) s2 -= 65521U;
    }
    uint32_t adler = (s2 << 16) | s1;
    dw_push_byte(&w, (uint8_t)(adler >> 24));
    dw_push_byte(&w, (uint8_t)((adler >> 16) & 0xFFU));
    dw_push_byte(&w, (uint8_t)((adler >> 8) & 0xFFU));
    dw_push_byte(&w, (uint8_t)(adler & 0xFFU));

    free(htab);
    if (w.oom) { free(w.buf); return NULL; }
    *out_len = w.len;
    return w.buf;
}

bool aim_zlib_decompress(const uint8_t *src, size_t src_len,
                         uint8_t *dst, size_t dst_cap, size_t *out_len) {
    return zlib_inflate(src, src_len, dst, dst_cap, out_len);
}

uint8_t *aim_zlib_compress(const uint8_t *src, size_t src_len, int32_t level, size_t *out_len) {
    if (level <= 0) {
        /* Fast level: stored zlib blocks (ultra-fast on 68020!) */
        size_t nblk = (src_len + 65534U) / 65535U;
        if (nblk == 0) nblk = 1;
        size_t cap = 2U + nblk * 5U + src_len + 4U;
        uint8_t *buf = (uint8_t *)malloc(cap);
        if (!buf) return NULL;
        size_t wp = 0;
        buf[wp++] = 0x78; buf[wp++] = 0x01;
        size_t pos = 0;
        do {
            size_t take = src_len - pos;
            if (take > 65535U) take = 65535U;
            bool last = (pos + take >= src_len);
            buf[wp++] = last ? 0x01 : 0x00;
            uint16_t ln = (uint16_t)take;
            uint16_t nl = (uint16_t)(~ln);
            buf[wp++] = (uint8_t)(ln & 0xFF); buf[wp++] = (uint8_t)(ln >> 8);
            buf[wp++] = (uint8_t)(nl & 0xFF); buf[wp++] = (uint8_t)(nl >> 8);
            if (take > 0) { memcpy(buf + wp, src + pos, take); wp += take; }
            pos += take;
        } while (pos < src_len);
        uint32_t s1 = 1U, s2 = 0U;
        for (size_t k = 0; k < src_len; k++) {
            s1 += src[k]; if (s1 >= 65521U) s1 -= 65521U;
            s2 += s1;     if (s2 >= 65521U) s2 -= 65521U;
        }
        uint32_t adler = (s2 << 16) | s1;
        buf[wp++] = (uint8_t)(adler >> 24);
        buf[wp++] = (uint8_t)((adler >> 16) & 0xFFU);
        buf[wp++] = (uint8_t)((adler >> 8) & 0xFFU);
        buf[wp++] = (uint8_t)(adler & 0xFFU);
        *out_len = wp;
        return buf;
    }
    return zlib_compress_fixed(src, src_len, out_len);
}

static void png_apply_filter_row(uint8_t *dst, const uint8_t *cur, const uint8_t *prev,
                                 size_t row_bytes, size_t bpp, int32_t ftype) {
    dst[0] = (uint8_t)ftype;
    uint8_t *out = dst + 1;
    if (ftype == 0) {
        memcpy(out, cur, row_bytes);
    } else if (ftype == 1) {
        for (size_t i = 0; i < row_bytes; i++) {
            uint8_t a = (i >= bpp) ? cur[i - bpp] : 0;
            out[i] = (uint8_t)(cur[i] - a);
        }
    } else if (ftype == 2) {
        for (size_t i = 0; i < row_bytes; i++) {
            uint8_t b = prev ? prev[i] : 0;
            out[i] = (uint8_t)(cur[i] - b);
        }
    } else {
        /* Filter Type 4: Paeth */
        dst[0] = 4;
        for (size_t i = 0; i < row_bytes; i++) {
            int32_t a = (i >= bpp) ? (int32_t)cur[i - bpp] : 0;
            int32_t b = prev ? (int32_t)prev[i] : 0;
            int32_t c = (prev && i >= bpp) ? (int32_t)prev[i - bpp] : 0;
            out[i] = (uint8_t)(cur[i] - paeth_pred(a, b, c));
        }
    }
}

static uint32_t png_filter_score(const uint8_t *row, size_t row_bytes) {
    uint32_t s = 0;
    for (size_t i = 0; i < row_bytes; i++) {
        int8_t v = (int8_t)row[i + 1];
        s += (uint32_t)(v < 0 ? -v : v);
    }
    return s;
}

AimError aim_save_png_ex(const char *path, const AimPixel *pixels,
                         int32_t w, int32_t h, const AimExportOptions *opt) {
    if (!path || !pixels || w <= 0 || h <= 0) return AIM_ERR_INVALID;
    AimExportOptions def;
    if (!opt) { aim_export_options_defaults(&def); opt = &def; }

    int32_t cmode = opt->png_color_mode; /* 0=RGBA, 1=RGB, 2=Gray, 3=Indexed PNG8 */
    int32_t fmode = opt->png_filter;     /* 0=None, 1=Sub, 2=Up, 3=Paeth, 4=Adaptive */
    uint8_t png_ct = (cmode == 0) ? 6 : (cmode == 1 ? 2 : (cmode == 2 ? 0 : 3));
    size_t  bpp    = (cmode == 0) ? 4U : (cmode == 1 ? 3U : 1U);
    size_t row_bytes = (size_t)w * bpp;

    AimPalette pal;
    uint8_t *idx_buf = NULL;
    if (cmode == 3) {
        if (opt->use_custom_palette && opt->palette.count >= 2) {
            pal = opt->palette;
        } else {
            int32_t nc = opt->idx_colors;
            if (nc < 2) nc = 2;
            if (nc > 256) nc = 256;
            aim_palette_init(&pal, nc);
            aim_palette_quantize(pixels, w, h, nc, opt->gif_transparent, &pal);
        }
        idx_buf = (uint8_t *)malloc((size_t)w * (size_t)h);
        if (!idx_buf) return AIM_ERR_NOMEM;
        aim_palette_map_pixels(pixels, w, h, &pal, opt->dither_mode, idx_buf);
    }

    size_t raw_size = (size_t)h * (row_bytes + 1U);
    uint8_t *raw  = (uint8_t *)malloc(raw_size);
    uint8_t *cur  = (uint8_t *)malloc(row_bytes);
    uint8_t *prev = (uint8_t *)calloc(row_bytes, 1);
    uint8_t *cand = (fmode == 4) ? (uint8_t *)malloc(row_bytes + 1U) : NULL;
    if (!raw || !cur || !prev || (fmode == 4 && !cand)) {
        free(idx_buf); free(raw); free(cur); free(prev); free(cand);
        return AIM_ERR_NOMEM;
    }

    for (int32_t y = 0; y < h; y++) {
        const AimPixel *srow = pixels + (size_t)y * (size_t)w;
        if (cmode == 0) {
            memcpy(cur, srow, row_bytes);
        } else if (cmode == 1) {
            for (int32_t x = 0; x < w; x++) {
                cur[x * 3 + 0] = srow[x].r;
                cur[x * 3 + 1] = srow[x].g;
                cur[x * 3 + 2] = srow[x].b;
            }
        } else if (cmode == 2) {
            for (int32_t x = 0; x < w; x++) {
                cur[x] = (uint8_t)((54U * srow[x].r + 183U * srow[x].g + 19U * srow[x].b + 128U) >> 8);
            }
        } else {
            memcpy(cur, idx_buf + (size_t)y * (size_t)w, row_bytes);
        }

        uint8_t *dst = raw + (size_t)y * (row_bytes + 1U);
        const uint8_t *prv = (y > 0) ? prev : NULL;
        if (fmode == 4) {
            static const int32_t ft[4] = { 0, 1, 2, 3 };
            uint32_t best_sc = 0xFFFFFFFFU;
            for (int k = 0; k < 4; k++) {
                png_apply_filter_row(cand, cur, prv, row_bytes, bpp, ft[k]);
                uint32_t sc = png_filter_score(cand, row_bytes);
                if (sc < best_sc) {
                    best_sc = sc;
                    memcpy(dst, cand, row_bytes + 1U);
                }
            }
        } else {
            png_apply_filter_row(dst, cur, prv, row_bytes, bpp, fmode);
        }
        memcpy(prev, cur, row_bytes);
    }

    free(idx_buf); free(cur); free(prev); free(cand);

    size_t zlen = 0;
    uint8_t *zbuf = aim_zlib_compress(raw, raw_size, opt->png_level, &zlen);
    free(raw);
    if (!zbuf) return AIM_ERR_NOMEM;

    FILE *fp = fopen(path, "wb");
    if (!fp) { free(zbuf); return AIM_ERR_IO; }

    static const uint8_t SIG[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    bool ok = (fwrite(SIG, 1, 8, fp) == 8);

    uint8_t ihdr[13];
    png_put_be32(ihdr + 0, (uint32_t)w);
    png_put_be32(ihdr + 4, (uint32_t)h);
    ihdr[8]  = 8;
    ihdr[9]  = png_ct;
    ihdr[10] = 0;
    ihdr[11] = 0;
    ihdr[12] = 0;
    if (ok) ok = png_write_chunk(fp, "IHDR", ihdr, 13);

    if (ok && cmode == 3) {
        uint8_t plte[768];
        for (int32_t i = 0; i < pal.count; i++) {
            plte[i * 3 + 0] = pal.colors[i].r;
            plte[i * 3 + 1] = pal.colors[i].g;
            plte[i * 3 + 2] = pal.colors[i].b;
        }
        ok = png_write_chunk(fp, "PLTE", plte, (uint32_t)(pal.count * 3));
        if (ok && pal.has_transparent) {
            uint8_t trns[256];
            for (int32_t i = 0; i < pal.count; i++) {
                trns[i] = (i == pal.trans_index) ? 0 : 255;
            }
            ok = png_write_chunk(fp, "tRNS", trns, (uint32_t)pal.count);
        }
    }

    if (ok) ok = png_write_chunk(fp, "IDAT", zbuf, (uint32_t)zlen);
    if (ok) ok = png_write_chunk(fp, "IEND", NULL, 0);

    fclose(fp);
    free(zbuf);
    return ok ? AIM_OK : AIM_ERR_IO;
}

AimError aim_save_png_pixels(const char *path, const AimPixel *pixels, int32_t w, int32_t h) {
    AimExportOptions opt;
    aim_export_options_defaults(&opt);
    return aim_save_png_ex(path, pixels, w, h, &opt);
}
