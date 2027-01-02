/*
 * amiga_text.c — AmigaOS 3 diskfont.library / graphics.library anti-aliased
 * text rasterizer, font handle session, direct on-canvas keyboard editing
 * (via keymap.library), and Multi-Line Paragraph & Typography Editor Dialog.
 */

#include "amiga_app.h"

#ifdef __AMIGA__
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/diskfont.h>
#include <proto/gadtools.h>
#include <proto/keymap.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <graphics/text.h>
#include <graphics/rastport.h>
#include <devices/inputevent.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase       *GfxBase;
extern struct Library       *GadToolsBase;
extern struct Library       *DiskfontBase;
extern struct Library       *CyberGfxBase;
extern struct Library       *KeymapBase;

/* ==================== Diskfont Session Handle ==================== */

struct AimAmigaFont {
    struct TextFont *tf;
    int32_t ss;               /* 2 = 2x2 supersampled AA, 1 = native 1x */
    int32_t actual_ysize;     /* Actual opened font YSize in doc pixels */
    int32_t out_height;       /* Output line height in doc pixels */
    int32_t out_baseline;     /* Output baseline Y in doc pixels */
    int16_t raw_w[256];       /* Unscaled glyph advance in font raster pixels */
    int16_t out_w[256];       /* Scaled glyph advance in doc pixels */
};

AimAmigaFont *aim_amiga_font_open(const char *font_name, int32_t font_size) {
    if (!GfxBase) return NULL;
    if (font_size < 8) font_size = 8;
    if (font_size > 128) font_size = 128;

    int32_t ss = 2;
    struct TextAttr ta;
    ta.ta_Name  = (STRPTR)(font_name && font_name[0] ? font_name : "topaz.font");
    ta.ta_YSize = (UWORD)(font_size * ss);
    ta.ta_Style = FS_NORMAL;
    ta.ta_Flags = FPF_DISKFONT | FPF_ROMFONT;

    struct TextFont *tf = NULL;
    if (DiskfontBase) tf = OpenDiskFont(&ta);
    if (!tf) tf = OpenFont(&ta);

    /* Only keep 2x supersampling if diskfont actually gave a font close to 2*font_size */
    int32_t tol2x = font_size / 3;
    if (tol2x < 4) tol2x = 4;
    if (!tf ||
        (int32_t)tf->tf_YSize < font_size * 2 - tol2x ||
        (int32_t)tf->tf_YSize > font_size * 2 + tol2x) {
        if (tf) CloseFont(tf);
        ss = 1;
        ta.ta_YSize = (UWORD)font_size;
        if (DiskfontBase) tf = OpenDiskFont(&ta);
        if (!tf) tf = OpenFont(&ta);
    }
    if (!tf) return NULL;

    AimAmigaFont *f = (AimAmigaFont *)calloc(1, sizeof(AimAmigaFont));
    if (!f) {
        CloseFont(tf);
        return NULL;
    }
    f->tf = tf;
    f->ss = ss;
    f->actual_ysize = (ss == 2) ? (((int32_t)tf->tf_YSize + 1) / 2) : (int32_t)tf->tf_YSize;
    if (f->actual_ysize < 6) f->actual_ysize = 6;
    int32_t rh = (int32_t)tf->tf_YSize + 6;
    f->out_height   = (ss == 2) ? ((rh + 1) / 2) : rh;
    f->out_baseline = (ss == 2) ? (((int32_t)tf->tf_Baseline + 3) / 2) : ((int32_t)tf->tf_Baseline + 2);

    struct RastPort mrp;
    InitRastPort(&mrp);
    SetFont(&mrp, tf);
    for (int i = 32; i < 256; i++) {
        char ch = (char)i;
        WORD adv = TextLength(&mrp, (STRPTR)&ch, 1);
        if (adv <= 0) adv = (WORD)(tf->tf_XSize > 0 ? tf->tf_XSize : 8);
        f->raw_w[i] = (int16_t)adv;
        int32_t ow = (ss == 2) ? ((adv + 1) / 2) : (int32_t)adv;
        if (ow < 1) ow = 1;
        f->out_w[i] = (int16_t)ow;
    }
    return f;
}

void aim_amiga_font_close(AimAmigaFont *f) {
    if (!f) return;
    if (f->tf) CloseFont(f->tf);
    free(f);
}

int32_t aim_amiga_font_height(const AimAmigaFont *f) {
    return f ? f->out_height : 16;
}

int32_t aim_amiga_font_baseline(const AimAmigaFont *f) {
    return f ? f->out_baseline : 12;
}

int32_t aim_amiga_font_actual_size(const AimAmigaFont *f) {
    return f ? f->actual_ysize : 16;
}

int32_t aim_amiga_font_char_width(const AimAmigaFont *f, uint8_t ch) {
    if (!f) return 8;
    if (ch < 32) return f->out_w[' '];
    return f->out_w[ch];
}

int32_t aim_amiga_font_measure_run(const AimAmigaFont *f, const char *text, int32_t len,
                                   int32_t letter_spacing, int32_t justify_extra_px,
                                   int32_t justify_spaces) {
    if (!f || !f->tf || !text || len <= 0) return 0;
    int32_t ss = f->ss;
    if (letter_spacing == 0 && justify_extra_px <= 0) {
        struct RastPort mrp;
        InitRastPort(&mrp);
        SetFont(&mrp, f->tf);
        WORD raw = TextLength(&mrp, (STRPTR)text, (ULONG)len);
        if (raw < 0) raw = 0;
        return (ss == 2) ? (((int32_t)raw + 1) / 2) : (int32_t)raw;
    }
    int32_t base_extra = (justify_spaces > 0 && justify_extra_px > 0)
                         ? (justify_extra_px / justify_spaces) : 0;
    int32_t rem_extra  = (justify_spaces > 0 && justify_extra_px > 0)
                         ? (justify_extra_px % justify_spaces) : 0;
    int32_t sp_seen = 0;
    int32_t raw_pen = 0;
    for (int32_t i = 0; i < len; i++) {
        uint8_t c = (uint8_t)text[i];
        int32_t adv = (c >= 32) ? (int32_t)f->raw_w[c] : (int32_t)f->raw_w[' '];
        if (i + 1 < len) adv += letter_spacing * ss;
        if (c == ' ' && justify_spaces > 0 && justify_extra_px > 0) {
            adv += (base_extra + (sp_seen < rem_extra ? 1 : 0)) * ss;
            sp_seen++;
        }
        if (adv < ss) adv = ss;
        raw_pen += adv;
    }
    return (ss == 2) ? ((raw_pen + 1) / 2) : raw_pen;
}

bool aim_amiga_font_render_run_alpha(const AimAmigaFont *f, const char *text, int32_t len,
                                     int32_t letter_spacing, int32_t justify_extra_px,
                                     int32_t justify_spaces,
                                     uint8_t **out_alpha, int32_t *out_w, int32_t *out_h) {
    if (!f || !f->tf || !text || len <= 0 || !out_alpha || !out_w || !out_h) return false;

    int32_t ss = f->ss;
    int32_t base_extra = (justify_spaces > 0 && justify_extra_px > 0)
                         ? (justify_extra_px / justify_spaces) : 0;
    int32_t rem_extra  = (justify_spaces > 0 && justify_extra_px > 0)
                         ? (justify_extra_px % justify_spaces) : 0;

    /* Compute required raster width (exact 2*ss left origin so output margin is always 2px!) */
    int32_t rw = 0;
    if (letter_spacing == 0 && justify_extra_px <= 0) {
        struct RastPort mrp;
        InitRastPort(&mrp);
        SetFont(&mrp, f->tf);
        struct TextExtent te;
        TextExtent(&mrp, (STRPTR)text, (ULONG)len, &te);
        WORD tl = TextLength(&mrp, (STRPTR)text, (ULONG)len);
        int32_t extent_r = (int32_t)te.te_Extent.MaxX + 1;
        int32_t max_r = (int32_t)tl > extent_r ? (int32_t)tl : extent_r;
        if ((int32_t)te.te_Width > max_r) max_r = (int32_t)te.te_Width;
        rw = max_r + 4 * ss;
    } else {
        int32_t sp_seen = 0;
        int32_t pen = 2 * ss;
        for (int32_t i = 0; i < len; i++) {
            uint8_t c = (uint8_t)text[i];
            int32_t adv = (c >= 32) ? (int32_t)f->raw_w[c] : (int32_t)f->raw_w[' '];
            if (i + 1 < len) adv += letter_spacing * ss;
            if (c == ' ' && justify_spaces > 0 && justify_extra_px > 0) {
                adv += (base_extra + (sp_seen < rem_extra ? 1 : 0)) * ss;
                sp_seen++;
            }
            if (adv < ss) adv = ss;
            pen += adv;
        }
        rw = pen + 4 * ss;
    }
    int32_t rh = (int32_t)f->tf->tf_YSize + 6;
    if (rw < 8) rw = 8;
    if (rh < 8) rh = 8;
    if (rw > 4096) rw = 4096;
    if (rh > 512)  rh = 512;

    PLANEPTR plane = AllocRaster((ULONG)rw, (ULONG)rh);
    if (!plane) return false;

    struct BitMap bm;
    InitBitMap(&bm, 1, (ULONG)rw, (ULONG)rh);
    bm.Planes[0] = plane;

    struct RastPort rp;
    InitRastPort(&rp);
    rp.BitMap = &bm;
    SetRast(&rp, 0);
    SetFont(&rp, f->tf);
    SetAPen(&rp, 1);
    SetDrMd(&rp, JAM1);

    WORD base_y = (WORD)(f->tf->tf_Baseline + 2);
    if (letter_spacing == 0 && justify_extra_px <= 0) {
        Move(&rp, (WORD)(2 * ss), base_y);
        Text(&rp, (STRPTR)text, (ULONG)len);
    } else {
        int32_t sp_seen = 0;
        int32_t pen = 2 * ss;
        for (int32_t i = 0; i < len; i++) {
            uint8_t c = (uint8_t)text[i];
            if (pen < rw - 2 && c >= 32) {
                Move(&rp, (WORD)pen, base_y);
                Text(&rp, (STRPTR)(text + i), 1);
            }
            int32_t adv = (c >= 32) ? (int32_t)f->raw_w[c] : (int32_t)f->raw_w[' '];
            if (i + 1 < len) adv += letter_spacing * ss;
            if (c == ' ' && justify_spaces > 0 && justify_extra_px > 0) {
                adv += (base_extra + (sp_seen < rem_extra ? 1 : 0)) * ss;
                sp_seen++;
            }
            if (adv < ss) adv = ss;
            pen += adv;
        }
    }
    WaitBlit();

    int32_t outw = (ss == 2) ? ((rw + 1) / 2) : rw;
    int32_t outh = (ss == 2) ? ((rh + 1) / 2) : rh;
    uint8_t *alpha = (uint8_t *)calloc((size_t)outw * (size_t)outh, 1);
    if (!alpha) {
        FreeRaster(plane, (ULONG)rw, (ULONG)rh);
        return false;
    }

    uint32_t bpr = (uint32_t)bm.BytesPerRow;
    const uint8_t *bits = (const uint8_t *)plane;

    if (ss == 2) {
        static const uint8_t cov4[5] = { 0, 64, 128, 191, 255 };
        for (int32_t y = 0; y < outh; y++) {
            uint8_t *drow = alpha + (size_t)y * (size_t)outw;
            for (int32_t x = 0; x < outw; x++) {
                uint32_t hits = 0;
                for (int dy = 0; dy < 2; dy++) {
                    int32_t sy = y * 2 + dy;
                    if (sy >= rh) continue;
                    const uint8_t *srow = bits + (size_t)sy * bpr;
                    for (int dx = 0; dx < 2; dx++) {
                        int32_t sx = x * 2 + dx;
                        if (sx >= rw) continue;
                        if (srow[sx >> 3] & (0x80U >> (sx & 7))) hits++;
                    }
                }
                if (hits > 0) drow[x] = cov4[hits];
            }
        }
    } else {
        for (int32_t y = 0; y < outh; y++) {
            const uint8_t *srow = bits + (size_t)y * bpr;
            uint8_t *drow = alpha + (size_t)y * (size_t)outw;
            for (int32_t x = 0; x < outw; x++) {
                if (srow[x >> 3] & (0x80U >> (x & 7))) drow[x] = 255;
            }
        }
    }

    FreeRaster(plane, (ULONG)rw, (ULONG)rh);
    *out_alpha = alpha;
    *out_w = outw;
    *out_h = outh;
    return true;
}

bool aim_amiga_render_text_bitmap(const char *text, const char *font_name,
                                  int32_t font_size, AimPixel color,
                                  AimPixel **out_pixels, int32_t *out_w, int32_t *out_h) {
    if (!text || !text[0] || !out_pixels || !out_w || !out_h) return false;
    AimAmigaFont *f = aim_amiga_font_open(font_name, font_size);
    if (!f) return false;
    uint8_t *alpha = NULL;
    int32_t w = 0, h = 0;
    bool ok = aim_amiga_font_render_run_alpha(f, text, (int32_t)strlen(text),
                                              0, 0, 0, &alpha, &w, &h);
    aim_amiga_font_close(f);
    if (!ok || !alpha) return false;

    AimPixel *pix = (AimPixel *)calloc((size_t)w * (size_t)h, sizeof(AimPixel));
    if (!pix) {
        free(alpha);
        return false;
    }
    size_t n = (size_t)w * (size_t)h;
    for (size_t i = 0; i < n; i++) {
        if (alpha[i] > 0) {
            uint8_t a = (uint8_t)(((uint32_t)alpha[i] * (uint32_t)color.a + 127U) / 255U);
            pix[i] = aim_rgba(color.r, color.g, color.b, a);
        }
    }
    free(alpha);
    *out_pixels = pix;
    *out_w = w;
    *out_h = h;
    return true;
}

/* ==================== Direct On-Canvas Keyboard Typing ==================== */

void amiga_text_stop_editing(AmigaApp *app) {
    if (!app) return;
    if (app->text_edit_active) {
        app->text_edit_active = FALSE;
        app->text_edit_undo_saved = FALSE;
        amiga_panels_draw_tools(app);
        amiga_canvas_redraw_all(app);
    }
}

/* Translate Amiga rawkey + qualifier to printable ASCII using keymap.library (fallback US table) */
static int translate_rawkey_char(UWORD code, UWORD qual) {
    if (KeymapBase) {
        struct InputEvent ie;
        memset(&ie, 0, sizeof(ie));
        ie.ie_Class     = IECLASS_RAWKEY;
        ie.ie_Code      = code;
        ie.ie_Qualifier = qual;
        char buf[8];
        LONG n = MapRawKey(&ie, (STRPTR)buf, sizeof(buf) - 1, NULL);
        if (n >= 1) {
            unsigned char ch = (unsigned char)buf[0];
            if (ch >= 32 && ch < 127) return (int)ch;
        }
    }
    /* Minimal US fallback table if KeymapBase unavailable */
    static const char unshifted[0x40] = {
        '`','1','2','3','4','5','6','7','8','9','0','-','=','\\',0,'0',
        'q','w','e','r','t','y','u','i','o','p','[',']',0,'1','2','3',
        'a','s','d','f','g','h','j','k','l',';','\'',0,0,'4','5','6',
        0,'z','x','c','v','b','n','m',',','.','/',0,'.','7','8','9'
    };
    static const char shifted[0x40] = {
        '~','!','@','#','$','%','^','&','*','(',')','_','+','|',0,'0',
        'Q','W','E','R','T','Y','U','I','O','P','{','}',0,'1','2','3',
        'A','S','D','F','G','H','J','K','L',':','"',0,0,'4','5','6',
        0,'Z','X','C','V','B','N','M','<','>','?',0,'.','7','8','9'
    };
    if (code == 0x40) return ' ';
    if (code < 0x40) {
        BOOL sh = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT | IEQUALIFIER_CAPSLOCK)) != 0;
        char c = sh ? shifted[code] : unshifted[code];
        if (c >= 32) return (int)(unsigned char)c;
    }
    return 0;
}

static void text_move_caret_vert(const AimLayer *act, int32_t *caret_pos, int32_t dir) {
    int32_t cx = 0, cy = 0, ch = 16;
    if (!aim_text_layout_caret(act, *caret_pos, &cx, &cy, &ch)) return;
    int32_t step = (ch * (act->text_line_spacing >= 60 ? act->text_line_spacing : 120) + 50) / 100;
    if (step < ch) step = ch;
    if (step < 6) step = 6;
    *caret_pos = aim_text_caret_from_point(act, cx, cy + dir * step + (ch / 2));
}

BOOL amiga_text_handle_rawkey(AmigaApp *app, UWORD code, UWORD qual) {
    if (!app || !app->text_edit_active || !app->editor.doc) return FALSE;
    if (app->editor.active_tool != AIM_TOOL_TEXT) {
        app->text_edit_active = FALSE;
        return FALSE;
    }
    AimLayer *act = aim_doc_active_layer(app->editor.doc);
    if (!act || !act->is_text_layer || act->locked) {
        app->text_edit_active = FALSE;
        return FALSE;
    }
    /* Let menu/command shortcuts pass through */
    if (qual & (IEQUALIFIER_RCOMMAND | IEQUALIFIER_LCOMMAND | IEQUALIFIER_CONTROL)) {
        return FALSE;
    }

    if (code == 0x45) { /* ESC -> finish direct on-canvas typing */
        amiga_text_stop_editing(app);
        return TRUE;
    }

    int32_t len = (int32_t)strlen(act->text_string);
    int32_t pos = app->text_caret_pos;
    if (pos < 0) pos = 0;
    if (pos > len) pos = len;

    /* Arrow keys (Up=0x4C, Down=0x4D, Right=0x4E, Left=0x4F): pure XOR caret move (0 blits!) */
    if (code == 0x4F || code == 0x4E || code == 0x4C || code == 0x4D) {
        int32_t npos = pos;
        if (code == 0x4F && npos > 0) npos--;
        else if (code == 0x4E && npos < len) npos++;
        else if (code == 0x4C) text_move_caret_vert(act, &npos, -1);
        else if (code == 0x4D) text_move_caret_vert(act, &npos,  1);
        if (npos != pos) {
            amiga_canvas_xor_text_box(app);
            app->text_caret_pos = npos;
            amiga_canvas_xor_text_box(app);
        }
        return TRUE;
    }

    char work[AIM_TEXT_MAX_LEN];
    snprintf(work, sizeof(work), "%s", act->text_string);
    BOOL changed = FALSE;

    if (code == 0x41) { /* Backspace */
        if (pos > 0) {
            memmove(work + pos - 1, work + pos, (size_t)(len - pos + 1));
            pos--;
            changed = TRUE;
        }
    } else if (code == 0x46) { /* Delete */
        if (pos < len) {
            memmove(work + pos, work + pos + 1, (size_t)(len - pos));
            changed = TRUE;
        }
    } else if (code == 0x44 || code == 0x43) { /* Return / Numeric Enter -> newline */
        if (len + 1 < AIM_TEXT_MAX_LEN) {
            memmove(work + pos + 1, work + pos, (size_t)(len - pos + 1));
            work[pos] = '\n';
            pos++;
            changed = TRUE;
        }
    } else {
        int ch = translate_rawkey_char(code, qual);
        if (ch >= 32 && ch < 127 && len + 1 < AIM_TEXT_MAX_LEN) {
            memmove(work + pos + 1, work + pos, (size_t)(len - pos + 1));
            work[pos] = (char)ch;
            pos++;
            changed = TRUE;
        }
    }

    if (!changed) return TRUE;

    /* Erase old XOR box + caret BEFORE updating text, then partial-blit ONLY the text dirty rect! */
    amiga_canvas_xor_text_box(app);

    app->text_caret_pos = pos;
    snprintf(app->editor.text_string, sizeof(app->editor.text_string), "%s", work);

    AimTextProps props;
    aim_text_props_from_layer(act, &props);
    props.text = work;

    BOOL rec_undo = !app->text_edit_undo_saved;
    if (aim_text_update_layer_props(app->editor.doc, app->editor.doc->active_layer,
                                    &props, act->text_x, act->text_y, rec_undo != FALSE)) {
        app->text_edit_undo_saved = TRUE;
        if (app->gad_opt_text_str && app->win_tools) {
            const char *disp = strchr(app->editor.text_string, '\n')
                               ? "(Multi-line)" : app->editor.text_string;
            GT_SetGadgetAttrs(app->gad_opt_text_str, app->win_tools, NULL,
                              GTST_String, (ULONG)disp, TAG_DONE);
        }
        amiga_canvas_flush_text_edit(app);
    } else {
        amiga_canvas_xor_text_box(app);
    }
    return TRUE;
}

/* ==================== Multi-Line Paragraph & Typography Dialog ==================== */

static void tdlg_fill_bg(struct Window *dlg) {
    int32_t iw = dlg->Width - dlg->BorderLeft - dlg->BorderRight;
    int32_t ih = dlg->Height - dlg->BorderTop - dlg->BorderBottom;
    if (iw > 0 && ih > 0) {
        FillPixelArray(dlg->RPort, (UWORD)dlg->BorderLeft, (UWORD)dlg->BorderTop,
                       (UWORD)iw, (UWORD)ih, AIM_UI_BG);
    }
}

static void tdlg_label(struct RastPort *rp, int32_t x, int32_t y, const char *txt) {
    if (!txt || !txt[0]) return;
    SetAPen(rp, AIM_UI_TEXT_PEN);
    SetDrMd(rp, JAM1);
    Move(rp, (WORD)x, (WORD)y);
    Text(rp, (STRPTR)txt, (ULONG)strlen(txt));
}

static void tdlg_button(struct RastPort *rp, int32_t x, int32_t y, int32_t w, int32_t h,
                        const char *lbl, BOOL active) {
    ULONG face = active ? AIM_UI_ACCENT    : AIM_UI_CTRL;
    ULONG hi   = active ? AIM_UI_ACCENT_HI : AIM_UI_CTRL_HI;
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h, face);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, 1, hi);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, 1, (UWORD)h, hi);
    FillPixelArray(rp, (UWORD)x, (UWORD)(y + h - 1), (UWORD)w, 1, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)(x + w - 1), (UWORD)y, 1, (UWORD)h, AIM_UI_CTRL_LO);
    if (lbl && lbl[0]) {
        int32_t len = (int32_t)strlen(lbl);
        int32_t max_c = (w - 8) / 8;
        if (max_c < 1) max_c = 1;
        if (len > max_c) len = max_c;
        int32_t tx = x + (w - len * 8) / 2;
        if (tx < x + 4) tx = x + 4;
        SetAPen(rp, active ? AIM_UI_ACCENT_TXT : AIM_UI_TEXT_PEN);
        SetDrMd(rp, JAM1);
        Move(rp, (WORD)tx, (WORD)(y + (h / 2) + 3));
        Text(rp, (STRPTR)lbl, (ULONG)len);
    }
}

static void tdlg_slider(struct RastPort *rp, int32_t x, int32_t y, int32_t w,
                        const char *lbl, int32_t val, int32_t min_v, int32_t max_v) {
    FillPixelArray(rp, (UWORD)x, (UWORD)(y - 11), (UWORD)w, 25, AIM_UI_BG);
    tdlg_label(rp, x, y - 3, lbl);
    const int32_t th = 12;
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, th, AIM_UI_WELL);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, 1, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, 1, th, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)x, (UWORD)(y + th - 1), (UWORD)w, 1, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)(x + w - 1), (UWORD)y, 1, th, AIM_UI_CTRL_HI);
    int32_t clamped = val < min_v ? min_v : (val > max_v ? max_v : val);
    int32_t span = max_v - min_v;
    int32_t inner = w - 4;
    int32_t fw = span > 0 ? ((clamped - min_v) * inner) / span : 0;
    if (fw > 0) FillPixelArray(rp, (UWORD)(x + 2), (UWORD)(y + 2), (UWORD)fw, th - 4, AIM_UI_ACCENT);
    int32_t kx = x + 2 + fw - 3;
    if (kx < x + 1) kx = x + 1;
    if (kx > x + w - 7) kx = x + w - 7;
    FillPixelArray(rp, (UWORD)kx, (UWORD)(y + 1), 6, th - 2, 0xFFE6EAF4UL);
}

static int32_t tdlg_slider_at(int32_t mx, int32_t x, int32_t w, int32_t min_v, int32_t max_v) {
    int32_t rel = mx - (x + 2);
    int32_t inner = w - 4;
    if (inner < 1) inner = 1;
    if (rel < 0) rel = 0;
    if (rel > inner) rel = inner;
    return min_v + (rel * (max_v - min_v) + inner / 2) / inner;
}

/* Soft-wrap text into 44-char display rows inside the multi-line editor box */
typedef struct EdRow {
    int32_t start;
    int32_t len;
} EdRow;

static int32_t build_ed_rows(const char *txt, int32_t max_cols, EdRow *rows, int32_t max_rows) {
    int32_t slen = (int32_t)strlen(txt);
    int32_t nr = 0;
    int32_t pos = 0;
    if (slen == 0) {
        rows[0].start = 0; rows[0].len = 0;
        return 1;
    }
    while (pos <= slen && nr < max_rows) {
        int32_t nl = pos;
        while (nl < slen && txt[nl] != '\n') nl++;
        int32_t cur = pos;
        if (nl == pos) {
            rows[nr].start = pos; rows[nr].len = 0; nr++;
        } else {
            while (cur < nl && nr < max_rows) {
                int32_t take = nl - cur;
                if (take > max_cols) take = max_cols;
                rows[nr].start = cur;
                rows[nr].len   = take;
                nr++;
                cur += take;
            }
        }
        if (nl >= slen) break;
        pos = nl + 1;
        if (pos == slen && nr < max_rows) {
            rows[nr].start = slen; rows[nr].len = 0; nr++;
            break;
        }
    }
    return nr;
}

typedef struct TextDlgState {
    char         text[AIM_TEXT_MAX_LEN];
    char         font_name[48];
    int32_t      font_size;
    AimTextAlign align;
    int32_t      leading;
    int32_t      tracking;
    uint8_t      style;
    uint8_t      out_w;
    AimPixel     out_col;
    int32_t      box_w;
    int32_t      box_h;
    int32_t      caret;
    int32_t      scroll_row;
    BOOL         editing_existing;
} TextDlgState;

static void draw_multiline_editor_box(struct Window *dlg, const TextDlgState *st,
                                      int32_t x, int32_t y, int32_t w, int32_t h) {
    struct RastPort *rp = dlg->RPort;
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h, AIM_UI_WELL);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, 1, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, 1, (UWORD)h, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)x, (UWORD)(y + h - 1), (UWORD)w, 1, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)(x + w - 1), (UWORD)y, 1, (UWORD)h, AIM_UI_CTRL_HI);

    int32_t max_cols = (w - 10) / 8;
    if (max_cols < 8) max_cols = 8;
    int32_t vis_rows = (h - 6) / 11;
    if (vis_rows < 1) vis_rows = 1;

    EdRow rows[64];
    int32_t nr = build_ed_rows(st->text, max_cols, rows, 64);

    /* Find caret row & col */
    int32_t crow = nr - 1, ccol = 0;
    for (int32_t i = 0; i < nr; i++) {
        if (st->caret >= rows[i].start && st->caret <= rows[i].start + rows[i].len) {
            crow = i;
            ccol = st->caret - rows[i].start;
            break;
        }
    }
    int32_t sr = st->scroll_row;
    if (crow < sr) sr = crow;
    if (crow >= sr + vis_rows) sr = crow - vis_rows + 1;
    if (sr < 0) sr = 0;

    SetAPen(rp, AIM_UI_TEXT_PEN);
    SetDrMd(rp, JAM1);
    for (int32_t vi = 0; vi < vis_rows && sr + vi < nr; vi++) {
        const EdRow *r = &rows[sr + vi];
        int32_t ry = y + 4 + vi * 11;
        if (r->len > 0) {
            Move(rp, (WORD)(x + 5), (WORD)(ry + 8));
            Text(rp, (STRPTR)(st->text + r->start), (ULONG)r->len);
        }
        if (sr + vi == crow) {
            int32_t cx = x + 5 + ccol * 8;
            if (cx > x + w - 4) cx = x + w - 4;
            FillPixelArray(rp, (UWORD)cx, (UWORD)ry, 2, 10, AIM_UI_ACCENT_HI);
        }
    }
}

static void draw_edit_text_dlg(struct Window *dlg, const TextDlgState *st,
                               int32_t lx, int32_t top_off) {
    struct RastPort *rp = dlg->RPort;
    tdlg_fill_bg(dlg);
    int32_t cw = 376;

    tdlg_label(rp, lx, top_off + 10, "Paragraph Text (Return=New Line, Esc=Cancel)");
    draw_multiline_editor_box(dlg, st, lx, top_off + 14, cw, 88);

    /* Font + Size row */
    char flbl[48];
    char fbase[64];
    snprintf(fbase, sizeof(fbase), "%s", st->font_name[0] ? st->font_name : "helvetica.font");
    char *dot = strstr(fbase, ".font");
    if (dot) *dot = '\0';
    snprintf(flbl, sizeof(flbl), "%.16s %ldpt", fbase, (long)st->font_size);
    amiga_dropdown_draw(dlg, lx, top_off + 110, 224, 20, flbl);
    tdlg_button(rp, lx + 232, top_off + 110, 32, 20, "-", FALSE);
    char slbl[24];
    snprintf(slbl, sizeof(slbl), "%ldpx", (long)st->font_size);
    tdlg_button(rp, lx + 268, top_off + 110, 72, 20, slbl, FALSE);
    tdlg_button(rp, lx + 344, top_off + 110, 32, 20, "+", FALSE);

    /* Alignment row */
    tdlg_button(rp, lx,       top_off + 136, 90, 20, "Left",    st->align == AIM_TEXT_ALIGN_LEFT);
    tdlg_button(rp, lx + 95,  top_off + 136, 90, 20, "Center",  st->align == AIM_TEXT_ALIGN_CENTER);
    tdlg_button(rp, lx + 190, top_off + 136, 90, 20, "Right",   st->align == AIM_TEXT_ALIGN_RIGHT);
    tdlg_button(rp, lx + 286, top_off + 136, 90, 20, "Justify", st->align == AIM_TEXT_ALIGN_JUSTIFY);

    /* Style toggles row */
    tdlg_button(rp, lx,       top_off + 162, 90, 20, "Bold",      (st->style & AIM_TEXT_STYLE_BOLD) != 0);
    tdlg_button(rp, lx + 95,  top_off + 162, 90, 20, "Italic",    (st->style & AIM_TEXT_STYLE_ITALIC) != 0);
    tdlg_button(rp, lx + 190, top_off + 162, 90, 20, "Underline", (st->style & AIM_TEXT_STYLE_UNDERLINE) != 0);
    tdlg_button(rp, lx + 286, top_off + 162, 90, 20, "Outline",   (st->style & AIM_TEXT_STYLE_OUTLINE) != 0);

    /* Leading & Tracking sliders */
    char lbuf[32], tbuf[32];
    snprintf(lbuf, sizeof(lbuf), "Leading: %ld%%", (long)st->leading);
    snprintf(tbuf, sizeof(tbuf), "Tracking: %+ldpx", (long)st->tracking);
    tdlg_slider(rp, lx,       top_off + 198, 184, lbuf, st->leading,  60, 250);
    tdlg_slider(rp, lx + 192, top_off + 198, 184, tbuf, st->tracking, -4, 24);

    /* Outline Width slider + Outline Color cycle button */
    char obuf[32];
    snprintf(obuf, sizeof(obuf), "Outline Width: %ldpx", (long)st->out_w);
    tdlg_slider(rp, lx, top_off + 228, 184, obuf, st->out_w, 1, 8);

    tdlg_button(rp, lx + 192, top_off + 220, 184, 20,
                st->out_col.a == 0 ? "Outline: Auto" : "Outline Color", FALSE);
    AimPixel show_oc = (st->out_col.a > 0) ? st->out_col : aim_rgba(128, 128, 128, 255);
    ULONG oc32 = 0xFF000000UL | ((ULONG)show_oc.r << 16) |
                 ((ULONG)show_oc.g << 8) | (ULONG)show_oc.b;
    FillPixelArray(rp, (UWORD)(lx + 198), (UWORD)(top_off + 224), 16, 12, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)(lx + 199), (UWORD)(top_off + 225), 14, 10, oc32);

    /* Frame Mode toggle + Clear Text */
    char boxlbl[32];
    if (st->box_w > 0) snprintf(boxlbl, sizeof(boxlbl), "Box: %ldx%ld", (long)st->box_w, (long)st->box_h);
    else               snprintf(boxlbl, sizeof(boxlbl), "Mode: Point Text");
    tdlg_button(rp, lx,       top_off + 248, 184, 20, boxlbl, st->box_w > 0);
    tdlg_button(rp, lx + 192, top_off + 248, 184, 20, "Clear Text", FALSE);

    /* Bottom action row */
    tdlg_button(rp, lx,       top_off + 276, 184, 22, "Apply / OK", TRUE);
    tdlg_button(rp, lx + 192, top_off + 276, 184, 22, "Cancel",     FALSE);
}

void amiga_dialog_edit_text(AmigaApp *app) {
    if (!app || !app->editor.doc) return;
    amiga_panels_commit_strings(app);
    amiga_text_stop_editing(app);

    TextDlgState *st = (TextDlgState *)calloc(1, sizeof(TextDlgState));
    if (!st) return;

    AimLayer *act = aim_doc_active_layer(app->editor.doc);
    BOOL editing_existing = (act && act->is_text_layer && !app->text_place_new);
    st->editing_existing = editing_existing;
    if (editing_existing) {
        snprintf(st->text, sizeof(st->text), "%s", act->text_string);
        snprintf(st->font_name, sizeof(st->font_name), "%s", act->text_font);
        st->font_size = act->text_size > 0 ? act->text_size : 24;
        st->align     = act->text_align;
        st->leading   = act->text_line_spacing >= 60 ? act->text_line_spacing : 120;
        st->tracking  = act->text_letter_spacing;
        st->style     = act->text_style;
        st->out_w     = act->text_outline_width > 0 ? act->text_outline_width : 1;
        st->out_col   = act->text_outline_color;
        st->box_w     = act->text_box_w;
        st->box_h     = act->text_box_h;
    } else {
        snprintf(st->text, sizeof(st->text), "%s", app->editor.text_string);
        snprintf(st->font_name, sizeof(st->font_name), "%s", app->editor.font_name);
        st->font_size = app->editor.font_size > 0 ? app->editor.font_size : 24;
        st->align     = app->editor.text_align;
        st->leading   = app->editor.text_line_spacing >= 60 ? app->editor.text_line_spacing : 120;
        st->tracking  = app->editor.text_letter_spacing;
        st->style     = app->editor.text_style;
        st->out_w     = app->editor.text_outline_width > 0 ? app->editor.text_outline_width : 1;
        st->out_col   = app->editor.text_outline_color;
        st->box_w     = 0;
        st->box_h     = 0;
    }
    st->caret = (int32_t)strlen(st->text);

    int32_t top_off = app->screen->WBorTop + app->screen->Font->ta_YSize + 8;
    int32_t lx = app->screen->WBorLeft + 10;
    int32_t cw = 376;
    int32_t win_w = cw + lx * 2;
    int32_t win_h = top_off + 310;

    struct Window *dlg = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,      (app->screen->Width - win_w) / 2,
        WA_Top,       (app->screen->Height - win_h) / 2,
        WA_Width,     win_w,
        WA_Height,    win_h,
        WA_Title,     (ULONG)"Multi-Line Text & Typography Editor",
        WA_Flags,     WFLG_DRAGBAR | WFLG_CLOSEGADGET | WFLG_ACTIVATE |
                      WFLG_SMART_REFRESH | WFLG_REPORTMOUSE,
        WA_IDCMP,     IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
                      IDCMP_MOUSEMOVE | IDCMP_VANILLAKEY | IDCMP_RAWKEY,
        TAG_DONE);
    if (!dlg) {
        free(st);
        return;
    }

    draw_edit_text_dlg(dlg, st, lx, top_off);

    int32_t drag_sl = 0; /* 0=none, 1=leading, 2=tracking, 3=out_w */
    int32_t out_preset = 0;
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

            if (cl == IDCMP_CLOSEWINDOW) {
                done = TRUE;
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(dlg); EndRefresh(dlg, TRUE);
                draw_edit_text_dlg(dlg, st, lx, top_off);
            } else if (cl == IDCMP_VANILLAKEY) {
                int32_t len = (int32_t)strlen(st->text);
                if (st->caret > len) st->caret = len;
                if (code == 27) { /* ESC */
                    done = TRUE;
                } else if (code == 8) { /* Backspace */
                    if (st->caret > 0) {
                        memmove(st->text + st->caret - 1, st->text + st->caret, (size_t)(len - st->caret + 1));
                        st->caret--;
                        draw_multiline_editor_box(dlg, st, lx, top_off + 14, cw, 88);
                    }
                } else if (code == 127) { /* Delete */
                    if (st->caret < len) {
                        memmove(st->text + st->caret, st->text + st->caret + 1, (size_t)(len - st->caret));
                        draw_multiline_editor_box(dlg, st, lx, top_off + 14, cw, 88);
                    }
                } else if (code == 13 || code == 10) { /* Return -> newline */
                    if (len + 1 < AIM_TEXT_MAX_LEN) {
                        memmove(st->text + st->caret + 1, st->text + st->caret, (size_t)(len - st->caret + 1));
                        st->text[st->caret++] = '\n';
                        draw_multiline_editor_box(dlg, st, lx, top_off + 14, cw, 88);
                    }
                } else if (code >= 32 && code < 127 && len + 1 < AIM_TEXT_MAX_LEN) {
                    memmove(st->text + st->caret + 1, st->text + st->caret, (size_t)(len - st->caret + 1));
                    st->text[st->caret++] = (char)code;
                    draw_multiline_editor_box(dlg, st, lx, top_off + 14, cw, 88);
                }
            } else if (cl == IDCMP_RAWKEY) {
                int32_t len = (int32_t)strlen(st->text);
                if (code == 0x4F) { /* Left */
                    if (st->caret > 0) st->caret--;
                    draw_multiline_editor_box(dlg, st, lx, top_off + 14, cw, 88);
                } else if (code == 0x4E) { /* Right */
                    if (st->caret < len) st->caret++;
                    draw_multiline_editor_box(dlg, st, lx, top_off + 14, cw, 88);
                } else if (code == 0x4C || code == 0x4D) { /* Up / Down */
                    EdRow rows[64];
                    int32_t max_cols = (cw - 10) / 8;
                    int32_t nr = build_ed_rows(st->text, max_cols, rows, 64);
                    int32_t cr = nr - 1, cc = 0;
                    for (int32_t i = 0; i < nr; i++) {
                        if (st->caret >= rows[i].start && st->caret <= rows[i].start + rows[i].len) {
                            cr = i; cc = st->caret - rows[i].start; break;
                        }
                    }
                    int32_t tr = (code == 0x4C) ? (cr - 1) : (cr + 1);
                    if (tr >= 0 && tr < nr) {
                        if (cc > rows[tr].len) cc = rows[tr].len;
                        st->caret = rows[tr].start + cc;
                        draw_multiline_editor_box(dlg, st, lx, top_off + 14, cw, 88);
                    }
                }
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTUP) {
                drag_sl = 0;
            } else if (cl == IDCMP_MOUSEMOVE && drag_sl != 0) {
                if (drag_sl == 1) {
                    st->leading = tdlg_slider_at(mx, lx, 184, 60, 250);
                    char lbuf[32]; snprintf(lbuf, sizeof(lbuf), "Leading: %ld%%", (long)st->leading);
                    tdlg_slider(dlg->RPort, lx, top_off + 198, 184, lbuf, st->leading, 60, 250);
                } else if (drag_sl == 2) {
                    st->tracking = tdlg_slider_at(mx, lx + 192, 184, -4, 24);
                    char tbuf[32]; snprintf(tbuf, sizeof(tbuf), "Tracking: %+ldpx", (long)st->tracking);
                    tdlg_slider(dlg->RPort, lx + 192, top_off + 198, 184, tbuf, st->tracking, -4, 24);
                } else if (drag_sl == 3) {
                    st->out_w = (uint8_t)tdlg_slider_at(mx, lx, 184, 1, 8);
                    char obuf[32]; snprintf(obuf, sizeof(obuf), "Outline Width: %ldpx", (long)st->out_w);
                    tdlg_slider(dlg->RPort, lx, top_off + 228, 184, obuf, st->out_w, 1, 8);
                }
            } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                /* Click inside multi-line editor box -> place caret */
                if (mx >= lx && mx < lx + cw && my >= top_off + 14 && my < top_off + 102) {
                    EdRow rows[64];
                    int32_t max_cols = (cw - 10) / 8;
                    int32_t nr = build_ed_rows(st->text, max_cols, rows, 64);
                    int32_t row_idx = st->scroll_row + (my - (top_off + 18)) / 11;
                    if (row_idx < 0) row_idx = 0;
                    if (row_idx >= nr) row_idx = nr - 1;
                    int32_t col_idx = (mx - (lx + 5) + 4) / 8;
                    if (col_idx < 0) col_idx = 0;
                    if (col_idx > rows[row_idx].len) col_idx = rows[row_idx].len;
                    st->caret = rows[row_idx].start + col_idx;
                    draw_multiline_editor_box(dlg, st, lx, top_off + 14, cw, 88);
                } else if (my >= top_off + 110 && my < top_off + 130) {
                    if (mx >= lx && mx < lx + 224) {
                        if (amiga_asl_request_font(app, st->font_name, sizeof(st->font_name), &st->font_size)) {
                            draw_edit_text_dlg(dlg, st, lx, top_off);
                        }
                    } else if (mx >= lx + 232 && mx < lx + 264) {
                        if (st->font_size > 8) { st->font_size -= 2; if (st->font_size < 8) st->font_size = 8; }
                        draw_edit_text_dlg(dlg, st, lx, top_off);
                    } else if (mx >= lx + 344 && mx < lx + 376) {
                        if (st->font_size < 128) { st->font_size += 2; if (st->font_size > 128) st->font_size = 128; }
                        draw_edit_text_dlg(dlg, st, lx, top_off);
                    }
                } else if (my >= top_off + 136 && my < top_off + 156) {
                    if (mx < lx + 92)       st->align = AIM_TEXT_ALIGN_LEFT;
                    else if (mx < lx + 188) st->align = AIM_TEXT_ALIGN_CENTER;
                    else if (mx < lx + 283) st->align = AIM_TEXT_ALIGN_RIGHT;
                    else                    st->align = AIM_TEXT_ALIGN_JUSTIFY;
                    draw_edit_text_dlg(dlg, st, lx, top_off);
                } else if (my >= top_off + 162 && my < top_off + 182) {
                    if (mx < lx + 92)       st->style ^= AIM_TEXT_STYLE_BOLD;
                    else if (mx < lx + 188) st->style ^= AIM_TEXT_STYLE_ITALIC;
                    else if (mx < lx + 283) st->style ^= AIM_TEXT_STYLE_UNDERLINE;
                    else                    st->style ^= AIM_TEXT_STYLE_OUTLINE;
                    draw_edit_text_dlg(dlg, st, lx, top_off);
                } else if (my >= top_off + 190 && my <= top_off + 214) {
                    if (mx < lx + 188) {
                        drag_sl = 1;
                        st->leading = tdlg_slider_at(mx, lx, 184, 60, 250);
                        char lbuf[32]; snprintf(lbuf, sizeof(lbuf), "Leading: %ld%%", (long)st->leading);
                        tdlg_slider(dlg->RPort, lx, top_off + 198, 184, lbuf, st->leading, 60, 250);
                    } else {
                        drag_sl = 2;
                        st->tracking = tdlg_slider_at(mx, lx + 192, 184, -4, 24);
                        char tbuf[32]; snprintf(tbuf, sizeof(tbuf), "Tracking: %+ldpx", (long)st->tracking);
                        tdlg_slider(dlg->RPort, lx + 192, top_off + 198, 184, tbuf, st->tracking, -4, 24);
                    }
                } else if (my >= top_off + 218 && my <= top_off + 242) {
                    if (mx < lx + 188) {
                        drag_sl = 3;
                        st->out_w = (uint8_t)tdlg_slider_at(mx, lx, 184, 1, 8);
                        st->style |= AIM_TEXT_STYLE_OUTLINE;
                        draw_edit_text_dlg(dlg, st, lx, top_off);
                    } else {
                        out_preset = (out_preset + 1) & 3;
                        if (out_preset == 0)      st->out_col = aim_rgba(0, 0, 0, 0); /* Auto = FG color */
                        else if (out_preset == 1) st->out_col = aim_rgba(0, 0, 0, 255);
                        else if (out_preset == 2) st->out_col = aim_rgba(255, 255, 255, 255);
                        else                      st->out_col = app->editor.bg_color;
                        st->style |= AIM_TEXT_STYLE_OUTLINE;
                        draw_edit_text_dlg(dlg, st, lx, top_off);
                    }
                } else if (my >= top_off + 248 && my < top_off + 268) {
                    if (mx < lx + 188) {
                        if (st->box_w > 0) {
                            st->box_w = 0; st->box_h = 0;
                        } else {
                            st->box_w = app->editor.doc->width / 2;
                            if (st->box_w < 120) st->box_w = 120;
                            st->box_h = app->editor.doc->height / 3;
                            if (st->box_h < 60) st->box_h = 60;
                        }
                        draw_edit_text_dlg(dlg, st, lx, top_off);
                    } else {
                        st->text[0] = '\0';
                        st->caret = 0;
                        st->scroll_row = 0;
                        draw_multiline_editor_box(dlg, st, lx, top_off + 14, cw, 88);
                    }
                } else if (my >= top_off + 276 && my < top_off + 298) {
                    if (mx < lx + 188) { ok = TRUE; done = TRUE; }
                    else               { done = TRUE; }
                }
            }
        }
    }

    CloseWindow(dlg);

    if (ok) {
        snprintf(app->editor.text_string, sizeof(app->editor.text_string), "%s", st->text);
        snprintf(app->editor.font_name, sizeof(app->editor.font_name), "%s", st->font_name);
        app->editor.font_size           = st->font_size;
        app->editor.text_align          = st->align;
        app->editor.text_line_spacing   = st->leading;
        app->editor.text_letter_spacing = st->tracking;
        app->editor.text_style          = st->style;
        app->editor.text_outline_width  = st->out_w;
        app->editor.text_outline_color  = st->out_col;

        if (app->gad_opt_text_str && app->win_tools) {
            GT_SetGadgetAttrs(app->gad_opt_text_str, app->win_tools, NULL,
                              GTST_String, (ULONG)app->editor.text_string, TAG_DONE);
        }

        if (st->editing_existing && act && act->is_text_layer && !act->locked) {
            AimTextProps props;
            aim_text_props_defaults(&props);
            props.text           = st->text;
            props.font_name      = st->font_name;
            props.font_size      = st->font_size;
            props.color          = app->editor.fg_color;
            props.align          = st->align;
            props.box_w          = st->box_w;
            props.box_h          = st->box_h;
            props.line_spacing   = st->leading;
            props.letter_spacing = st->tracking;
            props.style_flags    = st->style;
            props.outline_width  = st->out_w;
            props.outline_color  = st->out_col;
            aim_text_update_layer_props(app->editor.doc, app->editor.doc->active_layer,
                                        &props, act->text_x, act->text_y, true);
            amiga_panels_sync_layers(app);
        }
        amiga_panels_draw_tools(app);
        amiga_canvas_redraw_all(app);
    }

    free(st);
}

BOOL amiga_request_text_settings(AmigaApp *app) {
    amiga_dialog_edit_text(app);
    return TRUE;
}
#endif
