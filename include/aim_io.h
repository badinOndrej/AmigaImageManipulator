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
    AIM_FMT_JPEG,       /* Baseline JPEG import/export */
    AIM_FMT_PNG,        /* Native PNG import/export (with full alpha) */
    AIM_FMT_HAM6,       /* Classic Amiga OCS/ECS HAM6 (6-plane IFF-ILBM) */
    AIM_FMT_HAM8,       /* Classic Amiga AGA HAM8 (8-plane IFF-ILBM) */
    AIM_FMT_EHB,        /* Classic Amiga Extra Half-Brite (6-plane IFF-ILBM) */
    AIM_FMT_ILBM_IDX,   /* Classic Amiga ECS/AGA 2..256-color Indexed IFF-ILBM */
    AIM_FMT_TIFF,       /* TIFF (Uncompressed / PackBits / Deflate, RGB/RGBA, BE/LE) */
    AIM_FMT_GIF,        /* GIF89a (2..256 colors, LZW, transparency, interlaced) */
    AIM_FMT_PSD,        /* Multi-layer Adobe Photoshop PSD */
    AIM_FMT_INFO        /* Amiga Workbench Icon (.info: Planar / NewIcons / GlowIcons) */
} AimFileFormat;

typedef enum AimIconStyle {
    AIM_ICON_GLOWICON = 0, /* AmigaOS 3.5+ GlowIcons (FORM ICON, up to 256x256, 256c) */
    AIM_ICON_NEWICON,      /* NewIcons (IM1=/IM2= ToolTypes, up to 93x93, 256c) */
    AIM_ICON_CLASSIC_4C,   /* Classic OS 2.x/3.x 4-color Planar */
    AIM_ICON_CLASSIC_MWB,  /* Classic MagicWB 8-color Planar */
    AIM_ICON_STYLE_COUNT
} AimIconStyle;

typedef enum AimIconWbType {
    AIM_WB_DISK    = 1,
    AIM_WB_DRAWER  = 2,
    AIM_WB_TOOL    = 3,
    AIM_WB_PROJECT = 4,
    AIM_WB_GARBAGE = 5
} AimIconWbType;

typedef enum AimDitherMode {
    AIM_DITHER_NONE = 0,
    AIM_DITHER_BAYER,
    AIM_DITHER_FLOYD,
    AIM_DITHER_ATKINSON,
    AIM_DITHER_COUNT
} AimDitherMode;

typedef struct AimPalette {
    int32_t  count;           /* 2..256 */
    AimPixel colors[256];
    uint8_t  locked[256];     /* 1 = user-locked color preserved during quantize */
    bool     has_transparent;
    int32_t  trans_index;     /* Palette slot reserved for transparency */
} AimPalette;

typedef struct AimExportOptions {
    /* JPEG options */
    int32_t  jpg_quality;     /* 1..100 (default 90) */
    bool     jpg_sub420;      /* false = 4:4:4, true = 4:2:0 */
    bool     jpg_grayscale;   /* true = 1-channel grayscale JFIF */
    AimPixel jpg_matte;       /* Background matte for transparent pixels */

    /* PNG options */
    int32_t  png_level;       /* 0=Fast, 1=Balanced, 2=Best */
    int32_t  png_color_mode;  /* 0=RGBA32, 1=RGB24, 2=Grayscale, 3=Indexed PNG8 */
    int32_t  png_filter;      /* 0=None, 1=Sub, 2=Up, 3=Paeth, 4=Adaptive */

    /* TIFF options */
    int32_t  tiff_comp;       /* 0=Uncompressed, 1=PackBits RLE, 2=Deflate */
    bool     tiff_rgba;       /* true=RGBA32, false=RGB24 */
    bool     tiff_big_endian; /* true=MM (Motorola), false=II (Intel) */

    /* GIF & Indexed IFF-ILBM / PNG8 options */
    int32_t       idx_colors;         /* 2..256 (default 256) */
    bool          gif_transparent;    /* Reserve transparent index for alpha < 128 */
    bool          gif_interlaced;     /* 4-pass interlaced GIF */
    AimDitherMode dither_mode;        /* None / Bayer / Floyd-Steinberg / Atkinson */
    bool          use_custom_palette; /* Use `palette` as-is (with locked colors) */
    AimPalette    palette;

    /* Amiga Workbench Icon (.info) options (Module 5) */
    AimIconStyle  icon_style;
    AimIconWbType icon_wb_type;
    bool          icon_auto_selected; /* Auto-generate highlighted Selected state if 1 layer */
} AimExportOptions;

void aim_export_options_defaults(AimExportOptions *opt);
const char *aim_dither_mode_name(AimDitherMode mode);
const char *aim_icon_style_name(AimIconStyle style);
const char *aim_icon_wb_type_name(AimIconWbType t);

/* Shared zlib helpers (from aim_png.c, reused by TIFF Deflate) */
uint8_t *aim_zlib_compress(const uint8_t *src, size_t src_len, int32_t level, size_t *out_len);
bool     aim_zlib_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_cap, size_t *out_len);

/* Palette Quantization, Dithering & Indexed IFF-ILBM (aim_palette.c) */
void aim_palette_init(AimPalette *pal, int32_t count);
void aim_palette_quantize(const AimPixel *pixels, int32_t w, int32_t h,
                          int32_t max_colors, bool reserve_trans, AimPalette *pal);
void aim_palette_map_pixels(const AimPixel *pixels, int32_t w, int32_t h,
                            const AimPalette *pal, AimDitherMode dither, uint8_t *out_indices);
AimError aim_save_ilbm_indexed(const char *path, const AimPixel *pixels, int32_t w, int32_t h,
                               const AimPalette *pal, AimDitherMode dither);

/* Codecs */
AimPixel *aim_load_jpeg_pixels(const char *path, int32_t *out_w, int32_t *out_h);
AimError  aim_save_jpeg_pixels(const char *path, const AimPixel *pixels,
                               int32_t w, int32_t h, int32_t quality);
AimError  aim_save_jpeg_ex(const char *path, const AimPixel *pixels,
                           int32_t w, int32_t h, const AimExportOptions *opt);

AimPixel *aim_load_png_pixels(const char *path, int32_t *out_w, int32_t *out_h);
AimError  aim_save_png_pixels(const char *path, const AimPixel *pixels,
                              int32_t w, int32_t h);
AimError  aim_save_png_ex(const char *path, const AimPixel *pixels,
                          int32_t w, int32_t h, const AimExportOptions *opt);

AimError  aim_save_ilbm_ham6(const char *path, const AimPixel *pixels, int32_t w, int32_t h);
AimError  aim_save_ilbm_ham8(const char *path, const AimPixel *pixels, int32_t w, int32_t h);
AimError  aim_save_ilbm_ehb(const char *path, const AimPixel *pixels, int32_t w, int32_t h);

/* Module 3: Animated GIF89a & Amiga IFF-ANIM5 Export (visible layers = frames) */
AimError  aim_save_gif_anim(const char *path, const AimDocument *doc,
                            int32_t fps, bool loop, const AimExportOptions *opt);
AimError  aim_save_iff_anim5(const char *path, const AimDocument *doc,
                             int32_t fps, const AimExportOptions *opt);

/* Module 3: Live Indexed / AGA / OCS / HAM / EHB Soft-Proofing Cache */
typedef struct AimSoftProofCache {
    AimSoftProofMode mode;
    uint8_t  pal[256][3];
    int32_t  pal_count;
    uint8_t *rgb555_lut;    /* 32768-entry O(1) nearest-palette LUT */
    bool     valid;
} AimSoftProofCache;

const char *aim_softproof_mode_name(AimSoftProofMode mode);
void aim_softproof_init(AimSoftProofCache *sp);
void aim_softproof_free(AimSoftProofCache *sp);
bool aim_softproof_rebuild(AimSoftProofCache *sp, AimSoftProofMode mode,
                           const AimPixel *pixels, int32_t w, int32_t h);
void aim_softproof_map_row(const AimSoftProofCache *sp, const AimPixel *src,
                           AimPixel *dst, int32_t count, int32_t doc_y);

/* TIFF, GIF89a, and Multi-Layer PSD (aim_formats.c) */
AimPixel    *aim_load_tiff_pixels(const char *path, int32_t *out_w, int32_t *out_h);
AimError     aim_save_tiff_ex(const char *path, const AimPixel *pixels,
                              int32_t w, int32_t h, const AimExportOptions *opt);
AimPixel    *aim_load_gif_pixels(const char *path, int32_t *out_w, int32_t *out_h);
AimError     aim_save_gif_ex(const char *path, const AimPixel *pixels,
                             int32_t w, int32_t h, const AimExportOptions *opt);
AimDocument *aim_load_psd(const char *path, AimError *err_out);
AimError     aim_save_psd(AimDocument *doc, const char *path);

/* Amiga Workbench Icon (.info: Classic Planar / NewIcons / GlowIcons) */
AimDocument *aim_load_amiga_icon(const char *path, AimError *err_out);
AimError     aim_save_amiga_icon(AimDocument *doc, const char *path, const AimExportOptions *opt);

/* In-memory IFF-ILBM24 encode/decode for AmigaOS clipboard.device */
uint8_t  *aim_ilbm24_encode_mem(const AimPixel *pixels, int32_t w, int32_t h, size_t *out_len);
AimPixel *aim_ilbm_decode_mem(const uint8_t *data, size_t len, int32_t *out_w, int32_t *out_h);

AimFileFormat aim_io_detect_format(const char *path);

/* Save & Load full documents (multi-layer for .aim / .psd; flattened for image formats) */
AimError     aim_io_save(AimDocument *doc, const char *path, AimFileFormat fmt);
AimError     aim_io_save_ex(AimDocument *doc, const char *path, AimFileFormat fmt,
                            const AimExportOptions *opt);
AimDocument *aim_io_load(const char *path, AimError *err_out);

/* Import an image file as a new layer in an existing document */
AimError aim_io_import_layer(AimDocument *doc, const char *path);

#ifdef __AMIGA__
/* AmigaOS DataTypes.library loader (returns RGBA pixel buffer, caller frees) */
AimPixel *aim_amiga_load_datatype(const char *path, int32_t *out_w, int32_t *out_h);
#endif

#endif /* AIM_IO_H */
