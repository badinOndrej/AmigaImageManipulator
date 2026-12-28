#include "aim_ui.h"
#include "aim_math.h"
#include "aim_widgets.h"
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
    ed->fg_color = aim_rgba(235, 64, 52, 255);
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
    ed->smudge_strength = 160;
    snprintf(ed->text_string, sizeof(ed->text_string), "TEXT");
    snprintf(ed->font_name, sizeof(ed->font_name), "helvetica.font");
    ed->font_size = 24;
    ed->zoom_pct = 100;
    ed->pan_x = 0;
    ed->pan_y = 0;
    ed->lasso_pts = (AimPoint *)malloc(AIM_MAX_LASSO_PTS * sizeof(AimPoint));
    ed->lasso_count = 0;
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

void aim_editor_zoom_in(AimEditorState *ed) {
    if (!ed) return;
    static const int32_t levels[] = { 25, 50, 100, 200, 300, 400 };
    for (int i = 0; i < 6; i++) {
        if (levels[i] > ed->zoom_pct) {
            ed->zoom_pct = levels[i];
            return;
        }
    }
}

void aim_editor_zoom_out(AimEditorState *ed) {
    if (!ed) return;
    static const int32_t levels[] = { 25, 50, 100, 200, 300, 400 };
    for (int i = 5; i >= 0; i--) {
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

void aim_editor_pointer_down(AimEditorState *ed, int32_t doc_x, int32_t doc_y) {
    aim_editor_pointer_down_ex(ed, doc_x, doc_y, false);
}

void aim_editor_pointer_down_ex(AimEditorState *ed, int32_t doc_x, int32_t doc_y, bool alt_held) {
    if (!ed || !ed->doc) return;
    ed->dragging = true;
    ed->drag_start_x = doc_x;
    ed->drag_start_y = doc_y;
    ed->last_doc_x = doc_x;
    ed->last_doc_y = doc_y;
    ed->hover_valid = true;
    ed->hover_doc_x = doc_x;
    ed->hover_doc_y = doc_y;

    switch (ed->active_tool) {
    case AIM_TOOL_BRUSH:
    case AIM_TOOL_ERASER:
        aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                  aim_doc_effective_clip(ed->doc),
                                  ed->active_tool == AIM_TOOL_ERASER ? "Eraser" : "Brush");
        aim_tool_stamp_dab(ed->doc, &ed->brush, doc_x, doc_y, ed->fg_color,
                           ed->active_tool == AIM_TOOL_ERASER);
        break;
    case AIM_TOOL_CLONE:
        if (alt_held || !ed->clone_has_src) {
            ed->clone_src_x = doc_x;
            ed->clone_src_y = doc_y;
            ed->clone_has_src = true;
            ed->dragging = false;
            snprintf(ed->status_text, sizeof(ed->status_text),
                     "Clone source set to (%ld, %ld)", (long)doc_x, (long)doc_y);
        } else {
            ed->clone_offset_x = ed->clone_src_x - doc_x;
            ed->clone_offset_y = ed->clone_src_y - doc_y;
            aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                      aim_doc_effective_clip(ed->doc), "Clone Stamp");
            aim_tool_clone_dab(ed->doc, &ed->brush, doc_x, doc_y,
                               ed->clone_src_x, ed->clone_src_y);
        }
        break;
    case AIM_TOOL_SMUDGE:
        aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                  aim_doc_effective_clip(ed->doc), "Smudge");
        aim_tool_smudge_begin(ed->doc, &ed->brush, &ed->smudge, doc_x, doc_y);
        break;
    case AIM_TOOL_TEXT:
        aim_text_render_layer(ed->doc, ed->text_string, ed->font_name, ed->font_size,
                              doc_x, doc_y, ed->fg_color);
        ed->dragging = false;
        break;
    case AIM_TOOL_FILL:
        aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                  aim_doc_effective_clip(ed->doc), "Fill");
        aim_tool_flood_fill(ed->doc, doc_x, doc_y, ed->fg_color, ed->fill_tolerance);
        aim_doc_undo_commit(ed->doc);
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
        aim_doc_set_selection(ed->doc, aim_rect_make(doc_x, doc_y, 1, 1));
        break;
    case AIM_TOOL_ELLIPSE_SEL:
        aim_doc_sel_ellipse(ed->doc, aim_rect_make(doc_x, doc_y, 2, 2));
        break;
    case AIM_TOOL_LASSO:
        ed->lasso_count = 0;
        if (ed->lasso_pts) {
            ed->lasso_pts[ed->lasso_count++] = (AimPoint){ doc_x, doc_y };
        }
        break;
    case AIM_TOOL_WAND:
        aim_doc_sel_magic_wand(ed->doc, doc_x, doc_y, ed->wand_tolerance, ed->wand_sample_merged);
        ed->dragging = false;
        break;
    case AIM_TOOL_MOVE: {
        AimLayer *l = aim_doc_active_layer(ed->doc);
        if (l && !l->locked) {
            ed->move_orig_ox = l->offset_x;
            ed->move_orig_oy = l->offset_y;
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

void aim_editor_pointer_move(AimEditorState *ed, int32_t doc_x, int32_t doc_y) {
    if (!ed || !ed->doc || !ed->dragging) return;

    ed->hover_valid = true;
    ed->hover_doc_x = doc_x;
    ed->hover_doc_y = doc_y;

    switch (ed->active_tool) {
    case AIM_TOOL_BRUSH:
    case AIM_TOOL_ERASER:
        aim_tool_stroke_line(ed->doc, &ed->brush,
                             ed->last_doc_x, ed->last_doc_y, doc_x, doc_y,
                             ed->fg_color, ed->active_tool == AIM_TOOL_ERASER);
        break;
    case AIM_TOOL_CLONE:
        aim_tool_clone_stroke(ed->doc, &ed->brush,
                              ed->last_doc_x, ed->last_doc_y, doc_x, doc_y,
                              ed->clone_offset_x, ed->clone_offset_y);
        break;
    case AIM_TOOL_SMUDGE:
        aim_tool_smudge_stroke(ed->doc, &ed->brush, &ed->smudge,
                               ed->last_doc_x, ed->last_doc_y, doc_x, doc_y,
                               ed->smudge_strength);
        break;
    case AIM_TOOL_MARQUEE: {
        int32_t x0 = ed->drag_start_x < doc_x ? ed->drag_start_x : doc_x;
        int32_t y0 = ed->drag_start_y < doc_y ? ed->drag_start_y : doc_y;
        int32_t x1 = ed->drag_start_x > doc_x ? ed->drag_start_x : doc_x;
        int32_t y1 = ed->drag_start_y > doc_y ? ed->drag_start_y : doc_y;
        aim_doc_set_selection(ed->doc, aim_rect_make(x0, y0, x1 - x0 + 1, y1 - y0 + 1));
        break;
    }
    case AIM_TOOL_ELLIPSE_SEL: {
        int32_t x0 = ed->drag_start_x < doc_x ? ed->drag_start_x : doc_x;
        int32_t y0 = ed->drag_start_y < doc_y ? ed->drag_start_y : doc_y;
        int32_t x1 = ed->drag_start_x > doc_x ? ed->drag_start_x : doc_x;
        int32_t y1 = ed->drag_start_y > doc_y ? ed->drag_start_y : doc_y;
        aim_doc_sel_ellipse(ed->doc, aim_rect_make(x0, y0, x1 - x0 + 1, y1 - y0 + 1));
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
        aim_doc_set_layer_offset(ed->doc, ed->doc->active_layer,
                                 ed->move_orig_ox + (doc_x - ed->drag_start_x),
                                 ed->move_orig_oy + (doc_y - ed->drag_start_y));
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
        aim_doc_undo_commit(ed->doc);
        break;
    case AIM_TOOL_SMUDGE:
        ed->smudge.active = false;
        aim_doc_undo_commit(ed->doc);
        break;
    case AIM_TOOL_LINE:
        aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                  aim_doc_effective_clip(ed->doc), "Line");
        aim_tool_draw_line_shape(ed->doc, &ed->brush,
                                 ed->drag_start_x, ed->drag_start_y,
                                 doc_x, doc_y, ed->fg_color);
        aim_doc_undo_commit(ed->doc);
        break;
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
        break;
    }
    case AIM_TOOL_GRADIENT: {
        AimPixel c0 = ed->grad_reverse ? ed->bg_color : ed->fg_color;
        AimPixel c1 = ed->grad_reverse ? ed->fg_color : ed->bg_color;
        if (ed->grad_mode == AIM_GRAD_FG_TRANSPARENT && ed->grad_reverse) {
            c0 = aim_rgba(ed->fg_color.r, ed->fg_color.g, ed->fg_color.b, 0);
            c1 = ed->fg_color;
        }
        aim_doc_undo_begin_region(ed->doc, ed->doc->active_layer,
                                  aim_doc_effective_clip(ed->doc), "Gradient");
        aim_tool_gradient(ed->doc, ed->drag_start_x, ed->drag_start_y, doc_x, doc_y,
                          c0, c1, ed->grad_type,
                          (ed->grad_mode == AIM_GRAD_FG_TRANSPARENT && !ed->grad_reverse)
                              ? AIM_GRAD_FG_TRANSPARENT : AIM_GRAD_FG_BG,
                          ed->grad_dither);
        aim_doc_undo_commit(ed->doc);
        break;
    }
    case AIM_TOOL_MARQUEE:
    case AIM_TOOL_ELLIPSE_SEL:
        if (ed->drag_start_x == doc_x && ed->drag_start_y == doc_y) {
            aim_doc_clear_selection(ed->doc);
        }
        break;
    case AIM_TOOL_LASSO:
        if (ed->lasso_pts && ed->lasso_count >= 3) {
            aim_doc_sel_polygon(ed->doc, ed->lasso_pts, ed->lasso_count);
        } else {
            aim_doc_clear_selection(ed->doc);
        }
        ed->lasso_count = 0;
        break;
    case AIM_TOOL_MOVE:
        aim_doc_undo_commit(ed->doc);
        break;
    default:
        break;
    }

    ed->dragging = false;
}

void aim_editor_pointer_hover(AimEditorState *ed, int32_t doc_x, int32_t doc_y, bool inside) {
    if (!ed) return;
    ed->hover_valid = inside;
    ed->hover_doc_x = doc_x;
    ed->hover_doc_y = doc_y;
}

bool aim_tool_uses_brush_cursor(AimToolType tool) {
    return tool == AIM_TOOL_BRUSH || tool == AIM_TOOL_ERASER ||
           tool == AIM_TOOL_CLONE || tool == AIM_TOOL_SMUDGE;
}

bool aim_tool_has_rubberband(AimToolType tool) {
    return tool == AIM_TOOL_LINE || tool == AIM_TOOL_RECT ||
           tool == AIM_TOOL_ELLIPSE || tool == AIM_TOOL_GRADIENT;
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
