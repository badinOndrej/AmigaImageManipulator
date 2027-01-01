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

/* ---------- ARexx Macro Recorder (Module 2) ---------- */

typedef struct AimMacroRecorder {
    bool          active;
    char          path[256];
    void         *fp_opaque;      /* FILE* internally in aim_script.c */
    uint32_t      step_count;
    bool          has_last_fg;
    AimPixel      last_fg;
    bool          has_last_bg;
    AimPixel      last_bg;
    bool          has_last_brush;
    int32_t       last_brush_diam;
    uint8_t       last_brush_hard;
    uint8_t       last_brush_opac;
    AimBrushShape last_brush_shape;
    int32_t       last_brush_spacing;
    int32_t       last_brush_rot;
} AimMacroRecorder;

void aim_macro_init(AimMacroRecorder *rec);
bool aim_macro_start(AimMacroRecorder *rec, const char *path);
bool aim_macro_stop(AimMacroRecorder *rec);
void aim_macro_record(AimMacroRecorder *rec, const char *cmd);
void aim_macro_recordf(AimMacroRecorder *rec, const char *fmt, ...);
void aim_macro_sync_fg(AimMacroRecorder *rec, AimPixel fg);
void aim_macro_sync_bg(AimMacroRecorder *rec, AimPixel bg);
void aim_macro_sync_brush(AimMacroRecorder *rec, const AimBrush *brush);

/* ---------- Batch Macro Replay & Filename Pattern Helper (Module 2) ---------- */

/* Execute AIM commands from a .rexx macro file directly through aim_script_exec().
 * Skips ARexx comments, blank lines, and standard ARexx control boilerplate.
 * Returns number of executed commands, or -1 if file could not be opened. */
int32_t aim_script_run_rexx_file(AimScriptCtx *ctx, const char *script_path,
                                 int32_t *out_errors);

/* Format batch output filename using pattern tokens: {name}, {num} (3-digit), {ext}. */
void aim_batch_format_output_name(const char *pattern, const char *src_basename,
                                  int32_t index_1based, const char *ext,
                                  char *out_buf, size_t out_sz);

/* Canonical lowercase extension for an AimFileFormat ("png", "jpg", "iff", ...). */
const char *aim_batch_format_ext(AimFileFormat fmt);

#endif /* AIM_SCRIPT_H */
