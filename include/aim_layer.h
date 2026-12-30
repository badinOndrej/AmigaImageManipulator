#ifndef AIM_LAYER_H
#define AIM_LAYER_H

#include "aim_types.h"

#define AIM_OCC_TILE_SIZE  32
#define AIM_OCC_TILE_SHIFT 5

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

    /* Editable Text Layer metadata (Module 2, persisted in .AIM v4) */
    bool is_text_layer;
    char text_string[128];
    char text_font[48];
    int32_t text_size;
    int32_t text_x;          /* Anchor X in layer-local coordinates */
    int32_t text_y;          /* Anchor Y in layer-local coordinates */
    AimPixel text_color;
    AimTextAlign text_align;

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

#endif /* AIM_LAYER_H */
