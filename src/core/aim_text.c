/*
 * aim_text.c — Extended Multi-Line Anti-Aliased Typography Engine for AIM.
 *
 * Features (Module 2 + Module 6):
 *  - Multi-line paragraphs ('\n' hard breaks + automatic soft word-wrapping)
 *  - Resizable text box frames (box_w x box_h) & legacy point text (box_w == 0)
 *  - Left / Center / Right / Justified alignment
 *  - Adjustable line spacing (leading %) & letter spacing (tracking px)
 *  - Algorithmic Synthetic Bold (horizontal overstrike), Synthetic Italic
 *    (Q8 anti-aliased horizontal shear), Underline, and Outline stroke that
 *    work on ANY Amiga bitmap diskfont.library font or the built-in fallback
 *  - Deterministic caret layout & 8-handle bounding-box hit testing
 *
 * Pure 32-bit integer arithmetic (zero FPU opcodes, zero 64-bit divisions).
 */

#include "aim_tools.h"
#include "aim_document.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#define AIM_MAX_TEXT_LINES 128

/* Compact 8x8 ASCII font for printable characters 32..95 (upper + digits + punct) */
static const uint8_t FONT8X8[64][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x18,0x3C,0x3C,0x18,0x18,0x00,0x18,0x00}, /* '!' */
    {0x66,0x66,0x24,0x00,0x00,0x00,0x00,0x00}, /* '"' */
    {0x6C,0x6C,0xFE,0x6C,0xFE,0x6C,0x6C,0x00}, /* '#' */
    {0x18,0x3E,0x60,0x3C,0x06,0x7C,0x18,0x00}, /* '$' */
    {0x00,0xC6,0xCC,0x18,0x30,0x66,0xC6,0x00}, /* '%' */
    {0x38,0x6C,0x38,0x76,0xDC,0xCC,0x76,0x00}, /* '&' */
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, /* ''' */
    {0x0C,0x18,0x30,0x30,0x30,0x18,0x0C,0x00}, /* '(' */
    {0x30,0x18,0x0C,0x0C,0x0C,0x18,0x30,0x00}, /* ')' */
    {0x00,0x66,0x3C,0xFF,0x3C,0x66,0x00,0x00}, /* '*' */
    {0x00,0x18,0x18,0x7E,0x18,0x18,0x00,0x00}, /* '+' */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, /* ',' */
    {0x00,0x00,0x00,0x7E,0x00,0x00,0x00,0x00}, /* '-' */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, /* '.' */
    {0x06,0x0C,0x18,0x30,0x60,0xC0,0x80,0x00}, /* '/' */
    {0x3C,0x66,0x6E,0x76,0x66,0x66,0x3C,0x00}, /* '0' */
    {0x18,0x38,0x18,0x18,0x18,0x18,0x7E,0x00}, /* '1' */
    {0x3C,0x66,0x06,0x1C,0x30,0x60,0x7E,0x00}, /* '2' */
    {0x3C,0x66,0x06,0x1C,0x06,0x66,0x3C,0x00}, /* '3' */
    {0x0C,0x1C,0x3C,0x6C,0x7E,0x0C,0x0C,0x00}, /* '4' */
    {0x7E,0x60,0x7C,0x06,0x06,0x66,0x3C,0x00}, /* '5' */
    {0x3C,0x60,0x7C,0x66,0x66,0x66,0x3C,0x00}, /* '6' */
    {0x7E,0x66,0x0C,0x18,0x18,0x18,0x18,0x00}, /* '7' */
    {0x3C,0x66,0x66,0x3C,0x66,0x66,0x3C,0x00}, /* '8' */
    {0x3C,0x66,0x66,0x3E,0x06,0x0C,0x38,0x00}, /* '9' */
    {0x00,0x18,0x18,0x00,0x18,0x18,0x00,0x00}, /* ':' */
    {0x00,0x18,0x18,0x00,0x18,0x18,0x30,0x00}, /* ';' */
    {0x0C,0x18,0x30,0x60,0x30,0x18,0x0C,0x00}, /* '<' */
    {0x00,0x00,0x7E,0x00,0x7E,0x00,0x00,0x00}, /* '=' */
    {0x30,0x18,0x0C,0x06,0x0C,0x18,0x30,0x00}, /* '>' */
    {0x3C,0x66,0x0C,0x18,0x18,0x00,0x18,0x00}, /* '?' */
    {0x3C,0x66,0x6E,0x6E,0x60,0x62,0x3C,0x00}, /* '@' */
    {0x18,0x3C,0x66,0x66,0x7E,0x66,0x66,0x00}, /* 'A' */
    {0x7C,0x66,0x66,0x7C,0x66,0x66,0x7C,0x00}, /* 'B' */
    {0x3C,0x66,0x60,0x60,0x60,0x66,0x3C,0x00}, /* 'C' */
    {0x78,0x6C,0x66,0x66,0x66,0x6C,0x78,0x00}, /* 'D' */
    {0x7E,0x60,0x60,0x78,0x60,0x60,0x7E,0x00}, /* 'E' */
    {0x7E,0x60,0x60,0x78,0x60,0x60,0x60,0x00}, /* 'F' */
    {0x3C,0x66,0x60,0x6E,0x66,0x66,0x3E,0x00}, /* 'G' */
    {0x66,0x66,0x66,0x7E,0x66,0x66,0x66,0x00}, /* 'H' */
    {0x3C,0x18,0x18,0x18,0x18,0x18,0x3C,0x00}, /* 'I' */
    {0x1E,0x0C,0x0C,0x0C,0x6C,0x6C,0x38,0x00}, /* 'J' */
    {0x66,0x6C,0x78,0x70,0x78,0x6C,0x66,0x00}, /* 'K' */
    {0x60,0x60,0x60,0x60,0x60,0x60,0x7E,0x00}, /* 'L' */
    {0xC6,0xEE,0xFE,0xD6,0xC6,0xC6,0xC6,0x00}, /* 'M' */
    {0x66,0x76,0x7E,0x7E,0x6E,0x66,0x66,0x00}, /* 'N' */
    {0x3C,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}, /* 'O' */
    {0x7C,0x66,0x66,0x7C,0x60,0x60,0x60,0x00}, /* 'P' */
    {0x3C,0x66,0x66,0x66,0x6A,0x6C,0x36,0x00}, /* 'Q' */
    {0x7C,0x66,0x66,0x7C,0x6C,0x66,0x66,0x00}, /* 'R' */
    {0x3C,0x66,0x60,0x3C,0x06,0x66,0x3C,0x00}, /* 'S' */
    {0x7E,0x18,0x18,0x18,0x18,0x18,0x18,0x00}, /* 'T' */
    {0x66,0x66,0x66,0x66,0x66,0x66,0x3C,0x00}, /* 'U' */
    {0x66,0x66,0x66,0x66,0x66,0x3C,0x18,0x00}, /* 'V' */
    {0xC6,0xC6,0xC6,0xD6,0xFE,0xEE,0xC6,0x00}, /* 'W' */
    {0x66,0x66,0x3C,0x18,0x3C,0x66,0x66,0x00}, /* 'X' */
    {0x66,0x66,0x66,0x3C,0x18,0x18,0x18,0x00}, /* 'Y' */
    {0x7E,0x06,0x0C,0x18,0x30,0x60,0x7E,0x00}, /* 'Z' */
    {0x3C,0x30,0x30,0x30,0x30,0x30,0x3C,0x00}, /* '[' */
    {0xC0,0x60,0x30,0x18,0x0C,0x06,0x02,0x00}, /* '\' */
    {0x3C,0x0C,0x0C,0x0C,0x0C,0x0C,0x3C,0x00}, /* ']' */
    {0x18,0x3C,0x66,0x00,0x00,0x00,0x00,0x00}, /* '^' */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xFF}  /* '_' */
};

static inline uint32_t div255_t(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

void aim_text_props_defaults(AimTextProps *props) {
    if (!props) return;
    memset(props, 0, sizeof(*props));
    props->text           = "TEXT";
    props->font_name      = "helvetica.font";
    props->font_size      = 24;
    props->color          = aim_rgba(0, 0, 0, 255);
    props->align          = AIM_TEXT_ALIGN_LEFT;
    props->box_w          = 0;
    props->box_h          = 0;
    props->line_spacing   = 120;
    props->letter_spacing = 0;
    props->style_flags    = 0;
    props->outline_width  = 1;
    props->outline_color  = aim_rgba(0, 0, 0, 0); /* a=0 => Auto: use text FG color */
}

void aim_text_props_from_layer(const AimLayer *layer, AimTextProps *out) {
    aim_text_props_defaults(out);
    if (!layer || !out) return;
    out->text           = layer->text_string;
    out->font_name      = layer->text_font[0] ? layer->text_font : "helvetica.font";
    out->font_size      = layer->text_size > 0 ? layer->text_size : 24;
    out->color          = layer->text_color;
    out->align          = layer->text_align;
    out->box_w          = layer->text_box_w;
    out->box_h          = layer->text_box_h;
    out->line_spacing   = layer->text_line_spacing >= 60 ? layer->text_line_spacing : 120;
    out->letter_spacing = layer->text_letter_spacing;
    out->style_flags    = layer->text_style;
    out->outline_width  = layer->text_outline_width > 0 ? layer->text_outline_width : 1;
    out->outline_color  = layer->text_outline_color;
}

static void normalize_props(const AimTextProps *in, AimTextProps *p) {
    aim_text_props_defaults(p);
    if (!in) return;
    *p = *in;
    if (!p->text) p->text = "";
    if (!p->font_name || !p->font_name[0]) p->font_name = "helvetica.font";
    if (p->font_size < 8)   p->font_size = 8;
    if (p->font_size > 128) p->font_size = 128;
    if ((int)p->align < 0 || p->align >= AIM_TEXT_ALIGN_COUNT) p->align = AIM_TEXT_ALIGN_LEFT;
    if (p->box_w < 0) p->box_w = 0;
    if (p->box_w > 2048) p->box_w = 2048;
    if (p->box_h < 0) p->box_h = 0;
    if (p->box_h > 2048) p->box_h = 2048;
    if (p->line_spacing < 60)  p->line_spacing = 120;
    if (p->line_spacing > 300) p->line_spacing = 300;
    if (p->letter_spacing < -4) p->letter_spacing = -4;
    if (p->letter_spacing > 32) p->letter_spacing = 32;
    if (p->outline_width < 1) p->outline_width = 1;
    if (p->outline_width > 8) p->outline_width = 8;
}

/* ==================== Unified Font Session (Amiga diskfont or Fallback) ==================== */

typedef struct TextFontCtx {
    int32_t font_size;
    int32_t actual_size;
    int32_t line_h;
    int32_t baseline;
#ifdef __AMIGA__
    AimAmigaFont *amiga_font;
#endif
} TextFontCtx;

static void font_ctx_open(TextFontCtx *fc, const char *font_name, int32_t font_size) {
    memset(fc, 0, sizeof(*fc));
    fc->font_size   = font_size;
    fc->actual_size = font_size;
    fc->line_h      = font_size + 4;
    fc->baseline    = (font_size * 7) / 8 + 1;
#ifdef __AMIGA__
    if (font_name && font_name[0]) {
        fc->amiga_font = aim_amiga_font_open(font_name, font_size);
        if (fc->amiga_font) {
            fc->actual_size = aim_amiga_font_actual_size(fc->amiga_font);
            fc->line_h      = aim_amiga_font_height(fc->amiga_font);
            fc->baseline    = aim_amiga_font_baseline(fc->amiga_font);
        }
    }
#else
    (void)font_name;
#endif
}

static void font_ctx_close(TextFontCtx *fc) {
#ifdef __AMIGA__
    if (fc->amiga_font) {
        aim_amiga_font_close(fc->amiga_font);
        fc->amiga_font = NULL;
    }
#else
    (void)fc;
#endif
}

static int32_t font_ctx_char_advance(const TextFontCtx *fc, uint8_t ch) {
#ifdef __AMIGA__
    if (fc->amiga_font) {
        int32_t w = aim_amiga_font_char_width(fc->amiga_font, ch);
        return w > 0 ? w : (fc->font_size / 2);
    }
#endif
    (void)ch;
    return fc->font_size;
}

static uint8_t sample_glyph_bilinear(const uint8_t glyph[8], int32_t sx_q8, int32_t sy_q8) {
    int32_t x0 = sx_q8 >> 8;
    int32_t y0 = sy_q8 >> 8;
    int32_t x1 = x0 + 1;
    int32_t y1 = y0 + 1;
    uint32_t fx = (uint32_t)(sx_q8 & 255);
    uint32_t fy = (uint32_t)(sy_q8 & 255);
    uint32_t ifx = 256U - fx;
    uint32_t ify = 256U - fy;

    uint32_t p00 = (x0 >= 0 && x0 < 8 && y0 >= 0 && y0 < 8 && (glyph[y0] & (0x80U >> x0))) ? 255U : 0U;
    uint32_t p10 = (x1 >= 0 && x1 < 8 && y0 >= 0 && y0 < 8 && (glyph[y0] & (0x80U >> x1))) ? 255U : 0U;
    uint32_t p01 = (x0 >= 0 && x0 < 8 && y1 >= 0 && y1 < 8 && (glyph[y1] & (0x80U >> x0))) ? 255U : 0U;
    uint32_t p11 = (x1 >= 0 && x1 < 8 && y1 >= 0 && y1 < 8 && (glyph[y1] & (0x80U >> x1))) ? 255U : 0U;

    uint32_t top = (p00 * ifx + p10 * fx) >> 8;
    uint32_t bot = (p01 * ifx + p11 * fx) >> 8;
    uint32_t v = (top * ify + bot * fy + 128U) >> 8;
    return v > 255U ? 255U : (uint8_t)v;
}

static bool render_fallback_run_alpha(const TextFontCtx *fc, const char *text, int32_t len,
                                      int32_t letter_spacing, int32_t justify_extra_px,
                                      int32_t justify_spaces,
                                      uint8_t **out_alpha, int32_t *out_w, int32_t *out_h) {
    int32_t fsz = fc->font_size;
    int32_t char_w = fsz;
    int32_t pad = 2;
    int32_t h = fc->line_h;
    if (h < fsz + 4) h = fsz + 4;

    int32_t base_extra = (justify_spaces > 0 && justify_extra_px > 0)
                         ? (justify_extra_px / justify_spaces) : 0;
    int32_t rem_extra  = (justify_spaces > 0 && justify_extra_px > 0)
                         ? (justify_extra_px % justify_spaces) : 0;

    int32_t total_w = pad * 2;
    int32_t sp_seen = 0;
    for (int32_t i = 0; i < len; i++) {
        int32_t adv = char_w;
        if (i + 1 < len) adv += letter_spacing;
        if (text[i] == ' ' && justify_spaces > 0 && justify_extra_px > 0) {
            adv += base_extra + (sp_seen < rem_extra ? 1 : 0);
            sp_seen++;
        }
        if (adv < 1) adv = 1;
        total_w += adv;
    }
    if (total_w < pad * 2 + 1) total_w = pad * 2 + 1;
    if (total_w > 2048) total_w = 2048;

    uint8_t *alpha = (uint8_t *)calloc((size_t)total_w * (size_t)h, 1);
    if (!alpha) return false;

    int32_t pen_x = pad;
    sp_seen = 0;
    for (int32_t ci = 0; ci < len; ci++) {
        int ch = toupper((unsigned char)text[ci]);
        if (ch < 32 || ch >= 96) ch = ' ';
        const uint8_t *glyph = FONT8X8[ch - 32];

        if (ch != ' ') {
            for (int32_t y = 0; y < fsz; y++) {
                int32_t py = pad + y;
                if (py >= h) break;
                uint8_t *dst_row = alpha + (size_t)py * (size_t)total_w;
                for (int32_t x = 0; x < char_w; x++) {
                    int32_t px = pen_x + x;
                    if (px < 0) continue;
                    if (px >= total_w) break;

                    uint32_t acc = 0;
                    for (int sy_sub = 0; sy_sub < 2; sy_sub++) {
                        int32_t sy_q8 = (((y * 2 + sy_sub) * 8 * 256) / (fsz * 2)) - 64;
                        for (int sx_sub = 0; sx_sub < 2; sx_sub++) {
                            int32_t sx_q8 = (((x * 2 + sx_sub) * 8 * 256) / (char_w * 2)) - 64;
                            acc += sample_glyph_bilinear(glyph, sx_q8, sy_q8);
                        }
                    }
                    uint32_t cov = acc >> 2;
                    int32_t boosted = ((int32_t)cov - 128) * 2 + 128;
                    uint8_t a = aim_clamp_u8(boosted);
                    if (a > dst_row[px]) dst_row[px] = a;
                }
            }
        }

        int32_t adv = char_w;
        if (ci + 1 < len) adv += letter_spacing;
        if (text[ci] == ' ' && justify_spaces > 0 && justify_extra_px > 0) {
            adv += base_extra + (sp_seen < rem_extra ? 1 : 0);
            sp_seen++;
        }
        if (adv < 1) adv = 1;
        pen_x += adv;
    }

    *out_alpha = alpha;
    *out_w = total_w;
    *out_h = h;
    return true;
}

static bool font_ctx_render_run_alpha(const TextFontCtx *fc, const char *text, int32_t len,
                                      int32_t letter_spacing, int32_t justify_extra_px,
                                      int32_t justify_spaces,
                                      uint8_t **out_alpha, int32_t *out_w, int32_t *out_h) {
#ifdef __AMIGA__
    if (fc->amiga_font) {
        if (aim_amiga_font_render_run_alpha(fc->amiga_font, text, len,
                                            letter_spacing, justify_extra_px, justify_spaces,
                                            out_alpha, out_w, out_h)) {
            return true;
        }
    }
#endif
    return render_fallback_run_alpha(fc, text, len, letter_spacing,
                                     justify_extra_px, justify_spaces,
                                     out_alpha, out_w, out_h);
}

/* ==================== Synthetic Typography Filters (Bold/Italic/Underline) ==================== */

static int32_t bold_extra_px(int32_t font_size, uint8_t style_flags) {
    if (!(style_flags & AIM_TEXT_STYLE_BOLD)) return 0;
    if (font_size >= 44) return 3;
    if (font_size >= 22) return 2;
    return 1;
}

static int32_t italic_overhang_px(int32_t line_h, uint8_t style_flags) {
    if (!(style_flags & AIM_TEXT_STYLE_ITALIC)) return 0;
    int32_t ov = (line_h + 3) / 4;
    return ov > 0 ? ov : 2;
}

/* Apply synthetic Bold (horizontal overstrike), Italic (smooth Q8 anti-aliased
 * shear), and Underline to a single line's 8-bit alpha coverage mask. */
static bool apply_synthetic_line_styles(uint8_t **io_alpha, int32_t *io_w, int32_t *io_h,
                                        int32_t font_size, int32_t baseline,
                                        uint8_t style_flags, bool draw_underline) {
    uint8_t *cur = *io_alpha;
    int32_t w = *io_w;
    int32_t h = *io_h;
    if (!cur || w <= 0 || h <= 0) return false;

    /* 1. Synthetic Bold: smooth horizontal overstrike dilation */
    int32_t bpx = bold_extra_px(font_size, style_flags);
    if (bpx > 0) {
        int32_t nw = w + bpx;
        if (nw > 2048) nw = 2048;
        uint8_t *nb = (uint8_t *)calloc((size_t)nw * (size_t)h, 1);
        if (!nb) return false;
        for (int32_t y = 0; y < h; y++) {
            const uint8_t *srow = cur + (size_t)y * (size_t)w;
            uint8_t *drow = nb + (size_t)y * (size_t)nw;
            for (int32_t x = 0; x < nw; x++) {
                uint32_t best = 0;
                for (int32_t dx = 0; dx <= bpx; dx++) {
                    int32_t sx = x - dx;
                    if (sx < 0 || sx >= w) continue;
                    uint32_t a = srow[sx];
                    if (dx == bpx && bpx >= 2) a = (a * 224U) >> 8;
                    if (a > best) best = a;
                }
                drow[x] = (uint8_t)best;
            }
        }
        free(cur);
        cur = nb;
        w = nw;
    }

    /* 2. Synthetic Italic: smooth Q8 fixed-point anti-aliased horizontal shear */
    int32_t iov = italic_overhang_px(h, style_flags);
    if (iov > 0) {
        int32_t nw = w + iov;
        if (nw > 2048) nw = 2048;
        uint8_t *ni = (uint8_t *)calloc((size_t)nw * (size_t)h, 1);
        if (!ni) {
            *io_alpha = cur; *io_w = w; *io_h = h;
            return false;
        }
        int32_t denom = h > 1 ? (h - 1) : 1;
        for (int32_t y = 0; y < h; y++) {
            /* Top rows shift right by iov, bottom rows shift 0 -> natural ~14 deg forward lean */
            int32_t shift_q8 = ((h - 1 - y) * iov * 256) / denom;
            const uint8_t *srow = cur + (size_t)y * (size_t)w;
            uint8_t *drow = ni + (size_t)y * (size_t)nw;
            for (int32_t x = 0; x < nw; x++) {
                int32_t sx_q8 = (x << 8) - shift_q8;
                int32_t sx0 = sx_q8 >> 8;
                uint32_t fx = (uint32_t)(sx_q8 & 255);
                uint32_t a0 = (sx0 >= 0 && sx0 < w) ? (uint32_t)srow[sx0] : 0U;
                uint32_t a1 = (sx0 + 1 >= 0 && sx0 + 1 < w) ? (uint32_t)srow[sx0 + 1] : 0U;
                uint32_t v = (a0 * (256U - fx) + a1 * fx + 128U) >> 8;
                drow[x] = v > 255U ? 255U : (uint8_t)v;
            }
        }
        free(cur);
        cur = ni;
        w = nw;
    }

    /* 3. Underline: crisp horizontal rule below baseline across ink extent */
    if ((style_flags & AIM_TEXT_STYLE_UNDERLINE) && draw_underline) {
        int32_t min_ix = w, max_ix = -1;
        for (int32_t y = 0; y < h; y++) {
            const uint8_t *srow = cur + (size_t)y * (size_t)w;
            for (int32_t x = 0; x < w; x++) {
                if (srow[x] > 24U) {
                    if (x < min_ix) min_ix = x;
                    if (x > max_ix) max_ix = x;
                }
            }
        }
        if (max_ix >= min_ix) {
            int32_t uh = font_size / 14;
            if (uh < 1) uh = 1;
            int32_t uy = baseline + (font_size / 12) + 1;
            if (uy + uh > h) {
                int32_t nh = uy + uh + 1;
                uint8_t *nu = (uint8_t *)calloc((size_t)w * (size_t)nh, 1);
                if (nu) {
                    memcpy(nu, cur, (size_t)w * (size_t)h);
                    free(cur);
                    cur = nu;
                    h = nh;
                } else {
                    uy = h - uh;
                    if (uy < 0) uy = 0;
                }
            }
            for (int32_t yy = uy; yy < uy + uh && yy < h; yy++) {
                uint8_t *drow = cur + (size_t)yy * (size_t)w;
                for (int32_t xx = min_ix; xx <= max_ix && xx < w; xx++) {
                    drow[xx] = 255;
                }
            }
        }
    }

    *io_alpha = cur;
    *io_w = w;
    *io_h = h;
    return true;
}

/* ==================== Multi-Line Word-Wrap Layout Engine ==================== */

typedef struct TextLineSpan {
    int32_t start;      /* Byte offset into source string */
    int32_t len;        /* Visible byte count (trailing wrap space excluded) */
    int32_t span_end;   /* Byte offset after trailing space / before next line */
    int32_t raw_w;      /* Measured unstyled run width (excluding bold/italic extra) */
    int32_t spaces;     /* Number of interior spaces (for Justify) */
    bool    hard_break; /* True if ended by '\n' or end-of-string (never justified) */
} TextLineSpan;

static int32_t measure_run_width_ex(const TextFontCtx *fc, const char *s, int32_t len,
                                    int32_t letter_spacing, int32_t justify_extra_px,
                                    int32_t justify_spaces) {
    if (len <= 0) return 0;
#ifdef __AMIGA__
    if (fc->amiga_font) {
        return aim_amiga_font_measure_run(fc->amiga_font, s, len,
                                          letter_spacing, justify_extra_px, justify_spaces);
    }
#endif
    int32_t base_extra = (justify_spaces > 0 && justify_extra_px > 0)
                         ? (justify_extra_px / justify_spaces) : 0;
    int32_t rem_extra  = (justify_spaces > 0 && justify_extra_px > 0)
                         ? (justify_extra_px % justify_spaces) : 0;
    int32_t sp_seen = 0;
    int32_t w = 0;
    for (int32_t i = 0; i < len; i++) {
        int32_t adv = font_ctx_char_advance(fc, (uint8_t)s[i]);
        if (i + 1 < len) adv += letter_spacing;
        if (s[i] == ' ' && justify_spaces > 0 && justify_extra_px > 0) {
            adv += base_extra + (sp_seen < rem_extra ? 1 : 0);
            sp_seen++;
        }
        if (adv < 1) adv = 1;
        w += adv;
    }
    return w;
}

static int32_t measure_run_width(const TextFontCtx *fc, const char *s, int32_t len,
                                 int32_t letter_spacing) {
    return measure_run_width_ex(fc, s, len, letter_spacing, 0, 0);
}

static int32_t count_spaces(const char *s, int32_t len) {
    int32_t c = 0;
    for (int32_t i = 0; i < len; i++) {
        if (s[i] == ' ') c++;
    }
    return c;
}

static int32_t layout_lines(const TextFontCtx *fc, const AimTextProps *p,
                            TextLineSpan *lines, int32_t max_lines,
                            int32_t *out_avail_w, int32_t *out_extra_w,
                            int32_t *out_line_step) {
    const char *s = p->text ? p->text : "";
    int32_t slen = (int32_t)strlen(s);
    int32_t bpx = bold_extra_px(p->font_size, p->style_flags);
    int32_t iov = italic_overhang_px(fc->line_h, p->style_flags);
    int32_t opad = (p->style_flags & AIM_TEXT_STYLE_OUTLINE) ? (int32_t)p->outline_width : 0;
    int32_t extra_w = 4 + bpx + iov;
    int32_t avail_w = 0;
    if (p->box_w > 0) {
        avail_w = p->box_w - opad * 2 - extra_w;
        if (avail_w < 8) avail_w = 8;
    }
    int32_t line_step = (fc->actual_size * p->line_spacing + 50) / 100;
    if (line_step < 6) line_step = 6;
    if (out_avail_w)   *out_avail_w   = avail_w;
    if (out_extra_w)   *out_extra_w   = extra_w;
    if (out_line_step) *out_line_step = line_step;

    int32_t count = 0;
    int32_t pos = 0;

    if (slen == 0) {
        if (max_lines > 0) {
            lines[0].start = 0; lines[0].len = 0; lines[0].span_end = 0;
            lines[0].raw_w = 0; lines[0].spaces = 0; lines[0].hard_break = true;
            return 1;
        }
        return 0;
    }

    while (pos <= slen && count < max_lines) {
        /* Find next hard newline or end */
        int32_t para_end = pos;
        while (para_end < slen && s[para_end] != '\n' && s[para_end] != '\r') {
            para_end++;
        }

        if (p->box_w <= 0) {
            /* Point text: only split on explicit newlines */
            TextLineSpan *ln = &lines[count++];
            ln->start      = pos;
            ln->len        = para_end - pos;
            ln->span_end   = para_end;
            ln->raw_w      = measure_run_width(fc, s + pos, ln->len, p->letter_spacing);
            ln->spaces     = count_spaces(s + pos, ln->len);
            ln->hard_break = true;
        } else if (para_end == pos) {
            /* Empty paragraph line */
            TextLineSpan *ln = &lines[count++];
            ln->start      = pos;
            ln->len        = 0;
            ln->span_end   = pos;
            ln->raw_w      = 0;
            ln->spaces     = 0;
            ln->hard_break = true;
        } else {
            /* Word-wrap paragraph [pos .. para_end) to fit within avail_w */
            int32_t cur = pos;
            while (cur < para_end && count < max_lines) {
                int32_t w_acc = 0;
                int32_t last_space = -1;
                int32_t end = cur;

                while (end < para_end) {
                    int32_t cw = font_ctx_char_advance(fc, (uint8_t)s[end]);
                    int32_t step = cw + ((end > cur) ? p->letter_spacing : 0);
                    if (step < 1) step = 1;
                    if (end > cur && w_acc + step > avail_w) {
                        break;
                    }
                    w_acc += step;
                    if (s[end] == ' ') last_space = end;
                    end++;
                }

                TextLineSpan *ln = &lines[count++];
                if (end >= para_end) {
                    /* Reached end of paragraph -> hard break */
                    ln->start      = cur;
                    ln->len        = para_end - cur;
                    ln->span_end   = para_end;
                    ln->raw_w      = measure_run_width(fc, s + cur, ln->len, p->letter_spacing);
                    ln->spaces     = count_spaces(s + cur, ln->len);
                    ln->hard_break = true;
                    cur = para_end;
                } else if (last_space >= cur) {
                    /* Soft wrap at last space */
                    int32_t vis_len = last_space - cur;
                    while (vis_len > 0 && s[cur + vis_len - 1] == ' ') vis_len--;
                    ln->start      = cur;
                    ln->len        = vis_len;
                    ln->span_end   = last_space + 1;
                    ln->raw_w      = measure_run_width(fc, s + cur, ln->len, p->letter_spacing);
                    ln->spaces     = count_spaces(s + cur, ln->len);
                    ln->hard_break = false;
                    cur = last_space + 1;
                } else {
                    /* Single word wider than avail_w -> break at character */
                    if (end <= cur) end = cur + 1;
                    ln->start      = cur;
                    ln->len        = end - cur;
                    ln->span_end   = end;
                    ln->raw_w      = measure_run_width(fc, s + cur, ln->len, p->letter_spacing);
                    ln->spaces     = 0;
                    ln->hard_break = false;
                    cur = end;
                }
            }
        }

        if (para_end >= slen) break;
        pos = para_end + 1;
        if (s[para_end] == '\r' && pos < slen && s[pos] == '\n') pos++;
        if (pos == slen && count < max_lines) {
            /* Trailing newline creates an editable empty final line */
            TextLineSpan *ln = &lines[count++];
            ln->start      = slen;
            ln->len        = 0;
            ln->span_end   = slen;
            ln->raw_w      = 0;
            ln->spaces     = 0;
            ln->hard_break = true;
            break;
        }
    }

    return count;
}

/* ==================== Full Paragraph & Style Bitmap Renderer ==================== */

bool aim_text_render_bitmap_ex(const AimTextProps *in_props,
                               AimPixel **out_pixels, int32_t *out_w, int32_t *out_h) {
    if (!in_props || !out_pixels || !out_w || !out_h) return false;
    *out_pixels = NULL;
    *out_w = 0;
    *out_h = 0;

    AimTextProps p;
    normalize_props(in_props, &p);

    TextFontCtx fc;
    font_ctx_open(&fc, p.font_name, p.font_size);

    TextLineSpan *lines = (TextLineSpan *)calloc(AIM_MAX_TEXT_LINES, sizeof(TextLineSpan));
    if (!lines) {
        font_ctx_close(&fc);
        return false;
    }

    int32_t avail_w = 0, extra_w = 0, line_step = 0;
    int32_t nlines = layout_lines(&fc, &p, lines, AIM_MAX_TEXT_LINES,
                                  &avail_w, &extra_w, &line_step);

    int32_t opad = (p.style_flags & AIM_TEXT_STYLE_OUTLINE) ? (int32_t)p.outline_width : 0;
    int32_t ul_extra = (p.style_flags & AIM_TEXT_STYLE_UNDERLINE) ? ((p.font_size / 8) + 2) : 0;
    int32_t max_line_w = 0;
    for (int32_t i = 0; i < nlines; i++) {
        int32_t lw = lines[i].raw_w + extra_w;
        if (lw > max_line_w) max_line_w = lw;
    }

    int32_t outw = (p.box_w > 0) ? p.box_w : (max_line_w + opad * 2);
    int32_t content_h = (nlines > 0 ? ((nlines - 1) * line_step + fc.line_h + ul_extra) : fc.line_h) + opad * 2;
    int32_t outh = (p.box_h > 0) ? p.box_h : content_h;

    if (outw < 4) outw = 4;
    if (outh < 4) outh = 4;
    if (outw > 2048) outw = 2048;
    if (outh > 2048) outh = 2048;

    size_t npix = (size_t)outw * (size_t)outh;
    uint8_t *fill_a = (uint8_t *)calloc(npix, 1);
    AimPixel *pix   = (AimPixel *)calloc(npix, sizeof(AimPixel));
    if (!fill_a || !pix) {
        free(fill_a);
        free(pix);
        free(lines);
        font_ctx_close(&fc);
        return false;
    }

    int32_t frame_inner_w = outw - opad * 2;
    if (frame_inner_w < 1) frame_inner_w = 1;

    for (int32_t li = 0; li < nlines; li++) {
        const TextLineSpan *ln = &lines[li];
        if (ln->len <= 0) continue;

        int32_t y0 = opad + li * line_step;
        if (y0 >= outh) break;

        int32_t justify_extra = 0;
        int32_t justify_sp    = 0;
        if (p.align == AIM_TEXT_ALIGN_JUSTIFY && p.box_w > 0 &&
            !ln->hard_break && ln->spaces > 0) {
            int32_t slack = avail_w - ln->raw_w;
            if (slack > 0) {
                justify_extra = slack;
                justify_sp    = ln->spaces;
            }
        }

        uint8_t *la = NULL;
        int32_t lw = 0, lh = 0;
        if (!font_ctx_render_run_alpha(&fc, p.text + ln->start, ln->len,
                                       p.letter_spacing, justify_extra, justify_sp,
                                       &la, &lw, &lh)) {
            continue;
        }
        if (p.style_flags & (AIM_TEXT_STYLE_BOLD | AIM_TEXT_STYLE_ITALIC | AIM_TEXT_STYLE_UNDERLINE)) {
            apply_synthetic_line_styles(&la, &lw, &lh, p.font_size, fc.baseline,
                                        p.style_flags, true);
        }

        int32_t align_w = ln->raw_w + extra_w;
        int32_t draw_x = opad;
        if (p.align == AIM_TEXT_ALIGN_CENTER) {
            draw_x = opad + (frame_inner_w - align_w) / 2;
        } else if (p.align == AIM_TEXT_ALIGN_RIGHT) {
            draw_x = opad + (frame_inner_w - align_w);
        }

        for (int32_t y = 0; y < lh; y++) {
            int32_t dy = y0 + y;
            if (dy < 0 || dy >= outh) continue;
            const uint8_t *srow = la + (size_t)y * (size_t)lw;
            uint8_t *drow = fill_a + (size_t)dy * (size_t)outw;
            for (int32_t x = 0; x < lw; x++) {
                uint8_t a = srow[x];
                if (a == 0) continue;
                int32_t dx = draw_x + x;
                if (dx < 0 || dx >= outw) continue;
                if (a > drow[dx]) drow[dx] = a;
            }
        }
        free(la);
    }

    if (p.style_flags & AIM_TEXT_STYLE_OUTLINE) {
        int32_t rad = (int32_t)p.outline_width;
        if (rad < 1) rad = 1;
        if (rad > 8) rad = 8;
        int32_t r2 = rad * rad + (rad / 2);

        uint8_t *out_a = (uint8_t *)calloc(npix, 1);
        if (out_a) {
            for (int32_t y = 0; y < outh; y++) {
                for (int32_t x = 0; x < outw; x++) {
                    uint8_t center = fill_a[(size_t)y * (size_t)outw + (size_t)x];
                    if (center == 255U) {
                        out_a[(size_t)y * (size_t)outw + (size_t)x] = 255U;
                        continue;
                    }
                    uint8_t best = center;
                    int32_t ylo = y - rad < 0 ? 0 : y - rad;
                    int32_t yhi = y + rad >= outh ? outh - 1 : y + rad;
                    for (int32_t sy = ylo; sy <= yhi; sy++) {
                        int32_t dy = sy - y;
                        int32_t dy2 = dy * dy;
                        const uint8_t *srow = fill_a + (size_t)sy * (size_t)outw;
                        int32_t xlo = x - rad < 0 ? 0 : x - rad;
                        int32_t xhi = x + rad >= outw ? outw - 1 : x + rad;
                        for (int32_t sx = xlo; sx <= xhi; sx++) {
                            int32_t dx = sx - x;
                            if (dx * dx + dy2 <= r2) {
                                uint8_t a = srow[sx];
                                if (a > best) {
                                    best = a;
                                    if (best == 255U) break;
                                }
                            }
                        }
                        if (best == 255U) break;
                    }
                    out_a[(size_t)y * (size_t)outw + (size_t)x] = best;
                }
            }

            /* Hollow anti-aliased outline stroke: perimeter = out_a * (255 - fill_a) / 255
             * (interior of every glyph remains transparent, not filled in!). */
            AimPixel scol = (p.outline_color.a > 0) ? p.outline_color : p.color;
            for (size_t i = 0; i < npix; i++) {
                if (out_a[i] == 0) continue;
                uint32_t inv_fill = 255U - (uint32_t)fill_a[i];
                if (inv_fill == 0) continue;
                uint32_t stroke_cov = div255_t((uint32_t)out_a[i] * inv_fill);
                uint8_t a = (uint8_t)div255_t(stroke_cov * (uint32_t)scol.a);
                if (a > 0) {
                    pix[i] = aim_rgba(scol.r, scol.g, scol.b, a);
                }
            }
            free(out_a);
        }
    } else {
        for (size_t i = 0; i < npix; i++) {
            uint8_t fa = fill_a[i];
            if (fa == 0) continue;
            uint8_t a = (uint8_t)div255_t((uint32_t)fa * (uint32_t)p.color.a);
            if (a > 0) {
                pix[i] = aim_rgba(p.color.r, p.color.g, p.color.b, a);
            }
        }
    }

    free(fill_a);
    free(lines);
    font_ctx_close(&fc);

    *out_pixels = pix;
    *out_w = outw;
    *out_h = outh;
    return true;
}

bool aim_text_render_bitmap(const char *text, const char *font_name,
                            int32_t font_size, AimPixel color,
                            AimPixel **out_pixels, int32_t *out_w, int32_t *out_h) {
    if (!text || !text[0] || !out_pixels || !out_w || !out_h) return false;
    AimTextProps props;
    aim_text_props_defaults(&props);
    props.text      = text;
    props.font_name = font_name;
    props.font_size = font_size;
    props.color     = color;
    return aim_text_render_bitmap_ex(&props, out_pixels, out_w, out_h);
}

/* ==================== Layer Creation, Update, Bounds & Handles ==================== */

static void stamp_text_pixels_into_layer(AimLayer *layer, const AimPixel *pix,
                                         int32_t tw, int32_t th,
                                         int32_t anchor_x, int32_t anchor_y,
                                         AimTextAlign align, bool is_box) {
    if (!layer || !layer->pixels || !pix) return;
    int32_t draw_x = anchor_x;
    /* In resizable text box mode (is_box), alignment happens INSIDE [anchor_x .. anchor_x+box_w) */
    if (!is_box) {
        if (align == AIM_TEXT_ALIGN_CENTER)     draw_x = anchor_x - tw / 2;
        else if (align == AIM_TEXT_ALIGN_RIGHT) draw_x = anchor_x - tw;
    }

    for (int32_t y = 0; y < th; y++) {
        int32_t dy = anchor_y + y;
        if (dy < 0 || dy >= layer->height) continue;
        for (int32_t x = 0; x < tw; x++) {
            int32_t dx = draw_x + x;
            if (dx < 0 || dx >= layer->width) continue;
            AimPixel sp = pix[(size_t)y * (size_t)tw + (size_t)x];
            if (sp.a > 0) {
                layer->pixels[(size_t)dy * (size_t)layer->width + (size_t)dx] = sp;
            }
        }
    }
    AimRect doc_r = aim_rect_make(layer->offset_x + draw_x, layer->offset_y + anchor_y, tw, th);
    aim_layer_occ_invalidate_rect(layer, doc_r);
    if (aim_layer_has_style(layer)) layer->style_dirty = true;
}

static void format_text_layer_name(char *out, size_t out_sz, const char *text) {
    char snippet[40];
    size_t wi = 0;
    if (text) {
        for (size_t i = 0; text[i] && wi + 1 < sizeof(snippet); i++) {
            char c = text[i];
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
            snippet[wi++] = c;
        }
    }
    snippet[wi] = '\0';
    snprintf(out, out_sz, "Text: %.36s", wi > 0 ? snippet : "(empty)");
}

static void store_props_on_layer(AimLayer *layer, const AimTextProps *p,
                                 int32_t text_x, int32_t text_y) {
    layer->is_text_layer       = true;
    snprintf(layer->text_string, sizeof(layer->text_string), "%s", p->text ? p->text : "");
    snprintf(layer->text_font, sizeof(layer->text_font), "%s",
             (p->font_name && p->font_name[0]) ? p->font_name : "helvetica.font");
    layer->text_size           = p->font_size;
    layer->text_x              = text_x;
    layer->text_y              = text_y;
    layer->text_color          = p->color;
    layer->text_align          = p->align;
    layer->text_box_w          = p->box_w;
    layer->text_box_h          = p->box_h;
    layer->text_line_spacing   = p->line_spacing;
    layer->text_letter_spacing = p->letter_spacing;
    layer->text_style          = p->style_flags;
    layer->text_outline_width  = p->outline_width;
    layer->text_outline_color  = p->outline_color;
}

int32_t aim_text_render_layer_props(AimDocument *doc, const AimTextProps *in_props,
                                    int32_t doc_x, int32_t doc_y) {
    if (!doc || !in_props || doc->layer_count >= AIM_MAX_LAYERS) return -1;

    AimTextProps p;
    normalize_props(in_props, &p);

    char lname[AIM_LAYER_NAME_LEN];
    format_text_layer_name(lname, sizeof(lname), p.text);
    AimLayer *layer = aim_layer_create(lname, doc->width, doc->height, aim_rgba(0, 0, 0, 0));
    if (!layer) return -1;

    store_props_on_layer(layer, &p, doc_x, doc_y);

    if (p.text[0]) {
        AimPixel *pix = NULL;
        int32_t tw = 0, th = 0;
        if (aim_text_render_bitmap_ex(&p, &pix, &tw, &th)) {
            stamp_text_pixels_into_layer(layer, pix, tw, th, doc_x, doc_y, p.align, p.box_w > 0);
            free(pix);
        }
    }

    int32_t idx = aim_doc_insert_layer(doc, doc->active_layer + 1, layer);
    if (idx < 0) aim_layer_destroy(layer);
    return idx;
}

int32_t aim_text_render_layer_ex(AimDocument *doc, const char *text,
                                 const char *font_name, int32_t font_size,
                                 int32_t doc_x, int32_t doc_y, AimPixel color,
                                 AimTextAlign align) {
    if (!text || !text[0]) return -1;
    AimTextProps props;
    aim_text_props_defaults(&props);
    props.text      = text;
    props.font_name = font_name;
    props.font_size = font_size;
    props.color     = color;
    props.align     = align;
    return aim_text_render_layer_props(doc, &props, doc_x, doc_y);
}

int32_t aim_text_render_layer(AimDocument *doc, const char *text,
                              const char *font_name, int32_t font_size,
                              int32_t doc_x, int32_t doc_y, AimPixel color) {
    return aim_text_render_layer_ex(doc, text, font_name, font_size,
                                    doc_x, doc_y, color, AIM_TEXT_ALIGN_LEFT);
}

bool aim_text_update_layer_props(AimDocument *doc, int32_t layer_index,
                                 const AimTextProps *in_props,
                                 int32_t new_text_x, int32_t new_text_y,
                                 bool record_undo) {
    if (!doc || !in_props || layer_index < 0 || layer_index >= doc->layer_count) return false;
    AimLayer *layer = doc->layers[layer_index];
    if (!layer || layer->locked || !layer->is_text_layer) return false;

    AimTextProps p;
    normalize_props(in_props, &p);

    AimPixel *pix = NULL;
    int32_t tw = 0, th = 0;
    if (p.text[0]) {
        if (!aim_text_render_bitmap_ex(&p, &pix, &tw, &th)) {
            free(pix);
            return false;
        }
    }

    if (record_undo) {
        aim_doc_undo_begin_snapshot(doc, "Edit Text");
    }

    /* Compute tight previous bounds (in doc coords) so we only clear & re-composite
     * the text region instead of wiping & re-rendering the entire canvas on every keystroke! */
    AimRect old_frame = aim_rect_make(0, 0, 0, 0);
    AimRect old_pix   = aim_rect_make(0, 0, 0, 0);
    aim_text_layer_frame(layer, &old_frame);
    aim_text_layer_bounds(layer, &old_pix);
    AimRect old_r = aim_rect_union(old_frame, old_pix);

    if (!aim_rect_empty(old_r)) {
        AimRect clear_r = aim_rect_make(old_r.x - 2, old_r.y - 2, old_r.w + 4, old_r.h + 4);
        bool saved_alock = layer->alpha_locked;
        layer->alpha_locked = false;
        aim_layer_fill_rect(layer, clear_r, aim_rgba(0, 0, 0, 0));
        layer->alpha_locked = saved_alock;
    } else {
        aim_layer_clear(layer);
    }

    store_props_on_layer(layer, &p, new_text_x, new_text_y);
    if (strncmp(layer->name, "Text: ", 6) == 0) {
        format_text_layer_name(layer->name, sizeof(layer->name), p.text);
    }

    AimRect new_r = aim_rect_make(layer->offset_x + new_text_x, layer->offset_y + new_text_y,
                                  p.box_w > 0 ? p.box_w : (tw > 0 ? tw : 16),
                                  p.box_h > 0 ? p.box_h : (th > 0 ? th : p.font_size + 4));
    if (pix) {
        int32_t draw_x = new_text_x;
        if (p.box_w <= 0) {
            if (p.align == AIM_TEXT_ALIGN_CENTER)     draw_x = new_text_x - tw / 2;
            else if (p.align == AIM_TEXT_ALIGN_RIGHT) draw_x = new_text_x - tw;
        }
        new_r = aim_rect_union(new_r, aim_rect_make(layer->offset_x + draw_x,
                                                    layer->offset_y + new_text_y, tw, th));
        stamp_text_pixels_into_layer(layer, pix, tw, th, new_text_x, new_text_y, p.align, p.box_w > 0);
        free(pix);
    } else {
        if (aim_layer_has_style(layer)) layer->style_dirty = true;
    }

    AimRect dirty_r = aim_rect_union(old_r, new_r);
    int32_t pl = 0, pt = 0, pr = 0, pb = 0;
    aim_layer_style_padding(layer, &pl, &pt, &pr, &pb);
    dirty_r = aim_rect_make(dirty_r.x - pl - 8, dirty_r.y - pt - 8,
                            dirty_r.w + pl + pr + 16, dirty_r.h + pt + pb + 16);
    aim_doc_mark_dirty(doc, dirty_r);
    doc->modified = true;
    if (record_undo) {
        aim_doc_undo_commit(doc);
    }
    return true;
}

bool aim_text_update_layer(AimDocument *doc, int32_t layer_index,
                           const char *text, const char *font_name,
                           int32_t font_size, AimPixel color, AimTextAlign align) {
    if (!doc || layer_index < 0 || layer_index >= doc->layer_count || !text || !text[0]) return false;
    AimLayer *layer = doc->layers[layer_index];
    if (!layer || !layer->is_text_layer) return false;

    AimTextProps p;
    aim_text_props_from_layer(layer, &p);
    p.text      = text;
    p.font_name = font_name;
    p.font_size = font_size;
    p.color     = color;
    p.align     = align;
    return aim_text_update_layer_props(doc, layer_index, &p, layer->text_x, layer->text_y, true);
}

bool aim_text_layer_bounds(const AimLayer *layer, AimRect *out_doc_rect) {
    if (!layer || !layer->is_text_layer || !layer->pixels || !out_doc_rect) return false;
    int32_t min_x = layer->width, min_y = layer->height;
    int32_t max_x = -1, max_y = -1;
    for (int32_t y = 0; y < layer->height; y++) {
        const AimPixel *row = layer->pixels + (size_t)y * (size_t)layer->width;
        for (int32_t x = 0; x < layer->width; x++) {
            if (row[x].a > 8U) {
                if (x < min_x) min_x = x;
                if (x > max_x) max_x = x;
                if (y < min_y) min_y = y;
                if (y > max_y) max_y = y;
            }
        }
    }
    if (max_x < min_x || max_y < min_y) {
        if (layer->text_box_w > 0) {
            int32_t bh = layer->text_box_h > 0 ? layer->text_box_h : (layer->text_size > 8 ? layer->text_size + 8 : 24);
            *out_doc_rect = aim_rect_make(layer->offset_x + layer->text_x,
                                          layer->offset_y + layer->text_y,
                                          layer->text_box_w, bh);
            return true;
        }
        int32_t est_h = layer->text_size > 8 ? layer->text_size : 16;
        int32_t est_w = (int32_t)strlen(layer->text_string) * (est_h * 2 / 3);
        if (est_w < 16) est_w = 16;
        int32_t ax = layer->text_x;
        if (layer->text_align == AIM_TEXT_ALIGN_CENTER)     ax -= est_w / 2;
        else if (layer->text_align == AIM_TEXT_ALIGN_RIGHT) ax -= est_w;
        *out_doc_rect = aim_rect_make(layer->offset_x + ax, layer->offset_y + layer->text_y, est_w, est_h);
        return true;
    }
    *out_doc_rect = aim_rect_make(layer->offset_x + min_x, layer->offset_y + min_y,
                                  max_x - min_x + 1, max_y - min_y + 1);
    return true;
}

bool aim_text_layer_frame(const AimLayer *layer, AimRect *out_doc_rect) {
    if (!layer || !layer->is_text_layer || !out_doc_rect) return false;
    if (layer->text_box_w > 0) {
        int32_t bh = layer->text_box_h;
        if (bh <= 0) {
            AimRect b;
            if (aim_text_layer_bounds(layer, &b)) {
                bh = (b.y + b.h) - (layer->offset_y + layer->text_y);
            }
            if (bh < layer->text_size + 6) bh = layer->text_size + 6;
        }
        *out_doc_rect = aim_rect_make(layer->offset_x + layer->text_x,
                                      layer->offset_y + layer->text_y,
                                      layer->text_box_w, bh);
        return true;
    }
    return aim_text_layer_bounds(layer, out_doc_rect);
}

int32_t aim_text_hit_handle(const AimLayer *layer, int32_t doc_x, int32_t doc_y, int32_t tol) {
    if (!layer || !layer->is_text_layer) return -1;
    AimRect r;
    if (!aim_text_layer_frame(layer, &r)) return -1;
    if (tol < 4) tol = 4;

    int32_t x0 = r.x;
    int32_t y0 = r.y;
    int32_t x1 = r.x + r.w;
    int32_t y1 = r.y + r.h;
    int32_t xm = (x0 + x1) / 2;
    int32_t ym = (y0 + y1) / 2;

    const int32_t hx[8] = { x0, xm, x1, x1, x1, xm, x0, x0 };
    const int32_t hy[8] = { y0, y0, y0, ym, y1, y1, y1, ym };
    for (int32_t i = 0; i < 8; i++) {
        int32_t dx = doc_x - hx[i];
        int32_t dy = doc_y - hy[i];
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx <= tol && dy <= tol) return i;
    }
    if (doc_x >= x0 - 2 && doc_x <= x1 + 2 && doc_y >= y0 - 2 && doc_y <= y1 + 2) {
        return 8;
    }
    return -1;
}

int32_t aim_text_hit_test(const AimDocument *doc, int32_t doc_x, int32_t doc_y) {
    if (!doc) return -1;
    for (int32_t i = doc->layer_count - 1; i >= 0; i--) {
        const AimLayer *l = doc->layers[i];
        if (!l || !l->visible || l->locked || !l->is_text_layer) continue;
        AimRect r;
        if (!aim_text_layer_frame(l, &r)) continue;
        int32_t pad = 6;
        if (doc_x >= r.x - pad && doc_x < r.x + r.w + pad &&
            doc_y >= r.y - pad && doc_y < r.y + r.h + pad) {
            return i;
        }
    }
    return -1;
}

/* ==================== Caret Layout & Hit-Testing for On-Canvas Typing ==================== */

bool aim_text_layout_caret(const AimLayer *layer, int32_t byte_pos,
                           int32_t *out_doc_x, int32_t *out_doc_y, int32_t *out_h) {
    if (!layer || !layer->is_text_layer || !out_doc_x || !out_doc_y || !out_h) return false;

    AimTextProps raw_p, p;
    aim_text_props_from_layer(layer, &raw_p);
    normalize_props(&raw_p, &p);

    int32_t slen = (int32_t)strlen(p.text);
    if (byte_pos < 0) byte_pos = 0;
    if (byte_pos > slen) byte_pos = slen;

    TextFontCtx fc;
    font_ctx_open(&fc, p.font_name, p.font_size);

    TextLineSpan *lines = (TextLineSpan *)calloc(AIM_MAX_TEXT_LINES, sizeof(TextLineSpan));
    if (!lines) {
        font_ctx_close(&fc);
        return false;
    }

    int32_t avail_w = 0, extra_w = 0, line_step = 0;
    int32_t nlines = layout_lines(&fc, &p, lines, AIM_MAX_TEXT_LINES,
                                  &avail_w, &extra_w, &line_step);
    int32_t opad = (p.style_flags & AIM_TEXT_STYLE_OUTLINE) ? (int32_t)p.outline_width : 0;

    int32_t max_line_w = 0;
    for (int32_t i = 0; i < nlines; i++) {
        int32_t lw = lines[i].raw_w + extra_w;
        if (lw > max_line_w) max_line_w = lw;
    }
    int32_t total_w = (p.box_w > 0) ? p.box_w : (max_line_w + opad * 2);
    int32_t frame_inner_w = total_w - opad * 2;
    if (frame_inner_w < 1) frame_inner_w = 1;

    int32_t anchor_x = layer->offset_x + layer->text_x;
    if (p.box_w <= 0) {
        if (p.align == AIM_TEXT_ALIGN_CENTER)     anchor_x -= total_w / 2;
        else if (p.align == AIM_TEXT_ALIGN_RIGHT) anchor_x -= total_w;
    }
    int32_t anchor_y = layer->offset_y + layer->text_y;

    int32_t found = nlines > 0 ? nlines - 1 : 0;
    for (int32_t i = 0; i < nlines; i++) {
        if (byte_pos >= lines[i].start && byte_pos <= lines[i].start + lines[i].len) {
            found = i;
            break;
        }
        if (byte_pos < lines[i].start) {
            found = i > 0 ? i - 1 : 0;
            break;
        }
    }

    const TextLineSpan *ln = &lines[found];
    int32_t lw = ln->raw_w + extra_w;
    int32_t draw_x = opad;
    if (p.align == AIM_TEXT_ALIGN_CENTER)     draw_x = opad + (frame_inner_w - lw) / 2;
    else if (p.align == AIM_TEXT_ALIGN_RIGHT) draw_x = opad + (frame_inner_w - lw);

    int32_t col = byte_pos - ln->start;
    if (col < 0) col = 0;
    if (col > ln->len) col = ln->len;
    int32_t justify_extra = 0, justify_sp = 0;
    if (p.align == AIM_TEXT_ALIGN_JUSTIFY && p.box_w > 0 && !ln->hard_break && ln->spaces > 0) {
        int32_t slack = avail_w - ln->raw_w;
        if (slack > 0) { justify_extra = slack; justify_sp = ln->spaces; }
    }
    int32_t prefix_w = measure_run_width_ex(&fc, p.text + ln->start, col,
                                            p.letter_spacing, justify_extra, justify_sp);

    *out_doc_x = anchor_x + draw_x + 2 + prefix_w;
    *out_doc_y = anchor_y + opad + found * line_step;
    *out_h     = fc.line_h;

    free(lines);
    font_ctx_close(&fc);
    return true;
}

int32_t aim_text_caret_from_point(const AimLayer *layer, int32_t doc_x, int32_t doc_y) {
    if (!layer || !layer->is_text_layer) return 0;

    AimTextProps raw_p, p;
    aim_text_props_from_layer(layer, &raw_p);
    normalize_props(&raw_p, &p);

    TextFontCtx fc;
    font_ctx_open(&fc, p.font_name, p.font_size);

    TextLineSpan *lines = (TextLineSpan *)calloc(AIM_MAX_TEXT_LINES, sizeof(TextLineSpan));
    if (!lines) {
        font_ctx_close(&fc);
        return (int32_t)strlen(p.text);
    }

    int32_t avail_w = 0, extra_w = 0, line_step = 0;
    int32_t nlines = layout_lines(&fc, &p, lines, AIM_MAX_TEXT_LINES,
                                  &avail_w, &extra_w, &line_step);
    int32_t opad = (p.style_flags & AIM_TEXT_STYLE_OUTLINE) ? (int32_t)p.outline_width : 0;

    int32_t max_line_w = 0;
    for (int32_t i = 0; i < nlines; i++) {
        int32_t lw = lines[i].raw_w + extra_w;
        if (lw > max_line_w) max_line_w = lw;
    }
    int32_t total_w = (p.box_w > 0) ? p.box_w : (max_line_w + opad * 2);
    int32_t frame_inner_w = total_w - opad * 2;
    if (frame_inner_w < 1) frame_inner_w = 1;

    int32_t anchor_x = layer->offset_x + layer->text_x;
    if (p.box_w <= 0) {
        if (p.align == AIM_TEXT_ALIGN_CENTER)     anchor_x -= total_w / 2;
        else if (p.align == AIM_TEXT_ALIGN_RIGHT) anchor_x -= total_w;
    }
    int32_t anchor_y = layer->offset_y + layer->text_y;

    int32_t li = (doc_y - (anchor_y + opad)) / (line_step > 0 ? line_step : 1);
    if (li < 0) li = 0;
    if (li >= nlines) li = nlines - 1;

    const TextLineSpan *ln = &lines[li];
    int32_t lw = ln->raw_w + extra_w;
    int32_t draw_x = opad;
    if (p.align == AIM_TEXT_ALIGN_CENTER)     draw_x = opad + (frame_inner_w - lw) / 2;
    else if (p.align == AIM_TEXT_ALIGN_RIGHT) draw_x = opad + (frame_inner_w - lw);

    int32_t justify_extra = 0, justify_sp = 0;
    if (p.align == AIM_TEXT_ALIGN_JUSTIFY && p.box_w > 0 && !ln->hard_break && ln->spaces > 0) {
        int32_t slack = avail_w - ln->raw_w;
        if (slack > 0) { justify_extra = slack; justify_sp = ln->spaces; }
    }

    int32_t rel_x = doc_x - (anchor_x + draw_x + 2);
    int32_t best_col = 0;
    int32_t prev_w = 0;
    for (int32_t c = 0; c < ln->len; c++) {
        int32_t next_w = measure_run_width_ex(&fc, p.text + ln->start, c + 1,
                                              p.letter_spacing, justify_extra, justify_sp);
        if (rel_x < (prev_w + next_w) / 2) {
            best_col = c;
            break;
        }
        prev_w = next_w;
        best_col = c + 1;
    }

    int32_t result = ln->start + best_col;
    free(lines);
    font_ctx_close(&fc);
    return result;
}
