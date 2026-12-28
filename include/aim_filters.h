#ifndef AIM_FILTERS_H
#define AIM_FILTERS_H

#include "aim_types.h"
#include "aim_document.h"

/* All filters operate on the active layer (clipped to active selection if set)
 * and automatically record an undo entry + mark the document dirty. */

bool aim_filter_brightness_contrast(AimDocument *doc, int32_t brightness, int32_t contrast);
bool aim_filter_hsl(AimDocument *doc, int32_t hue_deg, int32_t sat_pct, int32_t light_pct);
bool aim_filter_levels(AimDocument *doc, uint8_t in_black, uint8_t in_white,
                       int32_t gamma_x100, uint8_t out_black, uint8_t out_white);
bool aim_filter_invert(AimDocument *doc);
bool aim_filter_grayscale(AimDocument *doc);
bool aim_filter_gaussian_blur(AimDocument *doc, int32_t radius_fp8);
bool aim_filter_sharpen(AimDocument *doc, int32_t strength_pct);
bool aim_filter_unsharp_mask(AimDocument *doc, int32_t radius_fp8, int32_t amount_pct, uint8_t threshold);
bool aim_filter_motion_blur(AimDocument *doc, int32_t distance_px, int32_t angle_deg);
bool aim_filter_radial_blur(AimDocument *doc, int32_t strength_pct, bool zoom_mode);
bool aim_filter_twirl(AimDocument *doc, int32_t angle_deg);
bool aim_filter_wave(AimDocument *doc, int32_t amp_px, int32_t wavelength_px);
bool aim_filter_edge_detect(AimDocument *doc);
bool aim_filter_emboss(AimDocument *doc);

/* Milestone 7 ("GIMP-ify") filters & generators */
bool aim_filter_color_to_alpha(AimDocument *doc, AimPixel key_color,
                               uint8_t trans_thresh, uint8_t opaq_thresh);
bool aim_filter_add_noise(AimDocument *doc, int32_t strength,
                          bool monochrome, bool gaussian);
bool aim_filter_lens_flare(AimDocument *doc, int32_t cx_pct, int32_t cy_pct,
                           int32_t radius_pct, int32_t intensity_pct);
bool aim_filter_drop_shadow(AimDocument *doc, int32_t off_x, int32_t off_y,
                            int32_t blur_radius_fp8, uint8_t opacity,
                            AimPixel color, bool new_layer);
bool aim_filter_bevel_chamfer(AimDocument *doc, int32_t width_px, int32_t depth_pct,
                              int32_t angle_deg, int32_t style);
bool aim_filter_pixelate(AimDocument *doc, int32_t block_px);
bool aim_filter_pinch(AimDocument *doc, int32_t amount_pct);
bool aim_filter_ripple(AimDocument *doc, int32_t amp_px, int32_t wavelength_px);
bool aim_filter_shear(AimDocument *doc, int32_t shear_x_pct, int32_t shear_y_pct);

#endif /* AIM_FILTERS_H */
