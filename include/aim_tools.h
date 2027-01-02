#ifndef AIM_TOOLS_H
#define AIM_TOOLS_H

#include "aim_types.h"
#include "aim_document.h"

typedef enum AimBrushShape {
    AIM_BRUSH_ROUND = 0,
    AIM_BRUSH_CALLIGRAPHY,
    AIM_BRUSH_SQUARE,
    AIM_BRUSH_CHALK,
    AIM_BRUSH_STAR,
    AIM_BRUSH_SPLATTER,
    AIM_BRUSH_CUSTOM,
    AIM_BRUSH_SHAPE_COUNT
} AimBrushShape;

#define AIM_MAX_ABR_TIPS      64
#define AIM_MAX_GRAD_STOPS    8
#define AIM_GRAD_PRESET_COUNT 6
#define AIM_MAX_PATH_NODES    64

typedef struct AimBezierNode {
    int32_t x, y;
    int32_t in_x, in_y;
    int32_t out_x, out_y;
    bool has_handles;
} AimBezierNode;

typedef struct AimAbrEntry {
    char name[32];
    int32_t width;
    int32_t height;
    uint32_t block_offset;
    uint32_t block_size;
} AimAbrEntry;

typedef struct AimAbrCatalog {
    int32_t count;
    uint16_t version;
    AimAbrEntry entries[AIM_MAX_ABR_TIPS];
} AimAbrCatalog;

typedef struct AimGradStop {
    uint8_t pos;      /* 0..255 */
    AimPixel color;   /* RGBA (supports per-stop opacity) */
} AimGradStop;

typedef struct AimGradientRamp {
    AimGradStop stops[AIM_MAX_GRAD_STOPS];
    int32_t count;
    char name[24];
} AimGradientRamp;

typedef struct AimBrush {
    int32_t diameter;        /* 1..128 */
    uint8_t hardness;        /* 0..255 (0=softest, 255=hard edge) */
    uint8_t opacity;         /* 0..255 */
    uint8_t flow;            /* 0..255 */
    int32_t spacing_pct;     /* 10..200 (% of diameter) */

    /* Custom brush shape, rotation, dynamics & loadable grayscale tip */
    AimBrushShape shape;
    int32_t rotation_deg;    /* 0..359 base rotation angle */
    uint8_t scatter_pct;     /* 0..100 */
    uint8_t angle_jitter;    /* 0..100 */
    uint8_t size_jitter;     /* 0..100 */
    uint8_t opacity_jitter;  /* 0..100 */
    bool    pixel_perfect;   /* Module 3: 1px L-corner removal for pixel art */
    bool    pattern_dither;  /* Module 3: ordered 4x4 Bayer pattern dither brush */
    uint8_t *custom_tip;     /* Optional loaded grayscale tip (0..255) */
    int32_t custom_w;
    int32_t custom_h;
    uint32_t custom_gen;
    char custom_name[32];
    uint32_t rng_state;

    /* Cached dab alpha mask */
    uint8_t *dab_cache;
    int32_t cached_diameter;
    uint8_t cached_hardness;
    uint8_t cached_flow;
    AimBrushShape cached_shape;
    uint32_t cached_custom_gen;
} AimBrush;

const char *aim_brush_shape_name(AimBrushShape shape);
bool aim_brush_set_custom_tip(AimBrush *brush, const uint8_t *gray,
                              int32_t w, int32_t h, const char *name);
bool aim_brush_load_tip_file(AimBrush *brush, const char *path);
bool aim_brush_abr_list(const char *path, AimAbrCatalog *out);
bool aim_brush_load_abr_index(AimBrush *brush, const char *path, int32_t index);
void aim_brush_render_preview(AimBrush *brush, AimPixel *buf, int32_t size, AimPixel fg_color);

typedef struct AimSmudgeState {
    AimPixel *pickup;
    int32_t diameter;
    bool active;
} AimSmudgeState;

void aim_brush_init(AimBrush *brush);
void aim_brush_free(AimBrush *brush);
void aim_brush_ensure_cache(AimBrush *brush);

/* Paint operations on active layer */
AimRect aim_tool_stamp_dab(AimDocument *doc, AimBrush *brush,
                           int32_t cx, int32_t cy, AimPixel color, bool erase);
AimRect aim_tool_stroke_line(AimDocument *doc, AimBrush *brush,
                             int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                             AimPixel color, bool erase);

/* Flood fill (tolerance 0..255 per channel) */
AimRect aim_tool_flood_fill(AimDocument *doc, int32_t x, int32_t y,
                            AimPixel color, uint8_t tolerance);

/* Shape tools */
AimRect aim_tool_draw_line_shape(AimDocument *doc, AimBrush *brush,
                                 int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                 AimPixel color);
AimRect aim_tool_draw_rect_shape(AimDocument *doc, AimRect rect,
                                 AimPixel color, bool filled, int32_t border_px);
AimRect aim_tool_draw_ellipse_shape(AimDocument *doc, AimRect rect,
                                    AimPixel color, bool filled, int32_t border_px);

/* Gradient tool (selection-mask & layer-mask aware, optional Bayer dither) */
AimRect aim_tool_gradient(AimDocument *doc,
                          int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                          AimPixel c0, AimPixel c1,
                          AimGradientType type, AimGradientMode mode, bool dither);

/* Multi-Stop Gradient Ramp API */
const char *aim_grad_preset_name(int32_t preset_idx);
void aim_grad_ramp_preset(AimGradientRamp *ramp, int32_t preset_idx, AimPixel fg, AimPixel bg);
void aim_grad_ramp_sort(AimGradientRamp *ramp);
AimPixel aim_grad_ramp_sample(const AimGradientRamp *ramp, uint8_t t);
AimRect aim_tool_gradient_ramp(AimDocument *doc,
                               int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                               const AimGradientRamp *ramp,
                               AimGradientType type, bool reverse, bool dither);

/* Clone Stamp & Healing Brush tools */
AimRect aim_tool_clone_dab(AimDocument *doc, AimBrush *brush,
                           int32_t dst_x, int32_t dst_y,
                           int32_t src_x, int32_t src_y);
AimRect aim_tool_clone_stroke(AimDocument *doc, AimBrush *brush,
                              int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                              int32_t offset_x, int32_t offset_y);
AimRect aim_tool_heal_dab(AimDocument *doc, AimBrush *brush,
                          int32_t dst_x, int32_t dst_y,
                          int32_t src_x, int32_t src_y);
AimRect aim_tool_heal_stroke(AimDocument *doc, AimBrush *brush,
                             int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                             int32_t offset_x, int32_t offset_y);

/* Dodge, Burn & Sponge local tone/saturation tools */
AimRect aim_tool_tone_dab(AimDocument *doc, AimBrush *brush,
                          int32_t cx, int32_t cy,
                          AimToneMode mode, AimToneRange range, uint8_t exposure);
AimRect aim_tool_tone_stroke(AimDocument *doc, AimBrush *brush,
                             int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                             AimToneMode mode, AimToneRange range, uint8_t exposure);

/* Cubic Bezier Path flattening & stroking */
int32_t aim_tool_bezier_flatten(const AimBezierNode *nodes, int32_t count, bool closed,
                                AimPoint *out_pts, int32_t max_pts);
AimRect aim_tool_stroke_path(AimDocument *doc, AimBrush *brush,
                             const AimBezierNode *nodes, int32_t count, bool closed,
                             AimPixel color);

/* Smudge tool */
void aim_smudge_init(AimSmudgeState *sm);
void aim_smudge_free(AimSmudgeState *sm);
void aim_tool_smudge_begin(AimDocument *doc, AimBrush *brush, AimSmudgeState *sm,
                           int32_t cx, int32_t cy);
AimRect aim_tool_smudge_stroke(AimDocument *doc, AimBrush *brush, AimSmudgeState *sm,
                               int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                               uint8_t strength);

/* Extended Typography properties (Module 6) */
typedef struct AimTextProps {
    const char  *text;
    const char  *font_name;
    int32_t      font_size;
    AimPixel     color;
    AimTextAlign align;
    int32_t      box_w;          /* 0 = point text (unwrapped), >0 = word-wrapping frame width */
    int32_t      box_h;          /* 0 = auto height, >0 = resizable frame height */
    int32_t      line_spacing;   /* Line height % of font_size (60..300, default 120) */
    int32_t      letter_spacing; /* Extra horizontal tracking in px (-4..+32, default 0) */
    uint8_t      style_flags;    /* AIM_TEXT_STYLE_* bitmask */
    uint8_t      outline_width;  /* 1..8 px when AIM_TEXT_STYLE_OUTLINE is set */
    AimPixel     outline_color;  /* Outline stroke RGBA */
} AimTextProps;

void aim_text_props_defaults(AimTextProps *props);
void aim_text_props_from_layer(const AimLayer *layer, AimTextProps *out);

/* Editable Text rendering (render to RGBA bitmap, create or update editable text layer) */
bool aim_text_render_bitmap(const char *text, const char *font_name,
                            int32_t font_size, AimPixel color,
                            AimPixel **out_pixels, int32_t *out_w, int32_t *out_h);
bool aim_text_render_bitmap_ex(const AimTextProps *props,
                               AimPixel **out_pixels, int32_t *out_w, int32_t *out_h);
int32_t aim_text_render_layer(AimDocument *doc, const char *text,
                              const char *font_name, int32_t font_size,
                              int32_t doc_x, int32_t doc_y, AimPixel color);
int32_t aim_text_render_layer_ex(AimDocument *doc, const char *text,
                                 const char *font_name, int32_t font_size,
                                 int32_t doc_x, int32_t doc_y, AimPixel color,
                                 AimTextAlign align);
int32_t aim_text_render_layer_props(AimDocument *doc, const AimTextProps *props,
                                    int32_t doc_x, int32_t doc_y);
bool aim_text_update_layer(AimDocument *doc, int32_t layer_index,
                           const char *text, const char *font_name,
                           int32_t font_size, AimPixel color, AimTextAlign align);
bool aim_text_update_layer_props(AimDocument *doc, int32_t layer_index,
                                 const AimTextProps *props,
                                 int32_t new_text_x, int32_t new_text_y,
                                 bool record_undo);
bool aim_text_layer_bounds(const AimLayer *layer, AimRect *out_doc_rect);
bool aim_text_layer_frame(const AimLayer *layer, AimRect *out_doc_rect);
int32_t aim_text_hit_test(const AimDocument *doc, int32_t doc_x, int32_t doc_y);
/* Handle indices: 0=NW, 1=N, 2=NE, 3=E, 4=SE, 5=S, 6=SW, 7=W, 8=inside body, -1=miss */
int32_t aim_text_hit_handle(const AimLayer *layer, int32_t doc_x, int32_t doc_y, int32_t tol);
/* Caret layout helpers for direct on-canvas typing */
bool aim_text_layout_caret(const AimLayer *layer, int32_t byte_pos,
                           int32_t *out_doc_x, int32_t *out_doc_y, int32_t *out_h);
int32_t aim_text_caret_from_point(const AimLayer *layer, int32_t doc_x, int32_t doc_y);

#ifdef __AMIGA__
/* AmigaOS diskfont.library / graphics.library anti-aliased text rasterizer */
typedef struct AimAmigaFont AimAmigaFont;
AimAmigaFont *aim_amiga_font_open(const char *font_name, int32_t font_size);
void aim_amiga_font_close(AimAmigaFont *f);
int32_t aim_amiga_font_height(const AimAmigaFont *f);
int32_t aim_amiga_font_baseline(const AimAmigaFont *f);
int32_t aim_amiga_font_actual_size(const AimAmigaFont *f);
int32_t aim_amiga_font_char_width(const AimAmigaFont *f, uint8_t ch);
int32_t aim_amiga_font_measure_run(const AimAmigaFont *f, const char *text, int32_t len,
                                   int32_t letter_spacing, int32_t justify_extra_px,
                                   int32_t justify_spaces);
bool aim_amiga_font_render_run_alpha(const AimAmigaFont *f, const char *text, int32_t len,
                                     int32_t letter_spacing, int32_t justify_extra_px,
                                     int32_t justify_spaces,
                                     uint8_t **out_alpha, int32_t *out_w, int32_t *out_h);
bool aim_amiga_render_text_bitmap(const char *text, const char *font_name,
                                  int32_t font_size, AimPixel color,
                                  AimPixel **out_pixels, int32_t *out_w, int32_t *out_h);
#endif

#endif /* AIM_TOOLS_H */
