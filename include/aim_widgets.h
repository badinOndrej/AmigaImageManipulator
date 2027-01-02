#ifndef AIM_WIDGETS_H
#define AIM_WIDGETS_H

#include "aim_types.h"
#include "aim_layer.h"
#include "aim_document.h"

#define AIM_SWATCH_COUNT 8
#define AIM_MAX_RECENT   6

typedef enum AimThemeId {
    AIM_THEME_DARK_STUDIO = 0,
    AIM_THEME_WORKBENCH,
    AIM_THEME_MIDNIGHT,
    AIM_THEME_COUNT
} AimThemeId;

typedef struct AimWindowGeom {
    int32_t x, y, w, h;
} AimWindowGeom;

typedef struct AimPrefs {
    AimWindowGeom win_canvas;
    AimWindowGeom win_tools;
    AimWindowGeom win_layers;
    AimWindowGeom win_color;
    AimMathMode math_mode;
    AimPixel swatches[AIM_SWATCH_COUNT];
    int32_t undo_budget_mb;   /* 0 = unlimited, default 8 MB */
    bool undo_disk_swap;      /* Spill older RLE undo entries to T: / /tmp */
    AimThemeId ui_theme;      /* Dark Studio / Classic Workbench 3.x / Midnight */
    bool show_rulers;
    bool show_guides;
    bool snap_guides;
    bool show_pixel_grid;
    bool show_tile_grid;      /* Module 3: WxH sprite tile grid overlay */
    int32_t tile_grid_w;      /* Default 16 (4..256) */
    int32_t tile_grid_h;      /* Default 16 (4..256) */
    bool show_status_bar;
    bool native_rtg_blit;     /* Use screen-native RTG pixel format + hardware ClipBlit panning */
    bool live_drag_preview;   /* Live-update canvas while dragging sliders/pivots (false=on release) */
    char recent_files[AIM_MAX_RECENT][256];
    int32_t recent_count;
    bool valid;
} AimPrefs;

/* Pure-integer HSV <-> RGB conversion (h: 0..359, s/v: 0..255) */
void aim_rgb_to_hsv(AimPixel rgb, int32_t *out_h, uint8_t *out_s, uint8_t *out_v);
AimPixel aim_hsv_to_rgb(int32_t h, uint8_t s, uint8_t v);

/* 24-bit RTG HSV Color Wheel & Brightness Bar rasterizers (pure integer) */
void aim_widget_render_color_wheel(AimPixel *buf, int32_t size, uint8_t value,
                                   AimPixel bg_color);
void aim_widget_render_value_bar(AimPixel *buf, int32_t w, int32_t h,
                                 int32_t hue, uint8_t sat);
bool aim_widget_color_wheel_pick(int32_t lx, int32_t ly, int32_t size, uint8_t value,
                                 int32_t *out_h, uint8_t *out_s, AimPixel *out_rgb);
void aim_widget_color_wheel_pos(int32_t hue, uint8_t sat, int32_t size,
                                int32_t *out_x, int32_t *out_y);

/* Crisp 3D-beveled RTG Tool Icon renderer (16x16 glyph centered in size x size) */
void aim_widget_render_tool_icon(AimToolType tool, AimPixel *buf, int32_t size,
                                 bool selected, bool hovered);
void aim_widget_render_tool_icon_themed(AimToolType tool, AimPixel *buf, int32_t size,
                                        bool selected, bool hovered,
                                        AimPixel face, AimPixel hi, AimPixel lo,
                                        AimPixel fg, AimPixel sh);

/* Live RTG Layer Thumbnail renderer (checkerboard + layer RGBA preview) */
void aim_widget_render_layer_thumb(const AimLayer *layer, AimPixel *buf,
                                   int32_t tw, int32_t th);

/* Compute 256-bin luminance histogram of active layer (clipped to selection) */
void aim_widget_compute_histogram(const AimDocument *doc, uint32_t hist[256]);

/* Gradient, Tone, Symmetry & Text display names */
const char *aim_grad_type_name(AimGradientType type);
const char *aim_grad_mode_name(AimGradientMode mode);
const char *aim_tone_range_name(AimToneRange range);
const char *aim_symmetry_name(AimSymmetryMode mode);
const char *aim_text_align_name(AimTextAlign align);
const char *aim_theme_name(AimThemeId theme);

/* Preferences load/save (ENVARC:AIM.prefs on AmigaOS, ~/.aim.prefs on Linux) */
void aim_prefs_defaults(AimPrefs *p);
void aim_prefs_add_recent(AimPrefs *p, const char *path);
bool aim_prefs_save(const AimPrefs *p, const char *path);
bool aim_prefs_load(AimPrefs *p, const char *path);

#endif /* AIM_WIDGETS_H */
