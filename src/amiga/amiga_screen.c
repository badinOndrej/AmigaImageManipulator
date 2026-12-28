#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase *GfxBase;
extern struct Library *GadToolsBase;
extern struct Library *CyberGfxBase;

static void strip_intui_messages(struct MsgPort *mp, struct Window *win) {
    struct IntuiMessage *msg;
    struct Node *succ;
    msg = (struct IntuiMessage *)mp->mp_MsgList.lh_Head;
    while ((succ = msg->ExecMessage.mn_Node.ln_Succ) != NULL) {
        if (msg->IDCMPWindow == win) {
            Remove((struct Node *)msg);
            ReplyMsg((struct Message *)msg);
        }
        msg = (struct IntuiMessage *)succ;
    }
}

void amiga_safe_close_window(struct Window *win) {
    if (!win) return;
    Forbid();
    if (win->UserPort) {
        strip_intui_messages(win->UserPort, win);
        win->UserPort = NULL;
    }
    ModifyIDCMP(win, 0L);
    Permit();
    CloseWindow(win);
}

BOOL amiga_open_screen(AmigaApp *app, BOOL force_custom_screen) {
    app->screen = NULL;
    app->own_screen = FALSE;

    /* Try using Workbench if it is already an RTG >= 16-bit screen */
    if (!force_custom_screen) {
        struct Screen *wb = LockPubScreen((STRPTR)"Workbench");
        if (wb) {
            ULONG mode_id = GetVPModeID(&wb->ViewPort);
            if (IsCyberModeID(mode_id)) {
                ULONG depth = GetCyberIDAttr(CYBRIDATTR_DEPTH, mode_id);
                if (depth >= 15 && wb->Width >= 800 && wb->Height >= 600) {
                    app->screen = wb;
                    app->own_screen = FALSE;
                }
            }
            if (!app->screen) {
                UnlockPubScreen(NULL, wb);
            }
        }
    }

    /* Otherwise open a dedicated 24-bit/32-bit CyberGraphX RTG public screen */
    if (!app->screen) {
        ULONG mode_id = BestCModeIDTags(
            CYBRBIDTG_Depth,         24,
            CYBRBIDTG_NominalWidth,  1024,
            CYBRBIDTG_NominalHeight, 768,
            TAG_DONE);
        if (mode_id == (ULONG)INVALID_ID) {
            mode_id = BestCModeIDTags(
                CYBRBIDTG_Depth,         24,
                CYBRBIDTG_NominalWidth,  800,
                CYBRBIDTG_NominalHeight, 600,
                TAG_DONE);
        }
        if (mode_id == (ULONG)INVALID_ID) {
            mode_id = BestCModeIDTags(
                CYBRBIDTG_Depth,         16,
                CYBRBIDTG_NominalWidth,  800,
                CYBRBIDTG_NominalHeight, 600,
                TAG_DONE);
        }

        if (mode_id != (ULONG)INVALID_ID) {
            static UWORD pens[] = { (UWORD)~0 };
            app->screen = OpenScreenTags(NULL,
                SA_DisplayID,  mode_id,
                SA_Title,      (ULONG)"AIM - Amiga Image Manipulator (RTG)",
                SA_PubName,    (ULONG)"AIM_RTG",
                SA_LikeWorkbench, TRUE,
                SA_Pens,       (ULONG)pens,
                SA_ShowTitle,  TRUE,
                TAG_DONE);
            if (app->screen) {
                app->own_screen = TRUE;
                PubScreenStatus(app->screen, 0);
            }
        }
    }

    /* Last resort: lock Workbench even if smaller/lower depth */
    if (!app->screen) {
        app->screen = LockPubScreen(NULL);
        app->own_screen = FALSE;
    }

    if (!app->screen) return FALSE;

    app->visual_info = GetVisualInfoA(app->screen, NULL);
    if (!app->visual_info) {
        amiga_close_screen(app);
        return FALSE;
    }

    if (app->screen->Font) {
        app->font_attr = *app->screen->Font;
    } else {
        app->font_attr.ta_Name  = (STRPTR)"topaz.font";
        app->font_attr.ta_YSize = 8;
        app->font_attr.ta_Style = FS_NORMAL;
        app->font_attr.ta_Flags = FPF_ROMFONT;
    }

    return TRUE;
}

void amiga_close_screen(AmigaApp *app) {
    if (app->visual_info) {
        FreeVisualInfo(app->visual_info);
        app->visual_info = NULL;
    }
    if (app->screen) {
        if (app->own_screen) {
            CloseScreen(app->screen);
        } else {
            UnlockPubScreen(NULL, app->screen);
        }
        app->screen = NULL;
        app->own_screen = FALSE;
    }
}
