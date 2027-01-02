#ifndef AMIGA_APP_H
#define AMIGA_APP_H

#include <exec/types.h>
#include <exec/lists.h>
#include <exec/nodes.h>
#include <intuition/intuition.h>
#include <libraries/gadtools.h>
#include <workbench/workbench.h>

#include "aim_types.h"
#include "aim_math.h"
#include "aim_document.h"
#include "aim_tools.h"
#include "aim_filters.h"
#include "aim_transform.h"
#include "aim_io.h"
#include "aim_ui.h"
#include "aim_widgets.h"
#include "aim_script.h"

#define AIM_SCREEN_TAG(app) ((app)->own_screen ? WA_CustomScreen : WA_PubScreen)
#define AIM_MAX_DOCS 8

/* Runtime-switchable RTG UI Theme Palette (Dark Studio / Classic WB 3.x / Midnight) */
typedef struct AimUiTheme {
    ULONG bg;
    ULONG well;
    ULONG ctrl;
    ULONG ctrl_hi;
    ULONG ctrl_lo;
    ULONG accent;
    ULONG accent_hi;
    ULONG row_alt;
    ULONG row_even;
    ULONG green;
    ULONG ruler_bg;
    ULONG guide_rgb;
    UBYTE text_pen;        /* 2 (white) on dark themes; 1 (black) on Classic Workbench */
    UBYTE accent_text_pen; /* Text pen on active accent controls (always crisp white = 2) */
    UBYTE muted_text_pen;  /* Subtle/future-redo text pen */
    UBYTE pad;
} AimUiTheme;

extern AimUiTheme g_ui_theme;

#define AIM_UI_BG         (g_ui_theme.bg)
#define AIM_UI_WELL       (g_ui_theme.well)
#define AIM_UI_CTRL       (g_ui_theme.ctrl)
#define AIM_UI_CTRL_HI    (g_ui_theme.ctrl_hi)
#define AIM_UI_CTRL_LO    (g_ui_theme.ctrl_lo)
#define AIM_UI_ACCENT     (g_ui_theme.accent)
#define AIM_UI_ACCENT_HI  (g_ui_theme.accent_hi)
#define AIM_UI_ROW_ALT    (g_ui_theme.row_alt)
#define AIM_UI_ROW_EVEN   (g_ui_theme.row_even)
#define AIM_UI_GREEN      (g_ui_theme.green)
#define AIM_UI_RULER_BG   (g_ui_theme.ruler_bg)
#define AIM_UI_GUIDE      (g_ui_theme.guide_rgb)
#define AIM_UI_TEXT_PEN   (g_ui_theme.text_pen)
#define AIM_UI_ACCENT_TXT (g_ui_theme.accent_text_pen)
#define AIM_UI_MUTED_PEN  (g_ui_theme.muted_text_pen)

#define AIM_RULER_SZ      18
#define AIM_STATUS_BAR_H  18

/* Context-sensitive tool option groups for the modal Tool Options panel */
typedef enum AmigaOptGroup {
    AOG_NONE = -1,
    AOG_PAINT = 0,   /* Brush, Eraser, Clone, Heal, Smudge, Line */
    AOG_TONE,        /* Dodge, Burn, Sponge: Range/Mode, Size, Hardness, Exposure */
    AOG_GRADIENT,    /* Gradient: Type, Mode, Preview, Reverse, Dither, Edit Stops */
    AOG_TOLERANCE,   /* Fill, Magic Wand: Tolerance, Sample Merged */
    AOG_SHAPE,       /* Rect, Ellipse: Filled, Border Width */
    AOG_TEXT,        /* Text: String, Font, Size, Align, Update/Raster */
    AOG_POLY_SEL,    /* Polygon Selection: Point count, Close, Clear */
    AOG_PEN,         /* Bezier Pen: Node count, Closed, Stroke, To Sel, Clear */
    AOG_CROP,        /* Crop: Canvas/Layer toggle, Delete Cropped, Crop/Cancel */
    AOG_MEASURE      /* Measure / Ruler: Distance, dX/dY, Angle, Clear */
} AmigaOptGroup;

/* Gadget IDs across our floating Photoshop-style panels */
enum {
    /* Context-sensitive Tool Options gadgets */
    GID_OPT_SIZE = 120,
    GID_OPT_HARD,
    GID_OPT_OPAC,
    GID_OPT_STRENGTH,
    GID_OPT_GRAD_REV,
    GID_OPT_GRAD_DITH,
    GID_OPT_TOL,
    GID_OPT_MERGED,
    GID_OPT_FILLED,
    GID_OPT_BORDER,
    GID_OPT_TEXT_STR,
    GID_OPT_FONT_NAME,
    GID_OPT_FONT_SIZE,

    /* Layers panel gadgets */
    GID_LAYER_NAME = 200,
    GID_LAYER_OPAC,
    GID_LAYER_VIS,
    GID_LAYER_LOCK,
    GID_LAYER_ALOCK,
    GID_LAYER_NEW,
    GID_LAYER_DUP,
    GID_LAYER_DEL,
    GID_LAYER_UP,
    GID_LAYER_DOWN,
    GID_LAYER_MERGE,
    GID_LAYER_MASK_ADD,
    GID_LAYER_MASK_EDIT,
    GID_LAYER_MASK_APPLY,

    /* Canvas border scrollbar prop gadgets */
    GID_CANVAS_HSCROLL = 300,
    GID_CANVAS_VSCROLL
};

/* Menu item user-data action IDs */
enum {
    MID_NEW_CUSTOM = 1,
    MID_NEW_WIN,
    MID_NEW_640,
    MID_NEW_320,
    MID_OPEN,
    MID_OPEN_WIN,
    MID_RECENT_0,
    MID_RECENT_1,
    MID_RECENT_2,
    MID_RECENT_3,
    MID_RECENT_4,
    MID_RECENT_5,
    MID_CLOSE_DOC,
    MID_IMPORT_LAYER,
    MID_IMPORT_SPRITESHEET,
    MID_SAVE_AIM,
    MID_EXPORT_PNG,
    MID_EXPORT_JPEG,
    MID_EXPORT_TIFF,
    MID_EXPORT_GIF,
    MID_EXPORT_GIF_ANIM,
    MID_EXPORT_IFF_ANIM5,
    MID_EXPORT_SPRITESHEET,
    MID_EXPORT_ILBM_IDX,
    MID_EXPORT_PSD,
    MID_EXPORT_INFO,
    MID_EXPORT_TGA,
    MID_EXPORT_BMP,
    MID_EXPORT_ILBM,
    MID_EXPORT_HAM8,
    MID_EXPORT_HAM6,
    MID_EXPORT_EHB,
    MID_PALETTE_EDITOR,
    MID_SAVE_PREFS,
    MID_ABOUT,
    MID_QUIT,

    MID_UNDO,
    MID_REDO,
    MID_CUT,
    MID_COPY,
    MID_COPY_MERGED,
    MID_PASTE,
    MID_PASTE_SYSCLIP,
    MID_SELECT_ALL,
    MID_CLEAR_SEL,
    MID_INVERT_SEL,
    MID_FEATHER_SEL,
    MID_SEL_GROW,
    MID_SEL_SHRINK,
    MID_SEL_BORDER,
    MID_SEL_SMOOTH,
    MID_SEL_FROM_ALPHA,
    MID_QUICK_MASK,
    MID_STROKE_SEL,
    MID_FILL_FG,
    MID_CLEAR_LAYER,
    MID_BRUSH_PIXEL_PERFECT,
    MID_BRUSH_DITHER,

    MID_LAYER_NEW,
    MID_LAYER_DUP,
    MID_LAYER_DEL,
    MID_LAYER_UP,
    MID_LAYER_DOWN,
    MID_LAYER_MERGE,
    MID_LAYER_FLATTEN,
    MID_LAYER_NEW_GROUP,
    MID_LAYER_GROUP_TOGGLE,
    MID_LAYER_CLIP_TOGGLE,
    MID_ADJ_BC,
    MID_ADJ_HSL,
    MID_ADJ_LEVELS,
    MID_ADJ_INVERT,
    MID_ADJ_EDIT,
    MID_MASK_REVEAL,
    MID_MASK_FROM_SEL,
    MID_MASK_TOGGLE,
    MID_MASK_EDIT,
    MID_MASK_INVERT,
    MID_MASK_APPLY,
    MID_MASK_DELETE,
    MID_LAYER_CROP_IMG,
    MID_LAYER_CROP_SEL,
    MID_LAYER_SEND_DOC,
    MID_LAYER_RASTERIZE_TEXT,
    MID_LAYER_STYLE,
    MID_FLIPBOOK_PREVIEW,

    MID_XFM_FLIP_H,
    MID_XFM_FLIP_V,
    MID_XFM_ROT_DLG,
    MID_XFM_ROT_90_CW,
    MID_XFM_ROT_90_CCW,
    MID_XFM_ROT_180,
    MID_XFM_SCALE_LAYER_DLG,
    MID_XFM_SCALE_LAYER_DOWN,
    MID_XFM_SCALE_LAYER_UP,
    MID_XFM_FREE_TRANSFORM,
    MID_XFM_RESIZE_IMG_DLG,
    MID_XFM_CANVAS_SIZE,
    MID_XFM_TRIM_TRANS,
    MID_XFM_CANVAS_EXPAND,
    MID_XFM_CROP_SEL,

    MID_FLT_BLUR_DLG,
    MID_FLT_LENS_BLUR,
    MID_FLT_SELECTIVE_BLUR,
    MID_FLT_MEDIAN,
    MID_FLT_BC_DLG,
    MID_FLT_HSL_DLG,
    MID_FLT_LEVELS_DLG,
    MID_FLT_CURVES_DLG,
    MID_FLT_COLOR_BAL_DLG,
    MID_FLT_CH_MIXER_DLG,
    MID_FLT_GRAD_MAP_DLG,
    MID_FLT_THRESHOLD_DLG,
    MID_FLT_POSTERIZE_DLG,
    MID_FLT_AUTO_LEVELS,
    MID_FLT_AUTO_CONTRAST,
    MID_FLT_AUTO_WB,
    MID_FLT_COLOR_TO_ALPHA,
    MID_FLT_SHARPEN,
    MID_FLT_UNSHARP,
    MID_FLT_MOTION_BLUR,
    MID_FLT_RADIAL_BLUR,
    MID_FLT_TWIRL,
    MID_FLT_WAVE,
    MID_FLT_PINCH,
    MID_FLT_RIPPLE,
    MID_FLT_SHEAR,
    MID_FLT_PIXELATE,
    MID_FLT_VIGNETTE,
    MID_FLT_CHROMATIC,
    MID_FLT_HALFTONE,
    MID_FLT_OIL_PAINT,
    MID_FLT_TILE_OFFSET,
    MID_FLT_CLOUDS,
    MID_FLT_NOISE,
    MID_FLT_LENS_FLARE,
    MID_FLT_DROP_SHADOW,
    MID_FLT_BEVEL,
    MID_FLT_EDGE,
    MID_FLT_EMBOSS,
    MID_FLT_GRAYSCALE,
    MID_FLT_INVERT,

    MID_ZOOM_IN,
    MID_ZOOM_OUT,
    MID_ZOOM_RESET,
    MID_ZOOM_FIT,
    MID_TOGGLE_CHECKER,
    MID_TOGGLE_RULERS,
    MID_TOGGLE_GUIDES,
    MID_TOGGLE_SNAP,
    MID_CLEAR_GUIDES,
    MID_TOGGLE_PIXEL_GRID,
    MID_TOGGLE_TILE_GRID,
    MID_TILE_GRID_8,
    MID_TILE_GRID_16,
    MID_TILE_GRID_32,
    MID_TILE_GRID_64,
    MID_TILE_GRID_CUSTOM,
    MID_PROOF_OFF,
    MID_PROOF_AGA256,
    MID_PROOF_OCS32,
    MID_PROOF_HAM8,
    MID_PROOF_HAM6,
    MID_PROOF_EHB,
    MID_TOGGLE_STATUS_BAR,
    MID_TOGGLE_NAVIGATOR,
    MID_TOGGLE_HISTORY,
    MID_THEME_DARK,
    MID_THEME_WORKBENCH,
    MID_THEME_MIDNIGHT,
    MID_SYM_NONE,
    MID_SYM_HORIZ,
    MID_SYM_VERT,
    MID_SYM_QUAD,
    MID_SYM_RAD6,
    MID_SYM_RAD8,

    MID_ENG_AUTO,
    MID_ENG_INT,
    MID_ENG_FPU,
    MID_ENG_NATIVE_RTG,
    MID_ENG_LIVE_PREVIEW,
    MID_ENG_TABLET,
    MID_ENG_UNDO_BUDGET,
    MID_ENG_UNDO_SWAP,
    MID_ENG_BENCH,
    MID_ENG_INFO,

    MID_AREXX_RUN,
    MID_AREXX_RECORD,
    MID_AREXX_BATCH_PROC,
    MID_AREXX_RESCAN,
    MID_AREXX_SCRIPT_BASE = 1000,
    MID_AREXX_SCRIPT_MAX  = 1024,

    MID_WIN_NEXT = 1040,
    MID_WIN_PREV,
    MID_WIN_TILE,
    MID_WIN_TILE_H,
    MID_WIN_TILE_V,
    MID_WIN_CASCADE,
    MID_WIN_DOC_BASE = 1100,
    MID_WIN_DOC_MAX  = 1108
};

/* AmigaOS locale.library Catalog String IDs (matching docs/AIM.cd) */
enum {
    MSG_MENU_PROJECT    = 0,
    MSG_MENU_EDIT       = 1,
    MSG_MENU_LAYER      = 2,
    MSG_MENU_TRANSFORM  = 3,
    MSG_MENU_FILTER     = 4,
    MSG_MENU_VIEW       = 5,
    MSG_MENU_AREXX      = 6,
    MSG_MENU_ENGINE     = 7,
    MSG_MENU_WINDOW     = 8,
    MSG_WIN_TOOLS       = 100,
    MSG_WIN_LAYERS      = 101,
    MSG_WIN_COLOR       = 102,
    MSG_UNSAVED_TITLE   = 200,
    MSG_UNSAVED_BODY    = 201,
    MSG_UNSAVED_GADGETS = 202,
    MSG_EXPORT_TITLE    = 210,
    MSG_PALETTE_TITLE   = 211,
    MSG_AREXX_RUN       = 220
};

typedef struct AmigaDocSlot {
    BOOL used;
    UWORD pad_align;
    AimDocument *doc;
    struct Window *win;
    struct AppWindow *app_win;
    struct Gadget gad_hscroll;
    struct Gadget gad_vscroll;
    struct PropInfo prop_hscroll;
    struct PropInfo prop_vscroll;
    struct Image img_hscroll;
    struct Image img_vscroll;
    int32_t zoom_pct;
    int32_t pan_x;
    int32_t pan_y;
    char title[128];
} AmigaDocSlot;

typedef enum AmigaRtgBlitMode {
    RTG_BLIT_FALLBACK = 0,     /* Standard WritePixelArray(..., RECTFMT_RGBA) */
    RTG_BLIT_WPA_NATIVE,       /* Zero-conversion WritePixelArray (RGBA/ARGB/RGB) */
    RTG_BLIT_LOCKBM_NATIVE     /* Pre-packed native buffer -> VRAM strip + BltBitMapRastPort */
} AmigaRtgBlitMode;

typedef struct AmigaApp {
    struct Screen *screen;
    BOOL own_screen;
    BOOL tablet_hw_enabled;
    BOOL debug_trace;
    APTR visual_info;
    struct TextAttr font_attr;
    struct MsgPort *shared_port;   /* GadTools panels (Tools, Layers, Color) */
    struct MsgPort *canvas_port;   /* Raw Intuition MDI canvas windows (safe for ExtIntuiMessage) */

    /* Detected RTG screen format & reusable VRAM transfer strip (Module 8.1) */
    ULONG rtg_pixfmt;
    ULONG rtg_bppix;
    ULONG rtg_depth;
    BOOL rtg_is_cgx;
    BOOL rtg_linear;
    AimNativePixFmt rtg_native_fmt;
    AmigaRtgBlitMode rtg_blit_mode;
    struct BitMap *rtg_strip_bm;
    int32_t rtg_strip_w;
    int32_t rtg_strip_h;
    BOOL rtg_strip_failed;
    uint8_t *native_scanline_buf;
    int32_t native_scanline_cap;

    /* Workbench AppWindow drag-and-drop & ARexx port (AIM.1) */
    struct MsgPort *app_port;
    struct AppWindow *app_win;
    struct MsgPort *rexx_port;
    char rexx_port_name[16];
    AimScriptCtx script_ctx;
    AimMacroRecorder macro_rec;

    /* Multi-Document MDI slots (active slot mirrored into win_canvas & editor.doc) */
    AmigaDocSlot docs[AIM_MAX_DOCS];
    int32_t active_doc_slot;

    /* Workspace windows */
    struct Window *win_canvas;
    struct Window *win_tools;
    struct Window *win_layers;
    struct Window *win_color;
    struct Window *win_nav;
    struct Window *win_history;

    /* Navigator, History & Guide Dragging state (Module 7) */
    BOOL nav_dragging;
    int32_t history_scroll;
    BOOL guide_dragging;
    int32_t guide_drag_idx;
    BOOL guide_drag_vert;
    int32_t guide_drag_pos;

    BOOL space_held;
    BOOL panning;
    int32_t pan_start_mx, pan_start_my;
    int32_t pan_orig_x, pan_orig_y;
    BOOL move_used_draft;
    AimRect move_draft_dirty;

    /* Tools window: custom 4x4 RTG icons + unified dark modal Tool Options */
    struct Gadget *glist_tools;
    AmigaOptGroup active_opt_group;
    int32_t hovered_tool;
    int32_t tools_drag_slider; /* 0=none, 1..5=slider index */
    struct Gadget *gad_opt_text_str;
    BOOL text_place_new;       /* TRUE = next canvas click/drag creates a new text layer */
    BOOL text_from_existing_layer; /* TRUE = editor text fields were synced from an existing text layer */
    BOOL text_edit_active;     /* TRUE = direct on-canvas caret typing is active */
    BOOL text_edit_undo_saved; /* TRUE = current typing session already pushed an Undo snapshot */
    int32_t text_caret_pos;    /* Byte offset into active text layer string */
    BOOL text_box_dragging;    /* TRUE = dragging new text box or resizing/moving handle */
    int32_t text_drag_mode;    /* -2=create box, 0..7=resize handle, 8=move box */
    AimRect text_drag_orig;
    AimRect text_drag_cur;
    int32_t text_drag_start_dx, text_drag_start_dy;

    /* Layers window: unified dark panel + custom visual thumbnail list + DnD reorder */
    struct Gadget *glist_layers;
    struct Gadget *gad_layer_name;
    BOOL layers_drag_opac;
    BOOL layers_drag_scroll;
    int32_t layer_scroll;
    int32_t layers_drag_from;   /* >=0 when dragging a layer row to reorder */
    int32_t layers_drag_to;
    BOOL layers_drag_moved;

    /* Animated marching ants phase (0..3) & tick divider + deferred thumbnails (8.4) */
    int32_t ants_phase;
    int32_t ants_tick;
    BOOL defer_layers_thumb;
    BOOL defer_nav_thumb;
    UBYTE defer_ticks;
    UBYTE defer_pad;

    /* Color wheel window state */
    AimPixel *wheel_buf;
    AimPixel *vbar_buf;
    int32_t wheel_cached_val;
    int32_t vbar_cached_h;
    int32_t vbar_cached_s;
    int32_t color_drag_part; /* 0=none, 1=wheel, 2=vbar */

    /* Pull-down menu strip */
    struct Menu *menu_strip;

    /* Shared core editor state & preferences */
    AimEditorState editor;
    AimPrefs prefs;
    AimExportOptions export_opts;

    /* Live Indexed / AGA / OCS / HAM / EHB Soft-Proofing (Module 3) */
    AimSoftProofCache soft_proof;
    AimPixel *proof_row_buf;
    int32_t proof_row_cap;

    /* Zoomed strip staging buffer & precomputed X lookup table */
    AimPixel *scanline_buf;
    int32_t scanline_cap;
    int32_t *zoom_x_lut;
    int32_t zoom_x_cap;

    /* Dynamic canvas window title & AmigaOS busy-pointer wait indicator */
    char canvas_title[128];
    int32_t busy_depth;
    char busy_msg[64];
    char busy_title[128];
    BOOL running;

    /* XOR / true-color live overlay state (brush circle, rubber-band, text cursor preview) */
    BOOL overlay_drawn;
    int32_t ov_cx, ov_cy, ov_rad;
    BOOL ov_has_rb;
    AimToolType ov_rb_tool;
    int32_t ov_x0, ov_y0, ov_x1, ov_y1;
    BOOL ov_has_clone;
    int32_t ov_clone_x, ov_clone_y;

    /* Cached live Text brush cursor preview */
    AimPixel *text_prev_pix;
    int32_t text_prev_w, text_prev_h;
    char text_prev_str[AIM_TEXT_MAX_LEN];
    char text_prev_font[48];
    int32_t text_prev_size;
    AimPixel text_prev_color;
    AimTextAlign text_prev_align;
    int32_t text_prev_leading;
    int32_t text_prev_tracking;
    uint8_t text_prev_style;
    uint8_t text_prev_outw;
    AimPixel text_prev_outcol;
    AimPixel *text_prev_comp;
    int32_t text_prev_comp_cap;
    BOOL ov_has_text;
    int32_t ov_text_wx0, ov_text_wy0, ov_text_wx1, ov_text_wy1;
} AmigaApp;

/* amiga_screen.c */
BOOL amiga_open_screen(AmigaApp *app, BOOL force_custom_screen);
void amiga_close_screen(AmigaApp *app);
void amiga_safe_close_window(struct Window *win);
const char *amiga_rtg_blit_mode_name(const AmigaApp *app);
void amiga_busy_begin(AmigaApp *app, struct Window *extra_win, const char *msg);
void amiga_busy_set_msg(AmigaApp *app, const char *msg);
void amiga_busy_end(AmigaApp *app, struct Window *extra_win);

/* amiga_dropdown.c */
void amiga_dropdown_draw(struct Window *win, int32_t x, int32_t y, int32_t w, int32_t h,
                         const char *label);
int32_t amiga_dropdown_popup(AmigaApp *app, struct Window *parent,
                             int32_t local_x, int32_t local_y, int32_t w,
                             const char **items, int32_t count, int32_t current);

/* amiga_colorwheel.c */
BOOL amiga_colorwheel_open(AmigaApp *app);
void amiga_colorwheel_close(AmigaApp *app);
void amiga_colorwheel_redraw(AmigaApp *app);
void amiga_colorwheel_handle_mouse(AmigaApp *app, ULONG cl, UWORD code, UWORD qual, WORD mx, WORD my);

/* amiga_canvas.c (Multi-Document MDI + Live Text Preview) */
BOOL amiga_canvas_open(AmigaApp *app);
void amiga_canvas_close(AmigaApp *app);
int32_t amiga_mdi_open_doc(AmigaApp *app, AimDocument *doc);
void amiga_mdi_activate_slot(AmigaApp *app, int32_t slot);
void amiga_mdi_close_slot(AmigaApp *app, int32_t slot);
int32_t amiga_mdi_find_window(AmigaApp *app, struct Window *win);
int32_t amiga_mdi_doc_count(AmigaApp *app);
void amiga_mdi_tile(AmigaApp *app, int32_t mode);
void amiga_mdi_cascade(AmigaApp *app);
void amiga_mdi_cycle(AmigaApp *app, int32_t dir);
BOOL amiga_mdi_transfer_layer(AmigaApp *app, int32_t src_slot, int32_t dst_slot,
                              int32_t drop_doc_x, int32_t drop_doc_y, BOOL use_drop_pos);
void amiga_canvas_redraw_slot(AmigaApp *app, int32_t slot);
void amiga_canvas_redraw_all(AmigaApp *app);
void amiga_canvas_flush_dirty(AmigaApp *app);
void amiga_canvas_flush_dirty_interactive(AmigaApp *app, BOOL allow_draft);
void amiga_canvas_refine_draft(AmigaApp *app);
void amiga_canvas_xor_text_box(AmigaApp *app);
void amiga_canvas_flush_text_edit(AmigaApp *app);
void amiga_defer_thumbs(AmigaApp *app, BOOL layers, BOOL nav);
void amiga_canvas_update_title(AmigaApp *app);
void amiga_canvas_update_overlay(AmigaApp *app);
void amiga_canvas_step_ants(AmigaApp *app);
void amiga_canvas_win_to_doc(const AmigaApp *app, WORD mx, WORD my, int32_t *doc_x, int32_t *doc_y);
void amiga_canvas_doc_to_win(const AmigaApp *app, int32_t doc_x, int32_t doc_y, int32_t *wx, int32_t *wy);
void amiga_canvas_viewport_rect(const AmigaApp *app, struct Window *win,
                                int32_t *out_ox, int32_t *out_oy,
                                int32_t *out_w, int32_t *out_h);
void amiga_canvas_draw_status_bar(AmigaApp *app);
void amiga_canvas_draw_rulers(AmigaApp *app);
void amiga_canvas_zoom_fit(AmigaApp *app);
void amiga_canvas_xor_pivot(AmigaApp *app, int32_t doc_x, int32_t doc_y);
void amiga_canvas_xor_quad(AmigaApp *app, const AimPoint corners[4], int32_t active_handle);
void amiga_canvas_sync_scrollbars(AmigaApp *app);
void amiga_canvas_handle_scrollbar(AmigaApp *app, UWORD gid);
void amiga_canvas_set_pan(AmigaApp *app, int32_t new_pan_x, int32_t new_pan_y);
void amiga_canvas_set_softproof(AmigaApp *app, AimSoftProofMode mode);
void amiga_canvas_refresh_softproof(AmigaApp *app);

/* amiga_arexx.c */
BOOL amiga_arexx_open(AmigaApp *app);
void amiga_arexx_close(AmigaApp *app);
void amiga_arexx_handle(AmigaApp *app);

/* amiga_panels.c */
BOOL amiga_panels_open(AmigaApp *app);
void amiga_panels_close(AmigaApp *app);
void amiga_panels_sync_layers(AmigaApp *app);
void amiga_panels_sync_tools(AmigaApp *app);
void amiga_panels_draw_tools(AmigaApp *app);
void amiga_panels_draw_layers(AmigaApp *app);
void amiga_panels_refresh_active_thumb(AmigaApp *app);
void amiga_panels_handle_gadget(AmigaApp *app, struct Gadget *gad, UWORD code);
void amiga_panels_commit_strings(AmigaApp *app);
void amiga_panels_live_update_text(AmigaApp *app);
void amiga_panels_sync_text_from_layer(AmigaApp *app, BOOL focus_gadget);
void amiga_panels_reset_new_text_defaults(AmigaApp *app);
void amiga_panels_handle_tools_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my);
void amiga_panels_handle_layers_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my);
void amiga_panels_scroll_layers(AmigaApp *app, int32_t delta);

/* amiga_menus.c */
BOOL amiga_menus_create(AmigaApp *app);
void amiga_menus_destroy(AmigaApp *app);
void amiga_menus_attach_all(AmigaApp *app);
void amiga_menus_detach_all(AmigaApp *app);
void amiga_menus_rebuild_recent(AmigaApp *app);
void amiga_record_recent_file(AmigaApp *app, const char *path);
BOOL amiga_confirm_close_doc(AmigaApp *app, int32_t slot_idx);
BOOL amiga_confirm_quit_all(AmigaApp *app);
void amiga_menus_handle(AmigaApp *app, UWORD menu_number);
void amiga_show_message(AmigaApp *app, const char *title, const char *body);
BOOL amiga_asl_request_file(AmigaApp *app, const char *title, BOOL save_mode,
                            const char *def_file, char *out_path, size_t out_sz);
BOOL amiga_asl_request_drawer(AmigaApp *app, const char *title,
                              const char *def_drawer, char *out_path, size_t out_sz);
BOOL amiga_asl_request_font(AmigaApp *app, char *font_name, size_t name_sz,
                            int32_t *font_size);

/* amiga_clipboard.c */
BOOL amiga_clipboard_write_ilbm(const AimPixel *pixels, int32_t w, int32_t h);
AimPixel *amiga_clipboard_read_ilbm(int32_t *out_w, int32_t *out_h);

/* amiga_locale.c */
void amiga_locale_open(void);
void amiga_locale_close(void);
const char *amiga_loc_str(ULONG id, const char *fallback);

/* amiga_studio.c (UI Themes, Navigator Minimap & Visual Undo History) */
void amiga_theme_apply(AmigaApp *app, AimThemeId theme);
BOOL amiga_navigator_open(AmigaApp *app);
void amiga_navigator_close(AmigaApp *app);
void amiga_navigator_toggle(AmigaApp *app);
void amiga_navigator_redraw(AmigaApp *app);
void amiga_navigator_redraw_viewport(AmigaApp *app);
void amiga_navigator_handle_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my);
BOOL amiga_history_open(AmigaApp *app);
void amiga_history_close(AmigaApp *app);
void amiga_history_toggle(AmigaApp *app);
void amiga_history_redraw(AmigaApp *app);
void amiga_history_handle_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my);
void amiga_history_scroll(AmigaApp *app, int32_t delta);

/* amiga_dialogs.c */
void amiga_dialog_new_doc(AmigaApp *app);
void amiga_dialog_gaussian_blur(AmigaApp *app);
void amiga_dialog_brightness_contrast(AmigaApp *app);
void amiga_dialog_hsl(AmigaApp *app);
void amiga_dialog_levels(AmigaApp *app);
void amiga_dialog_sharpen(AmigaApp *app);
void amiga_dialog_unsharp_mask(AmigaApp *app);
void amiga_dialog_motion_blur(AmigaApp *app);
void amiga_dialog_radial_blur(AmigaApp *app);
void amiga_dialog_twirl(AmigaApp *app);
void amiga_dialog_wave(AmigaApp *app);
void amiga_dialog_rotate_layer(AmigaApp *app);
void amiga_dialog_scale_layer(AmigaApp *app);
void amiga_dialog_resize_image(AmigaApp *app);
void amiga_dialog_color_to_alpha(AmigaApp *app);
void amiga_dialog_add_noise(AmigaApp *app);
void amiga_dialog_lens_flare(AmigaApp *app);
void amiga_dialog_drop_shadow(AmigaApp *app);
void amiga_dialog_bevel_chamfer(AmigaApp *app);
void amiga_dialog_pinch(AmigaApp *app);
void amiga_dialog_ripple(AmigaApp *app);
void amiga_dialog_shear(AmigaApp *app);
void amiga_dialog_pixelate(AmigaApp *app);
void amiga_dialog_brush_dynamics(AmigaApp *app);
BOOL amiga_dialog_abr_picker(AmigaApp *app, const char *path);
void amiga_dialog_gradient_editor(AmigaApp *app);
void amiga_dialog_curves(AmigaApp *app);
void amiga_dialog_color_balance(AmigaApp *app);
void amiga_dialog_threshold(AmigaApp *app);
void amiga_dialog_posterize(AmigaApp *app);
void amiga_dialog_channel_mixer(AmigaApp *app);
void amiga_dialog_gradient_map(AmigaApp *app);
void amiga_dialog_edit_adjustment(AmigaApp *app);
void amiga_dialog_lens_blur(AmigaApp *app);
void amiga_dialog_selective_blur(AmigaApp *app);
void amiga_dialog_median_denoise(AmigaApp *app);
void amiga_dialog_vignette(AmigaApp *app);
void amiga_dialog_chromatic_aberration(AmigaApp *app);
void amiga_dialog_halftone(AmigaApp *app);
void amiga_dialog_oil_paint(AmigaApp *app);
void amiga_dialog_tile_offset(AmigaApp *app);
void amiga_dialog_clouds(AmigaApp *app);
void amiga_dialog_free_transform(AmigaApp *app);
void amiga_dialog_export_options(AmigaApp *app, AimFileFormat fmt);
BOOL amiga_dialog_configure_export_options(AmigaApp *app, AimFileFormat fmt);
void amiga_dialog_batch_process(AmigaApp *app);
void amiga_dialog_tile_grid(AmigaApp *app);
void amiga_dialog_import_spritesheet(AmigaApp *app);
void amiga_dialog_export_spritesheet(AmigaApp *app);
void amiga_dialog_flipbook(AmigaApp *app);
void amiga_dialog_layer_style(AmigaApp *app);
void amiga_dialog_stroke_selection(AmigaApp *app);
void amiga_dialog_canvas_size(AmigaApp *app);
void amiga_dialog_export_icon(AmigaApp *app);
BOOL amiga_dialog_palette_editor(AmigaApp *app);

/* amiga_text.c */
BOOL amiga_request_text_settings(AmigaApp *app);
void amiga_dialog_edit_text(AmigaApp *app);
void amiga_text_stop_editing(AmigaApp *app);
BOOL amiga_text_handle_rawkey(AmigaApp *app, UWORD code, UWORD qual);

/* main_amiga.c */
void amiga_save_prefs(AmigaApp *app);

#endif /* AMIGA_APP_H */
