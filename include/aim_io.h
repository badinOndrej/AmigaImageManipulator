#ifndef AIM_IO_H
#define AIM_IO_H

#include "aim_types.h"
#include "aim_document.h"

typedef enum AimFileFormat {
    AIM_FMT_AUTO = 0,
    AIM_FMT_AIM,        /* Native multi-layer RGBA project format */
    AIM_FMT_TGA,        /* 32-bit / 24-bit Truevision TGA */
    AIM_FMT_BMP,        /* 24-bit / 32-bit Windows BMP */
    AIM_FMT_PPM,        /* Binary P6 PPM */
    AIM_FMT_ILBM24,     /* Amiga IFF-ILBM 24-bit (deep planar) */
    AIM_FMT_JPEG,       /* Baseline JPEG import */
    AIM_FMT_PNG         /* Native PNG import (with full alpha) */
} AimFileFormat;

AimPixel *aim_load_jpeg_pixels(const char *path, int32_t *out_w, int32_t *out_h);
AimError  aim_save_jpeg_pixels(const char *path, const AimPixel *pixels,
                               int32_t w, int32_t h, int32_t quality);
AimPixel *aim_load_png_pixels(const char *path, int32_t *out_w, int32_t *out_h);
AimError  aim_save_png_pixels(const char *path, const AimPixel *pixels,
                              int32_t w, int32_t h);

AimFileFormat aim_io_detect_format(const char *path);

/* Save & Load full documents (multi-layer for .aim; flattened for image formats) */
AimError aim_io_save(AimDocument *doc, const char *path, AimFileFormat fmt);
AimDocument *aim_io_load(const char *path, AimError *err_out);

/* Import an image file as a new layer in an existing document */
AimError aim_io_import_layer(AimDocument *doc, const char *path);

#ifdef __AMIGA__
/* AmigaOS DataTypes.library loader (returns RGBA pixel buffer, caller frees) */
AimPixel *aim_amiga_load_datatype(const char *path, int32_t *out_w, int32_t *out_h);
#endif

#endif /* AIM_IO_H */
