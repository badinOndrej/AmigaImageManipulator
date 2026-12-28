/*
 * amiga_text.c — AmigaOS 3 diskfont.library / graphics.library anti-aliased
 * text rasterizer + GadTools text settings dialog.
 */

#include "amiga_app.h"

#ifdef __AMIGA__
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/diskfont.h>
#include <proto/gadtools.h>
#include <graphics/text.h>
#include <graphics/rastport.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase       *GfxBase;
extern struct Library       *GadToolsBase;
extern struct Library       *DiskfontBase;

bool aim_amiga_render_text_bitmap(const char *text, const char *font_name,
                                  int32_t font_size, AimPixel color,
                                  AimPixel **out_pixels, int32_t *out_w, int32_t *out_h) {
    if (!GfxBase || !text || !text[0] || !out_pixels || !out_w || !out_h) return false;
    if (font_size < 8) font_size = 8;
    if (font_size > 128) font_size = 128;

    /* Try opening at 2x height for 2x2 supersampled anti-aliasing */
    int32_t ss = 2;
    struct TextAttr ta;
    ta.ta_Name  = (STRPTR)(font_name && font_name[0] ? font_name : "topaz.font");
    ta.ta_YSize = (UWORD)(font_size * ss);
    ta.ta_Style = FS_NORMAL;
    ta.ta_Flags = FPF_DISKFONT | FPF_ROMFONT;

    struct TextFont *tf = NULL;
    if (DiskfontBase) tf = OpenDiskFont(&ta);
    if (!tf) tf = OpenFont(&ta);

    /* If 2x font isn't close in size, open at 1x directly */
    if (!tf || (int32_t)tf->tf_YSize < font_size + 4) {
        if (tf) CloseFont(tf);
        ss = 1;
        ta.ta_YSize = (UWORD)font_size;
        if (DiskfontBase) tf = OpenDiskFont(&ta);
        if (!tf) tf = OpenFont(&ta);
    }
    if (!tf) return false;

    /* Measure text bounds */
    struct RastPort mrp;
    InitRastPort(&mrp);
    SetFont(&mrp, tf);
    struct TextExtent te;
    ULONG tlen = (ULONG)strlen(text);
    TextExtent(&mrp, (STRPTR)text, tlen, &te);

    int32_t rw = (int32_t)te.te_Width + 8;
    int32_t rh = (int32_t)tf->tf_YSize + 6;
    if (rw < 8) rw = 8;
    if (rh < 8) rh = 8;
    if (rw > 2048) rw = 2048;
    if (rh > 512) rh = 512;

    /* Allocate 1-bitplane offscreen raster in chip/public graphics memory */
    PLANEPTR plane = AllocRaster((ULONG)rw, (ULONG)rh);
    if (!plane) {
        CloseFont(tf);
        return false;
    }

    struct BitMap bm;
    InitBitMap(&bm, 1, (ULONG)rw, (ULONG)rh);
    bm.Planes[0] = plane;

    struct RastPort rp;
    InitRastPort(&rp);
    rp.BitMap = &bm;
    SetRast(&rp, 0);
    SetFont(&rp, tf);
    SetAPen(&rp, 1);
    SetDrMd(&rp, JAM1);
    Move(&rp, 2, (WORD)(tf->tf_Baseline + 2));
    Text(&rp, (STRPTR)text, tlen);
    WaitBlit();

    int32_t outw = (ss == 2) ? ((rw + 1) / 2) : rw;
    int32_t outh = (ss == 2) ? ((rh + 1) / 2) : rh;
    AimPixel *pix = (AimPixel *)calloc((size_t)outw * (size_t)outh, sizeof(AimPixel));
    if (!pix) {
        FreeRaster(plane, (ULONG)rw, (ULONG)rh);
        CloseFont(tf);
        return false;
    }

    uint32_t bpr = (uint32_t)bm.BytesPerRow;
    const uint8_t *bits = (const uint8_t *)plane;

    if (ss == 2) {
        for (int32_t y = 0; y < outh; y++) {
            for (int32_t x = 0; x < outw; x++) {
                uint32_t hits = 0;
                for (int dy = 0; dy < 2; dy++) {
                    int32_t sy = y * 2 + dy;
                    if (sy >= rh) continue;
                    const uint8_t *row = bits + (size_t)sy * bpr;
                    for (int dx = 0; dx < 2; dx++) {
                        int32_t sx = x * 2 + dx;
                        if (sx >= rw) continue;
                        if (row[sx >> 3] & (0x80U >> (sx & 7))) hits++;
                    }
                }
                if (hits > 0) {
                    uint32_t cov = (hits * 255U) / 4U;
                    uint8_t a = (uint8_t)((cov * (uint32_t)color.a + 127U) / 255U);
                    pix[(size_t)y * (size_t)outw + (size_t)x] = aim_rgba(color.r, color.g, color.b, a);
                }
            }
        }
    } else {
        for (int32_t y = 0; y < outh; y++) {
            const uint8_t *row = bits + (size_t)y * bpr;
            for (int32_t x = 0; x < outw; x++) {
                if (row[x >> 3] & (0x80U >> (x & 7))) {
                    pix[(size_t)y * (size_t)outw + (size_t)x] = color;
                }
            }
        }
    }

    FreeRaster(plane, (ULONG)rw, (ULONG)rh);
    CloseFont(tf);

    *out_pixels = pix;
    *out_w = outw;
    *out_h = outh;
    return true;
}

BOOL amiga_request_text_settings(AmigaApp *app) {
    struct Gadget *glist = NULL;
    struct Gadget *gad = CreateContext(&glist);
    if (!gad) return FALSE;

    int32_t top_off  = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t left_off = app->screen->WBorLeft + 10;

    struct NewGadget ng;
    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = &app->font_attr;
    ng.ng_VisualInfo = app->visual_info;
    ng.ng_Flags      = PLACETEXT_ABOVE;
    ng.ng_LeftEdge   = left_off;
    ng.ng_Width      = 260;
    ng.ng_Height     = 20;

    ng.ng_TopEdge    = top_off + 12;
    ng.ng_GadgetText = (STRPTR)"Text String";
    ng.ng_GadgetID   = 1;
    struct Gadget *g_text = CreateGadget(STRING_KIND, gad, &ng,
        GTST_String,   (ULONG)app->editor.text_string,
        GTST_MaxChars, sizeof(app->editor.text_string) - 1,
        TAG_DONE);
    gad = g_text;

    ng.ng_TopEdge    = top_off + 50;
    ng.ng_GadgetText = (STRPTR)"Amiga Font (e.g. helvetica.font)";
    ng.ng_GadgetID   = 2;
    struct Gadget *g_font = CreateGadget(STRING_KIND, gad, &ng,
        GTST_String,   (ULONG)app->editor.font_name,
        GTST_MaxChars, sizeof(app->editor.font_name) - 1,
        TAG_DONE);
    gad = g_font;

    ng.ng_TopEdge    = top_off + 88;
    ng.ng_Width      = 100;
    ng.ng_GadgetText = (STRPTR)"Size (px)";
    ng.ng_GadgetID   = 3;
    struct Gadget *g_size = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number,   app->editor.font_size,
        GTIN_MaxChars, 3,
        TAG_DONE);
    gad = g_size;

    ng.ng_Flags      = PLACETEXT_IN;
    ng.ng_TopEdge    = top_off + 120;
    ng.ng_Width      = 120;
    ng.ng_Height     = 22;
    ng.ng_LeftEdge   = left_off;
    ng.ng_GadgetText = (STRPTR)"OK";
    ng.ng_GadgetID   = 10;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    ng.ng_LeftEdge   = left_off + 140;
    ng.ng_GadgetText = (STRPTR)"Cancel";
    ng.ng_GadgetID   = 11;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    if (!gad) {
        FreeGadgets(glist);
        return FALSE;
    }

    int32_t ww = 290;
    int32_t wh = top_off + 158;
    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         (app->screen->Width - ww) / 2,
        WA_Top,          (app->screen->Height - wh) / 2,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Text Tool Settings",
        WA_Gadgets,      (ULONG)glist,
        WA_Flags,        WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE | WFLG_SMART_REFRESH,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_REFRESHWINDOW,
        TAG_DONE);

    if (!dlg) {
        FreeGadgets(glist);
        return FALSE;
    }

    GT_RefreshWindow(dlg, NULL);
    ActivateGadget(g_text, dlg, NULL);

    BOOL accepted = FALSE;
    BOOL done = FALSE;
    while (!done) {
        WaitPort(dlg->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(dlg->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            APTR iaddr = imsg->IAddress;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_CLOSEWINDOW) {
                done = TRUE;
            } else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(dlg);
                GT_EndRefresh(dlg, TRUE);
            } else if (cl == IDCMP_GADGETUP) {
                UWORD gid = ((struct Gadget *)iaddr)->GadgetID;
                if (gid == 10) {
                    accepted = TRUE;
                    done = TRUE;
                } else if (gid == 11) {
                    done = TRUE;
                }
            }
        }
    }

    if (accepted) {
        struct StringInfo *st = (struct StringInfo *)g_text->SpecialInfo;
        struct StringInfo *sf = (struct StringInfo *)g_font->SpecialInfo;
        struct StringInfo *ss = (struct StringInfo *)g_size->SpecialInfo;
        if (st && st->Buffer && st->Buffer[0]) {
            snprintf(app->editor.text_string, sizeof(app->editor.text_string), "%s", (const char *)st->Buffer);
        }
        if (sf && sf->Buffer && sf->Buffer[0]) {
            snprintf(app->editor.font_name, sizeof(app->editor.font_name), "%s", (const char *)sf->Buffer);
        }
        if (ss) {
            int32_t sz = (int32_t)ss->LongInt;
            if (sz < 8) sz = 8;
            if (sz > 128) sz = 128;
            app->editor.font_size = sz;
        }
    }

    CloseWindow(dlg);
    FreeGadgets(glist);
    return accepted;
}
#endif
