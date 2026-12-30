#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/cybergraphics.h>
#include <cybergraphx/cybergraphics.h>
#include <stdio.h>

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

    /* Detect screen's exact RTG pixel format for zero-conversion blitting (Module 8.1) */
    app->rtg_is_cgx     = FALSE;
    app->rtg_linear     = FALSE;
    app->rtg_pixfmt     = PIXFMT_LUT8;
    app->rtg_bppix      = 0;
    app->rtg_depth      = 0;
    app->rtg_native_fmt = AIM_PIXFMT_NONE;
    app->rtg_blit_mode  = RTG_BLIT_FALLBACK;
    app->rtg_strip_bm   = NULL;
    app->rtg_strip_w    = 0;
    app->rtg_strip_h    = 0;
    app->rtg_strip_failed = FALSE;

    if (CyberGfxBase && app->screen->RastPort.BitMap &&
        GetCyberMapAttr(app->screen->RastPort.BitMap, CYBRMATTR_ISCYBERGFX)) {
        struct BitMap *sbm = app->screen->RastPort.BitMap;
        app->rtg_is_cgx = TRUE;
        app->rtg_pixfmt = GetCyberMapAttr(sbm, CYBRMATTR_PIXFMT);
        app->rtg_bppix  = GetCyberMapAttr(sbm, CYBRMATTR_BPPIX);
        app->rtg_depth  = GetCyberMapAttr(sbm, CYBRMATTR_DEPTH);
        app->rtg_linear = (GetCyberMapAttr(sbm, CYBRMATTR_ISLINEARMEM) != 0);

        switch (app->rtg_pixfmt) {
            case PIXFMT_RGBA32:
                app->rtg_native_fmt = AIM_PIXFMT_RGBA32;
                app->rtg_blit_mode  = RTG_BLIT_WPA_NATIVE;
                break;
            case PIXFMT_ARGB32:
                app->rtg_native_fmt = AIM_PIXFMT_ARGB32;
                app->rtg_blit_mode  = RTG_BLIT_WPA_NATIVE;
                break;
            case PIXFMT_RGB24:
                app->rtg_native_fmt = AIM_PIXFMT_RGB24;
                app->rtg_blit_mode  = RTG_BLIT_WPA_NATIVE;
                break;
            case PIXFMT_BGRA32:
                app->rtg_native_fmt = AIM_PIXFMT_BGRA32;
                app->rtg_blit_mode  = app->rtg_linear ? RTG_BLIT_LOCKBM_NATIVE : RTG_BLIT_FALLBACK;
                break;
            case PIXFMT_BGR24:
                app->rtg_native_fmt = AIM_PIXFMT_BGR24;
                app->rtg_blit_mode  = app->rtg_linear ? RTG_BLIT_LOCKBM_NATIVE : RTG_BLIT_FALLBACK;
                break;
            case PIXFMT_RGB16:
                app->rtg_native_fmt = AIM_PIXFMT_RGB16;
                app->rtg_blit_mode  = app->rtg_linear ? RTG_BLIT_LOCKBM_NATIVE : RTG_BLIT_FALLBACK;
                break;
            case PIXFMT_RGB16PC:
                app->rtg_native_fmt = AIM_PIXFMT_RGB16PC;
                app->rtg_blit_mode  = app->rtg_linear ? RTG_BLIT_LOCKBM_NATIVE : RTG_BLIT_FALLBACK;
                break;
            case PIXFMT_BGR16:
                app->rtg_native_fmt = AIM_PIXFMT_BGR16;
                app->rtg_blit_mode  = app->rtg_linear ? RTG_BLIT_LOCKBM_NATIVE : RTG_BLIT_FALLBACK;
                break;
            case PIXFMT_BGR16PC:
                app->rtg_native_fmt = AIM_PIXFMT_BGR16PC;
                app->rtg_blit_mode  = app->rtg_linear ? RTG_BLIT_LOCKBM_NATIVE : RTG_BLIT_FALLBACK;
                break;
            case PIXFMT_RGB15:
                app->rtg_native_fmt = AIM_PIXFMT_RGB15;
                app->rtg_blit_mode  = app->rtg_linear ? RTG_BLIT_LOCKBM_NATIVE : RTG_BLIT_FALLBACK;
                break;
            case PIXFMT_RGB15PC:
                app->rtg_native_fmt = AIM_PIXFMT_RGB15PC;
                app->rtg_blit_mode  = app->rtg_linear ? RTG_BLIT_LOCKBM_NATIVE : RTG_BLIT_FALLBACK;
                break;
            case PIXFMT_BGR15:
                app->rtg_native_fmt = AIM_PIXFMT_BGR15;
                app->rtg_blit_mode  = app->rtg_linear ? RTG_BLIT_LOCKBM_NATIVE : RTG_BLIT_FALLBACK;
                break;
            case PIXFMT_BGR15PC:
                app->rtg_native_fmt = AIM_PIXFMT_BGR15PC;
                app->rtg_blit_mode  = app->rtg_linear ? RTG_BLIT_LOCKBM_NATIVE : RTG_BLIT_FALLBACK;
                break;
            default:
                app->rtg_native_fmt = AIM_PIXFMT_NONE;
                app->rtg_blit_mode  = RTG_BLIT_FALLBACK;
                break;
        }
    }

    return TRUE;
}

const char *amiga_rtg_blit_mode_name(const AmigaApp *app) {
    if (!app || !app->rtg_is_cgx) return "Standard RGBA";
    if (!app->prefs.native_rtg_blit) return "RGBA Fallback (User Off)";
    if (app->rtg_blit_mode == RTG_BLIT_WPA_NATIVE) return "Native Zero-Conv WPA";
    if (app->rtg_blit_mode == RTG_BLIT_LOCKBM_NATIVE) {
        return app->rtg_strip_failed ? "RGBA Fallback (No VRAM)" : "Native VRAM Strip Blit";
    }
    return "Standard RGBA";
}

static void set_win_busy_ptr(struct Window *win, BOOL busy) {
    if (!win) return;
    if (busy) {
        SetWindowPointer(win, WA_BusyPointer, TRUE, WA_PointerDelay, FALSE, TAG_DONE);
    } else {
        SetWindowPointer(win, TAG_DONE);
    }
}

static void apply_busy_pointer_all(AmigaApp *app, struct Window *extra_win, BOOL busy) {
    if (!app) return;
    for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
        if (app->docs[i].used && app->docs[i].win) {
            set_win_busy_ptr(app->docs[i].win, busy);
        }
    }
    set_win_busy_ptr(app->win_tools,   busy);
    set_win_busy_ptr(app->win_layers,  busy);
    set_win_busy_ptr(app->win_color,   busy);
    set_win_busy_ptr(app->win_nav,     busy);
    set_win_busy_ptr(app->win_history, busy);
    if (extra_win) set_win_busy_ptr(extra_win, busy);
}

void amiga_busy_begin(AmigaApp *app, struct Window *extra_win, const char *msg) {
    if (!app) return;
    app->busy_depth++;
    snprintf(app->busy_msg, sizeof(app->busy_msg), "%s",
             (msg && msg[0]) ? msg : "Working...");
    if (app->busy_depth == 1) {
        apply_busy_pointer_all(app, extra_win, TRUE);
    } else if (extra_win) {
        set_win_busy_ptr(extra_win, TRUE);
    }
    if (app->win_canvas) {
        snprintf(app->busy_title, sizeof(app->busy_title), "AIM: [Working] %s", app->busy_msg);
        SetWindowTitles(app->win_canvas, (STRPTR)app->busy_title, (STRPTR)~0);
        amiga_canvas_draw_status_bar(app);
    }
}

void amiga_busy_set_msg(AmigaApp *app, const char *msg) {
    if (!app || app->busy_depth <= 0) return;
    snprintf(app->busy_msg, sizeof(app->busy_msg), "%s",
             (msg && msg[0]) ? msg : "Working...");
    if (app->win_canvas) {
        snprintf(app->busy_title, sizeof(app->busy_title), "AIM: [Working] %s", app->busy_msg);
        SetWindowTitles(app->win_canvas, (STRPTR)app->busy_title, (STRPTR)~0);
        amiga_canvas_draw_status_bar(app);
    }
}

void amiga_busy_end(AmigaApp *app, struct Window *extra_win) {
    if (!app || app->busy_depth <= 0) return;
    app->busy_depth--;
    if (app->busy_depth == 0) {
        app->busy_msg[0] = '\0';
        apply_busy_pointer_all(app, extra_win, FALSE);
        amiga_canvas_update_title(app);
        amiga_canvas_draw_status_bar(app);
    } else if (extra_win) {
        set_win_busy_ptr(extra_win, FALSE);
    }
}

void amiga_close_screen(AmigaApp *app) {
    if (app->rtg_strip_bm) {
        WaitBlit();
        FreeBitMap(app->rtg_strip_bm);
        app->rtg_strip_bm = NULL;
        app->rtg_strip_w  = 0;
        app->rtg_strip_h  = 0;
    }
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
