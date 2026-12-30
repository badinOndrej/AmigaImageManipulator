/*
 * amiga_dropdown.c — Custom Intuition/CyberGraphX popup dropdown control.
 *
 * Replaces plain GadTools CYCLE_KIND buttons with a crisp Photoshop-style
 * dropdown box + borderless Intuition popup list supporting live mouse hover,
 * keyboard navigation, and click-to-select.
 */

#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <string.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase       *GfxBase;
extern struct Library       *CyberGfxBase;

void amiga_dropdown_draw(struct Window *win, int32_t x, int32_t y, int32_t w, int32_t h,
                         const char *label) {
    if (!win || w < 24 || h < 14) return;
    struct RastPort *rp = win->RPort;

    /* 3D beveled RTG dropdown face */
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h, AIM_UI_CTRL);
    /* Top/Left highlight */
    FillPixelArray(rp, (UWORD)x, (UWORD)y, (UWORD)w, 1, AIM_UI_CTRL_HI);
    FillPixelArray(rp, (UWORD)x, (UWORD)y, 1, (UWORD)h, AIM_UI_CTRL_HI);
    /* Bottom/Right shadow */
    FillPixelArray(rp, (UWORD)x, (UWORD)(y + h - 1), (UWORD)w, 1, AIM_UI_CTRL_LO);
    FillPixelArray(rp, (UWORD)(x + w - 1), (UWORD)y, 1, (UWORD)h, AIM_UI_CTRL_LO);

    /* Right chevron separator + downward triangle */
    int32_t sep_x = x + w - 18;
    FillPixelArray(rp, (UWORD)sep_x, (UWORD)(y + 2), 1, (UWORD)(h - 4), AIM_UI_CTRL_LO);
    int32_t ax = sep_x + 6;
    int32_t ay = y + (h / 2) - 2;
    ULONG chev = (AIM_UI_TEXT_PEN == 1) ? 0xFF181A20UL : 0xFFE6EAF4UL;
    FillPixelArray(rp, (UWORD)ax,       (UWORD)ay,       7, 1, chev);
    FillPixelArray(rp, (UWORD)(ax + 1), (UWORD)(ay + 1), 5, 1, chev);
    FillPixelArray(rp, (UWORD)(ax + 2), (UWORD)(ay + 2), 3, 1, chev);
    FillPixelArray(rp, (UWORD)(ax + 3), (UWORD)(ay + 3), 1, 1, chev);

    /* Active selection label */
    if (label && label[0]) {
        SetAPen(rp, AIM_UI_TEXT_PEN);
        SetDrMd(rp, JAM1);
        int32_t max_chars = (w - 26) / 8;
        if (max_chars < 1) max_chars = 1;
        size_t len = strlen(label);
        if ((int32_t)len > max_chars) len = (size_t)max_chars;
        int32_t baseline = y + (h / 2) + 3;
        Move(rp, (WORD)(x + 6), (WORD)baseline);
        Text(rp, (STRPTR)label, (ULONG)len);
    }
}

static void draw_popup_items(struct Window *pop, const char **items, int32_t count,
                             int32_t row_h, int32_t hovered, int32_t current) {
    struct RastPort *rp = pop->RPort;
    int32_t w = pop->Width;
    int32_t h = pop->Height;

    /* Outer border */
    FillPixelArray(rp, 0, 0, (UWORD)w, (UWORD)h, AIM_UI_CTRL_LO);

    for (int32_t i = 0; i < count; i++) {
        int32_t ry = 1 + i * row_h;
        ULONG bg = (i == hovered) ? AIM_UI_ACCENT
                   : ((i == current) ? AIM_UI_CTRL : AIM_UI_ROW_ALT);
        FillPixelArray(rp, 1, (UWORD)ry, (UWORD)(w - 2), (UWORD)row_h, bg);

        SetAPen(rp, (i == hovered) ? AIM_UI_ACCENT_TXT : AIM_UI_TEXT_PEN);
        SetDrMd(rp, JAM1);
        const char *txt = items[i] ? items[i] : "";
        int32_t max_chars = (w - 14) / 8;
        size_t len = strlen(txt);
        if ((int32_t)len > max_chars && max_chars > 0) len = (size_t)max_chars;
        Move(rp, 6, (WORD)(ry + row_h - 4));
        Text(rp, (STRPTR)txt, (ULONG)len);
    }
}

int32_t amiga_dropdown_popup(AmigaApp *app, struct Window *parent,
                             int32_t local_x, int32_t local_y, int32_t w,
                             const char **items, int32_t count, int32_t current) {
    if (!app || !parent || !items || count <= 0) return -1;

    int32_t row_h = 16;
    int32_t pop_h = count * row_h + 2;
    int32_t sx = parent->LeftEdge + local_x;
    int32_t sy = parent->TopEdge + local_y;

    /* Keep popup fully onscreen */
    if (sx + w > app->screen->Width)  sx = app->screen->Width - w;
    if (sy + pop_h > app->screen->Height) sy = parent->TopEdge + local_y - pop_h - 20;
    if (sx < 0) sx = 0;
    if (sy < app->screen->BarHeight) sy = app->screen->BarHeight;

    struct Window *pop = OpenWindowTags(NULL,
        AIM_SCREEN_TAG(app), (ULONG)app->screen,
        WA_Left,         sx,
        WA_Top,          sy,
        WA_Width,        w,
        WA_Height,       pop_h,
        WA_Borderless,   TRUE,
        WA_Activate,     TRUE,
        WA_RMBTrap,      TRUE,
        WA_ReportMouse,  TRUE,
        WA_SmartRefresh, TRUE,
        WA_IDCMP,        IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_INACTIVEWINDOW | IDCMP_RAWKEY,
        TAG_DONE);

    if (!pop) return -1;

    int32_t hovered = current;
    int32_t result = -1;
    draw_popup_items(pop, items, count, row_h, hovered, current);

    BOOL done = FALSE;
    while (!done) {
        WaitPort(pop->UserPort);
        struct IntuiMessage *imsg;
        while ((imsg = (struct IntuiMessage *)GetMsg(pop->UserPort)) != NULL) {
            ULONG cl   = imsg->Class;
            UWORD code = imsg->Code;
            WORD  mx   = imsg->MouseX;
            WORD  my   = imsg->MouseY;
            ReplyMsg((struct Message *)imsg);

            if (cl == IDCMP_INACTIVEWINDOW) {
                done = TRUE;
            } else if (cl == IDCMP_MOUSEMOVE) {
                int32_t idx = -1;
                if (mx >= 0 && mx < pop->Width && my >= 1 && my < pop->Height - 1) {
                    idx = (my - 1) / row_h;
                    if (idx < 0 || idx >= count) idx = -1;
                }
                if (idx != hovered) {
                    hovered = idx;
                    draw_popup_items(pop, items, count, row_h, hovered, current);
                }
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (code == SELECTDOWN || code == SELECTUP) {
                    if (mx >= 0 && mx < pop->Width && my >= 1 && my < pop->Height - 1) {
                        int32_t idx = (my - 1) / row_h;
                        if (idx >= 0 && idx < count) result = idx;
                    }
                    done = TRUE;
                } else if (code == MENUDOWN) {
                    done = TRUE;
                }
            } else if (cl == IDCMP_RAWKEY) {
                if (code == 0x45) { /* ESC */
                    done = TRUE;
                } else if (code == 0x4C) { /* Up */
                    hovered = (hovered > 0) ? (hovered - 1) : (count - 1);
                    draw_popup_items(pop, items, count, row_h, hovered, current);
                } else if (code == 0x4D) { /* Down */
                    hovered = (hovered + 1) % count;
                    draw_popup_items(pop, items, count, row_h, hovered, current);
                } else if (code == 0x44) { /* Return */
                    if (hovered >= 0 && hovered < count) result = hovered;
                    done = TRUE;
                }
            }
        }
    }

    CloseWindow(pop);
    return result;
}
