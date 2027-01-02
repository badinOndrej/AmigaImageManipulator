/*
 * aim_widgets.c — Portable pure-integer RTG widget rasterizers for AIM:
 *   - 24-bit HSV Color Wheel + Value Bar (zero FPU opcodes!)
 *   - 16 hand-crafted pixel-art Tool Icons with 3D Amiga bevels
 *   - Live Layer Thumbnail renderer
 *   - 256-bin Luminance Histogram calculator
 *   - Preferences persistence (ENVARC:AIM.prefs / ~/.aim.prefs)
 */

#include "aim_widgets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t isqrt_w(uint32_t n) {
    uint32_t res = 0, bit = 1U << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= res + bit) { n -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return res;
}

/* Pure-integer atan2(dy, dx) returning degrees in [0, 359] */
static int32_t iatan2_deg(int32_t y, int32_t x) {
    if (x == 0 && y == 0) return 0;
    int32_t ax = x < 0 ? -x : x;
    int32_t ay = y < 0 ? -y : y;
    int32_t deg;
    /* Accurate octant polynomial: atan(r) ~= (45*r - r*(1-r)*(14 + 4*r)) */
    if (ax >= ay) {
        int32_t r = (ay * 1024) / (ax > 0 ? ax : 1); /* 0..1024 */
        int32_t inv = 1024 - r;
        deg = (45 * r + ((r * inv) >> 10) * (14 + ((4 * r) >> 10))) / 1024;
    } else {
        int32_t r = (ax * 1024) / (ay > 0 ? ay : 1);
        int32_t inv = 1024 - r;
        deg = 90 - ((45 * r + ((r * inv) >> 10) * (14 + ((4 * r) >> 10))) / 1024);
    }
    if (x < 0 && y >= 0)      deg = 180 - deg;
    else if (x < 0 && y < 0)  deg = 180 + deg;
    else if (x >= 0 && y < 0) deg = 360 - deg;
    deg %= 360;
    if (deg < 0) deg += 360;
    return deg;
}

/* Pure-integer sin(deg) in Q12 [-4096..4096] */
static int32_t isin_deg_q12(int32_t deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    int32_t sign = 1;
    if (deg >= 180) { deg -= 180; sign = -1; }
    if (deg > 90)   { deg = 180 - deg; }
    /* Bhaskara I approximation: sin(x) ~= 4x(180-x) / (40500 - x(180-x)) */
    int32_t p = deg * (180 - deg);
    int32_t val = (4 * p * 4096) / (40500 - p);
    return sign * val;
}

void aim_rgb_to_hsv(AimPixel rgb, int32_t *out_h, uint8_t *out_s, uint8_t *out_v) {
    int32_t r = rgb.r, g = rgb.g, b = rgb.b;
    int32_t max_c = r > g ? (r > b ? r : b) : (g > b ? g : b);
    int32_t min_c = r < g ? (r < b ? r : b) : (g < b ? g : b);
    int32_t d = max_c - min_c;

    if (out_v) *out_v = (uint8_t)max_c;
    if (out_s) *out_s = (max_c == 0) ? 0 : (uint8_t)((d * 255) / max_c);
    if (out_h) {
        if (d == 0) {
            *out_h = 0;
        } else {
            int32_t h;
            if (max_c == r)      h = ((g - b) * 60) / d + (g < b ? 360 : 0);
            else if (max_c == g) h = ((b - r) * 60) / d + 120;
            else                 h = ((r - g) * 60) / d + 240;
            h %= 360;
            if (h < 0) h += 360;
            *out_h = h;
        }
    }
}

AimPixel aim_hsv_to_rgb(int32_t h, uint8_t s, uint8_t v) {
    h %= 360;
    if (h < 0) h += 360;
    if (s == 0) return aim_rgba(v, v, v, 255);

    int32_t region = h / 60;
    int32_t rem = (h - region * 60) * 255 / 60;

    int32_t p = (v * (255 - s)) / 255;
    int32_t q = (v * (255 - ((s * rem) / 255))) / 255;
    int32_t t = (v * (255 - ((s * (255 - rem)) / 255))) / 255;

    switch (region) {
    case 0: return aim_rgba((uint8_t)v, (uint8_t)t, (uint8_t)p, 255);
    case 1: return aim_rgba((uint8_t)q, (uint8_t)v, (uint8_t)p, 255);
    case 2: return aim_rgba((uint8_t)p, (uint8_t)v, (uint8_t)t, 255);
    case 3: return aim_rgba((uint8_t)p, (uint8_t)q, (uint8_t)v, 255);
    case 4: return aim_rgba((uint8_t)t, (uint8_t)p, (uint8_t)v, 255);
    default: return aim_rgba((uint8_t)v, (uint8_t)p, (uint8_t)q, 255);
    }
}

void aim_widget_render_color_wheel(AimPixel *buf, int32_t size, uint8_t value,
                                   AimPixel bg_color) {
    if (!buf || size < 8) return;
    int32_t half = size / 2;
    int32_t rad = half - 2;
    if (rad < 2) rad = 2;
    uint32_t rad_fp4 = (uint32_t)rad * 16U;

    for (int32_t y = 0; y < size; y++) {
        int32_t dy = y - half;
        AimPixel *row = buf + (size_t)y * (size_t)size;
        for (int32_t x = 0; x < size; x++) {
            int32_t dx = x - half;
            uint32_t d2 = (uint32_t)(dx * dx + dy * dy);
            uint32_t dist_fp4 = isqrt_w(d2 << 8);
            if (dist_fp4 > rad_fp4 + 16U) {
                row[x] = bg_color;
            } else if (dist_fp4 > rad_fp4) {
                /* Subtle dark anti-aliased ring border */
                row[x] = aim_rgba(32, 34, 42, 255);
            } else {
                int32_t hue = iatan2_deg(dy, dx);
                uint32_t sat = (dist_fp4 * 255U) / rad_fp4;
                if (sat > 255U) sat = 255U;
                row[x] = aim_hsv_to_rgb(hue, (uint8_t)sat, value);
            }
        }
    }
}

void aim_widget_render_value_bar(AimPixel *buf, int32_t w, int32_t h,
                                 int32_t hue, uint8_t sat) {
    if (!buf || w <= 0 || h <= 0) return;
    for (int32_t y = 0; y < h; y++) {
        uint8_t val = (uint8_t)(255 - (y * 255) / (h > 1 ? (h - 1) : 1));
        AimPixel c = aim_hsv_to_rgb(hue, sat, val);
        AimPixel *row = buf + (size_t)y * (size_t)w;
        for (int32_t x = 0; x < w; x++) {
            if (x == 0 || x == w - 1 || y == 0 || y == h - 1) {
                row[x] = aim_rgba(36, 38, 46, 255);
            } else {
                row[x] = c;
            }
        }
    }
}

bool aim_widget_color_wheel_pick(int32_t lx, int32_t ly, int32_t size, uint8_t value,
                                 int32_t *out_h, uint8_t *out_s, AimPixel *out_rgb) {
    if (size < 8) return false;
    int32_t half = size / 2;
    int32_t rad = half - 2;
    int32_t dx = lx - half;
    int32_t dy = ly - half;
    uint32_t dist_fp4 = isqrt_w((uint32_t)(dx * dx + dy * dy) << 8);
    uint32_t rad_fp4 = (uint32_t)rad * 16U;
    if (dist_fp4 > rad_fp4 + 32U) return false; /* Outside wheel click area */

    int32_t hue = iatan2_deg(dy, dx);
    uint32_t sat = (dist_fp4 * 255U) / (rad_fp4 > 0 ? rad_fp4 : 1U);
    if (sat > 255U) sat = 255U;

    if (out_h) *out_h = hue;
    if (out_s) *out_s = (uint8_t)sat;
    if (out_rgb) *out_rgb = aim_hsv_to_rgb(hue, (uint8_t)sat, value);
    return true;
}

void aim_widget_color_wheel_pos(int32_t hue, uint8_t sat, int32_t size,
                                int32_t *out_x, int32_t *out_y) {
    int32_t half = size / 2;
    int32_t rad = half - 2;
    int32_t r = (rad * (int32_t)sat) / 255;
    int32_t c = isin_deg_q12(hue + 90);
    int32_t s = isin_deg_q12(hue);
    if (out_x) *out_x = half + (r * c) / 4096;
    if (out_y) *out_y = half + (r * s) / 4096;
}

/*
 * 23 crisp 16x16 pixel-art tool icons (1-bit foreground glyph + automatic 1px shadow).
 * Ordered logically: Move -> Selections/Crop/Pen -> Paint/Fill/Grad -> Retouch/Tone -> Shapes/Text.
 */
static const uint16_t TOOL_GLYPHS[AIM_TOOL_COUNT][16] = {
    /* 0: MOVE (4-way compass arrows) */
    { 0x0180,0x03C0,0x07E0,0x0180,0x0180,0x2184,0x6186,0xFFFF,
      0xFFFF,0x6186,0x2184,0x0180,0x0180,0x07E0,0x03C0,0x0180 },
    /* 1: RECT MARQUEE (dashed rectangle) */
    { 0x0000,0x6DB6,0x4002,0x0000,0x4002,0x4002,0x0000,0x4002,
      0x4002,0x0000,0x4002,0x4002,0x0000,0x4002,0x6DB6,0x0000 },
    /* 2: ELLIPSE MARQUEE (dashed oval) */
    { 0x0000,0x03C0,0x0C30,0x1008,0x0000,0x4002,0x4002,0x0000,
      0x4002,0x4002,0x0000,0x1008,0x0C30,0x03C0,0x0000,0x0000 },
    /* 3: LASSO (tilted open loop + knot + single curving rope tail) */
    { 0x0000,0x07E0,0x1818,0x2004,0x4002,0x4002,0x4002,0x2004,
      0x1818,0x07E0,0x0E00,0x0C00,0x0600,0x03C0,0x0000,0x0000 },
    /* 4: POLYGON SELECT (crisp 1px-stroke pentagon with 2x2 vertex nodes) */
    { 0x0000,0x0180,0x0180,0x0240,0x0420,0x0810,0x1008,0x6006,
      0x6006,0x2004,0x2004,0x1008,0x1818,0x1FF8,0x0000,0x0000 },
    /* 5: MAGIC WAND (diagonal wand with separated glowing tip & clean star sparkles) */
    { 0x0800,0x0800,0x4100,0x0000,0xCCC0,0x0C00,0x4000,0x0980,
      0x08C0,0x0060,0x0030,0x0018,0x000C,0x0006,0x0002,0x0000 },
    /* 6: CROP (clean interlocking L-brackets with overhanging tails) */
    { 0x0000,0x1800,0x1800,0x7FF8,0x7FF8,0x1818,0x1818,0x1818,
      0x1818,0x1818,0x1818,0x1FFE,0x1FFE,0x0018,0x0018,0x0000 },
    /* 7: BEZIER PEN (crisp Bezier arch with apex/base anchor nodes & tangent handles) */
    { 0x0000,0x03C0,0xC243,0xFE7F,0xC3C3,0x0420,0x0810,0x1008,
      0x2004,0x2004,0x2004,0x700E,0x500A,0x700E,0x0000,0x0000 },
    /* 8: BRUSH (classic artist paintbrush: slim handle, ferrule gap, S-curved wet bristles) */
    { 0x0000,0x0006,0x000E,0x001C,0x0038,0x0070,0x00E0,0x0180,
      0x0000,0x0780,0x0FC0,0x0FC0,0x0F80,0x3F00,0xFC00,0x7000 },
    /* 9: ERASER (angled block eraser) */
    { 0x0000,0x0000,0x00F0,0x01F8,0x03FC,0x07FE,0x0FFE,0x1FFC,
      0x3FF8,0x7FF0,0x7FE0,0x3FC0,0x1F80,0x0F00,0x3FFF,0x0000 },
    /* 10: FILL (paint bucket pouring droplet) */
    { 0x0180,0x0240,0x0420,0x0FF0,0x1FF8,0x3FFC,0x3FF6,0x1FE3,
      0x0FC3,0x0783,0x0303,0x0007,0x0007,0x0007,0x0002,0x0000 },
    /* 11: GRADIENT (dithered fade ramp; overridden with true-color ramp below) */
    { 0x0000,0x7FFE,0x7FE2,0x7FEE,0x7FE2,0x7FEA,0x7FC2,0x7FEA,
      0x7FC2,0x7FEA,0x7FC2,0x7FEA,0x7FC2,0x7FFE,0x0000,0x0000 },
    /* 12: EYEDROPPER (rubber squeeze bulb + cross-flange + hollow glass pipette) */
    { 0x0000,0x000E,0x001E,0x003E,0x00BC,0x0078,0x00FC,0x0194,
      0x0320,0x0640,0x0C80,0x1900,0x3200,0x3C00,0x7000,0xC000 },
    /* 13: CLONE STAMP (rubber stamp silhouette) */
    { 0x0000,0x03C0,0x07E0,0x07E0,0x03C0,0x0180,0x0180,0x03C0,
      0x07E0,0x1FF8,0x3FFC,0x3FFC,0x0000,0x7FFE,0x7FFE,0x0000 },
    /* 14: HEALING BRUSH (horizontal Band-Aid with rounded ends, gauze pad & wing dots) */
    { 0x0000,0x0000,0x0000,0x0000,0x3FFC,0x4242,0x9249,0x8241,
      0x8241,0x9249,0x4242,0x3FFC,0x0000,0x0000,0x0000,0x0000 },
    /* 15: SMUDGE (slim pointing finger + curled hand) */
    { 0x0000,0x0600,0x0600,0x0600,0x0600,0x0600,0x0640,0x07D0,
      0x27F0,0x6FF0,0x3FF0,0x1FF0,0x0FF0,0x07F0,0x03E0,0x0000 },
    /* 16: DODGE (classic darkroom lollipop wand) */
    { 0x0000,0x0FC0,0x1FE0,0x3FF0,0x3FF0,0x3FF0,0x1FE0,0x0FC0,
      0x01E0,0x00F0,0x0078,0x003C,0x001E,0x000E,0x0004,0x0000 },
    /* 17: BURN (multi-tongue dynamic flame with inner flame cutout) */
    { 0x0000,0x0080,0x0180,0x0380,0x03C8,0x23D8,0x37F8,0x7FF8,
      0x7CFC,0x787C,0x7878,0x7338,0x3B70,0x1FE0,0x0FC0,0x0000 },
    /* 18: SPONGE (3D isometric kitchen sponge with porous top & outlined base pad) */
    { 0x0000,0x0000,0x03FC,0x0EF6,0x3DEE,0x6F7A,0x7DEC,0x77B8,
      0x7FE8,0x4028,0x4030,0x7FE0,0x0000,0x0000,0x0000,0x0000 },
    /* 19: LINE (exact 45-degree diagonal aligned with centered 3x3 endpoint nodes) */
    { 0x0000,0x7000,0x7000,0x7000,0x0800,0x0400,0x0200,0x0100,
      0x0080,0x0040,0x0020,0x0010,0x000E,0x000E,0x000E,0x0000 },
    /* 20: RECT (solid-border rectangle) */
    { 0x0000,0x0000,0x7FFE,0x7FFE,0x6006,0x6006,0x6006,0x6006,
      0x6006,0x6006,0x6006,0x6006,0x7FFE,0x7FFE,0x0000,0x0000 },
    /* 21: ELLIPSE (solid-border oval) */
    { 0x0000,0x0000,0x0FF0,0x3FFC,0x781E,0x6006,0xC003,0xC003,
      0xC003,0xC003,0x6006,0x781E,0x3FFC,0x0FF0,0x0000,0x0000 },
    /* 22: TEXT (serif T) */
    { 0x0000,0x7FFE,0x7FFE,0x6186,0x4182,0x0180,0x0180,0x0180,
      0x0180,0x0180,0x0180,0x0180,0x0180,0x07E0,0x0FF0,0x0000 },
    /* 23: MEASURE / RULER (drafting ruler with graduating top ticks) */
    { 0x0000,0x0000,0x0000,0x0000,0xFFFE,0xAAAA,0x888A,0x8082,
      0x8002,0x8002,0xFFFE,0x0000,0x0000,0x0000,0x0000,0x0000 }
};

void aim_widget_render_tool_icon_themed(AimToolType tool, AimPixel *buf, int32_t size,
                                        bool selected, bool hovered,
                                        AimPixel face, AimPixel hi, AimPixel lo,
                                        AimPixel fg, AimPixel sh) {
    if (!buf || size < 16 || (int)tool < 0 || tool >= AIM_TOOL_COUNT) return;

    AimPixel bg = face;
    if (!selected && hovered) {
        int32_t r = (int32_t)bg.r + 18;
        int32_t g = (int32_t)bg.g + 18;
        int32_t b = (int32_t)bg.b + 22;
        bg = aim_rgba((uint8_t)(r > 255 ? 255 : r),
                      (uint8_t)(g > 255 ? 255 : g),
                      (uint8_t)(b > 255 ? 255 : b), 255);
    }

    /* Fill + 3D Amiga bevel (sunken when selected, raised otherwise) */
    AimPixel tl = selected ? lo : hi;
    AimPixel br = selected ? hi : lo;
    for (int32_t y = 0; y < size; y++) {
        AimPixel *row = buf + (size_t)y * (size_t)size;
        for (int32_t x = 0; x < size; x++) {
            if (y == 0 || x == 0)                   row[x] = tl;
            else if (y == size - 1 || x == size - 1) row[x] = br;
            else                                    row[x] = bg;
        }
    }

    int32_t ox = (size - 16) / 2;
    int32_t oy = (size - 16) / 2;
    const uint16_t *glyph = TOOL_GLYPHS[tool];

    /* Special true-color ramp inside Gradient icon */
    if (tool == AIM_TOOL_GRADIENT) {
        for (int32_t gy = 2; gy < 14; gy++) {
            for (int32_t gx = 2; gx < 14; gx++) {
                uint8_t t = (uint8_t)(((gx - 2) * 255) / 11);
                buf[(size_t)(oy + gy) * (size_t)size + (size_t)(ox + gx)] =
                    aim_rgba((uint8_t)(240 - (t * 200) / 255),
                             (uint8_t)(80 + (t * 110) / 255),
                             (uint8_t)(60 + (t * 190) / 255), 255);
            }
        }
        /* Crisp 1px frame */
        for (int32_t g = 1; g < 15; g++) {
            buf[(size_t)(oy + 1) * (size_t)size + (size_t)(ox + g)] = fg;
            buf[(size_t)(oy + 14) * (size_t)size + (size_t)(ox + g)] = fg;
            buf[(size_t)(oy + g) * (size_t)size + (size_t)(ox + 1)] = fg;
            buf[(size_t)(oy + g) * (size_t)size + (size_t)(ox + 14)] = fg;
        }
        return;
    }

    /* Draw drop shadow + foreground 16x16 glyph */
    for (int32_t gy = 0; gy < 16; gy++) {
        uint16_t bits = glyph[gy];
        for (int32_t gx = 0; gx < 16; gx++) {
            if (bits & (0x8000U >> gx)) {
                int32_t sx = ox + gx + 1, sy = oy + gy + 1;
                if (sx > 0 && sy > 0 && sx < size - 1 && sy < size - 1 && sh.a > 0) {
                    buf[(size_t)sy * (size_t)size + (size_t)sx] = sh;
                }
            }
        }
    }
    for (int32_t gy = 0; gy < 16; gy++) {
        uint16_t bits = glyph[gy];
        for (int32_t gx = 0; gx < 16; gx++) {
            if (bits & (0x8000U >> gx)) {
                int32_t px = ox + gx, py = oy + gy;
                if (px > 0 && py > 0 && px < size - 1 && py < size - 1) {
                    buf[(size_t)py * (size_t)size + (size_t)px] = fg;
                }
            }
        }
    }
}

void aim_widget_render_tool_icon(AimToolType tool, AimPixel *buf, int32_t size,
                                 bool selected, bool hovered) {
    AimPixel face = selected ? aim_rgba(74, 118, 202, 255) : aim_rgba(68, 72, 86, 255);
    AimPixel hi   = selected ? aim_rgba(128, 168, 238, 255) : aim_rgba(128, 134, 152, 255);
    AimPixel lo   = selected ? aim_rgba(40, 62, 116, 255) : aim_rgba(36, 38, 48, 255);
    AimPixel fg   = selected ? aim_rgba(255, 255, 255, 255) : aim_rgba(232, 236, 246, 255);
    AimPixel sh   = aim_rgba(24, 28, 38, 255);
    aim_widget_render_tool_icon_themed(tool, buf, size, selected, hovered, face, hi, lo, fg, sh);
}

void aim_widget_render_layer_thumb(const AimLayer *layer, AimPixel *buf,
                                   int32_t tw, int32_t th) {
    if (!buf || tw <= 0 || th <= 0) return;
    for (int32_t y = 0; y < th; y++) {
        AimPixel *row = buf + (size_t)y * (size_t)tw;
        for (int32_t x = 0; x < tw; x++) {
            if (x == 0 || y == 0 || x == tw - 1 || y == th - 1) {
                row[x] = aim_rgba(32, 34, 42, 255);
                continue;
            }
            uint8_t chk = (((x >> 2) ^ (y >> 2)) & 1) ? 184 : 228;
            if (!layer || !layer->pixels || layer->width <= 0 || layer->height <= 0) {
                row[x] = aim_rgba(chk, chk, chk, 255);
                continue;
            }
            int32_t sx = ((x - 1) * layer->width) / (tw > 2 ? (tw - 2) : 1);
            int32_t sy = ((y - 1) * layer->height) / (th > 2 ? (th - 2) : 1);
            if (sx >= layer->width) sx = layer->width - 1;
            if (sy >= layer->height) sy = layer->height - 1;
            AimPixel p = layer->pixels[(size_t)sy * (size_t)layer->width + (size_t)sx];
            uint32_t a = p.a;
            if (layer->mask && layer->mask_enabled) {
                a = (a * layer->mask[(size_t)sy * (size_t)layer->width + (size_t)sx]) / 255U;
            }
            uint32_t inv = 255U - a;
            row[x] = aim_rgba((uint8_t)((p.r * a + chk * inv) / 255U),
                              (uint8_t)((p.g * a + chk * inv) / 255U),
                              (uint8_t)((p.b * a + chk * inv) / 255U), 255);
        }
    }
}

void aim_widget_compute_histogram(const AimDocument *doc, uint32_t hist[256]) {
    if (!hist) return;
    memset(hist, 0, 256 * sizeof(uint32_t));
    if (!doc) return;
    const AimLayer *layer = (doc->active_layer >= 0 && doc->active_layer < doc->layer_count)
                            ? doc->layers[doc->active_layer] : NULL;
    if (!layer || !layer->pixels) return;

    AimRect r = aim_doc_effective_clip(doc);
    for (int32_t y = r.y; y < r.y + r.h; y++) {
        for (int32_t x = r.x; x < r.x + r.w; x++) {
            if (aim_doc_sel_alpha_at(doc, x, y) == 0) continue;
            AimPixel p = aim_rgba(0, 0, 0, 0);
            if (!aim_layer_get_pixel(layer, x, y, &p) || p.a == 0) continue;
            uint8_t lum = (uint8_t)((54U * p.r + 183U * p.g + 19U * p.b + 128U) >> 8);
            hist[lum]++;
        }
    }
}

const char *aim_grad_type_name(AimGradientType type) {
    static const char *names[AIM_GRAD_TYPE_COUNT] = {
        "Linear", "Radial", "Reflected", "Diamond"
    };
    if ((int)type < 0 || type >= AIM_GRAD_TYPE_COUNT) return "Linear";
    return names[type];
}

const char *aim_grad_mode_name(AimGradientMode mode) {
    static const char *names[AIM_GRAD_MODE_COUNT] = {
        "FG -> BG", "FG -> Alpha", "Multi-Stop"
    };
    if ((int)mode < 0 || mode >= AIM_GRAD_MODE_COUNT) return "FG -> BG";
    return names[mode];
}

const char *aim_tone_range_name(AimToneRange range) {
    static const char *names[AIM_TONE_RANGE_COUNT] = {
        "Shadows", "Midtones", "Highlights"
    };
    if ((int)range < 0 || range >= AIM_TONE_RANGE_COUNT) return "Midtones";
    return names[range];
}

const char *aim_symmetry_name(AimSymmetryMode mode) {
    static const char *names[AIM_SYM_COUNT] = {
        "Off", "Horizontal", "Vertical", "Quad (4-Way)", "Radial 6-Way", "Radial 8-Way"
    };
    if ((int)mode < 0 || mode >= AIM_SYM_COUNT) return "Off";
    return names[mode];
}

const char *aim_text_align_name(AimTextAlign align) {
    static const char *names[AIM_TEXT_ALIGN_COUNT] = {
        "Left", "Center", "Right", "Justify"
    };
    if ((int)align < 0 || align >= AIM_TEXT_ALIGN_COUNT) return "Left";
    return names[align];
}

const char *aim_theme_name(AimThemeId theme) {
    static const char *names[AIM_THEME_COUNT] = {
        "Dark Studio", "Classic Workbench 3.x", "Midnight Teal"
    };
    if ((int)theme < 0 || theme >= AIM_THEME_COUNT) return "Dark Studio";
    return names[theme];
}

/* ---------- Preferences Persistence ---------- */
void aim_prefs_defaults(AimPrefs *p) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
    p->win_tools  = (AimWindowGeom){ 4, 20, 196, 430 };
    p->win_color  = (AimWindowGeom){ 4, 456, 196, 232 };
    p->win_canvas = (AimWindowGeom){ 206, 20, 540, 420 };
    p->win_layers = (AimWindowGeom){ 754, 20, 254, 460 };
    p->math_mode  = AIM_MATH_AUTO;
    p->swatches[0] = aim_rgba(235,  64,  52, 255); /* Boing Red */
    p->swatches[1] = aim_rgba(245, 166,  35, 255); /* Amber */
    p->swatches[2] = aim_rgba(250, 224,  66, 255); /* Sun Yellow */
    p->swatches[3] = aim_rgba( 58, 196, 102, 255); /* Emerald */
    p->swatches[4] = aim_rgba( 46, 184, 230, 255); /* Cyan */
    p->swatches[5] = aim_rgba( 74, 114, 226, 255); /* Workbench Blue */
    p->swatches[6] = aim_rgba(166,  82, 222, 255); /* Violet */
    p->swatches[7] = aim_rgba( 24,  26,  32, 255); /* Charcoal */
    p->undo_budget_mb = 8;
    p->undo_disk_swap = false;
    p->ui_theme        = AIM_THEME_DARK_STUDIO;
    p->show_rulers     = false;
    p->show_guides     = true;
    p->snap_guides     = true;
    p->show_pixel_grid = true;
    p->show_tile_grid  = false;
    p->tile_grid_w     = 16;
    p->tile_grid_h     = 16;
    p->show_status_bar   = true;
    p->native_rtg_blit   = true;
    p->live_drag_preview = false;
    p->valid = true;
}

void aim_prefs_add_recent(AimPrefs *p, const char *path) {
    if (!p || !path || !path[0]) return;
    int32_t existing = -1;
    for (int32_t i = 0; i < p->recent_count; i++) {
        if (strcmp(p->recent_files[i], path) == 0) { existing = i; break; }
    }
    int32_t limit = (existing >= 0) ? existing : (p->recent_count < AIM_MAX_RECENT ? p->recent_count : (AIM_MAX_RECENT - 1));
    for (int32_t i = limit; i > 0; i--) {
        memcpy(p->recent_files[i], p->recent_files[i - 1], sizeof(p->recent_files[0]));
    }
    snprintf(p->recent_files[0], sizeof(p->recent_files[0]), "%s", path);
    if (existing < 0 && p->recent_count < AIM_MAX_RECENT) p->recent_count++;
}

bool aim_prefs_save(const AimPrefs *p, const char *path) {
    if (!p || !path || !path[0]) return false;
    FILE *fp = fopen(path, "w");
    if (!fp) return false;
    fprintf(fp, "AIM_PREFS 1\n");
    fprintf(fp, "CANVAS %d %d %d %d\n", (int)p->win_canvas.x, (int)p->win_canvas.y, (int)p->win_canvas.w, (int)p->win_canvas.h);
    fprintf(fp, "TOOLS %d %d %d %d\n",  (int)p->win_tools.x,  (int)p->win_tools.y,  (int)p->win_tools.w,  (int)p->win_tools.h);
    fprintf(fp, "LAYERS %d %d %d %d\n", (int)p->win_layers.x, (int)p->win_layers.y, (int)p->win_layers.w, (int)p->win_layers.h);
    fprintf(fp, "COLOR %d %d %d %d\n",  (int)p->win_color.x,  (int)p->win_color.y,  (int)p->win_color.w,  (int)p->win_color.h);
    fprintf(fp, "MATH %d\n", (int)p->math_mode);
    fprintf(fp, "UNDO_MB %d\n", (int)p->undo_budget_mb);
    fprintf(fp, "UNDO_SWAP %d\n", p->undo_disk_swap ? 1 : 0);
    fprintf(fp, "THEME %d\n", (int)p->ui_theme);
    fprintf(fp, "VIEW_OPTS %d %d %d %d %d\n",
            p->show_rulers ? 1 : 0, p->show_guides ? 1 : 0,
            p->snap_guides ? 1 : 0, p->show_pixel_grid ? 1 : 0,
            p->show_status_bar ? 1 : 0);
    fprintf(fp, "NATIVE_RTG %d\n", p->native_rtg_blit ? 1 : 0);
    fprintf(fp, "LIVE_PREVIEW %d\n", p->live_drag_preview ? 1 : 0);
    fprintf(fp, "TILE_GRID %d %d %d\n",
            p->show_tile_grid ? 1 : 0, (int)p->tile_grid_w, (int)p->tile_grid_h);
    for (int i = 0; i < AIM_SWATCH_COUNT; i++) {
        fprintf(fp, "SWATCH %d %u %u %u\n", i, p->swatches[i].r, p->swatches[i].g, p->swatches[i].b);
    }
    for (int32_t i = 0; i < p->recent_count && i < AIM_MAX_RECENT; i++) {
        if (p->recent_files[i][0]) fprintf(fp, "RECENT %s\n", p->recent_files[i]);
    }
    fclose(fp);
    return true;
}

bool aim_prefs_load(AimPrefs *p, const char *path) {
    if (!p) return false;
    aim_prefs_defaults(p);
    if (!path || !path[0]) return false;
    FILE *fp = fopen(path, "r");
    if (!fp) return false;

    char line[300];
    while (fgets(line, sizeof(line), fp)) {
        int a, b, c, d;
        if (sscanf(line, "CANVAS %d %d %d %d", &a, &b, &c, &d) == 4) {
            p->win_canvas = (AimWindowGeom){ a, b, c, d };
        } else if (sscanf(line, "TOOLS %d %d %d %d", &a, &b, &c, &d) == 4) {
            p->win_tools = (AimWindowGeom){ a, b, c, d };
        } else if (sscanf(line, "LAYERS %d %d %d %d", &a, &b, &c, &d) == 4) {
            p->win_layers = (AimWindowGeom){ a, b, c, d };
        } else if (sscanf(line, "COLOR %d %d %d %d", &a, &b, &c, &d) == 4) {
            p->win_color = (AimWindowGeom){ a, b, c, d };
        } else if (sscanf(line, "MATH %d", &a) == 1) {
            if (a >= 0 && a <= 2) p->math_mode = (AimMathMode)a;
        } else if (sscanf(line, "UNDO_MB %d", &a) == 1) {
            if (a >= 0 && a <= 512) p->undo_budget_mb = a;
        } else if (sscanf(line, "UNDO_SWAP %d", &a) == 1) {
            p->undo_disk_swap = (a != 0);
        } else if (sscanf(line, "THEME %d", &a) == 1) {
            if (a >= 0 && a < AIM_THEME_COUNT) p->ui_theme = (AimThemeId)a;
        } else if (strncmp(line, "VIEW_OPTS ", 10) == 0) {
            int e = 1;
            if (sscanf(line + 10, "%d %d %d %d %d", &a, &b, &c, &d, &e) >= 4) {
                p->show_rulers     = (a != 0);
                p->show_guides     = (b != 0);
                p->snap_guides     = (c != 0);
                p->show_pixel_grid = (d != 0);
                p->show_status_bar = (e != 0);
            }
        } else if (sscanf(line, "NATIVE_RTG %d", &a) == 1) {
            p->native_rtg_blit = (a != 0);
        } else if (sscanf(line, "LIVE_PREVIEW %d", &a) == 1) {
            p->live_drag_preview = (a != 0);
        } else if (sscanf(line, "TILE_GRID %d %d %d", &a, &b, &c) == 3) {
            p->show_tile_grid = (a != 0);
            if (b >= 4 && b <= 256) p->tile_grid_w = b;
            if (c >= 4 && c <= 256) p->tile_grid_h = c;
        } else if (sscanf(line, "SWATCH %d %d %d %d", &a, &b, &c, &d) == 4) {
            if (a >= 0 && a < AIM_SWATCH_COUNT) {
                p->swatches[a] = aim_rgba(aim_clamp_u8(b), aim_clamp_u8(c), aim_clamp_u8(d), 255);
            }
        } else if (strncmp(line, "RECENT ", 7) == 0 && p->recent_count < AIM_MAX_RECENT) {
            char *rp = line + 7;
            size_t len = strlen(rp);
            while (len > 0 && (rp[len - 1] == '\n' || rp[len - 1] == '\r')) rp[--len] = '\0';
            if (len > 0) {
                char *dst = p->recent_files[p->recent_count++];
                size_t cap = sizeof(p->recent_files[0]) - 1;
                if (len > cap) len = cap;
                memcpy(dst, rp, len);
                dst[len] = '\0';
            }
        }
    }
    fclose(fp);
    return true;
}
