/*
 * amiga_dialogs.c — Unified Dark Studio Interactive Modal Dialogs for AIM:
 *   - New Document (Width, Height, Background dropdown)
 *   - Gaussian Blur, Brightness/Contrast, Hue/Saturation/Lightness
 *   - Sharpen, Unsharp Mask, Motion Blur, Radial Blur (Spin/Zoom), Twirl, Wave
 *   - Photoshop-style Levels & Histogram with 3 draggable triangle pointers
 *     (Black Point, Gamma/Midtone, White Point) directly under the 256-bin histogram
 */

#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/cybergraphics.h>
#include <dos/dos.h>
#include <cybergraphx/cybergraphics.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase       *GfxBase;
extern struct Library       *GadToolsBase;
extern struct Library       *CyberGfxBase;

/* Static histogram buffer (kept off AmigaOS stack) */
static uint32_t g_dlg_hist[256];

/* ==================== Dark Studio Dialog UI Primitives ==================== */

static void dlg_fill_bg(struct Window *dlg) {
    int32_t iw = dlg->Width - dlg->BorderLeft - dlg->BorderRight;
    int32_t ih = dlg->Height - dlg->BorderTop - dlg->BorderBottom;
    if (iw > 0 && ih > 0) {
        FillPixelArray(dlg->RPort, (UWORD)dlg->BorderLeft, (UWORD)dlg->BorderTop,
                       (UWORD)iw, (UWORD)ih, AIM_UI_BG);
    }
}

static void dlg_label(struct RastPort *rp, int32_t x, int32_t y, const char *txt) {
    if (!txt || !txt[0]) return;
    SetAPen(rp, AIM_UI_TEXT_PEN);
    SetDrMd(rp, JAM1);
    Move(rp, (WORD)x, (WORD)y);
    Text(rp, (STRPTR)txt, (ULONG)strlen(txt));
}

static void dlg_button(struct RastPort *rp, int32_t x, int32_t y, int32_t w, int32_t h,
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
        int32_t tw = (int32_t)len * 8;
        int32_t tx = x + (w - tw) / 2;
        if (tx < x + 4) tx = x + 4;
        SetAPen(rp, active ? AIM_UI_ACCENT_TXT : AIM_UI_TEXT_PEN);
        SetDrMd(rp, JAM1);
        Move(rp, (WORD)tx, (WORD)(y + (h / 2) + 3));
        Text(rp, (STRPTR)label, (ULONG)len);
    }
}

static void dlg_slider(struct RastPort *rp, int32_t x, int32_t y, int32_t w,
                       const char *label, int32_t val, int32_t min_v, int32_t max_v) {
    FillPixelArray(rp, (UWORD)x, (UWORD)(y - 12), (UWORD)w, 28, AIM_UI_BG);
    dlg_label(rp, x, y - 3, label);

    const int32_t trk_h = 13;
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, trk_h, AIM_UI_WELL);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, 1, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, 1, trk_h, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)x, (UWORD)(y + trk_h - 1), (UWORD)w, 1, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)(x + w - 1), (UWORD)y, 1, trk_h, AIM_UI_CTRL_HI);

    int32_t span = max_v - min_v;
    int32_t clamped = val < min_v ? min_v : (val > max_v ? max_v : val);
    int32_t inner = w - 4;
    int32_t fill_w = (span > 0) ? ((clamped - min_v) * inner) / span : 0;

    if (min_v < 0 && max_v > 0) {
        /* Bipolar slider: fill from zero center line to current value */
        int32_t zpos = ((0 - min_v) * inner) / span;
        int32_t a = fill_w < zpos ? fill_w : zpos;
        int32_t b = fill_w > zpos ? fill_w : zpos;
        FillPixelArray(rp, (UWORD)(x + 2 + zpos), (UWORD)(y + 1), 1, trk_h - 2, AIM_UI_CTRL_HI);
        if (b > a) {
            FillPixelArray(rp, (UWORD)(x + 2 + a), (UWORD)(y + 2), (UWORD)(b - a), trk_h - 4, AIM_UI_ACCENT);
        }
    } else if (fill_w > 0) {
        FillPixelArray(rp, (UWORD)(x + 2), (UWORD)(y + 2), (UWORD)fill_w, trk_h - 4, AIM_UI_ACCENT);
    }

    int32_t kx = x + 2 + fill_w - 3;
    if (kx < x + 1) kx = x + 1;
    if (kx > x + w - 7) kx = x + w - 7;
    FillPixelArray(rp, (UWORD)kx,       (UWORD)(y + 1), 6, trk_h - 2, 0xFFE6EAF4UL);
    FillPixelArray(rp, (UWORD)(kx + 5), (UWORD)(y + 1), 1, trk_h - 2, AIM_UI_CTRL_LO);
}

static int32_t dlg_slider_at(int32_t mx, int32_t x, int32_t w, int32_t min_v, int32_t max_v) {
    int32_t rel = mx - (x + 2);
    int32_t inner = w - 4;
    if (inner < 1) inner = 1;
    if (rel < 0) rel = 0;
    if (rel > inner) rel = inner;
    return min_v + (rel * (max_v - min_v) + inner / 2) / inner;
}

static AimPixel *backup_active_layer(AimDocument *doc, size_t *out_bytes) {
    AimLayer *l = aim_doc_active_layer(doc);
    if (!l || l->locked) return NULL;
    size_t nb = (size_t)l->width * (size_t)l->height * sizeof(AimPixel);
    AimPixel *copy = (AimPixel *)malloc(nb);
    if (!copy) return NULL;
    memcpy(copy, l->pixels, nb);
    if (out_bytes) *out_bytes = nb;
    return copy;
}

static void restore_active_layer(AimDocument *doc, const AimPixel *backup, size_t nb) {
    AimLayer *l = aim_doc_active_layer(doc);
    if (!l || !backup) return;
    memcpy(l->pixels, backup, nb);
    aim_doc_mark_dirty(doc, aim_rect_make(l->offset_x, l->offset_y, l->width, l->height));
}

/* Fast downscaled (2x/3x -> 4x-9x fewer pixels) draft live preview for large canvases */
typedef struct FilterDraftPreview {
    BOOL active;
    int32_t scale;
    int32_t dw, dh;
    AimDocument *draft_doc;
    AimPixel *draft_backup;
} FilterDraftPreview;

static void draft_preview_init(FilterDraftPreview *dp, const AimDocument *doc, const AimPixel *backup) {
    memset(dp, 0, sizeof(*dp));
    if (!doc || !backup) return;
    const AimLayer *l = aim_doc_active_layer((AimDocument *)doc);
    if (!l) return;
    int32_t pixels = l->width * l->height;
    if (pixels <= 65536) return; /* Small layer: full-res is already fast */

    int32_t scale = (pixels > 300000) ? 3 : 2;
    int32_t dw = (l->width  + scale - 1) / scale;
    int32_t dh = (l->height + scale - 1) / scale;
    if (dw < 16 || dh < 16) return;

    dp->draft_doc = aim_doc_create(dw, dh, false);
    dp->draft_backup = (AimPixel *)malloc((size_t)dw * (size_t)dh * sizeof(AimPixel));
    if (!dp->draft_doc || !dp->draft_backup) {
        aim_doc_destroy(dp->draft_doc);
        free(dp->draft_backup);
        memset(dp, 0, sizeof(*dp));
        return;
    }

    for (int32_t y = 0; y < dh; y++) {
        int32_t sy = y * scale;
        if (sy >= l->height) sy = l->height - 1;
        const AimPixel *srow = backup + (size_t)sy * (size_t)l->width;
        AimPixel *drow = dp->draft_backup + (size_t)y * (size_t)dw;
        for (int32_t x = 0; x < dw; x++) {
            int32_t sx = x * scale;
            if (sx >= l->width) sx = l->width - 1;
            drow[x] = srow[sx];
        }
    }

    if (doc->has_selection && doc->sel_mask && dp->draft_doc->sel_mask) {
        bool any = false;
        int32_t min_x = dw, min_y = dh, max_x = -1, max_y = -1;
        for (int32_t y = 0; y < dh; y++) {
            int32_t dy = l->offset_y + y * scale;
            uint8_t *drow = dp->draft_doc->sel_mask + (size_t)y * (size_t)dw;
            for (int32_t x = 0; x < dw; x++) {
                int32_t dx = l->offset_x + x * scale;
                uint8_t sa = aim_doc_sel_alpha_at(doc, dx, dy);
                drow[x] = sa;
                if (sa > 0) {
                    any = true;
                    if (x < min_x) min_x = x;
                    if (x > max_x) max_x = x;
                    if (y < min_y) min_y = y;
                    if (y > max_y) max_y = y;
                }
            }
        }
        if (any) {
            dp->draft_doc->has_selection = true;
            dp->draft_doc->selection = aim_rect_make(min_x, min_y, max_x - min_x + 1, max_y - min_y + 1);
        }
    }

    dp->scale  = scale;
    dp->dw     = dw;
    dp->dh     = dh;
    dp->active = TRUE;
}

static void draft_preview_free(FilterDraftPreview *dp) {
    if (!dp) return;
    aim_doc_destroy(dp->draft_doc);
    free(dp->draft_backup);
    memset(dp, 0, sizeof(*dp));
}

static void draft_preview_upscale_to_layer(const FilterDraftPreview *dp, AimDocument *doc,
                                           const AimPixel *backup) {
    AimLayer *l = aim_doc_active_layer(doc);
    if (!l || !dp || !dp->active || !dp->draft_doc) return;
    const uint32_t *src = (const uint32_t *)dp->draft_doc->layers[0]->pixels;
    uint32_t *dst = (uint32_t *)l->pixels;
    const uint32_t *bak = (const uint32_t *)backup;
    int32_t lw = l->width, lh = l->height;
    int32_t dw = dp->dw, dh = dp->dh, sc = dp->scale;

    if (!doc->has_selection) {
        for (int32_t dy = 0; dy < dh; dy++) {
            const uint32_t *srow = src + (size_t)dy * (size_t)dw;
            int32_t y0 = dy * sc;
            int32_t y1 = y0 + sc;
            if (y1 > lh) y1 = lh;
            uint32_t *first_row = dst + (size_t)y0 * (size_t)lw;
            int32_t x = 0;
            for (int32_t dx = 0; dx < dw && x < lw; dx++) {
                uint32_t p = srow[dx];
                first_row[x++] = p;
                if (x < lw) first_row[x++] = p;
                if (sc == 3 && x < lw) first_row[x++] = p;
            }
            for (int32_t y = y0 + 1; y < y1; y++) {
                memcpy(dst + (size_t)y * (size_t)lw, first_row, (size_t)lw * sizeof(uint32_t));
            }
        }
    } else {
        for (int32_t y = 0; y < lh; y++) {
            int32_t sy = y / sc; if (sy >= dh) sy = dh - 1;
            const uint32_t *srow = src + (size_t)sy * (size_t)dw;
            const uint32_t *brow = bak + (size_t)y * (size_t)lw;
            uint32_t *drow = dst + (size_t)y * (size_t)lw;
            int32_t doc_y = l->offset_y + y;
            for (int32_t x = 0; x < lw; x++) {
                if (aim_doc_sel_alpha_at(doc, l->offset_x + x, doc_y) > 0) {
                    int32_t sx = x / sc; if (sx >= dw) sx = dw - 1;
                    drow[x] = srow[sx];
                } else {
                    drow[x] = brow[x];
                }
            }
        }
    }
    aim_doc_mark_dirty(doc, aim_rect_make(l->offset_x, l->offset_y, l->width, l->height));
}

/* ==================== New Document Dialog (Unified Dark) ==================== */

static void draw_new_doc_dlg(struct Window *dlg, struct Gadget *glist,
                             int32_t lx, int32_t top_off, int32_t bg_choice) {
    static const char *bg_names[3] = { "White", "Transparent", "Black" };
    dlg_fill_bg(dlg);
    dlg_label(dlg->RPort, lx,       top_off + 9,  "Width (px)");
    dlg_label(dlg->RPort, lx + 120, top_off + 9,  "Height (px)");
    dlg_label(dlg->RPort, lx,       top_off + 45, "Background");
    amiga_dropdown_draw(dlg, lx, top_off + 48, 220, 20, bg_names[bg_choice]);
    dlg_button(dlg->RPort, lx,       top_off + 80, 104, 22, "Create", TRUE);
    dlg_button(dlg->RPort, lx + 116, top_off + 80, 104, 22, "Cancel", FALSE);
    if (glist) {
        RefreshGList(glist, dlg, NULL, -1);
        GT_RefreshWindow(dlg, NULL);
    }
}

void amiga_dialog_new_doc(AmigaApp *app) {
    struct Gadget *glist = NULL;
    struct Gadget *gad = CreateContext(&glist);
    if (!gad) return;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;

    struct NewGadget ng;
    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;
    ng.ng_LeftEdge   = lx;
    ng.ng_TopEdge    = top_off + 12;
    ng.ng_Width      = 100;
    ng.ng_Height     = 18;
    ng.ng_GadgetText = NULL;
    ng.ng_GadgetID   = 1;
    struct Gadget *g_w = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, 640, GTIN_MaxChars, 4, TAG_DONE);
    gad = g_w;

    ng.ng_LeftEdge   = lx + 120;
    ng.ng_GadgetID   = 2;
    struct Gadget *g_h = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, 480, GTIN_MaxChars, 4, TAG_DONE);
    gad = g_h;

    if (!gad) { FreeGadgets(glist); return; }

    int32_t ww = 250, wh = top_off + 116;
    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         (app->screen->Width - ww) / 2,
        WA_Top,          (app->screen->Height - wh) / 2,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"New Document",
        WA_Gadgets,      (ULONG)glist,
        WA_Flags,        WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_MOUSEBUTTONS | IDCMP_REFRESHWINDOW,
        TAG_DONE);
    if (!dlg) { FreeGadgets(glist); return; }

    int32_t bg_choice = 0;
    draw_new_doc_dlg(dlg, glist, lx, top_off, bg_choice);

    BOOL ok = FALSE, done = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(dlg); GT_EndRefresh(dlg, TRUE);
                draw_new_doc_dlg(dlg, glist, lx, top_off, bg_choice);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                if (mx >= lx && mx < lx + 220 && my >= top_off + 48 && my < top_off + 68) {
                    static const char *bg_opts[3] = { "White", "Transparent", "Black" };
                    int32_t sel = amiga_dropdown_popup(app, dlg, lx, top_off + 68, 220, bg_opts, 3, bg_choice);
                    if (sel >= 0) {
                        bg_choice = sel;
                        draw_new_doc_dlg(dlg, glist, lx, top_off, bg_choice);
                    }
                } else if (my >= top_off + 80 && my < top_off + 102) {
                    if (mx >= lx && mx < lx + 104) { ok = TRUE; done = TRUE; }
                    else if (mx >= lx + 116 && mx < lx + 220) { done = TRUE; }
                }
            }
        }
    }

    int32_t nw = (int32_t)((struct StringInfo *)g_w->SpecialInfo)->LongInt;
    int32_t nh = (int32_t)((struct StringInfo *)g_h->SpecialInfo)->LongInt;
    CloseWindow(dlg);
    FreeGadgets(glist);

    if (ok) {
        if (!amiga_confirm_close_doc(app, app->active_doc_slot)) return;
        if (nw < 16) nw = 16;
        if (nw > 2048) nw = 2048;
        if (nh < 16) nh = 16;
        if (nh > 2048) nh = 2048;
        AimDocument *nd = aim_doc_create(nw, nh, bg_choice == 0);
        if (nd) {
            if (bg_choice == 2) aim_layer_fill(nd->layers[0], aim_rgba(0, 0, 0, 255));
            aim_editor_set_doc(&app->editor, nd);
            if (app->active_doc_slot >= 0) app->docs[app->active_doc_slot].doc = nd;
            amiga_panels_sync_layers(app);
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_redraw_all(app);
        }
    }
}

/* ==================== Unified Dark Parametric Filter Dialogs ==================== */

typedef enum FilterDlgKind {
    FDLG_BLUR = 0,
    FDLG_BC,
    FDLG_HSL,
    FDLG_SHARPEN,
    FDLG_UNSHARP,
    FDLG_MOTION_BLUR,
    FDLG_RADIAL_BLUR,
    FDLG_TWIRL,
    FDLG_WAVE,
    FDLG_PINCH,
    FDLG_RIPPLE,
    FDLG_SHEAR,
    FDLG_PIXELATE,
    FDLG_LENS_FLARE,
    FDLG_NOISE,
    FDLG_BEVEL,
    FDLG_THRESHOLD,
    FDLG_POSTERIZE,
    FDLG_LENS_BLUR,
    FDLG_SELECTIVE_BLUR,
    FDLG_MEDIAN,
    FDLG_VIGNETTE,
    FDLG_CHROMATIC,
    FDLG_HALFTONE,
    FDLG_OIL_PAINT,
    FDLG_TILE_OFFSET,
    FDLG_CLOUDS
} FilterDlgKind;

static BOOL filter_has_pivot(FilterDlgKind kind) {
    return kind == FDLG_RADIAL_BLUR || kind == FDLG_TWIRL || kind == FDLG_PINCH ||
           kind == FDLG_RIPPLE || kind == FDLG_SHEAR || kind == FDLG_LENS_FLARE ||
           kind == FDLG_VIGNETTE || kind == FDLG_CHROMATIC;
}

static void format_filter_slider_label(FilterDlgKind kind, int idx, int32_t val,
                                       char *buf, size_t sz) {
    switch (kind) {
    case FDLG_BLUR:
        snprintf(buf, sz, "Gaussian Radius: %ld.%ld px", (long)(val / 2), (long)((val & 1) ? 5 : 0));
        break;
    case FDLG_BC:
        if (idx == 0) snprintf(buf, sz, "Brightness: %+ld", (long)val);
        else          snprintf(buf, sz, "Contrast: %+ld", (long)val);
        break;
    case FDLG_HSL:
        if (idx == 0)      snprintf(buf, sz, "Hue Shift: %+ld deg", (long)val);
        else if (idx == 1) snprintf(buf, sz, "Saturation: %+ld%%", (long)val);
        else               snprintf(buf, sz, "Lightness: %+ld%%", (long)val);
        break;
    case FDLG_SHARPEN:
        snprintf(buf, sz, "Sharpen Strength: %ld%%", (long)val);
        break;
    case FDLG_UNSHARP:
        if (idx == 0)      snprintf(buf, sz, "Radius: %ld.%ld px", (long)(val / 2), (long)((val & 1) ? 5 : 0));
        else if (idx == 1) snprintf(buf, sz, "Amount: %ld%%", (long)val);
        else               snprintf(buf, sz, "Threshold: %ld", (long)val);
        break;
    case FDLG_MOTION_BLUR:
        if (idx == 0) snprintf(buf, sz, "Distance: %ld px", (long)val);
        else          snprintf(buf, sz, "Angle: %+ld deg", (long)val);
        break;
    case FDLG_RADIAL_BLUR:
        snprintf(buf, sz, "Strength: %ld%%", (long)val);
        break;
    case FDLG_TWIRL:
        snprintf(buf, sz, "Twirl Angle: %+ld deg", (long)val);
        break;
    case FDLG_WAVE:
        if (idx == 0) snprintf(buf, sz, "Amplitude: %ld px", (long)val);
        else          snprintf(buf, sz, "Wavelength: %ld px", (long)val);
        break;
    case FDLG_PINCH:
        snprintf(buf, sz, "Pinch / Spherize: %+ld%%", (long)val);
        break;
    case FDLG_RIPPLE:
        if (idx == 0) snprintf(buf, sz, "Amplitude: %ld px", (long)val);
        else          snprintf(buf, sz, "Wavelength: %ld px", (long)val);
        break;
    case FDLG_SHEAR:
        if (idx == 0) snprintf(buf, sz, "Shear X: %+ld%%", (long)val);
        else          snprintf(buf, sz, "Shear Y: %+ld%%", (long)val);
        break;
    case FDLG_PIXELATE:
        snprintf(buf, sz, "Tile Size: %ld px", (long)val);
        break;
    case FDLG_LENS_FLARE:
        if (idx == 0) snprintf(buf, sz, "Flare Radius: %ld%%", (long)val);
        else          snprintf(buf, sz, "Intensity: %ld%%", (long)val);
        break;
    case FDLG_NOISE:
        snprintf(buf, sz, "Noise Strength: %ld", (long)val);
        break;
    case FDLG_BEVEL:
        if (idx == 0)      snprintf(buf, sz, "Bevel Width: %ld px", (long)val);
        else if (idx == 1) snprintf(buf, sz, "Bevel Depth: %ld%%", (long)val);
        else               snprintf(buf, sz, "Light Angle: %ld deg", (long)val);
        break;
    case FDLG_THRESHOLD:
        snprintf(buf, sz, "Threshold Level: %ld", (long)val);
        break;
    case FDLG_POSTERIZE:
        snprintf(buf, sz, "Posterize Levels: %ld", (long)val);
        break;
    case FDLG_LENS_BLUR:
        if (idx == 0)      snprintf(buf, sz, "Bokeh Radius: %ld px", (long)val);
        else if (idx == 1) snprintf(buf, sz, "Specular Bloom: %ld%%", (long)val);
        else               snprintf(buf, sz, "Threshold: %ld", (long)val);
        break;
    case FDLG_SELECTIVE_BLUR:
        if (idx == 0) snprintf(buf, sz, "Blur Radius: %ld px", (long)val);
        else          snprintf(buf, sz, "Edge Threshold: %ld", (long)val);
        break;
    case FDLG_MEDIAN:
        if (idx == 0) snprintf(buf, sz, "Radius: %ld px", (long)val);
        else          snprintf(buf, sz, "Smart Threshold: %ld", (long)val);
        break;
    case FDLG_VIGNETTE:
        if (idx == 0) snprintf(buf, sz, "Strength: %+ld%%", (long)val);
        else          snprintf(buf, sz, "Softness: %ld%%", (long)val);
        break;
    case FDLG_CHROMATIC:
        snprintf(buf, sz, "Dispersion: %+ld px", (long)val);
        break;
    case FDLG_HALFTONE:
        if (idx == 0) snprintf(buf, sz, "Cell Size: %ld px", (long)val);
        else          snprintf(buf, sz, "Screen Angle: %ld deg", (long)val);
        break;
    case FDLG_OIL_PAINT:
        if (idx == 0) snprintf(buf, sz, "Brush Radius: %ld px", (long)val);
        else          snprintf(buf, sz, "Color Levels: %ld%s", (long)val, val < 2 ? " (Off)" : "");
        break;
    case FDLG_TILE_OFFSET:
        if (idx == 0) snprintf(buf, sz, "Offset X: %+ld px", (long)val);
        else          snprintf(buf, sz, "Offset Y: %+ld px", (long)val);
        break;
    case FDLG_CLOUDS:
        if (idx == 0)      snprintf(buf, sz, "Noise Scale: %ld px", (long)val);
        else if (idx == 1) snprintf(buf, sz, "Octaves: %ld", (long)val);
        else               snprintf(buf, sz, "Random Seed: %ld", (long)val);
        break;
    }
}

static void apply_filter_kind(AmigaApp *app, AimDocument *doc, FilterDlgKind kind,
                              const int32_t vals[3], int32_t mode_flag,
                              int32_t pivot_x, int32_t pivot_y) {
    switch (kind) {
    case FDLG_BLUR:           aim_filter_gaussian_blur(doc, vals[0] * 128); break;
    case FDLG_BC:             aim_filter_brightness_contrast(doc, vals[0], vals[1]); break;
    case FDLG_HSL:            aim_filter_hsl(doc, vals[0], vals[1], vals[2]); break;
    case FDLG_SHARPEN:        aim_filter_sharpen(doc, vals[0]); break;
    case FDLG_UNSHARP:        aim_filter_unsharp_mask(doc, vals[0] * 128, vals[1], (uint8_t)vals[2]); break;
    case FDLG_MOTION_BLUR:    aim_filter_motion_blur(doc, vals[0], vals[1]); break;
    case FDLG_RADIAL_BLUR:    aim_filter_radial_blur_at(doc, vals[0], mode_flag != 0, pivot_x, pivot_y); break;
    case FDLG_TWIRL:          aim_filter_twirl_at(doc, vals[0], pivot_x, pivot_y); break;
    case FDLG_WAVE:           aim_filter_wave(doc, vals[0], vals[1]); break;
    case FDLG_PINCH:          aim_filter_pinch_at(doc, vals[0], pivot_x, pivot_y); break;
    case FDLG_RIPPLE:         aim_filter_ripple_at(doc, vals[0], vals[1], pivot_x, pivot_y); break;
    case FDLG_SHEAR:          aim_filter_shear_at(doc, vals[0], vals[1], pivot_x, pivot_y); break;
    case FDLG_PIXELATE:       aim_filter_pixelate(doc, vals[0]); break;
    case FDLG_LENS_FLARE:     aim_filter_lens_flare_at(doc, pivot_x, pivot_y, vals[0], vals[1]); break;
    case FDLG_NOISE:          aim_filter_add_noise(doc, vals[0], (mode_flag & 1) != 0, (mode_flag & 2) != 0); break;
    case FDLG_BEVEL:          aim_filter_bevel_chamfer(doc, vals[0], vals[1], vals[2], mode_flag); break;
    case FDLG_THRESHOLD:      aim_filter_threshold(doc, (uint8_t)vals[0]); break;
    case FDLG_POSTERIZE:      aim_filter_posterize(doc, vals[0]); break;
    case FDLG_LENS_BLUR:      aim_filter_lens_blur(doc, vals[0], vals[1], (uint8_t)vals[2]); break;
    case FDLG_SELECTIVE_BLUR: aim_filter_selective_blur(doc, vals[0], (uint8_t)vals[1]); break;
    case FDLG_MEDIAN:         aim_filter_median_denoise(doc, vals[0], (uint8_t)vals[1]); break;
    case FDLG_VIGNETTE:       aim_filter_vignette_at(doc, vals[0], vals[1], pivot_x, pivot_y); break;
    case FDLG_CHROMATIC:      aim_filter_chromatic_aberration_at(doc, vals[0], pivot_x, pivot_y); break;
    case FDLG_HALFTONE:       aim_filter_halftone(doc, vals[0], vals[1], mode_flag); break;
    case FDLG_OIL_PAINT:      aim_filter_oil_paint(doc, vals[0], vals[1]); break;
    case FDLG_TILE_OFFSET:    aim_filter_tile_offset(doc, vals[0], vals[1], mode_flag == 0); break;
    case FDLG_CLOUDS:         aim_filter_clouds(doc, vals[0], vals[1], vals[2],
                                                app->editor.fg_color, app->editor.bg_color, mode_flag); break;
    }
}

static void record_filter_kind(AmigaApp *app, FilterDlgKind kind,
                               const int32_t vals[3], int32_t mode_flag,
                               int32_t pivot_x, int32_t pivot_y) {
    if (!app || !app->macro_rec.active) return;
    AimMacroRecorder *r = &app->macro_rec;
    switch (kind) {
    case FDLG_BLUR:
        aim_macro_recordf(r, "BLUR %ld.%d", (long)(vals[0] / 2), (vals[0] & 1) ? 5 : 0);
        break;
    case FDLG_BC:
        aim_macro_recordf(r, "BC %ld %ld", (long)vals[0], (long)vals[1]);
        break;
    case FDLG_HSL:
        aim_macro_recordf(r, "HSL %ld %ld %ld", (long)vals[0], (long)vals[1], (long)vals[2]);
        break;
    case FDLG_SHARPEN:
        aim_macro_recordf(r, "SHARPEN %ld", (long)vals[0]);
        break;
    case FDLG_UNSHARP:
        aim_macro_recordf(r, "UNSHARPMASK %ld.%d %ld %ld",
                          (long)(vals[0] / 2), (vals[0] & 1) ? 5 : 0, (long)vals[1], (long)vals[2]);
        break;
    case FDLG_MOTION_BLUR:
        aim_macro_recordf(r, "MOTIONBLUR %ld %ld", (long)vals[0], (long)vals[1]);
        break;
    case FDLG_RADIAL_BLUR:
        aim_macro_recordf(r, "RADIALBLUR %ld %s %ld %ld",
                          (long)vals[0], mode_flag ? "ZOOM" : "SPIN", (long)pivot_x, (long)pivot_y);
        break;
    case FDLG_TWIRL:
        aim_macro_recordf(r, "TWIRL %ld %ld %ld", (long)vals[0], (long)pivot_x, (long)pivot_y);
        break;
    case FDLG_WAVE:
        aim_macro_recordf(r, "WAVE %ld %ld", (long)vals[0], (long)vals[1]);
        break;
    case FDLG_PINCH:
        aim_macro_recordf(r, "PINCH %ld %ld %ld", (long)vals[0], (long)pivot_x, (long)pivot_y);
        break;
    case FDLG_RIPPLE:
        aim_macro_recordf(r, "RIPPLE %ld %ld %ld %ld",
                          (long)vals[0], (long)vals[1], (long)pivot_x, (long)pivot_y);
        break;
    case FDLG_SHEAR:
        aim_macro_recordf(r, "SHEAR %ld %ld %ld %ld",
                          (long)vals[0], (long)vals[1], (long)pivot_x, (long)pivot_y);
        break;
    case FDLG_PIXELATE:
        aim_macro_recordf(r, "PIXELATE %ld", (long)vals[0]);
        break;
    case FDLG_LENS_FLARE:
        aim_macro_recordf(r, "LENSFLARE %ld %ld %ld %ld",
                          (long)pivot_x, (long)pivot_y, (long)vals[0], (long)vals[1]);
        break;
    case FDLG_NOISE:
        aim_macro_recordf(r, "NOISE %ld%s%s", (long)vals[0],
                          (mode_flag & 1) ? " MONO" : "",
                          (mode_flag & 2) ? " GAUSS" : "");
        break;
    case FDLG_BEVEL: {
        static const char *bstyle[3] = { "INNER", "OUTER", "EMBOSS" };
        int si = (mode_flag >= 0 && mode_flag <= 2) ? mode_flag : 0;
        aim_macro_recordf(r, "BEVEL %ld %ld %ld %s",
                          (long)vals[0], (long)vals[1], (long)vals[2], bstyle[si]);
        break;
    }
    case FDLG_THRESHOLD:
        aim_macro_recordf(r, "THRESHOLD %ld", (long)vals[0]);
        break;
    case FDLG_POSTERIZE:
        aim_macro_recordf(r, "POSTERIZE %ld", (long)vals[0]);
        break;
    case FDLG_LENS_BLUR:
        aim_macro_recordf(r, "LENSBLUR %ld %ld %ld", (long)vals[0], (long)vals[1], (long)vals[2]);
        break;
    case FDLG_SELECTIVE_BLUR:
        aim_macro_recordf(r, "SELECTIVEBLUR %ld %ld", (long)vals[0], (long)vals[1]);
        break;
    case FDLG_MEDIAN:
        aim_macro_recordf(r, "MEDIAN %ld %ld", (long)vals[0], (long)vals[1]);
        break;
    case FDLG_VIGNETTE:
        aim_macro_recordf(r, "VIGNETTE %ld %ld %ld %ld",
                          (long)vals[0], (long)vals[1], (long)pivot_x, (long)pivot_y);
        break;
    case FDLG_CHROMATIC:
        aim_macro_recordf(r, "CHROMATIC %ld %ld %ld", (long)vals[0], (long)pivot_x, (long)pivot_y);
        break;
    case FDLG_HALFTONE: {
        static const char *hmode[3] = { "BW", "COLOR", "BAYER" };
        int hi = (mode_flag >= 0 && mode_flag <= 2) ? mode_flag : 0;
        aim_macro_recordf(r, "HALFTONE %ld %ld %s", (long)vals[0], (long)vals[1], hmode[hi]);
        break;
    }
    case FDLG_OIL_PAINT:
        aim_macro_recordf(r, "OILPAINT %ld %ld", (long)vals[0], (long)vals[1]);
        break;
    case FDLG_TILE_OFFSET:
        aim_macro_recordf(r, "TILEOFFSET %ld %ld %s",
                          (long)vals[0], (long)vals[1], mode_flag == 0 ? "WRAP" : "CLEAR");
        break;
    case FDLG_CLOUDS: {
        static const char *cmode[3] = { "CLOUDS", "PLASMA", "MARBLE" };
        int ci = (mode_flag >= 0 && mode_flag <= 2) ? mode_flag : 0;
        aim_macro_sync_fg(r, app->editor.fg_color);
        aim_macro_sync_bg(r, app->editor.bg_color);
        aim_macro_recordf(r, "CLOUDS %ld %ld %ld %s",
                          (long)vals[0], (long)vals[1], (long)vals[2], cmode[ci]);
        break;
    }
    }
}

static BOOL filter_has_mode_row(FilterDlgKind kind) {
    return kind == FDLG_RADIAL_BLUR || kind == FDLG_NOISE || kind == FDLG_BEVEL ||
           kind == FDLG_HALFTONE || kind == FDLG_TILE_OFFSET || kind == FDLG_CLOUDS;
}

static void dlg_checkbox(struct RastPort *rp, int32_t x, int32_t y,
                         const char *label, BOOL checked);

static void draw_filter_dialog(struct Window *dlg, FilterDlgKind kind,
                               int32_t lx, int32_t sy, int32_t nsliders,
                               const int32_t smin[3], const int32_t smax[3],
                               const int32_t vals[3], int32_t mode_y, int32_t mode_flag,
                               BOOL has_pivot, int32_t pvt_y, int32_t pivot_x, int32_t pivot_y,
                               int32_t live_y, BOOL live_drag, int32_t by) {
    dlg_fill_bg(dlg);

    if (kind == FDLG_RADIAL_BLUR) {
        dlg_label(dlg->RPort, lx, mode_y - 4, "Blur Mode");
        dlg_button(dlg->RPort, lx,       mode_y, 114, 20, "Spin", mode_flag == 0);
        dlg_button(dlg->RPort, lx + 126, mode_y, 114, 20, "Zoom", mode_flag != 0);
    } else if (kind == FDLG_NOISE) {
        dlg_label(dlg->RPort, lx, mode_y - 4, "Noise Type");
        dlg_button(dlg->RPort, lx,       mode_y, 56, 20, "Color", (mode_flag & 1) == 0);
        dlg_button(dlg->RPort, lx + 60,  mode_y, 56, 20, "Mono",  (mode_flag & 1) != 0);
        dlg_button(dlg->RPort, lx + 124, mode_y, 56, 20, "Unif",  (mode_flag & 2) == 0);
        dlg_button(dlg->RPort, lx + 184, mode_y, 56, 20, "Gauss", (mode_flag & 2) != 0);
    } else if (kind == FDLG_BEVEL) {
        dlg_label(dlg->RPort, lx, mode_y - 4, "Bevel Style");
        dlg_button(dlg->RPort, lx,       mode_y, 76, 20, "Inner",  mode_flag == 0);
        dlg_button(dlg->RPort, lx + 82,  mode_y, 76, 20, "Outer",  mode_flag == 1);
        dlg_button(dlg->RPort, lx + 164, mode_y, 76, 20, "Emboss", mode_flag == 2);
    } else if (kind == FDLG_HALFTONE) {
        dlg_label(dlg->RPort, lx, mode_y - 4, "Pattern Mode");
        dlg_button(dlg->RPort, lx,       mode_y, 76, 20, "B&W Dot", mode_flag == 0);
        dlg_button(dlg->RPort, lx + 82,  mode_y, 76, 20, "Col Dot", mode_flag == 1);
        dlg_button(dlg->RPort, lx + 164, mode_y, 76, 20, "Bayer",   mode_flag == 2);
    } else if (kind == FDLG_TILE_OFFSET) {
        dlg_label(dlg->RPort, lx, mode_y - 4, "Edge Mode / Quick Shift");
        dlg_button(dlg->RPort, lx,       mode_y, 76, 20, "Wrap",  mode_flag == 0);
        dlg_button(dlg->RPort, lx + 82,  mode_y, 76, 20, "Clear", mode_flag != 0);
        dlg_button(dlg->RPort, lx + 164, mode_y, 76, 20, "+50%",  FALSE);
    } else if (kind == FDLG_CLOUDS) {
        dlg_label(dlg->RPort, lx, mode_y - 4, "Generator Mode");
        dlg_button(dlg->RPort, lx,       mode_y, 76, 20, "FG/BG",  mode_flag == 0);
        dlg_button(dlg->RPort, lx + 82,  mode_y, 76, 20, "Plasma", mode_flag == 1);
        dlg_button(dlg->RPort, lx + 164, mode_y, 76, 20, "Marble", mode_flag == 2);
    }

    char lbl[48];
    for (int i = 0; i < nsliders; i++) {
        format_filter_slider_label(kind, i, vals[i], lbl, sizeof(lbl));
        dlg_slider(dlg->RPort, lx, sy + i * 36, 240, lbl, vals[i], smin[i], smax[i]);
    }

    if (has_pivot) {
        char plbl[40];
        snprintf(plbl, sizeof(plbl), "Pivot:%ld,%ld (Img)", (long)pivot_x, (long)pivot_y);
        dlg_label(dlg->RPort, lx, pvt_y + 13, plbl);
        dlg_button(dlg->RPort, lx + 158, pvt_y, 82, 20, "Reset Pvt", FALSE);
    }

    dlg_checkbox(dlg->RPort, lx, live_y, "Live Drag Preview", live_drag);

    dlg_button(dlg->RPort, lx,       by, 114, 22, "Apply",  TRUE);
    dlg_button(dlg->RPort, lx + 126, by, 114, 22, "Cancel", FALSE);
}

static void run_slider_filter_dialog(AmigaApp *app, FilterDlgKind kind) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    AimLayer *act_l = aim_doc_active_layer(doc);
    if (!act_l || act_l->locked) return;
    size_t nb = 0;
    AimPixel *backup = backup_active_layer(doc, &nb);
    if (!backup) return;

    const char *title = "Filter";
    int32_t nsliders = 1;
    int32_t smin[3] = { 0, 0, 0 }, smax[3] = { 100, 100, 100 };
    int32_t vals[3] = { 0, 0, 0 };
    int32_t mode_flag = 0;
    BOOL fast_live = FALSE;

    switch (kind) {
    case FDLG_BLUR:
        title = "Gaussian Blur";
        nsliders = 1;
        smin[0] = 1; smax[0] = 20; vals[0] = 4; /* 2.0 px */
        break;
    case FDLG_BC:
        title = "Brightness / Contrast";
        nsliders = 2; fast_live = TRUE;
        smin[0] = -100; smax[0] = 100; vals[0] = 0;
        smin[1] = -100; smax[1] = 100; vals[1] = 0;
        break;
    case FDLG_HSL:
        title = "Hue / Saturation / Lightness";
        nsliders = 3; fast_live = TRUE;
        smin[0] = -180; smax[0] = 180; vals[0] = 0;
        smin[1] = -100; smax[1] = 100; vals[1] = 0;
        smin[2] = -100; smax[2] = 100; vals[2] = 0;
        break;
    case FDLG_SHARPEN:
        title = "Sharpen";
        nsliders = 1;
        smin[0] = 10; smax[0] = 200; vals[0] = 60;
        break;
    case FDLG_UNSHARP:
        title = "Unsharp Mask";
        nsliders = 3;
        smin[0] = 1;  smax[0] = 12;  vals[0] = 3;
        smin[1] = 20; smax[1] = 300; vals[1] = 140;
        smin[2] = 0;  smax[2] = 64;  vals[2] = 4;
        break;
    case FDLG_MOTION_BLUR:
        title = "Motion Blur";
        nsliders = 2;
        smin[0] = 1;    smax[0] = 40;  vals[0] = 11;
        smin[1] = -180; smax[1] = 180; vals[1] = 25;
        break;
    case FDLG_RADIAL_BLUR:
        title = "Radial Blur";
        nsliders = 1;
        smin[0] = 1; smax[0] = 100; vals[0] = 24;
        break;
    case FDLG_TWIRL:
        title = "Twirl Distortion";
        nsliders = 1;
        smin[0] = -360; smax[0] = 360; vals[0] = 90;
        break;
    case FDLG_WAVE:
        title = "Wave Ripple";
        nsliders = 2;
        smin[0] = 1; smax[0] = 32;  vals[0] = 8;
        smin[1] = 8; smax[1] = 128; vals[1] = 44;
        break;
    case FDLG_PINCH:
        title = "Pinch / Spherize";
        nsliders = 1;
        smin[0] = -100; smax[0] = 100; vals[0] = 55;
        break;
    case FDLG_RIPPLE:
        title = "Concentric Ripple";
        nsliders = 2;
        smin[0] = 1; smax[0] = 32;  vals[0] = 6;
        smin[1] = 8; smax[1] = 128; vals[1] = 32;
        break;
    case FDLG_SHEAR:
        title = "Shear Distortion";
        nsliders = 2;
        smin[0] = -100; smax[0] = 100; vals[0] = 25;
        smin[1] = -100; smax[1] = 100; vals[1] = 0;
        break;
    case FDLG_PIXELATE:
        title = "Pixelate / Mosaic";
        nsliders = 1; fast_live = TRUE;
        smin[0] = 2; smax[0] = 64; vals[0] = 8;
        break;
    case FDLG_LENS_FLARE:
        title = "Lens Flare";
        nsliders = 2;
        smin[0] = 10; smax[0] = 150; vals[0] = 55;
        smin[1] = 10; smax[1] = 200; vals[1] = 120;
        break;
    case FDLG_NOISE:
        title = "Add Noise";
        nsliders = 1; fast_live = TRUE;
        smin[0] = 1; smax[0] = 128; vals[0] = 28;
        break;
    case FDLG_BEVEL:
        title = "Bevel & Chamfer";
        nsliders = 3;
        smin[0] = 1;  smax[0] = 24;  vals[0] = 6;
        smin[1] = 10; smax[1] = 200; vals[1] = 110;
        smin[2] = 0;  smax[2] = 360; vals[2] = 135;
        break;
    case FDLG_THRESHOLD:
        title = "Threshold";
        nsliders = 1; fast_live = TRUE;
        smin[0] = 0; smax[0] = 255; vals[0] = 128;
        break;
    case FDLG_POSTERIZE:
        title = "Posterize";
        nsliders = 1; fast_live = TRUE;
        smin[0] = 2; smax[0] = 32; vals[0] = 6;
        break;
    case FDLG_LENS_BLUR:
        title = "Lens Blur (Bokeh)";
        nsliders = 3;
        smin[0] = 1;  smax[0] = 12;  vals[0] = 4;
        smin[1] = 0;  smax[1] = 200; vals[1] = 80;
        smin[2] = 64; smax[2] = 250; vals[2] = 185;
        break;
    case FDLG_SELECTIVE_BLUR:
        title = "Selective Gaussian";
        nsliders = 2;
        smin[0] = 1; smax[0] = 8;   vals[0] = 3;
        smin[1] = 4; smax[1] = 120; vals[1] = 28;
        break;
    case FDLG_MEDIAN:
        title = "Median / Denoise";
        nsliders = 2;
        smin[0] = 1; smax[0] = 4;  vals[0] = 1;
        smin[1] = 0; smax[1] = 80; vals[1] = 0;
        break;
    case FDLG_VIGNETTE:
        title = "Vignette";
        nsliders = 2; fast_live = TRUE;
        smin[0] = -100; smax[0] = 100; vals[0] = 55;
        smin[1] = 5;    smax[1] = 100; vals[1] = 60;
        break;
    case FDLG_CHROMATIC:
        title = "Chromatic Aberration";
        nsliders = 1;
        smin[0] = -30; smax[0] = 30; vals[0] = 6;
        break;
    case FDLG_HALFTONE:
        title = "Halftone / Retro Dither";
        nsliders = 2; fast_live = TRUE;
        smin[0] = 2; smax[0] = 24; vals[0] = 6;
        smin[1] = 0; smax[1] = 90; vals[1] = 30;
        break;
    case FDLG_OIL_PAINT:
        title = "Oil Paint (Kuwahara)";
        nsliders = 2;
        smin[0] = 1; smax[0] = 6;  vals[0] = 3;
        smin[1] = 0; smax[1] = 24; vals[1] = 0;
        break;
    case FDLG_TILE_OFFSET: {
        title = "Seamless Tile Offset";
        nsliders = 2; fast_live = TRUE;
        int32_t hx = act_l->width / 2; if (hx < 16) hx = 16;
        int32_t hy = act_l->height / 2; if (hy < 16) hy = 16;
        smin[0] = -hx; smax[0] = hx; vals[0] = hx;
        smin[1] = -hy; smax[1] = hy; vals[1] = hy;
        break;
    }
    case FDLG_CLOUDS:
        title = "Clouds / Plasma";
        nsliders = 3;
        smin[0] = 8; smax[0] = 128; vals[0] = 32;
        smin[1] = 1; smax[1] = 6;   vals[1] = 4;
        smin[2] = 0; smax[2] = 99;  vals[2] = 7;
        break;
    }

    /* Default pivot = active selection center if selected, else active layer center */
    BOOL has_pivot = filter_has_pivot(kind);
    int32_t def_px = (doc->has_selection && !aim_rect_empty(doc->selection))
                     ? (doc->selection.x + doc->selection.w / 2)
                     : (act_l->offset_x + act_l->width / 2);
    int32_t def_py = (doc->has_selection && !aim_rect_empty(doc->selection))
                     ? (doc->selection.y + doc->selection.h / 2)
                     : (act_l->offset_y + act_l->height / 2);
    int32_t pivot_x = def_px, pivot_y = def_py;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 12;
    int32_t mode_y = top_off + 12;
    int32_t sy = filter_has_mode_row(kind) ? (mode_y + 42) : (top_off + 18);
    int32_t pvt_y = sy + nsliders * 36 + 2;
    int32_t live_y = has_pivot ? (pvt_y + 26) : (sy + nsliders * 36 + 4);
    int32_t by = live_y + 22;
    int32_t ww = lx + 240 + app->screen->WBorRight + 12;
    int32_t wh = by + 34;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         app->screen->Width - ww - 16,
        WA_Top,          app->screen->Height - wh - 16,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)title,
        WA_Flags,        WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                         WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                         IDCMP_REFRESHWINDOW | IDCMP_RAWKEY | IDCMP_INTUITICKS,
        TAG_DONE);
    if (!dlg) { free(backup); return; }

    draw_filter_dialog(dlg, kind, lx, sy, nsliders, smin, smax, vals, mode_y, mode_flag,
                       has_pivot, pvt_y, pivot_x, pivot_y, live_y, app->prefs.live_drag_preview, by);

    FilterDraftPreview dp;
    draft_preview_init(&dp, doc, backup);

    int32_t drag_idx = -1;
    BOOL dragging_pivot = FALSE;
    BOOL pivot_drawn = FALSE;
    BOOL apply_preview = TRUE;
    BOOL apply_draft = FALSE;
    BOOL draft_pending = FALSE;
    BOOL ok = FALSE, done = FALSE;

    ULONG dlg_mask = 1UL << dlg->UserPort->mp_SigBit;
    ULONG cvs_mask = (has_pivot && app->canvas_port) ? (1UL << app->canvas_port->mp_SigBit) : 0UL;

    while (!done) {
        if (apply_preview) {
            amiga_busy_begin(app, dlg, title);
            if (pivot_drawn) {
                amiga_canvas_xor_pivot(app, pivot_x, pivot_y);
                pivot_drawn = FALSE;
            }
            restore_active_layer(doc, backup, nb);
            int32_t saved_pos = doc->undo_pos;
            int32_t saved_cnt = doc->undo_count;
            apply_filter_kind(app, doc, kind, vals, mode_flag, pivot_x, pivot_y);
            if (doc->undo_pos > saved_pos) {
                doc->undo_pos = saved_pos;
                doc->undo_count = saved_cnt;
            }
            amiga_canvas_flush_dirty(app);
            app->move_used_draft = FALSE;
            app->move_draft_dirty = aim_rect_make(0, 0, 0, 0);
            if (has_pivot) {
                amiga_canvas_xor_pivot(app, pivot_x, pivot_y);
                pivot_drawn = TRUE;
            }
            amiga_busy_end(app, dlg);
            apply_preview = FALSE;
            apply_draft = FALSE;
            draft_pending = FALSE;
        } else if (apply_draft && dp.active) {
            if (pivot_drawn) {
                amiga_canvas_xor_pivot(app, pivot_x, pivot_y);
                pivot_drawn = FALSE;
            }
            memcpy(dp.draft_doc->layers[0]->pixels, dp.draft_backup,
                   (size_t)dp.dw * (size_t)dp.dh * sizeof(AimPixel));
            int32_t svals[3] = { vals[0], vals[1], vals[2] };
            int32_t sc = dp.scale;
            if (kind == FDLG_BLUR || kind == FDLG_UNSHARP || kind == FDLG_MOTION_BLUR ||
                kind == FDLG_PIXELATE || kind == FDLG_BEVEL || kind == FDLG_LENS_BLUR ||
                kind == FDLG_SELECTIVE_BLUR || kind == FDLG_MEDIAN || kind == FDLG_OIL_PAINT ||
                kind == FDLG_CHROMATIC || kind == FDLG_HALFTONE || kind == FDLG_CLOUDS) {
                int32_t v0 = svals[0];
                int32_t sv = (v0 >= 0) ? ((v0 + sc / 2) / sc) : -((-v0 + sc / 2) / sc);
                if (kind == FDLG_CHROMATIC) svals[0] = sv;
                else {
                    if (sv < 1) sv = 1;
                    if ((kind == FDLG_PIXELATE || kind == FDLG_HALFTONE) && sv < 2) sv = 2;
                    if (kind == FDLG_CLOUDS && sv < 4) sv = 4;
                    svals[0] = sv;
                }
            } else if (kind == FDLG_WAVE || kind == FDLG_RIPPLE) {
                svals[0] = (vals[0] + sc / 2) / sc; if (svals[0] < 1) svals[0] = 1;
                svals[1] = (vals[1] + sc / 2) / sc; if (svals[1] < 4) svals[1] = 4;
            } else if (kind == FDLG_TILE_OFFSET) {
                svals[0] = vals[0] / sc;
                svals[1] = vals[1] / sc;
            }
            int32_t dpx = (pivot_x - act_l->offset_x) / sc;
            int32_t dpy = (pivot_y - act_l->offset_y) / sc;
            apply_filter_kind(app, dp.draft_doc, kind, svals, mode_flag, dpx, dpy);
            dp.draft_doc->undo_pos = 0;
            dp.draft_doc->undo_count = 0;
            draft_preview_upscale_to_layer(&dp, doc, backup);
            amiga_canvas_flush_dirty_interactive(app, TRUE);
            if (has_pivot) {
                amiga_canvas_xor_pivot(app, pivot_x, pivot_y);
                pivot_drawn = TRUE;
            }
            apply_draft = FALSE;
            draft_pending = FALSE;
        }

        ULONG sigs = Wait(dlg_mask | cvs_mask);

        /* Handle on-canvas click/drag to place movable filter pivot (even outside layer bounds!) */
        if (cvs_mask && (sigs & cvs_mask)) {
            struct IntuiMessage *cimsg;
            BOOL got_move = FALSE;
            WORD mmx = 0, mmy = 0;
            while ((cimsg = (struct IntuiMessage *)GetMsg(app->canvas_port)) != NULL) {
                ULONG cl   = cimsg->Class;
                UWORD code = cimsg->Code;
                WORD  mx   = cimsg->MouseX;
                WORD  my   = cimsg->MouseY;
                struct Window *cwin = cimsg->IDCMPWindow;
                ReplyMsg((struct Message *)cimsg);

                if (cwin != app->win_canvas) continue;
                if (cl == IDCMP_REFRESHWINDOW) {
                    BeginRefresh(cwin); EndRefresh(cwin, TRUE);
                    pivot_drawn = FALSE;
                    amiga_canvas_redraw_all(app);
                    amiga_canvas_xor_pivot(app, pivot_x, pivot_y);
                    pivot_drawn = TRUE;
                } else if (cl == IDCMP_RAWKEY) {
                    if (code == 0x45) done = TRUE;
                    else if (code == 0x44) { ok = TRUE; done = TRUE; }
                } else if (cl == IDCMP_MOUSEBUTTONS) {
                    if (code == SELECTDOWN) {
                        if (mx >= cwin->BorderLeft && mx < cwin->Width - cwin->BorderRight &&
                            my >= cwin->BorderTop  && my < cwin->Height - cwin->BorderBottom) {
                            dragging_pivot = TRUE;
                            int32_t nx, ny;
                            amiga_canvas_win_to_doc(app, mx, my, &nx, &ny);
                            if (pivot_drawn) { amiga_canvas_xor_pivot(app, pivot_x, pivot_y); pivot_drawn = FALSE; }
                            pivot_x = nx; pivot_y = ny;
                            amiga_canvas_xor_pivot(app, pivot_x, pivot_y);
                            pivot_drawn = TRUE;
                            draw_filter_dialog(dlg, kind, lx, sy, nsliders, smin, smax, vals,
                                               mode_y, mode_flag, has_pivot, pvt_y, pivot_x, pivot_y,
                                               live_y, app->prefs.live_drag_preview, by);
                            if (app->prefs.live_drag_preview) {
                                if (dp.active) apply_draft = TRUE;
                                else           apply_preview = TRUE;
                            }
                        }
                    } else if (code == SELECTUP && dragging_pivot) {
                        dragging_pivot = FALSE;
                        apply_preview = TRUE;
                    }
                } else if (cl == IDCMP_MOUSEMOVE && dragging_pivot) {
                    got_move = TRUE; mmx = mx; mmy = my;
                }
            }
            if (got_move && dragging_pivot) {
                int32_t nx, ny;
                amiga_canvas_win_to_doc(app, mmx, mmy, &nx, &ny);
                if (nx != pivot_x || ny != pivot_y) {
                    if (pivot_drawn) { amiga_canvas_xor_pivot(app, pivot_x, pivot_y); pivot_drawn = FALSE; }
                    pivot_x = nx; pivot_y = ny;
                    amiga_canvas_xor_pivot(app, pivot_x, pivot_y);
                    pivot_drawn = TRUE;
                    draw_filter_dialog(dlg, kind, lx, sy, nsliders, smin, smax, vals,
                                       mode_y, mode_flag, has_pivot, pvt_y, pivot_x, pivot_y,
                                       live_y, app->prefs.live_drag_preview, by);
                    if (app->prefs.live_drag_preview) {
                        draft_pending = TRUE;
                    }
                }
            }
        }

        if (sigs & dlg_mask) {
            BOOL got_smove = FALSE;
            BOOL got_dtick = FALSE;
            WORD smx = 0;
            struct IntuiMessage *imsg;
            while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
                ULONG cl   = imsg->Class;
                UWORD code = imsg->Code;
                WORD  mx   = imsg->MouseX;
                WORD  my   = imsg->MouseY;
                ReplyMsg((struct Message *)imsg);

                if (cl == IDCMP_MOUSEMOVE && drag_idx >= 0) {
                    got_smove = TRUE;
                    smx = mx;
                    continue;
                }
                if (cl == IDCMP_INTUITICKS) {
                    got_dtick = TRUE;
                    continue;
                }
                if (got_smove && drag_idx >= 0) {
                    int32_t nv = dlg_slider_at(smx, lx, 240, smin[drag_idx], smax[drag_idx]);
                    if (nv != vals[drag_idx]) {
                        vals[drag_idx] = nv;
                        char lbl[48];
                        format_filter_slider_label(kind, drag_idx, nv, lbl, sizeof(lbl));
                        dlg_slider(dlg->RPort, lx, sy + drag_idx * 36, 240, lbl, nv,
                                   smin[drag_idx], smax[drag_idx]);
                        if (app->prefs.live_drag_preview) draft_pending = TRUE;
                    }
                    got_smove = FALSE;
                }

                if (cl == IDCMP_CLOSEWINDOW) {
                    done = TRUE;
                } else if (cl == IDCMP_RAWKEY) {
                    if (code == 0x45) done = TRUE;
                    else if (code == 0x44) { ok = TRUE; done = TRUE; }
                } else if (cl == IDCMP_REFRESHWINDOW) {
                    BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                    draw_filter_dialog(dlg, kind, lx, sy, nsliders, smin, smax, vals,
                                       mode_y, mode_flag, has_pivot, pvt_y, pivot_x, pivot_y,
                                       live_y, app->prefs.live_drag_preview, by);
                } else if (cl == IDCMP_MOUSEBUTTONS) {
                    if (code == SELECTDOWN) {
                        if (filter_has_mode_row(kind) && my >= mode_y && my < mode_y + 20) {
                            int32_t new_mode = mode_flag;
                            BOOL changed = FALSE;
                            if (kind == FDLG_RADIAL_BLUR) {
                                if (mx >= lx && mx < lx + 114) new_mode = 0;
                                else if (mx >= lx + 126 && mx < lx + 240) new_mode = 1;
                                changed = (new_mode != mode_flag);
                            } else if (kind == FDLG_NOISE) {
                                if (mx >= lx && mx < lx + 56)         new_mode &= ~1;
                                else if (mx >= lx + 60 && mx < lx + 116)  new_mode |= 1;
                                else if (mx >= lx + 124 && mx < lx + 180) new_mode &= ~2;
                                else if (mx >= lx + 184 && mx < lx + 240) new_mode |= 2;
                                changed = (new_mode != mode_flag);
                            } else if (kind == FDLG_BEVEL || kind == FDLG_HALFTONE || kind == FDLG_CLOUDS) {
                                if (mx >= lx && mx < lx + 76)         new_mode = 0;
                                else if (mx >= lx + 82 && mx < lx + 158)  new_mode = 1;
                                else if (mx >= lx + 164 && mx < lx + 240) new_mode = 2;
                                changed = (new_mode != mode_flag);
                            } else if (kind == FDLG_TILE_OFFSET) {
                                if (mx >= lx && mx < lx + 76) { new_mode = 0; changed = (new_mode != mode_flag); }
                                else if (mx >= lx + 82 && mx < lx + 158) { new_mode = 1; changed = (new_mode != mode_flag); }
                                else if (mx >= lx + 164 && mx < lx + 240) {
                                    vals[0] = act_l->width / 2;
                                    vals[1] = act_l->height / 2;
                                    changed = TRUE;
                                }
                            }
                            if (changed) {
                                mode_flag = new_mode;
                                draw_filter_dialog(dlg, kind, lx, sy, nsliders, smin, smax, vals,
                                                   mode_y, mode_flag, has_pivot, pvt_y, pivot_x, pivot_y,
                                                   live_y, app->prefs.live_drag_preview, by);
                                apply_preview = TRUE;
                            }
                        }
                        if (has_pivot && my >= pvt_y && my < pvt_y + 20 && mx >= lx + 158 && mx < lx + 240) {
                            if (pivot_drawn) { amiga_canvas_xor_pivot(app, pivot_x, pivot_y); pivot_drawn = FALSE; }
                            pivot_x = def_px;
                            pivot_y = def_py;
                            draw_filter_dialog(dlg, kind, lx, sy, nsliders, smin, smax, vals,
                                               mode_y, mode_flag, has_pivot, pvt_y, pivot_x, pivot_y,
                                               live_y, app->prefs.live_drag_preview, by);
                            apply_preview = TRUE;
                        }
                        if (mx >= lx && mx < lx + 200 && my >= live_y - 2 && my < live_y + 18) {
                            app->prefs.live_drag_preview = !app->prefs.live_drag_preview;
                            FillPixelArray(dlg->RPort, (UWORD)lx, (UWORD)live_y, 200, 16, AIM_UI_BG);
                            dlg_checkbox(dlg->RPort, lx, live_y, "Live Drag Preview",
                                         app->prefs.live_drag_preview);
                        }
                        for (int i = 0; i < nsliders; i++) {
                            int32_t y0 = sy + i * 36;
                            if (mx >= lx && mx < lx + 240 && my >= y0 - 4 && my <= y0 + 18) {
                                drag_idx = i;
                                int32_t nv = dlg_slider_at(mx, lx, 240, smin[i], smax[i]);
                                vals[i] = nv;
                                char lbl[48];
                                format_filter_slider_label(kind, i, nv, lbl, sizeof(lbl));
                                dlg_slider(dlg->RPort, lx, y0, 240, lbl, nv, smin[i], smax[i]);
                                if (app->prefs.live_drag_preview) {
                                    if (dp.active) apply_draft = TRUE;
                                    else if (fast_live) apply_preview = TRUE;
                                }
                                break;
                            }
                        }
                        if (my >= by && my < by + 22) {
                            if (mx >= lx && mx < lx + 114) { ok = TRUE; done = TRUE; }
                            else if (mx >= lx + 126 && mx < lx + 240) { done = TRUE; }
                        }
                    } else if (code == SELECTUP && drag_idx >= 0) {
                        drag_idx = -1;
                        draft_pending = FALSE;
                        apply_preview = TRUE;
                    }
                }
            }
            if (got_smove && drag_idx >= 0) {
                int32_t nv = dlg_slider_at(smx, lx, 240, smin[drag_idx], smax[drag_idx]);
                if (nv != vals[drag_idx]) {
                    vals[drag_idx] = nv;
                    char lbl[48];
                    format_filter_slider_label(kind, drag_idx, nv, lbl, sizeof(lbl));
                    dlg_slider(dlg->RPort, lx, sy + drag_idx * 36, 240, lbl, nv,
                               smin[drag_idx], smax[drag_idx]);
                    if (app->prefs.live_drag_preview) draft_pending = TRUE;
                }
            }
            /* Pace live canvas preview to Intuiticks when Live Drag Preview is enabled */
            if (app->prefs.live_drag_preview && got_dtick && draft_pending && !got_smove && !apply_preview) {
                if (dp.active) apply_draft = TRUE;
                else if (fast_live) apply_preview = TRUE;
                draft_pending = FALSE;
            }
        }
    }

    if (pivot_drawn) {
        amiga_canvas_xor_pivot(app, pivot_x, pivot_y);
    }
    draft_preview_free(&dp);
    CloseWindow(dlg);
    restore_active_layer(doc, backup, nb);
    free(backup);

    if (ok) {
        amiga_busy_begin(app, NULL, title);
        apply_filter_kind(app, doc, kind, vals, mode_flag, pivot_x, pivot_y);
        record_filter_kind(app, kind, vals, mode_flag, pivot_x, pivot_y);
        amiga_panels_sync_layers(app);
        amiga_canvas_flush_dirty(app);
        amiga_busy_end(app, NULL);
    } else {
        amiga_canvas_flush_dirty(app);
    }
}

void amiga_dialog_gaussian_blur(AmigaApp *app)       { run_slider_filter_dialog(app, FDLG_BLUR); }
void amiga_dialog_brightness_contrast(AmigaApp *app) { run_slider_filter_dialog(app, FDLG_BC); }
void amiga_dialog_hsl(AmigaApp *app)                 { run_slider_filter_dialog(app, FDLG_HSL); }
void amiga_dialog_sharpen(AmigaApp *app)             { run_slider_filter_dialog(app, FDLG_SHARPEN); }
void amiga_dialog_unsharp_mask(AmigaApp *app)        { run_slider_filter_dialog(app, FDLG_UNSHARP); }
void amiga_dialog_motion_blur(AmigaApp *app)         { run_slider_filter_dialog(app, FDLG_MOTION_BLUR); }
void amiga_dialog_radial_blur(AmigaApp *app)         { run_slider_filter_dialog(app, FDLG_RADIAL_BLUR); }
void amiga_dialog_twirl(AmigaApp *app)               { run_slider_filter_dialog(app, FDLG_TWIRL); }
void amiga_dialog_wave(AmigaApp *app)                { run_slider_filter_dialog(app, FDLG_WAVE); }
void amiga_dialog_pinch(AmigaApp *app)               { run_slider_filter_dialog(app, FDLG_PINCH); }
void amiga_dialog_ripple(AmigaApp *app)              { run_slider_filter_dialog(app, FDLG_RIPPLE); }
void amiga_dialog_shear(AmigaApp *app)               { run_slider_filter_dialog(app, FDLG_SHEAR); }
void amiga_dialog_pixelate(AmigaApp *app)            { run_slider_filter_dialog(app, FDLG_PIXELATE); }
void amiga_dialog_lens_flare(AmigaApp *app)          { run_slider_filter_dialog(app, FDLG_LENS_FLARE); }
void amiga_dialog_add_noise(AmigaApp *app)           { run_slider_filter_dialog(app, FDLG_NOISE); }
void amiga_dialog_bevel_chamfer(AmigaApp *app)       { run_slider_filter_dialog(app, FDLG_BEVEL); }
void amiga_dialog_threshold(AmigaApp *app)           { run_slider_filter_dialog(app, FDLG_THRESHOLD); }
void amiga_dialog_posterize(AmigaApp *app)           { run_slider_filter_dialog(app, FDLG_POSTERIZE); }
void amiga_dialog_lens_blur(AmigaApp *app)           { run_slider_filter_dialog(app, FDLG_LENS_BLUR); }
void amiga_dialog_selective_blur(AmigaApp *app)      { run_slider_filter_dialog(app, FDLG_SELECTIVE_BLUR); }
void amiga_dialog_median_denoise(AmigaApp *app)      { run_slider_filter_dialog(app, FDLG_MEDIAN); }
void amiga_dialog_vignette(AmigaApp *app)            { run_slider_filter_dialog(app, FDLG_VIGNETTE); }
void amiga_dialog_chromatic_aberration(AmigaApp *app){ run_slider_filter_dialog(app, FDLG_CHROMATIC); }
void amiga_dialog_halftone(AmigaApp *app)            { run_slider_filter_dialog(app, FDLG_HALFTONE); }
void amiga_dialog_oil_paint(AmigaApp *app)           { run_slider_filter_dialog(app, FDLG_OIL_PAINT); }
void amiga_dialog_tile_offset(AmigaApp *app)         { run_slider_filter_dialog(app, FDLG_TILE_OFFSET); }
void amiga_dialog_clouds(AmigaApp *app)              { run_slider_filter_dialog(app, FDLG_CLOUDS); }

/* ==================== Photoshop-Style Levels Dialog (Unified Dark) ==================== */
#define LVL_W      256
#define LVL_HIST_H 86
#define LVL_RAMP_H 8
#define LVL_PTR_H  14

static int32_t gamma_to_permille(int32_t gamma_x100) {
    if (gamma_x100 >= 100) {
        int32_t p = 500 - ((gamma_x100 - 100) * 450) / 200;
        if (p < 50) p = 50;
        return p;
    } else {
        int32_t p = 500 + ((100 - gamma_x100) * 450) / 80;
        if (p > 950) p = 950;
        return p;
    }
}

static int32_t permille_to_gamma(int32_t p) {
    if (p < 50) p = 50;
    if (p > 950) p = 950;
    if (p <= 500) return 100 + ((500 - p) * 200) / 450;
    return 100 - ((p - 500) * 80) / 450;
}

static int32_t levels_gamma_x(int32_t hx, int32_t in_b, int32_t in_w, int32_t gamma_x100) {
    int32_t pm = gamma_to_permille(gamma_x100);
    return hx + in_b + ((in_w - in_b) * pm + 500) / 1000;
}

static void draw_triangle_pointer(struct RastPort *rp, int32_t tip_x, int32_t tip_y,
                                  ULONG fill_argb, ULONG border_argb, bool active) {
    ULONG bcol = active ? 0xFFFFD840UL : border_argb;
    for (int32_t row = 0; row < 11; row++) {
        int32_t half = (row * 6) / 10;
        int32_t x0 = tip_x - half;
        int32_t w  = half * 2 + 1;
        if (row == 0 || row == 10) {
            FillPixelArray(rp, (UWORD)x0, (UWORD)(tip_y + row), (UWORD)w, 1, bcol);
        } else {
            FillPixelArray(rp, (UWORD)x0, (UWORD)(tip_y + row), (UWORD)w, 1, fill_argb);
            FillPixelArray(rp, (UWORD)x0, (UWORD)(tip_y + row), 1, 1, bcol);
            FillPixelArray(rp, (UWORD)(x0 + w - 1), (UWORD)(tip_y + row), 1, 1, bcol);
        }
    }
}

static void draw_levels_widget(struct Window *dlg, const uint32_t hist[256],
                               int32_t hx, int32_t hy, int32_t by,
                               int32_t in_b, int32_t in_w, int32_t gamma_x100,
                               int32_t active_handle, BOOL full_bg) {
    struct RastPort *rp = dlg->RPort;
    if (full_bg) {
        dlg_fill_bg(dlg);
        dlg_button(rp, hx,       by, 80, 22, "Apply",  TRUE);
        dlg_button(rp, hx + 88,  by, 80, 22, "Reset",  FALSE);
        dlg_button(rp, hx + 176, by, 80, 22, "Cancel", FALSE);
    }

    /* 1. 256-bin Luminance Histogram */
    FillPixelArray(rp, (UWORD)(hx - 1), (UWORD)(hy - 1), LVL_W + 2, LVL_HIST_H + 2, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)hx, (UWORD)hy, LVL_W, LVL_HIST_H, AIM_UI_WELL);

    for (int q = 1; q <= 3; q++) {
        FillPixelArray(rp, (UWORD)(hx + q * 64), (UWORD)hy, 1, LVL_HIST_H, 0xFF2F3444UL);
    }

    uint32_t max_v = 1;
    for (int i = 0; i < 256; i++) {
        if (hist[i] > max_v) max_v = hist[i];
    }
    for (int i = 0; i < 256; i++) {
        int32_t bh = (int32_t)(((uint64_t)hist[i] * (uint64_t)(LVL_HIST_H - 3)) / max_v);
        if (bh > 0) {
            ULONG c = (i < in_b || i > in_w) ? 0xFF4B5264UL : 0xFFA4BCEEUL;
            FillPixelArray(rp, (UWORD)(hx + i), (UWORD)(hy + LVL_HIST_H - bh), 1, (UWORD)bh, c);
        }
    }

    int32_t bx = hx + in_b;
    int32_t gx = levels_gamma_x(hx, in_b, in_w, gamma_x100);
    int32_t wx = hx + in_w;
    FillPixelArray(rp, (UWORD)bx, (UWORD)hy, 1, LVL_HIST_H, 0xFF666C80UL);
    FillPixelArray(rp, (UWORD)gx, (UWORD)hy, 1, LVL_HIST_H, 0xFF8892AAUL);
    FillPixelArray(rp, (UWORD)wx, (UWORD)hy, 1, LVL_HIST_H, 0xFFDCE2F0UL);

    /* 2. Reference Black->White Tonal Ramp */
    int32_t ry = hy + LVL_HIST_H + 2;
    for (int i = 0; i < 256; i++) {
        ULONG g = 0xFF000000UL | ((ULONG)i << 16) | ((ULONG)i << 8) | (ULONG)i;
        FillPixelArray(rp, (UWORD)(hx + i), (UWORD)ry, 1, LVL_RAMP_H, g);
    }

    /* 3. Pointer Track + 3 Draggable Triangle Pointers */
    int32_t py = ry + LVL_RAMP_H + 1;
    FillPixelArray(rp, (UWORD)(hx - 8), (UWORD)py, LVL_W + 16, LVL_PTR_H + 17, AIM_UI_BG);

    draw_triangle_pointer(rp, bx, py, 0xFF181A20UL, 0xFFE8ECF6UL, active_handle == 1);
    draw_triangle_pointer(rp, gx, py, 0xFF848A98UL, 0xFFE8ECF6UL, active_handle == 2);
    draw_triangle_pointer(rp, wx, py, 0xFFF4F6FAUL, 0xFF181A20UL, active_handle == 3);

    /* 4. Live numeric readout row */
    char readout[64];
    snprintf(readout, sizeof(readout), "Black:%3ld   Gamma:%ld.%02ld   White:%3ld",
             (long)in_b, (long)(gamma_x100 / 100), (long)(gamma_x100 % 100), (long)in_w);
    dlg_label(rp, hx, py + LVL_PTR_H + 11, readout);
}

void amiga_dialog_levels(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    size_t nb = 0;
    AimPixel *backup = backup_active_layer(doc, &nb);
    if (!backup) return;

    aim_widget_compute_histogram(doc, g_dlg_hist);

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t hx = app->screen->WBorLeft + 14;
    int32_t hy = top_off + 2;
    int32_t live_y = hy + LVL_HIST_H + LVL_RAMP_H + LVL_PTR_H + 22;
    int32_t by = live_y + 22;
    int32_t ww = hx + LVL_W + app->screen->WBorRight + 14;
    int32_t wh = by + 34;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         app->screen->Width - ww - 16,
        WA_Top,          app->screen->Height - wh - 16,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Levels (Black / Gamma / White)",
        WA_Flags,        WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                         WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                         IDCMP_REFRESHWINDOW | IDCMP_RAWKEY | IDCMP_INTUITICKS,
        TAG_DONE);
    if (!dlg) { free(backup); return; }

    int32_t in_b = 0, in_w = 255, gamma_x100 = 100;
    int32_t drag_handle = 0;

    draw_levels_widget(dlg, g_dlg_hist, hx, hy, by, in_b, in_w, gamma_x100, 0, TRUE);
    dlg_checkbox(dlg->RPort, hx, live_y, "Live Drag Preview", app->prefs.live_drag_preview);

    FilterDraftPreview dp;
    draft_preview_init(&dp, doc, backup);

    BOOL apply_preview = FALSE;
    BOOL apply_draft = FALSE;
    BOOL draft_pending = FALSE;
    BOOL ok = FALSE, done = FALSE;

    while (!done) {
        if (apply_preview) {
            restore_active_layer(doc, backup, nb);
            int32_t saved_pos = doc->undo_pos;
            int32_t saved_cnt = doc->undo_count;
            aim_filter_levels(doc, (uint8_t)in_b, (uint8_t)in_w, gamma_x100, 0, 255);
            if (doc->undo_pos > saved_pos) {
                doc->undo_pos = saved_pos;
                doc->undo_count = saved_cnt;
            }
            amiga_canvas_flush_dirty(app);
            apply_preview = FALSE;
            apply_draft = FALSE;
        } else if (apply_draft && dp.active) {
            memcpy(dp.draft_doc->layers[0]->pixels, dp.draft_backup,
                   (size_t)dp.dw * (size_t)dp.dh * sizeof(AimPixel));
            aim_filter_levels(dp.draft_doc, (uint8_t)in_b, (uint8_t)in_w, gamma_x100, 0, 255);
            dp.draft_doc->undo_pos = 0;
            dp.draft_doc->undo_count = 0;
            draft_preview_upscale_to_layer(&dp, doc, backup);
            amiga_canvas_flush_dirty_interactive(app, TRUE);
            apply_draft = FALSE;
            draft_pending = FALSE;
        }

        WaitPort(dlg->UserPort);
        BOOL got_lmove = FALSE;
        BOOL got_ltick = FALSE;
        WORD lmx = 0;
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_MOUSEMOVE && drag_handle != 0) {
                got_lmove = TRUE;
                lmx = mx;
                continue;
            }
            if (cl == IDCMP_INTUITICKS) {
                got_ltick = TRUE;
                continue;
            }
            if (cl == IDCMP_CLOSEWINDOW) {
                done = TRUE;
            } else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_levels_widget(dlg, g_dlg_hist, hx, hy, by, in_b, in_w, gamma_x100, drag_handle, TRUE);
                dlg_checkbox(dlg->RPort, hx, live_y, "Live Drag Preview", app->prefs.live_drag_preview);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                int32_t ptr_top = hy + LVL_HIST_H;
                int32_t ptr_bot = ptr_top + LVL_RAMP_H + LVL_PTR_H + 8;
                if (code == SELECTDOWN) {
                    if (mx >= hx && mx < hx + 200 && my >= live_y - 2 && my < live_y + 18) {
                        app->prefs.live_drag_preview = !app->prefs.live_drag_preview;
                        FillPixelArray(dlg->RPort, (UWORD)hx, (UWORD)live_y, 200, 16, AIM_UI_BG);
                        dlg_checkbox(dlg->RPort, hx, live_y, "Live Drag Preview",
                                     app->prefs.live_drag_preview);
                    } else if (my >= by && my < by + 22) {
                        if (mx >= hx && mx < hx + 80) { ok = TRUE; done = TRUE; }
                        else if (mx >= hx + 88 && mx < hx + 168) {
                            in_b = 0; in_w = 255; gamma_x100 = 100;
                            draw_levels_widget(dlg, g_dlg_hist, hx, hy, by, in_b, in_w, gamma_x100, 0, FALSE);
                            apply_preview = TRUE;
                        } else if (mx >= hx + 176 && mx < hx + 256) {
                            done = TRUE;
                        }
                    } else if (my >= ptr_top - 6 && my <= ptr_bot &&
                               mx >= hx - 10 && mx <= hx + LVL_W + 10) {
                        int32_t bx = hx + in_b;
                        int32_t gx = levels_gamma_x(hx, in_b, in_w, gamma_x100);
                        int32_t wx = hx + in_w;
                        int32_t db = mx > bx ? (mx - bx) : (bx - mx);
                        int32_t dg = mx > gx ? (mx - gx) : (gx - mx);
                        int32_t dw = mx > wx ? (mx - wx) : (wx - mx);
                        if (dg <= db && dg <= dw) drag_handle = 2;
                        else if (db <= dw)        drag_handle = 1;
                        else                      drag_handle = 3;
                        draw_levels_widget(dlg, g_dlg_hist, hx, hy, by, in_b, in_w, gamma_x100, drag_handle, FALSE);
                    }
                } else if (code == SELECTUP && drag_handle != 0) {
                    if (got_lmove) {
                        int32_t rel = lmx - hx;
                        if (rel < 0) rel = 0;
                        if (rel > 255) rel = 255;
                        if (drag_handle == 1) {
                            if (rel > in_w - 4) rel = in_w - 4;
                            if (rel < 0) rel = 0;
                            in_b = rel;
                        } else if (drag_handle == 3) {
                            if (rel < in_b + 4) rel = in_b + 4;
                            if (rel > 255) rel = 255;
                            in_w = rel;
                        } else if (drag_handle == 2 && (in_w - in_b) > 2) {
                            int32_t pm = ((rel - in_b) * 1000) / (in_w - in_b);
                            gamma_x100 = permille_to_gamma(pm);
                        }
                        got_lmove = FALSE;
                    }
                    drag_handle = 0;
                    draw_levels_widget(dlg, g_dlg_hist, hx, hy, by, in_b, in_w, gamma_x100, 0, FALSE);
                    apply_preview = TRUE;
                }
            }
        }
        if (got_lmove && drag_handle != 0) {
            int32_t rel = lmx - hx;
            if (rel < 0) rel = 0;
            if (rel > 255) rel = 255;
            BOOL changed = FALSE;
            if (drag_handle == 1) {
                if (rel > in_w - 4) rel = in_w - 4;
                if (rel < 0) rel = 0;
                if (rel != in_b) { in_b = rel; changed = TRUE; }
            } else if (drag_handle == 3) {
                if (rel < in_b + 4) rel = in_b + 4;
                if (rel > 255) rel = 255;
                if (rel != in_w) { in_w = rel; changed = TRUE; }
            } else if (drag_handle == 2) {
                int32_t span = in_w - in_b;
                if (span > 2) {
                    int32_t pm = ((rel - in_b) * 1000) / span;
                    int32_t ng_val = permille_to_gamma(pm);
                    if (ng_val != gamma_x100) {
                        gamma_x100 = ng_val;
                        changed = TRUE;
                    }
                }
            }
            if (changed) {
                draw_levels_widget(dlg, g_dlg_hist, hx, hy, by, in_b, in_w, gamma_x100, drag_handle, FALSE);
                if (app->prefs.live_drag_preview) draft_pending = TRUE;
            }
        }
        if (app->prefs.live_drag_preview && got_ltick && draft_pending && !got_lmove && !apply_preview) {
            if (dp.active) apply_draft = TRUE;
            else apply_preview = TRUE;
            draft_pending = FALSE;
        }
    }

    draft_preview_free(&dp);
    CloseWindow(dlg);
    restore_active_layer(doc, backup, nb);
    free(backup);

    if (ok) {
        aim_filter_levels(doc, (uint8_t)in_b, (uint8_t)in_w, gamma_x100, 0, 255);
        if (app->macro_rec.active) {
            aim_macro_recordf(&app->macro_rec, "LEVELS %ld %ld %ld 0 255",
                              (long)in_b, (long)in_w, (long)gamma_x100);
        }
        amiga_panels_sync_layers(app);
    }
    amiga_canvas_flush_dirty(app);
}

/* ==================== Unified Dark Transform Dialogs ==================== */

static void dlg_checkbox(struct RastPort *rp, int32_t x, int32_t y,
                         const char *label, BOOL checked) {
    const int32_t box = 14;
    FillPixelArray(rp, (UWORD)x, (UWORD)y, box, box, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)(x + 1), (UWORD)(y + 1), box - 2, box - 2,
                   checked ? AIM_UI_ACCENT : AIM_UI_WELL);
    FillPixelArray(rp, (UWORD)(x + 1), (UWORD)(y + box - 1), box - 1, 1, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)(x + box - 1), (UWORD)(y + 1), 1, box - 1, AIM_UI_CTRL_HI);
    if (checked) {
        FillPixelArray(rp, (UWORD)(x + 3), (UWORD)(y + 7), 2, 2, 0xFFFFFFFFUL);
        FillPixelArray(rp, (UWORD)(x + 5), (UWORD)(y + 9), 2, 2, 0xFFFFFFFFUL);
        FillPixelArray(rp, (UWORD)(x + 7), (UWORD)(y + 7), 2, 2, 0xFFFFFFFFUL);
        FillPixelArray(rp, (UWORD)(x + 9), (UWORD)(y + 5), 2, 2, 0xFFFFFFFFUL);
        FillPixelArray(rp, (UWORD)(x + 10),(UWORD)(y + 3), 2, 2, 0xFFFFFFFFUL);
    }
    if (label && label[0]) dlg_label(rp, x + box + 6, y + 10, label);
}

typedef struct LayerGeomBackup {
    AimPixel *pixels;
    uint8_t  *mask;
    int32_t   width;
    int32_t   height;
    int32_t   offset_x;
    int32_t   offset_y;
} LayerGeomBackup;

static BOOL layer_geom_backup(AimLayer *l, LayerGeomBackup *b) {
    memset(b, 0, sizeof(*b));
    if (!l || l->locked) return FALSE;
    size_t cnt = (size_t)l->width * (size_t)l->height;
    b->pixels = (AimPixel *)malloc(cnt * sizeof(AimPixel));
    if (!b->pixels) return FALSE;
    memcpy(b->pixels, l->pixels, cnt * sizeof(AimPixel));
    if (l->mask) {
        b->mask = (uint8_t *)malloc(cnt);
        if (!b->mask) { free(b->pixels); b->pixels = NULL; return FALSE; }
        memcpy(b->mask, l->mask, cnt);
    }
    b->width    = l->width;
    b->height   = l->height;
    b->offset_x = l->offset_x;
    b->offset_y = l->offset_y;
    return TRUE;
}

static void layer_geom_restore(AimDocument *doc, AimLayer *l, const LayerGeomBackup *b) {
    if (!doc || !l || !b || !b->pixels) return;
    size_t cnt = (size_t)b->width * (size_t)b->height;
    if (l->width != b->width || l->height != b->height) {
        AimPixel *np = (AimPixel *)malloc(cnt * sizeof(AimPixel));
        if (!np) return;
        free(l->pixels);
        l->pixels = np;
        if (b->mask) {
            uint8_t *nm = (uint8_t *)malloc(cnt);
            if (nm) { free(l->mask); l->mask = nm; }
        }
    }
    memcpy(l->pixels, b->pixels, cnt * sizeof(AimPixel));
    if (b->mask && l->mask) memcpy(l->mask, b->mask, cnt);
    l->width    = b->width;
    l->height   = b->height;
    l->offset_x = b->offset_x;
    l->offset_y = b->offset_y;
    aim_doc_mark_all_dirty(doc);
}

static void layer_geom_free(LayerGeomBackup *b) {
    free(b->pixels);
    free(b->mask);
    memset(b, 0, sizeof(*b));
}

static int32_t read_int_gadget(struct Gadget *g) {
    if (!g || !g->SpecialInfo) return 0;
    struct StringInfo *si = (struct StringInfo *)g->SpecialInfo;
    if (si->Buffer && si->Buffer[0]) return (int32_t)atoi((const char *)si->Buffer);
    return (int32_t)si->LongInt;
}

/* ---------- 1. Arbitrary Rotate Layer Dialog (Zero Cumulative Error) ---------- */
static void draw_rotate_layer_dlg(struct Window *dlg, struct Gadget *glist,
                                  int32_t lx, int32_t sy, int32_t pre_y,
                                  int32_t in_y, int32_t by, int32_t angle_deg) {
    dlg_fill_bg(dlg);
    char lbl[48];
    snprintf(lbl, sizeof(lbl), "Rotation Angle: %+ld deg", (long)angle_deg);
    dlg_slider(dlg->RPort, lx, sy, 252, lbl, angle_deg, -180, 180);

    static const char *plbls[7] = { "-90", "-45", "-1", "0", "+1", "+45", "+90" };
    for (int i = 0; i < 7; i++) {
        dlg_button(dlg->RPort, lx + i * 36, pre_y, 34, 19, plbls[i], FALSE);
    }

    dlg_label(dlg->RPort, lx, in_y + 12, "Exact Angle (-180..180):");
    dlg_button(dlg->RPort, lx,       by, 120, 22, "Apply",  TRUE);
    dlg_button(dlg->RPort, lx + 132, by, 120, 22, "Cancel", FALSE);

    if (glist) {
        RefreshGList(glist, dlg, NULL, -1);
        GT_RefreshWindow(dlg, NULL);
    }
}

void amiga_dialog_rotate_layer(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    AimLayer *act = doc ? aim_doc_active_layer(doc) : NULL;
    if (!doc || !act || act->locked) return;

    LayerGeomBackup bak;
    if (!layer_geom_backup(act, &bak)) return;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx    = app->screen->WBorLeft + 12;
    int32_t sy    = top_off + 16;
    int32_t pre_y = sy + 24;
    int32_t in_y  = pre_y + 28;
    int32_t by    = in_y + 28;
    int32_t ww    = lx + 252 + app->screen->WBorRight + 12;
    int32_t wh    = by + 34;

    struct Gadget *glist = NULL;
    struct Gadget *gad = CreateContext(&glist);
    if (!gad) { layer_geom_free(&bak); return; }

    struct NewGadget ng;
    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;
    ng.ng_LeftEdge   = lx + 196;
    ng.ng_TopEdge    = in_y;
    ng.ng_Width      = 56;
    ng.ng_Height     = 18;
    ng.ng_GadgetText = NULL;
    ng.ng_GadgetID   = 1;
    struct Gadget *g_ang = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, 0, GTIN_MaxChars, 4, TAG_DONE);
    if (!g_ang) { FreeGadgets(glist); layer_geom_free(&bak); return; }

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         app->screen->Width - ww - 16,
        WA_Top,          app->screen->Height - wh - 16,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Rotate Layer (Direct Angle)",
        WA_Gadgets,      (ULONG)glist,
        WA_Flags,        WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                         WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_MOUSEBUTTONS |
                         IDCMP_MOUSEMOVE | IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { FreeGadgets(glist); layer_geom_free(&bak); return; }

    int32_t angle_deg = 0;
    BOOL dragging = FALSE, apply_preview = FALSE, ok = FALSE, done = FALSE;
    draw_rotate_layer_dlg(dlg, glist, lx, sy, pre_y, in_y, by, angle_deg);

    while (!done) {
        if (apply_preview) {
            layer_geom_restore(doc, act, &bak);
            if (angle_deg != 0) {
                int32_t sp = doc->undo_pos, sc = doc->undo_count;
                aim_transform_rotate_layer_free(doc, doc->active_layer, angle_deg * 10);
                if (doc->undo_pos > sp) { doc->undo_pos = sp; doc->undo_count = sc; }
            }
            amiga_canvas_flush_dirty(app);
            apply_preview = FALSE;
        }

        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            APTR iaddr = imsg->IAddress;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_CLOSEWINDOW) {
                done = TRUE;
            } else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(dlg); GT_EndRefresh(dlg, TRUE);
                draw_rotate_layer_dlg(dlg, glist, lx, sy, pre_y, in_y, by, angle_deg);
            } else if (cl == IDCMP_GADGETUP && iaddr == g_ang) {
                int32_t v = (int32_t)((struct StringInfo *)g_ang->SpecialInfo)->LongInt;
                if (v < -180) v = -180;
                if (v > 180)  v = 180;
                angle_deg = v;
                GT_SetGadgetAttrs(g_ang, dlg, NULL, GTIN_Number, angle_deg, TAG_DONE);
                char lbl[48];
                snprintf(lbl, sizeof(lbl), "Rotation Angle: %+ld deg", (long)angle_deg);
                dlg_slider(dlg->RPort, lx, sy, 252, lbl, angle_deg, -180, 180);
                apply_preview = TRUE;
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (mx >= lx && mx < lx + 252 && my >= sy - 4 && my <= sy + 18) {
                        dragging = TRUE;
                        angle_deg = dlg_slider_at(mx, lx, 252, -180, 180);
                        GT_SetGadgetAttrs(g_ang, dlg, NULL, GTIN_Number, angle_deg, TAG_DONE);
                        char lbl[48];
                        snprintf(lbl, sizeof(lbl), "Rotation Angle: %+ld deg", (long)angle_deg);
                        dlg_slider(dlg->RPort, lx, sy, 252, lbl, angle_deg, -180, 180);
                    } else if (my >= pre_y && my < pre_y + 19 && mx >= lx && mx < lx + 252) {
                        int idx = (mx - lx) / 36;
                        if (idx == 0) angle_deg = -90;
                        else if (idx == 1) angle_deg = -45;
                        else if (idx == 2) angle_deg -= 1;
                        else if (idx == 3) angle_deg = 0;
                        else if (idx == 4) angle_deg += 1;
                        else if (idx == 5) angle_deg = 45;
                        else if (idx == 6) angle_deg = 90;
                        if (angle_deg < -180) angle_deg = -180;
                        if (angle_deg > 180)  angle_deg = 180;
                        GT_SetGadgetAttrs(g_ang, dlg, NULL, GTIN_Number, angle_deg, TAG_DONE);
                        char lbl[48];
                        snprintf(lbl, sizeof(lbl), "Rotation Angle: %+ld deg", (long)angle_deg);
                        dlg_slider(dlg->RPort, lx, sy, 252, lbl, angle_deg, -180, 180);
                        apply_preview = TRUE;
                    } else if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 120) {
                            /* Pull latest typed integer in case user didn't hit Enter */
                            int32_t v = read_int_gadget(g_ang);
                            if (v < -180) v = -180;
                            if (v > 180)  v = 180;
                            angle_deg = v;
                            ok = TRUE; done = TRUE;
                        } else if (mx >= lx + 132 && mx < lx + 252) {
                            done = TRUE;
                        }
                    }
                } else if (code == SELECTUP && dragging) {
                    dragging = FALSE;
                    apply_preview = TRUE;
                }
            } else if (cl == IDCMP_MOUSEMOVE && dragging) {
                int32_t nv = dlg_slider_at(mx, lx, 252, -180, 180);
                if (nv != angle_deg) {
                    angle_deg = nv;
                    GT_SetGadgetAttrs(g_ang, dlg, NULL, GTIN_Number, angle_deg, TAG_DONE);
                    char lbl[48];
                    snprintf(lbl, sizeof(lbl), "Rotation Angle: %+ld deg", (long)angle_deg);
                    dlg_slider(dlg->RPort, lx, sy, 252, lbl, angle_deg, -180, 180);
                }
            }
        }
    }

    CloseWindow(dlg);
    FreeGadgets(glist);
    layer_geom_restore(doc, act, &bak);
    layer_geom_free(&bak);

    if (ok && angle_deg != 0) {
        amiga_busy_begin(app, NULL, "Rotating layer...");
        aim_transform_rotate_layer_free(doc, doc->active_layer, angle_deg * 10);
        if (app->macro_rec.active) {
            aim_macro_recordf(&app->macro_rec, "ROTATE %ld", (long)angle_deg);
        }
        amiga_panels_sync_layers(app);
        amiga_canvas_flush_dirty(app);
        amiga_busy_end(app, NULL);
    } else {
        amiga_canvas_flush_dirty(app);
    }
}

/* ---------- 2. Scale Layer Dialog (Incremental + Arbitrary W/H + Live Preview) ---------- */
static void draw_scale_layer_dlg(struct Window *dlg, struct Gadget *glist,
                                 int32_t lx, int32_t sy, int32_t pre_y,
                                 int32_t wh_y, int32_t opt_y, int32_t by,
                                 int32_t pct, BOOL keep_aspect, BOOL bicubic) {
    dlg_fill_bg(dlg);
    char lbl[48];
    snprintf(lbl, sizeof(lbl), "Layer Scale: %ld%%", (long)pct);
    dlg_slider(dlg->RPort, lx, sy, 252, lbl, pct, 10, 300);

    static const char *plbls[6] = { "-10%", "+10%", "50%", "100%", "150%", "200%" };
    for (int i = 0; i < 6; i++) {
        dlg_button(dlg->RPort, lx + i * 42, pre_y, 40, 19, plbls[i], FALSE);
    }

    dlg_label(dlg->RPort, lx,       wh_y - 3, "Width (px)");
    dlg_label(dlg->RPort, lx + 132, wh_y - 3, "Height (px)");

    dlg_checkbox(dlg->RPort, lx, opt_y + 2, "Keep Aspect", keep_aspect);
    dlg_button(dlg->RPort, lx + 124, opt_y, 62, 19, "Bilin", !bicubic);
    dlg_button(dlg->RPort, lx + 190, opt_y, 62, 19, "Bicub", bicubic);

    dlg_button(dlg->RPort, lx,       by, 120, 22, "Apply",  TRUE);
    dlg_button(dlg->RPort, lx + 132, by, 120, 22, "Cancel", FALSE);

    if (glist) {
        RefreshGList(glist, dlg, NULL, -1);
        GT_RefreshWindow(dlg, NULL);
    }
}

void amiga_dialog_scale_layer(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    AimLayer *act = doc ? aim_doc_active_layer(doc) : NULL;
    if (!doc || !act || act->locked) return;

    LayerGeomBackup bak;
    if (!layer_geom_backup(act, &bak)) return;

    int32_t orig_w = bak.width, orig_h = bak.height;
    int32_t cur_w = orig_w, cur_h = orig_h, cur_pct = 100;
    BOOL keep_aspect = TRUE, bicubic = FALSE;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx    = app->screen->WBorLeft + 12;
    int32_t sy    = top_off + 16;
    int32_t pre_y = sy + 24;
    int32_t wh_y  = pre_y + 38;
    int32_t opt_y = wh_y + 26;
    int32_t by    = opt_y + 28;
    int32_t ww    = lx + 252 + app->screen->WBorRight + 12;
    int32_t wh    = by + 34;

    struct Gadget *glist = NULL;
    struct Gadget *gad = CreateContext(&glist);
    if (!gad) { layer_geom_free(&bak); return; }

    struct NewGadget ng;
    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;
    ng.ng_TopEdge    = wh_y;
    ng.ng_Width      = 118;
    ng.ng_Height     = 18;
    ng.ng_GadgetText = NULL;

    ng.ng_LeftEdge = lx;
    ng.ng_GadgetID = 1;
    struct Gadget *g_w = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, cur_w, GTIN_MaxChars, 4, TAG_DONE);
    gad = g_w;

    ng.ng_LeftEdge = lx + 132;
    ng.ng_GadgetID = 2;
    struct Gadget *g_h = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, cur_h, GTIN_MaxChars, 4, TAG_DONE);
    if (!g_h) { FreeGadgets(glist); layer_geom_free(&bak); return; }

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         app->screen->Width - ww - 16,
        WA_Top,          app->screen->Height - wh - 16,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Scale Active Layer",
        WA_Gadgets,      (ULONG)glist,
        WA_Flags,        WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                         WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_MOUSEBUTTONS |
                         IDCMP_MOUSEMOVE | IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { FreeGadgets(glist); layer_geom_free(&bak); return; }

    draw_scale_layer_dlg(dlg, glist, lx, sy, pre_y, wh_y, opt_y, by, cur_pct, keep_aspect, bicubic);

    BOOL dragging = FALSE, apply_preview = FALSE, ok = FALSE, done = FALSE;
    while (!done) {
        if (apply_preview) {
            layer_geom_restore(doc, act, &bak);
            if (cur_w != orig_w || cur_h != orig_h) {
                int32_t sp = doc->undo_pos, sc = doc->undo_count;
                aim_transform_scale_layer(doc, doc->active_layer, cur_w, cur_h, bicubic != FALSE);
                if (doc->undo_pos > sp) { doc->undo_pos = sp; doc->undo_count = sc; }
            }
            amiga_canvas_flush_dirty(app);
            apply_preview = FALSE;
        }

        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            APTR iaddr = imsg->IAddress;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_CLOSEWINDOW) {
                done = TRUE;
            } else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(dlg); GT_EndRefresh(dlg, TRUE);
                draw_scale_layer_dlg(dlg, glist, lx, sy, pre_y, wh_y, opt_y, by, cur_pct, keep_aspect, bicubic);
            } else if (cl == IDCMP_GADGETUP) {
                if (iaddr == g_w) {
                    int32_t nw = (int32_t)((struct StringInfo *)g_w->SpecialInfo)->LongInt;
                    if (nw < 2) nw = 2;
                    if (nw > 4096) nw = 4096;
                    cur_w = nw;
                    if (keep_aspect && orig_w > 0) {
                        cur_h = (int32_t)(((int64_t)cur_w * orig_h + orig_w / 2) / orig_w);
                        if (cur_h < 2) cur_h = 2;
                        if (cur_h > 4096) cur_h = 4096;
                        GT_SetGadgetAttrs(g_h, dlg, NULL, GTIN_Number, cur_h, TAG_DONE);
                    }
                    cur_pct = (orig_w > 0) ? ((cur_w * 100 + orig_w / 2) / orig_w) : 100;
                    char lbl[48];
                    snprintf(lbl, sizeof(lbl), "Layer Scale: %ld%%", (long)cur_pct);
                    dlg_slider(dlg->RPort, lx, sy, 252, lbl, cur_pct, 10, 300);
                    apply_preview = TRUE;
                } else if (iaddr == g_h) {
                    int32_t nh = (int32_t)((struct StringInfo *)g_h->SpecialInfo)->LongInt;
                    if (nh < 2) nh = 2;
                    if (nh > 4096) nh = 4096;
                    cur_h = nh;
                    if (keep_aspect && orig_h > 0) {
                        cur_w = (int32_t)(((int64_t)cur_h * orig_w + orig_h / 2) / orig_h);
                        if (cur_w < 2) cur_w = 2;
                        if (cur_w > 4096) cur_w = 4096;
                        GT_SetGadgetAttrs(g_w, dlg, NULL, GTIN_Number, cur_w, TAG_DONE);
                    }
                    cur_pct = (orig_h > 0) ? ((cur_h * 100 + orig_h / 2) / orig_h) : 100;
                    char lbl[48];
                    snprintf(lbl, sizeof(lbl), "Layer Scale: %ld%%", (long)cur_pct);
                    dlg_slider(dlg->RPort, lx, sy, 252, lbl, cur_pct, 10, 300);
                    apply_preview = TRUE;
                }
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (mx >= lx && mx < lx + 252 && my >= sy - 4 && my <= sy + 18) {
                        dragging = TRUE;
                        cur_pct = dlg_slider_at(mx, lx, 252, 10, 300);
                        cur_w = (orig_w * cur_pct + 50) / 100; if (cur_w < 2) cur_w = 2;
                        cur_h = (orig_h * cur_pct + 50) / 100; if (cur_h < 2) cur_h = 2;
                        GT_SetGadgetAttrs(g_w, dlg, NULL, GTIN_Number, cur_w, TAG_DONE);
                        GT_SetGadgetAttrs(g_h, dlg, NULL, GTIN_Number, cur_h, TAG_DONE);
                        char lbl[48];
                        snprintf(lbl, sizeof(lbl), "Layer Scale: %ld%%", (long)cur_pct);
                        dlg_slider(dlg->RPort, lx, sy, 252, lbl, cur_pct, 10, 300);
                    } else if (my >= pre_y && my < pre_y + 19 && mx >= lx && mx < lx + 252) {
                        int idx = (mx - lx) / 42;
                        if (idx == 0) cur_pct -= 10;
                        else if (idx == 1) cur_pct += 10;
                        else if (idx == 2) cur_pct = 50;
                        else if (idx == 3) cur_pct = 100;
                        else if (idx == 4) cur_pct = 150;
                        else if (idx == 5) cur_pct = 200;
                        if (cur_pct < 10)  cur_pct = 10;
                        if (cur_pct > 300) cur_pct = 300;
                        cur_w = (orig_w * cur_pct + 50) / 100; if (cur_w < 2) cur_w = 2;
                        cur_h = (orig_h * cur_pct + 50) / 100; if (cur_h < 2) cur_h = 2;
                        GT_SetGadgetAttrs(g_w, dlg, NULL, GTIN_Number, cur_w, TAG_DONE);
                        GT_SetGadgetAttrs(g_h, dlg, NULL, GTIN_Number, cur_h, TAG_DONE);
                        char lbl[48];
                        snprintf(lbl, sizeof(lbl), "Layer Scale: %ld%%", (long)cur_pct);
                        dlg_slider(dlg->RPort, lx, sy, 252, lbl, cur_pct, 10, 300);
                        apply_preview = TRUE;
                    } else if (my >= opt_y && my < opt_y + 19) {
                        if (mx >= lx && mx < lx + 118) {
                            keep_aspect = !keep_aspect;
                            draw_scale_layer_dlg(dlg, glist, lx, sy, pre_y, wh_y, opt_y, by, cur_pct, keep_aspect, bicubic);
                        } else if (mx >= lx + 124 && mx < lx + 186 && bicubic) {
                            bicubic = FALSE;
                            draw_scale_layer_dlg(dlg, glist, lx, sy, pre_y, wh_y, opt_y, by, cur_pct, keep_aspect, bicubic);
                            apply_preview = TRUE;
                        } else if (mx >= lx + 190 && mx < lx + 252 && !bicubic) {
                            bicubic = TRUE;
                            draw_scale_layer_dlg(dlg, glist, lx, sy, pre_y, wh_y, opt_y, by, cur_pct, keep_aspect, bicubic);
                            apply_preview = TRUE;
                        }
                    } else if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 120) {
                            int32_t nw = read_int_gadget(g_w);
                            int32_t nh = read_int_gadget(g_h);
                            if (nw != cur_w && nh == cur_h && keep_aspect && orig_w > 0) {
                                nh = (int32_t)(((int64_t)nw * orig_h + orig_w / 2) / orig_w);
                            } else if (nh != cur_h && nw == cur_w && keep_aspect && orig_h > 0) {
                                nw = (int32_t)(((int64_t)nh * orig_w + orig_h / 2) / orig_h);
                            }
                            if (nw >= 2 && nw <= 4096) cur_w = nw;
                            if (nh >= 2 && nh <= 4096) cur_h = nh;
                            ok = TRUE; done = TRUE;
                        } else if (mx >= lx + 132 && mx < lx + 252) {
                            done = TRUE;
                        }
                    }
                } else if (code == SELECTUP && dragging) {
                    dragging = FALSE;
                    apply_preview = TRUE;
                }
            } else if (cl == IDCMP_MOUSEMOVE && dragging) {
                int32_t np = dlg_slider_at(mx, lx, 252, 10, 300);
                if (np != cur_pct) {
                    cur_pct = np;
                    cur_w = (orig_w * cur_pct + 50) / 100; if (cur_w < 2) cur_w = 2;
                    cur_h = (orig_h * cur_pct + 50) / 100; if (cur_h < 2) cur_h = 2;
                    GT_SetGadgetAttrs(g_w, dlg, NULL, GTIN_Number, cur_w, TAG_DONE);
                    GT_SetGadgetAttrs(g_h, dlg, NULL, GTIN_Number, cur_h, TAG_DONE);
                    char lbl[48];
                    snprintf(lbl, sizeof(lbl), "Layer Scale: %ld%%", (long)cur_pct);
                    dlg_slider(dlg->RPort, lx, sy, 252, lbl, cur_pct, 10, 300);
                }
            }
        }
    }

    CloseWindow(dlg);
    FreeGadgets(glist);
    layer_geom_restore(doc, act, &bak);
    layer_geom_free(&bak);

    if (ok && (cur_w != orig_w || cur_h != orig_h)) {
        amiga_busy_begin(app, NULL, "Scaling layer...");
        aim_transform_scale_layer(doc, doc->active_layer, cur_w, cur_h, bicubic != FALSE);
        if (app->macro_rec.active) {
            aim_macro_recordf(&app->macro_rec, "SCALELAYER %ld %ld", (long)cur_w, (long)cur_h);
        }
        amiga_panels_sync_layers(app);
        amiga_canvas_flush_dirty(app);
        amiga_busy_end(app, NULL);
    } else {
        amiga_canvas_flush_dirty(app);
    }
}

/* ---------- 3. Arbitrary Resize Image Dialog ---------- */
static void draw_resize_image_dlg(struct Window *dlg, struct Gadget *glist,
                                  int32_t lx, int32_t info_y, int32_t pre_y,
                                  int32_t wh_y, int32_t opt_y, int32_t by,
                                  int32_t orig_w, int32_t orig_h,
                                  BOOL keep_aspect, BOOL bicubic) {
    dlg_fill_bg(dlg);
    char info[48];
    snprintf(info, sizeof(info), "Current Image: %ld x %ld px", (long)orig_w, (long)orig_h);
    dlg_label(dlg->RPort, lx, info_y, info);

    static const char *plbls[5] = { "50%", "75%", "100%", "150%", "200%" };
    for (int i = 0; i < 5; i++) {
        dlg_button(dlg->RPort, lx + i * 51, pre_y, 48, 19, plbls[i], FALSE);
    }

    dlg_label(dlg->RPort, lx,       wh_y - 3, "New Width (px)");
    dlg_label(dlg->RPort, lx + 132, wh_y - 3, "New Height (px)");

    dlg_checkbox(dlg->RPort, lx, opt_y + 2, "Keep Aspect", keep_aspect);
    dlg_button(dlg->RPort, lx + 124, opt_y, 62, 19, "Bilin", !bicubic);
    dlg_button(dlg->RPort, lx + 190, opt_y, 62, 19, "Bicub", bicubic);

    dlg_button(dlg->RPort, lx,       by, 120, 22, "Resize", TRUE);
    dlg_button(dlg->RPort, lx + 132, by, 120, 22, "Cancel", FALSE);

    if (glist) {
        RefreshGList(glist, dlg, NULL, -1);
        GT_RefreshWindow(dlg, NULL);
    }
}

void amiga_dialog_resize_image(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;

    int32_t orig_w = doc->width, orig_h = doc->height;
    int32_t cur_w = orig_w, cur_h = orig_h;
    BOOL keep_aspect = TRUE, bicubic = TRUE;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx     = app->screen->WBorLeft + 12;
    int32_t info_y = top_off + 10;
    int32_t pre_y  = info_y + 10;
    int32_t wh_y   = pre_y + 38;
    int32_t opt_y  = wh_y + 26;
    int32_t by     = opt_y + 28;
    int32_t ww     = lx + 252 + app->screen->WBorRight + 12;
    int32_t wh     = by + 34;

    struct Gadget *glist = NULL;
    struct Gadget *gad = CreateContext(&glist);
    if (!gad) return;

    struct NewGadget ng;
    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;
    ng.ng_TopEdge    = wh_y;
    ng.ng_Width      = 118;
    ng.ng_Height     = 18;
    ng.ng_GadgetText = NULL;

    ng.ng_LeftEdge = lx;
    ng.ng_GadgetID = 1;
    struct Gadget *g_w = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, cur_w, GTIN_MaxChars, 4, TAG_DONE);
    gad = g_w;

    ng.ng_LeftEdge = lx + 132;
    ng.ng_GadgetID = 2;
    struct Gadget *g_h = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, cur_h, GTIN_MaxChars, 4, TAG_DONE);
    if (!g_h) { FreeGadgets(glist); return; }

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         (app->screen->Width - ww) / 2,
        WA_Top,          (app->screen->Height - wh) / 2,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Resize Image",
        WA_Gadgets,      (ULONG)glist,
        WA_Flags,        WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_MOUSEBUTTONS |
                         IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { FreeGadgets(glist); return; }

    draw_resize_image_dlg(dlg, glist, lx, info_y, pre_y, wh_y, opt_y, by, orig_w, orig_h, keep_aspect, bicubic);

    BOOL ok = FALSE, done = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            APTR iaddr = imsg->IAddress;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_CLOSEWINDOW) {
                done = TRUE;
            } else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(dlg); GT_EndRefresh(dlg, TRUE);
                draw_resize_image_dlg(dlg, glist, lx, info_y, pre_y, wh_y, opt_y, by, orig_w, orig_h, keep_aspect, bicubic);
            } else if (cl == IDCMP_GADGETUP) {
                if (iaddr == g_w) {
                    int32_t nw = (int32_t)((struct StringInfo *)g_w->SpecialInfo)->LongInt;
                    if (nw < 16) nw = 16;
                    if (nw > 2048) nw = 2048;
                    cur_w = nw;
                    if (keep_aspect && orig_w > 0) {
                        cur_h = (int32_t)(((int64_t)cur_w * orig_h + orig_w / 2) / orig_w);
                        if (cur_h < 16) cur_h = 16;
                        if (cur_h > 2048) cur_h = 2048;
                        GT_SetGadgetAttrs(g_h, dlg, NULL, GTIN_Number, cur_h, TAG_DONE);
                    }
                } else if (iaddr == g_h) {
                    int32_t nh = (int32_t)((struct StringInfo *)g_h->SpecialInfo)->LongInt;
                    if (nh < 16) nh = 16;
                    if (nh > 2048) nh = 2048;
                    cur_h = nh;
                    if (keep_aspect && orig_h > 0) {
                        cur_w = (int32_t)(((int64_t)cur_h * orig_w + orig_h / 2) / orig_h);
                        if (cur_w < 16) cur_w = 16;
                        if (cur_w > 2048) cur_w = 2048;
                        GT_SetGadgetAttrs(g_w, dlg, NULL, GTIN_Number, cur_w, TAG_DONE);
                    }
                }
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                if (my >= pre_y && my < pre_y + 19 && mx >= lx && mx < lx + 252) {
                    static const int32_t pcts[5] = { 50, 75, 100, 150, 200 };
                    int idx = (mx - lx) / 51;
                    if (idx >= 0 && idx < 5) {
                        cur_w = (orig_w * pcts[idx] + 50) / 100;
                        cur_h = (orig_h * pcts[idx] + 50) / 100;
                        if (cur_w < 16) cur_w = 16;
                        if (cur_h < 16) cur_h = 16;
                        if (cur_w > 2048) cur_w = 2048;
                        if (cur_h > 2048) cur_h = 2048;
                        GT_SetGadgetAttrs(g_w, dlg, NULL, GTIN_Number, cur_w, TAG_DONE);
                        GT_SetGadgetAttrs(g_h, dlg, NULL, GTIN_Number, cur_h, TAG_DONE);
                    }
                } else if (my >= opt_y && my < opt_y + 19) {
                    if (mx >= lx && mx < lx + 118) {
                        keep_aspect = !keep_aspect;
                        draw_resize_image_dlg(dlg, glist, lx, info_y, pre_y, wh_y, opt_y, by, orig_w, orig_h, keep_aspect, bicubic);
                    } else if (mx >= lx + 124 && mx < lx + 186) {
                        bicubic = FALSE;
                        draw_resize_image_dlg(dlg, glist, lx, info_y, pre_y, wh_y, opt_y, by, orig_w, orig_h, keep_aspect, bicubic);
                    } else if (mx >= lx + 190 && mx < lx + 252) {
                        bicubic = TRUE;
                        draw_resize_image_dlg(dlg, glist, lx, info_y, pre_y, wh_y, opt_y, by, orig_w, orig_h, keep_aspect, bicubic);
                    }
                } else if (my >= by && my < by + 22) {
                    if (mx >= lx && mx < lx + 120) {
                        int32_t nw = read_int_gadget(g_w);
                        int32_t nh = read_int_gadget(g_h);
                        if (nw != cur_w && nh == cur_h && keep_aspect && orig_w > 0) {
                            nh = (int32_t)(((int64_t)nw * orig_h + orig_w / 2) / orig_w);
                        } else if (nh != cur_h && nw == cur_w && keep_aspect && orig_h > 0) {
                            nw = (int32_t)(((int64_t)nh * orig_w + orig_h / 2) / orig_h);
                        }
                        if (nw >= 16 && nw <= 2048) cur_w = nw;
                        if (nh >= 16 && nh <= 2048) cur_h = nh;
                        ok = TRUE; done = TRUE;
                    } else if (mx >= lx + 132 && mx < lx + 252) {
                        done = TRUE;
                    }
                }
            }
        }
    }

    CloseWindow(dlg);
    FreeGadgets(glist);

    if (ok && (cur_w != orig_w || cur_h != orig_h)) {
        amiga_busy_begin(app, NULL, "Resizing image...");
        bool res = bicubic ? aim_transform_resize_image_bicubic(doc, cur_w, cur_h)
                           : aim_transform_resize_image(doc, cur_w, cur_h);
        if (res) {
            if (app->macro_rec.active) {
                aim_macro_recordf(&app->macro_rec, "RESIZE %ld %ld%s",
                                  (long)cur_w, (long)cur_h, bicubic ? " BICUBIC" : "");
            }
            amiga_panels_sync_layers(app);
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_update_title(app);
            amiga_canvas_redraw_all(app);
        }
        amiga_busy_end(app, NULL);
    }
}


/* ==================== Color to Alpha Dialog (GIMP-style) ==================== */

static void draw_c2a_dialog(struct Window *dlg, int32_t lx, int32_t col_y,
                            int32_t sy, int32_t by, AimPixel key_col,
                            int32_t col_preset, int32_t trans_t, int32_t opaq_t) {
    dlg_fill_bg(dlg);
    dlg_label(dlg->RPort, lx, col_y - 4, "Key Color to Make Transparent");

    /* Live key color swatch */
    ULONG col32 = 0xFF000000UL | ((ULONG)key_col.r << 16) | ((ULONG)key_col.g << 8) | (ULONG)key_col.b;
    FillPixelArray(dlg->RPort, (UWORD)lx, (UWORD)col_y, 44, 20, AIM_UI_CTRL_LO);
    FillPixelArray(dlg->RPort, (UWORD)(lx + 1), (UWORD)(col_y + 1), 42, 18, col32);

    dlg_button(dlg->RPort, lx + 52,  col_y, 58, 20, "FG",    col_preset == 0);
    dlg_button(dlg->RPort, lx + 114, col_y, 60, 20, "White", col_preset == 1);
    dlg_button(dlg->RPort, lx + 178, col_y, 62, 20, "Black", col_preset == 2);

    char lbl[48];
    snprintf(lbl, sizeof(lbl), "Transparency Thresh: %ld", (long)trans_t);
    dlg_slider(dlg->RPort, lx, sy, 240, lbl, trans_t, 0, 254);

    snprintf(lbl, sizeof(lbl), "Opacity Thresh: %ld", (long)opaq_t);
    dlg_slider(dlg->RPort, lx, sy + 36, 240, lbl, opaq_t, 1, 255);

    dlg_button(dlg->RPort, lx,       by, 114, 22, "Apply",  TRUE);
    dlg_button(dlg->RPort, lx + 126, by, 114, 22, "Cancel", FALSE);
}

void amiga_dialog_color_to_alpha(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    size_t nb = 0;
    AimPixel *backup = backup_active_layer(doc, &nb);
    if (!backup) return;

    AimPixel key_col = aim_rgba(255, 255, 255, 255);
    int32_t col_preset = 1; /* Default White (classic GIMP default) */
    int32_t trans_t = 0, opaq_t = 255;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx    = app->screen->WBorLeft + 12;
    int32_t col_y = top_off + 12;
    int32_t sy    = col_y + 42;
    int32_t by    = sy + 78;
    int32_t ww    = lx + 240 + app->screen->WBorRight + 12;
    int32_t wh    = by + 34;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         app->screen->Width - ww - 16,
        WA_Top,          app->screen->Height - wh - 16,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Color to Alpha",
        WA_Flags,        WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                         WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                         IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { free(backup); return; }

    draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);

    FilterDraftPreview dp;
    draft_preview_init(&dp, doc, backup);

    int32_t drag_idx = -1;
    BOOL apply_preview = TRUE, apply_draft = FALSE, ok = FALSE, done = FALSE;
    while (!done) {
        if (apply_preview) {
            restore_active_layer(doc, backup, nb);
            int32_t sp = doc->undo_pos, sc = doc->undo_count;
            aim_filter_color_to_alpha(doc, key_col, (uint8_t)trans_t, (uint8_t)opaq_t);
            if (doc->undo_pos > sp) { doc->undo_pos = sp; doc->undo_count = sc; }
            amiga_canvas_flush_dirty(app);
            apply_preview = FALSE;
            apply_draft = FALSE;
        } else if (apply_draft && dp.active) {
            memcpy(dp.draft_doc->layers[0]->pixels, dp.draft_backup,
                   (size_t)dp.dw * (size_t)dp.dh * sizeof(AimPixel));
            aim_filter_color_to_alpha(dp.draft_doc, key_col, (uint8_t)trans_t, (uint8_t)opaq_t);
            dp.draft_doc->undo_pos = 0;
            dp.draft_doc->undo_count = 0;
            draft_preview_upscale_to_layer(&dp, doc, backup);
            amiga_canvas_flush_dirty(app);
            apply_draft = FALSE;
        }

        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (my >= col_y && my < col_y + 20) {
                        if (mx >= lx + 52 && mx < lx + 110) {
                            col_preset = 0; key_col = app->editor.fg_color;
                            draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);
                            apply_preview = TRUE;
                        } else if (mx >= lx + 114 && mx < lx + 174) {
                            col_preset = 1; key_col = aim_rgba(255, 255, 255, 255);
                            draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);
                            apply_preview = TRUE;
                        } else if (mx >= lx + 178 && mx < lx + 240) {
                            col_preset = 2; key_col = aim_rgba(0, 0, 0, 255);
                            draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);
                            apply_preview = TRUE;
                        }
                    } else if (mx >= lx && mx < lx + 240 && my >= sy - 4 && my <= sy + 18) {
                        drag_idx = 0;
                        trans_t = dlg_slider_at(mx, lx, 240, 0, 254);
                        if (trans_t >= opaq_t) opaq_t = trans_t + 1;
                        draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);
                        if (app->prefs.live_drag_preview) {
                            if (dp.active) apply_draft = TRUE;
                            else apply_preview = TRUE;
                        }
                    } else if (mx >= lx && mx < lx + 240 && my >= sy + 32 && my <= sy + 54) {
                        drag_idx = 1;
                        opaq_t = dlg_slider_at(mx, lx, 240, 1, 255);
                        if (opaq_t <= trans_t) trans_t = opaq_t - 1;
                        draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);
                        if (app->prefs.live_drag_preview) {
                            if (dp.active) apply_draft = TRUE;
                            else apply_preview = TRUE;
                        }
                    } else if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 114) { ok = TRUE; done = TRUE; }
                        else if (mx >= lx + 126 && mx < lx + 240) { done = TRUE; }
                    }
                } else if (code == SELECTUP && drag_idx >= 0) {
                    drag_idx = -1;
                    apply_preview = TRUE;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_idx >= 0) {
                if (drag_idx == 0) {
                    int32_t nv = dlg_slider_at(mx, lx, 240, 0, 254);
                    if (nv != trans_t) {
                        trans_t = nv;
                        if (trans_t >= opaq_t) opaq_t = trans_t + 1;
                        draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);
                        if (app->prefs.live_drag_preview) {
                            if (dp.active) apply_draft = TRUE;
                            else apply_preview = TRUE;
                        }
                    }
                } else if (drag_idx == 1) {
                    int32_t nv = dlg_slider_at(mx, lx, 240, 1, 255);
                    if (nv != opaq_t) {
                        opaq_t = nv;
                        if (opaq_t <= trans_t) trans_t = opaq_t - 1;
                        draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);
                        if (app->prefs.live_drag_preview) {
                            if (dp.active) apply_draft = TRUE;
                            else apply_preview = TRUE;
                        }
                    }
                }
            }
        }
    }

    draft_preview_free(&dp);
    CloseWindow(dlg);
    restore_active_layer(doc, backup, nb);
    free(backup);

    if (ok) {
        aim_filter_color_to_alpha(doc, key_col, (uint8_t)trans_t, (uint8_t)opaq_t);
        if (app->macro_rec.active) {
            aim_macro_recordf(&app->macro_rec, "COLORTOALPHA %u %u %u %ld %ld",
                              (unsigned)key_col.r, (unsigned)key_col.g, (unsigned)key_col.b,
                              (long)trans_t, (long)opaq_t);
        }
        amiga_panels_sync_layers(app);
    }
    amiga_canvas_flush_dirty(app);
}

/* ==================== Drop Shadow Dialog (Unified Dark) ==================== */

static void draw_drop_shadow_dlg(struct Window *dlg, int32_t lx, int32_t sy,
                                 int32_t opt_y, int32_t by,
                                 const int32_t vals[4], BOOL use_fg, BOOL new_layer) {
    dlg_fill_bg(dlg);
    char lbl[48];
    snprintf(lbl, sizeof(lbl), "Offset X: %+ld px", (long)vals[0]);
    dlg_slider(dlg->RPort, lx, sy, 240, lbl, vals[0], -48, 48);

    snprintf(lbl, sizeof(lbl), "Offset Y: %+ld px", (long)vals[1]);
    dlg_slider(dlg->RPort, lx, sy + 36, 240, lbl, vals[1], -48, 48);

    snprintf(lbl, sizeof(lbl), "Blur Radius: %ld.%ld px", (long)(vals[2] / 2), (long)((vals[2] & 1) ? 5 : 0));
    dlg_slider(dlg->RPort, lx, sy + 72, 240, lbl, vals[2], 0, 20);

    snprintf(lbl, sizeof(lbl), "Shadow Opacity: %ld%%", (long)vals[3]);
    dlg_slider(dlg->RPort, lx, sy + 108, 240, lbl, vals[3], 5, 100);

    dlg_button(dlg->RPort, lx,      opt_y, 58, 19, "Black", !use_fg);
    dlg_button(dlg->RPort, lx + 62, opt_y, 58, 19, "FG Col", use_fg);
    dlg_checkbox(dlg->RPort, lx + 128, opt_y + 2, "New Layer", new_layer);

    dlg_button(dlg->RPort, lx,       by, 114, 22, "Apply",  TRUE);
    dlg_button(dlg->RPort, lx + 126, by, 114, 22, "Cancel", FALSE);
}

void amiga_dialog_drop_shadow(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    size_t nb = 0;
    AimPixel *backup = backup_active_layer(doc, &nb);
    if (!backup) return;

    int32_t vals[4] = { 6, 6, 6, 65 }; /* off_x, off_y, blur_half_px, opacity_pct */
    static const int32_t smin[4] = { -48, -48, 0,   5 };
    static const int32_t smax[4] = {  48,  48, 20, 100 };
    BOOL use_fg = FALSE, new_layer = TRUE;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx    = app->screen->WBorLeft + 12;
    int32_t sy    = top_off + 16;
    int32_t opt_y = sy + 144;
    int32_t by    = opt_y + 28;
    int32_t ww    = lx + 240 + app->screen->WBorRight + 12;
    int32_t wh    = by + 34;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         app->screen->Width - ww - 16,
        WA_Top,          app->screen->Height - wh - 16,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Drop Shadow",
        WA_Flags,        WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                         WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                         IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { free(backup); return; }

    draw_drop_shadow_dlg(dlg, lx, sy, opt_y, by, vals, use_fg, new_layer);

    int32_t drag_idx = -1;
    BOOL apply_preview = TRUE, ok = FALSE, done = FALSE;
    while (!done) {
        if (apply_preview) {
            amiga_busy_begin(app, dlg, "Drop Shadow...");
            restore_active_layer(doc, backup, nb);
            int32_t sp = doc->undo_pos, sc = doc->undo_count;
            AimPixel sh_col = use_fg ? app->editor.fg_color : aim_rgba(0, 0, 0, 255);
            uint8_t op = (uint8_t)((vals[3] * 255) / 100);
            /* Preview cleanly in-place without mutating layer count */
            aim_filter_drop_shadow(doc, vals[0], vals[1], vals[2] * 128, op, sh_col, false);
            if (doc->undo_pos > sp) { doc->undo_pos = sp; doc->undo_count = sc; }
            amiga_canvas_flush_dirty(app);
            amiga_busy_end(app, dlg);
            apply_preview = FALSE;
        }

        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_drop_shadow_dlg(dlg, lx, sy, opt_y, by, vals, use_fg, new_layer);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    for (int i = 0; i < 4; i++) {
                        int32_t y0 = sy + i * 36;
                        if (mx >= lx && mx < lx + 240 && my >= y0 - 4 && my <= y0 + 18) {
                            drag_idx = i;
                            vals[i] = dlg_slider_at(mx, lx, 240, smin[i], smax[i]);
                            draw_drop_shadow_dlg(dlg, lx, sy, opt_y, by, vals, use_fg, new_layer);
                            break;
                        }
                    }
                    if (my >= opt_y && my < opt_y + 20) {
                        if (mx >= lx && mx < lx + 58) {
                            use_fg = FALSE;
                            draw_drop_shadow_dlg(dlg, lx, sy, opt_y, by, vals, use_fg, new_layer);
                            apply_preview = TRUE;
                        } else if (mx >= lx + 62 && mx < lx + 120) {
                            use_fg = TRUE;
                            draw_drop_shadow_dlg(dlg, lx, sy, opt_y, by, vals, use_fg, new_layer);
                            apply_preview = TRUE;
                        } else if (mx >= lx + 128 && mx < lx + 240) {
                            new_layer = !new_layer;
                            draw_drop_shadow_dlg(dlg, lx, sy, opt_y, by, vals, use_fg, new_layer);
                        }
                    } else if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 114) { ok = TRUE; done = TRUE; }
                        else if (mx >= lx + 126 && mx < lx + 240) { done = TRUE; }
                    }
                } else if (code == SELECTUP && drag_idx >= 0) {
                    drag_idx = -1;
                    apply_preview = TRUE;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_idx >= 0) {
                int32_t nv = dlg_slider_at(mx, lx, 240, smin[drag_idx], smax[drag_idx]);
                if (nv != vals[drag_idx]) {
                    vals[drag_idx] = nv;
                    draw_drop_shadow_dlg(dlg, lx, sy, opt_y, by, vals, use_fg, new_layer);
                }
            }
        }
    }

    CloseWindow(dlg);
    restore_active_layer(doc, backup, nb);
    free(backup);

    if (ok) {
        amiga_busy_begin(app, NULL, "Applying Drop Shadow...");
        AimPixel sh_col = use_fg ? app->editor.fg_color : aim_rgba(0, 0, 0, 255);
        uint8_t op = (uint8_t)((vals[3] * 255) / 100);
        aim_filter_drop_shadow(doc, vals[0], vals[1], vals[2] * 128, op, sh_col, new_layer != FALSE);
        if (app->macro_rec.active) {
            aim_macro_recordf(&app->macro_rec, "DROPSHADOW %ld %ld %ld.%d %u %u %u %u %s",
                              (long)vals[0], (long)vals[1],
                              (long)(vals[2] / 2), (vals[2] & 1) ? 5 : 0, (unsigned)op,
                              (unsigned)sh_col.r, (unsigned)sh_col.g, (unsigned)sh_col.b,
                              new_layer ? "NEWLAYER" : "INPLACE");
        }
        amiga_panels_sync_layers(app);
        amiga_canvas_flush_dirty(app);
        amiga_busy_end(app, NULL);
    } else {
        amiga_canvas_flush_dirty(app);
    }
}

/* ==================== Brush Dynamics Dialog (Module 2) ==================== */

static AimPixel g_bdyn_prev[40 * 40];

static void draw_brush_dyn_dlg(struct Window *dlg, AimBrush *b,
                               int32_t lx, int32_t sy, int32_t by) {
    dlg_fill_bg(dlg);
    struct RastPort *rp = dlg->RPort;

    /* Live 40x40 brush preview + summary */
    aim_brush_render_preview(b, g_bdyn_prev, 40, aim_rgba(232, 236, 246, 255));
    WritePixelArray((APTR)g_bdyn_prev, 0, 0, (UWORD)(40 * sizeof(AimPixel)),
                    rp, (UWORD)lx, (UWORD)(dlg->BorderTop + 8), 40, 40, RECTFMT_RGBA);

    char hdr[48];
    const char *sname = (b->shape == AIM_BRUSH_CUSTOM && b->custom_name[0])
                        ? b->custom_name : aim_brush_shape_name(b->shape);
    snprintf(hdr, sizeof(hdr), "Tip: %.20s", sname);
    dlg_label(rp, lx + 48, dlg->BorderTop + 22, hdr);
    snprintf(hdr, sizeof(hdr), "Size %ldpx | Rot %ld deg", (long)b->diameter, (long)b->rotation_deg);
    dlg_label(rp, lx + 48, dlg->BorderTop + 38, hdr);

    char lbl[48];
    snprintf(lbl, sizeof(lbl), "Spacing: %ld%%", (long)b->spacing_pct);
    dlg_slider(rp, lx, sy +   0, 240, lbl, b->spacing_pct, 10, 200);
    snprintf(lbl, sizeof(lbl), "Rotation: %ld deg", (long)b->rotation_deg);
    dlg_slider(rp, lx, sy +  34, 240, lbl, b->rotation_deg, 0, 359);
    snprintf(lbl, sizeof(lbl), "Scatter: %ld%%", (long)b->scatter_pct);
    dlg_slider(rp, lx, sy +  68, 240, lbl, b->scatter_pct, 0, 100);
    snprintf(lbl, sizeof(lbl), "Angle Jitter: %ld%%", (long)b->angle_jitter);
    dlg_slider(rp, lx, sy + 102, 240, lbl, b->angle_jitter, 0, 100);
    snprintf(lbl, sizeof(lbl), "Size Jitter: %ld%%", (long)b->size_jitter);
    dlg_slider(rp, lx, sy + 136, 240, lbl, b->size_jitter, 0, 100);
    snprintf(lbl, sizeof(lbl), "Opacity Jitter: %ld%%", (long)b->opacity_jitter);
    dlg_slider(rp, lx, sy + 170, 240, lbl, b->opacity_jitter, 0, 100);

    dlg_button(rp, lx, by - 52, 240, 20,
               b->pixel_perfect ? "Pixel-Perfect (1px): ON" : "Pixel-Perfect (1px): OFF",
               b->pixel_perfect);
    dlg_button(rp, lx, by - 28, 240, 20,
               b->pattern_dither ? "Bayer 4x4 Dither: ON" : "Bayer 4x4 Dither: OFF",
               b->pattern_dither);

    dlg_button(rp, lx,       by, 74, 22, "Reset",  FALSE);
    dlg_button(rp, lx + 83,  by, 74, 22, "OK",     TRUE);
    dlg_button(rp, lx + 166, by, 74, 22, "Cancel", FALSE);
}

void amiga_dialog_brush_dynamics(AmigaApp *app) {
    if (!app) return;
    AimBrush *b = &app->editor.brush;
    int32_t orig_sp = b->spacing_pct, orig_rot = b->rotation_deg;
    uint8_t orig_sc = b->scatter_pct, orig_aj = b->angle_jitter;
    uint8_t orig_sj = b->size_jitter, orig_oj = b->opacity_jitter;
    bool    orig_pp = b->pixel_perfect, orig_pd = b->pattern_dither;

    int32_t ww = 268;
    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 6;
    int32_t wh = top_off + 360;
    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,   (app->screen->Width - ww) / 2,
        WA_Top,    (app->screen->Height - wh) / 2,
        WA_Width,  ww,
        WA_Height, wh,
        WA_Title,  (ULONG)"Brush Dynamics",
        WA_Flags,  WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                   WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,  IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                   IDCMP_MOUSEMOVE | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) return;

    int32_t lx = dlg->BorderLeft + 10;
    int32_t sy = dlg->BorderTop + 68;
    int32_t by = sy + 254;
    draw_brush_dyn_dlg(dlg, b, lx, sy, by);

    BOOL ok = FALSE, done = FALSE;
    int32_t drag_idx = -1;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_brush_dyn_dlg(dlg, b, lx, sy, by);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    static const int32_t smin[6] = {  10,   0,   0,   0,   0,   0 };
                    static const int32_t smax[6] = { 200, 359, 100, 100, 100, 100 };
                    for (int i = 0; i < 6; i++) {
                        int32_t y0 = sy + i * 34;
                        if (mx >= lx && mx < lx + 240 && my >= y0 - 4 && my <= y0 + 18) {
                            drag_idx = i;
                            int32_t v = dlg_slider_at(mx, lx, 240, smin[i], smax[i]);
                            if (i == 0) b->spacing_pct    = v;
                            else if (i == 1) b->rotation_deg   = v;
                            else if (i == 2) b->scatter_pct    = (uint8_t)v;
                            else if (i == 3) b->angle_jitter   = (uint8_t)v;
                            else if (i == 4) b->size_jitter    = (uint8_t)v;
                            else if (i == 5) b->opacity_jitter = (uint8_t)v;
                            draw_brush_dyn_dlg(dlg, b, lx, sy, by);
                            break;
                        }
                    }
                    if (mx >= lx && mx < lx + 240 && my >= by - 52 && my < by - 32) {
                        b->pixel_perfect = !b->pixel_perfect;
                        draw_brush_dyn_dlg(dlg, b, lx, sy, by);
                    } else if (mx >= lx && mx < lx + 240 && my >= by - 28 && my < by - 8) {
                        b->pattern_dither = !b->pattern_dither;
                        draw_brush_dyn_dlg(dlg, b, lx, sy, by);
                    }
                    if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 74) {
                            b->spacing_pct = 20; b->rotation_deg = 0;
                            b->scatter_pct = 0; b->angle_jitter = 0;
                            b->size_jitter = 0; b->opacity_jitter = 0;
                            b->pixel_perfect = false; b->pattern_dither = false;
                            draw_brush_dyn_dlg(dlg, b, lx, sy, by);
                        } else if (mx >= lx + 83 && mx < lx + 157) {
                            ok = TRUE; done = TRUE;
                        } else if (mx >= lx + 166 && mx < lx + 240) {
                            done = TRUE;
                        }
                    }
                } else if (code == SELECTUP) {
                    drag_idx = -1;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_idx >= 0) {
                static const int32_t smin[6] = {  10,   0,   0,   0,   0,   0 };
                static const int32_t smax[6] = { 200, 359, 100, 100, 100, 100 };
                int32_t v = dlg_slider_at(mx, lx, 240, smin[drag_idx], smax[drag_idx]);
                if (drag_idx == 0) b->spacing_pct    = v;
                else if (drag_idx == 1) b->rotation_deg   = v;
                else if (drag_idx == 2) b->scatter_pct    = (uint8_t)v;
                else if (drag_idx == 3) b->angle_jitter   = (uint8_t)v;
                else if (drag_idx == 4) b->size_jitter    = (uint8_t)v;
                else if (drag_idx == 5) b->opacity_jitter = (uint8_t)v;
                draw_brush_dyn_dlg(dlg, b, lx, sy, by);
            }
        }
    }

    CloseWindow(dlg);
    if (!ok) {
        b->spacing_pct = orig_sp; b->rotation_deg = orig_rot;
        b->scatter_pct = orig_sc; b->angle_jitter = orig_aj;
        b->size_jitter = orig_sj; b->opacity_jitter = orig_oj;
        b->pixel_perfect = orig_pp; b->pattern_dither = orig_pd;
    }
}

/* ==================== Multi-Tip .abr Brush Picker Dialog (Module 2) ==================== */

static AimAbrCatalog g_abr_cat;
static AimPixel g_abr_prev[48 * 48];

static void draw_abr_picker_dlg(struct Window *dlg, const AimAbrCatalog *cat,
                                AimBrush *preview_brush, int32_t sel, int32_t scroll,
                                int32_t lx, int32_t list_y, int32_t vis_rows, int32_t by) {
    dlg_fill_bg(dlg);
    struct RastPort *rp = dlg->RPort;
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "ABR v%u (%ld tips)", (unsigned)cat->version, (long)cat->count);
    dlg_label(rp, lx, dlg->BorderTop + 14, hdr);

    /* List of tips */
    const int32_t row_h = 20;
    const int32_t list_w = 186;
    FillPixelArray(rp, (UWORD)lx, (UWORD)list_y, (UWORD)list_w, (UWORD)(vis_rows * row_h), AIM_UI_WELL);
    for (int32_t r = 0; r < vis_rows; r++) {
        int32_t idx = scroll + r;
        if (idx >= cat->count) break;
        int32_t ry = list_y + r * row_h;
        ULONG bg = (idx == sel) ? AIM_UI_ACCENT : ((r & 1) ? AIM_UI_ROW_ALT : AIM_UI_ROW_EVEN);
        FillPixelArray(rp, (UWORD)(lx + 1), (UWORD)(ry + 1), (UWORD)(list_w - 2), row_h - 2, bg);
        char line[36];
        snprintf(line, sizeof(line), "%2ld. %-17.17s", (long)(idx + 1), cat->entries[idx].name);
        dlg_label(rp, lx + 4, ry + 13, line);
    }

    /* Up/Down paging buttons */
    int32_t px = lx + list_w + 6;
    dlg_button(rp, px, list_y,       52, 20, "Up",   FALSE);
    dlg_button(rp, px, list_y + 24,  52, 20, "Down", FALSE);

    /* Live 48x48 preview of selected tip */
    aim_brush_render_preview(preview_brush, g_abr_prev, 48, aim_rgba(232, 236, 246, 255));
    WritePixelArray((APTR)g_abr_prev, 0, 0, (UWORD)(48 * sizeof(AimPixel)),
                    rp, (UWORD)(px + 2), (UWORD)(list_y + 52), 48, 48, RECTFMT_RGBA);
    if (sel >= 0 && sel < cat->count) {
        snprintf(hdr, sizeof(hdr), "%ldx%ld", (long)cat->entries[sel].width, (long)cat->entries[sel].height);
        dlg_label(rp, px, list_y + 114, hdr);
    }

    dlg_button(rp, lx,       by, 118, 22, "Select Tip", TRUE);
    dlg_button(rp, lx + 126, by, 118, 22, "Cancel",     FALSE);
}

BOOL amiga_dialog_abr_picker(AmigaApp *app, const char *path) {
    if (!app || !path || !path[0]) return FALSE;
    if (!aim_brush_abr_list(path, &g_abr_cat) || g_abr_cat.count <= 0) return FALSE;

    AimBrush preview_brush;
    aim_brush_init(&preview_brush);
    preview_brush.diameter = 44;
    aim_brush_load_abr_index(&preview_brush, path, 0);

    const int32_t vis_rows = 8;
    int32_t ww = 272;
    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 6;
    int32_t wh = top_off + 236;
    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,   (app->screen->Width - ww) / 2,
        WA_Top,    (app->screen->Height - wh) / 2,
        WA_Width,  ww,
        WA_Height, wh,
        WA_Title,  (ULONG)"Select .ABR Brush Tip",
        WA_Flags,  WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,  IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) {
        aim_brush_free(&preview_brush);
        return FALSE;
    }

    int32_t lx = dlg->BorderLeft + 10;
    int32_t list_y = dlg->BorderTop + 22;
    int32_t by = list_y + vis_rows * 20 + 10;
    int32_t sel = 0, scroll = 0;
    draw_abr_picker_dlg(dlg, &g_abr_cat, &preview_brush, sel, scroll, lx, list_y, vis_rows, by);

    BOOL ok = FALSE, done = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_abr_picker_dlg(dlg, &g_abr_cat, &preview_brush, sel, scroll, lx, list_y, vis_rows, by);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                int32_t px = lx + 186 + 6;
                if (mx >= lx && mx < lx + 186 && my >= list_y && my < list_y + vis_rows * 20) {
                    int32_t idx = scroll + (my - list_y) / 20;
                    if (idx >= 0 && idx < g_abr_cat.count && idx != sel) {
                        sel = idx;
                        aim_brush_load_abr_index(&preview_brush, path, sel);
                        draw_abr_picker_dlg(dlg, &g_abr_cat, &preview_brush, sel, scroll, lx, list_y, vis_rows, by);
                    }
                } else if (mx >= px && mx < px + 52) {
                    if (my >= list_y && my < list_y + 20 && scroll > 0) {
                        scroll--;
                        draw_abr_picker_dlg(dlg, &g_abr_cat, &preview_brush, sel, scroll, lx, list_y, vis_rows, by);
                    } else if (my >= list_y + 24 && my < list_y + 44 && scroll + vis_rows < g_abr_cat.count) {
                        scroll++;
                        draw_abr_picker_dlg(dlg, &g_abr_cat, &preview_brush, sel, scroll, lx, list_y, vis_rows, by);
                    }
                } else if (my >= by && my < by + 22) {
                    if (mx >= lx && mx < lx + 118) { ok = TRUE; done = TRUE; }
                    else if (mx >= lx + 126 && mx < lx + 244) { done = TRUE; }
                }
            }
        }
    }

    CloseWindow(dlg);
    aim_brush_free(&preview_brush);
    if (ok) {
        return aim_brush_load_abr_index(&app->editor.brush, path, sel) ? TRUE : FALSE;
    }
    return FALSE;
}

/* ==================== Multi-Stop Gradient Editor Dialog (Module 2) ==================== */

#define GEDIT_BAR_W 256
#define GEDIT_BAR_H 24
static AimPixel g_gedit_bar[GEDIT_BAR_W * GEDIT_BAR_H];

static void draw_grad_editor_dlg(struct Window *dlg, const AimGradientRamp *ramp, int32_t sel,
                                 int32_t lx, int32_t pre_y, int32_t bar_y,
                                 int32_t sy, int32_t act_y, int32_t by) {
    dlg_fill_bg(dlg);
    struct RastPort *rp = dlg->RPort;

    dlg_label(rp, lx, pre_y - 3, "Preset");
    amiga_dropdown_draw(dlg, lx, pre_y, 256, 20, ramp->name[0] ? ramp->name : "Custom");

    /* Render 256x24 multi-stop preview bar over checkerboard (shows opacity stops!) */
    AimGradientRamp sorted = *ramp;
    aim_grad_ramp_sort(&sorted);
    for (int32_t py = 0; py < GEDIT_BAR_H; py++) {
        AimPixel *row = g_gedit_bar + (size_t)py * (size_t)GEDIT_BAR_W;
        for (int32_t px = 0; px < GEDIT_BAR_W; px++) {
            if (px == 0 || py == 0 || px == GEDIT_BAR_W - 1 || py == GEDIT_BAR_H - 1) {
                row[px] = aim_rgba(29, 32, 41, 255);
                continue;
            }
            AimPixel gp = aim_grad_ramp_sample(&sorted, (uint8_t)px);
            uint8_t chk = (((px >> 2) ^ (py >> 2)) & 1) ? 184 : 228;
            uint32_t a = gp.a, inv = 255U - a;
            row[px] = aim_rgba((uint8_t)((gp.r * a + chk * inv) / 255U),
                               (uint8_t)((gp.g * a + chk * inv) / 255U),
                               (uint8_t)((gp.b * a + chk * inv) / 255U), 255);
        }
    }
    WritePixelArray((APTR)g_gedit_bar, 0, 0, (UWORD)(GEDIT_BAR_W * sizeof(AimPixel)),
                    rp, (UWORD)lx, (UWORD)bar_y, GEDIT_BAR_W, GEDIT_BAR_H, RECTFMT_RGBA);

    /* Draggable triangular stop markers directly below preview bar */
    int32_t ptr_y = bar_y + GEDIT_BAR_H + 2;
    FillPixelArray(rp, (UWORD)(lx - 6), (UWORD)ptr_y, GEDIT_BAR_W + 12, 16, AIM_UI_BG);
    for (int32_t i = 0; i < ramp->count; i++) {
        int32_t cx = lx + (int32_t)ramp->stops[i].pos;
        AimPixel c = ramp->stops[i].color;
        ULONG col32 = 0xFF000000UL | ((ULONG)c.r << 16) | ((ULONG)c.g << 8) | (ULONG)c.b;
        ULONG rim   = (i == sel) ? 0xFFFFFFFFUL : AIM_UI_CTRL_LO;
        /* Pointing-up triangle tip */
        FillPixelArray(rp, (UWORD)cx, (UWORD)ptr_y, 1, 2, rim);
        FillPixelArray(rp, (UWORD)(cx - 2), (UWORD)(ptr_y + 2), 5, 2, rim);
        FillPixelArray(rp, (UWORD)(cx - 4), (UWORD)(ptr_y + 4), 9, 9, rim);
        FillPixelArray(rp, (UWORD)(cx - 3), (UWORD)(ptr_y + 5), 7, 7, col32);
    }

    if (sel >= 0 && sel < ramp->count) {
        const AimGradStop *st = &ramp->stops[sel];
        char lbl[48];
        snprintf(lbl, sizeof(lbl), "Stop #%ld Pos: %ld%%  Red: %ld",
                 (long)(sel + 1), (long)((st->pos * 100 + 127) / 255), (long)st->color.r);
        dlg_slider(rp, lx, sy +  0, 256, lbl, st->color.r, 0, 255);
        snprintf(lbl, sizeof(lbl), "Green: %ld", (long)st->color.g);
        dlg_slider(rp, lx, sy + 32, 256, lbl, st->color.g, 0, 255);
        snprintf(lbl, sizeof(lbl), "Blue: %ld", (long)st->color.b);
        dlg_slider(rp, lx, sy + 64, 256, lbl, st->color.b, 0, 255);
        snprintf(lbl, sizeof(lbl), "Opacity: %ld%%", (long)((st->color.a * 100 + 127) / 255));
        dlg_slider(rp, lx, sy + 96, 256, lbl, st->color.a, 0, 255);
    }

    dlg_button(rp, lx,       act_y, 82, 20, "Use FG", FALSE);
    dlg_button(rp, lx + 87,  act_y, 82, 20, "+ Add",  ramp->count < AIM_MAX_GRAD_STOPS);
    dlg_button(rp, lx + 174, act_y, 82, 20, "- Del",  ramp->count > 2);

    dlg_button(rp, lx,       by, 124, 22, "OK",     TRUE);
    dlg_button(rp, lx + 132, by, 124, 22, "Cancel", FALSE);
}

void amiga_dialog_gradient_editor(AmigaApp *app) {
    if (!app) return;
    AimGradientRamp edit = app->editor.grad_ramp;
    if (edit.count < 2) {
        aim_grad_ramp_preset(&edit, 1, app->editor.fg_color, app->editor.bg_color);
    }
    int32_t sel = 0;

    int32_t ww = 284;
    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 6;
    int32_t wh = top_off + 286;
    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,   (app->screen->Width - ww) / 2,
        WA_Top,    (app->screen->Height - wh) / 2,
        WA_Width,  ww,
        WA_Height, wh,
        WA_Title,  (ULONG)"Multi-Stop Gradient Editor",
        WA_Flags,  WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                   WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,  IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                   IDCMP_MOUSEMOVE | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) return;

    int32_t lx    = dlg->BorderLeft + 10;
    int32_t pre_y = dlg->BorderTop + 16;
    int32_t bar_y = pre_y + 28;
    int32_t sy    = bar_y + GEDIT_BAR_H + 34;
    int32_t act_y = sy + 124;
    int32_t by    = act_y + 28;
    draw_grad_editor_dlg(dlg, &edit, sel, lx, pre_y, bar_y, sy, act_y, by);

    BOOL ok = FALSE, done = FALSE;
    int32_t drag_kind = 0; /* 0=none, 1=stop pointer, 2..5=R,G,B,A slider */
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_grad_editor_dlg(dlg, &edit, sel, lx, pre_y, bar_y, sy, act_y, by);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (mx >= lx && mx < lx + 256 && my >= pre_y && my < pre_y + 20) {
                        const char *presets[AIM_GRAD_PRESET_COUNT];
                        for (int i = 0; i < AIM_GRAD_PRESET_COUNT; i++) presets[i] = aim_grad_preset_name(i);
                        int32_t ps = amiga_dropdown_popup(app, dlg, lx, pre_y + 20, 256,
                                                          presets, AIM_GRAD_PRESET_COUNT, 0);
                        if (ps >= 0) {
                            aim_grad_ramp_preset(&edit, ps, app->editor.fg_color, app->editor.bg_color);
                            sel = 0;
                            draw_grad_editor_dlg(dlg, &edit, sel, lx, pre_y, bar_y, sy, act_y, by);
                        }
                    } else if (mx >= lx - 6 && mx <= lx + 262 &&
                               my >= bar_y && my <= bar_y + GEDIT_BAR_H + 18) {
                        /* Find closest stop pointer */
                        int32_t best = 0, best_d = 9999;
                        for (int32_t i = 0; i < edit.count; i++) {
                            int32_t d = (lx + (int32_t)edit.stops[i].pos) - mx;
                            if (d < 0) d = -d;
                            if (d < best_d) { best_d = d; best = i; }
                        }
                        sel = best;
                        drag_kind = 1;
                        int32_t np = mx - lx;
                        if (np < 0) np = 0;
                        if (np > 255) np = 255;
                        edit.stops[sel].pos = (uint8_t)np;
                        draw_grad_editor_dlg(dlg, &edit, sel, lx, pre_y, bar_y, sy, act_y, by);
                    } else if (mx >= lx && mx < lx + 256 && my >= sy - 4 && my <= sy + 114) {
                        for (int i = 0; i < 4; i++) {
                            int32_t y0 = sy + i * 32;
                            if (my >= y0 - 4 && my <= y0 + 18) {
                                drag_kind = 2 + i;
                                uint8_t v = (uint8_t)dlg_slider_at(mx, lx, 256, 0, 255);
                                if (i == 0) edit.stops[sel].color.r = v;
                                else if (i == 1) edit.stops[sel].color.g = v;
                                else if (i == 2) edit.stops[sel].color.b = v;
                                else             edit.stops[sel].color.a = v;
                                snprintf(edit.name, sizeof(edit.name), "Custom");
                                draw_grad_editor_dlg(dlg, &edit, sel, lx, pre_y, bar_y, sy, act_y, by);
                                break;
                            }
                        }
                    } else if (my >= act_y && my < act_y + 20) {
                        if (mx >= lx && mx < lx + 82) {
                            edit.stops[sel].color = app->editor.fg_color;
                            snprintf(edit.name, sizeof(edit.name), "Custom");
                            draw_grad_editor_dlg(dlg, &edit, sel, lx, pre_y, bar_y, sy, act_y, by);
                        } else if (mx >= lx + 87 && mx < lx + 169 && edit.count < AIM_MAX_GRAD_STOPS) {
                            uint8_t np = 128;
                            if (sel + 1 < edit.count) {
                                np = (uint8_t)(((int32_t)edit.stops[sel].pos + (int32_t)edit.stops[sel + 1].pos) / 2);
                            } else if (sel > 0) {
                                np = (uint8_t)(((int32_t)edit.stops[sel - 1].pos + (int32_t)edit.stops[sel].pos) / 2);
                            }
                            AimPixel nc = aim_grad_ramp_sample(&edit, np);
                            edit.stops[edit.count] = (AimGradStop){ np, nc };
                            sel = edit.count;
                            edit.count++;
                            snprintf(edit.name, sizeof(edit.name), "Custom");
                            draw_grad_editor_dlg(dlg, &edit, sel, lx, pre_y, bar_y, sy, act_y, by);
                        } else if (mx >= lx + 174 && mx < lx + 256 && edit.count > 2) {
                            for (int32_t i = sel; i < edit.count - 1; i++) edit.stops[i] = edit.stops[i + 1];
                            edit.count--;
                            if (sel >= edit.count) sel = edit.count - 1;
                            snprintf(edit.name, sizeof(edit.name), "Custom");
                            draw_grad_editor_dlg(dlg, &edit, sel, lx, pre_y, bar_y, sy, act_y, by);
                        }
                    } else if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 124) { ok = TRUE; done = TRUE; }
                        else if (mx >= lx + 132 && mx < lx + 256) { done = TRUE; }
                    }
                } else if (code == SELECTUP) {
                    drag_kind = 0;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_kind > 0) {
                if (drag_kind == 1) {
                    int32_t np = mx - lx;
                    if (np < 0) np = 0;
                    if (np > 255) np = 255;
                    edit.stops[sel].pos = (uint8_t)np;
                    snprintf(edit.name, sizeof(edit.name), "Custom");
                } else {
                    uint8_t v = (uint8_t)dlg_slider_at(mx, lx, 256, 0, 255);
                    if (drag_kind == 2)      edit.stops[sel].color.r = v;
                    else if (drag_kind == 3) edit.stops[sel].color.g = v;
                    else if (drag_kind == 4) edit.stops[sel].color.b = v;
                    else                     edit.stops[sel].color.a = v;
                    snprintf(edit.name, sizeof(edit.name), "Custom");
                }
                draw_grad_editor_dlg(dlg, &edit, sel, lx, pre_y, bar_y, sy, act_y, by);
            }
        }
    }

    CloseWindow(dlg);
    if (ok) {
        aim_grad_ramp_sort(&edit);
        app->editor.grad_ramp = edit;
        app->editor.grad_mode = AIM_GRAD_MULTI_STOP;
    }
}

/* ==================== Curves Spline Dialog (Module 3) ==================== */

#define CRV_SZ 200

static void draw_curves_dlg(struct Window *dlg, const AimCurvesParams *cp,
                            const uint32_t hist[256], AimCurveChannel ch,
                            int32_t sel_pt, int32_t gx, int32_t gy,
                            int32_t ch_y, int32_t act_y, int32_t by, BOOL full_bg) {
    struct RastPort *rp = dlg->RPort;
    static const char *ch_names[AIM_CURVE_CHANNEL_COUNT] = {
        "Master (RGB)", "Red", "Green", "Blue", "Alpha"
    };
    static const ULONG ch_colors[AIM_CURVE_CHANNEL_COUNT] = {
        0xFFF2F6FFUL, 0xFFFF5858UL, 0xFF56E278UL, 0xFF5EA4FFUL, 0xFF5CE2E6UL
    };

    if (full_bg) {
        dlg_fill_bg(dlg);
        dlg_button(rp, gx,       by, 64, 22, "Apply",  TRUE);
        dlg_button(rp, gx + 68,  by, 64, 22, "Reset",  FALSE);
        dlg_button(rp, gx + 136, by, 64, 22, "Cancel", FALSE);
    }

    amiga_dropdown_draw(dlg, gx, ch_y, CRV_SZ, 20, ch_names[ch]);

    /* Graph well + 4x4 grid */
    FillPixelArray(rp, (UWORD)(gx - 1), (UWORD)(gy - 1), CRV_SZ + 2, CRV_SZ + 2, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)gx, (UWORD)gy, CRV_SZ, CRV_SZ, AIM_UI_WELL);
    for (int q = 1; q <= 3; q++) {
        int32_t off = (q * CRV_SZ) / 4;
        FillPixelArray(rp, (UWORD)(gx + off), (UWORD)gy, 1, CRV_SZ, 0xFF303546UL);
        FillPixelArray(rp, (UWORD)gx, (UWORD)(gy + off), CRV_SZ, 1, 0xFF303546UL);
    }

    /* Live luminance histogram backdrop */
    uint32_t max_h = 1;
    for (int i = 0; i < 256; i++) if (hist[i] > max_h) max_h = hist[i];
    for (int x = 0; x < CRV_SZ; x++) {
        int32_t bin = (x * 255) / (CRV_SZ - 1);
        int32_t bh = (int32_t)(((uint64_t)hist[bin] * (uint64_t)(CRV_SZ - 8)) / max_h);
        if (bh > 0) {
            FillPixelArray(rp, (UWORD)(gx + x), (UWORD)(gy + CRV_SZ - bh), 1, (UWORD)bh, 0xFF3D455CUL);
        }
    }

    /* Faint reference diagonal */
    for (int x = 0; x < CRV_SZ; x += 2) {
        int32_t y = (CRV_SZ - 1) - x;
        FillPixelArray(rp, (UWORD)(gx + x), (UWORD)(gy + y), 1, 1, 0xFF565E76UL);
    }

    /* Spline LUT curve (connected vertical spans so steep segments never break) */
    uint8_t lut[256];
    aim_curve_build_lut(&cp->ch[ch], lut);
    ULONG ccol = ch_colors[ch];
    int32_t prev_py = -1;
    for (int x = 0; x < CRV_SZ; x++) {
        int32_t ix = (x * 255 + (CRV_SZ - 1) / 2) / (CRV_SZ - 1);
        int32_t py = (CRV_SZ - 1) - (((int32_t)lut[ix] * (CRV_SZ - 1) + 127) / 255);
        if (prev_py < 0) prev_py = py;
        int32_t y0 = prev_py < py ? prev_py : py;
        int32_t y1 = prev_py > py ? prev_py : py;
        int32_t span = y1 - y0 + 2;
        if (y0 + span > CRV_SZ) span = CRV_SZ - y0;
        if (span < 1) span = 1;
        FillPixelArray(rp, (UWORD)(gx + x), (UWORD)(gy + y0), 1, (UWORD)span, ccol);
        prev_py = py;
    }

    /* Control point handles */
    const AimCurveChannelData *cd = &cp->ch[ch];
    for (int32_t i = 0; i < cd->count; i++) {
        int32_t px = gx + (((int32_t)cd->pts[i].x * (CRV_SZ - 1) + 127) / 255);
        int32_t py = gy + (CRV_SZ - 1) - (((int32_t)cd->pts[i].y * (CRV_SZ - 1) + 127) / 255);
        ULONG rim = (i == sel_pt) ? 0xFFFFD840UL : 0xFFFFFFFFUL;
        ULONG ctr = (i == sel_pt) ? ccol : AIM_UI_WELL;
        FillPixelArray(rp, (UWORD)(px - 3), (UWORD)(py - 3), 7, 7, rim);
        FillPixelArray(rp, (UWORD)(px - 2), (UWORD)(py - 2), 5, 5, ctr);
    }

    /* Status readout + Del Point / Reset Ch buttons */
    FillPixelArray(rp, (UWORD)gx, (UWORD)(act_y - 16), CRV_SZ, 14, AIM_UI_BG);
    char info[48];
    if (sel_pt >= 0 && sel_pt < cd->count) {
        snprintf(info, sizeof(info), "In:%3u  Out:%3u  (%ld pts)",
                 cd->pts[sel_pt].x, cd->pts[sel_pt].y, (long)cd->count);
    } else {
        snprintf(info, sizeof(info), "Click curve to add pt");
    }
    dlg_label(rp, gx, act_y - 5, info);
    BOOL can_del = (sel_pt > 0 && sel_pt < cd->count - 1 && cd->count > 2);
    dlg_button(rp, gx,       act_y, 96, 18, "Del Pt",   can_del);
    dlg_button(rp, gx + 104, act_y, 96, 18, "Reset Ch", FALSE);
}

void amiga_dialog_curves(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    size_t nb = 0;
    AimPixel *backup = backup_active_layer(doc, &nb);
    if (!backup) return;

    aim_widget_compute_histogram(doc, g_dlg_hist);

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t gx    = app->screen->WBorLeft + 14;
    int32_t ch_y  = top_off + 2;
    int32_t gy    = ch_y + 26;
    int32_t act_y = gy + CRV_SZ + 22;
    int32_t live_y = act_y + 24;
    int32_t by    = live_y + 22;
    int32_t ww    = gx + CRV_SZ + app->screen->WBorRight + 14;
    int32_t wh    = by + 34;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,   app->screen->Width - ww - 16,
        WA_Top,    app->screen->Height - wh - 16,
        WA_Width,  ww,
        WA_Height, wh,
        WA_Title,  (ULONG)"Curves (RGB / R / G / B / A)",
        WA_Flags,  WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                   WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,  IDCMP_CLOSEWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                   IDCMP_REFRESHWINDOW | IDCMP_RAWKEY | IDCMP_INTUITICKS,
        TAG_DONE);
    if (!dlg) { free(backup); return; }

    AimCurvesParams cp;
    aim_curves_init(&cp);
    AimCurveChannel cur_ch = AIM_CURVE_RGB;
    int32_t sel_pt = -1;
    BOOL dragging = FALSE;
    BOOL apply_preview = FALSE, apply_draft = FALSE, draft_pending = FALSE;
    BOOL ok = FALSE, done = FALSE;

    draw_curves_dlg(dlg, &cp, g_dlg_hist, cur_ch, sel_pt, gx, gy, ch_y, act_y, by, TRUE);
    dlg_checkbox(dlg->RPort, gx, live_y, "Live Drag Preview", app->prefs.live_drag_preview);

    FilterDraftPreview dp;
    draft_preview_init(&dp, doc, backup);

    while (!done) {
        if (apply_preview) {
            restore_active_layer(doc, backup, nb);
            int32_t sp = doc->undo_pos, sc = doc->undo_count;
            aim_filter_curves(doc, &cp);
            if (doc->undo_pos > sp) { doc->undo_pos = sp; doc->undo_count = sc; }
            amiga_canvas_flush_dirty(app);
            apply_preview = FALSE;
            apply_draft = FALSE;
        } else if (apply_draft && dp.active) {
            memcpy(dp.draft_doc->layers[0]->pixels, dp.draft_backup,
                   (size_t)dp.dw * (size_t)dp.dh * sizeof(AimPixel));
            aim_filter_curves(dp.draft_doc, &cp);
            dp.draft_doc->undo_pos = 0; dp.draft_doc->undo_count = 0;
            draft_preview_upscale_to_layer(&dp, doc, backup);
            amiga_canvas_flush_dirty_interactive(app, TRUE);
            apply_draft = FALSE;
            draft_pending = FALSE;
        }

        WaitPort(dlg->UserPort);
        BOOL got_cmove = FALSE;
        BOOL got_ctick = FALSE;
        WORD cmx = 0, cmy = 0;
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_MOUSEMOVE && dragging && sel_pt >= 0) {
                got_cmove = TRUE;
                cmx = mx; cmy = my;
                continue;
            }
            if (cl == IDCMP_INTUITICKS) {
                got_ctick = TRUE;
                continue;
            }
            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
                else if (code == 0x41) {
                    /* Backspace deletes selected interior control point */
                    AimCurveChannelData *cd = &cp.ch[cur_ch];
                    if (sel_pt > 0 && sel_pt < cd->count - 1 && cd->count > 2) {
                        for (int32_t i = sel_pt; i < cd->count - 1; i++) cd->pts[i] = cd->pts[i + 1];
                        cd->count--;
                        sel_pt = -1;
                        draw_curves_dlg(dlg, &cp, g_dlg_hist, cur_ch, sel_pt, gx, gy, ch_y, act_y, by, FALSE);
                        apply_preview = TRUE;
                    }
                }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_curves_dlg(dlg, &cp, g_dlg_hist, cur_ch, sel_pt, gx, gy, ch_y, act_y, by, TRUE);
                dlg_checkbox(dlg->RPort, gx, live_y, "Live Drag Preview", app->prefs.live_drag_preview);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (mx >= gx && mx < gx + CRV_SZ && my >= live_y - 2 && my < live_y + 18) {
                        app->prefs.live_drag_preview = !app->prefs.live_drag_preview;
                        FillPixelArray(dlg->RPort, (UWORD)gx, (UWORD)live_y, CRV_SZ, 16, AIM_UI_BG);
                        dlg_checkbox(dlg->RPort, gx, live_y, "Live Drag Preview",
                                     app->prefs.live_drag_preview);
                    } else if (mx >= gx && mx < gx + CRV_SZ && my >= ch_y && my < ch_y + 20) {
                        static const char *ch_names[AIM_CURVE_CHANNEL_COUNT] = {
                            "Master (RGB)", "Red", "Green", "Blue", "Alpha"
                        };
                        int32_t sel = amiga_dropdown_popup(app, dlg, gx, ch_y + 20, CRV_SZ,
                                                           ch_names, AIM_CURVE_CHANNEL_COUNT, (int32_t)cur_ch);
                        if (sel >= 0) {
                            cur_ch = (AimCurveChannel)sel;
                            sel_pt = -1;
                            draw_curves_dlg(dlg, &cp, g_dlg_hist, cur_ch, sel_pt, gx, gy, ch_y, act_y, by, FALSE);
                        }
                    } else if (mx >= gx - 4 && mx <= gx + CRV_SZ + 4 &&
                               my >= gy - 4 && my <= gy + CRV_SZ + 4) {
                        int32_t cx = ((mx - gx) * 255) / (CRV_SZ - 1);
                        int32_t cy = 255 - (((my - gy) * 255) / (CRV_SZ - 1));
                        if (cx < 0) cx = 0;
                        if (cx > 255) cx = 255;
                        if (cy < 0) cy = 0;
                        if (cy > 255) cy = 255;

                        AimCurveChannelData *cd = &cp.ch[cur_ch];
                        int32_t hit = -1;
                        int32_t best_d = 12;
                        for (int32_t i = 0; i < cd->count; i++) {
                            int32_t px = gx + (((int32_t)cd->pts[i].x * (CRV_SZ - 1) + 127) / 255);
                            int32_t py = gy + (CRV_SZ - 1) - (((int32_t)cd->pts[i].y * (CRV_SZ - 1) + 127) / 255);
                            int32_t dx = mx - px; if (dx < 0) dx = -dx;
                            int32_t dy = my - py; if (dy < 0) dy = -dy;
                            if (dx + dy < best_d) { best_d = dx + dy; hit = i; }
                        }
                        if (hit >= 0) {
                            sel_pt = hit;
                            dragging = TRUE;
                        } else if (cd->count < AIM_MAX_CURVE_PTS) {
                            cd->pts[cd->count] = (AimCurvePoint){ (uint8_t)cx, (uint8_t)cy };
                            cd->count++;
                            aim_curve_sort_points(cd);
                            /* Find inserted point index */
                            sel_pt = 0;
                            for (int32_t i = 0; i < cd->count; i++) {
                                if (cd->pts[i].x == (uint8_t)cx && cd->pts[i].y == (uint8_t)cy) {
                                    sel_pt = i; break;
                                }
                            }
                            dragging = TRUE;
                        }
                        draw_curves_dlg(dlg, &cp, g_dlg_hist, cur_ch, sel_pt, gx, gy, ch_y, act_y, by, FALSE);
                        if (app->prefs.live_drag_preview) {
                            if (dp.active) apply_draft = TRUE; else apply_preview = TRUE;
                        }
                    } else if (my >= act_y && my < act_y + 18) {
                        AimCurveChannelData *cd = &cp.ch[cur_ch];
                        if (mx >= gx && mx < gx + 96) {
                            if (sel_pt > 0 && sel_pt < cd->count - 1 && cd->count > 2) {
                                for (int32_t i = sel_pt; i < cd->count - 1; i++) cd->pts[i] = cd->pts[i + 1];
                                cd->count--;
                                sel_pt = -1;
                                draw_curves_dlg(dlg, &cp, g_dlg_hist, cur_ch, sel_pt, gx, gy, ch_y, act_y, by, FALSE);
                                apply_preview = TRUE;
                            }
                        } else if (mx >= gx + 104 && mx < gx + CRV_SZ) {
                            cd->count = 2;
                            cd->pts[0] = (AimCurvePoint){   0,   0 };
                            cd->pts[1] = (AimCurvePoint){ 255, 255 };
                            sel_pt = -1;
                            draw_curves_dlg(dlg, &cp, g_dlg_hist, cur_ch, sel_pt, gx, gy, ch_y, act_y, by, FALSE);
                            apply_preview = TRUE;
                        }
                    } else if (my >= by && my < by + 22) {
                        if (mx >= gx && mx < gx + 64) { ok = TRUE; done = TRUE; }
                        else if (mx >= gx + 68 && mx < gx + 132) {
                            aim_curves_init(&cp);
                            sel_pt = -1;
                            draw_curves_dlg(dlg, &cp, g_dlg_hist, cur_ch, sel_pt, gx, gy, ch_y, act_y, by, FALSE);
                            apply_preview = TRUE;
                        } else if (mx >= gx + 136 && mx < gx + CRV_SZ) {
                            done = TRUE;
                        }
                    }
                } else if (code == SELECTUP && dragging) {
                    if (got_cmove && sel_pt >= 0 && sel_pt < cp.ch[cur_ch].count) {
                        AimCurveChannelData *cd = &cp.ch[cur_ch];
                        int32_t cx = ((cmx - gx) * 255) / (CRV_SZ - 1);
                        int32_t cy = 255 - (((cmy - gy) * 255) / (CRV_SZ - 1));
                        if (cy < 0) cy = 0; else if (cy > 255) cy = 255;
                        int32_t min_x = (sel_pt == 0) ? 0 : ((int32_t)cd->pts[sel_pt - 1].x + 2);
                        int32_t max_x = (sel_pt == cd->count - 1) ? 255 : ((int32_t)cd->pts[sel_pt + 1].x - 2);
                        if (cx < min_x) cx = min_x; else if (cx > max_x) cx = max_x;
                        cd->pts[sel_pt].x = (uint8_t)cx;
                        cd->pts[sel_pt].y = (uint8_t)cy;
                        draw_curves_dlg(dlg, &cp, g_dlg_hist, cur_ch, sel_pt, gx, gy, ch_y, act_y, by, FALSE);
                        got_cmove = FALSE;
                    }
                    dragging = FALSE;
                    apply_preview = TRUE;
                }
            }
        }
        if (got_cmove && dragging && sel_pt >= 0) {
            AimCurveChannelData *cd = &cp.ch[cur_ch];
            if (sel_pt < cd->count) {
                int32_t cx = ((cmx - gx) * 255) / (CRV_SZ - 1);
                int32_t cy = 255 - (((cmy - gy) * 255) / (CRV_SZ - 1));
                if (cy < 0) cy = 0;
                if (cy > 255) cy = 255;
                int32_t min_x = (sel_pt == 0) ? 0 : ((int32_t)cd->pts[sel_pt - 1].x + 2);
                int32_t max_x = (sel_pt == cd->count - 1) ? 255 : ((int32_t)cd->pts[sel_pt + 1].x - 2);
                if (cx < min_x) cx = min_x;
                if (cx > max_x) cx = max_x;
                if (cd->pts[sel_pt].x != (uint8_t)cx || cd->pts[sel_pt].y != (uint8_t)cy) {
                    cd->pts[sel_pt].x = (uint8_t)cx;
                    cd->pts[sel_pt].y = (uint8_t)cy;
                    draw_curves_dlg(dlg, &cp, g_dlg_hist, cur_ch, sel_pt, gx, gy, ch_y, act_y, by, FALSE);
                    if (app->prefs.live_drag_preview) draft_pending = TRUE;
                }
            }
        }
        if (app->prefs.live_drag_preview && got_ctick && draft_pending && !got_cmove && !apply_preview) {
            if (dp.active) apply_draft = TRUE;
            else apply_preview = TRUE;
            draft_pending = FALSE;
        }
    }

    draft_preview_free(&dp);
    CloseWindow(dlg);
    restore_active_layer(doc, backup, nb);
    free(backup);

    if (ok) {
        aim_filter_curves(doc, &cp);
        amiga_panels_draw_layers(app);
    }
    amiga_canvas_flush_dirty(app);
}

/* ==================== Color Balance Dialog (Module 3) ==================== */

static void draw_color_bal_dlg(struct Window *dlg, const AimColorBalanceParams *cb,
                               int32_t range_tab, int32_t lx, int32_t tab_y,
                               int32_t sy, int32_t chk_y, int32_t by) {
    dlg_fill_bg(dlg);
    struct RastPort *rp = dlg->RPort;
    dlg_label(rp, lx, tab_y - 4, "Tone Range");
    dlg_button(rp, lx,       tab_y, 76, 20, "Shadows",    range_tab == 0);
    dlg_button(rp, lx + 82,  tab_y, 76, 20, "Midtones",   range_tab == 1);
    dlg_button(rp, lx + 164, tab_y, 76, 20, "Highlgt",    range_tab == 2);

    const int32_t *v = (range_tab == 0) ? cb->shadows
                       : (range_tab == 1 ? cb->midtones : cb->highlights);
    char lbl[48];
    snprintf(lbl, sizeof(lbl), "Cyan <-> Red: %+ld", (long)v[0]);
    dlg_slider(rp, lx, sy +  0, 240, lbl, v[0], -100, 100);
    snprintf(lbl, sizeof(lbl), "Magenta <-> Green: %+ld", (long)v[1]);
    dlg_slider(rp, lx, sy + 36, 240, lbl, v[1], -100, 100);
    snprintf(lbl, sizeof(lbl), "Yellow <-> Blue: %+ld", (long)v[2]);
    dlg_slider(rp, lx, sy + 72, 240, lbl, v[2], -100, 100);

    dlg_button(rp, lx, chk_y, 240, 20,
               cb->preserve_luma ? "[X] Preserve Luminosity" : "[ ] Preserve Luminosity",
               cb->preserve_luma);

    dlg_button(rp, lx,       by, 76, 22, "Apply",  TRUE);
    dlg_button(rp, lx + 82,  by, 76, 22, "Reset",  FALSE);
    dlg_button(rp, lx + 164, by, 76, 22, "Cancel", FALSE);
}

void amiga_dialog_color_balance(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    size_t nb = 0;
    AimPixel *backup = backup_active_layer(doc, &nb);
    if (!backup) return;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx    = app->screen->WBorLeft + 12;
    int32_t tab_y = top_off + 12;
    int32_t sy    = tab_y + 42;
    int32_t chk_y = sy + 104;
    int32_t by    = chk_y + 28;
    int32_t ww    = lx + 240 + app->screen->WBorRight + 12;
    int32_t wh    = by + 34;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,   app->screen->Width - ww - 16,
        WA_Top,    app->screen->Height - wh - 16,
        WA_Width,  ww,
        WA_Height, wh,
        WA_Title,  (ULONG)"Color Balance",
        WA_Flags,  WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                   WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,  IDCMP_CLOSEWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                   IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { free(backup); return; }

    AimColorBalanceParams cb;
    aim_color_balance_init(&cb);
    int32_t range_tab = 1; /* Midtones default */
    int32_t drag_idx = -1;
    BOOL apply_preview = FALSE, apply_draft = FALSE;
    BOOL ok = FALSE, done = FALSE;

    draw_color_bal_dlg(dlg, &cb, range_tab, lx, tab_y, sy, chk_y, by);

    FilterDraftPreview dp;
    draft_preview_init(&dp, doc, backup);

    while (!done) {
        if (apply_preview) {
            restore_active_layer(doc, backup, nb);
            int32_t sp = doc->undo_pos, sc = doc->undo_count;
            aim_filter_color_balance(doc, &cb);
            if (doc->undo_pos > sp) { doc->undo_pos = sp; doc->undo_count = sc; }
            amiga_canvas_flush_dirty(app);
            apply_preview = FALSE; apply_draft = FALSE;
        } else if (apply_draft && dp.active) {
            memcpy(dp.draft_doc->layers[0]->pixels, dp.draft_backup,
                   (size_t)dp.dw * (size_t)dp.dh * sizeof(AimPixel));
            aim_filter_color_balance(dp.draft_doc, &cb);
            dp.draft_doc->undo_pos = 0; dp.draft_doc->undo_count = 0;
            draft_preview_upscale_to_layer(&dp, doc, backup);
            amiga_canvas_flush_dirty(app);
            apply_draft = FALSE;
        }

        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_color_bal_dlg(dlg, &cb, range_tab, lx, tab_y, sy, chk_y, by);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (my >= tab_y && my < tab_y + 20) {
                        int32_t nt = range_tab;
                        if (mx >= lx && mx < lx + 76) nt = 0;
                        else if (mx >= lx + 82 && mx < lx + 158) nt = 1;
                        else if (mx >= lx + 164 && mx < lx + 240) nt = 2;
                        if (nt != range_tab) {
                            range_tab = nt;
                            draw_color_bal_dlg(dlg, &cb, range_tab, lx, tab_y, sy, chk_y, by);
                        }
                    } else if (my >= chk_y && my < chk_y + 20 && mx >= lx && mx < lx + 240) {
                        cb.preserve_luma = !cb.preserve_luma;
                        draw_color_bal_dlg(dlg, &cb, range_tab, lx, tab_y, sy, chk_y, by);
                        apply_preview = TRUE;
                    } else if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 76) { ok = TRUE; done = TRUE; }
                        else if (mx >= lx + 82 && mx < lx + 158) {
                            aim_color_balance_init(&cb);
                            draw_color_bal_dlg(dlg, &cb, range_tab, lx, tab_y, sy, chk_y, by);
                            apply_preview = TRUE;
                        } else if (mx >= lx + 164 && mx < lx + 240) {
                            done = TRUE;
                        }
                    } else {
                        int32_t *v = (range_tab == 0) ? cb.shadows
                                     : (range_tab == 1 ? cb.midtones : cb.highlights);
                        for (int i = 0; i < 3; i++) {
                            int32_t y0 = sy + i * 36;
                            if (mx >= lx && mx < lx + 240 && my >= y0 - 4 && my <= y0 + 18) {
                                drag_idx = i;
                                v[i] = dlg_slider_at(mx, lx, 240, -100, 100);
                                draw_color_bal_dlg(dlg, &cb, range_tab, lx, tab_y, sy, chk_y, by);
                                if (app->prefs.live_drag_preview) {
                                    if (dp.active) apply_draft = TRUE; else apply_preview = TRUE;
                                }
                                break;
                            }
                        }
                    }
                } else if (code == SELECTUP && drag_idx >= 0) {
                    drag_idx = -1;
                    apply_preview = TRUE;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_idx >= 0) {
                int32_t *v = (range_tab == 0) ? cb.shadows
                             : (range_tab == 1 ? cb.midtones : cb.highlights);
                int32_t nv = dlg_slider_at(mx, lx, 240, -100, 100);
                if (nv != v[drag_idx]) {
                    v[drag_idx] = nv;
                    draw_color_bal_dlg(dlg, &cb, range_tab, lx, tab_y, sy, chk_y, by);
                    if (app->prefs.live_drag_preview) {
                        if (dp.active) apply_draft = TRUE; else apply_preview = TRUE;
                    }
                }
            }
        }
    }

    draft_preview_free(&dp);
    CloseWindow(dlg);
    restore_active_layer(doc, backup, nb);
    free(backup);

    if (ok) {
        aim_filter_color_balance(doc, &cb);
        if (app->macro_rec.active) {
            aim_macro_recordf(&app->macro_rec, "COLORBALANCE %ld %ld %ld %ld %ld %ld %ld %ld %ld %s",
                              (long)cb.shadows[0], (long)cb.shadows[1], (long)cb.shadows[2],
                              (long)cb.midtones[0], (long)cb.midtones[1], (long)cb.midtones[2],
                              (long)cb.highlights[0], (long)cb.highlights[1], (long)cb.highlights[2],
                              cb.preserve_luma ? "PRESERVE" : "NOLUMA");
        }
        amiga_panels_draw_layers(app);
    }
    amiga_canvas_flush_dirty(app);
}

/* ==================== Channel Mixer Dialog (Module 3) ==================== */

static void draw_ch_mixer_dlg(struct Window *dlg, int32_t out_ch, BOOL mono,
                              const int32_t mix[3][4], int32_t lx, int32_t tab_y,
                              int32_t sy, int32_t chk_y, int32_t by) {
    dlg_fill_bg(dlg);
    struct RastPort *rp = dlg->RPort;
    dlg_label(rp, lx, tab_y - 4, mono ? "Output: Monochrome (Gray)" : "Output Channel");
    dlg_button(rp, lx,       tab_y, 76, 20, "Red",   !mono && out_ch == 0);
    dlg_button(rp, lx + 82,  tab_y, 76, 20, "Green", !mono && out_ch == 1);
    dlg_button(rp, lx + 164, tab_y, 76, 20, "Blue",  !mono && out_ch == 2);

    const int32_t *cur = mix[mono ? 0 : out_ch];
    char lbl[48];
    snprintf(lbl, sizeof(lbl), "Red Input: %+ld%%", (long)cur[0]);
    dlg_slider(rp, lx, sy +   0, 240, lbl, cur[0], -200, 200);
    snprintf(lbl, sizeof(lbl), "Green Input: %+ld%%", (long)cur[1]);
    dlg_slider(rp, lx, sy +  34, 240, lbl, cur[1], -200, 200);
    snprintf(lbl, sizeof(lbl), "Blue Input: %+ld%%", (long)cur[2]);
    dlg_slider(rp, lx, sy +  68, 240, lbl, cur[2], -200, 200);
    snprintf(lbl, sizeof(lbl), "Constant: %+ld%%", (long)cur[3]);
    dlg_slider(rp, lx, sy + 102, 240, lbl, cur[3], -100, 100);

    dlg_button(rp, lx, chk_y, 240, 20,
               mono ? "[X] Monochrome B&W Mode" : "[ ] Monochrome B&W Mode", mono);

    dlg_button(rp, lx,       by, 76, 22, "Apply",  TRUE);
    dlg_button(rp, lx + 82,  by, 76, 22, "Reset",  FALSE);
    dlg_button(rp, lx + 164, by, 76, 22, "Cancel", FALSE);
}

void amiga_dialog_channel_mixer(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    size_t nb = 0;
    AimPixel *backup = backup_active_layer(doc, &nb);
    if (!backup) return;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx    = app->screen->WBorLeft + 12;
    int32_t tab_y = top_off + 12;
    int32_t sy    = tab_y + 42;
    int32_t chk_y = sy + 134;
    int32_t by    = chk_y + 28;
    int32_t ww    = lx + 240 + app->screen->WBorRight + 12;
    int32_t wh    = by + 34;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,   app->screen->Width - ww - 16,
        WA_Top,    app->screen->Height - wh - 16,
        WA_Width,  ww,
        WA_Height, wh,
        WA_Title,  (ULONG)"Channel Mixer",
        WA_Flags,  WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                   WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,  IDCMP_CLOSEWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                   IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { free(backup); return; }

    int32_t mix[3][4] = {
        { 100,   0,   0, 0 },
        {   0, 100,   0, 0 },
        {   0,   0, 100, 0 }
    };
    int32_t out_ch = 0;
    BOOL mono = FALSE;
    int32_t drag_idx = -1;
    BOOL apply_preview = FALSE, apply_draft = FALSE;
    BOOL ok = FALSE, done = FALSE;

    draw_ch_mixer_dlg(dlg, out_ch, mono, mix, lx, tab_y, sy, chk_y, by);

    FilterDraftPreview dp;
    draft_preview_init(&dp, doc, backup);

    while (!done) {
        if (apply_preview) {
            restore_active_layer(doc, backup, nb);
            int32_t sp = doc->undo_pos, sc = doc->undo_count;
            aim_filter_channel_mixer(doc, mix[0], mix[1], mix[2], mono != FALSE);
            if (doc->undo_pos > sp) { doc->undo_pos = sp; doc->undo_count = sc; }
            amiga_canvas_flush_dirty(app);
            apply_preview = FALSE; apply_draft = FALSE;
        } else if (apply_draft && dp.active) {
            memcpy(dp.draft_doc->layers[0]->pixels, dp.draft_backup,
                   (size_t)dp.dw * (size_t)dp.dh * sizeof(AimPixel));
            aim_filter_channel_mixer(dp.draft_doc, mix[0], mix[1], mix[2], mono != FALSE);
            dp.draft_doc->undo_pos = 0; dp.draft_doc->undo_count = 0;
            draft_preview_upscale_to_layer(&dp, doc, backup);
            amiga_canvas_flush_dirty(app);
            apply_draft = FALSE;
        }

        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_ch_mixer_dlg(dlg, out_ch, mono, mix, lx, tab_y, sy, chk_y, by);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (!mono && my >= tab_y && my < tab_y + 20) {
                        if (mx >= lx && mx < lx + 76) out_ch = 0;
                        else if (mx >= lx + 82 && mx < lx + 158) out_ch = 1;
                        else if (mx >= lx + 164 && mx < lx + 240) out_ch = 2;
                        draw_ch_mixer_dlg(dlg, out_ch, mono, mix, lx, tab_y, sy, chk_y, by);
                    } else if (my >= chk_y && my < chk_y + 20 && mx >= lx && mx < lx + 240) {
                        mono = !mono;
                        if (mono) {
                            mix[0][0] = 30; mix[0][1] = 59; mix[0][2] = 11; mix[0][3] = 0;
                        } else {
                            mix[0][0] = 100; mix[0][1] = 0; mix[0][2] = 0; mix[0][3] = 0;
                        }
                        draw_ch_mixer_dlg(dlg, out_ch, mono, mix, lx, tab_y, sy, chk_y, by);
                        apply_preview = TRUE;
                    } else if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 76) { ok = TRUE; done = TRUE; }
                        else if (mx >= lx + 82 && mx < lx + 158) {
                            mono = FALSE; out_ch = 0;
                            mix[0][0]=100; mix[0][1]=0; mix[0][2]=0; mix[0][3]=0;
                            mix[1][0]=0; mix[1][1]=100; mix[1][2]=0; mix[1][3]=0;
                            mix[2][0]=0; mix[2][1]=0; mix[2][2]=100; mix[2][3]=0;
                            draw_ch_mixer_dlg(dlg, out_ch, mono, mix, lx, tab_y, sy, chk_y, by);
                            apply_preview = TRUE;
                        } else if (mx >= lx + 164 && mx < lx + 240) {
                            done = TRUE;
                        }
                    } else {
                        int32_t *cur = mix[mono ? 0 : out_ch];
                        for (int i = 0; i < 4; i++) {
                            int32_t y0 = sy + i * 34;
                            if (mx >= lx && mx < lx + 240 && my >= y0 - 4 && my <= y0 + 18) {
                                drag_idx = i;
                                int32_t lim = (i == 3) ? 100 : 200;
                                cur[i] = dlg_slider_at(mx, lx, 240, -lim, lim);
                                draw_ch_mixer_dlg(dlg, out_ch, mono, mix, lx, tab_y, sy, chk_y, by);
                                if (app->prefs.live_drag_preview) {
                                    if (dp.active) apply_draft = TRUE; else apply_preview = TRUE;
                                }
                                break;
                            }
                        }
                    }
                } else if (code == SELECTUP && drag_idx >= 0) {
                    drag_idx = -1;
                    apply_preview = TRUE;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_idx >= 0) {
                int32_t *cur = mix[mono ? 0 : out_ch];
                int32_t lim = (drag_idx == 3) ? 100 : 200;
                int32_t nv = dlg_slider_at(mx, lx, 240, -lim, lim);
                if (nv != cur[drag_idx]) {
                    cur[drag_idx] = nv;
                    draw_ch_mixer_dlg(dlg, out_ch, mono, mix, lx, tab_y, sy, chk_y, by);
                    if (app->prefs.live_drag_preview) {
                        if (dp.active) apply_draft = TRUE; else apply_preview = TRUE;
                    }
                }
            }
        }
    }

    draft_preview_free(&dp);
    CloseWindow(dlg);
    restore_active_layer(doc, backup, nb);
    free(backup);

    if (ok) {
        aim_filter_channel_mixer(doc, mix[0], mix[1], mix[2], mono != FALSE);
        if (app->macro_rec.active) {
            aim_macro_recordf(&app->macro_rec, "CHANNELMIXER %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld%s",
                              (long)mix[0][0], (long)mix[0][1], (long)mix[0][2], (long)mix[0][3],
                              (long)mix[1][0], (long)mix[1][1], (long)mix[1][2], (long)mix[1][3],
                              (long)mix[2][0], (long)mix[2][1], (long)mix[2][2], (long)mix[2][3],
                              mono ? " MONO" : "");
        }
        amiga_panels_draw_layers(app);
    }
    amiga_canvas_flush_dirty(app);
}

/* ==================== Gradient Map Dialog (Module 3) ==================== */

static void build_gmap_ramp(AmigaApp *app, int32_t src_idx, AimGradientRamp *out) {
    if (src_idx == 0) {
        memset(out, 0, sizeof(*out));
        snprintf(out->name, sizeof(out->name), "FG -> BG");
        out->count = 2;
        out->stops[0] = (AimGradStop){   0, app->editor.fg_color };
        out->stops[1] = (AimGradStop){ 255, app->editor.bg_color };
    } else if (src_idx == 1) {
        *out = app->editor.grad_ramp;
        if (out->count < 2) aim_grad_ramp_preset(out, 1, app->editor.fg_color, app->editor.bg_color);
    } else {
        aim_grad_ramp_preset(out, src_idx - 2, app->editor.fg_color, app->editor.bg_color);
    }
}

static void draw_grad_map_dlg(struct Window *dlg, const AimGradientRamp *ramp,
                              const char *src_lbl, BOOL reverse,
                              int32_t lx, int32_t dd_y, int32_t bar_y,
                              int32_t opt_y, int32_t by) {
    dlg_fill_bg(dlg);
    struct RastPort *rp = dlg->RPort;
    dlg_label(rp, lx, dd_y - 3, "Gradient Ramp");
    amiga_dropdown_draw(dlg, lx, dd_y, GEDIT_BAR_W, 20, src_lbl);

    AimGradientRamp sorted = *ramp;
    aim_grad_ramp_sort(&sorted);
    for (int32_t py = 0; py < GEDIT_BAR_H; py++) {
        AimPixel *row = g_gedit_bar + (size_t)py * (size_t)GEDIT_BAR_W;
        for (int32_t px = 0; px < GEDIT_BAR_W; px++) {
            if (px == 0 || py == 0 || px == GEDIT_BAR_W - 1 || py == GEDIT_BAR_H - 1) {
                row[px] = aim_rgba(29, 32, 41, 255);
                continue;
            }
            uint8_t t = reverse ? (uint8_t)(255 - px) : (uint8_t)px;
            AimPixel gp = aim_grad_ramp_sample(&sorted, t);
            uint8_t chk = (((px >> 2) ^ (py >> 2)) & 1) ? 184 : 228;
            uint32_t a = gp.a, inv = 255U - a;
            row[px] = aim_rgba((uint8_t)((gp.r * a + chk * inv) / 255U),
                               (uint8_t)((gp.g * a + chk * inv) / 255U),
                               (uint8_t)((gp.b * a + chk * inv) / 255U), 255);
        }
    }
    WritePixelArray((APTR)g_gedit_bar, 0, 0, (UWORD)(GEDIT_BAR_W * sizeof(AimPixel)),
                    rp, (UWORD)lx, (UWORD)bar_y, GEDIT_BAR_W, GEDIT_BAR_H, RECTFMT_RGBA);

    dlg_button(rp, lx,       opt_y, 124, 20, reverse ? "[X] Reverse" : "[ ] Reverse", reverse);
    dlg_button(rp, lx + 132, opt_y, 124, 20, "Edit Stops...", FALSE);

    dlg_button(rp, lx,       by, 124, 22, "Apply",  TRUE);
    dlg_button(rp, lx + 132, by, 124, 22, "Cancel", FALSE);
}

void amiga_dialog_gradient_map(AmigaApp *app) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
    size_t nb = 0;
    AimPixel *backup = backup_active_layer(doc, &nb);
    if (!backup) return;

    static const char *src_names[AIM_GRAD_PRESET_COUNT + 2] = {
        "FG -> BG", "Custom Multi-Stop",
        "Rainbow", "Sunset", "Amiga Copper", "Chrome", "Boing Red/Wht", "Fade Out"
    };

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx    = app->screen->WBorLeft + 10;
    int32_t dd_y  = top_off + 12;
    int32_t bar_y = dd_y + 28;
    int32_t opt_y = bar_y + GEDIT_BAR_H + 10;
    int32_t by    = opt_y + 28;
    int32_t ww    = lx + GEDIT_BAR_W + app->screen->WBorRight + 10;
    int32_t wh    = by + 34;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,   app->screen->Width - ww - 16,
        WA_Top,    app->screen->Height - wh - 16,
        WA_Width,  ww,
        WA_Height, wh,
        WA_Title,  (ULONG)"Gradient Map",
        WA_Flags,  WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,  IDCMP_CLOSEWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { free(backup); return; }

    int32_t src_idx = 1; /* Custom Multi-Stop default */
    BOOL reverse = FALSE;
    AimGradientRamp ramp;
    build_gmap_ramp(app, src_idx, &ramp);
    draw_grad_map_dlg(dlg, &ramp, src_names[src_idx], reverse, lx, dd_y, bar_y, opt_y, by);

    BOOL apply_preview = TRUE, ok = FALSE, done = FALSE;
    while (!done) {
        if (apply_preview) {
            restore_active_layer(doc, backup, nb);
            int32_t sp = doc->undo_pos, sc = doc->undo_count;
            aim_filter_gradient_map(doc, &ramp, reverse != FALSE);
            if (doc->undo_pos > sp) { doc->undo_pos = sp; doc->undo_count = sc; }
            amiga_canvas_flush_dirty(app);
            apply_preview = FALSE;
        }

        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_grad_map_dlg(dlg, &ramp, src_names[src_idx], reverse, lx, dd_y, bar_y, opt_y, by);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                if (mx >= lx && mx < lx + GEDIT_BAR_W && my >= dd_y && my < dd_y + 20) {
                    int32_t sel = amiga_dropdown_popup(app, dlg, lx, dd_y + 20, GEDIT_BAR_W,
                                                       src_names, AIM_GRAD_PRESET_COUNT + 2, src_idx);
                    if (sel >= 0) {
                        src_idx = sel;
                        build_gmap_ramp(app, src_idx, &ramp);
                        draw_grad_map_dlg(dlg, &ramp, src_names[src_idx], reverse, lx, dd_y, bar_y, opt_y, by);
                        apply_preview = TRUE;
                    }
                } else if (my >= opt_y && my < opt_y + 20) {
                    if (mx >= lx && mx < lx + 124) {
                        reverse = !reverse;
                        draw_grad_map_dlg(dlg, &ramp, src_names[src_idx], reverse, lx, dd_y, bar_y, opt_y, by);
                        apply_preview = TRUE;
                    } else if (mx >= lx + 132 && mx < lx + GEDIT_BAR_W) {
                        app->editor.grad_ramp = ramp;
                        amiga_dialog_gradient_editor(app);
                        src_idx = 1;
                        build_gmap_ramp(app, src_idx, &ramp);
                        draw_grad_map_dlg(dlg, &ramp, src_names[src_idx], reverse, lx, dd_y, bar_y, opt_y, by);
                        apply_preview = TRUE;
                    }
                } else if (my >= by && my < by + 22) {
                    if (mx >= lx && mx < lx + 124) { ok = TRUE; done = TRUE; }
                    else if (mx >= lx + 132 && mx < lx + GEDIT_BAR_W) { done = TRUE; }
                }
            }
        }
    }

    CloseWindow(dlg);
    restore_active_layer(doc, backup, nb);
    free(backup);

    if (ok) {
        aim_filter_gradient_map(doc, &ramp, reverse != FALSE);
        if (app->macro_rec.active) {
            int32_t pidx = (src_idx >= 2 && src_idx - 2 < AIM_GRAD_PRESET_COUNT) ? (src_idx - 2) : 0;
            aim_macro_recordf(&app->macro_rec, "GRADIENTMAP %ld%s",
                              (long)pidx, reverse ? " REVERSE" : "");
        }
        amiga_panels_draw_layers(app);
    }
    amiga_canvas_flush_dirty(app);
}

/* ==================== Adjustment Layer Editor Dialog (Module 4) ==================== */

static void draw_adj_edit_dlg(struct Window *dlg, AimAdjKind kind,
                              const int32_t vals[3], int32_t lx, int32_t sy, int32_t by) {
    dlg_fill_bg(dlg);
    struct RastPort *rp = dlg->RPort;
    char lbl[48];

    if (kind == AIM_ADJ_BC) {
        snprintf(lbl, sizeof(lbl), "Brightness: %+ld", (long)vals[0]);
        dlg_slider(rp, lx, sy +  0, 240, lbl, vals[0], -100, 100);
        snprintf(lbl, sizeof(lbl), "Contrast: %+ld", (long)vals[1]);
        dlg_slider(rp, lx, sy + 36, 240, lbl, vals[1], -100, 100);
    } else if (kind == AIM_ADJ_HSL) {
        snprintf(lbl, sizeof(lbl), "Hue: %+ld deg", (long)vals[0]);
        dlg_slider(rp, lx, sy +  0, 240, lbl, vals[0], -180, 180);
        snprintf(lbl, sizeof(lbl), "Saturation: %+ld", (long)vals[1]);
        dlg_slider(rp, lx, sy + 36, 240, lbl, vals[1], -100, 100);
        snprintf(lbl, sizeof(lbl), "Lightness: %+ld", (long)vals[2]);
        dlg_slider(rp, lx, sy + 72, 240, lbl, vals[2], -100, 100);
    } else if (kind == AIM_ADJ_LEVELS) {
        snprintf(lbl, sizeof(lbl), "Input Black: %ld", (long)vals[0]);
        dlg_slider(rp, lx, sy +  0, 240, lbl, vals[0], 0, 254);
        snprintf(lbl, sizeof(lbl), "Input White: %ld", (long)vals[1]);
        dlg_slider(rp, lx, sy + 36, 240, lbl, vals[1], 1, 255);
        snprintf(lbl, sizeof(lbl), "Gamma: %ld.%02ld", (long)(vals[2] / 100), (long)(vals[2] % 100));
        dlg_slider(rp, lx, sy + 72, 240, lbl, vals[2], 20, 300);
    }

    dlg_button(rp, lx,       by, 74, 22, "Reset",  FALSE);
    dlg_button(rp, lx + 83,  by, 74, 22, "Apply",  TRUE);
    dlg_button(rp, lx + 166, by, 74, 22, "Cancel", FALSE);
}

void amiga_dialog_edit_adjustment(AmigaApp *app) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    if (!doc) return;
    AimLayer *act = aim_doc_active_layer(doc);
    if (!act || act->adj_kind == AIM_ADJ_NONE) {
        amiga_show_message(app, "Adjustment Layer",
                           "Select a non-destructive Adjustment Layer first\n(Layer -> Adjustment Layer).");
        return;
    }
    if (act->adj_kind == AIM_ADJ_INVERT) {
        amiga_show_message(app, "Invert Adjustment",
                           "Invert Adjustment Layer has no parameters.\nUse Opacity, Blend Mode, Mask, or Clipping.");
        return;
    }

    AimAdjKind kind = act->adj_kind;
    int32_t nsliders = (kind == AIM_ADJ_BC) ? 2 : 3;
    int32_t smin[3] = { -100, -100, -100 };
    int32_t smax[3] = {  100,  100,  100 };
    if (kind == AIM_ADJ_HSL) {
        smin[0] = -180; smax[0] = 180;
    } else if (kind == AIM_ADJ_LEVELS) {
        smin[0] = 0; smax[0] = 254;
        smin[1] = 1; smax[1] = 255;
        smin[2] = 20; smax[2] = 300;
    }

    int32_t orig[3] = { act->adj_p0, act->adj_p1, act->adj_p2 };
    int32_t vals[3] = { act->adj_p0, act->adj_p1, act->adj_p2 };

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t sy = top_off + 20;
    int32_t by = sy + nsliders * 36 + 8;
    int32_t ww = lx + 240 + app->screen->WBorRight + 10;
    int32_t wh = by + 34;

    char title[48];
    snprintf(title, sizeof(title), "Adj: %s", aim_adj_kind_name(kind));

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,   app->screen->Width - ww - 16,
        WA_Top,    app->screen->Height - wh - 16,
        WA_Width,  ww,
        WA_Height, wh,
        WA_Title,  (ULONG)title,
        WA_Flags,  WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                   WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,  IDCMP_CLOSEWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE |
                   IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) return;

    draw_adj_edit_dlg(dlg, kind, vals, lx, sy, by);

    int32_t drag_idx = -1;
    BOOL ok = FALSE, done = FALSE, need_preview = FALSE;
    while (!done) {
        if (need_preview) {
            act->adj_p0 = vals[0];
            act->adj_p1 = vals[1];
            act->adj_p2 = vals[2];
            aim_doc_mark_all_dirty(doc);
            amiga_canvas_flush_dirty(app);
            need_preview = FALSE;
        }

        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_adj_edit_dlg(dlg, kind, vals, lx, sy, by);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    for (int32_t i = 0; i < nsliders; i++) {
                        int32_t y0 = sy + i * 36;
                        if (mx >= lx && mx < lx + 240 && my >= y0 - 4 && my <= y0 + 18) {
                            drag_idx = i;
                            vals[i] = dlg_slider_at(mx, lx, 240, smin[i], smax[i]);
                            if (kind == AIM_ADJ_LEVELS && vals[0] >= vals[1]) {
                                if (i == 0) vals[1] = vals[0] + 1;
                                else        vals[0] = vals[1] - 1;
                            }
                            draw_adj_edit_dlg(dlg, kind, vals, lx, sy, by);
                            if (app->prefs.live_drag_preview) need_preview = TRUE;
                            break;
                        }
                    }
                    if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 74) {
                            if (kind == AIM_ADJ_LEVELS) { vals[0] = 0; vals[1] = 255; vals[2] = 100; }
                            else { vals[0] = 0; vals[1] = 0; vals[2] = 0; }
                            draw_adj_edit_dlg(dlg, kind, vals, lx, sy, by);
                            need_preview = TRUE;
                        } else if (mx >= lx + 83 && mx < lx + 157) {
                            ok = TRUE; done = TRUE;
                        } else if (mx >= lx + 166 && mx < lx + 240) {
                            done = TRUE;
                        }
                    }
                } else if (code == SELECTUP && drag_idx >= 0) {
                    drag_idx = -1;
                    need_preview = TRUE;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_idx >= 0) {
                int32_t nv = dlg_slider_at(mx, lx, 240, smin[drag_idx], smax[drag_idx]);
                if (nv != vals[drag_idx]) {
                    vals[drag_idx] = nv;
                    if (kind == AIM_ADJ_LEVELS && vals[0] >= vals[1]) {
                        if (drag_idx == 0) vals[1] = vals[0] + 1;
                        else               vals[0] = vals[1] - 1;
                    }
                    draw_adj_edit_dlg(dlg, kind, vals, lx, sy, by);
                    if (app->prefs.live_drag_preview) need_preview = TRUE;
                }
            }
        }
    }

    CloseWindow(dlg);
    /* Restore original before committing undoable update or cancelling */
    act->adj_p0 = orig[0];
    act->adj_p1 = orig[1];
    act->adj_p2 = orig[2];
    if (ok) {
        aim_doc_update_adjustment_layer(doc, doc->active_layer, vals[0], vals[1], vals[2]);
        amiga_panels_draw_layers(app);
    } else {
        aim_doc_mark_all_dirty(doc);
    }
    amiga_canvas_flush_dirty(app);
}

/* ==================== Interactive Free Transform / Perspective Dialog (Module 5) ==================== */

static int32_t ft_sin_q8(int32_t deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    int32_t sign = 1;
    if (deg >= 180) { deg -= 180; sign = -1; }
    if (deg > 90)   { deg = 180 - deg; }
    int32_t p = deg * (180 - deg);
    return sign * ((4 * p * 256) / (40500 - p));
}

/* Pure-integer atan2 approximation in degrees (-180..+180) */
static int32_t ft_atan2_deg(int32_t dy, int32_t dx) {
    if (dx == 0 && dy == 0) return 0;
    int32_t ax = dx < 0 ? -dx : dx;
    int32_t ay = dy < 0 ? -dy : dy;
    int32_t deg;
    if (ax >= ay) {
        /* 0..45 deg: ~45 * (ay/ax) + correction */
        int32_t r = (ay * 256) / ax;
        deg = (45 * r + ((r * (256 - r)) * 16) / 256) / 256;
    } else {
        int32_t r = (ax * 256) / ay;
        deg = 90 - (45 * r + ((r * (256 - r)) * 16) / 256) / 256;
    }
    if (dx < 0) deg = 180 - deg;
    if (dy < 0) deg = -deg;
    return deg;
}

static void draw_free_transform_dlg(struct Window *dlg, int32_t mode,
                                    const AimPoint corners[4],
                                    int32_t lx, int32_t mode_y, int32_t act_y,
                                    int32_t info_y, int32_t by) {
    dlg_fill_bg(dlg);
    struct RastPort *rp = dlg->RPort;

    dlg_label(rp, lx, mode_y - 4, "Drag Mode (Canvas Handles)");
    dlg_button(rp, lx,       mode_y, 76, 20, "Persp",  mode == 0);
    dlg_button(rp, lx + 82,  mode_y, 76, 20, "Scale",  mode == 1);
    dlg_button(rp, lx + 164, mode_y, 76, 20, "Rotate", mode == 2);

    dlg_button(rp, lx,       act_y, 76, 20, "Flip H", FALSE);
    dlg_button(rp, lx + 82,  act_y, 76, 20, "Flip V", FALSE);
    dlg_button(rp, lx + 164, act_y, 76, 20, "Reset",  FALSE);

    int32_t min_x = corners[0].x, max_x = corners[0].x;
    int32_t min_y = corners[0].y, max_y = corners[0].y;
    for (int i = 1; i < 4; i++) {
        if (corners[i].x < min_x) min_x = corners[i].x;
        if (corners[i].x > max_x) max_x = corners[i].x;
        if (corners[i].y < min_y) min_y = corners[i].y;
        if (corners[i].y > max_y) max_y = corners[i].y;
    }
    char info[48];
    snprintf(info, sizeof(info), "Box: %ldx%ld (Drag corners)",
             (long)(max_x - min_x), (long)(max_y - min_y));
    dlg_label(rp, lx, info_y, info);

    dlg_button(rp, lx,       by, 114, 22, "Apply",  TRUE);
    dlg_button(rp, lx + 126, by, 114, 22, "Cancel", FALSE);
}

static void ft_restore_layer(AimLayer *l, const AimPixel *orig_pix, const uint8_t *orig_mask,
                             int32_t ow, int32_t oh, int32_t ox, int32_t oy) {
    size_t cnt = (size_t)ow * (size_t)oh;
    if (l->width != ow || l->height != oh) {
        AimPixel *np = (AimPixel *)malloc(cnt * sizeof(AimPixel));
        uint8_t  *nm = orig_mask ? (uint8_t *)malloc(cnt) : NULL;
        if (!np || (orig_mask && !nm)) { free(np); free(nm); return; }
        free(l->pixels); l->pixels = np;
        if (l->mask) { free(l->mask); l->mask = NULL; }
        l->mask = nm;
        l->width = ow; l->height = oh;
    }
    memcpy(l->pixels, orig_pix, cnt * sizeof(AimPixel));
    if (orig_mask && l->mask) memcpy(l->mask, orig_mask, cnt);
    l->offset_x = ox;
    l->offset_y = oy;
}

void amiga_dialog_free_transform(AmigaApp *app) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    if (!doc || !app->win_canvas) return;
    AimLayer *act = aim_doc_active_layer(doc);
    if (!act || act->locked || act->is_group || act->adj_kind != AIM_ADJ_NONE) {
        amiga_show_message(app, "Free Transform",
                           "Select an unlocked pixel layer first.");
        return;
    }

    int32_t ow = act->width, oh = act->height;
    int32_t ox = act->offset_x, oy = act->offset_y;
    size_t cnt = (size_t)ow * (size_t)oh;
    AimPixel *orig_pix = (AimPixel *)malloc(cnt * sizeof(AimPixel));
    uint8_t  *orig_msk = act->mask ? (uint8_t *)malloc(cnt) : NULL;
    if (!orig_pix || (act->mask && !orig_msk)) {
        free(orig_pix); free(orig_msk); return;
    }
    memcpy(orig_pix, act->pixels, cnt * sizeof(AimPixel));
    if (orig_msk) memcpy(orig_msk, act->mask, cnt);

    AimPoint def_c[4] = {
        { ox,      oy      },
        { ox + ow, oy      },
        { ox + ow, oy + oh },
        { ox,      oy + oh }
    };
    AimPoint corners[4];
    AimPoint drag_start_c[4];
    memcpy(corners, def_c, sizeof(corners));

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 12;
    int32_t mode_y = top_off + 12;
    int32_t act_y  = mode_y + 26;
    int32_t info_y = act_y + 34;
    int32_t by     = info_y + 12;
    int32_t ww     = lx + 240 + app->screen->WBorRight + 12;
    int32_t wh     = by + 34;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         app->screen->Width - ww - 16,
        WA_Top,          app->screen->Height - wh - 16,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Free Transform / Persp",
        WA_Flags,        WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                         WFLG_SMART_REFRESH,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_MOUSEBUTTONS |
                         IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { free(orig_pix); free(orig_msk); return; }

    int32_t mode = 0; /* 0=Persp, 1=Scale, 2=Rotate */
    int32_t drag_kind = -1; /* -1=none, 0..3=corner, 4=move, 5=rotate */
    int32_t drag_sx = 0, drag_sy = 0, rot_cx = 0, rot_cy = 0, rot_ang0 = 0;
    BOOL quad_drawn = FALSE;
    BOOL need_preview = FALSE;
    BOOL ok = FALSE, done = FALSE;

    draw_free_transform_dlg(dlg, mode, corners, lx, mode_y, act_y, info_y, by);
    amiga_canvas_xor_quad(app, corners, -1);
    quad_drawn = TRUE;

    ULONG dlg_mask = 1UL << dlg->UserPort->mp_SigBit;
    ULONG cvs_mask = app->canvas_port ? (1UL << app->canvas_port->mp_SigBit) : 0UL;

    while (!done) {
        if (need_preview) {
            if (quad_drawn) { amiga_canvas_xor_quad(app, corners, drag_kind); quad_drawn = FALSE; }
            ft_restore_layer(act, orig_pix, orig_msk, ow, oh, ox, oy);
            int32_t sp = doc->undo_pos, sc = doc->undo_count;
            aim_transform_quad_warp(doc, doc->active_layer, corners, false);
            if (doc->undo_pos > sp) { doc->undo_pos = sp; doc->undo_count = sc; }
            aim_doc_invalidate_caches(doc);
            aim_doc_mark_all_dirty(doc);
            amiga_canvas_flush_dirty(app);
            amiga_canvas_xor_quad(app, corners, drag_kind);
            quad_drawn = TRUE;
            draw_free_transform_dlg(dlg, mode, corners, lx, mode_y, act_y, info_y, by);
            need_preview = FALSE;
        }

        ULONG sigs = Wait(dlg_mask | cvs_mask);

        if (cvs_mask && (sigs & cvs_mask)) {
            struct IntuiMessage *cimsg;
            BOOL got_move = FALSE;
            WORD mmx = 0, mmy = 0;
            while ((cimsg = (struct IntuiMessage *)GetMsg(app->canvas_port)) != NULL) {
                ULONG cl   = cimsg->Class;
                UWORD code = cimsg->Code;
                WORD  mx   = cimsg->MouseX;
                WORD  my   = cimsg->MouseY;
                struct Window *cwin = cimsg->IDCMPWindow;
                ReplyMsg((struct Message *)cimsg);

                if (cwin != app->win_canvas) continue;
                if (cl == IDCMP_REFRESHWINDOW) {
                    BeginRefresh(cwin); EndRefresh(cwin, TRUE);
                    quad_drawn = FALSE;
                    amiga_canvas_redraw_all(app);
                    amiga_canvas_xor_quad(app, corners, drag_kind);
                    quad_drawn = TRUE;
                } else if (cl == IDCMP_RAWKEY) {
                    if (code == 0x45) done = TRUE;
                    else if (code == 0x44) { ok = TRUE; done = TRUE; }
                } else if (cl == IDCMP_MOUSEBUTTONS) {
                    if (code == SELECTDOWN) {
                        if (mx >= cwin->BorderLeft && mx < cwin->Width - cwin->BorderRight &&
                            my >= cwin->BorderTop  && my < cwin->Height - cwin->BorderBottom) {
                            /* Hit test corner handles in window coordinates (12px grab radius) */
                            int32_t hit = -1;
                            int32_t best_d2 = 12 * 12;
                            for (int i = 0; i < 4; i++) {
                                int32_t wx, wy;
                                amiga_canvas_doc_to_win(app, corners[i].x, corners[i].y, &wx, &wy);
                                int32_t ddx = mx - wx, ddy = my - wy;
                                int32_t d2 = ddx * ddx + ddy * ddy;
                                if (d2 <= best_d2) { best_d2 = d2; hit = i; }
                            }
                            int32_t dx, dy;
                            amiga_canvas_win_to_doc(app, mx, my, &dx, &dy);
                            drag_sx = dx; drag_sy = dy;
                            memcpy(drag_start_c, corners, sizeof(corners));
                            if (quad_drawn) { amiga_canvas_xor_quad(app, corners, -1); quad_drawn = FALSE; }
                            if (mode == 2) {
                                drag_kind = 5; /* Rotate around quad center */
                                rot_cx = (corners[0].x + corners[1].x + corners[2].x + corners[3].x) / 4;
                                rot_cy = (corners[0].y + corners[1].y + corners[2].y + corners[3].y) / 4;
                                rot_ang0 = ft_atan2_deg(dy - rot_cy, dx - rot_cx);
                            } else if (hit >= 0) {
                                drag_kind = hit;
                            } else {
                                drag_kind = 4; /* Translate entire quad */
                            }
                            amiga_canvas_xor_quad(app, corners, drag_kind);
                            quad_drawn = TRUE;
                        }
                    } else if (code == SELECTUP && drag_kind >= 0) {
                        if (quad_drawn) { amiga_canvas_xor_quad(app, corners, drag_kind); quad_drawn = FALSE; }
                        drag_kind = -1;
                        amiga_canvas_xor_quad(app, corners, -1);
                        quad_drawn = TRUE;
                        need_preview = TRUE;
                    }
                } else if (cl == IDCMP_MOUSEMOVE && drag_kind >= 0) {
                    got_move = TRUE; mmx = mx; mmy = my;
                }
            }

            if (got_move && drag_kind >= 0) {
                int32_t dx, dy;
                amiga_canvas_win_to_doc(app, mmx, mmy, &dx, &dy);
                if (quad_drawn) { amiga_canvas_xor_quad(app, corners, drag_kind); quad_drawn = FALSE; }

                if (drag_kind == 4) {
                    int32_t tx = dx - drag_sx, ty = dy - drag_sy;
                    for (int i = 0; i < 4; i++) {
                        corners[i].x = drag_start_c[i].x + tx;
                        corners[i].y = drag_start_c[i].y + ty;
                    }
                } else if (drag_kind == 5) {
                    int32_t ang = ft_atan2_deg(dy - rot_cy, dx - rot_cx) - rot_ang0;
                    int32_t sn = ft_sin_q8(ang);
                    int32_t cs = ft_sin_q8(ang + 90);
                    for (int i = 0; i < 4; i++) {
                        int32_t rx = drag_start_c[i].x - rot_cx;
                        int32_t ry = drag_start_c[i].y - rot_cy;
                        corners[i].x = rot_cx + ((rx * cs - ry * sn + 128) >> 8);
                        corners[i].y = rot_cy + ((rx * sn + ry * cs + 128) >> 8);
                    }
                } else if (mode == 1) {
                    /* Scale mode: scale relative to opposite anchor corner */
                    int32_t opp = (drag_kind + 2) & 3;
                    int32_t ax = drag_start_c[opp].x;
                    int32_t ay = drag_start_c[opp].y;
                    int32_t odx = drag_start_c[drag_kind].x - ax;
                    int32_t ody = drag_start_c[drag_kind].y - ay;
                    int32_t ndx = dx - ax;
                    int32_t ndy = dy - ay;
                    if (odx != 0 && ody != 0) {
                        for (int i = 0; i < 4; i++) {
                            corners[i].x = ax + (int32_t)(((int64_t)(drag_start_c[i].x - ax) * ndx) / odx);
                            corners[i].y = ay + (int32_t)(((int64_t)(drag_start_c[i].y - ay) * ndy) / ody);
                        }
                    }
                } else {
                    /* Perspective / 4-corner free warp */
                    corners[drag_kind].x = dx;
                    corners[drag_kind].y = dy;
                }

                amiga_canvas_xor_quad(app, corners, drag_kind);
                quad_drawn = TRUE;
            }
        }

        if (sigs & dlg_mask) {
            struct IntuiMessage *imsg;
            while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
                ULONG cl   = imsg->Class;
                UWORD code = imsg->Code;
                WORD  mx   = imsg->MouseX;
                WORD  my   = imsg->MouseY;
                ReplyMsg((struct Message *)imsg);

                if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
                else if (cl == IDCMP_RAWKEY) {
                    if (code == 0x45) done = TRUE;
                    else if (code == 0x44) { ok = TRUE; done = TRUE; }
                } else if (cl == IDCMP_REFRESHWINDOW) {
                    BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                    draw_free_transform_dlg(dlg, mode, corners, lx, mode_y, act_y, info_y, by);
                } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                    if (my >= mode_y && my < mode_y + 20) {
                        int32_t nm = mode;
                        if (mx >= lx && mx < lx + 76) nm = 0;
                        else if (mx >= lx + 82 && mx < lx + 158) nm = 1;
                        else if (mx >= lx + 164 && mx < lx + 240) nm = 2;
                        if (nm != mode) {
                            mode = nm;
                            draw_free_transform_dlg(dlg, mode, corners, lx, mode_y, act_y, info_y, by);
                        }
                    } else if (my >= act_y && my < act_y + 20) {
                        if (quad_drawn) { amiga_canvas_xor_quad(app, corners, -1); quad_drawn = FALSE; }
                        if (mx >= lx && mx < lx + 76) {
                            /* Flip H: swap TL<->TR and BL<->BR */
                            AimPoint t0 = corners[0]; corners[0] = corners[1]; corners[1] = t0;
                            AimPoint t3 = corners[3]; corners[3] = corners[2]; corners[2] = t3;
                            need_preview = TRUE;
                        } else if (mx >= lx + 82 && mx < lx + 158) {
                            /* Flip V: swap TL<->BL and TR<->BR */
                            AimPoint t0 = corners[0]; corners[0] = corners[3]; corners[3] = t0;
                            AimPoint t1 = corners[1]; corners[1] = corners[2]; corners[2] = t1;
                            need_preview = TRUE;
                        } else if (mx >= lx + 164 && mx < lx + 240) {
                            memcpy(corners, def_c, sizeof(corners));
                            need_preview = TRUE;
                        }
                        amiga_canvas_xor_quad(app, corners, -1);
                        quad_drawn = TRUE;
                    } else if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 114) { ok = TRUE; done = TRUE; }
                        else if (mx >= lx + 126 && mx < lx + 240) { done = TRUE; }
                    }
                }
            }
        }
    }

    if (quad_drawn) amiga_canvas_xor_quad(app, corners, -1);
    CloseWindow(dlg);

    /* Restore original layer cleanly, then apply final high-quality bilinear warp if confirmed */
    ft_restore_layer(act, orig_pix, orig_msk, ow, oh, ox, oy);
    free(orig_pix);
    free(orig_msk);

    if (ok) {
        amiga_busy_begin(app, NULL, "Applying Free Transform...");
        aim_transform_quad_warp(doc, doc->active_layer, corners, true);
        if (app->macro_rec.active) {
            aim_macro_recordf(&app->macro_rec, "PERSPECTIVE %ld %ld %ld %ld %ld %ld %ld %ld BILINEAR",
                              (long)corners[0].x, (long)corners[0].y,
                              (long)corners[1].x, (long)corners[1].y,
                              (long)corners[2].x, (long)corners[2].y,
                              (long)corners[3].x, (long)corners[3].y);
        }
        amiga_panels_sync_layers(app);
        amiga_canvas_flush_dirty(app);
        amiga_busy_end(app, NULL);
        return;
    } else {
        aim_doc_invalidate_caches(doc);
        aim_doc_mark_all_dirty(doc);
    }
    amiga_canvas_redraw_all(app);
}

/* ==================== Indexed Palette Editor Dialog (Module 6) ==================== */

static AimPalette g_pal_work;
static AimExportOptions g_opt_backup;

static const int32_t g_pal_counts[8] = { 2, 4, 8, 16, 32, 64, 128, 256 };
static const char *g_pal_count_lbls[8] = {
    "2 colors (1bp)", "4 colors (2bp)", "8 colors (3bp)", "16 colors (4bp)",
    "32 colors (5bp)", "64 colors (6bp)", "128 colors (7bp)", "256 colors (8bp)"
};
static const char *g_dither_lbls[AIM_DITHER_COUNT] = {
    "None", "Bayer 4x4", "Floyd-Steinberg", "Atkinson"
};

static int32_t pal_count_to_idx(int32_t cnt) {
    for (int32_t i = 0; i < 8; i++) {
        if (cnt <= g_pal_counts[i]) return i;
    }
    return 7;
}

static void draw_palette_editor_dlg(struct Window *dlg, const AimPalette *pal,
                                    AimDitherMode dither, int32_t sel_idx,
                                    int32_t lx, int32_t top_off) {
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);

    int32_t cidx = pal_count_to_idx(pal->count);
    amiga_dropdown_draw(dlg, lx,       top_off, 122, 20, g_pal_count_lbls[cidx]);
    amiga_dropdown_draw(dlg, lx + 128, top_off, 128, 20, g_dither_lbls[(int)dither % AIM_DITHER_COUNT]);

    /* 16x16 RTG color palette swatch grid (256x192) */
    int32_t gx = lx;
    int32_t gy = top_off + 28;
    const int32_t cw = 16, ch = 12;
    FillPixelArray(rp, (UWORD)(gx - 1), (UWORD)(gy - 1), (UWORD)(16 * cw + 2), (UWORD)(16 * ch + 2), AIM_UI_CTRL_LO);

    for (int32_t i = 0; i < 256; i++) {
        int32_t col = i & 15;
        int32_t row = i >> 4;
        int32_t sx = gx + col * cw;
        int32_t sy = gy + row * ch;

        if (i < pal->count) {
            if (pal->has_transparent && i == pal->trans_index) {
                FillPixelArray(rp, (UWORD)sx, (UWORD)sy, (UWORD)(cw - 1), (UWORD)(ch - 1), 0xFFB0B0B0UL);
                FillPixelArray(rp, (UWORD)sx, (UWORD)sy, 7, 5, 0xFF606060UL);
                FillPixelArray(rp, (UWORD)(sx + 7), (UWORD)(sy + 5), 8, 6, 0xFF606060UL);
            } else {
                AimPixel c = pal->colors[i];
                ULONG rgb = ((ULONG)c.r << 16) | ((ULONG)c.g << 8) | (ULONG)c.b;
                FillPixelArray(rp, (UWORD)sx, (UWORD)sy, (UWORD)(cw - 1), (UWORD)(ch - 1), rgb);
            }
            if (pal->locked[i]) {
                /* Crisp gold lock indicator dot in top-right corner */
                FillPixelArray(rp, (UWORD)(sx + cw - 5), (UWORD)(sy + 1), 3, 3, 0xFFFFD040UL);
            }
        } else {
            FillPixelArray(rp, (UWORD)sx, (UWORD)sy, (UWORD)(cw - 1), (UWORD)(ch - 1), AIM_UI_WELL);
        }

        if (i == sel_idx) {
            FillPixelArray(rp, (UWORD)sx, (UWORD)sy, (UWORD)(cw - 1), 1, 0xFFFFFFFFUL);
            FillPixelArray(rp, (UWORD)sx, (UWORD)(sy + ch - 2), (UWORD)(cw - 1), 1, 0xFFFFFFFFUL);
            FillPixelArray(rp, (UWORD)sx, (UWORD)sy, 1, (UWORD)(ch - 1), 0xFFFFFFFFUL);
            FillPixelArray(rp, (UWORD)(sx + cw - 2), (UWORD)sy, 1, (UWORD)(ch - 1), 0xFFFFFFFFUL);
        }
    }

    /* Selected swatch preview + RGB readout */
    int32_t iy = gy + 16 * ch + 8;
    AimPixel sc = (sel_idx >= 0 && sel_idx < pal->count) ? pal->colors[sel_idx] : aim_rgba(0, 0, 0, 255);
    ULONG srgb = ((ULONG)sc.r << 16) | ((ULONG)sc.g << 8) | (ULONG)sc.b;
    FillPixelArray(rp, (UWORD)lx, (UWORD)iy, 24, 16, srgb);
    FillPixelArray(rp, (UWORD)lx, (UWORD)iy, 24, 1, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)lx, (UWORD)(iy + 15), 24, 1, AIM_UI_CTRL_LO);

    char info[64];
    const char *tag = (pal->has_transparent && sel_idx == pal->trans_index) ? " [TRN]"
                      : (pal->locked[sel_idx] ? " [LCK]" : "");
    snprintf(info, sizeof(info), "#%03ld R:%03ld G:%03ld B:%03ld%s",
             (long)sel_idx, (long)sc.r, (long)sc.g, (long)sc.b, tag);
    dlg_label(rp, lx + 30, iy + 11, info);

    /* Action rows */
    int32_t r1y = iy + 24;
    dlg_button(rp, lx,       r1y, 82, 20, "Re-Quant", FALSE);
    dlg_button(rp, lx + 87,  r1y, 82, 20, pal->locked[sel_idx] ? "Unlock" : "Lock", pal->locked[sel_idx] != 0);
    dlg_button(rp, lx + 174, r1y, 82, 20, "Transp", pal->has_transparent && pal->trans_index == sel_idx);

    int32_t r2y = r1y + 24;
    dlg_button(rp, lx,       r2y, 125, 20, "Set = FG Color", FALSE);
    dlg_button(rp, lx + 131, r2y, 125, 20, "Pick -> FG", FALSE);

    int32_t by = r2y + 28;
    dlg_button(rp, lx,       by, 125, 22, "Use Palette", TRUE);
    dlg_button(rp, lx + 131, by, 125, 22, "Cancel", FALSE);
}

BOOL amiga_dialog_palette_editor(AmigaApp *app) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    if (!doc) return FALSE;

    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    AimExportOptions *o = &app->export_opts;
    if (o->use_custom_palette && o->palette.count >= 2) {
        g_pal_work = o->palette;
    } else {
        aim_palette_init(&g_pal_work, o->idx_colors);
        aim_palette_quantize(doc->display, doc->width, doc->height,
                             o->idx_colors, o->gif_transparent, &g_pal_work);
    }

    AimDitherMode dither = o->dither_mode;
    int32_t sel_idx = 0;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t win_w = 256 + lx * 2;
    int32_t win_h = top_off + 28 + 192 + 8 + 24 + 24 + 28 + 34;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)amiga_loc_str(MSG_PALETTE_TITLE, "Indexed Palette Editor"),
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) return FALSE;

    draw_palette_editor_dlg(dlg, &g_pal_work, dither, sel_idx, lx, top_off);

    int32_t gy = top_off + 28;
    int32_t iy = gy + 192 + 8;
    int32_t r1y = iy + 24;
    int32_t r2y = r1y + 24;
    int32_t by  = r2y + 28;

    BOOL done = FALSE, ok = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_palette_editor_dlg(dlg, &g_pal_work, dither, sel_idx, lx, top_off);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                if (my >= top_off && my < top_off + 20) {
                    if (mx >= lx && mx < lx + 122) {
                        int32_t cur = pal_count_to_idx(g_pal_work.count);
                        int32_t pick = amiga_dropdown_popup(app, dlg, lx, top_off + 20, 140,
                                                            g_pal_count_lbls, 8, cur);
                        if (pick >= 0 && pick < 8) {
                            g_pal_work.count = g_pal_counts[pick];
                            if (sel_idx >= g_pal_work.count) sel_idx = g_pal_work.count - 1;
                            aim_palette_quantize(doc->display, doc->width, doc->height,
                                                 g_pal_work.count, g_pal_work.has_transparent, &g_pal_work);
                            draw_palette_editor_dlg(dlg, &g_pal_work, dither, sel_idx, lx, top_off);
                        }
                    } else if (mx >= lx + 128 && mx < lx + 256) {
                        int32_t pick = amiga_dropdown_popup(app, dlg, lx + 128, top_off + 20, 128,
                                                            g_dither_lbls, AIM_DITHER_COUNT, (int32_t)dither);
                        if (pick >= 0 && pick < AIM_DITHER_COUNT) {
                            dither = (AimDitherMode)pick;
                            draw_palette_editor_dlg(dlg, &g_pal_work, dither, sel_idx, lx, top_off);
                        }
                    }
                } else if (mx >= lx && mx < lx + 256 && my >= gy && my < gy + 192) {
                    int32_t col = (mx - lx) / 16;
                    int32_t row = (my - gy) / 12;
                    int32_t idx = row * 16 + col;
                    if (idx >= 0 && idx < g_pal_work.count) {
                        sel_idx = idx;
                        draw_palette_editor_dlg(dlg, &g_pal_work, dither, sel_idx, lx, top_off);
                    }
                } else if (my >= r1y && my < r1y + 20) {
                    if (mx >= lx && mx < lx + 82) {
                        aim_palette_quantize(doc->display, doc->width, doc->height,
                                             g_pal_work.count, g_pal_work.has_transparent, &g_pal_work);
                        draw_palette_editor_dlg(dlg, &g_pal_work, dither, sel_idx, lx, top_off);
                    } else if (mx >= lx + 87 && mx < lx + 169) {
                        g_pal_work.locked[sel_idx] = g_pal_work.locked[sel_idx] ? 0 : 1;
                        draw_palette_editor_dlg(dlg, &g_pal_work, dither, sel_idx, lx, top_off);
                    } else if (mx >= lx + 174 && mx < lx + 256) {
                        if (g_pal_work.has_transparent && g_pal_work.trans_index == sel_idx) {
                            g_pal_work.has_transparent = false;
                        } else {
                            g_pal_work.has_transparent = true;
                            g_pal_work.trans_index = sel_idx;
                        }
                        draw_palette_editor_dlg(dlg, &g_pal_work, dither, sel_idx, lx, top_off);
                    }
                } else if (my >= r2y && my < r2y + 20) {
                    if (mx >= lx && mx < lx + 125) {
                        g_pal_work.colors[sel_idx] = app->editor.fg_color;
                        g_pal_work.colors[sel_idx].a = 255;
                        g_pal_work.locked[sel_idx] = 1;
                        draw_palette_editor_dlg(dlg, &g_pal_work, dither, sel_idx, lx, top_off);
                    } else if (mx >= lx + 131 && mx < lx + 256) {
                        app->editor.fg_color = g_pal_work.colors[sel_idx];
                        app->editor.fg_color.a = 255;
                        amiga_colorwheel_redraw(app);
                    }
                } else if (my >= by && my < by + 22) {
                    if (mx >= lx && mx < lx + 125) { ok = TRUE; done = TRUE; }
                    else if (mx >= lx + 131 && mx < lx + 256) { done = TRUE; }
                }
            }
        }
    }

    CloseWindow(dlg);
    if (ok) {
        o->palette            = g_pal_work;
        o->idx_colors         = g_pal_work.count;
        o->dither_mode        = dither;
        o->gif_transparent    = g_pal_work.has_transparent;
        o->use_custom_palette = true;
    }
    return ok;
}

/* ==================== Unified Interactive Export Options Dialog (Module 6) ==================== */

static void draw_export_options_dlg(struct Window *dlg, AimFileFormat fmt,
                                    const AimExportOptions *o,
                                    int32_t lx, int32_t top_off, int32_t cw) {
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);
    char buf[64];

    if (fmt == AIM_FMT_JPEG) {
        snprintf(buf, sizeof(buf), "JPEG Quality: %ld%%", (long)o->jpg_quality);
        dlg_slider(rp, lx, top_off + 14, cw, buf, o->jpg_quality, 1, 100);

        static const char *sub_names[2] = { "4:4:4 (Sharpest Chroma)", "4:2:0 (Smaller File)" };
        dlg_label(rp, lx, top_off + 47, "Chroma Subsampling");
        amiga_dropdown_draw(dlg, lx, top_off + 51, cw, 20, sub_names[o->jpg_sub420 ? 1 : 0]);

        dlg_label(rp, lx, top_off + 85, "Color Space");
        dlg_button(rp, lx, top_off + 89, cw, 20,
                   o->jpg_grayscale ? "Grayscale (1-Channel)" : "RGB Color (YCbCr)",
                   o->jpg_grayscale);

        dlg_label(rp, lx, top_off + 123, "Transparency Matte Color");
        ULONG mrgb = ((ULONG)o->jpg_matte.r << 16) | ((ULONG)o->jpg_matte.g << 8) | (ULONG)o->jpg_matte.b;
        FillPixelArray(rp, (UWORD)lx, (UWORD)(top_off + 128), 26, 20, mrgb);
        FillPixelArray(rp, (UWORD)lx, (UWORD)(top_off + 128), 26, 1, AIM_UI_CTRL_HI);
        FillPixelArray(rp, (UWORD)lx, (UWORD)(top_off + 147), 26, 1, AIM_UI_CTRL_LO);
        dlg_button(rp, lx + 32,  top_off + 128, 50, 20, "White", FALSE);
        dlg_button(rp, lx + 86,  top_off + 128, 50, 20, "Black", FALSE);
        dlg_button(rp, lx + 140, top_off + 128, 52, 20, "FG",    FALSE);
        dlg_button(rp, lx + 196, top_off + 128, 52, 20, "BG",    FALSE);

        dlg_button(rp, lx,       top_off + 162, 120, 22, "Export JPEG...", TRUE);
        dlg_button(rp, lx + 128, top_off + 162, 120, 22, "Cancel", FALSE);
    } else if (fmt == AIM_FMT_PNG) {
        static const char *lvl_names[3]  = { "Fast (Uncompressed)", "Balanced (Deflate)", "Best (Deflate)" };
        static const char *mode_names[4] = { "RGBA 32-bit (Alpha)", "RGB 24-bit", "Grayscale 8-bit", "Indexed PNG8 (PLTE)" };
        static const char *flt_names[5]  = { "None", "Sub", "Up", "Paeth", "Adaptive (Auto)" };

        dlg_label(rp, lx, top_off + 9,  "Compression Level");
        amiga_dropdown_draw(dlg, lx, top_off + 13, cw, 20, lvl_names[o->png_level % 3]);

        dlg_label(rp, lx, top_off + 47, "Color Mode");
        amiga_dropdown_draw(dlg, lx, top_off + 51, cw, 20, mode_names[o->png_color_mode % 4]);

        dlg_label(rp, lx, top_off + 85, "Row Filter Strategy");
        amiga_dropdown_draw(dlg, lx, top_off + 89, cw, 20, flt_names[o->png_filter % 5]);

        if (o->png_color_mode == 3) {
            snprintf(buf, sizeof(buf), "PNG8: %ldc | %s",
                     (long)o->idx_colors, aim_dither_mode_name(o->dither_mode));
            dlg_label(rp, lx, top_off + 123, buf);
            dlg_button(rp, lx,       top_off + 128, 120, 20, "Edit Palette...", FALSE);
            dlg_button(rp, lx + 128, top_off + 128, 120, 20,
                       o->gif_transparent ? "Transp: ON" : "Transp: OFF", o->gif_transparent);
        } else {
            dlg_label(rp, lx, top_off + 132, "Select Indexed PNG8 to customize palette.");
        }

        dlg_button(rp, lx,       top_off + 162, 120, 22, "Export PNG...", TRUE);
        dlg_button(rp, lx + 128, top_off + 162, 120, 22, "Cancel", FALSE);
    } else if (fmt == AIM_FMT_TIFF) {
        static const char *comp_names[3] = { "Uncompressed", "PackBits RLE", "Deflate (ZIP)" };
        static const char *fmt_names[2]  = { "RGB 24-bit", "RGBA 32-bit (Alpha)" };
        static const char *end_names[2]  = { "Little-Endian (II / PC)", "Big-Endian (MM / Amiga)" };

        dlg_label(rp, lx, top_off + 9,  "Compression");
        amiga_dropdown_draw(dlg, lx, top_off + 13, cw, 20, comp_names[o->tiff_comp % 3]);

        dlg_label(rp, lx, top_off + 47, "Pixel Format");
        amiga_dropdown_draw(dlg, lx, top_off + 51, cw, 20, fmt_names[o->tiff_rgba ? 1 : 0]);

        dlg_label(rp, lx, top_off + 85, "Byte Order");
        amiga_dropdown_draw(dlg, lx, top_off + 89, cw, 20, end_names[o->tiff_big_endian ? 1 : 0]);

        dlg_button(rp, lx,       top_off + 128, 120, 22, "Export TIFF...", TRUE);
        dlg_button(rp, lx + 128, top_off + 128, 120, 22, "Cancel", FALSE);
    } else {
        /* GIF89a or Classic Indexed IFF-ILBM */
        BOOL is_gif = (fmt == AIM_FMT_GIF);
        int32_t cidx = pal_count_to_idx(o->idx_colors);

        dlg_label(rp, lx, top_off + 9, "Palette Size");
        amiga_dropdown_draw(dlg, lx, top_off + 13, cw, 20, g_pal_count_lbls[cidx]);

        dlg_label(rp, lx, top_off + 47, "Dithering");
        amiga_dropdown_draw(dlg, lx, top_off + 51, cw, 20, g_dither_lbls[(int)o->dither_mode % AIM_DITHER_COUNT]);

        if (is_gif) {
            dlg_button(rp, lx,       top_off + 85, 120, 20,
                       o->gif_transparent ? "Transp: ON" : "Transp: OFF", o->gif_transparent);
            dlg_button(rp, lx + 128, top_off + 85, 120, 20,
                       o->gif_interlaced ? "Interlace: ON" : "Interlace: OFF", o->gif_interlaced);
        } else {
            dlg_button(rp, lx, top_off + 85, cw, 20,
                       o->gif_transparent ? "Transparent Index: ON" : "Transparent Index: OFF",
                       o->gif_transparent);
        }

        snprintf(buf, sizeof(buf), o->use_custom_palette ? "Edit Palette (Custom)..." : "Edit Palette (Auto)...");
        dlg_button(rp, lx, top_off + 114, cw, 20, buf, o->use_custom_palette);

        dlg_button(rp, lx,       top_off + 148, 120, 22, is_gif ? "Export GIF..." : "Export ILBM...", TRUE);
        dlg_button(rp, lx + 128, top_off + 148, 120, 22, "Cancel", FALSE);
    }
}

BOOL amiga_dialog_configure_export_options(AmigaApp *app, AimFileFormat fmt) {
    if (!app) return FALSE;

    AimExportOptions *o = &app->export_opts;
    g_opt_backup = *o;

    const char *title = amiga_loc_str(MSG_EXPORT_TITLE, "Export Options");
    int32_t body_h = 192;

    switch (fmt) {
    case AIM_FMT_JPEG:
        title = "Export JPEG Options"; body_h = 192;
        break;
    case AIM_FMT_PNG:
        title = "Export PNG Options"; body_h = 192;
        break;
    case AIM_FMT_TIFF:
        title = "Export TIFF Options"; body_h = 158;
        break;
    case AIM_FMT_GIF:
        title = "Export GIF89a Options"; body_h = 178;
        break;
    case AIM_FMT_ILBM_IDX:
        title = "Export Indexed IFF-ILBM"; body_h = 178;
        break;
    default:
        return FALSE;
    }

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    const int32_t cw = 248;
    int32_t win_w = cw + lx * 2;
    int32_t win_h = top_off + body_h + 10;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)title,
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                      WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW |
                      IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) return FALSE;

    draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);

    BOOL done = FALSE, do_export = FALSE, drag_q = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { do_export = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTUP) {
                drag_q = FALSE;
            } else if (cl == IDCMP_MOUSEMOVE && drag_q && fmt == AIM_FMT_JPEG) {
                int32_t q = dlg_slider_at(mx, lx, cw, 1, 100);
                if (q != o->jpg_quality) {
                    o->jpg_quality = q;
                    char qbuf[48];
                    snprintf(qbuf, sizeof(qbuf), "JPEG Quality: %ld%%", (long)o->jpg_quality);
                    dlg_slider(dlg->RPort, lx, top_off + 14, cw, qbuf, o->jpg_quality, 1, 100);
                }
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                if (fmt == AIM_FMT_JPEG) {
                    if (mx >= lx && mx < lx + cw && my >= top_off + 10 && my < top_off + 30) {
                        drag_q = TRUE;
                        o->jpg_quality = dlg_slider_at(mx, lx, cw, 1, 100);
                        draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);
                    } else if (mx >= lx && mx < lx + cw && my >= top_off + 51 && my < top_off + 71) {
                        static const char *sub_opts[2] = { "4:4:4 (Sharpest Chroma)", "4:2:0 (Smaller File)" };
                        int32_t s = amiga_dropdown_popup(app, dlg, lx, top_off + 71, cw, sub_opts, 2, o->jpg_sub420 ? 1 : 0);
                        if (s >= 0) { o->jpg_sub420 = (s == 1); draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw); }
                    } else if (mx >= lx && mx < lx + cw && my >= top_off + 89 && my < top_off + 109) {
                        o->jpg_grayscale = !o->jpg_grayscale;
                        draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);
                    } else if (my >= top_off + 128 && my < top_off + 148) {
                        if (mx >= lx + 32 && mx < lx + 82)       o->jpg_matte = aim_rgba(255, 255, 255, 255);
                        else if (mx >= lx + 86 && mx < lx + 136) o->jpg_matte = aim_rgba(0, 0, 0, 255);
                        else if (mx >= lx + 140 && mx < lx + 192) o->jpg_matte = app->editor.fg_color;
                        else if (mx >= lx + 196 && mx < lx + 248) o->jpg_matte = app->editor.bg_color;
                        draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);
                    } else if (my >= top_off + 162 && my < top_off + 184) {
                        if (mx >= lx && mx < lx + 120) { do_export = TRUE; done = TRUE; }
                        else if (mx >= lx + 128 && mx < lx + 248) done = TRUE;
                    }
                } else if (fmt == AIM_FMT_PNG) {
                    if (mx >= lx && mx < lx + cw && my >= top_off + 13 && my < top_off + 33) {
                        static const char *lvl_opts[3] = { "Fast (Uncompressed)", "Balanced (Deflate)", "Best (Deflate)" };
                        int32_t s = amiga_dropdown_popup(app, dlg, lx, top_off + 33, cw, lvl_opts, 3, o->png_level);
                        if (s >= 0) { o->png_level = s; draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw); }
                    } else if (mx >= lx && mx < lx + cw && my >= top_off + 51 && my < top_off + 71) {
                        static const char *mode_opts[4] = { "RGBA 32-bit (Alpha)", "RGB 24-bit", "Grayscale 8-bit", "Indexed PNG8 (PLTE)" };
                        int32_t s = amiga_dropdown_popup(app, dlg, lx, top_off + 71, cw, mode_opts, 4, o->png_color_mode);
                        if (s >= 0) { o->png_color_mode = s; draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw); }
                    } else if (mx >= lx && mx < lx + cw && my >= top_off + 89 && my < top_off + 109) {
                        static const char *flt_opts[5] = { "None", "Sub", "Up", "Paeth", "Adaptive (Auto)" };
                        int32_t s = amiga_dropdown_popup(app, dlg, lx, top_off + 109, cw, flt_opts, 5, o->png_filter);
                        if (s >= 0) { o->png_filter = s; draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw); }
                    } else if (o->png_color_mode == 3 && my >= top_off + 128 && my < top_off + 148) {
                        if (mx >= lx && mx < lx + 120) {
                            amiga_dialog_palette_editor(app);
                            draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);
                        } else if (mx >= lx + 128 && mx < lx + 248) {
                            o->gif_transparent = !o->gif_transparent;
                            draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);
                        }
                    } else if (my >= top_off + 162 && my < top_off + 184) {
                        if (mx >= lx && mx < lx + 120) { do_export = TRUE; done = TRUE; }
                        else if (mx >= lx + 128 && mx < lx + 248) done = TRUE;
                    }
                } else if (fmt == AIM_FMT_TIFF) {
                    if (mx >= lx && mx < lx + cw && my >= top_off + 13 && my < top_off + 33) {
                        static const char *comp_opts[3] = { "Uncompressed", "PackBits RLE", "Deflate (ZIP)" };
                        int32_t s = amiga_dropdown_popup(app, dlg, lx, top_off + 33, cw, comp_opts, 3, o->tiff_comp);
                        if (s >= 0) { o->tiff_comp = s; draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw); }
                    } else if (mx >= lx && mx < lx + cw && my >= top_off + 51 && my < top_off + 71) {
                        static const char *fmt_opts[2] = { "RGB 24-bit", "RGBA 32-bit (Alpha)" };
                        int32_t s = amiga_dropdown_popup(app, dlg, lx, top_off + 71, cw, fmt_opts, 2, o->tiff_rgba ? 1 : 0);
                        if (s >= 0) { o->tiff_rgba = (s == 1); draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw); }
                    } else if (mx >= lx && mx < lx + cw && my >= top_off + 89 && my < top_off + 109) {
                        static const char *end_opts[2] = { "Little-Endian (II / PC)", "Big-Endian (MM / Amiga)" };
                        int32_t s = amiga_dropdown_popup(app, dlg, lx, top_off + 109, cw, end_opts, 2, o->tiff_big_endian ? 1 : 0);
                        if (s >= 0) { o->tiff_big_endian = (s == 1); draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw); }
                    } else if (my >= top_off + 128 && my < top_off + 150) {
                        if (mx >= lx && mx < lx + 120) { do_export = TRUE; done = TRUE; }
                        else if (mx >= lx + 128 && mx < lx + 248) done = TRUE;
                    }
                } else {
                    /* GIF89a or Indexed IFF-ILBM */
                    BOOL is_gif = (fmt == AIM_FMT_GIF);
                    if (mx >= lx && mx < lx + cw && my >= top_off + 13 && my < top_off + 33) {
                        int32_t cur = pal_count_to_idx(o->idx_colors);
                        int32_t s = amiga_dropdown_popup(app, dlg, lx, top_off + 33, cw, g_pal_count_lbls, 8, cur);
                        if (s >= 0 && s < 8) {
                            o->idx_colors = g_pal_counts[s];
                            o->use_custom_palette = false;
                            draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);
                        }
                    } else if (mx >= lx && mx < lx + cw && my >= top_off + 51 && my < top_off + 71) {
                        int32_t s = amiga_dropdown_popup(app, dlg, lx, top_off + 71, cw,
                                                         g_dither_lbls, AIM_DITHER_COUNT, (int32_t)o->dither_mode);
                        if (s >= 0 && s < AIM_DITHER_COUNT) {
                            o->dither_mode = (AimDitherMode)s;
                            draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);
                        }
                    } else if (my >= top_off + 85 && my < top_off + 105) {
                        if (is_gif) {
                            if (mx >= lx && mx < lx + 120) o->gif_transparent = !o->gif_transparent;
                            else if (mx >= lx + 128 && mx < lx + 248) o->gif_interlaced = !o->gif_interlaced;
                        } else if (mx >= lx && mx < lx + cw) {
                            o->gif_transparent = !o->gif_transparent;
                        }
                        draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);
                    } else if (mx >= lx && mx < lx + cw && my >= top_off + 114 && my < top_off + 134) {
                        amiga_dialog_palette_editor(app);
                        draw_export_options_dlg(dlg, fmt, o, lx, top_off, cw);
                    } else if (my >= top_off + 148 && my < top_off + 170) {
                        if (mx >= lx && mx < lx + 120) { do_export = TRUE; done = TRUE; }
                        else if (mx >= lx + 128 && mx < lx + 248) done = TRUE;
                    }
                }
            }
        }
    }

    CloseWindow(dlg);

    if (!do_export) {
        *o = g_opt_backup;
        return FALSE;
    }
    return TRUE;
}

void amiga_dialog_export_options(AmigaApp *app, AimFileFormat fmt) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    if (!doc) return;
    if (!amiga_dialog_configure_export_options(app, fmt)) return;

    const char *def_file = "export.png";
    const char *asl_title = "Export Image";
    switch (fmt) {
    case AIM_FMT_JPEG:     def_file = "export.jpg";     asl_title = "Export JPEG Image";       break;
    case AIM_FMT_PNG:      def_file = "export.png";     asl_title = "Export PNG Image";        break;
    case AIM_FMT_TIFF:     def_file = "export.tif";     asl_title = "Export TIFF Image";       break;
    case AIM_FMT_GIF:      def_file = "export.gif";     asl_title = "Export GIF Image";        break;
    case AIM_FMT_ILBM_IDX: def_file = "export_idx.iff"; asl_title = "Export Indexed IFF-ILBM"; break;
    default: break;
    }

    char path[256];
    if (amiga_asl_request_file(app, asl_title, TRUE, def_file, path, sizeof(path))) {
        amiga_busy_begin(app, NULL, "Exporting image...");
        AimError err = aim_io_save_ex(doc, path, fmt, &app->export_opts);
        amiga_busy_end(app, NULL);
        if (err != AIM_OK) {
            amiga_show_message(app, "Export Failed", "Could not write exported image file.");
        }
    }
}

/* =========================================================================
 * Module 2: Interactive Batch Process Dialog (ARexx -> Batch Process...)
 * ========================================================================= */

static const AimFileFormat g_batch_fmts[12] = {
    AIM_FMT_PNG, AIM_FMT_JPEG, AIM_FMT_TIFF, AIM_FMT_GIF,
    AIM_FMT_ILBM24, AIM_FMT_ILBM_IDX, AIM_FMT_HAM8, AIM_FMT_HAM6,
    AIM_FMT_EHB, AIM_FMT_TGA, AIM_FMT_BMP, AIM_FMT_AIM
};

static const char *g_batch_fmt_lbls[12] = {
    "PNG (32/24/8-bit)", "JPEG (JFIF)", "TIFF (RGB/RGBA)", "GIF89a (Indexed)",
    "IFF-ILBM 24-bit", "Indexed IFF-ILBM", "AGA HAM8 (IFF)", "OCS HAM6 (IFF)",
    "EHB 64-Color (IFF)", "Truevision TGA", "Windows BMP", "AIM Layered (.aim)"
};

static BOOL batch_has_image_ext(const char *fn) {
    if (!fn) return FALSE;
    const char *dot = strrchr(fn, '.');
    if (!dot || dot == fn) return FALSE;
    static const char *exts[] = {
        ".aim", ".psd", ".png", ".jpg", ".jpeg", ".tif", ".tiff",
        ".gif", ".tga", ".bmp", ".ppm", ".iff", ".ilbm"
    };
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
        const char *a = dot, *b = exts[i];
        BOOL eq = TRUE;
        while (*a && *b) {
            unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
            if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
            if (ca != cb) { eq = FALSE; break; }
        }
        if (eq && *a == '\0' && *b == '\0') return TRUE;
    }
    return FALSE;
}

static BOOL batch_fmt_has_options(AimFileFormat fmt) {
    return fmt == AIM_FMT_PNG || fmt == AIM_FMT_JPEG || fmt == AIM_FMT_TIFF ||
           fmt == AIM_FMT_GIF || fmt == AIM_FMT_ILBM_IDX;
}

static void draw_batch_progress(struct Window *dlg, int32_t lx, int32_t py, int32_t cw,
                                int32_t cur, int32_t total, const char *status) {
    struct RastPort *rp = dlg->RPort;
    FillPixelArray(rp, (UWORD)lx, (UWORD)py, (UWORD)cw, 36, AIM_UI_BG);
    dlg_label(rp, lx, py + 10, status ? status : "Ready.");

    int32_t by = py + 16;
    int32_t bh = 16;
    FillPixelArray(rp, (UWORD)lx, (UWORD)by, (UWORD)cw, (UWORD)bh, AIM_UI_WELL);
    if (total > 0 && cur > 0) {
        int32_t fw = (cur * (cw - 2)) / total;
        if (fw > cw - 2) fw = cw - 2;
        if (fw > 0) {
            FillPixelArray(rp, (UWORD)(lx + 1), (UWORD)(by + 1), (UWORD)fw, (UWORD)(bh - 2), AIM_UI_ACCENT);
        }
    }
    char pct[32];
    if (total > 0) {
        snprintf(pct, sizeof(pct), "%ld / %ld (%ld%%)",
                 (long)cur, (long)total, (long)((cur * 100) / total));
    } else {
        snprintf(pct, sizeof(pct), "0%%");
    }
    dlg_label(rp, lx + cw / 2 - (int32_t)(strlen(pct) * 4), by + 11, pct);
}

static void draw_batch_dialog(struct Window *dlg, struct Gadget *glist,
                              int32_t lx, int32_t top_off, int32_t cw,
                              int32_t fmt_idx, BOOL running,
                              int32_t cur, int32_t total, const char *status) {
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);

    dlg_label(rp, lx, top_off + 9, "Input Drawer:");
    dlg_button(rp, lx + cw - 72, top_off + 13, 72, 18, "Browse...", FALSE);

    dlg_label(rp, lx, top_off + 47, "Output Drawer:");
    dlg_button(rp, lx + cw - 72, top_off + 51, 72, 18, "Browse...", FALSE);

    dlg_label(rp, lx, top_off + 85, "Filename Pattern ({name}, {num}, {ext}):");

    dlg_label(rp, lx, top_off + 123, "ARexx Macro Script (optional .rexx):");
    dlg_button(rp, lx + cw - 122, top_off + 127, 68, 18, "Browse...", FALSE);
    dlg_button(rp, lx + cw - 50,  top_off + 127, 50, 18, "Clear", FALSE);

    dlg_label(rp, lx, top_off + 161, "Target Export Format:");
    amiga_dropdown_draw(dlg, lx, top_off + 165, cw - 100, 20, g_batch_fmt_lbls[fmt_idx]);
    dlg_button(rp, lx + cw - 92, top_off + 165, 92, 20,
               batch_fmt_has_options(g_batch_fmts[fmt_idx]) ? "Options..." : "(No Opts)", FALSE);

    draw_batch_progress(dlg, lx, top_off + 196, cw, cur, total, status);

    int32_t by = top_off + 242;
    dlg_button(rp, lx, by, 140, 22, running ? "Running..." : "Start Batch", !running);
    dlg_button(rp, lx + cw - 110, by, 110, 22, running ? "Cancel Batch" : "Close", FALSE);

    RefreshGList(glist, dlg, NULL, -1);
    GT_RefreshWindow(dlg, NULL);
}

static BOOL batch_poll_cancel(struct Window *dlg, int32_t lx, int32_t top_off, int32_t cw) {
    int32_t by = top_off + 242;
    BOOL cancelled = FALSE;
    struct IntuiMessage *imsg;
    while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
        ULONG cl   = imsg->Class;
        UWORD code = imsg->Code;
        WORD  mx   = imsg->MouseX;
        WORD  my   = imsg->MouseY;
        GT_ReplyIMsg(imsg);
        if (cl == IDCMP_CLOSEWINDOW) {
            cancelled = TRUE;
        } else if (cl == IDCMP_RAWKEY && code == 0x45) {
            cancelled = TRUE;
        } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
            if (mx >= lx + cw - 110 && mx < lx + cw && my >= by && my < by + 22) {
                cancelled = TRUE;
            }
        }
    }
    return cancelled;
}

void amiga_dialog_batch_process(AmigaApp *app) {
    if (!app || !app->screen || !app->visual_info) return;

    static char s_in_dir[256]  = "Samples";
    static char s_out_dir[256] = "RAM:AIM_Batch";
    static char s_pattern[96]  = "{name}_batch.{ext}";
    static char s_macro[256]   = "";
    static int32_t s_fmt_idx   = 0;

    struct Gadget *glist = NULL;
    struct Gadget *gad = CreateContext(&glist);
    if (!gad) return;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    const int32_t cw = 380;

    struct NewGadget ng;
    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;
    ng.ng_LeftEdge   = lx;
    ng.ng_Height     = 18;
    ng.ng_GadgetText = NULL;

    ng.ng_TopEdge  = top_off + 13;
    ng.ng_Width    = cw - 78;
    ng.ng_GadgetID = 1;
    struct Gadget *g_in = CreateGadget(STRING_KIND, gad, &ng,
        GTST_String, (ULONG)s_in_dir, GTST_MaxChars, sizeof(s_in_dir) - 1, TAG_DONE);
    gad = g_in;

    ng.ng_TopEdge  = top_off + 51;
    ng.ng_Width    = cw - 78;
    ng.ng_GadgetID = 2;
    struct Gadget *g_out = CreateGadget(STRING_KIND, gad, &ng,
        GTST_String, (ULONG)s_out_dir, GTST_MaxChars, sizeof(s_out_dir) - 1, TAG_DONE);
    gad = g_out;

    ng.ng_TopEdge  = top_off + 89;
    ng.ng_Width    = cw;
    ng.ng_GadgetID = 3;
    struct Gadget *g_pat = CreateGadget(STRING_KIND, gad, &ng,
        GTST_String, (ULONG)s_pattern, GTST_MaxChars, sizeof(s_pattern) - 1, TAG_DONE);
    gad = g_pat;

    ng.ng_TopEdge  = top_off + 127;
    ng.ng_Width    = cw - 128;
    ng.ng_GadgetID = 4;
    struct Gadget *g_mac = CreateGadget(STRING_KIND, gad, &ng,
        GTST_String, (ULONG)s_macro, GTST_MaxChars, sizeof(s_macro) - 1, TAG_DONE);
    gad = g_mac;

    if (!gad) { FreeGadgets(glist); return; }

    int32_t ww = cw + lx * 2;
    int32_t wh = top_off + 276;
    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - ww) / 2,
        WA_Top,       (app->screen->Height - wh) / 2,
        WA_Width,     ww,
        WA_Height,    wh,
        WA_Title,     (ULONG)"Interactive Batch Processor",
        WA_Gadgets,   (ULONG)glist,
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_MOUSEBUTTONS |
                      IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { FreeGadgets(glist); return; }

    char status[128] = "Choose drawers & options, then click Start Batch.";
    int32_t prog_cur = 0, prog_tot = 0;
    draw_batch_dialog(dlg, glist, lx, top_off, cw, s_fmt_idx, FALSE, prog_cur, prog_tot, status);

    BOOL done = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_CLOSEWINDOW) {
                done = TRUE;
            } else if (cl == IDCMP_RAWKEY && code == 0x45) {
                done = TRUE;
            } else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(dlg); GT_EndRefresh(dlg, TRUE);
                draw_batch_dialog(dlg, glist, lx, top_off, cw, s_fmt_idx, FALSE, prog_cur, prog_tot, status);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                snprintf(s_in_dir,  sizeof(s_in_dir),  "%s", (const char *)((struct StringInfo *)g_in->SpecialInfo)->Buffer);
                snprintf(s_out_dir, sizeof(s_out_dir), "%s", (const char *)((struct StringInfo *)g_out->SpecialInfo)->Buffer);
                snprintf(s_pattern, sizeof(s_pattern), "%s", (const char *)((struct StringInfo *)g_pat->SpecialInfo)->Buffer);
                snprintf(s_macro,   sizeof(s_macro),   "%s", (const char *)((struct StringInfo *)g_mac->SpecialInfo)->Buffer);

                if (mx >= lx + cw - 72 && mx < lx + cw && my >= top_off + 13 && my < top_off + 31) {
                    char pick[256];
                    if (amiga_asl_request_drawer(app, "Select Input Drawer", s_in_dir, pick, sizeof(pick))) {
                        snprintf(s_in_dir, sizeof(s_in_dir), "%s", pick);
                        GT_SetGadgetAttrs(g_in, dlg, NULL, GTST_String, (ULONG)s_in_dir, TAG_DONE);
                    }
                } else if (mx >= lx + cw - 72 && mx < lx + cw && my >= top_off + 51 && my < top_off + 69) {
                    char pick[256];
                    if (amiga_asl_request_drawer(app, "Select Output Drawer", s_out_dir, pick, sizeof(pick))) {
                        snprintf(s_out_dir, sizeof(s_out_dir), "%s", pick);
                        GT_SetGadgetAttrs(g_out, dlg, NULL, GTST_String, (ULONG)s_out_dir, TAG_DONE);
                    }
                } else if (mx >= lx + cw - 122 && mx < lx + cw - 54 && my >= top_off + 127 && my < top_off + 145) {
                    char pick[256];
                    if (amiga_asl_request_file(app, "Select ARexx Macro (.rexx)", FALSE, "Scripts/", pick, sizeof(pick))) {
                        snprintf(s_macro, sizeof(s_macro), "%s", pick);
                        GT_SetGadgetAttrs(g_mac, dlg, NULL, GTST_String, (ULONG)s_macro, TAG_DONE);
                    }
                } else if (mx >= lx + cw - 50 && mx < lx + cw && my >= top_off + 127 && my < top_off + 145) {
                    s_macro[0] = '\0';
                    GT_SetGadgetAttrs(g_mac, dlg, NULL, GTST_String, (ULONG)s_macro, TAG_DONE);
                } else if (mx >= lx && mx < lx + cw - 100 && my >= top_off + 165 && my < top_off + 185) {
                    int32_t sel = amiga_dropdown_popup(app, dlg, lx, top_off + 185, cw - 100,
                                                       g_batch_fmt_lbls, 12, s_fmt_idx);
                    if (sel >= 0 && sel < 12) {
                        s_fmt_idx = sel;
                        draw_batch_dialog(dlg, glist, lx, top_off, cw, s_fmt_idx, FALSE, prog_cur, prog_tot, status);
                    }
                } else if (mx >= lx + cw - 92 && mx < lx + cw && my >= top_off + 165 && my < top_off + 185) {
                    if (batch_fmt_has_options(g_batch_fmts[s_fmt_idx])) {
                        amiga_dialog_configure_export_options(app, g_batch_fmts[s_fmt_idx]);
                    }
                } else if (mx >= lx + cw - 110 && mx < lx + cw && my >= top_off + 242 && my < top_off + 264) {
                    done = TRUE;
                } else if (mx >= lx && mx < lx + 140 && my >= top_off + 242 && my < top_off + 264) {
                    if (!s_in_dir[0] || !s_out_dir[0]) {
                        snprintf(status, sizeof(status), "Error: Specify both Input and Output drawers.");
                        draw_batch_progress(dlg, lx, top_off + 196, cw, 0, 0, status);
                        continue;
                    }

                    char **files = NULL;
                    int32_t fcount = 0, fcap = 0;
                    BPTR dlock = Lock((STRPTR)s_in_dir, ACCESS_READ);
                    if (!dlock) {
                        snprintf(status, sizeof(status), "Error: Input drawer not found.");
                        draw_batch_progress(dlg, lx, top_off + 196, cw, 0, 0, status);
                        continue;
                    }
                    struct FileInfoBlock *fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
                    if (fib) {
                        if (Examine(dlock, fib) && fib->fib_DirEntryType > 0) {
                            while (ExNext(dlock, fib)) {
                                if (fib->fib_DirEntryType >= 0) continue;
                                const char *fn = (const char *)fib->fib_FileName;
                                if (!batch_has_image_ext(fn)) continue;
                                if (fcount >= fcap) {
                                    int32_t ncap = (fcap == 0) ? 32 : fcap * 2;
                                    char **nf = (char **)realloc(files, (size_t)ncap * sizeof(char *));
                                    if (!nf) break;
                                    files = nf;
                                    fcap = ncap;
                                }
                                size_t flen = strlen(fn) + 1;
                                files[fcount] = (char *)malloc(flen);
                                if (files[fcount]) {
                                    memcpy(files[fcount], fn, flen);
                                    fcount++;
                                }
                            }
                        }
                        FreeDosObject(DOS_FIB, fib);
                    }
                    UnLock(dlock);

                    if (fcount == 0) {
                        free(files);
                        snprintf(status, sizeof(status), "No supported image files found in input drawer.");
                        draw_batch_progress(dlg, lx, top_off + 196, cw, 0, 0, status);
                        continue;
                    }

                    BPTR olock = Lock((STRPTR)s_out_dir, ACCESS_READ);
                    if (!olock) olock = CreateDir((STRPTR)s_out_dir);
                    if (olock) UnLock(olock);

                    AimEditorState *bed = (AimEditorState *)calloc(1, sizeof(AimEditorState));
                    if (!bed) {
                        for (int32_t i = 0; i < fcount; i++) free(files[i]);
                        free(files);
                        continue;
                    }
                    aim_editor_init(bed, 16, 16);
                    bed->fg_color = app->editor.fg_color;
                    bed->bg_color = app->editor.bg_color;
                    AimScriptCtx bctx;
                    aim_script_init(&bctx, bed, &app->export_opts, NULL);
                    bctx.batch_mode = true;

                    AimFileFormat target_fmt = g_batch_fmts[s_fmt_idx];
                    const char *ext = aim_batch_format_ext(target_fmt);
                    int32_t ok_n = 0, fail_n = 0;
                    BOOL cancelled = FALSE;
                    prog_tot = fcount;
                    prog_cur = 0;
                    draw_batch_dialog(dlg, glist, lx, top_off, cw, s_fmt_idx, TRUE, 0, fcount, "Starting batch...");

                    for (int32_t i = 0; i < fcount; i++) {
                        if (batch_poll_cancel(dlg, lx, top_off, cw)) {
                            cancelled = TRUE;
                            break;
                        }
                        snprintf(status, sizeof(status), "Processing %ld/%ld: %.32s",
                                 (long)(i + 1), (long)fcount, files[i]);
                        draw_batch_progress(dlg, lx, top_off + 196, cw, i, fcount, status);

                        char in_path[320];
                        snprintf(in_path, sizeof(in_path), "%s", s_in_dir);
                        AddPart((STRPTR)in_path, (STRPTR)files[i], sizeof(in_path));

                        AimDocument *bdoc = aim_io_load(in_path, NULL);
                        if (!bdoc) {
                            fail_n++;
                        } else {
                            aim_editor_set_doc(bed, bdoc);
                            if (s_macro[0]) {
                                int32_t merr = 0;
                                aim_script_run_rexx_file(&bctx, s_macro, &merr);
                            }
                            char out_name[160];
                            aim_batch_format_output_name(s_pattern, files[i], i + 1, ext,
                                                         out_name, sizeof(out_name));
                            char out_path[320];
                            snprintf(out_path, sizeof(out_path), "%s", s_out_dir);
                            AddPart((STRPTR)out_path, (STRPTR)out_name, sizeof(out_path));

                            if (bed->doc && aim_io_save_ex(bed->doc, out_path, target_fmt, &app->export_opts) == AIM_OK) {
                                ok_n++;
                            } else {
                                fail_n++;
                            }
                        }

                        prog_cur = i + 1;
                        draw_batch_progress(dlg, lx, top_off + 196, cw, prog_cur, fcount, status);
                    }

                    aim_editor_shutdown(bed);
                    free(bed);
                    for (int32_t i = 0; i < fcount; i++) free(files[i]);
                    free(files);

                    if (cancelled) {
                        snprintf(status, sizeof(status), "Cancelled: %ld ok, %ld failed (of %ld).",
                                 (long)ok_n, (long)fail_n, (long)fcount);
                    } else {
                        snprintf(status, sizeof(status), "Finished: %ld ok, %ld failed -> %.24s",
                                 (long)ok_n, (long)fail_n, s_out_dir);
                    }
                    draw_batch_dialog(dlg, glist, lx, top_off, cw, s_fmt_idx, FALSE, prog_cur, prog_tot, status);
                }
            }
        }
    }

    CloseWindow(dlg);
    FreeGadgets(glist);
}

/* =========================================================================
 * Module 3: Tile Grid, Sprite Sheet Import/Export & Flipbook Animation UI
 * ========================================================================= */

static void draw_tile_grid_dlg(struct Window *dlg, struct Gadget *glist,
                               int32_t lx, int32_t top_off, BOOL show_grid) {
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);
    dlg_label(rp, lx,       top_off + 9,  "Tile Width (px)");
    dlg_label(rp, lx + 124, top_off + 9,  "Tile Height (px)");
    dlg_label(rp, lx,       top_off + 47, "Presets");
    dlg_button(rp, lx,       top_off + 52, 54, 20, "8x8",   FALSE);
    dlg_button(rp, lx + 60,  top_off + 52, 54, 20, "16x16", FALSE);
    dlg_button(rp, lx + 120, top_off + 52, 54, 20, "32x32", FALSE);
    dlg_button(rp, lx + 180, top_off + 52, 54, 20, "64x64", FALSE);
    dlg_button(rp, lx,       top_off + 80, 234, 20,
               show_grid ? "Show Tile Grid: ON" : "Show Tile Grid: OFF", show_grid);
    dlg_button(rp, lx,       top_off + 110, 112, 22, "OK",     TRUE);
    dlg_button(rp, lx + 122, top_off + 110, 112, 22, "Cancel", FALSE);
    if (glist) {
        RefreshGList(glist, dlg, NULL, -1);
        GT_RefreshWindow(dlg, NULL);
    }
}

void amiga_dialog_tile_grid(AmigaApp *app) {
    if (!app) return;
    int32_t tw = app->prefs.tile_grid_w > 0 ? app->prefs.tile_grid_w : 16;
    int32_t th = app->prefs.tile_grid_h > 0 ? app->prefs.tile_grid_h : 16;
    BOOL show = app->prefs.show_tile_grid ? TRUE : FALSE;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t win_w = 234 + lx * 2;
    int32_t win_h = top_off + 144;

    struct Gadget *glist = NULL;
    struct Gadget *g = CreateContext(&glist);
    struct NewGadget ng;

    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;
    ng.ng_LeftEdge   = (WORD)lx;
    ng.ng_TopEdge    = (WORD)(top_off + 14);
    ng.ng_Width      = 110;
    ng.ng_Height     = 18;
    ng.ng_GadgetID   = 1;
    struct Gadget *g_w = g = CreateGadget(INTEGER_KIND, g, &ng,
                                          GTIN_Number, tw, GTIN_MaxChars, 4, TAG_DONE);
    ng.ng_LeftEdge   = (WORD)(lx + 124);
    ng.ng_GadgetID   = 2;
    struct Gadget *g_h = g = CreateGadget(INTEGER_KIND, g, &ng,
                                          GTIN_Number, th, GTIN_MaxChars, 4, TAG_DONE);
    if (!g_w || !g_h) {
        if (glist) FreeGadgets(glist);
        return;
    }

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)"Tile Grid Size",
        WA_Gadgets,   (ULONG)glist,
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                      IDCMP_GADGETUP | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) {
        FreeGadgets(glist);
        return;
    }

    draw_tile_grid_dlg(dlg, glist, lx, top_off, show);

    BOOL ok = FALSE, done = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(dlg); GT_EndRefresh(dlg, TRUE);
                draw_tile_grid_dlg(dlg, glist, lx, top_off, show);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                if (my >= top_off + 52 && my < top_off + 72) {
                    int32_t preset = 0;
                    if (mx >= lx && mx < lx + 54) preset = 8;
                    else if (mx >= lx + 60 && mx < lx + 114) preset = 16;
                    else if (mx >= lx + 120 && mx < lx + 174) preset = 32;
                    else if (mx >= lx + 180 && mx < lx + 234) preset = 64;
                    if (preset > 0) {
                        GT_SetGadgetAttrs(g_w, dlg, NULL, GTIN_Number, preset, TAG_DONE);
                        GT_SetGadgetAttrs(g_h, dlg, NULL, GTIN_Number, preset, TAG_DONE);
                    }
                } else if (my >= top_off + 80 && my < top_off + 100 && mx >= lx && mx < lx + 234) {
                    show = !show;
                    draw_tile_grid_dlg(dlg, glist, lx, top_off, show);
                } else if (my >= top_off + 110 && my < top_off + 132) {
                    if (mx >= lx && mx < lx + 112) { ok = TRUE; done = TRUE; }
                    else if (mx >= lx + 122 && mx < lx + 234) { done = TRUE; }
                }
            }
        }
    }

    int32_t out_w = (int32_t)((struct StringInfo *)g_w->SpecialInfo)->LongInt;
    int32_t out_h = (int32_t)((struct StringInfo *)g_h->SpecialInfo)->LongInt;
    CloseWindow(dlg);
    FreeGadgets(glist);

    if (ok) {
        if (out_w < 2) out_w = 2;
        if (out_w > 512) out_w = 512;
        if (out_h < 2) out_h = 2;
        if (out_h > 512) out_h = 512;
        app->prefs.tile_grid_w = out_w;
        app->prefs.tile_grid_h = out_h;
        app->prefs.show_tile_grid = show != FALSE;
        amiga_canvas_redraw_all(app);
    }
}

static void draw_import_sheet_dlg(struct Window *dlg, struct Gadget *glist,
                                  int32_t lx, int32_t top_off,
                                  int32_t sw, int32_t sh, int32_t tw, int32_t th,
                                  BOOL skip_empty) {
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);
    char info[64];
    snprintf(info, sizeof(info), "Sheet Image: %ldx%ld px", (long)sw, (long)sh);
    dlg_label(rp, lx, top_off + 10, info);
    dlg_label(rp, lx,       top_off + 28, "Tile Width (px)");
    dlg_label(rp, lx + 124, top_off + 28, "Tile Height (px)");
    dlg_button(rp, lx,       top_off + 60, 54, 20, "8x8",   FALSE);
    dlg_button(rp, lx + 60,  top_off + 60, 54, 20, "16x16", FALSE);
    dlg_button(rp, lx + 120, top_off + 60, 54, 20, "32x32", FALSE);
    dlg_button(rp, lx + 180, top_off + 60, 54, 20, "64x64", FALSE);
    dlg_button(rp, lx, top_off + 86, 234, 20,
               skip_empty ? "Skip Empty Tiles: ON" : "Skip Empty Tiles: OFF", skip_empty);

    int32_t cols = (tw > 0) ? (sw / tw) : 0;
    int32_t rows = (th > 0) ? (sh / th) : 0;
    int32_t total = cols * rows;
    snprintf(info, sizeof(info), "Grid: %ldx%ld = %ld tiles (max %ld)",
             (long)cols, (long)rows, (long)total, (long)AIM_MAX_LAYERS);
    dlg_label(rp, lx, top_off + 122, info);

    dlg_button(rp, lx,       top_off + 134, 112, 22, "Import", TRUE);
    dlg_button(rp, lx + 122, top_off + 134, 112, 22, "Cancel", FALSE);
    if (glist) {
        RefreshGList(glist, dlg, NULL, -1);
        GT_RefreshWindow(dlg, NULL);
    }
}

void amiga_dialog_import_spritesheet(AmigaApp *app) {
    if (!app) return;
    char path[256];
    if (!amiga_asl_request_file(app, "Import Sprite Sheet Image", FALSE, "", path, sizeof(path))) {
        return;
    }

    amiga_busy_begin(app, NULL, "Loading sprite sheet...");
    AimDocument *sheet_doc = aim_io_load(path, NULL);
    amiga_busy_end(app, NULL);
    if (!sheet_doc) {
        amiga_show_message(app, "Import Failed", "Could not load the selected sprite sheet image.");
        return;
    }
    aim_doc_mark_all_dirty(sheet_doc);
    aim_doc_composite(sheet_doc);

    int32_t sw = sheet_doc->width, sh = sheet_doc->height;
    int32_t tw = app->prefs.tile_grid_w > 0 ? app->prefs.tile_grid_w : 16;
    int32_t th = app->prefs.tile_grid_h > 0 ? app->prefs.tile_grid_h : 16;
    if (tw > sw) tw = sw;
    if (th > sh) th = sh;
    BOOL skip_empty = TRUE;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t win_w = 234 + lx * 2;
    int32_t win_h = top_off + 168;

    struct Gadget *glist = NULL;
    struct Gadget *g = CreateContext(&glist);
    struct NewGadget ng;

    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;
    ng.ng_LeftEdge   = (WORD)lx;
    ng.ng_TopEdge    = (WORD)(top_off + 34);
    ng.ng_Width      = 110;
    ng.ng_Height     = 18;
    ng.ng_GadgetID   = 1;
    struct Gadget *g_w = g = CreateGadget(INTEGER_KIND, g, &ng,
                                          GTIN_Number, tw, GTIN_MaxChars, 4, TAG_DONE);
    ng.ng_LeftEdge   = (WORD)(lx + 124);
    ng.ng_GadgetID   = 2;
    struct Gadget *g_h = g = CreateGadget(INTEGER_KIND, g, &ng,
                                          GTIN_Number, th, GTIN_MaxChars, 4, TAG_DONE);
    if (!g_w || !g_h) {
        if (glist) FreeGadgets(glist);
        aim_doc_destroy(sheet_doc);
        return;
    }

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)"Import Sprite Sheet -> Layers",
        WA_Gadgets,   (ULONG)glist,
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                      IDCMP_GADGETUP | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) {
        FreeGadgets(glist);
        aim_doc_destroy(sheet_doc);
        return;
    }

    draw_import_sheet_dlg(dlg, glist, lx, top_off, sw, sh, tw, th, skip_empty);

    BOOL ok = FALSE, done = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(dlg); GT_EndRefresh(dlg, TRUE);
                tw = (int32_t)((struct StringInfo *)g_w->SpecialInfo)->LongInt;
                th = (int32_t)((struct StringInfo *)g_h->SpecialInfo)->LongInt;
                draw_import_sheet_dlg(dlg, glist, lx, top_off, sw, sh, tw, th, skip_empty);
            } else if (cl == IDCMP_GADGETUP) {
                tw = (int32_t)((struct StringInfo *)g_w->SpecialInfo)->LongInt;
                th = (int32_t)((struct StringInfo *)g_h->SpecialInfo)->LongInt;
                draw_import_sheet_dlg(dlg, glist, lx, top_off, sw, sh, tw, th, skip_empty);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                if (my >= top_off + 60 && my < top_off + 80) {
                    int32_t preset = 0;
                    if (mx >= lx && mx < lx + 54) preset = 8;
                    else if (mx >= lx + 60 && mx < lx + 114) preset = 16;
                    else if (mx >= lx + 120 && mx < lx + 174) preset = 32;
                    else if (mx >= lx + 180 && mx < lx + 234) preset = 64;
                    if (preset > 0) {
                        tw = preset; th = preset;
                        GT_SetGadgetAttrs(g_w, dlg, NULL, GTIN_Number, tw, TAG_DONE);
                        GT_SetGadgetAttrs(g_h, dlg, NULL, GTIN_Number, th, TAG_DONE);
                        draw_import_sheet_dlg(dlg, glist, lx, top_off, sw, sh, tw, th, skip_empty);
                    }
                } else if (my >= top_off + 86 && my < top_off + 106 && mx >= lx && mx < lx + 234) {
                    skip_empty = !skip_empty;
                    tw = (int32_t)((struct StringInfo *)g_w->SpecialInfo)->LongInt;
                    th = (int32_t)((struct StringInfo *)g_h->SpecialInfo)->LongInt;
                    draw_import_sheet_dlg(dlg, glist, lx, top_off, sw, sh, tw, th, skip_empty);
                } else if (my >= top_off + 134 && my < top_off + 156) {
                    if (mx >= lx && mx < lx + 112) { ok = TRUE; done = TRUE; }
                    else if (mx >= lx + 122 && mx < lx + 234) { done = TRUE; }
                }
            }
        }
    }

    tw = (int32_t)((struct StringInfo *)g_w->SpecialInfo)->LongInt;
    th = (int32_t)((struct StringInfo *)g_h->SpecialInfo)->LongInt;
    CloseWindow(dlg);
    FreeGadgets(glist);

    if (ok && tw > 0 && th > 0 && tw <= sw && th <= sh) {
        amiga_busy_begin(app, NULL, "Slicing sprite sheet...");
        AimDocument *res = aim_spritesheet_import(sheet_doc->composite, sw, sh,
                                                  tw, th, skip_empty != FALSE);
        aim_doc_destroy(sheet_doc);
        if (res) {
            app->prefs.tile_grid_w = tw;
            app->prefs.tile_grid_h = th;
            if (amiga_mdi_open_doc(app, res) < 0) {
                aim_editor_set_doc(&app->editor, res);
                if (app->active_doc_slot >= 0) app->docs[app->active_doc_slot].doc = res;
                amiga_panels_sync_layers(app);
                amiga_canvas_sync_scrollbars(app);
                amiga_canvas_redraw_all(app);
            }
            amiga_busy_end(app, NULL);
        } else {
            amiga_busy_end(app, NULL);
            amiga_show_message(app, "Import Failed",
                               "No tiles could be extracted (try smaller tile size or disable Skip Empty).");
        }
    } else {
        aim_doc_destroy(sheet_doc);
    }
}

static int32_t count_export_frames(const AimDocument *doc, BOOL vis_only) {
    if (!doc) return 0;
    int32_t n = 0;
    for (int32_t i = 0; i < doc->layer_count; i++) {
        const AimLayer *l = doc->layers[i];
        if (!l || l->is_group || l->adj_kind != AIM_ADJ_NONE) continue;
        if (vis_only && !l->visible) continue;
        n++;
    }
    return n;
}

static void draw_export_sheet_dlg(struct Window *dlg, struct Gadget *glist,
                                  int32_t lx, int32_t top_off,
                                  const AimDocument *doc, int32_t cols, int32_t pad,
                                  BOOL vis_only) {
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);
    int32_t n = count_export_frames(doc, vis_only);
    int32_t use_cols = cols;
    if (use_cols <= 0) {
        use_cols = 1;
        while (use_cols * use_cols < n) use_cols++;
    }
    if (use_cols > n && n > 0) use_cols = n;
    int32_t rows = (n > 0 && use_cols > 0) ? ((n + use_cols - 1) / use_cols) : 0;
    if (pad < 0) pad = 0;
    int32_t out_w = (use_cols > 0) ? (use_cols * doc->width  + (use_cols - 1) * pad) : 0;
    int32_t out_h = (rows > 0)     ? (rows     * doc->height + (rows - 1)     * pad) : 0;

    char info[64];
    snprintf(info, sizeof(info), "Frames: %ld | Output: %ldx%ld px (%ldx%ld)",
             (long)n, (long)out_w, (long)out_h, (long)use_cols, (long)rows);
    dlg_label(rp, lx, top_off + 10, info);
    dlg_label(rp, lx,       top_off + 28, "Columns (0=Auto)");
    dlg_label(rp, lx + 132, top_off + 28, "Padding (px)");

    dlg_button(rp, lx,       top_off + 60, 58, 20, "Auto", FALSE);
    dlg_button(rp, lx + 64,  top_off + 60, 58, 20, "4",    FALSE);
    dlg_button(rp, lx + 128, top_off + 60, 58, 20, "8",    FALSE);
    dlg_button(rp, lx + 192, top_off + 60, 58, 20, "16",   FALSE);

    dlg_button(rp, lx, top_off + 88, 250, 20,
               vis_only ? "Visible Layers Only: ON" : "Visible Layers Only: OFF", vis_only);

    dlg_button(rp, lx,       top_off + 118, 82, 22, "Open Doc",    TRUE);
    dlg_button(rp, lx + 86,  top_off + 118, 98, 22, "Save PNG...", FALSE);
    dlg_button(rp, lx + 188, top_off + 118, 62, 22, "Cancel",      FALSE);
    if (glist) {
        RefreshGList(glist, dlg, NULL, -1);
        GT_RefreshWindow(dlg, NULL);
    }
}

void amiga_dialog_export_spritesheet(AmigaApp *app) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    if (!doc) return;

    int32_t cols = 0, pad = 0;
    BOOL vis_only = TRUE;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t win_w = 250 + lx * 2;
    int32_t win_h = top_off + 152;

    struct Gadget *glist = NULL;
    struct Gadget *g = CreateContext(&glist);
    struct NewGadget ng;

    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;
    ng.ng_LeftEdge   = (WORD)lx;
    ng.ng_TopEdge    = (WORD)(top_off + 34);
    ng.ng_Width      = 120;
    ng.ng_Height     = 18;
    ng.ng_GadgetID   = 1;
    struct Gadget *g_c = g = CreateGadget(INTEGER_KIND, g, &ng,
                                          GTIN_Number, cols, GTIN_MaxChars, 3, TAG_DONE);
    ng.ng_LeftEdge   = (WORD)(lx + 132);
    ng.ng_Width      = 118;
    ng.ng_GadgetID   = 2;
    struct Gadget *g_p = g = CreateGadget(INTEGER_KIND, g, &ng,
                                          GTIN_Number, pad, GTIN_MaxChars, 3, TAG_DONE);
    if (!g_c || !g_p) {
        if (glist) FreeGadgets(glist);
        return;
    }

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)"Export Layers -> Sprite Sheet",
        WA_Gadgets,   (ULONG)glist,
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                      IDCMP_GADGETUP | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) {
        FreeGadgets(glist);
        return;
    }

    draw_export_sheet_dlg(dlg, glist, lx, top_off, doc, cols, pad, vis_only);

    int32_t action = 0; /* 0=cancel, 1=open doc, 2=save png */
    BOOL done = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { action = 1; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW || cl == IDCMP_GADGETUP) {
                if (cl == IDCMP_REFRESHWINDOW) { GT_BeginRefresh(dlg); GT_EndRefresh(dlg, TRUE); }
                cols = (int32_t)((struct StringInfo *)g_c->SpecialInfo)->LongInt;
                pad  = (int32_t)((struct StringInfo *)g_p->SpecialInfo)->LongInt;
                draw_export_sheet_dlg(dlg, glist, lx, top_off, doc, cols, pad, vis_only);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                if (my >= top_off + 60 && my < top_off + 80) {
                    int32_t nc = -1;
                    if (mx >= lx && mx < lx + 58) nc = 0;
                    else if (mx >= lx + 64 && mx < lx + 122) nc = 4;
                    else if (mx >= lx + 128 && mx < lx + 186) nc = 8;
                    else if (mx >= lx + 192 && mx < lx + 250) nc = 16;
                    if (nc >= 0) {
                        cols = nc;
                        GT_SetGadgetAttrs(g_c, dlg, NULL, GTIN_Number, cols, TAG_DONE);
                        pad = (int32_t)((struct StringInfo *)g_p->SpecialInfo)->LongInt;
                        draw_export_sheet_dlg(dlg, glist, lx, top_off, doc, cols, pad, vis_only);
                    }
                } else if (my >= top_off + 88 && my < top_off + 108 && mx >= lx && mx < lx + 250) {
                    vis_only = !vis_only;
                    cols = (int32_t)((struct StringInfo *)g_c->SpecialInfo)->LongInt;
                    pad  = (int32_t)((struct StringInfo *)g_p->SpecialInfo)->LongInt;
                    draw_export_sheet_dlg(dlg, glist, lx, top_off, doc, cols, pad, vis_only);
                } else if (my >= top_off + 118 && my < top_off + 140) {
                    if (mx >= lx && mx < lx + 82) { action = 1; done = TRUE; }
                    else if (mx >= lx + 86 && mx < lx + 184) { action = 2; done = TRUE; }
                    else if (mx >= lx + 188 && mx < lx + 250) { done = TRUE; }
                }
            }
        }
    }

    cols = (int32_t)((struct StringInfo *)g_c->SpecialInfo)->LongInt;
    pad  = (int32_t)((struct StringInfo *)g_p->SpecialInfo)->LongInt;
    CloseWindow(dlg);
    FreeGadgets(glist);

    if (action == 0) return;
    if (pad < 0) pad = 0;
    if (pad > 64) pad = 64;

    amiga_busy_begin(app, NULL, "Packing sprite sheet...");
    AimDocument *sheet = aim_spritesheet_export_doc(doc, cols, pad, vis_only != FALSE);
    amiga_busy_end(app, NULL);
    if (!sheet) {
        amiga_show_message(app, "Export Failed", "No renderable frames found to pack into a sprite sheet.");
        return;
    }

    if (action == 1) {
        if (amiga_mdi_open_doc(app, sheet) < 0) {
            aim_doc_destroy(sheet);
            amiga_show_message(app, "MDI Limit", "Maximum 8 open documents reached.");
        }
    } else if (action == 2) {
        char path[256];
        if (amiga_asl_request_file(app, "Save Sprite Sheet PNG", TRUE, "spritesheet.png", path, sizeof(path))) {
            amiga_busy_begin(app, NULL, "Saving Sprite Sheet PNG...");
            AimError err = aim_io_save_ex(sheet, path, AIM_FMT_PNG, &app->export_opts);
            amiga_busy_end(app, NULL);
            if (err != AIM_OK) {
                amiga_show_message(app, "Save Failed", "Could not save sprite sheet PNG.");
            }
        }
        aim_doc_destroy(sheet);
    }
}

/* ==================== Flipbook Animation Preview & Export Dialog ==================== */

#define FLIP_PREV_W 256
#define FLIP_PREV_H 192

static void draw_flipbook_preview(struct Window *dlg, const AimDocument *doc,
                                  const int32_t *frames, int32_t fcount, int32_t cur_f,
                                  BOOL onion, AimPixel *frame_buf, AimPixel *prev_buf,
                                  int32_t px, int32_t py) {
    struct RastPort *rp = dlg->RPort;
    aim_anim_render_flipbook_frame(doc, frames, fcount, cur_f, onion != FALSE, frame_buf);

    /* Aspect-fit doc into FLIP_PREV_W x FLIP_PREV_H well */
    int32_t dw = doc->width, dh = doc->height;
    int32_t rw = FLIP_PREV_W, rh = (dh * FLIP_PREV_W) / (dw > 0 ? dw : 1);
    if (rh > FLIP_PREV_H) {
        rh = FLIP_PREV_H;
        rw = (dw * FLIP_PREV_H) / (dh > 0 ? dh : 1);
    }
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;
    int32_t ox = (FLIP_PREV_W - rw) / 2;
    int32_t oy = (FLIP_PREV_H - rh) / 2;

    AimPixel bg = aim_rgba(32, 34, 42, 255);
    for (int32_t i = 0; i < FLIP_PREV_W * FLIP_PREV_H; i++) prev_buf[i] = bg;

    for (int32_t y = 0; y < rh; y++) {
        int32_t sy = (y * dh) / rh;
        if (sy >= dh) sy = dh - 1;
        const AimPixel *srow = frame_buf + (size_t)sy * (size_t)dw;
        AimPixel *drow = prev_buf + (size_t)(oy + y) * (size_t)FLIP_PREV_W + (size_t)ox;
        for (int32_t x = 0; x < rw; x++) {
            int32_t sx = (x * dw) / rw;
            if (sx >= dw) sx = dw - 1;
            drow[x] = srow[sx];
        }
    }

    WritePixelArray((APTR)prev_buf, 0, 0, (UWORD)(FLIP_PREV_W * sizeof(AimPixel)),
                    rp, (UWORD)px, (UWORD)py, FLIP_PREV_W, FLIP_PREV_H, RECTFMT_RGBA);
}

static void draw_flipbook_ui(struct Window *dlg, const AimDocument *doc,
                             const int32_t *frames, int32_t fcount, int32_t cur_f,
                             int32_t fps, BOOL playing, BOOL onion, BOOL loop,
                             AimPixel *frame_buf, AimPixel *prev_buf,
                             int32_t lx, int32_t top_off) {
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);

    draw_flipbook_preview(dlg, doc, frames, fcount, cur_f, onion, frame_buf, prev_buf,
                          lx, top_off);

    int32_t iy = top_off + FLIP_PREV_H + 8;
    const char *lname = (fcount > 0 && frames[cur_f] >= 0 && frames[cur_f] < doc->layer_count)
                        ? doc->layers[frames[cur_f]]->name : "(None)";
    char info[64];
    snprintf(info, sizeof(info), "Frame %ld/%ld: %.18s",
             (long)(fcount > 0 ? cur_f + 1 : 0), (long)fcount, lname);
    dlg_label(rp, lx, iy + 8, info);

    /* Transport row */
    int32_t ty = iy + 16;
    dlg_button(rp, lx,       ty, 36, 20, "|<", FALSE);
    dlg_button(rp, lx + 40,  ty, 36, 20, "<",  FALSE);
    dlg_button(rp, lx + 80,  ty, 96, 20, playing ? "Pause" : "Play", playing);
    dlg_button(rp, lx + 180, ty, 36, 20, ">",  FALSE);
    dlg_button(rp, lx + 220, ty, 36, 20, ">|", FALSE);

    /* FPS slider */
    int32_t fy = ty + 34;
    snprintf(info, sizeof(info), "Playback Speed: %ld FPS", (long)fps);
    dlg_slider(rp, lx, fy, FLIP_PREV_W, info, fps, 1, 24);

    /* Toggles */
    int32_t oy = fy + 26;
    dlg_button(rp, lx,       oy, 125, 20, onion ? "Onion: ON"  : "Onion: OFF", onion);
    dlg_button(rp, lx + 131, oy, 125, 20, loop  ? "Loop: ON"   : "Loop: OFF",  loop);

    /* Export & Close buttons */
    int32_t ey = oy + 26;
    dlg_button(rp, lx,       ey, 125, 22, "Save GIF89a...", FALSE);
    dlg_button(rp, lx + 131, ey, 125, 22, "Save ANIM5...",  FALSE);
    dlg_button(rp, lx,       ey + 28, FLIP_PREV_W, 22, "Close", TRUE);
}

void amiga_dialog_flipbook(AmigaApp *app) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    if (!doc) return;

    int32_t frames[AIM_MAX_LAYERS];
    int32_t fcount = 0;
    for (int32_t i = 0; i < doc->layer_count; i++) {
        const AimLayer *l = doc->layers[i];
        if (!l || !l->visible || l->is_group || l->adj_kind != AIM_ADJ_NONE) continue;
        frames[fcount++] = i;
    }
    if (fcount == 0) {
        amiga_show_message(app, "Flipbook Preview",
                           "No visible raster layers to animate.\nMake at least one layer visible.");
        return;
    }

    AimPixel *frame_buf = (AimPixel *)malloc((size_t)doc->width * (size_t)doc->height * sizeof(AimPixel));
    AimPixel *prev_buf  = (AimPixel *)malloc((size_t)FLIP_PREV_W * (size_t)FLIP_PREV_H * sizeof(AimPixel));
    if (!frame_buf || !prev_buf) {
        free(frame_buf); free(prev_buf);
        return;
    }

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t win_w = FLIP_PREV_W + lx * 2;
    int32_t win_h = top_off + FLIP_PREV_H + 178;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)"Flipbook Animation Preview",
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                      WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                      IDCMP_MOUSEMOVE | IDCMP_RAWKEY | IDCMP_INTUITICKS,
        TAG_DONE);
    if (!dlg) {
        free(frame_buf); free(prev_buf);
        return;
    }

    int32_t cur_f = 0, fps = 8, tick_acc = 0;
    BOOL playing = (fcount > 1) ? TRUE : FALSE;
    BOOL onion = FALSE, loop = TRUE, drag_fps = FALSE, done = FALSE;

    int32_t iy = top_off + FLIP_PREV_H + 8;
    int32_t ty = iy + 16;
    int32_t fy = ty + 34;
    int32_t oy = fy + 26;
    int32_t ey = oy + 26;

    draw_flipbook_ui(dlg, doc, frames, fcount, cur_f, fps, playing, onion, loop,
                     frame_buf, prev_buf, lx, top_off);

    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;          /* Esc */
                else if (code == 0x40) {                /* Space -> Play/Pause */
                    playing = !playing;
                    tick_acc = 0;
                    draw_flipbook_ui(dlg, doc, frames, fcount, cur_f, fps, playing, onion, loop,
                                     frame_buf, prev_buf, lx, top_off);
                } else if (code == 0x4F) {              /* Left */
                    playing = FALSE;
                    cur_f = (cur_f - 1 + fcount) % fcount;
                    draw_flipbook_ui(dlg, doc, frames, fcount, cur_f, fps, playing, onion, loop,
                                     frame_buf, prev_buf, lx, top_off);
                } else if (code == 0x4E) {              /* Right */
                    playing = FALSE;
                    cur_f = (cur_f + 1) % fcount;
                    draw_flipbook_ui(dlg, doc, frames, fcount, cur_f, fps, playing, onion, loop,
                                     frame_buf, prev_buf, lx, top_off);
                }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_flipbook_ui(dlg, doc, frames, fcount, cur_f, fps, playing, onion, loop,
                                 frame_buf, prev_buf, lx, top_off);
            } else if (cl == IDCMP_INTUITICKS && playing && fcount > 1) {
                tick_acc += fps;
                if (tick_acc >= 10) {
                    int32_t steps = tick_acc / 10;
                    tick_acc %= 10;
                    int32_t nf = cur_f + steps;
                    if (nf >= fcount) {
                        if (loop) nf %= fcount;
                        else { nf = fcount - 1; playing = FALSE; }
                    }
                    if (nf != cur_f) {
                        cur_f = nf;
                        draw_flipbook_preview(dlg, doc, frames, fcount, cur_f, onion,
                                              frame_buf, prev_buf, lx, top_off);
                        /* Update only the frame label strip for flicker-free playback */
                        FillPixelArray(dlg->RPort, (UWORD)lx, (UWORD)iy, FLIP_PREV_W, 13, AIM_UI_BG);
                        char info[64];
                        snprintf(info, sizeof(info), "Frame %ld/%ld: %.18s",
                                 (long)(cur_f + 1), (long)fcount, doc->layers[frames[cur_f]]->name);
                        dlg_label(dlg->RPort, lx, iy + 8, info);
                        if (!playing) {
                            dlg_button(dlg->RPort, lx + 80, ty, 96, 20, "Play", FALSE);
                        }
                    }
                }
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (my >= ty && my < ty + 20) {
                        if (mx >= lx && mx < lx + 36) { playing = FALSE; cur_f = 0; }
                        else if (mx >= lx + 40 && mx < lx + 76) { playing = FALSE; cur_f = (cur_f - 1 + fcount) % fcount; }
                        else if (mx >= lx + 80 && mx < lx + 176) { playing = !playing; tick_acc = 0; }
                        else if (mx >= lx + 180 && mx < lx + 216) { playing = FALSE; cur_f = (cur_f + 1) % fcount; }
                        else if (mx >= lx + 220 && mx < lx + 256) { playing = FALSE; cur_f = fcount - 1; }
                        draw_flipbook_ui(dlg, doc, frames, fcount, cur_f, fps, playing, onion, loop,
                                         frame_buf, prev_buf, lx, top_off);
                    } else if (mx >= lx && mx < lx + FLIP_PREV_W && my >= fy - 4 && my <= fy + 18) {
                        drag_fps = TRUE;
                        fps = dlg_slider_at(mx, lx, FLIP_PREV_W, 1, 24);
                        draw_flipbook_ui(dlg, doc, frames, fcount, cur_f, fps, playing, onion, loop,
                                         frame_buf, prev_buf, lx, top_off);
                    } else if (my >= oy && my < oy + 20) {
                        if (mx >= lx && mx < lx + 125) onion = !onion;
                        else if (mx >= lx + 131 && mx < lx + 256) loop = !loop;
                        draw_flipbook_ui(dlg, doc, frames, fcount, cur_f, fps, playing, onion, loop,
                                         frame_buf, prev_buf, lx, top_off);
                    } else if (my >= ey && my < ey + 22) {
                        char path[256];
                        if (mx >= lx && mx < lx + 125) {
                            BOOL was_p = playing; playing = FALSE;
                            if (amiga_asl_request_file(app, "Export Animated GIF89a", TRUE,
                                                       "animation.gif", path, sizeof(path))) {
                                amiga_busy_begin(app, dlg, "Encoding Animated GIF...");
                                AimError err = aim_save_gif_anim(path, doc, fps, loop != FALSE, &app->export_opts);
                                amiga_busy_end(app, dlg);
                                if (err != AIM_OK) {
                                    amiga_show_message(app, "Export Failed", "Could not write Animated GIF89a.");
                                }
                            }
                            playing = was_p;
                        } else if (mx >= lx + 131 && mx < lx + 256) {
                            BOOL was_p = playing; playing = FALSE;
                            if (amiga_asl_request_file(app, "Export Amiga IFF-ANIM5", TRUE,
                                                       "animation.anim", path, sizeof(path))) {
                                amiga_busy_begin(app, dlg, "Encoding IFF-ANIM5...");
                                AimError err = aim_save_iff_anim5(path, doc, fps, &app->export_opts);
                                amiga_busy_end(app, dlg);
                                if (err != AIM_OK) {
                                    amiga_show_message(app, "Export Failed", "Could not write Amiga IFF-ANIM5.");
                                }
                            }
                            playing = was_p;
                        }
                    } else if (my >= ey + 28 && my < ey + 50 && mx >= lx && mx < lx + FLIP_PREV_W) {
                        done = TRUE;
                    }
                } else if (code == SELECTUP) {
                    drag_fps = FALSE;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_fps) {
                int32_t nfps = dlg_slider_at(mx, lx, FLIP_PREV_W, 1, 24);
                if (nfps != fps) {
                    fps = nfps;
                    draw_flipbook_ui(dlg, doc, frames, fcount, cur_f, fps, playing, onion, loop,
                                     frame_buf, prev_buf, lx, top_off);
                }
            }
        }
    }

    CloseWindow(dlg);
    free(frame_buf);
    free(prev_buf);
}

/* =========================================================================
 * Module 4: Live Layer Style (fx), Stroke Selection & Anchor Canvas Size UI
 * ========================================================================= */

static void draw_color_swatch_row(struct RastPort *rp, int32_t lx, int32_t y,
                                  AimPixel col, const char *b0, const char *b1,
                                  const char *b2, const char *b3, int32_t bw) {
    ULONG rgb = ((ULONG)col.r << 16) | ((ULONG)col.g << 8) | (ULONG)col.b;
    FillPixelArray(rp, (UWORD)lx, (UWORD)y, 26, 20, rgb);
    FillPixelArray(rp, (UWORD)lx, (UWORD)y, 26, 1, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)lx, (UWORD)(y + 19), 26, 1, AIM_UI_CTRL_LO);
    int32_t x = lx + 32;
    dlg_button(rp, x,                 y, bw, 20, b0, FALSE);
    dlg_button(rp, x + (bw + 4) * 1,  y, bw, 20, b1, FALSE);
    dlg_button(rp, x + (bw + 4) * 2,  y, bw, 20, b2, FALSE);
    dlg_button(rp, x + (bw + 4) * 3,  y, bw, 20, b3, FALSE);
}

static void draw_layer_style_dlg(struct Window *dlg, const AimLayerStyle *st,
                                 int32_t tab, int32_t lx, int32_t top_off) {
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);

    dlg_button(rp, lx,       top_off, 88, 22, st->shadow_enabled ? "*Shadow" : "Shadow", tab == 0);
    dlg_button(rp, lx + 94,  top_off, 88, 22, st->glow_enabled   ? "*Glow"   : "Glow",   tab == 1);
    dlg_button(rp, lx + 188, top_off, 88, 22, st->stroke_enabled ? "*Stroke" : "Stroke", tab == 2);

    int32_t ey = top_off + 28;
    int32_t cy = top_off + 58;
    char lbl[48];

    if (tab == 0) {
        dlg_button(rp, lx, ey, 276, 20,
                   st->shadow_enabled ? "Drop Shadow: ON" : "Drop Shadow: OFF",
                   st->shadow_enabled);
        snprintf(lbl, sizeof(lbl), "Offset X: %ld px", (long)st->shadow_ox);
        dlg_slider(rp, lx, cy + 14, 276, lbl, st->shadow_ox, -40, 40);
        snprintf(lbl, sizeof(lbl), "Offset Y: %ld px", (long)st->shadow_oy);
        dlg_slider(rp, lx, cy + 46, 276, lbl, st->shadow_oy, -40, 40);
        snprintf(lbl, sizeof(lbl), "Blur Radius: %ld px", (long)st->shadow_blur);
        dlg_slider(rp, lx, cy + 78, 276, lbl, st->shadow_blur, 0, 24);
        int32_t op_pct = ((int32_t)st->shadow_opacity * 100 + 127) / 255;
        snprintf(lbl, sizeof(lbl), "Opacity: %ld%%", (long)op_pct);
        dlg_slider(rp, lx, cy + 110, 276, lbl, op_pct, 0, 100);
        draw_color_swatch_row(rp, lx, cy + 138, st->shadow_color, "Black", "White", "FG", "BG", 58);
    } else if (tab == 1) {
        dlg_button(rp, lx, ey, 276, 20,
                   st->glow_enabled ? "Outer Glow: ON" : "Outer Glow: OFF",
                   st->glow_enabled);
        snprintf(lbl, sizeof(lbl), "Glow Radius: %ld px", (long)st->glow_radius);
        dlg_slider(rp, lx, cy + 14, 276, lbl, st->glow_radius, 1, 24);
        int32_t op_pct = ((int32_t)st->glow_opacity * 100 + 127) / 255;
        snprintf(lbl, sizeof(lbl), "Opacity: %ld%%", (long)op_pct);
        dlg_slider(rp, lx, cy + 48, 276, lbl, op_pct, 0, 100);
        dlg_label(rp, lx, cy + 84, "Glow Color");
        draw_color_swatch_row(rp, lx, cy + 90, st->glow_color, "Gold", "White", "Cyan", "FG", 58);
    } else {
        static const char *pos_lbls[3] = { "Position: Outside", "Position: Center", "Position: Inside" };
        dlg_button(rp, lx, ey, 276, 20,
                   st->stroke_enabled ? "Stroke / Outline: ON" : "Stroke / Outline: OFF",
                   st->stroke_enabled);
        snprintf(lbl, sizeof(lbl), "Stroke Width: %ld px", (long)st->stroke_width);
        dlg_slider(rp, lx, cy + 14, 276, lbl, st->stroke_width, 1, 24);
        amiga_dropdown_draw(dlg, lx, cy + 42, 276, 20,
                            pos_lbls[st->stroke_position <= 2 ? st->stroke_position : 0]);
        int32_t op_pct = ((int32_t)st->stroke_opacity * 100 + 127) / 255;
        snprintf(lbl, sizeof(lbl), "Opacity: %ld%%", (long)op_pct);
        dlg_slider(rp, lx, cy + 82, 276, lbl, op_pct, 0, 100);
        dlg_label(rp, lx, cy + 112, "Stroke Color");
        draw_color_swatch_row(rp, lx, cy + 118, st->stroke_color, "Black", "White", "FG", "BG", 58);
    }

    int32_t by = top_off + 228;
    dlg_button(rp, lx,       by, 88, 22, "Clear All", FALSE);
    dlg_button(rp, lx + 94,  by, 88, 22, "OK",        TRUE);
    dlg_button(rp, lx + 188, by, 88, 22, "Cancel",    FALSE);
}

void amiga_dialog_layer_style(AmigaApp *app) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    if (!doc) return;
    AimLayer *act = aim_doc_active_layer(doc);
    if (!act || act->is_group || act->adj_kind != AIM_ADJ_NONE) {
        amiga_show_message(app, "Layer Style (fx)",
                           "Select a raster or text layer to attach live Layer Effects.");
        return;
    }

    int32_t lidx = doc->active_layer;
    AimLayerStyle orig = act->style;
    AimLayerStyle work = act->style;
    int32_t tab = 0;
    if (!work.shadow_enabled && work.glow_enabled) tab = 1;
    else if (!work.shadow_enabled && !work.glow_enabled && work.stroke_enabled) tab = 2;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t win_w = 276 + lx * 2;
    int32_t win_h = top_off + 262;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)"Layer Style (Live Effects)",
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                      WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                      IDCMP_MOUSEMOVE | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) return;

    draw_layer_style_dlg(dlg, &work, tab, lx, top_off);

    int32_t ey = top_off + 28;
    int32_t cy = top_off + 58;
    int32_t by = top_off + 228;
    int32_t drag_s = -1;
    BOOL ok = FALSE, done = FALSE, need_prev = FALSE;

    while (!done) {
        if (need_prev) {
            need_prev = FALSE;
            aim_doc_set_layer_style(doc, lidx, &work, false);
            amiga_canvas_flush_dirty(app);
        }
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (my >= top_off && my < top_off + 22) {
                        if (mx >= lx && mx < lx + 88) tab = 0;
                        else if (mx >= lx + 94 && mx < lx + 182) tab = 1;
                        else if (mx >= lx + 188 && mx < lx + 276) tab = 2;
                        draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                    } else if (my >= ey && my < ey + 20 && mx >= lx && mx < lx + 276) {
                        if (tab == 0) work.shadow_enabled = !work.shadow_enabled;
                        else if (tab == 1) work.glow_enabled = !work.glow_enabled;
                        else work.stroke_enabled = !work.stroke_enabled;
                        draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                        need_prev = TRUE;
                    } else if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 88) {
                            aim_layer_style_defaults(&work);
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                            need_prev = TRUE;
                        } else if (mx >= lx + 94 && mx < lx + 182) {
                            ok = TRUE; done = TRUE;
                        } else if (mx >= lx + 188 && mx < lx + 276) {
                            done = TRUE;
                        }
                    } else if (tab == 0) {
                        if (mx >= lx && mx < lx + 276 && my >= cy + 10 && my <= cy + 32) {
                            drag_s = 0; work.shadow_ox = dlg_slider_at(mx, lx, 276, -40, 40);
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                        } else if (mx >= lx && mx < lx + 276 && my >= cy + 42 && my <= cy + 64) {
                            drag_s = 1; work.shadow_oy = dlg_slider_at(mx, lx, 276, -40, 40);
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                        } else if (mx >= lx && mx < lx + 276 && my >= cy + 74 && my <= cy + 96) {
                            drag_s = 2; work.shadow_blur = dlg_slider_at(mx, lx, 276, 0, 24);
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                        } else if (mx >= lx && mx < lx + 276 && my >= cy + 106 && my <= cy + 128) {
                            drag_s = 3;
                            int32_t p = dlg_slider_at(mx, lx, 276, 0, 100);
                            work.shadow_opacity = (uint8_t)((p * 255 + 50) / 100);
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                        } else if (my >= cy + 138 && my < cy + 158) {
                            int32_t bx = lx + 32;
                            if (mx >= bx && mx < bx + 58) work.shadow_color = aim_rgba(0, 0, 0, 255);
                            else if (mx >= bx + 62 && mx < bx + 120) work.shadow_color = aim_rgba(255, 255, 255, 255);
                            else if (mx >= bx + 124 && mx < bx + 182) work.shadow_color = app->editor.fg_color;
                            else if (mx >= bx + 186 && mx < bx + 244) work.shadow_color = app->editor.bg_color;
                            work.shadow_color.a = 255;
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                            need_prev = TRUE;
                        }
                    } else if (tab == 1) {
                        if (mx >= lx && mx < lx + 276 && my >= cy + 10 && my <= cy + 32) {
                            drag_s = 10; work.glow_radius = dlg_slider_at(mx, lx, 276, 1, 24);
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                        } else if (mx >= lx && mx < lx + 276 && my >= cy + 44 && my <= cy + 66) {
                            drag_s = 11;
                            int32_t p = dlg_slider_at(mx, lx, 276, 0, 100);
                            work.glow_opacity = (uint8_t)((p * 255 + 50) / 100);
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                        } else if (my >= cy + 90 && my < cy + 110) {
                            int32_t bx = lx + 32;
                            if (mx >= bx && mx < bx + 58) work.glow_color = aim_rgba(255, 220, 80, 255);
                            else if (mx >= bx + 62 && mx < bx + 120) work.glow_color = aim_rgba(255, 255, 255, 255);
                            else if (mx >= bx + 124 && mx < bx + 182) work.glow_color = aim_rgba(60, 220, 255, 255);
                            else if (mx >= bx + 186 && mx < bx + 244) work.glow_color = app->editor.fg_color;
                            work.glow_color.a = 255;
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                            need_prev = TRUE;
                        }
                    } else {
                        if (mx >= lx && mx < lx + 276 && my >= cy + 10 && my <= cy + 32) {
                            drag_s = 20; work.stroke_width = dlg_slider_at(mx, lx, 276, 1, 24);
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                        } else if (mx >= lx && mx < lx + 276 && my >= cy + 42 && my < cy + 62) {
                            static const char *pitems[3] = { "Outside", "Center", "Inside" };
                            int32_t pick = amiga_dropdown_popup(app, dlg, lx, cy + 62, 276,
                                                                pitems, 3, (int32_t)work.stroke_position);
                            if (pick >= 0 && pick <= 2) {
                                work.stroke_position = (uint8_t)pick;
                                draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                                need_prev = TRUE;
                            }
                        } else if (mx >= lx && mx < lx + 276 && my >= cy + 78 && my <= cy + 100) {
                            drag_s = 21;
                            int32_t p = dlg_slider_at(mx, lx, 276, 0, 100);
                            work.stroke_opacity = (uint8_t)((p * 255 + 50) / 100);
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                        } else if (my >= cy + 118 && my < cy + 138) {
                            int32_t bx = lx + 32;
                            if (mx >= bx && mx < bx + 58) work.stroke_color = aim_rgba(0, 0, 0, 255);
                            else if (mx >= bx + 62 && mx < bx + 120) work.stroke_color = aim_rgba(255, 255, 255, 255);
                            else if (mx >= bx + 124 && mx < bx + 182) work.stroke_color = app->editor.fg_color;
                            else if (mx >= bx + 186 && mx < bx + 244) work.stroke_color = app->editor.bg_color;
                            work.stroke_color.a = 255;
                            draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                            need_prev = TRUE;
                        }
                    }
                } else if (code == SELECTUP && drag_s >= 0) {
                    drag_s = -1;
                    need_prev = TRUE;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_s >= 0) {
                if (drag_s == 0) work.shadow_ox = dlg_slider_at(mx, lx, 276, -40, 40);
                else if (drag_s == 1) work.shadow_oy = dlg_slider_at(mx, lx, 276, -40, 40);
                else if (drag_s == 2) work.shadow_blur = dlg_slider_at(mx, lx, 276, 0, 24);
                else if (drag_s == 3) work.shadow_opacity = (uint8_t)((dlg_slider_at(mx, lx, 276, 0, 100) * 255 + 50) / 100);
                else if (drag_s == 10) work.glow_radius = dlg_slider_at(mx, lx, 276, 1, 24);
                else if (drag_s == 11) work.glow_opacity = (uint8_t)((dlg_slider_at(mx, lx, 276, 0, 100) * 255 + 50) / 100);
                else if (drag_s == 20) work.stroke_width = dlg_slider_at(mx, lx, 276, 1, 24);
                else if (drag_s == 21) work.stroke_opacity = (uint8_t)((dlg_slider_at(mx, lx, 276, 0, 100) * 255 + 50) / 100);
                draw_layer_style_dlg(dlg, &work, tab, lx, top_off);
                if (app->prefs.live_drag_preview) need_prev = TRUE;
            }
        }
    }

    CloseWindow(dlg);
    /* Restore original first so Undo snapshot captures original -> work cleanly */
    aim_doc_set_layer_style(doc, lidx, &orig, false);
    if (ok) {
        aim_doc_set_layer_style(doc, lidx, &work, true);
    }
    amiga_panels_draw_layers(app);
    amiga_canvas_flush_dirty(app);
}

static void draw_stroke_sel_dlg(struct Window *dlg, int32_t width, int32_t pos,
                                int32_t opac_pct, AimPixel col, int32_t lx, int32_t top_off) {
    static const char *pos_lbls[3] = { "Position: Outside", "Position: Center", "Position: Inside" };
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);
    char lbl[48];
    snprintf(lbl, sizeof(lbl), "Stroke Width: %ld px", (long)width);
    dlg_slider(rp, lx, top_off + 14, 256, lbl, width, 1, 32);
    amiga_dropdown_draw(dlg, lx, top_off + 42, 256, 20, pos_lbls[pos <= 2 ? pos : 0]);
    snprintf(lbl, sizeof(lbl), "Opacity: %ld%%", (long)opac_pct);
    dlg_slider(rp, lx, top_off + 82, 256, lbl, opac_pct, 1, 100);
    dlg_label(rp, lx, top_off + 112, "Stroke Color");
    draw_color_swatch_row(rp, lx, top_off + 118, col, "FG", "BG", "Black", "White", 53);
    dlg_button(rp, lx,       top_off + 150, 124, 22, "Stroke", TRUE);
    dlg_button(rp, lx + 132, top_off + 150, 124, 22, "Cancel", FALSE);
}

void amiga_dialog_stroke_selection(AmigaApp *app) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    if (!doc) return;
    if (!doc->has_selection) {
        amiga_show_message(app, "Stroke Selection",
                           "Create a selection first (Marquee, Ellipse, Lasso, Wand, or From Alpha).");
        return;
    }

    int32_t width = 3, pos = 1, opac_pct = 100;
    AimPixel col = app->editor.fg_color;
    col.a = 255;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t win_w = 256 + lx * 2;
    int32_t win_h = top_off + 184;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)"Stroke Selection",
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                      WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                      IDCMP_MOUSEMOVE | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) return;

    draw_stroke_sel_dlg(dlg, width, pos, opac_pct, col, lx, top_off);

    int32_t drag_s = -1;
    BOOL ok = FALSE, done = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_stroke_sel_dlg(dlg, width, pos, opac_pct, col, lx, top_off);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    if (mx >= lx && mx < lx + 256 && my >= top_off + 10 && my <= top_off + 32) {
                        drag_s = 0; width = dlg_slider_at(mx, lx, 256, 1, 32);
                        draw_stroke_sel_dlg(dlg, width, pos, opac_pct, col, lx, top_off);
                    } else if (mx >= lx && mx < lx + 256 && my >= top_off + 42 && my < top_off + 62) {
                        static const char *pitems[3] = { "Outside", "Center", "Inside" };
                        int32_t pick = amiga_dropdown_popup(app, dlg, lx, top_off + 62, 256, pitems, 3, pos);
                        if (pick >= 0 && pick <= 2) {
                            pos = pick;
                            draw_stroke_sel_dlg(dlg, width, pos, opac_pct, col, lx, top_off);
                        }
                    } else if (mx >= lx && mx < lx + 256 && my >= top_off + 78 && my <= top_off + 100) {
                        drag_s = 1; opac_pct = dlg_slider_at(mx, lx, 256, 1, 100);
                        draw_stroke_sel_dlg(dlg, width, pos, opac_pct, col, lx, top_off);
                    } else if (my >= top_off + 118 && my < top_off + 138) {
                        int32_t bx = lx + 32;
                        if (mx >= bx && mx < bx + 53) col = app->editor.fg_color;
                        else if (mx >= bx + 57 && mx < bx + 110) col = app->editor.bg_color;
                        else if (mx >= bx + 114 && mx < bx + 167) col = aim_rgba(0, 0, 0, 255);
                        else if (mx >= bx + 171 && mx < bx + 224) col = aim_rgba(255, 255, 255, 255);
                        col.a = 255;
                        draw_stroke_sel_dlg(dlg, width, pos, opac_pct, col, lx, top_off);
                    } else if (my >= top_off + 150 && my < top_off + 172) {
                        if (mx >= lx && mx < lx + 124) { ok = TRUE; done = TRUE; }
                        else if (mx >= lx + 132 && mx < lx + 256) { done = TRUE; }
                    }
                } else if (code == SELECTUP) {
                    drag_s = -1;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_s >= 0) {
                if (drag_s == 0) width = dlg_slider_at(mx, lx, 256, 1, 32);
                else if (drag_s == 1) opac_pct = dlg_slider_at(mx, lx, 256, 1, 100);
                draw_stroke_sel_dlg(dlg, width, pos, opac_pct, col, lx, top_off);
            }
        }
    }

    CloseWindow(dlg);
    if (ok) {
        amiga_busy_begin(app, NULL, "Stroking selection...");
        uint8_t op = (uint8_t)((opac_pct * 255 + 50) / 100);
        if (aim_doc_stroke_selection(doc, width, (uint8_t)pos, col, op)) {
            amiga_canvas_flush_dirty(app);
            amiga_panels_draw_layers(app);
        }
        amiga_busy_end(app, NULL);
    }
}


static void draw_canvas_size_dlg(struct Window *dlg, struct Gadget *glist,
                                 const AimDocument *doc, int32_t anchor_x, int32_t anchor_y,
                                 int32_t lx, int32_t top_off) {
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);
    char info[64];
    snprintf(info, sizeof(info), "Current Canvas: %ldx%ld px", (long)doc->width, (long)doc->height);
    dlg_label(rp, lx, top_off + 10, info);
    dlg_label(rp, lx,       top_off + 28, "New Width (px)");
    dlg_label(rp, lx + 132, top_off + 28, "New Height (px)");

    dlg_button(rp, lx,       top_off + 60, 80, 20, "+64px",  FALSE);
    dlg_button(rp, lx + 86,  top_off + 60, 80, 20, "+128px", FALSE);
    dlg_button(rp, lx + 172, top_off + 60, 84, 20, "Reset",  FALSE);

    dlg_label(rp, lx, top_off + 94, "Anchor Position");
    static const char *albl[9] = { "NW", "N", "NE", "W", "C", "E", "SW", "S", "SE" };
    int32_t gx = lx + 64;
    int32_t gy = top_off + 100;
    for (int32_t r = 0; r < 3; r++) {
        for (int32_t c = 0; c < 3; c++) {
            BOOL act = ((c - 1) == anchor_x && (r - 1) == anchor_y);
            dlg_button(rp, gx + c * 44, gy + r * 26, 40, 22, albl[r * 3 + c], act);
        }
    }

    int32_t by = top_off + 186;
    dlg_button(rp, lx,       by, 124, 22, "Resize", TRUE);
    dlg_button(rp, lx + 132, by, 124, 22, "Cancel", FALSE);
    if (glist) {
        RefreshGList(glist, dlg, NULL, -1);
        GT_RefreshWindow(dlg, NULL);
    }
}

void amiga_dialog_canvas_size(AmigaApp *app) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    if (!doc) return;

    int32_t nw = doc->width, nh = doc->height;
    int32_t anchor_x = 0, anchor_y = 0;

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t win_w = 256 + lx * 2;
    int32_t win_h = top_off + 220;

    struct Gadget *glist = NULL;
    struct Gadget *g = CreateContext(&glist);
    struct NewGadget ng;
    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;
    ng.ng_LeftEdge   = (WORD)lx;
    ng.ng_TopEdge    = (WORD)(top_off + 34);
    ng.ng_Width      = 120;
    ng.ng_Height     = 18;
    ng.ng_GadgetID   = 1;
    struct Gadget *g_w = g = CreateGadget(INTEGER_KIND, g, &ng,
                                          GTIN_Number, nw, GTIN_MaxChars, 4, TAG_DONE);
    ng.ng_LeftEdge   = (WORD)(lx + 132);
    ng.ng_Width      = 124;
    ng.ng_GadgetID   = 2;
    struct Gadget *g_h = g = CreateGadget(INTEGER_KIND, g, &ng,
                                          GTIN_Number, nh, GTIN_MaxChars, 4, TAG_DONE);
    if (!g_w || !g_h) {
        if (glist) FreeGadgets(glist);
        return;
    }

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)"Canvas Size (Anchor Grid)",
        WA_Gadgets,   (ULONG)glist,
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                      IDCMP_GADGETUP | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) {
        FreeGadgets(glist);
        return;
    }

    draw_canvas_size_dlg(dlg, glist, doc, anchor_x, anchor_y, lx, top_off);

    int32_t gx = lx + 64;
    int32_t gy = top_off + 100;
    int32_t by = top_off + 186;
    BOOL ok = FALSE, done = FALSE;

    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(dlg); GT_EndRefresh(dlg, TRUE);
                draw_canvas_size_dlg(dlg, glist, doc, anchor_x, anchor_y, lx, top_off);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                if (my >= top_off + 60 && my < top_off + 80) {
                    nw = (int32_t)((struct StringInfo *)g_w->SpecialInfo)->LongInt;
                    nh = (int32_t)((struct StringInfo *)g_h->SpecialInfo)->LongInt;
                    if (mx >= lx && mx < lx + 80) { nw += 64; nh += 64; }
                    else if (mx >= lx + 86 && mx < lx + 166) { nw += 128; nh += 128; }
                    else if (mx >= lx + 172 && mx < lx + 256) { nw = doc->width; nh = doc->height; }
                    if (nw > 4096) nw = 4096;
                    if (nh > 4096) nh = 4096;
                    GT_SetGadgetAttrs(g_w, dlg, NULL, GTIN_Number, nw, TAG_DONE);
                    GT_SetGadgetAttrs(g_h, dlg, NULL, GTIN_Number, nh, TAG_DONE);
                } else if (mx >= gx && mx < gx + 3 * 44 && my >= gy && my < gy + 3 * 26) {
                    int32_t c = (mx - gx) / 44;
                    int32_t r = (my - gy) / 26;
                    if (c >= 0 && c < 3 && r >= 0 && r < 3) {
                        anchor_x = c - 1;
                        anchor_y = r - 1;
                        draw_canvas_size_dlg(dlg, glist, doc, anchor_x, anchor_y, lx, top_off);
                    }
                } else if (my >= by && my < by + 22) {
                    if (mx >= lx && mx < lx + 124) { ok = TRUE; done = TRUE; }
                    else if (mx >= lx + 132 && mx < lx + 256) { done = TRUE; }
                }
            }
        }
    }

    nw = (int32_t)((struct StringInfo *)g_w->SpecialInfo)->LongInt;
    nh = (int32_t)((struct StringInfo *)g_h->SpecialInfo)->LongInt;
    CloseWindow(dlg);
    FreeGadgets(glist);

    if (ok && nw >= 16 && nh >= 16 && nw <= 4096 && nh <= 4096 &&
        (nw != doc->width || nh != doc->height)) {
        amiga_busy_begin(app, NULL, "Resizing canvas...");
        if (aim_transform_resize_canvas(doc, nw, nh, anchor_x, anchor_y)) {
            if (app->macro_rec.active) {
                static const char *anames[9] = { "NW", "N", "NE", "W", "CENTER", "E", "SW", "S", "SE" };
                int32_t ai = (anchor_y + 1) * 3 + (anchor_x + 1);
                if (ai < 0 || ai > 8) ai = 4;
                aim_macro_recordf(&app->macro_rec, "CANVASSIZE %ld %ld %s",
                                  (long)nw, (long)nh, anames[ai]);
            }
            amiga_panels_sync_layers(app);
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_update_title(app);
            amiga_canvas_redraw_all(app);
        }
        amiga_busy_end(app, NULL);
    }
}

/* =========================================================================
 * Module 5: Export Amiga Workbench Icon (.info) Dialog
 * ========================================================================= */

static void draw_export_icon_dlg(struct Window *dlg, const AimExportOptions *o,
                                 const AimDocument *doc, int32_t lx, int32_t top_off) {
    struct RastPort *rp = dlg->RPort;
    dlg_fill_bg(dlg);
    char info[64];
    int32_t cw = 284;

    snprintf(info, sizeof(info), "Source: %ldx%ld (%ld layer%s)",
             (long)doc->width, (long)doc->height, (long)doc->layer_count,
             doc->layer_count == 1 ? "" : "s");
    dlg_label(rp, lx, top_off + 10, info);

    dlg_label(rp, lx, top_off + 28, "Icon Format");
    amiga_dropdown_draw(dlg, lx, top_off + 32, cw, 20, aim_icon_style_name(o->icon_style));

    dlg_label(rp, lx, top_off + 66, "Workbench Icon Type");
    amiga_dropdown_draw(dlg, lx, top_off + 70, cw, 20, aim_icon_wb_type_name(o->icon_wb_type));

    if (o->icon_style == AIM_ICON_GLOWICON || o->icon_style == AIM_ICON_NEWICON) {
        char clbl[32];
        snprintf(clbl, sizeof(clbl), "%ld Colors", (long)o->idx_colors);
        dlg_label(rp, lx,       top_off + 104, "Palette");
        dlg_label(rp, lx + 136, top_off + 104, "Dithering");
        amiga_dropdown_draw(dlg, lx,       top_off + 108, 128, 20, clbl);
        amiga_dropdown_draw(dlg, lx + 136, top_off + 108, 148, 20, aim_dither_mode_name(o->dither_mode));
    } else {
        dlg_label(rp, lx, top_off + 112, "Classic OS3 / MagicWB palette");
    }

    dlg_button(rp, lx, top_off + 138, cw, 20,
               o->icon_auto_selected ? "Auto Selected State: ON" : "Auto Selected State: OFF",
               o->icon_auto_selected);

    dlg_button(rp, lx,       top_off + 168, 148, 22, "Export .info...", TRUE);
    dlg_button(rp, lx + 156, top_off + 168, 128, 22, "Cancel",          FALSE);
}

void amiga_dialog_export_icon(AmigaApp *app) {
    AimDocument *doc = app ? app->editor.doc : NULL;
    if (!doc) return;

    AimExportOptions work = app->export_opts;
    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t cw = 284;
    int32_t win_w = cw + lx * 2;
    int32_t win_h = top_off + 202;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)"Export Amiga Icon (.info)",
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) return;

    draw_export_icon_dlg(dlg, &work, doc, lx, top_off);

    static const char *wb_lbls[5] = { "Disk", "Drawer", "Tool", "Project", "Trashcan" };
    static const AimIconWbType wb_vals[5] = {
        AIM_WB_DISK, AIM_WB_DRAWER, AIM_WB_TOOL, AIM_WB_PROJECT, AIM_WB_GARBAGE
    };

    BOOL ok = FALSE, done = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_CLOSEWINDOW) done = TRUE;
            else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_export_icon_dlg(dlg, &work, doc, lx, top_off);
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                if (mx >= lx && mx < lx + cw && my >= top_off + 32 && my < top_off + 52) {
                    const char *slbls[AIM_ICON_STYLE_COUNT];
                    for (int i = 0; i < AIM_ICON_STYLE_COUNT; i++) {
                        slbls[i] = aim_icon_style_name((AimIconStyle)i);
                    }
                    int32_t pick = amiga_dropdown_popup(app, dlg, lx, top_off + 52, cw,
                                                        slbls, AIM_ICON_STYLE_COUNT,
                                                        (int32_t)work.icon_style);
                    if (pick >= 0 && pick < AIM_ICON_STYLE_COUNT) {
                        work.icon_style = (AimIconStyle)pick;
                        draw_export_icon_dlg(dlg, &work, doc, lx, top_off);
                    }
                } else if (mx >= lx && mx < lx + cw && my >= top_off + 70 && my < top_off + 90) {
                    int32_t cur = 2;
                    for (int i = 0; i < 5; i++) {
                        if (wb_vals[i] == work.icon_wb_type) { cur = i; break; }
                    }
                    int32_t pick = amiga_dropdown_popup(app, dlg, lx, top_off + 90, cw, wb_lbls, 5, cur);
                    if (pick >= 0 && pick < 5) {
                        work.icon_wb_type = wb_vals[pick];
                        draw_export_icon_dlg(dlg, &work, doc, lx, top_off);
                    }
                } else if ((work.icon_style == AIM_ICON_GLOWICON || work.icon_style == AIM_ICON_NEWICON) &&
                           my >= top_off + 108 && my < top_off + 128) {
                    if (mx >= lx && mx < lx + 128) {
                        int32_t cur = pal_count_to_idx(work.idx_colors);
                        int32_t pick = amiga_dropdown_popup(app, dlg, lx, top_off + 128, 128,
                                                            g_pal_count_lbls, 8, cur);
                        if (pick >= 0 && pick < 8) {
                            work.idx_colors = g_pal_counts[pick];
                            draw_export_icon_dlg(dlg, &work, doc, lx, top_off);
                        }
                    } else if (mx >= lx + 136 && mx < lx + 284) {
                        int32_t pick = amiga_dropdown_popup(app, dlg, lx + 136, top_off + 128, 148,
                                                            g_dither_lbls, AIM_DITHER_COUNT,
                                                            (int32_t)work.dither_mode);
                        if (pick >= 0 && pick < AIM_DITHER_COUNT) {
                            work.dither_mode = (AimDitherMode)pick;
                            draw_export_icon_dlg(dlg, &work, doc, lx, top_off);
                        }
                    }
                } else if (mx >= lx && mx < lx + cw && my >= top_off + 138 && my < top_off + 158) {
                    work.icon_auto_selected = !work.icon_auto_selected;
                    draw_export_icon_dlg(dlg, &work, doc, lx, top_off);
                } else if (my >= top_off + 168 && my < top_off + 190) {
                    if (mx >= lx && mx < lx + 148) { ok = TRUE; done = TRUE; }
                    else if (mx >= lx + 156 && mx < lx + 284) { done = TRUE; }
                }
            }
        }
    }

    CloseWindow(dlg);
    if (!ok) return;
    app->export_opts = work;

    char path[256];
    if (amiga_asl_request_file(app, "Export Amiga Icon (.info)", TRUE, "MyIcon.info", path, sizeof(path))) {
        amiga_busy_begin(app, NULL, "Exporting Amiga .info icon...");
        AimError err = aim_save_amiga_icon(doc, path, &app->export_opts);
        amiga_busy_end(app, NULL);
        if (err != AIM_OK) {
            amiga_show_message(app, "Export Failed", "Could not write Amiga .info icon file.");
        }
    }
}
