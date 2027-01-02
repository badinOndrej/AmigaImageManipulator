#ifndef AIM_LAYER_H
#define AIM_LAYER_H

#include "aim_types.h"

#define AIM_OCC_TILE_SIZE  32
#define AIM_OCC_TILE_SHIFT 5

/* Module 4: Non-Destructive Live Layer Effects (persisted in .AIM v6) */
typedef struct AimLayerStyle {
    /* Drop Shadow */
    bool     shadow_enabled;
    int32_t  shadow_ox;       /* -64..+64 px */
    int32_t  shadow_oy;       /* -64..+64 px */
    int32_t  shadow_blur;     /* 0..32 px */
    uint8_t  shadow_opacity;  /* 0..255 */
    AimPixel shadow_color;

    /* Outer Glow */
    bool     glow_enabled;
    int32_t  glow_radius;     /* 1..32 px */
    uint8_t  glow_opacity;    /* 0..255 */
    AimPixel glow_color;

    /* Stroke / Outline */
    bool     stroke_enabled;
    int32_t  stroke_width;    /* 1..32 px */
    uint8_t  stroke_position; /* 0=Outside, 1=Center, 2=Inside */
    uint8_t  stroke_opacity;  /* 0..255 */
    AimPixel stroke_color;
} AimLayerStyle;

typedef struct AimLayer {
    char name[AIM_LAYER_NAME_LEN];
    int32_t width;
    int32_t height;
    int32_t offset_x;
    int32_t offset_y;
    uint8_t opacity;         /* 0..255 */
    AimBlendMode blend_mode;
    bool visible;
    bool locked;             /* Prevents all edits to pixels/mask */
    bool alpha_locked;       /* Photoshop "Lock Transparent Pixels" */
    AimPixel *pixels;        /* width * height RGBA pixels */

    /* Optional 8-bit per-pixel layer mask (0=hidden, 255=revealed) */
    uint8_t *mask;           /* NULL if no mask */
    bool mask_enabled;       /* Active during compositing when mask != NULL */
    bool editing_mask;       /* Tools/filters target mask instead of pixels */

    /* Editable Text Layer metadata (Module 2 + Module 6, persisted in .AIM v4..v6) */
    bool is_text_layer;
    char text_string[AIM_TEXT_MAX_LEN];
    char text_font[48];
    int32_t text_size;
    int32_t text_x;          /* Anchor/Frame X in layer-local coordinates */
    int32_t text_y;          /* Anchor/Frame Y in layer-local coordinates */
    AimPixel text_color;
    AimTextAlign text_align;
    int32_t text_box_w;      /* 0 = point text, >0 = resizable word-wrapping frame width */
    int32_t text_box_h;      /* 0 = auto height, >0 = resizable frame height */
    int32_t text_line_spacing;   /* Line height % of font_size (60..300, default 120) */
    int32_t text_letter_spacing; /* Extra horizontal tracking in px (-4..+32, default 0) */
    uint8_t text_style;          /* AIM_TEXT_STYLE_* bitmask (Bold/Italic/Underline/Outline) */
    uint8_t text_outline_width;  /* Outline stroke width in px (1..8, default 1) */
    AimPixel text_outline_color; /* Outline stroke RGBA */

    /* Layer Groups, Clipping Masks & Adjustment Layers (Module 4, .AIM v5) */
    bool is_group;           /* Group folder header (sits directly above its children) */
    bool group_collapsed;    /* UI collapse state for group children */
    uint16_t group_id;       /* Unique ID (>0) when is_group == true */
    uint16_t parent_group_id;/* Non-zero when layer belongs to a group */
    bool clipped;            /* Clipping mask: clip visibility to base layer below */

    AimAdjKind adj_kind;     /* Non-destructive live adjustment layer */
    int32_t adj_p0;          /* BC: brightness | HSL: hue | Levels: in_black */
    int32_t adj_p1;          /* BC: contrast   | HSL: sat | Levels: in_white */
    int32_t adj_p2;          /* HSL: light     | Levels: gamma_x100 */

    /* Non-Destructive Live Layer Effects (.AIM v6) + lazily-rebuilt render cache */
    AimLayerStyle style;
    bool      style_dirty;
    int32_t   fx_pad_l, fx_pad_t, fx_pad_r, fx_pad_b;
    int32_t   fx_w, fx_h;
    AimPixel *fx_behind;     /* Drop Shadow + Outer Glow + Outside Stroke */
    AimPixel *fx_above;      /* Center / Inside Stroke */

    /* Sparse 32x32 local tile occupancy map (0=empty, 1=non-empty, 2=unknown) */
    int32_t occ_cols;
    int32_t occ_rows;
    uint8_t *occ_tiles;
} AimLayer;

AimLayer *aim_layer_create(const char *name, int32_t w, int32_t h, AimPixel fill);
AimLayer *aim_layer_clone(const AimLayer *src, const char *new_name);
void aim_layer_destroy(AimLayer *layer);
void aim_layer_rasterize(AimLayer *layer);

void aim_layer_fill(AimLayer *layer, AimPixel color);
void aim_layer_fill_rect(AimLayer *layer, AimRect rect, AimPixel color);
void aim_layer_clear(AimLayer *layer);

bool aim_layer_get_pixel(const AimLayer *layer, int32_t doc_x, int32_t doc_y, AimPixel *out);
void aim_layer_set_pixel(AimLayer *layer, int32_t doc_x, int32_t doc_y, AimPixel color);

/* Layer mask helpers */
bool aim_layer_add_mask(AimLayer *layer, uint8_t initial_val);
void aim_layer_remove_mask(AimLayer *layer);
bool aim_layer_apply_mask(AimLayer *layer);
void aim_layer_invert_mask(AimLayer *layer);
bool aim_layer_get_mask(const AimLayer *layer, int32_t doc_x, int32_t doc_y, uint8_t *out);
void aim_layer_set_mask(AimLayer *layer, int32_t doc_x, int32_t doc_y, uint8_t val);

/* Sparse 32x32 tile occupancy helpers (Module 8.2) */
void aim_layer_occ_invalidate_all(AimLayer *layer);
void aim_layer_occ_invalidate_rect(AimLayer *layer, AimRect doc_rect);
bool aim_layer_rect_has_pixels(AimLayer *layer, AimRect doc_rect);

/* Non-Destructive Live Layer Effects (Module 4) */
void aim_layer_style_defaults(AimLayerStyle *st);
bool aim_layer_has_style(const AimLayer *layer);
void aim_layer_free_style_cache(AimLayer *layer);
void aim_layer_invalidate_style(AimLayer *layer);
bool aim_layer_rebuild_style_cache(AimLayer *layer);
void aim_layer_style_padding(const AimLayer *layer,
                             int32_t *pl, int32_t *pt, int32_t *pr, int32_t *pb);

#endif /* AIM_LAYER_H */
