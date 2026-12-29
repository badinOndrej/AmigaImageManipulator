/*
 * aim_text.c — Anti-aliased raster text engine for AIM.
 *
 * On AmigaOS 3, delegates first to aim_amiga_render_text_bitmap() which opens
 * real installed Amiga fonts via diskfont.library / graphics.library (with 2x
 * supersampled anti-aliasing), and falls back cleanly to this built-in 8x8
 * scalable anti-aliased bitmap font renderer on Linux/tests or missing fonts.
 */

#include "aim_tools.h"
#include "aim_document.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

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

static bool render_fallback_text(const char *text, int32_t font_size, AimPixel color,
                                 AimPixel **out_pixels, int32_t *out_w, int32_t *out_h) {
    size_t len = strlen(text);
    if (len == 0) return false;
    if (font_size < 8) font_size = 8;
    if (font_size > 128) font_size = 128;

    int32_t char_w = font_size;
    int32_t pad = 2;
    int32_t w = (int32_t)len * char_w + pad * 2;
    int32_t h = font_size + pad * 2;
    if (w > 2048) w = 2048;

    AimPixel *pix = (AimPixel *)calloc((size_t)w * (size_t)h, sizeof(AimPixel));
    if (!pix) return false;

    /* 2x supersampled bilinear anti-aliased rasterization */
    for (size_t ci = 0; ci < len; ci++) {
        int ch = toupper((unsigned char)text[ci]);
        if (ch < 32 || ch >= 96) ch = ' ';
        const uint8_t *glyph = FONT8X8[ch - 32];
        int32_t gx0 = pad + (int32_t)ci * char_w;

        for (int32_t y = 0; y < font_size; y++) {
            int32_t py = pad + y;
            if (py >= h) break;
            for (int32_t x = 0; x < char_w; x++) {
                int32_t px = gx0 + x;
                if (px >= w) break;

                /* 2x2 supersample per output pixel */
                uint32_t acc = 0;
                for (int sy_sub = 0; sy_sub < 2; sy_sub++) {
                    int32_t sy_q8 = (((y * 2 + sy_sub) * 8 * 256) / (font_size * 2)) - 64;
                    for (int sx_sub = 0; sx_sub < 2; sx_sub++) {
                        int32_t sx_q8 = (((x * 2 + sx_sub) * 8 * 256) / (char_w * 2)) - 64;
                        acc += sample_glyph_bilinear(glyph, sx_q8, sy_q8);
                    }
                }
                uint32_t cov = acc >> 2;
                /* Slight contrast boost for crisp anti-aliased glyph edges */
                int32_t boosted = ((int32_t)cov - 128) * 2 + 128;
                uint8_t a = aim_clamp_u8(boosted);
                a = (uint8_t)(((uint32_t)a * (uint32_t)color.a + 127U) / 255U);
                if (a > 0) {
                    pix[(size_t)py * (size_t)w + (size_t)px] = aim_rgba(color.r, color.g, color.b, a);
                }
            }
        }
    }

    *out_pixels = pix;
    *out_w = w;
    *out_h = h;
    return true;
}

bool aim_text_render_bitmap(const char *text, const char *font_name,
                            int32_t font_size, AimPixel color,
                            AimPixel **out_pixels, int32_t *out_w, int32_t *out_h) {
    if (!text || !text[0] || !out_pixels || !out_w || !out_h) return false;
    *out_pixels = NULL;
    *out_w = 0;
    *out_h = 0;
    bool ok = false;
#ifdef __AMIGA__
    if (font_name && font_name[0]) {
        ok = aim_amiga_render_text_bitmap(text, font_name, font_size, color, out_pixels, out_w, out_h);
    }
#else
    (void)font_name;
#endif
    if (!ok) {
        ok = render_fallback_text(text, font_size, color, out_pixels, out_w, out_h);
    }
    return ok && *out_pixels != NULL && *out_w > 0 && *out_h > 0;
}

static void stamp_text_pixels_into_layer(AimLayer *layer, const AimPixel *pix,
                                         int32_t tw, int32_t th,
                                         int32_t anchor_x, int32_t anchor_y,
                                         AimTextAlign align) {
    if (!layer || !layer->pixels || !pix) return;
    int32_t draw_x = anchor_x;
    if (align == AIM_TEXT_ALIGN_CENTER)     draw_x = anchor_x - tw / 2;
    else if (align == AIM_TEXT_ALIGN_RIGHT) draw_x = anchor_x - tw;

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
}

int32_t aim_text_render_layer_ex(AimDocument *doc, const char *text,
                                 const char *font_name, int32_t font_size,
                                 int32_t doc_x, int32_t doc_y, AimPixel color,
                                 AimTextAlign align) {
    if (!doc || !text || !text[0] || doc->layer_count >= AIM_MAX_LAYERS) return -1;
    if (font_size < 8) font_size = 8;
    if (font_size > 128) font_size = 128;
    if ((int)align < 0 || align >= AIM_TEXT_ALIGN_COUNT) align = AIM_TEXT_ALIGN_LEFT;

    AimPixel *pix = NULL;
    int32_t tw = 0, th = 0;
    if (!aim_text_render_bitmap(text, font_name, font_size, color, &pix, &tw, &th)) {
        free(pix);
        return -1;
    }

    char lname[AIM_LAYER_NAME_LEN];
    snprintf(lname, sizeof(lname), "Text: %.36s", text);
    AimLayer *layer = aim_layer_create(lname, doc->width, doc->height, aim_rgba(0, 0, 0, 0));
    if (!layer) {
        free(pix);
        return -1;
    }

    layer->is_text_layer = true;
    snprintf(layer->text_string, sizeof(layer->text_string), "%s", text);
    snprintf(layer->text_font, sizeof(layer->text_font), "%s",
             (font_name && font_name[0]) ? font_name : "helvetica.font");
    layer->text_size  = font_size;
    layer->text_x     = doc_x;
    layer->text_y     = doc_y;
    layer->text_color = color;
    layer->text_align = align;

    stamp_text_pixels_into_layer(layer, pix, tw, th, doc_x, doc_y, align);
    free(pix);

    int32_t idx = aim_doc_insert_layer(doc, doc->active_layer + 1, layer);
    if (idx < 0) aim_layer_destroy(layer);
    return idx;
}

int32_t aim_text_render_layer(AimDocument *doc, const char *text,
                              const char *font_name, int32_t font_size,
                              int32_t doc_x, int32_t doc_y, AimPixel color) {
    return aim_text_render_layer_ex(doc, text, font_name, font_size,
                                    doc_x, doc_y, color, AIM_TEXT_ALIGN_LEFT);
}

bool aim_text_update_layer(AimDocument *doc, int32_t layer_index,
                           const char *text, const char *font_name,
                           int32_t font_size, AimPixel color, AimTextAlign align) {
    if (!doc || layer_index < 0 || layer_index >= doc->layer_count) return false;
    AimLayer *layer = doc->layers[layer_index];
    if (!layer || layer->locked || !layer->is_text_layer || !text || !text[0]) return false;

    if (font_size < 8) font_size = 8;
    if (font_size > 128) font_size = 128;
    if ((int)align < 0 || align >= AIM_TEXT_ALIGN_COUNT) align = AIM_TEXT_ALIGN_LEFT;

    AimPixel *pix = NULL;
    int32_t tw = 0, th = 0;
    if (!aim_text_render_bitmap(text, font_name, font_size, color, &pix, &tw, &th)) {
        free(pix);
        return false;
    }

    aim_doc_undo_begin_snapshot(doc, "Edit Text");

    aim_layer_clear(layer);
    snprintf(layer->text_string, sizeof(layer->text_string), "%s", text);
    snprintf(layer->text_font, sizeof(layer->text_font), "%s",
             (font_name && font_name[0]) ? font_name : "helvetica.font");
    layer->text_size  = font_size;
    layer->text_color = color;
    layer->text_align = align;
    if (strncmp(layer->name, "Text: ", 6) == 0) {
        snprintf(layer->name, sizeof(layer->name), "Text: %.36s", text);
    }

    stamp_text_pixels_into_layer(layer, pix, tw, th, layer->text_x, layer->text_y, align);
    free(pix);

    aim_doc_mark_all_dirty(doc);
    doc->modified = true;
    aim_doc_undo_commit(doc);
    return true;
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

int32_t aim_text_hit_test(const AimDocument *doc, int32_t doc_x, int32_t doc_y) {
    if (!doc) return -1;
    for (int32_t i = doc->layer_count - 1; i >= 0; i--) {
        const AimLayer *l = doc->layers[i];
        if (!l || !l->visible || l->locked || !l->is_text_layer) continue;
        AimRect r;
        if (!aim_text_layer_bounds(l, &r)) continue;
        int32_t pad = 6;
        if (doc_x >= r.x - pad && doc_x < r.x + r.w + pad &&
            doc_y >= r.y - pad && doc_y < r.y + r.h + pad) {
            return i;
        }
    }
    return -1;
}
