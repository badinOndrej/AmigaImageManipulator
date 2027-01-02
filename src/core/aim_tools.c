#include "aim_tools.h"
#include "aim_math.h"
#include "aim_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

extern const uint16_t aim_recip16_lut[256];

#if defined(__AMIGA__) && defined(__m68k__)
extern void aim_m68k_stamp_dab_row(AimPixel *dst, const uint8_t *dab,
                                   int32_t count, uint32_t color_rgba,
                                   uint32_t eff_op);
#endif

static inline uint32_t div255(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

static inline uint8_t color_luma(AimPixel c) {
    return (uint8_t)((54U * c.r + 183U * c.g + 19U * c.b + 128U) >> 8);
}

static inline uint32_t brush_rand(uint32_t *state) {
    uint32_t x = *state;
    if (x == 0U) x = 0xA5A55A5AU;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static int32_t brush_sin_q8(int32_t deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    int32_t sign = 1;
    if (deg >= 180) { deg -= 180; sign = -1; }
    if (deg > 90)   { deg = 180 - deg; }
    int32_t p = deg * (180 - deg);
    return sign * ((4 * p * 256) / (40500 - p));
}

const char *aim_brush_shape_name(AimBrushShape shape) {
    static const char *names[AIM_BRUSH_SHAPE_COUNT] = {
        "Round", "Calligraphy", "Square", "Chalk", "Star", "Splatter", "Custom Tip"
    };
    if ((int)shape < 0 || shape >= AIM_BRUSH_SHAPE_COUNT) return "Round";
    return names[shape];
}

void aim_brush_init(AimBrush *brush) {
    if (!brush) return;
    memset(brush, 0, sizeof(*brush));
    brush->diameter = 18;
    brush->hardness = 160;
    brush->opacity = 255;
    brush->flow = 255;
    brush->spacing_pct = 20;
    brush->shape = AIM_BRUSH_ROUND;
    brush->rotation_deg = 0;
    brush->scatter_pct = 0;
    brush->angle_jitter = 0;
    brush->size_jitter = 0;
    brush->opacity_jitter = 0;
    brush->rng_state = 0x12345678U;
}

void aim_brush_free(AimBrush *brush) {
    if (!brush) return;
    free(brush->dab_cache);
    free(brush->custom_tip);
    brush->dab_cache = NULL;
    brush->custom_tip = NULL;
    brush->cached_diameter = 0;
    brush->custom_w = 0;
    brush->custom_h = 0;
}

bool aim_brush_set_custom_tip(AimBrush *brush, const uint8_t *gray,
                              int32_t w, int32_t h, const char *name) {
    if (!brush || !gray || w < 1 || h < 1 || w > 512 || h > 512) return false;
    uint8_t *copy = (uint8_t *)malloc((size_t)w * (size_t)h);
    if (!copy) return false;
    memcpy(copy, gray, (size_t)w * (size_t)h);
    free(brush->custom_tip);
    brush->custom_tip = copy;
    brush->custom_w = w;
    brush->custom_h = h;
    brush->custom_gen++;
    brush->shape = AIM_BRUSH_CUSTOM;
    snprintf(brush->custom_name, sizeof(brush->custom_name), "%s",
             (name && name[0]) ? name : "Custom");
    return true;
}

static uint16_t abr_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t abr_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

/* Decode a single Photoshop .abr v1/v2 sampled brush block into grayscale tip */
static bool decode_abr_block(const uint8_t *data, size_t fsz, uint16_t ver,
                             size_t pos, uint32_t bsize,
                             uint8_t **out_tip, int32_t *out_w, int32_t *out_h,
                             char *out_name, size_t name_sz) {
    if (pos + bsize > fsz || bsize <= 32) return false;
    size_t p = pos + 6; /* misc(4) + spacing(2) */
    if (out_name && name_sz > 0) out_name[0] = '\0';
    if (ver == 2 && p + 4 <= pos + bsize) {
        uint32_t nlen = abr_be32(data + p);
        p += 4;
        if (p + (size_t)nlen * 2U > pos + bsize) return false;
        if (out_name && name_sz > 1 && nlen > 0) {
            size_t o = 0;
            for (uint32_t k = 0; k < nlen && o + 1 < name_sz; k++) {
                uint16_t ch = abr_be16(data + p + (size_t)k * 2U);
                if (ch == 0) break;
                out_name[o++] = (ch >= 32 && ch < 127) ? (char)ch : '_';
            }
            out_name[o] = '\0';
        }
        p += (size_t)nlen * 2U;
    }
    if (p + 1 + 8 + 16 + 3 > pos + bsize) return false;
    p += 1 + 8; /* antialias + short bounds */
    int32_t top    = (int32_t)abr_be32(data + p + 0);
    int32_t left   = (int32_t)abr_be32(data + p + 4);
    int32_t bottom = (int32_t)abr_be32(data + p + 8);
    int32_t right  = (int32_t)abr_be32(data + p + 12);
    p += 16;
    uint16_t depth = abr_be16(data + p);
    uint8_t  comp  = data[p + 2];
    p += 3;
    int32_t bw = right - left, bh = bottom - top;
    if (depth != 8 || bw < 2 || bh < 2 || bw > 512 || bh > 512) return false;

    if (out_w) *out_w = bw;
    if (out_h) *out_h = bh;
    if (!out_tip) return true; /* Header probe only */

    uint8_t *tip = (uint8_t *)calloc((size_t)bw * (size_t)bh, 1);
    if (!tip) return false;
    bool ok = false;
    if (comp == 0 && p + (size_t)bw * (size_t)bh <= pos + bsize) {
        memcpy(tip, data + p, (size_t)bw * (size_t)bh);
        ok = true;
    } else if (comp == 1 && p + (size_t)bh * 2U <= pos + bsize) {
        size_t rpos = p + (size_t)bh * 2U;
        ok = true;
        for (int32_t y = 0; y < bh && ok; y++) {
            int32_t x = 0;
            uint8_t *row = tip + (size_t)y * (size_t)bw;
            while (x < bw && rpos < pos + bsize) {
                int8_t n = (int8_t)data[rpos++];
                if (n >= 0) {
                    int32_t cnt = (int32_t)n + 1;
                    if (rpos + (size_t)cnt > pos + bsize) { ok = false; break; }
                    for (int32_t k = 0; k < cnt && x < bw; k++) row[x++] = data[rpos++];
                } else if (n != -128) {
                    int32_t cnt = 1 - (int32_t)n;
                    if (rpos >= pos + bsize) { ok = false; break; }
                    uint8_t v = data[rpos++];
                    for (int32_t k = 0; k < cnt && x < bw; k++) row[x++] = v;
                }
            }
        }
    }
    if (!ok) {
        free(tip);
        return false;
    }
    *out_tip = tip;
    return true;
}

bool aim_brush_abr_list(const char *path, AimAbrCatalog *out) {
    if (!path || !path[0] || !out) return false;
    memset(out, 0, sizeof(*out));
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    if (fsz < 32 || fsz > 4 * 1024 * 1024) { fclose(fp); return false; }
    fseek(fp, 0, SEEK_SET);
    uint8_t *data = (uint8_t *)malloc((size_t)fsz);
    if (!data || fread(data, 1, (size_t)fsz, fp) != (size_t)fsz) {
        free(data); fclose(fp); return false;
    }
    fclose(fp);

    uint16_t ver = abr_be16(data);
    uint16_t count = abr_be16(data + 2);
    if ((ver != 1 && ver != 2) || count == 0 || count > 2048) {
        free(data);
        return false;
    }
    out->version = ver;

    size_t pos = 4;
    for (uint16_t bi = 0; bi < count && pos + 6 <= (size_t)fsz && out->count < AIM_MAX_ABR_TIPS; bi++) {
        uint16_t btype = abr_be16(data + pos);
        uint32_t bsize = abr_be32(data + pos + 2);
        pos += 6;
        if (pos + bsize > (size_t)fsz) break;
        if (btype == 2) {
            int32_t bw = 0, bh = 0;
            char bname[32];
            if (decode_abr_block(data, (size_t)fsz, ver, pos, bsize, NULL, &bw, &bh, bname, sizeof(bname))) {
                AimAbrEntry *e = &out->entries[out->count];
                if (bname[0]) snprintf(e->name, sizeof(e->name), "%s", bname);
                else          snprintf(e->name, sizeof(e->name), "Tip #%u (%ux%u)",
                                       (unsigned)(out->count + 1) & 0xFFU,
                                       (unsigned)bw & 0x3FFU, (unsigned)bh & 0x3FFU);
                e->width = bw;
                e->height = bh;
                e->block_offset = (uint32_t)pos;
                e->block_size = bsize;
                out->count++;
            }
        }
        pos += bsize;
    }
    free(data);
    return out->count > 0;
}

bool aim_brush_load_abr_index(AimBrush *brush, const char *path, int32_t index) {
    if (!brush || !path || !path[0] || index < 0) return false;
    AimAbrCatalog cat;
    if (!aim_brush_abr_list(path, &cat) || index >= cat.count) return false;

    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    fseek(fp, 0, SEEK_END);
    long fsz = ftell(fp);
    if (fsz < 32 || fsz > 4 * 1024 * 1024) { fclose(fp); return false; }
    fseek(fp, 0, SEEK_SET);
    uint8_t *data = (uint8_t *)malloc((size_t)fsz);
    if (!data || fread(data, 1, (size_t)fsz, fp) != (size_t)fsz) {
        free(data); fclose(fp); return false;
    }
    fclose(fp);

    const AimAbrEntry *e = &cat.entries[index];
    uint8_t *tip = NULL;
    int32_t bw = 0, bh = 0;
    bool ok = decode_abr_block(data, (size_t)fsz, cat.version,
                               e->block_offset, e->block_size,
                               &tip, &bw, &bh, NULL, 0);
    free(data);
    if (!ok || !tip) return false;

    bool set_ok = aim_brush_set_custom_tip(brush, tip, bw, bh, e->name);
    free(tip);
    return set_ok;
}

static bool try_load_abr_tip(AimBrush *brush, const char *path) {
    return aim_brush_load_abr_index(brush, path, 0);
}

bool aim_brush_load_tip_file(AimBrush *brush, const char *path) {
    if (!brush || !path || !path[0]) return false;

    /* 1. Try Photoshop .abr sampled brush format first */
    if (try_load_abr_tip(brush, path)) return true;

    /* 2. Fall back to loading any image format (PNG/TGA/BMP/IFF/JPEG/PPM/.AIM) as a grayscale tip */
    AimDocument *doc = aim_io_load(path, NULL);
    if (!doc) return false;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    int32_t tw = doc->width, th = doc->height;
    int32_t max_dim = 128;
    int32_t out_w = tw, out_h = th;
    if (out_w > max_dim || out_h > max_dim) {
        if (out_w >= out_h) { out_h = (out_h * max_dim) / out_w; out_w = max_dim; }
        else                { out_w = (out_w * max_dim) / out_h; out_h = max_dim; }
        if (out_w < 2) out_w = 2;
        if (out_h < 2) out_h = 2;
    }

    size_t src_cnt = (size_t)tw * (size_t)th;
    uint8_t *src_gray = (uint8_t *)malloc(src_cnt);
    if (!src_gray) { aim_doc_destroy(doc); return false; }

    /* Detect whether image uses alpha transparency; if fully opaque, use inverted luminance (black=ink) */
    bool has_alpha = false;
    for (size_t i = 0; i < src_cnt; i++) {
        if (doc->composite[i].a < 250) { has_alpha = true; break; }
    }
    for (size_t i = 0; i < src_cnt; i++) {
        AimPixel p = doc->composite[i];
        src_gray[i] = has_alpha ? p.a : (uint8_t)(255U - color_luma(p));
    }
    aim_doc_destroy(doc);

    uint8_t *final_tip = src_gray;
    if (out_w != tw || out_h != th) {
        final_tip = (uint8_t *)malloc((size_t)out_w * (size_t)out_h);
        if (!final_tip) { free(src_gray); return false; }
        aim_math_get()->resize_u8_bilinear(final_tip, out_w, out_h, src_gray, tw, th);
        free(src_gray);
    }

    const char *base = strrchr(path, '/');
    if (!base) base = strrchr(path, ':');
    bool ok = aim_brush_set_custom_tip(brush, final_tip, out_w, out_h, base ? base + 1 : path);
    free(final_tip);
    return ok;
}

static void build_shaped_dab(AimBrush *brush) {
    int32_t d = brush->diameter;
    uint8_t *buf = brush->dab_cache;
    uint32_t flow = brush->flow;
    AimBrushShape sh = brush->shape;

    if (sh == AIM_BRUSH_CUSTOM && brush->custom_tip && brush->custom_w > 0 && brush->custom_h > 0) {
        aim_math_get()->resize_u8_bilinear(buf, d, d, brush->custom_tip, brush->custom_w, brush->custom_h);
        if (flow < 255U) {
            for (int32_t i = 0; i < d * d; i++) buf[i] = (uint8_t)div255((uint32_t)buf[i] * flow);
        }
        return;
    }

    if (sh == AIM_BRUSH_ROUND || sh == AIM_BRUSH_CUSTOM) {
        aim_math_get()->build_brush_dab(buf, d, brush->hardness, brush->flow);
        return;
    }

    memset(buf, 0, (size_t)d * (size_t)d);
    int32_t half = d / 2;
    int32_t rad = half > 0 ? half : 1;

    if (sh == AIM_BRUSH_SQUARE) {
        int32_t soft = ((255 - (int32_t)brush->hardness) * rad) / 255;
        for (int32_t y = 0; y < d; y++) {
            int32_t dy = y < (d - 1 - y) ? y : (d - 1 - y);
            for (int32_t x = 0; x < d; x++) {
                int32_t dx = x < (d - 1 - x) ? x : (d - 1 - x);
                int32_t edge = dx < dy ? dx : dy;
                uint32_t a = (soft > 0 && edge < soft) ? (uint32_t)(((edge + 1) * 255) / (soft + 1)) : 255U;
                buf[(size_t)y * (size_t)d + (size_t)x] = (uint8_t)div255(a * flow);
            }
        }
    } else if (sh == AIM_BRUSH_CALLIGRAPHY) {
        /* 45-degree slanted chisel nib (width = d, thickness = ~25% of d) */
        int32_t thick = d / 5;
        if (thick < 2) thick = 2;
        for (int32_t y = 0; y < d; y++) {
            int32_t dy = y - half;
            for (int32_t x = 0; x < d; x++) {
                int32_t dx = x - half;
                /* Rotated axes: u along 45 deg, v perpendicular */
                int32_t u = (dx + dy) * 181 >> 8;
                int32_t v = (dy - dx) * 181 >> 8;
                int32_t au = u < 0 ? -u : u;
                int32_t av = v < 0 ? -v : v;
                if (au <= rad && av <= thick) {
                    uint32_t a = 255U;
                    if (av == thick && brush->hardness < 240) a = 140U;
                    buf[(size_t)y * (size_t)d + (size_t)x] = (uint8_t)div255(a * flow);
                }
            }
        }
    } else if (sh == AIM_BRUSH_CHALK) {
        /* Soft round base modulated by deterministic dry-media charcoal grain */
        aim_math_get()->build_brush_dab(buf, d, brush->hardness, brush->flow);
        uint32_t rng = 0x51A7C3D1U ^ (uint32_t)d;
        for (int32_t y = 0; y < d; y++) {
            for (int32_t x = 0; x < d; x++) {
                uint8_t base = buf[(size_t)y * (size_t)d + (size_t)x];
                if (base == 0) continue;
                uint32_t g = brush_rand(&rng) & 255U;
                /* High-contrast paper tooth texture */
                uint32_t tooth = (g < 88U) ? 0U : ((g < 170U) ? 140U : 255U);
                buf[(size_t)y * (size_t)d + (size_t)x] = (uint8_t)div255((uint32_t)base * tooth);
            }
        }
    } else if (sh == AIM_BRUSH_STAR) {
        /* Crisp 5-point star / sparkle dab */
        for (int32_t y = 0; y < d; y++) {
            int32_t dy = y - half;
            for (int32_t x = 0; x < d; x++) {
                int32_t dx = x - half;
                int32_t r2 = dx * dx + dy * dy;
                if (r2 > rad * rad) continue;
                int32_t adx = dx < 0 ? -dx : dx;
                int32_t ady = dy < 0 ? -dy : dy;
                /* 4-point diamond sparkle + soft glow core */
                int32_t cross = (adx * ady) / (rad > 1 ? rad : 1);
                if (cross <= (rad / 6 + 1)) {
                    int32_t m = adx + ady;
                    int32_t a = (m < rad) ? (255 - (m * 210) / rad) : 45;
                    if (a < 0) a = 0;
                    buf[(size_t)y * (size_t)d + (size_t)x] = (uint8_t)div255((uint32_t)a * flow);
                }
            }
        }
    } else if (sh == AIM_BRUSH_SPLATTER) {
        /* Airbrush splatter cluster of organic paint droplets */
        uint32_t rng = 0x7731B92FU ^ (uint32_t)(d * 13);
        int32_t drops = 8 + d / 3;
        for (int32_t k = 0; k < drops; k++) {
            int32_t rx = (int32_t)(brush_rand(&rng) % (uint32_t)d) - half;
            int32_t ry = (int32_t)(brush_rand(&rng) % (uint32_t)d) - half;
            if (rx * rx + ry * ry > rad * rad) continue;
            int32_t dr = 1 + (int32_t)(brush_rand(&rng) % (uint32_t)(d / 7 + 2));
            int32_t cx = half + rx, cy = half + ry;
            for (int32_t yy = cy - dr; yy <= cy + dr; yy++) {
                if (yy < 0 || yy >= d) continue;
                for (int32_t xx = cx - dr; xx <= cx + dr; xx++) {
                    if (xx < 0 || xx >= d) continue;
                    if ((xx - cx) * (xx - cx) + (yy - cy) * (yy - cy) <= dr * dr) {
                        buf[(size_t)yy * (size_t)d + (size_t)xx] = (uint8_t)flow;
                    }
                }
            }
        }
    }
}

void aim_brush_ensure_cache(AimBrush *brush) {
    if (!brush) return;
    if (brush->diameter < 1) brush->diameter = 1;
    if (brush->diameter > 128) brush->diameter = 128;

    if (brush->dab_cache &&
        brush->cached_diameter == brush->diameter &&
        brush->cached_hardness == brush->hardness &&
        brush->cached_flow == brush->flow &&
        brush->cached_shape == brush->shape &&
        brush->cached_custom_gen == brush->custom_gen) {
        return;
    }

    free(brush->dab_cache);
    brush->dab_cache = (uint8_t *)malloc((size_t)brush->diameter * (size_t)brush->diameter);
    if (!brush->dab_cache) return;

    build_shaped_dab(brush);
    brush->cached_diameter = brush->diameter;
    brush->cached_hardness = brush->hardness;
    brush->cached_flow = brush->flow;
    brush->cached_shape = brush->shape;
    brush->cached_custom_gen = brush->custom_gen;
}

void aim_brush_render_preview(AimBrush *brush, AimPixel *buf, int32_t size, AimPixel fg_color) {
    if (!brush || !buf || size < 8) return;
    int32_t orig_d = brush->diameter;
    int32_t prev_d = size - 4;
    if (prev_d < 4) prev_d = 4;
    /* Scale small brushes proportionally, clamp large ones to fit preview box */
    int32_t draw_d = orig_d < prev_d ? orig_d : prev_d;
    if (draw_d < 3) draw_d = 3;

    brush->diameter = draw_d;
    aim_brush_ensure_cache(brush);
    uint8_t *dab = brush->dab_cache;
    int32_t half = draw_d / 2;
    int32_t ox = (size - draw_d) / 2;
    int32_t oy = (size - draw_d) / 2;

    bool do_rot = (brush->rotation_deg != 0 && brush->shape != AIM_BRUSH_ROUND);
    int32_t sn = do_rot ? brush_sin_q8(brush->rotation_deg) : 0;
    int32_t cs = do_rot ? brush_sin_q8(brush->rotation_deg + 90) : 256;

    AimPixel bg = aim_rgba(36, 39, 49, 255);
    AimPixel brd = aim_rgba(29, 32, 41, 255);
    for (int32_t y = 0; y < size; y++) {
        AimPixel *row = buf + (size_t)y * (size_t)size;
        for (int32_t x = 0; x < size; x++) {
            if (x == 0 || y == 0 || x == size - 1 || y == size - 1) {
                row[x] = brd;
                continue;
            }
            uint32_t a = 0;
            int32_t lx = x - ox;
            int32_t ly = y - oy;
            if (dab && lx >= 0 && ly >= 0 && lx < draw_d && ly < draw_d) {
                if (!do_rot) {
                    a = dab[(size_t)ly * (size_t)draw_d + (size_t)lx];
                } else {
                    int32_t rdx = lx - half;
                    int32_t rdy = ly - half;
                    int32_t sx = half + ((rdx * cs + rdy * sn) >> 8);
                    int32_t sy = half + ((-rdx * sn + rdy * cs) >> 8);
                    if (sx >= 0 && sy >= 0 && sx < draw_d && sy < draw_d) {
                        a = dab[(size_t)sy * (size_t)draw_d + (size_t)sx];
                    }
                }
            }
            if (a == 0U) {
                row[x] = bg;
            } else {
                uint32_t inv = 255U - a;
                row[x] = aim_rgba((uint8_t)div255(fg_color.r * a + bg.r * inv),
                                  (uint8_t)div255(fg_color.g * a + bg.g * inv),
                                  (uint8_t)div255(fg_color.b * a + bg.b * inv), 255);
            }
        }
    }

    brush->diameter = orig_d;
}

static AimRect stamp_dab_rotated(AimDocument *doc, AimBrush *brush,
                                 int32_t cx, int32_t cy, AimPixel color,
                                 bool erase, int32_t angle_deg) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !brush) return aim_rect_make(0, 0, 0, 0);
    if (layer->is_text_layer) aim_layer_rasterize(layer);

    aim_brush_ensure_cache(brush);
    if (!brush->dab_cache) return aim_rect_make(0, 0, 0, 0);

    int32_t d = brush->diameter;
    int32_t half = d / 2;
    int32_t x0 = cx - half;
    int32_t y0 = cy - half;

    AimRect clip = doc->quick_mask ? aim_rect_make(0, 0, doc->width, doc->height)
                                   : aim_doc_effective_clip(doc);
    AimRect dab_rect = aim_rect_make(x0, y0, d, d);
    AimRect target = aim_rect_intersect(dab_rect, clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);

    uint32_t eff_op = div255((uint32_t)color.a * (uint32_t)brush->opacity);
    if (eff_op == 0) return aim_rect_make(0, 0, 0, 0);

    bool edit_qmask = doc->quick_mask && (doc->sel_mask != NULL);
    bool edit_mask = !edit_qmask && layer->editing_mask && (layer->mask != NULL);
    if (!edit_qmask && !edit_mask && (layer->is_group || layer->adj_kind != AIM_ADJ_NONE)) {
        return aim_rect_make(0, 0, 0, 0);
    }
    if (!edit_qmask && !edit_mask && layer->is_text_layer) aim_layer_rasterize(layer);
    if (!edit_qmask) aim_doc_undo_touch_rect(doc, target);
    uint8_t mask_target = edit_qmask ? (erase ? 255 : color_luma(color))
                                     : (erase ? 0 : color_luma(color));
    bool do_rot = (angle_deg != 0 && brush->shape != AIM_BRUSH_ROUND);
    int32_t sn = do_rot ? brush_sin_q8(angle_deg) : 0;
    int32_t cs = do_rot ? brush_sin_q8(angle_deg + 90) : 256;

    /* Fast row-level path for standard painting (no mask/selection/rotation/erase/alpha-lock/dither) */
    if (!edit_qmask && !edit_mask && !erase && !layer->alpha_locked && !do_rot && !doc->has_selection &&
        !brush->pattern_dither) {
        int32_t rx0 = target.x;
        int32_t rx1 = target.x + target.w;
        if (rx0 < layer->offset_x) rx0 = layer->offset_x;
        if (rx1 > layer->offset_x + layer->width) rx1 = layer->offset_x + layer->width;
        int32_t ry0 = target.y;
        int32_t ry1 = target.y + target.h;
        if (ry0 < layer->offset_y) ry0 = layer->offset_y;
        if (ry1 > layer->offset_y + layer->height) ry1 = layer->offset_y + layer->height;
        int32_t rcount = rx1 - rx0;
        if (rcount > 0 && ry1 > ry0) {
#if defined(__AMIGA__) && defined(__m68k__)
            uint32_t color_rgba = ((uint32_t)color.r << 24) | ((uint32_t)color.g << 16) |
                                  ((uint32_t)color.b << 8)  | 0xFFU;
            for (int32_t y = ry0; y < ry1; y++) {
                AimPixel *dst_row = layer->pixels + (size_t)(y - layer->offset_y) * (size_t)layer->width
                                                  + (size_t)(rx0 - layer->offset_x);
                const uint8_t *dab_row = brush->dab_cache + (size_t)(y - y0) * (size_t)d
                                                          + (size_t)(rx0 - x0);
                aim_m68k_stamp_dab_row(dst_row, dab_row, rcount, color_rgba, eff_op);
            }
#else
            for (int32_t y = ry0; y < ry1; y++) {
                AimPixel *dst_row = layer->pixels + (size_t)(y - layer->offset_y) * (size_t)layer->width
                                                  + (size_t)(rx0 - layer->offset_x);
                const uint8_t *dab_row = brush->dab_cache + (size_t)(y - y0) * (size_t)d
                                                          + (size_t)(rx0 - x0);
                for (int32_t i = 0; i < rcount; i++) {
                    uint32_t mask_a = dab_row[i];
                    if (mask_a == 0U) continue;
                    uint32_t sa = (eff_op < 255U) ? div255(mask_a * eff_op) : mask_a;
                    if (sa == 0U) continue;
                    AimPixel *dst = &dst_row[i];
                    if (sa == 255U) {
                        dst->r = color.r; dst->g = color.g; dst->b = color.b; dst->a = 255U;
                        continue;
                    }
                    uint32_t da = dst->a;
                    if (da == 0U) {
                        dst->r = color.r; dst->g = color.g; dst->b = color.b; dst->a = (uint8_t)sa;
                    } else if (da == 255U) {
                        uint32_t inv_sa = 255U - sa;
                        dst->r = (uint8_t)div255(color.r * sa + dst->r * inv_sa);
                        dst->g = (uint8_t)div255(color.g * sa + dst->g * inv_sa);
                        dst->b = (uint8_t)div255(color.b * sa + dst->b * inv_sa);
                    } else {
                        uint32_t inv_sa = 255U - sa;
                        uint32_t w_d = div255(da * inv_sa);
                        uint32_t out_a = sa + w_d;
                        if (out_a == 1U) {
                            dst->r = color.r; dst->g = color.g; dst->b = color.b; dst->a = (uint8_t)sa;
                        } else if (out_a > 1U) {
                            uint32_t rec = aim_recip16_lut[out_a > 255U ? 255U : out_a];
                            dst->r = (uint8_t)(((color.r * sa + dst->r * w_d) * rec + 32768U) >> 16);
                            dst->g = (uint8_t)(((color.g * sa + dst->g * w_d) * rec + 32768U) >> 16);
                            dst->b = (uint8_t)(((color.b * sa + dst->b * w_d) * rec + 32768U) >> 16);
                            dst->a = out_a > 255U ? 255U : (uint8_t)out_a;
                        }
                    }
                }
            }
#endif
        }
        aim_doc_mark_dirty(doc, target);
        doc->modified = true;
        return target;
    }

    bool has_sel = !edit_qmask && doc->has_selection;
    for (int32_t y = target.y; y < target.y + target.h; y++) {
        int32_t ly = y - layer->offset_y;
        if (!edit_qmask && (ly < 0 || ly >= layer->height)) continue;
        const uint8_t *dab_row = brush->dab_cache + (size_t)(y - y0) * (size_t)d;
        AimPixel *pix_row = edit_qmask ? NULL : (layer->pixels + (size_t)ly * (size_t)layer->width);
        uint8_t  *msk_row = edit_mask  ? (layer->mask + (size_t)ly * (size_t)layer->width) : NULL;
        uint8_t  *qm_row  = edit_qmask ? (doc->sel_mask + (size_t)y * (size_t)doc->width) : NULL;

        for (int32_t x = target.x; x < target.x + target.w; x++) {
            int32_t lx = x - layer->offset_x;
            if (!edit_qmask && (lx < 0 || lx >= layer->width)) continue;

            uint32_t sel_a = has_sel ? aim_doc_sel_alpha_at(doc, x, y) : 255U;
            if (sel_a == 0U) continue;

            uint32_t mask_a;
            if (!do_rot) {
                mask_a = dab_row[x - x0];
            } else {
                int32_t rdx = (x - x0) - half;
                int32_t rdy = (y - y0) - half;
                int32_t sx = half + ((rdx * cs + rdy * sn) >> 8);
                int32_t sy = half + ((-rdx * sn + rdy * cs) >> 8);
                if (sx < 0 || sy < 0 || sx >= d || sy >= d) mask_a = 0U;
                else mask_a = brush->dab_cache[(size_t)sy * (size_t)d + (size_t)sx];
            }
            if (mask_a == 0U) continue;
            uint32_t sa = div255(mask_a * eff_op);
            if (sel_a < 255U) sa = div255(sa * sel_a);
            if (sa == 0U) continue;

            if (brush->pattern_dither) {
                static const uint8_t bayer4[16] = {
                     0,  8,  2, 10,
                    12,  4, 14,  6,
                     3, 11,  1,  9,
                    15,  7, 13,  5
                };
                uint32_t thresh = (uint32_t)bayer4[((y & 3) << 2) | (x & 3)] * 16U + 8U;
                if (sa <= thresh) continue;
                sa = 255U;
            }

            if (edit_qmask) {
                uint32_t cur = qm_row[x];
                uint32_t inv_sa = 255U - sa;
                qm_row[x] = (uint8_t)div255((uint32_t)mask_target * sa + cur * inv_sa);
                continue;
            }
            if (edit_mask) {
                uint32_t cur = msk_row[lx];
                uint32_t inv_sa = 255U - sa;
                msk_row[lx] = (uint8_t)div255((uint32_t)mask_target * sa + cur * inv_sa);
                continue;
            }

            AimPixel *dst = &pix_row[lx];
            if (erase) {
                if (layer->alpha_locked) continue;
                uint32_t keep = 255U - sa;
                dst->a = (uint8_t)div255((uint32_t)dst->a * keep);
                if (dst->a == 0) {
                    dst->r = dst->g = dst->b = 0;
                }
            } else if (layer->alpha_locked) {
                if (dst->a == 0) continue;
                uint32_t inv_sa = 255U - sa;
                dst->r = (uint8_t)div255(color.r * sa + dst->r * inv_sa);
                dst->g = (uint8_t)div255(color.g * sa + dst->g * inv_sa);
                dst->b = (uint8_t)div255(color.b * sa + dst->b * inv_sa);
            } else {
                uint32_t da = dst->a;
                if (da == 0U) {
                    dst->r = color.r;
                    dst->g = color.g;
                    dst->b = color.b;
                    dst->a = (uint8_t)sa;
                } else if (sa == 255U) {
                    dst->r = color.r;
                    dst->g = color.g;
                    dst->b = color.b;
                    dst->a = 255U;
                } else if (da == 255U) {
                    uint32_t inv_sa = 255U - sa;
                    dst->r = (uint8_t)div255(color.r * sa + dst->r * inv_sa);
                    dst->g = (uint8_t)div255(color.g * sa + dst->g * inv_sa);
                    dst->b = (uint8_t)div255(color.b * sa + dst->b * inv_sa);
                } else {
                    uint32_t inv_sa = 255U - sa;
                    uint32_t w_d = div255(da * inv_sa);
                    uint32_t out_a = sa + w_d;
                    if (out_a == 1U) {
                        dst->r = color.r;
                        dst->g = color.g;
                        dst->b = color.b;
                        dst->a = (uint8_t)sa;
                    } else if (out_a > 1U) {
                        uint32_t rec = aim_recip16_lut[out_a > 255U ? 255U : out_a];
                        dst->r = (uint8_t)(((color.r * sa + dst->r * w_d) * rec + 32768U) >> 16);
                        dst->g = (uint8_t)(((color.g * sa + dst->g * w_d) * rec + 32768U) >> 16);
                        dst->b = (uint8_t)(((color.b * sa + dst->b * w_d) * rec + 32768U) >> 16);
                        dst->a = out_a > 255U ? 255U : (uint8_t)out_a;
                    }
                }
            }
        }
    }

    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_stamp_dab(AimDocument *doc, AimBrush *brush,
                           int32_t cx, int32_t cy, AimPixel color, bool erase) {
    if (!brush) return aim_rect_make(0, 0, 0, 0);
    int32_t sx = cx, sy = cy, ang = brush->rotation_deg;
    if (brush->scatter_pct > 0) {
        int32_t max_off = (brush->diameter * (int32_t)brush->scatter_pct) / 100;
        if (max_off > 0) {
            int32_t span = max_off * 2 + 1;
            sx += (int32_t)(brush_rand(&brush->rng_state) % (uint32_t)span) - max_off;
            sy += (int32_t)(brush_rand(&brush->rng_state) % (uint32_t)span) - max_off;
        }
    }
    if (brush->angle_jitter > 0 && brush->shape != AIM_BRUSH_ROUND) {
        int32_t max_a = ((int32_t)brush->angle_jitter * 180) / 100;
        if (max_a > 0) {
            int32_t span = max_a * 2 + 1;
            ang += (int32_t)(brush_rand(&brush->rng_state) % (uint32_t)span) - max_a;
        }
    }
    int32_t orig_d = brush->diameter;
    uint8_t orig_op = brush->opacity;
    if (brush->size_jitter > 0 && orig_d > 2) {
        uint32_t r = brush_rand(&brush->rng_state) % 101U;
        uint32_t scale = 100U - ((uint32_t)brush->size_jitter * r) / 100U;
        int32_t nd = (orig_d * (int32_t)scale) / 100;
        if (nd < 1) nd = 1;
        brush->diameter = nd;
    }
    if (brush->opacity_jitter > 0 && orig_op > 8) {
        uint32_t r = brush_rand(&brush->rng_state) % 101U;
        uint32_t scale = 100U - ((uint32_t)brush->opacity_jitter * r) / 100U;
        uint32_t nop = ((uint32_t)orig_op * scale) / 100U;
        if (nop < 4U) nop = 4U;
        brush->opacity = (uint8_t)nop;
    }
    AimRect dirty = stamp_dab_rotated(doc, brush, sx, sy, color, erase, ang);
    brush->diameter = orig_d;
    brush->opacity = orig_op;
    return dirty;
}

AimRect aim_tool_stroke_line(AimDocument *doc, AimBrush *brush,
                             int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                             AimPixel color, bool erase) {
    if (!doc || !brush) return aim_rect_make(0, 0, 0, 0);
    int32_t dx = x1 - x0;
    int32_t dy = y1 - y0;
    int32_t adx = dx < 0 ? -dx : dx;
    int32_t ady = dy < 0 ? -dy : dy;
    int32_t dist = adx > ady ? adx : ady;

    int32_t step = (brush->diameter * brush->spacing_pct) / 100;
    if (step < 1) step = 1;

    AimRect dirty = aim_rect_make(0, 0, 0, 0);
    if (dist == 0) {
        return aim_tool_stamp_dab(doc, brush, x0, y0, color, erase);
    }

    int32_t nsteps = dist / step;
    if (nsteps < 1) nsteps = 1;
    for (int32_t i = 0; i <= nsteps; i++) {
        int32_t px = x0 + (dx * i) / nsteps;
        int32_t py = y0 + (dy * i) / nsteps;
        AimRect r = aim_tool_stamp_dab(doc, brush, px, py, color, erase);
        dirty = aim_rect_union(dirty, r);
    }
    return dirty;
}

static bool pixel_matches(AimPixel a, AimPixel b, uint8_t tol) {
    int32_t dr = (int32_t)a.r - (int32_t)b.r; if (dr < 0) dr = -dr;
    int32_t dg = (int32_t)a.g - (int32_t)b.g; if (dg < 0) dg = -dg;
    int32_t db = (int32_t)a.b - (int32_t)b.b; if (db < 0) db = -db;
    int32_t da = (int32_t)a.a - (int32_t)b.a; if (da < 0) da = -da;
    return dr <= tol && dg <= tol && db <= tol && da <= tol;
}

AimRect aim_tool_flood_fill(AimDocument *doc, int32_t x, int32_t y,
                            AimPixel color, uint8_t tolerance) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return aim_rect_make(0, 0, 0, 0);

    AimRect clip = aim_doc_effective_clip(doc);
    if (x < clip.x || y < clip.y || x >= clip.x + clip.w || y >= clip.y + clip.h) {
        return aim_rect_make(0, 0, 0, 0);
    }
    if (aim_doc_sel_alpha_at(doc, x, y) == 0) return aim_rect_make(0, 0, 0, 0);

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    if (!edit_mask && layer->is_text_layer) aim_layer_rasterize(layer);
    uint8_t mask_fill = color_luma(color);
    uint8_t seed_mask = 0;
    AimPixel seed = aim_rgba(0, 0, 0, 0);

    if (edit_mask) {
        if (!aim_layer_get_mask(layer, x, y, &seed_mask)) return aim_rect_make(0, 0, 0, 0);
        if (seed_mask == mask_fill) return aim_rect_make(0, 0, 0, 0);
    } else {
        if (!aim_layer_get_pixel(layer, x, y, &seed)) return aim_rect_make(0, 0, 0, 0);
        if (seed.r == color.r && seed.g == color.g && seed.b == color.b && seed.a == color.a) {
            return aim_rect_make(0, 0, 0, 0);
        }
    }

    size_t mask_sz = (size_t)clip.w * (size_t)clip.h;
    uint8_t *visited = (uint8_t *)calloc(mask_sz, 1);
    int32_t *stack_x = (int32_t *)malloc(mask_sz * sizeof(int32_t));
    int32_t *stack_y = (int32_t *)malloc(mask_sz * sizeof(int32_t));
    if (!visited || !stack_x || !stack_y) {
        free(visited); free(stack_x); free(stack_y);
        return aim_rect_make(0, 0, 0, 0);
    }

    size_t sp = 0;
    stack_x[sp] = x; stack_y[sp] = y; sp++;
    visited[(size_t)(y - clip.y) * (size_t)clip.w + (size_t)(x - clip.x)] = 1;

    int32_t min_x = x, max_x = x, min_y = y, max_y = y;

    while (sp > 0) {
        sp--;
        int32_t cx = stack_x[sp];
        int32_t cy = stack_y[sp];

        uint32_t sel_a = aim_doc_sel_alpha_at(doc, cx, cy);
        if (edit_mask) {
            uint8_t old_m = 0;
            aim_layer_get_mask(layer, cx, cy, &old_m);
            uint8_t nv = (sel_a == 255U) ? mask_fill : (uint8_t)div255(mask_fill * sel_a + old_m * (255U - sel_a));
            aim_layer_set_mask(layer, cx, cy, nv);
        } else {
            if (sel_a == 255U) {
                aim_layer_set_pixel(layer, cx, cy, color);
            } else {
                AimPixel old_p = aim_rgba(0, 0, 0, 0);
                aim_layer_get_pixel(layer, cx, cy, &old_p);
                uint32_t inv = 255U - sel_a;
                AimPixel blended = aim_rgba(
                    (uint8_t)div255(color.r * sel_a + old_p.r * inv),
                    (uint8_t)div255(color.g * sel_a + old_p.g * inv),
                    (uint8_t)div255(color.b * sel_a + old_p.b * inv),
                    (uint8_t)div255(color.a * sel_a + old_p.a * inv));
                aim_layer_set_pixel(layer, cx, cy, blended);
            }
        }
        if (cx < min_x) min_x = cx;
        if (cx > max_x) max_x = cx;
        if (cy < min_y) min_y = cy;
        if (cy > max_y) max_y = cy;

        const int32_t nx[4] = { cx - 1, cx + 1, cx, cx };
        const int32_t ny[4] = { cy, cy, cy - 1, cy + 1 };
        for (int k = 0; k < 4; k++) {
            int32_t px = nx[k], py = ny[k];
            if (px < clip.x || py < clip.y || px >= clip.x + clip.w || py >= clip.y + clip.h) continue;
            if (aim_doc_sel_alpha_at(doc, px, py) == 0) continue;
            size_t idx = (size_t)(py - clip.y) * (size_t)clip.w + (size_t)(px - clip.x);
            if (visited[idx]) continue;

            if (edit_mask) {
                uint8_t cm = 0;
                if (!aim_layer_get_mask(layer, px, py, &cm)) continue;
                int32_t dm = (int32_t)cm - (int32_t)seed_mask;
                if (dm < 0) dm = -dm;
                if (dm > tolerance) continue;
            } else {
                AimPixel cur;
                if (!aim_layer_get_pixel(layer, px, py, &cur)) continue;
                if (!pixel_matches(cur, seed, tolerance)) continue;
            }

            visited[idx] = 1;
            stack_x[sp] = px; stack_y[sp] = py; sp++;
        }
    }

    free(visited);
    free(stack_x);
    free(stack_y);

    AimRect dirty = aim_rect_make(min_x, min_y, max_x - min_x + 1, max_y - min_y + 1);
    aim_doc_mark_dirty(doc, dirty);
    doc->modified = true;
    return dirty;
}

AimRect aim_tool_draw_line_shape(AimDocument *doc, AimBrush *brush,
                                 int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                 AimPixel color) {
    return aim_tool_stroke_line(doc, brush, x0, y0, x1, y1, color, false);
}

AimRect aim_tool_draw_rect_shape(AimDocument *doc, AimRect rect,
                                 AimPixel color, bool filled, int32_t border_px) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return aim_rect_make(0, 0, 0, 0);

    if (rect.w < 0) { rect.x += rect.w; rect.w = -rect.w; }
    if (rect.h < 0) { rect.y += rect.h; rect.h = -rect.h; }
    AimRect clip = aim_doc_effective_clip(doc);
    AimRect target = aim_rect_intersect(rect, clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);
    if (border_px < 1) border_px = 1;

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    if (!edit_mask && layer->is_text_layer) aim_layer_rasterize(layer);
    uint8_t mv = color_luma(color);

    for (int32_t y = target.y; y < target.y + target.h; y++) {
        for (int32_t x = target.x; x < target.x + target.w; x++) {
            if (aim_doc_sel_alpha_at(doc, x, y) == 0) continue;
            bool on_border = (x < rect.x + border_px) || (x >= rect.x + rect.w - border_px) ||
                             (y < rect.y + border_px) || (y >= rect.y + rect.h - border_px);
            if (filled || on_border) {
                if (edit_mask) aim_layer_set_mask(layer, x, y, mv);
                else aim_layer_set_pixel(layer, x, y, color);
            }
        }
    }

    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_draw_ellipse_shape(AimDocument *doc, AimRect rect,
                                    AimPixel color, bool filled, int32_t border_px) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return aim_rect_make(0, 0, 0, 0);

    if (rect.w < 0) { rect.x += rect.w; rect.w = -rect.w; }
    if (rect.h < 0) { rect.y += rect.h; rect.h = -rect.h; }
    if (rect.w < 2 || rect.h < 2) return aim_rect_make(0, 0, 0, 0);
    AimRect clip = aim_doc_effective_clip(doc);
    AimRect target = aim_rect_intersect(rect, clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);
    if (border_px < 1) border_px = 1;

    int64_t cx2 = (int64_t)rect.x * 2 + rect.w - 1;
    int64_t cy2 = (int64_t)rect.y * 2 + rect.h - 1;
    int64_t rw = rect.w, rh = rect.h;
    int64_t rw2 = rw * rw, rh2 = rh * rh, rhs = rw2 * rh2;

    int64_t irw = rw - border_px * 2;
    int64_t irh = rh - border_px * 2;
    int64_t irw2 = irw > 0 ? irw * irw : 0;
    int64_t irh2 = irh > 0 ? irh * irh : 0;
    int64_t irhs = irw2 * irh2;

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    if (!edit_mask && layer->is_text_layer) aim_layer_rasterize(layer);
    uint8_t mv = color_luma(color);

    for (int32_t y = target.y; y < target.y + target.h; y++) {
        int64_t dy = (int64_t)y * 2 - cy2;
        int64_t dy2 = dy * dy;
        for (int32_t x = target.x; x < target.x + target.w; x++) {
            if (aim_doc_sel_alpha_at(doc, x, y) == 0) continue;
            int64_t dx = (int64_t)x * 2 - cx2;
            int64_t dx2 = dx * dx;
            if (dx2 * rh2 + dy2 * rw2 > rhs) continue;
            if (!filled && irw > 0 && irh > 0) {
                if (dx2 * irh2 + dy2 * irw2 < irhs) continue;
            }
            if (edit_mask) aim_layer_set_mask(layer, x, y, mv);
            else aim_layer_set_pixel(layer, x, y, color);
        }
    }

    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_gradient(AimDocument *doc,
                          int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                          AimPixel c0, AimPixel c1,
                          AimGradientType type, AimGradientMode mode, bool dither) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return aim_rect_make(0, 0, 0, 0);

    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return aim_rect_make(0, 0, 0, 0);

    if (mode == AIM_GRAD_FG_TRANSPARENT) {
        c1 = aim_rgba(c0.r, c0.g, c0.b, 0);
    }

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *gbuf = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!gbuf) return aim_rect_make(0, 0, 0, 0);

    const AimMathOps *ops = aim_math_get();
    ops->render_gradient(gbuf, r.w, r.h,
                         x0 - r.x, y0 - r.y, x1 - r.x, y1 - r.y,
                         c0, c1, type, dither);

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    if (!edit_mask && layer->is_text_layer) aim_layer_rasterize(layer);

    for (int32_t y = 0; y < r.h; y++) {
        int32_t dy = r.y + y;
        int32_t ly = dy - layer->offset_y;
        if (ly < 0 || ly >= layer->height) continue;
        const AimPixel *grow = gbuf + (size_t)y * (size_t)r.w;

        for (int32_t x = 0; x < r.w; x++) {
            int32_t dx = r.x + x;
            int32_t lx = dx - layer->offset_x;
            if (lx < 0 || lx >= layer->width) continue;

            uint32_t sel_a = aim_doc_sel_alpha_at(doc, dx, dy);
            if (sel_a == 0U) continue;

            AimPixel gp = grow[x];
            if (edit_mask) {
                uint32_t sa = div255((uint32_t)gp.a * sel_a);
                if (sa == 0U) continue;
                uint8_t mv = color_luma(gp);
                uint8_t old_m = layer->mask[(size_t)ly * (size_t)layer->width + (size_t)lx];
                layer->mask[(size_t)ly * (size_t)layer->width + (size_t)lx] =
                    (uint8_t)div255((uint32_t)mv * sa + (uint32_t)old_m * (255U - sa));
                continue;
            }

            uint32_t sa = div255((uint32_t)gp.a * sel_a);
            if (sa == 0U) continue;

            AimPixel *dst = &layer->pixels[(size_t)ly * (size_t)layer->width + (size_t)lx];
            if (layer->alpha_locked) {
                if (dst->a == 0) continue;
                uint32_t inv_sa = 255U - sa;
                dst->r = (uint8_t)div255(gp.r * sa + dst->r * inv_sa);
                dst->g = (uint8_t)div255(gp.g * sa + dst->g * inv_sa);
                dst->b = (uint8_t)div255(gp.b * sa + dst->b * inv_sa);
            } else {
                AimPixel src_px = aim_rgba(gp.r, gp.g, gp.b, (uint8_t)sa);
                ops->blend_row(dst, &src_px, NULL, 1, AIM_BLEND_NORMAL, 255);
            }
        }
    }

    free(gbuf);
    aim_doc_mark_dirty(doc, r);
    doc->modified = true;
    return r;
}

AimRect aim_tool_clone_dab(AimDocument *doc, AimBrush *brush,
                           int32_t dst_x, int32_t dst_y,
                           int32_t src_x, int32_t src_y) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !brush) return aim_rect_make(0, 0, 0, 0);
    if (layer->is_text_layer) aim_layer_rasterize(layer);

    aim_brush_ensure_cache(brush);
    if (!brush->dab_cache) return aim_rect_make(0, 0, 0, 0);

    int32_t d = brush->diameter;
    int32_t half = d / 2;
    int32_t dx0 = dst_x - half;
    int32_t dy0 = dst_y - half;

    AimRect clip = aim_doc_effective_clip(doc);
    AimRect target = aim_rect_intersect(aim_rect_make(dx0, dy0, d, d), clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);
    aim_doc_undo_touch_rect(doc, target);

    /* Snapshot source patch first so overlapping clone strokes don't feedback-smear */
    AimPixel *patch = (AimPixel *)calloc((size_t)d * (size_t)d, sizeof(AimPixel));
    if (!patch) return aim_rect_make(0, 0, 0, 0);

    int32_t sx0 = src_x - half;
    int32_t sy0 = src_y - half;
    for (int32_t j = 0; j < d; j++) {
        for (int32_t i = 0; i < d; i++) {
            AimPixel sp = aim_rgba(0, 0, 0, 0);
            aim_layer_get_pixel(layer, sx0 + i, sy0 + j, &sp);
            patch[(size_t)j * (size_t)d + (size_t)i] = sp;
        }
    }

    const AimMathOps *ops = aim_math_get();
    for (int32_t y = target.y; y < target.y + target.h; y++) {
        int32_t ly = y - layer->offset_y;
        if (ly < 0 || ly >= layer->height) continue;
        int32_t j = y - dy0;
        const uint8_t *dab_row = brush->dab_cache + (size_t)j * (size_t)d;
        const AimPixel *prow = patch + (size_t)j * (size_t)d;
        AimPixel *drow = layer->pixels + (size_t)ly * (size_t)layer->width;

        for (int32_t x = target.x; x < target.x + target.w; x++) {
            int32_t lx = x - layer->offset_x;
            if (lx < 0 || lx >= layer->width) continue;
            uint32_t sel_a = aim_doc_sel_alpha_at(doc, x, y);
            if (sel_a == 0U) continue;

            int32_t i = x - dx0;
            AimPixel sp = prow[i];
            if (sp.a == 0) continue;
            uint32_t ma = div255((uint32_t)dab_row[i] * (uint32_t)brush->opacity);
            if (sel_a < 255U) ma = div255(ma * sel_a);
            if (ma == 0U) continue;

            AimPixel *dst = &drow[lx];
            if (layer->alpha_locked) {
                if (dst->a == 0) continue;
                uint32_t eff = div255((uint32_t)sp.a * ma);
                uint32_t inv = 255U - eff;
                dst->r = (uint8_t)div255(sp.r * eff + dst->r * inv);
                dst->g = (uint8_t)div255(sp.g * eff + dst->g * inv);
                dst->b = (uint8_t)div255(sp.b * eff + dst->b * inv);
            } else {
                ops->blend_row(dst, &sp, NULL, 1, AIM_BLEND_NORMAL, (uint8_t)ma);
            }
        }
    }

    free(patch);
    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_clone_stroke(AimDocument *doc, AimBrush *brush,
                              int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                              int32_t offset_x, int32_t offset_y) {
    if (!doc || !brush) return aim_rect_make(0, 0, 0, 0);
    int32_t dx = x1 - x0, dy = y1 - y0;
    int32_t adx = dx < 0 ? -dx : dx;
    int32_t ady = dy < 0 ? -dy : dy;
    int32_t dist = adx > ady ? adx : ady;
    int32_t step = (brush->diameter * brush->spacing_pct) / 100;
    if (step < 1) step = 1;

    AimRect dirty = aim_rect_make(0, 0, 0, 0);
    int32_t nsteps = (dist == 0) ? 0 : (dist / step);
    if (dist > 0 && nsteps < 1) nsteps = 1;
    for (int32_t i = 0; i <= nsteps; i++) {
        int32_t px = (nsteps == 0) ? x0 : (x0 + (dx * i) / nsteps);
        int32_t py = (nsteps == 0) ? y0 : (y0 + (dy * i) / nsteps);
        AimRect r = aim_tool_clone_dab(doc, brush, px, py, px + offset_x, py + offset_y);
        dirty = aim_rect_union(dirty, r);
    }
    return dirty;
}

/* ---------- Smudge Tool ---------- */
void aim_smudge_init(AimSmudgeState *sm) {
    if (!sm) return;
    memset(sm, 0, sizeof(*sm));
}

void aim_smudge_free(AimSmudgeState *sm) {
    if (!sm) return;
    free(sm->pickup);
    memset(sm, 0, sizeof(*sm));
}

void aim_tool_smudge_begin(AimDocument *doc, AimBrush *brush, AimSmudgeState *sm,
                           int32_t cx, int32_t cy) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || !brush || !sm) return;

    aim_brush_ensure_cache(brush);
    int32_t d = brush->diameter;
    if (sm->diameter != d || !sm->pickup) {
        free(sm->pickup);
        sm->pickup = (AimPixel *)calloc((size_t)d * (size_t)d, sizeof(AimPixel));
        sm->diameter = sm->pickup ? d : 0;
    }
    if (!sm->pickup) { sm->active = false; return; }

    int32_t x0 = cx - d / 2;
    int32_t y0 = cy - d / 2;
    for (int32_t j = 0; j < d; j++) {
        for (int32_t i = 0; i < d; i++) {
            AimPixel p = aim_rgba(0, 0, 0, 0);
            aim_layer_get_pixel(layer, x0 + i, y0 + j, &p);
            sm->pickup[(size_t)j * (size_t)d + (size_t)i] = p;
        }
    }
    sm->active = true;
}

static AimRect smudge_step_dab(AimDocument *doc, AimBrush *brush, AimSmudgeState *sm,
                               int32_t cx, int32_t cy, uint8_t strength) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !sm || !sm->active || !sm->pickup || !brush->dab_cache) {
        return aim_rect_make(0, 0, 0, 0);
    }
    if (layer->is_text_layer) aim_layer_rasterize(layer);
    int32_t d = sm->diameter;
    if (d != brush->diameter) return aim_rect_make(0, 0, 0, 0);

    int32_t x0 = cx - d / 2;
    int32_t y0 = cy - d / 2;
    AimRect clip = aim_doc_effective_clip(doc);
    AimRect target = aim_rect_intersect(aim_rect_make(x0, y0, d, d), clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);
    aim_doc_undo_touch_rect(doc, target);

    for (int32_t y = target.y; y < target.y + target.h; y++) {
        int32_t ly = y - layer->offset_y;
        if (ly < 0 || ly >= layer->height) continue;
        int32_t j = y - y0;
        const uint8_t *dab_row = brush->dab_cache + (size_t)j * (size_t)d;
        AimPixel *prow = sm->pickup + (size_t)j * (size_t)d;
        AimPixel *drow = layer->pixels + (size_t)ly * (size_t)layer->width;

        for (int32_t x = target.x; x < target.x + target.w; x++) {
            int32_t lx = x - layer->offset_x;
            if (lx < 0 || lx >= layer->width) continue;
            uint32_t sel_a = aim_doc_sel_alpha_at(doc, x, y);
            if (sel_a == 0U) continue;

            int32_t i = x - x0;
            uint32_t w = div255((uint32_t)dab_row[i] * (uint32_t)strength);
            if (sel_a < 255U) w = div255(w * sel_a);
            if (w == 0U) continue;

            AimPixel *dst = &drow[lx];
            AimPixel *pk  = &prow[i];
            uint32_t inv_w = 255U - w;

            /* Blend pickup into canvas pixel */
            AimPixel out;
            out.r = (uint8_t)div255((uint32_t)pk->r * w + (uint32_t)dst->r * inv_w);
            out.g = (uint8_t)div255((uint32_t)pk->g * w + (uint32_t)dst->g * inv_w);
            out.b = (uint8_t)div255((uint32_t)pk->b * w + (uint32_t)dst->b * inv_w);
            out.a = layer->alpha_locked
                    ? dst->a
                    : (uint8_t)div255((uint32_t)pk->a * w + (uint32_t)dst->a * inv_w);

            *dst = out;
            /* Refresh pickup buffer slightly toward new pixel so paint gradually fades */
            *pk = out;
        }
    }

    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_smudge_stroke(AimDocument *doc, AimBrush *brush, AimSmudgeState *sm,
                               int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                               uint8_t strength) {
    if (!doc || !brush || !sm || !sm->active) return aim_rect_make(0, 0, 0, 0);
    int32_t dx = x1 - x0, dy = y1 - y0;
    int32_t adx = dx < 0 ? -dx : dx;
    int32_t ady = dy < 0 ? -dy : dy;
    int32_t dist = adx > ady ? adx : ady;
    if (dist == 0) return aim_rect_make(0, 0, 0, 0);

    int32_t step = brush->diameter / 5;
    if (step < 1) step = 1;
    int32_t nsteps = dist / step;
    if (nsteps < 1) nsteps = 1;

    AimRect dirty = aim_rect_make(0, 0, 0, 0);
    for (int32_t i = 1; i <= nsteps; i++) {
        int32_t px = x0 + (dx * i) / nsteps;
        int32_t py = y0 + (dy * i) / nsteps;
        AimRect r = smudge_step_dab(doc, brush, sm, px, py, strength);
        dirty = aim_rect_union(dirty, r);
    }
    return dirty;
}

/* ---------- Multi-Stop Gradient Ramp Engine ---------- */

static uint32_t isqrt_t(uint32_t n) {
    uint32_t res = 0, bit = 1U << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= res + bit) { n -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return res;
}

static const uint8_t BAYER4_T[4][4] = {
    {  0,  8,  2, 10 },
    { 12,  4, 14,  6 },
    {  3, 11,  1,  9 },
    { 15,  7, 13,  5 }
};

const char *aim_grad_preset_name(int32_t preset_idx) {
    static const char *names[AIM_GRAD_PRESET_COUNT] = {
        "Rainbow", "Sunset", "Amiga Copper", "Chrome", "Boing Red/Wht", "Fade Out"
    };
    if (preset_idx < 0 || preset_idx >= AIM_GRAD_PRESET_COUNT) return "Rainbow";
    return names[preset_idx];
}

void aim_grad_ramp_sort(AimGradientRamp *ramp) {
    if (!ramp) return;
    if (ramp->count < 2) return;
    if (ramp->count > AIM_MAX_GRAD_STOPS) ramp->count = AIM_MAX_GRAD_STOPS;
    for (int32_t i = 1; i < ramp->count; i++) {
        AimGradStop key = ramp->stops[i];
        int32_t j = i - 1;
        while (j >= 0 && ramp->stops[j].pos > key.pos) {
            ramp->stops[j + 1] = ramp->stops[j];
            j--;
        }
        ramp->stops[j + 1] = key;
    }
}

void aim_grad_ramp_preset(AimGradientRamp *ramp, int32_t preset_idx, AimPixel fg, AimPixel bg) {
    if (!ramp) return;
    memset(ramp, 0, sizeof(*ramp));
    snprintf(ramp->name, sizeof(ramp->name), "%s", aim_grad_preset_name(preset_idx));
    switch (preset_idx) {
    case 0: /* Rainbow */
        ramp->count = 6;
        ramp->stops[0] = (AimGradStop){   0, aim_rgba(235,  45,  45, 255) };
        ramp->stops[1] = (AimGradStop){  51, aim_rgba(245, 196,  38, 255) };
        ramp->stops[2] = (AimGradStop){ 102, aim_rgba( 52, 204,  88, 255) };
        ramp->stops[3] = (AimGradStop){ 153, aim_rgba( 42, 192, 232, 255) };
        ramp->stops[4] = (AimGradStop){ 204, aim_rgba( 68,  92, 232, 255) };
        ramp->stops[5] = (AimGradStop){ 255, aim_rgba(196,  52, 224, 255) };
        break;
    case 1: /* Sunset */
        ramp->count = 4;
        ramp->stops[0] = (AimGradStop){   0, aim_rgba( 28,  18,  68, 255) };
        ramp->stops[1] = (AimGradStop){  96, aim_rgba(168,  42, 108, 255) };
        ramp->stops[2] = (AimGradStop){ 184, aim_rgba(244, 118,  52, 255) };
        ramp->stops[3] = (AimGradStop){ 255, aim_rgba(255, 228, 128, 255) };
        break;
    case 2: /* Amiga Copper */
        ramp->count = 5;
        ramp->stops[0] = (AimGradStop){   0, aim_rgba( 12,  16,  56, 255) };
        ramp->stops[1] = (AimGradStop){  80, aim_rgba( 40, 124, 214, 255) };
        ramp->stops[2] = (AimGradStop){ 128, aim_rgba(240, 248, 255, 255) };
        ramp->stops[3] = (AimGradStop){ 176, aim_rgba(220,  96,  28, 255) };
        ramp->stops[4] = (AimGradStop){ 255, aim_rgba( 48,  16,  12, 255) };
        break;
    case 3: /* Chrome */
        ramp->count = 5;
        ramp->stops[0] = (AimGradStop){   0, aim_rgba( 32,  48,  84, 255) };
        ramp->stops[1] = (AimGradStop){ 112, aim_rgba(232, 242, 255, 255) };
        ramp->stops[2] = (AimGradStop){ 128, aim_rgba( 54,  40,  28, 255) };
        ramp->stops[3] = (AimGradStop){ 178, aim_rgba(218, 168, 112, 255) };
        ramp->stops[4] = (AimGradStop){ 255, aim_rgba(255, 252, 244, 255) };
        break;
    case 4: /* Boing Red/White */
        ramp->count = 4;
        ramp->stops[0] = (AimGradStop){   0, aim_rgba(218,  28,  32, 255) };
        ramp->stops[1] = (AimGradStop){  86, aim_rgba(252, 252, 252, 255) };
        ramp->stops[2] = (AimGradStop){ 170, aim_rgba(218,  28,  32, 255) };
        ramp->stops[3] = (AimGradStop){ 255, aim_rgba(128,  12,  18, 255) };
        break;
    default: /* Fade Out (uses FG -> BG with opacity ramp) */
        ramp->count = 3;
        ramp->stops[0] = (AimGradStop){   0, aim_rgba(fg.r, fg.g, fg.b, 255) };
        ramp->stops[1] = (AimGradStop){ 140, aim_rgba(bg.r, bg.g, bg.b, 180) };
        ramp->stops[2] = (AimGradStop){ 255, aim_rgba(bg.r, bg.g, bg.b,   0) };
        break;
    }
}

AimPixel aim_grad_ramp_sample(const AimGradientRamp *ramp, uint8_t t) {
    if (!ramp || ramp->count <= 0) return aim_rgba(0, 0, 0, 255);
    if (ramp->count == 1 || t <= ramp->stops[0].pos) return ramp->stops[0].color;
    if (t >= ramp->stops[ramp->count - 1].pos) return ramp->stops[ramp->count - 1].color;

    for (int32_t i = 0; i < ramp->count - 1; i++) {
        uint8_t p0 = ramp->stops[i].pos;
        uint8_t p1 = ramp->stops[i + 1].pos;
        if (t >= p0 && t <= p1) {
            if (p1 <= p0) return ramp->stops[i].color;
            uint32_t span = (uint32_t)(p1 - p0);
            uint32_t f = ((uint32_t)(t - p0) * 255U + (span >> 1)) / span;
            uint32_t inv = 255U - f;
            AimPixel a = ramp->stops[i].color;
            AimPixel b = ramp->stops[i + 1].color;
            return aim_rgba(
                (uint8_t)div255(a.r * inv + b.r * f),
                (uint8_t)div255(a.g * inv + b.g * f),
                (uint8_t)div255(a.b * inv + b.b * f),
                (uint8_t)div255(a.a * inv + b.a * f));
        }
    }
    return ramp->stops[ramp->count - 1].color;
}

AimRect aim_tool_gradient_ramp(AimDocument *doc,
                               int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                               const AimGradientRamp *ramp,
                               AimGradientType type, bool reverse, bool dither) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !ramp || ramp->count < 1) return aim_rect_make(0, 0, 0, 0);

    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return aim_rect_make(0, 0, 0, 0);

    AimGradientRamp sorted = *ramp;
    aim_grad_ramp_sort(&sorted);

    int32_t rx0 = x0 - r.x, ry0 = y0 - r.y;
    int32_t dx = x1 - x0, dy = y1 - y0;
    int64_t len2 = (int64_t)dx * dx + (int64_t)dy * dy;
    if (len2 < 1) len2 = 1;
    int32_t rad = (int32_t)isqrt_t((uint32_t)(len2 > 0x7FFFFFFFLL ? 0x7FFFFFFFU : len2));
    if (rad < 1) rad = 1;

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    if (!edit_mask && layer->is_text_layer) aim_layer_rasterize(layer);
    const AimMathOps *ops = aim_math_get();

    for (int32_t y = 0; y < r.h; y++) {
        int32_t dy_doc = r.y + y;
        int32_t ly = dy_doc - layer->offset_y;
        if (ly < 0 || ly >= layer->height) continue;
        int32_t py = y - ry0;

        for (int32_t x = 0; x < r.w; x++) {
            int32_t dx_doc = r.x + x;
            int32_t lx = dx_doc - layer->offset_x;
            if (lx < 0 || lx >= layer->width) continue;

            uint32_t sel_a = aim_doc_sel_alpha_at(doc, dx_doc, dy_doc);
            if (sel_a == 0U) continue;

            int32_t px = x - rx0;
            int32_t t_q8 = 0;
            if (type == AIM_GRAD_LINEAR) {
                int64_t dot = (int64_t)px * dx + (int64_t)py * dy;
                t_q8 = (int32_t)((dot * 255LL * 16LL) / len2);
            } else if (type == AIM_GRAD_REFLECTED) {
                int64_t dot = (int64_t)px * dx + (int64_t)py * dy;
                if (dot < 0) dot = -dot;
                t_q8 = (int32_t)((dot * 255LL * 16LL) / len2);
            } else if (type == AIM_GRAD_RADIAL) {
                uint32_t d = isqrt_t((uint32_t)((int64_t)px * px + (int64_t)py * py));
                t_q8 = (int32_t)(((int64_t)d * 255LL * 16LL) / rad);
            } else { /* AIM_GRAD_DIAMOND */
                int32_t ax = px < 0 ? -px : px;
                int32_t ay = py < 0 ? -py : py;
                t_q8 = (int32_t)(((int64_t)(ax + ay) * 255LL * 16LL) / rad);
            }
            if (dither) {
                t_q8 += (int32_t)BAYER4_T[y & 3][x & 3] - 8;
            }
            int32_t ti = t_q8 >> 4;
            if (ti < 0) ti = 0;
            if (ti > 255) ti = 255;
            if (reverse) ti = 255 - ti;

            AimPixel gp = aim_grad_ramp_sample(&sorted, (uint8_t)ti);
            uint32_t sa = div255((uint32_t)gp.a * sel_a);
            if (sa == 0U) continue;

            if (edit_mask) {
                uint8_t mv = color_luma(gp);
                uint8_t old_m = layer->mask[(size_t)ly * (size_t)layer->width + (size_t)lx];
                layer->mask[(size_t)ly * (size_t)layer->width + (size_t)lx] =
                    (uint8_t)div255((uint32_t)mv * sa + (uint32_t)old_m * (255U - sa));
                continue;
            }

            AimPixel *dst = &layer->pixels[(size_t)ly * (size_t)layer->width + (size_t)lx];
            if (layer->alpha_locked) {
                if (dst->a == 0) continue;
                uint32_t inv_sa = 255U - sa;
                dst->r = (uint8_t)div255(gp.r * sa + dst->r * inv_sa);
                dst->g = (uint8_t)div255(gp.g * sa + dst->g * inv_sa);
                dst->b = (uint8_t)div255(gp.b * sa + dst->b * inv_sa);
            } else {
                AimPixel src_px = aim_rgba(gp.r, gp.g, gp.b, (uint8_t)sa);
                ops->blend_row(dst, &src_px, NULL, 1, AIM_BLEND_NORMAL, 255);
            }
        }
    }

    aim_doc_mark_dirty(doc, r);
    doc->modified = true;
    return r;
}

/* ---------- Healing Brush (Texture-Matching Seamless Retouching) ---------- */

AimRect aim_tool_heal_dab(AimDocument *doc, AimBrush *brush,
                          int32_t dst_x, int32_t dst_y,
                          int32_t src_x, int32_t src_y) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !brush) return aim_rect_make(0, 0, 0, 0);
    if (layer->is_text_layer) aim_layer_rasterize(layer);

    aim_brush_ensure_cache(brush);
    if (!brush->dab_cache) return aim_rect_make(0, 0, 0, 0);

    int32_t d = brush->diameter;
    int32_t half = d / 2;
    int32_t dx0 = dst_x - half;
    int32_t dy0 = dst_y - half;

    AimRect clip = aim_doc_effective_clip(doc);
    AimRect target = aim_rect_intersect(aim_rect_make(dx0, dy0, d, d), clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);
    aim_doc_undo_touch_rect(doc, target);

    size_t d2 = (size_t)d * (size_t)d;
    AimPixel *spatch = (AimPixel *)calloc(d2, sizeof(AimPixel));
    AimPixel *tpatch = (AimPixel *)calloc(d2, sizeof(AimPixel));
    if (!spatch || !tpatch) {
        free(spatch); free(tpatch);
        return aim_rect_make(0, 0, 0, 0);
    }

    int32_t sx0 = src_x - half;
    int32_t sy0 = src_y - half;
    uint32_t s_r = 0, s_g = 0, s_b = 0, s_w = 0;
    uint32_t t_r = 0, t_g = 0, t_b = 0, t_w = 0;

    for (int32_t j = 0; j < d; j++) {
        const uint8_t *drow = brush->dab_cache + (size_t)j * (size_t)d;
        for (int32_t i = 0; i < d; i++) {
            uint32_t w = drow[i];
            AimPixel sp = aim_rgba(0, 0, 0, 0);
            AimPixel tp = aim_rgba(0, 0, 0, 0);
            aim_layer_get_pixel(layer, sx0 + i, sy0 + j, &sp);
            aim_layer_get_pixel(layer, dx0 + i, dy0 + j, &tp);
            spatch[(size_t)j * (size_t)d + (size_t)i] = sp;
            tpatch[(size_t)j * (size_t)d + (size_t)i] = tp;
            if (w > 0U && sp.a > 0U) {
                uint32_t sw = div255(w * (uint32_t)sp.a);
                s_r += sp.r * sw; s_g += sp.g * sw; s_b += sp.b * sw; s_w += sw;
            }
            if (w > 0U && tp.a > 0U) {
                uint32_t tw = div255(w * (uint32_t)tp.a);
                t_r += tp.r * tw; t_g += tp.g * tw; t_b += tp.b * tw; t_w += tw;
            }
        }
    }

    if (s_w == 0U) {
        free(spatch); free(tpatch);
        return aim_rect_make(0, 0, 0, 0);
    }

    int32_t sm_r = (int32_t)(s_r / s_w);
    int32_t sm_g = (int32_t)(s_g / s_w);
    int32_t sm_b = (int32_t)(s_b / s_w);
    int32_t tm_r = (t_w > 0U) ? (int32_t)(t_r / t_w) : sm_r;
    int32_t tm_g = (t_w > 0U) ? (int32_t)(t_g / t_w) : sm_g;
    int32_t tm_b = (t_w > 0U) ? (int32_t)(t_b / t_w) : sm_b;

    const AimMathOps *ops = aim_math_get();
    for (int32_t y = target.y; y < target.y + target.h; y++) {
        int32_t ly = y - layer->offset_y;
        if (ly < 0 || ly >= layer->height) continue;
        int32_t j = y - dy0;
        const uint8_t *dab_row = brush->dab_cache + (size_t)j * (size_t)d;
        const AimPixel *srow = spatch + (size_t)j * (size_t)d;
        AimPixel *drow = layer->pixels + (size_t)ly * (size_t)layer->width;

        for (int32_t x = target.x; x < target.x + target.w; x++) {
            int32_t lx = x - layer->offset_x;
            if (lx < 0 || lx >= layer->width) continue;
            uint32_t sel_a = aim_doc_sel_alpha_at(doc, x, y);
            if (sel_a == 0U) continue;

            int32_t i = x - dx0;
            AimPixel sp = srow[i];
            if (sp.a == 0) continue;
            uint32_t ma = div255((uint32_t)dab_row[i] * (uint32_t)brush->opacity);
            if (sel_a < 255U) ma = div255(ma * sel_a);
            if (ma == 0U) continue;

            /* Transfer source high-frequency detail onto destination local tone */
            AimPixel healed = aim_rgba(
                aim_clamp_u8(tm_r + ((int32_t)sp.r - sm_r)),
                aim_clamp_u8(tm_g + ((int32_t)sp.g - sm_g)),
                aim_clamp_u8(tm_b + ((int32_t)sp.b - sm_b)),
                sp.a);

            AimPixel *dst = &drow[lx];
            if (layer->alpha_locked) {
                if (dst->a == 0) continue;
                uint32_t eff = div255((uint32_t)healed.a * ma);
                uint32_t inv = 255U - eff;
                dst->r = (uint8_t)div255(healed.r * eff + dst->r * inv);
                dst->g = (uint8_t)div255(healed.g * eff + dst->g * inv);
                dst->b = (uint8_t)div255(healed.b * eff + dst->b * inv);
            } else {
                ops->blend_row(dst, &healed, NULL, 1, AIM_BLEND_NORMAL, (uint8_t)ma);
            }
        }
    }

    free(spatch);
    free(tpatch);
    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_heal_stroke(AimDocument *doc, AimBrush *brush,
                             int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                             int32_t offset_x, int32_t offset_y) {
    if (!doc || !brush) return aim_rect_make(0, 0, 0, 0);
    int32_t dx = x1 - x0, dy = y1 - y0;
    int32_t adx = dx < 0 ? -dx : dx;
    int32_t ady = dy < 0 ? -dy : dy;
    int32_t dist = adx > ady ? adx : ady;
    int32_t step = (brush->diameter * brush->spacing_pct) / 100;
    if (step < 1) step = 1;

    AimRect dirty = aim_rect_make(0, 0, 0, 0);
    int32_t nsteps = (dist == 0) ? 0 : (dist / step);
    if (dist > 0 && nsteps < 1) nsteps = 1;
    for (int32_t i = 0; i <= nsteps; i++) {
        int32_t px = (nsteps == 0) ? x0 : (x0 + (dx * i) / nsteps);
        int32_t py = (nsteps == 0) ? y0 : (y0 + (dy * i) / nsteps);
        AimRect r = aim_tool_heal_dab(doc, brush, px, py, px + offset_x, py + offset_y);
        dirty = aim_rect_union(dirty, r);
    }
    return dirty;
}

/* ---------- Dodge, Burn & Sponge Tone Tools ---------- */

AimRect aim_tool_tone_dab(AimDocument *doc, AimBrush *brush,
                          int32_t cx, int32_t cy,
                          AimToneMode mode, AimToneRange range, uint8_t exposure) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !brush || exposure == 0) return aim_rect_make(0, 0, 0, 0);

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    if (!edit_mask && layer->is_text_layer) aim_layer_rasterize(layer);

    aim_brush_ensure_cache(brush);
    if (!brush->dab_cache) return aim_rect_make(0, 0, 0, 0);

    int32_t d = brush->diameter;
    int32_t half = d / 2;
    int32_t x0 = cx - half;
    int32_t y0 = cy - half;

    AimRect clip = aim_doc_effective_clip(doc);
    AimRect target = aim_rect_intersect(aim_rect_make(x0, y0, d, d), clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);
    aim_doc_undo_touch_rect(doc, target);

    for (int32_t y = target.y; y < target.y + target.h; y++) {
        int32_t ly = y - layer->offset_y;
        if (ly < 0 || ly >= layer->height) continue;
        const uint8_t *dab_row = brush->dab_cache + (size_t)(y - y0) * (size_t)d;
        AimPixel *pix_row = layer->pixels + (size_t)ly * (size_t)layer->width;
        uint8_t  *msk_row = edit_mask ? (layer->mask + (size_t)ly * (size_t)layer->width) : NULL;

        for (int32_t x = target.x; x < target.x + target.w; x++) {
            int32_t lx = x - layer->offset_x;
            if (lx < 0 || lx >= layer->width) continue;
            uint32_t sel_a = aim_doc_sel_alpha_at(doc, x, y);
            if (sel_a == 0U) continue;

            uint32_t ma = div255((uint32_t)dab_row[x - x0] * (uint32_t)exposure);
            if (sel_a < 255U) ma = div255(ma * sel_a);
            if (ma == 0U) continue;

            if (edit_mask) {
                int32_t m = msk_row[lx];
                int32_t delta = (int32_t)(ma >> 2);
                if (delta < 1) delta = 1;
                if (mode == AIM_TONE_DODGE)     msk_row[lx] = aim_clamp_u8(m + delta);
                else if (mode == AIM_TONE_BURN) msk_row[lx] = aim_clamp_u8(m - delta);
                continue;
            }

            AimPixel *dst = &pix_row[lx];
            if (dst->a == 0) continue;
            int32_t lum = (int32_t)color_luma(*dst);

            if (mode == AIM_TONE_DODGE || mode == AIM_TONE_BURN) {
                int32_t rw = 255;
                if (range == AIM_TONE_SHADOWS) {
                    rw = 255 - lum;
                } else if (range == AIM_TONE_MIDTONES) {
                    int32_t dmid = lum - 128; if (dmid < 0) dmid = -dmid;
                    rw = 255 - dmid * 2;
                    if (rw < 0) rw = 0;
                } else { /* AIM_TONE_HIGHLIGHTS */
                    rw = lum;
                }
                uint32_t w = div255(ma * (uint32_t)(48 + (rw * 207) / 255));
                uint32_t step = w >> 1;
                if (step == 0U && w > 0U) step = 1U;
                if (mode == AIM_TONE_DODGE) {
                    dst->r = aim_clamp_u8((int32_t)dst->r + (int32_t)div255((uint32_t)(255 - dst->r) * step));
                    dst->g = aim_clamp_u8((int32_t)dst->g + (int32_t)div255((uint32_t)(255 - dst->g) * step));
                    dst->b = aim_clamp_u8((int32_t)dst->b + (int32_t)div255((uint32_t)(255 - dst->b) * step));
                } else {
                    dst->r = aim_clamp_u8((int32_t)dst->r - (int32_t)div255((uint32_t)dst->r * step));
                    dst->g = aim_clamp_u8((int32_t)dst->g - (int32_t)div255((uint32_t)dst->g * step));
                    dst->b = aim_clamp_u8((int32_t)dst->b - (int32_t)div255((uint32_t)dst->b * step));
                }
            } else if (mode == AIM_TONE_SPONGE_DESAT) {
                uint32_t w = ma >> 1;
                if (w == 0U && ma > 0U) w = 1U;
                uint32_t inv = 255U - w;
                dst->r = (uint8_t)div255((uint32_t)lum * w + (uint32_t)dst->r * inv);
                dst->g = (uint8_t)div255((uint32_t)lum * w + (uint32_t)dst->g * inv);
                dst->b = (uint8_t)div255((uint32_t)lum * w + (uint32_t)dst->b * inv);
            } else { /* AIM_TONE_SPONGE_SAT */
                int32_t w = (int32_t)(ma >> 1);
                if (w == 0 && ma > 0U) w = 1;
                dst->r = aim_clamp_u8((int32_t)dst->r + (((int32_t)dst->r - lum) * w) / 255);
                dst->g = aim_clamp_u8((int32_t)dst->g + (((int32_t)dst->g - lum) * w) / 255);
                dst->b = aim_clamp_u8((int32_t)dst->b + (((int32_t)dst->b - lum) * w) / 255);
            }
        }
    }

    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_tone_stroke(AimDocument *doc, AimBrush *brush,
                             int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                             AimToneMode mode, AimToneRange range, uint8_t exposure) {
    if (!doc || !brush) return aim_rect_make(0, 0, 0, 0);
    int32_t dx = x1 - x0, dy = y1 - y0;
    int32_t adx = dx < 0 ? -dx : dx;
    int32_t ady = dy < 0 ? -dy : dy;
    int32_t dist = adx > ady ? adx : ady;
    int32_t step = (brush->diameter * brush->spacing_pct) / 100;
    if (step < 1) step = 1;

    AimRect dirty = aim_rect_make(0, 0, 0, 0);
    int32_t nsteps = (dist == 0) ? 0 : (dist / step);
    if (dist > 0 && nsteps < 1) nsteps = 1;
    for (int32_t i = 0; i <= nsteps; i++) {
        int32_t px = (nsteps == 0) ? x0 : (x0 + (dx * i) / nsteps);
        int32_t py = (nsteps == 0) ? y0 : (y0 + (dy * i) / nsteps);
        AimRect r = aim_tool_tone_dab(doc, brush, px, py, mode, range, exposure);
        dirty = aim_rect_union(dirty, r);
    }
    return dirty;
}

/* ---------- Cubic Bezier Path Flattener & Stroker (Pure Integer) ---------- */

int32_t aim_tool_bezier_flatten(const AimBezierNode *nodes, int32_t count, bool closed,
                                AimPoint *out_pts, int32_t max_pts) {
    if (!nodes || count < 1 || !out_pts || max_pts < 1) return 0;
    if (count == 1) {
        out_pts[0] = (AimPoint){ nodes[0].x, nodes[0].y };
        return 1;
    }

    int32_t segs = closed ? count : (count - 1);
    int32_t out_n = 0;
    out_pts[out_n++] = (AimPoint){ nodes[0].x, nodes[0].y };

    for (int32_t s = 0; s < segs && out_n < max_pts; s++) {
        const AimBezierNode *a = &nodes[s];
        const AimBezierNode *b = &nodes[(s + 1) % count];
        int32_t p0x = a->x, p0y = a->y;
        int32_t p1x = a->has_handles ? a->out_x : a->x;
        int32_t p1y = a->has_handles ? a->out_y : a->y;
        int32_t p2x = b->has_handles ? b->in_x  : b->x;
        int32_t p2y = b->has_handles ? b->in_y  : b->y;
        int32_t p3x = b->x, p3y = b->y;

        if (!a->has_handles && !b->has_handles) {
            if (out_n < max_pts) out_pts[out_n++] = (AimPoint){ p3x, p3y };
            continue;
        }

        const int32_t STEPS = 16;
        for (int32_t k = 1; k <= STEPS && out_n < max_pts; k++) {
            int64_t t = k;
            int64_t u = STEPS - k;
            int64_t b0 = u * u * u;
            int64_t b1 = 3 * u * u * t;
            int64_t b2 = 3 * u * t * t;
            int64_t b3 = t * t * t;
            int32_t qx = (int32_t)((b0 * p0x + b1 * p1x + b2 * p2x + b3 * p3x + 2048) >> 12);
            int32_t qy = (int32_t)((b0 * p0y + b1 * p1y + b2 * p2y + b3 * p3y + 2048) >> 12);
            if (qx != out_pts[out_n - 1].x || qy != out_pts[out_n - 1].y) {
                out_pts[out_n++] = (AimPoint){ qx, qy };
            }
        }
    }
    return out_n;
}

AimRect aim_tool_stroke_path(AimDocument *doc, AimBrush *brush,
                             const AimBezierNode *nodes, int32_t count, bool closed,
                             AimPixel color) {
    if (!doc || !brush || !nodes || count < 2) return aim_rect_make(0, 0, 0, 0);
    int32_t max_pts = (count + 1) * 16 + 4;
    if (max_pts > 2048) max_pts = 2048;
    AimPoint *pts = (AimPoint *)malloc((size_t)max_pts * sizeof(AimPoint));
    if (!pts) return aim_rect_make(0, 0, 0, 0);

    int32_t n = aim_tool_bezier_flatten(nodes, count, closed, pts, max_pts);
    AimRect dirty = aim_rect_make(0, 0, 0, 0);
    for (int32_t i = 0; i < n - 1; i++) {
        AimRect r = aim_tool_stroke_line(doc, brush, pts[i].x, pts[i].y,
                                         pts[i + 1].x, pts[i + 1].y, color, false);
        dirty = aim_rect_union(dirty, r);
    }
    free(pts);
    return dirty;
}
