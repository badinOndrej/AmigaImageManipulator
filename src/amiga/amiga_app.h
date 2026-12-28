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

#define AIM_SCREEN_TAG(app) ((app)->own_screen ? WA_CustomScreen : WA_PubScreen)

/* Unified Dark Studio RTG Theme Palette (0xAARRGGBB for CyberGraphX) */
#define AIM_UI_BG         0xFF343844UL  /* Panel background */
#define AIM_UI_WELL       0xFF242731UL  /* Recessed wells, slider tracks, canvas margin */
#define AIM_UI_CTRL       0xFF444958UL  /* Buttons, dropdowns, checkboxes, badges */
#define AIM_UI_CTRL_HI    0xFF7E869AUL  /* 3D top/left highlight bevel */
#define AIM_UI_CTRL_LO    0xFF1D2029UL  /* 3D bottom/right shadow bevel */
#define AIM_UI_ACCENT     0xFF4A76CAUL  /* Active tool, selected layer, slider fill */
#define AIM_UI_ACCENT_HI  0xFF7CA4F0UL  /* Accent top highlight */
#define AIM_UI_ROW_ALT    0xFF2C303CUL  /* Alternating list row */
#define AIM_UI_ROW_EVEN   0xFF323644UL  /* Even list row */
#define AIM_UI_GREEN      0xFF56C278UL  /* Visibility eye active badge */

/* Context-sensitive tool option groups for the modal Tool Options panel */
typedef enum AmigaOptGroup {
    AOG_NONE = -1,
    AOG_PAINT = 0,   /* Brush, Eraser, Clone, Smudge, Line */
    AOG_GRADIENT,    /* Gradient: Type dropdown, Mode dropdown, Reverse, Dither */
    AOG_TOLERANCE,   /* Fill, Magic Wand: Tolerance, Sample Merged */
    AOG_SHAPE,       /* Rect, Ellipse: Filled, Border Width */
    AOG_TEXT         /* Text: String, Font, Size */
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
    MID_NEW_640,
    MID_NEW_320,
    MID_OPEN,
    MID_IMPORT_LAYER,
    MID_SAVE_AIM,
    MID_EXPORT_PNG,
    MID_EXPORT_JPEG,
    MID_EXPORT_TGA,
    MID_EXPORT_BMP,
    MID_EXPORT_ILBM,
    MID_SAVE_PREFS,
    MID_ABOUT,
    MID_QUIT,

    MID_UNDO,
    MID_REDO,
    MID_CUT,
    MID_COPY,
    MID_COPY_MERGED,
    MID_PASTE,
    MID_SELECT_ALL,
    MID_CLEAR_SEL,
    MID_INVERT_SEL,
    MID_FEATHER_SEL,
    MID_FILL_FG,
    MID_CLEAR_LAYER,

    MID_LAYER_NEW,
    MID_LAYER_DUP,
    MID_LAYER_DEL,
    MID_LAYER_UP,
    MID_LAYER_DOWN,
    MID_LAYER_MERGE,
    MID_LAYER_FLATTEN,
    MID_MASK_REVEAL,
    MID_MASK_FROM_SEL,
    MID_MASK_TOGGLE,
    MID_MASK_EDIT,
    MID_MASK_INVERT,
    MID_MASK_APPLY,
    MID_MASK_DELETE,

    MID_XFM_FLIP_H,
    MID_XFM_FLIP_V,
    MID_XFM_ROT_DLG,
    MID_XFM_ROT_90_CW,
    MID_XFM_ROT_90_CCW,
    MID_XFM_ROT_180,
    MID_XFM_SCALE_LAYER_DLG,
    MID_XFM_SCALE_LAYER_DOWN,
    MID_XFM_SCALE_LAYER_UP,
    MID_XFM_RESIZE_IMG_DLG,
    MID_XFM_CANVAS_EXPAND,

    MID_FLT_BLUR_DLG,
    MID_FLT_BC_DLG,
    MID_FLT_HSL_DLG,
    MID_FLT_LEVELS_DLG,
    MID_FLT_SHARPEN,
    MID_FLT_UNSHARP,
    MID_FLT_MOTION_BLUR,
    MID_FLT_RADIAL_BLUR,
    MID_FLT_TWIRL,
    MID_FLT_WAVE,
    MID_FLT_EDGE,
    MID_FLT_EMBOSS,
    MID_FLT_GRAYSCALE,
    MID_FLT_INVERT,

    MID_ZOOM_IN,
    MID_ZOOM_OUT,
    MID_ZOOM_RESET,
    MID_TOGGLE_CHECKER,

    MID_ENG_AUTO,
    MID_ENG_INT,
    MID_ENG_FPU,
    MID_ENG_BENCH,
    MID_ENG_INFO
};

typedef struct AmigaApp {
    struct Screen *screen;
    BOOL own_screen;
    APTR visual_info;
    struct TextAttr font_attr;
    struct MsgPort *shared_port;

    /* Workbench AppWindow drag-and-drop */
    struct MsgPort *app_port;
    struct AppWindow *app_win;

    /* Workspace windows */
    struct Window *win_canvas;
    struct Window *win_tools;
    struct Window *win_layers;
    struct Window *win_color;

    /* Canvas border scrollbars */
    struct Gadget gad_hscroll;
    struct Gadget gad_vscroll;
    struct PropInfo prop_hscroll;
    struct PropInfo prop_vscroll;
    struct Image img_hscroll;
    struct Image img_vscroll;
    BOOL space_held;
    BOOL panning;
    int32_t pan_start_mx, pan_start_my;
    int32_t pan_orig_x, pan_orig_y;

    /* Tools window: custom 4x4 RTG icons + unified dark modal Tool Options */
    struct Gadget *glist_tools;
    AmigaOptGroup active_opt_group;
    int32_t hovered_tool;
    int32_t tools_drag_slider; /* 0=none, 1..3=slider index */
    struct Gadget *gad_opt_text_str;

    /* Layers window: unified dark panel + custom visual thumbnail list */
    struct Gadget *glist_layers;
    struct Gadget *gad_layer_name;
    BOOL layers_drag_opac;
    BOOL layers_drag_scroll;
    int32_t layer_scroll;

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

    /* Zoomed strip staging buffer & precomputed X lookup table */
    AimPixel *scanline_buf;
    int32_t scanline_cap;
    int32_t *zoom_x_lut;
    int32_t zoom_x_cap;

    /* Dynamic canvas window title */
    char canvas_title[128];
    BOOL running;

    /* XOR live overlay state (brush circle + rubber-band preview) */
    BOOL overlay_drawn;
    int32_t ov_cx, ov_cy, ov_rad;
    BOOL ov_has_rb;
    AimToolType ov_rb_tool;
    int32_t ov_x0, ov_y0, ov_x1, ov_y1;
    BOOL ov_has_clone;
    int32_t ov_clone_x, ov_clone_y;
} AmigaApp;

/* amiga_screen.c */
BOOL amiga_open_screen(AmigaApp *app, BOOL force_custom_screen);
void amiga_close_screen(AmigaApp *app);
void amiga_safe_close_window(struct Window *win);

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

/* amiga_canvas.c */
BOOL amiga_canvas_open(AmigaApp *app);
void amiga_canvas_close(AmigaApp *app);
void amiga_canvas_redraw_all(AmigaApp *app);
void amiga_canvas_flush_dirty(AmigaApp *app);
void amiga_canvas_update_title(AmigaApp *app);
void amiga_canvas_update_overlay(AmigaApp *app);
void amiga_canvas_sync_scrollbars(AmigaApp *app);
void amiga_canvas_handle_scrollbar(AmigaApp *app, UWORD gid);

/* amiga_panels.c */
BOOL amiga_panels_open(AmigaApp *app);
void amiga_panels_close(AmigaApp *app);
void amiga_panels_sync_layers(AmigaApp *app);
void amiga_panels_sync_tools(AmigaApp *app);
void amiga_panels_draw_tools(AmigaApp *app);
void amiga_panels_draw_layers(AmigaApp *app);
void amiga_panels_handle_gadget(AmigaApp *app, struct Gadget *gad, UWORD code);
void amiga_panels_commit_strings(AmigaApp *app);
void amiga_panels_handle_tools_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my);
void amiga_panels_handle_layers_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my);
void amiga_panels_scroll_layers(AmigaApp *app, int32_t delta);

/* amiga_menus.c */
BOOL amiga_menus_create(AmigaApp *app);
void amiga_menus_destroy(AmigaApp *app);
void amiga_menus_attach_all(AmigaApp *app);
void amiga_menus_detach_all(AmigaApp *app);
void amiga_menus_handle(AmigaApp *app, UWORD menu_number);
void amiga_show_message(AmigaApp *app, const char *title, const char *body);
BOOL amiga_asl_request_file(AmigaApp *app, const char *title, BOOL save_mode,
                            const char *def_file, char *out_path, size_t out_sz);
BOOL amiga_asl_request_font(AmigaApp *app, char *font_name, size_t name_sz,
                            int32_t *font_size);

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

/* amiga_text.c */
BOOL amiga_request_text_settings(AmigaApp *app);

/* main_amiga.c */
void amiga_save_prefs(AmigaApp *app);

#endif /* AMIGA_APP_H */
