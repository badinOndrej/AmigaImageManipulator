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

typedef struct AimBrush {
    int32_t diameter;        /* 1..128 */
    uint8_t hardness;        /* 0..255 (0=softest, 255=hard edge) */
    uint8_t opacity;         /* 0..255 */
    uint8_t flow;            /* 0..255 */
    int32_t spacing_pct;     /* 10..200 (% of diameter) */

    /* Custom brush shape, scatter, angle jitter & loadable grayscale tip */
    AimBrushShape shape;
    uint8_t scatter_pct;     /* 0..100 */
    uint8_t angle_jitter;    /* 0..100 */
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

/* Clone Stamp tool */
AimRect aim_tool_clone_dab(AimDocument *doc, AimBrush *brush,
                           int32_t dst_x, int32_t dst_y,
                           int32_t src_x, int32_t src_y);
AimRect aim_tool_clone_stroke(AimDocument *doc, AimBrush *brush,
                              int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                              int32_t offset_x, int32_t offset_y);

/* Smudge tool */
void aim_smudge_init(AimSmudgeState *sm);
void aim_smudge_free(AimSmudgeState *sm);
void aim_tool_smudge_begin(AimDocument *doc, AimBrush *brush, AimSmudgeState *sm,
                           int32_t cx, int32_t cy);
AimRect aim_tool_smudge_stroke(AimDocument *doc, AimBrush *brush, AimSmudgeState *sm,
                               int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                               uint8_t strength);

/* Text rendering (render to RGBA bitmap or stamp onto a new raster layer) */
bool aim_text_render_bitmap(const char *text, const char *font_name,
                            int32_t font_size, AimPixel color,
                            AimPixel **out_pixels, int32_t *out_w, int32_t *out_h);
int32_t aim_text_render_layer(AimDocument *doc, const char *text,
                              const char *font_name, int32_t font_size,
                              int32_t doc_x, int32_t doc_y, AimPixel color);

#ifdef __AMIGA__
/* AmigaOS diskfont.library / graphics.library anti-aliased text rasterizer */
bool aim_amiga_render_text_bitmap(const char *text, const char *font_name,
                                  int32_t font_size, AimPixel color,
                                  AimPixel **out_pixels, int32_t *out_w, int32_t *out_h);
#endif

#endif /* AIM_TOOLS_H */
