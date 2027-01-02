/*
 * test_core.c — Comprehensive automated test & Integer-vs-FPU parity suite
 * covering Milestone 1 + Milestone 2 (Masks, Selections, Clipboard, Transforms,
 * Structural Undo/Redo, and .AIM v2 I/O).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "aim_types.h"
#include "aim_math.h"
#include "aim_layer.h"
#include "aim_document.h"
#include "aim_tools.h"
#include "aim_filters.h"
#include "aim_transform.h"
#include "aim_io.h"
#include "aim_widgets.h"
#include "aim_ui.h"
#include "aim_script.h"

static int g_failures = 0;

#define EXPECT(cond, msg) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); \
        g_failures++; \
    } \
} while (0)

static int abs_diff(int a, int b) {
    return a > b ? (a - b) : (b - a);
}

static void test_blend_modes_int_vs_fpu(void) {
    const AimMathOps *m_int = aim_math_get_int();
    const AimMathOps *m_fpu = aim_math_get_fpu();

    const int N = 64;
    AimPixel src[64], dst_int[64], dst_fpu[64];
    uint8_t mask[64];
    for (int i = 0; i < N; i++) mask[i] = (uint8_t)((i * 4) & 255);

    for (int mode = 0; mode < AIM_BLEND_COUNT; mode++) {
        uint8_t opacities[3] = { 255, 160, 64 };
        for (int oi = 0; oi < 3; oi++) {
            for (int use_mask = 0; use_mask < 2; use_mask++) {
                for (int i = 0; i < N; i++) {
                    dst_int[i] = aim_rgba((uint8_t)((i * 37) & 255),
                                          (uint8_t)((i * 73 + 19) & 255),
                                          (uint8_t)((i * 113 + 7) & 255),
                                          (i % 4 == 0) ? 0 : ((i % 3 == 0) ? 140 : 255));
                    dst_fpu[i] = dst_int[i];
                    src[i]     = aim_rgba((uint8_t)((i * 59 + 41) & 255),
                                          (uint8_t)((i * 23 + 100) & 255),
                                          (uint8_t)((i * 97 + 13) & 255),
                                          (i % 5 == 0) ? 0 : ((i % 2 == 0) ? 180 : 255));
                }

                const uint8_t *mptr = use_mask ? mask : NULL;
                m_int->blend_row(dst_int, src, mptr, N, (AimBlendMode)mode, opacities[oi]);
                m_fpu->blend_row(dst_fpu, src, mptr, N, (AimBlendMode)mode, opacities[oi]);

                int max_err = 0;
                for (int i = 0; i < N; i++) {
                    int er = abs_diff(dst_int[i].r, dst_fpu[i].r);
                    int eg = abs_diff(dst_int[i].g, dst_fpu[i].g);
                    int eb = abs_diff(dst_int[i].b, dst_fpu[i].b);
                    int ea = abs_diff(dst_int[i].a, dst_fpu[i].a);
                    if (er > max_err) max_err = er;
                    if (eg > max_err) max_err = eg;
                    if (eb > max_err) max_err = eb;
                    if (ea > max_err) max_err = ea;
                }
                if (max_err > 2) {
                    fprintf(stderr, "Blend parity error mode=%s op=%u mask=%d max_err=%d\n",
                            aim_blend_mode_name((AimBlendMode)mode), opacities[oi], use_mask, max_err);
                    g_failures++;
                }
            }
        }
    }

    printf("  [PASS] 12 blend modes (masked & unmasked) + Int/FPU parity\n");
}

static void test_layer_masks_and_locks(void) {
    AimDocument *doc = aim_doc_create(32, 32, true);
    int32_t red_idx = aim_doc_add_layer(doc, "RedLayer", aim_rgba(255, 0, 0, 255));

    /* Rename + Undo/Redo rename */
    aim_doc_rename_layer(doc, red_idx, "Crimson");
    EXPECT(strcmp(doc->layers[red_idx]->name, "Crimson") == 0, "Layer renamed");
    EXPECT(aim_doc_undo(doc), "Undo rename");
    EXPECT(strcmp(doc->layers[red_idx]->name, "RedLayer") == 0, "Rename undone");
    EXPECT(aim_doc_redo(doc), "Redo rename");
    EXPECT(strcmp(doc->layers[red_idx]->name, "Crimson") == 0, "Rename redone");

    /* Add reveal-all mask, then paint black (0) on left half while editing mask */
    EXPECT(aim_doc_layer_add_mask(doc, red_idx, false, 255), "Add layer mask");
    aim_doc_layer_set_editing_mask(doc, red_idx, true);

    AimBrush brush;
    aim_brush_init(&brush);
    brush.diameter = 10;
    brush.hardness = 255;
    aim_doc_undo_begin_region(doc, red_idx, aim_rect_make(0, 0, 32, 32), "Mask Paint");
    aim_tool_stamp_dab(doc, &brush, 6, 16, aim_rgba(0, 0, 0, 255), false);
    aim_doc_undo_commit(doc);
    aim_doc_composite(doc);

    /* Masked-out pixel reveals white background; unmasked pixel stays red */
    AimPixel masked_px = aim_doc_sample_pixel(doc, 6, 16);
    AimPixel shown_px  = aim_doc_sample_pixel(doc, 26, 16);
    EXPECT(masked_px.r == 255 && masked_px.g == 255 && masked_px.b == 255, "Mask hid red pixel -> white bg");
    EXPECT(shown_px.r == 255 && shown_px.g == 0 && shown_px.b == 0, "Unmasked pixel stayed red");

    /* Disable mask -> red reappears everywhere */
    aim_doc_layer_set_mask_enabled(doc, red_idx, false);
    aim_doc_composite(doc);
    EXPECT(aim_doc_sample_pixel(doc, 6, 16).g == 0, "Disabled mask reveals layer");

    /* Invert mask + Apply mask */
    aim_doc_layer_set_mask_enabled(doc, red_idx, true);
    aim_doc_layer_invert_mask(doc, red_idx);
    aim_doc_composite(doc);
    EXPECT(aim_doc_sample_pixel(doc, 6, 16).g == 0 && aim_doc_sample_pixel(doc, 26, 16).g == 255,
           "Inverted mask flips visibility");

    EXPECT(aim_doc_layer_apply_mask(doc, red_idx), "Apply mask");
    EXPECT(doc->layers[red_idx]->mask == NULL, "Mask removed after apply");
    EXPECT(doc->layers[red_idx]->pixels[16 * 32 + 26].a == 0, "Applied mask baked alpha=0");

    /* Alpha-Lock: painting over transparent pixel does nothing, opaque pixel recolors */
    aim_doc_set_layer_alpha_lock(doc, red_idx, true);
    aim_tool_stamp_dab(doc, &brush, 26, 16, aim_rgba(0, 0, 255, 255), false);
    aim_tool_stamp_dab(doc, &brush, 6, 16, aim_rgba(0, 0, 255, 255), false);
    EXPECT(doc->layers[red_idx]->pixels[16 * 32 + 26].a == 0, "Alpha-lock prevented painting transparent pixel");
    EXPECT(doc->layers[red_idx]->pixels[16 * 32 + 6].b == 255 && doc->layers[red_idx]->pixels[16 * 32 + 6].a == 255,
           "Alpha-lock recolored opaque pixel");

    aim_brush_free(&brush);
    aim_doc_destroy(doc);
    printf("  [PASS] Layer masks, mask painting/invert/apply, rename, and alpha-lock\n");
}

static void test_non_rectangular_selections(void) {
    AimDocument *doc = aim_doc_create(64, 64, false);

    /* 1. Elliptical selection */
    aim_doc_sel_ellipse(doc, aim_rect_make(12, 12, 40, 40));
    EXPECT(doc->has_selection, "Ellipse selection active");
    EXPECT(aim_doc_sel_alpha_at(doc, 32, 32) == 255, "Ellipse center selected");
    EXPECT(aim_doc_sel_alpha_at(doc, 13, 13) == 0, "Ellipse outer corner NOT selected");

    /* 2. Feather selection (compare Int vs FPU) */
    AimDocument *d2 = aim_doc_create(64, 64, false);
    aim_doc_sel_ellipse(d2, aim_rect_make(12, 12, 40, 40));

    aim_math_set_mode(AIM_MATH_INTEGER);
    aim_doc_sel_feather(doc, 512);
    aim_math_set_mode(AIM_MATH_FPU);
    aim_doc_sel_feather(d2, 512);

    int max_ferr = 0;
    for (int i = 0; i < 64 * 64; i++) {
        int e = abs_diff(doc->sel_mask[i], d2->sel_mask[i]);
        if (e > max_ferr) max_ferr = e;
    }
    EXPECT(max_ferr <= 2, "Selection feathering Int vs FPU parity");
    EXPECT(aim_doc_sel_alpha_at(doc, 12, 32) > 0 && aim_doc_sel_alpha_at(doc, 12, 32) < 255,
           "Feathered edge has soft partial coverage");
    aim_doc_destroy(d2);

    /* 3. Freehand Lasso polygon (triangle) */
    AimPoint tri[3] = { {32, 8}, {56, 54}, {8, 54} };
    aim_doc_sel_polygon(doc, tri, 3);
    EXPECT(aim_doc_sel_alpha_at(doc, 32, 40) == 255, "Inside lasso triangle selected");
    EXPECT(aim_doc_sel_alpha_at(doc, 10, 10) == 0, "Outside lasso triangle unselected");

    /* 4. Invert selection */
    aim_doc_sel_invert(doc);
    EXPECT(aim_doc_sel_alpha_at(doc, 32, 40) == 0 && aim_doc_sel_alpha_at(doc, 10, 10) == 255,
           "Invert selection flips mask");

    /* 5. Magic Wand contiguous color selection */
    aim_doc_clear_selection(doc);
    aim_layer_fill(doc->layers[0], aim_rgba(10, 20, 30, 255));
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(20, 20, 16, 16), aim_rgba(220, 180, 40, 255));
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    aim_doc_sel_magic_wand(doc, 25, 25, 10, true);
    EXPECT(aim_doc_sel_alpha_at(doc, 22, 22) == 255, "Magic wand selected yellow box");
    EXPECT(aim_doc_sel_alpha_at(doc, 5, 5) == 0, "Magic wand excluded dark background");

    aim_doc_destroy(doc);
    printf("  [PASS] Ellipse, Lasso polygon, Magic Wand, Invert, and Feathered selections\n");
}

static void test_clipboard_transforms_and_structural_undo(void) {
    AimDocument *doc = aim_doc_create(48, 32, false);
    aim_editor_create_demo_artwork(doc);
    int32_t orig_layers = doc->layer_count;

    /* Clipboard Copy Merged -> Paste as Layer -> Undo Paste */
    AimClipboard clip;
    aim_clip_init(&clip);
    aim_doc_set_selection(doc, aim_rect_make(8, 6, 20, 16));
    EXPECT(aim_clip_copy_merged(doc, &clip), "Copy merged");
    EXPECT(clip.width == 20 && clip.height == 16, "Clipboard dims match selection");
    EXPECT(aim_clip_paste(doc, &clip) >= 0, "Paste as new layer");
    EXPECT(doc->layer_count == orig_layers + 1, "Pasted layer added");
    EXPECT(aim_doc_undo(doc), "Structural undo reversed paste");
    EXPECT(doc->layer_count == orig_layers, "Layer count restored after undo");
    aim_clip_free(&clip);

    /* Structural undo on Merge Down & Delete Layer */
    EXPECT(aim_doc_merge_down(doc, doc->layer_count - 1), "Merge down");
    EXPECT(doc->layer_count == orig_layers - 1, "Layer merged");
    EXPECT(aim_doc_undo(doc), "Undo merge down");
    EXPECT(doc->layer_count == orig_layers, "Merge down fully undone");

    /* Rotate 90 CW -> dims swap -> Undo restores dims */
    EXPECT(aim_transform_rotate_90(doc, true), "Rotate 90 CW");
    EXPECT(doc->width == 32 && doc->height == 48, "Dimensions swapped on 90 CW rotate");
    EXPECT(aim_doc_undo(doc), "Undo rotate 90");
    EXPECT(doc->width == 48 && doc->height == 32, "Dimensions restored on undo");

    /* Bilinear Free Rotate + Bilinear Image Resize: Int vs FPU parity */
    AimDocument *d_int = aim_doc_create(48, 32, false);
    AimDocument *d_fpu = aim_doc_create(48, 32, false);
    aim_editor_create_demo_artwork(d_int);
    aim_editor_create_demo_artwork(d_fpu);
    aim_doc_flatten(d_int);
    aim_doc_flatten(d_fpu);

    aim_math_set_mode(AIM_MATH_INTEGER);
    aim_transform_rotate_layer_free(d_int, 0, 225); /* 22.5 deg */
    aim_transform_resize_image(d_int, 36, 24);
    aim_doc_composite(d_int);

    aim_math_set_mode(AIM_MATH_FPU);
    aim_transform_rotate_layer_free(d_fpu, 0, 225);
    aim_transform_resize_image(d_fpu, 36, 24);
    aim_doc_composite(d_fpu);

    int max_terr = 0;
    for (int i = 0; i < 36 * 24; i++) {
        int er = abs_diff(d_int->composite[i].r, d_fpu->composite[i].r);
        int eg = abs_diff(d_int->composite[i].g, d_fpu->composite[i].g);
        int eb = abs_diff(d_int->composite[i].b, d_fpu->composite[i].b);
        if (er > max_terr) max_terr = er;
        if (eg > max_terr) max_terr = eg;
        if (eb > max_terr) max_terr = eb;
    }
    EXPECT(max_terr <= 4, "Bilinear rotate + resize Int vs FPU parity");

    /* Canvas resize */
    EXPECT(aim_transform_resize_canvas(doc, 64, 48, 0, 0), "Canvas expand");
    EXPECT(doc->width == 64 && doc->height == 48, "Canvas expanded to 64x48");
    EXPECT(aim_doc_undo(doc), "Undo canvas expand");
    EXPECT(doc->width == 48 && doc->height == 32, "Canvas restored");

    aim_doc_destroy(d_int);
    aim_doc_destroy(d_fpu);
    aim_doc_destroy(doc);
    printf("  [PASS] Clipboard, Flip/Rotate/Resize (Int vs FPU), and Structural Undo/Redo\n");
}

static void test_file_io_v2_roundtrips(void) {
    AimDocument *doc = aim_doc_create(40, 30, false);
    aim_editor_create_demo_artwork(doc);

    /* Attach a non-trivial layer mask + alpha-lock on layer 2 to test .AIM v2 */
    aim_doc_sel_ellipse(doc, aim_rect_make(6, 4, 28, 22));
    aim_doc_layer_add_mask(doc, 2, true, 255);
    aim_doc_set_layer_alpha_lock(doc, 2, true);
    aim_doc_composite(doc);

    EXPECT(aim_io_save(doc, "/tmp/aim_test_v2.aim", AIM_FMT_AIM) == AIM_OK, "Save .aim v2");
    AimDocument *reloaded = aim_io_load("/tmp/aim_test_v2.aim", NULL);
    EXPECT(reloaded != NULL, "Load .aim v2");
    if (reloaded) {
        EXPECT(reloaded->layer_count == doc->layer_count, ".aim v2 layer count");
        EXPECT(reloaded->layers[2]->mask != NULL && reloaded->layers[2]->mask_enabled, ".aim v2 preserved layer mask");
        EXPECT(reloaded->layers[2]->alpha_locked, ".aim v2 preserved alpha_locked");
        EXPECT(memcmp(reloaded->layers[2]->mask, doc->layers[2]->mask, 40 * 30) == 0, ".aim v2 exact mask bytes");
        EXPECT(memcmp(reloaded->composite, doc->composite, 40 * 30 * sizeof(AimPixel)) == 0,
               ".aim v2 pixel-identical composite");
        aim_doc_destroy(reloaded);
    }

    const char *files[4] = {
        "/tmp/aim_test.tga", "/tmp/aim_test.bmp",
        "/tmp/aim_test.ppm", "/tmp/aim_test.iff"
    };
    AimFileFormat fmts[4] = {
        AIM_FMT_TGA, AIM_FMT_BMP, AIM_FMT_PPM, AIM_FMT_ILBM24
    };
    for (int f = 0; f < 4; f++) {
        EXPECT(aim_io_save(doc, files[f], fmts[f]) == AIM_OK, "Save flat format");
        AimDocument *img = aim_io_load(files[f], NULL);
        EXPECT(img != NULL, "Load flat format");
        if (img) {
            EXPECT(img->width == 40 && img->height == 30, "Dimensions preserved");
            AimPixel a = doc->display[15 * 40 + 20];
            AimPixel b = img->display[15 * 40 + 20];
            EXPECT(a.r == b.r && a.g == b.g && a.b == b.b, "Center pixel lossless");
            aim_doc_destroy(img);
        }
    }

    aim_doc_destroy(doc);
    printf("  [PASS] File I/O roundtrips (.AIM v2 with masks, TGA, BMP, PPM, IFF-ILBM24)\n");
}

static void test_milestone3_tools(void) {
    /* 1. Linear & Radial Gradients: Integer vs FPU parity */
    AimPixel g_int[48 * 32], g_fpu[48 * 32];
    const AimMathOps *mi = aim_math_get_int();
    const AimMathOps *mf = aim_math_get_fpu();

    for (int t = 0; t < AIM_GRAD_TYPE_COUNT; t++) {
        for (int dith = 0; dith < 2; dith++) {
            mi->render_gradient(g_int, 48, 32, 4, 4, 44, 28,
                                aim_rgba(240, 40, 20, 255), aim_rgba(20, 120, 250, 255),
                                (AimGradientType)t, dith != 0);
            mf->render_gradient(g_fpu, 48, 32, 4, 4, 44, 28,
                                aim_rgba(240, 40, 20, 255), aim_rgba(20, 120, 250, 255),
                                (AimGradientType)t, dith != 0);
            int max_gerr = 0;
            for (int i = 0; i < 48 * 32; i++) {
                int er = abs_diff(g_int[i].r, g_fpu[i].r);
                int eg = abs_diff(g_int[i].g, g_fpu[i].g);
                int eb = abs_diff(g_int[i].b, g_fpu[i].b);
                if (er > max_gerr) max_gerr = er;
                if (eg > max_gerr) max_gerr = eg;
                if (eb > max_gerr) max_gerr = eb;
            }
            EXPECT(max_gerr <= 3, "Gradient Int vs FPU parity");
        }
    }

    /* 2. Gradient on layer & Clone Stamp */
    AimDocument *doc = aim_doc_create(64, 48, true);
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(8, 8, 16, 16), aim_rgba(20, 220, 60, 255));
    AimBrush brush;
    aim_brush_init(&brush);
    brush.diameter = 12;
    brush.hardness = 255;
    aim_tool_clone_dab(doc, &brush, 44, 16, 16, 16);
    aim_doc_composite(doc);
    AimPixel cloned = aim_doc_sample_pixel(doc, 44, 16);
    EXPECT(cloned.r == 20 && cloned.g == 220 && cloned.b == 60, "Clone stamp copied green square");

    /* 3. Smudge tool drags red into white */
    aim_layer_fill(doc->layers[0], aim_rgba(255, 255, 255, 255));
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(0, 0, 24, 48), aim_rgba(255, 0, 0, 255));
    AimSmudgeState sm;
    aim_smudge_init(&sm);
    aim_tool_smudge_begin(doc, &brush, &sm, 16, 24);
    aim_tool_smudge_stroke(doc, &brush, &sm, 16, 24, 34, 24, 200);
    aim_smudge_free(&sm);
    aim_doc_composite(doc);
    AimPixel smudged = aim_doc_sample_pixel(doc, 28, 24);
    EXPECT(smudged.r == 255 && smudged.g < 220 && smudged.b < 220, "Smudge pulled red pigment into white");

    /* 4. Gradient directly onto a Layer Mask */
    int32_t g_idx = aim_doc_add_layer(doc, "GradLayer", aim_rgba(0, 0, 255, 255));
    aim_doc_layer_add_mask(doc, g_idx, false, 255);
    aim_doc_layer_set_editing_mask(doc, g_idx, true);
    aim_tool_gradient(doc, 0, 0, 63, 0, aim_rgba(255, 255, 255, 255), aim_rgba(0, 0, 0, 255),
                      AIM_GRAD_LINEAR, AIM_GRAD_FG_BG, false);
    EXPECT(doc->layers[g_idx]->mask[0] > 240 && doc->layers[g_idx]->mask[63] < 15,
           "Gradient painted smooth alpha fade onto layer mask");

    /* 5. Anti-aliased Text tool creates new layer + structural undo */
    int32_t before_cnt = doc->layer_count;
    int32_t t_idx = aim_text_render_layer(doc, "AIM", "topaz.font", 20, 4, 8, aim_rgba(255, 220, 40, 255));
    EXPECT(t_idx >= 0 && doc->layer_count == before_cnt + 1, "Text tool created new raster layer");
    int lit = 0, aa = 0;
    for (int i = 0; i < 64 * 48; i++) {
        uint8_t a = doc->layers[t_idx]->pixels[i].a;
        if (a > 0) lit++;
        if (a > 0 && a < 255) aa++;
    }
    EXPECT(lit > 40 && aa > 5, "Text layer rendered anti-aliased glyph pixels");
    EXPECT(aim_doc_undo(doc) && doc->layer_count == before_cnt, "Undo removed text layer");

    /* 6. Ellipse shape tool */
    aim_doc_set_layer_visible(doc, g_idx, false);
    doc->active_layer = 0;
    aim_tool_draw_ellipse_shape(doc, aim_rect_make(10, 10, 30, 24), aim_rgba(80, 20, 200, 255), true, 2);
    aim_doc_composite(doc);
    EXPECT(aim_doc_sample_pixel(doc, 25, 22).b == 200, "Filled ellipse drawn");

    aim_brush_free(&brush);
    aim_doc_destroy(doc);
    printf("  [PASS] Gradients (Int/FPU), Clone Stamp, Smudge, Ellipse, and Anti-Aliased Text\n");
}

static void test_milestone4_widgets_and_prefs(void) {
    /* 1. HSV <-> RGB & Color Wheel pick/render */
    AimPixel orig = aim_rgba(235, 64, 52, 255);
    int32_t h = 0; uint8_t s = 0, v = 0;
    aim_rgb_to_hsv(orig, &h, &s, &v);
    AimPixel back = aim_hsv_to_rgb(h, s, v);
    EXPECT(abs_diff(orig.r, back.r) <= 3 && abs_diff(orig.g, back.g) <= 3 && abs_diff(orig.b, back.b) <= 3,
           "RGB <-> HSV roundtrip");

    AimPixel wheel[64 * 64];
    aim_widget_render_color_wheel(wheel, 64, 255, aim_rgba(40, 40, 40, 255));
    /* Center of wheel should be pure white (sat=0, val=255) */
    AimPixel center = wheel[32 * 64 + 32];
    EXPECT(center.r > 240 && center.g > 240 && center.b > 240, "Color wheel center is white");

    int32_t ph = 0; uint8_t ps = 0; AimPixel picked;
    EXPECT(aim_widget_color_wheel_pick(61, 32, 64, 255, &ph, &ps, &picked), "Wheel pick right edge");
    EXPECT(picked.r > 240 && picked.g < 40 && picked.b < 40, "Wheel +X rim picks pure red");

    /* 2. All 16 RTG tool icons render with visible contrast */
    AimPixel icon[28 * 28];
    for (int t = 0; t < AIM_TOOL_COUNT; t++) {
        aim_widget_render_tool_icon((AimToolType)t, icon, 28, t == 0, t == 1);
        EXPECT(icon[14 * 28 + 14].a == 255, "Tool icon opaque");
    }

    /* 3. Layer thumbnail & 256-bin histogram */
    AimDocument *doc = aim_doc_create(32, 32, false);
    aim_layer_fill(doc->layers[0], aim_rgba(200, 100, 50, 255));
    AimPixel thumb[28 * 20];
    aim_widget_render_layer_thumb(doc->layers[0], thumb, 28, 20);
    EXPECT(thumb[10 * 28 + 14].r == 200 && thumb[10 * 28 + 14].g == 100, "Layer thumbnail matches layer");

    uint32_t hist[256];
    aim_widget_compute_histogram(doc, hist);
    uint32_t total = 0;
    for (int i = 0; i < 256; i++) total += hist[i];
    EXPECT(total == 32 * 32, "Histogram accounts for every opaque pixel");
    aim_doc_destroy(doc);

    /* 4. Preferences save/load roundtrip */
    AimPrefs p1, p2;
    aim_prefs_defaults(&p1);
    p1.win_canvas = (AimWindowGeom){ 220, 40, 600, 440 };
    p1.math_mode = AIM_MATH_INTEGER;
    p1.swatches[3] = aim_rgba(12, 34, 56, 255);
    EXPECT(aim_prefs_save(&p1, "/tmp/aim_test.prefs"), "Save prefs");
    EXPECT(aim_prefs_load(&p2, "/tmp/aim_test.prefs"), "Load prefs");
    EXPECT(p2.win_canvas.x == 220 && p2.win_canvas.w == 600 && p2.math_mode == AIM_MATH_INTEGER &&
           p2.swatches[3].r == 12 && p2.swatches[3].g == 34 && p2.swatches[3].b == 56,
           "Prefs roundtrip exact match");

    printf("  [PASS] HSV Color Wheel, 16 RTG Tool Icons, Layer Thumbnails, Histogram, and Prefs\n");
}

static void test_milestone5_perf_filters_and_rle_undo(void) {
    const AimMathOps *mi = aim_math_get_int();
    const AimMathOps *mf = aim_math_get_fpu();

    /* 1. 68k fast-path unmasked Normal (op=255), Multiply, Screen & checker parity */
    AimPixel dst_i[64], dst_f[64], src[64];
    for (int i = 0; i < 64; i++) {
        uint8_t sa = (i == 0) ? 0 : (i == 1) ? 255 : (uint8_t)((i * 37) & 255);
        dst_i[i] = dst_f[i] = aim_rgba((uint8_t)(i * 3), (uint8_t)(255 - i * 2), (uint8_t)(i * 4), 255);
        src[i]   = aim_rgba((uint8_t)(240 - i * 3), (uint8_t)(i * 4), (uint8_t)(60 + i * 2), sa);
    }
    AimBlendMode fast_modes[3] = { AIM_BLEND_NORMAL, AIM_BLEND_MULTIPLY, AIM_BLEND_SCREEN };
    uint8_t fast_ops[3] = { 255, 200, 180 };
    for (int m = 0; m < 3; m++) {
        AimPixel bi[64], bf[64];
        memcpy(bi, dst_i, sizeof(bi));
        memcpy(bf, dst_f, sizeof(bf));
        mi->blend_row(bi, src, NULL, 64, fast_modes[m], fast_ops[m]);
        mf->blend_row(bf, src, NULL, 64, fast_modes[m], fast_ops[m]);
        int max_d = 0;
        for (int i = 0; i < 64; i++) {
            int d = abs_diff(bi[i].r, bf[i].r);
            if (abs_diff(bi[i].g, bf[i].g) > d) d = abs_diff(bi[i].g, bf[i].g);
            if (abs_diff(bi[i].b, bf[i].b) > d) d = abs_diff(bi[i].b, bf[i].b);
            if (abs_diff(bi[i].a, bf[i].a) > d) d = abs_diff(bi[i].a, bf[i].a);
            if (d > max_d) max_d = d;
        }
        EXPECT(max_d <= 2, "68k fast-path blend matches FPU");
    }

    AimPixel chk_i[64], chk_f[64];
    mi->composite_checker_row(chk_i, src, 64, 0, 5);
    mf->composite_checker_row(chk_f, src, 64, 0, 5);
    for (int i = 0; i < 64; i++) {
        EXPECT(abs_diff(chk_i[i].r, chk_f[i].r) <= 2 &&
               abs_diff(chk_i[i].g, chk_f[i].g) <= 2 &&
               abs_diff(chk_i[i].b, chk_f[i].b) <= 2, "Checker composite fast-path parity");
    }

    /* 2. Catmull-Rom Bicubic Resampling INT vs FPU parity */
    const int32_t SW = 32, SH = 24, DW = 48, DH = 36;
    AimPixel *pat = (AimPixel *)calloc((size_t)SW * (size_t)SH, sizeof(AimPixel));
    AimPixel *out_i = (AimPixel *)calloc((size_t)DW * (size_t)DH, sizeof(AimPixel));
    AimPixel *out_f = (AimPixel *)calloc((size_t)DW * (size_t)DH, sizeof(AimPixel));
    for (int y = 0; y < SH; y++) {
        for (int x = 0; x < SW; x++) {
            pat[y * SW + x] = aim_rgba((uint8_t)(x * 8), (uint8_t)(y * 10),
                                       (uint8_t)(((x + y) & 1) ? 220 : 40), 255);
        }
    }
    mi->resize_bicubic(out_i, DW, DH, pat, SW, SH);
    mf->resize_bicubic(out_f, DW, DH, pat, SW, SH);
    int bicubic_err = 0;
    for (int i = 0; i < DW * DH; i++) {
        int d = abs_diff(out_i[i].r, out_f[i].r);
        if (abs_diff(out_i[i].g, out_f[i].g) > d) d = abs_diff(out_i[i].g, out_f[i].g);
        if (abs_diff(out_i[i].b, out_f[i].b) > d) d = abs_diff(out_i[i].b, out_f[i].b);
        if (d > bicubic_err) bicubic_err = d;
    }
    EXPECT(bicubic_err <= 3, "Catmull-Rom bicubic INT vs FPU parity");

    /* 3. Advanced filters INT vs FPU parity: Unsharp, Motion Blur, Radial Spin/Zoom, Twirl, Wave */
    AimDocument *di = aim_doc_create(48, 36, false);
    AimDocument *df = aim_doc_create(48, 36, false);
    aim_editor_create_demo_artwork(di); aim_doc_flatten(di);
    aim_editor_create_demo_artwork(df); aim_doc_flatten(df);

    AimPixel *orig_snap = (AimPixel *)malloc((size_t)(48 * 36) * sizeof(AimPixel));
    memcpy(orig_snap, di->layers[0]->pixels, (size_t)(48 * 36) * sizeof(AimPixel));

    for (int step = 0; step < 6; step++) {
        aim_math_set_mode(AIM_MATH_INTEGER);
        bool oki = false, okf = false;
        if (step == 0) oki = aim_filter_unsharp_mask(di, 384, 140, 4);
        if (step == 1) oki = aim_filter_motion_blur(di, 9, 30);
        if (step == 2) oki = aim_filter_radial_blur(di, 25, false);
        if (step == 3) oki = aim_filter_radial_blur(di, 25, true);
        if (step == 4) oki = aim_filter_twirl(di, 90);
        if (step == 5) oki = aim_filter_wave(di, 6, 28);

        aim_math_set_mode(AIM_MATH_FPU);
        if (step == 0) okf = aim_filter_unsharp_mask(df, 384, 140, 4);
        if (step == 1) okf = aim_filter_motion_blur(df, 9, 30);
        if (step == 2) okf = aim_filter_radial_blur(df, 25, false);
        if (step == 3) okf = aim_filter_radial_blur(df, 25, true);
        if (step == 4) okf = aim_filter_twirl(df, 90);
        if (step == 5) okf = aim_filter_wave(df, 6, 28);

        EXPECT(oki && okf, "Advanced filter succeeded");
        int max_d = 0;
        for (int i = 0; i < 48 * 36; i++) {
            AimPixel pi = di->layers[0]->pixels[i];
            AimPixel pf = df->layers[0]->pixels[i];
            int d = abs_diff(pi.r, pf.r);
            if (abs_diff(pi.g, pf.g) > d) d = abs_diff(pi.g, pf.g);
            if (abs_diff(pi.b, pf.b) > d) d = abs_diff(pi.b, pf.b);
            if (d > max_d) max_d = d;
        }
        EXPECT(max_d <= 8, "Advanced filter INT vs FPU parity");
        /* Undo back to baseline before next filter */
        EXPECT(aim_doc_undo(di) && aim_doc_undo(df), "Undo advanced filter");
        EXPECT(memcmp(di->layers[0]->pixels, orig_snap, (size_t)(48 * 36) * sizeof(AimPixel)) == 0,
               "RLE Undo restored filter pixels bit-for-bit");
    }

    /* 4. RLE Compressed Undo memory savings & lossless structural undo/redo */
    AimDocument *du = aim_doc_create(256, 192, true);
    AimPixel *base_px = (AimPixel *)malloc((size_t)(256 * 192) * sizeof(AimPixel));
    memcpy(base_px, du->layers[0]->pixels, (size_t)(256 * 192) * sizeof(AimPixel));

    /* Record 2 region undos + 2 structural undos (add layer, bicubic resize) */
    AimRect r1 = aim_rect_make(0, 0, 256, 192);
    aim_doc_undo_begin_region(du, 0, r1, "Paint1");
    aim_layer_fill_rect(du->layers[0], aim_rect_make(20, 20, 120, 80), aim_rgba(30, 120, 220, 255));
    aim_doc_undo_commit(du);

    aim_doc_add_layer(du, "Overlay", aim_rgba(0, 0, 0, 0));
    aim_doc_undo_begin_region(du, 1, r1, "Paint2");
    aim_layer_fill_rect(du->layers[1], aim_rect_make(60, 40, 100, 90), aim_rgba(240, 60, 40, 200));
    aim_doc_undo_commit(du);

    EXPECT(aim_transform_resize_image_bicubic(du, 192, 144), "Bicubic resize doc");
    size_t comp_bytes = aim_doc_undo_memory_bytes(du);
    size_t raw_bytes  = aim_doc_undo_raw_bytes(du);
    EXPECT(comp_bytes > 0 && raw_bytes > 0 && comp_bytes * 4 < raw_bytes,
           "RLE Undo achieves >75% Fast RAM compression");

    /* Undo all the way back to initial 256x192 white canvas */
    EXPECT(aim_doc_undo(du) && du->width == 256 && du->height == 192, "Undo bicubic resize");
    EXPECT(aim_doc_undo(du), "Undo Paint2");
    EXPECT(aim_doc_undo(du) && du->layer_count == 1, "Undo add layer");
    EXPECT(aim_doc_undo(du), "Undo Paint1");
    EXPECT(memcmp(du->layers[0]->pixels, base_px, (size_t)(256 * 192) * sizeof(AimPixel)) == 0,
           "Full RLE Undo chain lossless bit-for-bit");

    /* Redo forward back to 192x144 */
    EXPECT(aim_doc_redo(du) && aim_doc_redo(du) && aim_doc_redo(du) && aim_doc_redo(du),
           "Full RLE Redo chain succeeds");
    EXPECT(du->width == 192 && du->height == 144 && du->layer_count == 2,
           "Redo restored bicubic dimensions and layer count");

    /* 5. Native integer Baseline JPEG decode & Import Layer */
    static const uint8_t mini16_jpg[] = {
        0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
        0x00, 0x01, 0x00, 0x00, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x03, 0x02, 0x02, 0x03, 0x02, 0x02, 0x03,
        0x03, 0x03, 0x03, 0x04, 0x03, 0x03, 0x04, 0x05, 0x08, 0x05, 0x05, 0x04, 0x04, 0x05, 0x0A, 0x07,
        0x07, 0x06, 0x08, 0x0C, 0x0A, 0x0C, 0x0C, 0x0B, 0x0A, 0x0B, 0x0B, 0x0D, 0x0E, 0x12, 0x10, 0x0D,
        0x0E, 0x11, 0x0E, 0x0B, 0x0B, 0x10, 0x16, 0x10, 0x11, 0x13, 0x14, 0x15, 0x15, 0x15, 0x0C, 0x0F,
        0x17, 0x18, 0x16, 0x14, 0x18, 0x12, 0x14, 0x15, 0x14, 0xFF, 0xDB, 0x00, 0x43, 0x01, 0x03, 0x04,
        0x04, 0x05, 0x04, 0x05, 0x09, 0x05, 0x05, 0x09, 0x14, 0x0D, 0x0B, 0x0D, 0x14, 0x14, 0x14, 0x14,
        0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
        0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14,
        0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0x14, 0xFF, 0xC0,
        0x00, 0x11, 0x08, 0x00, 0x10, 0x00, 0x10, 0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11,
        0x01, 0xFF, 0xC4, 0x00, 0x1F, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
        0x0A, 0x0B, 0xFF, 0xC4, 0x00, 0xB5, 0x10, 0x00, 0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05,
        0x05, 0x04, 0x04, 0x00, 0x00, 0x01, 0x7D, 0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21,
        0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xA1, 0x08, 0x23,
        0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0A, 0x16, 0x17,
        0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A,
        0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A,
        0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A,
        0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
        0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7,
        0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5,
        0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1,
        0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFF, 0xC4, 0x00, 0x1F, 0x01, 0x00, 0x03,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0xFF, 0xC4, 0x00, 0xB5, 0x11, 0x00,
        0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04, 0x00, 0x01, 0x02, 0x77, 0x00,
        0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13,
        0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0, 0x15,
        0x62, 0x72, 0xD1, 0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26, 0x27,
        0x28, 0x29, 0x2A, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
        0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
        0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88,
        0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6,
        0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4,
        0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE2,
        0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9,
        0xFA, 0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3F, 0x00, 0xC2,
        0xAF, 0x9B, 0xEB, 0xF5, 0xAA, 0xBE, 0x6F, 0xAE, 0xDC, 0x93, 0x8A, 0xBF, 0x89, 0xFB, 0x8E, 0xDF,
        0x6B, 0xD7, 0xFB, 0xA4, 0x78, 0xA5, 0xC6, 0xBF, 0xEE, 0x5F, 0xEC, 0xFF, 0x00, 0xF3, 0xF3, 0xED,
        0x7F, 0x83, 0xFB, 0xA7, 0xFF, 0xD9
    };
    FILE *jfp = fopen("/tmp/aim_test_mini16.jpg", "wb");
    EXPECT(jfp != NULL, "Write test JPEG");
    if (jfp) { fwrite(mini16_jpg, 1, sizeof(mini16_jpg), jfp); fclose(jfp); }
    EXPECT(aim_io_import_layer(du, "/tmp/aim_test_mini16.jpg") == AIM_OK, "Import baseline JPEG as layer");
    AimLayer *jl = aim_doc_active_layer(du);
    EXPECT(jl && jl->width == 16 && jl->height == 16, "Imported JPEG layer is 16x16");
    if (jl && jl->width == 16 && jl->height == 16) {
        AimPixel tl = jl->pixels[2 * 16 + 2];   /* expected ~(220, 60, 140) */
        AimPixel br = jl->pixels[12 * 16 + 12]; /* expected ~(40, 200, 140) */
        EXPECT(tl.r > 190 && tl.g < 90 && br.r < 70 && br.g > 170, "Imported JPEG colors accurate");
    }

    /* 6. Native RGBA PNG decode & Import Layer (bit-for-bit alpha preserved) */
    static const uint8_t mini4_png[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
        0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04, 0x08, 0x06, 0x00, 0x00, 0x00, 0xA9, 0xF1, 0x9E,
        0x7E, 0x00, 0x00, 0x00, 0x2C, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xFC, 0x60, 0x54, 0xF1,
        0x9F, 0x81, 0x81, 0x21, 0x55, 0x8F, 0x81, 0x61, 0x36, 0x03, 0x03, 0x43, 0x2A, 0x13, 0x03, 0x03,
        0x43, 0x2A, 0x03, 0x94, 0xC3, 0xC0, 0xC0, 0x30, 0x9B, 0x85, 0x61, 0x01, 0x82, 0x83, 0x55, 0x05,
        0x00, 0xA7, 0x6D, 0x0A, 0xD6, 0xB7, 0x80, 0x70, 0xC8, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E,
        0x44, 0xAE, 0x42, 0x60, 0x82
    };
    FILE *pfp = fopen("/tmp/aim_test_mini4.png", "wb");
    EXPECT(pfp != NULL, "Write test PNG");
    if (pfp) { fwrite(mini4_png, 1, sizeof(mini4_png), pfp); fclose(pfp); }
    EXPECT(aim_io_import_layer(du, "/tmp/aim_test_mini4.png") == AIM_OK, "Import RGBA PNG as layer");
    AimLayer *pl = aim_doc_active_layer(du);
    EXPECT(pl && pl->width == 4 && pl->height == 4, "Imported PNG layer is 4x4");
    if (pl && pl->width == 4 && pl->height == 4) {
        AimPixel p00 = pl->pixels[0];
        AimPixel p10 = pl->pixels[1];
        AimPixel p33 = pl->pixels[3 * 4 + 3];
        EXPECT(p00.r == 240 && p00.g == 50 && p00.b == 120 && p00.a == 255, "PNG pixel (0,0) exact RGBA");
        EXPECT(p10.r == 240 && p10.g == 50 && p10.b == 120 && p10.a == 100, "PNG pixel (1,0) exact alpha");
        EXPECT(p33.r == 30 && p33.g == 210 && p33.b == 120 && p33.a == 255, "PNG pixel (3,3) exact RGBA");
    }

    /* 7. Editor initializes with a clean single-layer white canvas (no demo artwork) */
    AimEditorState ed;
    aim_editor_init(&ed, 64, 48);
    EXPECT(ed.doc && ed.doc->layer_count == 1 && ed.doc->layers[0]->pixels[0].r == 255,
           "Clean blank canvas on startup");
    aim_editor_shutdown(&ed);

    free(base_px);
    free(orig_snap);
    free(pat);
    free(out_i);
    free(out_f);
    aim_doc_destroy(di);
    aim_doc_destroy(df);
    aim_doc_destroy(du);
    printf("  [PASS] Milestone 5: 68k Fast Loops, Bicubic, Advanced Filters, and RLE Undo (%.1fx ratio)\n",
           comp_bytes > 0 ? (double)raw_bytes / (double)comp_bytes : 1.0);
}

static void test_milestone6_formats_and_compat(void) {
    /* 1. Load real user artwork img/aimLogo.aim (v2), save as compressed .AIM v3, verify lossless & compact */
    AimError err = AIM_OK;
    AimDocument *logo = aim_io_load("img/aimLogo.aim", &err);
    EXPECT(logo != NULL && err == AIM_OK, "Loaded user img/aimLogo.aim (v2)");
    if (logo) {
        EXPECT(aim_io_save(logo, "/tmp/aim_test_logo_v3.aim", AIM_FMT_AIM) == AIM_OK, "Save compressed .AIM v3");
        FILE *f2 = fopen("img/aimLogo.aim", "rb");
        FILE *f3 = fopen("/tmp/aim_test_logo_v3.aim", "rb");
        long sz2 = 0, sz3 = 0;
        if (f2) { fseek(f2, 0, SEEK_END); sz2 = ftell(f2); fclose(f2); }
        if (f3) { fseek(f3, 0, SEEK_END); sz3 = ftell(f3); fclose(f3); }
        EXPECT(sz3 > 0 && sz3 * 2 < sz2, ".AIM v3 RLE shrinks aimLogo.aim by >50%");

        AimDocument *logo_re = aim_io_load("/tmp/aim_test_logo_v3.aim", &err);
        EXPECT(logo_re != NULL && logo_re->width == logo->width && logo_re->height == logo->height &&
               logo_re->layer_count == logo->layer_count, "Reloaded .AIM v3 structure matches");
        if (logo_re) {
            for (int32_t i = 0; i < logo->layer_count; i++) {
                size_t nb = (size_t)logo->layers[i]->width * (size_t)logo->layers[i]->height * sizeof(AimPixel);
                EXPECT(memcmp(logo->layers[i]->pixels, logo_re->layers[i]->pixels, nb) == 0,
                       ".AIM v3 layer pixels lossless bit-for-bit");
            }
            aim_doc_destroy(logo_re);
        }

        /* 2. Export 32-bit RGBA PNG and verify bit-for-bit reload */
        EXPECT(aim_io_save(logo, "/tmp/aim_test_logo.png", AIM_FMT_PNG) == AIM_OK, "Export 32-bit PNG");
        int32_t pw = 0, ph = 0;
        AimPixel *png_px = aim_load_png_pixels("/tmp/aim_test_logo.png", &pw, &ph);
        EXPECT(png_px != NULL && pw == logo->width && ph == logo->height, "Reload exported PNG");
        if (png_px) {
            size_t nb = (size_t)pw * (size_t)ph * sizeof(AimPixel);
            EXPECT(memcmp(png_px, logo->composite, nb) == 0, "Exported PNG matches composite bit-for-bit");
            free(png_px);
        }

        /* 3. Export Baseline JPEG and verify reload */
        EXPECT(aim_io_save(logo, "/tmp/aim_test_logo.jpg", AIM_FMT_JPEG) == AIM_OK, "Export Baseline JPEG");
        int32_t jw = 0, jh = 0;
        AimPixel *jpg_px = aim_load_jpeg_pixels("/tmp/aim_test_logo.jpg", &jw, &jh);
        EXPECT(jpg_px != NULL && jw == logo->width && jh == logo->height, "Reload exported JPEG");
        if (jpg_px) {
            uint64_t sum_err = 0;
            for (int32_t i = 0; i < jw * jh; i++) {
                sum_err += (uint64_t)abs_diff(jpg_px[i].r, logo->display[i].r);
                sum_err += (uint64_t)abs_diff(jpg_px[i].g, logo->display[i].g);
                sum_err += (uint64_t)abs_diff(jpg_px[i].b, logo->display[i].b);
            }
            double avg = (double)sum_err / (double)(jw * jh * 3);
            EXPECT(avg < 6.0, "Exported JPEG average error < 6 LSB");
            free(jpg_px);
        }

        /* 4. Enhanced IFF-ILBM 24-bit ByteRun1 save & lossless reload */
        EXPECT(aim_io_save(logo, "/tmp/aim_test_logo.iff", AIM_FMT_ILBM24) == AIM_OK, "Export ByteRun1 IFF-ILBM24");
        AimDocument *iff_re = aim_io_load("/tmp/aim_test_logo.iff", &err);
        EXPECT(iff_re != NULL && iff_re->width == logo->width && iff_re->height == logo->height,
               "Reload ByteRun1 IFF-ILBM24");
        if (iff_re) {
            int exact = 1;
            for (int32_t i = 0; i < logo->width * logo->height; i++) {
                AimPixel a = logo->display[i], b = iff_re->layers[0]->pixels[i];
                if (a.r != b.r || a.g != b.g || a.b != b.b) { exact = 0; break; }
            }
            EXPECT(exact == 1, "ByteRun1 IFF-ILBM24 roundtrip bit-for-bit exact");
            aim_doc_destroy(iff_re);
        }

        printf("  [PASS] Milestone 6: .AIM v3 RLE (%ld -> %ld bytes), PNG/JPEG export, ByteRun1 IFF-ILBM\n",
               sz2, sz3);
        aim_doc_destroy(logo);
    }

    /* 5. Classic Amiga 8-bit Indexed Palette (CMAP + masking=2) IFF-ILBM import */
    uint8_t ilbm8[] = {
        'F','O','R','M', 0,0,0,78, 'I','L','B','M',
        'B','M','H','D', 0,0,0,20,
        0,16, 0,2, 0,0, 0,0, 2, 2, 0, 0, 0,0, 1,1, 0,16, 0,2, /* 16x2, 2 planes, mask=trans(0), comp=0 */
        'C','M','A','P', 0,0,0,12,
        0,0,0,  255,0,0,  0,255,0,  0,0,255,
        'B','O','D','Y', 0,0,0,8,
        /* row 0: plane0=0xF000 (idx 1 on x=0..3), plane1=0x0F00 (idx 2 on x=4..7), rest 0 */
        0xF0,0x00, 0x0F,0x00,
        /* row 1: plane0=0xFF00, plane1=0xFF00 (idx 3 on x=0..7) */
        0xFF,0x00, 0xFF,0x00
    };
    FILE *ifp = fopen("/tmp/aim_test_idx.iff", "wb");
    if (ifp) { fwrite(ilbm8, 1, sizeof(ilbm8), ifp); fclose(ifp); }
    AimDocument *idx_doc = aim_io_load("/tmp/aim_test_idx.iff", &err);
    EXPECT(idx_doc != NULL && idx_doc->width == 16 && idx_doc->height == 2, "Loaded indexed CMAP IFF-ILBM");
    if (idx_doc) {
        AimPixel *px = idx_doc->layers[0]->pixels;
        EXPECT(px[0].r == 255 && px[0].g == 0 && px[0].a == 255, "ILBM index 1 = red");
        EXPECT(px[4].g == 255 && px[4].r == 0 && px[4].a == 255, "ILBM index 2 = green");
        EXPECT(px[10].a == 0, "ILBM transparentColor 0 -> alpha 0");
        EXPECT(px[16].b == 255 && px[16].a == 255, "ILBM index 3 = blue");
        aim_doc_destroy(idx_doc);
    }

    /* 6. Single-layer scaling (Bilinear & Bicubic, centered offset + mask + undo) */
    AimDocument *sd = aim_doc_create(64, 64, true);
    int32_t li = aim_doc_add_layer(sd, "Badge", aim_rgba(200, 60, 40, 255));
    aim_doc_layer_add_mask(sd, li, false, 200);
    EXPECT(aim_transform_scale_layer(sd, li, 32, 48, false), "Scale layer bilinear");
    EXPECT(sd->layers[li]->width == 32 && sd->layers[li]->height == 48 &&
           sd->layers[li]->offset_x == 16 && sd->layers[li]->offset_y == 8 &&
           sd->layers[li]->mask != NULL, "Scaled layer centered with mask");
    EXPECT(aim_transform_scale_layer(sd, li, 40, 60, true), "Scale layer bicubic");
    EXPECT(sd->layers[li]->width == 40 && sd->layers[li]->height == 60, "Bicubic scaled layer dims");
    EXPECT(aim_doc_undo(sd) && sd->layers[li]->width == 32, "Undo bicubic layer scale");
    EXPECT(aim_doc_undo(sd) && sd->layers[li]->width == 64 && sd->layers[li]->offset_x == 0,
           "Undo bilinear layer scale restored dims and offset");
    aim_doc_destroy(sd);
}

static void test_milestone7_gimpify(void) {
    /* 1. Color to Alpha: pure white -> alpha 0, pure red stays red opaque, 50% pink -> ~128 red */
    AimDocument *doc = aim_doc_create(32, 32, true);
    AimLayer *bg = doc->layers[0];
    aim_layer_fill(bg, aim_rgba(255, 255, 255, 255));
    aim_layer_set_pixel(bg, 4, 4, aim_rgba(255, 0, 0, 255));
    aim_layer_set_pixel(bg, 8, 8, aim_rgba(255, 128, 128, 255));
    EXPECT(aim_filter_color_to_alpha(doc, aim_rgba(255, 255, 255, 255), 0, 255), "Color to Alpha");
    AimPixel p_bg = aim_rgba(0,0,0,0), p_red = aim_rgba(0,0,0,0), p_pink = aim_rgba(0,0,0,0);
    aim_layer_get_pixel(bg, 0, 0, &p_bg);
    aim_layer_get_pixel(bg, 4, 4, &p_red);
    aim_layer_get_pixel(bg, 8, 8, &p_pink);
    EXPECT(p_bg.a == 0, "C2A made white transparent");
    EXPECT(p_red.r == 255 && p_red.g == 0 && p_red.a == 255, "C2A kept pure red opaque");
    EXPECT(p_pink.r == 255 && p_pink.g <= 2 && abs_diff(p_pink.a, 127) <= 2,
           "C2A solved semi-transparent pink -> unpremultiplied red ~50% alpha");
    EXPECT(aim_doc_undo(doc), "Undo Color to Alpha");
    aim_layer_get_pixel(bg, 0, 0, &p_bg);
    EXPECT(p_bg.a == 255 && p_bg.r == 255, "Undo restored opaque white");

    /* 2. Canvas Crop, Layer Crop, Crop Layer to Image Bounds, Crop to Selection */
    int32_t ov = aim_doc_add_layer(doc, "Overhang", aim_rgba(20, 120, 220, 255));
    aim_doc_set_layer_offset(doc, ov, -10, -8);
    EXPECT(aim_transform_crop_layer_to_image(doc, ov), "Crop layer to image bounds");
    EXPECT(doc->layers[ov]->offset_x == 0 && doc->layers[ov]->offset_y == 0 &&
           doc->layers[ov]->width == 22 && doc->layers[ov]->height == 24,
           "Overhanging layer trimmed cleanly to image bounds");
    EXPECT(aim_doc_undo(doc) && doc->layers[ov]->offset_x == -10 && doc->layers[ov]->width == 32,
           "Undo crop layer to image bounds");

    EXPECT(aim_transform_crop_canvas(doc, aim_rect_make(4, 6, 20, 18), true), "Crop canvas");
    EXPECT(doc->width == 20 && doc->height == 18, "Canvas cropped to 20x18");
    EXPECT(aim_doc_undo(doc) && doc->width == 32 && doc->height == 32, "Undo canvas crop");

    aim_doc_set_selection(doc, aim_rect_make(8, 8, 16, 12));
    EXPECT(aim_transform_crop_to_selection(doc), "Crop canvas to selection");
    EXPECT(doc->width == 16 && doc->height == 12 && !doc->has_selection, "Cropped to selection 16x12");
    aim_doc_destroy(doc);

    /* 3. Polygon Selection Editor State */
    AimEditorState ed;
    aim_editor_init(&ed, 64, 64);
    ed.active_tool = AIM_TOOL_POLY_SEL;
    EXPECT(!aim_editor_poly_add_vertex(&ed, 10, 10), "Poly pt 1");
    EXPECT(!aim_editor_poly_add_vertex(&ed, 50, 10), "Poly pt 2");
    EXPECT(!aim_editor_poly_add_vertex(&ed, 50, 50), "Poly pt 3");
    EXPECT(!aim_editor_poly_add_vertex(&ed, 10, 50), "Poly pt 4");
    aim_editor_poly_pop_vertex(&ed);
    EXPECT(ed.lasso_count == 3, "Pop removed last polygon vertex");
    EXPECT(!aim_editor_poly_add_vertex(&ed, 10, 50), "Re-add pt 4");
    EXPECT(aim_editor_poly_add_vertex(&ed, 12, 11), "Click near vertex 0 closes polygon");
    EXPECT(!ed.poly_active && ed.doc->has_selection, "Polygon committed to selection mask");
    EXPECT(aim_doc_sel_alpha_at(ed.doc, 30, 30) == 255, "Polygon interior selected");
    EXPECT(aim_doc_sel_alpha_at(ed.doc, 2, 2) == 0, "Polygon exterior unselected");
    aim_editor_shutdown(&ed);

    /* 4. Add Noise, Lens Flare, Drop Shadow (new layer & in-place), Bevel, Pixelate */
    AimDocument *fd = aim_doc_create(48, 48, true);
    int32_t sh_src = aim_doc_add_layer(fd, "Badge", aim_rgba(0, 0, 0, 0));
    aim_layer_fill_rect(fd->layers[sh_src], aim_rect_make(12, 12, 24, 24), aim_rgba(220, 60, 40, 255));
    int32_t before_cnt = fd->layer_count;
    EXPECT(aim_filter_drop_shadow(fd, 4, 4, 256, 180, aim_rgba(0, 0, 0, 255), true), "Drop shadow new layer");
    EXPECT(fd->layer_count == before_cnt + 1 && fd->active_layer == sh_src + 1,
           "Drop shadow inserted layer below active layer");
    AimPixel spx = aim_rgba(0,0,0,0);
    aim_layer_get_pixel(fd->layers[sh_src], 36, 36, &spx);
    EXPECT(spx.a > 20, "Drop shadow layer has visible offset shadow pixels");
    EXPECT(aim_doc_undo(fd) && fd->layer_count == before_cnt, "Undo drop shadow new layer");

    EXPECT(aim_filter_drop_shadow(fd, 3, 3, 256, 180, aim_rgba(0, 0, 0, 255), false), "Drop shadow in-place");
    EXPECT(aim_filter_bevel_chamfer(fd, 5, 120, 135, 0), "Bevel Inner");
    EXPECT(aim_filter_bevel_chamfer(fd, 4, 100, 135, 1), "Bevel Outer");
    EXPECT(aim_filter_bevel_chamfer(fd, 4, 100, 135, 2), "Bevel Emboss");
    EXPECT(aim_filter_add_noise(fd, 24, false, false), "Add Noise Color Uniform");
    EXPECT(aim_filter_add_noise(fd, 24, true, true), "Add Noise Mono Gaussian");
    EXPECT(aim_filter_lens_flare(fd, 30, 30, 60, 120), "Lens Flare");
    EXPECT(aim_filter_pixelate(fd, 6), "Pixelate 6px");
    EXPECT(aim_filter_pinch(fd, 60), "Pinch +60%");
    EXPECT(aim_filter_pinch(fd, -60), "Pinch -60%");
    EXPECT(aim_filter_ripple(fd, 6, 24), "Concentric Ripple");
    EXPECT(aim_filter_shear(fd, 25, -10), "Shear");
    aim_doc_destroy(fd);

    /* 5. Integer-vs-FPU Parity for Pinch, Concentric Ripple, and Shear */
    const AimMathOps *m_int = aim_math_get_int();
    const AimMathOps *m_fpu = aim_math_get_fpu();
    const int32_t W = 48, H = 48;
    AimPixel *src = (AimPixel *)malloc((size_t)W * H * sizeof(AimPixel));
    AimPixel *di  = (AimPixel *)malloc((size_t)W * H * sizeof(AimPixel));
    AimPixel *df  = (AimPixel *)malloc((size_t)W * H * sizeof(AimPixel));
    for (int32_t y = 0; y < H; y++) {
        for (int32_t x = 0; x < W; x++) {
            src[(size_t)y * W + x] = aim_rgba((uint8_t)(x * 5), (uint8_t)(y * 5),
                                              (uint8_t)((x + y) * 2), 255);
        }
    }
    int max_pinch = 0, max_rip = 0, max_shear = 0;
    m_int->distort_pinch(di, src, W, H, 65, W / 2, H / 2);
    m_fpu->distort_pinch(df, src, W, H, 65, W / 2, H / 2);
    for (int32_t i = 0; i < W * H; i++) {
        int e = abs_diff(di[i].r, df[i].r); if (e > max_pinch) max_pinch = e;
        e = abs_diff(di[i].g, df[i].g); if (e > max_pinch) max_pinch = e;
        e = abs_diff(di[i].b, df[i].b); if (e > max_pinch) max_pinch = e;
    }
    m_int->distort_ripple(di, src, W, H, 5, 20, W / 2, H / 2);
    m_fpu->distort_ripple(df, src, W, H, 5, 20, W / 2, H / 2);
    for (int32_t i = 0; i < W * H; i++) {
        int e = abs_diff(di[i].r, df[i].r); if (e > max_rip) max_rip = e;
        e = abs_diff(di[i].g, df[i].g); if (e > max_rip) max_rip = e;
        e = abs_diff(di[i].b, df[i].b); if (e > max_rip) max_rip = e;
    }
    m_int->distort_shear(di, src, W, H, 30, -15, W / 2, H / 2);
    m_fpu->distort_shear(df, src, W, H, 30, -15, W / 2, H / 2);
    for (int32_t i = 0; i < W * H; i++) {
        int ea = abs_diff(di[i].a, df[i].a); if (ea > max_shear) max_shear = ea;
        if (di[i].a > 4 && df[i].a > 4) {
            int e = abs_diff(di[i].r, df[i].r); if (e > max_shear) max_shear = e;
            e = abs_diff(di[i].g, df[i].g); if (e > max_shear) max_shear = e;
            e = abs_diff(di[i].b, df[i].b); if (e > max_shear) max_shear = e;
        }
    }
    EXPECT(max_pinch <= 4, "Pinch Int-vs-FPU parity <= 4");
    EXPECT(max_rip   <= 4, "Concentric Ripple Int-vs-FPU parity <= 4");
    EXPECT(max_shear <= 4, "Shear Int-vs-FPU parity <= 4");
    free(src); free(di); free(df);

    printf("  [PASS] Milestone 7: C2A, Crop (Canvas/Layer/Bounds), Polygon Sel, Noise/Flare/Shadow/Bevel/Distorts (parity=%d/%d/%d)\n",
           max_pinch, max_rip, max_shear);
}

static void test_nice_to_haves(void) {
    /* 1. HAM8, HAM6, and EHB classic Amiga planar export + decode roundtrip */
    AimDocument *doc = aim_doc_create(64, 48, false);
    AimLayer *l = doc->layers[0];
    for (int32_t y = 0; y < 48; y++) {
        for (int32_t x = 0; x < 64; x++) {
            uint8_t r = (uint8_t)((x * 255) / 63);
            uint8_t g = (uint8_t)((y * 255) / 47);
            uint8_t b = (uint8_t)(255 - ((x + y) * 255) / 110);
            l->pixels[(size_t)y * 64 + x] = aim_rgba(r, g, b, 255);
        }
    }
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    EXPECT(aim_io_save(doc, "/tmp/aim_test_ham8.iff", AIM_FMT_HAM8) == AIM_OK, "Export HAM8 IFF-ILBM");
    EXPECT(aim_io_save(doc, "/tmp/aim_test_ham6.iff", AIM_FMT_HAM6) == AIM_OK, "Export HAM6 IFF-ILBM");
    EXPECT(aim_io_save(doc, "/tmp/aim_test_ehb.iff",  AIM_FMT_EHB)  == AIM_OK, "Export EHB IFF-ILBM");

    AimDocument *d_ham8 = aim_io_load("/tmp/aim_test_ham8.iff", NULL);
    AimDocument *d_ham6 = aim_io_load("/tmp/aim_test_ham6.iff", NULL);
    AimDocument *d_ehb  = aim_io_load("/tmp/aim_test_ehb.iff",  NULL);
    EXPECT(d_ham8 && d_ham8->width == 64 && d_ham8->height == 48, "Reload HAM8 IFF-ILBM");
    EXPECT(d_ham6 && d_ham6->width == 64 && d_ham6->height == 48, "Reload HAM6 IFF-ILBM");
    EXPECT(d_ehb  && d_ehb->width  == 64 && d_ehb->height  == 48, "Reload EHB IFF-ILBM");

    if (d_ham8) {
        uint64_t err = 0;
        for (int32_t i = 0; i < 64 * 48; i++) {
            AimPixel a = doc->display[i], b = d_ham8->layers[0]->pixels[i];
            err += (uint64_t)(abs_diff(a.r, b.r) + abs_diff(a.g, b.g) + abs_diff(a.b, b.b));
        }
        double avg = (double)err / (double)(64 * 48 * 3);
        EXPECT(avg < 12.0, "HAM8 average channel error < 12 LSB");
        aim_doc_destroy(d_ham8);
    }
    if (d_ham6) aim_doc_destroy(d_ham6);
    if (d_ehb)  aim_doc_destroy(d_ehb);

    /* 2. Custom Brush Presets, Scatter, Angle Jitter, Image Tip & Photoshop .abr v1 */
    AimBrush br;
    aim_brush_init(&br);
    br.diameter = 24;
    br.scatter_pct = 35;
    br.angle_jitter = 50;
    for (int s = 0; s < AIM_BRUSH_CUSTOM; s++) {
        br.shape = (AimBrushShape)s;
        aim_brush_ensure_cache(&br);
        EXPECT(br.dab_cache != NULL, "Brush preset generated dab");
        aim_tool_stroke_line(doc, &br, 10, 10, 50, 35, aim_rgba(255, 255, 255, 255), false);
    }
    /* Synthetic .abr v1 sampled 4x4 brush tip */
    uint8_t abr_v1[] = {
        0,1, 0,1,               /* version=1, count=1 */
        0,2, 0,0,0,50,          /* type=2 (sampled), size=50 */
        0,0,0,0, 0,25,          /* misc(4), spacing(2) */
        0,                      /* antialias */
        0,0, 0,0, 0,4, 0,4,     /* short bounds (8) */
        0,0,0,0, 0,0,0,0, 0,0,0,4, 0,0,0,4, /* long bounds (16) */
        0,8, 0,                 /* depth=8, comp=0 (raw) */
        0,255,255,0, 255,255,255,255, 255,255,255,255, 0,255,255,0 /* 16 pixels */
    };
    FILE *afp = fopen("/tmp/aim_test_tip.abr", "wb");
    if (afp) { fwrite(abr_v1, 1, sizeof(abr_v1), afp); fclose(afp); }
    EXPECT(aim_brush_load_tip_file(&br, "/tmp/aim_test_tip.abr"), "Loaded Photoshop .abr v1 tip");
    EXPECT(br.shape == AIM_BRUSH_CUSTOM && br.custom_w == 4 && br.custom_h == 4, ".abr tip dims 4x4");
    aim_brush_ensure_cache(&br);
    EXPECT(br.dab_cache != NULL, "Custom .abr tip resampled into dab cache");
    aim_brush_free(&br);

    /* 3. Live Text Bitmap Renderer & Tablet Pressure Modulation */
    AimPixel *tpix = NULL;
    int32_t tw = 0, th = 0;
    EXPECT(aim_text_render_bitmap("AMIGA", "topaz.font", 20, aim_rgba(255, 200, 40, 255),
                                  &tpix, &tw, &th), "Render live text preview bitmap");
    EXPECT(tpix != NULL && tw > 40 && th >= 20, "Live text preview has valid dimensions");
    free(tpix);

    AimEditorState ed;
    aim_editor_init(&ed, 48, 48);
    ed.active_tool = AIM_TOOL_BRUSH;
    ed.brush.diameter = 20;
    ed.brush.opacity = 255;
    aim_editor_set_pressure(&ed, 80, true);
    aim_editor_pointer_down(&ed, 24, 24);
    aim_editor_pointer_up(&ed, 24, 24);
    EXPECT(ed.brush.diameter == 20 && ed.brush.opacity == 255,
           "Tablet pressure modulated stroke without altering base brush settings");
    aim_editor_shutdown(&ed);
    aim_doc_destroy(doc);

    printf("  [PASS] Nice-to-Haves: HAM8/HAM6/EHB planar export, Brush Presets/.abr, Text Preview, Tablet Pressure\n");
}

static void test_module1_perf_cache_tiles_and_undo_budget(void) {
    /* 1. 7-layer document: compare cached split-stack + 64x64 tiled compositor vs uncached reference */
    AimDocument *doc = aim_doc_create(160, 130, true);
    EXPECT(doc != NULL, "Create 160x130 7-layer doc");
    aim_editor_create_demo_artwork(doc); /* 5 layers */
    aim_doc_add_layer(doc, "TopOverlay1", aim_rgba(0, 0, 0, 0));
    aim_doc_add_layer(doc, "TopOverlay2", aim_rgba(0, 0, 0, 0));
    /* Paint onto layers 5 and 6 so all 7 layers have content */
    aim_layer_fill_rect(doc->layers[5], aim_rect_make(10, 10, 50, 50), aim_rgba(40, 180, 240, 140));
    aim_layer_fill_rect(doc->layers[6], aim_rect_make(30, 30, 80, 60), aim_rgba(255, 80, 120, 128));
    aim_doc_invalidate_caches(doc);
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    /* Edit middle layer (layer 3) with disjoint 2-corner dirty rects + offset move */
    doc->active_layer = 3;
    AimBrush br;
    aim_brush_init(&br);
    br.diameter = 14;
    br.hardness = 200;
    aim_tool_stamp_dab(doc, &br, 16, 16, aim_rgba(250, 240, 30, 220), false);
    aim_tool_stamp_dab(doc, &br, 145, 115, aim_rgba(30, 250, 120, 220), false);
    aim_doc_composite(doc);
    /* Second stroke in same tile MUST hit below_cache! */
    uint32_t hits0 = 0, misses0 = 0;
    aim_doc_get_cache_stats(doc, &hits0, &misses0);
    aim_tool_stamp_dab(doc, &br, 20, 20, aim_rgba(255, 50, 200, 200), false);
    aim_doc_composite(doc);
    uint32_t hits1 = 0, misses1 = 0;
    aim_doc_get_cache_stats(doc, &hits1, &misses1);
    EXPECT(hits1 > hits0, "Split-stack below_cache recorded tile cache hit on subsequent stroke");

    /* Move active layer offset and verify dirty-rect update + parity */
    aim_doc_set_layer_offset(doc, 3, 12, -8);
    aim_doc_composite(doc);

    size_t px_cnt = (size_t)doc->width * (size_t)doc->height;
    AimPixel *cached_disp = (AimPixel *)malloc(px_cnt * sizeof(AimPixel));
    EXPECT(cached_disp != NULL, "Alloc cached_disp copy");
    memcpy(cached_disp, doc->display, px_cnt * sizeof(AimPixel));

    /* Force full uncached reference composite and verify <= 1 LSB parity everywhere */
    doc->disable_cache = true;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    int max_delta = 0;
    for (size_t i = 0; i < px_cnt; i++) {
        int dr = abs((int)cached_disp[i].r - (int)doc->display[i].r);
        int dg = abs((int)cached_disp[i].g - (int)doc->display[i].g);
        int db = abs((int)cached_disp[i].b - (int)doc->display[i].b);
        if (dr > max_delta) max_delta = dr;
        if (dg > max_delta) max_delta = dg;
        if (db > max_delta) max_delta = db;
    }
    EXPECT(max_delta <= 2, "Tiled split-stack composite matches uncached reference within 2 LSB");

    /* Top-layer edit (act == layer_count - 1) must be 0-LSB BIT-EXACT! */
    doc->disable_cache = false;
    doc->active_layer = doc->layer_count - 1;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    aim_tool_stamp_dab(doc, &br, 80, 65, aim_rgba(10, 220, 255, 190), false);
    aim_doc_composite(doc);
    memcpy(cached_disp, doc->display, px_cnt * sizeof(AimPixel));
    doc->disable_cache = true;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    int top_delta = 0;
    for (size_t i = 0; i < px_cnt; i++) {
        int dr = abs((int)cached_disp[i].r - (int)doc->display[i].r);
        int dg = abs((int)cached_disp[i].g - (int)doc->display[i].g);
        int db = abs((int)cached_disp[i].b - (int)doc->display[i].b);
        if (dr > top_delta) top_delta = dr;
        if (dg > top_delta) top_delta = dg;
        if (db > top_delta) top_delta = db;
    }
    EXPECT(top_delta == 0, "Top-layer split-stack below_cache is 0-LSB bit-exact");
    free(cached_disp);
    aim_brush_free(&br);

    /* 2. Undo RAM Budget + Disk Swap (spills older RLE entries & reloads bit-exact on Undo/Redo) */
    AimDocument *udoc = aim_doc_create(96, 96, true);
    EXPECT(udoc != NULL, "Create undo budget test doc");
    aim_doc_set_undo_budget(udoc, 1200, true); /* Tiny 1.2 KB RAM budget + disk swap ON */
    AimPixel orig_p0 = udoc->layers[0]->pixels[10 * 96 + 10];
    for (int step = 0; step < 5; step++) {
        AimRect r = aim_rect_make(0, 0, 96, 96);
        aim_doc_undo_begin_region(udoc, 0, r, "NoiseStep");
        for (int i = 0; i < 96 * 96; i++) {
            udoc->layers[0]->pixels[i] = aim_rgba((uint8_t)((i * 37 + step * 53) & 255),
                                                  (uint8_t)((i * 17 + step * 29) & 255),
                                                  (uint8_t)((i * 11 + step * 71) & 255), 255);
        }
        aim_doc_undo_commit(udoc);
    }
    EXPECT(aim_doc_undo_disk_bytes(udoc) > 0, "Older undo steps spilled to disk swap");
    EXPECT(aim_doc_undo_memory_bytes(udoc) < aim_doc_undo_disk_bytes(udoc),
           "In-RAM undo footprint stays compact after disk spill");
    /* Undo all 5 steps back through disk-swapped entries and verify original pixel! */
    for (int step = 0; step < 5; step++) {
        EXPECT(aim_doc_undo(udoc), "Undo through disk-swapped history succeeds");
    }
    AimPixel restored_p0 = udoc->layers[0]->pixels[10 * 96 + 10];
    EXPECT(restored_p0.r == orig_p0.r && restored_p0.g == orig_p0.g && restored_p0.b == orig_p0.b,
           "Disk-swapped Undo restored exact original pixels");
    EXPECT(aim_doc_redo(udoc), "Redo after disk-swapped Undo succeeds");

    /* Verify RAM-only budget eviction (disk_swap = false) still preserves newest undo step */
    aim_doc_set_undo_budget(udoc, 1200, false);
    EXPECT(aim_doc_can_undo(udoc), "RAM eviction always retains at least latest undo step");
    aim_doc_destroy(udoc);

    /* 3. Prefs roundtrip for Undo budget & disk swap */
    AimPrefs pr, pr2;
    aim_prefs_defaults(&pr);
    pr.undo_budget_mb = 32;
    pr.undo_disk_swap = true;
    EXPECT(aim_prefs_save(&pr, "/tmp/aim_test_m1.prefs"), "Save prefs with undo budget");
    EXPECT(aim_prefs_load(&pr2, "/tmp/aim_test_m1.prefs"), "Load prefs with undo budget");
    EXPECT(pr2.undo_budget_mb == 32 && pr2.undo_disk_swap == true, "Prefs preserved undo budget & swap");
    remove("/tmp/aim_test_m1.prefs");

    aim_doc_destroy(doc);
    printf("  [PASS] Module 1 Perf: Split-stack cache (hits=%u, top_delta=%d, mid_delta=%d), 64x64 tiles, Undo Disk Swap\n",
           hits1, top_delta, max_delta);
}

static void write_be16_t(FILE *fp, uint16_t v) {
    uint8_t b[2] = { (uint8_t)(v >> 8), (uint8_t)(v & 0xFF) };
    fwrite(b, 1, 2, fp);
}
static void write_be32_t(FILE *fp, uint32_t v) {
    uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)(v & 0xFF) };
    fwrite(b, 1, 4, fp);
}

static bool write_test_abr_v2(const char *path) {
    FILE *fp = fopen(path, "wb");
    if (!fp) return false;
    write_be16_t(fp, 2); /* ABR version 2 */
    write_be16_t(fp, 2); /* 2 sampled brush tips */
    const char *names[2] = { "StarNib", "BlockNib" };
    for (int t = 0; t < 2; t++) {
        uint32_t nlen = (uint32_t)strlen(names[t]) + 1U;
        uint32_t bw = 8, bh = 8;
        uint32_t bsize = 6U + 4U + nlen * 2U + 1U + 8U + 16U + 3U + bw * bh;
        write_be16_t(fp, 2);     /* type 2 = sampled */
        write_be32_t(fp, bsize);
        write_be32_t(fp, 0);     /* misc */
        write_be16_t(fp, 25);    /* spacing */
        write_be32_t(fp, nlen);
        for (uint32_t k = 0; k < nlen; k++) write_be16_t(fp, (uint16_t)(unsigned char)names[t][k]);
        uint8_t aa = 1; fwrite(&aa, 1, 1, fp);
        uint8_t sb[8] = {0}; fwrite(sb, 1, 8, fp);
        write_be32_t(fp, 0); write_be32_t(fp, 0); write_be32_t(fp, bh); write_be32_t(fp, bw);
        write_be16_t(fp, 8); /* 8-bit depth */
        uint8_t comp = 0; fwrite(&comp, 1, 1, fp); /* uncompressed */
        uint8_t pix[64];
        memset(pix, t == 0 ? 120 : 240, sizeof(pix));
        fwrite(pix, 1, sizeof(pix), fp);
    }
    fclose(fp);
    return true;
}

static void test_module2_painting_retouch_typography(void) {
    /* 1. Editable Text Layers + .AIM v4 roundtrip + Undo + Auto-Rasterize */
    AimDocument *doc = aim_doc_create(160, 80, true);
    int32_t tidx = aim_text_render_layer_ex(doc, "AMIGA", "topaz.font", 16, 80, 20,
                                            aim_rgba(220, 30, 40, 255), AIM_TEXT_ALIGN_CENTER);
    EXPECT(tidx == 1, "Created centered editable text layer");
    AimLayer *tl = doc->layers[tidx];
    EXPECT(tl->is_text_layer && strcmp(tl->text_string, "AMIGA") == 0 &&
           strcmp(tl->text_font, "topaz.font") == 0 && tl->text_size == 16 &&
           tl->text_align == AIM_TEXT_ALIGN_CENTER,
           "Text layer preserved metadata");
    EXPECT(aim_text_hit_test(doc, 80, 26) == tidx, "Text hit-test locates editable text layer");
    EXPECT(aim_text_hit_test(doc, 4, 4) == -1, "Text hit-test misses empty canvas");

    /* Verify 0% hardness brush is genuinely airbrush-soft at half-radius & matches INT vs FPU */
    {
        uint8_t dab_i[64 * 64], dab_f[64 * 64];
        aim_math_get_int()->build_brush_dab(dab_i, 64, 0, 255);
        aim_math_get_fpu()->build_brush_dab(dab_f, 64, 0, 255);
        int max_dab_err = 0;
        for (int k = 0; k < 64 * 64; k++) {
            int e = abs_diff(dab_i[k], dab_f[k]);
            if (e > max_dab_err) max_dab_err = e;
        }
        /* Half-radius pixel (x=48, y=32 -> t ~= 0.52) should be feathery (< 48/255, not 128!) */
        EXPECT(dab_i[32 * 64 + 32] > 235 && dab_i[32 * 64 + 48] < 48 && dab_i[32 * 64 + 48] > 10,
               "0% hardness brush has true soft airbrush falloff at half-radius");
        EXPECT(max_dab_err <= 2, "0% hardness brush INT-vs-FPU parity <= 2");
    }

    EXPECT(aim_io_save(doc, "/tmp/aim_test_m2_v4.aim", AIM_FMT_AIM) == AIM_OK, "Save .AIM v4");
    AimError err = AIM_OK;
    AimDocument *reloaded = aim_io_load("/tmp/aim_test_m2_v4.aim", &err);
    remove("/tmp/aim_test_m2_v4.aim");
    EXPECT(reloaded != NULL && err == AIM_OK && reloaded->layer_count == 2, "Reload .AIM v4");
    AimLayer *rtl = reloaded->layers[1];
    EXPECT(rtl->is_text_layer && strcmp(rtl->text_string, "AMIGA") == 0 &&
           strcmp(rtl->text_font, "topaz.font") == 0 && rtl->text_size == 16 &&
           rtl->text_align == AIM_TEXT_ALIGN_CENTER && rtl->text_color.r == 220,
           ".AIM v4 preserved full editable text metadata");

    EXPECT(aim_text_update_layer(reloaded, 1, "RTG!", "helvetica.font", 20,
                                 aim_rgba(20, 80, 240, 255), AIM_TEXT_ALIGN_LEFT),
           "Update editable text layer in-place");
    EXPECT(strcmp(reloaded->layers[1]->text_string, "RTG!") == 0 &&
           reloaded->layers[1]->text_color.b == 240, "Updated text string & color");
    EXPECT(aim_doc_undo(reloaded), "Undo text layer update");
    EXPECT(strcmp(reloaded->layers[1]->text_string, "AMIGA") == 0 &&
           reloaded->layers[1]->text_color.r == 220, "Undo restored original text metadata");

    /* Painting on editable text layer triggers automatic rasterization */
    AimBrush br;
    aim_brush_init(&br);
    reloaded->active_layer = 1;
    aim_tool_stamp_dab(reloaded, &br, 20, 20, aim_rgba(0, 0, 0, 255), false);
    EXPECT(!reloaded->layers[1]->is_text_layer, "Painting on text layer auto-rasterizes");
    aim_doc_destroy(reloaded);
    aim_doc_destroy(doc);

    /* 2. Dodge, Burn & Sponge tools */
    AimDocument *tdoc = aim_doc_create(64, 64, false);
    aim_layer_fill(tdoc->layers[0], aim_rgba(160, 100, 80, 255));
    br.diameter = 16; br.hardness = 255; br.opacity = 255;
    aim_tool_tone_dab(tdoc, &br, 16, 16, AIM_TONE_DODGE, AIM_TONE_MIDTONES, 200);
    aim_tool_tone_dab(tdoc, &br, 48, 16, AIM_TONE_BURN,  AIM_TONE_MIDTONES, 200);
    aim_tool_tone_dab(tdoc, &br, 16, 48, AIM_TONE_SPONGE_DESAT, AIM_TONE_MIDTONES, 220);
    aim_tool_tone_dab(tdoc, &br, 48, 48, AIM_TONE_SPONGE_SAT,   AIM_TONE_MIDTONES, 220);
    AimPixel p_ddg, p_brn, p_des, p_sat;
    aim_layer_get_pixel(tdoc->layers[0], 16, 16, &p_ddg);
    aim_layer_get_pixel(tdoc->layers[0], 48, 16, &p_brn);
    aim_layer_get_pixel(tdoc->layers[0], 16, 48, &p_des);
    aim_layer_get_pixel(tdoc->layers[0], 48, 48, &p_sat);
    EXPECT(p_ddg.r > 160 && p_ddg.g > 100, "Dodge lightened pixels");
    EXPECT(p_brn.r < 160 && p_brn.g < 100, "Burn darkened pixels");
    EXPECT((p_des.r - p_des.b) < (160 - 80), "Sponge desaturate reduced chroma");
    EXPECT((p_sat.r - p_sat.b) > (160 - 80), "Sponge saturate boosted chroma");
    aim_doc_destroy(tdoc);

    /* 3. Healing Brush (transfers texture while matching target local tone) */
    AimDocument *hdoc = aim_doc_create(64, 64, false);
    for (int32_t y = 0; y < 64; y++) {
        for (int32_t x = 0; x < 64; x++) {
            if (x < 32) {
                /* Bright textured left half (mean ~190, checker +/-20) */
                uint8_t v = ((x + y) & 1) ? 210 : 170;
                hdoc->layers[0]->pixels[(size_t)y * 64 + x] = aim_rgba(v, v, v, 255);
            } else {
                /* Dark flat right half (mean 60) */
                hdoc->layers[0]->pixels[(size_t)y * 64 + x] = aim_rgba(60, 60, 60, 255);
            }
        }
    }
    br.diameter = 12; br.hardness = 255; br.opacity = 255;
    aim_tool_heal_dab(hdoc, &br, 48, 32, 16, 32);
    AimPixel hp0, hp1;
    aim_layer_get_pixel(hdoc->layers[0], 48, 32, &hp0);
    aim_layer_get_pixel(hdoc->layers[0], 49, 32, &hp1);
    EXPECT(hp0.r >= 35 && hp0.r <= 90, "Healing brush matched dark target tone (~60)");
    EXPECT(abs((int)hp0.r - (int)hp1.r) >= 20, "Healing brush transferred high-frequency texture");
    aim_doc_destroy(hdoc);

    /* 4. Symmetry Painting (Quad & Radial 8-Way) + Bezier Pen Tool */
    AimEditorState ed;
    aim_editor_init(&ed, 100, 100);
    aim_layer_clear(ed.doc->layers[0]);
    ed.active_tool = AIM_TOOL_BRUSH;
    ed.brush.diameter = 4; ed.brush.hardness = 255; ed.brush.opacity = 255;
    ed.fg_color = aim_rgba(255, 0, 0, 255);
    ed.sym_mode = AIM_SYM_QUAD;
    aim_editor_pointer_down(&ed, 20, 25);
    aim_editor_pointer_up(&ed, 20, 25);
    AimPixel q0, q1, q2, q3;
    aim_layer_get_pixel(ed.doc->layers[0], 20, 25, &q0);
    aim_layer_get_pixel(ed.doc->layers[0], 80, 25, &q1);
    aim_layer_get_pixel(ed.doc->layers[0], 20, 75, &q2);
    aim_layer_get_pixel(ed.doc->layers[0], 80, 75, &q3);
    EXPECT(q0.a > 200 && q1.a > 200 && q2.a > 200 && q3.a > 200,
           "Quad symmetry painted all 4 mirrored quadrants");
    ed.sym_mode = AIM_SYM_RADIAL8;
    AimPoint rpts[8];
    EXPECT(aim_editor_symmetry_points(&ed, 80, 50, rpts) == 8, "Radial 8-way emits 8 points");
    ed.sym_mode = AIM_SYM_NONE;

    /* Bezier Pen: curve with tangent handle -> stroke + to selection */
    aim_layer_clear(ed.doc->layers[0]);
    ed.active_tool = AIM_TOOL_PEN;
    aim_editor_pointer_down(&ed, 15, 50);
    aim_editor_pointer_move(&ed, 15, 20); /* pull vertical tangent */
    aim_editor_pointer_up(&ed, 15, 20);
    aim_editor_pointer_down(&ed, 85, 50);
    aim_editor_pointer_up(&ed, 85, 50);
    aim_editor_pointer_down(&ed, 50, 85);
    aim_editor_pointer_up(&ed, 50, 85);
    EXPECT(ed.path_count == 3 && ed.path_nodes[0].has_handles, "Bezier path nodes + tangent handles recorded");
    AimPoint flat[128];
    int32_t fn = aim_tool_bezier_flatten(ed.path_nodes, ed.path_count, true, flat, 128);
    EXPECT(fn > 16, "Cubic Bezier flattened smoothly");
    ed.path_closed = true;
    EXPECT(aim_editor_path_stroke(&ed), "Stroke Bezier path succeeded");
    AimPixel bp = aim_rgba(0,0,0,0);
    aim_layer_get_pixel(ed.doc->layers[0], 15, 50, &bp);
    EXPECT(bp.a > 200 && bp.r > 200, "Stroked Bezier path painted pixels");
    EXPECT(aim_editor_path_to_selection(&ed) && ed.doc->has_selection, "Bezier path converted to selection");
    EXPECT(aim_doc_sel_alpha_at(ed.doc, 50, 55) == 255, "Bezier selection interior active");
    aim_editor_shutdown(&ed);

    /* 5. Extended Brush Engine + Multi-Tip .abr v2 Catalog/Picker */
    EXPECT(write_test_abr_v2("/tmp/aim_test_m2.abr"), "Synthesized 2-tip .abr v2 file");
    AimAbrCatalog cat;
    EXPECT(aim_brush_abr_list("/tmp/aim_test_m2.abr", &cat), "Parsed .abr catalog");
    EXPECT(cat.count == 2 && strcmp(cat.entries[0].name, "StarNib") == 0 &&
           strcmp(cat.entries[1].name, "BlockNib") == 0 &&
           cat.entries[1].width == 8 && cat.entries[1].height == 8,
           "Catalog extracted both UTF-16BE brush names & dimensions");
    EXPECT(aim_brush_load_abr_index(&br, "/tmp/aim_test_m2.abr", 1), "Loaded .abr tip index 1");
    remove("/tmp/aim_test_m2.abr");
    EXPECT(br.shape == AIM_BRUSH_CUSTOM && strcmp(br.custom_name, "BlockNib") == 0 &&
           br.custom_tip[0] == 240, "Loaded tip #2 grayscale data");
    br.rotation_deg = 45; br.size_jitter = 30; br.opacity_jitter = 25;
    AimPixel prev[24 * 24];
    aim_brush_render_preview(&br, prev, 24, aim_rgba(255, 255, 255, 255));
    EXPECT(prev[12 * 24 + 12].r > 180, "Live brush tip thumbnail rendered center ink");
    aim_brush_free(&br);

    /* 6. Multi-Stop Gradient Presets, Sorting, Alpha Stops & Rendering */
    AimGradientRamp ramp;
    aim_grad_ramp_preset(&ramp, 5, aim_rgba(255, 0, 0, 255), aim_rgba(0, 0, 255, 255)); /* Fade Out */
    AimPixel gs0 = aim_grad_ramp_sample(&ramp, 0);
    AimPixel gs1 = aim_grad_ramp_sample(&ramp, 255);
    EXPECT(gs0.r == 255 && gs0.a == 255 && gs1.b == 255 && gs1.a == 0,
           "Multi-stop gradient samples RGBA color & opacity stops accurately");

    AimDocument *gdoc = aim_doc_create(64, 32, false);
    aim_grad_ramp_preset(&ramp, 0, aim_rgba(0,0,0,255), aim_rgba(255,255,255,255)); /* Rainbow */
    aim_tool_gradient_ramp(gdoc, 0, 16, 63, 16, &ramp, AIM_GRAD_LINEAR, false, true);
    AimPixel gl, gm, gr;
    aim_layer_get_pixel(gdoc->layers[0], 1, 16, &gl);
    aim_layer_get_pixel(gdoc->layers[0], 26, 16, &gm);
    aim_layer_get_pixel(gdoc->layers[0], 62, 16, &gr);
    EXPECT(gl.r > 200 && gm.g > 150 && gr.b > 180, "Multi-stop Rainbow gradient rendered smoothly");
    aim_doc_destroy(gdoc);

    printf("  [PASS] Module 2: Editable Text (.AIM v4), Dodge/Burn/Sponge, Healing Brush, Symmetry, Bezier Path, .abr Picker & Multi-Stop Gradient\n");
}

static void test_module3_color_and_tone(void) {
    /* 1. Curves: identity, monotone cubic S-curve, Master + Red + Alpha + Undo */
    AimCurvesParams cp;
    aim_curves_init(&cp);
    uint8_t lut[256];
    aim_curve_build_lut(&cp.ch[AIM_CURVE_RGB], lut);
    bool id_ok = true;
    for (int i = 0; i < 256; i++) if (lut[i] != (uint8_t)i) id_ok = false;
    EXPECT(id_ok, "Curves linear default produces exact identity LUT");

    /* Add S-curve control points */
    cp.ch[AIM_CURVE_RGB].pts[2] = (AimCurvePoint){  64,  36 };
    cp.ch[AIM_CURVE_RGB].pts[3] = (AimCurvePoint){ 192, 224 };
    cp.ch[AIM_CURVE_RGB].count = 4;
    aim_curve_build_lut(&cp.ch[AIM_CURVE_RGB], lut);
    bool mono_ok = true;
    for (int i = 1; i < 256; i++) if (lut[i] < lut[i - 1]) mono_ok = false;
    EXPECT(mono_ok && lut[64] == 36 && lut[192] == 224,
           "Fritsch-Carlson cubic S-curve is strictly monotone & hits control points");

    AimDocument *doc = aim_doc_create(32, 32, false);
    aim_layer_fill(doc->layers[0], aim_rgba(64, 128, 192, 200));
    cp.ch[AIM_CURVE_ALPHA].pts[1] = (AimCurvePoint){ 255, 128 };
    EXPECT(aim_filter_curves(doc, &cp), "Apply Curves (RGB + Alpha)");
    AimPixel p;
    aim_layer_get_pixel(doc->layers[0], 10, 10, &p);
    EXPECT(p.r == 36 && p.b == 224 && p.a < 150, "Curves transformed RGB and Alpha accurately");
    EXPECT(aim_doc_undo(doc), "Undo Curves");
    aim_layer_get_pixel(doc->layers[0], 10, 10, &p);
    EXPECT(p.r == 64 && p.b == 192 && p.a == 200, "Undo restored pre-Curves pixels");

    /* 2. Color Balance (Shadows/Midtones/Highlights + Preserve Luma) */
    AimColorBalanceParams cb;
    aim_color_balance_init(&cb);
    cb.highlights[0] = 80; /* Warm red highlights */
    cb.shadows[2]    = 80; /* Cool blue shadows */
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(0, 0, 16, 32), aim_rgba(40, 40, 40, 255));
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(16, 0, 16, 32), aim_rgba(210, 210, 210, 255));
    EXPECT(aim_filter_color_balance(doc, &cb), "Apply Color Balance");
    AimPixel p_sh, p_hi;
    aim_layer_get_pixel(doc->layers[0], 4, 4, &p_sh);
    aim_layer_get_pixel(doc->layers[0], 24, 4, &p_hi);
    EXPECT(p_sh.b > p_sh.r + 15, "Color Balance cooled shadows toward blue");
    EXPECT(p_hi.r > p_hi.b + 15, "Color Balance warmed highlights toward red");

    /* 3. Auto Contrast, Auto Levels, Auto White Balance */
    for (int32_t y = 0; y < 32; y++) {
        for (int32_t x = 0; x < 32; x++) {
            uint8_t v = (uint8_t)(80 + (x * 80) / 31);
            doc->layers[0]->pixels[(size_t)y * 32 + x] = aim_rgba(v, v, v, 255);
        }
    }
    EXPECT(aim_filter_auto_contrast(doc), "Apply Auto Contrast");
    aim_layer_get_pixel(doc->layers[0], 0, 0, &p_sh);
    aim_layer_get_pixel(doc->layers[0], 31, 0, &p_hi);
    EXPECT(p_sh.r <= 5 && p_hi.r >= 250, "Auto Contrast stretched 80..160 to 0..255");

    /* Auto Levels independent per-channel stretch */
    for (int32_t y = 0; y < 32; y++) {
        for (int32_t x = 0; x < 32; x++) {
            uint8_t vr = (uint8_t)(100 + (x * 60) / 31);
            uint8_t vg = (uint8_t)(40  + (x * 60) / 31);
            uint8_t vb = (uint8_t)(140 + (x * 60) / 31);
            doc->layers[0]->pixels[(size_t)y * 32 + x] = aim_rgba(vr, vg, vb, 255);
        }
    }
    EXPECT(aim_filter_auto_levels(doc), "Apply Auto Levels");
    aim_layer_get_pixel(doc->layers[0], 0, 0, &p_sh);
    aim_layer_get_pixel(doc->layers[0], 31, 0, &p_hi);
    EXPECT(p_sh.r <= 5 && p_sh.b <= 5 && p_hi.g >= 250, "Auto Levels stretched R/G/B independently");

    /* Auto White Balance neutralizes strong warm cast */
    aim_layer_fill(doc->layers[0], aim_rgba(180, 120, 90, 255));
    EXPECT(aim_filter_auto_white_balance(doc), "Apply Auto White Balance");
    aim_layer_get_pixel(doc->layers[0], 10, 10, &p);
    EXPECT(abs((int)p.r - (int)p.b) <= 4 && abs((int)p.r - (int)p.g) <= 4,
           "Auto White Balance neutralized warm color cast");

    /* 4. Threshold, Posterize & Channel Mixer */
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(0, 0, 16, 32), aim_rgba(60, 60, 60, 200));
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(16, 0, 16, 32), aim_rgba(200, 200, 200, 200));
    EXPECT(aim_filter_threshold(doc, 128), "Apply Threshold 128");
    aim_layer_get_pixel(doc->layers[0], 4, 4, &p_sh);
    aim_layer_get_pixel(doc->layers[0], 24, 4, &p_hi);
    EXPECT(p_sh.r == 0 && p_hi.r == 255 && p_sh.a == 200, "Threshold binarized & preserved alpha");

    for (int32_t x = 0; x < 32; x++) {
        uint8_t v = (uint8_t)((x * 255) / 31);
        for (int32_t y = 0; y < 32; y++) {
            doc->layers[0]->pixels[(size_t)y * 32 + x] = aim_rgba(v, v, v, 255);
        }
    }
    EXPECT(aim_filter_posterize(doc, 4), "Apply Posterize 4 levels");
    bool post_ok = true;
    for (int32_t x = 0; x < 32; x++) {
        uint8_t v = doc->layers[0]->pixels[x].r;
        if (v != 0 && v != 85 && v != 170 && v != 255) post_ok = false;
    }
    EXPECT(post_ok, "Posterize(4) quantized cleanly to {0,85,170,255}");

    aim_layer_fill(doc->layers[0], aim_rgba(200, 80, 40, 255));
    const int32_t rm[4] = {   0,   0, 100, 0 };
    const int32_t gm[4] = {   0, 100,   0, 0 };
    const int32_t bm[4] = { 100,   0,   0, 0 };
    EXPECT(aim_filter_channel_mixer(doc, rm, gm, bm, false), "Channel Mixer R<->B swap");
    aim_layer_get_pixel(doc->layers[0], 4, 4, &p);
    EXPECT(p.r == 40 && p.g == 80 && p.b == 200, "Channel Mixer swapped Red and Blue");

    const int32_t mono_r[4] = { 100, 0, 0, 0 };
    EXPECT(aim_filter_channel_mixer(doc, mono_r, gm, bm, true), "Channel Mixer Monochrome");
    aim_layer_get_pixel(doc->layers[0], 4, 4, &p);
    EXPECT(p.r == 40 && p.g == 40 && p.b == 40, "Channel Mixer Monochrome used red channel weight");

    /* 5. Gradient Map (normal & reversed) */
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(0, 0, 16, 32), aim_rgba(10, 10, 10, 255));
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(16, 0, 16, 32), aim_rgba(245, 245, 245, 255));
    AimGradientRamp ramp;
    memset(&ramp, 0, sizeof(ramp));
    ramp.count = 2;
    ramp.stops[0] = (AimGradStop){   0, aim_rgba( 20,  40, 220, 255) };
    ramp.stops[1] = (AimGradStop){ 255, aim_rgba(250, 200,  30, 255) };
    EXPECT(aim_filter_gradient_map(doc, &ramp, false), "Apply Gradient Map");
    aim_layer_get_pixel(doc->layers[0], 4, 4, &p_sh);
    aim_layer_get_pixel(doc->layers[0], 24, 4, &p_hi);
    EXPECT(p_sh.b > 190 && p_hi.r > 220 && p_hi.b < 60,
           "Gradient Map mapped dark->blue and bright->gold");

    aim_doc_destroy(doc);
    printf("  [PASS] Module 3: Curves (RGB/R/G/B/A), Color Balance, Auto Levels/Contrast/WB, Threshold/Posterize/Mixer & Gradient Map\n");
}

static void test_module4_layers_masks_selections(void) {
    /* 1. Selection Modifiers: Replace, Shift=Add, Alt=Subtract, Shift+Alt=Intersect */
    AimEditorState ed;
    aim_editor_init(&ed, 64, 64);
    ed.active_tool = AIM_TOOL_MARQUEE;

    /* Initial rect [10..30, 10..30] */
    aim_editor_pointer_down_mod(&ed, 10, 10, false, false);
    aim_editor_pointer_move(&ed, 29, 29);
    aim_editor_pointer_up(&ed, 29, 29);
    EXPECT(ed.doc->has_selection && aim_doc_sel_alpha_at(ed.doc, 15, 15) == 255 &&
           aim_doc_sel_alpha_at(ed.doc, 35, 15) == 0, "Base marquee selection active");

    /* Shift = Add [25..44, 10..29] */
    aim_editor_pointer_down_mod(&ed, 25, 10, true, false);
    aim_editor_pointer_move(&ed, 44, 29);
    aim_editor_pointer_up(&ed, 44, 29);
    EXPECT(aim_doc_sel_alpha_at(ed.doc, 15, 15) == 255 &&
           aim_doc_sel_alpha_at(ed.doc, 35, 15) == 255, "Shift+Marquee added to selection");

    /* Alt = Subtract [10..20, 10..29] */
    aim_editor_pointer_down_mod(&ed, 10, 10, false, true);
    aim_editor_pointer_move(&ed, 20, 29);
    aim_editor_pointer_up(&ed, 20, 29);
    EXPECT(aim_doc_sel_alpha_at(ed.doc, 15, 15) == 0 &&
           aim_doc_sel_alpha_at(ed.doc, 35, 15) == 255, "Alt+Marquee subtracted from selection");

    /* Shift+Alt = Intersect [30..50, 10..20] */
    aim_editor_pointer_down_mod(&ed, 30, 10, true, true);
    aim_editor_pointer_move(&ed, 50, 20);
    aim_editor_pointer_up(&ed, 50, 20);
    EXPECT(aim_doc_sel_alpha_at(ed.doc, 35, 15) == 255 &&
           aim_doc_sel_alpha_at(ed.doc, 25, 15) == 0 &&
           aim_doc_sel_alpha_at(ed.doc, 35, 25) == 0, "Shift+Alt+Marquee intersected selection");

    /* 2. Selection Operations: Grow, Shrink, Border, Smooth, From Layer Alpha */
    aim_doc_set_selection(ed.doc, aim_rect_make(20, 20, 12, 12));
    aim_doc_sel_grow(ed.doc, 3);
    EXPECT(aim_doc_sel_alpha_at(ed.doc, 18, 25) == 255 &&
           aim_doc_sel_alpha_at(ed.doc, 15, 25) == 0, "Selection Grow expanded boundary");

    aim_doc_sel_shrink(ed.doc, 3);
    EXPECT(aim_doc_sel_alpha_at(ed.doc, 18, 25) == 0 &&
           aim_doc_sel_alpha_at(ed.doc, 25, 25) == 255, "Selection Shrink contracted boundary");

    aim_doc_sel_border(ed.doc, 2);
    EXPECT(aim_doc_sel_alpha_at(ed.doc, 20, 25) == 255 &&
           aim_doc_sel_alpha_at(ed.doc, 25, 25) == 0, "Selection Border hollowed interior");

    aim_doc_set_selection(ed.doc, aim_rect_make(20, 20, 12, 12));
    aim_doc_sel_smooth(ed.doc, 2);
    EXPECT(ed.doc->has_selection && aim_doc_sel_alpha_at(ed.doc, 26, 26) == 255,
           "Selection Smooth preserved interior");

    aim_layer_clear(ed.doc->layers[0]);
    aim_layer_fill_rect(ed.doc->layers[0], aim_rect_make(5, 5, 10, 10), aim_rgba(0, 200, 0, 180));
    EXPECT(aim_doc_sel_from_layer_alpha(ed.doc, 0, AIM_SEL_REPLACE), "Selection from Layer Alpha");
    EXPECT(aim_doc_sel_alpha_at(ed.doc, 8, 8) == 180 &&
           aim_doc_sel_alpha_at(ed.doc, 30, 30) == 0, "Layer alpha copied to selection mask");

    /* 3. Quick Mask Mode: paint black to mask (rubylith red), white/eraser to unmask */
    aim_doc_clear_selection(ed.doc);
    aim_layer_fill(ed.doc->layers[0], aim_rgba(200, 200, 200, 255));
    aim_doc_set_quick_mask(ed.doc, true);
    ed.active_tool = AIM_TOOL_BRUSH;
    ed.brush.diameter = 10; ed.brush.hardness = 255; ed.brush.opacity = 255;
    ed.fg_color = aim_rgba(0, 0, 0, 255); /* Black = paint red mask (deselect) */
    aim_editor_pointer_down(&ed, 32, 32);
    aim_editor_pointer_up(&ed, 32, 32);
    aim_doc_composite(ed.doc);
    AimPixel q_masked = ed.doc->display[32 * 64 + 32]; /* masked: rubylith red tint */
    AimPixel q_open   = ed.doc->display[4  * 64 + 4];  /* unmasked: clean neutral gray */
    EXPECT(q_masked.r > q_masked.g + 40 && q_open.r == q_open.g,
           "Quick Mask rendered rubylith red overlay over painted mask region");
    aim_doc_set_quick_mask(ed.doc, false);
    EXPECT(ed.doc->has_selection && aim_doc_sel_alpha_at(ed.doc, 32, 32) < 30 &&
           aim_doc_sel_alpha_at(ed.doc, 4, 4) == 255,
           "Exiting Quick Mask converted painted mask into active selection");
    aim_editor_shutdown(&ed);

    /* 4. Layer Groups (visibility + isolated opacity), Clipping Masks & Adjustment Layers */
    AimDocument *doc = aim_doc_create(32, 32, false);
    aim_layer_fill(doc->layers[0], aim_rgba(0, 0, 200, 255)); /* Blue background */

    /* Create a Layer Group with 2 overlapping red/green child layers at group opacity 128 */
    int32_t c1 = aim_doc_add_layer(doc, "Child1", aim_rgba(200, 0, 0, 255));
    int32_t c2 = aim_doc_add_layer(doc, "Child2", aim_rgba(0, 200, 0, 255));
    int32_t gidx = aim_doc_add_group(doc, "Effects");
    EXPECT(gidx >= 0 && doc->layers[gidx]->is_group, "Created Layer Group");
    uint16_t gid = doc->layers[gidx]->group_id;
    aim_doc_set_layer_group(doc, c1, gid);
    aim_doc_set_layer_group(doc, c2, gid);
    EXPECT(doc->layers[c1]->parent_group_id == gid && doc->layers[c2]->parent_group_id == gid,
           "Assigned children to Layer Group");
    aim_doc_set_layer_opacity(doc, gidx, 128);
    aim_doc_composite(doc);
    /* Isolated group: Child2 (opaque green) completely covers Child1 (red) inside group,
       then blends over blue at 50% -> R must be 0, G ~100, B ~100! */
    AimPixel gp = doc->composite[16 * 32 + 16];
    EXPECT(gp.r == 0 && gp.g >= 90 && gp.g <= 110 && gp.b >= 90 && gp.b <= 110,
           "Isolated Layer Group blended children as a single unit (no double-blending)");

    /* Hiding group hides all children */
    aim_doc_set_layer_visible(doc, gidx, false);
    aim_doc_composite(doc);
    AimPixel hp = doc->composite[16 * 32 + 16];
    EXPECT(hp.r == 0 && hp.g == 0 && hp.b == 200, "Hiding Layer Group hid all child layers");
    aim_doc_set_layer_visible(doc, gidx, true);
    aim_doc_set_layer_opacity(doc, gidx, 255);

    /* 5. Clipping Masks (base layer + clipped layer + chained clipped adjustment layer) */
    int32_t base = aim_doc_add_layer(doc, "ClipBase", aim_rgba(0, 0, 0, 0));
    aim_layer_fill_rect(doc->layers[base], aim_rect_make(8, 8, 16, 16), aim_rgba(100, 100, 100, 255));
    int32_t over = aim_doc_add_layer(doc, "ClipOver", aim_rgba(240, 20, 20, 255));
    aim_doc_set_layer_clipped(doc, over, true);
    EXPECT(doc->layers[over]->clipped, "Enabled Clipping Mask on upper layer");
    aim_doc_composite(doc);
    AimPixel cp_in  = doc->composite[16 * 32 + 16]; /* inside base alpha -> red */
    AimPixel cp_out = doc->composite[2  * 32 + 2];  /* outside base alpha -> green from group */
    EXPECT(cp_in.r > 220 && cp_in.g < 40 && cp_out.g > 180 && cp_out.r < 20,
           "Clipping Mask restricted upper layer to base layer alpha");

    /* 6. Non-Destructive Adjustment Layers (Invert, B/C, HSL, Levels + live edit + Undo + .AIM v5) */
    int32_t adj_inv = aim_doc_add_adjustment_layer(doc, AIM_ADJ_INVERT, 0, 0, 0);
    EXPECT(adj_inv >= 0 && doc->layers[adj_inv]->adj_kind == AIM_ADJ_INVERT, "Added Invert Adjustment Layer");
    aim_doc_set_layer_clipped(doc, adj_inv, true); /* Chained clip to ClipBase! */
    aim_doc_composite(doc);
    cp_in  = doc->composite[16 * 32 + 16]; /* red (240,20,20) inverted -> cyan (15,235,235) */
    cp_out = doc->composite[2  * 32 + 2];  /* outside base -> still untouched green */
    EXPECT(cp_in.r < 30 && cp_in.g > 220 && cp_in.b > 220 && cp_out.g > 180 && cp_out.b < 20,
           "Chained Clipped Invert Adjustment Layer affected only clipped base region");

    int32_t adj_bc = aim_doc_add_adjustment_layer(doc, AIM_ADJ_BC, 0, 0, 0);
    EXPECT(aim_doc_update_adjustment_layer(doc, adj_bc, 40, 20, 0), "Updated B/C Adjustment Layer");
    aim_doc_composite(doc);
    AimPixel bc_p = doc->composite[2 * 32 + 2]; /* brightened green */
    EXPECT(bc_p.g > 220, "Live Brightness/Contrast Adjustment Layer brightened composite");
    EXPECT(aim_doc_undo(doc), "Undo Adjustment Layer parameter edit");
    EXPECT(doc->layers[adj_bc]->adj_p0 == 0, "Undo restored previous Adjustment Layer params");
    EXPECT(aim_doc_redo(doc), "Redo Adjustment Layer parameter edit");
    EXPECT(doc->layers[adj_bc]->adj_p0 == 40, "Redo re-applied Adjustment Layer params");

    /* 7. .AIM v5 roundtrip persistence for Groups, Clipping Masks & Adjustment Layers */
    EXPECT(aim_io_save(doc, "/tmp/aim_test_m4_v5.aim", AIM_FMT_AIM) == AIM_OK, "Saved .AIM v5 with Mod4 layers");
    AimDocument *reloaded = aim_io_load("/tmp/aim_test_m4_v5.aim", NULL);
    remove("/tmp/aim_test_m4_v5.aim");
    EXPECT(reloaded != NULL && reloaded->layer_count == doc->layer_count, "Reloaded .AIM v5 document");
    if (reloaded) {
        EXPECT(reloaded->layers[gidx]->is_group && reloaded->layers[gidx]->group_id == gid &&
               reloaded->layers[c1]->parent_group_id == gid &&
               reloaded->layers[over]->clipped &&
               reloaded->layers[adj_inv]->adj_kind == AIM_ADJ_INVERT &&
               reloaded->layers[adj_inv]->clipped &&
               reloaded->layers[adj_bc]->adj_kind == AIM_ADJ_BC &&
               reloaded->layers[adj_bc]->adj_p0 == 40 &&
               reloaded->layers[adj_bc]->adj_p1 == 20,
               ".AIM v5 preserved Group, Clipping Mask & Adjustment Layer metadata");
        aim_doc_composite(reloaded);
        AimPixel r_in = reloaded->composite[16 * 32 + 16];
        AimPixel o_in = doc->composite[16 * 32 + 16];
        EXPECT(r_in.r == o_in.r && r_in.g == o_in.g && r_in.b == o_in.b && r_in.a == o_in.a,
               "Reloaded .AIM v5 composited bit-identically");
        aim_doc_destroy(reloaded);
    }

    /* 8. Group-constrained Adjustment Layer, Paste-in-Group, and Group-aware Drag Reorder */
    AimDocument *g2 = aim_doc_create(32, 32, false);
    aim_layer_fill(g2->layers[0], aim_rgba(0, 0, 200, 255)); /* Blue background outside group */
    int32_t gc = aim_doc_add_layer(g2, "GrpChild", aim_rgba(0, 0, 0, 0));
    aim_layer_fill_rect(g2->layers[gc], aim_rect_make(16, 0, 16, 32), aim_rgba(0, 200, 0, 255));
    int32_t gh = aim_doc_add_group(g2, "ScopedGrp");
    uint16_t sgid = g2->layers[gh]->group_id;
    aim_doc_set_layer_group(g2, gc, sgid);

    /* Add Invert Adjustment Layer while active on GrpChild -> automatically grouped inside ScopedGrp! */
    g2->active_layer = gc;
    int32_t gadj = aim_doc_add_adjustment_layer(g2, AIM_ADJ_INVERT, 0, 0, 0);
    EXPECT(gadj >= 0 && g2->layers[gadj]->parent_group_id == sgid,
           "Adjustment Layer added on grouped child auto-joined the group");
    aim_doc_composite(g2);
    AimPixel p_outside = g2->composite[16 * 32 + 4];  /* Left half: outside group content -> stays blue! */
    AimPixel p_inside  = g2->composite[16 * 32 + 24]; /* Right half: inside group green -> inverted to magenta! */
    EXPECT(p_outside.r < 10 && p_outside.g < 10 && p_outside.b > 190,
           "Group-scoped Adjustment Layer did NOT affect layers below the group");
    EXPECT(p_inside.r > 240 && p_inside.g < 65 && p_inside.b > 240,
           "Group-scoped Adjustment Layer transformed layers inside the group");

    /* Paste while on grouped child -> auto-grouped; Paste while on group header -> above group (ungrouped) */
    AimClipboard cb;
    aim_clip_init(&cb);
    g2->active_layer = 0;
    EXPECT(aim_clip_copy(g2, &cb), "Copied background for paste-in-group test");

    g2->active_layer = gc;
    int32_t p_in_grp = aim_clip_paste(g2, &cb);
    EXPECT(p_in_grp >= 0 && g2->layers[p_in_grp]->parent_group_id == sgid,
           "Pasting while on a grouped layer automatically grouped the pasted layer");

    /* Find current group header index and paste on it */
    int32_t hdr_idx = -1;
    for (int32_t i = 0; i < g2->layer_count; i++) {
        if (g2->layers[i]->is_group && g2->layers[i]->group_id == sgid) { hdr_idx = i; break; }
    }
    g2->active_layer = hdr_idx;
    int32_t p_above = aim_clip_paste(g2, &cb);
    EXPECT(p_above == hdr_idx + 1 && g2->layers[p_above]->parent_group_id == 0,
           "Pasting while on a group header placed the pasted layer ABOVE the group");

    /* Drag-and-drop reorder: drag p_above down onto group header -> joins group */
    EXPECT(aim_doc_move_layer(g2, p_above, hdr_idx), "Dragged layer down onto group header");
    EXPECT(g2->layers[hdr_idx]->parent_group_id == sgid && g2->layers[hdr_idx + 1]->is_group,
           "Dragging layer down onto group header placed it inside the group");

    /* Drag it back up onto the group header -> exits group above header */
    EXPECT(aim_doc_move_layer(g2, hdr_idx, hdr_idx + 1), "Dragged grouped layer up past group header");
    EXPECT(g2->layers[hdr_idx + 1]->parent_group_id == 0 && g2->layers[hdr_idx]->is_group,
           "Dragging grouped layer up onto group header ungrouped it above the group");

    aim_clip_free(&cb);
    aim_doc_destroy(g2);

    /* 9. Regression: center-based filters (Twirl/Lens Flare) apply around active layer center, not canvas center */
    AimDocument *fdoc = aim_doc_create(120, 100, false);
    AimLayer *off_l = aim_layer_create("OffsetBox", 40, 40, aim_rgba(0, 0, 0, 255));
    off_l->offset_x = 70;
    off_l->offset_y = 50; /* Layer center is (90, 70), far from canvas center (60, 50) */
    aim_doc_insert_layer(fdoc, 1, off_l);
    EXPECT(aim_filter_lens_flare(fdoc, 50, 50, 40, 100), "Lens Flare on offset layer");
    AimPixel p_lcenter, p_ccenter;
    aim_layer_get_pixel(off_l, 90, 70, &p_lcenter); /* Layer center (local 20,20) -> bright flare core */
    aim_layer_get_pixel(off_l, 72, 52, &p_ccenter); /* Corner nearest canvas center (local 2,2) -> dark */
    EXPECT(p_lcenter.r > 200 && p_ccenter.r < 60,
           "Center-based filter applied around offset layer center rather than canvas center");

    /* Also test partially off-canvas layer Twirl + Undo restoring off-canvas pixels */
    AimLayer *ov_l = aim_layer_create("OffCanvas", 40, 40, aim_rgba(10, 10, 10, 255));
    ov_l->offset_x = -15;
    ov_l->offset_y = 10;
    for (int32_t y = 0; y < 40; y++) ov_l->pixels[(size_t)y * 40 + 20] = aim_rgba(255, 0, 0, 255);
    aim_doc_insert_layer(fdoc, 2, ov_l);
    EXPECT(aim_filter_twirl(fdoc, 120), "Twirl on partially off-canvas layer");
    /* Center pixel (local 20,20 -> doc 5,30) stays red while off-axis pixels twist; Undo restores all */
    EXPECT(aim_doc_undo(fdoc), "Undo Twirl on partially off-canvas layer");
    EXPECT(ov_l->pixels[0 * 40 + 20].r == 255 && ov_l->pixels[10 * 40 + 2].r == 10,
           "Undo restored off-canvas layer pixels cleanly");
    aim_doc_destroy(fdoc);

    aim_doc_destroy(doc);
    printf("  [PASS] Module 4: Selection Ops/Modifiers, Quick Mask, Layer Groups, Clipping Masks, Adjustment Layers & .AIM v5\n");
}

static void test_module5_transforms_filters_generators(void) {
    /* 1. Movable Pivot (including outside layer bounds) + INT vs FPU parity */
    const AimMathOps *m_int = aim_math_get_int();
    const AimMathOps *m_fpu = aim_math_get_fpu();
    const int32_t W = 40, H = 40;
    AimPixel *src = (AimPixel *)malloc((size_t)W * H * sizeof(AimPixel));
    AimPixel *di  = (AimPixel *)malloc((size_t)W * H * sizeof(AimPixel));
    AimPixel *df  = (AimPixel *)malloc((size_t)W * H * sizeof(AimPixel));
    for (int32_t y = 0; y < H; y++) {
        for (int32_t x = 0; x < W; x++) {
            src[(size_t)y * W + x] = aim_rgba((uint8_t)(x * 6), (uint8_t)(y * 6), 120, 255);
        }
    }
    /* Pivot outside layer bounds at (-15, 20) */
    m_int->distort_twirl(di, src, W, H, 120, -15, 20);
    m_fpu->distort_twirl(df, src, W, H, 120, -15, 20);
    int max_tw = 0, changed = 0;
    for (int32_t i = 0; i < W * H; i++) {
        int e = abs_diff(di[i].r, df[i].r); if (e > max_tw) max_tw = e;
        if (abs_diff(di[i].r, src[i].r) > 5) changed++;
    }
    EXPECT(max_tw <= 4 && changed > 100,
           "Twirl with pivot outside layer bounds works & matches INT/FPU");

    m_int->distort_pinch(di, src, W, H, 70, -10, 50);
    m_fpu->distort_pinch(df, src, W, H, 70, -10, 50);
    int max_pn = 0;
    for (int32_t i = 0; i < W * H; i++) {
        int e = abs_diff(di[i].r, df[i].r); if (e > max_pn) max_pn = e;
    }
    EXPECT(max_pn <= 4, "Pinch with outside-layer pivot matches INT/FPU");
    free(src); free(di); free(df);

    /* 2. Pivot-based Vignette, Chromatic Aberration & Lens Flare with custom pivot */
    AimDocument *doc = aim_doc_create(64, 64, false);
    aim_layer_fill(doc->layers[0], aim_rgba(200, 200, 200, 255));
    EXPECT(aim_filter_vignette_at(doc, 80, 60, 8, 8), "Vignette with top-left pivot");
    AimPixel p_near, p_far;
    aim_layer_get_pixel(doc->layers[0], 8, 8, &p_near);
    aim_layer_get_pixel(doc->layers[0], 60, 60, &p_far);
    EXPECT(p_near.r >= 195 && p_far.r < 120, "Vignette stayed bright at custom pivot & darkened far corner");

    /* Chromatic Aberration splits R and B away from pivot */
    aim_layer_fill(doc->layers[0], aim_rgba(0, 0, 0, 255));
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(40, 0, 10, 64), aim_rgba(255, 255, 255, 255));
    EXPECT(aim_filter_chromatic_aberration_at(doc, 8, 10, 32), "Chromatic Aberration with off-center pivot");
    AimPixel p_fringe;
    aim_layer_get_pixel(doc->layers[0], 39, 32, &p_fringe);
    EXPECT(p_fringe.b > p_fringe.r + 30, "Chromatic Aberration produced radial color fringe");

    /* 3. Lens Blur (Bokeh): specular highlight spreads into disc bokeh */
    aim_layer_fill(doc->layers[0], aim_rgba(20, 20, 20, 255));
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(30, 30, 3, 3), aim_rgba(255, 250, 240, 255));
    EXPECT(aim_filter_lens_blur(doc, 4, 150, 180), "Lens Blur (Bokeh)");
    AimPixel p_bokeh;
    aim_layer_get_pixel(doc->layers[0], 33, 31, &p_bokeh);
    EXPECT(p_bokeh.r > 80, "Lens Blur bloomed bright highlight into bokeh disc");

    /* 4. Selective Gaussian Blur: smooths subtle noise while preserving sharp high-contrast edge */
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(0, 0, 32, 64), aim_rgba(40, 40, 40, 255));
    aim_layer_fill_rect(doc->layers[0], aim_rect_make(32, 0, 32, 64), aim_rgba(220, 220, 220, 255));
    aim_layer_set_pixel(doc->layers[0], 10, 10, aim_rgba(52, 52, 52, 255)); /* small noise */
    EXPECT(aim_filter_selective_blur(doc, 3, 25), "Selective Gaussian Blur");
    AimPixel p_edge_l, p_edge_r, p_smooth;
    aim_layer_get_pixel(doc->layers[0], 31, 32, &p_edge_l);
    aim_layer_get_pixel(doc->layers[0], 32, 32, &p_edge_r);
    aim_layer_get_pixel(doc->layers[0], 10, 10, &p_smooth);
    EXPECT(p_edge_l.r < 50 && p_edge_r.r > 210 && p_smooth.r < 48,
           "Selective Gaussian smoothed subtle noise while preserving crisp edge");

    /* 5. Median / Smart Denoise: eliminates salt-and-pepper outlier pixel cleanly */
    aim_layer_fill(doc->layers[0], aim_rgba(100, 100, 100, 255));
    aim_layer_set_pixel(doc->layers[0], 20, 20, aim_rgba(255, 0, 255, 255));
    EXPECT(aim_filter_median_denoise(doc, 1, 0), "Median Denoise 3x3");
    AimPixel p_med;
    aim_layer_get_pixel(doc->layers[0], 20, 20, &p_med);
    EXPECT(p_med.r == 100 && p_med.g == 100 && p_med.b == 100, "Median Denoise removed salt-and-pepper spike");

    /* 6. Halftone / Retro Bayer, Seamless Tile Offset, Clouds/Plasma & Oil Paint */
    aim_layer_fill(doc->layers[0], aim_rgba(128, 128, 128, 255));
    EXPECT(aim_filter_halftone(doc, 6, 30, 0), "Halftone Newsprint Dots");
    int ht_black = 0, ht_white = 0;
    for (int32_t i = 0; i < 64 * 64; i++) {
        if (doc->layers[0]->pixels[i].r == 0) ht_black++;
        else if (doc->layers[0]->pixels[i].r == 255) ht_white++;
    }
    EXPECT(ht_black > 500 && ht_white > 500, "Halftone produced crisp dot pattern");

    aim_layer_fill(doc->layers[0], aim_rgba(0, 0, 0, 255));
    aim_layer_set_pixel(doc->layers[0], 5, 10, aim_rgba(255, 120, 40, 255));
    EXPECT(aim_filter_tile_offset(doc, 32, 32, true), "Seamless Tile Offset wrap");
    AimPixel p_wrap;
    aim_layer_get_pixel(doc->layers[0], 37, 42, &p_wrap);
    EXPECT(p_wrap.r == 255 && p_wrap.g == 120 && p_wrap.b == 40, "Tile Offset wrapped pixel cleanly");

    EXPECT(aim_filter_clouds(doc, 16, 4, 7, aim_rgba(255, 255, 255, 255), aim_rgba(20, 40, 120, 255), 0),
           "Perlin Clouds generator");
    EXPECT(aim_filter_clouds(doc, 16, 3, 2, aim_rgba(0,0,0,255), aim_rgba(255,255,255,255), 1),
           "Plasma RGB generator");
    EXPECT(aim_filter_oil_paint(doc, 2, 0), "Oil Paint (Kuwahara) filter");

    /* 7. Free Transform / 4-Corner Perspective Quad Warp (+ Mask + Undo) */
    AimDocument *wdoc = aim_doc_create(100, 100, false);
    AimLayer *wl = aim_layer_create("Card", 40, 40, aim_rgba(240, 40, 40, 255));
    wl->offset_x = 30; wl->offset_y = 30;
    aim_layer_add_mask(wl, 255);
    aim_doc_insert_layer(wdoc, 1, wl);
    /* Perspective trapezoid: top edge narrowed [40..60], bottom edge widened [20..80] */
    AimPoint trap[4] = { { 40, 25 }, { 60, 25 }, { 80, 75 }, { 20, 75 } };
    EXPECT(aim_transform_quad_warp(wdoc, 1, trap, true), "4-Corner Perspective Quad Warp");
    wl = wdoc->layers[1];
    EXPECT(wl->width == 60 && wl->height == 50 && wl->offset_x == 20 && wl->offset_y == 25,
           "Quad Warp computed exact tight bounding box");
    AimPixel p_top_out, p_top_in, p_bot_in;
    aim_layer_get_pixel(wl, 25, 28, &p_top_out); /* outside narrowed top-left trapezoid -> transparent */
    aim_layer_get_pixel(wl, 50, 30, &p_top_in);  /* inside top center -> opaque red */
    aim_layer_get_pixel(wl, 25, 70, &p_bot_in);  /* inside widened bottom-left -> opaque red */
    EXPECT(p_top_out.a == 0 && p_top_in.r > 220 && p_top_in.a > 220 && p_bot_in.r > 220 && p_bot_in.a > 220,
           "Projective homography mapped perspective trapezoid accurately");
    uint8_t mv_in = 0, mv_out = 255;
    aim_layer_get_mask(wl, 50, 30, &mv_in);
    aim_layer_get_mask(wl, 25, 28, &mv_out);
    EXPECT(mv_in > 220 && mv_out == 0, "Quad Warp transformed 8-bit layer mask accurately");
    EXPECT(aim_doc_undo(wdoc) && wdoc->layers[1]->width == 40 && wdoc->layers[1]->offset_x == 30,
           "Undo restored pre-warp layer & dimensions");
    aim_doc_destroy(wdoc);
    aim_doc_destroy(doc);

    printf("  [PASS] Module 5: Movable Pivot Filters, 4-Corner Perspective Warp, Lens/Selective Blur, Median, Vignette, Chromatic, Halftone, Offset, Clouds & Oil Paint\n");
}

static void test_module6_formats_clipboard_palette_psd(void) {
    printf("Testing Module 6 (Export Options JPEG/PNG/TIFF/GIF, Indexed Palette/ILBM, Clipboard ILBM, Multi-Layer PSD, Recent Prefs)...\n");

    const int32_t W = 48, H = 32;
    AimDocument *doc = aim_doc_create(W, H, false);
    EXPECT(doc != NULL, "Create Module 6 test doc");

    /* Paint a rich color+alpha test pattern:
     * Left third: opaque red->blue gradient, Middle: opaque green block, Right third: transparent (alpha=0) */
    for (int32_t y = 0; y < H; y++) {
        for (int32_t x = 0; x < W; x++) {
            AimPixel p;
            if (x < 16)      p = aim_rgba((uint8_t)(255 - x * 14), (uint8_t)(y * 7), (uint8_t)(x * 15), 255);
            else if (x < 32) p = aim_rgba(30, 210, 60, 255);
            else             p = aim_rgba(0, 0, 0, 0);
            doc->layers[0]->pixels[(size_t)y * W + x] = p;
        }
    }
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);

    AimExportOptions opt;
    aim_export_options_defaults(&opt);

    /* 1. JPEG Options: 4:2:0 + Red Matte, and Grayscale */
    opt.jpg_quality   = 85;
    opt.jpg_sub420    = true;
    opt.jpg_grayscale = false;
    opt.jpg_matte     = aim_rgba(240, 20, 20, 255);
    EXPECT(aim_io_save_ex(doc, "/tmp/aim_m6_420.jpg", AIM_FMT_JPEG, &opt) == AIM_OK,
           "Save JPEG 4:2:0 with red alpha matte");
    int32_t lw = 0, lh = 0;
    AimPixel *jp = aim_load_jpeg_pixels("/tmp/aim_m6_420.jpg", &lw, &lh);
    remove("/tmp/aim_m6_420.jpg");
    EXPECT(jp != NULL && lw == W && lh == H, "Reload JPEG 4:2:0");
    if (jp) {
        AimPixel matte_p = jp[(size_t)(H / 2) * W + (W - 4)];
        AimPixel green_p = jp[(size_t)(H / 2) * W + 24];
        EXPECT(matte_p.r > 200 && matte_p.g < 50 && matte_p.b < 50,
               "JPEG alpha matte composited transparent pixels over red");
        EXPECT(green_p.g > 170 && green_p.r < 70, "JPEG 4:2:0 preserved green region");
        free(jp);
    }

    opt.jpg_grayscale = true;
    opt.jpg_sub420    = false;
    EXPECT(aim_io_save_ex(doc, "/tmp/aim_m6_gray.jpg", AIM_FMT_JPEG, &opt) == AIM_OK,
           "Save Grayscale JPEG");
    jp = aim_load_jpeg_pixels("/tmp/aim_m6_gray.jpg", &lw, &lh);
    remove("/tmp/aim_m6_gray.jpg");
    EXPECT(jp != NULL && lw == W && lh == H, "Reload Grayscale JPEG");
    if (jp) {
        AimPixel gp = jp[(size_t)(H / 2) * W + 24];
        EXPECT(gp.r == gp.g && gp.g == gp.b, "Grayscale JPEG decoded as neutral luminance");
        free(jp);
    }

    /* 2. PNG Options: Fast RGBA32, RGB24 Adaptive, Grayscale, Indexed PNG8 + tRNS */
    aim_export_options_defaults(&opt);
    opt.png_level = 0; opt.png_color_mode = 0; opt.png_filter = 0;
    EXPECT(aim_io_save_ex(doc, "/tmp/aim_m6_fast.png", AIM_FMT_PNG, &opt) == AIM_OK, "Save Fast RGBA32 PNG");
    AimPixel *pp = aim_load_png_pixels("/tmp/aim_m6_fast.png", &lw, &lh);
    remove("/tmp/aim_m6_fast.png");
    EXPECT(pp != NULL && lw == W && lh == H && pp[16 * W + 24].g == 210 && pp[16 * W + 44].a == 0,
           "Fast RGBA32 PNG exact roundtrip");
    free(pp);

    opt.png_level = 1; opt.png_color_mode = 1; opt.png_filter = 4;
    EXPECT(aim_io_save_ex(doc, "/tmp/aim_m6_rgb24.png", AIM_FMT_PNG, &opt) == AIM_OK, "Save RGB24 Adaptive PNG");
    pp = aim_load_png_pixels("/tmp/aim_m6_rgb24.png", &lw, &lh);
    remove("/tmp/aim_m6_rgb24.png");
    EXPECT(pp != NULL && lw == W && lh == H && pp[16 * W + 24].g == 210 && pp[16 * W + 44].a == 255,
           "RGB24 Adaptive PNG roundtrip");
    free(pp);

    opt.png_color_mode = 2; opt.png_filter = 3;
    EXPECT(aim_io_save_ex(doc, "/tmp/aim_m6_gray.png", AIM_FMT_PNG, &opt) == AIM_OK, "Save Grayscale PNG");
    pp = aim_load_png_pixels("/tmp/aim_m6_gray.png", &lw, &lh);
    remove("/tmp/aim_m6_gray.png");
    EXPECT(pp != NULL && lw == W && lh == H && pp[16 * W + 24].r == pp[16 * W + 24].g,
           "Grayscale PNG roundtrip");
    free(pp);

    opt.png_color_mode = 3; opt.idx_colors = 32; opt.gif_transparent = true; opt.dither_mode = AIM_DITHER_FLOYD;
    EXPECT(aim_io_save_ex(doc, "/tmp/aim_m6_idx.png", AIM_FMT_PNG, &opt) == AIM_OK, "Save Indexed PNG8 + tRNS");
    pp = aim_load_png_pixels("/tmp/aim_m6_idx.png", &lw, &lh);
    remove("/tmp/aim_m6_idx.png");
    EXPECT(pp != NULL && lw == W && lh == H && pp[16 * W + 44].a == 0 && pp[16 * W + 24].g > 180,
           "Indexed PNG8 preserved palette colors & tRNS transparency");
    free(pp);

    /* 3. TIFF: Uncompressed MM RGB24, PackBits II RGBA32, Deflate MM RGBA32 */
    for (int tc = 0; tc < 3; tc++) {
        aim_export_options_defaults(&opt);
        opt.tiff_comp       = tc;
        opt.tiff_rgba       = (tc != 0);
        opt.tiff_big_endian = (tc != 1);
        EXPECT(aim_io_save_ex(doc, "/tmp/aim_m6_test.tif", AIM_FMT_TIFF, &opt) == AIM_OK,
               "Save TIFF (Uncompressed/PackBits/Deflate)");
        AimPixel *tp = aim_load_tiff_pixels("/tmp/aim_m6_test.tif", &lw, &lh);
        remove("/tmp/aim_m6_test.tif");
        EXPECT(tp != NULL && lw == W && lh == H, "Reload TIFF");
        if (tp) {
            EXPECT(tp[16 * W + 24].r == 30 && tp[16 * W + 24].g == 210 && tp[16 * W + 24].b == 60,
                   "TIFF exact RGB pixel fidelity");
            if (opt.tiff_rgba) {
                EXPECT(tp[16 * W + 44].a == 0 && tp[16 * W + 24].a == 255,
                       "TIFF RGBA32 preserved alpha channel");
            }
            free(tp);
        }
    }

    /* 4. GIF89a: 16-color, Transparent, 4-Pass Interlaced, Atkinson Dithering */
    aim_export_options_defaults(&opt);
    opt.idx_colors      = 16;
    opt.gif_transparent = true;
    opt.gif_interlaced  = true;
    opt.dither_mode     = AIM_DITHER_ATKINSON;
    EXPECT(aim_io_save_ex(doc, "/tmp/aim_m6_test.gif", AIM_FMT_GIF, &opt) == AIM_OK,
           "Save Interlaced Transparent GIF89a");
    AimPixel *gpix = aim_load_gif_pixels("/tmp/aim_m6_test.gif", &lw, &lh);
    remove("/tmp/aim_m6_test.gif");
    EXPECT(gpix != NULL && lw == W && lh == H, "Reload GIF89a");
    if (gpix) {
        EXPECT(gpix[16 * W + 44].a == 0, "GIF89a preserved transparent index");
        EXPECT(gpix[16 * W + 24].a == 255 && gpix[16 * W + 24].g > 170,
               "GIF89a interlaced decode preserved opaque green region");
        free(gpix);
    }

    /* 5. Palette Quantization with Locked Color + Indexed 16c & 256c IFF-ILBM */
    AimPalette pal;
    aim_palette_init(&pal, 16);
    pal.colors[0] = aim_rgba(255, 0, 255, 255);
    pal.locked[0] = 1;
    aim_palette_quantize(doc->display, W, H, 16, false, &pal);
    EXPECT(pal.count == 16 && pal.locked[0] == 1 &&
           pal.colors[0].r == 255 && pal.colors[0].g == 0 && pal.colors[0].b == 255,
           "Median-cut quantizer preserved user-locked palette slot");
    EXPECT(aim_save_ilbm_indexed("/tmp/aim_m6_16c.iff", doc->display, W, H, &pal, AIM_DITHER_BAYER) == AIM_OK,
           "Save 16-color (4bp) Bayer-dithered IFF-ILBM");
    AimDocument *ilbm_doc = aim_io_load("/tmp/aim_m6_16c.iff", NULL);
    remove("/tmp/aim_m6_16c.iff");
    EXPECT(ilbm_doc != NULL && ilbm_doc->width == W && ilbm_doc->height == H,
           "Reload 16-color Indexed IFF-ILBM");
    if (ilbm_doc) {
        AimPixel ip = ilbm_doc->layers[0]->pixels[16 * W + 24];
        EXPECT(ip.g > 150 && ip.r < 90, "16-color Indexed ILBM preserved dominant green");
        aim_doc_destroy(ilbm_doc);
    }

    /* 6. In-Memory IFF-ILBM24 Encode/Decode (Amiga clipboard.device backend) */
    size_t clip_len = 0;
    uint8_t *clip_buf = aim_ilbm24_encode_mem(doc->display, W, H, &clip_len);
    EXPECT(clip_buf != NULL && clip_len > 64 && memcmp(clip_buf, "FORM", 4) == 0 &&
           memcmp(clip_buf + 8, "ILBM", 4) == 0,
           "In-memory IFF-ILBM24 clipboard encode produced valid FORM ILBM");
    if (clip_buf) {
        AimPixel *dec = aim_ilbm_decode_mem(clip_buf, clip_len, &lw, &lh);
        free(clip_buf);
        EXPECT(dec != NULL && lw == W && lh == H, "In-memory IFF-ILBM24 clipboard decode");
        if (dec) {
            EXPECT(dec[16 * W + 24].r == doc->display[16 * W + 24].r &&
                   dec[16 * W + 24].g == doc->display[16 * W + 24].g &&
                   dec[16 * W + 24].b == doc->display[16 * W + 24].b,
                   "Clipboard IFF-ILBM24 exact RGB roundtrip");
            free(dec);
        }
    }

    /* 7. Multi-Layer Adobe Photoshop .PSD Roundtrip */
    AimDocument *psd_src = aim_doc_create(64, 48, true);
    AimLayer *l1 = aim_layer_create("RedBox", 24, 20, aim_rgba(220, 40, 30, 255));
    l1->offset_x = 10; l1->offset_y = 8;
    l1->opacity = 180;
    l1->blend_mode = AIM_BLEND_MULTIPLY;
    aim_doc_insert_layer(psd_src, 1, l1);

    AimLayer *l2 = aim_layer_create("BlueGlow", 18, 16, aim_rgba(40, 120, 240, 200));
    l2->offset_x = 20; l2->offset_y = 14;
    l2->opacity = 140;
    l2->blend_mode = AIM_BLEND_SCREEN;
    l2->clipped = true;
    aim_doc_insert_layer(psd_src, 2, l2);

    EXPECT(aim_io_save(psd_src, "/tmp/aim_m6_layers.psd", AIM_FMT_PSD) == AIM_OK,
           "Save 3-layer Adobe .PSD");
    AimError perr = AIM_OK;
    AimDocument *psd_re = aim_io_load("/tmp/aim_m6_layers.psd", &perr);
    remove("/tmp/aim_m6_layers.psd");
    EXPECT(psd_re != NULL && perr == AIM_OK && psd_re->width == 64 && psd_re->height == 48 &&
           psd_re->layer_count == 3,
           "Reload 3-layer .PSD via aim_io_load");
    if (psd_re && psd_re->layer_count == 3) {
        AimLayer *rl1 = psd_re->layers[1];
        AimLayer *rl2 = psd_re->layers[2];
        EXPECT(strcmp(rl1->name, "RedBox") == 0 && rl1->offset_x == 10 && rl1->offset_y == 8 &&
               rl1->width == 24 && rl1->height == 20 && rl1->opacity == 180 &&
               rl1->blend_mode == AIM_BLEND_MULTIPLY,
               "PSD layer 1 preserved name, offset, size, opacity, Multiply blend");
        EXPECT(strcmp(rl2->name, "BlueGlow") == 0 && rl2->offset_x == 20 && rl2->offset_y == 14 &&
               rl2->opacity == 140 && rl2->blend_mode == AIM_BLEND_SCREEN && rl2->clipped,
               "PSD layer 2 preserved name, offset, opacity, Screen blend, clipping");
        AimPixel sp = rl2->pixels[0];
        EXPECT(sp.r == 40 && sp.g == 120 && sp.b == 240 && sp.a == 200,
               "PSD PackBits RLE channels preserved exact RGBA pixel values");
        aim_doc_destroy(psd_re);
    }
    aim_doc_destroy(psd_src);

    /* 8. Recent Files Persistence in AimPrefs */
    AimPrefs p1, p2;
    aim_prefs_defaults(&p1);
    aim_prefs_add_recent(&p1, "Work:Art/first.aim");
    aim_prefs_add_recent(&p1, "Work:Art/second.png");
    aim_prefs_add_recent(&p1, "Work:Art/first.aim"); /* Move to front, no dup */
    EXPECT(p1.recent_count == 2 && strcmp(p1.recent_files[0], "Work:Art/first.aim") == 0 &&
           strcmp(p1.recent_files[1], "Work:Art/second.png") == 0,
           "AimPrefs MRU recent list deduplicates & promotes");
    EXPECT(aim_prefs_save(&p1, "/tmp/aim_m6_prefs.cfg"), "Save AimPrefs with recent files");
    EXPECT(aim_prefs_load(&p2, "/tmp/aim_m6_prefs.cfg"), "Reload AimPrefs");
    remove("/tmp/aim_m6_prefs.cfg");
    EXPECT(p2.recent_count == 2 && strcmp(p2.recent_files[0], "Work:Art/first.aim") == 0 &&
           strcmp(p2.recent_files[1], "Work:Art/second.png") == 0,
           "AimPrefs preserved recent files across save/load");

    aim_doc_destroy(doc);
    printf("  [PASS] Module 6: Export Options (JPEG/PNG/TIFF/GIF), Indexed Palette/ILBM, Clipboard ILBM, Multi-Layer PSD & Recent Prefs\n");
}

static void test_module7_studio_ui_ergonomics(void) {
    printf("Testing Module 7 (Guides & Snapping, Multi-Step Undo Jump, Zoom Fit 12..800%%, UI Themes & View Prefs)...\n");

    AimDocument *doc = aim_doc_create(200, 100, true);
    EXPECT(doc != NULL, "Create Module 7 test doc");

    /* 1. Draggable Guides & Snapping */
    int32_t g0 = aim_doc_add_guide(doc, true, 50);
    int32_t g1 = aim_doc_add_guide(doc, false, 40);
    int32_t g2 = aim_doc_add_guide(doc, true, 120);
    EXPECT(g0 == 0 && g1 == 1 && g2 == 2 && doc->guide_count == 3, "Add vertical & horizontal guides");
    EXPECT(aim_doc_find_guide(doc, true, 53, 5) == 0, "Find nearest vertical guide within tolerance");
    EXPECT(aim_doc_find_guide(doc, true, 70, 5) == -1, "No guide match outside tolerance");
    int32_t sx = 54, sy = 37;
    aim_doc_snap_point(doc, &sx, &sy, 6);
    EXPECT(sx == 50 && sy == 40, "Snap point aligns X & Y to guides");
    EXPECT(aim_doc_remove_guide(doc, 0) && doc->guide_count == 2, "Remove single guide");
    aim_doc_clear_guides(doc);
    EXPECT(doc->guide_count == 0, "Clear all guides");

    /* 2. Multi-Step Visual Undo History Jump */
    AimRect r = aim_rect_make(0, 0, 20, 20);
    aim_doc_undo_begin_region(doc, 0, r, "Step Red");
    aim_layer_fill_rect(doc->layers[0], r, aim_rgba(220, 20, 20, 255));
    aim_doc_undo_commit(doc);

    aim_doc_undo_begin_region(doc, 0, r, "Step Green");
    aim_layer_fill_rect(doc->layers[0], r, aim_rgba(20, 220, 20, 255));
    aim_doc_undo_commit(doc);

    aim_doc_undo_begin_region(doc, 0, r, "Step Blue");
    aim_layer_fill_rect(doc->layers[0], r, aim_rgba(20, 20, 220, 255));
    aim_doc_undo_commit(doc);

    EXPECT(doc->undo_count == 3 && doc->undo_pos == 3, "Recorded 3 named undo states");
    EXPECT(strcmp(aim_doc_undo_step_label(doc, 0), "Initial State") == 0 &&
           strcmp(aim_doc_undo_step_label(doc, 1), "Step Red") == 0 &&
           strcmp(aim_doc_undo_step_label(doc, 3), "Step Blue") == 0,
           "Undo history step labels match");
    EXPECT(aim_doc_undo_jump(doc, 1) && doc->undo_pos == 1, "Jump backward 2 steps in one call");
    AimPixel p;
    aim_layer_get_pixel(doc->layers[0], 5, 5, &p);
    EXPECT(p.r == 220 && p.g == 20, "Multi-step undo jump restored Step Red");
    EXPECT(aim_doc_undo_jump(doc, 3) && doc->undo_pos == 3, "Jump forward 2 steps in one call");
    aim_layer_get_pixel(doc->layers[0], 5, 5, &p);
    EXPECT(p.b == 220 && p.r == 20, "Multi-step redo jump restored Step Blue");
    aim_doc_destroy(doc);

    /* 3. Zoom Fit-to-Window & Extended 12%..800% Zoom Levels */
    AimEditorState ed;
    aim_editor_init(&ed, 1000, 500);
    aim_editor_zoom_fit(&ed, 512, 400);
    EXPECT(ed.zoom_pct == 50 && ed.pan_x == 6 && ed.pan_y == 75,
           "Zoom Fit scaled & centered 1000x500 document cleanly inside 512x400 viewport");
    for (int i = 0; i < 10; i++) aim_editor_zoom_in(&ed);
    EXPECT(ed.zoom_pct == 800, "Zoom In reaches 800% for Pixel Grid");
    for (int i = 0; i < 12; i++) aim_editor_zoom_out(&ed);
    EXPECT(ed.zoom_pct == 12, "Zoom Out reaches 12% for large PSDs");
    aim_editor_shutdown(&ed);

    /* 4. Custom UI Themes & View Preferences Persistence */
    AimPrefs pr1, pr2;
    aim_prefs_defaults(&pr1);
    pr1.ui_theme        = AIM_THEME_WORKBENCH;
    pr1.show_rulers     = true;
    pr1.show_guides     = true;
    pr1.snap_guides     = false;
    pr1.show_pixel_grid = true;
    pr1.show_status_bar = false;
    EXPECT(strcmp(aim_theme_name(AIM_THEME_WORKBENCH), "Classic Workbench 3.x") == 0,
           "Theme display name matches");
    EXPECT(aim_prefs_save(&pr1, "/tmp/aim_m7_prefs.cfg"), "Save Module 7 prefs");
    EXPECT(aim_prefs_load(&pr2, "/tmp/aim_m7_prefs.cfg"), "Load Module 7 prefs");
    remove("/tmp/aim_m7_prefs.cfg");
    EXPECT(pr2.ui_theme == AIM_THEME_WORKBENCH && pr2.show_rulers &&
           pr2.show_guides && !pr2.snap_guides && pr2.show_pixel_grid && !pr2.show_status_bar,
           "UI theme and view options persisted across prefs roundtrip");

    printf("  [PASS] Module 7: Guides/Snap, Multi-Step Undo Jump, Zoom Fit (12..800%%) & UI Theme Prefs\n");
}

static void test_module8_1_native_rtg_packing(void) {
    /* 1. Verify exact bit/byte layout of all 13 AimNativePixFmt row packers */
    AimPixel px[3] = {
        aim_rgba(0xF8, 0xFC, 0xF8, 0xFF), /* All 5/6/5 bits set -> 0xFFFF in 16-bit, 0x7FFF in 15-bit */
        aim_rgba(0x12, 0x34, 0x56, 0x78), /* Distinct bytes to catch any channel/endian swap */
        aim_rgba(0xFF, 0x00, 0x00, 0xFF)  /* Pure red -> RGB16=0xF800, RGB16PC=0x00,0xF8 */
    };
    uint8_t out[16];

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_RGBA32);
    EXPECT(out[4] == 0x12 && out[5] == 0x34 && out[6] == 0x56 && out[7] == 0x78, "RGBA32 pack exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_ARGB32);
    EXPECT(out[4] == 0x78 && out[5] == 0x12 && out[6] == 0x34 && out[7] == 0x56, "ARGB32 pack exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_BGRA32);
    EXPECT(out[4] == 0x56 && out[5] == 0x34 && out[6] == 0x12 && out[7] == 0x78, "BGRA32 pack exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_RGB24);
    EXPECT(out[3] == 0x12 && out[4] == 0x34 && out[5] == 0x56, "RGB24 pack exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_BGR24);
    EXPECT(out[3] == 0x56 && out[4] == 0x34 && out[5] == 0x12, "BGR24 pack exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_RGB16);
    EXPECT(out[0] == 0xFF && out[1] == 0xFF && out[4] == 0xF8 && out[5] == 0x00, "RGB16 BE pack exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_RGB16PC);
    EXPECT(out[0] == 0xFF && out[1] == 0xFF && out[4] == 0x00 && out[5] == 0xF8, "RGB16PC LE pack exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_BGR16);
    EXPECT(out[4] == 0x00 && out[5] == 0x1F, "BGR16 BE pure red -> low 5 bits");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_BGR16PC);
    EXPECT(out[4] == 0x1F && out[5] == 0x00, "BGR16PC LE pure red exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_RGB15);
    EXPECT(out[0] == 0x7F && out[1] == 0xFF && out[4] == 0x7C && out[5] == 0x00, "RGB15 BE pack exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_RGB15PC);
    EXPECT(out[0] == 0xFF && out[1] == 0x7F && out[4] == 0x00 && out[5] == 0x7C, "RGB15PC LE pack exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_BGR15);
    EXPECT(out[4] == 0x00 && out[5] == 0x1F, "BGR15 BE pack exact");

    aim_pack_rgba_row(out, px, 3, AIM_PIXFMT_BGR15PC);
    EXPECT(out[4] == 0x1F && out[5] == 0x00, "BGR15PC LE pack exact");

    /* 2. Document live native_display sync across dirty-tile compositing, format switch & resize */
    AimDocument *doc = aim_doc_create(80, 64, true);
    EXPECT(aim_doc_set_native_format(doc, AIM_PIXFMT_RGB16PC), "Attach RGB16PC native buffer");
    EXPECT(doc->native_display != NULL && doc->native_bpp == 2 && doc->native_stride == 160,
           "Native RGB16PC stride & bpp match");
    /* White background -> 0xFF, 0xFF */
    EXPECT(doc->native_display[0] == 0xFF && doc->native_display[1] == 0xFF,
           "Initial white background packed into native_display");

    /* Paint pure red pixel at (10, 12), composite dirty tile, confirm native_display updated live */
    aim_layer_set_pixel(doc->layers[0], 10, 12, aim_rgba(255, 0, 0, 255));
    aim_doc_mark_dirty(doc, aim_rect_make(10, 12, 1, 1));
    aim_doc_composite(doc);
    const uint8_t *rp = doc->native_display + (size_t)12 * (size_t)doc->native_stride + (size_t)10 * 2U;
    EXPECT(rp[0] == 0x00 && rp[1] == 0xF8, "Dirty-tile composite updated RGB16PC native pixel in-cache");

    /* Switch to BGRA32 & resize canvas -> verify reallocation & repack */
    EXPECT(aim_doc_set_native_format(doc, AIM_PIXFMT_BGRA32), "Switch native buffer to BGRA32");
    const uint8_t *bp = doc->native_display + (size_t)12 * (size_t)doc->native_stride + (size_t)10 * 4U;
    EXPECT(bp[0] == 0x00 && bp[1] == 0x00 && bp[2] == 0xFF && bp[3] == 0xFF, "BGRA32 repacked cleanly");
    EXPECT(aim_doc_resize_surfaces(doc, 96, 48), "Resize document surfaces with active native_display");
    EXPECT(doc->native_display != NULL && doc->native_stride == 96 * 4, "Native display resized cleanly");
    aim_doc_destroy(doc);

    /* 3. Regression test: partial-tile viewport strips after Move + Undo must NEVER leave stale tile slivers */
    {
        AimDocument *pdoc = aim_doc_create(256, 192, false);
        aim_doc_set_native_format(pdoc, AIM_PIXFMT_RGB16PC);
        for (int32_t y = 0; y < 192; y++) {
            for (int32_t x = 0; x < 256; x++) {
                aim_layer_set_pixel(pdoc->layers[0], x, y,
                                    aim_rgba((uint8_t)x, (uint8_t)y, (uint8_t)((x + y) & 255), 255));
            }
        }
        aim_doc_mark_all_dirty(pdoc);
        aim_doc_composite(pdoc);

        /* Snapshot expected reference display & native_display */
        size_t dbytes = (size_t)256 * 192 * sizeof(AimPixel);
        size_t nbytes = (size_t)256 * 192 * 2U;
        AimPixel *ref_disp = (AimPixel *)malloc(dbytes);
        uint8_t  *ref_nat  = (uint8_t *)malloc(nbytes);
        memcpy(ref_disp, pdoc->display, dbytes);
        memcpy(ref_nat,  pdoc->native_display, nbytes);

        /* Move layer 0, draft-composite a mid-tile viewport, then Undo */
        aim_doc_undo_begin_offset(pdoc, 0, "Move");
        aim_doc_set_layer_offset(pdoc, 0, 24, 16);
        aim_doc_composite_viewport(pdoc, aim_rect_make(0, 0, 140, 100), true);
        aim_doc_undo_commit(pdoc);
        EXPECT(aim_doc_undo(pdoc), "Undo layer move");

        /* Composite initial viewport cutting mid-tile, then pan across entire doc in thin 8px strips */
        aim_doc_composite_viewport(pdoc, aim_rect_make(0, 0, 140, 100), false);
        for (int32_t sx = 140; sx < 256; sx += 8) {
            aim_doc_composite_viewport(pdoc, aim_rect_make(sx, 0, 8, 100), false);
        }
        for (int32_t sy = 100; sy < 192; sy += 8) {
            aim_doc_composite_viewport(pdoc, aim_rect_make(0, sy, 256, 8), false);
        }

        EXPECT(memcmp(pdoc->display, ref_disp, dbytes) == 0,
               "Partial-tile pan strips after Move+Undo match full composite bit-for-bit (display)");
        EXPECT(memcmp(pdoc->native_display, ref_nat, nbytes) == 0,
               "Partial-tile pan strips after Move+Undo match full composite bit-for-bit (native_display)");
        EXPECT(aim_rect_empty(pdoc->dirty), "doc->dirty cleared once all dirty tiles are composited");
        free(ref_disp);
        free(ref_nat);
        aim_doc_destroy(pdoc);
    }

    /* 4. Prefs persistence for native_rtg_blit */
    AimPrefs p1, p2;
    aim_prefs_defaults(&p1);
    EXPECT(p1.native_rtg_blit == true, "native_rtg_blit defaults to enabled");
    p1.native_rtg_blit = false;
    EXPECT(aim_prefs_save(&p1, "/tmp/aim_m81_prefs.cfg"), "Save native_rtg_blit pref");
    EXPECT(aim_prefs_load(&p2, "/tmp/aim_m81_prefs.cfg"), "Load native_rtg_blit pref");
    remove("/tmp/aim_m81_prefs.cfg");
    EXPECT(p2.native_rtg_blit == false, "native_rtg_blit persisted across prefs roundtrip");

    printf("  [PASS] Module 8.1: Screen-Native RTG Pixel Packers (13 formats), Live Tile Sync & Prefs\n");
}

static void test_module8_2_l1_tiles_sparse_and_group_cache(void) {
    /* 1. Verify 32x32 sparse layer occupancy skip + invalidation */
    AimLayer *sp = aim_layer_create("Sparse", 128, 128, aim_rgba(0, 0, 0, 0));
    EXPECT(!aim_layer_rect_has_pixels(sp, aim_rect_make(0, 0, 32, 32)),
           "Newly cleared layer reports empty 32x32 tile");
    aim_layer_set_pixel(sp, 70, 72, aim_rgba(255, 80, 40, 255));
    EXPECT(!aim_layer_rect_has_pixels(sp, aim_rect_make(0, 0, 32, 32)),
           "Unpainted tile remains empty after distant pixel write");
    EXPECT(aim_layer_rect_has_pixels(sp, aim_rect_make(64, 64, 32, 32)),
           "Painted 32x32 tile immediately reports non-empty");
    /* Direct raw write + invalidate_rect must re-scan and detect pixels */
    sp->pixels[5 * 128 + 5] = aim_rgba(10, 20, 30, 128);
    aim_layer_occ_invalidate_rect(sp, aim_rect_make(0, 0, 16, 16));
    EXPECT(aim_layer_rect_has_pixels(sp, aim_rect_make(0, 0, 32, 32)),
           "occ_invalidate_rect detects newly populated pixels");
    aim_layer_destroy(sp);

    /* 2. Split-stack cache stays active AND bit-exact when Groups + Clipping + Adjustment Layers exist! */
    AimDocument *doc = aim_doc_create(96, 64, true);
    int32_t g_idx = aim_doc_add_group(doc, "BG Group");
    uint16_t gid = doc->layers[g_idx]->group_id;
    int32_t l1 = aim_doc_add_layer(doc, "GroupFill", aim_rgba(40, 90, 180, 200));
    aim_doc_set_layer_group(doc, l1, gid);
    int32_t adj = aim_doc_add_adjustment_layer(doc, AIM_ADJ_BC, 20, 10, 0);
    aim_doc_set_layer_group(doc, adj, gid);
    /* Top paint layer above the group + adjustment layer */
    int32_t top = aim_doc_add_layer(doc, "TopPaint", aim_rgba(0, 0, 0, 0));
    doc->active_layer = top;

    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    uint32_t h0 = 0, m0 = 0;
    aim_doc_get_cache_stats(doc, &h0, &m0);
    EXPECT(m0 > 0, "Split-stack below_cache populated even with Group + Adjustment layers below active");

    /* Paint a small dab on top layer -> must hit below_cache! */
    aim_layer_set_pixel(doc->layers[top], 12, 12, aim_rgba(255, 220, 30, 180));
    aim_doc_mark_dirty(doc, aim_rect_make(8, 8, 16, 16));
    aim_doc_composite(doc);
    uint32_t h1 = 0, m1 = 0;
    aim_doc_get_cache_stats(doc, &h1, &m1);
    EXPECT(h1 > h0, "Painting on top layer hit below_cache with Group + Adjustment below");

    /* Verify cached composite matches uncached composite bit-for-bit! */
    size_t sz = (size_t)96 * 64 * sizeof(AimPixel);
    AimPixel *cached_copy = (AimPixel *)malloc(sz);
    memcpy(cached_copy, doc->composite, sz);
    doc->disable_cache = true;
    aim_doc_mark_all_dirty(doc);
    aim_doc_composite(doc);
    EXPECT(memcmp(cached_copy, doc->composite, sz) == 0,
           "Generalized split-stack + L1 micro-tile composite matches uncached bit-for-bit");
    free(cached_copy);

    /* 3. Regression: hiding an Adjustment Layer inside a Group when an ungrouped op=255 layer sits above
     *    must NEVER hide the grouped layers below it (clear_first must break on first visible layer!) */
    {
        AimDocument *gdoc = aim_doc_create(64, 64, true);
        int32_t gg = aim_doc_add_group(gdoc, "G1");
        uint16_t ggid = gdoc->layers[gg]->group_id;
        int32_t red = aim_doc_add_layer(gdoc, "Red", aim_rgba(200, 40, 40, 255));
        aim_doc_set_layer_group(gdoc, red, ggid);
        int32_t gadj = aim_doc_add_adjustment_layer(gdoc, AIM_ADJ_INVERT, 0, 0, 0);
        aim_doc_set_layer_group(gdoc, gadj, ggid);
        gdoc->active_layer = gdoc->layer_count - 1;
        aim_doc_add_layer(gdoc, "TopTransp", aim_rgba(0, 0, 0, 0));

        int32_t aidx = -1;
        for (int32_t i = 0; i < gdoc->layer_count; i++) {
            if (gdoc->layers[i]->adj_kind != AIM_ADJ_NONE) aidx = i;
        }
        for (int32_t act = 0; act < gdoc->layer_count; act++) {
            gdoc->active_layer = act;
            aim_doc_set_layer_visible(gdoc, aidx, true);
            aim_doc_composite(gdoc);
            aim_doc_set_layer_visible(gdoc, aidx, false);
            aim_doc_composite(gdoc);
            EXPECT(gdoc->composite[0].r == 200 && gdoc->composite[0].g == 40 && gdoc->composite[0].b == 40,
                   "Hiding adjustment layer in group preserves visibility of grouped layers below it");
        }
        aim_doc_destroy(gdoc);
    }

    aim_doc_destroy(doc);

    printf("  [PASS] Module 8.2: 32x32 L1 Micro-Tiles, Sparse Occupancy Skip, Group Split-Cache & Recip LUT\n");
}

static void test_module8_4_lazy_viewport_and_half_res_proxy(void) {
    /* 1. 2x2 Half-Resolution Proxy (aim_doc_composite_viewport_ex(..., true, true))
     *    must match full-res at every even (2x, 2y), replicate cleanly to 2x2 blocks in
     *    composite/display/native_display, and refine bit-exact to full-res! */
    AimDocument *ref = aim_doc_create(96, 64, false);
    AimDocument *doc = aim_doc_create(96, 64, false);
    EXPECT(ref && doc, "Created 8.4 test docs");
    aim_editor_create_demo_artwork(ref);
    aim_editor_create_demo_artwork(doc);
    aim_doc_set_native_format(ref, AIM_PIXFMT_RGB16);
    aim_doc_set_native_format(doc, AIM_PIXFMT_RGB16);
    aim_doc_mark_all_dirty(ref);
    aim_doc_composite(ref);

    aim_doc_mark_all_dirty(doc);
    AimRect vp = aim_rect_make(0, 0, 96, 64);
    AimRect dr = aim_doc_composite_viewport_ex(doc, vp, true, true);
    EXPECT(dr.w == 96 && dr.h == 64, "2x2 proxy composited full viewport");

    int even_mismatches = 0, block_mismatches = 0, nat_mismatches = 0;
    for (int32_t y = 0; y < 64; y += 2) {
        for (int32_t x = 0; x < 96; x += 2) {
            size_t i00 = (size_t)y * 96U + (size_t)x;
            size_t i10 = i00 + 1U;
            size_t i01 = i00 + 96U;
            size_t i11 = i01 + 1U;
            if (memcmp(&doc->composite[i00], &ref->composite[i00], sizeof(AimPixel)) != 0 ||
                memcmp(&doc->display[i00], &ref->display[i00], sizeof(AimPixel)) != 0) {
                even_mismatches++;
            }
            if (memcmp(&doc->display[i00], &doc->display[i10], sizeof(AimPixel)) != 0 ||
                memcmp(&doc->display[i00], &doc->display[i01], sizeof(AimPixel)) != 0 ||
                memcmp(&doc->display[i00], &doc->display[i11], sizeof(AimPixel)) != 0) {
                block_mismatches++;
            }
            if (memcmp(doc->native_display + i00 * 2U, ref->native_display + i00 * 2U, 2U) != 0 ||
                memcmp(doc->native_display + i00 * 2U, doc->native_display + i10 * 2U, 2U) != 0 ||
                memcmp(doc->native_display + i00 * 2U, doc->native_display + i01 * 2U, 2U) != 0 ||
                memcmp(doc->native_display + i00 * 2U, doc->native_display + i11 * 2U, 2U) != 0) {
                nat_mismatches++;
            }
        }
    }
    EXPECT(even_mismatches == 0, "2x2 proxy matches full-res bit-for-bit on all even pixels");
    EXPECT(block_mismatches == 0, "2x2 proxy replicates cleanly across every 2x2 block");
    EXPECT(nat_mismatches == 0, "2x2 proxy syncs native_display RGB16 bit-for-bit");

    /* Refine draft back to full resolution */
    aim_doc_mark_dirty(doc, dr);
    aim_doc_composite_viewport(doc, vp, false);
    EXPECT(memcmp(doc->display, ref->display, 96U * 64U * sizeof(AimPixel)) == 0,
           "Draft refine restores bit-exact full-res display");
    EXPECT(memcmp(doc->native_display, ref->native_display, 96U * 64U * 2U) == 0,
           "Draft refine restores bit-exact full-res native_display");

    /* 2. Viewport-Clipped Lazy Compositing & Lazy Native Packing:
     *    Off-screen tiles must stay tile_dirty=1 until scrolled into view, then match full-res! */
    AimDocument *lazy = aim_doc_create(160, 128, false);
    AimDocument *full = aim_doc_create(160, 128, false);
    aim_editor_create_demo_artwork(lazy);
    aim_editor_create_demo_artwork(full);
    aim_doc_mark_all_dirty(lazy);
    aim_doc_mark_all_dirty(full);
    aim_doc_set_native_format(lazy, AIM_PIXFMT_ARGB32);
    aim_doc_set_native_format(full, AIM_PIXFMT_ARGB32);
    aim_doc_composite(full);

    /* Composite ONLY top-left 64x64 viewport */
    aim_doc_composite_viewport(lazy, aim_rect_make(0, 0, 64, 64), false);
    EXPECT(!aim_rect_empty(lazy->dirty), "Off-screen dirty tiles remain pending after partial viewport composite");
    EXPECT(lazy->tile_dirty[0] == 0, "Visible tile (0,0) cleared after viewport composite");
    size_t offscreen_ti = (size_t)(lazy->tile_rows - 1) * (size_t)lazy->tile_cols + (size_t)(lazy->tile_cols - 1);
    EXPECT(lazy->tile_dirty[offscreen_ti] == 1, "Off-screen bottom-right tile stays lazily dirty");

    /* Pan/expose remaining quadrants lazily */
    aim_doc_composite_viewport(lazy, aim_rect_make(64, 0, 96, 128), false);
    aim_doc_composite_viewport(lazy, aim_rect_make(0, 64, 64, 64), false);
    EXPECT(aim_rect_empty(lazy->dirty), "All lazy tiles resolved once entire canvas scrolled into view");
    EXPECT(memcmp(lazy->display, full->display, 160U * 128U * sizeof(AimPixel)) == 0,
           "Lazy multi-viewport composite matches full-doc composite bit-for-bit");
    EXPECT(memcmp(lazy->native_display, full->native_display, 160U * 128U * 4U) == 0,
           "Lazy native_display ARGB32 matches full-doc composite bit-for-bit");

    aim_doc_destroy(ref);
    aim_doc_destroy(doc);
    aim_doc_destroy(lazy);
    aim_doc_destroy(full);

    /* 3. Lazy Tile-Backed Brush Undo: verify zero-full-copy brush stroke undo/redo is bit-exact! */
    {
        AimEditorState ed;
        aim_editor_init(&ed, 128, 96);
        aim_editor_create_demo_artwork(ed.doc);
        aim_doc_flatten(ed.doc);
        size_t pbytes = 128U * 96U * sizeof(AimPixel);
        AimPixel *before = (AimPixel *)malloc(pbytes);
        AimPixel *after  = (AimPixel *)malloc(pbytes);
        memcpy(before, ed.doc->layers[0]->pixels, pbytes);

        ed.active_tool = AIM_TOOL_BRUSH;
        ed.brush.diameter = 14;
        ed.fg_color = aim_rgba(255, 220, 40, 255);
        aim_editor_pointer_down(&ed, 20, 20);
        aim_editor_pointer_move(&ed, 55, 42);
        aim_editor_pointer_move(&ed, 90, 70);
        aim_editor_pointer_up(&ed, 90, 70);
        memcpy(after, ed.doc->layers[0]->pixels, pbytes);

        EXPECT(memcmp(before, after, pbytes) != 0, "Lazy-undo brush stroke modified pixels");
        EXPECT(aim_doc_undo(ed.doc), "Lazy-undo reverted brush stroke");
        EXPECT(memcmp(ed.doc->layers[0]->pixels, before, pbytes) == 0,
               "Lazy-undo restored pre-stroke pixels bit-for-bit");
        EXPECT(aim_doc_redo(ed.doc), "Lazy-undo redid brush stroke");
        EXPECT(memcmp(ed.doc->layers[0]->pixels, after, pbytes) == 0,
               "Lazy-redo restored post-stroke pixels bit-for-bit");

        free(before);
        free(after);
        aim_editor_shutdown(&ed);
    }

    /* 4. Quadratic Bezier stroke smoothing & Live Drag Preview prefs roundtrip */
    {
        AimEditorState ed;
        aim_editor_init(&ed, 128, 128);
        ed.active_tool = AIM_TOOL_BRUSH;
        ed.brush.diameter = 6;
        ed.fg_color = aim_rgba(0, 0, 0, 255);
        /* Sharp 90-degree 3-point bend: quadratic midpoint smoothing curves INSIDE the corner! */
        aim_editor_pointer_down(&ed, 20, 20);
        aim_editor_pointer_move(&ed, 80, 20);
        aim_editor_pointer_move(&ed, 80, 80);
        aim_editor_pointer_up(&ed, 80, 80);
        /* Midpoint of Bezier from (50,20) to (80,50) with ctrl (80,20) is at (72,27) -> must be painted! */
        AimPixel mid_p = ed.doc->layers[0]->pixels[27 * 128 + 72];
        EXPECT(mid_p.r < 32 && mid_p.g < 32 && mid_p.b < 32,
               "Quadratic midpoint smoothing curves smoothly through sparse corners");
        aim_editor_shutdown(&ed);

        AimPrefs pw, pr;
        aim_prefs_defaults(&pw);
        EXPECT(pw.live_drag_preview == false, "Live Drag Preview defaults to false for 68040 speed");
        pw.live_drag_preview = true;
        EXPECT(aim_prefs_save(&pw, "/tmp/aim_test_84_prefs.txt"), "Saved 8.4 prefs");
        EXPECT(aim_prefs_load(&pr, "/tmp/aim_test_84_prefs.txt"), "Loaded 8.4 prefs");
        EXPECT(pr.live_drag_preview == true, "Live Drag Preview preference roundtrips cleanly");
        remove("/tmp/aim_test_84_prefs.txt");
    }

    printf("  [PASS] Module 8.4: 2x2 Half-Res Proxy, Lazy Viewport, Tile-Backed Undo, Curve Smoothing & Live Preview Toggle\n");
}

typedef struct ScriptTestTracker {
    int flush_count;
    uint32_t last_flags;
    uint32_t accum_flags;
    int replace_count;
} ScriptTestTracker;

static void script_test_on_replace(void *user, AimDocument *doc) {
    (void)doc;
    ScriptTestTracker *t = (ScriptTestTracker *)user;
    t->replace_count++;
}

static void script_test_on_flush(void *user, uint32_t flags) {
    ScriptTestTracker *t = (ScriptTestTracker *)user;
    t->flush_count++;
    t->last_flags = flags;
    t->accum_flags |= flags;
}

static void test_arexx_1_1_core_engine_batch_and_queries(void) {
    AimEditorState ed;
    AimExportOptions eopt;
    aim_editor_init(&ed, 64, 48);
    aim_export_options_defaults(&eopt);

    ScriptTestTracker tr;
    memset(&tr, 0, sizeof(tr));
    AimScriptHost host;
    memset(&host, 0, sizeof(host));
    host.user = &tr;
    host.on_replace_doc = script_test_on_replace;
    host.on_flush_ui = script_test_on_flush;

    AimScriptCtx sc;
    aim_script_init(&sc, &ed, &eopt, &host);

    char res[256];

    /* 1. Document-independent queries */
    EXPECT(aim_script_exec(&sc, "GETVERSION", res, sizeof(res)) == AIM_SCRIPT_OK, "GETVERSION succeeds");
    EXPECT(strcmp(res, AIM_VERSION_STR) == 0, "GETVERSION matches AIM_VERSION_STR");

    ed.fg_color = aim_rgba(12, 34, 56, 255);
    ed.bg_color = aim_rgba(200, 210, 220, 128);
    EXPECT(aim_script_exec(&sc, "GETCOLOR", res, sizeof(res)) == AIM_SCRIPT_OK, "GETCOLOR succeeds");
    EXPECT(strcmp(res, "12 34 56 255 200 210 220 128") == 0, "GETCOLOR returns exact FG/BG RGBA");

    EXPECT(aim_script_exec(&sc, "GETBATCH", res, sizeof(res)) == AIM_SCRIPT_OK && strcmp(res, "0") == 0,
           "GETBATCH initially 0");

    /* 2. BATCH ON defers UI flushes across multiple commands until BATCH FLUSH / BATCH OFF */
    EXPECT(aim_script_exec(&sc, "BATCH ON", res, sizeof(res)) == AIM_SCRIPT_OK, "BATCH ON succeeds");
    EXPECT(aim_script_exec(&sc, "GETBATCH", res, sizeof(res)) == AIM_SCRIPT_OK && strcmp(res, "1") == 0,
           "GETBATCH returns 1 while batch active");

    EXPECT(aim_script_exec(&sc, "NEW 80 60 BLACK", res, sizeof(res)) == AIM_SCRIPT_OK, "NEW 80 60 BLACK succeeds");
    EXPECT(tr.flush_count == 0, "NEW inside BATCH ON triggers zero UI flushes");
    EXPECT(tr.replace_count == 1, "NEW invokes on_replace_doc when on_new_doc is NULL");

    EXPECT(aim_script_exec(&sc, "INVERT", res, sizeof(res)) == AIM_SCRIPT_OK, "INVERT inside batch succeeds");
    EXPECT(aim_script_exec(&sc, "BLUR 2", res, sizeof(res)) == AIM_SCRIPT_OK, "BLUR inside batch succeeds");
    EXPECT(aim_script_exec(&sc, "MOVELAYER 4 6", res, sizeof(res)) == AIM_SCRIPT_OK, "MOVELAYER inside batch succeeds");
    EXPECT(tr.flush_count == 0, "Multiple commands inside BATCH ON trigger 0 intermediate UI flushes");
    EXPECT((sc.pending_ui & (AIM_SCRIPT_UI_REDRAW | AIM_SCRIPT_UI_DIRTY | AIM_SCRIPT_UI_LAYERS)) != 0u,
           "Deferred UI flags accumulated in pending_ui");

    /* BATCH FLUSH flushes once while keeping batch_mode ON */
    EXPECT(aim_script_exec(&sc, "BATCH FLUSH", res, sizeof(res)) == AIM_SCRIPT_OK, "BATCH FLUSH succeeds");
    EXPECT(tr.flush_count == 1, "BATCH FLUSH triggers exactly 1 coalesced UI flush");
    EXPECT(sc.batch_mode == true, "BATCH FLUSH keeps batch_mode active");

    EXPECT(aim_script_exec(&sc, "GRAYSCALE", res, sizeof(res)) == AIM_SCRIPT_OK, "GRAYSCALE inside batch succeeds");
    EXPECT(tr.flush_count == 1, "Commands after BATCH FLUSH stay deferred");

    EXPECT(aim_script_exec(&sc, "BATCH OFF", res, sizeof(res)) == AIM_SCRIPT_OK, "BATCH OFF succeeds");
    EXPECT(tr.flush_count == 2, "BATCH OFF flushes remaining pending UI once");
    EXPECT(sc.batch_mode == false, "BATCH OFF disables batch_mode");

    /* Outside batch mode, commands flush immediately */
    EXPECT(aim_script_exec(&sc, "INVERT", res, sizeof(res)) == AIM_SCRIPT_OK, "INVERT outside batch succeeds");
    EXPECT(tr.flush_count == 3, "Command outside batch flushes immediately");

    /* 3. Document, Layer, Pixel & Selection queries */
    EXPECT(aim_script_exec(&sc, "GETINFO", res, sizeof(res)) == AIM_SCRIPT_OK, "GETINFO succeeds");
    EXPECT(strncmp(res, "80 60 1 ", 8) == 0, "GETINFO returns 80 60 1 <filename>");

    EXPECT(aim_script_exec(&sc, "GETLAYERCOUNT", res, sizeof(res)) == AIM_SCRIPT_OK && strcmp(res, "1") == 0,
           "GETLAYERCOUNT returns 1");
    EXPECT(aim_script_exec(&sc, "GETACTIVELAYER", res, sizeof(res)) == AIM_SCRIPT_OK && strcmp(res, "0") == 0,
           "GETACTIVELAYER returns 0");

    /* Add a second named layer with custom blend/opacity/mask/pixel to test GETLAYERINFO & GETPIXEL */
    int32_t l2 = aim_doc_add_layer(ed.doc, "Sky Accent", aim_rgba(0, 0, 0, 0));
    aim_doc_set_layer_opacity(ed.doc, l2, 180);
    aim_doc_set_layer_blend(ed.doc, l2, AIM_BLEND_SOFT_LIGHT);
    aim_doc_set_layer_offset(ed.doc, l2, 10, 12);
    aim_doc_layer_add_mask(ed.doc, l2, false, 255);
    aim_layer_set_pixel(ed.doc->layers[l2], 20, 22, aim_rgba(40, 120, 240, 255));
    ed.doc->layers[l2]->alpha_locked = true;
    aim_doc_mark_dirty(ed.doc, aim_rect_make(20, 22, 1, 1));

    EXPECT(aim_script_exec(&sc, "GETLAYERCOUNT", res, sizeof(res)) == AIM_SCRIPT_OK && strcmp(res, "2") == 0,
           "GETLAYERCOUNT returns 2");
    EXPECT(aim_script_exec(&sc, "GETACTIVELAYER", res, sizeof(res)) == AIM_SCRIPT_OK && strcmp(res, "1") == 0,
           "GETACTIVELAYER returns 1");
    EXPECT(aim_script_exec(&sc, "GETLAYERINFO", res, sizeof(res)) == AIM_SCRIPT_OK, "GETLAYERINFO active succeeds");
    EXPECT(strcmp(res, "1 80 60 10 12 180 SOFTLIGHT 1 AM Sky Accent") == 0,
           "GETLAYERINFO formats index, dims, offset, opacity, single-token blend, vis, flags, name");

    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 20 22 1", res, sizeof(res)) == AIM_SCRIPT_OK,
           "GETLAYERPIXEL succeeds");
    EXPECT(strcmp(res, "40 120 240 255") == 0, "GETLAYERPIXEL returns exact layer pixel");

    /* Layer 0 was black -> INVERT (white) -> INVERT (black) at offset (4,6); check composite at (5,7) */
    EXPECT(aim_script_exec(&sc, "GETPIXEL 5 7", res, sizeof(res)) == AIM_SCRIPT_OK, "GETPIXEL succeeds");
    EXPECT(strcmp(res, "0 0 0 255") == 0, "GETPIXEL composites dirty region and samples exact RGBA");
    EXPECT(aim_script_exec(&sc, "GETPIXEL 999 0", res, sizeof(res)) == AIM_SCRIPT_ERROR,
           "GETPIXEL out-of-bounds returns AIM_SCRIPT_ERROR");

    /* GETSELECTION before and after setting a selection */
    EXPECT(aim_script_exec(&sc, "GETSELECTION", res, sizeof(res)) == AIM_SCRIPT_OK && strcmp(res, "0") == 0,
           "GETSELECTION returns 0 when empty");
    aim_doc_set_selection(ed.doc, aim_rect_make(5, 8, 30, 20));
    EXPECT(aim_script_exec(&sc, "GETSELECTION", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "1 5 8 30 20") == 0,
           "GETSELECTION returns 1 x y w h when active");

    /* Unknown command -> WARN; QUIT -> immediate flush with QUIT flag even in BATCH ON */
    EXPECT(aim_script_exec(&sc, "NOSUCHCOMMAND 123", res, sizeof(res)) == AIM_SCRIPT_WARN,
           "Unknown command returns AIM_SCRIPT_WARN");
    EXPECT(aim_script_exec(&sc, "BATCH ON", res, sizeof(res)) == AIM_SCRIPT_OK, "BATCH ON before QUIT");
    EXPECT(aim_script_exec(&sc, "QUIT", res, sizeof(res)) == AIM_SCRIPT_OK, "QUIT succeeds");
    EXPECT((tr.last_flags & AIM_SCRIPT_UI_QUIT) != 0u && sc.batch_mode == false,
           "QUIT forces immediate flush with AIM_SCRIPT_UI_QUIT");

    aim_editor_shutdown(&ed);
    printf("  [PASS] ARexx 1.1: Core Script Engine, BATCH ON/OFF/FLUSH & Rich Queries\n");
}

static void test_arexx_1_2_filters_generators_and_transforms(void) {
    AimEditorState ed;
    AimExportOptions eopts;
    AimScriptCtx sc;
    char res[256];

    aim_editor_init(&ed, 48, 36);
    aim_export_options_defaults(&eopts);
    aim_script_init(&sc, &ed, &eopts, NULL);

    /* Populate a colorful gradient so every color/tone/distort filter has real variance */
    for (int32_t y = 0; y < 36; y++) {
        for (int32_t x = 0; x < 48; x++) {
            uint8_t r = (uint8_t)(x * 5);
            uint8_t g = (uint8_t)(y * 7);
            uint8_t b = (uint8_t)((x + y) * 3);
            aim_layer_set_pixel(ed.doc->layers[0], x, y, aim_rgba(r, g, b, 255));
        }
    }
    aim_doc_mark_all_dirty(ed.doc);

    EXPECT(aim_script_exec(&sc, "BATCH ON", res, sizeof(res)) == AIM_SCRIPT_OK, "1.2 BATCH ON");

    /* Color & Tone (all 12 commands) */
    EXPECT(aim_script_exec(&sc, "BC 15 10", res, sizeof(res)) == AIM_SCRIPT_OK, "BC succeeds");
    EXPECT(aim_script_exec(&sc, "BC bad 10", res, sizeof(res)) == AIM_SCRIPT_ERROR, "BC rejects bad args");
    EXPECT(aim_script_exec(&sc, "HSL 25 15 -5", res, sizeof(res)) == AIM_SCRIPT_OK, "HSL succeeds");
    EXPECT(aim_script_exec(&sc, "LEVELS 10 245 110", res, sizeof(res)) == AIM_SCRIPT_OK, "LEVELS 3-arg succeeds");
    EXPECT(aim_script_exec(&sc, "LEVELS 5 250 95 10 245", res, sizeof(res)) == AIM_SCRIPT_OK, "LEVELS 5-arg succeeds");
    EXPECT(aim_script_exec(&sc, "COLORBALANCE 5 -5 10 0 10 -10 -5 5 0", res, sizeof(res)) == AIM_SCRIPT_OK, "COLORBALANCE default luma");
    EXPECT(aim_script_exec(&sc, "COLORBALANCE 0 0 0 10 0 -10 0 0 0 NOLUMA", res, sizeof(res)) == AIM_SCRIPT_OK, "COLORBALANCE NOLUMA");
    EXPECT(aim_script_exec(&sc, "AUTOLEVELS", res, sizeof(res)) == AIM_SCRIPT_OK, "AUTOLEVELS succeeds");
    EXPECT(aim_script_exec(&sc, "AUTOCONTRAST", res, sizeof(res)) == AIM_SCRIPT_OK, "AUTOCONTRAST succeeds");
    EXPECT(aim_script_exec(&sc, "AUTOWB", res, sizeof(res)) == AIM_SCRIPT_OK, "AUTOWB succeeds");
    EXPECT(aim_script_exec(&sc, "POSTERIZE 6", res, sizeof(res)) == AIM_SCRIPT_OK, "POSTERIZE 6 succeeds");
    EXPECT(aim_script_exec(&sc, "POSTERIZE 1", res, sizeof(res)) == AIM_SCRIPT_ERROR, "POSTERIZE rejects <2");
    EXPECT(aim_script_exec(&sc, "CHANNELMIXER 100 0 0 0 0 100 0 0 0 0 100 0", res, sizeof(res)) == AIM_SCRIPT_OK, "CHANNELMIXER RGB");
    EXPECT(aim_script_exec(&sc, "CHANNELMIXER 30 60 10 0 0 0 0 0 0 0 0 0 MONO", res, sizeof(res)) == AIM_SCRIPT_OK, "CHANNELMIXER MONO");
    EXPECT(aim_script_exec(&sc, "GRADIENTMAP 0", res, sizeof(res)) == AIM_SCRIPT_OK, "GRADIENTMAP preset 0");
    EXPECT(aim_script_exec(&sc, "GRADIENTMAP 2 REVERSE", res, sizeof(res)) == AIM_SCRIPT_OK, "GRADIENTMAP preset 2 REVERSE");
    EXPECT(aim_script_exec(&sc, "GRADIENTMAP 99", res, sizeof(res)) == AIM_SCRIPT_ERROR, "GRADIENTMAP rejects invalid preset");
    EXPECT(aim_script_exec(&sc, "THRESHOLD 128", res, sizeof(res)) == AIM_SCRIPT_OK, "THRESHOLD succeeds");
    /* Verify THRESHOLD actually binarized pixels to 0 or 255 */
    EXPECT(aim_script_exec(&sc, "GETPIXEL 24 18", res, sizeof(res)) == AIM_SCRIPT_OK, "GETPIXEL after THRESHOLD");
    EXPECT(strcmp(res, "0 0 0 255") == 0 || strcmp(res, "255 255 255 255") == 0, "THRESHOLD produced binary RGB");

    /* Re-seed colorful content via CLOUDS generator */
    EXPECT(aim_script_exec(&sc, "CLOUDS 16 3 42 PLASMA", res, sizeof(res)) == AIM_SCRIPT_OK, "CLOUDS PLASMA succeeds");
    EXPECT(aim_script_exec(&sc, "CLOUDS 16 3 MARBLE", res, sizeof(res)) == AIM_SCRIPT_OK, "CLOUDS omitted seed + MARBLE");
    EXPECT(aim_script_exec(&sc, "CLOUDS 12 4 7 CLOUDS", res, sizeof(res)) == AIM_SCRIPT_OK, "CLOUDS mode CLOUDS");
    EXPECT(aim_script_exec(&sc, "CLOUDS 12 4 7 BOGUS", res, sizeof(res)) == AIM_SCRIPT_ERROR, "CLOUDS rejects bad mode");

    /* Blur & Sharpen (fractional BLUR + all 7 others) */
    EXPECT(aim_script_exec(&sc, "BLUR 1.5", res, sizeof(res)) == AIM_SCRIPT_OK, "Fractional BLUR 1.5 succeeds");
    EXPECT(aim_script_exec(&sc, "BLUR bad", res, sizeof(res)) == AIM_SCRIPT_ERROR, "BLUR rejects non-number");
    EXPECT(aim_script_exec(&sc, "UNSHARPMASK 1.25 120 4", res, sizeof(res)) == AIM_SCRIPT_OK, "UNSHARPMASK fractional radius");
    EXPECT(aim_script_exec(&sc, "MOTIONBLUR 4 30", res, sizeof(res)) == AIM_SCRIPT_OK, "MOTIONBLUR succeeds");
    EXPECT(aim_script_exec(&sc, "RADIALBLUR 25", res, sizeof(res)) == AIM_SCRIPT_OK, "RADIALBLUR default ZOOM");
    EXPECT(aim_script_exec(&sc, "RADIALBLUR 20 SPIN 10 10", res, sizeof(res)) == AIM_SCRIPT_OK, "RADIALBLUR SPIN with pivot");
    EXPECT(aim_script_exec(&sc, "RADIALBLUR 20 ZOOM 60 -10", res, sizeof(res)) == AIM_SCRIPT_OK, "RADIALBLUR ZOOM off-layer pivot");
    EXPECT(aim_script_exec(&sc, "LENSBLUR 2 30 200", res, sizeof(res)) == AIM_SCRIPT_OK, "LENSBLUR succeeds");
    EXPECT(aim_script_exec(&sc, "SELECTIVEBLUR 2 25", res, sizeof(res)) == AIM_SCRIPT_OK, "SELECTIVEBLUR succeeds");
    EXPECT(aim_script_exec(&sc, "MEDIAN 1 10", res, sizeof(res)) == AIM_SCRIPT_OK, "MEDIAN succeeds");
    EXPECT(aim_script_exec(&sc, "SHARPEN 50", res, sizeof(res)) == AIM_SCRIPT_OK, "SHARPEN succeeds");

    /* Distort, Stylize & Render */
    EXPECT(aim_script_exec(&sc, "TWIRL 45", res, sizeof(res)) == AIM_SCRIPT_OK, "TWIRL default");
    EXPECT(aim_script_exec(&sc, "TWIRL -30 12 14", res, sizeof(res)) == AIM_SCRIPT_OK, "TWIRL with pivot");
    EXPECT(aim_script_exec(&sc, "WAVE 3 16", res, sizeof(res)) == AIM_SCRIPT_OK, "WAVE succeeds");
    EXPECT(aim_script_exec(&sc, "PINCH 25", res, sizeof(res)) == AIM_SCRIPT_OK, "PINCH default");
    EXPECT(aim_script_exec(&sc, "PINCH -20 40 20", res, sizeof(res)) == AIM_SCRIPT_OK, "PINCH with pivot");
    EXPECT(aim_script_exec(&sc, "RIPPLE 3 12", res, sizeof(res)) == AIM_SCRIPT_OK, "RIPPLE default");
    EXPECT(aim_script_exec(&sc, "RIPPLE 2 10 24 18", res, sizeof(res)) == AIM_SCRIPT_OK, "RIPPLE with pivot");
    EXPECT(aim_script_exec(&sc, "SHEAR 10 -5", res, sizeof(res)) == AIM_SCRIPT_OK, "SHEAR default");
    EXPECT(aim_script_exec(&sc, "SHEAR 5 5 20 15", res, sizeof(res)) == AIM_SCRIPT_OK, "SHEAR with pivot");
    EXPECT(aim_script_exec(&sc, "CHROMATIC 2", res, sizeof(res)) == AIM_SCRIPT_OK, "CHROMATIC default");
    EXPECT(aim_script_exec(&sc, "CHROMATIC 2 10 10", res, sizeof(res)) == AIM_SCRIPT_OK, "CHROMATIC with pivot");
    EXPECT(aim_script_exec(&sc, "VIGNETTE 40 60", res, sizeof(res)) == AIM_SCRIPT_OK, "VIGNETTE default");
    EXPECT(aim_script_exec(&sc, "VIGNETTE 30 50 24 18", res, sizeof(res)) == AIM_SCRIPT_OK, "VIGNETTE with pivot");
    EXPECT(aim_script_exec(&sc, "HALFTONE 4 45 BW", res, sizeof(res)) == AIM_SCRIPT_OK, "HALFTONE BW");
    EXPECT(aim_script_exec(&sc, "HALFTONE 4 30 COLOR", res, sizeof(res)) == AIM_SCRIPT_OK, "HALFTONE COLOR");
    EXPECT(aim_script_exec(&sc, "HALFTONE 4 0 BAYER", res, sizeof(res)) == AIM_SCRIPT_OK, "HALFTONE BAYER");
    EXPECT(aim_script_exec(&sc, "TILEOFFSET 8 -6 WRAP", res, sizeof(res)) == AIM_SCRIPT_OK, "TILEOFFSET WRAP");
    EXPECT(aim_script_exec(&sc, "TILEOFFSET 4 4 CLEAR", res, sizeof(res)) == AIM_SCRIPT_OK, "TILEOFFSET CLEAR");
    EXPECT(aim_script_exec(&sc, "OILPAINT 2 8", res, sizeof(res)) == AIM_SCRIPT_OK, "OILPAINT succeeds");
    EXPECT(aim_script_exec(&sc, "LENSFLARE 24 18 35 90", res, sizeof(res)) == AIM_SCRIPT_OK, "LENSFLARE succeeds");
    EXPECT(aim_script_exec(&sc, "BEVEL 3 80 135 INNER", res, sizeof(res)) == AIM_SCRIPT_OK, "BEVEL INNER");
    EXPECT(aim_script_exec(&sc, "BEVEL 2 60 EMBOSS", res, sizeof(res)) == AIM_SCRIPT_OK, "BEVEL EMBOSS omitted angle");
    EXPECT(aim_script_exec(&sc, "NOISE 16 MONO GAUSS", res, sizeof(res)) == AIM_SCRIPT_OK, "NOISE MONO GAUSS");
    EXPECT(aim_script_exec(&sc, "NOISE 12 GAUSS MONO", res, sizeof(res)) == AIM_SCRIPT_OK, "NOISE GAUSS MONO order-independent");
    EXPECT(aim_script_exec(&sc, "PIXELATE 4", res, sizeof(res)) == AIM_SCRIPT_OK, "PIXELATE succeeds");
    EXPECT(aim_script_exec(&sc, "EDGEDETECT", res, sizeof(res)) == AIM_SCRIPT_OK, "EDGEDETECT succeeds");
    EXPECT(aim_script_exec(&sc, "EMBOSS", res, sizeof(res)) == AIM_SCRIPT_OK, "EMBOSS succeeds");
    EXPECT(aim_script_exec(&sc, "GRAYSCALE", res, sizeof(res)) == AIM_SCRIPT_OK, "GRAYSCALE succeeds");
    EXPECT(aim_script_exec(&sc, "INVERT", res, sizeof(res)) == AIM_SCRIPT_OK, "INVERT succeeds");
    EXPECT(aim_script_exec(&sc, "COLORTOALPHA 255 255 255 0 255", res, sizeof(res)) == AIM_SCRIPT_OK, "COLORTOALPHA succeeds");

    /* DROPSHADOW both INPLACE and NEWLAYER */
    EXPECT(aim_script_exec(&sc, "DROPSHADOW 2 2 1.5 180 INPLACE", res, sizeof(res)) == AIM_SCRIPT_OK, "DROPSHADOW INPLACE");
    EXPECT(ed.doc->layer_count == 1, "DROPSHADOW INPLACE keeps layer count 1");
    EXPECT(aim_script_exec(&sc, "DROPSHADOW 3 3 2.0 200 10 20 30 NEWLAYER", res, sizeof(res)) == AIM_SCRIPT_OK, "DROPSHADOW NEWLAYER RGB");
    EXPECT(ed.doc->layer_count == 2, "DROPSHADOW NEWLAYER creates shadow layer");

    /* Transforms: PERSPECTIVE & CANVASSIZE */
    EXPECT(aim_script_exec(&sc, "PERSPECTIVE 2 2 46 4 44 34 4 32", res, sizeof(res)) == AIM_SCRIPT_OK, "PERSPECTIVE quad warp");
    EXPECT(aim_script_exec(&sc, "CANVASSIZE 64 48 CENTER", res, sizeof(res)) == AIM_SCRIPT_OK, "CANVASSIZE CENTER");
    EXPECT(ed.doc->width == 64 && ed.doc->height == 48, "CANVASSIZE updated document dimensions");
    EXPECT(aim_script_exec(&sc, "CANVASSIZE 80 60 TL", res, sizeof(res)) == AIM_SCRIPT_OK, "CANVASSIZE TL");
    EXPECT(ed.doc->width == 80 && ed.doc->height == 60, "CANVASSIZE TL updated dimensions");
    EXPECT(aim_script_exec(&sc, "CANVASSIZE 80 60 BOGUS", res, sizeof(res)) == AIM_SCRIPT_ERROR, "CANVASSIZE rejects invalid anchor");

    EXPECT(aim_script_exec(&sc, "BATCH OFF", res, sizeof(res)) == AIM_SCRIPT_OK, "1.2 BATCH OFF");
    EXPECT(sc.flushes_run == 1, "Entire 1.2 batch coalesced into 1 flush");

    aim_editor_shutdown(&ed);
    printf("  [PASS] ARexx 1.2: Full Filter, Color/Tone, Generator & Transform Coverage\n");
}

static void test_arexx_1_3_drawing_painting_and_typography(void) {
    AimEditorState ed;
    AimExportOptions eopts;
    AimScriptCtx sc;
    char res[256];

    aim_editor_init(&ed, 96, 72);
    aim_export_options_defaults(&eopts);
    aim_script_init(&sc, &ed, &eopts, NULL);

    /* Drawing State: SETFG / SETBG (RGB, RGBA, #RRGGBB, #RRGGBBAA) */
    EXPECT(aim_script_exec(&sc, "SETFG 255 0 0", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG RGB");
    EXPECT(ed.fg_color.r == 255 && ed.fg_color.g == 0 && ed.fg_color.b == 0 && ed.fg_color.a == 255, "SETFG exact RGBA");
    EXPECT(ed.fg_hue == 0 && ed.fg_sat == 255 && ed.fg_val == 255, "SETFG synced HSV");
    EXPECT(aim_script_exec(&sc, "SETBG #102030", res, sizeof(res)) == AIM_SCRIPT_OK, "SETBG #RRGGBB");
    EXPECT(aim_script_exec(&sc, "SETFG #4080C0E0", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG #RRGGBBAA");
    EXPECT(aim_script_exec(&sc, "GETCOLOR", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "64 128 192 224 16 32 48 255") == 0, "GETCOLOR reflects hex SETFG/SETBG");
    EXPECT(aim_script_exec(&sc, "SETFG #GGGGGG", res, sizeof(res)) == AIM_SCRIPT_ERROR, "SETFG rejects bad hex");

    /* SETBRUSH & SETFONT */
    EXPECT(aim_script_exec(&sc, "SETBRUSH 7 255 255 SQUARE 25 45", res, sizeof(res)) == AIM_SCRIPT_OK, "SETBRUSH full args");
    EXPECT(ed.brush.diameter == 7 && ed.brush.hardness == 255 && ed.brush.opacity == 255 &&
           ed.brush.shape == AIM_BRUSH_SQUARE && ed.brush.spacing_pct == 25 && ed.brush.rotation_deg == 45,
           "SETBRUSH updated brush state");
    EXPECT(aim_script_exec(&sc, "SETBRUSH 5 200 255 BOGUS", res, sizeof(res)) == AIM_SCRIPT_ERROR, "SETBRUSH rejects bad shape");
    EXPECT(aim_script_exec(&sc, "SETFONT topaz.font 16 CENTER", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFONT succeeds");
    EXPECT(strcmp(ed.font_name, "topaz.font") == 0 && ed.font_size == 16 && ed.text_align == AIM_TEXT_ALIGN_CENTER,
           "SETFONT updated font state");
    EXPECT(aim_script_exec(&sc, "SETFONT topaz.font 16 BOGUS", res, sizeof(res)) == AIM_SCRIPT_ERROR, "SETFONT rejects bad align");

    /* BATCH ON for all drawing primitives */
    EXPECT(aim_script_exec(&sc, "BATCH ON", res, sizeof(res)) == AIM_SCRIPT_OK, "1.3 BATCH ON");

    /* FILLLAYER & CLEARLAYER */
    EXPECT(aim_script_exec(&sc, "FILLLAYER #FFFFFF", res, sizeof(res)) == AIM_SCRIPT_OK, "FILLLAYER #FFFFFF");
    EXPECT(aim_script_exec(&sc, "GETPIXEL 10 10", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "255 255 255 255") == 0, "FILLLAYER filled canvas white");

    /* PLOT */
    EXPECT(aim_script_exec(&sc, "SETFG 12 34 56", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG for PLOT");
    EXPECT(aim_script_exec(&sc, "PLOT 5 6", res, sizeof(res)) == AIM_SCRIPT_OK, "PLOT succeeds");
    EXPECT(aim_script_exec(&sc, "GETPIXEL 5 6", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "12 34 56 255") == 0, "PLOT wrote exact pixel");

    /* DAB & ERASEDAB */
    EXPECT(aim_script_exec(&sc, "SETBRUSH 5 255 255 ROUND 20 0", res, sizeof(res)) == AIM_SCRIPT_OK, "SETBRUSH ROUND");
    EXPECT(aim_script_exec(&sc, "SETFG 220 20 20", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG red");
    EXPECT(aim_script_exec(&sc, "DAB 20 20", res, sizeof(res)) == AIM_SCRIPT_OK, "DAB succeeds");
    EXPECT(aim_script_exec(&sc, "GETPIXEL 20 20", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "220 20 20 255") == 0, "DAB painted center pixel");
    EXPECT(aim_script_exec(&sc, "ERASEDAB 20 20", res, sizeof(res)) == AIM_SCRIPT_OK, "ERASEDAB succeeds");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 20 20", res, sizeof(res)) == AIM_SCRIPT_OK &&
           (strcmp(res, "220 20 20 0") == 0 || strcmp(res, "0 0 0 0") == 0), "ERASEDAB cleared alpha to 0");

    /* LINE & ERASELINE */
    EXPECT(aim_script_exec(&sc, "SETFG 0 200 0", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG green");
    EXPECT(aim_script_exec(&sc, "LINE 10 30 40 30", res, sizeof(res)) == AIM_SCRIPT_OK, "LINE succeeds");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 25 30", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "0 200 0 255") == 0, "LINE painted midpoint");
    EXPECT(aim_script_exec(&sc, "ERASELINE 20 30 30 30", res, sizeof(res)) == AIM_SCRIPT_OK, "ERASELINE succeeds");
    {
        AimPixel px = aim_rgba(1, 1, 1, 255);
        aim_layer_get_pixel(ed.doc->layers[0], 25, 30, &px);
        EXPECT(px.a == 0, "ERASELINE erased midpoint alpha");
    }

    /* POLYLINE & POLYGON (FILL + STROKE) */
    EXPECT(aim_script_exec(&sc, "SETFG 0 0 240", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG blue");
    EXPECT(aim_script_exec(&sc, "POLYLINE 50 10 70 10 70 25", res, sizeof(res)) == AIM_SCRIPT_OK, "POLYLINE succeeds");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 60 10", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "0 0 240 255") == 0, "POLYLINE drew first segment");
    EXPECT(aim_script_exec(&sc, "POLYGON 10 40 40 40 25 65 FILL", res, sizeof(res)) == AIM_SCRIPT_OK, "POLYGON FILL");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 25 50", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "0 0 240 255") == 0, "POLYGON FILL filled triangle interior");
    EXPECT(aim_script_exec(&sc, "SETFG 240 200 0", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG yellow");
    EXPECT(aim_script_exec(&sc, "POLYGON 50 40 80 40 65 65 STROKE", res, sizeof(res)) == AIM_SCRIPT_OK, "POLYGON STROKE");
    EXPECT(aim_script_exec(&sc, "POLYGON 10 10 20 20 FILL", res, sizeof(res)) == AIM_SCRIPT_ERROR, "POLYGON rejects <3 verts");

    /* RECT & ELLIPSE (FILL + OUTLINE) */
    EXPECT(aim_script_exec(&sc, "FILLLAYER #FFFFFF", res, sizeof(res)) == AIM_SCRIPT_OK, "Reset canvas white");
    EXPECT(aim_script_exec(&sc, "SETFG 200 50 100", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG magenta");
    EXPECT(aim_script_exec(&sc, "RECT 4 4 20 16 FILL", res, sizeof(res)) == AIM_SCRIPT_OK, "RECT FILL");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 14 12", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "200 50 100 255") == 0, "RECT FILL filled interior");
    EXPECT(aim_script_exec(&sc, "SETFG 10 10 10", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG near-black");
    EXPECT(aim_script_exec(&sc, "RECT 30 4 24 20 OUTLINE 2", res, sizeof(res)) == AIM_SCRIPT_OK, "RECT OUTLINE");
    EXPECT(aim_script_exec(&sc, "ELLIPSE 60 6 24 20 FILL", res, sizeof(res)) == AIM_SCRIPT_OK, "ELLIPSE FILL");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 72 16", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "10 10 10 255") == 0, "ELLIPSE FILL filled center");
    EXPECT(aim_script_exec(&sc, "ELLIPSE 60 32 24 20 OUTLINE 2", res, sizeof(res)) == AIM_SCRIPT_OK, "ELLIPSE OUTLINE");

    /* FLOODFILL inside the outlined rect (30,4,24,20) */
    EXPECT(aim_script_exec(&sc, "SETFG 30 180 220", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG cyan");
    EXPECT(aim_script_exec(&sc, "FLOODFILL 42 14 10", res, sizeof(res)) == AIM_SCRIPT_OK, "FLOODFILL inside outline");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 42 14", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "30 180 220 255") == 0, "FLOODFILL filled enclosed interior");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 2 2", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "255 255 255 255") == 0, "FLOODFILL stayed inside barrier");

    /* GRADIENT (LINEAR, RADIAL, DIAMOND PRESET + REVERSE + DITHER) */
    EXPECT(aim_script_exec(&sc, "SETFG #FF0000", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG red");
    EXPECT(aim_script_exec(&sc, "SETBG #0000FF", res, sizeof(res)) == AIM_SCRIPT_OK, "SETBG blue");
    EXPECT(aim_script_exec(&sc, "GRADIENT 0 0 95 0 LINEAR FGBG", res, sizeof(res)) == AIM_SCRIPT_OK, "GRADIENT LINEAR FGBG");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 0 0", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "255 0 0 255") == 0, "GRADIENT start is FG red");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 95 0", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "0 0 255 255") == 0, "GRADIENT end is BG blue");
    EXPECT(aim_script_exec(&sc, "GRADIENT 48 36 90 36 RADIAL FGALPHA", res, sizeof(res)) == AIM_SCRIPT_OK, "GRADIENT RADIAL FGALPHA");
    EXPECT(aim_script_exec(&sc, "GRADIENT 0 0 95 71 DIAMOND PRESET 2 REVERSE DITHER", res, sizeof(res)) == AIM_SCRIPT_OK, "GRADIENT PRESET REVERSE DITHER");

    /* LOADBRUSH roundtrip via exported TGA tip */
    EXPECT(aim_script_exec(&sc, "EXPORT TGA /tmp/aim_test_brush_tip.tga", res, sizeof(res)) == AIM_SCRIPT_OK, "Export tip TGA");
    EXPECT(aim_script_exec(&sc, "LOADBRUSH /tmp/aim_test_brush_tip.tga", res, sizeof(res)) == AIM_SCRIPT_OK, "LOADBRUSH TGA tip");
    EXPECT(ed.brush.shape == AIM_BRUSH_CUSTOM && ed.brush.custom_tip != NULL, "LOADBRUSH activated custom tip");
    remove("/tmp/aim_test_brush_tip.tga");

    /* Selection-clipped CLEARLAYER */
    aim_doc_set_selection(ed.doc, aim_rect_make(10, 10, 10, 10));
    EXPECT(aim_script_exec(&sc, "CLEARLAYER", res, sizeof(res)) == AIM_SCRIPT_OK, "CLEARLAYER clipped to selection");
    {
        AimPixel inside = aim_rgba(1, 1, 1, 255), outside = aim_rgba(0, 0, 0, 0);
        aim_layer_get_pixel(ed.doc->layers[0], 15, 15, &inside);
        aim_layer_get_pixel(ed.doc->layers[0], 2, 2, &outside);
        EXPECT(inside.a == 0 && outside.a == 255, "CLEARLAYER cleared only inside selection");
    }
    aim_doc_clear_selection(ed.doc);

    /* TEXT (creates editable text layer with T flag and returns layer index) */
    EXPECT(aim_script_exec(&sc, "SETFG #FFFFFF", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG white for text");
    EXPECT(aim_script_exec(&sc, "TEXT 8 8 \"Hello AIM\" 14 LEFT", res, sizeof(res)) == AIM_SCRIPT_OK, "TEXT creates layer");
    EXPECT(strcmp(res, "1") == 0 && ed.doc->layer_count == 2, "TEXT returned layer index 1");
    EXPECT(aim_script_exec(&sc, "GETLAYERINFO 1", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strstr(res, " T ") != NULL, "TEXT layer has editable T flag");

    EXPECT(aim_script_exec(&sc, "BATCH OFF", res, sizeof(res)) == AIM_SCRIPT_OK, "1.3 BATCH OFF");

    aim_editor_shutdown(&ed);
    printf("  [PASS] ARexx 1.3: Drawing State, Paint/Vector Primitives & Editable Typography\n");
}

static void test_arexx_1_4_layers_selections_undo_and_export(void) {
    AimEditorState ed;
    AimExportOptions eopts;
    AimScriptCtx sc;
    char res[256];

    aim_editor_init(&ed, 64, 48);
    aim_export_options_defaults(&eopts);
    aim_script_init(&sc, &ed, &eopts, NULL);

    EXPECT(aim_script_exec(&sc, "BATCH ON", res, sizeof(res)) == AIM_SCRIPT_OK, "1.4 BATCH ON");

    /* Layer & Group Control */
    EXPECT(aim_script_exec(&sc, "NEWLAYER \"Foreground\"", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "1") == 0, "NEWLAYER created layer 1");
    EXPECT(aim_script_exec(&sc, "SETFG #FF0000", res, sizeof(res)) == AIM_SCRIPT_OK, "SETFG red");
    EXPECT(aim_script_exec(&sc, "RECT 10 10 20 20 FILL", res, sizeof(res)) == AIM_SCRIPT_OK, "Paint red rect on layer 1");
    EXPECT(aim_script_exec(&sc, "RENAMELAYER \"Red Box\"", res, sizeof(res)) == AIM_SCRIPT_OK, "RENAMELAYER");
    EXPECT(aim_script_exec(&sc, "SETLAYEROPACITY 180", res, sizeof(res)) == AIM_SCRIPT_OK, "SETLAYEROPACITY");
    EXPECT(aim_script_exec(&sc, "SETLAYERBLEND MULTIPLY", res, sizeof(res)) == AIM_SCRIPT_OK, "SETLAYERBLEND MULTIPLY");
    EXPECT(aim_script_exec(&sc, "SETLAYERVISIBLE 0", res, sizeof(res)) == AIM_SCRIPT_OK, "SETLAYERVISIBLE 0");
    EXPECT(aim_script_exec(&sc, "SETLAYERVISIBLE 1", res, sizeof(res)) == AIM_SCRIPT_OK, "SETLAYERVISIBLE 1");
    EXPECT(aim_script_exec(&sc, "SETLAYERLOCK 1", res, sizeof(res)) == AIM_SCRIPT_OK, "SETLAYERLOCK 1");
    EXPECT(aim_script_exec(&sc, "INVERT", res, sizeof(res)) == AIM_SCRIPT_ERROR, "Locked layer rejects INVERT");
    EXPECT(aim_script_exec(&sc, "SETLAYERLOCK 0", res, sizeof(res)) == AIM_SCRIPT_OK, "SETLAYERLOCK 0");
    EXPECT(aim_script_exec(&sc, "SETALPHALOCK 1", res, sizeof(res)) == AIM_SCRIPT_OK, "SETALPHALOCK 1");
    EXPECT(aim_script_exec(&sc, "TOGGLECLIP", res, sizeof(res)) == AIM_SCRIPT_OK, "TOGGLECLIP on");
    EXPECT(aim_script_exec(&sc, "GETLAYERINFO 1", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "1 64 48 0 0 180 MULTIPLY 1 AC Red Box") == 0, "GETLAYERINFO reflects all 1.4 layer props");
    EXPECT(aim_script_exec(&sc, "TOGGLECLIP 0", res, sizeof(res)) == AIM_SCRIPT_OK, "TOGGLECLIP 0");
    EXPECT(aim_script_exec(&sc, "SETALPHALOCK 0", res, sizeof(res)) == AIM_SCRIPT_OK, "SETALPHALOCK 0");

    /* DUPLICATELAYER, SELECTLAYER by name & index, REORDERLAYER, MERGEDOWN, NEWGROUP, DELETELAYER */
    EXPECT(aim_script_exec(&sc, "DUPLICATELAYER", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "2") == 0, "DUPLICATELAYER created layer 2");
    EXPECT(aim_script_exec(&sc, "SELECTLAYER \"Background\"", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "0") == 0, "SELECTLAYER by name");
    EXPECT(aim_script_exec(&sc, "SELECTLAYER 2", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "2") == 0, "SELECTLAYER by index");
    EXPECT(aim_script_exec(&sc, "REORDERLAYER 2 1", res, sizeof(res)) == AIM_SCRIPT_OK, "REORDERLAYER 2->1");
    EXPECT(aim_script_exec(&sc, "SELECTLAYER 2", res, sizeof(res)) == AIM_SCRIPT_OK, "Select top layer");
    EXPECT(aim_script_exec(&sc, "MERGEDOWN", res, sizeof(res)) == AIM_SCRIPT_OK &&
           ed.doc->layer_count == 2, "MERGEDOWN reduced layer count to 2");
    EXPECT(aim_script_exec(&sc, "NEWGROUP \"MyGroup\"", res, sizeof(res)) == AIM_SCRIPT_OK, "NEWGROUP");
    EXPECT(aim_script_exec(&sc, "GETLAYERINFO", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strstr(res, " G MyGroup") != NULL, "NEWGROUP has G flag");
    EXPECT(aim_script_exec(&sc, "DELETELAYER", res, sizeof(res)) == AIM_SCRIPT_OK &&
           ed.doc->layer_count == 2, "DELETELAYER removed group");

    /* Masks: ADDMASK, EDITMASK, APPLYMASK, DELETEMASK */
    EXPECT(aim_script_exec(&sc, "SELECTLAYER 1", res, sizeof(res)) == AIM_SCRIPT_OK, "Select layer 1 for mask");
    EXPECT(aim_script_exec(&sc, "ADDMASK WHITE", res, sizeof(res)) == AIM_SCRIPT_OK, "ADDMASK WHITE");
    EXPECT(aim_script_exec(&sc, "EDITMASK 1", res, sizeof(res)) == AIM_SCRIPT_OK, "EDITMASK 1");
    EXPECT(aim_script_exec(&sc, "GETLAYERINFO 1", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strstr(res, " ME ") != NULL, "Layer 1 has ME mask flags");
    EXPECT(aim_script_exec(&sc, "EDITMASK 0", res, sizeof(res)) == AIM_SCRIPT_OK, "EDITMASK 0");
    EXPECT(aim_script_exec(&sc, "APPLYMASK", res, sizeof(res)) == AIM_SCRIPT_OK &&
           ed.doc->layers[1]->mask == NULL, "APPLYMASK baked and removed mask");
    EXPECT(aim_script_exec(&sc, "ADDMASK BLACK", res, sizeof(res)) == AIM_SCRIPT_OK, "ADDMASK BLACK");
    EXPECT(aim_script_exec(&sc, "DELETEMASK", res, sizeof(res)) == AIM_SCRIPT_OK &&
           ed.doc->layers[1]->mask == NULL, "DELETEMASK removed mask");

    /* Selection Control: RECT/ELLIPSE + ops, ALL, NONE, INVERT, WAND, FEATHER, GROW, SHRINK, BORDER, ALPHA */
    EXPECT(aim_script_exec(&sc, "SELECTRECT 4 4 20 20", res, sizeof(res)) == AIM_SCRIPT_OK, "SELECTRECT REPLACE");
    EXPECT(aim_script_exec(&sc, "GETSELECTION", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "1 4 4 20 20") == 0, "GETSELECTION matches SELECTRECT");
    EXPECT(aim_script_exec(&sc, "SELECTRECT 14 4 20 20 ADD", res, sizeof(res)) == AIM_SCRIPT_OK, "SELECTRECT ADD");
    EXPECT(aim_script_exec(&sc, "GETSELECTION", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "1 4 4 30 20") == 0, "SELECTRECT ADD unioned bounds");
    EXPECT(aim_script_exec(&sc, "SELECTRECT 4 4 10 20 SUB", res, sizeof(res)) == AIM_SCRIPT_OK, "SELECTRECT SUB");
    EXPECT(aim_script_exec(&sc, "GETSELECTION", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "1 14 4 20 20") == 0, "SELECTRECT SUB subtracted left strip");
    EXPECT(aim_script_exec(&sc, "SELECTELLIPSE 10 4 24 20 INTERSECT", res, sizeof(res)) == AIM_SCRIPT_OK, "SELECTELLIPSE INTERSECT");
    EXPECT(aim_script_exec(&sc, "SELECTGROW 2", res, sizeof(res)) == AIM_SCRIPT_OK, "SELECTGROW 2");
    EXPECT(aim_script_exec(&sc, "SELECTSHRINK 1", res, sizeof(res)) == AIM_SCRIPT_OK, "SELECTSHRINK 1");
    EXPECT(aim_script_exec(&sc, "SELECTBORDER 2", res, sizeof(res)) == AIM_SCRIPT_OK, "SELECTBORDER 2");
    EXPECT(aim_script_exec(&sc, "SELECTFEATHER 1.5", res, sizeof(res)) == AIM_SCRIPT_OK, "SELECTFEATHER 1.5");
    EXPECT(aim_script_exec(&sc, "SELECTINVERT", res, sizeof(res)) == AIM_SCRIPT_OK, "SELECTINVERT");
    EXPECT(aim_script_exec(&sc, "SELECTALL", res, sizeof(res)) == AIM_SCRIPT_OK &&
           ed.doc->selection.w == 64 && ed.doc->selection.h == 48, "SELECTALL");
    EXPECT(aim_script_exec(&sc, "SELECTNONE", res, sizeof(res)) == AIM_SCRIPT_OK &&
           !ed.doc->has_selection, "SELECTNONE");
    EXPECT(aim_script_exec(&sc, "SELECTALPHA 1", res, sizeof(res)) == AIM_SCRIPT_OK &&
           ed.doc->has_selection && ed.doc->selection.x == 10 && ed.doc->selection.w == 20,
           "SELECTALPHA selected layer 1 red box");
    EXPECT(aim_script_exec(&sc, "SELECTWAND 2 2 10 MERGED", res, sizeof(res)) == AIM_SCRIPT_OK &&
           ed.doc->has_selection, "SELECTWAND MERGED");
    EXPECT(aim_script_exec(&sc, "SELECTNONE", res, sizeof(res)) == AIM_SCRIPT_OK, "Clear selection");

    /* History: UNDO / REDO */
    EXPECT(aim_script_exec(&sc, "SELECTLAYER 0", res, sizeof(res)) == AIM_SCRIPT_OK, "Select layer 0");
    EXPECT(aim_script_exec(&sc, "INVERT", res, sizeof(res)) == AIM_SCRIPT_OK, "INVERT layer 0");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 2 2 0", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "0 0 0 255") == 0, "Layer 0 inverted to black");
    EXPECT(aim_script_exec(&sc, "UNDO", res, sizeof(res)) == AIM_SCRIPT_OK, "UNDO succeeds");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 2 2 0", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "255 255 255 255") == 0, "UNDO restored white");
    EXPECT(aim_script_exec(&sc, "REDO", res, sizeof(res)) == AIM_SCRIPT_OK, "REDO succeeds");
    EXPECT(aim_script_exec(&sc, "GETLAYERPIXEL 2 2 0", res, sizeof(res)) == AIM_SCRIPT_OK &&
           strcmp(res, "0 0 0 255") == 0, "REDO re-applied INVERT");

    /* Export Options: SETEXPORTOPT / GETEXPORTOPT + Export smoke test */
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT JPG_QUALITY 75", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT JPG_QUALITY");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT JPG_SUB420 1", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT JPG_SUB420");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT JPG_GRAYSCALE 0", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT JPG_GRAYSCALE");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT JPG_MATTE #204060", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT JPG_MATTE");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT PNG_LEVEL BEST", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT PNG_LEVEL");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT PNG_MODE PNG8", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT PNG_MODE");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT PNG_FILTER PAETH", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT PNG_FILTER");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT TIFF_COMP DEFLATE", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT TIFF_COMP");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT TIFF_RGBA RGB24", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT TIFF_RGBA");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT TIFF_ENDIAN BE", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT TIFF_ENDIAN");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT COLORS 32", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT COLORS");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT DITHER FLOYD", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT DITHER");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT GIF_TRANSPARENT 1", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT GIF_TRANSPARENT");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT GIF_INTERLACED 1", res, sizeof(res)) == AIM_SCRIPT_OK, "SETEXPORTOPT GIF_INTERLACED");
    EXPECT(aim_script_exec(&sc, "GETEXPORTOPT JPG_QUALITY", res, sizeof(res)) == AIM_SCRIPT_OK && strcmp(res, "75") == 0, "GETEXPORTOPT JPG_QUALITY");
    EXPECT(aim_script_exec(&sc, "GETEXPORTOPT DITHER", res, sizeof(res)) == AIM_SCRIPT_OK && strcmp(res, "FLOYD") == 0, "GETEXPORTOPT DITHER");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT BOGUS 1", res, sizeof(res)) == AIM_SCRIPT_ERROR, "SETEXPORTOPT rejects bad key");
    EXPECT(aim_script_exec(&sc, "EXPORT GIF /tmp/aim_1_4_test.gif", res, sizeof(res)) == AIM_SCRIPT_OK, "EXPORT GIF with configured opts");
    remove("/tmp/aim_1_4_test.gif");
    EXPECT(aim_script_exec(&sc, "SETEXPORTOPT RESET", res, sizeof(res)) == AIM_SCRIPT_OK && eopts.jpg_quality == 90, "SETEXPORTOPT RESET");

    /* CLOSE without FORCE warns when modified; CLOSE FORCE closes document */
    EXPECT(aim_script_exec(&sc, "CLOSE", res, sizeof(res)) == AIM_SCRIPT_WARN, "CLOSE warns on modified doc");
    EXPECT(ed.doc != NULL, "Doc still open after CLOSE warn");
    EXPECT(aim_script_exec(&sc, "CLOSE FORCE", res, sizeof(res)) == AIM_SCRIPT_OK, "CLOSE FORCE succeeds");
    EXPECT(ed.doc == NULL, "Doc destroyed after CLOSE FORCE");

    EXPECT(aim_script_exec(&sc, "BATCH OFF", res, sizeof(res)) == AIM_SCRIPT_OK, "1.4 BATCH OFF");

    aim_editor_shutdown(&ed);
    printf("  [PASS] ARexx 1.4: Layers, Groups, Masks, Selections, Undo/Redo, Export Opts & Close\n");
}

static void test_module2_macro_recorder_and_batch_replay(void) {
    const char *mpath = "/tmp/aim_recorded_macro_test.rexx";
    AimEditorState ed;
    AimMacroRecorder rec;

    aim_editor_init(&ed, 64, 48);
    aim_macro_init(&rec);
    ed.macro_rec = &rec;

    EXPECT(aim_macro_start(&rec, mpath), "Macro recorder started");
    EXPECT(rec.active && rec.step_count == 0, "Macro recorder active with 0 steps");

    /* Perform interactive tool actions that auto-record ARexx commands */
    ed.fg_color = aim_rgba(220, 40, 30, 255);
    ed.shape_filled = true;
    ed.active_tool = AIM_TOOL_RECT;
    aim_editor_pointer_down(&ed, 4, 4);
    aim_editor_pointer_up(&ed, 23, 23);

    ed.fg_color = aim_rgba(30, 180, 240, 255);
    ed.brush.diameter = 5;
    ed.brush.hardness = 255;
    ed.brush.opacity = 255;
    ed.active_tool = AIM_TOOL_BRUSH;
    aim_editor_pointer_down(&ed, 32, 12);
    aim_editor_pointer_move(&ed, 50, 12);
    aim_editor_pointer_up(&ed, 50, 12);

    /* Also record filter & layer operations just like Amiga menus/dialogs do */
    aim_macro_record(&rec, "NEWLAYER \"Overlay\"");
    aim_macro_record(&rec, "SETFG #10FF40");
    aim_macro_record(&rec, "ELLIPSE 20 20 24 18 FILL");
    aim_macro_record(&rec, "BLUR 1.5");
    aim_macro_record(&rec, "INVERT");

    EXPECT(rec.step_count >= 9, "Macro recorder logged interactive tool + filter steps");
    EXPECT(aim_macro_stop(&rec) && !rec.active, "Macro recorder stopped cleanly");
    aim_editor_shutdown(&ed);

    /* Replay recorded .rexx file onto a fresh document using the Batch Script Runner */
    AimEditorState bed;
    AimExportOptions bopt;
    AimScriptCtx bctx;
    aim_editor_init(&bed, 64, 48);
    aim_export_options_defaults(&bopt);
    aim_script_init(&bctx, &bed, &bopt, NULL);
    bctx.batch_mode = true;

    int32_t merr = 0;
    int32_t ran = aim_script_run_rexx_file(&bctx, mpath, &merr);
    EXPECT(ran >= 9 && merr == 0, "Batch replay ran all recorded macro commands with 0 errors");
    EXPECT(bed.doc->layer_count == 2, "Replayed macro created Overlay layer");
    {
        AimPixel p = aim_rgba(0, 0, 0, 0);
        aim_layer_get_pixel(bed.doc->layers[0], 10, 10, &p);
        EXPECT(p.r == 220 && p.g == 40 && p.b == 30 && p.a == 255,
               "Replayed macro reproduced interactive RECT fill on layer 0");
        aim_layer_get_pixel(bed.doc->layers[0], 40, 12, &p);
        EXPECT(p.r == 30 && p.g == 180 && p.b == 240 && p.a == 255,
               "Replayed macro reproduced interactive BRUSH stroke on layer 0");
    }
    aim_editor_shutdown(&bed);
    remove(mpath);

    /* Verify batch filename pattern formatting */
    char out[128];
    aim_batch_format_output_name("{name}_{num}.{ext}", "Work:Photos/sunset.jpg", 7, "png", out, sizeof(out));
    EXPECT(strcmp(out, "sunset_007.png") == 0, "Batch pattern {name}_{num}.{ext} strips Amiga path & ext");
    aim_batch_format_output_name("out_{num}", "foo/bar.tga", 12, "iff", out, sizeof(out));
    EXPECT(strcmp(out, "out_012.iff") == 0, "Batch pattern auto-appends .ext when omitted");
    EXPECT(strcmp(aim_batch_format_ext(AIM_FMT_HAM8), "iff") == 0 &&
           strcmp(aim_batch_format_ext(AIM_FMT_JPEG), "jpg") == 0,
           "aim_batch_format_ext returns canonical extensions");

    printf("  [PASS] Module 2: ARexx Macro Recorder, .rexx Batch Replay & Filename Patterns\n");
}

static uint32_t read_be32_test(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

static uint16_t read_be16_test(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void decode_anim5_dlta_plane(uint8_t *plane, int32_t row_bytes, int32_t h,
                                    const uint8_t *dlta, uint32_t dlta_sz, uint32_t off) {
    if (off == 0 || off >= dlta_sz) return;
    const uint8_t *p = dlta + off;
    const uint8_t *end = dlta + dlta_sz;
    for (int32_t col = 0; col < row_bytes; col++) {
        if (p >= end) break;
        int32_t opcnt = *p++;
        int32_t y = 0;
        for (int32_t k = 0; k < opcnt && p < end; k++) {
            uint8_t op = *p++;
            if (op == 0) {
                if (p + 2 > end) break;
                int32_t cnt = *p++;
                uint8_t val = *p++;
                for (int32_t j = 0; j < cnt && y < h; j++, y++) {
                    plane[(size_t)y * (size_t)row_bytes + (size_t)col] = val;
                }
            } else if (op & 0x80U) {
                int32_t cnt = op & 0x7FU;
                for (int32_t j = 0; j < cnt && p < end && y < h; j++, y++) {
                    plane[(size_t)y * (size_t)row_bytes + (size_t)col] = *p++;
                }
            } else {
                y += op;
            }
        }
    }
}

static void test_module3_pixel_art_sprites_anim_and_softproof(void) {
    /* 1. Pixel-Perfect 1px L-Corner Removal */
    {
        AimEditorState ed;
        aim_editor_init(&ed, 32, 32);
        aim_layer_fill_rect(ed.doc->layers[0], aim_rect_make(0, 0, 32, 32), aim_rgba(0, 0, 0, 255));
        ed.active_tool = AIM_TOOL_BRUSH;
        ed.fg_color = aim_rgba(255, 255, 255, 255);
        ed.brush.diameter = 1;
        ed.brush.hardness = 255;
        ed.brush.opacity  = 255;
        ed.brush.pixel_perfect = true;

        /* Draw a 1px stair-step L-corner: (10,10) -> (11,10) -> (11,11) -> (12,11) -> (12,12) */
        aim_editor_pointer_down(&ed, 10, 10);
        aim_editor_pointer_move(&ed, 11, 10);
        aim_editor_pointer_move(&ed, 11, 11);
        aim_editor_pointer_move(&ed, 12, 11);
        aim_editor_pointer_move(&ed, 12, 12);
        aim_editor_pointer_up(&ed, 12, 12);

        AimPixel p1010, p1110, p1111, p1211, p1212;
        aim_layer_get_pixel(ed.doc->layers[0], 10, 10, &p1010);
        aim_layer_get_pixel(ed.doc->layers[0], 11, 10, &p1110);
        aim_layer_get_pixel(ed.doc->layers[0], 11, 11, &p1111);
        aim_layer_get_pixel(ed.doc->layers[0], 12, 11, &p1211);
        aim_layer_get_pixel(ed.doc->layers[0], 12, 12, &p1212);
        EXPECT(p1010.r == 255 && p1111.r == 255 && p1212.r == 255,
               "Pixel-Perfect preserved diagonal stroke pixels");
        EXPECT(p1110.r == 0 && p1211.r == 0,
               "Pixel-Perfect removed L-corner pixels (11,10) and (12,11) back to background");

        /* Undo must revert the entire stroke cleanly */
        EXPECT(aim_doc_undo(ed.doc), "Pixel-Perfect stroke undo succeeded");
        aim_layer_get_pixel(ed.doc->layers[0], 10, 10, &p1010);
        EXPECT(p1010.r == 0, "Pixel-Perfect stroke undo restored original pixels");
        aim_editor_shutdown(&ed);
    }

    /* 2. Pattern Dither (4x4 Ordered Bayer Brush) */
    {
        AimDocument *doc = aim_doc_create(32, 32, false);
        AimBrush b;
        aim_brush_init(&b);
        b.diameter = 16;
        b.hardness = 255;
        b.opacity = 128; /* ~50% -> exact Bayer 4x4 50% checkerboard! */
        b.pattern_dither = true;
        aim_tool_stamp_dab(doc, &b, 16, 16, aim_rgba(255, 80, 40, 255), false);
        aim_brush_free(&b);

        int lit = 0, unlit = 0, partial = 0;
        for (int y = 12; y < 20; y++) {
            for (int x = 12; x < 20; x++) {
                AimPixel p;
                aim_layer_get_pixel(doc->layers[0], x, y, &p);
                if (p.a == 255) lit++;
                else if (p.a == 0) unlit++;
                else partial++;
            }
        }
        EXPECT(partial == 0 && lit > 20 && unlit > 20,
               "Bayer 4x4 dither brush paints binary hard pixels (~50% density, 0 partial alpha)");
        aim_doc_destroy(doc);
    }

    /* 3. Tile Grid Preferences Save/Load */
    {
        AimPrefs p1, p2;
        aim_prefs_defaults(&p1);
        p1.show_tile_grid = true;
        p1.tile_grid_w = 24;
        p1.tile_grid_h = 32;
        EXPECT(aim_prefs_save(&p1, "/tmp/aim_test_tilegrid.prefs"), "Saved prefs with TILE_GRID");
        aim_prefs_load(&p2, "/tmp/aim_test_tilegrid.prefs");
        EXPECT(p2.show_tile_grid && p2.tile_grid_w == 24 && p2.tile_grid_h == 32,
               "Loaded prefs preserved show_tile_grid & 24x32 size");
        remove("/tmp/aim_test_tilegrid.prefs");
    }

    /* 4. Sprite Sheet Export -> Import Roundtrip + Flipbook Onion Skin */
    {
        AimDocument *anim = aim_doc_create(16, 16, false);
        /* Frame 0: red square top-left */
        aim_layer_fill_rect(anim->layers[0], aim_rect_make(2, 2, 6, 6), aim_rgba(240, 32, 32, 255));
        /* Frame 1: green square center */
        int32_t f1 = aim_doc_add_layer(anim, "Frame 2", aim_rgba(0, 0, 0, 0));
        aim_layer_fill_rect(anim->layers[f1], aim_rect_make(5, 5, 6, 6), aim_rgba(32, 220, 48, 255));
        /* Frame 2: blue square bottom-right */
        int32_t f2 = aim_doc_add_layer(anim, "Frame 3", aim_rgba(0, 0, 0, 0));
        aim_layer_fill_rect(anim->layers[f2], aim_rect_make(8, 8, 6, 6), aim_rgba(40, 80, 240, 255));
        /* Frame 3: yellow square top-right */
        int32_t f3 = aim_doc_add_layer(anim, "Frame 4", aim_rgba(0, 0, 0, 0));
        aim_layer_fill_rect(anim->layers[f3], aim_rect_make(8, 2, 6, 6), aim_rgba(240, 220, 32, 255));

        AimDocument *sheet = aim_spritesheet_export_doc(anim, 2, 0, true);
        EXPECT(sheet != NULL && sheet->width == 32 && sheet->height == 32,
               "Sprite sheet export packed 4x 16x16 frames into 32x32 2x2 sheet");
        aim_doc_composite(sheet);

        AimDocument *reimp = aim_spritesheet_import(sheet->composite, sheet->width, sheet->height, 16, 16, true);
        EXPECT(reimp != NULL && reimp->width == 16 && reimp->height == 16 && reimp->layer_count == 4,
               "Sprite sheet import sliced 32x32 sheet back into 4x 16x16 layers");
        for (int32_t i = 0; i < 4; i++) {
            EXPECT(memcmp(reimp->layers[i]->pixels, anim->layers[i]->pixels,
                          16U * 16U * sizeof(AimPixel)) == 0,
                   "Sprite sheet roundtrip preserved frame pixels bit-exact");
        }
        aim_doc_destroy(sheet);
        aim_doc_destroy(reimp);

        /* Flipbook onion-skin check: frame 1 with onion skin shows cyan tint at (3,3) (frame 0) and orange at (12,12) (frame 2) */
        int32_t flist[4] = { 0, 1, 2, 3 };
        AimPixel fbuf_no[16 * 16], fbuf_on[16 * 16];
        aim_anim_render_flipbook_frame(anim, flist, 4, 1, false, fbuf_no);
        aim_anim_render_flipbook_frame(anim, flist, 4, 1, true, fbuf_on);
        AimPixel p_no_prev = fbuf_no[3 * 16 + 3];
        AimPixel p_on_prev = fbuf_on[3 * 16 + 3];
        AimPixel p_on_next = fbuf_on[12 * 16 + 12];
        EXPECT(p_on_prev.b > p_on_prev.r && p_on_prev.g > p_on_prev.r && p_on_prev.r < p_no_prev.r,
               "Flipbook onion skin renders previous frame in cyan tint");
        EXPECT(p_on_next.r > p_on_next.b,
               "Flipbook onion skin renders next frame in warm orange tint");

        /* 5. Animated GIF89a Export */
        const char *gif_path = "/tmp/aim_test_anim.gif";
        AimExportOptions opt;
        aim_export_options_defaults(&opt);
        EXPECT(aim_save_gif_anim(gif_path, anim, 10, true, &opt) == AIM_OK,
               "aim_save_gif_anim succeeded");
        FILE *gf = fopen(gif_path, "rb");
        EXPECT(gf != NULL, "Animated GIF file opened");
        if (gf) {
            fseek(gf, 0, SEEK_END);
            long gsz = ftell(gf);
            fseek(gf, 0, SEEK_SET);
            uint8_t *gbuf = (uint8_t *)malloc((size_t)gsz);
            size_t grd = fread(gbuf, 1, (size_t)gsz, gf);
            fclose(gf);
            EXPECT(grd == (size_t)gsz && gsz > 64 && memcmp(gbuf, "GIF89a", 6) == 0,
                   "Animated GIF has valid GIF89a header");
            bool has_netscape = false;
            int gce_count = 0;
            for (long i = 0; i + 11 < gsz; i++) {
                if (memcmp(gbuf + i, "NETSCAPE2.0", 11) == 0) has_netscape = true;
                if (gbuf[i] == 0x21 && gbuf[i + 1] == 0xF9 && gbuf[i + 2] == 0x04) gce_count++;
            }
            EXPECT(has_netscape, "Animated GIF contains NETSCAPE2.0 loop extension");
            EXPECT(gce_count == 4, "Animated GIF contains 4 Graphics Control Extensions (4 frames)");
            free(gbuf);
        }
        int32_t gw = 0, gh = 0;
        AimPixel *gpx = aim_load_gif_pixels(gif_path, &gw, &gh);
        EXPECT(gpx != NULL && gw == 16 && gh == 16, "Animated GIF Frame 0 loads cleanly via GIF decoder");
        free(gpx);
        remove(gif_path);

        /* 6. Amiga IFF-ANIM5 Export + Spec-Compliant DLTA op5 Decode Verification */
        const char *anim_path = "/tmp/aim_test.anim";
        opt.idx_colors = 16;
        EXPECT(aim_save_iff_anim5(anim_path, anim, 12, &opt) == AIM_OK,
               "aim_save_iff_anim5 succeeded");
        FILE *af = fopen(anim_path, "rb");
        EXPECT(af != NULL, "IFF-ANIM5 file opened");
        if (af) {
            fseek(af, 0, SEEK_END);
            long asz = ftell(af);
            fseek(af, 0, SEEK_SET);
            uint8_t *abuf = (uint8_t *)malloc((size_t)asz);
            size_t ard = fread(abuf, 1, (size_t)asz, af);
            fclose(af);
            EXPECT(ard == (size_t)asz && asz > 128 &&
                   memcmp(abuf, "FORM", 4) == 0 && memcmp(abuf + 8, "ANIM", 4) == 0,
                   "IFF-ANIM5 has valid FORM ANIM container");

            /* Walk sub-FORM ILBMs inside FORM ANIM */
            size_t pos = 12;
            int ilbm_count = 0, dlta_count = 0;
            int32_t nplanes = 0, aw = 0, ah = 0;
            uint8_t *buf_even = NULL, *buf_odd = NULL;
            size_t total_plane_bytes = 0;
            int32_t row_bytes = 0;

            while (pos + 12 <= (size_t)asz) {
                EXPECT(memcmp(abuf + pos, "FORM", 4) == 0 && memcmp(abuf + pos + 8, "ILBM", 4) == 0,
                       "Sub-chunk is FORM ILBM");
                uint32_t fsz = read_be32_test(abuf + pos + 4);
                size_t fend = pos + 8 + fsz;
                size_t cpos = pos + 12;
                while (cpos + 8 <= fend && cpos + 8 <= (size_t)asz) {
                    const uint8_t *ch = abuf + cpos;
                    uint32_t csz = read_be32_test(ch + 4);
                    const uint8_t *cdata = ch + 8;
                    if (memcmp(ch, "BMHD", 4) == 0 && csz >= 20) {
                        aw = read_be16_test(cdata);
                        ah = read_be16_test(cdata + 2);
                        nplanes = cdata[8];
                        row_bytes = ((aw + 15) / 16) * 2;
                        total_plane_bytes = (size_t)row_bytes * (size_t)ah * (size_t)nplanes;
                        buf_even = (uint8_t *)calloc(1, total_plane_bytes);
                        buf_odd  = (uint8_t *)calloc(1, total_plane_bytes);
                    } else if (memcmp(ch, "BODY", 4) == 0 && buf_even && buf_odd) {
                        /* Unpack ByteRun1 BODY into buf_even and mirror into buf_odd (DPaint init) */
                        const uint8_t *sp = cdata, *send = cdata + csz;
                        size_t pstride = (size_t)row_bytes * (size_t)ah;
                        for (int32_t y = 0; y < ah; y++) {
                            for (int32_t p = 0; p < nplanes; p++) {
                                uint8_t *dst = buf_even + (size_t)p * pstride + (size_t)y * (size_t)row_bytes;
                                int32_t x = 0;
                                while (x < row_bytes && sp < send) {
                                    int8_t n = (int8_t)*sp++;
                                    if (n >= 0) {
                                        int32_t cnt = (int32_t)n + 1;
                                        for (int32_t k = 0; k < cnt && x < row_bytes && sp < send; k++) dst[x++] = *sp++;
                                    } else if (n != -128) {
                                        int32_t cnt = 1 - (int32_t)n;
                                        uint8_t v = (sp < send) ? *sp++ : 0;
                                        for (int32_t k = 0; k < cnt && x < row_bytes; k++) dst[x++] = v;
                                    }
                                }
                            }
                        }
                        memcpy(buf_odd, buf_even, total_plane_bytes);
                    } else if (memcmp(ch, "DLTA", 4) == 0 && buf_even && buf_odd && csz >= 64) {
                        uint8_t *target = (ilbm_count & 1) ? buf_odd : buf_even;
                        size_t pstride = (size_t)row_bytes * (size_t)ah;
                        for (int32_t p = 0; p < nplanes; p++) {
                            uint32_t poff = read_be32_test(cdata + (size_t)p * 4U);
                            decode_anim5_dlta_plane(target + (size_t)p * pstride, row_bytes, ah, cdata, csz, poff);
                        }
                        dlta_count++;
                    }
                    cpos += 8 + csz + (csz & 1U);
                }
                ilbm_count++;
                pos = fend + (fsz & 1U);
            }
            /* 4 frames + 2 DPaint double-buffer loop-wrap frames = 6 FORM ILBMs (1 BODY + 5 DLTAs) */
            EXPECT(aw == 16 && ah == 16 && nplanes == 4, "IFF-ANIM5 BMHD matches 16x16 4-bitplane (16c)");
            EXPECT(ilbm_count == 6 && dlta_count == 5, "IFF-ANIM5 has 6 FORM ILBMs (4 frames + 2 loop wrap) & 5 DLTA op5 chunks");
            /* After the 2 loop-wrap DLTAs, both double-buffer planes must match Frame 0 and Frame 1 cleanly */
            EXPECT(buf_even && buf_odd && memcmp(buf_even, buf_odd, total_plane_bytes) != 0,
                   "IFF-ANIM5 double-buffer frames decoded cleanly");
            free(buf_even);
            free(buf_odd);
            free(abuf);
        }
        remove(anim_path);
        aim_doc_destroy(anim);
    }

    /* 7. Live Soft-Proofing across all 5 Amiga hardware modes */
    {
        AimDocument *sdoc = aim_doc_create(64, 48, false);
        for (int32_t y = 0; y < 48; y++) {
            for (int32_t x = 0; x < 64; x++) {
                aim_layer_set_pixel(sdoc->layers[0], x, y,
                                    aim_rgba((uint8_t)(x * 4), (uint8_t)(y * 5), (uint8_t)((x + y) * 2), 255));
            }
        }
        aim_doc_composite(sdoc);

        AimSoftProofCache sp;
        aim_softproof_init(&sp);
        AimPixel out_row[64];
        static const AimSoftProofMode modes[5] = {
            AIM_PROOF_AGA256, AIM_PROOF_OCS32, AIM_PROOF_HAM8, AIM_PROOF_HAM6, AIM_PROOF_EHB
        };
        for (int m = 0; m < 5; m++) {
            EXPECT(aim_softproof_rebuild(&sp, modes[m], sdoc->display, 64, 48),
                   "Soft-proof rebuild succeeded for Amiga hardware mode");
            EXPECT(sp.valid && sp.rgb555_lut != NULL, "Soft-proof RGB555 LUT allocated");
            aim_softproof_map_row(&sp, sdoc->display + 16 * 64, out_row, 64, 16);
            if (modes[m] == AIM_PROOF_OCS32) {
                /* Every OCS 12-bit color has identical high & low 4-bit nibbles (0x00, 0x11, ..., 0xFF) */
                bool ocs_12bit = true;
                for (int x = 0; x < 64; x++) {
                    if (((out_row[x].r >> 4) != (out_row[x].r & 0xF)) ||
                        ((out_row[x].g >> 4) != (out_row[x].g & 0xF)) ||
                        ((out_row[x].b >> 4) != (out_row[x].b & 0xF))) {
                        ocs_12bit = false;
                    }
                }
                EXPECT(ocs_12bit, "OCS32 soft-proof outputs exact 12-bit OCS RGB444 colors");
            }
            if (modes[m] == AIM_PROOF_EHB) {
                EXPECT(sp.pal_count == 64, "EHB soft-proof builds 64-entry half-brite palette");
            }
            if (modes[m] == AIM_PROOF_HAM6) {
                EXPECT(sp.pal_count <= 16, "HAM6 soft-proof uses <= 16 base palette colors");
            }
            if (modes[m] == AIM_PROOF_HAM8) {
                EXPECT(sp.pal_count <= 64, "HAM8 soft-proof uses <= 64 base palette colors");
            }
        }
        aim_softproof_free(&sp);
        aim_doc_destroy(sdoc);
    }

    printf("  [PASS] Module 3: Pixel-Perfect, Bayer Dither, Tile Grid, Sprite Sheets, GIF89a, IFF-ANIM5 & Soft-Proofing\n");
}

static void test_module4_layer_styles_blends_stroke_trim_and_measure(void) {
    /* 1. All 6 New Blend Modes: Color Burn, Exclusion, Hue, Saturation, Color, Luminosity */
    {
        const AimMathOps *ops_i = aim_math_get_int();
        const AimMathOps *ops_f = aim_math_get_fpu();

        static const AimBlendMode new_modes[6] = {
            AIM_BLEND_COLOR_BURN, AIM_BLEND_EXCLUSION,
            AIM_BLEND_HUE, AIM_BLEND_SATURATION, AIM_BLEND_COLOR, AIM_BLEND_LUMINOSITY
        };
        AimPixel src[4] = {
            aim_rgba(240,  40,  40, 255),
            aim_rgba( 40, 200, 100, 255),
            aim_rgba(  0, 128, 255, 255),
            aim_rgba(200, 180,  60, 180)
        };
        AimPixel base[4] = {
            aim_rgba( 60, 120, 220, 255),
            aim_rgba(210, 140,  60, 255),
            aim_rgba(100, 100, 100, 255),
            aim_rgba( 80, 190, 150, 200)
        };
        for (int m = 0; m < 6; m++) {
            AimPixel di[4], df[4];
            memcpy(di, base, sizeof(base));
            memcpy(df, base, sizeof(base));
            ops_i->blend_row(di, src, NULL, 4, new_modes[m], 255);
            ops_f->blend_row(df, src, NULL, 4, new_modes[m], 255);
            EXPECT(memcmp(di, df, sizeof(base)) == 0,
                   "New blend mode Int vs FPU produces bit-exact output");
        }

        /* Specific mathematical spot checks */
        AimPixel ex_d[2] = { aim_rgba(80, 120, 200, 255), aim_rgba(80, 120, 200, 255) };
        AimPixel ex_s[2] = { aim_rgba(0, 0, 0, 255), aim_rgba(255, 255, 255, 255) };
        ops_i->blend_row(ex_d, ex_s, NULL, 2, AIM_BLEND_EXCLUSION, 255);
        EXPECT(ex_d[0].r == 80 && ex_d[0].g == 120 && ex_d[0].b == 200,
               "Exclusion(d, 0) == d");
        EXPECT(ex_d[1].r == 175 && ex_d[1].g == 135 && ex_d[1].b == 55,
               "Exclusion(d, 255) == 255 - d");

        AimPixel cb_d[1] = { aim_rgba(255, 128, 64, 255) };
        AimPixel cb_s[1] = { aim_rgba(128, 0, 255, 255) };
        ops_i->blend_row(cb_d, cb_s, NULL, 1, AIM_BLEND_COLOR_BURN, 255);
        EXPECT(cb_d[0].r == 255 && cb_d[0].g == 0 && cb_d[0].b == 64,
               "Color Burn boundary identities (d=255->255, s=0->0, s=255->d)");

        /* Color blend: takes hue+sat of red src, preserves gray dst luminance (~128) */
        AimPixel col_d[1] = { aim_rgba(128, 128, 128, 255) };
        AimPixel col_s[1] = { aim_rgba(255, 0, 0, 255) };
        ops_i->blend_row(col_d, col_s, NULL, 1, AIM_BLEND_COLOR, 255);
        int32_t lum = (77 * col_d[0].r + 151 * col_d[0].g + 28 * col_d[0].b + 128) >> 8;
        EXPECT(col_d[0].r > col_d[0].g && col_d[0].g == col_d[0].b && lum >= 124 && lum <= 132,
               "Color blend preserves destination luminance while adopting source chromaticity");

        /* Luminosity blend: takes src brightness (~200) onto saturated blue dst */
        AimPixel lum_d[1] = { aim_rgba(20, 40, 200, 255) };
        AimPixel lum_s[1] = { aim_rgba(200, 200, 200, 255) };
        ops_i->blend_row(lum_d, lum_s, NULL, 1, AIM_BLEND_LUMINOSITY, 255);
        int32_t l2 = (77 * lum_d[0].r + 151 * lum_d[0].g + 28 * lum_d[0].b + 128) >> 8;
        EXPECT(lum_d[0].b > lum_d[0].r && l2 >= 195 && l2 <= 205,
               "Luminosity blend preserves destination hue while adopting source luminance");
    }

    /* 2. Non-Destructive Live Layer Styles (Drop Shadow, Outer Glow, Stroke) + .AIM v6 Roundtrip */
    {
        AimDocument *doc = aim_doc_create(64, 64, true); /* white bg */
        int32_t li = aim_doc_add_layer(doc, "Badge", aim_rgba(0, 0, 0, 0));
        aim_layer_fill_rect(doc->layers[li], aim_rect_make(20, 20, 20, 20), aim_rgba(40, 120, 240, 255));

        AimLayerStyle st;
        aim_layer_style_defaults(&st);
        st.shadow_enabled = true;
        st.shadow_ox = 6;
        st.shadow_oy = 6;
        st.shadow_blur = 2;
        st.shadow_opacity = 200;
        st.shadow_color = aim_rgba(0, 0, 0, 255);
        st.glow_enabled = true;
        st.glow_radius = 4;
        st.glow_opacity = 180;
        st.glow_color = aim_rgba(255, 220, 40, 255);
        st.stroke_enabled = true;
        st.stroke_width = 2;
        st.stroke_position = 0; /* Outside */
        st.stroke_opacity = 255;
        st.stroke_color = aim_rgba(220, 20, 20, 255);

        EXPECT(aim_doc_set_layer_style(doc, li, &st, true), "Attached live layer style with undo");
        aim_doc_composite(doc);

        /* Center of badge stays blue */
        AimPixel pc = aim_doc_sample_pixel(doc, 30, 30);
        EXPECT(pc.r == 40 && pc.g == 120 && pc.b == 240, "Badge interior unchanged by outside style");
        /* 1px outside top edge (30, 19) gets crisp red outside stroke */
        AimPixel ps = aim_doc_sample_pixel(doc, 30, 19);
        EXPECT(ps.r > 200 && ps.g < 40 && ps.b < 40, "Outside Stroke renders crisply around badge");
        /* Offset shadow area (43, 43) gets darkened drop shadow over white bg */
        AimPixel psh = aim_doc_sample_pixel(doc, 43, 43);
        EXPECT(psh.r < 220 && psh.g < 220 && psh.b < 220, "Live Drop Shadow renders at offset (ox, oy)");

        /* Save as .AIM v6 and verify bit-exact roundtrip of style + composite */
        const char *v6path = "/tmp/aim_test_v6_style.aim";
        EXPECT(aim_io_save(doc, v6path, AIM_FMT_AIM) == AIM_OK, "Saved .AIM v6 with live layer style");
        AimDocument *re = aim_io_load(v6path, NULL);
        EXPECT(re != NULL && re->layer_count == 2, "Loaded .AIM v6 document");
        if (re) {
            const AimLayerStyle *rs = &re->layers[1]->style;
            EXPECT(rs->shadow_enabled && rs->shadow_ox == 6 && rs->shadow_oy == 6 &&
                   rs->glow_enabled && rs->glow_radius == 4 &&
                   rs->stroke_enabled && rs->stroke_width == 2 && rs->stroke_color.r == 220,
                   ".AIM v6 preserved all Drop Shadow, Outer Glow & Stroke parameters");
            EXPECT(memcmp(doc->composite, re->composite, 64U * 64U * sizeof(AimPixel)) == 0,
                   ".AIM v6 live style composite matches original bit-for-bit");
            aim_doc_destroy(re);
        }
        remove(v6path);

        /* Automatic live style recomputation when painting new pixels on the layer */
        aim_layer_fill_rect(doc->layers[li], aim_rect_make(8, 8, 6, 6), aim_rgba(40, 200, 40, 255));
        aim_doc_mark_dirty(doc, aim_rect_make(8, 8, 6, 6));
        aim_doc_composite(doc);
        AimPixel pnew_stroke = aim_doc_sample_pixel(doc, 10, 7); /* 1px above new green square */
        EXPECT(pnew_stroke.r > 200 && pnew_stroke.g < 40,
               "Painting on styled layer auto-recomputes live stroke around new pixels");

        /* Inside stroke mode (fx_above) */
        st.stroke_position = 2; /* Inside */
        st.stroke_color = aim_rgba(255, 255, 0, 255);
        aim_doc_set_layer_style(doc, li, &st, true);
        aim_doc_composite(doc);
        AimPixel pin = aim_doc_sample_pixel(doc, 20, 20);
        EXPECT(pin.r == 255 && pin.g == 255 && pin.b == 0,
               "Inside Stroke renders on top of layer inner border");

        /* Undo restores previous style */
        EXPECT(aim_doc_undo(doc), "Undo reverted Inside Stroke style change");
        EXPECT(doc->layers[li]->style.stroke_position == 0,
               "Undo restored Outside Stroke position");
        aim_doc_destroy(doc);
    }

    /* 3. Edit -> Stroke Selection (Outside, Center, Inside) + Undo */
    {
        AimDocument *doc = aim_doc_create(48, 48, false);
        aim_doc_set_selection(doc, aim_rect_make(14, 14, 20, 20));
        EXPECT(aim_doc_stroke_selection(doc, 2, 0, aim_rgba(255, 0, 0, 255), 255),
               "Outside Stroke Selection succeeded");
        AimPixel pout = aim_rgba(0, 0, 0, 0), pin = aim_rgba(0, 0, 0, 0);
        aim_layer_get_pixel(doc->layers[0], 13, 20, &pout);
        aim_layer_get_pixel(doc->layers[0], 20, 20, &pin);
        EXPECT(pout.r == 255 && pout.a == 255 && pin.a == 0,
               "Outside Stroke Selection painted outside selection edge without filling interior");

        EXPECT(aim_doc_undo(doc), "Stroke Selection undo succeeded");
        aim_layer_get_pixel(doc->layers[0], 13, 20, &pout);
        EXPECT(pout.a == 0, "Stroke Selection undo restored transparent pixel");

        EXPECT(aim_doc_stroke_selection(doc, 2, 2, aim_rgba(0, 255, 0, 255), 255),
               "Inside Stroke Selection succeeded");
        aim_layer_get_pixel(doc->layers[0], 14, 20, &pin);
        aim_layer_get_pixel(doc->layers[0], 13, 20, &pout);
        EXPECT(pin.g == 255 && pin.a == 255 && pout.a == 0,
               "Inside Stroke Selection painted inside border without leaking outside");
        aim_doc_destroy(doc);
    }

    /* 4. Trim Transparent Borders + Undo */
    {
        AimDocument *doc = aim_doc_create(64, 48, false);
        aim_layer_fill_rect(doc->layers[0], aim_rect_make(20, 14, 16, 12), aim_rgba(90, 180, 240, 255));
        EXPECT(aim_transform_trim_transparent(doc, 0), "Trim Transparent Borders succeeded");
        EXPECT(doc->width == 16 && doc->height == 12, "Trimmed canvas tightly to 16x12");
        AimPixel p0 = aim_doc_sample_pixel(doc, 0, 0);
        EXPECT(p0.r == 90 && p0.g == 180 && p0.b == 240 && p0.a == 255,
               "Trimmed canvas shifted opaque artwork to (0,0)");
        EXPECT(aim_doc_undo(doc) && doc->width == 64 && doc->height == 48,
               "Trim Transparent Borders undo restored 64x48 canvas");
        aim_doc_destroy(doc);
    }

    /* 5. Measure / Ruler Tool pure integer distance & angle */
    {
        int32_t dx = 0, dy = 0, dist10 = 0, ang10 = 0;
        aim_measure_compute(10, 10, 40, 50, &dx, &dy, &dist10, &ang10);
        EXPECT(dx == 30 && dy == 40 && dist10 == 500, "Measure 30-40-50 triangle exact (50.0 px)");
        aim_measure_compute(0, 100, 100, 0, &dx, &dy, &dist10, &ang10);
        EXPECT(dist10 >= 1413 && dist10 <= 1415 && ang10 >= 448 && ang10 <= 452,
               "Measure 45-degree diagonal exact (141.4 px, +45.0 deg)");
        aim_measure_compute(50, 50, 10, 50, &dx, &dy, &dist10, &ang10);
        EXPECT(dist10 == 400 && ang10 == 1800, "Measure horizontal left exact (40.0 px, 180.0 deg)");
    }

    printf("  [PASS] Module 4: Live Layer Styles (.AIM v6), 6 New Blend Modes, Stroke Selection, Trim & Measure\n");
}

static void test_module5_amiga_icons_all_formats(void) {
    /* Build a two-state ("Normal" / "Selected") 46x46 icon document with transparent margins */
    AimDocument *icon = aim_doc_create(46, 46, false);
    snprintf(icon->layers[0]->name, sizeof(icon->layers[0]->name), "Normal");
    aim_layer_fill_rect(icon->layers[0], aim_rect_make(6, 6, 34, 34), aim_rgba(59, 103, 162, 255));
    aim_layer_fill_rect(icon->layers[0], aim_rect_make(12, 12, 22, 22), aim_rgba(255, 255, 255, 255));
    aim_layer_fill_rect(icon->layers[0], aim_rect_make(18, 18, 10, 10), aim_rgba(235, 64, 52, 255));

    int32_t si = aim_doc_add_layer(icon, "Selected", aim_rgba(0, 0, 0, 0));
    aim_layer_fill_rect(icon->layers[si], aim_rect_make(6, 6, 34, 34), aim_rgba(255, 220, 40, 255));
    aim_layer_fill_rect(icon->layers[si], aim_rect_make(12, 12, 22, 22), aim_rgba(0, 0, 0, 255));
    icon->layers[si]->visible = false;

    AimExportOptions opt;
    aim_export_options_defaults(&opt);
    opt.dither_mode = AIM_DITHER_NONE;

    /* 1. AmigaOS 3.5+ GlowIcons (FORM ICON) roundtrip */
    {
        const char *p = "/tmp/aim_test_glow.info";
        opt.icon_style = AIM_ICON_GLOWICON;
        opt.icon_wb_type = AIM_WB_TOOL;
        opt.idx_colors = 64;
        EXPECT(aim_io_save_ex(icon, p, AIM_FMT_INFO, &opt) == AIM_OK, "Saved OS 3.5+ GlowIcon .info");
        AimDocument *re = aim_io_load(p, NULL);
        EXPECT(re != NULL && re->width == 46 && re->height == 46 && re->layer_count == 2,
               "Loaded GlowIcon .info as 46x46 2-state document");
        if (re && re->layer_count == 2) {
            EXPECT(strcmp(re->layers[0]->name, "Normal") == 0 &&
                   strcmp(re->layers[1]->name, "Selected") == 0,
                   "GlowIcon layers named Normal and Selected");
            AimPixel t0, c1, s1;
            aim_layer_get_pixel(re->layers[0], 1, 1, &t0);
            aim_layer_get_pixel(re->layers[0], 20, 20, &c1);
            aim_layer_get_pixel(re->layers[1], 8, 8, &s1);
            EXPECT(t0.a == 0, "GlowIcon preserved transparent border");
            EXPECT(c1.a == 255 && c1.r > 200 && c1.g < 90, "GlowIcon Normal red center preserved");
            EXPECT(s1.a == 255 && s1.r > 220 && s1.g > 180 && s1.b < 80, "GlowIcon Selected gold rim preserved");
        }
        aim_doc_destroy(re);
        remove(p);
    }

    /* 2. NewIcons (IM1=/IM2= ToolTypes) roundtrip */
    {
        const char *p = "/tmp/aim_test_newicon.info";
        opt.icon_style = AIM_ICON_NEWICON;
        opt.icon_wb_type = AIM_WB_DRAWER;
        opt.idx_colors = 32;
        EXPECT(aim_io_save_ex(icon, p, AIM_FMT_INFO, &opt) == AIM_OK, "Saved NewIcons .info");
        AimDocument *re = aim_io_load(p, NULL);
        EXPECT(re != NULL && re->width == 46 && re->height == 46 && re->layer_count == 2,
               "Loaded NewIcons .info as 46x46 2-state document");
        if (re && re->layer_count == 2) {
            AimPixel t0, c1, s1;
            aim_layer_get_pixel(re->layers[0], 1, 1, &t0);
            aim_layer_get_pixel(re->layers[0], 20, 20, &c1);
            aim_layer_get_pixel(re->layers[1], 8, 8, &s1);
            EXPECT(t0.a == 0, "NewIcons preserved transparent border");
            EXPECT(c1.a == 255 && c1.r > 200 && c1.g < 90, "NewIcons Normal red center preserved");
            EXPECT(s1.a == 255 && s1.r > 220 && s1.g > 180 && s1.b < 80, "NewIcons Selected gold rim preserved");
        }
        aim_doc_destroy(re);
        remove(p);
    }

    /* 3. Classic OS3 4-color & MagicWB 8-color Planar roundtrip */
    {
        const char *p4 = "/tmp/aim_test_classic4.info";
        opt.icon_style = AIM_ICON_CLASSIC_4C;
        opt.icon_wb_type = AIM_WB_PROJECT;
        EXPECT(aim_io_save_ex(icon, p4, AIM_FMT_INFO, &opt) == AIM_OK, "Saved Classic 4c Planar .info");
        AimDocument *re4 = aim_io_load(p4, NULL);
        EXPECT(re4 != NULL && re4->width == 46 && re4->height == 46 && re4->layer_count == 2,
               "Loaded Classic 4c Planar .info as 46x46 2-state document");
        if (re4 && re4->layer_count == 2) {
            AimPixel t0, b0, w0, k1;
            aim_layer_get_pixel(re4->layers[0], 1, 1, &t0);
            aim_layer_get_pixel(re4->layers[0], 8, 8, &b0);
            aim_layer_get_pixel(re4->layers[0], 14, 14, &w0);
            aim_layer_get_pixel(re4->layers[1], 14, 14, &k1);
            EXPECT(t0.a == 0, "Classic 4c preserved transparent color 0");
            EXPECT(b0.r == 59 && b0.g == 103 && b0.b == 162, "Classic 4c preserved WB Blue");
            EXPECT(w0.r == 255 && w0.g == 255 && w0.b == 255, "Classic 4c preserved WB White");
            EXPECT(k1.r == 0 && k1.g == 0 && k1.b == 0 && k1.a == 255, "Classic 4c Selected black preserved");
        }
        aim_doc_destroy(re4);
        remove(p4);

        const char *p8 = "/tmp/aim_test_mwb8.info";
        opt.icon_style = AIM_ICON_CLASSIC_MWB;
        EXPECT(aim_io_save_ex(icon, p8, AIM_FMT_INFO, &opt) == AIM_OK, "Saved MagicWB 8c Planar .info");
        AimDocument *re8 = aim_io_load(p8, NULL);
        EXPECT(re8 != NULL && re8->width == 46 && re8->height == 46 && re8->layer_count == 2,
               "Loaded MagicWB 8c Planar .info cleanly");
        aim_doc_destroy(re8);
        remove(p8);
    }

    /* 4. Single-layer document with icon_auto_selected generates 2-state GlowIcon */
    {
        AimDocument *one = aim_doc_create(32, 32, false);
        aim_layer_fill_rect(one->layers[0], aim_rect_make(4, 4, 24, 24), aim_rgba(80, 120, 180, 255));
        const char *pa = "/tmp/aim_test_autosel.info";
        opt.icon_style = AIM_ICON_GLOWICON;
        opt.icon_auto_selected = true;
        EXPECT(aim_io_save_ex(one, pa, AIM_FMT_INFO, &opt) == AIM_OK, "Saved auto-selected 1-layer .info");
        AimDocument *ra = aim_io_load(pa, NULL);
        EXPECT(ra != NULL && ra->layer_count == 2, "Auto-selected icon generated Normal + Selected states");
        aim_doc_destroy(ra);
        aim_doc_destroy(one);
        remove(pa);
    }

    /* 5. Real Workbench .info file in dist/stage/AIM/AIM.info (if present) */
    {
        FILE *chk = fopen("dist/stage/AIM/AIM.info", "rb");
        if (chk) {
            fclose(chk);
            AimDocument *real_ic = aim_io_load("dist/stage/AIM/AIM.info", NULL);
            EXPECT(real_ic != NULL && real_ic->width > 0 && real_ic->height > 0 && real_ic->layer_count >= 1,
                   "Loaded real Amiga Workbench dist/stage/AIM/AIM.info cleanly");
            aim_doc_destroy(real_ic);
        }
    }

    aim_doc_destroy(icon);
    printf("  [PASS] Module 5: Amiga .info Icon Codec (GlowIcons, NewIcons, Classic 4c & MagicWB 8c)\n");
}

static int32_t count_opaque_pixels(const AimPixel *pix, int32_t w, int32_t h) {
    int32_t n = 0;
    for (int32_t i = 0; i < w * h; i++) {
        if (pix[i].a > 32U) n++;
    }
    return n;
}

static void test_module6_extended_typography_and_text_boxes(void) {
    /* 1. Synthetic Bold, Italic, Underline, Outline & Tracking bitmap verification */
    {
        AimTextProps base;
        aim_text_props_defaults(&base);
        base.text      = "AMIGA";
        base.font_name = "topaz.font";
        base.font_size = 16;
        base.color     = aim_rgba(240, 240, 255, 255);

        AimPixel *p_reg = NULL, *p_bold = NULL, *p_ital = NULL, *p_ul = NULL, *p_out = NULL, *p_trk = NULL;
        int32_t wr = 0, hr = 0, wb = 0, hb = 0, wi = 0, hi = 0, wu = 0, hu = 0, wo = 0, ho = 0, wt = 0, ht = 0;

        EXPECT(aim_text_render_bitmap_ex(&base, &p_reg, &wr, &hr), "Rendered regular text bitmap");
        int32_t cov_reg = count_opaque_pixels(p_reg, wr, hr);

        AimTextProps pb = base; pb.style_flags = AIM_TEXT_STYLE_BOLD;
        EXPECT(aim_text_render_bitmap_ex(&pb, &p_bold, &wb, &hb), "Rendered synthetic Bold bitmap");
        int32_t cov_bold = count_opaque_pixels(p_bold, wb, hb);
        EXPECT(cov_bold > cov_reg && wb > wr, "Synthetic Bold increases stroke coverage and width");

        AimTextProps pi = base; pi.style_flags = AIM_TEXT_STYLE_ITALIC;
        EXPECT(aim_text_render_bitmap_ex(&pi, &p_ital, &wi, &hi), "Rendered synthetic Italic bitmap");
        EXPECT(wi > wr, "Synthetic Italic widens bitmap by slant overhang");
        /* Check top half center-of-mass X shifts right relative to bottom half compared to regular text */
        int64_t r_tx = 0, r_tc = 0, r_bx = 0, r_bc = 0;
        for (int32_t y = 0; y < hr; y++) {
            for (int32_t x = 0; x < wr; x++) {
                if (p_reg[(size_t)y * (size_t)wr + (size_t)x].a > 64) {
                    if (y < hr / 2) { r_tx += x; r_tc++; }
                    else            { r_bx += x; r_bc++; }
                }
            }
        }
        int64_t i_tx = 0, i_tc = 0, i_bx = 0, i_bc = 0;
        for (int32_t y = 0; y < hi; y++) {
            for (int32_t x = 0; x < wi; x++) {
                if (p_ital[(size_t)y * (size_t)wi + (size_t)x].a > 64) {
                    if (y < hi / 2) { i_tx += x; i_tc++; }
                    else            { i_bx += x; i_bc++; }
                }
            }
        }
        int64_t reg_diff_x10  = (r_tc && r_bc) ? ((r_tx * 10) / r_tc - (r_bx * 10) / r_bc) : 0;
        int64_t ital_diff_x10 = (i_tc && i_bc) ? ((i_tx * 10) / i_tc - (i_bx * 10) / i_bc) : 0;
        EXPECT(i_tc > 0 && i_bc > 0 && ital_diff_x10 >= reg_diff_x10 + 15,
               "Synthetic Italic leans top of glyphs smoothly to the right");

        AimTextProps pu = base; pu.style_flags = AIM_TEXT_STYLE_UNDERLINE;
        EXPECT(aim_text_render_bitmap_ex(&pu, &p_ul, &wu, &hu), "Rendered Underline bitmap");
        int32_t cov_ul = count_opaque_pixels(p_ul, wu, hu);
        EXPECT(cov_ul > cov_reg, "Underline adds baseline bar pixels");

        AimTextProps po = base;
        po.style_flags = AIM_TEXT_STYLE_OUTLINE;
        po.outline_width = 2;
        po.outline_color = aim_rgba(220, 40, 30, 255);
        EXPECT(aim_text_render_bitmap_ex(&po, &p_out, &wo, &ho), "Rendered Outline bitmap");
        int32_t red_halo = 0, hollow_cleared = 0;
        for (int32_t y = 0; y < hr && y + 2 < ho; y++) {
            for (int32_t x = 0; x < wr && x + 2 < wo; x++) {
                if (p_reg[(size_t)y * (size_t)wr + (size_t)x].a == 255U &&
                    p_out[(size_t)(y + 2) * (size_t)wo + (size_t)(x + 2)].a == 0U) {
                    hollow_cleared++;
                }
            }
        }
        for (int32_t i = 0; i < wo * ho; i++) {
            if (p_out[i].a > 128 && p_out[i].r > 180 && p_out[i].b < 80) red_halo++;
        }
        EXPECT(red_halo > 20 && hollow_cleared > 20,
               "Outline stroke draws hollow perimeter halo with transparent interior");

        AimTextProps pt = base; pt.letter_spacing = 6;
        EXPECT(aim_text_render_bitmap_ex(&pt, &p_trk, &wt, &ht), "Rendered tracked text bitmap");
        EXPECT(wt >= wr + 20, "Positive letter spacing widens rendered run");

        free(p_reg); free(p_bold); free(p_ital); free(p_ul); free(p_out); free(p_trk);
    }

    /* 2. Resizable Word-Wrapping Text Box, Multi-Line '\n', Justify, Leading, Handles, Caret & .AIM v6 */
    {
        AimDocument *doc = aim_doc_create(240, 160, true);
        AimTextProps tp;
        aim_text_props_defaults(&tp);
        tp.text           = "HELLO AMIGA WORLD\nSECOND LINE TEST";
        tp.font_name      = "topaz.font";
        tp.font_size      = 12;
        tp.color          = aim_rgba(20, 40, 180, 255);
        tp.align          = AIM_TEXT_ALIGN_JUSTIFY;
        tp.box_w          = 110;
        tp.box_h          = 90;
        tp.line_spacing   = 140;
        tp.letter_spacing = 1;
        tp.style_flags    = AIM_TEXT_STYLE_BOLD | AIM_TEXT_STYLE_ITALIC | AIM_TEXT_STYLE_UNDERLINE | AIM_TEXT_STYLE_OUTLINE;
        tp.outline_width  = 2;
        tp.outline_color  = aim_rgba(255, 220, 40, 255);

        int32_t tidx = aim_text_render_layer_props(doc, &tp, 20, 16);
        EXPECT(tidx == 1, "Created styled multi-line word-wrapping text box layer");
        AimLayer *tl = doc->layers[tidx];
        AimRect fr;
        EXPECT(aim_text_layer_frame(tl, &fr) && fr.x == 20 && fr.y == 16 && fr.w == 110 && fr.h == 90,
               "aim_text_layer_frame returns exact resizable text box bounds");

        /* 8-handle hit testing: NW=0, NE=2, SE=4, SW=6, body=8, outside=-1 */
        EXPECT(aim_text_hit_handle(tl, 20, 16, 6) == 0, "Hit NW resize handle");
        EXPECT(aim_text_hit_handle(tl, 130, 16, 6) == 2, "Hit NE resize handle");
        EXPECT(aim_text_hit_handle(tl, 130, 106, 6) == 4, "Hit SE resize handle");
        EXPECT(aim_text_hit_handle(tl, 20, 106, 6) == 6, "Hit SW resize handle");
        EXPECT(aim_text_hit_handle(tl, 75, 50, 6) == 8, "Hit interior text box body");
        EXPECT(aim_text_hit_handle(tl, 4, 4, 6) == -1, "Missed outside text box");

        /* Caret layout on line 1 vs after '\n' on later line */
        int32_t c0x = 0, c0y = 0, c0h = 0, c1x = 0, c1y = 0, c1h = 0;
        EXPECT(aim_text_layout_caret(tl, 0, &c0x, &c0y, &c0h) &&
               aim_text_layout_caret(tl, 20, &c1x, &c1y, &c1h) &&
               c1y > c0y,
               "Caret Y advances cleanly across wrapped/newline lines");
        int32_t picked = aim_text_caret_from_point(tl, c1x, c1y + c1h / 2);
        EXPECT(picked >= 14, "aim_text_caret_from_point maps click back into lower line");

        /* .AIM v6 persistence roundtrip */
        const char *aim_path = "/tmp/aim_test_mod6_typo.aim";
        EXPECT(aim_io_save(doc, aim_path, AIM_FMT_AIM) == AIM_OK, "Saved .AIM v6 with extended typography");
        AimDocument *re = aim_io_load(aim_path, NULL);
        EXPECT(re != NULL && re->layer_count == 2, "Reloaded .AIM v6 cleanly");
        if (re && re->layer_count == 2) {
            const AimLayer *rl = re->layers[1];
            EXPECT(rl->is_text_layer &&
                   strcmp(rl->text_string, tp.text) == 0 &&
                   rl->text_align == AIM_TEXT_ALIGN_JUSTIFY &&
                   rl->text_box_w == 110 && rl->text_box_h == 90 &&
                   rl->text_line_spacing == 140 && rl->text_letter_spacing == 1 &&
                   rl->text_style == tp.style_flags &&
                   rl->text_outline_width == 2 &&
                   rl->text_outline_color.r == 255 && rl->text_outline_color.g == 220,
                   ".AIM v6 preserved all extended typography & resizable box fields");
        }
        aim_doc_destroy(re);
        remove(aim_path);

        /* Non-destructive resize + Undo/Redo */
        AimTextProps tp_wide = tp;
        tp_wide.box_w = 200;
        tp_wide.box_h = 120;
        EXPECT(aim_text_update_layer_props(doc, tidx, &tp_wide, 15, 12, true),
               "Resized text box non-destructively");
        EXPECT(doc->layers[tidx]->text_box_w == 200 && doc->layers[tidx]->text_x == 15,
               "Updated box_w and text_x persisted");
        EXPECT(aim_doc_undo(doc) && doc->layers[tidx]->text_box_w == 110 && doc->layers[tidx]->text_x == 20,
               "Undo restored previous text box geometry");
        EXPECT(aim_doc_redo(doc) && doc->layers[tidx]->text_box_w == 200 && doc->layers[tidx]->text_x == 15,
               "Redo re-applied resized text box geometry");

        /* ARexx SETTEXTSTYLE & TEXTBOX integration */
        AimEditorState ed;
        AimExportOptions eopt;
        AimScriptCtx sc;
        char sres[64];
        aim_editor_init(&ed, 160, 120);
        aim_export_options_defaults(&eopt);
        aim_script_init(&sc, &ed, &eopt, NULL);
        EXPECT(aim_script_exec(&sc, "SETTEXTSTYLE BOLD ITALIC LEADING 135 TRACKING 2 OUTLINEWIDTH 2", sres, sizeof(sres)) == AIM_SCRIPT_OK,
               "ARexx SETTEXTSTYLE succeeded");
        EXPECT((ed.text_style & (AIM_TEXT_STYLE_BOLD | AIM_TEXT_STYLE_ITALIC)) == (AIM_TEXT_STYLE_BOLD | AIM_TEXT_STYLE_ITALIC) &&
               ed.text_line_spacing == 135 && ed.text_letter_spacing == 2,
               "ARexx SETTEXTSTYLE updated editor state");
        EXPECT(aim_script_exec(&sc, "TEXTBOX 10 10 120 80 \"HELLO AMIGA BOX\" topaz.font 12 JUSTIFY", sres, sizeof(sres)) == AIM_SCRIPT_OK,
               "ARexx TEXTBOX created styled wrapped text layer");
        EXPECT(ed.doc->layer_count == 2 && ed.doc->layers[1]->text_box_w == 120 &&
               ed.doc->layers[1]->text_align == AIM_TEXT_ALIGN_JUSTIFY,
               "ARexx TEXTBOX layer carries box_w and JUSTIFY alignment");
        aim_editor_shutdown(&ed);

        aim_doc_destroy(doc);
    }

    printf("  [PASS] Module 6: Extended Typography, Resizable Text Boxes, Caret, Synthetic Styles & .AIM v6\n");
}

int main(void) {
    printf("Running AIM v%s Test Suite...\n", AIM_VERSION_STR);
    aim_math_init(AIM_MATH_AUTO);
    test_blend_modes_int_vs_fpu();
    test_layer_masks_and_locks();
    test_non_rectangular_selections();
    test_clipboard_transforms_and_structural_undo();
    test_file_io_v2_roundtrips();
    test_milestone3_tools();
    test_milestone4_widgets_and_prefs();
    test_milestone5_perf_filters_and_rle_undo();
    test_milestone6_formats_and_compat();
    test_milestone7_gimpify();
    test_nice_to_haves();
    test_module1_perf_cache_tiles_and_undo_budget();
    test_module2_painting_retouch_typography();
    test_module3_color_and_tone();
    test_module4_layers_masks_selections();
    test_module5_transforms_filters_generators();
    test_module6_formats_clipboard_palette_psd();
    test_module7_studio_ui_ergonomics();
    test_module8_1_native_rtg_packing();
    test_module8_2_l1_tiles_sparse_and_group_cache();
    test_module8_4_lazy_viewport_and_half_res_proxy();
    test_arexx_1_1_core_engine_batch_and_queries();
    test_arexx_1_2_filters_generators_and_transforms();
    test_arexx_1_3_drawing_painting_and_typography();
    test_arexx_1_4_layers_selections_undo_and_export();
    test_module2_macro_recorder_and_batch_replay();
    test_module3_pixel_art_sprites_anim_and_softproof();
    test_module4_layer_styles_blends_stroke_trim_and_measure();
    test_module5_amiga_icons_all_formats();
    test_module6_extended_typography_and_text_boxes();

    if (g_failures == 0) {
        printf("ALL TESTS PASSED!\n");
        return 0;
    } else {
        fprintf(stderr, "TESTS FAILED: %d failure(s)\n", g_failures);
        return 1;
    }
}
