/*
 * aim_script.c — Platform-Independent ARexx / Batch Script Engine for AIM.
 *
 * Implements command parsing, BATCH ON/OFF/FLUSH deferred UI coalescing,
 * OPTIONS RESULTS document/layer/pixel/selection/color queries, and all
 * core document/filter/transform commands shared by AmigaOS ARexx and tests.
 */

#include "aim_script.h"
#include "aim_filters.h"
#include "aim_transform.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- Tokenizer & Parsing Helpers ---------- */

static bool cmd_eq(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return false;
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

static const char *skip_ws(const char *s) {
    while (*s && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')) s++;
    return s;
}

static const char *next_token(const char *s, char *out, size_t out_sz) {
    if (out && out_sz > 0) out[0] = '\0';
    if (!s) return "";
    s = skip_ws(s);
    size_t i = 0;
    if (*s == '"' || *s == '\'') {
        char q = *s++;
        while (*s && *s != q) {
            if (out && i + 1 < out_sz) out[i++] = *s;
            s++;
        }
        if (*s == q) s++;
    } else {
        while (*s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') {
            if (out && i + 1 < out_sz) out[i++] = *s;
            s++;
        }
    }
    if (out && out_sz > 0) out[i] = '\0';
    return s;
}

static bool parse_i32(const char *tok, int32_t *out) {
    if (!tok || !tok[0]) return false;
    char *end = NULL;
    long v = strtol(tok, &end, 10);
    if (!end || *end != '\0') return false;
    if (out) *out = (int32_t)v;
    return true;
}

/* Parse a non-negative integer or decimal string (e.g. "2.5") into Q8.8 fixed-point
 * using pure 32-bit integer math (no float/double -> 0 FPU/FPSP traps on m68k). */
static bool parse_fp8(const char *tok, int32_t *out_fp8) {
    if (!tok || !tok[0]) return false;
    const char *s = tok;
    if (*s == '+') s++;
    if (!isdigit((unsigned char)*s) && *s != '.') return false;

    int32_t whole = 0;
    bool has_digit = false;
    while (isdigit((unsigned char)*s)) {
        has_digit = true;
        if (whole < 100000) whole = whole * 10 + (*s - '0');
        s++;
    }

    int32_t frac = 0;
    int32_t scale = 1;
    if (*s == '.') {
        s++;
        while (isdigit((unsigned char)*s)) {
            has_digit = true;
            if (scale < 1000) {
                frac = frac * 10 + (*s - '0');
                scale *= 10;
            }
            s++;
        }
    }

    if (!has_digit || *s != '\0') return false;
    int32_t fp8 = whole * 256 + (frac * 256 + scale / 2) / scale;
    if (out_fp8) *out_fp8 = fp8;
    return true;
}

static bool parse_bool_flag(const char *tok, bool *out) {
    if (!tok || !tok[0]) return false;
    if (cmd_eq(tok, "1") || cmd_eq(tok, "ON") || cmd_eq(tok, "TRUE") || cmd_eq(tok, "YES")) {
        if (out) *out = true;
        return true;
    }
    if (cmd_eq(tok, "0") || cmd_eq(tok, "OFF") || cmd_eq(tok, "FALSE") || cmd_eq(tok, "NO")) {
        if (out) *out = false;
        return true;
    }
    return false;
}

static bool parse_i32_list(const char *p, int32_t *out, int count, const char **rest_out) {
    char tok[32];
    for (int i = 0; i < count; i++) {
        p = next_token(p, tok, sizeof(tok));
        if (!parse_i32(tok, &out[i])) return false;
    }
    if (rest_out) *rest_out = p;
    return true;
}

static bool parse_canvas_anchor(const char *tok, int32_t *ax, int32_t *ay) {
    if (!tok || !tok[0]) return false;
    if (cmd_eq(tok, "TL") || cmd_eq(tok, "TOPLEFT"))         { *ax = -1; *ay = -1; return true; }
    if (cmd_eq(tok, "T")  || cmd_eq(tok, "TOP") || cmd_eq(tok, "TC") || cmd_eq(tok, "TOPCENTER")) { *ax = 0; *ay = -1; return true; }
    if (cmd_eq(tok, "TR") || cmd_eq(tok, "TOPRIGHT"))        { *ax = 1;  *ay = -1; return true; }
    if (cmd_eq(tok, "L")  || cmd_eq(tok, "LEFT") || cmd_eq(tok, "ML")) { *ax = -1; *ay = 0; return true; }
    if (cmd_eq(tok, "C")  || cmd_eq(tok, "CENTER") || cmd_eq(tok, "MC")) { *ax = 0; *ay = 0; return true; }
    if (cmd_eq(tok, "R")  || cmd_eq(tok, "RIGHT") || cmd_eq(tok, "MR")) { *ax = 1; *ay = 0; return true; }
    if (cmd_eq(tok, "BL") || cmd_eq(tok, "BOTTOMLEFT"))      { *ax = -1; *ay = 1;  return true; }
    if (cmd_eq(tok, "B")  || cmd_eq(tok, "BOTTOM") || cmd_eq(tok, "BC") || cmd_eq(tok, "BOTTOMCENTER")) { *ax = 0; *ay = 1; return true; }
    if (cmd_eq(tok, "BR") || cmd_eq(tok, "BOTTOMRIGHT"))     { *ax = 1;  *ay = 1;  return true; }
    return false;
}

const char *aim_script_blend_name(AimBlendMode mode) {
    switch (mode) {
        case AIM_BLEND_NORMAL:      return "NORMAL";
        case AIM_BLEND_MULTIPLY:    return "MULTIPLY";
        case AIM_BLEND_SCREEN:      return "SCREEN";
        case AIM_BLEND_OVERLAY:     return "OVERLAY";
        case AIM_BLEND_DARKEN:      return "DARKEN";
        case AIM_BLEND_LIGHTEN:     return "LIGHTEN";
        case AIM_BLEND_ADD:         return "ADD";
        case AIM_BLEND_SUBTRACT:    return "SUBTRACT";
        case AIM_BLEND_DIFFERENCE:  return "DIFFERENCE";
        case AIM_BLEND_SOFT_LIGHT:  return "SOFTLIGHT";
        case AIM_BLEND_HARD_LIGHT:  return "HARDLIGHT";
        case AIM_BLEND_COLOR_DODGE: return "COLORDODGE";
        default:                    return "NORMAL";
    }
}

/* ---------- Context Lifecycle & Deferred Redraw ---------- */

void aim_script_init(AimScriptCtx *ctx, AimEditorState *editor,
                     AimExportOptions *export_opts, const AimScriptHost *host) {
    if (!ctx) return;
    memset(ctx, 0, sizeof(*ctx));
    ctx->editor      = editor;
    ctx->export_opts = export_opts;
    if (host) ctx->host = *host;
}

void aim_script_flush(AimScriptCtx *ctx) {
    if (!ctx || ctx->pending_ui == 0u) return;
    uint32_t flags = ctx->pending_ui;
    ctx->pending_ui = 0u;
    ctx->flushes_run++;
    if (ctx->host.on_flush_ui) {
        ctx->host.on_flush_ui(ctx->host.user, flags);
    }
}

void aim_script_end_batch(AimScriptCtx *ctx) {
    if (!ctx) return;
    ctx->batch_mode = false;
    aim_script_flush(ctx);
}

static void script_note_ui(AimScriptCtx *ctx, uint32_t flags) {
    if (!ctx || flags == 0u) return;
    ctx->pending_ui |= flags;
    if (!ctx->batch_mode || (flags & AIM_SCRIPT_UI_QUIT)) {
        aim_script_flush(ctx);
    }
}

/* ---------- Layer Info Flag Formatter ---------- */

static void format_layer_flags(const AimLayer *l, char *out, size_t out_sz) {
    if (!out || out_sz < 2) return;
    size_t n = 0;
    if (l->locked && n + 1 < out_sz)              out[n++] = 'L';
    if (l->alpha_locked && n + 1 < out_sz)        out[n++] = 'A';
    if (l->mask && l->mask_enabled && n + 1 < out_sz) out[n++] = 'M';
    if (l->editing_mask && n + 1 < out_sz)        out[n++] = 'E';
    if (l->is_group && n + 1 < out_sz)            out[n++] = 'G';
    if (l->clipped && n + 1 < out_sz)             out[n++] = 'C';
    if (l->is_text_layer && n + 1 < out_sz)       out[n++] = 'T';
    if (l->adj_kind != AIM_ADJ_NONE && n + 1 < out_sz) out[n++] = 'J';
    if (n == 0) out[n++] = '-';
    out[n] = '\0';
}

/* ---------- Core Command Dispatcher ---------- */

AimScriptStatus aim_script_exec(AimScriptCtx *ctx, const char *cmdline,
                                char *res_buf, size_t res_sz) {
    if (res_buf && res_sz > 0) res_buf[0] = '\0';
    if (!ctx || !ctx->editor || !cmdline) return AIM_SCRIPT_ERROR;

    char verb[40], a1[256], a2[256], a3[64], a4[64], a5[64];
    const char *p = next_token(cmdline, verb, sizeof(verb));
    if (!verb[0]) return AIM_SCRIPT_ERROR;

    ctx->commands_run++;
    AimEditorState *ed = ctx->editor;
    AimDocument *doc = ed->doc;

    /* ---- Application & Batch Control ---- */
    if (cmd_eq(verb, "QUIT")) {
        ctx->batch_mode = false;
        script_note_ui(ctx, AIM_SCRIPT_UI_QUIT);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "BATCH")) {
        next_token(p, a1, sizeof(a1));
        if (cmd_eq(a1, "ON") || cmd_eq(a1, "1") || cmd_eq(a1, "TRUE")) {
            ctx->batch_mode = true;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "OFF") || cmd_eq(a1, "0") || cmd_eq(a1, "FALSE")) {
            aim_script_end_batch(ctx);
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "FLUSH")) {
            aim_script_flush(ctx);
            return AIM_SCRIPT_OK;
        }
        return AIM_SCRIPT_ERROR;
    }

    if (cmd_eq(verb, "GETBATCH")) {
        if (res_buf && res_sz > 0) {
            snprintf(res_buf, res_sz, "%d", ctx->batch_mode ? 1 : 0);
        }
        return AIM_SCRIPT_OK;
    }

    /* ---- Document-Independent Queries ---- */
    if (cmd_eq(verb, "GETVERSION")) {
        if (res_buf && res_sz > 0) {
            snprintf(res_buf, res_sz, "%s", AIM_VERSION_STR);
        }
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GETCOLOR")) {
        if (res_buf && res_sz > 0) {
            snprintf(res_buf, res_sz, "%u %u %u %u %u %u %u %u",
                     (unsigned)ed->fg_color.r, (unsigned)ed->fg_color.g,
                     (unsigned)ed->fg_color.b, (unsigned)ed->fg_color.a,
                     (unsigned)ed->bg_color.r, (unsigned)ed->bg_color.g,
                     (unsigned)ed->bg_color.b, (unsigned)ed->bg_color.a);
        }
        return AIM_SCRIPT_OK;
    }

    /* ---- Document Creation / Loading ---- */
    if (cmd_eq(verb, "NEW")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t nw = 0, nh = 0;
        if (!parse_i32(a1, &nw) || !parse_i32(a2, &nh)) return AIM_SCRIPT_ERROR;
        if (nw < 16 || nh < 16 || nw > 2048 || nh > 2048) return AIM_SCRIPT_ERROR;

        bool white = !cmd_eq(a3, "TRANS") && !cmd_eq(a3, "BLACK");
        AimDocument *nd = aim_doc_create(nw, nh, white);
        if (!nd) return AIM_SCRIPT_ERROR;
        if (cmd_eq(a3, "BLACK")) {
            aim_layer_fill(nd->layers[0], aim_rgba(0, 0, 0, 255));
        }

        bool adopted = false;
        if (ctx->host.on_new_doc) {
            adopted = ctx->host.on_new_doc(ctx->host.user, nd);
        }
        if (!adopted) {
            aim_editor_set_doc(ed, nd);
            if (ctx->host.on_replace_doc) {
                ctx->host.on_replace_doc(ctx->host.user, nd);
            }
            script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_SCROLL |
                                AIM_SCRIPT_UI_TITLE  | AIM_SCRIPT_UI_REDRAW);
        }
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "OPEN")) {
        next_token(p, a1, sizeof(a1));
        if (!a1[0]) return AIM_SCRIPT_ERROR;
        AimDocument *loaded = aim_io_load(a1, NULL);
        if (!loaded) return AIM_SCRIPT_WARN;
        aim_editor_set_doc(ed, loaded);
        if (ctx->host.on_replace_doc) {
            ctx->host.on_replace_doc(ctx->host.user, loaded);
        }
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_SCROLL |
                            AIM_SCRIPT_UI_TITLE  | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    /* All commands below require an active document */
    if (!doc) return AIM_SCRIPT_ERROR;

    /* ---- Document / Layer / Pixel / Selection Queries ---- */
    if (cmd_eq(verb, "GETINFO")) {
        if (res_buf && res_sz > 0) {
            snprintf(res_buf, res_sz, "%ld %ld %ld %.180s",
                     (long)doc->width, (long)doc->height,
                     (long)doc->layer_count, doc->filename);
        }
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GETLAYERCOUNT")) {
        if (res_buf && res_sz > 0) {
            snprintf(res_buf, res_sz, "%ld", (long)doc->layer_count);
        }
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GETACTIVELAYER")) {
        if (res_buf && res_sz > 0) {
            snprintf(res_buf, res_sz, "%ld", (long)doc->active_layer);
        }
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GETLAYERINFO")) {
        next_token(p, a1, sizeof(a1));
        int32_t idx = doc->active_layer;
        if (a1[0] && !parse_i32(a1, &idx)) return AIM_SCRIPT_ERROR;
        if (idx < 0 || idx >= doc->layer_count || !doc->layers[idx]) return AIM_SCRIPT_ERROR;
        const AimLayer *l = doc->layers[idx];
        char flags[16];
        format_layer_flags(l, flags, sizeof(flags));
        if (res_buf && res_sz > 0) {
            snprintf(res_buf, res_sz, "%ld %ld %ld %ld %ld %u %s %d %s %.64s",
                     (long)idx, (long)l->width, (long)l->height,
                     (long)l->offset_x, (long)l->offset_y,
                     (unsigned)l->opacity, aim_script_blend_name(l->blend_mode),
                     l->visible ? 1 : 0, flags, l->name);
        }
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GETPIXEL")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t x = 0, y = 0;
        if (!parse_i32(a1, &x) || !parse_i32(a2, &y)) return AIM_SCRIPT_ERROR;
        if (x < 0 || y < 0 || x >= doc->width || y >= doc->height) return AIM_SCRIPT_ERROR;
        if (!aim_rect_empty(doc->dirty)) {
            aim_doc_composite_viewport(doc, aim_rect_make(x, y, 1, 1), false);
        }
        AimPixel px = aim_doc_sample_pixel(doc, x, y);
        if (res_buf && res_sz > 0) {
            snprintf(res_buf, res_sz, "%u %u %u %u",
                     (unsigned)px.r, (unsigned)px.g, (unsigned)px.b, (unsigned)px.a);
        }
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GETLAYERPIXEL")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t x = 0, y = 0, idx = doc->active_layer;
        if (!parse_i32(a1, &x) || !parse_i32(a2, &y)) return AIM_SCRIPT_ERROR;
        if (a3[0] && !parse_i32(a3, &idx)) return AIM_SCRIPT_ERROR;
        if (x < 0 || y < 0 || x >= doc->width || y >= doc->height) return AIM_SCRIPT_ERROR;
        if (idx < 0 || idx >= doc->layer_count || !doc->layers[idx]) return AIM_SCRIPT_ERROR;
        AimPixel px = aim_rgba(0, 0, 0, 0);
        aim_layer_get_pixel(doc->layers[idx], x, y, &px);
        if (res_buf && res_sz > 0) {
            snprintf(res_buf, res_sz, "%u %u %u %u",
                     (unsigned)px.r, (unsigned)px.g, (unsigned)px.b, (unsigned)px.a);
        }
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GETSELECTION")) {
        if (res_buf && res_sz > 0) {
            if (!doc->has_selection || aim_rect_empty(doc->selection)) {
                snprintf(res_buf, res_sz, "0");
            } else {
                snprintf(res_buf, res_sz, "1 %ld %ld %ld %ld",
                         (long)doc->selection.x, (long)doc->selection.y,
                         (long)doc->selection.w, (long)doc->selection.h);
            }
        }
        return AIM_SCRIPT_OK;
    }

    /* ---- File Import / Save / Export ---- */
    if (cmd_eq(verb, "IMPORT")) {
        next_token(p, a1, sizeof(a1));
        if (!a1[0] || aim_io_import_layer(doc, a1) != AIM_OK) return AIM_SCRIPT_WARN;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SAVE")) {
        next_token(p, a1, sizeof(a1));
        if (!a1[0]) return AIM_SCRIPT_ERROR;
        return (aim_io_save(doc, a1, AIM_FMT_AIM) == AIM_OK) ? AIM_SCRIPT_OK : AIM_SCRIPT_ERROR;
    }

    if (cmd_eq(verb, "EXPORT")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        if (!a1[0] || !a2[0]) return AIM_SCRIPT_ERROR;
        AimFileFormat fmt = AIM_FMT_PNG;
        if (cmd_eq(a1, "PNG"))                                      fmt = AIM_FMT_PNG;
        else if (cmd_eq(a1, "JPG") || cmd_eq(a1, "JPEG"))           fmt = AIM_FMT_JPEG;
        else if (cmd_eq(a1, "TGA"))                                 fmt = AIM_FMT_TGA;
        else if (cmd_eq(a1, "BMP"))                                 fmt = AIM_FMT_BMP;
        else if (cmd_eq(a1, "PPM"))                                 fmt = AIM_FMT_PPM;
        else if (cmd_eq(a1, "ILBM") || cmd_eq(a1, "IFF"))           fmt = AIM_FMT_ILBM24;
        else if (cmd_eq(a1, "HAM8"))                                fmt = AIM_FMT_HAM8;
        else if (cmd_eq(a1, "HAM6"))                                fmt = AIM_FMT_HAM6;
        else if (cmd_eq(a1, "EHB"))                                 fmt = AIM_FMT_EHB;
        else if (cmd_eq(a1, "INDEXED") || cmd_eq(a1, "ILBM_IDX"))   fmt = AIM_FMT_ILBM_IDX;
        else if (cmd_eq(a1, "TIFF") || cmd_eq(a1, "TIF"))           fmt = AIM_FMT_TIFF;
        else if (cmd_eq(a1, "GIF"))                                 fmt = AIM_FMT_GIF;
        else if (cmd_eq(a1, "PSD"))                                 fmt = AIM_FMT_PSD;
        else return AIM_SCRIPT_ERROR;

        AimError err = ctx->export_opts
                       ? aim_io_save_ex(doc, a2, fmt, ctx->export_opts)
                       : aim_io_save(doc, a2, fmt);
        return (err == AIM_OK) ? AIM_SCRIPT_OK : AIM_SCRIPT_ERROR;
    }

    /* ---- Transforms & Layer Geometry ---- */
    if (cmd_eq(verb, "SCALELAYER")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t nw = 0, nh = 0;
        if (!parse_i32(a1, &nw) || !parse_i32(a2, &nh)) return AIM_SCRIPT_ERROR;
        if (nw < 2 || nh < 2 || nw > 4096 || nh > 4096) return AIM_SCRIPT_ERROR;
        if (!aim_transform_scale_layer(doc, doc->active_layer, nw, nh, true)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "MOVELAYER")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t ox = 0, oy = 0;
        if (!parse_i32(a1, &ox) || !parse_i32(a2, &oy)) return AIM_SCRIPT_ERROR;
        aim_doc_set_layer_offset(doc, doc->active_layer, ox, oy);
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "RESIZE")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t nw = 0, nh = 0;
        if (!parse_i32(a1, &nw) || !parse_i32(a2, &nh)) return AIM_SCRIPT_ERROR;
        bool bicubic = cmd_eq(a3, "BICUBIC");
        bool ok = bicubic ? aim_transform_resize_image_bicubic(doc, nw, nh)
                          : aim_transform_resize_image(doc, nw, nh);
        if (!ok) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_SCROLL |
                            AIM_SCRIPT_UI_TITLE  | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "CROP")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        int32_t cx = 0, cy = 0, cw = 0, ch = 0;
        if (!parse_i32(a1, &cx) || !parse_i32(a2, &cy) ||
            !parse_i32(a3, &cw) || !parse_i32(a4, &ch)) return AIM_SCRIPT_ERROR;
        if (!aim_transform_crop_canvas(doc, aim_rect_make(cx, cy, cw, ch), true)) {
            return AIM_SCRIPT_ERROR;
        }
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_SCROLL |
                            AIM_SCRIPT_UI_TITLE  | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "FLIP")) {
        next_token(p, a1, sizeof(a1));
        bool h = cmd_eq(a1, "H") || cmd_eq(a1, "HORIZ");
        aim_transform_flip_layer(doc, doc->active_layer, h, !h);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "ROTATE")) {
        next_token(p, a1, sizeof(a1));
        int32_t deg = 0;
        if (!parse_i32(a1, &deg)) return AIM_SCRIPT_ERROR;
        if (deg == 90)                      aim_transform_rotate_90(doc, true);
        else if (deg == -90 || deg == 270)  aim_transform_rotate_90(doc, false);
        else if (deg == 180)                aim_transform_rotate_180(doc);
        else                                aim_transform_rotate_layer_free(doc, doc->active_layer, deg * 10);
        script_note_ui(ctx, AIM_SCRIPT_UI_SCROLL | AIM_SCRIPT_UI_TITLE | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "FLATTEN")) {
        aim_doc_flatten(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "PERSPECTIVE")) {
        int32_t c[8];
        const char *rest = p;
        if (!parse_i32_list(p, c, 8, &rest)) return AIM_SCRIPT_ERROR;
        next_token(rest, a1, sizeof(a1));
        bool bilinear = true;
        if (a1[0]) {
            if (cmd_eq(a1, "NEAREST") || cmd_eq(a1, "FAST")) bilinear = false;
            else if (cmd_eq(a1, "BILINEAR") || cmd_eq(a1, "SMOOTH")) bilinear = true;
            else return AIM_SCRIPT_ERROR;
        }
        AimPoint pts[4];
        pts[0].x = c[0]; pts[0].y = c[1];
        pts[1].x = c[2]; pts[1].y = c[3];
        pts[2].x = c[4]; pts[2].y = c[5];
        pts[3].x = c[6]; pts[3].y = c[7];
        if (!aim_transform_quad_warp(doc, doc->active_layer, pts, bilinear)) {
            return AIM_SCRIPT_ERROR;
        }
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "CANVASSIZE")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        int32_t nw = 0, nh = 0;
        if (!parse_i32(a1, &nw) || !parse_i32(a2, &nh)) return AIM_SCRIPT_ERROR;
        if (nw < 1 || nh < 1 || nw > 4096 || nh > 4096) return AIM_SCRIPT_ERROR;
        int32_t ax = 0, ay = 0;
        if (a3[0]) {
            if (!parse_canvas_anchor(a3, &ax, &ay)) {
                if (!parse_i32(a3, &ax) || !parse_i32(a4, &ay)) return AIM_SCRIPT_ERROR;
            }
        }
        if (!aim_transform_resize_canvas(doc, nw, nh, ax, ay)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_SCROLL |
                            AIM_SCRIPT_UI_TITLE  | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    /* ---- Color & Tone Filters (Module 1.2) ---- */
    if (cmd_eq(verb, "BC")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t br = 0, ct = 0;
        if (!parse_i32(a1, &br) || !parse_i32(a2, &ct)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_brightness_contrast(doc, br, ct)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "HSL")) {
        int32_t v[3];
        if (!parse_i32_list(p, v, 3, NULL)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_hsl(doc, v[0], v[1], v[2])) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "LEVELS")) {
        int32_t v[3];
        const char *rest = p;
        if (!parse_i32_list(p, v, 3, &rest)) return AIM_SCRIPT_ERROR;
        rest = next_token(rest, a1, sizeof(a1));
        next_token(rest, a2, sizeof(a2));
        int32_t out_b = 0, out_w = 255;
        if (a1[0]) {
            if (!parse_i32(a1, &out_b)) return AIM_SCRIPT_ERROR;
            if (a2[0] && !parse_i32(a2, &out_w)) return AIM_SCRIPT_ERROR;
        }
        if (!aim_filter_levels(doc, aim_clamp_u8(v[0]), aim_clamp_u8(v[1]),
                               v[2], aim_clamp_u8(out_b), aim_clamp_u8(out_w))) {
            return AIM_SCRIPT_ERROR;
        }
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "COLORBALANCE")) {
        int32_t v[9];
        const char *rest = p;
        if (!parse_i32_list(p, v, 9, &rest)) return AIM_SCRIPT_ERROR;
        next_token(rest, a1, sizeof(a1));
        AimColorBalanceParams cb;
        aim_color_balance_init(&cb);
        cb.shadows[0]    = v[0]; cb.shadows[1]    = v[1]; cb.shadows[2]    = v[2];
        cb.midtones[0]   = v[3]; cb.midtones[1]   = v[4]; cb.midtones[2]   = v[5];
        cb.highlights[0] = v[6]; cb.highlights[1] = v[7]; cb.highlights[2] = v[8];
        cb.preserve_luma = true;
        if (a1[0]) {
            if (cmd_eq(a1, "PRESERVE") || cmd_eq(a1, "LUMA")) cb.preserve_luma = true;
            else if (cmd_eq(a1, "NOLUMA")) cb.preserve_luma = false;
            else if (!parse_bool_flag(a1, &cb.preserve_luma)) return AIM_SCRIPT_ERROR;
        }
        if (!aim_filter_color_balance(doc, &cb)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "AUTOLEVELS")) {
        if (!aim_filter_auto_levels(doc)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "AUTOCONTRAST")) {
        if (!aim_filter_auto_contrast(doc)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "AUTOWB")) {
        if (!aim_filter_auto_white_balance(doc)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "THRESHOLD")) {
        next_token(p, a1, sizeof(a1));
        int32_t lvl = 128;
        if (a1[0] && !parse_i32(a1, &lvl)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_threshold(doc, aim_clamp_u8(lvl))) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "POSTERIZE")) {
        next_token(p, a1, sizeof(a1));
        int32_t lvls = 0;
        if (!parse_i32(a1, &lvls) || lvls < 2 || lvls > 32) return AIM_SCRIPT_ERROR;
        if (!aim_filter_posterize(doc, lvls)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "CHANNELMIXER")) {
        int32_t v[12];
        const char *rest = p;
        if (!parse_i32_list(p, v, 12, &rest)) return AIM_SCRIPT_ERROR;
        next_token(rest, a1, sizeof(a1));
        bool mono = false;
        if (a1[0]) {
            if (cmd_eq(a1, "MONO") || cmd_eq(a1, "MONOCHROME")) mono = true;
            else if (!parse_bool_flag(a1, &mono)) return AIM_SCRIPT_ERROR;
        }
        int32_t r_mix[4] = { v[0], v[1], v[2],  v[3] };
        int32_t g_mix[4] = { v[4], v[5], v[6],  v[7] };
        int32_t b_mix[4] = { v[8], v[9], v[10], v[11] };
        if (!aim_filter_channel_mixer(doc, r_mix, g_mix, b_mix, mono)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GRADIENTMAP")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t pidx = 0;
        if (!parse_i32(a1, &pidx) || pidx < 0 || pidx >= AIM_GRAD_PRESET_COUNT) {
            return AIM_SCRIPT_ERROR;
        }
        bool rev = false;
        if (a2[0]) {
            if (cmd_eq(a2, "REVERSE") || cmd_eq(a2, "REV")) rev = true;
            else if (!parse_bool_flag(a2, &rev)) return AIM_SCRIPT_ERROR;
        }
        AimGradientRamp ramp;
        aim_grad_ramp_preset(&ramp, pidx, ed->fg_color, ed->bg_color);
        if (!aim_filter_gradient_map(doc, &ramp, rev)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    /* ---- Blur & Sharpen Filters (Module 1.2) ---- */
    if (cmd_eq(verb, "BLUR")) {
        next_token(p, a1, sizeof(a1));
        int32_t rad_fp8 = 512;
        if (a1[0]) {
            if (!parse_fp8(a1, &rad_fp8)) return AIM_SCRIPT_ERROR;
            if (rad_fp8 < 64) rad_fp8 = 64;
            if (rad_fp8 > 16384) rad_fp8 = 16384;
        }
        if (!aim_filter_gaussian_blur(doc, rad_fp8)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "UNSHARPMASK")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t rad_fp8 = 0, amt = 0, thr = 0;
        if (!parse_fp8(a1, &rad_fp8) || !parse_i32(a2, &amt)) return AIM_SCRIPT_ERROR;
        if (a3[0] && !parse_i32(a3, &thr)) return AIM_SCRIPT_ERROR;
        if (rad_fp8 < 64) rad_fp8 = 64;
        if (!aim_filter_unsharp_mask(doc, rad_fp8, amt, aim_clamp_u8(thr))) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "MOTIONBLUR")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t dist = 0, ang = 0;
        if (!parse_i32(a1, &dist) || !parse_i32(a2, &ang)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_motion_blur(doc, dist, ang)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "RADIALBLUR")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        int32_t str = 0;
        if (!parse_i32(a1, &str)) return AIM_SCRIPT_ERROR;
        bool zoom = true;
        bool has_pivot = false;
        int32_t px = 0, py = 0;
        if (a2[0]) {
            if (cmd_eq(a2, "ZOOM")) {
                zoom = true;
                if (a3[0]) {
                    if (!parse_i32(a3, &px) || !parse_i32(a4, &py)) return AIM_SCRIPT_ERROR;
                    has_pivot = true;
                }
            } else if (cmd_eq(a2, "SPIN")) {
                zoom = false;
                if (a3[0]) {
                    if (!parse_i32(a3, &px) || !parse_i32(a4, &py)) return AIM_SCRIPT_ERROR;
                    has_pivot = true;
                }
            } else if (parse_i32(a2, &px) && parse_i32(a3, &py)) {
                has_pivot = true;
            } else {
                return AIM_SCRIPT_ERROR;
            }
        }
        bool ok = has_pivot ? aim_filter_radial_blur_at(doc, str, zoom, px, py)
                            : aim_filter_radial_blur(doc, str, zoom);
        if (!ok) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "LENSBLUR")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t rad = 0, bloom = 0, thr = 220;
        if (!parse_i32(a1, &rad)) return AIM_SCRIPT_ERROR;
        if (a2[0] && !parse_i32(a2, &bloom)) return AIM_SCRIPT_ERROR;
        if (a3[0] && !parse_i32(a3, &thr)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_lens_blur(doc, rad, bloom, aim_clamp_u8(thr))) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTIVEBLUR")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t rad = 0, thr = 0;
        if (!parse_i32(a1, &rad) || !parse_i32(a2, &thr)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_selective_blur(doc, rad, aim_clamp_u8(thr))) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "MEDIAN")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t rad = 0, thr = 0;
        if (!parse_i32(a1, &rad)) return AIM_SCRIPT_ERROR;
        if (a2[0] && !parse_i32(a2, &thr)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_median_denoise(doc, rad, aim_clamp_u8(thr))) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SHARPEN")) {
        next_token(p, a1, sizeof(a1));
        int32_t pct = 60;
        if (a1[0] && !parse_i32(a1, &pct)) return AIM_SCRIPT_ERROR;
        if (pct < 10) pct = 60;
        if (!aim_filter_sharpen(doc, pct)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    /* ---- Distort, Stylize & Render Filters (Module 1.2) ---- */
    if (cmd_eq(verb, "TWIRL")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t deg = 0, px = 0, py = 0;
        if (!parse_i32(a1, &deg)) return AIM_SCRIPT_ERROR;
        bool ok;
        if (a2[0]) {
            if (!parse_i32(a2, &px) || !parse_i32(a3, &py)) return AIM_SCRIPT_ERROR;
            ok = aim_filter_twirl_at(doc, deg, px, py);
        } else {
            ok = aim_filter_twirl(doc, deg);
        }
        if (!ok) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "WAVE")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t amp = 0, wl = 0;
        if (!parse_i32(a1, &amp) || !parse_i32(a2, &wl)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_wave(doc, amp, wl)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "PINCH")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t pct = 0, px = 0, py = 0;
        if (!parse_i32(a1, &pct)) return AIM_SCRIPT_ERROR;
        bool ok;
        if (a2[0]) {
            if (!parse_i32(a2, &px) || !parse_i32(a3, &py)) return AIM_SCRIPT_ERROR;
            ok = aim_filter_pinch_at(doc, pct, px, py);
        } else {
            ok = aim_filter_pinch(doc, pct);
        }
        if (!ok) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "RIPPLE")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        int32_t amp = 0, wl = 0, px = 0, py = 0;
        if (!parse_i32(a1, &amp) || !parse_i32(a2, &wl)) return AIM_SCRIPT_ERROR;
        bool ok;
        if (a3[0]) {
            if (!parse_i32(a3, &px) || !parse_i32(a4, &py)) return AIM_SCRIPT_ERROR;
            ok = aim_filter_ripple_at(doc, amp, wl, px, py);
        } else {
            ok = aim_filter_ripple(doc, amp, wl);
        }
        if (!ok) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SHEAR")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        int32_t sx = 0, sy = 0, px = 0, py = 0;
        if (!parse_i32(a1, &sx) || !parse_i32(a2, &sy)) return AIM_SCRIPT_ERROR;
        bool ok;
        if (a3[0]) {
            if (!parse_i32(a3, &px) || !parse_i32(a4, &py)) return AIM_SCRIPT_ERROR;
            ok = aim_filter_shear_at(doc, sx, sy, px, py);
        } else {
            ok = aim_filter_shear(doc, sx, sy);
        }
        if (!ok) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "CHROMATIC")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t str = 0, px = 0, py = 0;
        if (!parse_i32(a1, &str)) return AIM_SCRIPT_ERROR;
        bool ok;
        if (a2[0]) {
            if (!parse_i32(a2, &px) || !parse_i32(a3, &py)) return AIM_SCRIPT_ERROR;
            ok = aim_filter_chromatic_aberration_at(doc, str, px, py);
        } else {
            ok = aim_filter_chromatic_aberration(doc, str);
        }
        if (!ok) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "VIGNETTE")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        int32_t str = 0, soft = 50, px = 0, py = 0;
        if (!parse_i32(a1, &str)) return AIM_SCRIPT_ERROR;
        if (a2[0] && !parse_i32(a2, &soft)) return AIM_SCRIPT_ERROR;
        bool ok;
        if (a3[0]) {
            if (!parse_i32(a3, &px) || !parse_i32(a4, &py)) return AIM_SCRIPT_ERROR;
            ok = aim_filter_vignette_at(doc, str, soft, px, py);
        } else {
            ok = aim_filter_vignette(doc, str, soft);
        }
        if (!ok) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "HALFTONE")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t cell = 0, ang = 0, mode = 0;
        if (!parse_i32(a1, &cell) || !parse_i32(a2, &ang)) return AIM_SCRIPT_ERROR;
        if (a3[0]) {
            if (cmd_eq(a3, "BW") || cmd_eq(a3, "MONO") || cmd_eq(a3, "0")) mode = 0;
            else if (cmd_eq(a3, "COLOR") || cmd_eq(a3, "RGB") || cmd_eq(a3, "1")) mode = 1;
            else if (cmd_eq(a3, "BAYER") || cmd_eq(a3, "DITHER") || cmd_eq(a3, "2")) mode = 2;
            else return AIM_SCRIPT_ERROR;
        }
        if (!aim_filter_halftone(doc, cell, ang, mode)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "TILEOFFSET")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t ox = 0, oy = 0;
        if (!parse_i32(a1, &ox) || !parse_i32(a2, &oy)) return AIM_SCRIPT_ERROR;
        bool wrap = true;
        if (a3[0]) {
            if (cmd_eq(a3, "WRAP")) wrap = true;
            else if (cmd_eq(a3, "CLEAR") || cmd_eq(a3, "NOWRAP")) wrap = false;
            else if (!parse_bool_flag(a3, &wrap)) return AIM_SCRIPT_ERROR;
        }
        if (!aim_filter_tile_offset(doc, ox, oy, wrap)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "CLOUDS")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        int32_t scale = 0, octaves = 0, seed = 1, mode = 0;
        if (!parse_i32(a1, &scale) || !parse_i32(a2, &octaves)) return AIM_SCRIPT_ERROR;
        const char *mode_tok = a4;
        if (a3[0]) {
            if (!parse_i32(a3, &seed)) {
                /* Allow omitting seed: CLOUDS <scale> <octaves> <CLOUDS|PLASMA|MARBLE> */
                seed = 1;
                mode_tok = a3;
            }
        }
        if (mode_tok[0]) {
            if (cmd_eq(mode_tok, "CLOUDS") || cmd_eq(mode_tok, "0")) mode = 0;
            else if (cmd_eq(mode_tok, "PLASMA") || cmd_eq(mode_tok, "1")) mode = 1;
            else if (cmd_eq(mode_tok, "MARBLE") || cmd_eq(mode_tok, "2")) mode = 2;
            else return AIM_SCRIPT_ERROR;
        }
        if (!aim_filter_clouds(doc, scale, octaves, seed, ed->fg_color, ed->bg_color, mode)) {
            return AIM_SCRIPT_ERROR;
        }
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "OILPAINT")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t rad = 0, lvls = 0;
        if (!parse_i32(a1, &rad) || !parse_i32(a2, &lvls)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_oil_paint(doc, rad, lvls)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "LENSFLARE")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        int32_t px = 0, py = 0, rad = 40, inten = 100;
        if (!parse_i32(a1, &px) || !parse_i32(a2, &py)) return AIM_SCRIPT_ERROR;
        if (a3[0] && !parse_i32(a3, &rad)) return AIM_SCRIPT_ERROR;
        if (a4[0] && !parse_i32(a4, &inten)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_lens_flare_at(doc, px, py, rad, inten)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "DROPSHADOW")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        p = next_token(p, a4, sizeof(a4));
        int32_t ox = 0, oy = 0, blur_fp8 = 0, opac = 0;
        if (!parse_i32(a1, &ox) || !parse_i32(a2, &oy) ||
            !parse_fp8(a3, &blur_fp8) || !parse_i32(a4, &opac)) {
            return AIM_SCRIPT_ERROR;
        }
        int32_t sr = 0, sg = 0, sb = 0;
        bool new_layer = true;
        char t1[32], t2[32], t3[32], t4[32];
        p = next_token(p, t1, sizeof(t1));
        if (t1[0]) {
            if (cmd_eq(t1, "NEWLAYER")) {
                new_layer = true;
            } else if (cmd_eq(t1, "INPLACE")) {
                new_layer = false;
            } else {
                p = next_token(p, t2, sizeof(t2));
                p = next_token(p, t3, sizeof(t3));
                next_token(p, t4, sizeof(t4));
                if (!parse_i32(t1, &sr) || !parse_i32(t2, &sg) || !parse_i32(t3, &sb)) {
                    return AIM_SCRIPT_ERROR;
                }
                if (t4[0]) {
                    if (cmd_eq(t4, "NEWLAYER")) new_layer = true;
                    else if (cmd_eq(t4, "INPLACE")) new_layer = false;
                    else if (!parse_bool_flag(t4, &new_layer)) return AIM_SCRIPT_ERROR;
                }
            }
        }
        if (!aim_filter_drop_shadow(doc, ox, oy, blur_fp8, aim_clamp_u8(opac),
                                    aim_rgba(aim_clamp_u8(sr), aim_clamp_u8(sg), aim_clamp_u8(sb), 255),
                                    new_layer)) {
            return AIM_SCRIPT_ERROR;
        }
        script_note_ui(ctx, new_layer ? (AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW)
                                      : AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "BEVEL")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        int32_t w = 0, depth = 0, ang = 135, style = 0;
        if (!parse_i32(a1, &w) || !parse_i32(a2, &depth)) return AIM_SCRIPT_ERROR;
        const char *st_tok = a4;
        if (a3[0]) {
            if (!parse_i32(a3, &ang)) {
                ang = 135;
                st_tok = a3;
            }
        }
        if (st_tok[0]) {
            if (cmd_eq(st_tok, "INNER") || cmd_eq(st_tok, "0")) style = 0;
            else if (cmd_eq(st_tok, "OUTER") || cmd_eq(st_tok, "1")) style = 1;
            else if (cmd_eq(st_tok, "EMBOSS") || cmd_eq(st_tok, "2")) style = 2;
            else return AIM_SCRIPT_ERROR;
        }
        if (!aim_filter_bevel_chamfer(doc, w, depth, ang, style)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "EDGEDETECT")) {
        if (!aim_filter_edge_detect(doc)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "EMBOSS")) {
        if (!aim_filter_emboss(doc)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GRAYSCALE")) {
        if (!aim_filter_grayscale(doc)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "INVERT")) {
        if (!aim_filter_invert(doc)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "NOISE")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t s = 24;
        if (a1[0] && !parse_i32(a1, &s)) return AIM_SCRIPT_ERROR;
        if (s < 1) s = 24;
        bool mono = false, gauss = false;
        const char *flags[2] = { a2, a3 };
        for (int i = 0; i < 2; i++) {
            if (!flags[i][0]) continue;
            if (cmd_eq(flags[i], "MONO") || cmd_eq(flags[i], "MONOCHROME")) mono = true;
            else if (cmd_eq(flags[i], "GAUSS") || cmd_eq(flags[i], "GAUSSIAN")) gauss = true;
            else if (cmd_eq(flags[i], "COLOR")) mono = false;
            else if (cmd_eq(flags[i], "UNIFORM")) gauss = false;
            else return AIM_SCRIPT_ERROR;
        }
        if (!aim_filter_add_noise(doc, s, mono, gauss)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "PIXELATE")) {
        next_token(p, a1, sizeof(a1));
        int32_t bs = 8;
        if (a1[0] && !parse_i32(a1, &bs)) return AIM_SCRIPT_ERROR;
        if (bs < 2) bs = 8;
        if (!aim_filter_pixelate(doc, bs)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "COLORTOALPHA")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        p = next_token(p, a4, sizeof(a4));
        next_token(p, a5, sizeof(a5));
        int32_t r = 0, g = 0, b = 0;
        if (!parse_i32(a1, &r) || !parse_i32(a2, &g) || !parse_i32(a3, &b)) {
            return AIM_SCRIPT_ERROR;
        }
        int32_t t_th = 0, o_th = 255;
        if (a4[0] && !parse_i32(a4, &t_th)) return AIM_SCRIPT_ERROR;
        if (a5[0] && !parse_i32(a5, &o_th)) return AIM_SCRIPT_ERROR;
        if (!aim_filter_color_to_alpha(doc, aim_rgba(aim_clamp_u8(r), aim_clamp_u8(g), aim_clamp_u8(b), 255),
                                       aim_clamp_u8(t_th), aim_clamp_u8(o_th))) {
            return AIM_SCRIPT_ERROR;
        }
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    return AIM_SCRIPT_WARN;
}
