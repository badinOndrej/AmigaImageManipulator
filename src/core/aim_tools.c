#include "aim_tools.h"
#include "aim_math.h"
#include <stdlib.h>
#include <string.h>

static inline uint32_t div255(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

static inline uint8_t color_luma(AimPixel c) {
    return (uint8_t)((54U * c.r + 183U * c.g + 19U * c.b + 128U) >> 8);
}

void aim_brush_init(AimBrush *brush) {
    if (!brush) return;
    memset(brush, 0, sizeof(*brush));
    brush->diameter = 18;
    brush->hardness = 160;
    brush->opacity = 255;
    brush->flow = 255;
    brush->spacing_pct = 20;
}

void aim_brush_free(AimBrush *brush) {
    if (!brush) return;
    free(brush->dab_cache);
    brush->dab_cache = NULL;
    brush->cached_diameter = 0;
}

void aim_brush_ensure_cache(AimBrush *brush) {
    if (!brush) return;
    if (brush->diameter < 1) brush->diameter = 1;
    if (brush->diameter > 128) brush->diameter = 128;

    if (brush->dab_cache &&
        brush->cached_diameter == brush->diameter &&
        brush->cached_hardness == brush->hardness &&
        brush->cached_flow == brush->flow) {
        return;
    }

    free(brush->dab_cache);
    brush->dab_cache = (uint8_t *)malloc((size_t)brush->diameter * (size_t)brush->diameter);
    if (!brush->dab_cache) return;

    aim_math_get()->build_brush_dab(brush->dab_cache, brush->diameter,
                                    brush->hardness, brush->flow);
    brush->cached_diameter = brush->diameter;
    brush->cached_hardness = brush->hardness;
    brush->cached_flow = brush->flow;
}

AimRect aim_tool_stamp_dab(AimDocument *doc, AimBrush *brush,
                           int32_t cx, int32_t cy, AimPixel color, bool erase) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !brush) return aim_rect_make(0, 0, 0, 0);

    aim_brush_ensure_cache(brush);
    if (!brush->dab_cache) return aim_rect_make(0, 0, 0, 0);

    int32_t d = brush->diameter;
    int32_t x0 = cx - (d / 2);
    int32_t y0 = cy - (d / 2);

    AimRect clip = aim_doc_effective_clip(doc);
    AimRect dab_rect = aim_rect_make(x0, y0, d, d);
    AimRect target = aim_rect_intersect(dab_rect, clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);

    uint32_t eff_op = div255((uint32_t)color.a * (uint32_t)brush->opacity);
    if (eff_op == 0) return aim_rect_make(0, 0, 0, 0);

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    uint8_t mask_target = erase ? 0 : color_luma(color);

    for (int32_t y = target.y; y < target.y + target.h; y++) {
        int32_t ly = y - layer->offset_y;
        if (ly < 0 || ly >= layer->height) continue;
        const uint8_t *dab_row = brush->dab_cache + (size_t)(y - y0) * (size_t)d;
        AimPixel *pix_row = layer->pixels + (size_t)ly * (size_t)layer->width;
        uint8_t  *msk_row = edit_mask ? (layer->mask + (size_t)ly * (size_t)layer->width) : NULL;

        for (int32_t x = target.x; x < target.x + target.w; x++) {
            int32_t lx = x - layer->offset_x;
            if (lx < 0 || lx >= layer->width) continue;

            uint32_t sel_a = aim_doc_sel_alpha_at(doc, x, y);
            if (sel_a == 0U) continue;

            uint32_t mask_a = dab_row[x - x0];
            if (mask_a == 0U) continue;
            uint32_t sa = div255(mask_a * eff_op);
            if (sel_a < 255U) sa = div255(sa * sel_a);
            if (sa == 0U) continue;

            if (edit_mask) {
                uint32_t cur = msk_row[lx];
                uint32_t inv_sa = 255U - sa;
                msk_row[lx] = (uint8_t)div255((uint32_t)mask_target * sa + cur * inv_sa);
                continue;
            }

            AimPixel *dst = &pix_row[lx];
            if (erase) {
                if (layer->alpha_locked) continue;
                uint32_t keep = 255U - sa;
                dst->a = (uint8_t)div255((uint32_t)dst->a * keep);
                if (dst->a == 0) {
                    dst->r = dst->g = dst->b = 0;
                }
            } else if (layer->alpha_locked) {
                if (dst->a == 0) continue;
                uint32_t inv_sa = 255U - sa;
                dst->r = (uint8_t)div255(color.r * sa + dst->r * inv_sa);
                dst->g = (uint8_t)div255(color.g * sa + dst->g * inv_sa);
                dst->b = (uint8_t)div255(color.b * sa + dst->b * inv_sa);
            } else {
                uint32_t da = dst->a;
                if (da == 0U) {
                    dst->r = color.r;
                    dst->g = color.g;
                    dst->b = color.b;
                    dst->a = (uint8_t)sa;
                } else if (sa == 255U) {
                    dst->r = color.r;
                    dst->g = color.g;
                    dst->b = color.b;
                    dst->a = 255U;
                } else {
                    uint32_t inv_sa = 255U - sa;
                    uint32_t out_a = sa + div255(da * inv_sa);
                    if (out_a > 0U) {
                        uint32_t w_d = div255(da * inv_sa);
                        dst->r = (uint8_t)((color.r * sa + dst->r * w_d + (out_a >> 1)) / out_a);
                        dst->g = (uint8_t)((color.g * sa + dst->g * w_d + (out_a >> 1)) / out_a);
                        dst->b = (uint8_t)((color.b * sa + dst->b * w_d + (out_a >> 1)) / out_a);
                        dst->a = out_a > 255U ? 255U : (uint8_t)out_a;
                    }
                }
            }
        }
    }

    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_stroke_line(AimDocument *doc, AimBrush *brush,
                             int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                             AimPixel color, bool erase) {
    if (!doc || !brush) return aim_rect_make(0, 0, 0, 0);
    int32_t dx = x1 - x0;
    int32_t dy = y1 - y0;
    int32_t adx = dx < 0 ? -dx : dx;
    int32_t ady = dy < 0 ? -dy : dy;
    int32_t dist = adx > ady ? adx : ady;

    int32_t step = (brush->diameter * brush->spacing_pct) / 100;
    if (step < 1) step = 1;

    AimRect dirty = aim_rect_make(0, 0, 0, 0);
    if (dist == 0) {
        return aim_tool_stamp_dab(doc, brush, x0, y0, color, erase);
    }

    int32_t nsteps = dist / step;
    if (nsteps < 1) nsteps = 1;
    for (int32_t i = 0; i <= nsteps; i++) {
        int32_t px = x0 + (dx * i) / nsteps;
        int32_t py = y0 + (dy * i) / nsteps;
        AimRect r = aim_tool_stamp_dab(doc, brush, px, py, color, erase);
        dirty = aim_rect_union(dirty, r);
    }
    return dirty;
}

static bool pixel_matches(AimPixel a, AimPixel b, uint8_t tol) {
    int32_t dr = (int32_t)a.r - (int32_t)b.r; if (dr < 0) dr = -dr;
    int32_t dg = (int32_t)a.g - (int32_t)b.g; if (dg < 0) dg = -dg;
    int32_t db = (int32_t)a.b - (int32_t)b.b; if (db < 0) db = -db;
    int32_t da = (int32_t)a.a - (int32_t)b.a; if (da < 0) da = -da;
    return dr <= tol && dg <= tol && db <= tol && da <= tol;
}

AimRect aim_tool_flood_fill(AimDocument *doc, int32_t x, int32_t y,
                            AimPixel color, uint8_t tolerance) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return aim_rect_make(0, 0, 0, 0);

    AimRect clip = aim_doc_effective_clip(doc);
    if (x < clip.x || y < clip.y || x >= clip.x + clip.w || y >= clip.y + clip.h) {
        return aim_rect_make(0, 0, 0, 0);
    }
    if (aim_doc_sel_alpha_at(doc, x, y) == 0) return aim_rect_make(0, 0, 0, 0);

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    uint8_t mask_fill = color_luma(color);
    uint8_t seed_mask = 0;
    AimPixel seed = aim_rgba(0, 0, 0, 0);

    if (edit_mask) {
        if (!aim_layer_get_mask(layer, x, y, &seed_mask)) return aim_rect_make(0, 0, 0, 0);
        if (seed_mask == mask_fill) return aim_rect_make(0, 0, 0, 0);
    } else {
        if (!aim_layer_get_pixel(layer, x, y, &seed)) return aim_rect_make(0, 0, 0, 0);
        if (seed.r == color.r && seed.g == color.g && seed.b == color.b && seed.a == color.a) {
            return aim_rect_make(0, 0, 0, 0);
        }
    }

    size_t mask_sz = (size_t)clip.w * (size_t)clip.h;
    uint8_t *visited = (uint8_t *)calloc(mask_sz, 1);
    int32_t *stack_x = (int32_t *)malloc(mask_sz * sizeof(int32_t));
    int32_t *stack_y = (int32_t *)malloc(mask_sz * sizeof(int32_t));
    if (!visited || !stack_x || !stack_y) {
        free(visited); free(stack_x); free(stack_y);
        return aim_rect_make(0, 0, 0, 0);
    }

    size_t sp = 0;
    stack_x[sp] = x; stack_y[sp] = y; sp++;
    visited[(size_t)(y - clip.y) * (size_t)clip.w + (size_t)(x - clip.x)] = 1;

    int32_t min_x = x, max_x = x, min_y = y, max_y = y;

    while (sp > 0) {
        sp--;
        int32_t cx = stack_x[sp];
        int32_t cy = stack_y[sp];

        uint32_t sel_a = aim_doc_sel_alpha_at(doc, cx, cy);
        if (edit_mask) {
            uint8_t old_m = 0;
            aim_layer_get_mask(layer, cx, cy, &old_m);
            uint8_t nv = (sel_a == 255U) ? mask_fill : (uint8_t)div255(mask_fill * sel_a + old_m * (255U - sel_a));
            aim_layer_set_mask(layer, cx, cy, nv);
        } else {
            if (sel_a == 255U) {
                aim_layer_set_pixel(layer, cx, cy, color);
            } else {
                AimPixel old_p = aim_rgba(0, 0, 0, 0);
                aim_layer_get_pixel(layer, cx, cy, &old_p);
                uint32_t inv = 255U - sel_a;
                AimPixel blended = aim_rgba(
                    (uint8_t)div255(color.r * sel_a + old_p.r * inv),
                    (uint8_t)div255(color.g * sel_a + old_p.g * inv),
                    (uint8_t)div255(color.b * sel_a + old_p.b * inv),
                    (uint8_t)div255(color.a * sel_a + old_p.a * inv));
                aim_layer_set_pixel(layer, cx, cy, blended);
            }
        }
        if (cx < min_x) min_x = cx;
        if (cx > max_x) max_x = cx;
        if (cy < min_y) min_y = cy;
        if (cy > max_y) max_y = cy;

        const int32_t nx[4] = { cx - 1, cx + 1, cx, cx };
        const int32_t ny[4] = { cy, cy, cy - 1, cy + 1 };
        for (int k = 0; k < 4; k++) {
            int32_t px = nx[k], py = ny[k];
            if (px < clip.x || py < clip.y || px >= clip.x + clip.w || py >= clip.y + clip.h) continue;
            if (aim_doc_sel_alpha_at(doc, px, py) == 0) continue;
            size_t idx = (size_t)(py - clip.y) * (size_t)clip.w + (size_t)(px - clip.x);
            if (visited[idx]) continue;

            if (edit_mask) {
                uint8_t cm = 0;
                if (!aim_layer_get_mask(layer, px, py, &cm)) continue;
                int32_t dm = (int32_t)cm - (int32_t)seed_mask;
                if (dm < 0) dm = -dm;
                if (dm > tolerance) continue;
            } else {
                AimPixel cur;
                if (!aim_layer_get_pixel(layer, px, py, &cur)) continue;
                if (!pixel_matches(cur, seed, tolerance)) continue;
            }

            visited[idx] = 1;
            stack_x[sp] = px; stack_y[sp] = py; sp++;
        }
    }

    free(visited);
    free(stack_x);
    free(stack_y);

    AimRect dirty = aim_rect_make(min_x, min_y, max_x - min_x + 1, max_y - min_y + 1);
    aim_doc_mark_dirty(doc, dirty);
    doc->modified = true;
    return dirty;
}

AimRect aim_tool_draw_line_shape(AimDocument *doc, AimBrush *brush,
                                 int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                                 AimPixel color) {
    return aim_tool_stroke_line(doc, brush, x0, y0, x1, y1, color, false);
}

AimRect aim_tool_draw_rect_shape(AimDocument *doc, AimRect rect,
                                 AimPixel color, bool filled, int32_t border_px) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return aim_rect_make(0, 0, 0, 0);

    if (rect.w < 0) { rect.x += rect.w; rect.w = -rect.w; }
    if (rect.h < 0) { rect.y += rect.h; rect.h = -rect.h; }
    AimRect clip = aim_doc_effective_clip(doc);
    AimRect target = aim_rect_intersect(rect, clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);
    if (border_px < 1) border_px = 1;

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    uint8_t mv = color_luma(color);

    for (int32_t y = target.y; y < target.y + target.h; y++) {
        for (int32_t x = target.x; x < target.x + target.w; x++) {
            if (aim_doc_sel_alpha_at(doc, x, y) == 0) continue;
            bool on_border = (x < rect.x + border_px) || (x >= rect.x + rect.w - border_px) ||
                             (y < rect.y + border_px) || (y >= rect.y + rect.h - border_px);
            if (filled || on_border) {
                if (edit_mask) aim_layer_set_mask(layer, x, y, mv);
                else aim_layer_set_pixel(layer, x, y, color);
            }
        }
    }

    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_draw_ellipse_shape(AimDocument *doc, AimRect rect,
                                    AimPixel color, bool filled, int32_t border_px) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return aim_rect_make(0, 0, 0, 0);

    if (rect.w < 0) { rect.x += rect.w; rect.w = -rect.w; }
    if (rect.h < 0) { rect.y += rect.h; rect.h = -rect.h; }
    if (rect.w < 2 || rect.h < 2) return aim_rect_make(0, 0, 0, 0);
    AimRect clip = aim_doc_effective_clip(doc);
    AimRect target = aim_rect_intersect(rect, clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);
    if (border_px < 1) border_px = 1;

    int64_t cx2 = (int64_t)rect.x * 2 + rect.w - 1;
    int64_t cy2 = (int64_t)rect.y * 2 + rect.h - 1;
    int64_t rw = rect.w, rh = rect.h;
    int64_t rw2 = rw * rw, rh2 = rh * rh, rhs = rw2 * rh2;

    int64_t irw = rw - border_px * 2;
    int64_t irh = rh - border_px * 2;
    int64_t irw2 = irw > 0 ? irw * irw : 0;
    int64_t irh2 = irh > 0 ? irh * irh : 0;
    int64_t irhs = irw2 * irh2;

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);
    uint8_t mv = color_luma(color);

    for (int32_t y = target.y; y < target.y + target.h; y++) {
        int64_t dy = (int64_t)y * 2 - cy2;
        int64_t dy2 = dy * dy;
        for (int32_t x = target.x; x < target.x + target.w; x++) {
            if (aim_doc_sel_alpha_at(doc, x, y) == 0) continue;
            int64_t dx = (int64_t)x * 2 - cx2;
            int64_t dx2 = dx * dx;
            if (dx2 * rh2 + dy2 * rw2 > rhs) continue;
            if (!filled && irw > 0 && irh > 0) {
                if (dx2 * irh2 + dy2 * irw2 < irhs) continue;
            }
            if (edit_mask) aim_layer_set_mask(layer, x, y, mv);
            else aim_layer_set_pixel(layer, x, y, color);
        }
    }

    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_gradient(AimDocument *doc,
                          int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                          AimPixel c0, AimPixel c1,
                          AimGradientType type, AimGradientMode mode, bool dither) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked) return aim_rect_make(0, 0, 0, 0);

    AimRect r = aim_doc_effective_clip(doc);
    if (aim_rect_empty(r)) return aim_rect_make(0, 0, 0, 0);

    if (mode == AIM_GRAD_FG_TRANSPARENT) {
        c1 = aim_rgba(c0.r, c0.g, c0.b, 0);
    }

    size_t count = (size_t)r.w * (size_t)r.h;
    AimPixel *gbuf = (AimPixel *)malloc(count * sizeof(AimPixel));
    if (!gbuf) return aim_rect_make(0, 0, 0, 0);

    const AimMathOps *ops = aim_math_get();
    ops->render_gradient(gbuf, r.w, r.h,
                         x0 - r.x, y0 - r.y, x1 - r.x, y1 - r.y,
                         c0, c1, type, dither);

    bool edit_mask = layer->editing_mask && (layer->mask != NULL);

    for (int32_t y = 0; y < r.h; y++) {
        int32_t dy = r.y + y;
        int32_t ly = dy - layer->offset_y;
        if (ly < 0 || ly >= layer->height) continue;
        const AimPixel *grow = gbuf + (size_t)y * (size_t)r.w;

        for (int32_t x = 0; x < r.w; x++) {
            int32_t dx = r.x + x;
            int32_t lx = dx - layer->offset_x;
            if (lx < 0 || lx >= layer->width) continue;

            uint32_t sel_a = aim_doc_sel_alpha_at(doc, dx, dy);
            if (sel_a == 0U) continue;

            AimPixel gp = grow[x];
            if (edit_mask) {
                uint32_t sa = div255((uint32_t)gp.a * sel_a);
                if (sa == 0U) continue;
                uint8_t mv = color_luma(gp);
                uint8_t old_m = layer->mask[(size_t)ly * (size_t)layer->width + (size_t)lx];
                layer->mask[(size_t)ly * (size_t)layer->width + (size_t)lx] =
                    (uint8_t)div255((uint32_t)mv * sa + (uint32_t)old_m * (255U - sa));
                continue;
            }

            uint32_t sa = div255((uint32_t)gp.a * sel_a);
            if (sa == 0U) continue;

            AimPixel *dst = &layer->pixels[(size_t)ly * (size_t)layer->width + (size_t)lx];
            if (layer->alpha_locked) {
                if (dst->a == 0) continue;
                uint32_t inv_sa = 255U - sa;
                dst->r = (uint8_t)div255(gp.r * sa + dst->r * inv_sa);
                dst->g = (uint8_t)div255(gp.g * sa + dst->g * inv_sa);
                dst->b = (uint8_t)div255(gp.b * sa + dst->b * inv_sa);
            } else {
                AimPixel src_px = aim_rgba(gp.r, gp.g, gp.b, (uint8_t)sa);
                ops->blend_row(dst, &src_px, NULL, 1, AIM_BLEND_NORMAL, 255);
            }
        }
    }

    free(gbuf);
    aim_doc_mark_dirty(doc, r);
    doc->modified = true;
    return r;
}

AimRect aim_tool_clone_dab(AimDocument *doc, AimBrush *brush,
                           int32_t dst_x, int32_t dst_y,
                           int32_t src_x, int32_t src_y) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !brush) return aim_rect_make(0, 0, 0, 0);

    aim_brush_ensure_cache(brush);
    if (!brush->dab_cache) return aim_rect_make(0, 0, 0, 0);

    int32_t d = brush->diameter;
    int32_t half = d / 2;
    int32_t dx0 = dst_x - half;
    int32_t dy0 = dst_y - half;

    AimRect clip = aim_doc_effective_clip(doc);
    AimRect target = aim_rect_intersect(aim_rect_make(dx0, dy0, d, d), clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);

    /* Snapshot source patch first so overlapping clone strokes don't feedback-smear */
    AimPixel *patch = (AimPixel *)calloc((size_t)d * (size_t)d, sizeof(AimPixel));
    if (!patch) return aim_rect_make(0, 0, 0, 0);

    int32_t sx0 = src_x - half;
    int32_t sy0 = src_y - half;
    for (int32_t j = 0; j < d; j++) {
        for (int32_t i = 0; i < d; i++) {
            AimPixel sp = aim_rgba(0, 0, 0, 0);
            aim_layer_get_pixel(layer, sx0 + i, sy0 + j, &sp);
            patch[(size_t)j * (size_t)d + (size_t)i] = sp;
        }
    }

    const AimMathOps *ops = aim_math_get();
    for (int32_t y = target.y; y < target.y + target.h; y++) {
        int32_t ly = y - layer->offset_y;
        if (ly < 0 || ly >= layer->height) continue;
        int32_t j = y - dy0;
        const uint8_t *dab_row = brush->dab_cache + (size_t)j * (size_t)d;
        const AimPixel *prow = patch + (size_t)j * (size_t)d;
        AimPixel *drow = layer->pixels + (size_t)ly * (size_t)layer->width;

        for (int32_t x = target.x; x < target.x + target.w; x++) {
            int32_t lx = x - layer->offset_x;
            if (lx < 0 || lx >= layer->width) continue;
            uint32_t sel_a = aim_doc_sel_alpha_at(doc, x, y);
            if (sel_a == 0U) continue;

            int32_t i = x - dx0;
            AimPixel sp = prow[i];
            if (sp.a == 0) continue;
            uint32_t ma = div255((uint32_t)dab_row[i] * (uint32_t)brush->opacity);
            if (sel_a < 255U) ma = div255(ma * sel_a);
            if (ma == 0U) continue;

            AimPixel *dst = &drow[lx];
            if (layer->alpha_locked) {
                if (dst->a == 0) continue;
                uint32_t eff = div255((uint32_t)sp.a * ma);
                uint32_t inv = 255U - eff;
                dst->r = (uint8_t)div255(sp.r * eff + dst->r * inv);
                dst->g = (uint8_t)div255(sp.g * eff + dst->g * inv);
                dst->b = (uint8_t)div255(sp.b * eff + dst->b * inv);
            } else {
                ops->blend_row(dst, &sp, NULL, 1, AIM_BLEND_NORMAL, (uint8_t)ma);
            }
        }
    }

    free(patch);
    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_clone_stroke(AimDocument *doc, AimBrush *brush,
                              int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                              int32_t offset_x, int32_t offset_y) {
    if (!doc || !brush) return aim_rect_make(0, 0, 0, 0);
    int32_t dx = x1 - x0, dy = y1 - y0;
    int32_t adx = dx < 0 ? -dx : dx;
    int32_t ady = dy < 0 ? -dy : dy;
    int32_t dist = adx > ady ? adx : ady;
    int32_t step = (brush->diameter * brush->spacing_pct) / 100;
    if (step < 1) step = 1;

    AimRect dirty = aim_rect_make(0, 0, 0, 0);
    int32_t nsteps = (dist == 0) ? 0 : (dist / step);
    if (dist > 0 && nsteps < 1) nsteps = 1;
    for (int32_t i = 0; i <= nsteps; i++) {
        int32_t px = (nsteps == 0) ? x0 : (x0 + (dx * i) / nsteps);
        int32_t py = (nsteps == 0) ? y0 : (y0 + (dy * i) / nsteps);
        AimRect r = aim_tool_clone_dab(doc, brush, px, py, px + offset_x, py + offset_y);
        dirty = aim_rect_union(dirty, r);
    }
    return dirty;
}

/* ---------- Smudge Tool ---------- */
void aim_smudge_init(AimSmudgeState *sm) {
    if (!sm) return;
    memset(sm, 0, sizeof(*sm));
}

void aim_smudge_free(AimSmudgeState *sm) {
    if (!sm) return;
    free(sm->pickup);
    memset(sm, 0, sizeof(*sm));
}

void aim_tool_smudge_begin(AimDocument *doc, AimBrush *brush, AimSmudgeState *sm,
                           int32_t cx, int32_t cy) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || !brush || !sm) return;

    aim_brush_ensure_cache(brush);
    int32_t d = brush->diameter;
    if (sm->diameter != d || !sm->pickup) {
        free(sm->pickup);
        sm->pickup = (AimPixel *)calloc((size_t)d * (size_t)d, sizeof(AimPixel));
        sm->diameter = sm->pickup ? d : 0;
    }
    if (!sm->pickup) { sm->active = false; return; }

    int32_t x0 = cx - d / 2;
    int32_t y0 = cy - d / 2;
    for (int32_t j = 0; j < d; j++) {
        for (int32_t i = 0; i < d; i++) {
            AimPixel p = aim_rgba(0, 0, 0, 0);
            aim_layer_get_pixel(layer, x0 + i, y0 + j, &p);
            sm->pickup[(size_t)j * (size_t)d + (size_t)i] = p;
        }
    }
    sm->active = true;
}

static AimRect smudge_step_dab(AimDocument *doc, AimBrush *brush, AimSmudgeState *sm,
                               int32_t cx, int32_t cy, uint8_t strength) {
    AimLayer *layer = aim_doc_active_layer(doc);
    if (!layer || layer->locked || !sm || !sm->active || !sm->pickup || !brush->dab_cache) {
        return aim_rect_make(0, 0, 0, 0);
    }
    int32_t d = sm->diameter;
    if (d != brush->diameter) return aim_rect_make(0, 0, 0, 0);

    int32_t x0 = cx - d / 2;
    int32_t y0 = cy - d / 2;
    AimRect clip = aim_doc_effective_clip(doc);
    AimRect target = aim_rect_intersect(aim_rect_make(x0, y0, d, d), clip);
    if (aim_rect_empty(target)) return aim_rect_make(0, 0, 0, 0);

    for (int32_t y = target.y; y < target.y + target.h; y++) {
        int32_t ly = y - layer->offset_y;
        if (ly < 0 || ly >= layer->height) continue;
        int32_t j = y - y0;
        const uint8_t *dab_row = brush->dab_cache + (size_t)j * (size_t)d;
        AimPixel *prow = sm->pickup + (size_t)j * (size_t)d;
        AimPixel *drow = layer->pixels + (size_t)ly * (size_t)layer->width;

        for (int32_t x = target.x; x < target.x + target.w; x++) {
            int32_t lx = x - layer->offset_x;
            if (lx < 0 || lx >= layer->width) continue;
            uint32_t sel_a = aim_doc_sel_alpha_at(doc, x, y);
            if (sel_a == 0U) continue;

            int32_t i = x - x0;
            uint32_t w = div255((uint32_t)dab_row[i] * (uint32_t)strength);
            if (sel_a < 255U) w = div255(w * sel_a);
            if (w == 0U) continue;

            AimPixel *dst = &drow[lx];
            AimPixel *pk  = &prow[i];
            uint32_t inv_w = 255U - w;

            /* Blend pickup into canvas pixel */
            AimPixel out;
            out.r = (uint8_t)div255((uint32_t)pk->r * w + (uint32_t)dst->r * inv_w);
            out.g = (uint8_t)div255((uint32_t)pk->g * w + (uint32_t)dst->g * inv_w);
            out.b = (uint8_t)div255((uint32_t)pk->b * w + (uint32_t)dst->b * inv_w);
            out.a = layer->alpha_locked
                    ? dst->a
                    : (uint8_t)div255((uint32_t)pk->a * w + (uint32_t)dst->a * inv_w);

            *dst = out;
            /* Refresh pickup buffer slightly toward new pixel so paint gradually fades */
            *pk = out;
        }
    }

    aim_doc_mark_dirty(doc, target);
    doc->modified = true;
    return target;
}

AimRect aim_tool_smudge_stroke(AimDocument *doc, AimBrush *brush, AimSmudgeState *sm,
                               int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                               uint8_t strength) {
    if (!doc || !brush || !sm || !sm->active) return aim_rect_make(0, 0, 0, 0);
    int32_t dx = x1 - x0, dy = y1 - y0;
    int32_t adx = dx < 0 ? -dx : dx;
    int32_t ady = dy < 0 ? -dy : dy;
    int32_t dist = adx > ady ? adx : ady;
    if (dist == 0) return aim_rect_make(0, 0, 0, 0);

    int32_t step = brush->diameter / 5;
    if (step < 1) step = 1;
    int32_t nsteps = dist / step;
    if (nsteps < 1) nsteps = 1;

    AimRect dirty = aim_rect_make(0, 0, 0, 0);
    for (int32_t i = 1; i <= nsteps; i++) {
        int32_t px = x0 + (dx * i) / nsteps;
        int32_t py = y0 + (dy * i) / nsteps;
        AimRect r = smudge_step_dab(doc, brush, sm, px, py, strength);
        dirty = aim_rect_union(dirty, r);
    }
    return dirty;
}
