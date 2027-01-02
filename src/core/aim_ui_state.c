#include "aim_ui.h"
#include "aim_math.h"
#include "aim_widgets.h"
#include "aim_script.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t isqrt_demo(uint32_t n) {
    uint32_t res = 0, bit = 1U << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= res + bit) { n -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return res;
}

void aim_editor_init(AimEditorState *ed, int32_t doc_w, int32_t doc_h) {
    if (!ed) return;
    memset(ed, 0, sizeof(*ed));
    ed->active_tool = AIM_TOOL_BRUSH;
    aim_brush_init(&ed->brush);
    aim_clip_init(&ed->clipboard);
    aim_smudge_init(&ed->smudge);
    ed->fg_color = aim_rgba(0, 0, 0, 255);
    ed->bg_color = aim_rgba(255, 255, 255, 255);
    aim_rgb_to_hsv(ed->fg_color, &ed->fg_hue, &ed->fg_sat, &ed->fg_val);
    {
        AimPrefs def;
        aim_prefs_defaults(&def);
        memcpy(ed->swatches, def.swatches, sizeof(ed->swatches));
    }
    ed->fill_tolerance = 16;
    ed->wand_tolerance = 24;
    ed->wand_sample_merged = true;
    ed->shape_filled = false;
    ed->shape_border = 3;
    ed->grad_type = AIM_GRAD_LINEAR;
    ed->grad_mode = AIM_GRAD_FG_BG;
    ed->grad_reverse = false;
    ed->grad_dither = true;
    aim_grad_ramp_preset(&ed->grad_ramp, 1, ed->fg_color, ed->bg_color); /* Sunset default */
    ed->smudge_strength = 160;
    ed->tone_range = AIM_TONE_MIDTONES;
    ed->tone_exposure = 128;
    ed->sponge_saturate = true;
    ed->sym_mode = AIM_SYM_NONE;
    ed->sym_cx = -1;
    ed->sym_cy = -1;
    ed->path_count = 0;
    ed->path_closed = false;
    ed->path_active_node = -1;
    snprintf(ed->text_string, sizeof(ed->text_string), "TEXT");
    snprintf(ed->font_name, sizeof(ed->font_name), "helvetica.font");
    ed->font_size = 24;
    ed->text_align = AIM_TEXT_ALIGN_LEFT;
    ed->text_line_spacing = 120;
    ed->text_letter_spacing = 0;
    ed->text_style = 0;
    ed->text_outline_width = 1;
    ed->text_outline_color = aim_rgba(0, 0, 0, 0);
    ed->zoom_pct = 100;
    ed->pan_x = 0;
    ed->pan_y = 0;
    ed->lasso_pts = (AimPoint *)malloc(AIM_MAX_LASSO_PTS * sizeof(AimPoint));
    ed->lasso_count = 0;
    ed->poly_active = false;
    ed->crop_has_rect = false;
    ed->crop_rect = aim_rect_make(0, 0, 0, 0);
    ed->crop_layer_only = false;
    ed->crop_delete_pixels = true;
    ed->tablet_pressure_enabled = true;
    ed->tablet_active = false;
    ed->tablet_pressure = 255;
    ed->doc = aim_doc_create(doc_w, doc_h, true);
    snprintf(ed->status_text, sizeof(ed->status_text),
             "AIM %s | %s | Engine: %s",
             AIM_VERSION_STR, aim_math_cpu_summary(), aim_math_get()->name);
}

void aim_editor_shutdown(AimEditorState *ed) {
    if (!ed) return;
    aim_brush_free(&ed->brush);
    aim_clip_free(&ed->clipboard);
    aim_smudge_free(&ed->smudge);
    free(ed->lasso_pts);
    ed->lasso_pts = NULL;
    ed->lasso_count = 0;
    free(ed->sel_op_backup);
    ed->sel_op_backup = NULL;
    ed->sel_op_w = ed->sel_op_h = 0;
    aim_doc_destroy(ed->doc);
    ed->doc = NULL;
}

void aim_editor_set_doc(AimEditorState *ed, AimDocument *new_doc) {
    if (!ed || !new_doc) return;
    aim_doc_destroy(ed->doc);
    ed->doc = new_doc;
    ed->pan_x = 0;
    ed->pan_y = 0;
    ed->zoom_pct = 100;
    ed->poly_active = false;
    ed->lasso_count = 0;
    ed->crop_has_rect = false;
    ed->path_count = 0;
    ed->path_closed = false;
    ed->path_active_node = -1;
    aim_doc_mark_all_dirty(ed->doc);
    aim_doc_composite(ed->doc);
}

void aim_editor_swap_colors(AimEditorState *ed) {
    if (!ed) return;
    AimPixel tmp = ed->fg_color;
    ed->fg_color = ed->bg_color;
    ed->bg_color = tmp;
    aim_rgb_to_hsv(ed->fg_color, &ed->fg_hue, &ed->fg_sat, &ed->fg_val);
}

void aim_editor_reset_colors(AimEditorState *ed) {
    if (!ed) return;
    ed->fg_color = aim_rgba(0, 0, 0, 255);
    ed->bg_color = aim_rgba(255, 255, 255, 255);
    aim_rgb_to_hsv(ed->fg_color, &ed->fg_hue, &ed->fg_sat, &ed->fg_val);
}

void aim_editor_zoom_in(AimEditorState *ed) {
    if (!ed) return;
    static const int32_t levels[] = { 12, 25, 50, 100, 200, 300, 400, 600, 800 };
    for (int i = 0; i < 9; i++) {
        if (levels[i] > ed->zoom_pct) {
            ed->zoom_pct = levels[i];
            return;
        }
    }
}

void aim_editor_zoom_out(AimEditorState *ed) {
    if (!ed) return;
    static const int32_t levels[] = { 12, 25, 50, 100, 200, 300, 400, 600, 800 };
    for (int i = 8; i >= 0; i--) {
        if (levels[i] < ed->zoom_pct) {
            ed->zoom_pct = levels[i];
            return;
        }
    }
}

void aim_editor_zoom_reset(AimEditorState *ed) {
    if (!ed) return;
    ed->zoom_pct = 100;
    ed->pan_x = 0;
    ed->pan_y = 0;
}

void aim_editor_zoom_fit(AimEditorState *ed, int32_t view_w, int32_t view_h) {
    if (!ed || !ed->doc || view_w < 16 || view_h < 16) return;
    int32_t dw = ed->doc->width;
    int32_t dh = ed->doc->height;
    if (dw <= 0 || dh <= 0) return;
    int32_t avail_w = view_w - 12;
    int32_t avail_h = view_h - 12;
    if (avail_w < 8) avail_w = view_w;
    if (avail_h < 8) avail_h = view_h;
    int32_t zx = (avail_w * 100) / dw;
    int32_t zy = (avail_h * 100) / dh;
    int32_t z = zx < zy ? zx : zy;
    if (z < 10)  z = 10;
    if (z > 800) z = 800;
    ed->zoom_pct = z;
    int32_t disp_w = (dw * z) / 100;
    int32_t disp_h = (dh * z) / 100;
    ed->pan_x = (view_w - disp_w) / 2;
    ed->pan_y = (view_h - disp_h) / 2;
}

void aim_editor_view_to_doc(const AimEditorState *ed, int32_t vx, int32_t vy,
                            int32_t *doc_x, int32_t *doc_y) {
    int32_t z = ed->zoom_pct > 0 ? ed->zoom_pct : 100;
    *doc_x = ((vx - ed->pan_x) * 100) / z;
    *doc_y = ((vy - ed->pan_y) * 100) / z;
}

void aim_editor_doc_to_view(const AimEditorState *ed, int32_t dx, int32_t dy,
                            int32_t *vx, int32_t *vy) {
    int32_t z = ed->zoom_pct > 0 ? ed->zoom_pct : 100;
    *vx = (dx * z) / 100 + ed->pan_x;
    *vy = (dy * z) / 100 + ed->pan_y;
}

int32_t aim_editor_symmetry_points(const AimEditorState *ed, int32_t x, int32_t y,
                                   AimPoint out[8]) {
    if (!ed || !out) return 0;
    out[0] = (AimPoint){ x, y };
    if (!ed->doc || ed->sym_mode == AIM_SYM_NONE) return 1;

    int32_t cx = (ed->sym_cx >= 0) ? ed->sym_cx : (ed->doc->width / 2);
    int32_t cy = (ed->sym_cy >= 0) ? ed->sym_cy : (ed->doc->height / 2);
    int32_t dx = x - cx;
    int32_t dy = y - cy;

    switch (ed->sym_mode) {
    case AIM_SYM_HORIZ:
        out[1] = (AimPoint){ cx - dx, y };
        return 2;
    case AIM_SYM_VERT:
        out[1] = (AimPoint){ x, cy - dy };
        return 2;
    case AIM_SYM_QUAD:
        out[1] = (AimPoint){ cx - dx, y };
        out[2] = (AimPoint){ x, cy - dy };
        out[3] = (AimPoint){ cx - dx, cy - dy };
        return 4;
    case AIM_SYM_RADIAL6: {
        /* 60-degree integer rotations: cos60 = 128/256, sin60 = 222/256 */
        static const int32_t C6[6] = { 256,  128, -128, -256, -128,  128 };
        static const int32_t S6[6] = {   0,  222,  222,    0, -222, -222 };
        for (int i = 1; i < 6; i++) {
            out[i].x = cx + ((dx * C6[i] - dy * S6[i] + 128) >> 8);
            out[i].y = cy + ((dx * S6[i] + dy * C6[i] + 128) >> 8);
        }
        return 6;
    }
    case AIM_SYM_RADIAL8: {
        /* 45-degree integer rotations: cos45 = sin45 = 181/256 */
        static const int32_t C8[8] = { 256, 181,   0, -181, -256, -181,    0,  181 };
        static const int32_t S8[8] = {   0, 181, 256,  181,    0, -181, -256, -181 };
        for (int i = 1; i < 8; i++) {
            out[i].x = cx + ((dx * C8[i] - dy * S8[i] + 128) >> 8);
            out[i].y = cy + ((dx * S8[i] + dy * C8[i] + 128) >> 8);
        }
        return 8;
    }
    default:
        return 1;
    }
}

static AimToneMode current_tone_mode(const AimEditorState *ed) {
    if (ed->active_tool == AIM_TOOL_DODGE) return AIM_TONE_DODGE;
    if (ed->active_tool == AIM_TOOL_BURN)  return AIM_TONE_BURN;
    return ed->sponge_saturate ? AIM_TONE_SPONGE_SAT : AIM_TONE_SPONGE_DESAT;
}

static void apply_pressure_dab(AimEditorState *ed, int32_t x, int32_t y, bool erase) {
    int32_t orig_d = ed->brush.diameter;
    uint8_t orig_op = ed->brush.opacity;
    if (ed->tablet_pressure_enabled && ed->tablet_active && ed->tablet_pressure < 255) {
        uint32_t p = ed->tablet_pressure;
        int32_t d = (orig_d * (int32_t)(64U + (191U * p) / 255U)) / 255;
        if (d < 1) d = 1;
        uint32_t op = ((uint32_t)orig_op * (40U + (215U * p) / 255U)) / 255U;
        if (op < 8U) op = 8U;
        ed->brush.diameter = d;
        ed->brush.opacity = (uint8_t)op;
    }
    AimPoint pts[8];
    int32_t n = aim_editor_symmetry_points(ed, x, y, pts);
    for (int32_t i = 0; i < n; i++) {
        aim_tool_stamp_dab(ed->doc, &ed->brush, pts[i].x, pts[i].y, ed->fg_color, erase);
    }
    ed->brush.diameter = orig_d;
    ed->brush.opacity = orig_op;
}

static void apply_pressure_stroke(AimEditorState *ed, int32_t x0, int32_t y0,
                                  int32_t x1, int32_t y1, bool erase) {
    int32_t orig_d = ed->brush.diameter;
    uint8_t orig_op = ed->brush.opacity;
    if (ed->tablet_pressure_enabled && ed->tablet_active && ed->tablet_pressure < 255) {
        uint32_t p = ed->tablet_pressure;
        int32_t d = (orig_d * (int32_t)(64U + (191U * p) / 255U)) / 255;
        if (d < 1) d = 1;
        uint32_t op = ((uint32_t)orig_op * (40U + (215U * p) / 255U)) / 255U;
        if (op < 8U) op = 8U;
        ed->brush.diameter = d;
        ed->brush.opacity = (uint8_t)op;
    }
    AimPoint p0[8], p1[8];
    int32_t n = aim_editor_symmetry_points(ed, x0, y0, p0);
    aim_editor_symmetry_points(ed, x1, y1, p1);
    for (int32_t i = 0; i < n; i++) {
        aim_tool_stroke_line(ed->doc, &ed->brush, p0[i].x, p0[i].y, p1[i].x, p1[i].y, ed->fg_color, erase);
    }
    ed->brush.diameter = orig_d;
    ed->brush.opacity = orig_op;
}

static void apply_tone_dab_sym(AimEditorState *ed, int32_t x, int32_t y) {
    AimToneMode tm = current_tone_mode(ed);
    AimPoint pts[8];
    int32_t n = aim_editor_symmetry_points(ed, x, y, pts);
    for (int32_t i = 0; i < n; i++) {
        aim_tool_tone_dab(ed->doc, &ed->brush, pts[i].x, pts[i].y,
                          tm, ed->tone_range, ed->tone_exposure);
    }
}

static void apply_tone_stroke_sym(AimEditorState *ed, int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    AimToneMode tm = current_tone_mode(ed);
    AimPoint p0[8], p1[8];
    int32_t n = aim_editor_symmetry_points(ed, x0, y0, p0);
    aim_editor_symmetry_points(ed, x1, y1, p1);
    for (int32_t i = 0; i < n; i++) {
        aim_tool_tone_stroke(ed->doc, &ed->brush, p0[i].x, p0[i].y, p1[i].x, p1[i].y,
                             tm, ed->tone_range, ed->tone_exposure);
    }
}

void aim_editor_set_pressure(AimEditorState *ed, uint8_t pressure, bool is_tablet) {
    if (!ed) return;
    ed->tablet_active = is_tablet;
    ed->tablet_pressure = (pressure == 0) ? 1 : pressure;
}

static void capture_sel_backup(AimEditorState *ed) {
    if (!ed || !ed->doc || !ed->doc->sel_mask) return;
    int32_t w = ed->doc->width, h = ed->doc->height;
    size_t sz = (size_t)w * (size_t)h;
    if (ed->sel_op_w != w || ed->sel_op_h != h || !ed->sel_op_backup) {
        free(ed->sel_op_backup);
        ed->sel_op_backup = (uint8_t *)malloc(sz);
        ed->sel_op_w = ed->sel_op_backup ? w : 0;
        ed->sel_op_h = ed->sel_op_backup ? h : 0;
    }
    if (!ed->sel_op_backup) return;
    if (ed->doc->has_selection) {
        memcpy(ed->sel_op_backup, ed->doc->sel_mask, sz);
    } else {
        memset(ed->sel_op_backup, 0, sz);
    }
}

void aim_editor_pointer_down(AimEditorState *ed, int32_t doc_x, int32_t doc_y) {
    aim_editor_pointer_down_mod(ed, doc_x, doc_y, false, false);
}

void aim_editor_pointer_down_ex(AimEditorState *ed, int32_t doc_x, int32_t doc_y, bool alt_held) {
    aim_editor_pointer_down_mod(ed, doc_x, doc_y, false, alt_held);
}

/* Module 3: Pixel-Perfect 1-pixel L-corner removal for crisp pixel art strokes */
static void pp_paint_single(AimEditorState *ed, int32_t x, int32_t y, bool erase) {
    AimDocument *doc = ed->doc;
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || layer->is_group || layer->adj_kind != AIM_ADJ_NONE) return;
    if (layer->is_text_layer) aim_layer_rasterize(layer);
    if (x < 0 || y < 0 || x >= doc->width || y >= doc->height) return;
    if (aim_doc_sel_alpha_at(doc, x, y) == 0) return;

    AimRect r1 = aim_rect_make(x, y, 1, 1);
    aim_doc_undo_touch_rect(doc, r1);

    if (ed->brush.pattern_dither) {
        static const uint8_t bayer4[16] = {
             0,  8,  2, 10,
            12,  4, 14,  6,
             3, 11,  1,  9,
            15,  7, 13,  5
        };
        uint32_t op = ((uint32_t)ed->fg_color.a * (uint32_t)ed->brush.opacity + 127U) / 255U;
        uint32_t thresh = (uint32_t)bayer4[((y & 3) << 2) | (x & 3)] * 16U + 8U;
        if (op <= thresh) return;
    }

    if (erase) {
        if (!layer->alpha_locked) {
            aim_layer_set_pixel(layer, x, y, aim_rgba(0, 0, 0, 0));
        }
    } else {
        aim_layer_set_pixel(layer, x, y, ed->fg_color);
    }
    aim_doc_mark_dirty(doc, r1);
    doc->modified = true;
}

static void pp_step_pixel(AimEditorState *ed, int32_t nx, int32_t ny, bool erase) {
    if (!ed->pp_active) return;
    if (nx == ed->pp_cur_x && ny == ed->pp_cur_y) return;

    AimDocument *doc = ed->doc;
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return;

    if (ed->pp_has_prev) {
        int32_t dx_pn = nx - ed->pp_prev_x; if (dx_pn < 0) dx_pn = -dx_pn;
        int32_t dy_pn = ny - ed->pp_prev_y; if (dy_pn < 0) dy_pn = -dy_pn;
        int32_t m_pc = (ed->pp_cur_x > ed->pp_prev_x ? ed->pp_cur_x - ed->pp_prev_x : ed->pp_prev_x - ed->pp_cur_x)
                     + (ed->pp_cur_y > ed->pp_prev_y ? ed->pp_cur_y - ed->pp_prev_y : ed->pp_prev_y - ed->pp_cur_y);
        int32_t m_cn = (nx > ed->pp_cur_x ? nx - ed->pp_cur_x : ed->pp_cur_x - nx)
                     + (ny > ed->pp_cur_y ? ny - ed->pp_cur_y : ed->pp_cur_y - ny);
        if (dx_pn == 1 && dy_pn == 1 && m_pc == 1 && m_cn == 1) {
            bool saved_alock = layer->alpha_locked;
            layer->alpha_locked = false;
            aim_layer_set_pixel(layer, ed->pp_cur_x, ed->pp_cur_y, ed->pp_cur_backup);
            layer->alpha_locked = saved_alock;
            aim_doc_mark_dirty(doc, aim_rect_make(ed->pp_cur_x, ed->pp_cur_y, 1, 1));

            ed->pp_cur_x = nx;
            ed->pp_cur_y = ny;
            ed->pp_cur_backup = aim_rgba(0, 0, 0, 0);
            aim_layer_get_pixel(layer, nx, ny, &ed->pp_cur_backup);
            pp_paint_single(ed, nx, ny, erase);
            return;
        }
    }

    ed->pp_prev_x = ed->pp_cur_x;
    ed->pp_prev_y = ed->pp_cur_y;
    ed->pp_has_prev = true;
    ed->pp_cur_x = nx;
    ed->pp_cur_y = ny;
    ed->pp_cur_backup = aim_rgba(0, 0, 0, 0);
    aim_layer_get_pixel(layer, nx, ny, &ed->pp_cur_backup);
    pp_paint_single(ed, nx, ny, erase);
}

static void pp_move_line(AimEditorState *ed, int32_t x0, int32_t y0, int32_t x1, int32_t y1, bool erase) {
    int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int32_t dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int32_t sx = x0 < x1 ? 1 : -1;
    int32_t sy = y0 < y1 ? 1 : -1;
    int32_t err = dx - dy;
    int32_t cx = x0, cy = y0;
    while (cx != x1 || cy != y1) {
        int32_t e2 = err * 2;
        if (e2 > -dy) { err -= dy; cx += sx; }
        if (e2 <  dx) { err += dx; cy += sy; }
        pp_step_pixel(ed, cx, cy, erase);
    }
}

void aim_editor_pointer_down_mod(AimEditorState *ed, int32_t doc_x, int32_t doc_y,
                                 bool shift_held, bool alt_held) {
    if (!ed || !ed->doc) return;
    ed->dragging = true;
    ed->drag_start_x = doc_x;
    ed->drag_start_y = doc_y;
    ed->last_doc_x = doc_x;
    ed->last_doc_y = doc_y;
    ed->stroke_has_mid = false;
    ed->stroke_mid_x = doc_x;
    ed->stroke_mid_y = doc_y;
    ed->hover_valid = true;
    ed->hover_doc_x = doc_x;
    ed->hover_doc_y = doc_y;

    AimSelOp sop = AIM_SEL_REPLACE;
    if (shift_held && alt_held) sop = AIM_SEL_INTERSECT;
    else if (shift_held)        sop = AIM_SEL_ADD;
    else if (alt_held)          sop = AIM_SEL_SUBTRACT;

    switch (ed->active_tool) {
    case AIM_TOOL_BRUSH:
    case AIM_TOOL_ERASER:
        aim_doc_undo_begin_lazy_region(ed->doc, ed->doc->active_layer,
                                       ed->active_tool == AIM_TOOL_ERASER ? "Eraser" : "Brush");
        if (ed->brush.pixel_perfect && !ed->doc->quick_mask) {
            AimLayer *al = aim_doc_active_layer(ed->doc);
            ed->pp_active = true;
            ed->pp_has_prev = false;
            ed->pp_cur_x = doc_x;
            ed->pp_cur_y = doc_y;
            ed->pp_cur_backup = aim_rgba(0, 0, 0, 0);
            if (al) aim_layer_get_pixel(al, doc_x, doc_y, &ed->pp_cur_backup);
            pp_paint_single(ed, doc_x, doc_y, ed->active_tool == AIM_TOOL_ERASER);
        } else {
            ed->pp_active = false;
            apply_pressure_dab(ed, doc_x, doc_y, ed->active_tool == AIM_TOOL_ERASER);
        }
        if (ed->macro_rec && ed->macro_rec->active) {
            aim_macro_sync_brush(ed->macro_rec, &ed->brush);
            if (ed->active_tool == AIM_TOOL_BRUSH) aim_macro_sync_fg(ed->macro_rec, ed->fg_color);
            aim_macro_recordf(ed->macro_rec, "%s %ld %ld",
                              ed->active_tool == AIM_TOOL_ERASER ? "ERASEDAB" : "DAB",
                              (long)doc_x, (long)doc_y);
        }
        break;
    case AIM_TOOL_CLONE:
    case AIM_TOOL_HEAL:
        if (alt_held || !ed->clone_has_src) {
            ed->clone_src_x = doc_x;
            ed->clone_src_y = doc_y;
            ed->clone_has_src = true;
            ed->dragging = false;
            snprintf(ed->status_text, sizeof(ed->status_text),
                     "%s source set to (%ld, %ld)",
                     ed->active_tool == AIM_TOOL_HEAL ? "Heal" : "Clone",
                     (long)doc_x, (long)doc_y);
        } else {
            ed->clone_offset_x = ed->clone_src_x - doc_x;
            ed->clone_offset_y = ed->clone_src_y - doc_y;
            aim_doc_undo_begin_lazy_region(ed->doc, ed->doc->active_layer,
                                           ed->active_tool == AIM_TOOL_HEAL ? "Healing Brush" : "Clone Stamp");
            if (ed->active_tool == AIM_TOOL_HEAL) {
                aim_tool_heal_dab(ed->doc, &ed->brush, doc_x, doc_y,
                                  ed->clone_src_x, ed->clone_src_y);
            } else {
                aim_tool_clone_dab(ed->doc, &ed->brush, doc_x, doc_y,
                                   ed->clone_src_x, ed->clone_src_y);
            }
        }
        break;
    case AIM_TOOL_DODGE:
    case AIM_TOOL_BURN:
    case AIM_TOOL_SPONGE:
        aim_doc_undo_begin_lazy_region(ed->doc, ed->doc->active_layer,
                                       aim_tool_name(ed->active_tool));
        apply_tone_dab_sym(ed, doc_x, doc_y);
        break;
    case AIM_TOOL_PEN:
        if (ed->path_closed) {
            ed->path_count = 0;
            ed->path_closed = false;
        }
        /* Click near node 0 when >= 3 nodes closes the Bezier path */
        if (ed->path_count >= 3) {
            int32_t dx0 = doc_x - ed->path_nodes[0].x; if (dx0 < 0) dx0 = -dx0;
            int32_t dy0 = doc_y - ed->path_nodes[0].y; if (dy0 < 0) dy0 = -dy0;
            if (dx0 <= 7 && dy0 <= 7) {
                ed->path_closed = true;
                ed->path_active_node = 0;
                break;
            }
        }
        if (ed->path_count < AIM_MAX_PATH_NODES) {
            AimBezierNode *nd = &ed->path_nodes[ed->path_count];
            nd->x = nd->in_x = nd->out_x = doc_x;
            nd->y = nd->in_y = nd->out_y = doc_y;
            nd->has_handles = false;
            ed->path_active_node = ed->path_count;
            ed->path_count++;
        } else {
            ed->dragging = false;
        }
        break;
    case AIM_TOOL_SMUDGE:
        aim_doc_undo_begin_lazy_region(ed->doc, ed->doc->active_layer, "Smudge");
        aim_tool_smudge_begin(ed->doc, &ed->brush, &ed->smudge, doc_x, doc_y);
        break;
    case AIM_TOOL_TEXT: {
        AimTextProps tp;
        aim_text_props_defaults(&tp);
        tp.text           = ed->text_string;
        tp.font_name      = ed->font_name;
        tp.font_size      = ed->font_size;
        tp.color          = ed->fg_color;
        tp.align          = ed->text_align;
        tp.line_spacing   = ed->text_line_spacing;
        tp.letter_spacing = ed->text_letter_spacing;
        tp.style_flags    = ed->text_style;
        tp.outline_width  = ed->text_outline_width;
        tp.outline_color  = ed->text_outline_color;
        aim_text_render_layer_props(ed->doc, &tp, doc_x, doc_y);
        if (ed->macro_rec && ed->macro_rec->active) {
            static const char *al_names[AIM_TEXT_ALIGN_COUNT] = { "LEFT", "CENTER", "RIGHT", "JUSTIFY" };
            int ai = (int)ed->text_align;
            if (ai < 0 || ai >= AIM_TEXT_ALIGN_COUNT) ai = 0;
            aim_macro_sync_fg(ed->macro_rec, ed->fg_color);
            aim_macro_recordf(ed->macro_rec, "TEXT %ld %ld \"%s\" %s %ld %s",
                              (long)doc_x, (long)doc_y, ed->text_string,
                              ed->font_name[0] ? ed->font_name : "topaz.font",
                              (long)ed->font_size, al_names[ai]);
        }
        ed->dragging = false;
        break;
    }
    case AIM_TOOL_FILL:
        aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                  aim_doc_effective_clip(ed->doc), "Fill");
        aim_tool_flood_fill(ed->doc, doc_x, doc_y, ed->fg_color, ed->fill_tolerance);
        aim_doc_undo_commit(ed->doc);
        if (ed->macro_rec && ed->macro_rec->active) {
            aim_macro_sync_fg(ed->macro_rec, ed->fg_color);
            aim_macro_recordf(ed->macro_rec, "FLOODFILL %ld %ld %u",
                              (long)doc_x, (long)doc_y, (unsigned)ed->fill_tolerance);
        }
        ed->dragging = false;
        break;
    case AIM_TOOL_EYEDROPPER: {
        AimPixel sampled = aim_doc_sample_pixel(ed->doc, doc_x, doc_y);
        if (sampled.a > 0) {
            sampled.a = 255;
            ed->fg_color = sampled;
            aim_rgb_to_hsv(ed->fg_color, &ed->fg_hue, &ed->fg_sat, &ed->fg_val);
        }
        ed->dragging = false;
        break;
    }
    case AIM_TOOL_MARQUEE:
        ed->active_sel_op = sop;
        if (sop != AIM_SEL_REPLACE) capture_sel_backup(ed);
        aim_doc_set_selection(ed->doc, aim_rect_make(doc_x, doc_y, 1, 1));
        if (sop != AIM_SEL_REPLACE && ed->sel_op_backup) {
            aim_doc_sel_combine(ed->doc, ed->sel_op_backup, sop);
        }
        break;
    case AIM_TOOL_ELLIPSE_SEL:
        ed->active_sel_op = sop;
        if (sop != AIM_SEL_REPLACE) capture_sel_backup(ed);
        aim_doc_sel_ellipse(ed->doc, aim_rect_make(doc_x, doc_y, 2, 2));
        if (sop != AIM_SEL_REPLACE && ed->sel_op_backup) {
            aim_doc_sel_combine(ed->doc, ed->sel_op_backup, sop);
        }
        break;
    case AIM_TOOL_LASSO:
        ed->active_sel_op = sop;
        if (sop != AIM_SEL_REPLACE) capture_sel_backup(ed);
        ed->poly_active = false;
        ed->lasso_count = 0;
        if (ed->lasso_pts) {
            ed->lasso_pts[ed->lasso_count++] = (AimPoint){ doc_x, doc_y };
        }
        break;
    case AIM_TOOL_POLY_SEL:
        ed->dragging = false;
        if (!ed->poly_active) {
            ed->active_sel_op = sop;
            if (sop != AIM_SEL_REPLACE) capture_sel_backup(ed);
        }
        aim_editor_poly_add_vertex(ed, doc_x, doc_y);
        break;
    case AIM_TOOL_CROP:
        ed->crop_has_rect = true;
        ed->crop_rect = aim_rect_make(doc_x, doc_y, 1, 1);
        break;
    case AIM_TOOL_MEASURE:
        ed->measure_active = true;
        ed->measure_x0 = doc_x;
        ed->measure_y0 = doc_y;
        ed->measure_x1 = doc_x;
        ed->measure_y1 = doc_y;
        break;
    case AIM_TOOL_WAND:
        if (sop != AIM_SEL_REPLACE) capture_sel_backup(ed);
        aim_doc_sel_magic_wand(ed->doc, doc_x, doc_y, ed->wand_tolerance, ed->wand_sample_merged);
        if (sop != AIM_SEL_REPLACE && ed->sel_op_backup) {
            aim_doc_sel_combine(ed->doc, ed->sel_op_backup, sop);
        }
        if (ed->macro_rec && ed->macro_rec->active) {
            aim_macro_recordf(ed->macro_rec, "SELECTWAND %ld %ld %u%s",
                              (long)doc_x, (long)doc_y, (unsigned)ed->wand_tolerance,
                              ed->wand_sample_merged ? " MERGED" : "");
        }
        ed->dragging = false;
        break;
    case AIM_TOOL_MOVE: {
        AimLayer *l = aim_doc_active_layer(ed->doc);
        if (l && !l->locked) {
            ed->move_orig_ox = l->offset_x;
            ed->move_orig_oy = l->offset_y;
            /* Compute tight non-transparent content bounding box once so moving a
             * sparse text/logo/brush layer only recomposites its painted pixels! */
            int32_t bx0 = l->width, by0 = l->height, bx1 = -1, by1 = -1;
            for (int32_t y = 0; y < l->height; y++) {
                const AimPixel *row = l->pixels + (size_t)y * (size_t)l->width;
                for (int32_t x = 0; x < l->width; x++) {
                    if (row[x].a != 0U) {
                        if (x < bx0) bx0 = x;
                        if (x > bx1) bx1 = x;
                        if (y < by0) by0 = y;
                        if (y > by1) by1 = y;
                    }
                }
            }
            if (bx1 >= bx0 && by1 >= by0) {
                ed->move_content_bbox = aim_rect_make(bx0, by0, bx1 - bx0 + 1, by1 - by0 + 1);
            } else {
                ed->move_content_bbox = aim_rect_make(0, 0, 0, 0);
            }
            aim_doc_undo_begin_offset(ed->doc, ed->doc->active_layer, "Move Layer");
        } else {
            ed->dragging = false;
        }
        break;
    }
    case AIM_TOOL_LINE:
    case AIM_TOOL_RECT:
    case AIM_TOOL_ELLIPSE:
    case AIM_TOOL_GRADIENT:
        /* Rubber-band previewed while dragging; committed on pointer_up */
        break;
    default:
        break;
    }
}

static void stroke_active_segment(AimEditorState *ed, int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    if (x0 == x1 && y0 == y1) return;
    switch (ed->active_tool) {
    case AIM_TOOL_BRUSH:
    case AIM_TOOL_ERASER:
        apply_pressure_stroke(ed, x0, y0, x1, y1, ed->active_tool == AIM_TOOL_ERASER);
        if (ed->macro_rec && ed->macro_rec->active) {
            aim_macro_recordf(ed->macro_rec, "%s %ld %ld %ld %ld",
                              ed->active_tool == AIM_TOOL_ERASER ? "ERASELINE" : "LINE",
                              (long)x0, (long)y0, (long)x1, (long)y1);
        }
        break;
    case AIM_TOOL_CLONE:
        aim_tool_clone_stroke(ed->doc, &ed->brush, x0, y0, x1, y1,
                              ed->clone_offset_x, ed->clone_offset_y);
        break;
    case AIM_TOOL_HEAL:
        aim_tool_heal_stroke(ed->doc, &ed->brush, x0, y0, x1, y1,
                             ed->clone_offset_x, ed->clone_offset_y);
        break;
    case AIM_TOOL_DODGE:
    case AIM_TOOL_BURN:
    case AIM_TOOL_SPONGE:
        apply_tone_stroke_sym(ed, x0, y0, x1, y1);
        break;
    case AIM_TOOL_SMUDGE:
        aim_tool_smudge_stroke(ed->doc, &ed->brush, &ed->smudge, x0, y0, x1, y1,
                               ed->smudge_strength);
        break;
    default:
        break;
    }
}

/* Smooth C1-continuous quadratic Bezier midpoint interpolation for freehand strokes:
 * turns sparse fast-mouse reports into smooth curves instead of angular polylines! */
static void stroke_smooth_to(AimEditorState *ed, int32_t doc_x, int32_t doc_y) {
    int32_t p1x = ed->last_doc_x;
    int32_t p1y = ed->last_doc_y;
    int32_t mx  = (p1x + doc_x) / 2;
    int32_t my  = (p1y + doc_y) / 2;

    if (!ed->stroke_has_mid) {
        stroke_active_segment(ed, p1x, p1y, mx, my);
        ed->stroke_has_mid = true;
        ed->stroke_mid_x = mx;
        ed->stroke_mid_y = my;
        return;
    }

    int32_t p0x = ed->stroke_mid_x;
    int32_t p0y = ed->stroke_mid_y;
    int32_t dx = mx - p0x; if (dx < 0) dx = -dx;
    int32_t dy = my - p0y; if (dy < 0) dy = -dy;
    int32_t span = dx + dy;

    if (span <= 6) {
        stroke_active_segment(ed, p0x, p0y, mx, my);
    } else {
        int32_t steps = span / 6;
        if (steps < 3)  steps = 3;
        if (steps > 12) steps = 12;
        int32_t den = steps * steps;
        int32_t half_den = den / 2;
        int32_t prev_x = p0x, prev_y = p0y;
        for (int32_t s = 1; s <= steps; s++) {
            int32_t u = steps - s;
            int32_t w0 = u * u;
            int32_t w1 = 2 * u * s;
            int32_t w2 = s * s;
            int32_t nx = (w0 * p0x + w1 * p1x + w2 * mx + half_den) / den;
            int32_t ny = (w0 * p0y + w1 * p1y + w2 * my + half_den) / den;
            stroke_active_segment(ed, prev_x, prev_y, nx, ny);
            prev_x = nx;
            prev_y = ny;
        }
    }
    ed->stroke_mid_x = mx;
    ed->stroke_mid_y = my;
}

void aim_editor_pointer_move(AimEditorState *ed, int32_t doc_x, int32_t doc_y) {
    if (!ed || !ed->doc || !ed->dragging) return;

    ed->hover_valid = true;
    ed->hover_doc_x = doc_x;
    ed->hover_doc_y = doc_y;

    switch (ed->active_tool) {
    case AIM_TOOL_BRUSH:
    case AIM_TOOL_ERASER:
        if (ed->pp_active) {
            pp_move_line(ed, ed->last_doc_x, ed->last_doc_y, doc_x, doc_y,
                         ed->active_tool == AIM_TOOL_ERASER);
            break;
        }
        /* fallthrough */
    case AIM_TOOL_CLONE:
    case AIM_TOOL_HEAL:
    case AIM_TOOL_DODGE:
    case AIM_TOOL_BURN:
    case AIM_TOOL_SPONGE:
    case AIM_TOOL_SMUDGE:
        stroke_smooth_to(ed, doc_x, doc_y);
        break;
    case AIM_TOOL_PEN:
        if (ed->path_active_node >= 0 && ed->path_active_node < ed->path_count) {
            AimBezierNode *nd = &ed->path_nodes[ed->path_active_node];
            int32_t hdx = doc_x - nd->x;
            int32_t hdy = doc_y - nd->y;
            if ((hdx < 0 ? -hdx : hdx) + (hdy < 0 ? -hdy : hdy) >= 3) {
                nd->out_x = doc_x;
                nd->out_y = doc_y;
                nd->in_x  = nd->x - hdx;
                nd->in_y  = nd->y - hdy;
                nd->has_handles = true;
            }
        }
        break;
    case AIM_TOOL_MARQUEE: {
        int32_t x0 = ed->drag_start_x < doc_x ? ed->drag_start_x : doc_x;
        int32_t y0 = ed->drag_start_y < doc_y ? ed->drag_start_y : doc_y;
        int32_t x1 = ed->drag_start_x > doc_x ? ed->drag_start_x : doc_x;
        int32_t y1 = ed->drag_start_y > doc_y ? ed->drag_start_y : doc_y;
        aim_doc_set_selection(ed->doc, aim_rect_make(x0, y0, x1 - x0 + 1, y1 - y0 + 1));
        if (ed->active_sel_op != AIM_SEL_REPLACE && ed->sel_op_backup) {
            aim_doc_sel_combine(ed->doc, ed->sel_op_backup, ed->active_sel_op);
        }
        break;
    }
    case AIM_TOOL_ELLIPSE_SEL: {
        int32_t x0 = ed->drag_start_x < doc_x ? ed->drag_start_x : doc_x;
        int32_t y0 = ed->drag_start_y < doc_y ? ed->drag_start_y : doc_y;
        int32_t x1 = ed->drag_start_x > doc_x ? ed->drag_start_x : doc_x;
        int32_t y1 = ed->drag_start_y > doc_y ? ed->drag_start_y : doc_y;
        aim_doc_sel_ellipse(ed->doc, aim_rect_make(x0, y0, x1 - x0 + 1, y1 - y0 + 1));
        if (ed->active_sel_op != AIM_SEL_REPLACE && ed->sel_op_backup) {
            aim_doc_sel_combine(ed->doc, ed->sel_op_backup, ed->active_sel_op);
        }
        break;
    }
    case AIM_TOOL_LASSO:
        if (ed->lasso_pts && ed->lasso_count < AIM_MAX_LASSO_PTS) {
            AimPoint prev = ed->lasso_pts[ed->lasso_count - 1];
            int32_t dx = doc_x - prev.x; if (dx < 0) dx = -dx;
            int32_t dy = doc_y - prev.y; if (dy < 0) dy = -dy;
            if (dx + dy >= 2) {
                ed->lasso_pts[ed->lasso_count++] = (AimPoint){ doc_x, doc_y };
            }
        }
        break;
    case AIM_TOOL_MOVE:
        aim_doc_set_layer_offset_tight(ed->doc, ed->doc->active_layer,
                                       ed->move_orig_ox + (doc_x - ed->drag_start_x),
                                       ed->move_orig_oy + (doc_y - ed->drag_start_y),
                                       ed->move_content_bbox);
        break;
    case AIM_TOOL_CROP: {
        int32_t x0 = ed->drag_start_x < doc_x ? ed->drag_start_x : doc_x;
        int32_t y0 = ed->drag_start_y < doc_y ? ed->drag_start_y : doc_y;
        int32_t x1 = ed->drag_start_x > doc_x ? ed->drag_start_x : doc_x;
        int32_t y1 = ed->drag_start_y > doc_y ? ed->drag_start_y : doc_y;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 >= ed->doc->width)  x1 = ed->doc->width - 1;
        if (y1 >= ed->doc->height) y1 = ed->doc->height - 1;
        if (x1 >= x0 && y1 >= y0) {
            ed->crop_rect = aim_rect_make(x0, y0, x1 - x0 + 1, y1 - y0 + 1);
            ed->crop_has_rect = true;
        }
        break;
    }
    case AIM_TOOL_MEASURE:
        ed->measure_active = true;
        ed->measure_x1 = doc_x;
        ed->measure_y1 = doc_y;
        break;
    default:
        break;
    }

    ed->last_doc_x = doc_x;
    ed->last_doc_y = doc_y;
}

void aim_editor_pointer_up(AimEditorState *ed, int32_t doc_x, int32_t doc_y) {
    if (!ed || !ed->doc || !ed->dragging) return;

    switch (ed->active_tool) {
    case AIM_TOOL_BRUSH:
    case AIM_TOOL_ERASER:
    case AIM_TOOL_CLONE:
    case AIM_TOOL_HEAL:
    case AIM_TOOL_DODGE:
    case AIM_TOOL_BURN:
    case AIM_TOOL_SPONGE:
        if (ed->pp_active) {
            ed->pp_active = false;
            ed->pp_has_prev = false;
        } else if (ed->stroke_has_mid) {
            stroke_active_segment(ed, ed->stroke_mid_x, ed->stroke_mid_y,
                                  ed->last_doc_x, ed->last_doc_y);
            ed->stroke_has_mid = false;
        }
        aim_doc_undo_commit(ed->doc);
        break;
    case AIM_TOOL_PEN:
        ed->path_active_node = -1;
        break;
    case AIM_TOOL_SMUDGE:
        if (ed->stroke_has_mid) {
            stroke_active_segment(ed, ed->stroke_mid_x, ed->stroke_mid_y,
                                  ed->last_doc_x, ed->last_doc_y);
            ed->stroke_has_mid = false;
        }
        ed->smudge.active = false;
        aim_doc_undo_commit(ed->doc);
        break;
    case AIM_TOOL_LINE: {
        aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                  aim_doc_effective_clip(ed->doc), "Line");
        AimPoint p0[8], p1[8];
        int32_t n = aim_editor_symmetry_points(ed, ed->drag_start_x, ed->drag_start_y, p0);
        aim_editor_symmetry_points(ed, doc_x, doc_y, p1);
        for (int32_t i = 0; i < n; i++) {
            aim_tool_draw_line_shape(ed->doc, &ed->brush,
                                     p0[i].x, p0[i].y, p1[i].x, p1[i].y, ed->fg_color);
        }
        aim_doc_undo_commit(ed->doc);
        if (ed->macro_rec && ed->macro_rec->active) {
            aim_macro_sync_fg(ed->macro_rec, ed->fg_color);
            aim_macro_sync_brush(ed->macro_rec, &ed->brush);
            aim_macro_recordf(ed->macro_rec, "LINE %ld %ld %ld %ld",
                              (long)ed->drag_start_x, (long)ed->drag_start_y,
                              (long)doc_x, (long)doc_y);
        }
        break;
    }
    case AIM_TOOL_RECT: {
        int32_t x0 = ed->drag_start_x < doc_x ? ed->drag_start_x : doc_x;
        int32_t y0 = ed->drag_start_y < doc_y ? ed->drag_start_y : doc_y;
        int32_t x1 = ed->drag_start_x > doc_x ? ed->drag_start_x : doc_x;
        int32_t y1 = ed->drag_start_y > doc_y ? ed->drag_start_y : doc_y;
        aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                  aim_doc_effective_clip(ed->doc), "Rect");
        aim_tool_draw_rect_shape(ed->doc, aim_rect_make(x0, y0, x1 - x0 + 1, y1 - y0 + 1),
                                 ed->fg_color, ed->shape_filled, ed->shape_border);
        aim_doc_undo_commit(ed->doc);
        if (ed->macro_rec && ed->macro_rec->active) {
            aim_macro_sync_fg(ed->macro_rec, ed->fg_color);
            if (ed->shape_filled) {
                aim_macro_recordf(ed->macro_rec, "RECT %ld %ld %ld %ld FILL",
                                  (long)x0, (long)y0, (long)(x1 - x0 + 1), (long)(y1 - y0 + 1));
            } else {
                aim_macro_recordf(ed->macro_rec, "RECT %ld %ld %ld %ld OUTLINE %ld",
                                  (long)x0, (long)y0, (long)(x1 - x0 + 1), (long)(y1 - y0 + 1),
                                  (long)(ed->shape_border > 0 ? ed->shape_border : 2));
            }
        }
        break;
    }
    case AIM_TOOL_ELLIPSE: {
        int32_t x0 = ed->drag_start_x < doc_x ? ed->drag_start_x : doc_x;
        int32_t y0 = ed->drag_start_y < doc_y ? ed->drag_start_y : doc_y;
        int32_t x1 = ed->drag_start_x > doc_x ? ed->drag_start_x : doc_x;
        int32_t y1 = ed->drag_start_y > doc_y ? ed->drag_start_y : doc_y;
        aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                  aim_doc_effective_clip(ed->doc), "Ellipse");
        aim_tool_draw_ellipse_shape(ed->doc, aim_rect_make(x0, y0, x1 - x0 + 1, y1 - y0 + 1),
                                    ed->fg_color, ed->shape_filled, ed->shape_border);
        aim_doc_undo_commit(ed->doc);
        if (ed->macro_rec && ed->macro_rec->active) {
            aim_macro_sync_fg(ed->macro_rec, ed->fg_color);
            if (ed->shape_filled) {
                aim_macro_recordf(ed->macro_rec, "ELLIPSE %ld %ld %ld %ld FILL",
                                  (long)x0, (long)y0, (long)(x1 - x0 + 1), (long)(y1 - y0 + 1));
            } else {
                aim_macro_recordf(ed->macro_rec, "ELLIPSE %ld %ld %ld %ld OUTLINE %ld",
                                  (long)x0, (long)y0, (long)(x1 - x0 + 1), (long)(y1 - y0 + 1),
                                  (long)(ed->shape_border > 0 ? ed->shape_border : 2));
            }
        }
        break;
    }
    case AIM_TOOL_GRADIENT: {
        aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                  aim_doc_effective_clip(ed->doc), "Gradient");
        if (ed->grad_mode == AIM_GRAD_MULTI_STOP) {
            aim_tool_gradient_ramp(ed->doc, ed->drag_start_x, ed->drag_start_y, doc_x, doc_y,
                                   &ed->grad_ramp, ed->grad_type, ed->grad_reverse, ed->grad_dither);
        } else {
            AimPixel c0 = ed->grad_reverse ? ed->bg_color : ed->fg_color;
            AimPixel c1 = ed->grad_reverse ? ed->fg_color : ed->bg_color;
            if (ed->grad_mode == AIM_GRAD_FG_TRANSPARENT && ed->grad_reverse) {
                c0 = aim_rgba(ed->fg_color.r, ed->fg_color.g, ed->fg_color.b, 0);
                c1 = ed->fg_color;
            }
            aim_tool_gradient(ed->doc, ed->drag_start_x, ed->drag_start_y, doc_x, doc_y,
                              c0, c1, ed->grad_type,
                              (ed->grad_mode == AIM_GRAD_FG_TRANSPARENT && !ed->grad_reverse)
                                  ? AIM_GRAD_FG_TRANSPARENT : AIM_GRAD_FG_BG,
                              ed->grad_dither);
        }
        aim_doc_undo_commit(ed->doc);
        if (ed->macro_rec && ed->macro_rec->active) {
            static const char *gt_names[4] = { "LINEAR", "RADIAL", "REFLECTED", "DIAMOND" };
            int gti = (int)ed->grad_type;
            if (gti < 0 || gti > 3) gti = 0;
            aim_macro_sync_fg(ed->macro_rec, ed->fg_color);
            aim_macro_sync_bg(ed->macro_rec, ed->bg_color);
            aim_macro_recordf(ed->macro_rec, "GRADIENT %ld %ld %ld %ld %s %s%s%s",
                              (long)ed->drag_start_x, (long)ed->drag_start_y,
                              (long)doc_x, (long)doc_y, gt_names[gti],
                              ed->grad_mode == AIM_GRAD_FG_TRANSPARENT ? "FGALPHA" : "FGBG",
                              ed->grad_reverse ? " REVERSE" : "",
                              ed->grad_dither ? " DITHER" : "");
        }
        break;
    }
    case AIM_TOOL_MARQUEE:
    case AIM_TOOL_ELLIPSE_SEL:
        if (ed->drag_start_x == doc_x && ed->drag_start_y == doc_y &&
            ed->active_sel_op == AIM_SEL_REPLACE) {
            aim_doc_clear_selection(ed->doc);
            if (ed->macro_rec && ed->macro_rec->active) aim_macro_record(ed->macro_rec, "SELECTNONE");
        } else if (ed->macro_rec && ed->macro_rec->active) {
            static const char *op_names[4] = { "REPLACE", "ADD", "SUB", "INTERSECT" };
            int oi = (int)ed->active_sel_op;
            if (oi < 0 || oi > 3) oi = 0;
            int32_t sx0 = ed->drag_start_x < doc_x ? ed->drag_start_x : doc_x;
            int32_t sy0 = ed->drag_start_y < doc_y ? ed->drag_start_y : doc_y;
            int32_t sx1 = ed->drag_start_x > doc_x ? ed->drag_start_x : doc_x;
            int32_t sy1 = ed->drag_start_y > doc_y ? ed->drag_start_y : doc_y;
            aim_macro_recordf(ed->macro_rec, "%s %ld %ld %ld %ld %s",
                              ed->active_tool == AIM_TOOL_ELLIPSE_SEL ? "SELECTELLIPSE" : "SELECTRECT",
                              (long)sx0, (long)sy0, (long)(sx1 - sx0 + 1), (long)(sy1 - sy0 + 1),
                              op_names[oi]);
        }
        ed->active_sel_op = AIM_SEL_REPLACE;
        break;
    case AIM_TOOL_LASSO:
        if (ed->lasso_pts && ed->lasso_count >= 3) {
            aim_doc_sel_polygon(ed->doc, ed->lasso_pts, ed->lasso_count);
            if (ed->active_sel_op != AIM_SEL_REPLACE && ed->sel_op_backup) {
                aim_doc_sel_combine(ed->doc, ed->sel_op_backup, ed->active_sel_op);
            }
        } else if (ed->active_sel_op == AIM_SEL_REPLACE) {
            aim_doc_clear_selection(ed->doc);
        }
        ed->lasso_count = 0;
        ed->active_sel_op = AIM_SEL_REPLACE;
        break;
    case AIM_TOOL_MOVE:
        aim_doc_undo_commit(ed->doc);
        if (ed->macro_rec && ed->macro_rec->active) {
            AimLayer *ml = aim_doc_active_layer(ed->doc);
            if (ml && (ml->offset_x != ed->move_orig_ox || ml->offset_y != ed->move_orig_oy)) {
                aim_macro_recordf(ed->macro_rec, "MOVELAYER %ld %ld",
                                  (long)ml->offset_x, (long)ml->offset_y);
            }
        }
        break;
    case AIM_TOOL_CROP:
        if (ed->crop_rect.w < 2 || ed->crop_rect.h < 2) {
            ed->crop_has_rect = false;
        }
        break;
    case AIM_TOOL_MEASURE:
        ed->measure_x1 = doc_x;
        ed->measure_y1 = doc_y;
        break;
    default:
        break;
    }

    ed->dragging = false;
}

bool aim_editor_poly_add_vertex(AimEditorState *ed, int32_t doc_x, int32_t doc_y) {
    if (!ed || !ed->doc || !ed->lasso_pts) return false;
    if (!ed->poly_active) {
        ed->lasso_count = 0;
        ed->poly_active = true;
    }
    /* Close polygon if clicking near first vertex or double-clicking last vertex */
    if (ed->lasso_count >= 3) {
        int32_t dx0 = doc_x - ed->lasso_pts[0].x; if (dx0 < 0) dx0 = -dx0;
        int32_t dy0 = doc_y - ed->lasso_pts[0].y; if (dy0 < 0) dy0 = -dy0;
        int32_t dxl = doc_x - ed->lasso_pts[ed->lasso_count - 1].x; if (dxl < 0) dxl = -dxl;
        int32_t dyl = doc_y - ed->lasso_pts[ed->lasso_count - 1].y; if (dyl < 0) dyl = -dyl;
        if ((dx0 <= 6 && dy0 <= 6) || (dxl <= 3 && dyl <= 3)) {
            return aim_editor_poly_finish(ed);
        }
    }
    if (ed->lasso_count < AIM_MAX_LASSO_PTS) {
        ed->lasso_pts[ed->lasso_count++] = (AimPoint){ doc_x, doc_y };
    }
    return false;
}

bool aim_editor_poly_finish(AimEditorState *ed) {
    if (!ed || !ed->doc) return false;
    bool ok = false;
    if (ed->poly_active && ed->lasso_pts && ed->lasso_count >= 3) {
        aim_doc_sel_polygon(ed->doc, ed->lasso_pts, ed->lasso_count);
        if (ed->active_sel_op != AIM_SEL_REPLACE && ed->sel_op_backup) {
            aim_doc_sel_combine(ed->doc, ed->sel_op_backup, ed->active_sel_op);
        }
        ok = true;
    }
    ed->poly_active = false;
    ed->lasso_count = 0;
    ed->active_sel_op = AIM_SEL_REPLACE;
    return ok;
}

void aim_editor_poly_pop_vertex(AimEditorState *ed) {
    if (!ed || !ed->poly_active) return;
    if (ed->lasso_count > 0) ed->lasso_count--;
    if (ed->lasso_count == 0) ed->poly_active = false;
}

void aim_editor_poly_cancel(AimEditorState *ed) {
    if (!ed) return;
    ed->poly_active = false;
    ed->lasso_count = 0;
}

bool aim_editor_crop_apply(AimEditorState *ed) {
    if (!ed || !ed->doc || !ed->crop_has_rect) return false;
    if (ed->crop_rect.w < 2 || ed->crop_rect.h < 2) return false;
    bool ok;
    if (ed->crop_layer_only) {
        ok = aim_transform_crop_layer(ed->doc, ed->doc->active_layer, ed->crop_rect);
    } else {
        ok = aim_transform_crop_canvas(ed->doc, ed->crop_rect, ed->crop_delete_pixels);
        if (ok && ed->macro_rec && ed->macro_rec->active) {
            aim_macro_recordf(ed->macro_rec, "CROP %ld %ld %ld %ld",
                              (long)ed->crop_rect.x, (long)ed->crop_rect.y,
                              (long)ed->crop_rect.w, (long)ed->crop_rect.h);
        }
    }
    ed->crop_has_rect = false;
    return ok;
}

void aim_editor_crop_cancel(AimEditorState *ed) {
    if (!ed) return;
    ed->crop_has_rect = false;
}

bool aim_editor_path_stroke(AimEditorState *ed) {
    if (!ed || !ed->doc || ed->path_count < 2) return false;
    aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                              aim_doc_effective_clip(ed->doc), "Stroke Path");
    aim_tool_stroke_path(ed->doc, &ed->brush, ed->path_nodes, ed->path_count,
                         ed->path_closed, ed->fg_color);
    aim_doc_undo_commit(ed->doc);
    return true;
}

bool aim_editor_path_to_selection(AimEditorState *ed) {
    if (!ed || !ed->doc || ed->path_count < 3) return false;
    AimPoint *pts = (AimPoint *)malloc(AIM_MAX_LASSO_PTS * sizeof(AimPoint));
    if (!pts) return false;
    int32_t n = aim_tool_bezier_flatten(ed->path_nodes, ed->path_count, true,
                                        pts, AIM_MAX_LASSO_PTS);
    bool ok = false;
    if (n >= 3) {
        aim_doc_sel_polygon(ed->doc, pts, n);
        ok = true;
    }
    free(pts);
    return ok;
}

void aim_editor_path_pop_node(AimEditorState *ed) {
    if (!ed) return;
    if (ed->path_closed) {
        ed->path_closed = false;
    } else if (ed->path_count > 0) {
        ed->path_count--;
    }
    ed->path_active_node = -1;
}

void aim_editor_path_clear(AimEditorState *ed) {
    if (!ed) return;
    ed->path_count = 0;
    ed->path_closed = false;
    ed->path_active_node = -1;
}

void aim_editor_pointer_hover(AimEditorState *ed, int32_t doc_x, int32_t doc_y, bool inside) {
    if (!ed) return;
    ed->hover_valid = inside;
    ed->hover_doc_x = doc_x;
    ed->hover_doc_y = doc_y;
}

bool aim_tool_uses_brush_cursor(AimToolType tool) {
    return tool == AIM_TOOL_BRUSH || tool == AIM_TOOL_ERASER ||
           tool == AIM_TOOL_CLONE || tool == AIM_TOOL_HEAL ||
           tool == AIM_TOOL_SMUDGE || tool == AIM_TOOL_DODGE ||
           tool == AIM_TOOL_BURN || tool == AIM_TOOL_SPONGE;
}

bool aim_tool_has_rubberband(AimToolType tool) {
    return tool == AIM_TOOL_LINE || tool == AIM_TOOL_RECT ||
           tool == AIM_TOOL_ELLIPSE || tool == AIM_TOOL_GRADIENT;
}

static uint32_t measure_isqrt_u32(uint32_t n) {
    uint32_t res = 0;
    uint32_t bit = 1U << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

void aim_measure_compute(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                         int32_t *out_dx, int32_t *out_dy,
                         int32_t *out_dist_x10, int32_t *out_angle_deg_x10) {
    int32_t dx = x1 - x0;
    int32_t dy = y1 - y0;
    int32_t adx = dx < 0 ? -dx : dx;
    int32_t ady = dy < 0 ? -dy : dy;

    uint32_t dist10 = 0;
    if (adx <= 4096 && ady <= 4096) {
        uint32_t d2 = (uint32_t)adx * (uint32_t)adx + (uint32_t)ady * (uint32_t)ady;
        dist10 = measure_isqrt_u32(d2 * 100U + 25U);
    } else {
        uint32_t d2 = (uint32_t)adx * (uint32_t)adx + (uint32_t)ady * (uint32_t)ady;
        dist10 = measure_isqrt_u32(d2) * 10U;
    }

    int32_t ang10 = 0;
    if (adx > 0 || ady > 0) {
        /* Octant-reduced atan in tenths of degrees, screen coords (+X right, -Y up -> standard CCW angle) */
        int32_t my = -dy; /* standard math +Y up so dragging up-right is +45.0 deg */
        int32_t amy = my < 0 ? -my : my;
        int32_t base;
        if (adx >= amy) {
            int32_t t = (amy * 1024) / (adx > 0 ? adx : 1);
            base = (450 * t + ((162 * t * (1024 - t)) >> 10)) >> 10;
        } else {
            int32_t t = (adx * 1024) / (amy > 0 ? amy : 1);
            base = 900 - ((450 * t + ((162 * t * (1024 - t)) >> 10)) >> 10);
        }
        if (dx >= 0 && my >= 0)      ang10 = base;
        else if (dx < 0 && my >= 0)  ang10 = 1800 - base;
        else if (dx < 0 && my < 0)   ang10 = -(1800 - base);
        else                         ang10 = -base;
    }

    if (out_dx) *out_dx = dx;
    if (out_dy) *out_dy = dy;
    if (out_dist_x10) *out_dist_x10 = (int32_t)dist10;
    if (out_angle_deg_x10) *out_angle_deg_x10 = ang10;
}

/*
 * Builds a 4-layer Amiga Boing-inspired demonstration artwork showcasing
 * RGBA transparency, Multiply shadow, Screen glow, and Overlay specular lighting.
 */
void aim_editor_create_demo_artwork(AimDocument *doc) {
    if (!doc || doc->layer_count < 1) return;

    int32_t w = doc->width;
    int32_t h = doc->height;

    /* Layer 0: Deep RTG Twilight Gradient Backdrop */
    AimLayer *bg = doc->layers[0];
    snprintf(bg->name, sizeof(bg->name), "Sky Gradient");
    for (int32_t y = 0; y < h; y++) {
        uint8_t r = (uint8_t)(18 + (y * 36) / h);
        uint8_t g = (uint8_t)(28 + (y * 54) / h);
        uint8_t b = (uint8_t)(64 + (y * 92) / h);
        for (int32_t x = 0; x < w; x++) {
            /* Subtle purple grid lines like classic Amiga demos */
            bool grid = ((x % 32) == 0 || (y % 32) == 0);
            if (grid) {
                bg->pixels[(size_t)y * (size_t)w + (size_t)x] =
                    aim_rgba((uint8_t)(r + 28), (uint8_t)(g + 16), (uint8_t)(b + 38), 255);
            } else {
                bg->pixels[(size_t)y * (size_t)w + (size_t)x] = aim_rgba(r, g, b, 255);
            }
        }
    }

    /* Layer 1: Multiply Drop Shadow */
    int32_t sh_idx = aim_doc_add_layer(doc, "Drop Shadow", aim_rgba(0, 0, 0, 0));
    if (sh_idx >= 0) {
        AimLayer *sh = doc->layers[sh_idx];
        sh->blend_mode = AIM_BLEND_MULTIPLY;
        sh->opacity = 165;
        int32_t cx = w / 2 + 28;
        int32_t cy = h / 2 + 24;
        int32_t rad = (w < h ? w : h) / 3;
        for (int32_t y = 0; y < h; y++) {
            int32_t dy = y - cy;
            for (int32_t x = 0; x < w; x++) {
                int32_t dx = x - cx;
                uint32_t dist = isqrt_demo((uint32_t)(dx * dx + dy * dy));
                if ((int32_t)dist < rad + 18) {
                    int32_t a = 255;
                    if ((int32_t)dist > rad - 14) {
                        a = ((rad + 18 - (int32_t)dist) * 255) / 32;
                    }
                    if (a > 0) {
                        sh->pixels[(size_t)y * (size_t)w + (size_t)x] = aim_rgba(24, 18, 42, (uint8_t)a);
                    }
                }
            }
        }
    }

    /* Layer 2: Checkered Boing Sphere (Normal, RGBA anti-aliased edge) */
    int32_t sp_idx = aim_doc_add_layer(doc, "Boing Sphere", aim_rgba(0, 0, 0, 0));
    if (sp_idx >= 0) {
        AimLayer *sp = doc->layers[sp_idx];
        int32_t cx = w / 2;
        int32_t cy = h / 2;
        int32_t rad = (w < h ? w : h) / 3;
        int32_t r2 = rad * rad;
        for (int32_t y = 0; y < h; y++) {
            int32_t dy = y - cy;
            for (int32_t x = 0; x < w; x++) {
                int32_t dx = x - cx;
                int32_t d2 = dx * dx + dy * dy;
                if (d2 <= r2) {
                    int32_t z = (int32_t)isqrt_demo((uint32_t)(r2 - d2));
                    /* Tilted spherical checkerboard pattern */
                    int32_t u = (dx * 6 + dy * 2) / (rad > 1 ? rad : 1);
                    int32_t v = (dy * 6 - dx * 2) / (rad > 1 ? rad : 1);
                    bool red = (((u + 16) ^ (v + 16)) & 1) != 0;

                    /* Simple Lambertian shading from upper-left light */
                    int32_t shade = 95 + ((-dx * 90 - dy * 90 + z * 140) / (rad > 1 ? rad : 1));
                    if (shade < 45) shade = 45;
                    if (shade > 255) shade = 255;

                    uint8_t cr = red ? (uint8_t)shade : (uint8_t)((shade * 245) / 255);
                    uint8_t cg = red ? (uint8_t)((shade * 38) / 255) : (uint8_t)((shade * 245) / 255);
                    uint8_t cb = red ? (uint8_t)((shade * 42) / 255) : (uint8_t)((shade * 250) / 255);
                    sp->pixels[(size_t)y * (size_t)w + (size_t)x] = aim_rgba(cr, cg, cb, 255);
                }
            }
        }
    }

    /* Layer 3: Screen Specular Rim Glow */
    int32_t gl_idx = aim_doc_add_layer(doc, "Specular Glow", aim_rgba(0, 0, 0, 0));
    if (gl_idx >= 0) {
        AimLayer *gl = doc->layers[gl_idx];
        gl->blend_mode = AIM_BLEND_SCREEN;
        gl->opacity = 185;
        int32_t cx = w / 2 - ((w < h ? w : h) / 9);
        int32_t cy = h / 2 - ((w < h ? w : h) / 9);
        int32_t rad = (w < h ? w : h) / 5;
        for (int32_t y = 0; y < h; y++) {
            int32_t dy = y - cy;
            for (int32_t x = 0; x < w; x++) {
                int32_t dx = x - cx;
                uint32_t dist = isqrt_demo((uint32_t)(dx * dx + dy * dy));
                if ((int32_t)dist < rad) {
                    int32_t fall = ((rad - (int32_t)dist) * 255) / (rad > 1 ? rad : 1);
                    fall = (fall * fall) / 255;
                    gl->pixels[(size_t)y * (size_t)w + (size_t)x] =
                        aim_rgba(255, 220, 175, (uint8_t)fall);
                }
            }
        }
    }

    /* Layer 4: Empty transparent Paint Layer ready for immediate drawing */
    aim_doc_add_layer(doc, "Paint Layer", aim_rgba(0, 0, 0, 0));

    aim_doc_undo_clear(doc);
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    doc->modified = false;
}
