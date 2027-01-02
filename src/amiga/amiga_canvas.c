/*
 * amiga_canvas.c — Multi-Document MDI Canvas Windows, Zoomed RTG Blitter,
 *                  Live Text Cursor Preview, and Interactive Tool Overlays.
 */

#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/wb.h>
#include <graphics/clip.h>
#include <graphics/gfxmacros.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase       *GfxBase;
extern struct Library       *CyberGfxBase;
extern struct Library       *WorkbenchBase;

static inline uint32_t div255_c(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

static void update_slot_title(AmigaApp *app, int32_t slot_idx) {
    if (!app || slot_idx < 0 || slot_idx >= AIM_MAX_DOCS) return;
    AmigaDocSlot *s = &app->docs[slot_idx];
    if (!s->used || !s->win || !s->doc) return;

    AimDocument *doc = s->doc;
    int32_t z = (slot_idx == app->active_doc_slot) ? app->editor.zoom_pct : s->zoom_pct;
    const AimMathOps *ops = aim_math_get();
    AimLayer *act = aim_doc_active_layer(doc);
    const char *target = doc->quick_mask ? " [QUICK MASK]"
                         : ((act && act->editing_mask && act->mask) ? " [MASK]" : "");
    const char *rec_tag = app->macro_rec.active ? " [REC]" : "";
    char proof_tag[24] = "";
    if (app->soft_proof.mode != AIM_PROOF_OFF) {
        snprintf(proof_tag, sizeof(proof_tag), " [%s]", aim_softproof_mode_name(app->soft_proof.mode));
    }

    if (slot_idx == app->active_doc_slot &&
        app->editor.active_tool == AIM_TOOL_CROP && app->editor.crop_has_rect) {
        snprintf(s->title, sizeof(s->title),
                 "AIM: %.28s | Crop %ldx%ld (Ret=OK, Esc=Cancel)",
                 doc->filename,
                 (long)app->editor.crop_rect.w, (long)app->editor.crop_rect.h);
    } else {
        snprintf(s->title, sizeof(s->title),
                 "AIM: %.28s%s (%ldx%ld) %ld%% | %s | %s%s%s%s",
                 doc->filename, doc->modified ? "*" : "",
                 (long)doc->width, (long)doc->height,
                 (long)z, ops->is_fpu ? "FPU" : "INT",
                 aim_tool_name(app->editor.active_tool), target, proof_tag, rec_tag);
    }
    SetWindowTitles(s->win, (STRPTR)s->title, (STRPTR)~0);
}

void amiga_canvas_update_title(AmigaApp *app) {
    if (!app || app->active_doc_slot < 0) return;
    update_slot_title(app, app->active_doc_slot);
}

int32_t amiga_mdi_find_window(AmigaApp *app, struct Window *win) {
    if (!app || !win) return -1;
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used && app->docs[i].win == win) return i;
    }
    return -1;
}

int32_t amiga_mdi_doc_count(AmigaApp *app) {
    if (!app) return 0;
    int32_t n = 0;
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used) n++;
    }
    return n;
}

void amiga_canvas_viewport_rect(const AmigaApp *app, struct Window *win,
                                int32_t *out_ox, int32_t *out_oy,
                                int32_t *out_w, int32_t *out_h) {
    if (!win) {
        if (out_ox) *out_ox = 0;
        if (out_oy) *out_oy = 0;
        if (out_w)  *out_w  = 0;
        if (out_h)  *out_h  = 0;
        return;
    }
    int32_t ox = win->BorderLeft;
    int32_t oy = win->BorderTop;
    int32_t iw = win->Width  - win->BorderLeft - win->BorderRight;
    int32_t ih = win->Height - win->BorderTop  - win->BorderBottom;
    if (app && app->prefs.show_rulers && iw > AIM_RULER_SZ + 16 && ih > AIM_RULER_SZ + 16) {
        ox += AIM_RULER_SZ;
        oy += AIM_RULER_SZ;
        iw -= AIM_RULER_SZ;
        ih -= AIM_RULER_SZ;
    }
    if (app && app->prefs.show_status_bar && ih > AIM_STATUS_BAR_H + 16) {
        ih -= AIM_STATUS_BAR_H;
    }
    if (iw < 0) iw = 0;
    if (ih < 0) ih = 0;
    if (out_ox) *out_ox = ox;
    if (out_oy) *out_oy = oy;
    if (out_w)  *out_w  = iw;
    if (out_h)  *out_h  = ih;
}

void amiga_canvas_zoom_fit(AmigaApp *app) {
    if (!app || !app->win_canvas || !app->editor.doc) return;
    int32_t ox, oy, vw, vh;
    amiga_canvas_viewport_rect(app, app->win_canvas, &ox, &oy, &vw, &vh);
    aim_editor_zoom_fit(&app->editor, vw, vh);
    amiga_canvas_sync_scrollbars(app);
    amiga_canvas_update_title(app);
    amiga_canvas_redraw_all(app);
    amiga_navigator_redraw(app);
}

static void sync_slot_scrollbars(AmigaApp *app, int32_t slot_idx) {
    if (!app || slot_idx < 0 || slot_idx >= AIM_MAX_DOCS) return;
    AmigaDocSlot *s = &app->docs[slot_idx];
    if (!s->used || !s->win || !s->doc) return;

    struct Window *win = s->win;
    AimDocument *doc = s->doc;
    int32_t z  = (slot_idx == app->active_doc_slot) ? app->editor.zoom_pct : s->zoom_pct;
    int32_t px = (slot_idx == app->active_doc_slot) ? app->editor.pan_x    : s->pan_x;
    int32_t py = (slot_idx == app->active_doc_slot) ? app->editor.pan_y    : s->pan_y;

    int32_t vox, voy, iw, ih;
    amiga_canvas_viewport_rect(app, win, &vox, &voy, &iw, &ih);
    int32_t dw = (doc->width * z) / 100;
    int32_t dh = (doc->height * z) / 100;
    if (iw < 1) iw = 1;
    if (ih < 1) ih = 1;
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;

    UWORD hbody = (dw <= iw) ? MAXBODY : (UWORD)(((ULONG)iw * MAXBODY) / (ULONG)dw);
    UWORD vbody = (dh <= ih) ? MAXBODY : (UWORD)(((ULONG)ih * MAXBODY) / (ULONG)dh);
    int32_t max_hx = dw > iw ? (dw - iw) : 0;
    int32_t max_hy = dh > ih ? (dh - ih) : 0;
    int32_t cur_hx = -px; if (cur_hx < 0) cur_hx = 0; if (cur_hx > max_hx) cur_hx = max_hx;
    int32_t cur_hy = -py; if (cur_hy < 0) cur_hy = 0; if (cur_hy > max_hy) cur_hy = max_hy;

    UWORD hpot = (max_hx > 0) ? (UWORD)(((ULONG)cur_hx * MAXPOT) / (ULONG)max_hx) : 0;
    UWORD vpot = (max_hy > 0) ? (UWORD)(((ULONG)cur_hy * MAXPOT) / (ULONG)max_hy) : 0;

    NewModifyProp(&s->gad_hscroll, win, NULL,
                  s->prop_hscroll.Flags, hpot, 0, hbody, MAXBODY, 1);
    NewModifyProp(&s->gad_vscroll, win, NULL,
                  s->prop_vscroll.Flags, 0, vpot, MAXBODY, vbody, 1);
}

void amiga_canvas_sync_scrollbars(AmigaApp *app) {
    if (!app || app->active_doc_slot < 0) return;
    sync_slot_scrollbars(app, app->active_doc_slot);
}

int32_t amiga_mdi_open_doc(AmigaApp *app, AimDocument *doc) {
    if (!app || !doc) return -1;
    int32_t slot_idx = -1;
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (!app->docs[i].used) { slot_idx = i; break; }
    }
    if (slot_idx < 0) return -1;

    int32_t open_n = amiga_mdi_doc_count(app);
    int32_t cascade = open_n * 22;

    int32_t left = app->prefs.win_canvas.x + cascade;
    int32_t top  = app->prefs.win_canvas.y + cascade;
    int32_t avail_w = app->screen->Width - app->prefs.win_canvas.x - 256;
    int32_t avail_h = app->screen->Height - app->prefs.win_canvas.y - 8;
    if (avail_w < 320) avail_w = 320;
    if (avail_h < 240) avail_h = 240;

    int32_t win_w = app->prefs.win_canvas.w > 200 ? app->prefs.win_canvas.w : 520;
    int32_t win_h = app->prefs.win_canvas.h > 160 ? app->prefs.win_canvas.h : 400;
    if (win_w > avail_w) win_w = avail_w;
    if (win_h > avail_h) win_h = avail_h;
    if (left + win_w > app->screen->Width)  left = app->screen->Width - win_w - 4;
    if (top  + win_h > app->screen->Height) top  = app->screen->Height - win_h - 4;
    if (left < 4) left = 4;
    if (top < app->screen->BarHeight) top = app->screen->BarHeight + 2;

    AmigaDocSlot *s = &app->docs[slot_idx];
    memset(s, 0, sizeof(*s));

    s->prop_hscroll.Flags    = AUTOKNOB | FREEHORIZ | PROPNEWLOOK;
    s->prop_hscroll.HorizBody = MAXBODY;
    s->gad_hscroll.LeftEdge   = 4;
    s->gad_hscroll.TopEdge    = -8;
    s->gad_hscroll.Width      = -26;
    s->gad_hscroll.Height     = 7;
    s->gad_hscroll.Flags      = GFLG_RELBOTTOM | GFLG_RELWIDTH;
    s->gad_hscroll.Activation = GACT_RELVERIFY | GACT_IMMEDIATE | GACT_BOTTOMBORDER;
    s->gad_hscroll.GadgetType = GTYP_PROPGADGET;
    s->gad_hscroll.GadgetRender = (APTR)&s->img_hscroll;
    s->gad_hscroll.SpecialInfo  = (APTR)&s->prop_hscroll;
    s->gad_hscroll.GadgetID     = GID_CANVAS_HSCROLL;
    s->gad_hscroll.NextGadget   = &s->gad_vscroll;

    s->prop_vscroll.Flags    = AUTOKNOB | FREEVERT | PROPNEWLOOK;
    s->prop_vscroll.VertBody = MAXBODY;
    s->gad_vscroll.LeftEdge   = -14;
    s->gad_vscroll.TopEdge    = (WORD)(app->screen->WBorTop + app->screen->Font->ta_YSize + 4);
    s->gad_vscroll.Width      = 11;
    s->gad_vscroll.Height     = (WORD)(-(app->screen->WBorTop + app->screen->Font->ta_YSize + 18));
    s->gad_vscroll.Flags      = GFLG_RELRIGHT | GFLG_RELHEIGHT;
    s->gad_vscroll.Activation = GACT_RELVERIFY | GACT_IMMEDIATE | GACT_RIGHTBORDER;
    s->gad_vscroll.GadgetType = GTYP_PROPGADGET;
    s->gad_vscroll.GadgetRender = (APTR)&s->img_vscroll;
    s->gad_vscroll.SpecialInfo  = (APTR)&s->prop_vscroll;
    s->gad_vscroll.GadgetID     = GID_CANVAS_VSCROLL;

    s->win = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,           left,
        WA_Top,            top,
        WA_Width,          win_w,
        WA_Height,         win_h,
        WA_MinWidth,       220,
        WA_MinHeight,      180,
        WA_MaxWidth,       app->screen->Width,
        WA_MaxHeight,      app->screen->Height,
        WA_Title,          (ULONG)"AIM Canvas",
        WA_Gadgets,        (ULONG)&s->gad_hscroll,
        app->tablet_hw_enabled ? WA_TabletMessages : TAG_IGNORE, TRUE,
        WA_Flags,          WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_CLOSEGADGET |
                           WFLG_SIZEGADGET | WFLG_SIZEBBOTTOM | WFLG_SIZEBRIGHT |
                           WFLG_ACTIVATE | WFLG_SMART_REFRESH |
                           WFLG_REPORTMOUSE | WFLG_NEWLOOKMENUS,
        WA_IDCMP,          0L,
        TAG_DONE);

    if (!s->win) return -1;

    s->win->UserPort = app->canvas_port;
    ModifyIDCMP(s->win,
        IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_NEWSIZE |
        IDCMP_ACTIVEWINDOW | IDCMP_INACTIVEWINDOW | IDCMP_GADGETUP | IDCMP_GADGETDOWN |
        IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY | IDCMP_MENUPICK |
        IDCMP_INTUITICKS);

    if (app->menu_strip) SetMenuStrip(s->win, app->menu_strip);
    if (!app->own_screen && WorkbenchBase && app->app_port) {
        s->app_win = AddAppWindowA((ULONG)(slot_idx + 1), (ULONG)slot_idx, s->win, app->app_port, NULL);
    }

    s->used     = TRUE;
    s->doc      = doc;
    s->zoom_pct = 100;
    s->pan_x    = 0;
    s->pan_y    = 0;

    amiga_busy_begin(app, s->win, "Rendering canvas...");
    aim_doc_set_undo_budget(doc,
                            app->prefs.undo_budget_mb > 0
                                ? ((size_t)app->prefs.undo_budget_mb * 1024U * 1024U) : 0U,
                            app->prefs.undo_disk_swap);
    if (app->prefs.native_rtg_blit && app->rtg_native_fmt != AIM_PIXFMT_NONE) {
        aim_doc_set_native_format(doc, app->rtg_native_fmt);
    }
    amiga_mdi_activate_slot(app, slot_idx);
    if (app->menu_strip) {
        amiga_menus_rebuild_recent(app);
        amiga_canvas_redraw_slot(app, slot_idx);
    }
    amiga_busy_end(app, s->win);
    return slot_idx;
}

void amiga_mdi_activate_slot(AmigaApp *app, int32_t slot_idx) {
    if (!app || slot_idx < 0 || slot_idx >= AIM_MAX_DOCS) return;
    if (!app->docs[slot_idx].used) return;

    /* Persist zoom/pan of previous active slot */
    if (app->active_doc_slot >= 0 && app->active_doc_slot < AIM_MAX_DOCS &&
        app->docs[app->active_doc_slot].used) {
        AmigaDocSlot *prev = &app->docs[app->active_doc_slot];
        prev->zoom_pct = app->editor.zoom_pct;
        prev->pan_x    = app->editor.pan_x;
        prev->pan_y    = app->editor.pan_y;
    }

    if (app->active_doc_slot != slot_idx) {
        aim_editor_poly_cancel(&app->editor);
        aim_editor_crop_cancel(&app->editor);
        app->overlay_drawn = FALSE;
        app->ov_has_text   = FALSE;
    }

    AmigaDocSlot *cur = &app->docs[slot_idx];
    app->active_doc_slot = slot_idx;
    app->win_canvas      = cur->win;
    app->editor.doc      = cur->doc;
    app->editor.zoom_pct = cur->zoom_pct > 0 ? cur->zoom_pct : 100;
    app->editor.pan_x    = cur->pan_x;
    app->editor.pan_y    = cur->pan_y;

    sync_slot_scrollbars(app, slot_idx);
    if (app->soft_proof.mode != AIM_PROOF_OFF && cur->doc) {
        if (!aim_rect_empty(cur->doc->dirty)) aim_doc_composite(cur->doc);
        aim_softproof_rebuild(&app->soft_proof, app->soft_proof.mode,
                              cur->doc->display, cur->doc->width, cur->doc->height);
    }
    update_slot_title(app, slot_idx);
    if (app->win_layers) amiga_panels_sync_layers(app);
}

void amiga_canvas_refresh_softproof(AmigaApp *app) {
    if (!app || app->soft_proof.mode == AIM_PROOF_OFF) return;
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    amiga_busy_begin(app, NULL, "Updating Soft-Proof palette...");
    if (!aim_rect_empty(doc->dirty)) aim_doc_composite(doc);
    aim_softproof_rebuild(&app->soft_proof, app->soft_proof.mode,
                          doc->display, doc->width, doc->height);
    amiga_canvas_update_title(app);
    amiga_canvas_redraw_all(app);
    amiga_busy_end(app, NULL);
}

void amiga_canvas_set_softproof(AmigaApp *app, AimSoftProofMode mode) {
    if (!app) return;
    if (mode == AIM_PROOF_OFF) {
        app->soft_proof.mode = AIM_PROOF_OFF;
        app->soft_proof.valid = false;
        amiga_canvas_update_title(app);
        amiga_canvas_redraw_all(app);
        return;
    }
    app->soft_proof.mode = mode;
    amiga_canvas_refresh_softproof(app);
}

void amiga_mdi_close_slot(AmigaApp *app, int32_t slot_idx) {
    if (!app || slot_idx < 0 || slot_idx >= AIM_MAX_DOCS) return;
    AmigaDocSlot *s = &app->docs[slot_idx];
    if (!s->used) return;

    if (s->app_win && WorkbenchBase) {
        RemoveAppWindow(s->app_win);
        s->app_win = NULL;
    }
    if (s->win) {
        ClearMenuStrip(s->win);
        amiga_safe_close_window(s->win);
        s->win = NULL;
    }
    if (s->doc) {
        if (app->editor.doc == s->doc) app->editor.doc = NULL;
        aim_doc_destroy(s->doc);
        s->doc = NULL;
    }
    s->used = FALSE;

    /* Activate another open document, or quit if this was the last window */
    int32_t next_slot = -1;
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used) { next_slot = i; break; }
    }
    if (next_slot >= 0) {
        app->active_doc_slot = -1;
        amiga_mdi_activate_slot(app, next_slot);
        if (app->menu_strip) amiga_menus_rebuild_recent(app);
        ActivateWindow(app->win_canvas);
        amiga_canvas_redraw_all(app);
    } else {
        app->active_doc_slot = -1;
        app->win_canvas = NULL;
        app->running = FALSE;
    }
}

static void mdi_workspace_bounds(const AmigaApp *app, int32_t *ox, int32_t *oy,
                                 int32_t *ow, int32_t *oh) {
    int32_t x0 = 4;
    int32_t x1 = app->screen->Width - 4;
    int32_t y0 = app->screen->BarHeight + 2;
    int32_t y1 = app->screen->Height - 4;

    /* Stay cleanly between floating Tools (left) and Layers (right) panels when docked at edges */
    if (app->win_tools && app->win_tools->LeftEdge < app->screen->Width / 3) {
        int32_t tr = app->win_tools->LeftEdge + app->win_tools->Width + 4;
        if (tr > x0 && tr < x1 - 240) x0 = tr;
    }
    if (app->win_layers && app->win_layers->LeftEdge > app->screen->Width / 2) {
        int32_t ll = app->win_layers->LeftEdge - 4;
        if (ll < x1 && ll > x0 + 240) x1 = ll;
    }
    *ox = x0; *oy = y0;
    *ow = x1 - x0; *oh = y1 - y0;
    if (*ow < 240) *ow = 240;
    if (*oh < 190) *oh = 190;
}

void amiga_mdi_tile(AmigaApp *app, int32_t mode) {
    if (!app || !app->screen) return;
    int32_t slots[AIM_MAX_DOCS];
    int32_t n = 0;
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used && app->docs[i].win) slots[n++] = i;
    }
    if (n == 0) return;

    int32_t wx, wy, ww, wh;
    mdi_workspace_bounds(app, &wx, &wy, &ww, &wh);

    int32_t cols = 1, rows = 1;
    if (mode == 1) { /* Horizontal strips */
        cols = 1; rows = n;
    } else if (mode == 2) { /* Vertical columns */
        cols = n; rows = 1;
    } else { /* Auto balanced grid */
        while (cols * cols < n) cols++;
        rows = (n + cols - 1) / cols;
    }

    int32_t cell_w = ww / cols;
    int32_t cell_h = wh / rows;
    if (cell_w < 220) cell_w = 220;
    if (cell_h < 180) cell_h = 180;

    for (int32_t i = 0; i < n; i++) {
        int32_t c = i % cols;
        int32_t r = i / cols;
        int32_t x = wx + c * cell_w;
        int32_t y = wy + r * cell_h;
        int32_t w = (c == cols - 1) ? (wx + ww - x) : cell_w;
        int32_t h = (r == rows - 1) ? (wy + wh - y) : cell_h;
        /* Last window spans remaining columns in bottom row if grid has empty cells */
        if (i == n - 1 && c < cols - 1) w = wx + ww - x;
        if (w < 220) w = 220;
        if (h < 180) h = 180;
        if (x + w > app->screen->Width)  x = app->screen->Width  - w;
        if (y + h > app->screen->Height) y = app->screen->Height - h;
        if (x < 0) x = 0;
        if (y < app->screen->BarHeight) y = app->screen->BarHeight;

        struct Window *win = app->docs[slots[i]].win;
        ChangeWindowBox(win, (WORD)x, (WORD)y, (WORD)w, (WORD)h);
        WindowToFront(win);
        sync_slot_scrollbars(app, slots[i]);
        amiga_canvas_redraw_slot(app, slots[i]);
    }
    if (app->active_doc_slot >= 0 && app->docs[app->active_doc_slot].win) {
        ActivateWindow(app->docs[app->active_doc_slot].win);
    }
}

void amiga_mdi_cascade(AmigaApp *app) {
    if (!app || !app->screen) return;
    int32_t slots[AIM_MAX_DOCS];
    int32_t n = 0;
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used && app->docs[i].win) slots[n++] = i;
    }
    if (n == 0) return;

    int32_t wx, wy, ww, wh;
    mdi_workspace_bounds(app, &wx, &wy, &ww, &wh);
    int32_t step_x = 24, step_y = 22;
    int32_t cw = ww - (n - 1) * step_x;
    int32_t ch = wh - (n - 1) * step_y;
    if (cw < 260) cw = 260;
    if (ch < 210) ch = 210;
    if (cw > ww) cw = ww;
    if (ch > wh) ch = wh;

    for (int32_t i = 0; i < n; i++) {
        int32_t x = wx + i * step_x;
        int32_t y = wy + i * step_y;
        if (x + cw > app->screen->Width)  x = app->screen->Width  - cw;
        if (y + ch > app->screen->Height) y = app->screen->Height - ch;
        if (x < 0) x = 0;
        if (y < app->screen->BarHeight) y = app->screen->BarHeight;
        struct Window *win = app->docs[slots[i]].win;
        ChangeWindowBox(win, (WORD)x, (WORD)y, (WORD)cw, (WORD)ch);
        WindowToFront(win);
        sync_slot_scrollbars(app, slots[i]);
        amiga_canvas_redraw_slot(app, slots[i]);
    }
    if (app->active_doc_slot >= 0 && app->docs[app->active_doc_slot].win) {
        WindowToFront(app->docs[app->active_doc_slot].win);
        ActivateWindow(app->docs[app->active_doc_slot].win);
    }
}

void amiga_mdi_cycle(AmigaApp *app, int32_t dir) {
    if (!app) return;
    int32_t slots[AIM_MAX_DOCS];
    int32_t n = 0, cur_pos = 0;
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used && app->docs[i].win) {
            if (i == app->active_doc_slot) cur_pos = n;
            slots[n++] = i;
        }
    }
    if (n < 2) return;
    int32_t nxt = (cur_pos + (dir >= 0 ? 1 : -1) + n) % n;
    int32_t target = slots[nxt];
    amiga_mdi_activate_slot(app, target);
    WindowToFront(app->docs[target].win);
    ActivateWindow(app->docs[target].win);
    amiga_canvas_redraw_slot(app, target);
}

BOOL amiga_mdi_transfer_layer(AmigaApp *app, int32_t src_slot, int32_t dst_slot,
                              int32_t drop_doc_x, int32_t drop_doc_y, BOOL use_drop_pos) {
    if (!app || src_slot < 0 || src_slot >= AIM_MAX_DOCS ||
        dst_slot < 0 || dst_slot >= AIM_MAX_DOCS || src_slot == dst_slot) return FALSE;
    AmigaDocSlot *src = &app->docs[src_slot];
    AmigaDocSlot *dst = &app->docs[dst_slot];
    if (!src->used || !dst->used || !src->doc || !dst->doc) return FALSE;
    if (dst->doc->layer_count >= AIM_MAX_LAYERS) return FALSE;

    AimLayer *al = aim_doc_active_layer(src->doc);
    if (!al) return FALSE;

    AimLayer *copy = aim_layer_clone(al, al->name);
    if (!copy) return FALSE;
    if (use_drop_pos) {
        copy->offset_x = drop_doc_x - copy->width / 2;
        copy->offset_y = drop_doc_y - copy->height / 2;
    }

    int32_t idx = aim_doc_insert_layer(dst->doc, dst->doc->active_layer + 1, copy);
    if (idx < 0) {
        aim_layer_destroy(copy);
        return FALSE;
    }

    amiga_mdi_activate_slot(app, dst_slot);
    ActivateWindow(dst->win);
    amiga_panels_sync_layers(app);
    amiga_canvas_redraw_slot(app, dst_slot);
    return TRUE;
}

BOOL amiga_canvas_open(AmigaApp *app) {
    app->active_doc_slot = -1;
    if (!app->editor.doc) return FALSE;
    return amiga_mdi_open_doc(app, app->editor.doc) >= 0;
}

void amiga_canvas_close(AmigaApp *app) {
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        AmigaDocSlot *s = &app->docs[i];
        if (!s->used) continue;
        if (s->app_win && WorkbenchBase) {
            RemoveAppWindow(s->app_win);
            s->app_win = NULL;
        }
        if (s->win) {
            ClearMenuStrip(s->win);
            amiga_safe_close_window(s->win);
            s->win = NULL;
        }
        if (s->doc) {
            if (app->editor.doc == s->doc) app->editor.doc = NULL;
            aim_doc_destroy(s->doc);
            s->doc = NULL;
        }
        s->used = FALSE;
    }
    app->win_canvas = NULL;
    app->active_doc_slot = -1;

    free(app->scanline_buf);       app->scanline_buf = NULL;       app->scanline_cap = 0;
    free(app->proof_row_buf);      app->proof_row_buf = NULL;      app->proof_row_cap = 0;
    free(app->native_scanline_buf);app->native_scanline_buf = NULL;app->native_scanline_cap = 0;
    free(app->zoom_x_lut);         app->zoom_x_lut = NULL;         app->zoom_x_cap = 0;
    free(app->text_prev_pix);      app->text_prev_pix = NULL;      app->text_prev_w = app->text_prev_h = 0;
    free(app->text_prev_comp);     app->text_prev_comp = NULL;     app->text_prev_comp_cap = 0;
    if (app->rtg_strip_bm) {
        WaitBlit();
        FreeBitMap(app->rtg_strip_bm);
        app->rtg_strip_bm = NULL;
        app->rtg_strip_w  = 0;
        app->rtg_strip_h  = 0;
    }
}

void amiga_canvas_handle_scrollbar(AmigaApp *app, UWORD gid) {
    if (!app || app->active_doc_slot < 0) return;
    AmigaDocSlot *s = &app->docs[app->active_doc_slot];
    struct Window *win = s->win;
    AimDocument *doc = s->doc;
    if (!win || !doc) return;

    int32_t vox, voy, iw, ih;
    amiga_canvas_viewport_rect(app, win, &vox, &voy, &iw, &ih);
    int32_t dw = (doc->width * app->editor.zoom_pct) / 100;
    int32_t dh = (doc->height * app->editor.zoom_pct) / 100;

    int32_t new_px = app->editor.pan_x;
    int32_t new_py = app->editor.pan_y;
    if (gid == GID_CANVAS_HSCROLL) {
        int32_t max_hx = dw > iw ? (dw - iw) : 0;
        new_px = -(int32_t)(((ULONG)s->prop_hscroll.HorizPot * (ULONG)max_hx) / MAXPOT);
    } else if (gid == GID_CANVAS_VSCROLL) {
        int32_t max_hy = dh > ih ? (dh - ih) : 0;
        new_py = -(int32_t)(((ULONG)s->prop_vscroll.VertPot * (ULONG)max_hy) / MAXPOT);
    }
    BOOL was_nav = app->nav_dragging;
    app->nav_dragging = TRUE;
    amiga_canvas_set_pan(app, new_px, new_py);
    app->nav_dragging = was_nav;
}

static void draw_clipped_line(struct RastPort *rp, int32_t x0, int32_t y0,
                              int32_t x1, int32_t y1,
                              int32_t min_x, int32_t min_y, int32_t max_x, int32_t max_y) {
    if (x0 < min_x) x0 = min_x; else if (x0 > max_x) x0 = max_x;
    if (y0 < min_y) y0 = min_y; else if (y0 > max_y) y0 = max_y;
    if (x1 < min_x) x1 = min_x; else if (x1 > max_x) x1 = max_x;
    if (y1 < min_y) y1 = min_y; else if (y1 > max_y) y1 = max_y;
    Move(rp, (WORD)x0, (WORD)y0);
    Draw(rp, (WORD)x1, (WORD)y1);
}

static void draw_symmetry_guides(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    struct Window *win = app->win_canvas;
    if (!doc || !win || app->editor.sym_mode == AIM_SYM_NONE) return;

    int32_t ox, oy, vw, vh;
    amiga_canvas_viewport_rect(app, win, &ox, &oy, &vw, &vh);
    int32_t max_x = ox + vw - 1;
    int32_t max_y = oy + vh - 1;
    if (max_x <= ox || max_y <= oy) return;

    int32_t cx = (app->editor.sym_cx >= 0) ? app->editor.sym_cx : (doc->width / 2);
    int32_t cy = (app->editor.sym_cy >= 0) ? app->editor.sym_cy : (doc->height / 2);
    int32_t vcx, vcy, vx0, vy0, vx1, vy1;
    aim_editor_doc_to_view(&app->editor, cx, cy, &vcx, &vcy);
    aim_editor_doc_to_view(&app->editor, 0, 0, &vx0, &vy0);
    aim_editor_doc_to_view(&app->editor, doc->width, doc->height, &vx1, &vy1);

    struct RastPort *rp = win->RPort;
    SetDrMd(rp, COMPLEMENT);
    SetDrPt(rp, 0xCCCC);

    AimSymmetryMode sm = app->editor.sym_mode;
    if (sm == AIM_SYM_HORIZ || sm == AIM_SYM_QUAD) {
        draw_clipped_line(rp, ox + vcx, oy + vy0, ox + vcx, oy + vy1, ox, oy, max_x, max_y);
    }
    if (sm == AIM_SYM_VERT || sm == AIM_SYM_QUAD) {
        draw_clipped_line(rp, ox + vx0, oy + vcy, ox + vx1, oy + vcy, ox, oy, max_x, max_y);
    }
    if (sm == AIM_SYM_RADIAL6 || sm == AIM_SYM_RADIAL8) {
        int32_t rad = (doc->width > doc->height ? doc->width : doc->height) / 2;
        int32_t n = (sm == AIM_SYM_RADIAL6) ? 6 : 8;
        static const int32_t C6[6] = { 256, 128, -128, -256, -128,  128 };
        static const int32_t S6[6] = {   0, 222,  222,    0, -222, -222 };
        static const int32_t C8[8] = { 256, 181,   0, -181, -256, -181,    0,  181 };
        static const int32_t S8[8] = {   0, 181, 256,  181,    0, -181, -256, -181 };
        for (int32_t i = 0; i < n; i++) {
            int32_t ex = cx + ((rad * (n == 6 ? C6[i] : C8[i])) >> 8);
            int32_t ey = cy + ((rad * (n == 6 ? S6[i] : S8[i])) >> 8);
            int32_t vex, vey;
            aim_editor_doc_to_view(&app->editor, ex, ey, &vex, &vey);
            draw_clipped_line(rp, ox + vcx, oy + vcy, ox + vex, oy + vey, ox, oy, max_x, max_y);
        }
    }
    SetDrPt(rp, 0xFFFF);
    SetDrMd(rp, JAM1);
}

static void draw_bezier_path_overlay(AmigaApp *app) {
    struct Window *win = app->win_canvas;
    if (!win || app->editor.path_count < 1) return;

    int32_t ox, oy, vw, vh;
    amiga_canvas_viewport_rect(app, win, &ox, &oy, &vw, &vh);
    int32_t max_x = ox + vw - 1;
    int32_t max_y = oy + vh - 1;
    if (max_x <= ox || max_y <= oy) return;

    struct RastPort *rp = win->RPort;
    SetDrMd(rp, COMPLEMENT);

    /* Draw flattened cubic Bezier curve */
    if (app->editor.path_count >= 2) {
        static AimPoint flat_pts[1040];
        int32_t n = aim_tool_bezier_flatten(app->editor.path_nodes, app->editor.path_count,
                                            app->editor.path_closed, flat_pts, 1040);
        if (n >= 2) {
            SetDrPt(rp, 0xFFFF);
            for (int32_t i = 0; i < n - 1; i++) {
                int32_t vx0, vy0, vx1, vy1;
                aim_editor_doc_to_view(&app->editor, flat_pts[i].x, flat_pts[i].y, &vx0, &vy0);
                aim_editor_doc_to_view(&app->editor, flat_pts[i + 1].x, flat_pts[i + 1].y, &vx1, &vy1);
                draw_clipped_line(rp, ox + vx0, oy + vy0, ox + vx1, oy + vy1, ox, oy, max_x, max_y);
            }
        }
    }

    /* Draw anchor squares & tangent control handle lines/dots */
    for (int32_t i = 0; i < app->editor.path_count; i++) {
        const AimBezierNode *nd = &app->editor.path_nodes[i];
        int32_t vx, vy;
        aim_editor_doc_to_view(&app->editor, nd->x, nd->y, &vx, &vy);
        int32_t sx = ox + vx, sy = oy + vy;
        if (sx >= ox + 3 && sy >= oy + 3 && sx <= max_x - 3 && sy <= max_y - 3) {
            int32_t hs = (i == 0) ? 3 : 2;
            SetDrPt(rp, 0xFFFF);
            Move(rp, (WORD)(sx - hs), (WORD)(sy - hs));
            Draw(rp, (WORD)(sx + hs), (WORD)(sy - hs));
            Draw(rp, (WORD)(sx + hs), (WORD)(sy + hs));
            Draw(rp, (WORD)(sx - hs), (WORD)(sy + hs));
            Draw(rp, (WORD)(sx - hs), (WORD)(sy - hs));
        }
        if (nd->has_handles) {
            int32_t ix, iy, oux, ouy;
            aim_editor_doc_to_view(&app->editor, nd->in_x, nd->in_y, &ix, &iy);
            aim_editor_doc_to_view(&app->editor, nd->out_x, nd->out_y, &oux, &ouy);
            SetDrPt(rp, 0xAAAA);
            draw_clipped_line(rp, ox + ix, oy + iy, ox + oux, oy + ouy, ox, oy, max_x, max_y);
            SetDrPt(rp, 0xFFFF);
            int32_t hpts[2][2] = { { ox + ix, oy + iy }, { ox + oux, oy + ouy } };
            for (int k = 0; k < 2; k++) {
                int32_t hx = hpts[k][0], hy = hpts[k][1];
                if (hx >= ox + 2 && hy >= oy + 2 && hx <= max_x - 2 && hy <= max_y - 2) {
                    RectFill(rp, (WORD)(hx - 1), (WORD)(hy - 1), (WORD)(hx + 1), (WORD)(hy + 1));
                }
            }
        }
    }
    SetDrPt(rp, 0xFFFF);
    SetDrMd(rp, JAM1);
}

static void draw_active_text_box(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    struct Window *win = app->win_canvas;
    if (!doc || !win || app->editor.active_tool != AIM_TOOL_TEXT) return;

    AimRect r;
    BOOL draw_caret = FALSE;
    AimLayer *act = aim_doc_active_layer(doc);
    if (app->text_box_dragging) {
        r = app->text_drag_cur;
        if (r.w < 2 && r.h < 2) return;
    } else {
        if (app->text_place_new || !act || !act->is_text_layer || !act->visible) return;
        if (!aim_text_layer_frame(act, &r)) return;
        draw_caret = app->text_edit_active;
    }

    int32_t ox, oy, vw, vh;
    amiga_canvas_viewport_rect(app, win, &ox, &oy, &vw, &vh);
    int32_t max_x = ox + vw - 1;
    int32_t max_y = oy + vh - 1;
    int32_t vx0, vy0, vx1, vy1;
    aim_editor_doc_to_view(&app->editor, r.x, r.y, &vx0, &vy0);
    aim_editor_doc_to_view(&app->editor, r.x + r.w, r.y + r.h, &vx1, &vy1);
    int32_t x0 = ox + vx0, y0 = oy + vy0, x1 = ox + vx1, y1 = oy + vy1;
    if (x0 < ox) x0 = ox; else if (x0 > max_x) x0 = max_x;
    if (y0 < oy) y0 = oy; else if (y0 > max_y) y0 = max_y;
    if (x1 < ox) x1 = ox; else if (x1 > max_x) x1 = max_x;
    if (y1 < oy) y1 = oy; else if (y1 > max_y) y1 = max_y;
    if (x1 <= x0 || y1 <= y0) return;

    struct RastPort *rp = win->RPort;
    SetDrMd(rp, COMPLEMENT);
    SetDrPt(rp, 0xAAAA);
    Move(rp, (WORD)x0, (WORD)y0); Draw(rp, (WORD)x1, (WORD)y0);
    Draw(rp, (WORD)x1, (WORD)y1); Draw(rp, (WORD)x0, (WORD)y1);
    Draw(rp, (WORD)x0, (WORD)y0);
    SetDrPt(rp, 0xFFFF);

    /* 8 corner/edge resize handles (NW, N, NE, E, SE, S, SW, W) */
    int32_t xm = (x0 + x1) / 2;
    int32_t ym = (y0 + y1) / 2;
    const int32_t hx[8] = { x0, xm, x1, x1, x1, xm, x0, x0 };
    const int32_t hy[8] = { y0, y0, y0, ym, y1, y1, y1, ym };
    for (int i = 0; i < 8; i++) {
        int32_t bx0 = hx[i] - 3, by0 = hy[i] - 3;
        int32_t bx1 = hx[i] + 3, by1 = hy[i] + 3;
        if (bx0 < ox) bx0 = ox;
        if (by0 < oy) by0 = oy;
        if (bx1 > max_x) bx1 = max_x;
        if (by1 > max_y) by1 = max_y;
        if (bx1 >= bx0 && by1 >= by0) {
            RectFill(rp, (WORD)bx0, (WORD)by0, (WORD)bx1, (WORD)by1);
        }
    }

    /* Live text insertion caret when direct on-canvas typing is active */
    if (draw_caret && act) {
        int32_t cdx = 0, cdy = 0, cdh = 16;
        if (aim_text_layout_caret(act, app->text_caret_pos, &cdx, &cdy, &cdh)) {
            int32_t cvx0, cvy0, cvx1, cvy1;
            aim_editor_doc_to_view(&app->editor, cdx, cdy, &cvx0, &cvy0);
            aim_editor_doc_to_view(&app->editor, cdx, cdy + cdh, &cvx1, &cvy1);
            int32_t sx = ox + cvx0;
            int32_t sy0 = oy + cvy0;
            int32_t sy1 = oy + cvy1;
            if (sy1 < sy0 + 6) sy1 = sy0 + 6;
            if (sx >= ox && sx <= max_x) {
                if (sy0 < oy) sy0 = oy;
                if (sy1 > max_y) sy1 = max_y;
                if (sy1 >= sy0) {
                    int32_t sx2 = (sx + 1 <= max_x) ? (sx + 1) : sx;
                    RectFill(rp, (WORD)sx, (WORD)sy0, (WORD)sx2, (WORD)sy1);
                }
            }
        }
    }

    SetDrMd(rp, JAM1);
}

static void draw_measure_overlay(AmigaApp *app) {
    struct Window *win = app->win_canvas;
    if (!win || app->editor.active_tool != AIM_TOOL_MEASURE || !app->editor.measure_active) return;

    int32_t ox, oy, vw, vh;
    amiga_canvas_viewport_rect(app, win, &ox, &oy, &vw, &vh);
    int32_t max_x = ox + vw - 1;
    int32_t max_y = oy + vh - 1;
    if (max_x < ox || max_y < oy) return;

    int32_t vx0, vy0, vx1, vy1;
    aim_editor_doc_to_view(&app->editor, app->editor.measure_x0, app->editor.measure_y0, &vx0, &vy0);
    aim_editor_doc_to_view(&app->editor, app->editor.measure_x1, app->editor.measure_y1, &vx1, &vy1);
    int32_t sx0 = ox + vx0, sy0 = oy + vy0;
    int32_t sx1 = ox + vx1, sy1 = oy + vy1;

    struct RastPort *rp = win->RPort;
    SetDrMd(rp, COMPLEMENT);
    SetDrPt(rp, 0xF0F0);
    draw_clipped_line(rp, sx0, sy0, sx1, sy1, ox, oy, max_x, max_y);
    SetDrPt(rp, 0xFFFF);
    /* Crisp crosshairs at start and end points */
    draw_clipped_line(rp, sx0 - 5, sy0, sx0 + 5, sy0, ox, oy, max_x, max_y);
    draw_clipped_line(rp, sx0, sy0 - 5, sx0, sy0 + 5, ox, oy, max_x, max_y);
    draw_clipped_line(rp, sx1 - 5, sy1, sx1 + 5, sy1, ox, oy, max_x, max_y);
    draw_clipped_line(rp, sx1, sy1 - 5, sx1, sy1 + 5, ox, oy, max_x, max_y);
    SetDrMd(rp, JAM1);
}

static void draw_pixel_grid_and_guides(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    struct Window *win = app->win_canvas;
    if (!doc || !win) return;

    int32_t ox, oy, vw, vh;
    amiga_canvas_viewport_rect(app, win, &ox, &oy, &vw, &vh);
    if (vw <= 0 || vh <= 0) return;
    struct RastPort *rp = win->RPort;
    int32_t z = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;

    /* 1. Subtle pixel grid when zoomed >= 400% */
    if (app->prefs.show_pixel_grid && z >= 400) {
        int32_t dx0 = ((-app->editor.pan_x) * 100) / z;
        int32_t dy0 = ((-app->editor.pan_y) * 100) / z;
        int32_t dx1 = ((vw - app->editor.pan_x) * 100) / z + 1;
        int32_t dy1 = ((vh - app->editor.pan_y) * 100) / z + 1;
        if (dx0 < 0) dx0 = 0;
        if (dy0 < 0) dy0 = 0;
        if (dx1 > doc->width) dx1 = doc->width;
        if (dy1 > doc->height) dy1 = doc->height;

        int32_t vx_min, vy_min, vx_max, vy_max;
        aim_editor_doc_to_view(&app->editor, dx0, dy0, &vx_min, &vy_min);
        aim_editor_doc_to_view(&app->editor, dx1, dy1, &vx_max, &vy_max);
        if (vx_min < 0) vx_min = 0;
        if (vy_min < 0) vy_min = 0;
        if (vx_max > vw) vx_max = vw;
        if (vy_max > vh) vy_max = vh;

        ULONG grid_col = 0xFF5A6070UL;
        if (vy_max > vy_min) {
            for (int32_t x = dx0; x <= dx1; x++) {
                int32_t vx, dummy;
                aim_editor_doc_to_view(&app->editor, x, 0, &vx, &dummy);
                if (vx >= 0 && vx < vw) {
                    FillPixelArray(rp, (UWORD)(ox + vx), (UWORD)(oy + vy_min),
                                   1, (UWORD)(vy_max - vy_min), grid_col);
                }
            }
        }
        if (vx_max > vx_min) {
            for (int32_t y = dy0; y <= dy1; y++) {
                int32_t dummy, vy;
                aim_editor_doc_to_view(&app->editor, 0, y, &dummy, &vy);
                if (vy >= 0 && vy < vh) {
                    FillPixelArray(rp, (UWORD)(ox + vx_min), (UWORD)(oy + vy),
                                   (UWORD)(vx_max - vx_min), 1, grid_col);
                }
            }
        }
    }

    /* 1b. Configurable Sprite Sheet / Tile Grid overlay (amber/gold lines) */
    if (app->prefs.show_tile_grid &&
        app->prefs.tile_grid_w > 0 && app->prefs.tile_grid_h > 0) {
        int32_t tw = app->prefs.tile_grid_w;
        int32_t th = app->prefs.tile_grid_h;
        int32_t step_px_x = (tw * z) / 100;
        int32_t step_px_y = (th * z) / 100;
        if (step_px_x >= 4 || step_px_y >= 4) {
            int32_t vx_min, vy_min, vx_max, vy_max;
            aim_editor_doc_to_view(&app->editor, 0, 0, &vx_min, &vy_min);
            aim_editor_doc_to_view(&app->editor, doc->width, doc->height, &vx_max, &vy_max);
            if (vx_min < 0) vx_min = 0;
            if (vy_min < 0) vy_min = 0;
            if (vx_max > vw) vx_max = vw;
            if (vy_max > vh) vy_max = vh;

            ULONG tile_col = 0xFFD0A030UL;
            if (step_px_x >= 4 && vy_max > vy_min) {
                for (int32_t x = 0; x <= doc->width; x += tw) {
                    int32_t vx, dummy;
                    aim_editor_doc_to_view(&app->editor, x, 0, &vx, &dummy);
                    if (vx >= 0 && vx < vw) {
                        FillPixelArray(rp, (UWORD)(ox + vx), (UWORD)(oy + vy_min),
                                       1, (UWORD)(vy_max - vy_min), tile_col);
                    }
                }
            }
            if (step_px_y >= 4 && vx_max > vx_min) {
                for (int32_t y = 0; y <= doc->height; y += th) {
                    int32_t dummy, vy;
                    aim_editor_doc_to_view(&app->editor, 0, y, &dummy, &vy);
                    if (vy >= 0 && vy < vh) {
                        FillPixelArray(rp, (UWORD)(ox + vx_min), (UWORD)(oy + vy),
                                       (UWORD)(vx_max - vx_min), 1, tile_col);
                    }
                }
            }
        }
    }

    /* 2. Draggable Snap Guides (cyan lines) */
    if (app->prefs.show_guides) {
        for (int32_t i = 0; i < doc->guide_count; i++) {
            int32_t vx, vy;
            if (doc->guides[i].vertical) {
                aim_editor_doc_to_view(&app->editor, doc->guides[i].pos, 0, &vx, &vy);
                if (vx >= 0 && vx < vw) {
                    ULONG col = (app->guide_dragging && app->guide_drag_idx == i) ? 0xFFFFFFFFUL : AIM_UI_GUIDE;
                    FillPixelArray(rp, (UWORD)(ox + vx), (UWORD)oy, 1, (UWORD)vh, col);
                }
            } else {
                aim_editor_doc_to_view(&app->editor, 0, doc->guides[i].pos, &vx, &vy);
                if (vy >= 0 && vy < vh) {
                    ULONG col = (app->guide_dragging && app->guide_drag_idx == i) ? 0xFFFFFFFFUL : AIM_UI_GUIDE;
                    FillPixelArray(rp, (UWORD)ox, (UWORD)(oy + vy), (UWORD)vw, 1, col);
                }
            }
        }
        if (app->guide_dragging && app->guide_drag_idx < 0) {
            int32_t vx, vy;
            if (app->guide_drag_vert) {
                aim_editor_doc_to_view(&app->editor, app->guide_drag_pos, 0, &vx, &vy);
                if (vx >= 0 && vx < vw) FillPixelArray(rp, (UWORD)(ox + vx), (UWORD)oy, 1, (UWORD)vh, 0xFFFFFFFFUL);
            } else {
                aim_editor_doc_to_view(&app->editor, 0, app->guide_drag_pos, &vx, &vy);
                if (vy >= 0 && vy < vh) FillPixelArray(rp, (UWORD)ox, (UWORD)(oy + vy), (UWORD)vw, 1, 0xFFFFFFFFUL);
            }
        }
    }
}

void amiga_canvas_draw_rulers(AmigaApp *app) {
    if (!app || !app->win_canvas || !app->prefs.show_rulers) return;
    struct Window *win = app->win_canvas;
    int32_t bl = win->BorderLeft, bt = win->BorderTop;
    int32_t vox, voy, vw, vh;
    amiga_canvas_viewport_rect(app, win, &vox, &voy, &vw, &vh);
    if (vw <= 0 || vh <= 0) return;

    struct RastPort *rp = win->RPort;
    int32_t z = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;

    /* Corner square + ruler bars */
    FillPixelArray(rp, (UWORD)bl, (UWORD)bt, AIM_RULER_SZ, AIM_RULER_SZ, AIM_UI_CTRL);
    FillPixelArray(rp, (UWORD)vox, (UWORD)bt, (UWORD)vw, AIM_RULER_SZ, AIM_UI_RULER_BG);
    FillPixelArray(rp, (UWORD)bl, (UWORD)voy, AIM_RULER_SZ, (UWORD)vh, AIM_UI_RULER_BG);
    FillPixelArray(rp, (UWORD)bl, (UWORD)(voy - 1), (UWORD)(vw + AIM_RULER_SZ), 1, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)(vox - 1), (UWORD)bt, 1, (UWORD)(vh + AIM_RULER_SZ), AIM_UI_CTRL_LO);

    /* Choose zoom-adaptive major step in doc pixels so major ticks are ~40..80 screen px apart */
    int32_t step = 50;
    if (z >= 400)      step = 10;
    else if (z >= 200) step = 25;
    else if (z <= 25)  step = 200;
    else if (z <= 50)  step = 100;
    int32_t sub = step / 5;
    if (sub < 1) sub = 1;

    /* Horizontal ruler ticks & labels */
    int32_t dx0 = ((-app->editor.pan_x) * 100) / z;
    int32_t dx1 = ((vw - app->editor.pan_x) * 100) / z;
    int32_t start_x = (dx0 / sub) * sub;
    SetAPen(rp, AIM_UI_TEXT_PEN);
    SetDrMd(rp, JAM1);
    for (int32_t x = start_x; x <= dx1 + sub; x += sub) {
        int32_t vx, dummy;
        aim_editor_doc_to_view(&app->editor, x, 0, &vx, &dummy);
        if (vx < 0 || vx >= vw) continue;
        BOOL major = (x % step == 0);
        int32_t th = major ? 7 : 4;
        FillPixelArray(rp, (UWORD)(vox + vx), (UWORD)(voy - 1 - th), 1, (UWORD)th, AIM_UI_CTRL_HI);
        if (major && vx + 26 < vw) {
            char nb[12];
            snprintf(nb, sizeof(nb), "%ld", (long)x);
            Move(rp, (WORD)(vox + vx + 2), (WORD)(bt + 9));
            Text(rp, (STRPTR)nb, (ULONG)strlen(nb));
        }
    }

    /* Vertical ruler ticks */
    int32_t dy0 = ((-app->editor.pan_y) * 100) / z;
    int32_t dy1 = ((vh - app->editor.pan_y) * 100) / z;
    int32_t start_y = (dy0 / sub) * sub;
    for (int32_t y = start_y; y <= dy1 + sub; y += sub) {
        int32_t dummy, vy;
        aim_editor_doc_to_view(&app->editor, 0, y, &dummy, &vy);
        if (vy < 0 || vy >= vh) continue;
        BOOL major = (y % step == 0);
        int32_t tw = major ? 8 : 4;
        FillPixelArray(rp, (UWORD)(vox - 1 - tw), (UWORD)(voy + vy), (UWORD)tw, 1, AIM_UI_CTRL_HI);
    }

    /* Live cursor indicator ticks on both rulers */
    if (app->editor.hover_valid) {
        int32_t hvx, hvy;
        aim_editor_doc_to_view(&app->editor, app->editor.hover_doc_x, app->editor.hover_doc_y, &hvx, &hvy);
        if (hvx >= 0 && hvx < vw) {
            FillPixelArray(rp, (UWORD)(vox + hvx), (UWORD)bt, 1, AIM_RULER_SZ - 1, AIM_UI_ACCENT_HI);
        }
        if (hvy >= 0 && hvy < vh) {
            FillPixelArray(rp, (UWORD)bl, (UWORD)(voy + hvy), AIM_RULER_SZ - 1, 1, AIM_UI_ACCENT_HI);
        }
    }
}

void amiga_canvas_draw_status_bar(AmigaApp *app) {
    if (!app || !app->win_canvas || !app->prefs.show_status_bar) return;
    struct Window *win = app->win_canvas;
    AimDocument *doc = app->editor.doc;
    int32_t bl = win->BorderLeft;
    int32_t iw = win->Width - bl - win->BorderRight;
    int32_t sy = win->Height - win->BorderBottom - AIM_STATUS_BAR_H;
    if (iw <= 24 || sy <= win->BorderTop) return;

    struct RastPort *rp = win->RPort;
    FillPixelArray(rp, (UWORD)bl, (UWORD)sy, (UWORD)iw, 1, AIM_UI_CTRL_LO);

    if (app->busy_depth > 0 && app->busy_msg[0]) {
        FillPixelArray(rp, (UWORD)bl, (UWORD)(sy + 1), (UWORD)iw, AIM_STATUS_BAR_H - 1, AIM_UI_ACCENT);
        char bbuf[96];
        snprintf(bbuf, sizeof(bbuf), "Working: %s", app->busy_msg);
        int32_t blen = (int32_t)strlen(bbuf);
        int32_t bmax = (iw - 12) / 8;
        if (bmax > 0) {
            if (blen > bmax) blen = bmax;
            SetAPen(rp, AIM_UI_ACCENT_TXT);
            SetDrMd(rp, JAM1);
            Move(rp, (WORD)(bl + 6), (WORD)(sy + 12));
            Text(rp, (STRPTR)bbuf, (ULONG)blen);
        }
        return;
    }

    FillPixelArray(rp, (UWORD)bl, (UWORD)(sy + 1), (UWORD)iw, AIM_STATUS_BAR_H - 1, AIM_UI_BG);

    int32_t tx = bl + 6;
    char buf[128];
    if (doc && app->editor.active_tool == AIM_TOOL_MEASURE && app->editor.measure_active) {
        int32_t mdx, mdy, dist10, ang10;
        aim_measure_compute(app->editor.measure_x0, app->editor.measure_y0,
                            app->editor.measure_x1, app->editor.measure_y1,
                            &mdx, &mdy, &dist10, &ang10);
        int32_t aang = ang10 < 0 ? -ang10 : ang10;
        snprintf(buf, sizeof(buf), "Measure: %ld.%ldpx  dX:%ld dY:%ld  Ang:%s%ld.%ld deg  (%ld,%ld)->(%ld,%ld)",
                 (long)(dist10 / 10), (long)(dist10 % 10),
                 (long)mdx, (long)mdy,
                 ang10 < 0 ? "-" : "", (long)(aang / 10), (long)(aang % 10),
                 (long)app->editor.measure_x0, (long)app->editor.measure_y0,
                 (long)app->editor.measure_x1, (long)app->editor.measure_y1);
    } else if (doc && app->editor.hover_valid &&
        app->editor.hover_doc_x >= 0 && app->editor.hover_doc_x < doc->width &&
        app->editor.hover_doc_y >= 0 && app->editor.hover_doc_y < doc->height) {
        AimPixel sp = aim_doc_sample_pixel(doc, app->editor.hover_doc_x, app->editor.hover_doc_y);
        ULONG srgb = ((ULONG)sp.r << 16) | ((ULONG)sp.g << 8) | (ULONG)sp.b;
        FillPixelArray(rp, (UWORD)tx, (UWORD)(sy + 3), 12, 12, srgb);
        FillPixelArray(rp, (UWORD)tx, (UWORD)(sy + 3), 12, 1, AIM_UI_CTRL_HI);
        FillPixelArray(rp, (UWORD)tx, (UWORD)(sy + 14), 12, 1, AIM_UI_CTRL_LO);
        tx += 16;
        snprintf(buf, sizeof(buf), "X:%ld Y:%ld  #%02X%02X%02X A:%ld  %ld%%  %ldx%ld%s",
                 (long)app->editor.hover_doc_x, (long)app->editor.hover_doc_y,
                 (unsigned)sp.r, (unsigned)sp.g, (unsigned)sp.b, (long)sp.a,
                 (long)app->editor.zoom_pct, (long)doc->width, (long)doc->height,
                 (app->prefs.show_guides && doc->guide_count > 0)
                     ? (app->prefs.snap_guides ? " [SNAP]" : " [G]") : "");
    } else if (doc) {
        snprintf(buf, sizeof(buf), "X:-- Y:--  %ld%%  %ldx%ld  %s%s",
                 (long)app->editor.zoom_pct, (long)doc->width, (long)doc->height,
                 aim_tool_name(app->editor.active_tool),
                 (app->prefs.show_guides && doc->guide_count > 0)
                     ? (app->prefs.snap_guides ? " [SNAP]" : " [G]") : "");
    } else {
        snprintf(buf, sizeof(buf), "AIM %s", AIM_VERSION_STR);
    }

    int32_t max_ch = (bl + iw - tx - 4) / 8;
    size_t len = strlen(buf);
    if (max_ch > 0 && (int32_t)len > max_ch) len = (size_t)max_ch;
    if (len > 0) {
        SetAPen(rp, AIM_UI_TEXT_PEN);
        SetDrMd(rp, JAM1);
        Move(rp, (WORD)tx, (WORD)(sy + 12));
        Text(rp, (STRPTR)buf, (ULONG)len);
    }
}

static void draw_selection_overlay(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    struct Window *win = app->win_canvas;
    if (!doc || !win) return;

    draw_pixel_grid_and_guides(app);
    draw_symmetry_guides(app);
    draw_bezier_path_overlay(app);
    draw_active_text_box(app);
    draw_measure_overlay(app);

    int32_t ox, oy, vw, vh;
    amiga_canvas_viewport_rect(app, win, &ox, &oy, &vw, &vh);
    int32_t max_x = ox + vw - 1;
    int32_t max_y = oy + vh - 1;
    struct RastPort *rp = win->RPort;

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

    if (app->editor.poly_active && app->editor.lasso_pts && app->editor.lasso_count >= 1) {
        SetDrMd(rp, COMPLEMENT);
        int32_t vx, vy;
        for (int32_t i = 0; i < app->editor.lasso_count; i++) {
            aim_editor_doc_to_view(&app->editor, app->editor.lasso_pts[i].x,
                                   app->editor.lasso_pts[i].y, &vx, &vy);
            int32_t sx = ox + vx, sy = oy + vy;
            if (sx < ox) sx = ox; else if (sx > max_x) sx = max_x;
            if (sy < oy) sy = oy; else if (sy > max_y) sy = max_y;
            if (i == 0) {
                Move(rp, (WORD)sx, (WORD)sy);
            } else {
                SetDrPt(rp, 0xAAAA);
                Draw(rp, (WORD)sx, (WORD)sy);
                SetDrPt(rp, 0xFFFF);
            }
            int32_t hs = (i == 0) ? 3 : 2;
            int32_t rx0 = sx - hs < ox ? ox : sx - hs;
            int32_t ry0 = sy - hs < oy ? oy : sy - hs;
            int32_t rx1 = sx + hs > max_x ? max_x : sx + hs;
            int32_t ry1 = sy + hs > max_y ? max_y : sy + hs;
            Move(rp, (WORD)rx0, (WORD)ry0); Draw(rp, (WORD)rx1, (WORD)ry0);
            Draw(rp, (WORD)rx1, (WORD)ry1); Draw(rp, (WORD)rx0, (WORD)ry1);
            Draw(rp, (WORD)rx0, (WORD)ry0);
            Move(rp, (WORD)sx, (WORD)sy);
        }
        SetDrPt(rp, 0xFFFF);
        SetDrMd(rp, JAM1);
        return;
    }

    if (app->editor.active_tool == AIM_TOOL_CROP && app->editor.crop_has_rect && !app->editor.dragging) {
        AimRect c = app->editor.crop_rect;
        int32_t vx0, vy0, vx1, vy1;
        aim_editor_doc_to_view(&app->editor, c.x, c.y, &vx0, &vy0);
        aim_editor_doc_to_view(&app->editor, c.x + c.w - 1, c.y + c.h - 1, &vx1, &vy1);
        int32_t x0 = ox + vx0, y0 = oy + vy0, x1 = ox + vx1, y1 = oy + vy1;
        if (x0 < ox) x0 = ox; else if (x0 > max_x) x0 = max_x;
        if (y0 < oy) y0 = oy; else if (y0 > max_y) y0 = max_y;
        if (x1 < ox) x1 = ox; else if (x1 > max_x) x1 = max_x;
        if (y1 < oy) y1 = oy; else if (y1 > max_y) y1 = max_y;

        if (x1 > x0 && y1 > y0) {
            SetDrMd(rp, COMPLEMENT);
            SetDrPt(rp, 0xFFFF);
            Move(rp, (WORD)x0, (WORD)y0); Draw(rp, (WORD)x1, (WORD)y0);
            Draw(rp, (WORD)x1, (WORD)y1); Draw(rp, (WORD)x0, (WORD)y1);
            Draw(rp, (WORD)x0, (WORD)y0);
            if (x1 - x0 >= 18 && y1 - y0 >= 18) {
                SetDrPt(rp, 0x8888);
                int32_t tx1 = x0 + (x1 - x0) / 3, tx2 = x0 + (2 * (x1 - x0)) / 3;
                int32_t ty1 = y0 + (y1 - y0) / 3, ty2 = y0 + (2 * (y1 - y0)) / 3;
                Move(rp, (WORD)tx1, (WORD)y0); Draw(rp, (WORD)tx1, (WORD)y1);
                Move(rp, (WORD)tx2, (WORD)y0); Draw(rp, (WORD)tx2, (WORD)y1);
                Move(rp, (WORD)x0, (WORD)ty1); Draw(rp, (WORD)x1, (WORD)ty1);
                Move(rp, (WORD)x0, (WORD)ty2); Draw(rp, (WORD)x1, (WORD)ty2);
                SetDrPt(rp, 0xFFFF);
            }
            int32_t cxp[4] = { x0, x1, x0, x1 };
            int32_t cyp[4] = { y0, y0, y1, y1 };
            for (int i = 0; i < 4; i++) {
                int32_t rx0 = cxp[i] - 3 < ox ? ox : cxp[i] - 3;
                int32_t ry0 = cyp[i] - 3 < oy ? oy : cyp[i] - 3;
                int32_t rx1 = cxp[i] + 3 > max_x ? max_x : cxp[i] + 3;
                int32_t ry1 = cyp[i] + 3 > max_y ? max_y : cyp[i] + 3;
                RectFill(rp, (WORD)rx0, (WORD)ry0, (WORD)rx1, (WORD)ry1);
            }
            SetDrMd(rp, JAM1);
        }
    }

    if (!doc->has_selection || !doc->sel_mask || doc->quick_mask || aim_rect_empty(doc->selection)) return;

    SetDrMd(rp, COMPLEMENT);
    AimRect s = doc->selection;
    int32_t phase = app->ants_phase & 3;
    for (int32_t y = s.y; y < s.y + s.h; y++) {
        const uint8_t *row = doc->sel_mask + (size_t)y * (size_t)doc->width;
        for (int32_t x = s.x; x < s.x + s.w; x++) {
            if (row[x] < 128) continue;
            bool edge = (x == 0 || row[x - 1] < 128) ||
                        (x + 1 >= doc->width || row[x + 1] < 128) ||
                        (y == 0 || doc->sel_mask[(size_t)(y - 1) * (size_t)doc->width + (size_t)x] < 128) ||
                        (y + 1 >= doc->height || doc->sel_mask[(size_t)(y + 1) * (size_t)doc->width + (size_t)x] < 128);
            if (edge && (((x + y + phase) & 3) < 2)) {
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

void amiga_canvas_step_ants(AmigaApp *app) {
    if (!app || !app->win_canvas || !app->editor.doc) return;
    AimDocument *doc = app->editor.doc;
    if (!doc->has_selection || !doc->sel_mask || doc->quick_mask || aim_rect_empty(doc->selection)) return;
    struct Window *win = app->win_canvas;
    struct RastPort *rp = win->RPort;
    int32_t ox, oy, vw, vh;
    amiga_canvas_viewport_rect(app, win, &ox, &oy, &vw, &vh);
    int32_t max_x = ox + vw - 1;
    int32_t max_y = oy + vh - 1;
    int32_t old_p = app->ants_phase & 3;
    int32_t new_p = (old_p + 1) & 3;
    app->ants_phase = new_p;

    /* XOR-toggle ONLY pixels whose dash state flipped between old_p and new_p! */
    SetDrMd(rp, COMPLEMENT);
    AimRect s = doc->selection;
    for (int32_t y = s.y; y < s.y + s.h; y++) {
        const uint8_t *row = doc->sel_mask + (size_t)y * (size_t)doc->width;
        for (int32_t x = s.x; x < s.x + s.w; x++) {
            if (row[x] < 128) continue;
            bool o_on = (((x + y + old_p) & 3) < 2);
            bool n_on = (((x + y + new_p) & 3) < 2);
            if (o_on == n_on) continue;
            bool edge = (x == 0 || row[x - 1] < 128) ||
                        (x + 1 >= doc->width || row[x + 1] < 128) ||
                        (y == 0 || doc->sel_mask[(size_t)(y - 1) * (size_t)doc->width + (size_t)x] < 128) ||
                        (y + 1 >= doc->height || doc->sel_mask[(size_t)(y + 1) * (size_t)doc->width + (size_t)x] < 128);
            if (edge) {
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
#define RTG_STRIP_MAX_H 64

static struct BitMap *ensure_rtg_strip_bitmap(AmigaApp *app, int32_t need_w, int32_t need_h) {
    if (!app || !app->screen || app->rtg_strip_failed ||
        app->rtg_blit_mode != RTG_BLIT_LOCKBM_NATIVE) {
        return NULL;
    }
    if (need_w < 1 || need_h < 1) return NULL;
    if (need_h > RTG_STRIP_MAX_H) need_h = RTG_STRIP_MAX_H;
    if (app->rtg_strip_bm && app->rtg_strip_w >= need_w && app->rtg_strip_h >= need_h) {
        return app->rtg_strip_bm;
    }

    int32_t alloc_w = (need_w + 63) & ~63;
    if (alloc_w < 256) alloc_w = 256;
    if (app->rtg_strip_w > alloc_w) alloc_w = app->rtg_strip_w;
    if (alloc_w > app->screen->Width) alloc_w = app->screen->Width;
    if (alloc_w < need_w) alloc_w = need_w;
    int32_t alloc_h = RTG_STRIP_MAX_H;

    if (app->rtg_strip_bm) {
        WaitBlit();
        FreeBitMap(app->rtg_strip_bm);
        app->rtg_strip_bm = NULL;
        app->rtg_strip_w  = 0;
        app->rtg_strip_h  = 0;
    }

    struct BitMap *bm = AllocBitMap((ULONG)alloc_w, (ULONG)alloc_h, app->rtg_depth,
                                    BMF_MINPLANES | BMF_DISPLAYABLE,
                                    app->screen->RastPort.BitMap);
    if (!bm) {
        app->rtg_strip_failed = TRUE;
        return NULL;
    }

    if (!GetCyberMapAttr(bm, CYBRMATTR_ISCYBERGFX) ||
        !GetCyberMapAttr(bm, CYBRMATTR_ISLINEARMEM) ||
        GetCyberMapAttr(bm, CYBRMATTR_PIXFMT) != app->rtg_pixfmt ||
        GetCyberMapAttr(bm, CYBRMATTR_BPPIX) != app->rtg_bppix) {
        FreeBitMap(bm);
        app->rtg_strip_failed = TRUE;
        return NULL;
    }

    app->rtg_strip_bm = bm;
    app->rtg_strip_w  = alloc_w;
    app->rtg_strip_h  = alloc_h;
    return bm;
}

static void sample_native_zoom_row(uint8_t *dst_row, const uint8_t *src_row,
                                   int32_t bpp, int32_t bw,
                                   const int32_t *xlut, BOOL fast_half, int32_t half_off) {
    if (bpp == 2) {
        const uint16_t *s16 = (const uint16_t *)src_row;
        uint16_t *d16 = (uint16_t *)dst_row;
        if (fast_half) {
            const uint16_t *sp = s16 + half_off;
            for (int32_t i = 0; i < bw; i++) {
                d16[i] = *sp;
                sp += 2;
            }
        } else {
            for (int32_t i = 0; i < bw; i++) d16[i] = s16[xlut[i]];
        }
    } else if (bpp == 4) {
        const uint32_t *s32 = (const uint32_t *)src_row;
        uint32_t *d32 = (uint32_t *)dst_row;
        if (fast_half) {
            const uint32_t *sp = s32 + half_off;
            for (int32_t i = 0; i < bw; i++) {
                d32[i] = *sp;
                sp += 2;
            }
        } else {
            for (int32_t i = 0; i < bw; i++) d32[i] = s32[xlut[i]];
        }
    } else if (bpp == 3) {
        uint8_t *dp = dst_row;
        if (fast_half) {
            const uint8_t *sp = src_row + (size_t)half_off * 3U;
            for (int32_t i = 0; i < bw; i++) {
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2];
                dp += 3;
                sp += 6;
            }
        } else {
            for (int32_t i = 0; i < bw; i++) {
                const uint8_t *sp = src_row + (size_t)xlut[i] * 3U;
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2];
                dp += 3;
            }
        }
    }
}

static void blit_doc_rect_clipped(AmigaApp *app, struct Window *win, AimDocument *doc,
                                  int32_t zoom, int32_t pan_x, int32_t pan_y, AimRect r,
                                  int32_t clip_vx0, int32_t clip_vy0,
                                  int32_t clip_vx1, int32_t clip_vy1) {
    if (!win || !doc || aim_rect_empty(r)) return;

    int32_t vox, voy, inner_w, inner_h;
    amiga_canvas_viewport_rect(app, win, &vox, &voy, &inner_w, &inner_h);
    if (inner_w <= 0 || inner_h <= 0) return;

    if (clip_vx0 < 0) clip_vx0 = 0;
    if (clip_vy0 < 0) clip_vy0 = 0;
    if (clip_vx1 > inner_w) clip_vx1 = inner_w;
    if (clip_vy1 > inner_h) clip_vy1 = inner_h;
    if (clip_vx1 <= clip_vx0 || clip_vy1 <= clip_vy0) return;

    BOOL soft_proof = (app->soft_proof.mode != AIM_PROOF_OFF && app->soft_proof.valid);
    BOOL is_ham_proof = soft_proof && (app->soft_proof.mode == AIM_PROOF_HAM8 ||
                                       app->soft_proof.mode == AIM_PROOF_HAM6);
    BOOL use_native = (!soft_proof && app->prefs.native_rtg_blit && app->rtg_native_fmt != AIM_PIXFMT_NONE);
    if (use_native && doc->native_fmt != app->rtg_native_fmt) {
        aim_doc_set_native_format(doc, app->rtg_native_fmt);
    }

    if (zoom == 100) {
        int32_t dst_x = r.x + pan_x;
        int32_t dst_y = r.y + pan_y;
        int32_t src_x = r.x;
        int32_t src_y = r.y;
        int32_t bw = r.w;
        int32_t bh = r.h;

        if (dst_x < clip_vx0) { int32_t d = clip_vx0 - dst_x; src_x += d; bw -= d; dst_x = clip_vx0; }
        if (dst_y < clip_vy0) { int32_t d = clip_vy0 - dst_y; src_y += d; bh -= d; dst_y = clip_vy0; }
        if (dst_x + bw > clip_vx1) bw = clip_vx1 - dst_x;
        if (dst_y + bh > clip_vy1) bh = clip_vy1 - dst_y;
        if (bw <= 0 || bh <= 0) return;

        /* Live Retro Amiga Soft-Proofing path (100% zoom, 16-row strips) */
        if (soft_proof) {
            int32_t need_px = bw * ZOOM_STRIP_ROWS;
            if (app->scanline_cap < need_px) {
                free(app->scanline_buf);
                app->scanline_buf = (AimPixel *)malloc((size_t)need_px * sizeof(AimPixel));
                app->scanline_cap = app->scanline_buf ? need_px : 0;
            }
            if (is_ham_proof && app->proof_row_cap < doc->width) {
                free(app->proof_row_buf);
                app->proof_row_buf = (AimPixel *)malloc((size_t)doc->width * sizeof(AimPixel));
                app->proof_row_cap = app->proof_row_buf ? doc->width : 0;
            }
            if (app->scanline_buf && (!is_ham_proof || app->proof_row_buf)) {
                int32_t row_off = 0;
                while (row_off < bh) {
                    int32_t rows = bh - row_off;
                    if (rows > ZOOM_STRIP_ROWS) rows = ZOOM_STRIP_ROWS;
                    for (int32_t ry = 0; ry < rows; ry++) {
                        int32_t dy = src_y + row_off + ry;
                        const AimPixel *srow = doc->display + (size_t)dy * (size_t)doc->width;
                        AimPixel *drow = app->scanline_buf + (size_t)ry * (size_t)bw;
                        if (is_ham_proof && src_x > 0) {
                            aim_softproof_map_row(&app->soft_proof, srow, app->proof_row_buf,
                                                  src_x + bw, dy);
                            memcpy(drow, app->proof_row_buf + src_x, (size_t)bw * sizeof(AimPixel));
                        } else {
                            aim_softproof_map_row(&app->soft_proof, srow + src_x, drow, bw, dy);
                        }
                    }
                    WritePixelArray((APTR)app->scanline_buf,
                                    0, 0, (UWORD)(bw * sizeof(AimPixel)),
                                    win->RPort,
                                    (UWORD)(vox + dst_x),
                                    (UWORD)(voy + dst_y + row_off),
                                    (UWORD)bw, (UWORD)rows,
                                    RECTFMT_RGBA);
                    row_off += rows;
                }
                return;
            }
        }

        /* Path A: Direct zero-conversion WritePixelArray (RGBA32 / ARGB32 / RGB24) */
        if (use_native && app->rtg_blit_mode == RTG_BLIT_WPA_NATIVE) {
            if (app->rtg_native_fmt == AIM_PIXFMT_ARGB32 && doc->native_display) {
                WritePixelArray((APTR)doc->native_display,
                                (UWORD)src_x, (UWORD)src_y,
                                (UWORD)doc->native_stride,
                                win->RPort,
                                (UWORD)(vox + dst_x),
                                (UWORD)(voy + dst_y),
                                (UWORD)bw, (UWORD)bh,
                                RECTFMT_ARGB);
                return;
            }
            if (app->rtg_native_fmt == AIM_PIXFMT_RGB24 && doc->native_display) {
                WritePixelArray((APTR)doc->native_display,
                                (UWORD)src_x, (UWORD)src_y,
                                (UWORD)doc->native_stride,
                                win->RPort,
                                (UWORD)(vox + dst_x),
                                (UWORD)(voy + dst_y),
                                (UWORD)bw, (UWORD)bh,
                                RECTFMT_RGB);
                return;
            }
        }

        /* Path B: Native pre-packed buffer -> locked VRAM strip (CopyMem) -> hardware BltBitMapRastPort */
        if (use_native && app->rtg_blit_mode == RTG_BLIT_LOCKBM_NATIVE &&
            doc->native_display && doc->native_bpp > 0) {
            struct BitMap *bm = ensure_rtg_strip_bitmap(app, bw, bh);
            if (bm) {
                int32_t bpp = doc->native_bpp;
                ULONG row_bytes = (ULONG)bw * (ULONG)bpp;
                int32_t y_off = 0;
                BOOL ok = TRUE;
                while (y_off < bh) {
                    int32_t rows = bh - y_off;
                    if (rows > app->rtg_strip_h) rows = app->rtg_strip_h;
                    APTR base = NULL;
                    ULONG bpr = 0;
                    APTR lock = LockBitMapTags(bm,
                                               LBMI_BASEADDRESS, (ULONG)&base,
                                               LBMI_BYTESPERROW, (ULONG)&bpr,
                                               TAG_DONE);
                    if (!lock || !base || bpr < row_bytes) {
                        if (lock) UnLockBitMap(lock);
                        ok = FALSE;
                        break;
                    }
                    const uint8_t *sptr = doc->native_display
                                        + (size_t)(src_y + y_off) * (size_t)doc->native_stride
                                        + (size_t)src_x * (size_t)bpp;
                    uint8_t *dptr = (uint8_t *)base;
                    if ((ULONG)doc->native_stride == bpr && row_bytes == bpr) {
                        CopyMem((APTR)sptr, (APTR)dptr, bpr * (ULONG)rows);
                    } else {
                        for (int32_t r_i = 0; r_i < rows; r_i++) {
                            CopyMem((APTR)sptr, (APTR)dptr, row_bytes);
                            sptr += doc->native_stride;
                            dptr += bpr;
                        }
                    }
                    UnLockBitMap(lock);
                    BltBitMapRastPort(bm, 0, 0, win->RPort,
                                      (WORD)(vox + dst_x),
                                      (WORD)(voy + dst_y + y_off),
                                      (WORD)bw, (WORD)rows, 0xC0);
                    y_off += rows;
                }
                if (ok) return;
            }
        }

        WritePixelArray((APTR)doc->display,
                        (UWORD)src_x, (UWORD)src_y,
                        (UWORD)(doc->width * sizeof(AimPixel)),
                        win->RPort,
                        (UWORD)(vox + dst_x),
                        (UWORD)(voy + dst_y),
                        (UWORD)bw, (UWORD)bh,
                        RECTFMT_RGBA);
        return;
    }

    int32_t vx0 = (r.x * zoom) / 100 + pan_x;
    int32_t vy0 = (r.y * zoom) / 100 + pan_y;
    int32_t vx1 = ((r.x + r.w) * zoom) / 100 + pan_x;
    int32_t vy1 = ((r.y + r.h) * zoom) / 100 + pan_y;
    if (vx0 < clip_vx0) vx0 = clip_vx0;
    if (vy0 < clip_vy0) vy0 = clip_vy0;
    if (vx1 > clip_vx1) vx1 = clip_vx1;
    if (vy1 > clip_vy1) vy1 = clip_vy1;
    int32_t bw = vx1 - vx0;
    int32_t bh = vy1 - vy0;
    if (bw <= 0 || bh <= 0) return;

    if (app->zoom_x_cap < bw) {
        free(app->zoom_x_lut);
        app->zoom_x_lut = (int32_t *)malloc((size_t)bw * sizeof(int32_t));
        app->zoom_x_cap = app->zoom_x_lut ? bw : 0;
    }
    if (!app->zoom_x_lut) return;

    for (int32_t i = 0; i < bw; i++) {
        int32_t dx = ((vx0 + i - pan_x) * 100) / zoom;
        if (dx < 0) dx = 0;
        if (dx >= doc->width) dx = doc->width - 1;
        app->zoom_x_lut[i] = dx;
    }

    const int32_t *xlut = app->zoom_x_lut;
    const BOOL fast_half = (zoom == 50) && (vx0 - pan_x) >= 0 &&
                           (((vx0 - pan_x + bw - 1) * 2) < doc->width);
    const int32_t half_off = (vx0 - pan_x) * 2;

    /* Zoomed Path B: Sample native_display directly into locked VRAM strip -> BltBitMapRastPort */
    if (use_native && app->rtg_blit_mode == RTG_BLIT_LOCKBM_NATIVE &&
        doc->native_display && doc->native_bpp > 0) {
        struct BitMap *bm = ensure_rtg_strip_bitmap(app, bw, bh);
        if (bm) {
            int32_t bpp = doc->native_bpp;
            ULONG row_bytes = (ULONG)bw * (ULONG)bpp;
            int32_t vy = vy0;
            BOOL ok = TRUE;
            while (vy < vy1) {
                int32_t strip_start = vy;
                while (vy < vy1) {
                    int32_t dy = (zoom == 50) ? ((vy - pan_y) * 2) : (((vy - pan_y) * 100) / zoom);
                    if (dy >= 0 && dy < doc->height) break;
                    vy++;
                    strip_start = vy;
                }
                if (vy >= vy1) break;

                APTR base = NULL;
                ULONG bpr = 0;
                APTR lock = LockBitMapTags(bm,
                                           LBMI_BASEADDRESS, (ULONG)&base,
                                           LBMI_BYTESPERROW, (ULONG)&bpr,
                                           TAG_DONE);
                if (!lock || !base || bpr < row_bytes) {
                    if (lock) UnLockBitMap(lock);
                    ok = FALSE;
                    break;
                }

                int32_t strip_rows = 0;
                int32_t prev_dy = -1;
                uint8_t *drow = (uint8_t *)base;
                while (vy < vy1 && strip_rows < app->rtg_strip_h) {
                    int32_t dy = (zoom == 50) ? ((vy - pan_y) * 2) : (((vy - pan_y) * 100) / zoom);
                    if (dy < 0 || dy >= doc->height) break;
                    if (dy == prev_dy && strip_rows > 0) {
                        CopyMem((APTR)(drow - bpr), (APTR)drow, row_bytes);
                    } else {
                        const uint8_t *srow = doc->native_display + (size_t)dy * (size_t)doc->native_stride;
                        sample_native_zoom_row(drow, srow, bpp, bw, xlut, fast_half, half_off);
                        prev_dy = dy;
                    }
                    drow += bpr;
                    strip_rows++;
                    vy++;
                }
                UnLockBitMap(lock);
                if (strip_rows > 0) {
                    BltBitMapRastPort(bm, 0, 0, win->RPort,
                                      (WORD)(vox + vx0),
                                      (WORD)(voy + strip_start),
                                      (WORD)bw, (WORD)strip_rows, 0xC0);
                }
            }
            if (ok) return;
        }
    }

    /* Zoomed Path A: Native ARGB32 / RGB24 zero-conversion WritePixelArray strip */
    if (use_native && app->rtg_blit_mode == RTG_BLIT_WPA_NATIVE &&
        doc->native_display && doc->native_bpp > 0 &&
        (app->rtg_native_fmt == AIM_PIXFMT_ARGB32 || app->rtg_native_fmt == AIM_PIXFMT_RGB24)) {
        int32_t bpp = doc->native_bpp;
        int32_t row_bytes = bw * bpp;
        int32_t need_bytes = row_bytes * ZOOM_STRIP_ROWS;
        if (app->native_scanline_cap < need_bytes) {
            free(app->native_scanline_buf);
            app->native_scanline_buf = (uint8_t *)malloc((size_t)need_bytes);
            app->native_scanline_cap = app->native_scanline_buf ? need_bytes : 0;
        }
        if (app->native_scanline_buf) {
            UBYTE rfmt = (app->rtg_native_fmt == AIM_PIXFMT_ARGB32) ? RECTFMT_ARGB : RECTFMT_RGB;
            int32_t vy = vy0;
            while (vy < vy1) {
                int32_t strip_start = vy;
                int32_t strip_rows  = 0;
                int32_t prev_dy     = -1;
                while (vy < vy1 && strip_rows < ZOOM_STRIP_ROWS) {
                    int32_t dy = (zoom == 50) ? ((vy - pan_y) * 2) : (((vy - pan_y) * 100) / zoom);
                    if (dy < 0 || dy >= doc->height) {
                        if (strip_rows > 0) break;
                        vy++;
                        strip_start = vy;
                        continue;
                    }
                    uint8_t *drow = app->native_scanline_buf + (size_t)strip_rows * (size_t)row_bytes;
                    if (dy == prev_dy && strip_rows > 0) {
                        memcpy(drow, drow - row_bytes, (size_t)row_bytes);
                    } else {
                        const uint8_t *srow = doc->native_display + (size_t)dy * (size_t)doc->native_stride;
                        sample_native_zoom_row(drow, srow, bpp, bw, xlut, fast_half, half_off);
                        prev_dy = dy;
                    }
                    strip_rows++;
                    vy++;
                }
                if (strip_rows > 0) {
                    WritePixelArray((APTR)app->native_scanline_buf,
                                    0, 0, (UWORD)row_bytes,
                                    win->RPort,
                                    (UWORD)(vox + vx0),
                                    (UWORD)(voy + strip_start),
                                    (UWORD)bw, (UWORD)strip_rows,
                                    rfmt);
                }
            }
            return;
        }
    }

    int32_t need_px = bw * ZOOM_STRIP_ROWS;
    if (app->scanline_cap < need_px) {
        free(app->scanline_buf);
        app->scanline_buf = (AimPixel *)malloc((size_t)need_px * sizeof(AimPixel));
        app->scanline_cap = app->scanline_buf ? need_px : 0;
    }
    if (!app->scanline_buf) return;

    if (is_ham_proof && app->proof_row_cap < doc->width) {
        free(app->proof_row_buf);
        app->proof_row_buf = (AimPixel *)malloc((size_t)doc->width * sizeof(AimPixel));
        app->proof_row_cap = app->proof_row_buf ? doc->width : 0;
    }

    int32_t vy = vy0;
    while (vy < vy1) {
        int32_t strip_start = vy;
        int32_t strip_rows  = 0;
        int32_t prev_dy     = -1;

        while (vy < vy1 && strip_rows < ZOOM_STRIP_ROWS) {
            int32_t dy = (zoom == 50) ? ((vy - pan_y) * 2) : (((vy - pan_y) * 100) / zoom);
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
                const AimPixel *spix = doc->display + (size_t)dy * (size_t)doc->width;
                if (is_ham_proof && app->proof_row_buf) {
                    aim_softproof_map_row(&app->soft_proof, spix, app->proof_row_buf, doc->width, dy);
                    const uint32_t *s32 = (const uint32_t *)app->proof_row_buf;
                    uint32_t *d32 = (uint32_t *)drow;
                    for (int32_t i = 0; i < bw; i++) d32[i] = s32[xlut[i]];
                } else {
                    const uint32_t *s32 = (const uint32_t *)spix;
                    uint32_t *d32 = (uint32_t *)drow;
                    if (fast_half) {
                        const uint32_t *sp = s32 + half_off;
                        for (int32_t i = 0; i < bw; i++) {
                            d32[i] = *sp;
                            sp += 2;
                        }
                    } else {
                        for (int32_t i = 0; i < bw; i++) d32[i] = s32[xlut[i]];
                    }
                    if (soft_proof) {
                        aim_softproof_map_row(&app->soft_proof, drow, drow, bw, dy);
                    }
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
                            (UWORD)(vox + vx0),
                            (UWORD)(voy + strip_start),
                            (UWORD)bw, (UWORD)strip_rows,
                            RECTFMT_RGBA);
        }
    }
}

static void blit_doc_rect_to(AmigaApp *app, struct Window *win, AimDocument *doc,
                             int32_t zoom, int32_t pan_x, int32_t pan_y, AimRect r) {
    int32_t vox, voy, inner_w, inner_h;
    amiga_canvas_viewport_rect(app, win, &vox, &voy, &inner_w, &inner_h);
    (void)vox; (void)voy;
    blit_doc_rect_clipped(app, win, doc, zoom, pan_x, pan_y, r, 0, 0, inner_w, inner_h);
}

static void blit_doc_rect(AmigaApp *app, AimRect r) {
    blit_doc_rect_to(app, app->win_canvas, app->editor.doc,
                     app->editor.zoom_pct, app->editor.pan_x, app->editor.pan_y, r);
}

static void draw_circle_outline(struct RastPort *rp, int32_t cx, int32_t cy, int32_t r,
                                int32_t min_x, int32_t min_y, int32_t max_x, int32_t max_y) {
    if (r < 1) return;
    /* Fast 16-segment polygon using RTG 2D hardware Move()/Draw() lines instead of 80+ WritePixel() locks.
     * Uses 8-way symmetry (only 3 multiplies total, zero static LUTs -> also avoids GCC emitting
     * negative-indexed 32-bit displacement @(end, -i*2) that trips Amiberry-Lite's AArch64 JIT). */
    int32_t a = (r * 237 + 128) >> 8; /* r * cos(22.5 deg) */
    int32_t b = (r * 181 + 128) >> 8; /* r * cos(45.0 deg) */
    int32_t c = (r *  98 + 128) >> 8; /* r * cos(67.5 deg) */
    const int32_t pts[17][2] = {
        { cx + r, cy     }, { cx + a, cy + c }, { cx + b, cy + b }, { cx + c, cy + a },
        { cx,     cy + r }, { cx - c, cy + a }, { cx - b, cy + b }, { cx - a, cy + c },
        { cx - r, cy     }, { cx - a, cy - c }, { cx - b, cy - b }, { cx - c, cy - a },
        { cx,     cy - r }, { cx + c, cy - a }, { cx + b, cy - b }, { cx + a, cy - c },
        { cx + r, cy     }
    };
    for (int i = 0; i < 16; i++) {
        int32_t px0 = pts[i][0],     py0 = pts[i][1];
        int32_t px1 = pts[i + 1][0], py1 = pts[i + 1][1];
        if ((px0 >= min_x || px1 >= min_x) && (px0 <= max_x || px1 <= max_x) &&
            (py0 >= min_y || py1 >= min_y) && (py0 <= max_y || py1 <= max_y)) {
            draw_clipped_line(rp, px0, py0, px1, py1, min_x, min_y, max_x, max_y);
        }
    }
}

static void draw_ellipse_outline(struct RastPort *rp, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                 int32_t min_x, int32_t min_y, int32_t max_x, int32_t max_y) {
    if (x0 > x1) { int32_t t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int32_t t = y0; y0 = y1; y1 = t; }
    int32_t rx = (x1 - x0) / 2, ry = (y1 - y0) / 2;
    if (rx < 1 || ry < 1) return;
    int32_t cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;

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
    int32_t min_x, min_y, vw, vh;
    amiga_canvas_viewport_rect(app, win, &min_x, &min_y, &vw, &vh);
    int32_t max_x = min_x + vw - 1;
    int32_t max_y = min_y + vh - 1;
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
        else if (x0 > max_x) x0 = max_x;
        if (y0 < min_y) y0 = min_y;
        else if (y0 > max_y) y0 = max_y;
        if (x1 < min_x) x1 = min_x;
        else if (x1 > max_x) x1 = max_x;
        if (y1 < min_y) y1 = min_y;
        else if (y1 > max_y) y1 = max_y;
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

    int32_t min_x, min_y, vw, vh;
    amiga_canvas_viewport_rect(app, win, &min_x, &min_y, &vw, &vh);
    int32_t max_x = min_x + vw - 1;
    int32_t max_y = min_y + vh - 1;
    if (wx0 < min_x) wx0 = min_x;
    if (wy0 < min_y) wy0 = min_y;
    if (wx1 > max_x) wx1 = max_x;
    if (wy1 > max_y) wy1 = max_y;
    if (wx1 < wx0 || wy1 < wy0) return;

    int32_t vx0 = wx0 - min_x, vy0 = wy0 - min_y;
    int32_t vx1 = wx1 - min_x, vy1 = wy1 - min_y;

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

    /* Restore any 400%+ pixel grid lines and guides that intersect this patch */
    struct RastPort *rp = win->RPort;
    int32_t z = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;
    if (app->prefs.show_pixel_grid && z >= 400) {
        ULONG grid_col = 0xFF5A6070UL;
        int32_t gy0 = wy0 < min_y + dvy0 ? min_y + dvy0 : wy0;
        int32_t gy1 = wy1 > min_y + dvy1 - 1 ? min_y + dvy1 - 1 : wy1;
        int32_t gx0 = wx0 < min_x + dvx0 ? min_x + dvx0 : wx0;
        int32_t gx1 = wx1 > min_x + dvx1 - 1 ? min_x + dvx1 - 1 : wx1;
        if (gy1 >= gy0) {
            for (int32_t x = dx0; x <= dx1; x++) {
                int32_t vx, dummy;
                aim_editor_doc_to_view(&app->editor, x, 0, &vx, &dummy);
                int32_t sx = min_x + vx;
                if (sx >= wx0 && sx <= wx1) {
                    FillPixelArray(rp, (UWORD)sx, (UWORD)gy0, 1, (UWORD)(gy1 - gy0 + 1), grid_col);
                }
            }
        }
        if (gx1 >= gx0) {
            for (int32_t y = dy0; y <= dy1; y++) {
                int32_t dummy, vy;
                aim_editor_doc_to_view(&app->editor, 0, y, &dummy, &vy);
                int32_t sy = min_y + vy;
                if (sy >= wy0 && sy <= wy1) {
                    FillPixelArray(rp, (UWORD)gx0, (UWORD)sy, (UWORD)(gx1 - gx0 + 1), 1, grid_col);
                }
            }
        }
    }
    if (app->prefs.show_tile_grid &&
        app->prefs.tile_grid_w > 0 && app->prefs.tile_grid_h > 0) {
        int32_t tw = app->prefs.tile_grid_w;
        int32_t th = app->prefs.tile_grid_h;
        int32_t step_px_x = (tw * z) / 100;
        int32_t step_px_y = (th * z) / 100;
        ULONG tile_col = 0xFFD0A030UL;
        int32_t gy0 = wy0 < min_y + dvy0 ? min_y + dvy0 : wy0;
        int32_t gy1 = wy1 > min_y + dvy1 - 1 ? min_y + dvy1 - 1 : wy1;
        int32_t gx0 = wx0 < min_x + dvx0 ? min_x + dvx0 : wx0;
        int32_t gx1 = wx1 > min_x + dvx1 - 1 ? min_x + dvx1 - 1 : wx1;
        if (step_px_x >= 4 && gy1 >= gy0) {
            int32_t x_start = (dx0 / tw) * tw;
            for (int32_t x = x_start; x <= dx1; x += tw) {
                if (x < 0 || x > doc->width) continue;
                int32_t vx, dummy;
                aim_editor_doc_to_view(&app->editor, x, 0, &vx, &dummy);
                int32_t sx = min_x + vx;
                if (sx >= wx0 && sx <= wx1) {
                    FillPixelArray(rp, (UWORD)sx, (UWORD)gy0, 1, (UWORD)(gy1 - gy0 + 1), tile_col);
                }
            }
        }
        if (step_px_y >= 4 && gx1 >= gx0) {
            int32_t y_start = (dy0 / th) * th;
            for (int32_t y = y_start; y <= dy1; y += th) {
                if (y < 0 || y > doc->height) continue;
                int32_t dummy, vy;
                aim_editor_doc_to_view(&app->editor, 0, y, &dummy, &vy);
                int32_t sy = min_y + vy;
                if (sy >= wy0 && sy <= wy1) {
                    FillPixelArray(rp, (UWORD)gx0, (UWORD)sy, (UWORD)(gx1 - gx0 + 1), 1, tile_col);
                }
            }
        }
    }
    if (app->prefs.show_guides && doc->guide_count > 0) {
        for (int32_t i = 0; i < doc->guide_count; i++) {
            int32_t vx, vy;
            if (doc->guides[i].vertical) {
                aim_editor_doc_to_view(&app->editor, doc->guides[i].pos, 0, &vx, &vy);
                int32_t sx = min_x + vx;
                if (sx >= wx0 && sx <= wx1) {
                    FillPixelArray(rp, (UWORD)sx, (UWORD)wy0, 1, (UWORD)(wy1 - wy0 + 1), AIM_UI_GUIDE);
                }
            } else {
                aim_editor_doc_to_view(&app->editor, 0, doc->guides[i].pos, &vx, &vy);
                int32_t sy = min_y + vy;
                if (sy >= wy0 && sy <= wy1) {
                    FillPixelArray(rp, (UWORD)wx0, (UWORD)sy, (UWORD)(wx1 - wx0 + 1), 1, AIM_UI_GUIDE);
                }
            }
        }
    }
}

/* ==================== Live Anti-Aliased Text Cursor Preview ==================== */

static BOOL ensure_text_preview_cache(AmigaApp *app) {
    amiga_panels_commit_strings(app);
    AimEditorState *ed = &app->editor;
    if (!ed->text_string[0]) return FALSE;

    BOOL same = (app->text_prev_pix != NULL &&
                 app->text_prev_size == ed->font_size &&
                 app->text_prev_color.r == ed->fg_color.r &&
                 app->text_prev_color.g == ed->fg_color.g &&
                 app->text_prev_color.b == ed->fg_color.b &&
                 app->text_prev_align == ed->text_align &&
                 app->text_prev_leading == ed->text_line_spacing &&
                 app->text_prev_tracking == ed->text_letter_spacing &&
                 app->text_prev_style == ed->text_style &&
                 app->text_prev_outw == ed->text_outline_width &&
                 app->text_prev_outcol.r == ed->text_outline_color.r &&
                 app->text_prev_outcol.g == ed->text_outline_color.g &&
                 app->text_prev_outcol.b == ed->text_outline_color.b &&
                 strcmp(app->text_prev_str, ed->text_string) == 0 &&
                 strcmp(app->text_prev_font, ed->font_name) == 0);
    if (same) return TRUE;

    free(app->text_prev_pix);
    app->text_prev_pix = NULL;
    app->text_prev_w = app->text_prev_h = 0;

    AimTextProps tp;
    aim_text_props_defaults(&tp);
    tp.text           = ed->text_string;
    tp.font_name      = ed->font_name;
    tp.font_size      = ed->font_size;
    tp.color          = ed->fg_color;
    tp.align          = ed->text_align;
    tp.line_spacing   = ed->text_line_spacing;
    tp.letter_spacing = ed->text_letter_spacing;
    tp.style_flags    = ed->text_style;
    tp.outline_width  = ed->text_outline_width;
    tp.outline_color  = ed->text_outline_color;

    if (!aim_text_render_bitmap_ex(&tp, &app->text_prev_pix,
                                   &app->text_prev_w, &app->text_prev_h)) {
        return FALSE;
    }
    snprintf(app->text_prev_str, sizeof(app->text_prev_str), "%s", ed->text_string);
    snprintf(app->text_prev_font, sizeof(app->text_prev_font), "%s", ed->font_name);
    app->text_prev_size     = ed->font_size;
    app->text_prev_color    = ed->fg_color;
    app->text_prev_align    = ed->text_align;
    app->text_prev_leading  = ed->text_line_spacing;
    app->text_prev_tracking = ed->text_letter_spacing;
    app->text_prev_style    = ed->text_style;
    app->text_prev_outw     = ed->text_outline_width;
    app->text_prev_outcol   = ed->text_outline_color;
    return TRUE;
}

static void draw_text_cursor_preview(AmigaApp *app) {
    struct Window *win = app->win_canvas;
    AimDocument *doc = app->editor.doc;
    if (!win || !doc || !ensure_text_preview_cache(app)) return;

    int32_t min_x, min_y, vw, vh;
    amiga_canvas_viewport_rect(app, win, &min_x, &min_y, &vw, &vh);
    int32_t max_x = min_x + vw - 1;
    int32_t max_y = min_y + vh - 1;
    int32_t zoom  = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;

    int32_t align_dx = app->editor.hover_doc_x;
    if (app->editor.text_align == AIM_TEXT_ALIGN_CENTER)      align_dx -= app->text_prev_w / 2;
    else if (app->editor.text_align == AIM_TEXT_ALIGN_RIGHT)  align_dx -= app->text_prev_w;

    int32_t vx0, vy0, vx1, vy1;
    aim_editor_doc_to_view(&app->editor, align_dx, app->editor.hover_doc_y, &vx0, &vy0);
    aim_editor_doc_to_view(&app->editor, align_dx + app->text_prev_w,
                           app->editor.hover_doc_y + app->text_prev_h, &vx1, &vy1);

    int32_t wx0 = min_x + vx0, wy0 = min_y + vy0;
    int32_t wx1 = min_x + vx1 - 1, wy1 = min_y + vy1 - 1;
    if (wx0 < min_x) wx0 = min_x;
    if (wy0 < min_y) wy0 = min_y;
    if (wx1 > max_x) wx1 = max_x;
    if (wy1 > max_y) wy1 = max_y;
    if (wx1 < wx0 || wy1 < wy0) return;

    int32_t bw = wx1 - wx0 + 1;
    int32_t bh = wy1 - wy0 + 1;
    if (bw > 512) { bw = 512; wx1 = wx0 + bw - 1; }
    if (bh > 160) { bh = 160; wy1 = wy0 + bh - 1; }
    int32_t need = bw * bh;
    if (app->text_prev_comp_cap < need) {
        free(app->text_prev_comp);
        app->text_prev_comp = (AimPixel *)malloc((size_t)need * sizeof(AimPixel));
        app->text_prev_comp_cap = app->text_prev_comp ? need : 0;
    }
    if (!app->text_prev_comp) return;

    AimPixel well = aim_rgba(36, 39, 49, 255);
    for (int32_t y = 0; y < bh; y++) {
        int32_t vy = (wy0 + y) - min_y;
        int32_t dy = ((vy - app->editor.pan_y) * 100) / zoom;
        int32_t ty = dy - app->editor.hover_doc_y;
        AimPixel *drow = app->text_prev_comp + (size_t)y * (size_t)bw;

        for (int32_t x = 0; x < bw; x++) {
            int32_t vx = (wx0 + x) - min_x;
            int32_t dx = ((vx - app->editor.pan_x) * 100) / zoom;
            int32_t tx = dx - align_dx;

            AimPixel bg = (dx >= 0 && dx < doc->width && dy >= 0 && dy < doc->height)
                          ? doc->display[(size_t)dy * (size_t)doc->width + (size_t)dx] : well;
            if (tx >= 0 && tx < app->text_prev_w && ty >= 0 && ty < app->text_prev_h) {
                AimPixel sp = app->text_prev_pix[(size_t)ty * (size_t)app->text_prev_w + (size_t)tx];
                if (sp.a > 0) {
                    /* Slight 82% preview translucency so underlying canvas remains visible */
                    uint32_t sa = div255_c((uint32_t)sp.a * 210U);
                    uint32_t inv = 255U - sa;
                    bg = aim_rgba((uint8_t)div255_c(sp.r * sa + bg.r * inv),
                                  (uint8_t)div255_c(sp.g * sa + bg.g * inv),
                                  (uint8_t)div255_c(sp.b * sa + bg.b * inv), 255);
                }
            }
            drow[x] = bg;
        }
    }

    WritePixelArray((APTR)app->text_prev_comp, 0, 0, (UWORD)(bw * sizeof(AimPixel)),
                    win->RPort, (UWORD)wx0, (UWORD)wy0, (UWORD)bw, (UWORD)bh, RECTFMT_RGBA);

    app->ov_has_text = TRUE;
    app->ov_text_wx0 = wx0;
    app->ov_text_wy0 = wy0;
    app->ov_text_wx1 = wx1;
    app->ov_text_wy1 = wy1;
}

static void erase_overlay(AmigaApp *app) {
    if (app->ov_has_text) {
        restore_win_patch(app, app->ov_text_wx0, app->ov_text_wy0,
                               app->ov_text_wx1, app->ov_text_wy1);
        app->ov_has_text = FALSE;
    }
    if (!app->overlay_drawn) return;
    BOOL has_guides = (app->prefs.show_guides && app->editor.doc && app->editor.doc->guide_count > 0);
    BOOL has_grid   = (app->prefs.show_pixel_grid && app->editor.zoom_pct >= 400) ||
                      app->prefs.show_tile_grid;
    /* During an active stroke/drag, ALWAYS use instant XOR erase instead of restore_win_patch()
     * so brush moves never pay an extra VRAM blit just to erase the cursor circle! */
    if (!app->editor.dragging && !app->ov_has_rb && app->editor.doc && !app->editor.doc->has_selection &&
        app->editor.sym_mode == AIM_SYM_NONE && app->editor.path_count == 0 &&
        !has_guides && !has_grid) {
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
    if (app->panning) return;

    int32_t ox, oy, vw, vh;
    amiga_canvas_viewport_rect(app, win, &ox, &oy, &vw, &vh);
    (void)vw; (void)vh;
    app->ov_rad = 0;
    app->ov_has_rb = FALSE;
    app->ov_has_clone = FALSE;

    /* Live true-color anti-aliased Text cursor preview when placing new text
     * (suppressed while typing, dragging a text box/handle, hovering an existing text layer,
     * or when editor text fields belong to a previously selected text layer) */
    if (app->editor.active_tool == AIM_TOOL_TEXT && app->editor.hover_valid) {
        if (app->text_box_dragging || app->text_edit_active || app->text_from_existing_layer) return;
        AimLayer *act_t = app->editor.doc ? aim_doc_active_layer(app->editor.doc) : NULL;
        int32_t z = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;
        int32_t htol = (7 * 100) / z;
        if (htol < 5) htol = 5;
        BOOL over_handle = (!app->text_place_new && act_t && act_t->is_text_layer &&
                            aim_text_hit_handle(act_t, app->editor.hover_doc_x,
                                                app->editor.hover_doc_y, htol) >= 0);
        BOOL over_existing = over_handle ||
                             (!app->text_place_new && app->editor.doc &&
                              aim_text_hit_test(app->editor.doc,
                                                app->editor.hover_doc_x,
                                                app->editor.hover_doc_y) >= 0);
        if (!over_existing) {
            draw_text_cursor_preview(app);
        }
        return;
    }

    /* Suppress brush circle outline while actively painting a stroke (hardware cursor + live ink
     * already show position; avoids XOR erase+redraw overhead on every brush move!). */
    if (app->editor.hover_valid && !app->editor.dragging &&
        aim_tool_uses_brush_cursor(app->editor.active_tool)) {
        int32_t vx, vy;
        aim_editor_doc_to_view(&app->editor, app->editor.hover_doc_x, app->editor.hover_doc_y, &vx, &vy);
        app->ov_cx = ox + vx;
        app->ov_cy = oy + vy;
        app->ov_rad = (app->editor.brush.diameter * app->editor.zoom_pct) / 200;
        if (app->ov_rad < 2) app->ov_rad = 2;
    }

    if ((app->editor.active_tool == AIM_TOOL_CLONE || app->editor.active_tool == AIM_TOOL_HEAL) &&
        app->editor.clone_has_src) {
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

    if (app->editor.dragging &&
        (aim_tool_has_rubberband(app->editor.active_tool) ||
         app->editor.active_tool == AIM_TOOL_CROP)) {
        int32_t vx0, vy0, vx1, vy1;
        aim_editor_doc_to_view(&app->editor, app->editor.drag_start_x, app->editor.drag_start_y, &vx0, &vy0);
        aim_editor_doc_to_view(&app->editor, app->editor.last_doc_x, app->editor.last_doc_y, &vx1, &vy1);
        app->ov_rb_tool = (app->editor.active_tool == AIM_TOOL_CROP)
                          ? AIM_TOOL_RECT : app->editor.active_tool;
        app->ov_x0 = ox + vx0; app->ov_y0 = oy + vy0;
        app->ov_x1 = ox + vx1; app->ov_y1 = oy + vy1;
        app->ov_has_rb = TRUE;
    } else if (app->editor.poly_active && app->editor.lasso_pts &&
               app->editor.lasso_count >= 1 && app->editor.hover_valid) {
        AimPoint last = app->editor.lasso_pts[app->editor.lasso_count - 1];
        int32_t vx0, vy0, vx1, vy1;
        aim_editor_doc_to_view(&app->editor, last.x, last.y, &vx0, &vy0);
        aim_editor_doc_to_view(&app->editor, app->editor.hover_doc_x, app->editor.hover_doc_y, &vx1, &vy1);
        app->ov_rb_tool = AIM_TOOL_LINE;
        app->ov_x0 = ox + vx0; app->ov_y0 = oy + vy0;
        app->ov_x1 = ox + vx1; app->ov_y1 = oy + vy1;
        app->ov_has_rb = TRUE;
    }

    if (app->ov_rad > 0 || app->ov_has_rb || app->ov_has_clone) {
        xor_live_overlay(app);
        app->overlay_drawn = TRUE;
    }
}

static AimRect calc_visible_doc_rect(const AmigaApp *app, struct Window *win, const AimDocument *doc,
                                     int32_t zoom, int32_t pan_x, int32_t pan_y) {
    if (!win || !doc) return aim_rect_make(0, 0, 0, 0);
    int32_t vox, voy, inner_w, inner_h;
    amiga_canvas_viewport_rect(app, win, &vox, &voy, &inner_w, &inner_h);
    (void)vox; (void)voy;
    if (inner_w <= 0 || inner_h <= 0) return aim_rect_make(0, 0, 0, 0);
    if (zoom <= 0) zoom = 100;

    int32_t dx0 = ((-pan_x) * 100) / zoom - 2;
    int32_t dy0 = ((-pan_y) * 100) / zoom - 2;
    int32_t dx1 = ((inner_w - pan_x) * 100 + zoom - 1) / zoom + 2;
    int32_t dy1 = ((inner_h - pan_y) * 100 + zoom - 1) / zoom + 2;
    if (dx0 < 0) dx0 = 0;
    if (dy0 < 0) dy0 = 0;
    if (dx1 > doc->width)  dx1 = doc->width;
    if (dy1 > doc->height) dy1 = doc->height;
    if (dx1 <= dx0 || dy1 <= dy0) return aim_rect_make(0, 0, 0, 0);
    return aim_rect_make(dx0, dy0, dx1 - dx0, dy1 - dy0);
}

void amiga_canvas_redraw_slot(AmigaApp *app, int32_t slot_idx) {
    if (!app || slot_idx < 0 || slot_idx >= AIM_MAX_DOCS) return;
    AmigaDocSlot *s = &app->docs[slot_idx];
    if (!s->used || !s->win || !s->doc) return;

    struct Window *win = s->win;
    AimDocument *doc = s->doc;
    BOOL is_active = (slot_idx == app->active_doc_slot);

    if (is_active) {
        app->overlay_drawn = FALSE;
        app->ov_has_text = FALSE;
    }

    int32_t vox, voy, inner_w, inner_h;
    amiga_canvas_viewport_rect(app, win, &vox, &voy, &inner_w, &inner_h);
    int32_t z  = is_active ? app->editor.zoom_pct : s->zoom_pct;
    int32_t px = is_active ? app->editor.pan_x    : s->pan_x;
    int32_t py = is_active ? app->editor.pan_y    : s->pan_y;
    if (z <= 0) z = 100;

    /* Fill ONLY the 0..4 margin strips outside the document (zero overdraw & zero flicker!) */
    if (inner_w > 0 && inner_h > 0) {
        int32_t bx0 = px;
        int32_t by0 = py;
        int32_t bx1 = (doc->width * z) / 100 + px;
        int32_t by1 = (doc->height * z) / 100 + py;
        int32_t cx0 = bx0 < 0 ? 0 : (bx0 > inner_w ? inner_w : bx0);
        int32_t cy0 = by0 < 0 ? 0 : (by0 > inner_h ? inner_h : by0);
        int32_t cx1 = bx1 < 0 ? 0 : (bx1 > inner_w ? inner_w : bx1);
        int32_t cy1 = by1 < 0 ? 0 : (by1 > inner_h ? inner_h : by1);

        if (cx1 <= cx0 || cy1 <= cy0) {
            FillPixelArray(win->RPort, (UWORD)vox, (UWORD)voy,
                           (UWORD)inner_w, (UWORD)inner_h, AIM_UI_WELL);
        } else {
            if (cy0 > 0) {
                FillPixelArray(win->RPort, (UWORD)vox, (UWORD)voy,
                               (UWORD)inner_w, (UWORD)cy0, AIM_UI_WELL);
            }
            if (cy1 < inner_h) {
                FillPixelArray(win->RPort, (UWORD)vox, (UWORD)(voy + cy1),
                               (UWORD)inner_w, (UWORD)(inner_h - cy1), AIM_UI_WELL);
            }
            if (cx0 > 0) {
                FillPixelArray(win->RPort, (UWORD)vox, (UWORD)(voy + cy0),
                               (UWORD)cx0, (UWORD)(cy1 - cy0), AIM_UI_WELL);
            }
            if (cx1 < inner_w) {
                FillPixelArray(win->RPort, (UWORD)(vox + cx1), (UWORD)(voy + cy0),
                               (UWORD)(inner_w - cx1), (UWORD)(cy1 - cy0), AIM_UI_WELL);
            }
        }
    }

    AimRect vis = calc_visible_doc_rect(app, win, doc, z, px, py);
    BOOL need_busy = FALSE;
    if (!aim_rect_empty(doc->dirty)) {
        AimRect vd = aim_rect_intersect(doc->dirty, vis);
        if ((int64_t)vd.w * (int64_t)vd.h > 32768) need_busy = TRUE;
    }
    if (!need_busy && app->prefs.native_rtg_blit && app->rtg_native_fmt != AIM_PIXFMT_NONE &&
        doc->native_fmt != app->rtg_native_fmt && (int64_t)doc->width * (int64_t)doc->height > 65536) {
        need_busy = TRUE;
    }
    if (!need_busy && !app->panning && !app->nav_dragging &&
        (int64_t)vis.w * (int64_t)vis.h > 131072) {
        need_busy = TRUE;
    }
    if (need_busy) amiga_busy_begin(app, win, "Rendering canvas...");

    if (!aim_rect_empty(doc->dirty)) {
        aim_doc_composite_viewport(doc, vis, false);
    }
    if (!aim_rect_empty(vis)) {
        blit_doc_rect_to(app, win, doc, z, px, py, vis);
    }

    if (is_active) {
        draw_selection_overlay(app);
        amiga_canvas_draw_rulers(app);
        if (!need_busy) amiga_canvas_draw_status_bar(app);
        amiga_canvas_update_overlay(app);
        if (app->win_nav) {
            amiga_navigator_redraw_viewport(app);
            if (!app->nav_dragging && !app->panning) {
                amiga_defer_thumbs(app, FALSE, TRUE);
            }
        }
        if (app->win_history) amiga_history_redraw(app);
    }
    if (need_busy) amiga_busy_end(app, win);
}

void amiga_canvas_redraw_all(AmigaApp *app) {
    if (!app || app->active_doc_slot < 0) return;
    amiga_canvas_redraw_slot(app, app->active_doc_slot);
}

static BOOL redraw_viewport_strip(AmigaApp *app, struct Window *win, AimDocument *doc,
                                  int32_t z, int32_t px, int32_t py,
                                  int32_t vox, int32_t voy,
                                  int32_t svx0, int32_t svy0, int32_t svw, int32_t svh) {
    BOOL did_composite = FALSE;
    if (svw <= 0 || svh <= 0) return FALSE;
    int32_t svx1 = svx0 + svw;
    int32_t svy1 = svy0 + svh;

    int32_t bx0 = px;
    int32_t by0 = py;
    int32_t bx1 = (doc->width * z) / 100 + px;
    int32_t by1 = (doc->height * z) / 100 + py;

    int32_t cx0 = bx0 < svx0 ? svx0 : (bx0 > svx1 ? svx1 : bx0);
    int32_t cy0 = by0 < svy0 ? svy0 : (by0 > svy1 ? svy1 : by0);
    int32_t cx1 = bx1 < svx0 ? svx0 : (bx1 > svx1 ? svx1 : bx1);
    int32_t cy1 = by1 < svy0 ? svy0 : (by1 > svy1 ? svy1 : by1);

    /* Fill only the out-of-document well portion inside this exposed strip */
    if (cx1 <= cx0 || cy1 <= cy0) {
        FillPixelArray(win->RPort, (UWORD)(vox + svx0), (UWORD)(voy + svy0),
                       (UWORD)svw, (UWORD)svh, AIM_UI_WELL);
    } else {
        if (cy0 > svy0) {
            FillPixelArray(win->RPort, (UWORD)(vox + svx0), (UWORD)(voy + svy0),
                           (UWORD)svw, (UWORD)(cy0 - svy0), AIM_UI_WELL);
        }
        if (cy1 < svy1) {
            FillPixelArray(win->RPort, (UWORD)(vox + svx0), (UWORD)(voy + cy1),
                           (UWORD)svw, (UWORD)(svy1 - cy1), AIM_UI_WELL);
        }
        if (cx0 > svx0) {
            FillPixelArray(win->RPort, (UWORD)(vox + svx0), (UWORD)(voy + cy0),
                           (UWORD)(cx0 - svx0), (UWORD)(cy1 - cy0), AIM_UI_WELL);
        }
        if (cx1 < svx1) {
            FillPixelArray(win->RPort, (UWORD)(vox + cx1), (UWORD)(voy + cy0),
                           (UWORD)(svx1 - cx1), (UWORD)(cy1 - cy0), AIM_UI_WELL);
        }

        int32_t dx0 = ((cx0 - px) * 100) / z - 2;
        int32_t dy0 = ((cy0 - py) * 100) / z - 2;
        int32_t dx1 = ((cx1 - px) * 100 + z - 1) / z + 2;
        int32_t dy1 = ((cy1 - py) * 100 + z - 1) / z + 2;
        if (dx0 < 0) dx0 = 0;
        if (dy0 < 0) dy0 = 0;
        if (dx1 > doc->width)  dx1 = doc->width;
        if (dy1 > doc->height) dy1 = doc->height;
        if (dx1 > dx0 && dy1 > dy0) {
            AimRect sr = aim_rect_make(dx0, dy0, dx1 - dx0, dy1 - dy0);
            if (!aim_rect_empty(doc->dirty)) {
                AimRect comp = aim_doc_composite_viewport(doc, sr, false);
                if (!aim_rect_empty(comp)) did_composite = TRUE;
            }
            blit_doc_rect_clipped(app, win, doc, z, px, py, sr, svx0, svy0, svx1, svy1);
        }
    }

    /* Draw any visible snap guide segments intersecting this strip */
    if (app->prefs.show_guides && doc->guide_count > 0) {
        for (int32_t i = 0; i < doc->guide_count; i++) {
            int32_t vx, vy;
            if (doc->guides[i].vertical) {
                aim_editor_doc_to_view(&app->editor, doc->guides[i].pos, 0, &vx, &vy);
                if (vx >= svx0 && vx < svx1) {
                    FillPixelArray(win->RPort, (UWORD)(vox + vx), (UWORD)(voy + svy0),
                                   1, (UWORD)svh, AIM_UI_GUIDE);
                }
            } else {
                aim_editor_doc_to_view(&app->editor, 0, doc->guides[i].pos, &vx, &vy);
                if (vy >= svy0 && vy < svy1) {
                    FillPixelArray(win->RPort, (UWORD)(vox + svx0), (UWORD)(voy + vy),
                                   (UWORD)svw, 1, AIM_UI_GUIDE);
                }
            }
        }
    }
    return did_composite;
}

void amiga_canvas_set_pan(AmigaApp *app, int32_t new_pan_x, int32_t new_pan_y) {
    if (!app || app->active_doc_slot < 0 || !app->win_canvas || !app->editor.doc) return;
    int32_t dx = new_pan_x - app->editor.pan_x;
    int32_t dy = new_pan_y - app->editor.pan_y;
    if (dx == 0 && dy == 0) return;

    app->editor.pan_x = new_pan_x;
    app->editor.pan_y = new_pan_y;
    AmigaDocSlot *s = &app->docs[app->active_doc_slot];
    s->pan_x = new_pan_x;
    s->pan_y = new_pan_y;

    struct Window *win = app->win_canvas;
    AimDocument *doc = app->editor.doc;
    int32_t z = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;

    int32_t vox, voy, inner_w, inner_h;
    amiga_canvas_viewport_rect(app, win, &vox, &voy, &inner_w, &inner_h);

    int32_t adx = dx < 0 ? -dx : dx;
    int32_t ady = dy < 0 ? -dy : dy;
    AimLayer *act = aim_doc_active_layer(doc);
    BOOL has_text_box = (app->editor.active_tool == AIM_TOOL_TEXT && act && act->is_text_layer);
    BOOL unobstructed = (win->WLayer && win->WLayer->ClipRect && win->WLayer->ClipRect->Next == NULL);
    BOOL can_hw_scroll = app->prefs.native_rtg_blit &&
                         unobstructed &&
                         inner_w > 0 && inner_h > 0 &&
                         adx < inner_w && ady < inner_h &&
                         !doc->has_selection &&
                         !app->editor.poly_active &&
                         !app->editor.crop_has_rect &&
                         app->editor.sym_mode == AIM_SYM_NONE &&
                         app->editor.path_count == 0 &&
                         !has_text_box &&
                         !app->prefs.show_tile_grid &&
                         !(app->prefs.show_pixel_grid && z >= 400);

    if (!can_hw_scroll) {
        amiga_canvas_redraw_all(app);
        return;
    }

    erase_overlay(app);

    int32_t copy_w = inner_w - adx;
    int32_t copy_h = inner_h - ady;
    int32_t src_x  = vox + (dx < 0 ? -dx : 0);
    int32_t dst_x  = vox + (dx > 0 ?  dx : 0);
    int32_t src_y  = voy + (dy < 0 ? -dy : 0);
    int32_t dst_y  = voy + (dy > 0 ?  dy : 0);

    /* Hardware RTG VRAM->VRAM 2D blitter shift of the overlapping viewport */
    ClipBlit(win->RPort, (WORD)src_x, (WORD)src_y,
             win->RPort, (WORD)dst_x, (WORD)dst_y,
             (WORD)copy_w, (WORD)copy_h, 0xC0);

    /* Redraw ONLY the 1..2 newly exposed edge strips */
    int32_t mid_y0 = 0;
    int32_t mid_h  = inner_h;
    BOOL did_comp  = FALSE;
    if (dy > 0) {
        if (redraw_viewport_strip(app, win, doc, z, new_pan_x, new_pan_y,
                                  vox, voy, 0, 0, inner_w, dy)) did_comp = TRUE;
        mid_y0 = dy;
        mid_h  = inner_h - dy;
    } else if (dy < 0) {
        if (redraw_viewport_strip(app, win, doc, z, new_pan_x, new_pan_y,
                                  vox, voy, 0, inner_h + dy, inner_w, -dy)) did_comp = TRUE;
        mid_h = inner_h + dy;
    }
    if (dx > 0 && mid_h > 0) {
        if (redraw_viewport_strip(app, win, doc, z, new_pan_x, new_pan_y,
                                  vox, voy, 0, mid_y0, dx, mid_h)) did_comp = TRUE;
    } else if (dx < 0 && mid_h > 0) {
        if (redraw_viewport_strip(app, win, doc, z, new_pan_x, new_pan_y,
                                  vox, voy, inner_w + dx, mid_y0, -dx, mid_h)) did_comp = TRUE;
    }

    amiga_canvas_draw_rulers(app);
    amiga_canvas_update_overlay(app);
    if (app->win_nav) {
        amiga_navigator_redraw_viewport(app);
        if (did_comp) amiga_defer_thumbs(app, FALSE, TRUE);
    }
}

void amiga_defer_thumbs(AmigaApp *app, BOOL layers, BOOL nav) {
    if (!app) return;
    if (layers) app->defer_layers_thumb = TRUE;
    if (nav && app->win_nav) app->defer_nav_thumb = TRUE;
    if (app->defer_layers_thumb || app->defer_nav_thumb) {
        /* 8 Intuiticks (~800 ms idle debounce) so consecutive brush strokes are never interrupted */
        app->defer_ticks = 8;
    }
}

void amiga_canvas_flush_dirty_interactive(AmigaApp *app, BOOL allow_draft) {
    AimDocument *doc = app->editor.doc;
    struct Window *win = app->win_canvas;
    if (!app || !doc || !win) return;
    if (aim_rect_empty(doc->dirty)) return;

    AimRect vis = calc_visible_doc_rect(app, win, doc, app->editor.zoom_pct,
                                        app->editor.pan_x, app->editor.pan_y);
    if (aim_rect_empty(vis)) return;

    AimRect vis_dirty = aim_rect_intersect(doc->dirty, vis);
    if (aim_rect_empty(vis_dirty)) return;

    int64_t area = (int64_t)vis_dirty.w * (int64_t)vis_dirty.h;
    /* True 2x2 half-res proxy (~4x fewer pixels) when zoomed out <= 50% on large layer ops;
     * 1x2 scanline draft (~2x fewer pixels) on large 100%+ drags. */
    bool half_xy = allow_draft && (app->editor.zoom_pct <= 50) && (area > 8192);
    bool half_y  = half_xy || (allow_draft && (area > 48000));
    BOOL need_busy = (!half_xy && area > 48000) || (half_xy && area > 196608);
    if (need_busy) amiga_busy_begin(app, win, half_y ? "Updating preview..." : "Rendering...");

    AimRect done = aim_doc_composite_viewport_ex(doc, vis, half_xy, half_y);
    if (!aim_rect_empty(done)) {
        if (half_y) {
            app->move_used_draft = TRUE;
            app->move_draft_dirty = aim_rect_union(app->move_draft_dirty, done);
        }
        erase_overlay(app);
        blit_doc_rect(app, done);
        BOOL need_sel_ov = doc->has_selection || app->editor.poly_active || app->editor.crop_has_rect ||
                           (app->prefs.show_guides && doc->guide_count > 0) ||
                           (app->prefs.show_pixel_grid && app->editor.zoom_pct >= 400) ||
                           app->prefs.show_tile_grid ||
                           app->editor.sym_mode != AIM_SYM_NONE || app->editor.path_count > 0 ||
                           app->editor.active_tool == AIM_TOOL_TEXT;
        if (need_sel_ov) {
            draw_selection_overlay(app);
        }
        amiga_canvas_update_overlay(app);
    }
    if (need_busy) amiga_busy_end(app, win);
}

void amiga_canvas_refine_draft(AmigaApp *app) {
    if (!app || !app->move_used_draft || !app->editor.doc) return;
    AimRect dr = app->move_draft_dirty;
    app->move_used_draft = FALSE;
    app->move_draft_dirty = aim_rect_make(0, 0, 0, 0);
    if (!aim_rect_empty(dr)) {
        aim_doc_mark_dirty(app->editor.doc, dr);
        amiga_canvas_flush_dirty(app);
    }
}

void amiga_canvas_xor_text_box(AmigaApp *app) {
    if (!app) return;
    draw_active_text_box(app);
}

void amiga_canvas_flush_text_edit(AmigaApp *app) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    struct Window *win = app ? app->win_canvas : NULL;
    if (!app || !doc || !win) return;

    AimRect vis = calc_visible_doc_rect(app, win, doc, app->editor.zoom_pct,
                                        app->editor.pan_x, app->editor.pan_y);
    if (!aim_rect_empty(doc->dirty) && !aim_rect_empty(vis)) {
        AimRect dirty = aim_doc_composite_viewport(doc, vis, false);
        if (!aim_rect_empty(dirty)) {
            erase_overlay(app);
            blit_doc_rect(app, dirty);
            if ((app->prefs.show_guides && doc->guide_count > 0) ||
                (app->prefs.show_pixel_grid && app->editor.zoom_pct >= 400) ||
                app->prefs.show_tile_grid) {
                draw_pixel_grid_and_guides(app);
            }
        }
    }
    draw_active_text_box(app);
    amiga_defer_thumbs(app, TRUE, TRUE);
}

void amiga_canvas_flush_dirty(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    struct Window *win = app->win_canvas;
    if (!app || !doc || !win) return;
    if (aim_rect_empty(doc->dirty)) return;

    /* Viewport-clipped lazy compositing: composite ONLY dirty tiles visible in the window;
     * off-screen dirty tiles remain flagged in doc->tile_dirty[] until scrolled into view or saved! */
    AimRect vis = calc_visible_doc_rect(app, win, doc, app->editor.zoom_pct,
                                        app->editor.pan_x, app->editor.pan_y);
    if (aim_rect_empty(vis)) return;

    AimRect vis_dirty = aim_rect_intersect(doc->dirty, vis);
    if (aim_rect_empty(vis_dirty)) return;

    int64_t area = (int64_t)vis_dirty.w * (int64_t)vis_dirty.h;
    BOOL need_busy = (area > 32768);
    if (need_busy) amiga_busy_begin(app, win, "Rendering...");

    AimRect dirty = aim_doc_composite_viewport(doc, vis, false);
    if (!aim_rect_empty(dirty)) {
        erase_overlay(app);
        blit_doc_rect(app, dirty);
        draw_selection_overlay(app);
        amiga_canvas_update_overlay(app);
        if (app->win_nav) {
            if (app->nav_dragging || app->panning) amiga_navigator_redraw_viewport(app);
            else                                   amiga_defer_thumbs(app, FALSE, TRUE);
        }
        if (app->win_history) amiga_history_redraw(app);
    }
    if (need_busy) amiga_busy_end(app, win);
}

void amiga_canvas_win_to_doc(const AmigaApp *app, WORD mx, WORD my, int32_t *doc_x, int32_t *doc_y) {
    if (!app || !app->win_canvas) { *doc_x = 0; *doc_y = 0; return; }
    int32_t vox, voy, vw, vh;
    amiga_canvas_viewport_rect(app, app->win_canvas, &vox, &voy, &vw, &vh);
    int32_t vx = (int32_t)mx - vox;
    int32_t vy = (int32_t)my - voy;
    aim_editor_view_to_doc(&app->editor, vx, vy, doc_x, doc_y);
}

void amiga_canvas_doc_to_win(const AmigaApp *app, int32_t doc_x, int32_t doc_y, int32_t *wx, int32_t *wy) {
    if (!app || !app->win_canvas) { *wx = 0; *wy = 0; return; }
    int32_t vox, voy, vw, vh;
    amiga_canvas_viewport_rect(app, app->win_canvas, &vox, &voy, &vw, &vh);
    int32_t vx = 0, vy = 0;
    aim_editor_doc_to_view(&app->editor, doc_x, doc_y, &vx, &vy);
    *wx = vox + vx;
    *wy = voy + vy;
}

static void xor_line_clipped(struct RastPort *rp, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                             int32_t min_x, int32_t min_y, int32_t max_x, int32_t max_y) {
    int32_t dx = x1 - x0; if (dx < 0) dx = -dx;
    int32_t dy = y1 - y0; if (dy < 0) dy = -dy;
    int32_t sx = x0 < x1 ? 1 : -1;
    int32_t sy = y0 < y1 ? 1 : -1;
    int32_t err = dx - dy;
    for (;;) {
        if (x0 >= min_x && y0 >= min_y && x0 <= max_x && y0 <= max_y) {
            WritePixel(rp, (WORD)x0, (WORD)y0);
        }
        if (x0 == x1 && y0 == y1) break;
        int32_t e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

void amiga_canvas_xor_pivot(AmigaApp *app, int32_t doc_x, int32_t doc_y) {
    if (!app || !app->win_canvas) return;
    struct Window *win = app->win_canvas;
    struct RastPort *rp = win->RPort;
    int32_t min_x, min_y, vw, vh;
    amiga_canvas_viewport_rect(app, win, &min_x, &min_y, &vw, &vh);
    int32_t max_x = min_x + vw - 1;
    int32_t max_y = min_y + vh - 1;
    if (max_x < min_x || max_y < min_y) return;

    int32_t cx, cy;
    amiga_canvas_doc_to_win(app, doc_x, doc_y, &cx, &cy);

    SetDrMd(rp, COMPLEMENT);
    SetAPen(rp, 1);
    /* Crisp crosshair arms + diamond reticle */
    xor_line_clipped(rp, cx - 12, cy, cx - 3, cy, min_x, min_y, max_x, max_y);
    xor_line_clipped(rp, cx + 3,  cy, cx + 12, cy, min_x, min_y, max_x, max_y);
    xor_line_clipped(rp, cx, cy - 12, cx, cy - 3, min_x, min_y, max_x, max_y);
    xor_line_clipped(rp, cx, cy + 3,  cx, cy + 12, min_x, min_y, max_x, max_y);
    xor_line_clipped(rp, cx, cy - 5, cx + 5, cy, min_x, min_y, max_x, max_y);
    xor_line_clipped(rp, cx + 5, cy, cx, cy + 5, min_x, min_y, max_x, max_y);
    xor_line_clipped(rp, cx, cy + 5, cx - 5, cy, min_x, min_y, max_x, max_y);
    xor_line_clipped(rp, cx - 5, cy, cx, cy - 5, min_x, min_y, max_x, max_y);
    SetDrMd(rp, JAM1);
}

void amiga_canvas_xor_quad(AmigaApp *app, const AimPoint corners[4], int32_t active_handle) {
    if (!app || !app->win_canvas || !corners) return;
    struct Window *win = app->win_canvas;
    struct RastPort *rp = win->RPort;
    int32_t min_x, min_y, vw, vh;
    amiga_canvas_viewport_rect(app, win, &min_x, &min_y, &vw, &vh);
    int32_t max_x = min_x + vw - 1;
    int32_t max_y = min_y + vh - 1;
    if (max_x < min_x || max_y < min_y) return;

    int32_t wx[4], wy[4];
    for (int i = 0; i < 4; i++) {
        amiga_canvas_doc_to_win(app, corners[i].x, corners[i].y, &wx[i], &wy[i]);
    }

    SetDrMd(rp, COMPLEMENT);
    SetAPen(rp, 1);
    /* Outer quad wireframe + subtle center diagonals */
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        xor_line_clipped(rp, wx[i], wy[i], wx[j], wy[j], min_x, min_y, max_x, max_y);
    }
    /* Corner handle boxes (7x7, double-outline on active handle) */
    for (int i = 0; i < 4; i++) {
        int32_t rad = (i == active_handle) ? 5 : 4;
        int32_t x0 = wx[i] - rad, y0 = wy[i] - rad;
        int32_t x1 = wx[i] + rad, y1 = wy[i] + rad;
        xor_line_clipped(rp, x0, y0, x1, y0, min_x, min_y, max_x, max_y);
        xor_line_clipped(rp, x1, y0, x1, y1, min_x, min_y, max_x, max_y);
        xor_line_clipped(rp, x1, y1, x0, y1, min_x, min_y, max_x, max_y);
        xor_line_clipped(rp, x0, y1, x0, y0, min_x, min_y, max_x, max_y);
    }
    /* Center crosshair */
    int32_t cx = (wx[0] + wx[1] + wx[2] + wx[3]) / 4;
    int32_t cy = (wy[0] + wy[1] + wy[2] + wy[3]) / 4;
    xor_line_clipped(rp, cx - 5, cy, cx + 5, cy, min_x, min_y, max_x, max_y);
    xor_line_clipped(rp, cx, cy - 5, cx, cy + 5, min_x, min_y, max_x, max_y);
    SetDrMd(rp, JAM1);
}
