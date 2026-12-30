#ifndef AIM_MATH_H
#define AIM_MATH_H

#include "aim_types.h"

/*
 * ABI-safe math dispatch table:
 * On AmigaOS m68k, integer/core modules are compiled with -m68020 -msoft-float
 * while aim_math_fpu.c is compiled with -m68020 -m68881. Because m68k GCC passes
 * float/double differently under -msoft-float vs -m68881, EVERY function in
 * AimMathOps uses strictly integer and pointer arguments.
 */
typedef struct AimMathOps {
    const char *name;
    bool is_fpu;

    /* Porter-Duff source-over + Photoshop blend mode on a row of pixels.
     * Optional mask_row (length count, 0..255) modulates source alpha when non-NULL. */
    void (*blend_row)(AimPixel *dst, const AimPixel *src, const uint8_t *mask_row,
                      int32_t count, AimBlendMode mode, uint8_t opacity);

    /* Composite RGBA canvas over 8x8 transparency checkerboard into opaque RGBA */
    void (*composite_checker_row)(AimPixel *dst, const AimPixel *src,
                                  int32_t count, int32_t x0, int32_t y);

    /* Generate a radial brush dab alpha mask (diameter x diameter bytes, 0..255) */
    void (*build_brush_dab)(uint8_t *alpha_buf, int32_t diameter,
                            uint8_t hardness, uint8_t flow);

    /* Separable Gaussian blur passes; radius_fp8 is radius * 256 (e.g. 512 = 2.0px) */
    void (*gaussian_blur_h)(AimPixel *dst, const AimPixel *src,
                            int32_t w, int32_t h, int32_t radius_fp8);
    void (*gaussian_blur_v)(AimPixel *dst, const AimPixel *src,
                            int32_t w, int32_t h, int32_t radius_fp8);

    /* Separable 8-bit single-channel Gaussian blur (for selection feathering & layer masks) */
    void (*gaussian_blur_u8_h)(uint8_t *dst, const uint8_t *src,
                               int32_t w, int32_t h, int32_t radius_fp8);
    void (*gaussian_blur_u8_v)(uint8_t *dst, const uint8_t *src,
                               int32_t w, int32_t h, int32_t radius_fp8);

    /* Color & tonal adjustments */
    void (*adjust_bc)(AimPixel *pixels, int32_t count,
                      int32_t brightness, int32_t contrast);
    void (*adjust_hsl)(AimPixel *pixels, int32_t count,
                       int32_t hue_deg, int32_t sat_pct, int32_t light_pct);
    void (*adjust_levels)(AimPixel *pixels, int32_t count,
                          uint8_t in_black, uint8_t in_white,
                          int32_t gamma_x100,
                          uint8_t out_black, uint8_t out_white);

    /* General 3x3 convolution kernel */
    void (*convolve_3x3)(AimPixel *dst, const AimPixel *src,
                         int32_t w, int32_t h,
                         const int32_t kernel[9], int32_t divisor, int32_t bias);

    /* Bilinear free rotation around center; angle_deg_x10 is degrees * 10 (e.g. 450 = 45.0 deg) */
    void (*rotate_bilinear)(AimPixel *dst, const AimPixel *src,
                            int32_t w, int32_t h, int32_t angle_deg_x10);

    /* Bilinear image resampling (RGBA and 8-bit mask) */
    void (*resize_bilinear)(AimPixel *dst, int32_t dst_w, int32_t dst_h,
                            const AimPixel *src, int32_t src_w, int32_t src_h);
    void (*resize_u8_bilinear)(uint8_t *dst, int32_t dst_w, int32_t dst_h,
                               const uint8_t *src, int32_t src_w, int32_t src_h);

    /* Linear / Radial / Reflected / Diamond RGBA gradient with optional 4x4 Bayer dither */
    void (*render_gradient)(AimPixel *dst, int32_t w, int32_t h,
                            int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                            AimPixel c0, AimPixel c1,
                            AimGradientType type, bool dither);

    /* Catmull-Rom bicubic image resampling (FPU-accelerated!) */
    void (*resize_bicubic)(AimPixel *dst, int32_t dst_w, int32_t dst_h,
                           const AimPixel *src, int32_t src_w, int32_t src_h);

    /* Advanced FPU/Integer filters & geometric distortions (cx, cy = buffer-local pivot, may lie outside [0..w/h]) */
    void (*motion_blur)(AimPixel *dst, const AimPixel *src,
                        int32_t w, int32_t h, int32_t distance_px, int32_t angle_deg);
    void (*radial_blur)(AimPixel *dst, const AimPixel *src,
                        int32_t w, int32_t h, int32_t strength_pct, bool zoom_mode,
                        int32_t cx, int32_t cy);
    void (*distort_twirl)(AimPixel *dst, const AimPixel *src,
                          int32_t w, int32_t h, int32_t angle_deg,
                          int32_t cx, int32_t cy);
    void (*distort_wave)(AimPixel *dst, const AimPixel *src,
                         int32_t w, int32_t h, int32_t amp_px, int32_t wavelength_px);
    void (*distort_pinch)(AimPixel *dst, const AimPixel *src,
                          int32_t w, int32_t h, int32_t amount_pct,
                          int32_t cx, int32_t cy);
    void (*distort_ripple)(AimPixel *dst, const AimPixel *src,
                           int32_t w, int32_t h, int32_t amp_px, int32_t wavelength_px,
                           int32_t cx, int32_t cy);
    void (*distort_shear)(AimPixel *dst, const AimPixel *src,
                          int32_t w, int32_t h, int32_t shear_x_pct, int32_t shear_y_pct,
                          int32_t cx, int32_t cy);
} AimMathOps;

/* Initialize runtime CPU/FPU detection and select active backend */
void aim_math_init(AimMathMode requested);

/* Query detected hardware FPU availability */
bool aim_math_has_fpu(void);

/* Access active, integer, or FPU backend tables */
const AimMathOps *aim_math_get(void);
const AimMathOps *aim_math_get_int(void);
const AimMathOps *aim_math_get_fpu(void);

/* Switch backend at runtime (returns false if FPU requested but unavailable) */
bool aim_math_set_mode(AimMathMode mode);
AimMathMode aim_math_get_mode(void);

/* Human-readable CPU/FPU summary string (e.g. "68030 + 68882 FPU") */
const char *aim_math_cpu_summary(void);

#endif /* AIM_MATH_H */
