#ifndef AIM_TYPES_H
#define AIM_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define AIM_VERSION_STR "2.2.0"
#define AIM_MAX_LAYERS  64
#define AIM_LAYER_NAME_LEN 48
#define AIM_TEXT_MAX_LEN 512
#define AIM_MAX_UNDO    20
#define AIM_MAX_LASSO_PTS 2048

/*
 * Canonical RGBA pixel format: always [R, G, B, A] in memory order on both
 * big-endian (m68k AmigaOS) and little-endian (x86_64 Linux) hosts.
 * Directly matches CyberGraphX RECTFMT_RGBA and SDL_PIXELFORMAT_RGBA32.
 */
typedef struct AimPixel {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} AimPixel;

typedef struct AimPoint {
    int32_t x;
    int32_t y;
} AimPoint;

typedef struct AimRect {
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
} AimRect;

typedef enum AimBlendMode {
    AIM_BLEND_NORMAL = 0,
    AIM_BLEND_MULTIPLY,
    AIM_BLEND_SCREEN,
    AIM_BLEND_OVERLAY,
    AIM_BLEND_DARKEN,
    AIM_BLEND_LIGHTEN,
    AIM_BLEND_ADD,
    AIM_BLEND_SUBTRACT,
    AIM_BLEND_DIFFERENCE,
    AIM_BLEND_SOFT_LIGHT,
    AIM_BLEND_HARD_LIGHT,
    AIM_BLEND_COLOR_DODGE,
    AIM_BLEND_COLOR_BURN,
    AIM_BLEND_EXCLUSION,
    AIM_BLEND_HUE,
    AIM_BLEND_SATURATION,
    AIM_BLEND_COLOR,
    AIM_BLEND_LUMINOSITY,
    AIM_BLEND_COUNT
} AimBlendMode;

typedef enum AimToolType {
    /* Row 1: Move & Basic Selections */
    AIM_TOOL_MOVE = 0,
    AIM_TOOL_MARQUEE,
    AIM_TOOL_ELLIPSE_SEL,
    AIM_TOOL_LASSO,
    /* Row 2: Advanced Selections, Crop & Bezier Pen */
    AIM_TOOL_POLY_SEL,
    AIM_TOOL_WAND,
    AIM_TOOL_CROP,
    AIM_TOOL_PEN,
    /* Row 3: Core Paint, Fill & Gradient */
    AIM_TOOL_BRUSH,
    AIM_TOOL_ERASER,
    AIM_TOOL_FILL,
    AIM_TOOL_GRADIENT,
    /* Row 4: Sample & Retouch */
    AIM_TOOL_EYEDROPPER,
    AIM_TOOL_CLONE,
    AIM_TOOL_HEAL,
    AIM_TOOL_SMUDGE,
    /* Row 5: Tone Tools & Line */
    AIM_TOOL_DODGE,
    AIM_TOOL_BURN,
    AIM_TOOL_SPONGE,
    AIM_TOOL_LINE,
    /* Row 6: Shapes, Text & Measure */
    AIM_TOOL_RECT,
    AIM_TOOL_ELLIPSE,
    AIM_TOOL_TEXT,
    AIM_TOOL_MEASURE,
    AIM_TOOL_COUNT
} AimToolType;

typedef enum AimGradientType {
    AIM_GRAD_LINEAR = 0,
    AIM_GRAD_RADIAL,
    AIM_GRAD_REFLECTED,
    AIM_GRAD_DIAMOND,
    AIM_GRAD_TYPE_COUNT
} AimGradientType;

typedef enum AimGradientMode {
    AIM_GRAD_FG_BG = 0,
    AIM_GRAD_FG_TRANSPARENT,
    AIM_GRAD_MULTI_STOP,
    AIM_GRAD_MODE_COUNT
} AimGradientMode;

typedef enum AimTextAlign {
    AIM_TEXT_ALIGN_LEFT = 0,
    AIM_TEXT_ALIGN_CENTER,
    AIM_TEXT_ALIGN_RIGHT,
    AIM_TEXT_ALIGN_JUSTIFY,
    AIM_TEXT_ALIGN_COUNT
} AimTextAlign;

/* Synthetic typography style bitmask (Module 6) */
#define AIM_TEXT_STYLE_BOLD      0x01U
#define AIM_TEXT_STYLE_ITALIC    0x02U
#define AIM_TEXT_STYLE_UNDERLINE 0x04U
#define AIM_TEXT_STYLE_OUTLINE   0x08U

typedef enum AimToneRange {
    AIM_TONE_SHADOWS = 0,
    AIM_TONE_MIDTONES,
    AIM_TONE_HIGHLIGHTS,
    AIM_TONE_RANGE_COUNT
} AimToneRange;

typedef enum AimToneMode {
    AIM_TONE_DODGE = 0,
    AIM_TONE_BURN,
    AIM_TONE_SPONGE_SAT,
    AIM_TONE_SPONGE_DESAT
} AimToneMode;

typedef enum AimSymmetryMode {
    AIM_SYM_NONE = 0,
    AIM_SYM_HORIZ,
    AIM_SYM_VERT,
    AIM_SYM_QUAD,
    AIM_SYM_RADIAL6,
    AIM_SYM_RADIAL8,
    AIM_SYM_COUNT
} AimSymmetryMode;

typedef enum AimSelOp {
    AIM_SEL_REPLACE = 0,
    AIM_SEL_ADD,        /* Shift: Union */
    AIM_SEL_SUBTRACT,   /* Alt: Difference */
    AIM_SEL_INTERSECT   /* Shift+Alt: Intersection */
} AimSelOp;

typedef enum AimAdjKind {
    AIM_ADJ_NONE = 0,
    AIM_ADJ_BC,         /* Brightness (-100..100), Contrast (-100..100) */
    AIM_ADJ_HSL,        /* Hue (-180..180), Sat (-100..100), Light (-100..100) */
    AIM_ADJ_LEVELS,     /* InBlack (0..254), InWhite (1..255), Gamma*100 (20..300) */
    AIM_ADJ_INVERT,     /* Live Invert */
    AIM_ADJ_COUNT
} AimAdjKind;

typedef enum AimMathMode {
    AIM_MATH_AUTO = 0,
    AIM_MATH_INTEGER,
    AIM_MATH_FPU
} AimMathMode;

/* Module 3: Live non-destructive Indexed / AGA / OCS Soft-Proofing modes */
typedef enum AimSoftProofMode {
    AIM_PROOF_OFF = 0,
    AIM_PROOF_AGA256,   /* 256-color AGA 24-bit palette */
    AIM_PROOF_OCS32,    /* 32-color OCS/ECS 12-bit palette */
    AIM_PROOF_HAM8,     /* AGA HAM8 (64-color base + 6-bit Hold-and-Modify) */
    AIM_PROOF_HAM6,     /* OCS/ECS HAM6 (16-color base + 4-bit Hold-and-Modify) */
    AIM_PROOF_EHB,      /* OCS/ECS 64-color Extra Half-Brite (32 + 32 half-bright) */
    AIM_PROOF_COUNT
} AimSoftProofMode;

typedef enum AimError {
    AIM_OK = 0,
    AIM_ERR_NOMEM,
    AIM_ERR_INVALID,
    AIM_ERR_IO,
    AIM_ERR_UNSUPPORTED,
    AIM_ERR_LIMIT
} AimError;

static inline AimPixel aim_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    AimPixel p = { r, g, b, a };
    return p;
}

static inline uint8_t aim_clamp_u8(int32_t v) {
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (uint8_t)v;
}

static inline bool aim_rect_empty(AimRect r) {
    return r.w <= 0 || r.h <= 0;
}

static inline AimRect aim_rect_make(int32_t x, int32_t y, int32_t w, int32_t h) {
    AimRect r = { x, y, w, h };
    return r;
}

static inline AimRect aim_rect_clip(AimRect r, int32_t max_w, int32_t max_h) {
    if (r.w <= 0 || r.h <= 0) return aim_rect_make(0, 0, 0, 0);
    int32_t x0 = r.x < 0 ? 0 : r.x;
    int32_t y0 = r.y < 0 ? 0 : r.y;
    int32_t x1 = r.x + r.w;
    int32_t y1 = r.y + r.h;
    if (x1 > max_w) x1 = max_w;
    if (y1 > max_h) y1 = max_h;
    if (x1 <= x0 || y1 <= y0) return aim_rect_make(0, 0, 0, 0);
    return aim_rect_make(x0, y0, x1 - x0, y1 - y0);
}

static inline AimRect aim_rect_union(AimRect a, AimRect b) {
    if (aim_rect_empty(a)) return b;
    if (aim_rect_empty(b)) return a;
    int32_t x0 = a.x < b.x ? a.x : b.x;
    int32_t y0 = a.y < b.y ? a.y : b.y;
    int32_t x1 = (a.x + a.w) > (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    int32_t y1 = (a.y + a.h) > (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    return aim_rect_make(x0, y0, x1 - x0, y1 - y0);
}

static inline AimRect aim_rect_intersect(AimRect a, AimRect b) {
    if (aim_rect_empty(a) || aim_rect_empty(b)) return aim_rect_make(0, 0, 0, 0);
    int32_t x0 = a.x > b.x ? a.x : b.x;
    int32_t y0 = a.y > b.y ? a.y : b.y;
    int32_t x1 = (a.x + a.w) < (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    int32_t y1 = (a.y + a.h) < (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    if (x1 <= x0 || y1 <= y0) return aim_rect_make(0, 0, 0, 0);
    return aim_rect_make(x0, y0, x1 - x0, y1 - y0);
}

/* Portable screen-native RTG pixel formats (maps 1:1 to CyberGraphX/Picasso96 PIXFMT_*) */
typedef enum AimNativePixFmt {
    AIM_PIXFMT_NONE = 0,
    AIM_PIXFMT_RGBA32,
    AIM_PIXFMT_ARGB32,
    AIM_PIXFMT_BGRA32,
    AIM_PIXFMT_RGB24,
    AIM_PIXFMT_BGR24,
    AIM_PIXFMT_RGB16,
    AIM_PIXFMT_RGB16PC,
    AIM_PIXFMT_BGR16,
    AIM_PIXFMT_BGR16PC,
    AIM_PIXFMT_RGB15,
    AIM_PIXFMT_RGB15PC,
    AIM_PIXFMT_BGR15,
    AIM_PIXFMT_BGR15PC
} AimNativePixFmt;

const char *aim_blend_mode_name(AimBlendMode mode);
const char *aim_tool_name(AimToolType tool);

#endif /* AIM_TYPES_H */
