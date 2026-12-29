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
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/cybergraphics.h>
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
    SetAPen(rp, 2);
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
        SetAPen(rp, 2);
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
    FDLG_BEVEL
} FilterDlgKind;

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
        if (idx == 0)      snprintf(buf, sz, "Center X: %ld%%", (long)val);
        else if (idx == 1) snprintf(buf, sz, "Center Y: %ld%%", (long)val);
        else               snprintf(buf, sz, "Flare Radius: %ld%%", (long)val);
        break;
    case FDLG_NOISE:
        snprintf(buf, sz, "Noise Strength: %ld", (long)val);
        break;
    case FDLG_BEVEL:
        if (idx == 0)      snprintf(buf, sz, "Bevel Width: %ld px", (long)val);
        else if (idx == 1) snprintf(buf, sz, "Bevel Depth: %ld%%", (long)val);
        else               snprintf(buf, sz, "Light Angle: %ld deg", (long)val);
        break;
    }
}

static void apply_filter_kind(AimDocument *doc, FilterDlgKind kind,
                              const int32_t vals[3], int32_t mode_flag) {
    switch (kind) {
    case FDLG_BLUR:        aim_filter_gaussian_blur(doc, vals[0] * 128); break;
    case FDLG_BC:          aim_filter_brightness_contrast(doc, vals[0], vals[1]); break;
    case FDLG_HSL:         aim_filter_hsl(doc, vals[0], vals[1], vals[2]); break;
    case FDLG_SHARPEN:     aim_filter_sharpen(doc, vals[0]); break;
    case FDLG_UNSHARP:     aim_filter_unsharp_mask(doc, vals[0] * 128, vals[1], vals[2]); break;
    case FDLG_MOTION_BLUR: aim_filter_motion_blur(doc, vals[0], vals[1]); break;
    case FDLG_RADIAL_BLUR: aim_filter_radial_blur(doc, vals[0], mode_flag != 0); break;
    case FDLG_TWIRL:       aim_filter_twirl(doc, vals[0]); break;
    case FDLG_WAVE:        aim_filter_wave(doc, vals[0], vals[1]); break;
    case FDLG_PINCH:       aim_filter_pinch(doc, vals[0]); break;
    case FDLG_RIPPLE:      aim_filter_ripple(doc, vals[0], vals[1]); break;
    case FDLG_SHEAR:       aim_filter_shear(doc, vals[0], vals[1]); break;
    case FDLG_PIXELATE:    aim_filter_pixelate(doc, vals[0]); break;
    case FDLG_LENS_FLARE:  aim_filter_lens_flare(doc, vals[0], vals[1], vals[2], mode_flag ? 160 : 110); break;
    case FDLG_NOISE:       aim_filter_add_noise(doc, vals[0], (mode_flag & 1) != 0, (mode_flag & 2) != 0); break;
    case FDLG_BEVEL:       aim_filter_bevel_chamfer(doc, vals[0], vals[1], vals[2], mode_flag); break;
    }
}

static BOOL filter_has_mode_row(FilterDlgKind kind) {
    return kind == FDLG_RADIAL_BLUR || kind == FDLG_LENS_FLARE ||
           kind == FDLG_NOISE || kind == FDLG_BEVEL;
}

static void draw_filter_dialog(struct Window *dlg, FilterDlgKind kind,
                               int32_t lx, int32_t sy, int32_t nsliders,
                               const int32_t smin[3], const int32_t smax[3],
                               const int32_t vals[3], int32_t mode_y, int32_t mode_flag,
                               int32_t by) {
    dlg_fill_bg(dlg);

    if (kind == FDLG_RADIAL_BLUR) {
        dlg_label(dlg->RPort, lx, mode_y - 4, "Blur Mode");
        dlg_button(dlg->RPort, lx,       mode_y, 114, 20, "Spin", mode_flag == 0);
        dlg_button(dlg->RPort, lx + 126, mode_y, 114, 20, "Zoom", mode_flag != 0);
    } else if (kind == FDLG_LENS_FLARE) {
        dlg_label(dlg->RPort, lx, mode_y - 4, "Flare Intensity");
        dlg_button(dlg->RPort, lx,       mode_y, 114, 20, "Normal", mode_flag == 0);
        dlg_button(dlg->RPort, lx + 126, mode_y, 114, 20, "Bright", mode_flag != 0);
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
    }

    char lbl[48];
    for (int i = 0; i < nsliders; i++) {
        format_filter_slider_label(kind, i, vals[i], lbl, sizeof(lbl));
        dlg_slider(dlg->RPort, lx, sy + i * 36, 240, lbl, vals[i], smin[i], smax[i]);
    }

    dlg_button(dlg->RPort, lx,       by, 114, 22, "Apply",  TRUE);
    dlg_button(dlg->RPort, lx + 126, by, 114, 22, "Cancel", FALSE);
}

static void run_slider_filter_dialog(AmigaApp *app, FilterDlgKind kind) {
    AimDocument *doc = app->editor.doc;
    if (!doc) return;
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
        smin[0] = 1;  smax[0] = 12;  vals[0] = 3;   /* 1.5 px */
        smin[1] = 20; smax[1] = 300; vals[1] = 140; /* 140% */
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
        nsliders = 3;
        smin[0] = 0;  smax[0] = 100; vals[0] = 32;
        smin[1] = 0;  smax[1] = 100; vals[1] = 32;
        smin[2] = 10; smax[2] = 120; vals[2] = 55;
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
    }

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 12;
    int32_t mode_y = top_off + 12;
    int32_t sy = filter_has_mode_row(kind) ? (mode_y + 42) : (top_off + 18);
    int32_t by = sy + nsliders * 36 + 6;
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
                         IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { free(backup); return; }

    draw_filter_dialog(dlg, kind, lx, sy, nsliders, smin, smax, vals, mode_y, mode_flag, by);

    FilterDraftPreview dp;
    draft_preview_init(&dp, doc, backup);

    int32_t drag_idx = -1;
    BOOL apply_preview = TRUE;
    BOOL apply_draft = FALSE;
    BOOL ok = FALSE, done = FALSE;

    while (!done) {
        if (apply_preview) {
            restore_active_layer(doc, backup, nb);
            int32_t saved_pos = doc->undo_pos;
            int32_t saved_cnt = doc->undo_count;
            apply_filter_kind(doc, kind, vals, mode_flag);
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
            int32_t svals[3] = { vals[0], vals[1], vals[2] };
            int32_t sc = dp.scale;
            if (kind == FDLG_BLUR || kind == FDLG_UNSHARP || kind == FDLG_MOTION_BLUR ||
                kind == FDLG_PIXELATE || kind == FDLG_BEVEL) {
                svals[0] = (vals[0] + sc / 2) / sc;
                if (svals[0] < 1) svals[0] = 1;
                if (kind == FDLG_PIXELATE && svals[0] < 2) svals[0] = 2;
            } else if (kind == FDLG_WAVE || kind == FDLG_RIPPLE) {
                svals[0] = (vals[0] + sc / 2) / sc; if (svals[0] < 1) svals[0] = 1;
                svals[1] = (vals[1] + sc / 2) / sc; if (svals[1] < 4) svals[1] = 4;
            }
            apply_filter_kind(dp.draft_doc, kind, svals, mode_flag);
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

            if (cl == IDCMP_CLOSEWINDOW) {
                done = TRUE;
            } else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;                /* ESC -> Cancel */
                else if (code == 0x44) { ok = TRUE; done = TRUE; } /* Return -> Apply */
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_filter_dialog(dlg, kind, lx, sy, nsliders, smin, smax, vals, mode_y, mode_flag, by);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN) {
                    /* Mode buttons row */
                    if (filter_has_mode_row(kind) && my >= mode_y && my < mode_y + 20) {
                        int32_t new_mode = mode_flag;
                        if (kind == FDLG_RADIAL_BLUR || kind == FDLG_LENS_FLARE) {
                            if (mx >= lx && mx < lx + 114) new_mode = 0;
                            else if (mx >= lx + 126 && mx < lx + 240) new_mode = 1;
                        } else if (kind == FDLG_NOISE) {
                            if (mx >= lx && mx < lx + 56)         new_mode &= ~1;
                            else if (mx >= lx + 60 && mx < lx + 116)  new_mode |= 1;
                            else if (mx >= lx + 124 && mx < lx + 180) new_mode &= ~2;
                            else if (mx >= lx + 184 && mx < lx + 240) new_mode |= 2;
                        } else if (kind == FDLG_BEVEL) {
                            if (mx >= lx && mx < lx + 76)         new_mode = 0;
                            else if (mx >= lx + 82 && mx < lx + 158)  new_mode = 1;
                            else if (mx >= lx + 164 && mx < lx + 240) new_mode = 2;
                        }
                        if (new_mode != mode_flag) {
                            mode_flag = new_mode;
                            draw_filter_dialog(dlg, kind, lx, sy, nsliders, smin, smax, vals, mode_y, mode_flag, by);
                            apply_preview = TRUE;
                        }
                    }
                    /* Sliders hit test */
                    for (int i = 0; i < nsliders; i++) {
                        int32_t y0 = sy + i * 36;
                        if (mx >= lx && mx < lx + 240 && my >= y0 - 4 && my <= y0 + 18) {
                            drag_idx = i;
                            int32_t nv = dlg_slider_at(mx, lx, 240, smin[i], smax[i]);
                            vals[i] = nv;
                            char lbl[48];
                            format_filter_slider_label(kind, i, nv, lbl, sizeof(lbl));
                            dlg_slider(dlg->RPort, lx, y0, 240, lbl, nv, smin[i], smax[i]);
                            if (dp.active) apply_draft = TRUE;
                            else if (fast_live) apply_preview = TRUE;
                            break;
                        }
                    }
                    /* Apply / Cancel buttons */
                    if (my >= by && my < by + 22) {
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
                    char lbl[48];
                    format_filter_slider_label(kind, drag_idx, nv, lbl, sizeof(lbl));
                    dlg_slider(dlg->RPort, lx, sy + drag_idx * 36, 240, lbl, nv,
                               smin[drag_idx], smax[drag_idx]);
                    if (dp.active) apply_draft = TRUE;
                    else if (fast_live) apply_preview = TRUE;
                }
            }
        }
    }

    draft_preview_free(&dp);
    CloseWindow(dlg);
    restore_active_layer(doc, backup, nb);
    free(backup);

    if (ok) {
        apply_filter_kind(doc, kind, vals, mode_flag);
        amiga_panels_sync_layers(app);
    }
    amiga_canvas_flush_dirty(app);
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
    int32_t by = hy + LVL_HIST_H + LVL_RAMP_H + LVL_PTR_H + 24;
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
                         IDCMP_REFRESHWINDOW | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) { free(backup); return; }

    int32_t in_b = 0, in_w = 255, gamma_x100 = 100;
    int32_t drag_handle = 0;

    draw_levels_widget(dlg, g_dlg_hist, hx, hy, by, in_b, in_w, gamma_x100, 0, TRUE);

    FilterDraftPreview dp;
    draft_preview_init(&dp, doc, backup);

    BOOL apply_preview = FALSE;
    BOOL apply_draft = FALSE;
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

            if (cl == IDCMP_CLOSEWINDOW) {
                done = TRUE;
            } else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) done = TRUE;
                else if (code == 0x44) { ok = TRUE; done = TRUE; }
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_levels_widget(dlg, g_dlg_hist, hx, hy, by, in_b, in_w, gamma_x100, drag_handle, TRUE);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                int32_t ptr_top = hy + LVL_HIST_H;
                int32_t ptr_bot = ptr_top + LVL_RAMP_H + LVL_PTR_H + 8;
                if (code == SELECTDOWN) {
                    if (my >= by && my < by + 22) {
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
                    drag_handle = 0;
                    draw_levels_widget(dlg, g_dlg_hist, hx, hy, by, in_b, in_w, gamma_x100, 0, FALSE);
                    apply_preview = TRUE;
                }
            } else if (cl == IDCMP_MOUSEMOVE && drag_handle != 0) {
                int32_t rel = mx - hx;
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
                    if (dp.active) apply_draft = TRUE;
                    else apply_preview = TRUE;
                }
            }
        }
    }

    draft_preview_free(&dp);
    CloseWindow(dlg);
    restore_active_layer(doc, backup, nb);
    free(backup);

    if (ok) {
        aim_filter_levels(doc, (uint8_t)in_b, (uint8_t)in_w, gamma_x100, 0, 255);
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
        aim_transform_rotate_layer_free(doc, doc->active_layer, angle_deg * 10);
        amiga_panels_sync_layers(app);
    }
    amiga_canvas_flush_dirty(app);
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
        aim_transform_scale_layer(doc, doc->active_layer, cur_w, cur_h, bicubic != FALSE);
        amiga_panels_sync_layers(app);
    }
    amiga_canvas_flush_dirty(app);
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
        bool res = bicubic ? aim_transform_resize_image_bicubic(doc, cur_w, cur_h)
                           : aim_transform_resize_image(doc, cur_w, cur_h);
        if (res) {
            amiga_panels_sync_layers(app);
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_update_title(app);
            amiga_canvas_redraw_all(app);
        }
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
                        if (dp.active) apply_draft = TRUE;
                        else apply_preview = TRUE;
                    } else if (mx >= lx && mx < lx + 240 && my >= sy + 32 && my <= sy + 54) {
                        drag_idx = 1;
                        opaq_t = dlg_slider_at(mx, lx, 240, 1, 255);
                        if (opaq_t <= trans_t) trans_t = opaq_t - 1;
                        draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);
                        if (dp.active) apply_draft = TRUE;
                        else apply_preview = TRUE;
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
                        if (dp.active) apply_draft = TRUE;
                        else apply_preview = TRUE;
                    }
                } else if (drag_idx == 1) {
                    int32_t nv = dlg_slider_at(mx, lx, 240, 1, 255);
                    if (nv != opaq_t) {
                        opaq_t = nv;
                        if (opaq_t <= trans_t) trans_t = opaq_t - 1;
                        draw_c2a_dialog(dlg, lx, col_y, sy, by, key_col, col_preset, trans_t, opaq_t);
                        if (dp.active) apply_draft = TRUE;
                        else apply_preview = TRUE;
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
            restore_active_layer(doc, backup, nb);
            int32_t sp = doc->undo_pos, sc = doc->undo_count;
            AimPixel sh_col = use_fg ? app->editor.fg_color : aim_rgba(0, 0, 0, 255);
            uint8_t op = (uint8_t)((vals[3] * 255) / 100);
            /* Preview cleanly in-place without mutating layer count */
            aim_filter_drop_shadow(doc, vals[0], vals[1], vals[2] * 128, op, sh_col, false);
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
        AimPixel sh_col = use_fg ? app->editor.fg_color : aim_rgba(0, 0, 0, 255);
        uint8_t op = (uint8_t)((vals[3] * 255) / 100);
        aim_filter_drop_shadow(doc, vals[0], vals[1], vals[2] * 128, op, sh_col, new_layer != FALSE);
        amiga_panels_sync_layers(app);
    }
    amiga_canvas_flush_dirty(app);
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

    int32_t ww = 268;
    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 6;
    int32_t wh = top_off + 306;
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
    int32_t by = sy + 202;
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
                    if (my >= by && my < by + 22) {
                        if (mx >= lx && mx < lx + 74) {
                            b->spacing_pct = 20; b->rotation_deg = 0;
                            b->scatter_pct = 0; b->angle_jitter = 0;
                            b->size_jitter = 0; b->opacity_jitter = 0;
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
