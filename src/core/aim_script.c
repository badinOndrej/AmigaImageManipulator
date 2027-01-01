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

    /* ---- Filters (existing baseline; expanded in 1.2) ---- */
    if (cmd_eq(verb, "BLUR")) {
        next_token(p, a1, sizeof(a1));
        int32_t rad = atoi(a1);
        if (rad < 1) rad = 2;
        aim_filter_gaussian_blur(doc, rad * 256);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SHARPEN")) {
        next_token(p, a1, sizeof(a1));
        int32_t pct = atoi(a1);
        if (pct < 10) pct = 60;
        aim_filter_sharpen(doc, pct);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GRAYSCALE")) {
        aim_filter_grayscale(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "INVERT")) {
        aim_filter_invert(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "NOISE")) {
        next_token(p, a1, sizeof(a1));
        int32_t s = atoi(a1);
        if (s < 1) s = 24;
        aim_filter_add_noise(doc, s, false, false);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "PIXELATE")) {
        next_token(p, a1, sizeof(a1));
        int32_t bs = atoi(a1);
        if (bs < 2) bs = 8;
        aim_filter_pixelate(doc, bs);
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
        int32_t t_th = a4[0] ? atoi(a4) : 0;
        int32_t o_th = a5[0] ? atoi(a5) : 255;
        aim_filter_color_to_alpha(doc, aim_rgba(aim_clamp_u8(r), aim_clamp_u8(g), aim_clamp_u8(b), 255),
                                  aim_clamp_u8(t_th), aim_clamp_u8(o_th));
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    return AIM_SCRIPT_WARN;
}
