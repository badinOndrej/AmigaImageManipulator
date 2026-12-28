#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <graphics/gfxmacros.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase *GfxBase;
extern struct Library *CyberGfxBase;

void amiga_canvas_update_title(AmigaApp *app) {
    if (!app || !app->win_canvas || !app->editor.doc) return;
    AimDocument *doc = app->editor.doc;
    const AimMathOps *ops = aim_math_get();
    AimLayer *act = aim_doc_active_layer(doc);
    const char *target = (act && act->editing_mask && act->mask) ? " [MASK]" : "";
    snprintf(app->canvas_title, sizeof(app->canvas_title),
             "AIM: %.36s (%ldx%ld) %ld%% | %s | %s%s",
             doc->filename, (long)doc->width, (long)doc->height,
             (long)app->editor.zoom_pct,
             ops->is_fpu ? "FPU" : "INT",
             aim_tool_name(app->editor.active_tool),
             target);
    SetWindowTitles(app->win_canvas, (STRPTR)app->canvas_title, (STRPTR)~0);
}

BOOL amiga_canvas_open(AmigaApp *app) {
    int32_t left = app->prefs.win_canvas.x;
    int32_t top  = app->prefs.win_canvas.y;
    int32_t avail_w = app->screen->Width - left - 256;
    int32_t avail_h = app->screen->Height - top - 8;
    if (avail_w < 320) avail_w = 320;
    if (avail_h < 240) avail_h = 240;

    int32_t win_w = app->prefs.win_canvas.w > 200 ? app->prefs.win_canvas.w : 520;
    int32_t win_h = app->prefs.win_canvas.h > 160 ? app->prefs.win_canvas.h : 400;
    if (win_w > avail_w) win_w = avail_w;
    if (win_h > avail_h) win_h = avail_h;
    if (top < app->screen->BarHeight) top = app->screen->BarHeight + 2;

    /* Setup classic Amiga window-border horizontal & vertical PROPGADGET scrollbars */
    memset(&app->gad_hscroll, 0, sizeof(app->gad_hscroll));
    memset(&app->gad_vscroll, 0, sizeof(app->gad_vscroll));
    memset(&app->prop_hscroll, 0, sizeof(app->prop_hscroll));
    memset(&app->prop_vscroll, 0, sizeof(app->prop_vscroll));
    memset(&app->img_hscroll, 0, sizeof(app->img_hscroll));
    memset(&app->img_vscroll, 0, sizeof(app->img_vscroll));

    app->prop_hscroll.Flags    = AUTOKNOB | FREEHORIZ | PROPNEWLOOK;
    app->prop_hscroll.HorizBody = MAXBODY;
    app->gad_hscroll.LeftEdge   = 4;
    app->gad_hscroll.TopEdge    = -8;
    app->gad_hscroll.Width      = -26;
    app->gad_hscroll.Height     = 7;
    app->gad_hscroll.Flags      = GFLG_RELBOTTOM | GFLG_RELWIDTH;
    app->gad_hscroll.Activation = GACT_RELVERIFY | GACT_IMMEDIATE | GACT_BOTTOMBORDER;
    app->gad_hscroll.GadgetType = GTYP_PROPGADGET;
    app->gad_hscroll.GadgetRender = (APTR)&app->img_hscroll;
    app->gad_hscroll.SpecialInfo  = (APTR)&app->prop_hscroll;
    app->gad_hscroll.GadgetID     = GID_CANVAS_HSCROLL;
    app->gad_hscroll.NextGadget   = &app->gad_vscroll;

    app->prop_vscroll.Flags    = AUTOKNOB | FREEVERT | PROPNEWLOOK;
    app->prop_vscroll.VertBody = MAXBODY;
    app->gad_vscroll.LeftEdge   = -14;
    app->gad_vscroll.TopEdge    = (WORD)(app->screen->WBorTop + app->screen->Font->ta_YSize + 4);
    app->gad_vscroll.Width      = 11;
    app->gad_vscroll.Height     = (WORD)(-(app->screen->WBorTop + app->screen->Font->ta_YSize + 18));
    app->gad_vscroll.Flags      = GFLG_RELRIGHT | GFLG_RELHEIGHT;
    app->gad_vscroll.Activation = GACT_RELVERIFY | GACT_IMMEDIATE | GACT_RIGHTBORDER;
    app->gad_vscroll.GadgetType = GTYP_PROPGADGET;
    app->gad_vscroll.GadgetRender = (APTR)&app->img_vscroll;
    app->gad_vscroll.SpecialInfo  = (APTR)&app->prop_vscroll;
    app->gad_vscroll.GadgetID     = GID_CANVAS_VSCROLL;

    app->win_canvas = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,          left,
        WA_Top,           top,
        WA_Width,         win_w,
        WA_Height,        win_h,
        WA_MinWidth,      220,
        WA_MinHeight,     180,
        WA_MaxWidth,      app->screen->Width,
        WA_MaxHeight,     app->screen->Height,
        WA_Title,         (ULONG)"AIM Canvas",
        WA_Gadgets,       (ULONG)&app->gad_hscroll,
        WA_Flags,         WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_CLOSEGADGET |
                          WFLG_SIZEGADGET | WFLG_SIZEBBOTTOM | WFLG_SIZEBRIGHT |
                          WFLG_ACTIVATE | WFLG_SMART_REFRESH |
                          WFLG_REPORTMOUSE | WFLG_NEWLOOKMENUS,
        WA_IDCMP,         0L,
        TAG_DONE);

    if (!app->win_canvas) return FALSE;

    app->win_canvas->UserPort = app->shared_port;
    ModifyIDCMP(app->win_canvas,
        IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_NEWSIZE |
        IDCMP_INACTIVEWINDOW | IDCMP_GADGETUP | IDCMP_GADGETDOWN |
        IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY | IDCMP_MENUPICK);

    amiga_canvas_sync_scrollbars(app);
    amiga_canvas_update_title(app);
    return TRUE;
}

void amiga_canvas_sync_scrollbars(AmigaApp *app) {
    struct Window *win = app->win_canvas;
    AimDocument *doc = app->editor.doc;
    if (!win || !doc) return;

    int32_t iw = win->Width - win->BorderLeft - win->BorderRight;
    int32_t ih = win->Height - win->BorderTop - win->BorderBottom;
    int32_t dw = (doc->width * app->editor.zoom_pct) / 100;
    int32_t dh = (doc->height * app->editor.zoom_pct) / 100;
    if (iw < 1) iw = 1;
    if (ih < 1) ih = 1;
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;

    UWORD hbody = (dw <= iw) ? MAXBODY : (UWORD)(((ULONG)iw * MAXBODY) / (ULONG)dw);
    UWORD vbody = (dh <= ih) ? MAXBODY : (UWORD)(((ULONG)ih * MAXBODY) / (ULONG)dh);
    int32_t max_hx = dw > iw ? (dw - iw) : 0;
    int32_t max_hy = dh > ih ? (dh - ih) : 0;
    int32_t cur_hx = -app->editor.pan_x;
    int32_t cur_hy = -app->editor.pan_y;
    if (cur_hx < 0) cur_hx = 0;
    if (cur_hx > max_hx) cur_hx = max_hx;
    if (cur_hy < 0) cur_hy = 0;
    if (cur_hy > max_hy) cur_hy = max_hy;

    UWORD hpot = (max_hx > 0) ? (UWORD)(((ULONG)cur_hx * MAXPOT) / (ULONG)max_hx) : 0;
    UWORD vpot = (max_hy > 0) ? (UWORD)(((ULONG)cur_hy * MAXPOT) / (ULONG)max_hy) : 0;

    NewModifyProp(&app->gad_hscroll, win, NULL,
                  app->prop_hscroll.Flags, hpot, 0, hbody, MAXBODY, 1);
    NewModifyProp(&app->gad_vscroll, win, NULL,
                  app->prop_vscroll.Flags, 0, vpot, MAXBODY, vbody, 1);
}

void amiga_canvas_handle_scrollbar(AmigaApp *app, UWORD gid) {
    struct Window *win = app->win_canvas;
    AimDocument *doc = app->editor.doc;
    if (!win || !doc) return;

    int32_t iw = win->Width - win->BorderLeft - win->BorderRight;
    int32_t ih = win->Height - win->BorderTop - win->BorderBottom;
    int32_t dw = (doc->width * app->editor.zoom_pct) / 100;
    int32_t dh = (doc->height * app->editor.zoom_pct) / 100;

    if (gid == GID_CANVAS_HSCROLL) {
        int32_t max_hx = dw > iw ? (dw - iw) : 0;
        app->editor.pan_x = -(int32_t)(((ULONG)app->prop_hscroll.HorizPot * (ULONG)max_hx) / MAXPOT);
    } else if (gid == GID_CANVAS_VSCROLL) {
        int32_t max_hy = dh > ih ? (dh - ih) : 0;
        app->editor.pan_y = -(int32_t)(((ULONG)app->prop_vscroll.VertPot * (ULONG)max_hy) / MAXPOT);
    }
    amiga_canvas_redraw_all(app);
}

void amiga_canvas_close(AmigaApp *app) {
    if (app->win_canvas) {
        ClearMenuStrip(app->win_canvas);
        amiga_safe_close_window(app->win_canvas);
        app->win_canvas = NULL;
    }
    free(app->scanline_buf);
    app->scanline_buf = NULL;
    app->scanline_cap = 0;
    free(app->zoom_x_lut);
    app->zoom_x_lut = NULL;
    app->zoom_x_cap = 0;
}

static void draw_selection_overlay(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    struct Window *win = app->win_canvas;
    if (!doc || !win) return;

    int32_t ox = win->BorderLeft;
    int32_t oy = win->BorderTop;
    int32_t max_x = win->Width - win->BorderRight - 1;
    int32_t max_y = win->Height - win->BorderBottom - 1;
    struct RastPort *rp = win->RPort;

    /* Live lasso polyline while dragging */
    if (app->editor.dragging && app->editor.active_tool == AIM_TOOL_LASSO &&
        app->editor.lasso_pts && app->editor.lasso_count >= 2) {
        SetDrMd(rp, COMPLEMENT);
        SetDrPt(rp, 0xAAAA);
        int32_t vx, vy;
        aim_editor_doc_to_view(&app->editor, app->editor.lasso_pts[0].x,
                               app->editor.lasso_pts[0].y, &vx, &vy);
        Move(rp, ox + vx, oy + vy);
        for (int32_t i = 1; i < app->editor.lasso_count; i++) {
            aim_editor_doc_to_view(&app->editor, app->editor.lasso_pts[i].x,
                                   app->editor.lasso_pts[i].y, &vx, &vy);
            if (ox + vx >= ox && oy + vy >= oy && ox + vx <= max_x && oy + vy <= max_y) {
                Draw(rp, ox + vx, oy + vy);
            }
        }
        SetDrPt(rp, 0xFFFF);
        SetDrMd(rp, JAM1);
        return;
    }

    if (!doc->has_selection || !doc->sel_mask || aim_rect_empty(doc->selection)) return;

    /* Trace non-rectangular boundary pixels from doc->sel_mask (dashed COMPLEMENT) */
    SetDrMd(rp, COMPLEMENT);
    AimRect s = doc->selection;
    for (int32_t y = s.y; y < s.y + s.h; y++) {
        const uint8_t *row = doc->sel_mask + (size_t)y * (size_t)doc->width;
        for (int32_t x = s.x; x < s.x + s.w; x++) {
            if (row[x] < 128) continue;
            bool edge = (x == 0 || row[x - 1] < 128) ||
                        (x + 1 >= doc->width || row[x + 1] < 128) ||
                        (y == 0 || doc->sel_mask[(size_t)(y - 1) * (size_t)doc->width + (size_t)x] < 128) ||
                        (y + 1 >= doc->height || doc->sel_mask[(size_t)(y + 1) * (size_t)doc->width + (size_t)x] < 128);
            if (edge && (((x + y) & 3) < 2)) {
                int32_t vx, vy;
                aim_editor_doc_to_view(&app->editor, x, y, &vx, &vy);
                int32_t sx = ox + vx, sy = oy + vy;
                if (sx >= ox && sy >= oy && sx <= max_x && sy <= max_y) {
                    WritePixel(rp, (WORD)sx, (WORD)sy);
                }
            }
        }
    }
    SetDrMd(rp, JAM1);
}

#define ZOOM_STRIP_ROWS 16

static void blit_doc_rect(AmigaApp *app, AimRect r) {
    struct Window *win = app->win_canvas;
    AimDocument *doc = app->editor.doc;
    if (!win || !doc || aim_rect_empty(r)) return;

    int32_t inner_w = win->Width - win->BorderLeft - win->BorderRight;
    int32_t inner_h = win->Height - win->BorderTop - win->BorderBottom;
    if (inner_w <= 0 || inner_h <= 0) return;

    int32_t zoom = app->editor.zoom_pct;

    /* 1:1 blit: single CyberGraphX/Picasso96 WritePixelArray call */
    if (zoom == 100) {
        int32_t dst_x = r.x + app->editor.pan_x;
        int32_t dst_y = r.y + app->editor.pan_y;
        int32_t src_x = r.x;
        int32_t src_y = r.y;
        int32_t bw = r.w;
        int32_t bh = r.h;

        if (dst_x < 0) { src_x -= dst_x; bw += dst_x; dst_x = 0; }
        if (dst_y < 0) { src_y -= dst_y; bh += dst_y; dst_y = 0; }
        if (dst_x + bw > inner_w) bw = inner_w - dst_x;
        if (dst_y + bh > inner_h) bh = inner_h - dst_y;
        if (bw <= 0 || bh <= 0) return;

        WritePixelArray((APTR)doc->display,
                        (UWORD)src_x, (UWORD)src_y,
                        (UWORD)(doc->width * sizeof(AimPixel)),
                        win->RPort,
                        (UWORD)(win->BorderLeft + dst_x),
                        (UWORD)(win->BorderTop + dst_y),
                        (UWORD)bw, (UWORD)bh,
                        RECTFMT_RGBA);
        return;
    }

    /* Fast zoomed blit: precomputed X lookup table + 16-row batched WritePixelArray */
    int32_t vx0, vy0, vx1, vy1;
    aim_editor_doc_to_view(&app->editor, r.x, r.y, &vx0, &vy0);
    aim_editor_doc_to_view(&app->editor, r.x + r.w, r.y + r.h, &vx1, &vy1);
    if (vx0 < 0) vx0 = 0;
    if (vy0 < 0) vy0 = 0;
    if (vx1 > inner_w) vx1 = inner_w;
    if (vy1 > inner_h) vy1 = inner_h;
    int32_t bw = vx1 - vx0;
    int32_t bh = vy1 - vy0;
    if (bw <= 0 || bh <= 0) return;

    int32_t need_px = bw * ZOOM_STRIP_ROWS;
    if (app->scanline_cap < need_px) {
        free(app->scanline_buf);
        app->scanline_buf = (AimPixel *)malloc((size_t)need_px * sizeof(AimPixel));
        app->scanline_cap = app->scanline_buf ? need_px : 0;
    }
    if (app->zoom_x_cap < bw) {
        free(app->zoom_x_lut);
        app->zoom_x_lut = (int32_t *)malloc((size_t)bw * sizeof(int32_t));
        app->zoom_x_cap = app->zoom_x_lut ? bw : 0;
    }
    if (!app->scanline_buf || !app->zoom_x_lut) return;

    /* Precompute source doc X index once per column (avoids inner-loop division!) */
    for (int32_t i = 0; i < bw; i++) {
        int32_t dx, dy_u;
        aim_editor_view_to_doc(&app->editor, vx0 + i, vy0, &dx, &dy_u);
        if (dx < 0) dx = 0;
        if (dx >= doc->width) dx = doc->width - 1;
        app->zoom_x_lut[i] = dx;
    }

    const int32_t *xlut = app->zoom_x_lut;
    int32_t vy = vy0;
    while (vy < vy1) {
        int32_t strip_start = vy;
        int32_t strip_rows  = 0;
        int32_t prev_dy     = -1;

        while (vy < vy1 && strip_rows < ZOOM_STRIP_ROWS) {
            int32_t dx_u, dy;
            aim_editor_view_to_doc(&app->editor, vx0, vy, &dx_u, &dy);
            if (dy < 0 || dy >= doc->height) {
                if (strip_rows > 0) break;
                vy++;
                strip_start = vy;
                continue;
            }
            AimPixel *drow = app->scanline_buf + (size_t)strip_rows * (size_t)bw;
            if (dy == prev_dy && strip_rows > 0) {
                memcpy(drow, drow - bw, (size_t)bw * sizeof(AimPixel));
            } else {
                const uint32_t *s32 = (const uint32_t *)(doc->display + (size_t)dy * (size_t)doc->width);
                uint32_t *d32 = (uint32_t *)drow;
                for (int32_t i = 0; i < bw; i++) {
                    d32[i] = s32[xlut[i]];
                }
                prev_dy = dy;
            }
            strip_rows++;
            vy++;
        }

        if (strip_rows > 0) {
            WritePixelArray((APTR)app->scanline_buf,
                            0, 0, (UWORD)(bw * sizeof(AimPixel)),
                            win->RPort,
                            (UWORD)(win->BorderLeft + vx0),
                            (UWORD)(win->BorderTop + strip_start),
                            (UWORD)bw, (UWORD)strip_rows,
                            RECTFMT_RGBA);
        }
    }
}

static void draw_circle_outline(struct RastPort *rp, int32_t cx, int32_t cy, int32_t r,
                                int32_t min_x, int32_t min_y, int32_t max_x, int32_t max_y) {
    if (r < 1) return;
    int32_t x = r, y = 0, err = 1 - r;
    while (x >= y) {
        int32_t pts[8][2];
        int n = 0;
        if (y == 0) {
            pts[n][0] = cx + x; pts[n++][1] = cy;
            pts[n][0] = cx - x; pts[n++][1] = cy;
            pts[n][0] = cx;     pts[n++][1] = cy + x;
            pts[n][0] = cx;     pts[n++][1] = cy - x;
        } else if (x == y) {
            pts[n][0] = cx + x; pts[n++][1] = cy + y;
            pts[n][0] = cx - x; pts[n++][1] = cy + y;
            pts[n][0] = cx - x; pts[n++][1] = cy - y;
            pts[n][0] = cx + x; pts[n++][1] = cy - y;
        } else {
            pts[n][0] = cx + x; pts[n++][1] = cy + y;
            pts[n][0] = cx + y; pts[n++][1] = cy + x;
            pts[n][0] = cx - y; pts[n++][1] = cy + x;
            pts[n][0] = cx - x; pts[n++][1] = cy + y;
            pts[n][0] = cx - x; pts[n++][1] = cy - y;
            pts[n][0] = cx - y; pts[n++][1] = cy - x;
            pts[n][0] = cx + y; pts[n++][1] = cy - x;
            pts[n][0] = cx + x; pts[n++][1] = cy - y;
        }
        for (int i = 0; i < n; i++) {
            int32_t px = pts[i][0], py = pts[i][1];
            if (px >= min_x && py >= min_y && px <= max_x && py <= max_y) {
                WritePixel(rp, (WORD)px, (WORD)py);
            }
        }
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

static void draw_ellipse_outline(struct RastPort *rp, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                 int32_t min_x, int32_t min_y, int32_t max_x, int32_t max_y) {
    if (x0 > x1) { int32_t t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int32_t t = y0; y0 = y1; y1 = t; }
    int32_t rx = (x1 - x0) / 2;
    int32_t ry = (y1 - y0) / 2;
    if (rx < 1 || ry < 1) return;
    int32_t cx = (x0 + x1) / 2;
    int32_t cy = (y0 + y1) / 2;

    /* Integer midpoint ellipse outline */
    int64_t rx2 = (int64_t)rx * rx, ry2 = (int64_t)ry * ry;
    int64_t x = 0, y = ry;
    int64_t px = 0, py = 2 * rx2 * y;
    int64_t p = ry2 - rx2 * ry + rx2 / 4;
    while (px < py) {
        int32_t pts[4][2] = { {cx + (int32_t)x, cy + (int32_t)y}, {cx - (int32_t)x, cy + (int32_t)y},
                              {cx + (int32_t)x, cy - (int32_t)y}, {cx - (int32_t)x, cy - (int32_t)y} };
        for (int i = 0; i < 4; i++) {
            if (pts[i][0] >= min_x && pts[i][1] >= min_y && pts[i][0] <= max_x && pts[i][1] <= max_y)
                WritePixel(rp, (WORD)pts[i][0], (WORD)pts[i][1]);
        }
        x++; px += 2 * ry2;
        if (p < 0) p += ry2 + px;
        else { y--; py -= 2 * rx2; p += ry2 + px - py; }
    }
    p = ry2 * (x * 2 + 1) * (x * 2 + 1) / 4 + rx2 * (y - 1) * (y - 1) - rx2 * ry2;
    while (y >= 0) {
        int32_t pts[4][2] = { {cx + (int32_t)x, cy + (int32_t)y}, {cx - (int32_t)x, cy + (int32_t)y},
                              {cx + (int32_t)x, cy - (int32_t)y}, {cx - (int32_t)x, cy - (int32_t)y} };
        for (int i = 0; i < 4; i++) {
            if (pts[i][0] >= min_x && pts[i][1] >= min_y && pts[i][0] <= max_x && pts[i][1] <= max_y)
                WritePixel(rp, (WORD)pts[i][0], (WORD)pts[i][1]);
        }
        y--; py -= 2 * rx2;
        if (p > 0) p += rx2 - py;
        else { x++; px += 2 * ry2; p += rx2 - py + px; }
    }
}

static void xor_live_overlay(AmigaApp *app) {
    struct Window *win = app->win_canvas;
    if (!win) return;
    struct RastPort *rp = win->RPort;
    int32_t min_x = win->BorderLeft;
    int32_t min_y = win->BorderTop;
    int32_t max_x = win->Width - win->BorderRight - 1;
    int32_t max_y = win->Height - win->BorderBottom - 1;
    if (max_x <= min_x || max_y <= min_y) return;

    SetDrMd(rp, COMPLEMENT);

    if (app->ov_rad > 0) {
        draw_circle_outline(rp, app->ov_cx, app->ov_cy, app->ov_rad, min_x, min_y, max_x, max_y);
    }
    if (app->ov_has_clone) {
        int32_t x = app->ov_clone_x, y = app->ov_clone_y;
        if (x - 5 >= min_x && x + 5 <= max_x && y - 5 >= min_y && y + 5 <= max_y) {
            Move(rp, x - 5, y); Draw(rp, x + 5, y);
            Move(rp, x, y - 5); Draw(rp, x, y + 5);
        }
    }
    if (app->ov_has_rb) {
        int32_t x0 = app->ov_x0, y0 = app->ov_y0, x1 = app->ov_x1, y1 = app->ov_y1;
        if (x0 < min_x) x0 = min_x;
        if (x0 > max_x) x0 = max_x;
        if (y0 < min_y) y0 = min_y;
        if (y0 > max_y) y0 = max_y;
        if (x1 < min_x) x1 = min_x;
        if (x1 > max_x) x1 = max_x;
        if (y1 < min_y) y1 = min_y;
        if (y1 > max_y) y1 = max_y;
        SetDrPt(rp, 0xAAAA);
        if (app->ov_rb_tool == AIM_TOOL_LINE || app->ov_rb_tool == AIM_TOOL_GRADIENT) {
            Move(rp, x0, y0); Draw(rp, x1, y1);
            if (app->ov_rb_tool == AIM_TOOL_GRADIENT) {
                SetDrPt(rp, 0xFFFF);
                draw_circle_outline(rp, x0, y0, 4, min_x, min_y, max_x, max_y);
            }
        } else if (app->ov_rb_tool == AIM_TOOL_RECT) {
            Move(rp, x0, y0); Draw(rp, x1, y0); Draw(rp, x1, y1); Draw(rp, x0, y1); Draw(rp, x0, y0);
        } else if (app->ov_rb_tool == AIM_TOOL_ELLIPSE) {
            SetDrPt(rp, 0xFFFF);
            draw_ellipse_outline(rp, x0, y0, x1, y1, min_x, min_y, max_x, max_y);
        }
        SetDrPt(rp, 0xFFFF);
    }

    SetDrMd(rp, JAM1);
}

static void restore_win_patch(AmigaApp *app, int32_t wx0, int32_t wy0, int32_t wx1, int32_t wy1) {
    struct Window *win = app->win_canvas;
    AimDocument *doc = app->editor.doc;
    if (!win || !doc) return;

    int32_t min_x = win->BorderLeft;
    int32_t min_y = win->BorderTop;
    int32_t max_x = win->Width - win->BorderRight - 1;
    int32_t max_y = win->Height - win->BorderBottom - 1;
    if (wx0 < min_x) wx0 = min_x;
    if (wy0 < min_y) wy0 = min_y;
    if (wx1 > max_x) wx1 = max_x;
    if (wy1 > max_y) wy1 = max_y;
    if (wx1 < wx0 || wy1 < wy0) return;

    int32_t vx0 = wx0 - min_x, vy0 = wy0 - min_y;
    int32_t vx1 = wx1 - min_x, vy1 = wy1 - min_y;

    /* Check if the patch touches outside the document area; if so, clear margin first */
    int32_t dvx0, dvy0, dvx1, dvy1;
    aim_editor_doc_to_view(&app->editor, 0, 0, &dvx0, &dvy0);
    aim_editor_doc_to_view(&app->editor, doc->width, doc->height, &dvx1, &dvy1);
    if (vx0 < dvx0 || vy0 < dvy0 || vx1 >= dvx1 || vy1 >= dvy1) {
        FillPixelArray(win->RPort,
                       (UWORD)wx0, (UWORD)wy0,
                       (UWORD)(wx1 - wx0 + 1), (UWORD)(wy1 - wy0 + 1),
                       AIM_UI_WELL);
    }

    int32_t dx0, dy0, dx1, dy1;
    aim_editor_view_to_doc(&app->editor, vx0, vy0, &dx0, &dy0);
    aim_editor_view_to_doc(&app->editor, vx1, vy1, &dx1, &dy1);
    dx0 -= 1; dy0 -= 1; dx1 += 2; dy1 += 2;
    if (dx0 < 0) dx0 = 0;
    if (dy0 < 0) dy0 = 0;
    if (dx1 > doc->width)  dx1 = doc->width;
    if (dy1 > doc->height) dy1 = doc->height;
    if (dx1 > dx0 && dy1 > dy0) {
        blit_doc_rect(app, aim_rect_make(dx0, dy0, dx1 - dx0, dy1 - dy0));
    }
}

static void erase_overlay(AmigaApp *app) {
    if (!app->overlay_drawn) return;
    if (!app->ov_has_rb && app->editor.doc && !app->editor.doc->has_selection) {
        /* Artifact-free clean restore directly from doc->display (avoids any
         * stale XOR arcs from softsprites, menu popups, or RTG refresh) */
        if (app->ov_rad > 0) {
            int32_t pad = app->ov_rad + 1;
            restore_win_patch(app, app->ov_cx - pad, app->ov_cy - pad,
                                   app->ov_cx + pad, app->ov_cy + pad);
        }
        if (app->ov_has_clone) {
            restore_win_patch(app, app->ov_clone_x - 6, app->ov_clone_y - 6,
                                   app->ov_clone_x + 6, app->ov_clone_y + 6);
        }
    } else {
        xor_live_overlay(app);
    }
    app->overlay_drawn = FALSE;
}

void amiga_canvas_update_overlay(AmigaApp *app) {
    struct Window *win = app->win_canvas;
    if (!win) return;
    erase_overlay(app);

    int32_t ox = win->BorderLeft;
    int32_t oy = win->BorderTop;
    app->ov_rad = 0;
    app->ov_has_rb = FALSE;
    app->ov_has_clone = FALSE;

    if (app->editor.hover_valid && aim_tool_uses_brush_cursor(app->editor.active_tool)) {
        int32_t vx, vy;
        aim_editor_doc_to_view(&app->editor, app->editor.hover_doc_x, app->editor.hover_doc_y, &vx, &vy);
        app->ov_cx = ox + vx;
        app->ov_cy = oy + vy;
        app->ov_rad = (app->editor.brush.diameter * app->editor.zoom_pct) / 200;
        if (app->ov_rad < 2) app->ov_rad = 2;
    }

    if (app->editor.active_tool == AIM_TOOL_CLONE && app->editor.clone_has_src) {
        int32_t sx = app->editor.dragging
                     ? (app->editor.last_doc_x + app->editor.clone_offset_x)
                     : app->editor.clone_src_x;
        int32_t sy = app->editor.dragging
                     ? (app->editor.last_doc_y + app->editor.clone_offset_y)
                     : app->editor.clone_src_y;
        int32_t vx, vy;
        aim_editor_doc_to_view(&app->editor, sx, sy, &vx, &vy);
        app->ov_clone_x = ox + vx;
        app->ov_clone_y = oy + vy;
        app->ov_has_clone = TRUE;
    }

    if (app->editor.dragging && aim_tool_has_rubberband(app->editor.active_tool)) {
        int32_t vx0, vy0, vx1, vy1;
        aim_editor_doc_to_view(&app->editor, app->editor.drag_start_x, app->editor.drag_start_y, &vx0, &vy0);
        aim_editor_doc_to_view(&app->editor, app->editor.last_doc_x, app->editor.last_doc_y, &vx1, &vy1);
        app->ov_rb_tool = app->editor.active_tool;
        app->ov_x0 = ox + vx0; app->ov_y0 = oy + vy0;
        app->ov_x1 = ox + vx1; app->ov_y1 = oy + vy1;
        app->ov_has_rb = TRUE;
    }

    if (app->ov_rad > 0 || app->ov_has_rb || app->ov_has_clone) {
        xor_live_overlay(app);
        app->overlay_drawn = TRUE;
    }
}

void amiga_canvas_redraw_all(AmigaApp *app) {
    struct Window *win = app->win_canvas;
    AimDocument *doc = app->editor.doc;
    if (!win || !doc) return;

    app->overlay_drawn = FALSE;
    int32_t inner_w = win->Width - win->BorderLeft - win->BorderRight;
    int32_t inner_h = win->Height - win->BorderTop - win->BorderBottom;
    if (inner_w > 0 && inner_h > 0) {
        FillPixelArray(win->RPort,
                       (UWORD)win->BorderLeft, (UWORD)win->BorderTop,
                       (UWORD)inner_w, (UWORD)inner_h, AIM_UI_WELL);
    }

    aim_doc_composite(doc);
    blit_doc_rect(app, aim_rect_make(0, 0, doc->width, doc->height));
    draw_selection_overlay(app);
    amiga_canvas_update_overlay(app);
}

void amiga_canvas_flush_dirty(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    if (!app || !doc) return;
    AimRect dirty = aim_doc_composite(doc);
    if (!aim_rect_empty(dirty)) {
        erase_overlay(app);
        blit_doc_rect(app, dirty);
        draw_selection_overlay(app);
        amiga_canvas_update_overlay(app);
    }
}
