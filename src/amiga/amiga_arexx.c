/*
 * amiga_arexx.c — Classic AmigaOS ARexx Scripting Port (AIM.1) for AIM.
 *
 * Thin AmigaOS RexxMsg + Intuition UI bridge over the shared platform-independent
 * script engine (src/core/aim_script.c). Supports BATCH ON/OFF/FLUSH deferred
 * redraws, OPTIONS RESULTS queries, filters, transforms, and automation.
 */

#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/rexxsyslib.h>
#include <rexx/storage.h>
#include <rexx/errors.h>
#include <string.h>

extern struct RxsLib *RexxSysBase;

static bool arexx_on_new_doc(void *user, AimDocument *doc) {
    AmigaApp *app = (AmigaApp *)user;
    if (!app || !doc) return false;
    return amiga_mdi_open_doc(app, doc) >= 0;
}

static void arexx_on_replace_doc(void *user, AimDocument *doc) {
    AmigaApp *app = (AmigaApp *)user;
    if (!app || !doc) return;
    if (app->active_doc_slot >= 0 && app->active_doc_slot < AIM_MAX_DOCS) {
        app->docs[app->active_doc_slot].doc = doc;
    }
    aim_doc_set_undo_budget(doc,
                            app->prefs.undo_budget_mb > 0
                                ? ((size_t)app->prefs.undo_budget_mb * 1024U * 1024U) : 0U,
                            app->prefs.undo_disk_swap);
    if (app->prefs.native_rtg_blit && app->rtg_native_fmt != AIM_PIXFMT_NONE) {
        aim_doc_set_native_format(doc, app->rtg_native_fmt);
    }
}

static bool arexx_on_close_doc(void *user) {
    AmigaApp *app = (AmigaApp *)user;
    if (!app || app->active_doc_slot < 0 || app->active_doc_slot >= AIM_MAX_DOCS) return false;
    amiga_mdi_close_slot(app, app->active_doc_slot);
    return true;
}

static void arexx_on_flush_ui(void *user, uint32_t flags) {
    AmigaApp *app = (AmigaApp *)user;
    if (!app) return;
    if (flags & AIM_SCRIPT_UI_QUIT) {
        app->running = FALSE;
        return;
    }
    if (flags & AIM_SCRIPT_UI_LAYERS) {
        amiga_panels_sync_layers(app);
    }
    if (flags & AIM_SCRIPT_UI_TOOLS) {
        amiga_panels_sync_tools(app);
    }
    if (flags & AIM_SCRIPT_UI_COLOR) {
        amiga_colorwheel_redraw(app);
    }
    if (flags & AIM_SCRIPT_UI_SCROLL) {
        amiga_canvas_sync_scrollbars(app);
    }
    if (flags & AIM_SCRIPT_UI_TITLE) {
        amiga_canvas_update_title(app);
    }
    if (flags & AIM_SCRIPT_UI_REDRAW) {
        amiga_canvas_redraw_all(app);
    } else if (flags & AIM_SCRIPT_UI_DIRTY) {
        amiga_canvas_flush_dirty(app);
    }
}

BOOL amiga_arexx_open(AmigaApp *app) {
    if (!app) return FALSE;
    AimScriptHost host;
    host.user           = app;
    host.on_new_doc     = arexx_on_new_doc;
    host.on_replace_doc = arexx_on_replace_doc;
    host.on_close_doc   = arexx_on_close_doc;
    host.on_flush_ui    = arexx_on_flush_ui;
    aim_script_init(&app->script_ctx, &app->editor, &app->export_opts, &host);

    if (!RexxSysBase) {
        RexxSysBase = (struct RxsLib *)OpenLibrary((STRPTR)"rexxsyslib.library", 36);
    }
    if (!RexxSysBase) return FALSE;
    app->rexx_port = CreateMsgPort();
    if (!app->rexx_port) return FALSE;

    Forbid();
    for (int i = 1; i <= 9; i++) {
        char cand[8] = "AIM.1";
        cand[4] = (char)('0' + i);
        if (!FindPort((STRPTR)cand)) {
            strcpy(app->rexx_port_name, cand);
            app->rexx_port->mp_Node.ln_Name = app->rexx_port_name;
            app->rexx_port->mp_Node.ln_Pri  = 0;
            AddPort(app->rexx_port);
            Permit();
            return TRUE;
        }
    }
    Permit();

    DeleteMsgPort(app->rexx_port);
    app->rexx_port = NULL;
    app->rexx_port_name[0] = '\0';
    return FALSE;
}

void amiga_arexx_close(AmigaApp *app) {
    if (!app) return;
    if (app->script_ctx.batch_mode) {
        app->script_ctx.batch_mode = false;
        app->script_ctx.pending_ui = 0u;
    }
    if (!app->rexx_port) return;
    Forbid();
    RemPort(app->rexx_port);
    struct RexxMsg *rmsg;
    while ((rmsg = (struct RexxMsg *)GetMsg(app->rexx_port)) != NULL) {
        rmsg->rm_Result1 = RC_FATAL;
        rmsg->rm_Result2 = 0;
        ReplyMsg((struct Message *)rmsg);
    }
    Permit();
    DeleteMsgPort(app->rexx_port);
    app->rexx_port = NULL;
    app->rexx_port_name[0] = '\0';
}

void amiga_arexx_handle(AmigaApp *app) {
    if (!app || !app->rexx_port || !RexxSysBase) return;
    struct RexxMsg *rmsg;
    while ((rmsg = (struct RexxMsg *)GetMsg(app->rexx_port)) != NULL) {
        char res_buf[256];
        res_buf[0] = '\0';
        LONG rc = RC_OK;

        if ((rmsg->rm_Action & RXCODEMASK) == RXCOMM && rmsg->rm_Args[0]) {
            AimScriptStatus st = aim_script_exec(&app->script_ctx,
                                                 (const char *)rmsg->rm_Args[0],
                                                 res_buf, sizeof(res_buf));
            if (st == AIM_SCRIPT_OK)        rc = RC_OK;
            else if (st == AIM_SCRIPT_WARN) rc = RC_WARN;
            else                            rc = RC_ERROR;
        }

        rmsg->rm_Result1 = rc;
        rmsg->rm_Result2 = 0;
        if (rc == RC_OK && (rmsg->rm_Action & RXFF_RESULT) && res_buf[0]) {
            rmsg->rm_Result2 = (LONG)CreateArgstring((CONST_STRPTR)res_buf, (ULONG)strlen(res_buf));
        }
        ReplyMsg((struct Message *)rmsg);
    }
}
