#ifndef AIM_FILTERS_H
#define AIM_FILTERS_H

#include "aim_types.h"
#include "aim_document.h"
#include "aim_tools.h"

#define AIM_MAX_CURVE_PTS 12

typedef enum AimCurveChannel {
    AIM_CURVE_RGB = 0,
    AIM_CURVE_RED,
    AIM_CURVE_GREEN,
    AIM_CURVE_BLUE,
    AIM_CURVE_ALPHA,
    AIM_CURVE_CHANNEL_COUNT
} AimCurveChannel;

typedef struct AimCurvePoint {
    uint8_t x;
    uint8_t y;
} AimCurvePoint;

typedef struct AimCurveChannelData {
    AimCurvePoint pts[AIM_MAX_CURVE_PTS];
    int32_t count;
} AimCurveChannelData;

typedef struct AimCurvesParams {
    AimCurveChannelData ch[AIM_CURVE_CHANNEL_COUNT];
} AimCurvesParams;

typedef struct AimColorBalanceParams {
    int32_t shadows[3];     /* -100..+100: [0]=Cyan/Red, [1]=Magenta/Green, [2]=Yellow/Blue */
    int32_t midtones[3];    /* -100..+100 */
    int32_t highlights[3];  /* -100..+100 */
    bool preserve_luma;
} AimColorBalanceParams;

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

/* Module 3: Color & Tone Adjustments */
void aim_curves_init(AimCurvesParams *p);
void aim_curve_sort_points(AimCurveChannelData *cd);
void aim_curve_build_lut(const AimCurveChannelData *cd, uint8_t lut[256]);
bool aim_filter_curves(AimDocument *doc, const AimCurvesParams *params);

void aim_color_balance_init(AimColorBalanceParams *p);
bool aim_filter_color_balance(AimDocument *doc, const AimColorBalanceParams *params);

bool aim_filter_auto_levels(AimDocument *doc);
bool aim_filter_auto_contrast(AimDocument *doc);
bool aim_filter_auto_white_balance(AimDocument *doc);

bool aim_filter_threshold(AimDocument *doc, uint8_t level);
bool aim_filter_posterize(AimDocument *doc, int32_t levels);
bool aim_filter_channel_mixer(AimDocument *doc,
                              const int32_t r_mix[4],
                              const int32_t g_mix[4],
                              const int32_t b_mix[4],
                              bool monochrome);
bool aim_filter_gradient_map(AimDocument *doc, const AimGradientRamp *ramp, bool reverse);

/* Module 5: Pivot-aware distort/radial/flare filters (pivot_doc_x/y may lie outside layer bounds!) */
bool aim_filter_radial_blur_at(AimDocument *doc, int32_t strength_pct, bool zoom_mode,
                               int32_t pivot_doc_x, int32_t pivot_doc_y);
bool aim_filter_twirl_at(AimDocument *doc, int32_t angle_deg,
                         int32_t pivot_doc_x, int32_t pivot_doc_y);
bool aim_filter_pinch_at(AimDocument *doc, int32_t amount_pct,
                         int32_t pivot_doc_x, int32_t pivot_doc_y);
bool aim_filter_ripple_at(AimDocument *doc, int32_t amp_px, int32_t wavelength_px,
                          int32_t pivot_doc_x, int32_t pivot_doc_y);
bool aim_filter_shear_at(AimDocument *doc, int32_t shear_x_pct, int32_t shear_y_pct,
                         int32_t pivot_doc_x, int32_t pivot_doc_y);
bool aim_filter_lens_flare_at(AimDocument *doc, int32_t pivot_doc_x, int32_t pivot_doc_y,
                              int32_t radius_pct, int32_t intensity_pct);

/* Module 5: New Filters & Generators */
bool aim_filter_lens_blur(AimDocument *doc, int32_t radius_px,
                          int32_t bloom_pct, uint8_t threshold);
bool aim_filter_selective_blur(AimDocument *doc, int32_t radius_px, uint8_t threshold);
bool aim_filter_median_denoise(AimDocument *doc, int32_t radius_px, uint8_t threshold);
bool aim_filter_vignette(AimDocument *doc, int32_t strength_pct, int32_t softness_pct);
bool aim_filter_vignette_at(AimDocument *doc, int32_t strength_pct, int32_t softness_pct,
                            int32_t pivot_doc_x, int32_t pivot_doc_y);
bool aim_filter_chromatic_aberration(AimDocument *doc, int32_t strength_px);
bool aim_filter_chromatic_aberration_at(AimDocument *doc, int32_t strength_px,
                                        int32_t pivot_doc_x, int32_t pivot_doc_y);
bool aim_filter_halftone(AimDocument *doc, int32_t cell_size, int32_t angle_deg, int32_t mode);
bool aim_filter_tile_offset(AimDocument *doc, int32_t off_x, int32_t off_y, bool wrap);
bool aim_filter_clouds(AimDocument *doc, int32_t scale_px, int32_t octaves, int32_t seed,
                       AimPixel fg_color, AimPixel bg_color, int32_t mode);
bool aim_filter_oil_paint(AimDocument *doc, int32_t radius_px, int32_t levels);

#endif /* AIM_FILTERS_H */
