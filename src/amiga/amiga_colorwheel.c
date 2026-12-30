/*
 * amiga_colorwheel.c — Custom 24-bit RTG HSV Color Wheel & Swatches Window.
 *
 * Renders a smooth anti-aliased HSV wheel + Value bar directly through
 * CyberGraphX WritePixelArray(..., RECTFMT_RGBA), plus overlapping FG/BG
 * swatches and 8 user-customizable swatches (Shift-click to store FG).
 */

#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <devices/inputevent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase       *GfxBase;
extern struct Library       *CyberGfxBase;

#define CW_SIZE   104
#define VB_W      18
#define VB_H      104
#define SW_W      18
#define SW_H      15

static void cw_layout(AmigaApp *app, int32_t *wx, int32_t *wy, int32_t *vx, int32_t *vy,
                      int32_t *fgx, int32_t *fgy, int32_t *swx, int32_t *swy) {
    int32_t bl = app->win_color ? app->win_color->BorderLeft : app->screen->WBorLeft;
    int32_t bt = app->win_color ? app->win_color->BorderTop  : (app->screen->WBorTop + 10);
    *wx  = bl + 10;
    *wy  = bt + 8;
    *vx  = *wx + CW_SIZE + 12;
    *vy  = *wy;
    *fgx = *wx;
    *fgy = *wy + CW_SIZE + 10;
    *swx = *wx;
    *swy = *fgy + 34;
}

BOOL amiga_colorwheel_open(AmigaApp *app) {
    app->wheel_buf = (AimPixel *)malloc((size_t)CW_SIZE * (size_t)CW_SIZE * sizeof(AimPixel));
    app->vbar_buf  = (AimPixel *)malloc((size_t)VB_W * (size_t)VB_H * sizeof(AimPixel));
    if (!app->wheel_buf || !app->vbar_buf) {
        amiga_colorwheel_close(app);
        return FALSE;
    }
    app->wheel_cached_val = -1;
    app->vbar_cached_h    = -1;
    app->vbar_cached_s    = -1;

    int32_t left = app->prefs.win_color.x;
    int32_t top  = app->win_tools
                   ? (app->win_tools->TopEdge + app->win_tools->Height + 4)
                   : app->prefs.win_color.y;
    int32_t ww   = 186;
    int32_t wh   = app->screen->WBorTop + app->screen->Font->ta_YSize + 190;
    if (top + wh > app->screen->Height) top = app->screen->Height - wh;
    if (top < app->screen->BarHeight)   top = app->screen->BarHeight + 2;
    if (left < 0) left = 4;

    app->win_color = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         left,
        WA_Top,          top,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Color Wheel",
        WA_Flags,        WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_SMART_REFRESH |
                         WFLG_REPORTMOUSE | WFLG_NEWLOOKMENUS,
        WA_IDCMP,        0L,
        TAG_DONE);

    if (!app->win_color) {
        amiga_colorwheel_close(app);
        return FALSE;
    }

    app->win_color->UserPort = app->shared_port;
    ModifyIDCMP(app->win_color,
        IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_REFRESHWINDOW | IDCMP_MENUPICK | IDCMP_RAWKEY);
    amiga_colorwheel_redraw(app);
    return TRUE;
}

void amiga_colorwheel_close(AmigaApp *app) {
    if (app->win_color) {
        ClearMenuStrip(app->win_color);
        amiga_safe_close_window(app->win_color);
        app->win_color = NULL;
    }
    free(app->wheel_buf);
    free(app->vbar_buf);
    app->wheel_buf = NULL;
    app->vbar_buf  = NULL;
}

void amiga_colorwheel_redraw(AmigaApp *app) {
    struct Window *win = app->win_color;
    if (!win || !app->wheel_buf || !app->vbar_buf) return;
    struct RastPort *rp = win->RPort;

    int32_t iw = win->Width - win->BorderLeft - win->BorderRight;
    int32_t ih = win->Height - win->BorderTop - win->BorderBottom;
    if (iw > 0 && ih > 0) {
        FillPixelArray(rp, (UWORD)win->BorderLeft, (UWORD)win->BorderTop,
                       (UWORD)iw, (UWORD)ih, AIM_UI_BG);
    }

    int32_t wx, wy, vx, vy, fgx, fgy, swx, swy;
    cw_layout(app, &wx, &wy, &vx, &vy, &fgx, &fgy, &swx, &swy);

    /* Always render Hue/Sat wheel at full Value (255) so the spectrum stays
     * visible even when pure Black (#000000) is selected! */
    if (app->wheel_cached_val != 255) {
        AimPixel bgp = aim_rgba((uint8_t)((AIM_UI_BG >> 16) & 0xFF),
                                (uint8_t)((AIM_UI_BG >> 8)  & 0xFF),
                                (uint8_t)(AIM_UI_BG & 0xFF), 255);
        aim_widget_render_color_wheel(app->wheel_buf, CW_SIZE, 255, bgp);
        app->wheel_cached_val = 255;
    }
    WritePixelArray((APTR)app->wheel_buf, 0, 0, (UWORD)(CW_SIZE * sizeof(AimPixel)),
                    rp, (UWORD)wx, (UWORD)wy, CW_SIZE, CW_SIZE, RECTFMT_RGBA);

    /* Draw wheel crosshair at current Hue/Sat */
    int32_t cx, cy;
    aim_widget_color_wheel_pos(app->editor.fg_hue, app->editor.fg_sat, CW_SIZE, &cx, &cy);
    FillPixelArray(rp, (UWORD)(wx + cx - 3), (UWORD)(wy + cy - 3), 7, 7, 0xFF101218UL);
    FillPixelArray(rp, (UWORD)(wx + cx - 2), (UWORD)(wy + cy - 2), 5, 5, 0xFFFFFFFFUL);
    ULONG fg_argb = 0xFF000000UL | ((ULONG)app->editor.fg_color.r << 16) |
                    ((ULONG)app->editor.fg_color.g << 8) | app->editor.fg_color.b;
    FillPixelArray(rp, (UWORD)(wx + cx - 1), (UWORD)(wy + cy - 1), 3, 3, fg_argb);

    /* Re-render Value bar when Hue or Sat changes */
    if (app->vbar_cached_h != app->editor.fg_hue || app->vbar_cached_s != (int32_t)app->editor.fg_sat) {
        aim_widget_render_value_bar(app->vbar_buf, VB_W, VB_H,
                                    app->editor.fg_hue, app->editor.fg_sat);
        app->vbar_cached_h = app->editor.fg_hue;
        app->vbar_cached_s = (int32_t)app->editor.fg_sat;
    }
    WritePixelArray((APTR)app->vbar_buf, 0, 0, (UWORD)(VB_W * sizeof(AimPixel)),
                    rp, (UWORD)vx, (UWORD)vy, VB_W, VB_H, RECTFMT_RGBA);

    /* Value bar pointer */
    int32_t vmy = vy + ((255 - (int32_t)app->editor.fg_val) * (VB_H - 1)) / 255;
    FillPixelArray(rp, (UWORD)(vx - 2), (UWORD)(vmy - 1), (UWORD)(VB_W + 4), 3, 0xFFFFFFFFUL);
    FillPixelArray(rp, (UWORD)vx, (UWORD)vmy, VB_W, 1, 0xFF101218UL);

    /* Overlapping BG & FG swatches (click to swap FG/BG) */
    ULONG bg_argb = 0xFF000000UL | ((ULONG)app->editor.bg_color.r << 16) |
                    ((ULONG)app->editor.bg_color.g << 8) | app->editor.bg_color.b;
    FillPixelArray(rp, (UWORD)(fgx + 24), (UWORD)(fgy + 6), 32, 20, 0xFF181A22UL);
    FillPixelArray(rp, (UWORD)(fgx + 25), (UWORD)(fgy + 7), 30, 18, bg_argb);
    FillPixelArray(rp, (UWORD)fgx,        (UWORD)fgy,       34, 22, 0xFFFFFFFFUL);
    FillPixelArray(rp, (UWORD)(fgx + 1),  (UWORD)(fgy + 1), 32, 20, fg_argb);

    /* Mini Black/White Reset button (classic overlapping B/W icon) */
    int32_t rx = fgx + 60;
    FillPixelArray(rp, (UWORD)rx,      (UWORD)fgy,       24, 22, AIM_UI_CTRL);
    FillPixelArray(rp, (UWORD)rx,      (UWORD)fgy,       24, 1,  AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)rx,      (UWORD)fgy,       1,  22, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)rx,      (UWORD)(fgy + 21),24, 1,  AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)(rx + 23),(UWORD)fgy,      1,  22, AIM_UI_CTRL_LO);
    /* Mini white BG square (bottom-right) + mini black FG square (top-left) */
    FillPixelArray(rp, (UWORD)(rx + 9), (UWORD)(fgy + 8), 11, 10, 0xFF181A22UL);
    FillPixelArray(rp, (UWORD)(rx + 10),(UWORD)(fgy + 9), 9,  8,  0xFFFFFFFFUL);
    FillPixelArray(rp, (UWORD)(rx + 4), (UWORD)(fgy + 4), 11, 10, 0xFFFFFFFFUL);
    FillPixelArray(rp, (UWORD)(rx + 5), (UWORD)(fgy + 5), 9,  8,  0xFF000000UL);

    /* Hex readout box (click also swaps FG/BG) */
    FillPixelArray(rp, (UWORD)(fgx + 88), (UWORD)fgy, 64, 22, AIM_UI_CTRL);
    FillPixelArray(rp, (UWORD)(fgx + 88), (UWORD)fgy, 64, 1,  AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)(fgx + 88), (UWORD)(fgy + 21), 64, 1, AIM_UI_CTRL_LO);
    char hex[16];
    snprintf(hex, sizeof(hex), "#%02X%02X%02X",
             app->editor.fg_color.r, app->editor.fg_color.g, app->editor.fg_color.b);
    SetAPen(rp, AIM_UI_TEXT_PEN);
    SetDrMd(rp, JAM1);
    Move(rp, (WORD)(fgx + 92), (WORD)(fgy + 14));
    Text(rp, (STRPTR)hex, (ULONG)strlen(hex));

    /* 8 custom user swatches (row of 8: click=pick, Shift-click=store FG) */
    for (int i = 0; i < AIM_SWATCH_COUNT; i++) {
        int32_t sx = swx + (i % 8) * 19;
        int32_t sy = swy;
        AimPixel sw = app->editor.swatches[i];
        ULONG sc = 0xFF000000UL | ((ULONG)sw.r << 16) | ((ULONG)sw.g << 8) | sw.b;
        FillPixelArray(rp, (UWORD)sx, (UWORD)sy, 17, SW_H, 0xFF1A1C24UL);
        FillPixelArray(rp, (UWORD)(sx + 1), (UWORD)(sy + 1), 15, SW_H - 2, sc);
    }
}

static void apply_wheel_pick(AmigaApp *app, int32_t mx, int32_t my, int32_t wx, int32_t wy) {
    /* If picking a hue from pure black, automatically lift Value to 255 so the chosen color is immediately active */
    uint8_t pick_val = (app->editor.fg_val == 0) ? 255 : app->editor.fg_val;
    if (aim_widget_color_wheel_pick(mx - wx, my - wy, CW_SIZE, pick_val,
                                    &app->editor.fg_hue, &app->editor.fg_sat, &app->editor.fg_color)) {
        app->editor.fg_val = pick_val;
        amiga_colorwheel_redraw(app);
    }
}

static void apply_vbar_pick(AmigaApp *app, int32_t my, int32_t vy) {
    int32_t t = my - vy;
    if (t < 0) t = 0;
    if (t >= VB_H) t = VB_H - 1;
    app->editor.fg_val = (uint8_t)(255 - (t * 255) / (VB_H - 1));
    app->editor.fg_color = aim_hsv_to_rgb(app->editor.fg_hue, app->editor.fg_sat, app->editor.fg_val);
    amiga_colorwheel_redraw(app);
}

void amiga_colorwheel_handle_mouse(AmigaApp *app, ULONG cl, UWORD code, UWORD qual, WORD mx, WORD my) {
    int32_t wx, wy, vx, vy, fgx, fgy, swx, swy;
    cw_layout(app, &wx, &wy, &vx, &vy, &fgx, &fgy, &swx, &swy);

    if (cl == IDCMP_MOUSEBUTTONS) {
        if (code == SELECTDOWN) {
            if (mx >= wx && mx < wx + CW_SIZE && my >= wy && my < wy + CW_SIZE) {
                app->color_drag_part = 1;
                apply_wheel_pick(app, mx, my, wx, wy);
            } else if (mx >= vx - 4 && mx < vx + VB_W + 4 && my >= vy && my < vy + VB_H) {
                app->color_drag_part = 2;
                apply_vbar_pick(app, my, vy);
            } else if (mx >= fgx + 60 && mx < fgx + 84 && my >= fgy && my < fgy + 22) {
                aim_editor_reset_colors(&app->editor);
                amiga_colorwheel_redraw(app);
                amiga_panels_live_update_text(app);
            } else if (mx >= fgx && mx < fgx + 152 && my >= fgy && my < fgy + 26) {
                aim_editor_swap_colors(&app->editor);
                amiga_colorwheel_redraw(app);
                amiga_panels_live_update_text(app);
            } else if (mx >= swx && my >= swy && my < swy + SW_H) {
                int32_t idx = (mx - swx) / 19;
                if (idx >= 0 && idx < AIM_SWATCH_COUNT) {
                    bool shift = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
                    if (shift) {
                        app->editor.swatches[idx] = app->editor.fg_color;
                        app->prefs.swatches[idx]  = app->editor.fg_color;
                    } else {
                        app->editor.fg_color = app->editor.swatches[idx];
                        aim_rgb_to_hsv(app->editor.fg_color, &app->editor.fg_hue,
                                       &app->editor.fg_sat, &app->editor.fg_val);
                        amiga_panels_live_update_text(app);
                    }
                    amiga_colorwheel_redraw(app);
                }
            }
        } else if (code == SELECTUP) {
            if (app->color_drag_part) {
                app->color_drag_part = 0;
                amiga_panels_live_update_text(app);
            }
        }
    } else if (cl == IDCMP_MOUSEMOVE && app->color_drag_part) {
        if (app->color_drag_part == 1) apply_wheel_pick(app, mx, my, wx, wy);
        else if (app->color_drag_part == 2) apply_vbar_pick(app, my, vy);
    }
}
