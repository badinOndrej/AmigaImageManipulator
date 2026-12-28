/*
 * amiga_panels.c — Unified Dark Studio Floating Panels:
 *   - Tools & Options (4x4 RTG Icon Palette + Context-Sensitive Dark RTG Options
 *     + native AmigaOS ASL Font Selector for the Text tool)
 *   - Layers & Masks (Custom Blend Dropdown + Dark Opacity Slider & Checkboxes
 *     + Visual RTG Layer Thumbnails + Dark Action Buttons)
 */

#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase       *GfxBase;
extern struct Library       *GadToolsBase;
extern struct Library       *CyberGfxBase;

/* Panel layout geometry */
#define ICON_SZ        28
#define ICON_GAP       6
#define ICON_COLS      4
#define ICON_ROWS      5
#define LAYER_ROW_H    26
#define LAYER_VIS_ROWS 6
#define THUMB_W        28
#define THUMB_H        20

/* Static pixel staging buffers (kept off the 4KB AmigaOS stack!) */
static AimPixel g_icon_buf[ICON_SZ * ICON_SZ];
static AimPixel g_thumb_buf[THUMB_W * THUMB_H];

/* ==================== Unified Dark Studio RTG Primitives ==================== */

static void ui_draw_label(struct RastPort *rp, int32_t x, int32_t y, const char *txt) {
    if (!txt || !txt[0]) return;
    SetAPen(rp, 2);
    SetDrMd(rp, JAM1);
    Move(rp, (WORD)x, (WORD)y);
    Text(rp, (STRPTR)txt, (ULONG)strlen(txt));
}

static void ui_draw_divider(struct RastPort *rp, int32_t x, int32_t y, int32_t w) {
    FillPixelArray(rp, (UWORD)x, (UWORD)y,       (UWORD)w, 1, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)x, (UWORD)(y + 1), (UWORD)w, 1, AIM_UI_CTRL_HI);
}

static void ui_draw_button(struct RastPort *rp, int32_t x, int32_t y, int32_t w, int32_t h,
                           const char *label, BOOL active) {
    ULONG face = active ? AIM_UI_ACCENT    : AIM_UI_CTRL;
    ULONG hi   = active ? AIM_UI_ACCENT_HI : AIM_UI_CTRL_HI;
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h, face);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, 1, hi);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, 1, (UWORD)h, hi);
    FillPixelArray(rp, (UWORD)x, (UWORD)(y + h - 1), (UWORD)w, 1, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)(x + w - 1), (UWORD)y, 1, (UWORD)h, AIM_UI_CTRL_LO);

    if (label && label[0]) {
        size_t len = strlen(label);
        int32_t max_chars = (w - 8) / 8;
        if (max_chars < 1) max_chars = 1;
        if ((int32_t)len > max_chars) len = (size_t)max_chars;
        int32_t tw = (int32_t)len * 8;
        int32_t tx = x + (w - tw) / 2;
        if (tx < x + 4) tx = x + 4;
        SetAPen(rp, 2);
        SetDrMd(rp, JAM1);
        Move(rp, (WORD)tx, (WORD)(y + (h / 2) + 3));
        Text(rp, (STRPTR)label, (ULONG)len);
    }
}

static void ui_draw_checkbox(struct RastPort *rp, int32_t x, int32_t y,
                             const char *label, BOOL checked) {
    /* Clear label region behind checkbox */
    const int32_t box = 14;
    FillPixelArray(rp, (UWORD)x, (UWORD)y, box, box, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)(x + 1), (UWORD)(y + 1), box - 2, box - 2,
                   checked ? AIM_UI_ACCENT : AIM_UI_WELL);
    FillPixelArray(rp, (UWORD)(x + 1), (UWORD)(y + box - 1), box - 1, 1, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)(x + box - 1), (UWORD)(y + 1), 1, box - 1, AIM_UI_CTRL_HI);

    if (checked) {
        /* Crisp white checkmark inside 14x14 box */
        FillPixelArray(rp, (UWORD)(x + 3), (UWORD)(y + 7), 2, 2, 0xFFFFFFFFUL);
        FillPixelArray(rp, (UWORD)(x + 5), (UWORD)(y + 9), 2, 2, 0xFFFFFFFFUL);
        FillPixelArray(rp, (UWORD)(x + 7), (UWORD)(y + 7), 2, 2, 0xFFFFFFFFUL);
        FillPixelArray(rp, (UWORD)(x + 9), (UWORD)(y + 5), 2, 2, 0xFFFFFFFFUL);
        FillPixelArray(rp, (UWORD)(x + 10),(UWORD)(y + 3), 2, 2, 0xFFFFFFFFUL);
    }

    if (label && label[0]) {
        ui_draw_label(rp, x + box + 6, y + 10, label);
    }
}

static void ui_draw_slider(struct RastPort *rp, int32_t x, int32_t y, int32_t w,
                           const char *label, int32_t val, int32_t min_v, int32_t max_v) {
    /* Clear slider + header strip */
    FillPixelArray(rp, (UWORD)x, (UWORD)(y - 11), (UWORD)w, 26, AIM_UI_BG);
    ui_draw_label(rp, x, y - 3, label);

    const int32_t trk_h = 12;
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, trk_h, AIM_UI_WELL);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, 1, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, 1, trk_h, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)x, (UWORD)(y + trk_h - 1), (UWORD)w, 1, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)(x + w - 1), (UWORD)y, 1, trk_h, AIM_UI_CTRL_HI);

    int32_t span = max_v - min_v;
    int32_t clamped = val < min_v ? min_v : (val > max_v ? max_v : val);
    int32_t inner = w - 4;
    int32_t fill_w = (span > 0) ? ((clamped - min_v) * inner) / span : 0;
    if (fill_w > 0) {
        FillPixelArray(rp, (UWORD)(x + 2), (UWORD)(y + 2), (UWORD)fill_w, trk_h - 4, AIM_UI_ACCENT);
    }
    int32_t kx = x + 2 + fill_w - 3;
    if (kx < x + 1) kx = x + 1;
    if (kx > x + w - 7) kx = x + w - 7;
    FillPixelArray(rp, (UWORD)kx,       (UWORD)(y + 1), 6, trk_h - 2, 0xFFE6EAF4UL);
    FillPixelArray(rp, (UWORD)(kx + 5), (UWORD)(y + 1), 1, trk_h - 2, AIM_UI_CTRL_LO);
}

static int32_t ui_slider_value_at(int32_t mx, int32_t x, int32_t w, int32_t min_v, int32_t max_v) {
    int32_t rel = mx - (x + 2);
    int32_t inner = w - 4;
    if (inner < 1) inner = 1;
    if (rel < 0) rel = 0;
    if (rel > inner) rel = inner;
    return min_v + (rel * (max_v - min_v) + inner / 2) / inner;
}

static const char *short_blend_tag(AimBlendMode m) {
    static const char *tags[AIM_BLEND_COUNT] = {
        "Nor", "Mul", "Scr", "Ovl", "Drk", "Lgt",
        "Add", "Sub", "Dif", "Sft", "Hrd", "Ddg"
    };
    if ((int)m < 0 || m >= AIM_BLEND_COUNT) return "Nor";
    return tags[m];
}

static AmigaOptGroup tool_opt_group(AimToolType t) {
    switch (t) {
    case AIM_TOOL_GRADIENT: return AOG_GRADIENT;
    case AIM_TOOL_FILL:
    case AIM_TOOL_WAND:     return AOG_TOLERANCE;
    case AIM_TOOL_RECT:
    case AIM_TOOL_ELLIPSE:  return AOG_SHAPE;
    case AIM_TOOL_TEXT:     return AOG_TEXT;
    case AIM_TOOL_POLY_SEL: return AOG_POLY_SEL;
    case AIM_TOOL_CROP:     return AOG_CROP;
    default:                return AOG_PAINT;
    }
}

static void format_font_button(const char *font_name, int32_t font_size, char *out, size_t out_sz) {
    char base[64];
    snprintf(base, sizeof(base), "%s", (font_name && font_name[0]) ? font_name : "topaz.font");
    char *dot = strstr(base, ".font");
    if (dot) *dot = '\0';
    snprintf(out, out_sz, "%.11s %ldpt", base, (long)font_size);
}

static void tools_grid_origin(AmigaApp *app, int32_t *gx, int32_t *gy, int32_t *opt_y) {
    int32_t bl = app->win_tools ? app->win_tools->BorderLeft : app->screen->WBorLeft;
    int32_t bt = app->win_tools ? app->win_tools->BorderTop  : (app->screen->WBorTop + app->screen->Font->ta_YSize + 4);
    *gx = bl + 12;
    *gy = bt + 6;
    *opt_y = *gy + ICON_ROWS * (ICON_SZ + ICON_GAP) + 26;
}

static void rebuild_tool_options_gadgets(AmigaApp *app) {
    if (!app->win_tools) return;
    AmigaOptGroup grp = tool_opt_group(app->editor.active_tool);

    if (app->glist_tools) {
        RemoveGList(app->win_tools, app->glist_tools, -1);
        FreeGadgets(app->glist_tools);
        app->glist_tools = NULL;
    }
    app->gad_opt_text_str = NULL;
    app->tools_drag_slider = 0;

    int32_t gx, gy, oy;
    tools_grid_origin(app, &gx, &gy, &oy);
    (void)gy;

    /* Only Text tool needs a native keyboard STRING_KIND gadget; all sliders,
     * checkboxes, dropdowns, and the ASL Font selector are custom dark RTG controls! */
    if (grp == AOG_TEXT) {
        struct Gadget *gad = CreateContext(&app->glist_tools);
        if (gad) {
            struct NewGadget ng;
            memset(&ng, 0, sizeof(ng));
            ng.ng_TextAttr   = &app->font_attr;
            ng.ng_VisualInfo = app->visual_info;
            ng.ng_Flags      = PLACETEXT_ABOVE;
            ng.ng_LeftEdge   = gx;
            ng.ng_TopEdge    = oy + 12;
            ng.ng_Width      = 152;
            ng.ng_Height     = 18;
            ng.ng_GadgetText = NULL; /* Drawn in crisp white Pen 2 on AIM_UI_BG */
            ng.ng_GadgetID   = GID_OPT_TEXT_STR;
            gad = CreateGadget(STRING_KIND, gad, &ng,
                GTST_String,   (ULONG)app->editor.text_string,
                GTST_MaxChars, sizeof(app->editor.text_string) - 1, TAG_DONE);
            app->gad_opt_text_str = gad;
            if (gad) {
                AddGList(app->win_tools, app->glist_tools, (UWORD)-1, -1, NULL);
            }
        }
    }

    app->active_opt_group = grp;
    amiga_panels_draw_tools(app);
}

static void draw_tool_options_area(AmigaApp *app) {
    struct Window *win = app->win_tools;
    if (!win) return;
    struct RastPort *rp = win->RPort;

    int32_t gx, gy, oy;
    tools_grid_origin(app, &gx, &gy, &oy);
    (void)gy;

    int32_t iw = win->Width - win->BorderLeft - win->BorderRight;
    int32_t ih = win->Height - win->BorderBottom - oy;
    if (iw > 0 && ih > 0) {
        FillPixelArray(rp, (UWORD)win->BorderLeft, (UWORD)oy,
                       (UWORD)iw, (UWORD)ih, AIM_UI_BG);
    }

    char lbl[48];
    if (app->active_opt_group == AOG_PAINT) {
        /* Brush Shape Dropdown + Load Tip button (.abr / PNG / TGA / IFF) */
        const char *tip_lbl = (app->editor.brush.shape == AIM_BRUSH_CUSTOM &&
                               app->editor.brush.custom_name[0])
                              ? app->editor.brush.custom_name
                              : aim_brush_shape_name(app->editor.brush.shape);
        amiga_dropdown_draw(win, gx, oy + 2, 108, 18, tip_lbl);
        ui_draw_button(rp, gx + 112, oy + 2, 40, 18, "Tip", FALSE);

        snprintf(lbl, sizeof(lbl), "Size: %ldpx", (long)app->editor.brush.diameter);
        ui_draw_slider(rp, gx, oy + 36, 152, lbl, app->editor.brush.diameter, 1, 96);

        int32_t hpct = ((int32_t)app->editor.brush.hardness * 100 + 127) / 255;
        snprintf(lbl, sizeof(lbl), "Hardness: %ld%%", (long)hpct);
        ui_draw_slider(rp, gx, oy + 66, 152, lbl, app->editor.brush.hardness, 0, 255);

        if (app->editor.active_tool == AIM_TOOL_SMUDGE) {
            int32_t spct = ((int32_t)app->editor.smudge_strength * 100 + 127) / 255;
            snprintf(lbl, sizeof(lbl), "Smudge: %ld%%", (long)spct);
            ui_draw_slider(rp, gx, oy + 96, 152, lbl, app->editor.smudge_strength, 10, 255);
        } else {
            int32_t opct = ((int32_t)app->editor.brush.opacity * 100 + 127) / 255;
            snprintf(lbl, sizeof(lbl), "Opacity: %ld%%", (long)opct);
            ui_draw_slider(rp, gx, oy + 96, 152, lbl, app->editor.brush.opacity, 1, 255);
        }

        /* Side-by-side Scatter % and Angle Jitter % sliders */
        snprintf(lbl, sizeof(lbl), "Scat:%ld%%", (long)app->editor.brush.scatter_pct);
        ui_draw_slider(rp, gx, oy + 126, 72, lbl, app->editor.brush.scatter_pct, 0, 100);
        snprintf(lbl, sizeof(lbl), "AngJ:%ld%%", (long)app->editor.brush.angle_jitter);
        ui_draw_slider(rp, gx + 80, oy + 126, 72, lbl, app->editor.brush.angle_jitter, 0, 100);
    } else if (app->active_opt_group == AOG_GRADIENT) {
        ui_draw_label(rp, gx, oy + 9, "Gradient Type");
        amiga_dropdown_draw(win, gx, oy + 12, 152, 20, aim_grad_type_name(app->editor.grad_type));

        ui_draw_label(rp, gx, oy + 43, "Color Mode");
        amiga_dropdown_draw(win, gx, oy + 46, 152, 20, aim_grad_mode_name(app->editor.grad_mode));

        ui_draw_checkbox(rp, gx, oy + 74, "Reverse", app->editor.grad_reverse);
        ui_draw_checkbox(rp, gx, oy + 94, "4x4 Dither", app->editor.grad_dither);
    } else if (app->active_opt_group == AOG_TOLERANCE) {
        uint8_t cur_tol = (app->editor.active_tool == AIM_TOOL_WAND)
                          ? app->editor.wand_tolerance : app->editor.fill_tolerance;
        snprintf(lbl, sizeof(lbl), "Tolerance: %ld", (long)cur_tol);
        ui_draw_slider(rp, gx, oy + 18, 152, lbl, cur_tol, 0, 255);

        if (app->editor.active_tool == AIM_TOOL_WAND) {
            ui_draw_checkbox(rp, gx, oy + 46, "Sample Merged", app->editor.wand_sample_merged);
        }
    } else if (app->active_opt_group == AOG_SHAPE) {
        ui_draw_checkbox(rp, gx, oy + 10, "Filled Shape", app->editor.shape_filled);
        snprintf(lbl, sizeof(lbl), "Border: %ldpx", (long)app->editor.shape_border);
        ui_draw_slider(rp, gx, oy + 48, 152, lbl, app->editor.shape_border, 1, 32);
    } else if (app->active_opt_group == AOG_TEXT) {
        ui_draw_label(rp, gx, oy + 9, "Text");
        ui_draw_label(rp, gx, oy + 41, "Font (ASL Selector)");
        char flbl[48];
        format_font_button(app->editor.font_name, app->editor.font_size, flbl, sizeof(flbl));
        amiga_dropdown_draw(win, gx, oy + 44, 152, 20, flbl);

        snprintf(lbl, sizeof(lbl), "Size: %ldpx", (long)app->editor.font_size);
        ui_draw_slider(rp, gx, oy + 84, 152, lbl, app->editor.font_size, 8, 96);

        if (app->glist_tools) {
            RefreshGList(app->glist_tools, win, NULL, -1);
            GT_RefreshWindow(win, NULL);
        }
    } else if (app->active_opt_group == AOG_POLY_SEL) {
        snprintf(lbl, sizeof(lbl), "Vertices: %ld",
                 (long)(app->editor.poly_active ? app->editor.lasso_count : 0));
        ui_draw_label(rp, gx, oy + 11, lbl);
        ui_draw_label(rp, gx, oy + 26, "Click pts, Ret=Ok");
        ui_draw_label(rp, gx, oy + 40, "Bksp=Pop, Esc=Clr");
        BOOL can_close = (app->editor.poly_active && app->editor.lasso_count >= 3);
        ui_draw_button(rp, gx,      oy + 52, 72, 20, "Close", can_close);
        ui_draw_button(rp, gx + 80, oy + 52, 72, 20, "Clear", FALSE);
    } else if (app->active_opt_group == AOG_CROP) {
        ui_draw_checkbox(rp, gx, oy + 6,  "Layer Only", app->editor.crop_layer_only);
        ui_draw_checkbox(rp, gx, oy + 26, "Del Cropped", app->editor.crop_delete_pixels);
        if (app->editor.crop_has_rect) {
            snprintf(lbl, sizeof(lbl), "Box: %ldx%ld",
                     (long)app->editor.crop_rect.w, (long)app->editor.crop_rect.h);
        } else {
            snprintf(lbl, sizeof(lbl), "Drag box on canvas");
        }
        ui_draw_label(rp, gx, oy + 55, lbl);
        ui_draw_button(rp, gx,      oy + 66, 72, 20, "Crop",   app->editor.crop_has_rect);
        ui_draw_button(rp, gx + 80, oy + 66, 72, 20, "Cancel", FALSE);
    }
}

void amiga_panels_draw_tools(AmigaApp *app) {
    struct Window *win = app->win_tools;
    if (!win) return;
    struct RastPort *rp = win->RPort;

    int32_t gx, gy, oy;
    tools_grid_origin(app, &gx, &gy, &oy);

    int32_t iw = win->Width - win->BorderLeft - win->BorderRight;
    if (iw > 0) {
        FillPixelArray(rp, (UWORD)win->BorderLeft, (UWORD)win->BorderTop,
                       (UWORD)iw, (UWORD)(oy - win->BorderTop), AIM_UI_BG);
    }

    /* Draw 4x4 grid of custom RTG pixel-art tool icons */
    for (int i = 0; i < AIM_TOOL_COUNT; i++) {
        int32_t ix = gx + (i % ICON_COLS) * (ICON_SZ + ICON_GAP);
        int32_t iy = gy + (i / ICON_COLS) * (ICON_SZ + ICON_GAP);
        aim_widget_render_tool_icon((AimToolType)i, g_icon_buf, ICON_SZ,
                                    app->editor.active_tool == (AimToolType)i,
                                    app->hovered_tool == i);
        WritePixelArray((APTR)g_icon_buf, 0, 0, (UWORD)(ICON_SZ * sizeof(AimPixel)),
                        rp, (UWORD)ix, (UWORD)iy, ICON_SZ, ICON_SZ, RECTFMT_RGBA);
    }

    /* Tooltip / active tool strip right below icons */
    int32_t tip_y = gy + ICON_ROWS * (ICON_SZ + ICON_GAP) + 2;
    FillPixelArray(rp, (UWORD)gx, (UWORD)tip_y, 152, 16, AIM_UI_WELL);
    AimToolType show_t = (app->hovered_tool >= 0 && app->hovered_tool < AIM_TOOL_COUNT)
                         ? (AimToolType)app->hovered_tool : app->editor.active_tool;
    ui_draw_label(rp, gx + 6, tip_y + 11, aim_tool_name(show_t));
    ui_draw_divider(rp, gx, tip_y + 20, 152);

    draw_tool_options_area(app);
}

static BOOL open_tools_window(AmigaApp *app) {
    app->hovered_tool = -1;
    app->active_opt_group = AOG_NONE;
    app->tools_drag_slider = 0;

    int32_t ww = 186;
    int32_t wh = app->screen->WBorTop + app->screen->Font->ta_YSize + 362;
    int32_t max_h = app->screen->Height - app->screen->BarHeight - 2;
    if (wh > max_h && max_h >= 240) wh = max_h;
    int32_t left = app->prefs.win_tools.x;
    int32_t top  = app->prefs.win_tools.y;
    if (left < 0) left = 4;
    if (left + ww > app->screen->Width) left = app->screen->Width - ww - 4;
    if (top < app->screen->BarHeight) top = app->screen->BarHeight + 2;
    if (top + wh > app->screen->Height) top = app->screen->Height - wh;
    if (top < app->screen->BarHeight) top = app->screen->BarHeight + 2;

    app->win_tools = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         left,
        WA_Top,          top,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Tools & Options",
        WA_Flags,        WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_SMART_REFRESH |
                         WFLG_REPORTMOUSE | WFLG_NEWLOOKMENUS,
        WA_IDCMP,        0L,
        TAG_DONE);

    if (!app->win_tools) return FALSE;

    app->win_tools->UserPort = app->shared_port;
    ModifyIDCMP(app->win_tools,
        IDCMP_GADGETUP | IDCMP_GADGETDOWN | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
        IDCMP_INACTIVEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MENUPICK | IDCMP_RAWKEY);
    rebuild_tool_options_gadgets(app);
    return TRUE;
}

/* ==================== Layers & Masks Panel (Unified Dark Studio) ==================== */

static void layers_layout(AmigaApp *app, int32_t *lx, int32_t *bt_out,
                          int32_t *dd_y, int32_t *opac_y, int32_t *chk_y,
                          int32_t *list_y, int32_t *vis_rows_out, int32_t *btn_y) {
    int32_t bl = app->win_layers ? app->win_layers->BorderLeft : app->screen->WBorLeft;
    int32_t bt = app->win_layers ? app->win_layers->BorderTop  : (app->screen->WBorTop + app->screen->Font->ta_YSize + 4);
    *lx     = bl + 8;
    *bt_out = bt;
    *dd_y   = bt + 40;  /* Custom Blend Mode dropdown */
    *opac_y = bt + 78;  /* Custom dark Opacity slider track */
    *chk_y  = bt + 98;  /* Custom dark Vis / Lock / Alpha checkboxes */
    *list_y = bt + 120; /* Visual RTG thumbnail layer list */

    int32_t vis_rows = LAYER_VIS_ROWS;
    if (app->win_layers) {
        int32_t bottom_lim = app->win_layers->Height - app->win_layers->BorderBottom;
        int32_t avail_h = bottom_lim - *list_y - 78; /* 8px gap + 66px 3x3 buttons + 4px pad */
        vis_rows = avail_h / LAYER_ROW_H;
        if (vis_rows < 3) vis_rows = 3;
    }
    *vis_rows_out = vis_rows;
    *btn_y  = *list_y + vis_rows * LAYER_ROW_H + 8;
}

static BOOL open_layers_window(AmigaApp *app) {
    struct Gadget *gad = CreateContext(&app->glist_layers);
    if (!gad) return FALSE;

    int32_t top_off  = app->screen->WBorTop + app->screen->Font->ta_YSize + 4;
    int32_t left_off = app->screen->WBorLeft + 8;

    struct NewGadget ng;
    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;

    /* Single native STRING_KIND for keyboard layer renaming; all other controls are unified dark RTG */
    ng.ng_Flags      = PLACETEXT_ABOVE;
    ng.ng_LeftEdge   = left_off;
    ng.ng_TopEdge    = top_off + 12;
    ng.ng_Width      = 226;
    ng.ng_Height     = 18;
    ng.ng_GadgetText = NULL; /* Drawn in crisp white Pen 2 on AIM_UI_BG */
    ng.ng_GadgetID   = GID_LAYER_NAME;
    gad = CreateGadget(STRING_KIND, gad, &ng,
        GTST_MaxChars, AIM_LAYER_NAME_LEN - 1,
        GTST_String,   (ULONG)"Background", TAG_DONE);
    app->gad_layer_name = gad;

    if (!gad) {
        FreeGadgets(app->glist_layers);
        app->glist_layers = NULL;
        return FALSE;
    }

    int32_t def_rows = 8;
    int32_t def_h = top_off + 120 + def_rows * LAYER_ROW_H + 92;
    int32_t min_h = top_off + 120 + 4 * LAYER_ROW_H + 92;
    int32_t win_h = (app->prefs.win_layers.h >= min_h) ? app->prefs.win_layers.h : def_h;
    int32_t max_h = app->screen->Height - app->screen->BarHeight - 4;
    if (win_h > max_h) win_h = max_h;
    if (win_h < min_h) win_h = min_h;

    int32_t win_w = 250;
    int32_t win_l = app->prefs.win_layers.x;
    if (win_l + win_w > app->screen->Width) win_l = app->screen->Width - win_w - 4;
    if (win_l < 0) win_l = 0;
    int32_t win_t = app->prefs.win_layers.y;
    if (win_t < app->screen->BarHeight) win_t = app->screen->BarHeight + 2;
    if (win_t + win_h > app->screen->Height) win_t = app->screen->Height - win_h;
    if (win_t < app->screen->BarHeight) win_t = app->screen->BarHeight + 2;

    app->layers_drag_opac = FALSE;
    app->layers_drag_scroll = FALSE;
    app->win_layers = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         win_l,
        WA_Top,          win_t,
        WA_Width,        win_w,
        WA_Height,       win_h,
        WA_MinWidth,     win_w,
        WA_MaxWidth,     win_w,
        WA_MinHeight,    min_h,
        WA_MaxHeight,    app->screen->Height,
        WA_Title,        (ULONG)"Layers & Masks",
        WA_Gadgets,      (ULONG)app->glist_layers,
        WA_Flags,        WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_SIZEGADGET |
                         WFLG_SIZEBBOTTOM | WFLG_SMART_REFRESH |
                         WFLG_REPORTMOUSE | WFLG_NEWLOOKMENUS,
        WA_IDCMP,        0L,
        TAG_DONE);

    if (!app->win_layers) {
        FreeGadgets(app->glist_layers);
        app->glist_layers = NULL;
        return FALSE;
    }

    app->win_layers->UserPort = app->shared_port;
    ModifyIDCMP(app->win_layers,
        IDCMP_GADGETUP | IDCMP_GADGETDOWN | IDCMP_NEWSIZE |
        IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
        IDCMP_INACTIVEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MENUPICK | IDCMP_RAWKEY);
    return TRUE;
}

void amiga_panels_draw_layers(AmigaApp *app) {
    struct Window *win = app->win_layers;
    AimDocument *doc = app->editor.doc;
    if (!win || !doc) return;
    struct RastPort *rp = win->RPort;

    int32_t lx, bt, dd_y, opac_y, chk_y, list_y, vis_rows, btn_y;
    layers_layout(app, &lx, &bt, &dd_y, &opac_y, &chk_y, &list_y, &vis_rows, &btn_y);

    int32_t iw = win->Width - win->BorderLeft - win->BorderRight;
    int32_t ih = win->Height - win->BorderTop - win->BorderBottom;
    if (iw > 0 && ih > 0) {
        FillPixelArray(rp, (UWORD)win->BorderLeft, (UWORD)win->BorderTop,
                       (UWORD)iw, (UWORD)ih, AIM_UI_BG);
    }

    /* Layer Name label + refresh native string box */
    ui_draw_label(rp, lx, bt + 9, "Layer Name");

    /* Blend Mode Dropdown */
    AimLayer *act = aim_doc_active_layer(doc);
    amiga_dropdown_draw(win, lx, dd_y, 226, 20,
                        act ? aim_blend_mode_name(act->blend_mode) : "Normal");

    /* Layer Opacity custom dark slider */
    int32_t op = act ? (int32_t)act->opacity : 255;
    int32_t op_pct = (op * 100 + 127) / 255;
    char olbl[40];
    snprintf(olbl, sizeof(olbl), "Layer Opacity: %ld%%", (long)op_pct);
    ui_draw_slider(rp, lx, opac_y, 226, olbl, op, 0, 255);

    /* Vis / Lock / Alpha custom dark checkboxes */
    ui_draw_checkbox(rp, lx,       chk_y, "Vis",   act && act->visible);
    ui_draw_checkbox(rp, lx + 70,  chk_y, "Lock",  act && act->locked);
    ui_draw_checkbox(rp, lx + 148, chk_y, "Alpha", act && act->alpha_locked);

    /* Custom Visual Layer List (210px) + Dark Vertical Scrollbar (14px) */
    const int32_t list_w = 210;
    const int32_t sb_x   = lx + list_w + 2;
    const int32_t sb_w   = 14;
    int32_t list_h = vis_rows * LAYER_ROW_H;
    FillPixelArray(rp, (UWORD)lx, (UWORD)list_y, (UWORD)list_w, (UWORD)list_h, AIM_UI_WELL);

    int32_t max_scroll = doc->layer_count - vis_rows;
    if (max_scroll < 0) max_scroll = 0;
    if (app->layer_scroll > max_scroll) app->layer_scroll = max_scroll;
    if (app->layer_scroll < 0) app->layer_scroll = 0;

    for (int32_t row = 0; row < vis_rows; row++) {
        int32_t lidx = (doc->layer_count - 1) - (app->layer_scroll + row);
        if (lidx < 0 || lidx >= doc->layer_count) break;
        const AimLayer *l = doc->layers[lidx];
        int32_t ry = list_y + row * LAYER_ROW_H;
        bool is_sel = (lidx == doc->active_layer);

        ULONG bg = is_sel ? AIM_UI_ACCENT : ((row & 1) ? AIM_UI_ROW_ALT : AIM_UI_ROW_EVEN);
        FillPixelArray(rp, (UWORD)(lx + 1), (UWORD)(ry + 1), (UWORD)(list_w - 2), LAYER_ROW_H - 2, bg);

        /* Eye visibility toggle box */
        ULONG vcol = l->visible ? AIM_UI_GREEN : 0xFF545868UL;
        FillPixelArray(rp, (UWORD)(lx + 4), (UWORD)(ry + 7), 12, 12, vcol);

        /* Mini RTG layer thumbnail */
        aim_widget_render_layer_thumb(l, g_thumb_buf, THUMB_W, THUMB_H);
        WritePixelArray((APTR)g_thumb_buf, 0, 0, (UWORD)(THUMB_W * sizeof(AimPixel)),
                        rp, (UWORD)(lx + 20), (UWORD)(ry + 3), THUMB_W, THUMB_H, RECTFMT_RGBA);

        /* Layer name + mask badge + blend/opacity */
        int32_t pct = ((int32_t)l->opacity * 100 + 127) / 255;
        char info[48];
        char mf = l->mask ? (l->editing_mask ? '*' : (l->mask_enabled ? 'M' : 'm')) : ' ';
        snprintf(info, sizeof(info), "%c %-7.7s %s %ld%%",
                 mf, l->name, short_blend_tag(l->blend_mode), (long)pct);
        ui_draw_label(rp, lx + 52, ry + 16, info);
    }

    /* Dark vertical scrollbar: up arrow (14px), proportional thumb track, down arrow (14px) */
    FillPixelArray(rp, (UWORD)sb_x, (UWORD)list_y, sb_w, (UWORD)list_h, AIM_UI_WELL);
    /* Up arrow button */
    ui_draw_button(rp, sb_x, list_y, sb_w, 14, NULL, FALSE);
    FillPixelArray(rp, (UWORD)(sb_x + 6), (UWORD)(list_y + 4), 2, 2, 0xFFE6EAF4UL);
    FillPixelArray(rp, (UWORD)(sb_x + 5), (UWORD)(list_y + 6), 4, 2, 0xFFE6EAF4UL);
    FillPixelArray(rp, (UWORD)(sb_x + 4), (UWORD)(list_y + 8), 6, 2, 0xFFE6EAF4UL);
    /* Down arrow button */
    int32_t dn_y = list_y + list_h - 14;
    ui_draw_button(rp, sb_x, dn_y, sb_w, 14, NULL, FALSE);
    FillPixelArray(rp, (UWORD)(sb_x + 4), (UWORD)(dn_y + 4), 6, 2, 0xFFE6EAF4UL);
    FillPixelArray(rp, (UWORD)(sb_x + 5), (UWORD)(dn_y + 6), 4, 2, 0xFFE6EAF4UL);
    FillPixelArray(rp, (UWORD)(sb_x + 6), (UWORD)(dn_y + 8), 2, 2, 0xFFE6EAF4UL);
    /* Proportional thumb */
    int32_t trk_y = list_y + 15;
    int32_t trk_h = list_h - 30;
    if (trk_h >= 12) {
        int32_t thumb_h = (doc->layer_count > vis_rows)
                          ? (trk_h * vis_rows) / doc->layer_count : trk_h;
        if (thumb_h < 14) thumb_h = 14;
        if (thumb_h > trk_h) thumb_h = trk_h;
        int32_t thumb_y = trk_y;
        if (max_scroll > 0 && trk_h > thumb_h) {
            thumb_y = trk_y + ((trk_h - thumb_h) * app->layer_scroll) / max_scroll;
        }
        ui_draw_button(rp, sb_x + 1, thumb_y, sb_w - 2, thumb_h, NULL,
                       app->layers_drag_scroll || max_scroll > 0);
    }

    /* 3x3 Dark RTG Layer Action Buttons */
    const char *btn_lbls[9] = {
        "+New", "Dup", "Del",
        "Up", "Down", "Merge",
        (act && act->mask) ? "-Mask" : "+Mask", "EdMask", "AppMsk"
    };
    for (int i = 0; i < 9; i++) {
        int32_t bx = lx + (i % 3) * 77;
        int32_t by = btn_y + (i / 3) * 22;
        BOOL active = (i == 7 && act && act->mask && act->editing_mask);
        ui_draw_button(rp, bx, by, 72, 19, btn_lbls[i], active);
    }

    if (app->glist_layers) {
        RefreshGList(app->glist_layers, win, NULL, -1);
        GT_RefreshWindow(win, NULL);
    }
}

BOOL amiga_panels_open(AmigaApp *app) {
    if (!open_tools_window(app)) return FALSE;
    if (!open_layers_window(app)) {
        amiga_panels_close(app);
        return FALSE;
    }
    amiga_panels_sync_layers(app);
    amiga_panels_sync_tools(app);
    return TRUE;
}

void amiga_panels_close(AmigaApp *app) {
    if (app->win_layers) {
        ClearMenuStrip(app->win_layers);
        amiga_safe_close_window(app->win_layers);
        app->win_layers = NULL;
    }
    if (app->glist_layers) {
        FreeGadgets(app->glist_layers);
        app->glist_layers = NULL;
    }
    if (app->win_tools) {
        ClearMenuStrip(app->win_tools);
        amiga_safe_close_window(app->win_tools);
        app->win_tools = NULL;
    }
    if (app->glist_tools) {
        FreeGadgets(app->glist_tools);
        app->glist_tools = NULL;
    }
}

void amiga_panels_commit_strings(AmigaApp *app) {
    if (!app) return;
    if (app->gad_opt_text_str) {
        struct StringInfo *si = (struct StringInfo *)app->gad_opt_text_str->SpecialInfo;
        if (si && si->Buffer) {
            snprintf(app->editor.text_string, sizeof(app->editor.text_string),
                     "%s", (const char *)si->Buffer);
        }
    }
    if (app->gad_layer_name && app->editor.doc) {
        struct StringInfo *si = (struct StringInfo *)app->gad_layer_name->SpecialInfo;
        AimLayer *act = aim_doc_active_layer(app->editor.doc);
        if (si && si->Buffer && si->Buffer[0] && act &&
            strcmp((const char *)si->Buffer, act->name) != 0) {
            aim_doc_rename_layer(app->editor.doc, app->editor.doc->active_layer,
                                 (const char *)si->Buffer);
            amiga_panels_draw_layers(app);
        }
    }
}

void amiga_panels_sync_tools(AmigaApp *app) {
    if (!app->win_tools) return;
    amiga_panels_commit_strings(app);
    if (tool_opt_group(app->editor.active_tool) != app->active_opt_group) {
        rebuild_tool_options_gadgets(app);
    } else {
        if (app->gad_opt_text_str) {
            GT_SetGadgetAttrs(app->gad_opt_text_str, app->win_tools, NULL,
                              GTST_String, (ULONG)app->editor.text_string, TAG_DONE);
        }
        amiga_panels_draw_tools(app);
    }
    amiga_colorwheel_redraw(app);
    amiga_canvas_update_title(app);
}

void amiga_panels_sync_layers(AmigaApp *app) {
    if (!app->win_layers || !app->editor.doc) return;
    AimDocument *doc = app->editor.doc;
    AimLayer *act = aim_doc_active_layer(doc);
    if (act && app->gad_layer_name) {
        GT_SetGadgetAttrs(app->gad_layer_name, app->win_layers, NULL,
                          GTST_String, (ULONG)act->name, TAG_DONE);
    }

    /* Auto-scroll active layer into view */
    int32_t lx, bt, dd_y, opac_y, chk_y, list_y, vis_rows, btn_y;
    layers_layout(app, &lx, &bt, &dd_y, &opac_y, &chk_y, &list_y, &vis_rows, &btn_y);
    int32_t act_row = (doc->layer_count - 1) - doc->active_layer;
    if (act_row < app->layer_scroll) {
        app->layer_scroll = act_row;
    } else if (act_row >= app->layer_scroll + vis_rows) {
        app->layer_scroll = act_row - vis_rows + 1;
    }
    int32_t max_scroll = doc->layer_count - vis_rows;
    if (max_scroll < 0) max_scroll = 0;
    if (app->layer_scroll > max_scroll) app->layer_scroll = max_scroll;
    if (app->layer_scroll < 0) app->layer_scroll = 0;

    amiga_panels_draw_layers(app);
    amiga_canvas_update_title(app);
}

void amiga_panels_scroll_layers(AmigaApp *app, int32_t delta) {
    if (!app || !app->win_layers || !app->editor.doc) return;
    int32_t lx, bt, dd_y, opac_y, chk_y, list_y, vis_rows, btn_y;
    layers_layout(app, &lx, &bt, &dd_y, &opac_y, &chk_y, &list_y, &vis_rows, &btn_y);
    int32_t max_scroll = app->editor.doc->layer_count - vis_rows;
    if (max_scroll < 0) max_scroll = 0;
    int32_t ns = app->layer_scroll + delta;
    if (ns < 0) ns = 0;
    if (ns > max_scroll) ns = max_scroll;
    if (ns != app->layer_scroll) {
        app->layer_scroll = ns;
        amiga_panels_draw_layers(app);
    }
}

/* ==================== Interactive Dark Controls Mouse Handlers ==================== */

static void apply_tools_slider(AmigaApp *app, int32_t slider_id, WORD mx, int32_t gx) {
    if (app->active_opt_group == AOG_PAINT) {
        if (slider_id == 1) {
            app->editor.brush.diameter = ui_slider_value_at(mx, gx, 152, 1, 96);
            amiga_canvas_update_overlay(app);
        } else if (slider_id == 2) {
            app->editor.brush.hardness = (uint8_t)ui_slider_value_at(mx, gx, 152, 0, 255);
        } else if (slider_id == 3) {
            if (app->editor.active_tool == AIM_TOOL_SMUDGE) {
                app->editor.smudge_strength = (uint8_t)ui_slider_value_at(mx, gx, 152, 10, 255);
            } else {
                app->editor.brush.opacity = (uint8_t)ui_slider_value_at(mx, gx, 152, 1, 255);
            }
        } else if (slider_id == 4) {
            app->editor.brush.scatter_pct = (uint8_t)ui_slider_value_at(mx, gx, 72, 0, 100);
        } else if (slider_id == 5) {
            app->editor.brush.angle_jitter = (uint8_t)ui_slider_value_at(mx, gx + 80, 72, 0, 100);
        }
    } else if (app->active_opt_group == AOG_TOLERANCE && slider_id == 1) {
        uint8_t v = (uint8_t)ui_slider_value_at(mx, gx, 152, 0, 255);
        if (app->editor.active_tool == AIM_TOOL_WAND) app->editor.wand_tolerance = v;
        else app->editor.fill_tolerance = v;
    } else if (app->active_opt_group == AOG_SHAPE && slider_id == 1) {
        app->editor.shape_border = ui_slider_value_at(mx, gx, 152, 1, 32);
    } else if (app->active_opt_group == AOG_TEXT && slider_id == 1) {
        app->editor.font_size = ui_slider_value_at(mx, gx, 152, 8, 96);
    }
    draw_tool_options_area(app);
}

void amiga_panels_handle_tools_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my) {
    int32_t gx, gy, oy;
    tools_grid_origin(app, &gx, &gy, &oy);

    if (cl == IDCMP_MOUSEBUTTONS && code == SELECTUP) {
        app->tools_drag_slider = 0;
        return;
    }

    if (cl == IDCMP_MOUSEMOVE) {
        if (app->tools_drag_slider != 0) {
            apply_tools_slider(app, app->tools_drag_slider, mx, gx);
            return;
        }
        int32_t hit_tool = -1;
        if (mx >= gx && my >= gy) {
            int32_t col = (mx - gx) / (ICON_SZ + ICON_GAP);
            int32_t row = (my - gy) / (ICON_SZ + ICON_GAP);
            int32_t rx  = (mx - gx) % (ICON_SZ + ICON_GAP);
            int32_t ry  = (my - gy) % (ICON_SZ + ICON_GAP);
            if (col >= 0 && col < ICON_COLS && row >= 0 && row < ICON_ROWS &&
                rx < ICON_SZ && ry < ICON_SZ) {
                int32_t idx = row * ICON_COLS + col;
                if (idx < AIM_TOOL_COUNT) hit_tool = idx;
            }
        }
        if (hit_tool != app->hovered_tool) {
            app->hovered_tool = hit_tool;
            amiga_panels_draw_tools(app);
        }
        return;
    }

    if (cl != IDCMP_MOUSEBUTTONS || code != SELECTDOWN) return;

    /* 4x4 Tool icon grid hit test */
    if (mx >= gx && my >= gy) {
        int32_t col = (mx - gx) / (ICON_SZ + ICON_GAP);
        int32_t row = (my - gy) / (ICON_SZ + ICON_GAP);
        int32_t rx  = (mx - gx) % (ICON_SZ + ICON_GAP);
        int32_t ry  = (my - gy) % (ICON_SZ + ICON_GAP);
        if (col >= 0 && col < ICON_COLS && row >= 0 && row < ICON_ROWS &&
            rx < ICON_SZ && ry < ICON_SZ) {
            int32_t idx = row * ICON_COLS + col;
            if (idx < AIM_TOOL_COUNT) {
                AimToolType prev = app->editor.active_tool;
                bool had_overlay = app->editor.poly_active || app->editor.crop_has_rect;
                if (prev != (AimToolType)idx) {
                    aim_editor_poly_cancel(&app->editor);
                    aim_editor_crop_cancel(&app->editor);
                }
                app->editor.active_tool = (AimToolType)idx;
                rebuild_tool_options_gadgets(app);
                amiga_canvas_update_title(app);
                if (had_overlay) amiga_canvas_redraw_all(app);
                else             amiga_canvas_update_overlay(app);
                return;
            }
        }
    }

    if (mx < gx || mx >= gx + 152 || my < oy) return;

    /* Context-sensitive dark options hit testing */
    if (app->active_opt_group == AOG_PAINT) {
        if (my >= oy + 2 && my < oy + 20) {
            if (mx >= gx && mx < gx + 108) {
                const char *shapes[AIM_BRUSH_SHAPE_COUNT];
                for (int i = 0; i < AIM_BRUSH_SHAPE_COUNT; i++) {
                    shapes[i] = aim_brush_shape_name((AimBrushShape)i);
                }
                int32_t sel = amiga_dropdown_popup(app, app->win_tools, gx, oy + 20, 152,
                                                   shapes, AIM_BRUSH_SHAPE_COUNT,
                                                   (int32_t)app->editor.brush.shape);
                if (sel >= 0) {
                    app->editor.brush.shape = (AimBrushShape)sel;
                    draw_tool_options_area(app);
                }
            } else if (mx >= gx + 112 && mx < gx + 152) {
                char path[256];
                if (amiga_asl_request_file(app, "Load Brush Tip (.abr / Image)", FALSE,
                                           "", path, sizeof(path))) {
                    if (aim_brush_load_tip_file(&app->editor.brush, path)) {
                        draw_tool_options_area(app);
                    } else {
                        amiga_show_message(app, "Brush Tip Error",
                                           "Could not load grayscale/.abr brush tip.");
                    }
                }
            }
        } else if (my >= oy + 32 && my <= oy + 52) {
            app->tools_drag_slider = 1;
            apply_tools_slider(app, 1, mx, gx);
        } else if (my >= oy + 62 && my <= oy + 82) {
            app->tools_drag_slider = 2;
            apply_tools_slider(app, 2, mx, gx);
        } else if (my >= oy + 92 && my <= oy + 112) {
            app->tools_drag_slider = 3;
            apply_tools_slider(app, 3, mx, gx);
        } else if (my >= oy + 122 && my <= oy + 142) {
            if (mx < gx + 76) {
                app->tools_drag_slider = 4;
                apply_tools_slider(app, 4, mx, gx);
            } else {
                app->tools_drag_slider = 5;
                apply_tools_slider(app, 5, mx, gx);
            }
        }
    } else if (app->active_opt_group == AOG_GRADIENT) {
        if (my >= oy + 12 && my < oy + 32) {
            static const char *gtypes[AIM_GRAD_TYPE_COUNT] = {
                "Linear", "Radial", "Reflected", "Diamond"
            };
            int32_t sel = amiga_dropdown_popup(app, app->win_tools, gx, oy + 32, 152,
                                               gtypes, AIM_GRAD_TYPE_COUNT, (int32_t)app->editor.grad_type);
            if (sel >= 0) {
                app->editor.grad_type = (AimGradientType)sel;
                draw_tool_options_area(app);
            }
        } else if (my >= oy + 46 && my < oy + 66) {
            static const char *gmodes[AIM_GRAD_MODE_COUNT] = {
                "FG -> BG", "FG -> Alpha"
            };
            int32_t sel = amiga_dropdown_popup(app, app->win_tools, gx, oy + 66, 152,
                                               gmodes, AIM_GRAD_MODE_COUNT, (int32_t)app->editor.grad_mode);
            if (sel >= 0) {
                app->editor.grad_mode = (AimGradientMode)sel;
                draw_tool_options_area(app);
            }
        } else if (my >= oy + 72 && my < oy + 90) {
            app->editor.grad_reverse = !app->editor.grad_reverse;
            draw_tool_options_area(app);
        } else if (my >= oy + 92 && my < oy + 110) {
            app->editor.grad_dither = !app->editor.grad_dither;
            draw_tool_options_area(app);
        }
    } else if (app->active_opt_group == AOG_TOLERANCE) {
        if (my >= oy + 14 && my <= oy + 34) {
            app->tools_drag_slider = 1;
            apply_tools_slider(app, 1, mx, gx);
        } else if (app->editor.active_tool == AIM_TOOL_WAND && my >= oy + 44 && my <= oy + 62) {
            app->editor.wand_sample_merged = !app->editor.wand_sample_merged;
            draw_tool_options_area(app);
        }
    } else if (app->active_opt_group == AOG_SHAPE) {
        if (my >= oy + 8 && my <= oy + 26) {
            app->editor.shape_filled = !app->editor.shape_filled;
            draw_tool_options_area(app);
        } else if (my >= oy + 44 && my <= oy + 64) {
            app->tools_drag_slider = 1;
            apply_tools_slider(app, 1, mx, gx);
        }
    } else if (app->active_opt_group == AOG_TEXT) {
        amiga_panels_commit_strings(app);
        if (my >= oy + 44 && my < oy + 64) {
            /* Open native AmigaOS ASL Font Requester */
            if (amiga_asl_request_font(app, app->editor.font_name,
                                       sizeof(app->editor.font_name),
                                       &app->editor.font_size)) {
                draw_tool_options_area(app);
            }
        } else if (my >= oy + 80 && my <= oy + 100) {
            app->tools_drag_slider = 1;
            apply_tools_slider(app, 1, mx, gx);
        }
    } else if (app->active_opt_group == AOG_POLY_SEL) {
        if (my >= oy + 52 && my < oy + 72) {
            if (mx >= gx && mx < gx + 72) {
                if (aim_editor_poly_finish(&app->editor)) {
                    draw_tool_options_area(app);
                    amiga_canvas_redraw_all(app);
                }
            } else if (mx >= gx + 80 && mx < gx + 152) {
                aim_editor_poly_cancel(&app->editor);
                if (app->editor.doc) aim_doc_clear_selection(app->editor.doc);
                draw_tool_options_area(app);
                amiga_canvas_redraw_all(app);
            }
        }
    } else if (app->active_opt_group == AOG_CROP) {
        if (my >= oy + 4 && my < oy + 22) {
            app->editor.crop_layer_only = !app->editor.crop_layer_only;
            draw_tool_options_area(app);
        } else if (my >= oy + 24 && my < oy + 42) {
            app->editor.crop_delete_pixels = !app->editor.crop_delete_pixels;
            draw_tool_options_area(app);
        } else if (my >= oy + 66 && my < oy + 86) {
            if (mx >= gx && mx < gx + 72) {
                if (aim_editor_crop_apply(&app->editor)) {
                    amiga_panels_sync_layers(app);
                    amiga_canvas_sync_scrollbars(app);
                    amiga_canvas_update_title(app);
                    amiga_canvas_redraw_all(app);
                }
                draw_tool_options_area(app);
            } else if (mx >= gx + 80 && mx < gx + 152) {
                aim_editor_crop_cancel(&app->editor);
                draw_tool_options_area(app);
                amiga_canvas_update_title(app);
                amiga_canvas_redraw_all(app);
            }
        }
    }
}

static void apply_layer_opacity_drag(AmigaApp *app, WORD mx, int32_t lx, int32_t opac_y) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    uint8_t op = (uint8_t)ui_slider_value_at(mx, lx, 226, 0, 255);
    AimLayer *act = aim_doc_active_layer(doc);
    if (act && act->opacity != op) {
        aim_doc_set_layer_opacity(doc, doc->active_layer, op);
        amiga_canvas_flush_dirty(app);
        char olbl[40];
        snprintf(olbl, sizeof(olbl), "Layer Opacity: %ld%%", (long)((op * 100 + 127) / 255));
        ui_draw_slider(app->win_layers->RPort, lx, opac_y, 226, olbl, op, 0, 255);
    }
}

static void apply_layer_scroll_drag(AmigaApp *app, WORD my, int32_t list_y,
                                    int32_t list_h, int32_t vis_rows) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    int32_t max_scroll = doc->layer_count - vis_rows;
    if (max_scroll <= 0) return;
    int32_t trk_y = list_y + 15;
    int32_t trk_h = list_h - 30;
    if (trk_h < 2) return;
    int32_t rel = my - trk_y;
    if (rel < 0) rel = 0;
    if (rel > trk_h) rel = trk_h;
    int32_t ns = (rel * max_scroll + trk_h / 2) / trk_h;
    if (ns < 0) ns = 0;
    if (ns > max_scroll) ns = max_scroll;
    if (ns != app->layer_scroll) {
        app->layer_scroll = ns;
        amiga_panels_draw_layers(app);
    }
}

void amiga_panels_handle_layers_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my) {
    if (!app->editor.doc) return;
    AimDocument *doc = app->editor.doc;

    int32_t lx, bt, dd_y, opac_y, chk_y, list_y, vis_rows, btn_y;
    layers_layout(app, &lx, &bt, &dd_y, &opac_y, &chk_y, &list_y, &vis_rows, &btn_y);
    (void)bt;
    int32_t list_h = vis_rows * LAYER_ROW_H;

    if (cl == IDCMP_MOUSEBUTTONS && code == SELECTUP) {
        if (app->layers_drag_opac || app->layers_drag_scroll) {
            app->layers_drag_opac = FALSE;
            app->layers_drag_scroll = FALSE;
            amiga_panels_draw_layers(app);
        }
        return;
    }

    if (cl == IDCMP_MOUSEMOVE) {
        if (app->layers_drag_opac) {
            apply_layer_opacity_drag(app, mx, lx, opac_y);
        } else if (app->layers_drag_scroll) {
            apply_layer_scroll_drag(app, my, list_y, list_h, vis_rows);
        }
        return;
    }

    if (cl != IDCMP_MOUSEBUTTONS || code != SELECTDOWN) return;

    /* Blend Mode Dropdown click */
    if (mx >= lx && mx < lx + 226 && my >= dd_y && my < dd_y + 20) {
        const char *modes[AIM_BLEND_COUNT];
        for (int i = 0; i < AIM_BLEND_COUNT; i++) modes[i] = aim_blend_mode_name((AimBlendMode)i);
        AimLayer *act = aim_doc_active_layer(doc);
        int32_t sel = amiga_dropdown_popup(app, app->win_layers, lx, dd_y + 20, 226,
                                           modes, AIM_BLEND_COUNT, act ? (int32_t)act->blend_mode : 0);
        if (sel >= 0) {
            aim_doc_set_layer_blend(doc, doc->active_layer, (AimBlendMode)sel);
            amiga_canvas_flush_dirty(app);
            amiga_panels_sync_layers(app);
        }
        return;
    }

    /* Layer Opacity custom slider click/drag */
    if (mx >= lx && mx < lx + 226 && my >= opac_y - 4 && my <= opac_y + 16) {
        app->layers_drag_opac = TRUE;
        apply_layer_opacity_drag(app, mx, lx, opac_y);
        return;
    }

    /* Vis / Lock / Alpha custom checkboxes */
    if (my >= chk_y - 2 && my <= chk_y + 16) {
        AimLayer *act = aim_doc_active_layer(doc);
        if (!act) return;
        if (mx >= lx && mx < lx + 64) {
            aim_doc_set_layer_visible(doc, doc->active_layer, !act->visible);
            amiga_canvas_flush_dirty(app);
            amiga_panels_sync_layers(app);
            return;
        } else if (mx >= lx + 70 && mx < lx + 142) {
            aim_doc_set_layer_locked(doc, doc->active_layer, !act->locked);
            amiga_panels_sync_layers(app);
            return;
        } else if (mx >= lx + 148 && mx < lx + 226) {
            aim_doc_set_layer_alpha_lock(doc, doc->active_layer, !act->alpha_locked);
            amiga_panels_sync_layers(app);
            return;
        }
    }

    /* Layer List Vertical Scrollbar (lx + 212 .. lx + 226) */
    const int32_t list_w = 210;
    const int32_t sb_x   = lx + list_w + 2;
    if (mx >= sb_x && mx < sb_x + 14 && my >= list_y && my < list_y + list_h) {
        if (my < list_y + 14) {
            amiga_panels_scroll_layers(app, -1);
        } else if (my >= list_y + list_h - 14) {
            amiga_panels_scroll_layers(app, 1);
        } else {
            app->layers_drag_scroll = TRUE;
            apply_layer_scroll_drag(app, my, list_y, list_h, vis_rows);
        }
        return;
    }

    /* Custom Thumbnail Layer List click */
    if (mx >= lx && mx < lx + list_w && my >= list_y && my < list_y + list_h) {
        int32_t row = (my - list_y) / LAYER_ROW_H;
        int32_t lidx = (doc->layer_count - 1) - (app->layer_scroll + row);
        if (lidx >= 0 && lidx < doc->layer_count) {
            if (mx < lx + 18) {
                aim_doc_set_layer_visible(doc, lidx, !doc->layers[lidx]->visible);
                amiga_canvas_flush_dirty(app);
            } else {
                doc->active_layer = lidx;
            }
            amiga_panels_sync_layers(app);
        }
        return;
    }

    /* 3x3 Dark Layer Action Buttons */
    if (mx >= lx && mx < lx + 226 && my >= btn_y && my < btn_y + 66) {
        int32_t col = (mx - lx) / 77;
        int32_t row = (my - btn_y) / 22;
        int32_t rx  = (mx - lx) % 77;
        int32_t ry  = (my - btn_y) % 22;
        if (col >= 0 && col < 3 && row >= 0 && row < 3 && rx < 72 && ry < 19) {
            int32_t btn = row * 3 + col;
            AimLayer *act = aim_doc_active_layer(doc);
            switch (btn) {
            case 0: /* +New */
                aim_doc_add_layer(doc, NULL, aim_rgba(0, 0, 0, 0));
                amiga_canvas_flush_dirty(app);
                amiga_panels_sync_layers(app);
                break;
            case 1: /* Dup */
                aim_doc_duplicate_layer(doc, doc->active_layer);
                amiga_canvas_flush_dirty(app);
                amiga_panels_sync_layers(app);
                break;
            case 2: /* Del */
                if (aim_doc_delete_layer(doc, doc->active_layer)) {
                    amiga_canvas_flush_dirty(app);
                    amiga_panels_sync_layers(app);
                }
                break;
            case 3: /* Up */
                if (aim_doc_move_layer(doc, doc->active_layer, doc->active_layer + 1)) {
                    amiga_canvas_flush_dirty(app);
                    amiga_panels_sync_layers(app);
                }
                break;
            case 4: /* Down */
                if (aim_doc_move_layer(doc, doc->active_layer, doc->active_layer - 1)) {
                    amiga_canvas_flush_dirty(app);
                    amiga_panels_sync_layers(app);
                }
                break;
            case 5: /* Merge */
                if (aim_doc_merge_down(doc, doc->active_layer)) {
                    amiga_canvas_flush_dirty(app);
                    amiga_panels_sync_layers(app);
                }
                break;
            case 6: /* +Mask / -Mask */
                if (act) {
                    if (!act->mask) aim_doc_layer_add_mask(doc, doc->active_layer, doc->has_selection, 255);
                    else            aim_doc_layer_remove_mask(doc, doc->active_layer);
                    amiga_canvas_flush_dirty(app);
                    amiga_panels_sync_layers(app);
                }
                break;
            case 7: /* EdMask */
                if (act && act->mask) {
                    aim_doc_layer_set_editing_mask(doc, doc->active_layer, !act->editing_mask);
                    amiga_panels_sync_layers(app);
                }
                break;
            case 8: /* AppMsk */
                if (act && act->mask && aim_doc_layer_apply_mask(doc, doc->active_layer)) {
                    amiga_canvas_flush_dirty(app);
                    amiga_panels_sync_layers(app);
                }
                break;
            default:
                break;
            }
        }
    }
}

void amiga_panels_handle_gadget(AmigaApp *app, struct Gadget *gad, UWORD code) {
    (void)code;
    if (!gad || !app->editor.doc) return;
    AimDocument *doc = app->editor.doc;
    UWORD id = gad->GadgetID;

    if (id == GID_OPT_TEXT_STR) {
        struct StringInfo *si = (struct StringInfo *)gad->SpecialInfo;
        if (si && si->Buffer) {
            snprintf(app->editor.text_string, sizeof(app->editor.text_string), "%s", (const char *)si->Buffer);
        }
    } else if (id == GID_LAYER_NAME) {
        struct StringInfo *si = (struct StringInfo *)gad->SpecialInfo;
        if (si && si->Buffer && si->Buffer[0]) {
            aim_doc_rename_layer(doc, doc->active_layer, (const char *)si->Buffer);
            amiga_panels_sync_layers(app);
        }
    }
}
