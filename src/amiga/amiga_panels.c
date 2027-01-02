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
#define ICON_SZ        26
#define ICON_GAP       5
#define ICON_COLS      5
#define ICON_ROWS      5
#define LAYER_ROW_H    26
#define LAYER_VIS_ROWS 6
#define THUMB_W        28
#define THUMB_H        20
#define BRUSH_PREV_SZ  22
#define GRAD_PREV_W    152
#define GRAD_PREV_H    12

/* Static pixel staging buffers (kept off the 4KB AmigaOS stack!) */
static AimPixel g_icon_buf[ICON_SZ * ICON_SZ];
static AimPixel g_thumb_buf[THUMB_W * THUMB_H];
static AimPixel g_brush_prev_buf[BRUSH_PREV_SZ * BRUSH_PREV_SZ];
static AimPixel g_grad_prev_buf[GRAD_PREV_W * GRAD_PREV_H];

/* ==================== Unified Dark Studio RTG Primitives ==================== */

static void ui_draw_label(struct RastPort *rp, int32_t x, int32_t y, const char *txt) {
    if (!txt || !txt[0]) return;
    SetAPen(rp, AIM_UI_TEXT_PEN);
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
        SetAPen(rp, active ? AIM_UI_ACCENT_TXT : AIM_UI_TEXT_PEN);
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
        "Add", "Sub", "Dif", "Sft", "Hrd", "Ddg",
        "Brn", "Exc", "Hue", "Sat", "Clr", "Lum"
    };
    if ((int)m < 0 || m >= AIM_BLEND_COUNT) return "Nor";
    return tags[m];
}

static AmigaOptGroup tool_opt_group(AimToolType t) {
    switch (t) {
    case AIM_TOOL_DODGE:
    case AIM_TOOL_BURN:
    case AIM_TOOL_SPONGE:   return AOG_TONE;
    case AIM_TOOL_GRADIENT: return AOG_GRADIENT;
    case AIM_TOOL_FILL:
    case AIM_TOOL_WAND:     return AOG_TOLERANCE;
    case AIM_TOOL_RECT:
    case AIM_TOOL_ELLIPSE:  return AOG_SHAPE;
    case AIM_TOOL_TEXT:     return AOG_TEXT;
    case AIM_TOOL_POLY_SEL: return AOG_POLY_SEL;
    case AIM_TOOL_PEN:      return AOG_PEN;
    case AIM_TOOL_CROP:     return AOG_CROP;
    case AIM_TOOL_MEASURE:  return AOG_MEASURE;
    default:                return AOG_PAINT;
    }
}

void amiga_panels_reset_new_text_defaults(AmigaApp *app) {
    if (!app) return;
    app->text_from_existing_layer   = FALSE;
    app->editor.text_string[0]      = '\0';
    snprintf(app->editor.font_name, sizeof(app->editor.font_name), "helvetica.font");
    app->editor.font_size           = 24;
    app->editor.text_align          = AIM_TEXT_ALIGN_LEFT;
    app->editor.text_line_spacing   = 120;
    app->editor.text_letter_spacing = 0;
    app->editor.text_style          = 0;
    app->editor.text_outline_width  = 1;
    app->editor.text_outline_color  = aim_rgba(0, 0, 0, 0);
    if (app->gad_opt_text_str && app->win_tools) {
        GT_SetGadgetAttrs(app->gad_opt_text_str, app->win_tools, NULL,
                          GTST_String, (ULONG)"", TAG_DONE);
    }
}

void amiga_panels_sync_text_from_layer(AmigaApp *app, BOOL focus_gadget) {
    if (!app || !app->editor.doc) return;
    AimLayer *act = aim_doc_active_layer(app->editor.doc);
    if (!act || !act->is_text_layer) return;
    app->text_place_new = FALSE;
    app->text_from_existing_layer = TRUE;
    snprintf(app->editor.text_string, sizeof(app->editor.text_string), "%s", act->text_string);
    snprintf(app->editor.font_name, sizeof(app->editor.font_name), "%s", act->text_font);
    app->editor.font_size           = act->text_size > 0 ? act->text_size : 24;
    app->editor.text_align          = act->text_align;
    app->editor.text_line_spacing   = act->text_line_spacing >= 60 ? act->text_line_spacing : 120;
    app->editor.text_letter_spacing = act->text_letter_spacing;
    app->editor.text_style          = act->text_style;
    app->editor.text_outline_width  = act->text_outline_width > 0 ? act->text_outline_width : 1;
    app->editor.text_outline_color  = act->text_outline_color;
    app->editor.fg_color            = act->text_color;
    aim_rgb_to_hsv(app->editor.fg_color, &app->editor.fg_hue,
                   &app->editor.fg_sat, &app->editor.fg_val);
    amiga_colorwheel_redraw(app);
    if (app->gad_opt_text_str && app->win_tools) {
        const char *disp = strchr(app->editor.text_string, '\n')
                           ? "(Multi-line)" : app->editor.text_string;
        GT_SetGadgetAttrs(app->gad_opt_text_str, app->win_tools, NULL,
                          GTST_String, (ULONG)disp, TAG_DONE);
        if (focus_gadget && !strchr(app->editor.text_string, '\n')) {
            ActivateGadget(app->gad_opt_text_str, app->win_tools, NULL);
        }
    }
}

void amiga_panels_live_update_text(AmigaApp *app) {
    if (!app || !app->editor.doc) return;
    if (app->editor.active_tool != AIM_TOOL_TEXT || app->text_place_new) return;
    AimLayer *act = aim_doc_active_layer(app->editor.doc);
    if (!act || !act->is_text_layer || act->locked) return;
    amiga_panels_commit_strings(app);
    /* Skip redundant re-render if nothing changed */
    if (strcmp(act->text_string, app->editor.text_string) == 0 &&
        strcmp(act->text_font, app->editor.font_name) == 0 &&
        act->text_size == app->editor.font_size &&
        act->text_align == app->editor.text_align &&
        act->text_line_spacing == app->editor.text_line_spacing &&
        act->text_letter_spacing == app->editor.text_letter_spacing &&
        act->text_style == app->editor.text_style &&
        act->text_outline_width == app->editor.text_outline_width &&
        act->text_outline_color.r == app->editor.text_outline_color.r &&
        act->text_outline_color.g == app->editor.text_outline_color.g &&
        act->text_outline_color.b == app->editor.text_outline_color.b &&
        act->text_color.r == app->editor.fg_color.r &&
        act->text_color.g == app->editor.fg_color.g &&
        act->text_color.b == app->editor.fg_color.b) {
        return;
    }
    AimTextProps tp;
    aim_text_props_from_layer(act, &tp);
    tp.text           = app->editor.text_string;
    tp.font_name      = app->editor.font_name;
    tp.font_size      = app->editor.font_size;
    tp.color          = app->editor.fg_color;
    tp.align          = app->editor.text_align;
    tp.line_spacing   = app->editor.text_line_spacing;
    tp.letter_spacing = app->editor.text_letter_spacing;
    tp.style_flags    = app->editor.text_style;
    tp.outline_width  = app->editor.text_outline_width;
    tp.outline_color  = app->editor.text_outline_color;

    amiga_canvas_xor_text_box(app);
    if (aim_text_update_layer_props(app->editor.doc, app->editor.doc->active_layer,
                                    &tp, act->text_x, act->text_y, true)) {
        amiga_canvas_flush_text_edit(app);
    } else {
        amiga_canvas_xor_text_box(app);
    }
}

static void draw_grad_preview_strip(AmigaApp *app, struct RastPort *rp, int32_t x, int32_t y) {
    for (int32_t py = 0; py < GRAD_PREV_H; py++) {
        AimPixel *row = g_grad_prev_buf + (size_t)py * (size_t)GRAD_PREV_W;
        for (int32_t px = 0; px < GRAD_PREV_W; px++) {
            if (px == 0 || py == 0 || px == GRAD_PREV_W - 1 || py == GRAD_PREV_H - 1) {
                row[px] = aim_rgba(29, 32, 41, 255);
                continue;
            }
            uint8_t t = (uint8_t)(((px - 1) * 255) / (GRAD_PREV_W - 3));
            if (app->editor.grad_reverse) t = (uint8_t)(255 - t);
            AimPixel gp;
            if (app->editor.grad_mode == AIM_GRAD_MULTI_STOP) {
                gp = aim_grad_ramp_sample(&app->editor.grad_ramp, t);
            } else {
                AimPixel c0 = app->editor.fg_color;
                AimPixel c1 = (app->editor.grad_mode == AIM_GRAD_FG_TRANSPARENT)
                              ? aim_rgba(c0.r, c0.g, c0.b, 0) : app->editor.bg_color;
                uint32_t inv = 255U - t;
                gp = aim_rgba(
                    (uint8_t)((c0.r * inv + c1.r * t) / 255U),
                    (uint8_t)((c0.g * inv + c1.g * t) / 255U),
                    (uint8_t)((c0.b * inv + c1.b * t) / 255U),
                    (uint8_t)((c0.a * inv + c1.a * t) / 255U));
            }
            uint8_t chk = (((px >> 2) ^ (py >> 2)) & 1) ? 184 : 228;
            uint32_t a = gp.a, inv = 255U - a;
            row[px] = aim_rgba((uint8_t)((gp.r * a + chk * inv) / 255U),
                               (uint8_t)((gp.g * a + chk * inv) / 255U),
                               (uint8_t)((gp.b * a + chk * inv) / 255U), 255);
        }
    }
    WritePixelArray((APTR)g_grad_prev_buf, 0, 0, (UWORD)(GRAD_PREV_W * sizeof(AimPixel)),
                    rp, (UWORD)x, (UWORD)y, GRAD_PREV_W, GRAD_PREV_H, RECTFMT_RGBA);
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
            ng.ng_Width      = 108;
            ng.ng_Height     = 18;
            ng.ng_GadgetText = NULL; /* Drawn in crisp white Pen 2 on AIM_UI_BG */
            ng.ng_GadgetID   = GID_OPT_TEXT_STR;
            const char *disp = strchr(app->editor.text_string, '\n')
                               ? "(Multi-line)" : app->editor.text_string;
            gad = CreateGadget(STRING_KIND, gad, &ng,
                GTST_String,   (ULONG)disp,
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
        /* Live 22x22 brush tip thumbnail + Shape Dropdown + Tip + Dyn buttons */
        aim_brush_render_preview(&app->editor.brush, g_brush_prev_buf, BRUSH_PREV_SZ,
                                 aim_rgba(232, 236, 246, 255));
        WritePixelArray((APTR)g_brush_prev_buf, 0, 0, (UWORD)(BRUSH_PREV_SZ * sizeof(AimPixel)),
                        rp, (UWORD)gx, (UWORD)(oy + 1), BRUSH_PREV_SZ, BRUSH_PREV_SZ, RECTFMT_RGBA);

        const char *tip_lbl = (app->editor.brush.shape == AIM_BRUSH_CUSTOM &&
                               app->editor.brush.custom_name[0])
                              ? app->editor.brush.custom_name
                              : aim_brush_shape_name(app->editor.brush.shape);
        amiga_dropdown_draw(win, gx + 25, oy + 2, 65, 20, tip_lbl);
        ui_draw_button(rp, gx + 92,  oy + 2, 29, 20, "Tip", FALSE);
        ui_draw_button(rp, gx + 123, oy + 2, 29, 20, "Dyn", FALSE);

        snprintf(lbl, sizeof(lbl), "Size: %ldpx", (long)app->editor.brush.diameter);
        ui_draw_slider(rp, gx, oy + 38, 152, lbl, app->editor.brush.diameter, 1, 96);

        int32_t hpct = ((int32_t)app->editor.brush.hardness * 100 + 127) / 255;
        snprintf(lbl, sizeof(lbl), "Hardness: %ld%%", (long)hpct);
        ui_draw_slider(rp, gx, oy + 68, 152, lbl, app->editor.brush.hardness, 0, 255);

        if (app->editor.active_tool == AIM_TOOL_SMUDGE) {
            int32_t spct = ((int32_t)app->editor.smudge_strength * 100 + 127) / 255;
            snprintf(lbl, sizeof(lbl), "Smudge: %ld%%", (long)spct);
            ui_draw_slider(rp, gx, oy + 98, 152, lbl, app->editor.smudge_strength, 10, 255);
        } else {
            int32_t opct = ((int32_t)app->editor.brush.opacity * 100 + 127) / 255;
            snprintf(lbl, sizeof(lbl), "Opacity: %ld%%", (long)opct);
            ui_draw_slider(rp, gx, oy + 98, 152, lbl, app->editor.brush.opacity, 1, 255);
        }

        /* Side-by-side Scatter % and Angle Jitter % sliders */
        snprintf(lbl, sizeof(lbl), "Scat:%ld%%", (long)app->editor.brush.scatter_pct);
        ui_draw_slider(rp, gx, oy + 128, 72, lbl, app->editor.brush.scatter_pct, 0, 100);
        snprintf(lbl, sizeof(lbl), "AngJ:%ld%%", (long)app->editor.brush.angle_jitter);
        ui_draw_slider(rp, gx + 80, oy + 128, 72, lbl, app->editor.brush.angle_jitter, 0, 100);
    } else if (app->active_opt_group == AOG_TONE) {
        if (app->editor.active_tool == AIM_TOOL_SPONGE) {
            ui_draw_label(rp, gx, oy + 9, "Sponge Mode");
            amiga_dropdown_draw(win, gx, oy + 12, 152, 20,
                                app->editor.sponge_saturate ? "Saturate" : "Desaturate");
        } else {
            ui_draw_label(rp, gx, oy + 9, "Tone Range");
            amiga_dropdown_draw(win, gx, oy + 12, 152, 20,
                                aim_tone_range_name(app->editor.tone_range));
        }

        snprintf(lbl, sizeof(lbl), "Size: %ldpx", (long)app->editor.brush.diameter);
        ui_draw_slider(rp, gx, oy + 48, 152, lbl, app->editor.brush.diameter, 1, 96);

        int32_t hpct = ((int32_t)app->editor.brush.hardness * 100 + 127) / 255;
        snprintf(lbl, sizeof(lbl), "Hardness: %ld%%", (long)hpct);
        ui_draw_slider(rp, gx, oy + 78, 152, lbl, app->editor.brush.hardness, 0, 255);

        int32_t epct = ((int32_t)app->editor.tone_exposure * 100 + 127) / 255;
        snprintf(lbl, sizeof(lbl), "%s: %ld%%",
                 app->editor.active_tool == AIM_TOOL_SPONGE ? "Flow" : "Exposure",
                 (long)epct);
        ui_draw_slider(rp, gx, oy + 108, 152, lbl, app->editor.tone_exposure, 10, 255);
    } else if (app->active_opt_group == AOG_GRADIENT) {
        ui_draw_label(rp, gx, oy + 9, "Gradient Type");
        amiga_dropdown_draw(win, gx, oy + 12, 152, 18, aim_grad_type_name(app->editor.grad_type));

        ui_draw_label(rp, gx, oy + 40, "Color Mode");
        amiga_dropdown_draw(win, gx, oy + 43, 152, 18, aim_grad_mode_name(app->editor.grad_mode));

        draw_grad_preview_strip(app, rp, gx, oy + 66);

        ui_draw_checkbox(rp, gx,      oy + 84, "Rev",  app->editor.grad_reverse);
        ui_draw_checkbox(rp, gx + 76, oy + 84, "Dith", app->editor.grad_dither);

        ui_draw_button(rp, gx, oy + 104, 152, 20, "Edit Stops...",
                       app->editor.grad_mode == AIM_GRAD_MULTI_STOP);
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
        AimLayer *act_l = app->editor.doc ? aim_doc_active_layer(app->editor.doc) : NULL;
        BOOL editing_text = (act_l && act_l->is_text_layer && !app->text_place_new);
        const char *hdr = app->text_edit_active ? "Typing (Esc=End)"
                          : (editing_text ? "Edit Text" : "New Text");
        ui_draw_label(rp, gx, oy + 9, hdr);
        ui_draw_button(rp, gx + 112, oy + 12, 40, 18, "Edit", FALSE);

        char flbl[48];
        format_font_button(app->editor.font_name, app->editor.font_size, flbl, sizeof(flbl));
        amiga_dropdown_draw(win, gx, oy + 34, 152, 18, flbl);

        snprintf(lbl, sizeof(lbl), "Size: %ldpx", (long)app->editor.font_size);
        ui_draw_slider(rp, gx, oy + 65, 152, lbl, app->editor.font_size, 8, 96);

        ui_draw_button(rp, gx,       oy + 81, 36, 17, "Lft",
                       app->editor.text_align == AIM_TEXT_ALIGN_LEFT);
        ui_draw_button(rp, gx + 38,  oy + 81, 36, 17, "Ctr",
                       app->editor.text_align == AIM_TEXT_ALIGN_CENTER);
        ui_draw_button(rp, gx + 76,  oy + 81, 36, 17, "Rgt",
                       app->editor.text_align == AIM_TEXT_ALIGN_RIGHT);
        ui_draw_button(rp, gx + 114, oy + 81, 38, 17, "Jst",
                       app->editor.text_align == AIM_TEXT_ALIGN_JUSTIFY);

        ui_draw_button(rp, gx,       oy + 101, 36, 17, "B",
                       (app->editor.text_style & AIM_TEXT_STYLE_BOLD) != 0);
        ui_draw_button(rp, gx + 38,  oy + 101, 36, 17, "I",
                       (app->editor.text_style & AIM_TEXT_STYLE_ITALIC) != 0);
        ui_draw_button(rp, gx + 76,  oy + 101, 36, 17, "U",
                       (app->editor.text_style & AIM_TEXT_STYLE_UNDERLINE) != 0);
        ui_draw_button(rp, gx + 114, oy + 101, 38, 17, "O",
                       (app->editor.text_style & AIM_TEXT_STYLE_OUTLINE) != 0);

        snprintf(lbl, sizeof(lbl), "Ld:%ld%%", (long)app->editor.text_line_spacing);
        ui_draw_slider(rp, gx, oy + 132, 72, lbl, app->editor.text_line_spacing, 60, 250);
        snprintf(lbl, sizeof(lbl), "Trk:%+ld", (long)app->editor.text_letter_spacing);
        ui_draw_slider(rp, gx + 80, oy + 132, 72, lbl, app->editor.text_letter_spacing, -4, 24);

        if (editing_text) {
            ui_draw_button(rp, gx,       oy + 150, 48, 20, "Type", app->text_edit_active);
            ui_draw_button(rp, gx + 52,  oy + 150, 48, 20, "+New", FALSE);
            ui_draw_button(rp, gx + 104, oy + 150, 48, 20, "Rast", FALSE);
        } else {
            ui_draw_label(rp, gx, oy + 163, "Drag box / Click");
        }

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
    } else if (app->active_opt_group == AOG_PEN) {
        snprintf(lbl, sizeof(lbl), "Nodes: %ld", (long)app->editor.path_count);
        ui_draw_label(rp, gx, oy + 11, lbl);
        ui_draw_label(rp, gx, oy + 25, "Drag=Handles");
        ui_draw_label(rp, gx, oy + 38, "Ret=Strk Esc=Clr");
        ui_draw_checkbox(rp, gx, oy + 50, "Closed Path", app->editor.path_closed);
        BOOL can_stroke = (app->editor.path_count >= 2);
        BOOL can_sel    = (app->editor.path_count >= 3);
        ui_draw_button(rp, gx,      oy + 74, 72, 20, "Stroke", can_stroke);
        ui_draw_button(rp, gx + 80, oy + 74, 72, 20, "To Sel", can_sel);
        ui_draw_button(rp, gx,      oy + 100, 152, 20, "Clear Path", FALSE);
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
    } else if (app->active_opt_group == AOG_MEASURE) {
        if (app->editor.measure_active) {
            int32_t mdx, mdy, dist10, ang10;
            aim_measure_compute(app->editor.measure_x0, app->editor.measure_y0,
                                app->editor.measure_x1, app->editor.measure_y1,
                                &mdx, &mdy, &dist10, &ang10);
            snprintf(lbl, sizeof(lbl), "Dist: %ld.%ld px", (long)(dist10 / 10), (long)(dist10 % 10));
            ui_draw_label(rp, gx, oy + 12, lbl);
            int32_t aang = ang10 < 0 ? -ang10 : ang10;
            snprintf(lbl, sizeof(lbl), "Ang: %s%ld.%ld deg",
                     ang10 < 0 ? "-" : "", (long)(aang / 10), (long)(aang % 10));
            ui_draw_label(rp, gx, oy + 26, lbl);
            snprintf(lbl, sizeof(lbl), "dX:%ld dY:%ld", (long)mdx, (long)mdy);
            ui_draw_label(rp, gx, oy + 40, lbl);
            snprintf(lbl, sizeof(lbl), "(%ld,%ld)->(%ld,%ld)",
                     (long)app->editor.measure_x0, (long)app->editor.measure_y0,
                     (long)app->editor.measure_x1, (long)app->editor.measure_y1);
            ui_draw_label(rp, gx, oy + 54, lbl);
        } else {
            ui_draw_label(rp, gx, oy + 14, "Drag on canvas to");
            ui_draw_label(rp, gx, oy + 28, "measure distance");
            ui_draw_label(rp, gx, oy + 42, "and angle (px/deg)");
        }
        ui_draw_button(rp, gx, oy + 68, 152, 20, "Clear Measure", FALSE);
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

    /* Draw 5x5 grid of custom RTG pixel-art tool icons using the active UI theme */
    AimPixel th_ctrl   = aim_rgba((uint8_t)((AIM_UI_CTRL >> 16) & 0xFF),
                                  (uint8_t)((AIM_UI_CTRL >> 8) & 0xFF),
                                  (uint8_t)(AIM_UI_CTRL & 0xFF), 255);
    AimPixel th_acc    = aim_rgba((uint8_t)((AIM_UI_ACCENT >> 16) & 0xFF),
                                  (uint8_t)((AIM_UI_ACCENT >> 8) & 0xFF),
                                  (uint8_t)(AIM_UI_ACCENT & 0xFF), 255);
    AimPixel th_hi     = aim_rgba((uint8_t)((AIM_UI_CTRL_HI >> 16) & 0xFF),
                                  (uint8_t)((AIM_UI_CTRL_HI >> 8) & 0xFF),
                                  (uint8_t)(AIM_UI_CTRL_HI & 0xFF), 255);
    AimPixel th_lo     = aim_rgba((uint8_t)((AIM_UI_CTRL_LO >> 16) & 0xFF),
                                  (uint8_t)((AIM_UI_CTRL_LO >> 8) & 0xFF),
                                  (uint8_t)(AIM_UI_CTRL_LO & 0xFF), 255);
    AimPixel th_acc_hi = aim_rgba((uint8_t)((AIM_UI_ACCENT_HI >> 16) & 0xFF),
                                  (uint8_t)((AIM_UI_ACCENT_HI >> 8) & 0xFF),
                                  (uint8_t)(AIM_UI_ACCENT_HI & 0xFF), 255);
    BOOL light_theme = (AIM_UI_TEXT_PEN == 1);
    AimPixel th_fg_unsel = light_theme ? aim_rgba(24, 26, 32, 255) : aim_rgba(232, 236, 246, 255);
    AimPixel th_sh_unsel = light_theme ? aim_rgba(235, 235, 235, 255) : aim_rgba(24, 28, 38, 255);

    for (int i = 0; i < AIM_TOOL_COUNT; i++) {
        int32_t ix = gx + (i % ICON_COLS) * (ICON_SZ + ICON_GAP);
        int32_t iy = gy + (i / ICON_COLS) * (ICON_SZ + ICON_GAP);
        bool sel = (app->editor.active_tool == (AimToolType)i);
        bool hov = (app->hovered_tool == i);
        aim_widget_render_tool_icon_themed((AimToolType)i, g_icon_buf, ICON_SZ, sel, hov,
                                           sel ? th_acc : th_ctrl,
                                           sel ? th_acc_hi : th_hi,
                                           th_lo,
                                           sel ? aim_rgba(255, 255, 255, 255) : th_fg_unsel,
                                           sel ? aim_rgba(24, 28, 38, 255) : th_sh_unsel);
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
    int32_t wh = app->screen->WBorTop + app->screen->Font->ta_YSize + 374;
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
    app->layers_drag_from = -1;
    app->layers_drag_to = -1;
    app->layers_drag_moved = FALSE;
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

static int32_t build_visible_layer_rows(const AimDocument *doc, int32_t out_lidx[AIM_MAX_LAYERS]) {
    if (!doc) return 0;
    int32_t count = 0;
    for (int32_t i = doc->layer_count - 1; i >= 0; i--) {
        const AimLayer *l = doc->layers[i];
        if (!l) continue;
        if (!l->is_group && l->parent_group_id != 0) {
            bool collapsed = false;
            for (int32_t g = 0; g < doc->layer_count; g++) {
                if (doc->layers[g] && doc->layers[g]->is_group &&
                    doc->layers[g]->group_id == l->parent_group_id) {
                    collapsed = doc->layers[g]->group_collapsed;
                    break;
                }
            }
            if (collapsed) continue;
        }
        out_lidx[count++] = i;
    }
    return count;
}

/* Fast targeted refresh: re-renders ONLY the active layer's 22x16 thumbnail (< 1 ms)
 * without redrawing the entire Layers window or re-sampling untouched layers! */
void amiga_panels_refresh_active_thumb(AmigaApp *app) {
    if (!app || !app->win_layers || !app->editor.doc) return;
    struct Window *win = app->win_layers;
    AimDocument *doc = app->editor.doc;
    struct RastPort *rp = win->RPort;

    int32_t lx, bt, dd_y, opac_y, chk_y, list_y, vis_rows, btn_y;
    layers_layout(app, &lx, &bt, &dd_y, &opac_y, &chk_y, &list_y, &vis_rows, &btn_y);
    (void)bt; (void)dd_y; (void)opac_y; (void)chk_y; (void)btn_y;

    int32_t vis_lidx[AIM_MAX_LAYERS];
    int32_t vis_count = build_visible_layer_rows(doc, vis_lidx);
    for (int32_t row = 0; row < vis_rows; row++) {
        int32_t vpos = app->layer_scroll + row;
        if (vpos >= vis_count) break;
        int32_t lidx = vis_lidx[vpos];
        if (lidx != doc->active_layer) continue;
        const AimLayer *l = doc->layers[lidx];
        if (!l || l->is_group || l->adj_kind != AIM_ADJ_NONE) return;
        int32_t ry = list_y + row * LAYER_ROW_H;
        int32_t indent = (l->parent_group_id != 0) ? 8 : 0;
        if (l->clipped) indent += 7;
        int32_t tx = lx + 20 + indent;
        aim_widget_render_layer_thumb(l, g_thumb_buf, THUMB_W, THUMB_H);
        WritePixelArray((APTR)g_thumb_buf, 0, 0, (UWORD)(THUMB_W * sizeof(AimPixel)),
                        rp, (UWORD)tx, (UWORD)(ry + 3), THUMB_W, THUMB_H, RECTFMT_RGBA);
        return;
    }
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

    int32_t vis_lidx[AIM_MAX_LAYERS];
    int32_t vis_count = build_visible_layer_rows(doc, vis_lidx);

    int32_t max_scroll = vis_count - vis_rows;
    if (max_scroll < 0) max_scroll = 0;
    if (app->layer_scroll > max_scroll) app->layer_scroll = max_scroll;
    if (app->layer_scroll < 0) app->layer_scroll = 0;

    for (int32_t row = 0; row < vis_rows; row++) {
        int32_t vpos = app->layer_scroll + row;
        if (vpos >= vis_count) break;
        int32_t lidx = vis_lidx[vpos];
        const AimLayer *l = doc->layers[lidx];
        int32_t ry = list_y + row * LAYER_ROW_H;
        bool is_sel = (lidx == doc->active_layer);

        ULONG bg = is_sel ? AIM_UI_ACCENT
                 : (l->is_group ? 0xFF3E4558UL
                 : ((row & 1) ? AIM_UI_ROW_ALT : AIM_UI_ROW_EVEN));
        FillPixelArray(rp, (UWORD)(lx + 1), (UWORD)(ry + 1), (UWORD)(list_w - 2), LAYER_ROW_H - 2, bg);

        /* Eye visibility toggle box */
        ULONG vcol = l->visible ? AIM_UI_GREEN : 0xFF545868UL;
        FillPixelArray(rp, (UWORD)(lx + 4), (UWORD)(ry + 7), 12, 12, vcol);

        int32_t indent = (!l->is_group && l->parent_group_id != 0) ? 8 : 0;
        if (indent > 0) {
            /* Tree guide bar for layers inside a group */
            FillPixelArray(rp, (UWORD)(lx + 21), (UWORD)(ry + 2), 2, LAYER_ROW_H - 4, 0xFF6B7490UL);
        }

        if (l->clipped) {
            /* Cyan clipping-mask hook arrow indicator */
            int32_t cx = lx + 18 + indent;
            FillPixelArray(rp, (UWORD)cx, (UWORD)(ry + 6), 2, 10, 0xFF70D8FFUL);
            FillPixelArray(rp, (UWORD)cx, (UWORD)(ry + 14), 6, 2, 0xFF70D8FFUL);
            FillPixelArray(rp, (UWORD)(cx + 4), (UWORD)(ry + 12), 2, 6, 0xFF70D8FFUL);
            indent += 7;
        }

        int32_t tx = lx + 20 + indent;
        int32_t text_x = tx + THUMB_W + 4;

        if (l->is_group) {
            /* Collapsible folder header badge: [-] or [+] */
            ui_draw_button(rp, tx, ry + 4, 24, 18, l->group_collapsed ? "+" : "-", FALSE);
            text_x = tx + 28;
        } else if (l->adj_kind != AIM_ADJ_NONE) {
            /* Split-tone Adjustment Layer icon badge (click to edit!) */
            FillPixelArray(rp, (UWORD)tx, (UWORD)(ry + 3), THUMB_W, THUMB_H, 0xFF222634UL);
            FillPixelArray(rp, (UWORD)(tx + 1), (UWORD)(ry + 4), THUMB_W / 2 - 1, THUMB_H - 2, 0xFFE6EAF4UL);
            FillPixelArray(rp, (UWORD)(tx + THUMB_W / 2), (UWORD)(ry + 4), THUMB_W / 2 - 1, THUMB_H - 2, 0xFF4C8AE8UL);
        } else {
            /* Mini RTG layer thumbnail */
            aim_widget_render_layer_thumb(l, g_thumb_buf, THUMB_W, THUMB_H);
            WritePixelArray((APTR)g_thumb_buf, 0, 0, (UWORD)(THUMB_W * sizeof(AimPixel)),
                            rp, (UWORD)tx, (UWORD)(ry + 3), THUMB_W, THUMB_H, RECTFMT_RGBA);
        }

        /* Layer name + mask/text/adj badge + blend/opacity */
        int32_t pct = ((int32_t)l->opacity * 100 + 127) / 255;
        char info[48];
        char mf = l->mask ? (l->editing_mask ? '*' : (l->mask_enabled ? 'M' : 'm'))
                : (l->is_group ? 'G'
                : (l->adj_kind != AIM_ADJ_NONE ? 'A'
                : (aim_layer_has_style(l) ? 'F'
                : (l->is_text_layer ? 'T' : ' '))));
        int32_t avail_chars = (lx + list_w - 4 - text_x) / 8;
        int32_t name_chars = avail_chars - 10;
        if (name_chars < 4) name_chars = 4;
        if (name_chars > 9) name_chars = 9;
        snprintf(info, sizeof(info), "%c %-*.*s %s %ld%%",
                 mf, (int)name_chars, (int)name_chars, l->name,
                 short_blend_tag(l->blend_mode), (long)pct);
        ui_draw_label(rp, text_x, ry + 16, info);

        /* Drag-and-drop reorder insertion indicator */
        if (app->layers_drag_from >= 0 && app->layers_drag_moved &&
            lidx == app->layers_drag_to && app->layers_drag_to != app->layers_drag_from) {
            int32_t bar_y = (app->layers_drag_to > app->layers_drag_from) ? ry : (ry + LAYER_ROW_H - 2);
            FillPixelArray(rp, (UWORD)(lx + 2), (UWORD)bar_y, (UWORD)(list_w - 4), 2, 0xFFFFC840UL);
        }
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
        int32_t thumb_h = (vis_count > vis_rows)
                          ? (trk_h * vis_rows) / vis_count : trk_h;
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
    if (app->gad_opt_text_str && !strchr(app->editor.text_string, '\n')) {
        struct StringInfo *si = (struct StringInfo *)app->gad_opt_text_str->SpecialInfo;
        if (si && si->Buffer && strcmp((const char *)si->Buffer, "(Multi-line)") != 0) {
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
            const char *disp = strchr(app->editor.text_string, '\n')
                               ? "(Multi-line)" : app->editor.text_string;
            GT_SetGadgetAttrs(app->gad_opt_text_str, app->win_tools, NULL,
                              GTST_String, (ULONG)disp, TAG_DONE);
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
    int32_t vis_lidx[AIM_MAX_LAYERS];
    int32_t vis_count = build_visible_layer_rows(doc, vis_lidx);
    int32_t act_row = -1;
    for (int32_t r = 0; r < vis_count; r++) {
        if (vis_lidx[r] == doc->active_layer) { act_row = r; break; }
    }
    if (act_row >= 0) {
        if (act_row < app->layer_scroll) {
            app->layer_scroll = act_row;
        } else if (act_row >= app->layer_scroll + vis_rows) {
            app->layer_scroll = act_row - vis_rows + 1;
        }
    }
    int32_t max_scroll = vis_count - vis_rows;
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
    int32_t vis_lidx[AIM_MAX_LAYERS];
    int32_t vis_count = build_visible_layer_rows(app->editor.doc, vis_lidx);
    int32_t max_scroll = vis_count - vis_rows;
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
    } else if (app->active_opt_group == AOG_TONE) {
        if (slider_id == 1) {
            app->editor.brush.diameter = ui_slider_value_at(mx, gx, 152, 1, 96);
            amiga_canvas_update_overlay(app);
        } else if (slider_id == 2) {
            app->editor.brush.hardness = (uint8_t)ui_slider_value_at(mx, gx, 152, 0, 255);
        } else if (slider_id == 3) {
            app->editor.tone_exposure = (uint8_t)ui_slider_value_at(mx, gx, 152, 10, 255);
        }
    } else if (app->active_opt_group == AOG_TOLERANCE && slider_id == 1) {
        uint8_t v = (uint8_t)ui_slider_value_at(mx, gx, 152, 0, 255);
        if (app->editor.active_tool == AIM_TOOL_WAND) app->editor.wand_tolerance = v;
        else app->editor.fill_tolerance = v;
    } else if (app->active_opt_group == AOG_SHAPE && slider_id == 1) {
        app->editor.shape_border = ui_slider_value_at(mx, gx, 152, 1, 32);
    } else if (app->active_opt_group == AOG_TEXT) {
        if (slider_id == 1) {
            app->editor.font_size = ui_slider_value_at(mx, gx, 152, 8, 96);
        } else if (slider_id == 2) {
            app->editor.text_line_spacing = ui_slider_value_at(mx, gx, 72, 60, 250);
        } else if (slider_id == 3) {
            app->editor.text_letter_spacing = ui_slider_value_at(mx, gx + 80, 72, -4, 24);
        }
    }
    draw_tool_options_area(app);
}

void amiga_panels_handle_tools_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my) {
    int32_t gx, gy, oy;
    tools_grid_origin(app, &gx, &gy, &oy);

    if (cl == IDCMP_MOUSEBUTTONS && code == SELECTUP) {
        BOOL was_text_sl = (app->active_opt_group == AOG_TEXT && app->tools_drag_slider != 0);
        app->tools_drag_slider = 0;
        if (was_text_sl) amiga_panels_live_update_text(app);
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
                    if (app->text_edit_active) app->text_edit_active = FALSE;
                }
                app->editor.active_tool = (AimToolType)idx;
                app->text_place_new = FALSE;
                if (app->editor.active_tool == AIM_TOOL_TEXT) {
                    AimLayer *act_t = app->editor.doc ? aim_doc_active_layer(app->editor.doc) : NULL;
                    if (act_t && act_t->is_text_layer) {
                        amiga_panels_sync_text_from_layer(app, FALSE);
                    } else if (app->text_from_existing_layer) {
                        amiga_panels_reset_new_text_defaults(app);
                    }
                }
                rebuild_tool_options_gadgets(app);
                amiga_canvas_update_title(app);
                if (had_overlay || prev == AIM_TOOL_TEXT || app->editor.active_tool == AIM_TOOL_TEXT) {
                    amiga_canvas_redraw_all(app);
                } else {
                    amiga_canvas_update_overlay(app);
                }
                return;
            }
        }
    }

    if (mx < gx || mx >= gx + 152 || my < oy) return;

    /* Context-sensitive dark options hit testing */
    if (app->active_opt_group == AOG_PAINT) {
        if (my >= oy + 1 && my < oy + 23) {
            if (mx >= gx + 25 && mx < gx + 90) {
                const char *shapes[AIM_BRUSH_SHAPE_COUNT];
                for (int i = 0; i < AIM_BRUSH_SHAPE_COUNT; i++) {
                    shapes[i] = aim_brush_shape_name((AimBrushShape)i);
                }
                int32_t sel = amiga_dropdown_popup(app, app->win_tools, gx, oy + 23, 152,
                                                   shapes, AIM_BRUSH_SHAPE_COUNT,
                                                   (int32_t)app->editor.brush.shape);
                if (sel >= 0) {
                    app->editor.brush.shape = (AimBrushShape)sel;
                    draw_tool_options_area(app);
                }
            } else if (mx >= gx + 92 && mx < gx + 121) {
                char path[256];
                if (amiga_asl_request_file(app, "Load Brush Tip (.abr / Image)", FALSE,
                                           "", path, sizeof(path))) {
                    AimAbrCatalog cat;
                    if (aim_brush_abr_list(path, &cat) && cat.count > 1) {
                        if (amiga_dialog_abr_picker(app, path)) {
                            draw_tool_options_area(app);
                        }
                    } else if (aim_brush_load_tip_file(&app->editor.brush, path)) {
                        draw_tool_options_area(app);
                    } else {
                        amiga_show_message(app, "Brush Tip Error",
                                           "Could not load grayscale/.abr brush tip.");
                    }
                }
            } else if ((mx >= gx && mx < gx + 23) || (mx >= gx + 123 && mx < gx + 152)) {
                amiga_dialog_brush_dynamics(app);
                draw_tool_options_area(app);
            }
        } else if (my >= oy + 34 && my <= oy + 54) {
            app->tools_drag_slider = 1;
            apply_tools_slider(app, 1, mx, gx);
        } else if (my >= oy + 64 && my <= oy + 84) {
            app->tools_drag_slider = 2;
            apply_tools_slider(app, 2, mx, gx);
        } else if (my >= oy + 94 && my <= oy + 114) {
            app->tools_drag_slider = 3;
            apply_tools_slider(app, 3, mx, gx);
        } else if (my >= oy + 124 && my <= oy + 144) {
            if (mx < gx + 76) {
                app->tools_drag_slider = 4;
                apply_tools_slider(app, 4, mx, gx);
            } else {
                app->tools_drag_slider = 5;
                apply_tools_slider(app, 5, mx, gx);
            }
        }
    } else if (app->active_opt_group == AOG_TONE) {
        if (my >= oy + 12 && my < oy + 32) {
            if (app->editor.active_tool == AIM_TOOL_SPONGE) {
                static const char *smodes[2] = { "Saturate", "Desaturate" };
                int32_t sel = amiga_dropdown_popup(app, app->win_tools, gx, oy + 32, 152,
                                                   smodes, 2, app->editor.sponge_saturate ? 0 : 1);
                if (sel >= 0) {
                    app->editor.sponge_saturate = (sel == 0);
                    draw_tool_options_area(app);
                }
            } else {
                static const char *ranges[AIM_TONE_RANGE_COUNT] = { "Shadows", "Midtones", "Highlights" };
                int32_t sel = amiga_dropdown_popup(app, app->win_tools, gx, oy + 32, 152,
                                                   ranges, AIM_TONE_RANGE_COUNT, (int32_t)app->editor.tone_range);
                if (sel >= 0) {
                    app->editor.tone_range = (AimToneRange)sel;
                    draw_tool_options_area(app);
                }
            }
        } else if (my >= oy + 44 && my <= oy + 64) {
            app->tools_drag_slider = 1;
            apply_tools_slider(app, 1, mx, gx);
        } else if (my >= oy + 74 && my <= oy + 94) {
            app->tools_drag_slider = 2;
            apply_tools_slider(app, 2, mx, gx);
        } else if (my >= oy + 104 && my <= oy + 124) {
            app->tools_drag_slider = 3;
            apply_tools_slider(app, 3, mx, gx);
        }
    } else if (app->active_opt_group == AOG_GRADIENT) {
        if (my >= oy + 12 && my < oy + 30) {
            static const char *gtypes[AIM_GRAD_TYPE_COUNT] = {
                "Linear", "Radial", "Reflected", "Diamond"
            };
            int32_t sel = amiga_dropdown_popup(app, app->win_tools, gx, oy + 30, 152,
                                               gtypes, AIM_GRAD_TYPE_COUNT, (int32_t)app->editor.grad_type);
            if (sel >= 0) {
                app->editor.grad_type = (AimGradientType)sel;
                draw_tool_options_area(app);
            }
        } else if (my >= oy + 43 && my < oy + 61) {
            static const char *gmodes[AIM_GRAD_MODE_COUNT] = {
                "FG -> BG", "FG -> Alpha", "Multi-Stop"
            };
            int32_t sel = amiga_dropdown_popup(app, app->win_tools, gx, oy + 61, 152,
                                               gmodes, AIM_GRAD_MODE_COUNT, (int32_t)app->editor.grad_mode);
            if (sel >= 0) {
                app->editor.grad_mode = (AimGradientMode)sel;
                draw_tool_options_area(app);
            }
        } else if (my >= oy + 66 && my < oy + 78) {
            amiga_dialog_gradient_editor(app);
            draw_tool_options_area(app);
        } else if (my >= oy + 82 && my < oy + 100) {
            if (mx < gx + 76) app->editor.grad_reverse = !app->editor.grad_reverse;
            else              app->editor.grad_dither  = !app->editor.grad_dither;
            draw_tool_options_area(app);
        } else if (my >= oy + 104 && my < oy + 124) {
            amiga_dialog_gradient_editor(app);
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
        if (my >= oy + 12 && my < oy + 30 && mx >= gx + 112) {
            amiga_dialog_edit_text(app);
        } else if (my >= oy + 34 && my < oy + 52) {
            if (amiga_asl_request_font(app, app->editor.font_name,
                                       sizeof(app->editor.font_name),
                                       &app->editor.font_size)) {
                draw_tool_options_area(app);
                amiga_panels_live_update_text(app);
                if (app->text_edit_active && app->win_canvas) {
                    ActivateWindow(app->win_canvas);
                }
            }
        } else if (my >= oy + 60 && my <= oy + 78) {
            app->tools_drag_slider = 1;
            apply_tools_slider(app, 1, mx, gx);
        } else if (my >= oy + 81 && my < oy + 98) {
            if (mx < gx + 37)       app->editor.text_align = AIM_TEXT_ALIGN_LEFT;
            else if (mx < gx + 75)  app->editor.text_align = AIM_TEXT_ALIGN_CENTER;
            else if (mx < gx + 113) app->editor.text_align = AIM_TEXT_ALIGN_RIGHT;
            else                    app->editor.text_align = AIM_TEXT_ALIGN_JUSTIFY;
            draw_tool_options_area(app);
            amiga_panels_live_update_text(app);
        } else if (my >= oy + 101 && my < oy + 118) {
            if (mx < gx + 37)       app->editor.text_style ^= AIM_TEXT_STYLE_BOLD;
            else if (mx < gx + 75)  app->editor.text_style ^= AIM_TEXT_STYLE_ITALIC;
            else if (mx < gx + 113) app->editor.text_style ^= AIM_TEXT_STYLE_UNDERLINE;
            else                    app->editor.text_style ^= AIM_TEXT_STYLE_OUTLINE;
            draw_tool_options_area(app);
            amiga_panels_live_update_text(app);
        } else if (my >= oy + 126 && my <= oy + 146) {
            if (mx < gx + 76) {
                app->tools_drag_slider = 2;
                apply_tools_slider(app, 2, mx, gx);
            } else {
                app->tools_drag_slider = 3;
                apply_tools_slider(app, 3, mx, gx);
            }
        } else if (my >= oy + 150 && my < oy + 170 && app->editor.doc) {
            AimLayer *act_l = aim_doc_active_layer(app->editor.doc);
            if (act_l && act_l->is_text_layer && !app->text_place_new) {
                if (mx < gx + 50) {
                    app->text_edit_active = !app->text_edit_active;
                    app->text_edit_undo_saved = FALSE;
                    if (app->text_edit_active) {
                        app->text_caret_pos = (int32_t)strlen(act_l->text_string);
                        if (app->win_canvas) ActivateWindow(app->win_canvas);
                    }
                    draw_tool_options_area(app);
                    amiga_canvas_redraw_all(app);
                } else if (mx < gx + 102) {
                    app->text_edit_active = FALSE;
                    app->text_place_new = TRUE;
                    amiga_panels_reset_new_text_defaults(app);
                    draw_tool_options_area(app);
                    amiga_canvas_redraw_all(app);
                } else {
                    app->text_edit_active = FALSE;
                    aim_doc_undo_begin_snapshot(app->editor.doc, "Rasterize Text");
                    aim_layer_rasterize(act_l);
                    aim_doc_undo_commit(app->editor.doc);
                    amiga_panels_sync_layers(app);
                    draw_tool_options_area(app);
                    amiga_canvas_redraw_all(app);
                }
            }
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
    } else if (app->active_opt_group == AOG_PEN) {
        if (my >= oy + 48 && my < oy + 66) {
            app->editor.path_closed = !app->editor.path_closed;
            draw_tool_options_area(app);
            amiga_canvas_redraw_all(app);
        } else if (my >= oy + 74 && my < oy + 94) {
            if (mx < gx + 72) {
                if (aim_editor_path_stroke(&app->editor)) {
                    amiga_panels_draw_layers(app);
                    amiga_canvas_redraw_all(app);
                }
            } else if (mx >= gx + 80) {
                if (aim_editor_path_to_selection(&app->editor)) {
                    amiga_canvas_redraw_all(app);
                }
            }
        } else if (my >= oy + 100 && my < oy + 120) {
            aim_editor_path_clear(&app->editor);
            draw_tool_options_area(app);
            amiga_canvas_redraw_all(app);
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
    } else if (app->active_opt_group == AOG_MEASURE) {
        if (my >= oy + 68 && my < oy + 88) {
            app->editor.measure_active = FALSE;
            draw_tool_options_area(app);
            amiga_canvas_redraw_all(app);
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
        if (app->prefs.live_drag_preview) {
            amiga_canvas_flush_dirty_interactive(app, TRUE);
        }
        char olbl[40];
        snprintf(olbl, sizeof(olbl), "Layer Opacity: %ld%%", (long)((op * 100 + 127) / 255));
        ui_draw_slider(app->win_layers->RPort, lx, opac_y, 226, olbl, op, 0, 255);
    }
}

static void apply_layer_scroll_drag(AmigaApp *app, WORD my, int32_t list_y,
                                    int32_t list_h, int32_t vis_rows) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    int32_t vis_lidx[AIM_MAX_LAYERS];
    int32_t vis_count = build_visible_layer_rows(doc, vis_lidx);
    int32_t max_scroll = vis_count - vis_rows;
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
        if (app->layers_drag_from >= 0) {
            int32_t from = app->layers_drag_from;
            int32_t to   = app->layers_drag_to;
            BOOL moved   = app->layers_drag_moved;
            app->layers_drag_from = -1;
            app->layers_drag_to = -1;
            app->layers_drag_moved = FALSE;
            if (moved && to >= 0 && to != from) {
                if (aim_doc_move_layer(doc, from, to)) {
                    amiga_canvas_flush_dirty(app);
                }
            }
            amiga_panels_sync_layers(app);
            return;
        }
        if (app->layers_drag_opac || app->layers_drag_scroll) {
            BOOL was_opac = app->layers_drag_opac;
            app->layers_drag_opac = FALSE;
            app->layers_drag_scroll = FALSE;
            if (was_opac) {
                amiga_canvas_refine_draft(app);
                amiga_canvas_flush_dirty(app);
                amiga_panels_draw_layers(app);
                amiga_defer_thumbs(app, FALSE, TRUE);
            } else {
                amiga_panels_draw_layers(app);
            }
        }
        return;
    }

    if (cl == IDCMP_MOUSEMOVE) {
        if (app->layers_drag_from >= 0) {
            int32_t vis_lidx[AIM_MAX_LAYERS];
            int32_t vis_count = build_visible_layer_rows(doc, vis_lidx);
            if (vis_count > 0) {
                int32_t max_scroll = vis_count - vis_rows;
                if (max_scroll < 0) max_scroll = 0;
                if (my < list_y && app->layer_scroll > 0) {
                    app->layer_scroll--;
                } else if (my >= list_y + list_h && app->layer_scroll < max_scroll) {
                    app->layer_scroll++;
                }
                int32_t row = (my - list_y) / LAYER_ROW_H;
                if (row < 0) row = 0;
                if (row >= vis_rows) row = vis_rows - 1;
                int32_t vpos = app->layer_scroll + row;
                if (vpos < 0) vpos = 0;
                if (vpos >= vis_count) vpos = vis_count - 1;
                int32_t tgt = vis_lidx[vpos];
                if (tgt != app->layers_drag_to) {
                    app->layers_drag_to = tgt;
                    app->layers_drag_moved = TRUE;
                    amiga_panels_draw_layers(app);
                }
            }
            return;
        }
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

    /* Custom Thumbnail Layer List click + Drag-and-Drop reorder */
    if (mx >= lx && mx < lx + list_w && my >= list_y && my < list_y + list_h) {
        int32_t vis_lidx[AIM_MAX_LAYERS];
        int32_t vis_count = build_visible_layer_rows(doc, vis_lidx);
        int32_t row = (my - list_y) / LAYER_ROW_H;
        int32_t vpos = app->layer_scroll + row;
        if (vpos >= 0 && vpos < vis_count) {
            int32_t lidx = vis_lidx[vpos];
            AimLayer *clicked = doc->layers[lidx];
            if (mx < lx + 18) {
                aim_doc_set_layer_visible(doc, lidx, !clicked->visible);
                amiga_canvas_flush_dirty(app);
                amiga_panels_sync_layers(app);
            } else if (clicked->is_group && mx >= lx + 18 && mx < lx + 46) {
                aim_doc_toggle_group_collapse(doc, lidx);
                amiga_panels_sync_layers(app);
            } else if (clicked->adj_kind != AIM_ADJ_NONE && mx >= lx + 18 && mx < lx + 56) {
                doc->active_layer = lidx;
                amiga_panels_sync_layers(app);
                amiga_dialog_edit_adjustment(app);
            } else {
                doc->active_layer = lidx;
                app->layers_drag_from = lidx;
                app->layers_drag_to = lidx;
                app->layers_drag_moved = FALSE;
                if (app->editor.active_tool == AIM_TOOL_TEXT) {
                    if (clicked->is_text_layer) {
                        amiga_panels_sync_text_from_layer(app, FALSE);
                    } else {
                        app->text_edit_active = FALSE;
                        if (app->text_from_existing_layer) {
                            amiga_panels_reset_new_text_defaults(app);
                        }
                    }
                    draw_tool_options_area(app);
                    amiga_canvas_redraw_all(app);
                }
                /* Draw immediately without touching GadTools STRING gadget while dragging */
                amiga_panels_draw_layers(app);
                amiga_canvas_update_title(app);
            }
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
            amiga_panels_live_update_text(app);
        }
    } else if (id == GID_LAYER_NAME) {
        struct StringInfo *si = (struct StringInfo *)gad->SpecialInfo;
        if (si && si->Buffer && si->Buffer[0]) {
            aim_doc_rename_layer(doc, doc->active_layer, (const char *)si->Buffer);
            amiga_panels_sync_layers(app);
        }
    }
}
