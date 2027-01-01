#ifndef AIM_SCRIPT_H
#define AIM_SCRIPT_H

#include "aim_types.h"
#include "aim_ui.h"
#include "aim_io.h"

/*
 * Platform-independent ARexx / batch script command dispatcher for AIM.
 *
 * Shared between AmigaOS 3 (src/amiga/amiga_arexx.c), automated Linux/Valgrind
 * unit tests, and m68k vamos self-tests. Supports deferred UI redraws via
 * `BATCH ON` / `BATCH OFF` / `BATCH FLUSH` and rich `OPTIONS RESULTS` queries.
 */

typedef enum AimScriptStatus {
    AIM_SCRIPT_OK    = 0,   /* Matches AmigaOS ARexx RC_OK */
    AIM_SCRIPT_WARN  = 5,   /* Matches AmigaOS ARexx RC_WARN (unknown cmd / non-fatal) */
    AIM_SCRIPT_ERROR = 10   /* Matches AmigaOS ARexx RC_ERROR (bad args / no doc / fail) */
} AimScriptStatus;

/* Bitmask of UI updates requested by executed script commands */
#define AIM_SCRIPT_UI_DIRTY   (1u << 0)  /* Flush dirty canvas region */
#define AIM_SCRIPT_UI_REDRAW  (1u << 1)  /* Full canvas redraw */
#define AIM_SCRIPT_UI_LAYERS  (1u << 2)  /* Sync/redraw Layers panel */
#define AIM_SCRIPT_UI_SCROLL  (1u << 3)  /* Sync canvas scrollbars */
#define AIM_SCRIPT_UI_TITLE   (1u << 4)  /* Update canvas window title */
#define AIM_SCRIPT_UI_COLOR   (1u << 5)  /* Redraw Color Wheel panel */
#define AIM_SCRIPT_UI_TOOLS   (1u << 6)  /* Sync/redraw Tools & Options panel */
#define AIM_SCRIPT_UI_QUIT    (1u << 7)  /* Request application exit */

typedef struct AimScriptHost {
    void *user;
    /* Called when NEW creates a new document. Return true if host adopted it
     * (e.g. opened an MDI window); return false to fall back to replacing editor->doc. */
    bool (*on_new_doc)(void *user, AimDocument *doc);
    /* Called after OPEN replaces editor->doc so host can sync MDI slot & RTG buffers. */
    void (*on_replace_doc)(void *user, AimDocument *doc);
    /* Called when CLOSE closes the active document (force already checked by core).
     * Return true if host closed & cleaned up the document; false falls back to core destroy. */
    bool (*on_close_doc)(void *user);
    /* Called to flush accumulated AIM_SCRIPT_UI_* flags (immediately when !batch_mode,
     * or once on BATCH OFF / BATCH FLUSH / aim_script_end_batch). */
    void (*on_flush_ui)(void *user, uint32_t ui_flags);
} AimScriptHost;

typedef struct AimScriptCtx {
    AimEditorState   *editor;
    AimExportOptions *export_opts;
    AimScriptHost     host;
    bool              batch_mode;
    uint32_t          pending_ui;
    uint32_t          commands_run;
    uint32_t          flushes_run;
} AimScriptCtx;

void aim_script_init(AimScriptCtx *ctx, AimEditorState *editor,
                     AimExportOptions *export_opts, const AimScriptHost *host);

/* Execute a single command line; writes optional result string into res_buf. */
AimScriptStatus aim_script_exec(AimScriptCtx *ctx, const char *cmdline,
                                char *res_buf, size_t res_sz);

/* Flush any deferred UI updates immediately (keeps batch_mode unchanged). */
void aim_script_flush(AimScriptCtx *ctx);

/* Exit batch mode (if active) and flush any pending UI updates. */
void aim_script_end_batch(AimScriptCtx *ctx);

/* Single-token uppercase blend name for script queries (no spaces). */
const char *aim_script_blend_name(AimBlendMode mode);

#endif /* AIM_SCRIPT_H */
