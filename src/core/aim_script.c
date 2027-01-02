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
#include "aim_widgets.h"

#include <ctype.h>
#include <stdarg.h>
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

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static bool parse_hex_color(const char *tok, AimPixel *out) {
    if (!tok || tok[0] != '#') return false;
    const char *h = tok + 1;
    size_t len = strlen(h);
    if (len != 6 && len != 8) return false;
    uint8_t vals[4] = { 0, 0, 0, 255 };
    size_t pairs = len / 2;
    for (size_t i = 0; i < pairs; i++) {
        int hi = hex_nibble(h[i * 2]);
        int lo = hex_nibble(h[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        vals[i] = (uint8_t)((hi << 4) | lo);
    }
    if (out) *out = aim_rgba(vals[0], vals[1], vals[2], vals[3]);
    return true;
}

static bool parse_color_args(const char *p, AimPixel *out, const char **rest_out) {
    char t1[32], t2[32], t3[32], t4[32];
    const char *p1 = next_token(p, t1, sizeof(t1));
    if (!t1[0]) return false;
    if (t1[0] == '#') {
        if (!parse_hex_color(t1, out)) return false;
        if (rest_out) *rest_out = p1;
        return true;
    }
    const char *p2 = next_token(p1, t2, sizeof(t2));
    const char *p3 = next_token(p2, t3, sizeof(t3));
    int32_t r = 0, g = 0, b = 0, a = 255;
    if (!parse_i32(t1, &r) || !parse_i32(t2, &g) || !parse_i32(t3, &b)) return false;
    const char *p4 = next_token(p3, t4, sizeof(t4));
    if (t4[0] && parse_i32(t4, &a)) {
        if (rest_out) *rest_out = p4;
    } else {
        a = 255;
        if (rest_out) *rest_out = p3;
    }
    if (out) *out = aim_rgba(aim_clamp_u8(r), aim_clamp_u8(g), aim_clamp_u8(b), aim_clamp_u8(a));
    return true;
}

static bool parse_brush_shape(const char *tok, AimBrushShape *out) {
    if (!tok || !tok[0]) return false;
    if (cmd_eq(tok, "ROUND")       || cmd_eq(tok, "0")) { *out = AIM_BRUSH_ROUND; return true; }
    if (cmd_eq(tok, "CALLIGRAPHY") || cmd_eq(tok, "1")) { *out = AIM_BRUSH_CALLIGRAPHY; return true; }
    if (cmd_eq(tok, "SQUARE")      || cmd_eq(tok, "2")) { *out = AIM_BRUSH_SQUARE; return true; }
    if (cmd_eq(tok, "CHALK")       || cmd_eq(tok, "3")) { *out = AIM_BRUSH_CHALK; return true; }
    if (cmd_eq(tok, "STAR")        || cmd_eq(tok, "4")) { *out = AIM_BRUSH_STAR; return true; }
    if (cmd_eq(tok, "SPLATTER")    || cmd_eq(tok, "5")) { *out = AIM_BRUSH_SPLATTER; return true; }
    if (cmd_eq(tok, "CUSTOM")      || cmd_eq(tok, "6")) { *out = AIM_BRUSH_CUSTOM; return true; }
    return false;
}

static bool parse_text_align(const char *tok, AimTextAlign *out) {
    if (!tok || !tok[0]) return false;
    if (cmd_eq(tok, "LEFT")      || cmd_eq(tok, "L") || cmd_eq(tok, "0")) { *out = AIM_TEXT_ALIGN_LEFT; return true; }
    if (cmd_eq(tok, "CENTER")    || cmd_eq(tok, "C") || cmd_eq(tok, "1")) { *out = AIM_TEXT_ALIGN_CENTER; return true; }
    if (cmd_eq(tok, "RIGHT")     || cmd_eq(tok, "R") || cmd_eq(tok, "2")) { *out = AIM_TEXT_ALIGN_RIGHT; return true; }
    if (cmd_eq(tok, "JUSTIFY")   || cmd_eq(tok, "JUSTIFIED") || cmd_eq(tok, "J") || cmd_eq(tok, "3")) {
        *out = AIM_TEXT_ALIGN_JUSTIFY;
        return true;
    }
    return false;
}

static bool parse_blend_mode(const char *tok, AimBlendMode *out) {
    if (!tok || !tok[0]) return false;
    if (cmd_eq(tok, "NORMAL")      || cmd_eq(tok, "0"))  { *out = AIM_BLEND_NORMAL; return true; }
    if (cmd_eq(tok, "MULTIPLY")    || cmd_eq(tok, "1"))  { *out = AIM_BLEND_MULTIPLY; return true; }
    if (cmd_eq(tok, "SCREEN")      || cmd_eq(tok, "2"))  { *out = AIM_BLEND_SCREEN; return true; }
    if (cmd_eq(tok, "OVERLAY")     || cmd_eq(tok, "3"))  { *out = AIM_BLEND_OVERLAY; return true; }
    if (cmd_eq(tok, "DARKEN")      || cmd_eq(tok, "4"))  { *out = AIM_BLEND_DARKEN; return true; }
    if (cmd_eq(tok, "LIGHTEN")     || cmd_eq(tok, "5"))  { *out = AIM_BLEND_LIGHTEN; return true; }
    if (cmd_eq(tok, "ADD")         || cmd_eq(tok, "6"))  { *out = AIM_BLEND_ADD; return true; }
    if (cmd_eq(tok, "SUBTRACT")    || cmd_eq(tok, "7"))  { *out = AIM_BLEND_SUBTRACT; return true; }
    if (cmd_eq(tok, "DIFFERENCE")  || cmd_eq(tok, "8"))  { *out = AIM_BLEND_DIFFERENCE; return true; }
    if (cmd_eq(tok, "SOFTLIGHT")   || cmd_eq(tok, "SOFT_LIGHT")  || cmd_eq(tok, "9"))  { *out = AIM_BLEND_SOFT_LIGHT; return true; }
    if (cmd_eq(tok, "HARDLIGHT")   || cmd_eq(tok, "HARD_LIGHT")  || cmd_eq(tok, "10")) { *out = AIM_BLEND_HARD_LIGHT; return true; }
    if (cmd_eq(tok, "COLORDODGE")  || cmd_eq(tok, "COLOR_DODGE") || cmd_eq(tok, "11")) { *out = AIM_BLEND_COLOR_DODGE; return true; }
    if (cmd_eq(tok, "COLORBURN")   || cmd_eq(tok, "COLOR_BURN")  || cmd_eq(tok, "12")) { *out = AIM_BLEND_COLOR_BURN; return true; }
    if (cmd_eq(tok, "EXCLUSION")   || cmd_eq(tok, "13")) { *out = AIM_BLEND_EXCLUSION; return true; }
    if (cmd_eq(tok, "HUE")         || cmd_eq(tok, "14")) { *out = AIM_BLEND_HUE; return true; }
    if (cmd_eq(tok, "SATURATION")  || cmd_eq(tok, "15")) { *out = AIM_BLEND_SATURATION; return true; }
    if (cmd_eq(tok, "COLOR")       || cmd_eq(tok, "16")) { *out = AIM_BLEND_COLOR; return true; }
    if (cmd_eq(tok, "LUMINOSITY")  || cmd_eq(tok, "17")) { *out = AIM_BLEND_LUMINOSITY; return true; }
    return false;
}

static bool parse_sel_op(const char *tok, AimSelOp *out) {
    if (!tok || !tok[0]) return false;
    if (cmd_eq(tok, "REPLACE"))                              { *out = AIM_SEL_REPLACE; return true; }
    if (cmd_eq(tok, "ADD") || cmd_eq(tok, "UNION"))          { *out = AIM_SEL_ADD; return true; }
    if (cmd_eq(tok, "SUB") || cmd_eq(tok, "SUBTRACT"))       { *out = AIM_SEL_SUBTRACT; return true; }
    if (cmd_eq(tok, "INTERSECT") || cmd_eq(tok, "AND"))      { *out = AIM_SEL_INTERSECT; return true; }
    return false;
}

static bool parse_dither_mode(const char *tok, AimDitherMode *out) {
    if (!tok || !tok[0]) return false;
    if (cmd_eq(tok, "NONE")     || cmd_eq(tok, "0")) { *out = AIM_DITHER_NONE; return true; }
    if (cmd_eq(tok, "BAYER")    || cmd_eq(tok, "1")) { *out = AIM_DITHER_BAYER; return true; }
    if (cmd_eq(tok, "FLOYD")    || cmd_eq(tok, "FS") || cmd_eq(tok, "2")) { *out = AIM_DITHER_FLOYD; return true; }
    if (cmd_eq(tok, "ATKINSON") || cmd_eq(tok, "3")) { *out = AIM_DITHER_ATKINSON; return true; }
    return false;
}

static bool script_select_shape_op(AimDocument *doc, AimRect rect, bool ellipse, AimSelOp op) {
    if (!doc) return false;
    if (op == AIM_SEL_REPLACE) {
        if (ellipse) aim_doc_sel_ellipse(doc, rect);
        else         aim_doc_set_selection(doc, rect);
        return true;
    }
    if (!doc->has_selection || !doc->sel_mask) {
        if (op == AIM_SEL_ADD) {
            if (ellipse) aim_doc_sel_ellipse(doc, rect);
            else         aim_doc_set_selection(doc, rect);
        } else {
            aim_doc_clear_selection(doc);
        }
        return true;
    }
    size_t cnt = (size_t)doc->width * (size_t)doc->height;
    uint8_t *base = (uint8_t *)malloc(cnt);
    if (!base) return false;
    memcpy(base, doc->sel_mask, cnt);
    if (ellipse) aim_doc_sel_ellipse(doc, rect);
    else         aim_doc_set_selection(doc, rect);
    aim_doc_sel_combine(doc, base, op);
    free(base);
    return true;
}

/* Blend a single pixel onto layer at document coordinates (dx, dy) respecting selection mask */
static void script_paint_pixel_sel(AimDocument *doc, AimLayer *layer,
                                   int32_t dx, int32_t dy, AimPixel color) {
    uint8_t sel_a = aim_doc_sel_alpha_at(doc, dx, dy);
    if (sel_a == 0) return;
    uint32_t sa = ((uint32_t)color.a * (uint32_t)sel_a + 127U) / 255U;
    if (sa == 0U) return;
    if (sa == 255U) {
        aim_layer_set_pixel(layer, dx, dy, aim_rgba(color.r, color.g, color.b, 255));
        return;
    }
    AimPixel dst = aim_rgba(0, 0, 0, 0);
    if (!aim_layer_get_pixel(layer, dx, dy, &dst)) return;
    uint32_t inv = 255U - sa;
    uint32_t da = dst.a;
    uint32_t wd = (da * inv + 127U) / 255U;
    uint32_t oa = sa + wd;
    if (oa == 0U) return;
    uint8_t or_ = (uint8_t)((color.r * sa + dst.r * wd + oa / 2U) / oa);
    uint8_t og_ = (uint8_t)((color.g * sa + dst.g * wd + oa / 2U) / oa);
    uint8_t ob_ = (uint8_t)((color.b * sa + dst.b * wd + oa / 2U) / oa);
    uint8_t oa_ = oa > 255U ? 255 : (uint8_t)oa;
    aim_layer_set_pixel(layer, dx, dy, aim_rgba(or_, og_, ob_, oa_));
}

/* Scanline even-odd polygon fill (32-bit integer arithmetic, selection & alpha-lock aware) */
static bool script_fill_polygon(AimDocument *doc, const AimPoint *pts, int32_t npts, AimPixel color) {
    if (!doc || !pts || npts < 3) return false;
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return false;

    int32_t min_x = pts[0].x, max_x = pts[0].x;
    int32_t min_y = pts[0].y, max_y = pts[0].y;
    for (int32_t i = 1; i < npts; i++) {
        if (pts[i].x < min_x) min_x = pts[i].x;
        if (pts[i].x > max_x) max_x = pts[i].x;
        if (pts[i].y < min_y) min_y = pts[i].y;
        if (pts[i].y > max_y) max_y = pts[i].y;
    }

    AimRect bounds = aim_rect_make(min_x, min_y, max_x - min_x + 1, max_y - min_y + 1);
    AimRect clip = aim_rect_intersect(bounds, aim_doc_effective_clip(doc));
    AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
    clip = aim_rect_intersect(clip, lrect);
    if (aim_rect_empty(clip)) return true;

    int32_t *xs = (int32_t *)malloc((size_t)npts * sizeof(int32_t));
    if (!xs) return false;

    aim_doc_undo_begin_region(doc, doc->active_layer, clip, "Fill Polygon");
    for (int32_t y = clip.y; y < clip.y + clip.h; y++) {
        int32_t hits = 0;
        for (int32_t i = 0; i < npts; i++) {
            int32_t j = (i + 1 < npts) ? (i + 1) : 0;
            int32_t x0 = pts[i].x, y0 = pts[i].y;
            int32_t x1 = pts[j].x, y1 = pts[j].y;
            if ((y0 <= y && y1 > y) || (y1 <= y && y0 > y)) {
                int32_t ix = x0 + ((y - y0) * (x1 - x0)) / (y1 - y0);
                xs[hits++] = ix;
            }
        }
        /* Insertion sort X intersections */
        for (int32_t a = 1; a < hits; a++) {
            int32_t key = xs[a];
            int32_t b = a - 1;
            while (b >= 0 && xs[b] > key) {
                xs[b + 1] = xs[b];
                b--;
            }
            xs[b + 1] = key;
        }
        for (int32_t k = 0; k + 1 < hits; k += 2) {
            int32_t sx = xs[k];
            int32_t ex = xs[k + 1];
            if (sx < clip.x) sx = clip.x;
            if (ex >= clip.x + clip.w) ex = clip.x + clip.w - 1;
            for (int32_t x = sx; x <= ex; x++) {
                script_paint_pixel_sel(doc, layer, x, y, color);
            }
        }
    }
    free(xs);
    aim_doc_undo_commit(doc);
    doc->modified = true;
    aim_doc_mark_dirty(doc, clip);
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
        case AIM_BLEND_COLOR_BURN:  return "COLORBURN";
        case AIM_BLEND_EXCLUSION:   return "EXCLUSION";
        case AIM_BLEND_HUE:         return "HUE";
        case AIM_BLEND_SATURATION:  return "SATURATION";
        case AIM_BLEND_COLOR:       return "COLOR";
        case AIM_BLEND_LUMINOSITY:  return "LUMINOSITY";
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

    /* ---- Drawing State Commands (Module 1.3; document-independent) ---- */
    if (cmd_eq(verb, "SETFG")) {
        AimPixel col;
        if (!parse_color_args(p, &col, NULL)) return AIM_SCRIPT_ERROR;
        ed->fg_color = col;
        aim_rgb_to_hsv(col, &ed->fg_hue, &ed->fg_sat, &ed->fg_val);
        script_note_ui(ctx, AIM_SCRIPT_UI_COLOR);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SETBG")) {
        AimPixel col;
        if (!parse_color_args(p, &col, NULL)) return AIM_SCRIPT_ERROR;
        ed->bg_color = col;
        script_note_ui(ctx, AIM_SCRIPT_UI_COLOR);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SETBRUSH")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        p = next_token(p, a4, sizeof(a4));
        p = next_token(p, a5, sizeof(a5));
        char a6[32], flag_tok[32];
        p = next_token(p, a6, sizeof(a6));

        int32_t diam = 0;
        if (!parse_i32(a1, &diam)) return AIM_SCRIPT_ERROR;
        if (diam < 1) diam = 1;
        if (diam > 128) diam = 128;

        int32_t hard = ed->brush.hardness;
        int32_t opac = ed->brush.opacity;
        AimBrushShape shape = ed->brush.shape;
        int32_t spacing = ed->brush.spacing_pct;
        int32_t rot = ed->brush.rotation_deg;
        bool pp = ed->brush.pixel_perfect;
        bool pd = ed->brush.pattern_dither;

        if (a2[0] && !parse_i32(a2, &hard)) return AIM_SCRIPT_ERROR;
        if (a3[0] && !parse_i32(a3, &opac)) return AIM_SCRIPT_ERROR;
        if (a4[0] && !parse_brush_shape(a4, &shape)) return AIM_SCRIPT_ERROR;
        if (a5[0] && !parse_i32(a5, &spacing)) return AIM_SCRIPT_ERROR;
        if (a6[0] && !parse_i32(a6, &rot)) return AIM_SCRIPT_ERROR;

        while ((p = next_token(p, flag_tok, sizeof(flag_tok))), flag_tok[0]) {
            if (cmd_eq(flag_tok, "PIXELPERFECT"))        pp = true;
            else if (cmd_eq(flag_tok, "NOPIXELPERFECT")) pp = false;
            else if (cmd_eq(flag_tok, "DITHER"))         pd = true;
            else if (cmd_eq(flag_tok, "NODITHER"))       pd = false;
            else return AIM_SCRIPT_ERROR;
        }

        if (spacing < 10) spacing = 10;
        if (spacing > 200) spacing = 200;
        rot = rot % 360;
        if (rot < 0) rot += 360;

        ed->brush.diameter       = diam;
        ed->brush.hardness       = aim_clamp_u8(hard);
        ed->brush.opacity        = aim_clamp_u8(opac);
        ed->brush.shape          = shape;
        ed->brush.spacing_pct    = spacing;
        ed->brush.rotation_deg   = rot;
        ed->brush.pixel_perfect  = pp;
        ed->brush.pattern_dither = pd;
        script_note_ui(ctx, AIM_SCRIPT_UI_TOOLS);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "LOADBRUSH")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        if (!a1[0]) return AIM_SCRIPT_ERROR;
        bool ok;
        if (a2[0]) {
            int32_t idx = 0;
            if (!parse_i32(a2, &idx) || idx < 0) return AIM_SCRIPT_ERROR;
            ok = aim_brush_load_abr_index(&ed->brush, a1, idx);
        } else {
            ok = aim_brush_load_tip_file(&ed->brush, a1);
        }
        if (!ok) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_TOOLS);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SETFONT")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t fsz = 0;
        if (!a1[0] || !parse_i32(a2, &fsz)) return AIM_SCRIPT_ERROR;
        if (fsz < 6) fsz = 6;
        if (fsz > 128) fsz = 128;
        AimTextAlign align = ed->text_align;
        if (a3[0] && !parse_text_align(a3, &align)) return AIM_SCRIPT_ERROR;

        snprintf(ed->font_name, sizeof(ed->font_name), "%.47s", a1);
        ed->font_size  = fsz;
        ed->text_align = align;
        script_note_ui(ctx, AIM_SCRIPT_UI_TOOLS);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SETTEXTSTYLE")) {
        /* SETTEXTSTYLE [NORMAL|BOLD|ITALIC|UNDERLINE|OUTLINE] [LEADING pct] [TRACKING px] [OUTLINEWIDTH px] */
        bool saw_flag = false;
        uint8_t new_style = 0;
        bool clear_style = false;
        for (;;) {
            p = next_token(p, a1, sizeof(a1));
            if (!a1[0]) break;
            if (cmd_eq(a1, "NORMAL") || cmd_eq(a1, "NONE")) { clear_style = true; saw_flag = true; new_style = 0; }
            else if (cmd_eq(a1, "BOLD"))      { new_style |= AIM_TEXT_STYLE_BOLD; saw_flag = true; }
            else if (cmd_eq(a1, "ITALIC"))    { new_style |= AIM_TEXT_STYLE_ITALIC; saw_flag = true; }
            else if (cmd_eq(a1, "UNDERLINE")) { new_style |= AIM_TEXT_STYLE_UNDERLINE; saw_flag = true; }
            else if (cmd_eq(a1, "OUTLINE"))   { new_style |= AIM_TEXT_STYLE_OUTLINE; saw_flag = true; }
            else if (cmd_eq(a1, "LEADING")) {
                p = next_token(p, a2, sizeof(a2));
                int32_t lv = 120;
                if (!parse_i32(a2, &lv)) return AIM_SCRIPT_ERROR;
                if (lv < 60) lv = 60;
                if (lv > 300) lv = 300;
                ed->text_line_spacing = lv;
            } else if (cmd_eq(a1, "TRACKING")) {
                p = next_token(p, a2, sizeof(a2));
                int32_t tv = 0;
                if (!parse_i32(a2, &tv)) return AIM_SCRIPT_ERROR;
                if (tv < -4) tv = -4;
                if (tv > 32) tv = 32;
                ed->text_letter_spacing = tv;
            } else if (cmd_eq(a1, "OUTLINEWIDTH")) {
                p = next_token(p, a2, sizeof(a2));
                int32_t ow = 1;
                if (!parse_i32(a2, &ow)) return AIM_SCRIPT_ERROR;
                if (ow < 1) ow = 1;
                if (ow > 8) ow = 8;
                ed->text_outline_width = (uint8_t)ow;
            } else {
                return AIM_SCRIPT_ERROR;
            }
        }
        if (saw_flag || clear_style) ed->text_style = new_style;
        script_note_ui(ctx, AIM_SCRIPT_UI_TOOLS);
        return AIM_SCRIPT_OK;
    }

    /* ---- Export Options Configuration (Module 1.4; document-independent) ---- */
    if (cmd_eq(verb, "SETEXPORTOPT")) {
        if (!ctx->export_opts) return AIM_SCRIPT_ERROR;
        AimExportOptions *opt = ctx->export_opts;
        p = next_token(p, a1, sizeof(a1));
        if (!a1[0]) return AIM_SCRIPT_ERROR;

        if (cmd_eq(a1, "RESET") || cmd_eq(a1, "DEFAULTS")) {
            aim_export_options_defaults(opt);
            return AIM_SCRIPT_OK;
        }

        const char *val_p = p;
        next_token(p, a2, sizeof(a2));
        if (!a2[0]) return AIM_SCRIPT_ERROR;

        int32_t iv = 0;
        bool bv = false;
        if (cmd_eq(a1, "JPG_QUALITY") || cmd_eq(a1, "JPEG_QUALITY") || cmd_eq(a1, "QUALITY")) {
            if (!parse_i32(a2, &iv) || iv < 1 || iv > 100) return AIM_SCRIPT_ERROR;
            opt->jpg_quality = iv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "JPG_SUB420") || cmd_eq(a1, "JPEG_SUB420") || cmd_eq(a1, "SUB420")) {
            if (!parse_bool_flag(a2, &bv)) return AIM_SCRIPT_ERROR;
            opt->jpg_sub420 = bv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "JPG_GRAYSCALE") || cmd_eq(a1, "JPEG_GRAYSCALE") || cmd_eq(a1, "GRAYSCALE")) {
            if (!parse_bool_flag(a2, &bv)) return AIM_SCRIPT_ERROR;
            opt->jpg_grayscale = bv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "JPG_MATTE") || cmd_eq(a1, "JPEG_MATTE") || cmd_eq(a1, "MATTE")) {
            AimPixel col;
            if (!parse_color_args(val_p, &col, NULL)) return AIM_SCRIPT_ERROR;
            col.a = 255;
            opt->jpg_matte = col;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "PNG_LEVEL")) {
            if (cmd_eq(a2, "FAST"))          iv = 0;
            else if (cmd_eq(a2, "BALANCED")) iv = 1;
            else if (cmd_eq(a2, "BEST"))     iv = 2;
            else if (!parse_i32(a2, &iv) || iv < 0 || iv > 2) return AIM_SCRIPT_ERROR;
            opt->png_level = iv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "PNG_MODE") || cmd_eq(a1, "PNG_COLOR_MODE")) {
            if (cmd_eq(a2, "RGBA") || cmd_eq(a2, "RGBA32"))                iv = 0;
            else if (cmd_eq(a2, "RGB") || cmd_eq(a2, "RGB24"))             iv = 1;
            else if (cmd_eq(a2, "GRAY") || cmd_eq(a2, "GRAYSCALE"))        iv = 2;
            else if (cmd_eq(a2, "INDEXED") || cmd_eq(a2, "PNG8"))          iv = 3;
            else if (!parse_i32(a2, &iv) || iv < 0 || iv > 3) return AIM_SCRIPT_ERROR;
            opt->png_color_mode = iv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "PNG_FILTER")) {
            if (cmd_eq(a2, "NONE"))          iv = 0;
            else if (cmd_eq(a2, "SUB"))      iv = 1;
            else if (cmd_eq(a2, "UP"))       iv = 2;
            else if (cmd_eq(a2, "PAETH"))    iv = 3;
            else if (cmd_eq(a2, "ADAPTIVE")) iv = 4;
            else if (!parse_i32(a2, &iv) || iv < 0 || iv > 4) return AIM_SCRIPT_ERROR;
            opt->png_filter = iv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "TIFF_COMP")) {
            if (cmd_eq(a2, "NONE") || cmd_eq(a2, "UNCOMPRESSED"))  iv = 0;
            else if (cmd_eq(a2, "PACKBITS") || cmd_eq(a2, "RLE"))  iv = 1;
            else if (cmd_eq(a2, "DEFLATE") || cmd_eq(a2, "ZLIB"))  iv = 2;
            else if (!parse_i32(a2, &iv) || iv < 0 || iv > 2) return AIM_SCRIPT_ERROR;
            opt->tiff_comp = iv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "TIFF_RGBA")) {
            if (cmd_eq(a2, "RGBA") || cmd_eq(a2, "RGBA32")) bv = true;
            else if (cmd_eq(a2, "RGB") || cmd_eq(a2, "RGB24")) bv = false;
            else if (!parse_bool_flag(a2, &bv)) return AIM_SCRIPT_ERROR;
            opt->tiff_rgba = bv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "TIFF_BIGENDIAN") || cmd_eq(a1, "TIFF_ENDIAN")) {
            if (cmd_eq(a2, "BE") || cmd_eq(a2, "BIG") || cmd_eq(a2, "MM")) bv = true;
            else if (cmd_eq(a2, "LE") || cmd_eq(a2, "LITTLE") || cmd_eq(a2, "II")) bv = false;
            else if (!parse_bool_flag(a2, &bv)) return AIM_SCRIPT_ERROR;
            opt->tiff_big_endian = bv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "COLORS") || cmd_eq(a1, "IDX_COLORS")) {
            if (!parse_i32(a2, &iv) || iv < 2 || iv > 256) return AIM_SCRIPT_ERROR;
            opt->idx_colors = iv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "DITHER") || cmd_eq(a1, "DITHER_MODE")) {
            AimDitherMode dm = AIM_DITHER_NONE;
            if (!parse_dither_mode(a2, &dm)) return AIM_SCRIPT_ERROR;
            opt->dither_mode = dm;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "GIF_TRANSPARENT") || cmd_eq(a1, "TRANSPARENT")) {
            if (!parse_bool_flag(a2, &bv)) return AIM_SCRIPT_ERROR;
            opt->gif_transparent = bv;
            return AIM_SCRIPT_OK;
        }
        if (cmd_eq(a1, "GIF_INTERLACED") || cmd_eq(a1, "INTERLACED")) {
            if (!parse_bool_flag(a2, &bv)) return AIM_SCRIPT_ERROR;
            opt->gif_interlaced = bv;
            return AIM_SCRIPT_OK;
        }
        return AIM_SCRIPT_ERROR;
    }

    if (cmd_eq(verb, "GETEXPORTOPT")) {
        if (!ctx->export_opts) return AIM_SCRIPT_ERROR;
        const AimExportOptions *opt = ctx->export_opts;
        next_token(p, a1, sizeof(a1));
        if (!a1[0]) return AIM_SCRIPT_ERROR;
        if (!res_buf || res_sz == 0) return AIM_SCRIPT_OK;
        if (cmd_eq(a1, "JPG_QUALITY") || cmd_eq(a1, "JPEG_QUALITY") || cmd_eq(a1, "QUALITY"))
            snprintf(res_buf, res_sz, "%ld", (long)opt->jpg_quality);
        else if (cmd_eq(a1, "JPG_SUB420") || cmd_eq(a1, "JPEG_SUB420") || cmd_eq(a1, "SUB420"))
            snprintf(res_buf, res_sz, "%d", opt->jpg_sub420 ? 1 : 0);
        else if (cmd_eq(a1, "JPG_GRAYSCALE") || cmd_eq(a1, "JPEG_GRAYSCALE") || cmd_eq(a1, "GRAYSCALE"))
            snprintf(res_buf, res_sz, "%d", opt->jpg_grayscale ? 1 : 0);
        else if (cmd_eq(a1, "JPG_MATTE") || cmd_eq(a1, "JPEG_MATTE") || cmd_eq(a1, "MATTE"))
            snprintf(res_buf, res_sz, "%u %u %u", (unsigned)opt->jpg_matte.r,
                     (unsigned)opt->jpg_matte.g, (unsigned)opt->jpg_matte.b);
        else if (cmd_eq(a1, "PNG_LEVEL"))
            snprintf(res_buf, res_sz, "%ld", (long)opt->png_level);
        else if (cmd_eq(a1, "PNG_MODE") || cmd_eq(a1, "PNG_COLOR_MODE"))
            snprintf(res_buf, res_sz, "%ld", (long)opt->png_color_mode);
        else if (cmd_eq(a1, "PNG_FILTER"))
            snprintf(res_buf, res_sz, "%ld", (long)opt->png_filter);
        else if (cmd_eq(a1, "TIFF_COMP"))
            snprintf(res_buf, res_sz, "%ld", (long)opt->tiff_comp);
        else if (cmd_eq(a1, "TIFF_RGBA"))
            snprintf(res_buf, res_sz, "%d", opt->tiff_rgba ? 1 : 0);
        else if (cmd_eq(a1, "TIFF_BIGENDIAN") || cmd_eq(a1, "TIFF_ENDIAN"))
            snprintf(res_buf, res_sz, "%d", opt->tiff_big_endian ? 1 : 0);
        else if (cmd_eq(a1, "COLORS") || cmd_eq(a1, "IDX_COLORS"))
            snprintf(res_buf, res_sz, "%ld", (long)opt->idx_colors);
        else if (cmd_eq(a1, "DITHER") || cmd_eq(a1, "DITHER_MODE")) {
            static const char *dnames[4] = { "NONE", "BAYER", "FLOYD", "ATKINSON" };
            int idx = (int)opt->dither_mode;
            if (idx < 0 || idx > 3) idx = 0;
            snprintf(res_buf, res_sz, "%s", dnames[idx]);
        }
        else if (cmd_eq(a1, "GIF_TRANSPARENT") || cmd_eq(a1, "TRANSPARENT"))
            snprintf(res_buf, res_sz, "%d", opt->gif_transparent ? 1 : 0);
        else if (cmd_eq(a1, "GIF_INTERLACED") || cmd_eq(a1, "INTERLACED"))
            snprintf(res_buf, res_sz, "%d", opt->gif_interlaced ? 1 : 0);
        else
            return AIM_SCRIPT_ERROR;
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
        else if (cmd_eq(a1, "INFO") || cmd_eq(a1, "ICON"))          fmt = AIM_FMT_INFO;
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

    /* ---- Paint, Vector & Typography Primitives (Module 1.3) ---- */
    if (cmd_eq(verb, "PLOT")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t x = 0, y = 0;
        if (!parse_i32(a1, &x) || !parse_i32(a2, &y)) return AIM_SCRIPT_ERROR;
        AimLayer *layer = aim_doc_active_layer(doc);
        if (!layer || layer->locked) return AIM_SCRIPT_ERROR;
        if (x >= 0 && y >= 0 && x < doc->width && y < doc->height) {
            AimRect r1 = aim_rect_make(x, y, 1, 1);
            if (!ctx->batch_mode) {
                aim_doc_undo_begin_region(doc, doc->active_layer, r1, "Plot Pixel");
            }
            script_paint_pixel_sel(doc, layer, x, y, ed->fg_color);
            if (!ctx->batch_mode) {
                aim_doc_undo_commit(doc);
            }
            doc->modified = true;
            aim_doc_mark_dirty(doc, r1);
            script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        }
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "DAB") || cmd_eq(verb, "ERASEDAB")) {
        bool erase = cmd_eq(verb, "ERASEDAB");
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t x = 0, y = 0;
        if (!parse_i32(a1, &x) || !parse_i32(a2, &y)) return AIM_SCRIPT_ERROR;
        AimLayer *layer = aim_doc_active_layer(doc);
        if (!layer || layer->locked) return AIM_SCRIPT_ERROR;
        aim_doc_undo_begin_lazy_region(doc, doc->active_layer, erase ? "Erase Dab" : "Brush Dab");
        aim_tool_stamp_dab(doc, &ed->brush, x, y, ed->fg_color, erase);
        aim_doc_undo_commit(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "LINE") || cmd_eq(verb, "ERASELINE")) {
        bool erase = cmd_eq(verb, "ERASELINE");
        int32_t c[4];
        if (!parse_i32_list(p, c, 4, NULL)) return AIM_SCRIPT_ERROR;
        AimLayer *layer = aim_doc_active_layer(doc);
        if (!layer || layer->locked) return AIM_SCRIPT_ERROR;
        aim_doc_undo_begin_lazy_region(doc, doc->active_layer, erase ? "Erase Line" : "Brush Line");
        aim_tool_stroke_line(doc, &ed->brush, c[0], c[1], c[2], c[3], ed->fg_color, erase);
        aim_doc_undo_commit(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "POLYLINE") || cmd_eq(verb, "POLYGON")) {
        bool is_poly = cmd_eq(verb, "POLYGON");
        bool filled = is_poly;
        int32_t cap = 32, npts = 0;
        AimPoint *pts = (AimPoint *)malloc((size_t)cap * sizeof(AimPoint));
        if (!pts) return AIM_SCRIPT_ERROR;

        char tx[32], ty[32];
        const char *q = p;
        bool parse_ok = true;
        while (true) {
            q = next_token(q, tx, sizeof(tx));
            if (!tx[0]) break;
            if (is_poly && (cmd_eq(tx, "FILL") || cmd_eq(tx, "FILLED"))) {
                filled = true;
                break;
            }
            if (is_poly && (cmd_eq(tx, "STROKE") || cmd_eq(tx, "OUTLINE"))) {
                filled = false;
                break;
            }
            q = next_token(q, ty, sizeof(ty));
            int32_t vx = 0, vy = 0;
            if (!parse_i32(tx, &vx) || !parse_i32(ty, &vy)) {
                parse_ok = false;
                break;
            }
            if (npts >= cap) {
                int32_t ncap = cap * 2;
                if (ncap > 2048) { parse_ok = false; break; }
                AimPoint *np = (AimPoint *)realloc(pts, (size_t)ncap * sizeof(AimPoint));
                if (!np) { parse_ok = false; break; }
                pts = np;
                cap = ncap;
            }
            pts[npts].x = vx;
            pts[npts].y = vy;
            npts++;
        }

        if (!parse_ok || npts < (is_poly ? 3 : 2)) {
            free(pts);
            return AIM_SCRIPT_ERROR;
        }

        AimLayer *layer = aim_doc_active_layer(doc);
        if (!layer || layer->locked) {
            free(pts);
            return AIM_SCRIPT_ERROR;
        }

        bool ok = true;
        if (is_poly && filled) {
            ok = script_fill_polygon(doc, pts, npts, ed->fg_color);
        } else {
            aim_doc_undo_begin_lazy_region(doc, doc->active_layer, is_poly ? "Stroke Polygon" : "Polyline");
            for (int32_t i = 0; i + 1 < npts; i++) {
                aim_tool_stroke_line(doc, &ed->brush,
                                     pts[i].x, pts[i].y, pts[i + 1].x, pts[i + 1].y,
                                     ed->fg_color, false);
            }
            if (is_poly) {
                aim_tool_stroke_line(doc, &ed->brush,
                                     pts[npts - 1].x, pts[npts - 1].y, pts[0].x, pts[0].y,
                                     ed->fg_color, false);
            }
            aim_doc_undo_commit(doc);
        }
        free(pts);
        if (!ok) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "RECT") || cmd_eq(verb, "ELLIPSE")) {
        bool is_ellipse = cmd_eq(verb, "ELLIPSE");
        int32_t c[4];
        const char *rest = p;
        if (!parse_i32_list(p, c, 4, &rest)) return AIM_SCRIPT_ERROR;
        if (c[2] <= 0 || c[3] <= 0) return AIM_SCRIPT_ERROR;
        rest = next_token(rest, a1, sizeof(a1));
        next_token(rest, a2, sizeof(a2));

        bool filled = true;
        int32_t border_px = (ed->shape_border > 0) ? ed->shape_border : 2;
        if (a1[0]) {
            if (cmd_eq(a1, "FILL") || cmd_eq(a1, "FILLED")) {
                filled = true;
            } else if (cmd_eq(a1, "OUTLINE") || cmd_eq(a1, "STROKE")) {
                filled = false;
                if (a2[0] && (!parse_i32(a2, &border_px) || border_px < 1)) return AIM_SCRIPT_ERROR;
            } else {
                return AIM_SCRIPT_ERROR;
            }
        }

        AimLayer *layer = aim_doc_active_layer(doc);
        if (!layer || layer->locked) return AIM_SCRIPT_ERROR;
        AimRect r = aim_rect_make(c[0], c[1], c[2], c[3]);
        aim_doc_undo_begin_region(doc, doc->active_layer, r, is_ellipse ? "Ellipse" : "Rectangle");
        if (is_ellipse) {
            aim_tool_draw_ellipse_shape(doc, r, ed->fg_color, filled, border_px);
        } else {
            aim_tool_draw_rect_shape(doc, r, ed->fg_color, filled, border_px);
        }
        aim_doc_undo_commit(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "FLOODFILL")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t x = 0, y = 0, tol = ed->fill_tolerance;
        if (!parse_i32(a1, &x) || !parse_i32(a2, &y)) return AIM_SCRIPT_ERROR;
        if (a3[0] && !parse_i32(a3, &tol)) return AIM_SCRIPT_ERROR;
        AimLayer *layer = aim_doc_active_layer(doc);
        if (!layer || layer->locked) return AIM_SCRIPT_ERROR;
        aim_doc_undo_begin_region(doc, doc->active_layer,
                                  aim_rect_make(0, 0, doc->width, doc->height), "Flood Fill");
        aim_tool_flood_fill(doc, x, y, ed->fg_color, aim_clamp_u8(tol));
        aim_doc_undo_commit(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "GRADIENT")) {
        int32_t c[4];
        const char *rest = p;
        if (!parse_i32_list(p, c, 4, &rest)) return AIM_SCRIPT_ERROR;

        AimGradientType gtype = AIM_GRAD_LINEAR;
        AimGradientMode gmode = AIM_GRAD_FG_BG;
        int32_t preset_idx = -1;
        bool reverse = false;
        bool dither = false;

        char tok[32];
        while (true) {
            rest = next_token(rest, tok, sizeof(tok));
            if (!tok[0]) break;
            if (cmd_eq(tok, "LINEAR"))            gtype = AIM_GRAD_LINEAR;
            else if (cmd_eq(tok, "RADIAL"))       gtype = AIM_GRAD_RADIAL;
            else if (cmd_eq(tok, "REFLECTED"))    gtype = AIM_GRAD_REFLECTED;
            else if (cmd_eq(tok, "DIAMOND"))      gtype = AIM_GRAD_DIAMOND;
            else if (cmd_eq(tok, "FGBG"))         { gmode = AIM_GRAD_FG_BG; preset_idx = -1; }
            else if (cmd_eq(tok, "FGALPHA") || cmd_eq(tok, "FGTRANS")) { gmode = AIM_GRAD_FG_TRANSPARENT; preset_idx = -1; }
            else if (cmd_eq(tok, "PRESET")) {
                rest = next_token(rest, tok, sizeof(tok));
                if (!parse_i32(tok, &preset_idx) || preset_idx < 0 || preset_idx >= AIM_GRAD_PRESET_COUNT) {
                    return AIM_SCRIPT_ERROR;
                }
                gmode = AIM_GRAD_MULTI_STOP;
            }
            else if (cmd_eq(tok, "REVERSE") || cmd_eq(tok, "REV")) reverse = true;
            else if (cmd_eq(tok, "DITHER"))       dither = true;
            else return AIM_SCRIPT_ERROR;
        }

        AimLayer *layer = aim_doc_active_layer(doc);
        if (!layer || layer->locked) return AIM_SCRIPT_ERROR;

        AimRect clip = aim_doc_effective_clip(doc);
        aim_doc_undo_begin_region(doc, doc->active_layer, clip, "Gradient");
        if (preset_idx >= 0) {
            AimGradientRamp ramp;
            aim_grad_ramp_preset(&ramp, preset_idx, ed->fg_color, ed->bg_color);
            aim_tool_gradient_ramp(doc, c[0], c[1], c[2], c[3], &ramp, gtype, reverse, dither);
        } else {
            AimPixel c0 = reverse ? ed->bg_color : ed->fg_color;
            AimPixel c1 = reverse ? ed->fg_color : ed->bg_color;
            aim_tool_gradient(doc, c[0], c[1], c[2], c[3], c0, c1, gtype, gmode, dither);
        }
        aim_doc_undo_commit(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "TEXT")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        char txt[256];
        p = next_token(p, txt, sizeof(txt));
        p = next_token(p, a3, sizeof(a3));
        p = next_token(p, a4, sizeof(a4));
        next_token(p, a5, sizeof(a5));

        int32_t tx = 0, ty = 0;
        if (!parse_i32(a1, &tx) || !parse_i32(a2, &ty) || !txt[0]) return AIM_SCRIPT_ERROR;

        const char *fname = ed->font_name[0] ? ed->font_name : "topaz.font";
        int32_t fsz = ed->font_size > 0 ? ed->font_size : 16;
        AimTextAlign align = ed->text_align;

        if (a3[0]) {
            int32_t maybe_sz = 0;
            AimTextAlign maybe_al = align;
            if (parse_text_align(a3, &maybe_al)) {
                align = maybe_al;
            } else if (parse_i32(a3, &maybe_sz)) {
                fsz = maybe_sz;
                if (a4[0] && !parse_text_align(a4, &align)) return AIM_SCRIPT_ERROR;
            } else {
                fname = a3;
                if (a4[0]) {
                    if (!parse_i32(a4, &fsz)) return AIM_SCRIPT_ERROR;
                }
                if (a5[0]) {
                    if (!parse_text_align(a5, &align)) return AIM_SCRIPT_ERROR;
                }
            }
        }
        if (fsz < 6) fsz = 6;
        if (fsz > 128) fsz = 128;

        AimTextProps tp;
        aim_text_props_defaults(&tp);
        tp.text           = txt;
        tp.font_name      = fname;
        tp.font_size      = fsz;
        tp.color          = ed->fg_color;
        tp.align          = align;
        tp.line_spacing   = ed->text_line_spacing;
        tp.letter_spacing = ed->text_letter_spacing;
        tp.style_flags    = ed->text_style;
        tp.outline_width  = ed->text_outline_width;
        tp.outline_color  = ed->text_outline_color;
        int32_t new_idx = aim_text_render_layer_props(doc, &tp, tx, ty);
        if (new_idx < 0) return AIM_SCRIPT_ERROR;
        if (res_buf && res_sz > 0) {
            snprintf(res_buf, res_sz, "%ld", (long)new_idx);
        }
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "TEXTBOX")) {
        /* TEXTBOX x y w h "text" [font] [size] [align] */
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        p = next_token(p, a4, sizeof(a4));
        char txt[AIM_TEXT_MAX_LEN];
        p = next_token(p, txt, sizeof(txt));
        p = next_token(p, a5, sizeof(a5));
        char a6[64] = "", a7[64] = "";
        p = next_token(p, a6, sizeof(a6));
        next_token(p, a7, sizeof(a7));
        int32_t tx = 0, ty = 0, bw = 0, bh = 0;
        if (!parse_i32(a1, &tx) || !parse_i32(a2, &ty) ||
            !parse_i32(a3, &bw) || !parse_i32(a4, &bh) || bw <= 0) {
            return AIM_SCRIPT_ERROR;
        }
        const char *fname = ed->font_name[0] ? ed->font_name : "topaz.font";
        int32_t fsz = ed->font_size > 0 ? ed->font_size : 16;
        AimTextAlign align = ed->text_align;
        if (a5[0]) {
            AimTextAlign maybe_al = align;
            int32_t maybe_sz = 0;
            if (parse_text_align(a5, &maybe_al)) align = maybe_al;
            else if (parse_i32(a5, &maybe_sz)) {
                fsz = maybe_sz;
                if (a6[0] && !parse_text_align(a6, &align)) return AIM_SCRIPT_ERROR;
            } else {
                fname = a5;
                if (a6[0] && !parse_i32(a6, &fsz)) return AIM_SCRIPT_ERROR;
                if (a7[0] && !parse_text_align(a7, &align)) return AIM_SCRIPT_ERROR;
            }
        }
        if (fsz < 8) fsz = 8;
        if (fsz > 128) fsz = 128;
        AimTextProps tp;
        aim_text_props_defaults(&tp);
        tp.text           = txt;
        tp.font_name      = fname;
        tp.font_size      = fsz;
        tp.color          = ed->fg_color;
        tp.align          = align;
        tp.box_w          = bw;
        tp.box_h          = bh > 0 ? bh : 0;
        tp.line_spacing   = ed->text_line_spacing;
        tp.letter_spacing = ed->text_letter_spacing;
        tp.style_flags    = ed->text_style;
        tp.outline_width  = ed->text_outline_width;
        tp.outline_color  = ed->text_outline_color;
        int32_t new_idx = aim_text_render_layer_props(doc, &tp, tx, ty);
        if (new_idx < 0) return AIM_SCRIPT_ERROR;
        if (res_buf && res_sz > 0) snprintf(res_buf, res_sz, "%ld", (long)new_idx);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "FILLLAYER")) {
        AimPixel col = ed->fg_color;
        const char *trimmed = skip_ws(p);
        if (trimmed[0]) {
            if (!parse_color_args(trimmed, &col, NULL)) return AIM_SCRIPT_ERROR;
        }
        AimLayer *layer = aim_doc_active_layer(doc);
        if (!layer || layer->locked) return AIM_SCRIPT_ERROR;
        AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
        AimRect clip = aim_rect_intersect(lrect, aim_doc_effective_clip(doc));
        if (!aim_rect_empty(clip)) {
            aim_doc_undo_begin_region(doc, doc->active_layer, clip, "Fill Layer");
            for (int32_t y = clip.y; y < clip.y + clip.h; y++) {
                for (int32_t x = clip.x; x < clip.x + clip.w; x++) {
                    script_paint_pixel_sel(doc, layer, x, y, col);
                }
            }
            aim_doc_undo_commit(doc);
            doc->modified = true;
            aim_doc_mark_dirty(doc, clip);
            script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        }
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "CLEARLAYER")) {
        AimLayer *layer = aim_doc_active_layer(doc);
        if (!layer || layer->locked) return AIM_SCRIPT_ERROR;
        AimRect lrect = aim_rect_make(layer->offset_x, layer->offset_y, layer->width, layer->height);
        AimRect clip = aim_rect_intersect(lrect, aim_doc_effective_clip(doc));
        if (!aim_rect_empty(clip)) {
            aim_doc_undo_begin_region(doc, doc->active_layer, clip, "Clear Layer");
            for (int32_t y = clip.y; y < clip.y + clip.h; y++) {
                for (int32_t x = clip.x; x < clip.x + clip.w; x++) {
                    uint8_t sa = aim_doc_sel_alpha_at(doc, x, y);
                    if (sa == 0) continue;
                    if (sa == 255) {
                        aim_layer_set_pixel(layer, x, y, aim_rgba(0, 0, 0, 0));
                    } else {
                        AimPixel px = aim_rgba(0, 0, 0, 0);
                        if (aim_layer_get_pixel(layer, x, y, &px)) {
                            px.a = (uint8_t)(((uint32_t)px.a * (uint32_t)(255 - sa) + 127U) / 255U);
                            aim_layer_set_pixel(layer, x, y, px);
                        }
                    }
                }
            }
            aim_doc_undo_commit(doc);
            doc->modified = true;
            aim_doc_mark_dirty(doc, clip);
            script_note_ui(ctx, AIM_SCRIPT_UI_DIRTY);
        }
        return AIM_SCRIPT_OK;
    }

    /* ---- Layer & Group Control (Module 1.4) ---- */
    if (cmd_eq(verb, "NEWLAYER")) {
        next_token(p, a1, sizeof(a1));
        int32_t idx = aim_doc_add_layer(doc, a1[0] ? a1 : NULL, aim_rgba(0, 0, 0, 0));
        if (idx < 0) return AIM_SCRIPT_ERROR;
        if (res_buf && res_sz > 0) snprintf(res_buf, res_sz, "%ld", (long)idx);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "DUPLICATELAYER")) {
        int32_t idx = aim_doc_duplicate_layer(doc, doc->active_layer);
        if (idx < 0) return AIM_SCRIPT_ERROR;
        if (res_buf && res_sz > 0) snprintf(res_buf, res_sz, "%ld", (long)idx);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "DELETELAYER")) {
        next_token(p, a1, sizeof(a1));
        int32_t idx = doc->active_layer;
        if (a1[0] && !parse_i32(a1, &idx)) return AIM_SCRIPT_ERROR;
        if (!aim_doc_delete_layer(doc, idx)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTLAYER")) {
        const char *ws = skip_ws(p);
        bool quoted = (*ws == '"' || *ws == '\'');
        next_token(p, a1, sizeof(a1));
        if (!a1[0]) return AIM_SCRIPT_ERROR;
        int32_t idx = -1;
        if (!quoted && parse_i32(a1, &idx)) {
            if (idx < 0 || idx >= doc->layer_count) return AIM_SCRIPT_ERROR;
        } else {
            for (int32_t i = doc->layer_count - 1; i >= 0; i--) {
                if (doc->layers[i] && cmd_eq(doc->layers[i]->name, a1)) {
                    idx = i;
                    break;
                }
            }
            if (idx < 0) return AIM_SCRIPT_ERROR;
        }
        doc->active_layer = idx;
        if (res_buf && res_sz > 0) snprintf(res_buf, res_sz, "%ld", (long)idx);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "RENAMELAYER")) {
        next_token(p, a1, sizeof(a1));
        if (!a1[0]) return AIM_SCRIPT_ERROR;
        aim_doc_rename_layer(doc, doc->active_layer, a1);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SETLAYEROPACITY")) {
        next_token(p, a1, sizeof(a1));
        int32_t op = 0;
        if (!parse_i32(a1, &op) || op < 0 || op > 255) return AIM_SCRIPT_ERROR;
        aim_doc_set_layer_opacity(doc, doc->active_layer, (uint8_t)op);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SETLAYERBLEND")) {
        next_token(p, a1, sizeof(a1));
        AimBlendMode bm = AIM_BLEND_NORMAL;
        if (!parse_blend_mode(a1, &bm)) return AIM_SCRIPT_ERROR;
        aim_doc_set_layer_blend(doc, doc->active_layer, bm);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SETLAYERVISIBLE")) {
        next_token(p, a1, sizeof(a1));
        bool vis = true;
        if (!parse_bool_flag(a1, &vis)) return AIM_SCRIPT_ERROR;
        aim_doc_set_layer_visible(doc, doc->active_layer, vis);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SETLAYERLOCK")) {
        next_token(p, a1, sizeof(a1));
        bool lck = false;
        if (!parse_bool_flag(a1, &lck)) return AIM_SCRIPT_ERROR;
        aim_doc_set_layer_locked(doc, doc->active_layer, lck);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SETALPHALOCK")) {
        next_token(p, a1, sizeof(a1));
        bool alck = false;
        if (!parse_bool_flag(a1, &alck)) return AIM_SCRIPT_ERROR;
        aim_doc_set_layer_alpha_lock(doc, doc->active_layer, alck);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "REORDERLAYER")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t from = 0, to = 0;
        if (!parse_i32(a1, &from) || !parse_i32(a2, &to)) return AIM_SCRIPT_ERROR;
        if (!aim_doc_move_layer(doc, from, to)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "MERGEDOWN")) {
        if (!aim_doc_merge_down(doc, doc->active_layer)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "NEWGROUP")) {
        next_token(p, a1, sizeof(a1));
        int32_t idx = aim_doc_add_group(doc, a1[0] ? a1 : "Group");
        if (idx < 0) return AIM_SCRIPT_ERROR;
        if (res_buf && res_sz > 0) snprintf(res_buf, res_sz, "%ld", (long)idx);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "TOGGLECLIP")) {
        AimLayer *l = aim_doc_active_layer(doc);
        if (!l) return AIM_SCRIPT_ERROR;
        next_token(p, a1, sizeof(a1));
        bool target = !l->clipped;
        if (a1[0] && !parse_bool_flag(a1, &target)) return AIM_SCRIPT_ERROR;
        aim_doc_set_layer_clipped(doc, doc->active_layer, target);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "ADDMASK")) {
        next_token(p, a1, sizeof(a1));
        bool from_sel = false;
        uint8_t fill_v = 255;
        if (a1[0]) {
            if (cmd_eq(a1, "WHITE"))          { fill_v = 255; from_sel = false; }
            else if (cmd_eq(a1, "BLACK"))     { fill_v = 0;   from_sel = false; }
            else if (cmd_eq(a1, "SELECTION")) { fill_v = 255; from_sel = true;  }
            else return AIM_SCRIPT_ERROR;
        }
        if (!aim_doc_layer_add_mask(doc, doc->active_layer, from_sel, fill_v)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "EDITMASK")) {
        next_token(p, a1, sizeof(a1));
        bool em = false;
        if (!parse_bool_flag(a1, &em)) return AIM_SCRIPT_ERROR;
        AimLayer *l = aim_doc_active_layer(doc);
        if (!l || (em && !l->mask)) return AIM_SCRIPT_ERROR;
        aim_doc_layer_set_editing_mask(doc, doc->active_layer, em);
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "APPLYMASK")) {
        if (!aim_doc_layer_apply_mask(doc, doc->active_layer)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "DELETEMASK")) {
        if (!aim_doc_layer_remove_mask(doc, doc->active_layer)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    /* ---- Selection Control (Module 1.4) ---- */
    if (cmd_eq(verb, "SELECTRECT") || cmd_eq(verb, "SELECTELLIPSE")) {
        bool is_ellipse = cmd_eq(verb, "SELECTELLIPSE");
        int32_t c[4];
        const char *rest = p;
        if (!parse_i32_list(p, c, 4, &rest)) return AIM_SCRIPT_ERROR;
        if (c[2] <= 0 || c[3] <= 0) return AIM_SCRIPT_ERROR;
        next_token(rest, a1, sizeof(a1));
        AimSelOp op = AIM_SEL_REPLACE;
        if (a1[0] && !parse_sel_op(a1, &op)) return AIM_SCRIPT_ERROR;
        if (!script_select_shape_op(doc, aim_rect_make(c[0], c[1], c[2], c[3]), is_ellipse, op)) {
            return AIM_SCRIPT_ERROR;
        }
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTALL")) {
        aim_doc_sel_all(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTNONE")) {
        aim_doc_clear_selection(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTINVERT")) {
        aim_doc_sel_invert(doc);
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTWAND")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        int32_t x = 0, y = 0, tol = ed->wand_tolerance;
        bool merged = false;
        if (!parse_i32(a1, &x) || !parse_i32(a2, &y)) return AIM_SCRIPT_ERROR;
        if (a3[0]) {
            if (cmd_eq(a3, "MERGED")) {
                merged = true;
            } else {
                if (!parse_i32(a3, &tol)) return AIM_SCRIPT_ERROR;
                if (a4[0]) {
                    if (cmd_eq(a4, "MERGED")) merged = true;
                    else if (!parse_bool_flag(a4, &merged)) return AIM_SCRIPT_ERROR;
                }
            }
        }
        aim_doc_sel_magic_wand(doc, x, y, aim_clamp_u8(tol), merged);
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTFEATHER")) {
        next_token(p, a1, sizeof(a1));
        int32_t rad_fp8 = 0;
        if (!parse_fp8(a1, &rad_fp8) || rad_fp8 < 1) return AIM_SCRIPT_ERROR;
        aim_doc_sel_feather(doc, rad_fp8);
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTGROW")) {
        next_token(p, a1, sizeof(a1));
        int32_t px = 0;
        if (!parse_i32(a1, &px) || px < 1) return AIM_SCRIPT_ERROR;
        aim_doc_sel_grow(doc, px);
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTSHRINK")) {
        next_token(p, a1, sizeof(a1));
        int32_t px = 0;
        if (!parse_i32(a1, &px) || px < 1) return AIM_SCRIPT_ERROR;
        aim_doc_sel_shrink(doc, px);
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTBORDER")) {
        next_token(p, a1, sizeof(a1));
        int32_t px = 0;
        if (!parse_i32(a1, &px) || px < 1) return AIM_SCRIPT_ERROR;
        aim_doc_sel_border(doc, px);
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "SELECTALPHA")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t idx = doc->active_layer;
        AimSelOp op = AIM_SEL_REPLACE;
        if (a1[0]) {
            if (!parse_sel_op(a1, &op)) {
                if (!parse_i32(a1, &idx)) return AIM_SCRIPT_ERROR;
                if (a2[0] && !parse_sel_op(a2, &op)) return AIM_SCRIPT_ERROR;
            }
        }
        if (idx < 0 || idx >= doc->layer_count) return AIM_SCRIPT_ERROR;
        if (!aim_doc_sel_from_layer_alpha(doc, idx, op)) return AIM_SCRIPT_ERROR;
        script_note_ui(ctx, AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    /* ---- History & Document Control (Module 1.4) ---- */
    if (cmd_eq(verb, "UNDO")) {
        if (!aim_doc_undo(doc)) return AIM_SCRIPT_WARN;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_SCROLL |
                            AIM_SCRIPT_UI_TITLE  | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "REDO")) {
        if (!aim_doc_redo(doc)) return AIM_SCRIPT_WARN;
        script_note_ui(ctx, AIM_SCRIPT_UI_LAYERS | AIM_SCRIPT_UI_SCROLL |
                            AIM_SCRIPT_UI_TITLE  | AIM_SCRIPT_UI_REDRAW);
        return AIM_SCRIPT_OK;
    }

    if (cmd_eq(verb, "CLOSE")) {
        next_token(p, a1, sizeof(a1));
        bool force = false;
        if (a1[0]) {
            if (cmd_eq(a1, "FORCE")) force = true;
            else if (!parse_bool_flag(a1, &force)) return AIM_SCRIPT_ERROR;
        }
        if (doc->modified && !force) return AIM_SCRIPT_WARN;
        bool closed = false;
        if (ctx->host.on_close_doc) {
            closed = ctx->host.on_close_doc(ctx->host.user);
        }
        if (!closed) {
            aim_doc_destroy(ed->doc);
            ed->doc = NULL;
        }
        ctx->pending_ui = 0u;
        return AIM_SCRIPT_OK;
    }

    return AIM_SCRIPT_WARN;
}

/* =========================================================================
 * Module 2: ARexx Macro Recorder & Batch Macro File Replay Engine
 * ========================================================================= */

static const char *script_brush_shape_token(AimBrushShape s) {
    switch (s) {
        case AIM_BRUSH_ROUND:       return "ROUND";
        case AIM_BRUSH_CALLIGRAPHY: return "CALLIGRAPHY";
        case AIM_BRUSH_SQUARE:      return "SQUARE";
        case AIM_BRUSH_CHALK:       return "CHALK";
        case AIM_BRUSH_STAR:        return "STAR";
        case AIM_BRUSH_SPLATTER:    return "SPLATTER";
        case AIM_BRUSH_CUSTOM:      return "CUSTOM";
        default:                    return "ROUND";
    }
}

void aim_macro_init(AimMacroRecorder *rec) {
    if (!rec) return;
    memset(rec, 0, sizeof(*rec));
}

bool aim_macro_start(AimMacroRecorder *rec, const char *path) {
    if (!rec || !path || !path[0]) return false;
    if (rec->active) aim_macro_stop(rec);
    aim_macro_init(rec);

    FILE *fp = fopen(path, "wb");
    if (!fp) return false;

    rec->fp_opaque = fp;
    rec->active = true;
    snprintf(rec->path, sizeof(rec->path), "%.255s", path);

    fprintf(fp,
            "/* AIM Recorded ARexx Macro\n"
            " * Replay via ARexx -> Run ARexx Script... or ARexx -> Batch Process...\n"
            " */\n"
            "OPTIONS RESULTS\n"
            "PARSE UPPER ARG portname .\n"
            "IF portname = '' THEN portname = 'AIM.1'\n"
            "IF ~SHOW('P', portname) THEN DO\n"
            "   SAY 'Error: AIM ARexx port' portname 'is not open.'\n"
            "   EXIT 10\n"
            "END\n"
            "ADDRESS VALUE portname\n"
            "'BATCH ON'\n");
    fflush(fp);
    return true;
}

void aim_macro_record(AimMacroRecorder *rec, const char *cmd) {
    if (!rec || !rec->active || !rec->fp_opaque || !cmd || !cmd[0]) return;
    FILE *fp = (FILE *)rec->fp_opaque;
    fputc('\'', fp);
    for (const char *s = cmd; *s; s++) {
        if (*s == '\r' || *s == '\n') continue;
        if (*s == '\'') {
            fputc('\'', fp);
            fputc('\'', fp);
        } else {
            fputc(*s, fp);
        }
    }
    fputs("'\n", fp);
    fflush(fp);
    rec->step_count++;
}

void aim_macro_recordf(AimMacroRecorder *rec, const char *fmt, ...) {
    if (!rec || !rec->active || !fmt) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    aim_macro_record(rec, buf);
}

void aim_macro_sync_fg(AimMacroRecorder *rec, AimPixel fg) {
    if (!rec || !rec->active) return;
    if (rec->has_last_fg &&
        rec->last_fg.r == fg.r && rec->last_fg.g == fg.g &&
        rec->last_fg.b == fg.b && rec->last_fg.a == fg.a) {
        return;
    }
    rec->last_fg = fg;
    rec->has_last_fg = true;
    if (fg.a == 255) {
        aim_macro_recordf(rec, "SETFG #%02X%02X%02X",
                          (unsigned)fg.r, (unsigned)fg.g, (unsigned)fg.b);
    } else {
        aim_macro_recordf(rec, "SETFG #%02X%02X%02X%02X",
                          (unsigned)fg.r, (unsigned)fg.g, (unsigned)fg.b, (unsigned)fg.a);
    }
}

void aim_macro_sync_bg(AimMacroRecorder *rec, AimPixel bg) {
    if (!rec || !rec->active) return;
    if (rec->has_last_bg &&
        rec->last_bg.r == bg.r && rec->last_bg.g == bg.g &&
        rec->last_bg.b == bg.b && rec->last_bg.a == bg.a) {
        return;
    }
    rec->last_bg = bg;
    rec->has_last_bg = true;
    if (bg.a == 255) {
        aim_macro_recordf(rec, "SETBG #%02X%02X%02X",
                          (unsigned)bg.r, (unsigned)bg.g, (unsigned)bg.b);
    } else {
        aim_macro_recordf(rec, "SETBG #%02X%02X%02X%02X",
                          (unsigned)bg.r, (unsigned)bg.g, (unsigned)bg.b, (unsigned)bg.a);
    }
}

void aim_macro_sync_brush(AimMacroRecorder *rec, const AimBrush *brush) {
    if (!rec || !rec->active || !brush) return;
    if (rec->has_last_brush &&
        rec->last_brush_diam == brush->diameter &&
        rec->last_brush_hard == brush->hardness &&
        rec->last_brush_opac == brush->opacity &&
        rec->last_brush_shape == brush->shape &&
        rec->last_brush_spacing == brush->spacing_pct &&
        rec->last_brush_rot == brush->rotation_deg) {
        return;
    }
    rec->has_last_brush     = true;
    rec->last_brush_diam    = brush->diameter;
    rec->last_brush_hard    = brush->hardness;
    rec->last_brush_opac    = brush->opacity;
    rec->last_brush_shape   = brush->shape;
    rec->last_brush_spacing = brush->spacing_pct;
    rec->last_brush_rot     = brush->rotation_deg;
    aim_macro_recordf(rec, "SETBRUSH %ld %u %u %s %ld %ld",
                      (long)brush->diameter,
                      (unsigned)brush->hardness,
                      (unsigned)brush->opacity,
                      script_brush_shape_token(brush->shape),
                      (long)brush->spacing_pct,
                      (long)brush->rotation_deg);
}

bool aim_macro_stop(AimMacroRecorder *rec) {
    if (!rec || !rec->active) return false;
    FILE *fp = (FILE *)rec->fp_opaque;
    if (fp) {
        fprintf(fp, "'BATCH OFF'\nEXIT 0\n");
        fclose(fp);
    }
    rec->fp_opaque = NULL;
    rec->active = false;
    return true;
}

static bool is_rexx_boilerplate_verb(const char *verb) {
    static const char *skip[] = {
        "OPTIONS", "PARSE", "IF", "THEN", "ELSE", "END", "DO", "ADDRESS",
        "SAY", "EXIT", "PULL", "CALL", "RETURN", "SIGNAL", "PROCEDURE",
        "ITERATE", "LEAVE", "DROP", "NOP", "TRACE", "BATCH", "QUIT"
    };
    for (size_t i = 0; i < sizeof(skip) / sizeof(skip[0]); i++) {
        if (cmd_eq(verb, skip[i])) return true;
    }
    return false;
}

int32_t aim_script_run_rexx_file(AimScriptCtx *ctx, const char *script_path,
                                 int32_t *out_errors) {
    if (out_errors) *out_errors = 0;
    if (!ctx || !script_path || !script_path[0]) return -1;

    FILE *fp = fopen(script_path, "rb");
    if (!fp) return -1;

    char line[512];
    char cmd[512];
    char verb[40];
    char res[256];
    int32_t executed = 0;
    int32_t errors = 0;
    int comment_depth = 0;

    while (fgets(line, sizeof(line), fp) != NULL) {
        /* Strip ARexx nested comments and trailing CR/LF */
        size_t out_n = 0;
        bool in_sq = false, in_dq = false;
        for (size_t i = 0; line[i]; i++) {
            char c = line[i];
            if (c == '\r' || c == '\n') break;
            if (!in_sq && !in_dq && c == '/' && line[i + 1] == '*') {
                comment_depth++;
                i++;
                continue;
            }
            if (comment_depth > 0) {
                if (c == '*' && line[i + 1] == '/') {
                    comment_depth--;
                    i++;
                }
                continue;
            }
            if (c == '\'' && !in_dq) in_sq = !in_sq;
            else if (c == '"' && !in_sq) in_dq = !in_dq;
            if (out_n + 1 < sizeof(cmd)) cmd[out_n++] = c;
        }
        cmd[out_n] = '\0';

        /* Trim leading/trailing whitespace */
        char *s = cmd;
        while (*s == ' ' || *s == '\t') s++;
        size_t len = strlen(s);
        while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t')) s[--len] = '\0';
        if (len == 0) continue;

        /* Skip ARexx labels (ending with ':') and variable assignments ('x = ...') */
        if (s[len - 1] == ':') continue;

        /* Unquote single- or double-quoted ARexx host command string */
        char unquoted[512];
        const char *exec_str = s;
        if ((s[0] == '\'' && s[len - 1] == '\'' && len >= 2) ||
            (s[0] == '"'  && s[len - 1] == '"'  && len >= 2)) {
            char q = s[0];
            size_t u = 0;
            for (size_t i = 1; i + 1 < len && u + 1 < sizeof(unquoted); i++) {
                if (s[i] == q && i + 2 < len && s[i + 1] == q) {
                    unquoted[u++] = q;
                    i++;
                } else {
                    unquoted[u++] = s[i];
                }
            }
            unquoted[u] = '\0';
            exec_str = unquoted;
        } else {
            /* Unquoted line: skip ARexx variable assignments like `portname = 'AIM.1'` */
            const char *eq = strchr(s, '=');
            const char *sp = strchr(s, ' ');
            if (eq && (!sp || eq < sp || (sp[1] == '='))) continue;
            next_token(s, verb, sizeof(verb));
            if (!verb[0] || is_rexx_boilerplate_verb(verb)) continue;
        }

        next_token(exec_str, verb, sizeof(verb));
        if (!verb[0] || is_rexx_boilerplate_verb(verb)) continue;

        AimScriptStatus st = aim_script_exec(ctx, exec_str, res, sizeof(res));
        if (st == AIM_SCRIPT_OK) {
            executed++;
        } else if (st == AIM_SCRIPT_ERROR) {
            errors++;
        }
    }

    fclose(fp);
    if (out_errors) *out_errors = errors;
    return executed;
}

const char *aim_batch_format_ext(AimFileFormat fmt) {
    switch (fmt) {
        case AIM_FMT_PNG:      return "png";
        case AIM_FMT_JPEG:     return "jpg";
        case AIM_FMT_TIFF:     return "tif";
        case AIM_FMT_GIF:      return "gif";
        case AIM_FMT_ILBM24:   return "iff";
        case AIM_FMT_ILBM_IDX: return "iff";
        case AIM_FMT_HAM8:     return "iff";
        case AIM_FMT_HAM6:     return "iff";
        case AIM_FMT_EHB:      return "iff";
        case AIM_FMT_TGA:      return "tga";
        case AIM_FMT_BMP:      return "bmp";
        case AIM_FMT_PPM:      return "ppm";
        case AIM_FMT_PSD:      return "psd";
        case AIM_FMT_INFO:     return "info";
        case AIM_FMT_AIM:      return "aim";
        default:               return "png";
    }
}

void aim_batch_format_output_name(const char *pattern, const char *src_basename,
                                  int32_t index_1based, const char *ext,
                                  char *out_buf, size_t out_sz) {
    if (!out_buf || out_sz == 0) return;
    out_buf[0] = '\0';
    if (!src_basename) src_basename = "image";
    if (!ext || !ext[0]) ext = "png";
    if (!pattern || !pattern[0]) pattern = "{name}_batch.{ext}";

    /* Strip directory prefix and extension from src_basename */
    const char *base = src_basename;
    const char *sl = strrchr(base, '/');
    if (sl) base = sl + 1;
    const char *cl = strrchr(base, ':');
    if (cl) base = cl + 1;

    char stem[128];
    snprintf(stem, sizeof(stem), "%.127s", base);
    char *dot = strrchr(stem, '.');
    if (dot && dot != stem) *dot = '\0';

    char num_str[16];
    snprintf(num_str, sizeof(num_str), "%03ld", (long)(index_1based > 0 ? index_1based : 1));

    size_t o = 0;
    bool used_ext = false;
    for (const char *p = pattern; *p && o + 1 < out_sz; ) {
        if (strncmp(p, "{name}", 6) == 0) {
            for (const char *k = stem; *k && o + 1 < out_sz; k++) out_buf[o++] = *k;
            p += 6;
        } else if (strncmp(p, "{num}", 5) == 0) {
            for (const char *k = num_str; *k && o + 1 < out_sz; k++) out_buf[o++] = *k;
            p += 5;
        } else if (strncmp(p, "{ext}", 5) == 0) {
            for (const char *k = ext; *k && o + 1 < out_sz; k++) out_buf[o++] = *k;
            used_ext = true;
            p += 5;
        } else {
            out_buf[o++] = *p++;
        }
    }
    out_buf[o] = '\0';

    /* If pattern had no {ext} and no dot extension, append .<ext> */
    if (!used_ext && !strchr(out_buf, '.')) {
        size_t cur = strlen(out_buf);
        if (cur + 1 + strlen(ext) < out_sz) {
            snprintf(out_buf + cur, out_sz - cur, ".%s", ext);
        }
    }
}
