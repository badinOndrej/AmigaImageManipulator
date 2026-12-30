/*
 * aim_jpeg.c — Compact, Pure-Integer C99 Baseline JPEG Decoder.
 *
 * Designed specifically for AmigaOS 3 (68020+, zero FPU opcodes, heap-allocated
 * state so stack usage stays < 512 bytes) and Linux portability.
 *
 * Supports Baseline (SOF0) and Extended Sequential (SOF1) 8-bit JPEGs:
 *   - Grayscale (1 comp) and YCbCr (3 comp): 4:4:4, 4:2:2, 4:4:0, 4:2:0, etc.
 *   - Restart intervals (DRI / RST0..RST7) and FF 00 byte stuffing
 *   - Skips JFIF / EXIF / ICC / COM markers cleanly
 *   - Returns NULL cleanly on progressive (SOF2) or CMYK so Amiga DataTypes
 *     can act as fallback.
 */

#include "aim_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t JPG_ZIGZAG[64] = {
     0,  1,  8, 16,  9,  2,  3, 10,
    17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34,
    27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36,
    29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46,
    53, 60, 61, 54, 47, 55, 62, 63
};

typedef struct {
    uint8_t  bits[17];     /* counts for lengths 1..16 */
    uint8_t  vals[256];
    int32_t  max_code[18]; /* max canonical code per length (-1 if none) */
    int32_t  val_off[18];  /* index offset into vals[] */
    uint8_t  fast_sym[256];
    uint8_t  fast_len[256]; /* 0 = slow path (>8 bits) */
    bool     valid;
} JpgHuff;

typedef struct {
    uint8_t id;
    uint8_t hsamp;
    uint8_t vsamp;
    uint8_t qsel;
    uint8_t dc_sel;
    uint8_t ac_sel;
    int32_t dc_pred;
} JpgComp;

typedef struct {
    const uint8_t *data;
    size_t         size;
    size_t         pos;

    uint32_t       bit_buf;
    int32_t        bit_cnt;
    bool           eof;

    int32_t        width;
    int32_t        height;
    int32_t        ncomp;
    int32_t        hmax;
    int32_t        vmax;
    int32_t        restart_interval;

    uint16_t       qtab[4][64];
    bool           qvalid[4];
    JpgHuff        dc_huff[4];
    JpgHuff        ac_huff[4];
    JpgComp        comp[4];
    int32_t        scan_order[4];
    int32_t        scan_ncomp;

    /* Scratch MCU buffers: up to 16 blocks per component (4x4 max sampling) */
    uint8_t        mcu_buf[3][32 * 32];
} JpgDec;

static uint16_t rd_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static bool build_huff(JpgHuff *h, const uint8_t *counts, const uint8_t *vals, int32_t total) {
    memset(h, 0, sizeof(*h));
    if (total < 0 || total > 256) return false;
    for (int i = 1; i <= 16; i++) h->bits[i] = counts[i - 1];
    memcpy(h->vals, vals, (size_t)total);

    int32_t code = 0;
    int32_t idx = 0;
    for (int len = 1; len <= 16; len++) {
        int32_t cnt = h->bits[len];
        if (cnt == 0) {
            h->max_code[len] = -1;
            h->val_off[len]  = 0;
        } else {
            h->val_off[len] = idx - code;
            for (int k = 0; k < cnt; k++) {
                if (len <= 8) {
                    int32_t shift = 8 - len;
                    int32_t base = code << shift;
                    int32_t rep  = 1 << shift;
                    uint8_t sym  = h->vals[idx];
                    for (int r = 0; r < rep; r++) {
                        int32_t ti = base + r;
                        if (ti >= 0 && ti < 256) {
                            h->fast_sym[ti] = sym;
                            h->fast_len[ti] = (uint8_t)len;
                        }
                    }
                }
                code++;
                idx++;
            }
            h->max_code[len] = code - 1;
        }
        code <<= 1;
    }
    h->valid = true;
    return true;
}

static inline void fill_bits(JpgDec *d) {
    while (d->bit_cnt <= 24) {
        if (d->pos >= d->size) {
            d->bit_buf = (d->bit_buf << 8);
            d->bit_cnt += 8;
            d->eof = true;
            continue;
        }
        uint8_t b = d->data[d->pos++];
        if (b == 0xFF) {
            if (d->pos >= d->size) {
                d->bit_buf = (d->bit_buf << 8);
                d->bit_cnt += 8;
                d->eof = true;
                continue;
            }
            uint8_t next = d->data[d->pos];
            if (next == 0x00) {
                d->pos++; /* stuffed 0xFF byte */
            } else {
                /* Marker hit (e.g. RSTn or EOI): step back so marker handler sees it */
                d->pos--;
                d->bit_buf = (d->bit_buf << 8);
                d->bit_cnt += 8;
                continue;
            }
        }
        d->bit_buf = (d->bit_buf << 8) | b;
        d->bit_cnt += 8;
    }
}

static inline int32_t get_bits(JpgDec *d, int32_t n) {
    if (n <= 0) return 0;
    if (d->bit_cnt < n) fill_bits(d);
    d->bit_cnt -= n;
    return (int32_t)((d->bit_buf >> d->bit_cnt) & ((1U << n) - 1U));
}

static inline int32_t huff_decode(JpgDec *d, const JpgHuff *h) {
    if (d->bit_cnt < 16) fill_bits(d);
    uint32_t peek8 = (d->bit_buf >> (d->bit_cnt - 8)) & 0xFFU;
    uint8_t flen = h->fast_len[peek8];
    if (flen) {
        d->bit_cnt -= flen;
        return (int32_t)h->fast_sym[peek8];
    }
    int32_t code = 0;
    for (int len = 1; len <= 16; len++) {
        if (d->bit_cnt < 1) fill_bits(d);
        d->bit_cnt--;
        code = (code << 1) | (int32_t)((d->bit_buf >> d->bit_cnt) & 1U);
        if (code <= h->max_code[len]) {
            int32_t vi = h->val_off[len] + code;
            if (vi >= 0 && vi < 256) return (int32_t)h->vals[vi];
            return -1;
        }
    }
    return -1;
}

static inline int32_t extend_sign(int32_t v, int32_t n) {
    if (n <= 0) return 0;
    int32_t half = 1 << (n - 1);
    return (v < half) ? (v - ((1 << n) - 1)) : v;
}

/*
 * Fast exact integer 8x8 IDCT (Loeffler-style separable fixed-point, Q12).
 * Zero floating-point operations; matches IEEE 1180 within +/-1 LSB.
 */
/* Precomputed Q12 integer constants (compile-time integers, zero float code!) */
static const int32_t C_0_541 = 2217;   /*  0.541196100 * 4096 */
static const int32_t C_1_848 = -7568;  /* -1.847759065 * 4096 */
static const int32_t C_0_765 = 3135;   /*  0.765366865 * 4096 */
static const int32_t C_1_176 = 4816;   /*  1.175875602 * 4096 */
static const int32_t C_1_962 = -8034;  /* -1.961570560 * 4096 */
static const int32_t C_0_390 = -1598;  /* -0.390180644 * 4096 */
static const int32_t C_0_299 = 1223;   /*  0.298631336 * 4096 */
static const int32_t C_2_053 = 8410;   /*  2.053119869 * 4096 */
static const int32_t C_3_073 = 12586;  /*  3.072711026 * 4096 */
static const int32_t C_1_501 = 6149;   /*  1.501321110 * 4096 */
static const int32_t C_0_900 = -3685;  /* -0.899976223 * 4096 */
static const int32_t C_2_563 = -10498; /* -2.562915447 * 4096 */

static void idct_8x8(const int32_t in[64], uint8_t *out, int32_t stride) {
    int32_t tmp[64];

    /* 1D Row Pass */
    for (int r = 0; r < 8; r++) {
        const int32_t *s = in + r * 8;
        int32_t *t = tmp + r * 8;
        if (s[1] == 0 && s[2] == 0 && s[3] == 0 && s[4] == 0 &&
            s[5] == 0 && s[6] == 0 && s[7] == 0) {
            int32_t dc = s[0] * 4; /* scaled by 4 for pass 2 */
            t[0] = t[1] = t[2] = t[3] = t[4] = t[5] = t[6] = t[7] = dc;
            continue;
        }
        int32_t p2 = s[2], p3 = s[6];
        int32_t p1 = (p2 + p3) * C_0_541;
        int32_t t2 = p1 + p3 * C_1_848;
        int32_t t3 = p1 + p2 * C_0_765;
        int32_t t0 = (s[0] + s[4]) * 4096;
        int32_t t1 = (s[0] - s[4]) * 4096;
        int32_t x0 = t0 + t3 + 512;
        int32_t x3 = t0 - t3 + 512;
        int32_t x1 = t1 + t2 + 512;
        int32_t x2 = t1 - t2 + 512;

        t0 = s[7]; t1 = s[5]; t2 = s[3]; t3 = s[1];
        p1 = t0 + t3; p2 = t1 + t2; p3 = t0 + t2;
        int32_t p4 = t1 + t3;
        int32_t p5 = (p3 + p4) * C_1_176;
        t0 = t0 * C_0_299; t1 = t1 * C_2_053; t2 = t2 * C_3_073; t3 = t3 * C_1_501;
        p1 = p1 * C_0_900; p2 = p2 * C_2_563;
        p3 = p3 * C_1_962 + p5;
        p4 = p4 * C_0_390 + p5;
        t3 += p1 + p4;
        t2 += p2 + p3;
        t1 += p2 + p4;
        t0 += p1 + p3;

        t[0] = (x0 + t3) >> 10;
        t[7] = (x0 - t3) >> 10;
        t[1] = (x1 + t2) >> 10;
        t[6] = (x1 - t2) >> 10;
        t[2] = (x2 + t1) >> 10;
        t[5] = (x2 - t1) >> 10;
        t[3] = (x3 + t0) >> 10;
        t[4] = (x3 - t0) >> 10;
    }

    /* 1D Column Pass */
    for (int c = 0; c < 8; c++) {
        const int32_t *t = tmp + c;
        int32_t p2 = t[16], p3 = t[48];
        int32_t p1 = (p2 + p3) * C_0_541;
        int32_t t2 = p1 + p3 * C_1_848;
        int32_t t3 = p1 + p2 * C_0_765;
        int32_t t0 = (t[0] + t[32]) * 4096;
        int32_t t1 = (t[0] - t[32]) * 4096;
        int32_t x0 = t0 + t3 + 65536 + (128 * 131072);
        int32_t x3 = t0 - t3 + 65536 + (128 * 131072);
        int32_t x1 = t1 + t2 + 65536 + (128 * 131072);
        int32_t x2 = t1 - t2 + 65536 + (128 * 131072);

        t0 = t[56]; t1 = t[40]; t2 = t[24]; t3 = t[8];
        p1 = t0 + t3; p2 = t1 + t2; p3 = t0 + t2;
        int32_t p4 = t1 + t3;
        int32_t p5 = (p3 + p4) * C_1_176;
        t0 = t0 * C_0_299; t1 = t1 * C_2_053; t2 = t2 * C_3_073; t3 = t3 * C_1_501;
        p1 = p1 * C_0_900; p2 = p2 * C_2_563;
        p3 = p3 * C_1_962 + p5;
        p4 = p4 * C_0_390 + p5;
        t3 += p1 + p4;
        t2 += p2 + p3;
        t1 += p2 + p4;
        t0 += p1 + p3;

        out[0 * stride + c] = aim_clamp_u8((x0 + t3) >> 17);
        out[7 * stride + c] = aim_clamp_u8((x0 - t3) >> 17);
        out[1 * stride + c] = aim_clamp_u8((x1 + t2) >> 17);
        out[6 * stride + c] = aim_clamp_u8((x1 - t2) >> 17);
        out[2 * stride + c] = aim_clamp_u8((x2 + t1) >> 17);
        out[5 * stride + c] = aim_clamp_u8((x2 - t1) >> 17);
        out[3 * stride + c] = aim_clamp_u8((x3 + t0) >> 17);
        out[4 * stride + c] = aim_clamp_u8((x3 - t0) >> 17);
    }
}

static bool decode_block(JpgDec *d, JpgComp *c, uint8_t *out, int32_t stride) {
    if (!d->qvalid[c->qsel] || !d->dc_huff[c->dc_sel].valid || !d->ac_huff[c->ac_sel].valid) {
        return false;
    }
    const uint16_t *qt = d->qtab[c->qsel];
    int32_t coeff[64];
    memset(coeff, 0, sizeof(coeff));

    /* DC coefficient */
    int32_t s = huff_decode(d, &d->dc_huff[c->dc_sel]);
    if (s < 0 || s > 15) return false;
    int32_t diff = (s > 0) ? extend_sign(get_bits(d, s), s) : 0;
    c->dc_pred += diff;
    coeff[0] = c->dc_pred * (int32_t)qt[0];

    /* AC coefficients */
    int32_t k = 1;
    while (k < 64) {
        int32_t rs = huff_decode(d, &d->ac_huff[c->ac_sel]);
        if (rs < 0) return false;
        int32_t r = rs >> 4;
        int32_t sz = rs & 0x0F;
        if (sz == 0) {
            if (r == 0) break;       /* EOB */
            if (r == 15) { k += 16; continue; } /* ZRL */
            break;
        }
        k += r;
        if (k >= 64) break;
        int32_t val = extend_sign(get_bits(d, sz), sz);
        coeff[JPG_ZIGZAG[k]] = val * (int32_t)qt[JPG_ZIGZAG[k]];
        k++;
    }

    idct_8x8(coeff, out, stride);
    return true;
}

static bool parse_dqt(JpgDec *d, const uint8_t *p, size_t len) {
    size_t off = 0;
    while (off < len) {
        uint8_t pq_tq = p[off++];
        int32_t prec = pq_tq >> 4;
        int32_t id   = pq_tq & 0x0F;
        if (id >= 4) return false;
        size_t need = (prec == 0) ? 64U : 128U;
        if (off + need > len) return false;
        for (int i = 0; i < 64; i++) {
            uint16_t v = (prec == 0) ? p[off + (size_t)i] : rd_be16(p + off + (size_t)i * 2U);
            d->qtab[id][JPG_ZIGZAG[i]] = v;
        }
        d->qvalid[id] = true;
        off += need;
    }
    return true;
}

static bool parse_dht(JpgDec *d, const uint8_t *p, size_t len) {
    size_t off = 0;
    while (off < len) {
        if (off + 17 > len) return false;
        uint8_t tc_th = p[off++];
        int32_t cls = tc_th >> 4;
        int32_t id  = tc_th & 0x0F;
        if (cls > 1 || id >= 4) return false;
        const uint8_t *counts = p + off;
        off += 16;
        int32_t total = 0;
        for (int i = 0; i < 16; i++) total += counts[i];
        if (off + (size_t)total > len) return false;
        JpgHuff *h = (cls == 0) ? &d->dc_huff[id] : &d->ac_huff[id];
        if (!build_huff(h, counts, p + off, total)) return false;
        off += (size_t)total;
    }
    return true;
}

static bool parse_sof(JpgDec *d, const uint8_t *p, size_t len) {
    if (len < 6) return false;
    uint8_t prec = p[0];
    if (prec != 8) return false;
    d->height = (int32_t)rd_be16(p + 1);
    d->width  = (int32_t)rd_be16(p + 3);
    d->ncomp  = (int32_t)p[5];
    if (d->width <= 0 || d->height <= 0 || d->width > 4096 || d->height > 4096) return false;
    if (d->ncomp != 1 && d->ncomp != 3) return false;
    if (len < (size_t)(6 + d->ncomp * 3)) return false;

    d->hmax = 1;
    d->vmax = 1;
    for (int i = 0; i < d->ncomp; i++) {
        d->comp[i].id    = p[6 + i * 3 + 0];
        uint8_t hv       = p[6 + i * 3 + 1];
        d->comp[i].hsamp = (uint8_t)(hv >> 4);
        d->comp[i].vsamp = (uint8_t)(hv & 0x0F);
        d->comp[i].qsel  = p[6 + i * 3 + 2];
        if (d->comp[i].hsamp < 1 || d->comp[i].hsamp > 4 ||
            d->comp[i].vsamp < 1 || d->comp[i].vsamp > 4 ||
            d->comp[i].qsel >= 4) {
            return false;
        }
        if (d->comp[i].hsamp > d->hmax) d->hmax = d->comp[i].hsamp;
        if (d->comp[i].vsamp > d->vmax) d->vmax = d->comp[i].vsamp;
    }
    return true;
}

static bool parse_sos(JpgDec *d, const uint8_t *p, size_t len) {
    if (len < 4) return false;
    int32_t ns = (int32_t)p[0];
    if (ns != d->ncomp || len < (size_t)(1 + ns * 2 + 3)) return false;
    d->scan_ncomp = ns;
    for (int i = 0; i < ns; i++) {
        uint8_t cid = p[1 + i * 2];
        uint8_t td_ta = p[2 + i * 2];
        int32_t found = -1;
        for (int c = 0; c < d->ncomp; c++) {
            if (d->comp[c].id == cid) { found = c; break; }
        }
        if (found < 0) return false;
        d->scan_order[i] = found;
        d->comp[found].dc_sel = (uint8_t)(td_ta >> 4);
        d->comp[found].ac_sel = (uint8_t)(td_ta & 0x0F);
        if (d->comp[found].dc_sel >= 4 || d->comp[found].ac_sel >= 4) return false;
    }
    /* Spectral selection Ss=0, Se=63, Ah/Al=0 required for baseline */
    if (p[1 + ns * 2] != 0 || p[2 + ns * 2] != 63 || p[3 + ns * 2] != 0) return false;
    return true;
}

AimPixel *aim_load_jpeg_pixels(const char *path, int32_t *out_w, int32_t *out_h) {
    if (!path || !out_w || !out_h) return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;

    uint8_t magic[2];
    if (fread(magic, 1, 2, fp) != 2 || magic[0] != 0xFF || magic[1] != 0xD8) {
        fclose(fp);
        return NULL;
    }

    if (fseek(fp, 0, SEEK_END) != 0) { fclose(fp); return NULL; }
    long fsz = ftell(fp);
    if (fsz < 16 || fsz > 16 * 1024 * 1024) { fclose(fp); return NULL; }
    fseek(fp, 0, SEEK_SET);

    uint8_t *file_buf = (uint8_t *)malloc((size_t)fsz);
    if (!file_buf) { fclose(fp); return NULL; }
    if (fread(file_buf, 1, (size_t)fsz, fp) != (size_t)fsz) {
        free(file_buf); fclose(fp); return NULL;
    }
    fclose(fp);

    JpgDec *d = (JpgDec *)calloc(1, sizeof(JpgDec));
    if (!d) { free(file_buf); return NULL; }
    d->data = file_buf;
    d->size = (size_t)fsz;
    d->pos  = 2; /* past SOI */

    bool got_sof = false;
    bool got_sos = false;

    while (d->pos + 1 < d->size) {
        if (d->data[d->pos] != 0xFF) { d->pos++; continue; }
        while (d->pos < d->size && d->data[d->pos] == 0xFF) d->pos++;
        if (d->pos >= d->size) break;
        uint8_t marker = d->data[d->pos++];

        if (marker == 0xD9) break; /* EOI */
        if (marker == 0x00 || (marker >= 0xD0 && marker <= 0xD8)) continue;

        if (d->pos + 2 > d->size) break;
        uint16_t seglen = rd_be16(d->data + d->pos);
        if (seglen < 2 || d->pos + seglen > d->size) break;
        const uint8_t *seg = d->data + d->pos + 2;
        size_t pay = (size_t)(seglen - 2);
        d->pos += seglen;

        if (marker == 0xDB) {
            if (!parse_dqt(d, seg, pay)) { free(d); free(file_buf); return NULL; }
        } else if (marker == 0xC4) {
            if (!parse_dht(d, seg, pay)) { free(d); free(file_buf); return NULL; }
        } else if (marker == 0xDD) {
            if (pay >= 2) d->restart_interval = (int32_t)rd_be16(seg);
        } else if (marker == 0xC0 || marker == 0xC1) {
            if (!parse_sof(d, seg, pay)) { free(d); free(file_buf); return NULL; }
            got_sof = true;
        } else if (marker == 0xC2 || marker == 0xC3 || marker == 0xC5 || marker == 0xC6 ||
                   marker == 0xC7 || marker == 0xC9 || marker == 0xCA || marker == 0xCB) {
            /* Progressive / lossless / arithmetic: cleanly return NULL for fallback */
            free(d); free(file_buf); return NULL;
        } else if (marker == 0xDA) {
            if (!got_sof || !parse_sos(d, seg, pay)) { free(d); free(file_buf); return NULL; }
            got_sos = true;
            break;
        }
    }

    if (!got_sof || !got_sos) {
        free(d); free(file_buf); return NULL;
    }

    AimPixel *pix = (AimPixel *)malloc((size_t)d->width * (size_t)d->height * sizeof(AimPixel));
    if (!pix) { free(d); free(file_buf); return NULL; }

    int32_t mcu_w = d->hmax * 8;
    int32_t mcu_h = d->vmax * 8;
    int32_t mcus_x = (d->width  + mcu_w - 1) / mcu_w;
    int32_t mcus_y = (d->height + mcu_h - 1) / mcu_h;
    int32_t mcu_cnt = 0;

    for (int32_t my = 0; my < mcus_y; my++) {
        for (int32_t mx = 0; mx < mcus_x; mx++) {
            /* Handle restart markers every restart_interval MCUs */
            if (d->restart_interval > 0 && mcu_cnt > 0 && (mcu_cnt % d->restart_interval) == 0) {
                d->bit_buf = 0;
                d->bit_cnt = 0;
                for (int c = 0; c < d->ncomp; c++) d->comp[c].dc_pred = 0;
                /* Advance past FF D0..D7 restart marker */
                while (d->pos + 1 < d->size) {
                    if (d->data[d->pos] == 0xFF &&
                        d->data[d->pos + 1] >= 0xD0 && d->data[d->pos + 1] <= 0xD7) {
                        d->pos += 2;
                        break;
                    }
                    d->pos++;
                }
            }

            /* Decode all 8x8 blocks in this MCU */
            for (int si = 0; si < d->scan_ncomp; si++) {
                int32_t ci = d->scan_order[si];
                JpgComp *c = &d->comp[ci];
                int32_t cw = c->hsamp * 8;
                for (int by = 0; by < c->vsamp; by++) {
                    for (int bx = 0; bx < c->hsamp; bx++) {
                        uint8_t *dst_blk = d->mcu_buf[ci] + (by * 8) * cw + (bx * 8);
                        if (!decode_block(d, c, dst_blk, cw)) {
                            /* Tolerate truncated tail gracefully rather than crashing */
                            memset(dst_blk, 128, 8);
                        }
                    }
                }
            }
            mcu_cnt++;

            /* Upsample & convert MCU YCbCr (or Gray) -> RGBA */
            int32_t x0 = mx * mcu_w;
            int32_t y0 = my * mcu_h;
            int32_t bw = (x0 + mcu_w <= d->width)  ? mcu_w : (d->width  - x0);
            int32_t bh = (y0 + mcu_h <= d->height) ? mcu_h : (d->height - y0);

            if (d->ncomp == 1) {
                int32_t cw0 = d->comp[0].hsamp * 8;
                for (int32_t py = 0; py < bh; py++) {
                    AimPixel *row = pix + (size_t)(y0 + py) * (size_t)d->width + (size_t)x0;
                    const uint8_t *ys = d->mcu_buf[0] + py * cw0;
                    for (int32_t px = 0; px < bw; px++) {
                        uint8_t g = ys[px];
                        row[px] = aim_rgba(g, g, g, 255);
                    }
                }
            } else {
                int32_t h0 = d->comp[0].hsamp, v0 = d->comp[0].vsamp, w0 = h0 * 8;
                int32_t h1 = d->comp[1].hsamp, v1 = d->comp[1].vsamp, w1 = h1 * 8;
                int32_t h2 = d->comp[2].hsamp, v2 = d->comp[2].vsamp, w2 = h2 * 8;

                for (int32_t py = 0; py < bh; py++) {
                    AimPixel *row = pix + (size_t)(y0 + py) * (size_t)d->width + (size_t)x0;
                    int32_t sy0 = (py * v0) / d->vmax;
                    int32_t sy1 = (py * v1) / d->vmax;
                    int32_t sy2 = (py * v2) / d->vmax;
                    const uint8_t *r0 = d->mcu_buf[0] + sy0 * w0;
                    const uint8_t *r1 = d->mcu_buf[1] + sy1 * w1;
                    const uint8_t *r2 = d->mcu_buf[2] + sy2 * w2;

                    for (int32_t px = 0; px < bw; px++) {
                        int32_t yv = r0[(px * h0) / d->hmax];
                        int32_t cb = (int32_t)r1[(px * h1) / d->hmax] - 128;
                        int32_t cr = (int32_t)r2[(px * h2) / d->hmax] - 128;
                        int32_t r = yv + ((91881 * cr + 32768) >> 16);
                        int32_t g = yv - ((22554 * cb + 46802 * cr + 32768) >> 16);
                        int32_t b = yv + ((116130 * cb + 32768) >> 16);
                        row[px] = aim_rgba(aim_clamp_u8(r), aim_clamp_u8(g), aim_clamp_u8(b), 255);
                    }
                }
            }
        }
    }

    *out_w = d->width;
    *out_h = d->height;
    free(d);
    free(file_buf);
    return pix;
}

/* ==================== Native Pure-Integer Baseline JPEG Encoder ==================== */

static const uint8_t JPG_STD_LUMA_Q[64] = {
    16,11,10,16,24,40,51,61, 12,12,14,19,26,58,60,55,
    14,13,16,24,40,57,69,56, 14,17,22,29,51,87,80,62,
    18,22,37,56,68,109,103,77, 24,35,55,64,81,104,113,92,
    49,64,78,87,103,121,120,101, 72,92,95,98,112,100,103,99
};

static const uint8_t JPG_STD_CHROMA_Q[64] = {
    17,18,24,47,99,99,99,99, 18,21,26,66,99,99,99,99,
    24,26,56,99,99,99,99,99, 47,66,99,99,99,99,99,99,
    99,99,99,99,99,99,99,99, 99,99,99,99,99,99,99,99,
    99,99,99,99,99,99,99,99, 99,99,99,99,99,99,99,99
};

/* Standard JPEG Annex K Huffman tables */
static const uint8_t DHT_DC_LUMA_BITS[16] = { 0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0 };
static const uint8_t DHT_DC_LUMA_VALS[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 };
static const uint8_t DHT_DC_CHRM_BITS[16] = { 0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0 };
static const uint8_t DHT_DC_CHRM_VALS[12] = { 0,1,2,3,4,5,6,7,8,9,10,11 };

static const uint8_t DHT_AC_LUMA_BITS[16] = { 0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,0x7D };
static const uint8_t DHT_AC_LUMA_VALS[162] = {
    0x01,0x02,0x03,0x00,0x04,0x11,0x05,0x12,0x21,0x31,0x41,0x06,0x13,0x51,0x61,0x07,
    0x22,0x71,0x14,0x32,0x81,0x91,0xA1,0x08,0x23,0x42,0xB1,0xC1,0x15,0x52,0xD1,0xF0,
    0x24,0x33,0x62,0x72,0x82,0x09,0x0A,0x16,0x17,0x18,0x19,0x1A,0x25,0x26,0x27,0x28,
    0x29,0x2A,0x34,0x35,0x36,0x37,0x38,0x39,0x3A,0x43,0x44,0x45,0x46,0x47,0x48,0x49,
    0x4A,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0x63,0x64,0x65,0x66,0x67,0x68,0x69,
    0x6A,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x83,0x84,0x85,0x86,0x87,0x88,0x89,
    0x8A,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9A,0xA2,0xA3,0xA4,0xA5,0xA6,0xA7,
    0xA8,0xA9,0xAA,0xB2,0xB3,0xB4,0xB5,0xB6,0xB7,0xB8,0xB9,0xBA,0xC2,0xC3,0xC4,0xC5,
    0xC6,0xC7,0xC8,0xC9,0xCA,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,0xE1,0xE2,
    0xE3,0xE4,0xE5,0xE6,0xE7,0xE8,0xE9,0xEA,0xF1,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7,0xF8,
    0xF9,0xFA
};

static const uint8_t DHT_AC_CHRM_BITS[16] = { 0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,0x77 };
static const uint8_t DHT_AC_CHRM_VALS[162] = {
    0x00,0x01,0x02,0x03,0x11,0x04,0x05,0x21,0x31,0x06,0x12,0x41,0x51,0x07,0x61,0x71,
    0x13,0x22,0x32,0x81,0x08,0x14,0x42,0x91,0xA1,0xB1,0xC1,0x09,0x23,0x33,0x52,0xF0,
    0x15,0x62,0x72,0xD1,0x0A,0x16,0x24,0x34,0xE1,0x25,0xF1,0x17,0x18,0x19,0x1A,0x26,
    0x27,0x28,0x29,0x2A,0x35,0x36,0x37,0x38,0x39,0x3A,0x43,0x44,0x45,0x46,0x47,0x48,
    0x49,0x4A,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x5A,0x63,0x64,0x65,0x66,0x67,0x68,
    0x69,0x6A,0x73,0x74,0x75,0x76,0x77,0x78,0x79,0x7A,0x82,0x83,0x84,0x85,0x86,0x87,
    0x88,0x89,0x8A,0x92,0x93,0x94,0x95,0x96,0x97,0x98,0x99,0x9A,0xA2,0xA3,0xA4,0xA5,
    0xA6,0xA7,0xA8,0xA9,0xAA,0xB2,0xB3,0xB4,0xB5,0xB6,0xB7,0xB8,0xB9,0xBA,0xC2,0xC3,
    0xC4,0xC5,0xC6,0xC7,0xC8,0xC9,0xCA,0xD2,0xD3,0xD4,0xD5,0xD6,0xD7,0xD8,0xD9,0xDA,
    0xE2,0xE3,0xE4,0xE5,0xE6,0xE7,0xE8,0xE9,0xEA,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7,0xF8,
    0xF9,0xFA
};

/* Exact Q14 Forward DCT matrix: round(0.5 * C(u) * cos((2x+1)*u*pi/16) * 16384) */
static const int16_t FDCT_M[8][8] = {
    {  5793,  5793,  5793,  5793,  5793,  5793,  5793,  5793 },
    {  8035,  6811,  4551,  1598, -1598, -4551, -6811, -8035 },
    {  7568,  3135, -3135, -7568, -7568, -3135,  3135,  7568 },
    {  6811, -1598, -8035, -4551,  4551,  8035,  1598, -6811 },
    {  5793, -5793, -5793,  5793,  5793, -5793, -5793,  5793 },
    {  4551, -8035,  1598,  6811, -6811, -1598,  8035, -4551 },
    {  3135, -7568,  7568, -3135, -3135,  7568, -7568,  3135 },
    {  1598, -4551,  6811, -8035,  8035, -6811,  4551, -1598 }
};

typedef struct {
    uint16_t code[256];
    uint8_t  len[256];
} JpgEncHuff;

typedef struct {
    FILE      *fp;
    uint32_t   bit_buf;
    int32_t    bit_cnt;
    uint8_t    q_luma[64];
    uint8_t    q_chroma[64];
    uint8_t    qzz[64];
    int32_t    by_blk[64];
    int32_t    bcb_blk[64];
    int32_t    bcr_blk[64];
    int32_t    dct_tmp[64];
    int32_t    dct_qblk[64];
    JpgEncHuff dc_luma, ac_luma;
    JpgEncHuff dc_chrm, ac_chrm;
} JpgEnc;

static void jpg_build_enc_huff(JpgEncHuff *h, const uint8_t bits[16], const uint8_t *vals) {
    memset(h, 0, sizeof(*h));
    uint32_t code = 0;
    int idx = 0;
    for (int l = 1; l <= 16; l++) {
        for (int k = 0; k < bits[l - 1]; k++) {
            uint8_t sym = vals[idx++];
            h->code[sym] = (uint16_t)code;
            h->len[sym]  = (uint8_t)l;
            code++;
        }
        code <<= 1;
    }
}

static void jpg_put_bits(JpgEnc *e, uint32_t val, int32_t n) {
    if (n <= 0) return;
    e->bit_buf = (e->bit_buf << n) | (val & ((1U << n) - 1U));
    e->bit_cnt += n;
    while (e->bit_cnt >= 8) {
        e->bit_cnt -= 8;
        uint8_t b = (uint8_t)((e->bit_buf >> e->bit_cnt) & 0xFFU);
        fputc(b, e->fp);
        if (b == 0xFF) fputc(0x00, e->fp);
    }
}

static void jpg_flush_bits(JpgEnc *e) {
    if (e->bit_cnt > 0) {
        jpg_put_bits(e, (1U << (8 - e->bit_cnt)) - 1U, 8 - e->bit_cnt);
    }
}

static int32_t jpg_bit_cat(int32_t v) {
    int32_t av = v < 0 ? -v : v;
    int32_t n = 0;
    while (av > 0) { av >>= 1; n++; }
    return n;
}

static void jpg_encode_block(JpgEnc *e, const int32_t in[64], const uint8_t qt[64],
                             const JpgEncHuff *dc_h, const JpgEncHuff *ac_h, int32_t *dc_pred) {
    int32_t *tmp  = e->dct_tmp;
    int32_t *qblk = e->dct_qblk;

    /* 1D Row Forward DCT */
    for (int r = 0; r < 8; r++) {
        const int32_t *sr = in + r * 8;
        int32_t *tr = tmp + r * 8;
        for (int u = 0; u < 8; u++) {
            const int16_t *m = FDCT_M[u];
            int32_t sum = sr[0]*m[0] + sr[1]*m[1] + sr[2]*m[2] + sr[3]*m[3]
                        + sr[4]*m[4] + sr[5]*m[5] + sr[6]*m[6] + sr[7]*m[7];
            tr[u] = (sum + 4096) >> 13;
        }
    }

    /* 1D Column Forward DCT + Quantize into ZigZag order */
    for (int v = 0; v < 8; v++) {
        const int16_t *m = FDCT_M[v];
        for (int u = 0; u < 8; u++) {
            int32_t sum = tmp[0*8+u]*m[0] + tmp[1*8+u]*m[1] + tmp[2*8+u]*m[2] + tmp[3*8+u]*m[3]
                        + tmp[4*8+u]*m[4] + tmp[5*8+u]*m[5] + tmp[6*8+u]*m[6] + tmp[7*8+u]*m[7];
            int32_t coeff = (sum + 16384) >> 15;
            int32_t q = qt[v * 8 + u];
            int32_t qv = (coeff >= 0) ? ((coeff + q / 2) / q) : -((-coeff + q / 2) / q);
            qblk[v * 8 + u] = qv;
        }
    }

    /* Encode DC */
    int32_t dc = qblk[0];
    int32_t diff = dc - *dc_pred;
    *dc_pred = dc;
    int32_t cat = jpg_bit_cat(diff);
    jpg_put_bits(e, dc_h->code[cat], dc_h->len[cat]);
    if (cat > 0) {
        uint32_t bits = (diff < 0) ? (uint32_t)(diff + ((1 << cat) - 1)) : (uint32_t)diff;
        jpg_put_bits(e, bits, cat);
    }

    /* Encode AC in zigzag order */
    int32_t last_nz = 63;
    while (last_nz > 0 && qblk[JPG_ZIGZAG[last_nz]] == 0) last_nz--;

    int32_t zeros = 0;
    for (int32_t k = 1; k <= last_nz; k++) {
        int32_t v = qblk[JPG_ZIGZAG[k]];
        if (v == 0) {
            zeros++;
        } else {
            while (zeros >= 16) {
                jpg_put_bits(e, ac_h->code[0xF0], ac_h->len[0xF0]);
                zeros -= 16;
            }
            int32_t c = jpg_bit_cat(v);
            uint8_t sym = (uint8_t)((zeros << 4) | c);
            jpg_put_bits(e, ac_h->code[sym], ac_h->len[sym]);
            uint32_t bits = (v < 0) ? (uint32_t)(v + ((1 << c) - 1)) : (uint32_t)v;
            jpg_put_bits(e, bits, c);
            zeros = 0;
        }
    }
    if (last_nz < 63) {
        jpg_put_bits(e, ac_h->code[0x00], ac_h->len[0x00]); /* EOB */
    }
}

static void jpg_write_dht(FILE *fp, uint8_t id, const uint8_t bits[16], const uint8_t *vals, int nvals) {
    uint16_t len = (uint16_t)(2 + 1 + 16 + nvals);
    uint8_t hdr[5] = { 0xFF, 0xC4, (uint8_t)(len >> 8), (uint8_t)(len & 0xFF), id };
    fwrite(hdr, 1, 5, fp);
    fwrite(bits, 1, 16, fp);
    fwrite(vals, 1, (size_t)nvals, fp);
}

static inline AimPixel jpg_matte_pixel(AimPixel p, AimPixel matte) {
    if (p.a == 255) return p;
    if (p.a == 0)   return matte;
    uint32_t a = p.a, inv = 255U - a;
    return aim_rgba((uint8_t)((p.r * a + matte.r * inv + 128U) / 255U),
                    (uint8_t)((p.g * a + matte.g * inv + 128U) / 255U),
                    (uint8_t)((p.b * a + matte.b * inv + 128U) / 255U), 255);
}

AimError aim_save_jpeg_ex(const char *path, const AimPixel *pixels,
                          int32_t w, int32_t h, const AimExportOptions *opt) {
    if (!path || !pixels || w <= 0 || h <= 0) return AIM_ERR_INVALID;
    AimExportOptions def;
    if (!opt) { aim_export_options_defaults(&def); opt = &def; }

    int32_t quality = opt->jpg_quality;
    if (quality < 1) quality = 1;
    if (quality > 100) quality = 100;
    bool gray   = opt->jpg_grayscale;
    bool sub420 = !gray && opt->jpg_sub420;
    AimPixel matte = opt->jpg_matte;

    FILE *fp = fopen(path, "wb");
    if (!fp) return AIM_ERR_IO;

    JpgEnc *e = (JpgEnc *)calloc(1, sizeof(JpgEnc));
    if (!e) { fclose(fp); return AIM_ERR_NOMEM; }
    e->fp = fp;

    int32_t scale = (quality < 50) ? (5000 / quality) : (200 - quality * 2);
    for (int i = 0; i < 64; i++) {
        int32_t ql = (JPG_STD_LUMA_Q[i] * scale + 50) / 100;
        int32_t qc = (JPG_STD_CHROMA_Q[i] * scale + 50) / 100;
        e->q_luma[i]   = (uint8_t)(ql < 1 ? 1 : (ql > 255 ? 255 : ql));
        e->q_chroma[i] = (uint8_t)(qc < 1 ? 1 : (qc > 255 ? 255 : qc));
    }

    jpg_build_enc_huff(&e->dc_luma, DHT_DC_LUMA_BITS, DHT_DC_LUMA_VALS);
    jpg_build_enc_huff(&e->ac_luma, DHT_AC_LUMA_BITS, DHT_AC_LUMA_VALS);
    if (!gray) {
        jpg_build_enc_huff(&e->dc_chrm, DHT_DC_CHRM_BITS, DHT_DC_CHRM_VALS);
        jpg_build_enc_huff(&e->ac_chrm, DHT_AC_CHRM_BITS, DHT_AC_CHRM_VALS);
    }

    static const uint8_t APP0[20] = {
        0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J','F','I','F', 0x00,
        0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00
    };
    fwrite(APP0, 1, sizeof(APP0), fp);

    /* DQT Luma (0) + optional Chroma (1) */
    uint8_t dqt_hdr[5] = { 0xFF, 0xDB, 0x00, 0x43, 0x00 };
    fwrite(dqt_hdr, 1, 5, fp);
    for (int i = 0; i < 64; i++) e->qzz[i] = e->q_luma[JPG_ZIGZAG[i]];
    fwrite(e->qzz, 1, 64, fp);

    if (!gray) {
        dqt_hdr[4] = 0x01;
        fwrite(dqt_hdr, 1, 5, fp);
        for (int i = 0; i < 64; i++) e->qzz[i] = e->q_chroma[JPG_ZIGZAG[i]];
        fwrite(e->qzz, 1, 64, fp);
    }

    if (gray) {
        uint8_t sof0[13] = {
            0xFF, 0xC0, 0x00, 0x0B, 0x08,
            (uint8_t)(h >> 8), (uint8_t)(h & 0xFF),
            (uint8_t)(w >> 8), (uint8_t)(w & 0xFF),
            0x01, 0x01, 0x11, 0x00
        };
        fwrite(sof0, 1, sizeof(sof0), fp);
        jpg_write_dht(fp, 0x00, DHT_DC_LUMA_BITS, DHT_DC_LUMA_VALS, 12);
        jpg_write_dht(fp, 0x10, DHT_AC_LUMA_BITS, DHT_AC_LUMA_VALS, 162);
        static const uint8_t SOS1[10] = {
            0xFF, 0xDA, 0x00, 0x08, 0x01, 0x01, 0x00, 0x00, 0x3F, 0x00
        };
        fwrite(SOS1, 1, sizeof(SOS1), fp);

        int32_t dc_y = 0;
        for (int32_t y0 = 0; y0 < h; y0 += 8) {
            for (int32_t x0 = 0; x0 < w; x0 += 8) {
                for (int dy = 0; dy < 8; dy++) {
                    int32_t sy = (y0 + dy < h) ? (y0 + dy) : (h - 1);
                    const AimPixel *srow = pixels + (size_t)sy * (size_t)w;
                    for (int dx = 0; dx < 8; dx++) {
                        int32_t sx = (x0 + dx < w) ? (x0 + dx) : (w - 1);
                        AimPixel p = jpg_matte_pixel(srow[sx], matte);
                        e->by_blk[dy * 8 + dx] = ((19595 * p.r + 38470 * p.g + 7471 * p.b + 32768) >> 16) - 128;
                    }
                }
                jpg_encode_block(e, e->by_blk, e->q_luma, &e->dc_luma, &e->ac_luma, &dc_y);
            }
        }
    } else if (sub420) {
        /* SOF0: 8-bit 4:2:0 YCbCr (16x16 MCU: Y=2x2, Cb=1x1, Cr=1x1) */
        uint8_t sof0[19] = {
            0xFF, 0xC0, 0x00, 0x11, 0x08,
            (uint8_t)(h >> 8), (uint8_t)(h & 0xFF),
            (uint8_t)(w >> 8), (uint8_t)(w & 0xFF),
            0x03,
            0x01, 0x22, 0x00,
            0x02, 0x11, 0x01,
            0x03, 0x11, 0x01
        };
        fwrite(sof0, 1, sizeof(sof0), fp);
        jpg_write_dht(fp, 0x00, DHT_DC_LUMA_BITS, DHT_DC_LUMA_VALS, 12);
        jpg_write_dht(fp, 0x10, DHT_AC_LUMA_BITS, DHT_AC_LUMA_VALS, 162);
        jpg_write_dht(fp, 0x01, DHT_DC_CHRM_BITS, DHT_DC_CHRM_VALS, 12);
        jpg_write_dht(fp, 0x11, DHT_AC_CHRM_BITS, DHT_AC_CHRM_VALS, 162);
        static const uint8_t SOS3[14] = {
            0xFF, 0xDA, 0x00, 0x0C, 0x03,
            0x01, 0x00, 0x02, 0x11, 0x03, 0x11,
            0x00, 0x3F, 0x00
        };
        fwrite(SOS3, 1, sizeof(SOS3), fp);

        int32_t dc_y = 0, dc_cb = 0, dc_cr = 0;
        for (int32_t y0 = 0; y0 < h; y0 += 16) {
            for (int32_t x0 = 0; x0 < w; x0 += 16) {
                memset(e->bcb_blk, 0, sizeof(e->bcb_blk));
                memset(e->bcr_blk, 0, sizeof(e->bcr_blk));
                for (int by = 0; by < 2; by++) {
                    for (int bx = 0; bx < 2; bx++) {
                        for (int dy = 0; dy < 8; dy++) {
                            int32_t sy = y0 + by * 8 + dy; if (sy >= h) sy = h - 1;
                            const AimPixel *srow = pixels + (size_t)sy * (size_t)w;
                            for (int dx = 0; dx < 8; dx++) {
                                int32_t sx = x0 + bx * 8 + dx; if (sx >= w) sx = w - 1;
                                AimPixel p = jpg_matte_pixel(srow[sx], matte);
                                int32_t r = p.r, g = p.g, b = p.b;
                                int32_t yv = (( 19595 * r + 38470 * g +  7471 * b + 32768) >> 16) - 128;
                                int32_t cb = ((-11056 * r - 21712 * g + 32768 * b + 32768) >> 16);
                                int32_t cr = (( 32768 * r - 27440 * g -  5328 * b + 32768) >> 16);
                                e->by_blk[dy * 8 + dx] = yv;
                                int ci = (by * 4 + (dy >> 1)) * 8 + (bx * 4 + (dx >> 1));
                                e->bcb_blk[ci] += cb;
                                e->bcr_blk[ci] += cr;
                            }
                        }
                        jpg_encode_block(e, e->by_blk, e->q_luma, &e->dc_luma, &e->ac_luma, &dc_y);
                    }
                }
                for (int i = 0; i < 64; i++) {
                    e->bcb_blk[i] /= 4;
                    e->bcr_blk[i] /= 4;
                }
                jpg_encode_block(e, e->bcb_blk, e->q_chroma, &e->dc_chrm, &e->ac_chrm, &dc_cb);
                jpg_encode_block(e, e->bcr_blk, e->q_chroma, &e->dc_chrm, &e->ac_chrm, &dc_cr);
            }
        }
    } else {
        /* SOF0: 8-bit 4:4:4 YCbCr */
        uint8_t sof0[19] = {
            0xFF, 0xC0, 0x00, 0x11, 0x08,
            (uint8_t)(h >> 8), (uint8_t)(h & 0xFF),
            (uint8_t)(w >> 8), (uint8_t)(w & 0xFF),
            0x03,
            0x01, 0x11, 0x00,
            0x02, 0x11, 0x01,
            0x03, 0x11, 0x01
        };
        fwrite(sof0, 1, sizeof(sof0), fp);
        jpg_write_dht(fp, 0x00, DHT_DC_LUMA_BITS, DHT_DC_LUMA_VALS, 12);
        jpg_write_dht(fp, 0x10, DHT_AC_LUMA_BITS, DHT_AC_LUMA_VALS, 162);
        jpg_write_dht(fp, 0x01, DHT_DC_CHRM_BITS, DHT_DC_CHRM_VALS, 12);
        jpg_write_dht(fp, 0x11, DHT_AC_CHRM_BITS, DHT_AC_CHRM_VALS, 162);
        static const uint8_t SOS[14] = {
            0xFF, 0xDA, 0x00, 0x0C, 0x03,
            0x01, 0x00, 0x02, 0x11, 0x03, 0x11,
            0x00, 0x3F, 0x00
        };
        fwrite(SOS, 1, sizeof(SOS), fp);

        int32_t dc_y = 0, dc_cb = 0, dc_cr = 0;
        for (int32_t y0 = 0; y0 < h; y0 += 8) {
            for (int32_t x0 = 0; x0 < w; x0 += 8) {
                for (int dy = 0; dy < 8; dy++) {
                    int32_t sy = (y0 + dy < h) ? (y0 + dy) : (h - 1);
                    const AimPixel *srow = pixels + (size_t)sy * (size_t)w;
                    for (int dx = 0; dx < 8; dx++) {
                        int32_t sx = (x0 + dx < w) ? (x0 + dx) : (w - 1);
                        AimPixel p = jpg_matte_pixel(srow[sx], matte);
                        int32_t r = p.r, g = p.g, b = p.b;
                        int32_t yv = (( 19595 * r + 38470 * g +  7471 * b + 32768) >> 16) - 128;
                        int32_t cb = ((-11056 * r - 21712 * g + 32768 * b + 32768) >> 16);
                        int32_t cr = (( 32768 * r - 27440 * g -  5328 * b + 32768) >> 16);
                        e->by_blk[dy * 8 + dx]  = yv;
                        e->bcb_blk[dy * 8 + dx] = cb;
                        e->bcr_blk[dy * 8 + dx] = cr;
                    }
                }
                jpg_encode_block(e, e->by_blk,  e->q_luma,   &e->dc_luma, &e->ac_luma, &dc_y);
                jpg_encode_block(e, e->bcb_blk, e->q_chroma, &e->dc_chrm, &e->ac_chrm, &dc_cb);
                jpg_encode_block(e, e->bcr_blk, e->q_chroma, &e->dc_chrm, &e->ac_chrm, &dc_cr);
            }
        }
    }

    jpg_flush_bits(e);
    fputc(0xFF, fp);
    fputc(0xD9, fp); /* EOI */

    bool ok = !ferror(fp);
    fclose(fp);
    free(e);
    return ok ? AIM_OK : AIM_ERR_IO;
}

AimError aim_save_jpeg_pixels(const char *path, const AimPixel *pixels,
                              int32_t w, int32_t h, int32_t quality) {
    AimExportOptions opt;
    aim_export_options_defaults(&opt);
    opt.jpg_quality = quality;
    return aim_save_jpeg_ex(path, pixels, w, h, &opt);
}
