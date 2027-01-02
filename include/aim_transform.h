#ifndef AIM_TRANSFORM_H
#define AIM_TRANSFORM_H

#include "aim_types.h"
#include "aim_document.h"

typedef struct AimClipboard {
    int32_t width;
    int32_t height;
    int32_t orig_x;
    int32_t orig_y;
    AimPixel *pixels;
} AimClipboard;

/* Clipboard operations (selection-mask aware, full undo support) */
void aim_clip_init(AimClipboard *clip);
void aim_clip_free(AimClipboard *clip);
bool aim_clip_has_data(const AimClipboard *clip);

bool aim_clip_copy(const AimDocument *doc, AimClipboard *clip);
bool aim_clip_copy_merged(AimDocument *doc, AimClipboard *clip);
bool aim_clip_cut(AimDocument *doc, AimClipboard *clip);
int32_t aim_clip_paste(AimDocument *doc, const AimClipboard *clip);

/* Geometric transforms (all record structural undo entries) */
bool aim_transform_flip_layer(AimDocument *doc, int32_t layer_index, bool horiz, bool vert);
bool aim_transform_flip_doc(AimDocument *doc, bool horiz, bool vert);
bool aim_transform_rotate_90(AimDocument *doc, bool clockwise);
bool aim_transform_rotate_180(AimDocument *doc);

/* FPU/Integer bilinear free rotation on active layer (angle_deg_x10: e.g. 150 = 15.0 deg) */
bool aim_transform_rotate_layer_free(AimDocument *doc, int32_t layer_index, int32_t angle_deg_x10);

/* Scale a single layer (pixels + mask) centered on its current position */
bool aim_transform_scale_layer(AimDocument *doc, int32_t layer_index,
                               int32_t new_w, int32_t new_h, bool bicubic);

/* Bilinear & Bicubic image resize (scales all layers and masks) & canvas crop/expand */
bool aim_transform_resize_image(AimDocument *doc, int32_t new_w, int32_t new_h);
bool aim_transform_resize_image_bicubic(AimDocument *doc, int32_t new_w, int32_t new_h);
bool aim_transform_resize_canvas(AimDocument *doc, int32_t new_w, int32_t new_h,
                                 int32_t anchor_x, int32_t anchor_y);

/* Canvas & layer cropping (all record structural undo entries) */
bool aim_transform_crop_canvas(AimDocument *doc, AimRect rect, bool delete_pixels);
bool aim_transform_crop_layer(AimDocument *doc, int32_t layer_index, AimRect doc_rect);
bool aim_transform_crop_layer_to_image(AimDocument *doc, int32_t layer_index);
bool aim_transform_crop_to_selection(AimDocument *doc);
bool aim_transform_trim_transparent(AimDocument *doc, uint8_t alpha_thresh);

/* Module 5: Free Transform / Perspective & 4-Corner Projective Quad Warp
 * dst_corners[0..3] = { TL, TR, BR, BL } in document coordinates. */
bool aim_transform_quad_warp(AimDocument *doc, int32_t layer_index,
                             const AimPoint dst_corners[4], bool bilinear);

/* Module 3: Sprite Sheet Import (slice sheet -> layers) & Export (layers -> sheet) */
AimDocument *aim_spritesheet_import(const AimPixel *sheet_pixels, int32_t sheet_w, int32_t sheet_h,
                                    int32_t tile_w, int32_t tile_h, bool skip_empty);
AimDocument *aim_spritesheet_export_doc(const AimDocument *src_doc, int32_t columns,
                                        int32_t padding_px, bool visible_only);

/* Render a single layer frame onto a doc-sized RGBA buffer (respecting offset/mask/opacity) */
void aim_anim_render_layer_frame(const AimDocument *doc, int32_t layer_index,
                                 AimPixel *out_buf);

/* Render flipbook frame with optional onion-skinning of prev (cyan) & next (orange) frames */
void aim_anim_render_flipbook_frame(const AimDocument *doc,
                                    const int32_t *frame_layers, int32_t frame_count,
                                    int32_t frame_idx, bool onion_skin,
                                    AimPixel *out_buf);

#endif /* AIM_TRANSFORM_H */
