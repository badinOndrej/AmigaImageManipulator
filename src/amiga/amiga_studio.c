/*
 * amiga_studio.c — Module 7 Studio UI & Ergonomics:
 *   - Runtime-switchable UI Themes (Dark Studio, Classic Workbench 3.x, Midnight Teal)
 *   - Bird's-Eye Navigator Minimap Window (live viewport drag + quick zoom buttons)
 *   - Visual Undo History Window (scrollable named undo states + 1-click multi-step jump)
 */

#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase       *GfxBase;
extern struct Library       *CyberGfxBase;

/* ==================== Runtime UI Themes ==================== */

static const AimUiTheme g_themes[AIM_THEME_COUNT] = {
    /* AIM_THEME_DARK_STUDIO */
    {
        0xFF343844UL, /* bg */
        0xFF242731UL, /* well */
        0xFF444958UL, /* ctrl */
        0xFF7E869AUL, /* ctrl_hi */
        0xFF1D2029UL, /* ctrl_lo */
        0xFF4A76CAUL, /* accent */
        0xFF7CA4F0UL, /* accent_hi */
        0xFF2C303CUL, /* row_alt */
        0xFF323644UL, /* row_even */
        0xFF56C278UL, /* green */
        0xFF282C38UL, /* ruler_bg */
        0xFF28D8F0UL, /* guide_rgb (cyan) */
        2, 2, 1, 0
    },
    /* AIM_THEME_WORKBENCH (Classic AmigaOS 3.1 Workbench gray + blue) */
    {
        0xFFAAAAAAUL, /* bg */
        0xFF888888UL, /* well */
        0xFFBBBBBBUL, /* ctrl */
        0xFFFFFFFFUL, /* ctrl_hi */
        0xFF444444UL, /* ctrl_lo */
        0xFF6688BBUL, /* accent (classic Workbench 3.x blue) */
        0xFF99BBE8UL, /* accent_hi */
        0xFFA0A0A0UL, /* row_alt */
        0xFFB0B0B0UL, /* row_even */
        0xFF38A054UL, /* green */
        0xFFCCCCCCUL, /* ruler_bg */
        0xFF0078C8UL, /* guide_rgb */
        1, 2, 3, 0
    },
    /* AIM_THEME_MIDNIGHT (Deep obsidian + crisp teal accent) */
    {
        0xFF1E242EUL, /* bg */
        0xFF141820UL, /* well */
        0xFF2C3644UL, /* ctrl */
        0xFF586A80UL, /* ctrl_hi */
        0xFF0E1218UL, /* ctrl_lo */
        0xFF2A98A8UL, /* accent (teal) */
        0xFF62CCD8UL, /* accent_hi */
        0xFF1A202AUL, /* row_alt */
        0xFF222A36UL, /* row_even */
        0xFF44C888UL, /* green */
        0xFF161C24UL, /* ruler_bg */
        0xFF40F0D8UL, /* guide_rgb */
        2, 2, 1, 0
    }
};

AimUiTheme g_ui_theme = {
    0xFF343844UL, 0xFF242731UL, 0xFF444958UL, 0xFF7E869AUL, 0xFF1D2029UL,
    0xFF4A76CAUL, 0xFF7CA4F0UL, 0xFF2C303CUL, 0xFF323644UL, 0xFF56C278UL,
    0xFF282C38UL, 0xFF28D8F0UL, 2, 2, 1, 0
};

void amiga_theme_apply(AmigaApp *app, AimThemeId theme) {
    if ((int)theme < 0 || theme >= AIM_THEME_COUNT) theme = AIM_THEME_DARK_STUDIO;
    g_ui_theme = g_themes[theme];
    if (!app) return;
    app->prefs.ui_theme = theme;
    app->wheel_cached_val = -1; /* Re-render color wheel surround with new theme bg */

    if (app->win_tools)   amiga_panels_draw_tools(app);
    if (app->win_layers)  amiga_panels_draw_layers(app);
    if (app->win_color)   amiga_colorwheel_redraw(app);
    if (app->win_nav)     amiga_navigator_redraw(app);
    if (app->win_history) amiga_history_redraw(app);
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used && app->docs[i].win) {
            amiga_canvas_redraw_slot(app, i);
        }
    }
}

static void studio_draw_btn(struct RastPort *rp, int32_t x, int32_t y, int32_t w, int32_t h,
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
        if (tx < x + 3) tx = x + 3;
        SetAPen(rp, active ? AIM_UI_ACCENT_TXT : AIM_UI_TEXT_PEN);
        SetDrMd(rp, JAM1);
        Move(rp, (WORD)tx, (WORD)(y + (h / 2) + 3));
        Text(rp, (STRPTR)label, (ULONG)len);
    }
}

/* ==================== Bird's-Eye Navigator Window ==================== */

#define NAV_BOX_W 160
#define NAV_BOX_H 112

/* Double-buffered offscreen Navigator canvas (zero flash during viewport drag!) */
static AimPixel g_nav_base[NAV_BOX_W * NAV_BOX_H];
static AimPixel g_nav_frame[NAV_BOX_W * NAV_BOX_H];
static BOOL     g_nav_base_valid = FALSE;

static void nav_calc_thumb_rect(const AimDocument *doc, int32_t bx, int32_t by,
                                int32_t *tx, int32_t *ty, int32_t *tw, int32_t *th) {
    if (!doc || doc->width <= 0 || doc->height <= 0) {
        *tx = bx; *ty = by; *tw = NAV_BOX_W; *th = NAV_BOX_H;
        return;
    }
    int32_t w = NAV_BOX_W;
    int32_t h = (doc->height * NAV_BOX_W) / doc->width;
    if (h > NAV_BOX_H) {
        h = NAV_BOX_H;
        w = (doc->width * NAV_BOX_H) / doc->height;
    }
    if (w < 8) w = 8;
    if (h < 8) h = 8;
    *tw = w; *th = h;
    *tx = bx + (NAV_BOX_W - w) / 2;
    *ty = by + (NAV_BOX_H - h) / 2;
}

static void nav_rebuild_base(AmigaApp *app) {
    AimPixel well = aim_rgba((uint8_t)((AIM_UI_WELL >> 16) & 0xFF),
                             (uint8_t)((AIM_UI_WELL >> 8)  & 0xFF),
                             (uint8_t)(AIM_UI_WELL & 0xFF), 255);
    for (int32_t i = 0; i < NAV_BOX_W * NAV_BOX_H; i++) g_nav_base[i] = well;

    AimDocument *doc = app ? app->editor.doc : NULL;
    if (doc && doc->display && doc->width > 0 && doc->height > 0) {
        /* If off-screen tiles were lazily deferred, resolve them now for the full bird's-eye map */
        if (!aim_rect_empty(doc->dirty)) {
            aim_doc_composite(doc);
        }
        int32_t lx, ly, tw, th;
        nav_calc_thumb_rect(doc, 0, 0, &lx, &ly, &tw, &th);
        for (int32_t y = 0; y < th; y++) {
            int32_t sy = (y * doc->height) / th;
            const AimPixel *srow = doc->display + (size_t)sy * (size_t)doc->width;
            AimPixel *drow = g_nav_base + (size_t)(ly + y) * NAV_BOX_W + (size_t)lx;
            for (int32_t x = 0; x < tw; x++) {
                int32_t sx = (x * doc->width) / tw;
                drow[x] = srow[sx];
            }
        }
    }
    g_nav_base_valid = TRUE;
}

void amiga_navigator_redraw_viewport(AmigaApp *app) {
    if (!app || !app->win_nav) return;
    if (!g_nav_base_valid) nav_rebuild_base(app);

    struct Window *win = app->win_nav;
    struct RastPort *rp = win->RPort;
    int32_t bl = win->BorderLeft, bt = win->BorderTop;
    int32_t iw = win->Width - bl - win->BorderRight;
    if (iw <= 0) return;

    int32_t bx = bl + (iw - NAV_BOX_W) / 2;
    int32_t by = bt + 6;

    /* Copy cached thumbnail + draw 2px red viewport rect entirely offscreen -> 1 atomic blit! */
    memcpy(g_nav_frame, g_nav_base, sizeof(g_nav_frame));

    AimDocument *doc = app->editor.doc;
    if (doc && doc->width > 0 && doc->height > 0 && app->win_canvas) {
        int32_t lx, ly, tw, th;
        nav_calc_thumb_rect(doc, 0, 0, &lx, &ly, &tw, &th);

        int32_t vox, voy, vw, vh;
        amiga_canvas_viewport_rect(app, app->win_canvas, &vox, &voy, &vw, &vh);
        int32_t z = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;
        int32_t dx0 = ((-app->editor.pan_x) * 100) / z;
        int32_t dy0 = ((-app->editor.pan_y) * 100) / z;
        int32_t dx1 = ((vw - app->editor.pan_x) * 100) / z;
        int32_t dy1 = ((vh - app->editor.pan_y) * 100) / z;
        if (dx0 < 0) dx0 = 0;
        if (dy0 < 0) dy0 = 0;
        if (dx1 > doc->width) dx1 = doc->width;
        if (dy1 > doc->height) dy1 = doc->height;

        int32_t rx0 = lx + (dx0 * tw) / doc->width;
        int32_t ry0 = ly + (dy0 * th) / doc->height;
        int32_t rx1 = lx + (dx1 * tw) / doc->width;
        int32_t ry1 = ly + (dy1 * th) / doc->height;
        if (rx1 <= rx0 + 2) rx1 = rx0 + 2;
        if (ry1 <= ry0 + 2) ry1 = ry0 + 2;
        if (rx1 >= lx + tw) rx1 = lx + tw - 1;
        if (ry1 >= ly + th) ry1 = ly + th - 1;
        if (rx0 < 0) rx0 = 0;
        if (ry0 < 0) ry0 = 0;
        if (rx1 >= NAV_BOX_W) rx1 = NAV_BOX_W - 1;
        if (ry1 >= NAV_BOX_H) ry1 = NAV_BOX_H - 1;

        AimPixel red = aim_rgba(255, 56, 56, 255);
        for (int32_t x = rx0; x <= rx1; x++) {
            g_nav_frame[(size_t)ry0 * NAV_BOX_W + (size_t)x] = red;
            if (ry0 + 1 <= ry1) g_nav_frame[(size_t)(ry0 + 1) * NAV_BOX_W + (size_t)x] = red;
            g_nav_frame[(size_t)ry1 * NAV_BOX_W + (size_t)x] = red;
            if (ry1 - 1 >= ry0) g_nav_frame[(size_t)(ry1 - 1) * NAV_BOX_W + (size_t)x] = red;
        }
        for (int32_t y = ry0; y <= ry1; y++) {
            g_nav_frame[(size_t)y * NAV_BOX_W + (size_t)rx0] = red;
            if (rx0 + 1 <= rx1) g_nav_frame[(size_t)y * NAV_BOX_W + (size_t)(rx0 + 1)] = red;
            g_nav_frame[(size_t)y * NAV_BOX_W + (size_t)rx1] = red;
            if (rx1 - 1 >= rx0) g_nav_frame[(size_t)y * NAV_BOX_W + (size_t)(rx1 - 1)] = red;
        }
    }

    WritePixelArray((APTR)g_nav_frame, 0, 0, (UWORD)(NAV_BOX_W * sizeof(AimPixel)),
                    rp, (UWORD)bx, (UWORD)by, NAV_BOX_W, NAV_BOX_H, RECTFMT_RGBA);
}

BOOL amiga_navigator_open(AmigaApp *app) {
    if (!app || !app->screen) return FALSE;
    if (app->win_nav) {
        WindowToFront(app->win_nav);
        amiga_navigator_redraw(app);
        return TRUE;
    }

    int32_t ww = 184;
    int32_t wh = app->screen->WBorTop + app->screen->Font->ta_YSize + 152;
    int32_t left = app->win_layers ? app->win_layers->LeftEdge : (app->screen->Width - ww - 8);
    int32_t top  = app->win_layers ? (app->win_layers->TopEdge + app->win_layers->Height + 4) : 40;
    if (top + wh > app->screen->Height) top = app->screen->Height - wh - 4;
    if (top < app->screen->BarHeight) top = app->screen->BarHeight + 2;
    if (left + ww > app->screen->Width) left = app->screen->Width - ww - 4;
    if (left < 4) left = 4;

    app->win_nav = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         left,
        WA_Top,          top,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Navigator",
        WA_Flags,        WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_CLOSEGADGET |
                         WFLG_SMART_REFRESH | WFLG_REPORTMOUSE | WFLG_NEWLOOKMENUS,
        WA_IDCMP,        0L,
        TAG_DONE);
    if (!app->win_nav) return FALSE;

    app->win_nav->UserPort = app->shared_port;
    ModifyIDCMP(app->win_nav,
        IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
        IDCMP_MOUSEMOVE | IDCMP_MENUPICK | IDCMP_RAWKEY);
    if (app->menu_strip) SetMenuStrip(app->win_nav, app->menu_strip);
    g_nav_base_valid = FALSE;
    amiga_navigator_redraw(app);
    return TRUE;
}

void amiga_navigator_close(AmigaApp *app) {
    if (!app || !app->win_nav) return;
    ClearMenuStrip(app->win_nav);
    amiga_safe_close_window(app->win_nav);
    app->win_nav = NULL;
    app->nav_dragging = FALSE;
    g_nav_base_valid = FALSE;
}

void amiga_navigator_toggle(AmigaApp *app) {
    if (!app) return;
    if (app->win_nav) amiga_navigator_close(app);
    else amiga_navigator_open(app);
}

void amiga_navigator_redraw(AmigaApp *app) {
    if (!app || !app->win_nav) return;
    struct Window *win = app->win_nav;
    struct RastPort *rp = win->RPort;
    int32_t bl = win->BorderLeft, bt = win->BorderTop;
    int32_t iw = win->Width - bl - win->BorderRight;
    int32_t ih = win->Height - bt - win->BorderBottom;
    if (iw <= 0 || ih <= 0) return;

    int32_t bx = bl + (iw - NAV_BOX_W) / 2;
    int32_t by = bt + 6;

    /* Fill only chrome strips AROUND the thumbnail box (zero flash over the image!) */
    if (by > bt) {
        FillPixelArray(rp, (UWORD)bl, (UWORD)bt, (UWORD)iw, (UWORD)(by - bt), AIM_UI_BG);
    }
    if (bx > bl) {
        FillPixelArray(rp, (UWORD)bl, (UWORD)by, (UWORD)(bx - bl), NAV_BOX_H, AIM_UI_BG);
    }
    int32_t right_x = bx + NAV_BOX_W;
    if (right_x < bl + iw) {
        FillPixelArray(rp, (UWORD)right_x, (UWORD)by, (UWORD)(bl + iw - right_x), NAV_BOX_H, AIM_UI_BG);
    }
    int32_t bot_y = by + NAV_BOX_H;
    if (bot_y < bt + ih) {
        FillPixelArray(rp, (UWORD)bl, (UWORD)bot_y, (UWORD)iw, (UWORD)(bt + ih - bot_y), AIM_UI_BG);
    }

    /* 1px recessed border frame around thumbnail */
    FillPixelArray(rp, (UWORD)(bx - 1), (UWORD)(by - 1), NAV_BOX_W + 2, 1, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)(bx - 1), (UWORD)bot_y,    NAV_BOX_W + 2, 1, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)(bx - 1), (UWORD)by,       1, NAV_BOX_H, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)right_x,  (UWORD)by,       1, NAV_BOX_H, AIM_UI_CTRL_HI);

    nav_rebuild_base(app);
    amiga_navigator_redraw_viewport(app);

    /* Bottom zoom toolbar: [-] [Fit] [100%] [+] */
    int32_t btn_y = by + NAV_BOX_H + 8;
    studio_draw_btn(rp, bx,       btn_y, 26, 18, "-", FALSE);
    studio_draw_btn(rp, bx + 30,  btn_y, 44, 18, "Fit", FALSE);
    char zbuf[16];
    snprintf(zbuf, sizeof(zbuf), "%ld%%", (long)app->editor.zoom_pct);
    studio_draw_btn(rp, bx + 78,  btn_y, 52, 18, zbuf, FALSE);
    studio_draw_btn(rp, bx + 134, btn_y, 26, 18, "+", FALSE);
}

static void nav_pan_to_mouse(AmigaApp *app, WORD mx, WORD my) {
    if (!app || !app->win_nav || !app->win_canvas || !app->editor.doc) return;
    struct Window *win = app->win_nav;
    AimDocument *doc = app->editor.doc;
    int32_t bl = win->BorderLeft, bt = win->BorderTop;
    int32_t iw = win->Width - bl - win->BorderRight;
    int32_t bx = bl + (iw - NAV_BOX_W) / 2;
    int32_t by = bt + 6;
    int32_t tx, ty, tw, th;
    nav_calc_thumb_rect(doc, bx, by, &tx, &ty, &tw, &th);
    if (tw <= 0 || th <= 0) return;

    int32_t cx_doc = (((int32_t)mx - tx) * doc->width) / tw;
    int32_t cy_doc = (((int32_t)my - ty) * doc->height) / th;
    if (cx_doc < 0) cx_doc = 0;
    if (cx_doc > doc->width) cx_doc = doc->width;
    if (cy_doc < 0) cy_doc = 0;
    if (cy_doc > doc->height) cy_doc = doc->height;

    int32_t vox, voy, vw, vh;
    amiga_canvas_viewport_rect(app, app->win_canvas, &vox, &voy, &vw, &vh);
    int32_t z = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;
    int32_t nx = (vw / 2) - (cx_doc * z) / 100;
    int32_t ny = (vh / 2) - (cy_doc * z) / 100;
    amiga_canvas_set_pan(app, nx, ny);
    amiga_canvas_sync_scrollbars(app);
}

void amiga_navigator_handle_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my) {
    if (!app || !app->win_nav) return;
    struct Window *win = app->win_nav;
    int32_t bl = win->BorderLeft, bt = win->BorderTop;
    int32_t iw = win->Width - bl - win->BorderRight;
    int32_t bx = bl + (iw - NAV_BOX_W) / 2;
    int32_t by = bt + 6;
    int32_t btn_y = by + NAV_BOX_H + 8;

    if (cl == IDCMP_MOUSEBUTTONS && code == SELECTUP) {
        app->nav_dragging = FALSE;
        return;
    }
    if (cl == IDCMP_MOUSEMOVE && app->nav_dragging) {
        nav_pan_to_mouse(app, mx, my);
        return;
    }
    if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
        if (mx >= bx && mx < bx + NAV_BOX_W && my >= by && my < by + NAV_BOX_H) {
            app->nav_dragging = TRUE;
            nav_pan_to_mouse(app, mx, my);
        } else if (my >= btn_y && my < btn_y + 18) {
            if (mx >= bx && mx < bx + 26) {
                aim_editor_zoom_out(&app->editor);
            } else if (mx >= bx + 30 && mx < bx + 74) {
                amiga_canvas_zoom_fit(app);
                return;
            } else if (mx >= bx + 78 && mx < bx + 130) {
                aim_editor_zoom_reset(&app->editor);
            } else if (mx >= bx + 134 && mx < bx + 160) {
                aim_editor_zoom_in(&app->editor);
            } else {
                return;
            }
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_update_title(app);
            amiga_canvas_redraw_all(app);
            amiga_navigator_redraw(app);
        }
    }
}

/* ==================== Visual Undo History Window ==================== */

#define HIST_ROW_H    17
#define HIST_VIS_ROWS 9

BOOL amiga_history_open(AmigaApp *app) {
    if (!app || !app->screen) return FALSE;
    if (app->win_history) {
        WindowToFront(app->win_history);
        amiga_history_redraw(app);
        return TRUE;
    }

    int32_t ww = 196;
    int32_t wh = app->screen->WBorTop + app->screen->Font->ta_YSize + HIST_VIS_ROWS * HIST_ROW_H + 44;
    int32_t left = app->win_canvas ? (app->win_canvas->LeftEdge + 16) : 220;
    int32_t top  = app->screen->BarHeight + 24;
    if (left + ww > app->screen->Width) left = app->screen->Width - ww - 4;
    if (top + wh > app->screen->Height) top = app->screen->Height - wh - 4;
    if (left < 4) left = 4;
    if (top < app->screen->BarHeight) top = app->screen->BarHeight + 2;

    app->win_history = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         left,
        WA_Top,          top,
        WA_Width,        ww,
        WA_Height,       wh,
        WA_Title,        (ULONG)"Undo History",
        WA_Flags,        WFLG_DRAGBAR | WFLG_DEPTHGADGET | WFLG_CLOSEGADGET |
                         WFLG_SMART_REFRESH | WFLG_NEWLOOKMENUS,
        WA_IDCMP,        0L,
        TAG_DONE);
    if (!app->win_history) return FALSE;

    app->win_history->UserPort = app->shared_port;
    ModifyIDCMP(app->win_history,
        IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MOUSEBUTTONS |
        IDCMP_MENUPICK | IDCMP_RAWKEY);
    if (app->menu_strip) SetMenuStrip(app->win_history, app->menu_strip);
    app->history_scroll = 0;
    amiga_history_redraw(app);
    return TRUE;
}

void amiga_history_close(AmigaApp *app) {
    if (!app || !app->win_history) return;
    ClearMenuStrip(app->win_history);
    amiga_safe_close_window(app->win_history);
    app->win_history = NULL;
}

void amiga_history_toggle(AmigaApp *app) {
    if (!app) return;
    if (app->win_history) amiga_history_close(app);
    else amiga_history_open(app);
}

void amiga_history_scroll(AmigaApp *app, int32_t delta) {
    if (!app || !app->win_history || !app->editor.doc) return;
    int32_t total = app->editor.doc->undo_count + 1;
    int32_t max_sc = total > HIST_VIS_ROWS ? (total - HIST_VIS_ROWS) : 0;
    app->history_scroll += delta;
    if (app->history_scroll < 0) app->history_scroll = 0;
    if (app->history_scroll > max_sc) app->history_scroll = max_sc;
    amiga_history_redraw(app);
}

void amiga_history_redraw(AmigaApp *app) {
    if (!app || !app->win_history) return;
    struct Window *win = app->win_history;
    struct RastPort *rp = win->RPort;
    int32_t bl = win->BorderLeft, bt = win->BorderTop;
    int32_t iw = win->Width - bl - win->BorderRight;
    int32_t ih = win->Height - bt - win->BorderBottom;
    if (iw <= 0 || ih <= 0) return;

    FillPixelArray(rp, (UWORD)bl, (UWORD)bt, (UWORD)iw, (UWORD)ih, AIM_UI_BG);

    AimDocument *doc = app->editor.doc;
    int32_t lx = bl + 6;
    int32_t ly = bt + 6;
    int32_t lw = iw - 12;
    int32_t lh = HIST_VIS_ROWS * HIST_ROW_H;

    FillPixelArray(rp, (UWORD)(lx - 1), (UWORD)(ly - 1), (UWORD)(lw + 2), (UWORD)(lh + 2), AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)lx, (UWORD)ly, (UWORD)lw, (UWORD)lh, AIM_UI_WELL);

    if (doc) {
        int32_t total = doc->undo_count + 1; /* 0=Initial + 1..undo_count */
        int32_t max_sc = total > HIST_VIS_ROWS ? (total - HIST_VIS_ROWS) : 0;
        if (app->history_scroll > max_sc) app->history_scroll = max_sc;
        if (app->history_scroll < 0) app->history_scroll = 0;

        for (int32_t row = 0; row < HIST_VIS_ROWS; row++) {
            int32_t step = app->history_scroll + row;
            if (step >= total) break;
            int32_t ry = ly + row * HIST_ROW_H;
            BOOL is_cur    = (step == doc->undo_pos);
            BOOL is_future = (step > doc->undo_pos);
            ULONG rbg = is_cur ? AIM_UI_ACCENT : ((row & 1) ? AIM_UI_ROW_ALT : AIM_UI_ROW_EVEN);
            FillPixelArray(rp, (UWORD)lx, (UWORD)ry, (UWORD)lw, HIST_ROW_H - 1, rbg);

            char line[48];
            const char *lbl = aim_doc_undo_step_label(doc, step);
            snprintf(line, sizeof(line), "%s%2ld. %.17s",
                     is_cur ? ">" : (is_future ? "." : " "),
                     (long)step, lbl);
            SetAPen(rp, is_cur ? AIM_UI_ACCENT_TXT : (is_future ? AIM_UI_MUTED_PEN : AIM_UI_TEXT_PEN));
            SetDrMd(rp, JAM1);
            int32_t max_ch = (lw - 8) / 8;
            size_t len = strlen(line);
            if (max_ch > 0 && (int32_t)len > max_ch) len = (size_t)max_ch;
            Move(rp, (WORD)(lx + 4), (WORD)(ry + 12));
            Text(rp, (STRPTR)line, (ULONG)len);
        }
    }

    int32_t by = ly + lh + 6;
    int32_t bw = (lw - 6) / 2;
    studio_draw_btn(rp, lx,          by, bw, 20, "Undo", FALSE);
    studio_draw_btn(rp, lx + bw + 6, by, bw, 20, "Redo", FALSE);
}

void amiga_history_handle_mouse(AmigaApp *app, ULONG cl, UWORD code, WORD mx, WORD my) {
    if (!app || !app->win_history || !app->editor.doc) return;
    if (cl != IDCMP_MOUSEBUTTONS || code != SELECTDOWN) return;

    struct Window *win = app->win_history;
    AimDocument *doc = app->editor.doc;
    int32_t bl = win->BorderLeft, bt = win->BorderTop;
    int32_t iw = win->Width - bl - win->BorderRight;
    int32_t lx = bl + 6;
    int32_t ly = bt + 6;
    int32_t lw = iw - 12;
    int32_t lh = HIST_VIS_ROWS * HIST_ROW_H;
    int32_t by = ly + lh + 6;
    int32_t bw = (lw - 6) / 2;

    if (mx >= lx && mx < lx + lw && my >= ly && my < ly + lh) {
        int32_t row = (my - ly) / HIST_ROW_H;
        int32_t target = app->history_scroll + row;
        if (target >= 0 && target <= doc->undo_count && target != doc->undo_pos) {
            if (aim_doc_undo_jump(doc, target)) {
                amiga_panels_sync_layers(app);
                amiga_canvas_sync_scrollbars(app);
                amiga_canvas_update_title(app);
                amiga_canvas_redraw_all(app);
                amiga_history_redraw(app);
            }
        }
    } else if (my >= by && my < by + 20) {
        if (mx >= lx && mx < lx + bw) {
            if (aim_doc_undo(doc)) {
                amiga_panels_sync_layers(app);
                amiga_canvas_redraw_all(app);
                amiga_history_redraw(app);
            }
        } else if (mx >= lx + bw + 6 && mx < lx + lw) {
            if (aim_doc_redo(doc)) {
                amiga_panels_sync_layers(app);
                amiga_canvas_redraw_all(app);
                amiga_history_redraw(app);
            }
        }
    }
}
