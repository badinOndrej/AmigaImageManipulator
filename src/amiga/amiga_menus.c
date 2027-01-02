#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <dos/dostags.h>
#define __NOLIBBASE__
#include <proto/timer.h>
#undef __NOLIBBASE__
#include <devices/timer.h>
#include <libraries/asl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern struct IntuitionBase *IntuitionBase;
extern struct Library *GadToolsBase;
extern struct Library *AslBase;

/* Dynamic label buffers for Project -> Open Recent & Window -> Document Switcher */
static char g_recent_lbls[AIM_MAX_RECENT][36];
static char g_win_doc_lbls[AIM_MAX_DOCS][48];
static int32_t g_win_doc_slots[AIM_MAX_DOCS];
static int32_t g_win_doc_count = 0;

static struct NewMenu g_new_menus[] = {
    { NM_TITLE, (STRPTR)"Project",        NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"New Document...",(STRPTR)"N", 0, 0, (APTR)MID_NEW_CUSTOM },
    { NM_ITEM,  (STRPTR)"New Window (MDI)",NULL, 0, 0, (APTR)MID_NEW_WIN },
    { NM_ITEM,  (STRPTR)"New 640x480",    NULL, 0, 0, (APTR)MID_NEW_640 },
    { NM_ITEM,  (STRPTR)"New 320x256",    NULL, 0, 0, (APTR)MID_NEW_320 },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Open...",        (STRPTR)"O", 0, 0, (APTR)MID_OPEN },
    { NM_ITEM,  (STRPTR)"Open in New Win...",NULL,0, 0, (APTR)MID_OPEN_WIN },
    { NM_ITEM,  (STRPTR)"Open Recent",    NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"(Empty)",        NULL, NM_ITEMDISABLED, 0, (APTR)MID_RECENT_0 },
    { NM_SUB,   (STRPTR)"-",              NULL, NM_ITEMDISABLED, 0, (APTR)MID_RECENT_1 },
    { NM_SUB,   (STRPTR)"-",              NULL, NM_ITEMDISABLED, 0, (APTR)MID_RECENT_2 },
    { NM_SUB,   (STRPTR)"-",              NULL, NM_ITEMDISABLED, 0, (APTR)MID_RECENT_3 },
    { NM_SUB,   (STRPTR)"-",              NULL, NM_ITEMDISABLED, 0, (APTR)MID_RECENT_4 },
    { NM_SUB,   (STRPTR)"-",              NULL, NM_ITEMDISABLED, 0, (APTR)MID_RECENT_5 },
    { NM_ITEM,  (STRPTR)"Import Layer...",NULL, 0, 0, (APTR)MID_IMPORT_LAYER },
    { NM_ITEM,  (STRPTR)"Import Sprite Sheet...",NULL, 0, 0, (APTR)MID_IMPORT_SPRITESHEET },
    { NM_ITEM,  (STRPTR)"Close Document", (STRPTR)"W", 0, 0, (APTR)MID_CLOSE_DOC },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Save .AIM...",   (STRPTR)"S", 0, 0, (APTR)MID_SAVE_AIM },
    { NM_ITEM,  (STRPTR)"Export Image",   NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Export PNG (Options)...", NULL, 0, 0, (APTR)MID_EXPORT_PNG },
    { NM_SUB,   (STRPTR)"Export JPEG (Options)...",NULL, 0, 0, (APTR)MID_EXPORT_JPEG },
    { NM_SUB,   (STRPTR)"Export TIFF (Options)...",NULL, 0, 0, (APTR)MID_EXPORT_TIFF },
    { NM_SUB,   (STRPTR)"Export GIF (Options)...", NULL, 0, 0, (APTR)MID_EXPORT_GIF },
    { NM_SUB,   (STRPTR)"Export Animated GIF89a...",NULL,0, 0, (APTR)MID_EXPORT_GIF_ANIM },
    { NM_SUB,   (STRPTR)"Export Amiga IFF-ANIM5...",NULL,0, 0, (APTR)MID_EXPORT_IFF_ANIM5 },
    { NM_SUB,   (STRPTR)"Export Sprite Sheet...",  NULL, 0, 0, (APTR)MID_EXPORT_SPRITESHEET },
    { NM_SUB,   (STRPTR)"Export PSD (Multi-Layer)...",NULL,0,0,(APTR)MID_EXPORT_PSD },
    { NM_SUB,   (STRPTR)"Export Amiga Icon (.info)...",NULL,0,0,(APTR)MID_EXPORT_INFO },
    { NM_SUB,   NM_BARLABEL,                       NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Export Indexed ILBM...",  NULL, 0, 0, (APTR)MID_EXPORT_ILBM_IDX },
    { NM_SUB,   (STRPTR)"Export IFF-ILBM 24...",   NULL, 0, 0, (APTR)MID_EXPORT_ILBM },
    { NM_SUB,   (STRPTR)"Export HAM8 (AGA)...",    NULL, 0, 0, (APTR)MID_EXPORT_HAM8 },
    { NM_SUB,   (STRPTR)"Export HAM6 (OCS/ECS)...",NULL, 0, 0, (APTR)MID_EXPORT_HAM6 },
    { NM_SUB,   (STRPTR)"Export EHB (64c)...",     NULL, 0, 0, (APTR)MID_EXPORT_EHB },
    { NM_SUB,   NM_BARLABEL,                       NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Export TGA (32-bit)...",  NULL, 0, 0, (APTR)MID_EXPORT_TGA },
    { NM_SUB,   (STRPTR)"Export BMP (24-bit)...",  NULL, 0, 0, (APTR)MID_EXPORT_BMP },
    { NM_SUB,   NM_BARLABEL,                       NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Indexed Palette Editor...",NULL,0, 0, (APTR)MID_PALETTE_EDITOR },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Save Window Prefs", NULL, 0, 0, (APTR)MID_SAVE_PREFS },
    { NM_ITEM,  (STRPTR)"About AIM...",   (STRPTR)"?", 0, 0, (APTR)MID_ABOUT },
    { NM_ITEM,  (STRPTR)"Quit",           (STRPTR)"Q", 0, 0, (APTR)MID_QUIT },

    { NM_TITLE, (STRPTR)"Edit",           NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Undo",           (STRPTR)"Z", 0, 0, (APTR)MID_UNDO },
    { NM_ITEM,  (STRPTR)"Redo",           (STRPTR)"Y", 0, 0, (APTR)MID_REDO },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Cut",            (STRPTR)"X", 0, 0, (APTR)MID_CUT },
    { NM_ITEM,  (STRPTR)"Copy",           (STRPTR)"C", 0, 0, (APTR)MID_COPY },
    { NM_ITEM,  (STRPTR)"Copy Merged",    NULL, 0, 0, (APTR)MID_COPY_MERGED },
    { NM_ITEM,  (STRPTR)"Paste as Layer", (STRPTR)"V", 0, 0, (APTR)MID_PASTE },
    { NM_ITEM,  (STRPTR)"Paste System Clipboard", NULL, 0, 0, (APTR)MID_PASTE_SYSCLIP },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Selection",      NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Select All",     (STRPTR)"A", 0, 0, (APTR)MID_SELECT_ALL },
    { NM_SUB,   (STRPTR)"Clear Selection",(STRPTR)"D", 0, 0, (APTR)MID_CLEAR_SEL },
    { NM_SUB,   (STRPTR)"Invert Selection",NULL, 0, 0, (APTR)MID_INVERT_SEL },
    { NM_SUB,   (STRPTR)"From Layer Alpha",NULL, 0, 0, (APTR)MID_SEL_FROM_ALPHA },
    { NM_SUB,   NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Grow (+2px)",    NULL, 0, 0, (APTR)MID_SEL_GROW },
    { NM_SUB,   (STRPTR)"Shrink (-2px)",  NULL, 0, 0, (APTR)MID_SEL_SHRINK },
    { NM_SUB,   (STRPTR)"Border (3px)",   NULL, 0, 0, (APTR)MID_SEL_BORDER },
    { NM_SUB,   (STRPTR)"Smooth (2px)",   NULL, 0, 0, (APTR)MID_SEL_SMOOTH },
    { NM_SUB,   (STRPTR)"Feather (3px)",  NULL, 0, 0, (APTR)MID_FEATHER_SEL },
    { NM_SUB,   NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Quick Mask Mode (Q)", NULL, 0, 0, (APTR)MID_QUICK_MASK },
    { NM_ITEM,  (STRPTR)"Stroke Selection...",NULL, 0, 0, (APTR)MID_STROKE_SEL },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Fill Layer FG",  NULL, 0, 0, (APTR)MID_FILL_FG },
    { NM_ITEM,  (STRPTR)"Clear Layer",    NULL, 0, 0, (APTR)MID_CLEAR_LAYER },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Toggle Pixel-Perfect Brush", NULL, 0, 0, (APTR)MID_BRUSH_PIXEL_PERFECT },
    { NM_ITEM,  (STRPTR)"Toggle Bayer Dither Brush",  NULL, 0, 0, (APTR)MID_BRUSH_DITHER },

    { NM_TITLE, (STRPTR)"Layer",          NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"New Layer",      (STRPTR)"L", 0, 0, (APTR)MID_LAYER_NEW },
    { NM_ITEM,  (STRPTR)"New Layer Group",NULL, 0, 0, (APTR)MID_LAYER_NEW_GROUP },
    { NM_ITEM,  (STRPTR)"Group / Ungroup Layer", NULL, 0, 0, (APTR)MID_LAYER_GROUP_TOGGLE },
    { NM_ITEM,  (STRPTR)"Toggle Clipping Mask",  NULL, 0, 0, (APTR)MID_LAYER_CLIP_TOGGLE },
    { NM_ITEM,  (STRPTR)"Adjustment Layer",      NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Brightness/Contrast...",NULL, 0, 0, (APTR)MID_ADJ_BC },
    { NM_SUB,   (STRPTR)"Hue/Saturation...",     NULL, 0, 0, (APTR)MID_ADJ_HSL },
    { NM_SUB,   (STRPTR)"Levels...",             NULL, 0, 0, (APTR)MID_ADJ_LEVELS },
    { NM_SUB,   (STRPTR)"Invert",                NULL, 0, 0, (APTR)MID_ADJ_INVERT },
    { NM_SUB,   NM_BARLABEL,                     NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Edit Adjustment...",    NULL, 0, 0, (APTR)MID_ADJ_EDIT },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Duplicate Layer",NULL, 0, 0, (APTR)MID_LAYER_DUP },
    { NM_ITEM,  (STRPTR)"Delete Layer",   NULL, 0, 0, (APTR)MID_LAYER_DEL },
    { NM_ITEM,  (STRPTR)"Move Up",        NULL, 0, 0, (APTR)MID_LAYER_UP },
    { NM_ITEM,  (STRPTR)"Move Down",      NULL, 0, 0, (APTR)MID_LAYER_DOWN },
    { NM_ITEM,  (STRPTR)"Merge Down",     (STRPTR)"M", 0, 0, (APTR)MID_LAYER_MERGE },
    { NM_ITEM,  (STRPTR)"Flatten Image",  NULL, 0, 0, (APTR)MID_LAYER_FLATTEN },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Layer Mask",     NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Add Mask (Reveal All)", NULL, 0, 0, (APTR)MID_MASK_REVEAL },
    { NM_SUB,   (STRPTR)"Add Mask (From Sel)",   NULL, 0, 0, (APTR)MID_MASK_FROM_SEL },
    { NM_SUB,   (STRPTR)"Toggle Mask Enable",    NULL, 0, 0, (APTR)MID_MASK_TOGGLE },
    { NM_SUB,   (STRPTR)"Edit Mask / Pixels",    NULL, 0, 0, (APTR)MID_MASK_EDIT },
    { NM_SUB,   (STRPTR)"Invert Mask",           NULL, 0, 0, (APTR)MID_MASK_INVERT },
    { NM_SUB,   (STRPTR)"Apply Mask",            NULL, 0, 0, (APTR)MID_MASK_APPLY },
    { NM_SUB,   (STRPTR)"Delete Mask",           NULL, 0, 0, (APTR)MID_MASK_DELETE },
    { NM_ITEM,  NM_BARLABEL,                     NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Crop Layer to Image",   NULL, 0, 0, (APTR)MID_LAYER_CROP_IMG },
    { NM_ITEM,  (STRPTR)"Crop Layer to Sel",     NULL, 0, 0, (APTR)MID_LAYER_CROP_SEL },
    { NM_ITEM,  (STRPTR)"Rasterize Text Layer",  NULL, 0, 0, (APTR)MID_LAYER_RASTERIZE_TEXT },
    { NM_ITEM,  (STRPTR)"Layer Style (fx)...",   NULL, 0, 0, (APTR)MID_LAYER_STYLE },
    { NM_ITEM,  (STRPTR)"Send Layer to Next Doc",NULL, 0, 0, (APTR)MID_LAYER_SEND_DOC },
    { NM_ITEM,  NM_BARLABEL,                     NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Flipbook Animation...", NULL, 0, 0, (APTR)MID_FLIPBOOK_PREVIEW },

    { NM_TITLE, (STRPTR)"Transform",      NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Flip Layer Horiz",NULL, 0, 0, (APTR)MID_XFM_FLIP_H },
    { NM_ITEM,  (STRPTR)"Flip Layer Vert", NULL, 0, 0, (APTR)MID_XFM_FLIP_V },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Rotate Layer...", NULL, 0, 0, (APTR)MID_XFM_ROT_DLG },
    { NM_ITEM,  (STRPTR)"Rotate 90 CW",   NULL, 0, 0, (APTR)MID_XFM_ROT_90_CW },
    { NM_ITEM,  (STRPTR)"Rotate 90 CCW",  NULL, 0, 0, (APTR)MID_XFM_ROT_90_CCW },
    { NM_ITEM,  (STRPTR)"Rotate 180",     NULL, 0, 0, (APTR)MID_XFM_ROT_180 },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Scale Layer...", NULL, 0, 0, (APTR)MID_XFM_SCALE_LAYER_DLG },
    { NM_ITEM,  (STRPTR)"Scale Layer -10%",NULL, 0, 0, (APTR)MID_XFM_SCALE_LAYER_DOWN },
    { NM_ITEM,  (STRPTR)"Scale Layer +10%",NULL, 0, 0, (APTR)MID_XFM_SCALE_LAYER_UP },
    { NM_ITEM,  (STRPTR)"Free Transform / Persp...", (STRPTR)"T", 0, 0, (APTR)MID_XFM_FREE_TRANSFORM },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Resize Image...", NULL, 0, 0, (APTR)MID_XFM_RESIZE_IMG_DLG },
    { NM_ITEM,  (STRPTR)"Canvas Size...",  NULL, 0, 0, (APTR)MID_XFM_CANVAS_SIZE },
    { NM_ITEM,  (STRPTR)"Trim Transparent Borders", NULL, 0, 0, (APTR)MID_XFM_TRIM_TRANS },
    { NM_ITEM,  (STRPTR)"Crop Canvas to Sel", NULL, 0, 0, (APTR)MID_XFM_CROP_SEL },
    { NM_ITEM,  (STRPTR)"Expand Canvas +64px",NULL, 0, 0, (APTR)MID_XFM_CANVAS_EXPAND },

    { NM_TITLE, (STRPTR)"Filter",         NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Color & Tone",   NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Brightness/Contrast...", NULL, 0, 0, (APTR)MID_FLT_BC_DLG },
    { NM_SUB,   (STRPTR)"Hue/Saturation...",  (STRPTR)"U", 0, 0, (APTR)MID_FLT_HSL_DLG },
    { NM_SUB,   (STRPTR)"Levels & Histogram...", NULL, 0, 0, (APTR)MID_FLT_LEVELS_DLG },
    { NM_SUB,   (STRPTR)"Curves...",          (STRPTR)"K", 0, 0, (APTR)MID_FLT_CURVES_DLG },
    { NM_SUB,   (STRPTR)"Color Balance...",   NULL, 0, 0, (APTR)MID_FLT_COLOR_BAL_DLG },
    { NM_SUB,   (STRPTR)"Channel Mixer...",   NULL, 0, 0, (APTR)MID_FLT_CH_MIXER_DLG },
    { NM_SUB,   (STRPTR)"Gradient Map...",    NULL, 0, 0, (APTR)MID_FLT_GRAD_MAP_DLG },
    { NM_SUB,   (STRPTR)"Color to Alpha...",  NULL, 0, 0, (APTR)MID_FLT_COLOR_TO_ALPHA },
    { NM_SUB,   NM_BARLABEL,                  NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Threshold...",       NULL, 0, 0, (APTR)MID_FLT_THRESHOLD_DLG },
    { NM_SUB,   (STRPTR)"Posterize...",       NULL, 0, 0, (APTR)MID_FLT_POSTERIZE_DLG },
    { NM_SUB,   (STRPTR)"Grayscale",          NULL, 0, 0, (APTR)MID_FLT_GRAYSCALE },
    { NM_SUB,   (STRPTR)"Invert",             (STRPTR)"I", 0, 0, (APTR)MID_FLT_INVERT },

    { NM_ITEM,  (STRPTR)"Auto Adjust",    NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Auto Levels",        NULL, 0, 0, (APTR)MID_FLT_AUTO_LEVELS },
    { NM_SUB,   (STRPTR)"Auto Contrast",      NULL, 0, 0, (APTR)MID_FLT_AUTO_CONTRAST },
    { NM_SUB,   (STRPTR)"Auto White Balance", NULL, 0, 0, (APTR)MID_FLT_AUTO_WB },

    { NM_ITEM,  (STRPTR)"Blur & Sharpen", NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Gaussian Blur...",   (STRPTR)"B", 0, 0, (APTR)MID_FLT_BLUR_DLG },
    { NM_SUB,   (STRPTR)"Lens Blur (Bokeh)...", NULL, 0, 0, (APTR)MID_FLT_LENS_BLUR },
    { NM_SUB,   (STRPTR)"Selective Gaussian...", NULL, 0, 0, (APTR)MID_FLT_SELECTIVE_BLUR },
    { NM_SUB,   (STRPTR)"Median / Denoise...", NULL, 0, 0, (APTR)MID_FLT_MEDIAN },
    { NM_SUB,   (STRPTR)"Motion Blur...",     NULL, 0, 0, (APTR)MID_FLT_MOTION_BLUR },
    { NM_SUB,   (STRPTR)"Radial Blur...",     NULL, 0, 0, (APTR)MID_FLT_RADIAL_BLUR },
    { NM_SUB,   NM_BARLABEL,                  NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Sharpen...",         NULL, 0, 0, (APTR)MID_FLT_SHARPEN },
    { NM_SUB,   (STRPTR)"Unsharp Mask...",    NULL, 0, 0, (APTR)MID_FLT_UNSHARP },

    { NM_ITEM,  (STRPTR)"Distort",        NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Twirl Distortion...",NULL, 0, 0, (APTR)MID_FLT_TWIRL },
    { NM_SUB,   (STRPTR)"Wave Ripple...",     NULL, 0, 0, (APTR)MID_FLT_WAVE },
    { NM_SUB,   (STRPTR)"Pinch / Spherize...",NULL, 0, 0, (APTR)MID_FLT_PINCH },
    { NM_SUB,   (STRPTR)"Concentric Ripple...",NULL,0, 0, (APTR)MID_FLT_RIPPLE },
    { NM_SUB,   (STRPTR)"Shear...",           NULL, 0, 0, (APTR)MID_FLT_SHEAR },
    { NM_SUB,   (STRPTR)"Chromatic Aberration...",NULL,0,0,(APTR)MID_FLT_CHROMATIC },
    { NM_SUB,   (STRPTR)"Tile Offset...",     NULL, 0, 0, (APTR)MID_FLT_TILE_OFFSET },
    { NM_SUB,   (STRPTR)"Pixelate / Mosaic...",NULL,0, 0, (APTR)MID_FLT_PIXELATE },

    { NM_ITEM,  (STRPTR)"Render & Style", NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Vignette...",        NULL, 0, 0, (APTR)MID_FLT_VIGNETTE },
    { NM_SUB,   (STRPTR)"Halftone / Dither...",NULL,0, 0, (APTR)MID_FLT_HALFTONE },
    { NM_SUB,   (STRPTR)"Oil Paint (Kuwahara)...",NULL,0,0,(APTR)MID_FLT_OIL_PAINT },
    { NM_SUB,   (STRPTR)"Clouds / Plasma...", NULL, 0, 0, (APTR)MID_FLT_CLOUDS },
    { NM_SUB,   (STRPTR)"Add Noise...",       NULL, 0, 0, (APTR)MID_FLT_NOISE },
    { NM_SUB,   (STRPTR)"Lens Flare...",      NULL, 0, 0, (APTR)MID_FLT_LENS_FLARE },
    { NM_SUB,   (STRPTR)"Drop Shadow...",     NULL, 0, 0, (APTR)MID_FLT_DROP_SHADOW },
    { NM_SUB,   (STRPTR)"Bevel & Chamfer...", NULL, 0, 0, (APTR)MID_FLT_BEVEL },
    { NM_SUB,   NM_BARLABEL,                  NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Edge Detect",        NULL, 0, 0, (APTR)MID_FLT_EDGE },
    { NM_SUB,   (STRPTR)"Emboss",             NULL, 0, 0, (APTR)MID_FLT_EMBOSS },

    { NM_TITLE, (STRPTR)"View",           NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Zoom In",        (STRPTR)"+", 0, 0, (APTR)MID_ZOOM_IN },
    { NM_ITEM,  (STRPTR)"Zoom Out",       (STRPTR)"-", 0, 0, (APTR)MID_ZOOM_OUT },
    { NM_ITEM,  (STRPTR)"Zoom 100%",      (STRPTR)"1", 0, 0, (APTR)MID_ZOOM_RESET },
    { NM_ITEM,  (STRPTR)"Zoom Fit Window",(STRPTR)"0", 0, 0, (APTR)MID_ZOOM_FIT },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Toggle Rulers",      NULL, 0, 0, (APTR)MID_TOGGLE_RULERS },
    { NM_ITEM,  (STRPTR)"Guides",             NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Toggle Show Guides", NULL, 0, 0, (APTR)MID_TOGGLE_GUIDES },
    { NM_SUB,   (STRPTR)"Toggle Snap Guides", NULL, 0, 0, (APTR)MID_TOGGLE_SNAP },
    { NM_SUB,   NM_BARLABEL,                  NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Clear All Guides",   NULL, 0, 0, (APTR)MID_CLEAR_GUIDES },
    { NM_ITEM,  (STRPTR)"Toggle Pixel Grid",  NULL, 0, 0, (APTR)MID_TOGGLE_PIXEL_GRID },
    { NM_ITEM,  (STRPTR)"Tile Grid",          NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Toggle Tile Grid",   NULL, 0, 0, (APTR)MID_TOGGLE_TILE_GRID },
    { NM_SUB,   NM_BARLABEL,                  NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"8x8 Tiles",          NULL, 0, 0, (APTR)MID_TILE_GRID_8 },
    { NM_SUB,   (STRPTR)"16x16 Tiles",        NULL, 0, 0, (APTR)MID_TILE_GRID_16 },
    { NM_SUB,   (STRPTR)"32x32 Tiles",        NULL, 0, 0, (APTR)MID_TILE_GRID_32 },
    { NM_SUB,   (STRPTR)"64x64 Tiles",        NULL, 0, 0, (APTR)MID_TILE_GRID_64 },
    { NM_SUB,   (STRPTR)"Custom Tile Size...",NULL, 0, 0, (APTR)MID_TILE_GRID_CUSTOM },
    { NM_ITEM,  (STRPTR)"Soft-Proofing",      NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Off (32-bit TrueColor)", NULL, 0, 0, (APTR)MID_PROOF_OFF },
    { NM_SUB,   NM_BARLABEL,                      NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"AGA 256 Colors",         NULL, 0, 0, (APTR)MID_PROOF_AGA256 },
    { NM_SUB,   (STRPTR)"OCS 32 Colors (12-bit)", NULL, 0, 0, (APTR)MID_PROOF_OCS32 },
    { NM_SUB,   (STRPTR)"AGA HAM8 (262K)",        NULL, 0, 0, (APTR)MID_PROOF_HAM8 },
    { NM_SUB,   (STRPTR)"OCS HAM6 (4096)",        NULL, 0, 0, (APTR)MID_PROOF_HAM6 },
    { NM_SUB,   (STRPTR)"OCS EHB (64 Colors)",    NULL, 0, 0, (APTR)MID_PROOF_EHB },
    { NM_ITEM,  (STRPTR)"Toggle Status Bar",  NULL, 0, 0, (APTR)MID_TOGGLE_STATUS_BAR },
    { NM_ITEM,  (STRPTR)"Toggle Checkerboard",NULL, 0, 0, (APTR)MID_TOGGLE_CHECKER },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Navigator Window",   NULL, 0, 0, (APTR)MID_TOGGLE_NAVIGATOR },
    { NM_ITEM,  (STRPTR)"Undo History Window",NULL, 0, 0, (APTR)MID_TOGGLE_HISTORY },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"UI Theme",           NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Dark Studio",        NULL, 0, 0, (APTR)MID_THEME_DARK },
    { NM_SUB,   (STRPTR)"Classic Workbench 3.x", NULL, 0, 0, (APTR)MID_THEME_WORKBENCH },
    { NM_SUB,   (STRPTR)"Midnight Teal",      NULL, 0, 0, (APTR)MID_THEME_MIDNIGHT },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Symmetry",       NULL, 0, 0, NULL },
    { NM_SUB,   (STRPTR)"Off",            NULL, 0, 0, (APTR)MID_SYM_NONE },
    { NM_SUB,   (STRPTR)"Horizontal",     NULL, 0, 0, (APTR)MID_SYM_HORIZ },
    { NM_SUB,   (STRPTR)"Vertical",       NULL, 0, 0, (APTR)MID_SYM_VERT },
    { NM_SUB,   (STRPTR)"Quad (4-Way)",   NULL, 0, 0, (APTR)MID_SYM_QUAD },
    { NM_SUB,   (STRPTR)"Radial 6-Way",   NULL, 0, 0, (APTR)MID_SYM_RAD6 },
    { NM_SUB,   (STRPTR)"Radial 8-Way",   NULL, 0, 0, (APTR)MID_SYM_RAD8 },

    { NM_TITLE, (STRPTR)"Window",         NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"New Window (MDI)",NULL, 0, 0, (APTR)MID_NEW_WIN },
    { NM_ITEM,  (STRPTR)"Next Window",    NULL, 0, 0, (APTR)MID_WIN_NEXT },
    { NM_ITEM,  (STRPTR)"Previous Window",NULL, 0, 0, (APTR)MID_WIN_PREV },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Tile Windows (Grid)", NULL, 0, 0, (APTR)MID_WIN_TILE },
    { NM_ITEM,  (STRPTR)"Tile Horizontally",   NULL, 0, 0, (APTR)MID_WIN_TILE_H },
    { NM_ITEM,  (STRPTR)"Tile Vertically",     NULL, 0, 0, (APTR)MID_WIN_TILE_V },
    { NM_ITEM,  (STRPTR)"Cascade Windows",     NULL, 0, 0, (APTR)MID_WIN_CASCADE },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },

    { NM_TITLE, (STRPTR)"ARexx",          NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Run ARexx Script...", NULL, 0, 0, (APTR)MID_AREXX_RUN },
    { NM_ITEM,  (STRPTR)"Record Macro...",     NULL, 0, 0, (APTR)MID_AREXX_RECORD },
    { NM_ITEM,  (STRPTR)"Batch Process...",    NULL, 0, 0, (APTR)MID_AREXX_BATCH_PROC },
    { NM_ITEM,  (STRPTR)"Rescan Scripts",      NULL, 0, 0, (APTR)MID_AREXX_RESCAN },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },

    { NM_TITLE, (STRPTR)"Engine",         NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Auto-Detect FPU",NULL, 0, 0, (APTR)MID_ENG_AUTO },
    { NM_ITEM,  (STRPTR)"Force Integer (68020)", NULL, 0, 0, (APTR)MID_ENG_INT },
    { NM_ITEM,  (STRPTR)"Force Hardware FPU",    NULL, 0, 0, (APTR)MID_ENG_FPU },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Toggle Native RTG Blit",NULL, 0, 0, (APTR)MID_ENG_NATIVE_RTG },
    { NM_ITEM,  (STRPTR)"Toggle Live Drag Preview",NULL, 0, 0, (APTR)MID_ENG_LIVE_PREVIEW },
    { NM_ITEM,  (STRPTR)"Toggle Tablet Pressure",NULL, 0, 0, (APTR)MID_ENG_TABLET },
    { NM_ITEM,  (STRPTR)"Undo RAM Budget (Cycle)",NULL,0, 0, (APTR)MID_ENG_UNDO_BUDGET },
    { NM_ITEM,  (STRPTR)"Toggle Undo Disk Swap (T:)",NULL,0,0,(APTR)MID_ENG_UNDO_SWAP },
    { NM_ITEM,  NM_BARLABEL,              NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Run INT vs FPU Bench...", NULL, 0, 0, (APTR)MID_ENG_BENCH },
    { NM_ITEM,  (STRPTR)"CPU / FPU / RAM Info...", NULL, 0, 0, (APTR)MID_ENG_INFO },

    { NM_END,   NULL, NULL, 0, 0, NULL }
};

void amiga_show_message(AmigaApp *app, const char *title, const char *body) {
    struct EasyStruct es;
    es.es_StructSize   = sizeof(es);
    es.es_Flags        = 0;
    es.es_Title        = (STRPTR)title;
    es.es_TextFormat   = (STRPTR)body;
    es.es_GadgetFormat = (STRPTR)"OK";
    EasyRequestArgs(app->win_canvas, &es, NULL, NULL);
}

/* Resolve any relative AmigaOS path to a canonical absolute Volume:Dir/File path
 * so Recent Files work reliably even when AIM is launched with a different CurrentDir (e.g. RAM:). */
static void resolve_amiga_abs_path(const char *in_path, char *out_path, size_t out_sz) {
    if (!in_path || !in_path[0] || !out_path || out_sz < 2) return;
    snprintf(out_path, out_sz, "%s", in_path);

    /* 1. Existing file/dir: Lock + NameFromLock yields exact canonical Volume:Path */
    BPTR lk = Lock((STRPTR)in_path, ACCESS_READ);
    if (lk) {
        if (NameFromLock(lk, (STRPTR)out_path, (LONG)out_sz)) {
            UnLock(lk);
            return;
        }
        UnLock(lk);
    }

    /* 2. Already has a volume/assign prefix (e.g. Work:foo/newfile.aim) */
    if (strchr(in_path, ':')) return;

    /* 3. Relative path (not yet created or missing): prepend CurrentDir */
    BPTR cur_lk = Lock((STRPTR)"", ACCESS_READ);
    if (cur_lk) {
        char base[256];
        if (NameFromLock(cur_lk, (STRPTR)base, (LONG)sizeof(base))) {
            if (AddPart((STRPTR)base, (STRPTR)in_path, (ULONG)sizeof(base))) {
                snprintf(out_path, out_sz, "%s", base);
            }
        }
        UnLock(cur_lk);
    }
}

BOOL amiga_asl_request_file(AmigaApp *app, const char *title, BOOL save_mode,
                            const char *def_file, char *out_path, size_t out_sz) {
    if (!AslBase) return FALSE;
    char init_drawer[192] = "";
    const char *init_file = def_file ? def_file : "";
    if (def_file && def_file[0]) {
        const char *sep = strrchr(def_file, '/');
        const char *col = strrchr(def_file, ':');
        if (col && (!sep || col > sep)) sep = col;
        if (sep) {
            size_t dlen = (size_t)(sep - def_file);
            if (*sep == ':') dlen++; /* keep trailing ':' for volumes */
            if (dlen >= sizeof(init_drawer)) dlen = sizeof(init_drawer) - 1;
            memcpy(init_drawer, def_file, dlen);
            init_drawer[dlen] = '\0';
            init_file = sep + 1;
        }
    }
    struct FileRequester *req = (struct FileRequester *)AllocAslRequestTags(
        ASL_FileRequest,
        ASLFR_Window,        (ULONG)app->win_canvas,
        ASLFR_TitleText,     (ULONG)title,
        ASLFR_DoSaveMode,    save_mode ? TRUE : FALSE,
        ASLFR_InitialDrawer, (ULONG)init_drawer,
        ASLFR_InitialFile,   (ULONG)init_file,
        TAG_DONE);
    if (!req) return FALSE;

    BOOL ok = AslRequest(req, NULL);
    if (ok && req->fr_File && req->fr_File[0]) {
        char raw[256];
        strncpy(raw, req->fr_Drawer ? (const char *)req->fr_Drawer : "", sizeof(raw) - 1);
        raw[sizeof(raw) - 1] = '\0';
        AddPart((STRPTR)raw, req->fr_File, (ULONG)sizeof(raw));
        resolve_amiga_abs_path(raw, out_path, out_sz);
    } else {
        ok = FALSE;
    }
    FreeAslRequest(req);
    return ok;
}

BOOL amiga_asl_request_drawer(AmigaApp *app, const char *title,
                              const char *def_drawer, char *out_path, size_t out_sz) {
    if (!AslBase || !out_path || out_sz < 2) return FALSE;
    struct FileRequester *req = (struct FileRequester *)AllocAslRequestTags(
        ASL_FileRequest,
        ASLFR_Window,        (ULONG)(app ? app->win_canvas : NULL),
        ASLFR_TitleText,     (ULONG)(title ? title : "Select Drawer"),
        ASLFR_DrawersOnly,   TRUE,
        ASLFR_InitialDrawer, (ULONG)(def_drawer ? def_drawer : ""),
        TAG_DONE);
    if (!req) return FALSE;

    BOOL ok = AslRequest(req, NULL);
    if (ok && req->fr_Drawer) {
        snprintf(out_path, out_sz, "%s", (const char *)req->fr_Drawer);
    } else {
        ok = FALSE;
    }
    FreeAslRequest(req);
    return ok;
}

BOOL amiga_asl_request_font(AmigaApp *app, char *font_name, size_t name_sz,
                            int32_t *font_size) {
    if (!AslBase || !font_name || name_sz < 2 || !font_size) return FALSE;
    struct FontRequester *req = (struct FontRequester *)AllocAslRequestTags(
        ASL_FontRequest,
        ASLFO_Window,      (ULONG)(app->win_tools ? app->win_tools : app->win_canvas),
        ASLFO_TitleText,   (ULONG)"Select Text Font",
        ASLFO_InitialName, (ULONG)font_name,
        ASLFO_InitialSize, (ULONG)(*font_size),
        ASLFO_MinHeight,   8,
        ASLFO_MaxHeight,   96,
        TAG_DONE);
    if (!req) return FALSE;

    BOOL ok = AslRequest(req, NULL);
    if (ok && req->fo_Attr.ta_Name && req->fo_Attr.ta_Name[0]) {
        strncpy(font_name, (const char *)req->fo_Attr.ta_Name, name_sz - 1);
        font_name[name_sz - 1] = '\0';
        int32_t sz = (int32_t)req->fo_Attr.ta_YSize;
        if (sz < 8) sz = 8;
        if (sz > 96) sz = 96;
        *font_size = sz;
    } else {
        ok = FALSE;
    }
    FreeAslRequest(req);
    return ok;
}

#define AIM_MAX_AREXX_SCRIPTS 24

typedef struct AmigaArexxEntry {
    char label[48];
    char rel_path[96];
} AmigaArexxEntry;

static AmigaArexxEntry g_arexx_scripts[AIM_MAX_AREXX_SCRIPTS];
static int32_t         g_arexx_script_count = 0;

static BOOL has_rexx_ext(const char *name) {
    if (!name) return FALSE;
    size_t len = strlen(name);
    if (len < 6) return FALSE;
    const char *ext = name + (len - 5);
    return (ext[0] == '.' &&
            (ext[1] == 'r' || ext[1] == 'R') &&
            (ext[2] == 'e' || ext[2] == 'E') &&
            (ext[3] == 'x' || ext[3] == 'X') &&
            (ext[4] == 'x' || ext[4] == 'X'));
}

static int compare_arexx_entries(const void *a, const void *b) {
    const AmigaArexxEntry *ea = (const AmigaArexxEntry *)a;
    const AmigaArexxEntry *eb = (const AmigaArexxEntry *)b;
    const char *sa = ea->label;
    const char *sb = eb->label;
    while (*sa && *sb) {
        unsigned char ca = (unsigned char)*sa++;
        unsigned char cb = (unsigned char)*sb++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
        if (ca != cb) return (int)ca - (int)cb;
    }
    return (int)(unsigned char)*sa - (int)(unsigned char)*sb;
}

static void scan_arexx_drawer(const char *progdir_base, const char *subdir, const char *tag) {
    if (g_arexx_script_count >= AIM_MAX_AREXX_SCRIPTS) return;
    char dir_path[320];
    if (progdir_base && progdir_base[0]) {
        snprintf(dir_path, sizeof(dir_path), "%s", progdir_base);
        AddPart((STRPTR)dir_path, (STRPTR)subdir, sizeof(dir_path));
    } else {
        snprintf(dir_path, sizeof(dir_path), "%s", subdir);
    }

    BPTR dlock = Lock((STRPTR)dir_path, ACCESS_READ);
    if (!dlock) return;

    struct FileInfoBlock *fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (fib) {
        if (Examine(dlock, fib) && fib->fib_DirEntryType > 0) {
            while (ExNext(dlock, fib) && g_arexx_script_count < AIM_MAX_AREXX_SCRIPTS) {
                if (fib->fib_DirEntryType >= 0) continue; /* skip subdirectories */
                const char *fn = (const char *)fib->fib_FileName;
                if (!has_rexx_ext(fn)) continue;

                /* Strip .rexx suffix for crisp menu label */
                size_t stem_len = strlen(fn) - 5;
                char stem[36];
                if (stem_len >= sizeof(stem)) stem_len = sizeof(stem) - 1;
                memcpy(stem, fn, stem_len);
                stem[stem_len] = '\0';

                AmigaArexxEntry *e = &g_arexx_scripts[g_arexx_script_count++];
                snprintf(e->label, sizeof(e->label), "%.28s (%s)", stem, tag);
                snprintf(e->rel_path, sizeof(e->rel_path), "%s/%.64s", subdir, fn);
            }
        }
        FreeDosObject(DOS_FIB, fib);
    }
    UnLock(dlock);
}

static void rescan_arexx_scripts(void) {
    g_arexx_script_count = 0;
    char pbase[256];
    pbase[0] = '\0';
    BPTR pdir = GetProgramDir();
    if (pdir) {
        NameFromLock(pdir, (STRPTR)pbase, sizeof(pbase));
    }
    scan_arexx_drawer(pbase, "Scripts", "Scripts");
    scan_arexx_drawer(pbase, "Samples", "Samples");
    if (g_arexx_script_count > 1) {
        qsort(g_arexx_scripts, (size_t)g_arexx_script_count,
              sizeof(g_arexx_scripts[0]), compare_arexx_entries);
    }
}

static void update_dynamic_menu_entries(AmigaApp *app) {
    /* Update top-level menu titles from locale.library catalog (if loaded) */
    int title_idx = 0;
    static const ULONG title_ids[9] = {
        MSG_MENU_PROJECT, MSG_MENU_EDIT, MSG_MENU_LAYER, MSG_MENU_TRANSFORM,
        MSG_MENU_FILTER, MSG_MENU_VIEW, MSG_MENU_WINDOW, MSG_MENU_AREXX, MSG_MENU_ENGINE
    };
    static const char *title_defs[9] = {
        "Project", "Edit", "Layer", "Transform", "Filter", "View", "Window", "ARexx", "Engine"
    };

    for (size_t i = 0; g_new_menus[i].nm_Type != NM_END; i++) {
        if (g_new_menus[i].nm_Type == NM_TITLE && title_idx < 9) {
            g_new_menus[i].nm_Label = (STRPTR)amiga_loc_str(title_ids[title_idx], title_defs[title_idx]);
            title_idx++;
        } else if (g_new_menus[i].nm_Type == NM_ITEM &&
                   (ULONG)g_new_menus[i].nm_UserData == MID_AREXX_RECORD) {
            g_new_menus[i].nm_Label = (STRPTR)((app && app->macro_rec.active)
                                               ? "Stop Recording Macro"
                                               : "Record Macro...");
        } else if (g_new_menus[i].nm_Type == NM_SUB) {
            ULONG uid = (ULONG)g_new_menus[i].nm_UserData;
            if (uid >= MID_RECENT_0 && uid <= MID_RECENT_5) {
                int32_t idx = (int32_t)(uid - MID_RECENT_0);
                if (app && idx < app->prefs.recent_count && app->prefs.recent_files[idx][0]) {
                    const char *full = app->prefs.recent_files[idx];
                    const char *base = strrchr(full, '/');
                    if (!base) base = strrchr(full, ':');
                    base = base ? base + 1 : full;
                    snprintf(g_recent_lbls[idx], sizeof(g_recent_lbls[idx]),
                             "%ld. %.30s", (long)(idx + 1), base);
                    g_new_menus[i].nm_Label = (STRPTR)g_recent_lbls[idx];
                    g_new_menus[i].nm_Flags = 0;
                } else {
                    snprintf(g_recent_lbls[idx], sizeof(g_recent_lbls[idx]),
                             "%s", idx == 0 ? "(Empty)" : "-");
                    g_new_menus[i].nm_Label = (STRPTR)g_recent_lbls[idx];
                    g_new_menus[i].nm_Flags = NM_ITEMDISABLED;
                }
            }
        }
    }

    /* Rebuild live open MDI document list for the Window menu */
    g_win_doc_count = 0;
    if (app) {
        for (int32_t s = 0; s < AIM_MAX_DOCS; s++) {
            if (!app->docs[s].used || !app->docs[s].doc) continue;
            const AimDocument *d = app->docs[s].doc;
            const char *base = strrchr(d->filename, '/');
            if (!base) base = strrchr(d->filename, ':');
            base = base ? base + 1 : d->filename;
            if (!base[0]) base = "Untitled";
            snprintf(g_win_doc_lbls[g_win_doc_count], sizeof(g_win_doc_lbls[0]),
                     "%s%ld. %.20s (%ldx%ld)%s",
                     (s == app->active_doc_slot) ? "* " : "  ",
                     (long)(g_win_doc_count + 1), base,
                     (long)d->width, (long)d->height,
                     d->modified ? "*" : "");
            g_win_doc_slots[g_win_doc_count] = s;
            g_win_doc_count++;
        }
    }
    rescan_arexx_scripts();
}

BOOL amiga_menus_create(AmigaApp *app) {
    update_dynamic_menu_entries(app);

    /* Count base NewMenu entries and allocate merged array with Window docs + ARexx scripts */
    size_t base_n = 0;
    while (g_new_menus[base_n].nm_Type != NM_END) base_n++;
    size_t extra_arexx = (g_arexx_script_count > 0) ? (size_t)g_arexx_script_count : 1U;
    size_t extra_docs  = (g_win_doc_count > 0) ? (size_t)g_win_doc_count : 1U;
    struct NewMenu *merged = (struct NewMenu *)malloc((base_n + extra_arexx + extra_docs + 1U) * sizeof(struct NewMenu));
    if (!merged) return FALSE;

    size_t out = 0;
    BOOL inserted_arexx = FALSE;
    BOOL inserted_docs  = FALSE;
    for (size_t i = 0; i < base_n; i++) {
        merged[out++] = g_new_menus[i];
        /* Insert open MDI document switcher right after separator following Cascade Windows */
        if (!inserted_docs && i > 0 &&
            g_new_menus[i].nm_Type == NM_ITEM && g_new_menus[i].nm_Label == NM_BARLABEL &&
            (ULONG)g_new_menus[i - 1].nm_UserData == MID_WIN_CASCADE) {
            inserted_docs = TRUE;
            if (g_win_doc_count > 0) {
                for (int32_t d = 0; d < g_win_doc_count; d++) {
                    struct NewMenu nm;
                    nm.nm_Type          = NM_ITEM;
                    nm.nm_Label         = (STRPTR)g_win_doc_lbls[d];
                    nm.nm_CommKey       = NULL;
                    nm.nm_Flags         = 0;
                    nm.nm_MutualExclude = 0;
                    nm.nm_UserData      = (APTR)(ULONG)(MID_WIN_DOC_BASE + g_win_doc_slots[d]);
                    merged[out++] = nm;
                }
            } else {
                struct NewMenu nm;
                nm.nm_Type          = NM_ITEM;
                nm.nm_Label         = (STRPTR)"(No Open Documents)";
                nm.nm_CommKey       = NULL;
                nm.nm_Flags         = NM_ITEMDISABLED;
                nm.nm_MutualExclude = 0;
                nm.nm_UserData      = NULL;
                merged[out++] = nm;
            }
        }
        /* Insert discovered .rexx scripts right after the separator following Rescan Scripts */
        if (!inserted_arexx && i > 0 &&
            g_new_menus[i].nm_Type == NM_ITEM && g_new_menus[i].nm_Label == NM_BARLABEL &&
            (ULONG)g_new_menus[i - 1].nm_UserData == MID_AREXX_RESCAN) {
            inserted_arexx = TRUE;
            if (g_arexx_script_count > 0) {
                for (int32_t s = 0; s < g_arexx_script_count; s++) {
                    struct NewMenu nm;
                    nm.nm_Type            = NM_ITEM;
                    nm.nm_Label           = (STRPTR)g_arexx_scripts[s].label;
                    nm.nm_CommKey         = NULL;
                    nm.nm_Flags           = 0;
                    nm.nm_MutualExclude   = 0;
                    nm.nm_UserData        = (APTR)(ULONG)(MID_AREXX_SCRIPT_BASE + s);
                    merged[out++] = nm;
                }
            } else {
                struct NewMenu nm;
                nm.nm_Type            = NM_ITEM;
                nm.nm_Label           = (STRPTR)"(No .rexx scripts found)";
                nm.nm_CommKey         = NULL;
                nm.nm_Flags           = NM_ITEMDISABLED;
                nm.nm_MutualExclude   = 0;
                nm.nm_UserData        = NULL;
                merged[out++] = nm;
            }
        }
    }
    merged[out] = g_new_menus[base_n]; /* NM_END */

    app->menu_strip = CreateMenusA(merged, NULL);
    free(merged);
    if (!app->menu_strip) return FALSE;
    if (!LayoutMenus(app->menu_strip, app->visual_info,
                     GTMN_NewLookMenus, TRUE, TAG_DONE)) {
        FreeMenus(app->menu_strip);
        app->menu_strip = NULL;
        return FALSE;
    }
    return TRUE;
}

void amiga_menus_rebuild_recent(AmigaApp *app) {
    if (!app || !app->visual_info) return;
    amiga_menus_detach_all(app);
    if (app->menu_strip) {
        FreeMenus(app->menu_strip);
        app->menu_strip = NULL;
    }
    if (amiga_menus_create(app)) {
        amiga_menus_attach_all(app);
    }
}

void amiga_record_recent_file(AmigaApp *app, const char *path) {
    if (!app || !path || !path[0]) return;
    char abs_path[256];
    resolve_amiga_abs_path(path, abs_path, sizeof(abs_path));
    aim_prefs_add_recent(&app->prefs, abs_path);
    amiga_save_prefs(app);
    amiga_menus_rebuild_recent(app);
}

BOOL amiga_confirm_close_doc(AmigaApp *app, int32_t slot_idx) {
    if (!app || slot_idx < 0 || slot_idx >= AIM_MAX_DOCS) return TRUE;
    AmigaDocSlot *s = &app->docs[slot_idx];
    if (!s->used || !s->doc || !s->doc->modified) return TRUE;

    char body[320];
    snprintf(body, sizeof(body), "%.80s\n%s",
             s->doc->filename,
             amiga_loc_str(MSG_UNSAVED_BODY, "Document has unsaved changes.\nSave before closing?"));
    struct EasyStruct es;
    es.es_StructSize   = sizeof(es);
    es.es_Flags        = 0;
    es.es_Title        = (STRPTR)amiga_loc_str(MSG_UNSAVED_TITLE, "Unsaved Changes");
    es.es_TextFormat   = (STRPTR)body;
    es.es_GadgetFormat = (STRPTR)amiga_loc_str(MSG_UNSAVED_GADGETS, "Save|Discard|Cancel");
    LONG choice = EasyRequestArgs(s->win ? s->win : app->win_canvas, &es, NULL, NULL);
    if (choice == 0) return FALSE; /* Cancel */
    if (choice == 1) {
        /* Save .AIM */
        char save_path[256];
        const char *def = s->doc->filename[0] ? s->doc->filename : "artwork.aim";
        if (!amiga_asl_request_file(app, "Save .AIM Layered Project", TRUE, def, save_path, sizeof(save_path))) {
            return FALSE;
        }
        amiga_busy_begin(app, NULL, "Saving .AIM project...");
        AimError serr = aim_io_save(s->doc, save_path, AIM_FMT_AIM);
        amiga_busy_end(app, NULL);
        if (serr != AIM_OK) {
            amiga_show_message(app, "Save Failed", "Could not save .AIM project file.");
            return FALSE;
        }
        amiga_record_recent_file(app, save_path);
    }
    return TRUE;
}

BOOL amiga_confirm_quit_all(AmigaApp *app) {
    if (!app) return TRUE;
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used && app->docs[i].doc && app->docs[i].doc->modified) {
            if (!amiga_confirm_close_doc(app, i)) return FALSE;
        }
    }
    return TRUE;
}

static void launch_arexx_script_async(AmigaApp *app, const char *script_path, BOOL relative_to_progdir) {
    if (!app || !script_path || !script_path[0]) return;
    if (!app->rexx_port_name[0]) {
        amiga_show_message(app, "ARexx Unavailable",
                           "AIM ARexx port is not active (rexxsyslib.library unavailable or NOAREXX set).");
        return;
    }
    if (!FindPort((STRPTR)"REXX")) {
        amiga_show_message(app, "RexxMast Not Running",
                           "AmigaOS ARexx server (RexxMast) is not running.\n"
                           "Please launch SYS:System/RexxMast first.");
        return;
    }

    char resolved[320];
    resolved[0] = '\0';
    if (relative_to_progdir) {
        /* Resolve AIM's own PROGDIR: BEFORE spawning SYS:Rexxc/RX, because
         * PROGDIR: in the child process points to SYS:Rexxc/, not AIM's drawer! */
        BPTR pdir = GetProgramDir();
        if (pdir && NameFromLock(pdir, (STRPTR)resolved, sizeof(resolved))) {
            AddPart((STRPTR)resolved, (STRPTR)script_path, sizeof(resolved));
        } else {
            snprintf(resolved, sizeof(resolved), "%s", script_path);
        }
    } else {
        snprintf(resolved, sizeof(resolved), "%s", script_path);
    }

    /* Verify script exists before launching async RX */
    BPTR chk = Lock((STRPTR)resolved, ACCESS_READ);
    if (!chk) {
        char msg[400];
        snprintf(msg, sizeof(msg), "ARexx script not found:\n%s", resolved);
        amiga_show_message(app, "ARexx Script Missing", msg);
        return;
    }
    UnLock(chk);

    char cmd[420];
    if (strchr(resolved, ' ')) {
        snprintf(cmd, sizeof(cmd), "SYS:Rexxc/RX \"%s\" %s", resolved, app->rexx_port_name);
    } else {
        snprintf(cmd, sizeof(cmd), "SYS:Rexxc/RX %s %s", resolved, app->rexx_port_name);
    }

    /* AUTO/CLOSE/WAIT console opens ONLY if the script prints output or errors */
    BPTR out_fh = Open((STRPTR)"CON:40/40/560/160/AIM ARexx Output/AUTO/CLOSE/WAIT", MODE_NEWFILE);
    if (!out_fh) out_fh = Open((STRPTR)"NIL:", MODE_NEWFILE);
    BPTR in_fh = Open((STRPTR)"NIL:", MODE_OLDFILE);
    if (!in_fh || !out_fh) {
        if (in_fh)  Close(in_fh);
        if (out_fh) Close(out_fh);
        amiga_show_message(app, "ARexx Error", "Could not open I/O stream for asynchronous ARexx execution.");
        return;
    }
    LONG rc = SystemTags((STRPTR)cmd,
                         SYS_Asynch, TRUE,
                         SYS_Input,  (ULONG)in_fh,
                         SYS_Output, (ULONG)out_fh,
                         TAG_DONE);
    if (rc == -1) {
        Close(in_fh);
        Close(out_fh);
        amiga_show_message(app, "ARexx Error", "Failed to launch SYS:Rexxc/RX.");
    }
}

static BOOL paste_from_sys_clipboard(AmigaApp *app, AimDocument *doc) {
    if (!app || !doc) return FALSE;
    int32_t cw = 0, ch = 0;
    AimPixel *cpix = amiga_clipboard_read_ilbm(&cw, &ch);
    if (!cpix || cw <= 0 || ch <= 0) {
        free(cpix);
        return FALSE;
    }
    AimLayer *layer = (AimLayer *)calloc(1, sizeof(AimLayer));
    if (!layer) { free(cpix); return FALSE; }
    snprintf(layer->name, sizeof(layer->name), "Clipboard ILBM");
    layer->width        = cw;
    layer->height       = ch;
    layer->opacity      = 255;
    layer->blend_mode   = AIM_BLEND_NORMAL;
    layer->visible      = true;
    layer->mask_enabled = true;
    layer->pixels       = cpix;
    if (aim_doc_insert_layer(doc, doc->active_layer + 1, layer) < 0) {
        aim_layer_destroy(layer);
        return FALSE;
    }
    amiga_panels_sync_layers(app);
    amiga_canvas_redraw_all(app);
    return TRUE;
}

void amiga_menus_destroy(AmigaApp *app) {
    if (app->menu_strip) {
        amiga_menus_detach_all(app);
        FreeMenus(app->menu_strip);
        app->menu_strip = NULL;
    }
}

void amiga_menus_attach_all(AmigaApp *app) {
    if (!app->menu_strip) return;
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used && app->docs[i].win) {
            SetMenuStrip(app->docs[i].win, app->menu_strip);
        }
    }
    if (app->win_tools)   SetMenuStrip(app->win_tools,   app->menu_strip);
    if (app->win_layers)  SetMenuStrip(app->win_layers,  app->menu_strip);
    if (app->win_color)   SetMenuStrip(app->win_color,   app->menu_strip);
    if (app->win_nav)     SetMenuStrip(app->win_nav,     app->menu_strip);
    if (app->win_history) SetMenuStrip(app->win_history, app->menu_strip);
}

void amiga_menus_detach_all(AmigaApp *app) {
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used && app->docs[i].win) {
            ClearMenuStrip(app->docs[i].win);
        }
    }
    if (app->win_tools)   ClearMenuStrip(app->win_tools);
    if (app->win_layers)  ClearMenuStrip(app->win_layers);
    if (app->win_color)   ClearMenuStrip(app->win_color);
    if (app->win_nav)     ClearMenuStrip(app->win_nav);
    if (app->win_history) ClearMenuStrip(app->win_history);
}

static ULONG run_timed_bench_ms(const AimMathOps *ops, struct Device *TimerBase) {
    const int32_t W = 128, H = 96;
    AimPixel *a = (AimPixel *)calloc((size_t)W * (size_t)H, sizeof(AimPixel));
    AimPixel *b = (AimPixel *)calloc((size_t)W * (size_t)H, sizeof(AimPixel));
    if (!a || !b) { free(a); free(b); return 0; }
    for (int32_t i = 0; i < W * H; i++) {
        a[i] = aim_rgba((uint8_t)(i & 255), (uint8_t)((i * 3) & 255), (uint8_t)((i * 7) & 255), 255);
        b[i] = aim_rgba(220, 80, 40, 180);
    }

    struct EClockVal t0, t1;
    ULONG freq = ReadEClock(&t0);
    ops->blend_row(a, b, NULL, W * H, AIM_BLEND_MULTIPLY, 200);
    ops->gaussian_blur_h(b, a, W, H, 512);
    ops->gaussian_blur_v(a, b, W, H, 512);
    ops->distort_twirl(b, a, W, H, 90, W / 2, H / 2);
    ops->resize_bicubic(a, W, H, b, W, H);
    ReadEClock(&t1);

    free(a);
    free(b);
    uint64_t c0 = ((uint64_t)t0.ev_hi << 32) | t0.ev_lo;
    uint64_t c1 = ((uint64_t)t1.ev_hi << 32) | t1.ev_lo;
    uint64_t diff = c1 >= c0 ? (c1 - c0) : 0;
    return freq > 0 ? (ULONG)((diff * 1000ULL) / freq) : 0;
}

static void run_amiga_benchmark_dialog(AmigaApp *app) {
    struct MsgPort *mp = CreateMsgPort();
    struct timerequest *tr = mp ? (struct timerequest *)CreateIORequest(mp, sizeof(*tr)) : NULL;
    if (!tr || OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)tr, 0) != 0) {
        if (tr) DeleteIORequest((struct IORequest *)tr);
        if (mp) DeleteMsgPort(mp);
        amiga_show_message(app, "Benchmark Error", "Could not open timer.device UNIT_ECLOCK.");
        return;
    }

    struct Device *TimerBase = tr->tr_node.io_Device;
    ULONG ms_int = run_timed_bench_ms(aim_math_get_int(), TimerBase);
    ULONG ms_fpu = 0;
    if (aim_math_has_fpu()) {
        ms_fpu = run_timed_bench_ms(aim_math_get_fpu(), TimerBase);
    }

    CloseDevice((struct IORequest *)tr);
    DeleteIORequest((struct IORequest *)tr);
    DeleteMsgPort(mp);

    char msg[256];
    if (aim_math_has_fpu()) {
        snprintf(msg, sizeof(msg),
                 "128x96 Pipeline (Multiply + Blur + Twirl + Bicubic)\n"
                 "Hardware: %s\n\n"
                 "68020 Integer : %lu ms\n"
                 "Hardware FPU  : %lu ms",
                 aim_math_cpu_summary(),
                 (unsigned long)ms_int, (unsigned long)ms_fpu);
    } else {
        snprintf(msg, sizeof(msg),
                 "128x96 Pipeline (Multiply + Blur + Twirl + Bicubic)\n"
                 "Hardware: %s\n\n"
                 "68020 Integer : %lu ms\n"
                 "Hardware FPU  : N/A (No FPU)",
                 aim_math_cpu_summary(), (unsigned long)ms_int);
    }
    amiga_show_message(app, "AIM EClock Benchmark", msg);
}

void amiga_menus_handle(AmigaApp *app, UWORD menu_number) {
    while (menu_number != MENUNULL) {
        struct MenuItem *item = ItemAddress(app->menu_strip, menu_number);
        if (!item) break;
        UWORD next_select = item->NextSelect;
        struct Menu *orig_strip = app->menu_strip;
        ULONG action = (ULONG)GTMENUITEM_USERDATA(item);
        AimDocument *doc = app->editor.doc;
        char path[256];

        switch (action) {
        case MID_NEW_CUSTOM:
            amiga_dialog_new_doc(app);
            break;
        case MID_NEW_WIN: {
            AimDocument *nd = aim_doc_create(480, 360, true);
            if (nd && amiga_mdi_open_doc(app, nd) < 0) {
                aim_doc_destroy(nd);
                amiga_show_message(app, "MDI Limit", "Maximum 8 open documents reached.");
            }
            break;
        }
        case MID_NEW_640: {
            if (!amiga_confirm_close_doc(app, app->active_doc_slot)) break;
            AimDocument *nd = aim_doc_create(640, 480, true);
            if (nd) {
                aim_editor_set_doc(&app->editor, nd);
                if (app->active_doc_slot >= 0) app->docs[app->active_doc_slot].doc = nd;
                amiga_panels_sync_layers(app);
                amiga_canvas_sync_scrollbars(app);
                amiga_canvas_redraw_all(app);
            }
            break;
        }
        case MID_NEW_320: {
            if (!amiga_confirm_close_doc(app, app->active_doc_slot)) break;
            AimDocument *nd = aim_doc_create(320, 256, true);
            if (nd) {
                aim_editor_set_doc(&app->editor, nd);
                if (app->active_doc_slot >= 0) app->docs[app->active_doc_slot].doc = nd;
                amiga_panels_sync_layers(app);
                amiga_canvas_sync_scrollbars(app);
                amiga_canvas_redraw_all(app);
            }
            break;
        }
        case MID_OPEN:
            if (!amiga_confirm_close_doc(app, app->active_doc_slot)) break;
            if (amiga_asl_request_file(app, "Open Image / .AIM / .PSD Project", FALSE, "", path, sizeof(path))) {
                AimError err = AIM_OK;
                amiga_busy_begin(app, NULL, "Opening file...");
                AimDocument *loaded = aim_io_load(path, &err);
                if (loaded) {
                    amiga_busy_set_msg(app, "Rendering canvas...");
                    aim_editor_set_doc(&app->editor, loaded);
                    if (app->active_doc_slot >= 0) app->docs[app->active_doc_slot].doc = loaded;
                    if (app->prefs.native_rtg_blit && app->rtg_native_fmt != AIM_PIXFMT_NONE) {
                        aim_doc_set_native_format(loaded, app->rtg_native_fmt);
                    }
                    amiga_panels_sync_layers(app);
                    amiga_canvas_sync_scrollbars(app);
                    amiga_canvas_redraw_all(app);
                    amiga_busy_end(app, NULL);
                    amiga_record_recent_file(app, path);
                    return; /* Menu strip was rebuilt; stop iterating stale item pointers */
                } else {
                    amiga_busy_end(app, NULL);
                    amiga_show_message(app, "Open Failed", "Could not load the selected file.");
                }
            }
            break;
        case MID_OPEN_WIN:
            if (amiga_asl_request_file(app, "Open in New MDI Window", FALSE, "", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Opening file...");
                AimDocument *loaded = aim_io_load(path, NULL);
                if (loaded) {
                    amiga_busy_set_msg(app, "Rendering canvas...");
                    if (amiga_mdi_open_doc(app, loaded) < 0) {
                        aim_doc_destroy(loaded);
                        amiga_busy_end(app, NULL);
                        amiga_show_message(app, "MDI Limit", "Maximum 8 open documents reached.");
                    } else {
                        amiga_busy_end(app, NULL);
                        amiga_record_recent_file(app, path);
                        return;
                    }
                } else {
                    amiga_busy_end(app, NULL);
                    amiga_show_message(app, "Open Failed", "Could not load the selected file.");
                }
            }
            break;
        case MID_RECENT_0:
        case MID_RECENT_1:
        case MID_RECENT_2:
        case MID_RECENT_3:
        case MID_RECENT_4:
        case MID_RECENT_5: {
            int32_t ridx = (int32_t)(action - MID_RECENT_0);
            if (ridx < app->prefs.recent_count && app->prefs.recent_files[ridx][0]) {
                char rpath[256];
                snprintf(rpath, sizeof(rpath), "%s", app->prefs.recent_files[ridx]);
                if (!amiga_confirm_close_doc(app, app->active_doc_slot)) break;
                amiga_busy_begin(app, NULL, "Opening recent file...");
                AimDocument *loaded = aim_io_load(rpath, NULL);
                /* Backward compatibility for older relative entries saved in ENVARC:AIM.prefs:
                 * retry relative to AIM's own program drawer (PROGDIR:) and self-heal to absolute path! */
                if (!loaded && !strchr(rpath, ':')) {
                    BPTR pdir = GetProgramDir();
                    if (pdir) {
                        char ppath[256];
                        if (NameFromLock(pdir, (STRPTR)ppath, (LONG)sizeof(ppath)) &&
                            AddPart((STRPTR)ppath, (STRPTR)rpath, (ULONG)sizeof(ppath))) {
                            loaded = aim_io_load(ppath, NULL);
                            if (loaded) {
                                snprintf(rpath, sizeof(rpath), "%s", ppath);
                            }
                        }
                    }
                }
                if (loaded) {
                    amiga_busy_set_msg(app, "Rendering canvas...");
                    aim_editor_set_doc(&app->editor, loaded);
                    if (app->active_doc_slot >= 0) app->docs[app->active_doc_slot].doc = loaded;
                    if (app->prefs.native_rtg_blit && app->rtg_native_fmt != AIM_PIXFMT_NONE) {
                        aim_doc_set_native_format(loaded, app->rtg_native_fmt);
                    }
                    amiga_panels_sync_layers(app);
                    amiga_canvas_sync_scrollbars(app);
                    amiga_canvas_redraw_all(app);
                    amiga_busy_end(app, NULL);
                    amiga_record_recent_file(app, rpath);
                    return;
                } else {
                    amiga_busy_end(app, NULL);
                    amiga_show_message(app, "Open Recent Failed", "Could not open recent file.\nIt may have been moved or deleted.");
                }
            }
            break;
        }
        case MID_CLOSE_DOC:
            if (app->active_doc_slot >= 0) {
                if (amiga_confirm_close_doc(app, app->active_doc_slot)) {
                    amiga_mdi_close_slot(app, app->active_doc_slot);
                }
            }
            break;
        case MID_IMPORT_LAYER:
            if (doc && amiga_asl_request_file(app, "Import Image as Layer", FALSE, "", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Importing layer...");
                AimError ierr = aim_io_import_layer(doc, path);
                if (ierr == AIM_OK) {
                    amiga_busy_set_msg(app, "Rendering canvas...");
                    amiga_panels_sync_layers(app);
                    amiga_canvas_redraw_all(app);
                    amiga_busy_end(app, NULL);
                } else {
                    amiga_busy_end(app, NULL);
                    amiga_show_message(app, "Import Failed", "Could not import image layer.");
                }
            }
            break;
        case MID_IMPORT_SPRITESHEET:
            amiga_dialog_import_spritesheet(app);
            break;
        case MID_SAVE_AIM:
            if (doc && amiga_asl_request_file(app, "Save .AIM Layered Project", TRUE, "artwork.aim", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Saving .AIM project...");
                AimError serr = aim_io_save(doc, path, AIM_FMT_AIM);
                amiga_busy_end(app, NULL);
                if (serr != AIM_OK) {
                    amiga_show_message(app, "Save Failed", "Could not write .AIM project file.");
                } else {
                    amiga_canvas_update_title(app);
                    amiga_record_recent_file(app, path);
                    return;
                }
            }
            break;
        case MID_EXPORT_PNG:
            if (doc) amiga_dialog_export_options(app, AIM_FMT_PNG);
            break;
        case MID_EXPORT_JPEG:
            if (doc) amiga_dialog_export_options(app, AIM_FMT_JPEG);
            break;
        case MID_EXPORT_TIFF:
            if (doc) amiga_dialog_export_options(app, AIM_FMT_TIFF);
            break;
        case MID_EXPORT_GIF:
            if (doc) amiga_dialog_export_options(app, AIM_FMT_GIF);
            break;
        case MID_EXPORT_GIF_ANIM:
            if (doc && amiga_asl_request_file(app, "Export Animated GIF89a", TRUE, "animation.gif", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Encoding Animated GIF89a...");
                AimError err = aim_save_gif_anim(path, doc, 10, true, &app->export_opts);
                amiga_busy_end(app, NULL);
                if (err != AIM_OK) {
                    amiga_show_message(app, "Export Failed", "Could not write Animated GIF89a file.");
                }
            }
            break;
        case MID_EXPORT_IFF_ANIM5:
            if (doc && amiga_asl_request_file(app, "Export Amiga IFF-ANIM5", TRUE, "animation.anim", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Encoding Amiga IFF-ANIM5...");
                AimError err = aim_save_iff_anim5(path, doc, 10, &app->export_opts);
                amiga_busy_end(app, NULL);
                if (err != AIM_OK) {
                    amiga_show_message(app, "Export Failed", "Could not write Amiga IFF-ANIM5 file.");
                }
            }
            break;
        case MID_EXPORT_SPRITESHEET:
            if (doc) amiga_dialog_export_spritesheet(app);
            break;
        case MID_EXPORT_ILBM_IDX:
            if (doc) amiga_dialog_export_options(app, AIM_FMT_ILBM_IDX);
            break;
        case MID_EXPORT_PSD:
            if (doc && amiga_asl_request_file(app, "Export Adobe Photoshop .PSD", TRUE, "artwork.psd", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Exporting .PSD...");
                AimError err = aim_io_save(doc, path, AIM_FMT_PSD);
                amiga_busy_end(app, NULL);
                if (err != AIM_OK) {
                    amiga_show_message(app, "Export Failed", "Could not write multi-layer .PSD file.");
                }
            }
            break;
        case MID_EXPORT_INFO:
            if (doc) amiga_dialog_export_icon(app);
            break;
        case MID_PALETTE_EDITOR:
            if (doc) amiga_dialog_palette_editor(app);
            break;
        case MID_EXPORT_TGA:
            if (doc && amiga_asl_request_file(app, "Export 32-bit TGA", TRUE, "export.tga", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Exporting TGA...");
                aim_io_save(doc, path, AIM_FMT_TGA);
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_EXPORT_BMP:
            if (doc && amiga_asl_request_file(app, "Export 24-bit BMP", TRUE, "export.bmp", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Exporting BMP...");
                aim_io_save(doc, path, AIM_FMT_BMP);
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_EXPORT_ILBM:
            if (doc && amiga_asl_request_file(app, "Export IFF-ILBM 24-bit", TRUE, "export.iff", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Exporting IFF-ILBM24...");
                aim_io_save(doc, path, AIM_FMT_ILBM24);
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_EXPORT_HAM8:
            if (doc && amiga_asl_request_file(app, "Export AGA HAM8 IFF-ILBM", TRUE, "export_ham8.iff", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Encoding AGA HAM8...");
                AimError err = aim_io_save(doc, path, AIM_FMT_HAM8);
                amiga_busy_end(app, NULL);
                if (err != AIM_OK) {
                    amiga_show_message(app, "Export Failed", "Could not write HAM8 IFF-ILBM file.");
                }
            }
            break;
        case MID_EXPORT_HAM6:
            if (doc && amiga_asl_request_file(app, "Export OCS/ECS HAM6 IFF-ILBM", TRUE, "export_ham6.iff", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Encoding HAM6...");
                AimError err = aim_io_save(doc, path, AIM_FMT_HAM6);
                amiga_busy_end(app, NULL);
                if (err != AIM_OK) {
                    amiga_show_message(app, "Export Failed", "Could not write HAM6 IFF-ILBM file.");
                }
            }
            break;
        case MID_EXPORT_EHB:
            if (doc && amiga_asl_request_file(app, "Export EHB 64-Color IFF-ILBM", TRUE, "export_ehb.iff", path, sizeof(path))) {
                amiga_busy_begin(app, NULL, "Encoding EHB 64c...");
                AimError err = aim_io_save(doc, path, AIM_FMT_EHB);
                amiga_busy_end(app, NULL);
                if (err != AIM_OK) {
                    amiga_show_message(app, "Export Failed", "Could not write EHB IFF-ILBM file.");
                }
            }
            break;
        case MID_SAVE_PREFS:
            amiga_save_prefs(app);
            amiga_show_message(app, "Preferences Saved", "Window layout & swatches saved to ENVARC:AIM.prefs");
            break;
        case MID_ABOUT: {
            char msg[256];
            snprintf(msg, sizeof(msg),
                     "AIM - Amiga Image Manipulator v%s\n"
                     "Multi-layer 32-bit RGBA RTG Paint & Compositor\n\n"
                     "Detected CPU: %s\n"
                     "Active Math Engine: %s",
                     AIM_VERSION_STR, aim_math_cpu_summary(), aim_math_get()->name);
            amiga_show_message(app, "About AIM", msg);
            break;
        }
        case MID_QUIT:
            if (amiga_confirm_quit_all(app)) {
                app->running = FALSE;
            }
            break;

        case MID_UNDO:
            if (doc) {
                amiga_busy_begin(app, NULL, "Undoing...");
                bool ok = aim_doc_undo(doc);
                if (ok) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "UNDO");
                    amiga_panels_sync_layers(app);
                    amiga_canvas_redraw_all(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_REDO:
            if (doc) {
                amiga_busy_begin(app, NULL, "Redoing...");
                bool ok = aim_doc_redo(doc);
                if (ok) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "REDO");
                    amiga_panels_sync_layers(app);
                    amiga_canvas_redraw_all(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_CUT:
            if (doc && aim_clip_cut(doc, &app->editor.clipboard)) {
                if (app->editor.clipboard.pixels) {
                    amiga_clipboard_write_ilbm(app->editor.clipboard.pixels,
                                               app->editor.clipboard.width,
                                               app->editor.clipboard.height);
                }
                amiga_canvas_flush_dirty(app);
            }
            break;
        case MID_COPY:
            if (doc && aim_clip_copy(doc, &app->editor.clipboard) && app->editor.clipboard.pixels) {
                amiga_clipboard_write_ilbm(app->editor.clipboard.pixels,
                                           app->editor.clipboard.width,
                                           app->editor.clipboard.height);
            }
            break;
        case MID_COPY_MERGED:
            if (doc && aim_clip_copy_merged(doc, &app->editor.clipboard) && app->editor.clipboard.pixels) {
                amiga_clipboard_write_ilbm(app->editor.clipboard.pixels,
                                           app->editor.clipboard.width,
                                           app->editor.clipboard.height);
            }
            break;
        case MID_PASTE:
            if (doc) {
                if (app->editor.clipboard.pixels && aim_clip_paste(doc, &app->editor.clipboard) >= 0) {
                    amiga_panels_sync_layers(app);
                    amiga_canvas_flush_dirty(app);
                } else {
                    paste_from_sys_clipboard(app, doc);
                }
            }
            break;
        case MID_PASTE_SYSCLIP:
            if (doc && !paste_from_sys_clipboard(app, doc)) {
                amiga_show_message(app, "System Clipboard",
                                   "No IFF-ILBM image found in AmigaOS clipboard.device (Unit 0).");
            }
            break;
        case MID_SELECT_ALL:
            if (doc) { aim_doc_sel_all(doc); if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "SELECTALL"); amiga_canvas_redraw_all(app); }
            break;
        case MID_CLEAR_SEL:
            if (doc) { aim_doc_clear_selection(doc); if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "SELECTNONE"); amiga_canvas_redraw_all(app); }
            break;
        case MID_INVERT_SEL:
            if (doc) { aim_doc_sel_invert(doc); if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "SELECTINVERT"); amiga_canvas_redraw_all(app); }
            break;
        case MID_FEATHER_SEL:
            if (doc) { aim_doc_sel_feather(doc, 768); if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "SELECTFEATHER 3"); amiga_canvas_redraw_all(app); }
            break;
        case MID_SEL_GROW:
            if (doc && doc->has_selection) { aim_doc_sel_grow(doc, 2); if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "SELECTGROW 2"); amiga_canvas_redraw_all(app); }
            break;
        case MID_SEL_SHRINK:
            if (doc && doc->has_selection) { aim_doc_sel_shrink(doc, 2); if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "SELECTSHRINK 2"); amiga_canvas_redraw_all(app); }
            break;
        case MID_SEL_BORDER:
            if (doc && doc->has_selection) { aim_doc_sel_border(doc, 3); if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "SELECTBORDER 3"); amiga_canvas_redraw_all(app); }
            break;
        case MID_SEL_SMOOTH:
            if (doc && doc->has_selection) { aim_doc_sel_smooth(doc, 2); amiga_canvas_redraw_all(app); }
            break;
        case MID_SEL_FROM_ALPHA:
            if (doc && aim_doc_sel_from_layer_alpha(doc, doc->active_layer, AIM_SEL_REPLACE)) {
                if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "SELECTALPHA");
                amiga_canvas_redraw_all(app);
            }
            break;
        case MID_QUICK_MASK:
            if (doc) {
                aim_doc_set_quick_mask(doc, !doc->quick_mask);
                amiga_canvas_update_title(app);
                amiga_canvas_redraw_all(app);
            }
            break;
        case MID_STROKE_SEL:
            if (doc) amiga_dialog_stroke_selection(app);
            break;
        case MID_FILL_FG:
            if (doc) {
                AimLayer *l = aim_doc_active_layer(doc);
                AimRect r = aim_doc_effective_clip(doc);
                if (l && !l->locked) {
                    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Fill");
                    aim_layer_fill_rect(l, r, app->editor.fg_color);
                    aim_doc_undo_commit(doc);
                    aim_doc_mark_dirty(doc, r);
                    if (app->macro_rec.active) {
                        aim_macro_sync_fg(&app->macro_rec, app->editor.fg_color);
                        aim_macro_record(&app->macro_rec, "FILLLAYER");
                    }
                    amiga_canvas_flush_dirty(app);
                }
            }
            break;
        case MID_CLEAR_LAYER:
            if (doc) {
                AimLayer *l = aim_doc_active_layer(doc);
                AimRect r = aim_doc_effective_clip(doc);
                if (l && !l->locked) {
                    aim_doc_undo_begin_region(doc, doc->active_layer, r, "Clear");
                    aim_layer_fill_rect(l, r, aim_rgba(0, 0, 0, 0));
                    aim_doc_undo_commit(doc);
                    aim_doc_mark_dirty(doc, r);
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "CLEARLAYER");
                    amiga_canvas_flush_dirty(app);
                }
            }
            break;
        case MID_BRUSH_PIXEL_PERFECT:
            app->editor.brush.pixel_perfect = !app->editor.brush.pixel_perfect;
            amiga_show_message(app, "Pixel-Perfect Brush",
                               app->editor.brush.pixel_perfect
                                   ? "Pixel-Perfect 1px L-corner removal: ENABLED\n(Active at 1-2px brush size)"
                                   : "Pixel-Perfect mode: DISABLED");
            break;
        case MID_BRUSH_DITHER:
            app->editor.brush.pattern_dither = !app->editor.brush.pattern_dither;
            amiga_show_message(app, "Bayer Dither Brush",
                               app->editor.brush.pattern_dither
                                   ? "4x4 Ordered Bayer Dither brush mode: ENABLED\n(Use opacity/softness to control dither density)"
                                   : "4x4 Ordered Bayer Dither brush mode: DISABLED");
            break;

        case MID_LAYER_NEW:
            if (doc) { aim_doc_add_layer(doc, NULL, aim_rgba(0, 0, 0, 0)); if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "NEWLAYER"); amiga_panels_sync_layers(app); amiga_canvas_flush_dirty(app); }
            break;
        case MID_LAYER_NEW_GROUP:
            if (doc && aim_doc_add_group(doc, NULL) >= 0) {
                if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "NEWGROUP");
                amiga_panels_sync_layers(app);
                amiga_canvas_flush_dirty(app);
            }
            break;
        case MID_LAYER_GROUP_TOGGLE:
            if (doc) {
                AimLayer *act = aim_doc_active_layer(doc);
                if (act && !act->is_group) {
                    if (act->parent_group_id != 0) {
                        aim_doc_set_layer_group(doc, doc->active_layer, 0);
                    } else {
                        /* Find nearest group header above active layer, or create one */
                        int32_t gid = 0;
                        for (int32_t k = doc->active_layer + 1; k < doc->layer_count; k++) {
                            if (doc->layers[k]->is_group) { gid = doc->layers[k]->group_id; break; }
                        }
                        if (gid == 0) {
                            int32_t orig_idx = doc->active_layer;
                            int32_t gidx = aim_doc_add_group(doc, NULL);
                            if (gidx >= 0) {
                                gid = doc->layers[gidx]->group_id;
                                aim_doc_set_layer_group(doc, orig_idx, gid);
                                doc->active_layer = orig_idx;
                            }
                        } else {
                            aim_doc_set_layer_group(doc, doc->active_layer, gid);
                        }
                    }
                    amiga_panels_sync_layers(app);
                    amiga_canvas_flush_dirty(app);
                }
            }
            break;
        case MID_LAYER_CLIP_TOGGLE:
            if (doc) {
                AimLayer *act = aim_doc_active_layer(doc);
                if (act && !act->is_group) {
                    aim_doc_set_layer_clipped(doc, doc->active_layer, !act->clipped);
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "TOGGLECLIP");
                    amiga_panels_sync_layers(app);
                    amiga_canvas_flush_dirty(app);
                }
            }
            break;
        case MID_ADJ_BC:
            if (doc && aim_doc_add_adjustment_layer(doc, AIM_ADJ_BC, 0, 0, 0) >= 0) {
                amiga_panels_sync_layers(app);
                amiga_canvas_flush_dirty(app);
                amiga_dialog_edit_adjustment(app);
            }
            break;
        case MID_ADJ_HSL:
            if (doc && aim_doc_add_adjustment_layer(doc, AIM_ADJ_HSL, 0, 0, 0) >= 0) {
                amiga_panels_sync_layers(app);
                amiga_canvas_flush_dirty(app);
                amiga_dialog_edit_adjustment(app);
            }
            break;
        case MID_ADJ_LEVELS:
            if (doc && aim_doc_add_adjustment_layer(doc, AIM_ADJ_LEVELS, 0, 255, 100) >= 0) {
                amiga_panels_sync_layers(app);
                amiga_canvas_flush_dirty(app);
                amiga_dialog_edit_adjustment(app);
            }
            break;
        case MID_ADJ_INVERT:
            if (doc && aim_doc_add_adjustment_layer(doc, AIM_ADJ_INVERT, 0, 0, 0) >= 0) {
                amiga_panels_sync_layers(app);
                amiga_canvas_flush_dirty(app);
            }
            break;
        case MID_ADJ_EDIT:
            amiga_dialog_edit_adjustment(app);
            break;
        case MID_LAYER_DUP:
            if (doc) { aim_doc_duplicate_layer(doc, doc->active_layer); if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "DUPLICATELAYER"); amiga_panels_sync_layers(app); amiga_canvas_flush_dirty(app); }
            break;
        case MID_LAYER_DEL:
            if (doc && aim_doc_delete_layer(doc, doc->active_layer)) { if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "DELETELAYER"); amiga_panels_sync_layers(app); amiga_canvas_flush_dirty(app); }
            break;
        case MID_LAYER_UP:
            if (doc) {
                int32_t from = doc->active_layer, to = from + 1;
                if (aim_doc_move_layer(doc, from, to)) {
                    if (app->macro_rec.active) aim_macro_recordf(&app->macro_rec, "REORDERLAYER %ld %ld", (long)from, (long)to);
                    amiga_panels_sync_layers(app); amiga_canvas_flush_dirty(app);
                }
            }
            break;
        case MID_LAYER_DOWN:
            if (doc) {
                int32_t from = doc->active_layer, to = from - 1;
                if (aim_doc_move_layer(doc, from, to)) {
                    if (app->macro_rec.active) aim_macro_recordf(&app->macro_rec, "REORDERLAYER %ld %ld", (long)from, (long)to);
                    amiga_panels_sync_layers(app); amiga_canvas_flush_dirty(app);
                }
            }
            break;
        case MID_LAYER_MERGE:
            if (doc) {
                amiga_busy_begin(app, NULL, "Merging layer down...");
                if (aim_doc_merge_down(doc, doc->active_layer)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "MERGEDOWN");
                    amiga_panels_sync_layers(app); amiga_canvas_flush_dirty(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_LAYER_FLATTEN:
            if (doc) {
                amiga_busy_begin(app, NULL, "Flattening image...");
                if (aim_doc_flatten(doc)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "FLATTEN");
                    amiga_panels_sync_layers(app); amiga_canvas_redraw_all(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_MASK_REVEAL:
            if (doc && aim_doc_layer_add_mask(doc, doc->active_layer, false, 255)) {
                if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "ADDMASK WHITE");
                amiga_panels_sync_layers(app); amiga_canvas_flush_dirty(app);
            }
            break;
        case MID_MASK_FROM_SEL:
            if (doc && aim_doc_layer_add_mask(doc, doc->active_layer, true, 255)) {
                if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "ADDMASK SELECTION");
                amiga_panels_sync_layers(app); amiga_canvas_flush_dirty(app);
            }
            break;
        case MID_MASK_TOGGLE:
            if (doc) {
                AimLayer *l = aim_doc_active_layer(doc);
                if (l && l->mask) {
                    aim_doc_layer_set_mask_enabled(doc, doc->active_layer, !l->mask_enabled);
                    amiga_panels_sync_layers(app);
                    amiga_canvas_flush_dirty(app);
                }
            }
            break;
        case MID_MASK_EDIT:
            if (doc) {
                AimLayer *l = aim_doc_active_layer(doc);
                if (l && l->mask) {
                    aim_doc_layer_set_editing_mask(doc, doc->active_layer, !l->editing_mask);
                    if (app->macro_rec.active) aim_macro_recordf(&app->macro_rec, "EDITMASK %d", l->editing_mask ? 1 : 0);
                    amiga_panels_sync_layers(app);
                }
            }
            break;
        case MID_MASK_INVERT:
            if (doc && aim_doc_layer_invert_mask(doc, doc->active_layer)) amiga_canvas_flush_dirty(app);
            break;
        case MID_MASK_APPLY:
            if (doc && aim_doc_layer_apply_mask(doc, doc->active_layer)) {
                if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "APPLYMASK");
                amiga_panels_sync_layers(app); amiga_canvas_flush_dirty(app);
            }
            break;
        case MID_MASK_DELETE:
            if (doc && aim_doc_layer_remove_mask(doc, doc->active_layer)) {
                if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "DELETEMASK");
                amiga_panels_sync_layers(app); amiga_canvas_flush_dirty(app);
            }
            break;
        case MID_LAYER_CROP_IMG:
            if (doc && aim_transform_crop_layer_to_image(doc, doc->active_layer)) {
                amiga_panels_sync_layers(app);
                amiga_canvas_flush_dirty(app);
            }
            break;
        case MID_LAYER_CROP_SEL:
            if (doc && doc->has_selection && !aim_rect_empty(doc->selection)) {
                if (aim_transform_crop_layer(doc, doc->active_layer, doc->selection)) {
                    amiga_panels_sync_layers(app);
                    amiga_canvas_flush_dirty(app);
                }
            }
            break;
        case MID_LAYER_SEND_DOC:
            if (app->active_doc_slot >= 0 && amiga_mdi_doc_count(app) >= 2) {
                int32_t target = -1;
                for (int32_t k = 1; k < AIM_MAX_DOCS; k++) {
                    int32_t cand = (app->active_doc_slot + k) % AIM_MAX_DOCS;
                    if (app->docs[cand].used) { target = cand; break; }
                }
                if (target >= 0) {
                    amiga_mdi_transfer_layer(app, app->active_doc_slot, target, 0, 0, FALSE);
                }
            } else {
                amiga_show_message(app, "Multi-Document MDI",
                                   "Open a second document window first\n(Project -> New Window / Open in New Win).");
            }
            break;

        case MID_XFM_FLIP_H:
            if (doc && aim_transform_flip_layer(doc, doc->active_layer, true, false)) {
                if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "FLIP H");
                amiga_canvas_flush_dirty(app);
            }
            break;
        case MID_XFM_FLIP_V:
            if (doc && aim_transform_flip_layer(doc, doc->active_layer, false, true)) {
                if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "FLIP V");
                amiga_canvas_flush_dirty(app);
            }
            break;
        case MID_XFM_ROT_DLG:
            amiga_dialog_rotate_layer(app);
            break;
        case MID_XFM_ROT_90_CW:
            if (doc) {
                amiga_busy_begin(app, NULL, "Rotating 90 CW...");
                if (aim_transform_rotate_90(doc, true)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "ROTATE 90");
                    amiga_canvas_sync_scrollbars(app);
                    amiga_canvas_update_title(app);
                    amiga_canvas_redraw_all(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_XFM_ROT_90_CCW:
            if (doc) {
                amiga_busy_begin(app, NULL, "Rotating 90 CCW...");
                if (aim_transform_rotate_90(doc, false)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "ROTATE -90");
                    amiga_canvas_sync_scrollbars(app);
                    amiga_canvas_update_title(app);
                    amiga_canvas_redraw_all(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_XFM_ROT_180:
            if (doc) {
                amiga_busy_begin(app, NULL, "Rotating 180...");
                if (aim_transform_rotate_180(doc)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "ROTATE 180");
                    amiga_canvas_redraw_all(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_XFM_SCALE_LAYER_DLG:
            amiga_dialog_scale_layer(app);
            break;
        case MID_XFM_SCALE_LAYER_DOWN:
            if (doc) {
                AimLayer *l = aim_doc_active_layer(doc);
                if (l && !l->locked) {
                    int32_t nw = (l->width * 9 + 5) / 10;
                    int32_t nh = (l->height * 9 + 5) / 10;
                    if (nw < 2) nw = 2;
                    if (nh < 2) nh = 2;
                    if (aim_transform_scale_layer(doc, doc->active_layer, nw, nh, false)) {
                        amiga_panels_draw_layers(app);
                        amiga_canvas_flush_dirty(app);
                    }
                }
            }
            break;
        case MID_XFM_SCALE_LAYER_UP:
            if (doc) {
                AimLayer *l = aim_doc_active_layer(doc);
                if (l && !l->locked) {
                    int32_t nw = (l->width * 11 + 5) / 10;
                    int32_t nh = (l->height * 11 + 5) / 10;
                    if (nw > 4096) nw = 4096;
                    if (nh > 4096) nh = 4096;
                    if (aim_transform_scale_layer(doc, doc->active_layer, nw, nh, false)) {
                        amiga_panels_draw_layers(app);
                        amiga_canvas_flush_dirty(app);
                    }
                }
            }
            break;
        case MID_XFM_FREE_TRANSFORM:
            amiga_dialog_free_transform(app);
            break;
        case MID_XFM_RESIZE_IMG_DLG:
            amiga_dialog_resize_image(app);
            break;
        case MID_XFM_CANVAS_SIZE:
            amiga_dialog_canvas_size(app);
            break;
        case MID_XFM_TRIM_TRANS:
            if (doc) {
                amiga_busy_begin(app, NULL, "Trimming transparent borders...");
                if (aim_transform_trim_transparent(doc, 0)) {
                    amiga_panels_sync_layers(app);
                    amiga_canvas_sync_scrollbars(app);
                    amiga_canvas_update_title(app);
                    amiga_canvas_redraw_all(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_XFM_CROP_SEL:
            if (doc && aim_transform_crop_to_selection(doc)) {
                amiga_panels_sync_layers(app);
                amiga_canvas_sync_scrollbars(app);
                amiga_canvas_update_title(app);
                amiga_canvas_redraw_all(app);
            }
            break;
        case MID_XFM_CANVAS_EXPAND:
            if (doc && aim_transform_resize_canvas(doc, doc->width + 64, doc->height + 64, 0, 0)) {
                amiga_canvas_update_title(app);
                amiga_canvas_redraw_all(app);
            }
            break;

        case MID_FLT_BLUR_DLG:
            amiga_dialog_gaussian_blur(app);
            break;
        case MID_FLT_LENS_BLUR:
            amiga_dialog_lens_blur(app);
            break;
        case MID_FLT_SELECTIVE_BLUR:
            amiga_dialog_selective_blur(app);
            break;
        case MID_FLT_MEDIAN:
            amiga_dialog_median_denoise(app);
            break;
        case MID_FLT_VIGNETTE:
            amiga_dialog_vignette(app);
            break;
        case MID_FLT_CHROMATIC:
            amiga_dialog_chromatic_aberration(app);
            break;
        case MID_FLT_HALFTONE:
            amiga_dialog_halftone(app);
            break;
        case MID_FLT_OIL_PAINT:
            amiga_dialog_oil_paint(app);
            break;
        case MID_FLT_TILE_OFFSET:
            amiga_dialog_tile_offset(app);
            break;
        case MID_FLT_CLOUDS:
            amiga_dialog_clouds(app);
            break;
        case MID_FLT_BC_DLG:
            amiga_dialog_brightness_contrast(app);
            break;
        case MID_FLT_HSL_DLG:
            amiga_dialog_hsl(app);
            break;
        case MID_FLT_LEVELS_DLG:
            amiga_dialog_levels(app);
            break;
        case MID_FLT_COLOR_TO_ALPHA:
            amiga_dialog_color_to_alpha(app);
            break;
        case MID_FLT_SHARPEN:
            amiga_dialog_sharpen(app);
            break;
        case MID_FLT_UNSHARP:
            amiga_dialog_unsharp_mask(app);
            break;
        case MID_FLT_MOTION_BLUR:
            amiga_dialog_motion_blur(app);
            break;
        case MID_FLT_RADIAL_BLUR:
            amiga_dialog_radial_blur(app);
            break;
        case MID_FLT_TWIRL:
            amiga_dialog_twirl(app);
            break;
        case MID_FLT_WAVE:
            amiga_dialog_wave(app);
            break;
        case MID_FLT_PINCH:
            amiga_dialog_pinch(app);
            break;
        case MID_FLT_RIPPLE:
            amiga_dialog_ripple(app);
            break;
        case MID_FLT_SHEAR:
            amiga_dialog_shear(app);
            break;
        case MID_FLT_PIXELATE:
            amiga_dialog_pixelate(app);
            break;
        case MID_FLT_NOISE:
            amiga_dialog_add_noise(app);
            break;
        case MID_FLT_LENS_FLARE:
            amiga_dialog_lens_flare(app);
            break;
        case MID_FLT_DROP_SHADOW:
            amiga_dialog_drop_shadow(app);
            break;
        case MID_FLT_BEVEL:
            amiga_dialog_bevel_chamfer(app);
            break;
        case MID_FLT_EDGE:
            if (doc) {
                amiga_busy_begin(app, NULL, "Edge Detect...");
                if (aim_filter_edge_detect(doc)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "EDGEDETECT");
                    amiga_canvas_flush_dirty(app); amiga_panels_draw_layers(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_FLT_EMBOSS:
            if (doc) {
                amiga_busy_begin(app, NULL, "Emboss...");
                if (aim_filter_emboss(doc)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "EMBOSS");
                    amiga_canvas_flush_dirty(app); amiga_panels_draw_layers(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_FLT_GRAYSCALE:
            if (doc) {
                amiga_busy_begin(app, NULL, "Grayscale...");
                if (aim_filter_grayscale(doc)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "GRAYSCALE");
                    amiga_canvas_flush_dirty(app); amiga_panels_draw_layers(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_FLT_INVERT:
            if (doc) {
                amiga_busy_begin(app, NULL, "Invert...");
                if (aim_filter_invert(doc)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "INVERT");
                    amiga_canvas_flush_dirty(app); amiga_panels_draw_layers(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_FLT_CURVES_DLG:
            amiga_dialog_curves(app);
            break;
        case MID_FLT_COLOR_BAL_DLG:
            amiga_dialog_color_balance(app);
            break;
        case MID_FLT_CH_MIXER_DLG:
            amiga_dialog_channel_mixer(app);
            break;
        case MID_FLT_GRAD_MAP_DLG:
            amiga_dialog_gradient_map(app);
            break;
        case MID_FLT_THRESHOLD_DLG:
            amiga_dialog_threshold(app);
            break;
        case MID_FLT_POSTERIZE_DLG:
            amiga_dialog_posterize(app);
            break;
        case MID_FLT_AUTO_LEVELS:
            if (doc) {
                amiga_busy_begin(app, NULL, "Auto Levels...");
                if (aim_filter_auto_levels(doc)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "AUTOLEVELS");
                    amiga_canvas_flush_dirty(app); amiga_panels_draw_layers(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_FLT_AUTO_CONTRAST:
            if (doc) {
                amiga_busy_begin(app, NULL, "Auto Contrast...");
                if (aim_filter_auto_contrast(doc)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "AUTOCONTRAST");
                    amiga_canvas_flush_dirty(app); amiga_panels_draw_layers(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;
        case MID_FLT_AUTO_WB:
            if (doc) {
                amiga_busy_begin(app, NULL, "Auto White Balance...");
                if (aim_filter_auto_white_balance(doc)) {
                    if (app->macro_rec.active) aim_macro_record(&app->macro_rec, "AUTOWB");
                    amiga_canvas_flush_dirty(app); amiga_panels_draw_layers(app);
                }
                amiga_busy_end(app, NULL);
            }
            break;

        case MID_ZOOM_IN:
            aim_editor_zoom_in(&app->editor);
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_update_title(app);
            amiga_canvas_redraw_all(app);
            break;
        case MID_ZOOM_OUT:
            aim_editor_zoom_out(&app->editor);
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_update_title(app);
            amiga_canvas_redraw_all(app);
            break;
        case MID_ZOOM_RESET:
            aim_editor_zoom_reset(&app->editor);
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_update_title(app);
            amiga_canvas_redraw_all(app);
            break;
        case MID_ZOOM_FIT:
            amiga_canvas_zoom_fit(app);
            break;
        case MID_TOGGLE_RULERS:
            app->prefs.show_rulers = !app->prefs.show_rulers;
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_redraw_all(app);
            break;
        case MID_TOGGLE_GUIDES:
            app->prefs.show_guides = !app->prefs.show_guides;
            amiga_canvas_redraw_all(app);
            break;
        case MID_TOGGLE_SNAP:
            app->prefs.snap_guides = !app->prefs.snap_guides;
            amiga_canvas_draw_status_bar(app);
            break;
        case MID_CLEAR_GUIDES:
            if (doc) {
                aim_doc_clear_guides(doc);
                amiga_canvas_redraw_all(app);
            }
            break;
        case MID_TOGGLE_PIXEL_GRID:
            app->prefs.show_pixel_grid = !app->prefs.show_pixel_grid;
            amiga_canvas_redraw_all(app);
            break;
        case MID_TOGGLE_TILE_GRID:
            app->prefs.show_tile_grid = !app->prefs.show_tile_grid;
            amiga_canvas_redraw_all(app);
            break;
        case MID_TILE_GRID_8:
            app->prefs.tile_grid_w = 8; app->prefs.tile_grid_h = 8;
            app->prefs.show_tile_grid = true;
            amiga_canvas_redraw_all(app);
            break;
        case MID_TILE_GRID_16:
            app->prefs.tile_grid_w = 16; app->prefs.tile_grid_h = 16;
            app->prefs.show_tile_grid = true;
            amiga_canvas_redraw_all(app);
            break;
        case MID_TILE_GRID_32:
            app->prefs.tile_grid_w = 32; app->prefs.tile_grid_h = 32;
            app->prefs.show_tile_grid = true;
            amiga_canvas_redraw_all(app);
            break;
        case MID_TILE_GRID_64:
            app->prefs.tile_grid_w = 64; app->prefs.tile_grid_h = 64;
            app->prefs.show_tile_grid = true;
            amiga_canvas_redraw_all(app);
            break;
        case MID_TILE_GRID_CUSTOM:
            amiga_dialog_tile_grid(app);
            break;
        case MID_PROOF_OFF:    amiga_canvas_set_softproof(app, AIM_PROOF_OFF);    break;
        case MID_PROOF_AGA256: amiga_canvas_set_softproof(app, AIM_PROOF_AGA256); break;
        case MID_PROOF_OCS32:  amiga_canvas_set_softproof(app, AIM_PROOF_OCS32);  break;
        case MID_PROOF_HAM8:   amiga_canvas_set_softproof(app, AIM_PROOF_HAM8);   break;
        case MID_PROOF_HAM6:   amiga_canvas_set_softproof(app, AIM_PROOF_HAM6);   break;
        case MID_PROOF_EHB:    amiga_canvas_set_softproof(app, AIM_PROOF_EHB);    break;
        case MID_FLIPBOOK_PREVIEW:
            if (doc) amiga_dialog_flipbook(app);
            break;
        case MID_LAYER_STYLE:
            if (doc) amiga_dialog_layer_style(app);
            break;
        case MID_TOGGLE_STATUS_BAR:
            app->prefs.show_status_bar = !app->prefs.show_status_bar;
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_redraw_all(app);
            break;
        case MID_TOGGLE_NAVIGATOR:
            amiga_navigator_toggle(app);
            break;
        case MID_TOGGLE_HISTORY:
            amiga_history_toggle(app);
            break;
        case MID_THEME_DARK:
            amiga_theme_apply(app, AIM_THEME_DARK_STUDIO);
            break;
        case MID_THEME_WORKBENCH:
            amiga_theme_apply(app, AIM_THEME_WORKBENCH);
            break;
        case MID_THEME_MIDNIGHT:
            amiga_theme_apply(app, AIM_THEME_MIDNIGHT);
            break;
        case MID_TOGGLE_CHECKER:
            if (doc) {
                doc->show_checkerboard = !doc->show_checkerboard;
                aim_doc_mark_all_dirty(doc);
                amiga_canvas_redraw_all(app);
            }
            break;
        case MID_LAYER_RASTERIZE_TEXT:
            if (doc) {
                AimLayer *al = aim_doc_active_layer(doc);
                if (al && al->is_text_layer) {
                    aim_doc_undo_begin_snapshot(doc, "Rasterize Text");
                    aim_layer_rasterize(al);
                    aim_doc_undo_commit(doc);
                    amiga_panels_sync_layers(app);
                    amiga_panels_draw_tools(app);
                }
            }
            break;
        case MID_SYM_NONE:  app->editor.sym_mode = AIM_SYM_NONE;    amiga_canvas_redraw_all(app); break;
        case MID_SYM_HORIZ: app->editor.sym_mode = AIM_SYM_HORIZ;   amiga_canvas_redraw_all(app); break;
        case MID_SYM_VERT:  app->editor.sym_mode = AIM_SYM_VERT;    amiga_canvas_redraw_all(app); break;
        case MID_SYM_QUAD:  app->editor.sym_mode = AIM_SYM_QUAD;    amiga_canvas_redraw_all(app); break;
        case MID_SYM_RAD6:  app->editor.sym_mode = AIM_SYM_RADIAL6; amiga_canvas_redraw_all(app); break;
        case MID_SYM_RAD8:  app->editor.sym_mode = AIM_SYM_RADIAL8; amiga_canvas_redraw_all(app); break;

        case MID_AREXX_RUN:
            if (amiga_asl_request_file(app, amiga_loc_str(MSG_AREXX_RUN, "Run ARexx Script..."),
                                       FALSE, "Scripts/", path, sizeof(path))) {
                launch_arexx_script_async(app, path, FALSE);
            }
            break;
        case MID_AREXX_RECORD:
            if (app->macro_rec.active) {
                uint32_t steps = app->macro_rec.step_count;
                char saved_path[256];
                snprintf(saved_path, sizeof(saved_path), "%.255s", app->macro_rec.path);
                aim_macro_stop(&app->macro_rec);
                amiga_canvas_update_title(app);
                amiga_menus_rebuild_recent(app);
                char rmsg[420];
                snprintf(rmsg, sizeof(rmsg),
                         "Saved ARexx macro (%lu recorded step%s):\n%.200s\n\n"
                         "Use ARexx -> Run ARexx Script... or Batch Process...\n"
                         "to replay it anytime.",
                         (unsigned long)steps, steps == 1U ? "" : "s", saved_path);
                amiga_show_message(app, "Macro Recording Saved", rmsg);
            } else {
                if (amiga_asl_request_file(app, "Record ARexx Macro (.rexx)",
                                           TRUE, "Scripts/MyMacro.rexx", path, sizeof(path))) {
                    if (aim_macro_start(&app->macro_rec, path)) {
                        amiga_canvas_update_title(app);
                        amiga_menus_rebuild_recent(app);
                        char rmsg[420];
                        snprintf(rmsg, sizeof(rmsg),
                                 "Recording interactive actions to:\n%.200s\n\n"
                                 "Select ARexx -> Stop Recording Macro when finished.",
                                 path);
                        amiga_show_message(app, "Macro Recorder Active", rmsg);
                    } else {
                        amiga_show_message(app, "Macro Recorder Error",
                                           "Could not create macro .rexx file at chosen path.");
                    }
                }
            }
            break;
        case MID_AREXX_BATCH_PROC:
            amiga_dialog_batch_process(app);
            break;
        case MID_AREXX_RESCAN:
            amiga_menus_rebuild_recent(app);
            break;

        case MID_ENG_AUTO:
            aim_math_set_mode(AIM_MATH_AUTO);
            amiga_canvas_update_title(app);
            break;
        case MID_ENG_INT:
            aim_math_set_mode(AIM_MATH_INTEGER);
            amiga_canvas_update_title(app);
            break;
        case MID_ENG_FPU:
            if (!aim_math_set_mode(AIM_MATH_FPU)) {
                amiga_show_message(app, "No Hardware FPU",
                                   "No 68881/68882/040/060 FPU detected.\nStaying in Integer mode.");
            }
            amiga_canvas_update_title(app);
            break;
        case MID_ENG_NATIVE_RTG: {
            app->prefs.native_rtg_blit = !app->prefs.native_rtg_blit;
            AimNativePixFmt want = app->prefs.native_rtg_blit ? app->rtg_native_fmt : AIM_PIXFMT_NONE;
            for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
                if (app->docs[i].used && app->docs[i].doc) {
                    aim_doc_set_native_format(app->docs[i].doc, want);
                }
            }
            amiga_canvas_redraw_all(app);
            char rmsg[192];
            snprintf(rmsg, sizeof(rmsg),
                     "Screen Format: %s (%lu-bit)\nBlit Path: %s\nHardware Panning: %s",
                     aim_native_pixfmt_name(app->rtg_native_fmt),
                     (unsigned long)app->rtg_depth,
                     amiga_rtg_blit_mode_name(app),
                     app->prefs.native_rtg_blit ? "Enabled (ClipBlit)" : "Disabled");
            amiga_show_message(app, "RTG Display Engine", rmsg);
            break;
        }
        case MID_ENG_LIVE_PREVIEW:
            app->prefs.live_drag_preview = !app->prefs.live_drag_preview;
            amiga_save_prefs(app);
            amiga_show_message(app, "Live Drag Preview",
                               app->prefs.live_drag_preview
                                   ? "Live Drag Preview: ENABLED\n"
                                     "Canvas updates continuously while dragging\n"
                                     "sliders, Levels, Curves, and filter pivots."
                                   : "Live Drag Preview: DISABLED (Recommended for 68040)\n"
                                     "Sliders, Curves, and filter pivots track at full\n"
                                     "speed and render preview on mouse release.");
            break;
        case MID_ENG_TABLET:
            app->editor.tablet_pressure_enabled = !app->editor.tablet_pressure_enabled;
            amiga_show_message(app, "Tablet Pressure",
                               app->editor.tablet_pressure_enabled
                                   ? "Intuition TabletData pressure sensitivity: ENABLED"
                                   : "Intuition TabletData pressure sensitivity: DISABLED");
            break;
        case MID_ENG_UNDO_BUDGET: {
            int32_t cur = app->prefs.undo_budget_mb;
            int32_t next = (cur == 2) ? 8 : (cur == 8) ? 32 : (cur == 32) ? 0 : 2;
            app->prefs.undo_budget_mb = next;
            size_t lim = (next > 0) ? ((size_t)next * 1024U * 1024U) : 0U;
            for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
                if (app->docs[i].used && app->docs[i].doc) {
                    aim_doc_set_undo_budget(app->docs[i].doc, lim, app->prefs.undo_disk_swap);
                }
            }
            char msg[128];
            if (next > 0) {
                snprintf(msg, sizeof(msg),
                         "Undo Fast RAM budget set to %ld MB\n(Disk Swap T: %s)",
                         (long)next, app->prefs.undo_disk_swap ? "ON" : "OFF");
            } else {
                snprintf(msg, sizeof(msg), "Undo Fast RAM budget set to Unlimited");
            }
            amiga_show_message(app, "Undo Memory Budget", msg);
            break;
        }
        case MID_ENG_UNDO_SWAP: {
            app->prefs.undo_disk_swap = !app->prefs.undo_disk_swap;
            size_t lim = (app->prefs.undo_budget_mb > 0)
                         ? ((size_t)app->prefs.undo_budget_mb * 1024U * 1024U) : 0U;
            for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
                if (app->docs[i].used && app->docs[i].doc) {
                    aim_doc_set_undo_budget(app->docs[i].doc, lim, app->prefs.undo_disk_swap);
                }
            }
            amiga_show_message(app, "Undo Disk Swap",
                               app->prefs.undo_disk_swap
                                   ? "Older RLE undo steps will spill to T: when over budget."
                                   : "Undo disk swap DISABLED (oldest steps evicted when over budget).");
            break;
        }
        case MID_ENG_BENCH:
            run_amiga_benchmark_dialog(app);
            break;
        case MID_ENG_INFO: {
            char msg[512];
            unsigned long u_comp = (unsigned long)(aim_doc_undo_memory_bytes(doc) / 1024U);
            unsigned long u_raw  = (unsigned long)(aim_doc_undo_raw_bytes(doc) / 1024U);
            unsigned long u_disk = (unsigned long)(aim_doc_undo_disk_bytes(doc) / 1024U);
            uint32_t chits = 0, cmiss = 0;
            aim_doc_get_cache_stats(doc, &chits, &cmiss);
            char bud_str[24];
            if (app->prefs.undo_budget_mb > 0) snprintf(bud_str, sizeof(bud_str), "%ld MB", (long)app->prefs.undo_budget_mb);
            else snprintf(bud_str, sizeof(bud_str), "Unlimited");
            snprintf(msg, sizeof(msg),
                     "Hardware: %s\nFPU Available: %s\nActive Backend: %s\n"
                     "RTG Screen: %s (%lu-bit) | %s\n"
                     "ARexx Port: %s | Open Docs: %ld\n"
                     "Tablet Pressure: %s\n"
                     "Tile Cache: %lu hits / %lu misses\n"
                     "Undo RAM: %lu KB (raw %lu KB, T: %lu KB)\n"
                     "Undo Budget: %s | Disk Swap: %s",
                     aim_math_cpu_summary(),
                     aim_math_has_fpu() ? "Yes" : "No",
                     aim_math_get()->name,
                     aim_native_pixfmt_name(app->rtg_native_fmt),
                     (unsigned long)app->rtg_depth,
                     amiga_rtg_blit_mode_name(app),
                     app->rexx_port_name[0] ? app->rexx_port_name : "Unavailable",
                     (long)amiga_mdi_doc_count(app),
                     app->editor.tablet_pressure_enabled ? "Enabled" : "Disabled",
                     (unsigned long)chits, (unsigned long)cmiss,
                     u_comp, u_raw, u_disk,
                     bud_str, app->prefs.undo_disk_swap ? "ON" : "OFF");
            amiga_show_message(app, "Math Engine & System Status", msg);
            break;
        }
        case MID_WIN_NEXT:    amiga_mdi_cycle(app,  1); break;
        case MID_WIN_PREV:    amiga_mdi_cycle(app, -1); break;
        case MID_WIN_TILE:    amiga_mdi_tile(app, 0);   break;
        case MID_WIN_TILE_H:  amiga_mdi_tile(app, 1);   break;
        case MID_WIN_TILE_V:  amiga_mdi_tile(app, 2);   break;
        case MID_WIN_CASCADE: amiga_mdi_cascade(app);   break;

        default:
            if (action >= MID_WIN_DOC_BASE && action < MID_WIN_DOC_MAX) {
                int32_t dslot = (int32_t)(action - MID_WIN_DOC_BASE);
                if (dslot >= 0 && dslot < AIM_MAX_DOCS && app->docs[dslot].used && app->docs[dslot].win) {
                    amiga_mdi_activate_slot(app, dslot);
                    WindowToFront(app->docs[dslot].win);
                    ActivateWindow(app->docs[dslot].win);
                    amiga_menus_rebuild_recent(app);
                }
            } else if (action >= MID_AREXX_SCRIPT_BASE &&
                       action < (ULONG)(MID_AREXX_SCRIPT_BASE + g_arexx_script_count)) {
                int32_t sidx = (int32_t)(action - MID_AREXX_SCRIPT_BASE);
                launch_arexx_script_async(app, g_arexx_scripts[sidx].rel_path, TRUE);
            }
            break;
        }

        /* If the menu handler rebuilt app->menu_strip (e.g. Record Macro, Rescan,
         * Recent Files), stop iterating because `item` was freed with the old strip! */
        if (app->menu_strip != orig_strip) break;
        menu_number = next_select;
    }
}
