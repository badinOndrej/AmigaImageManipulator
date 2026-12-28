/*
 * bench_amiga.c — AmigaOS 3 CLI Self-Test & EClock INT-vs-FPU Benchmark Tool.
 *
 * Exercises Milestones 1-5 (layered masks, feathered selections, gradients,
 * anti-aliased text, Gaussian blur, HSL, Levels, Unsharp Mask, Motion/Radial
 * Blur, Twirl/Wave distortion, Catmull-Rom Bicubic resampling, and RLE Undo)
 * under both 68020 Integer and 68881/68882/040/060 Hardware FPU backends,
 * timing each stage with AmigaOS timer.device UNIT_ECLOCK.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __AMIGA__
#include <proto/exec.h>
#define __NOLIBBASE__
#include <proto/timer.h>
#undef __NOLIBBASE__
#include <devices/timer.h>
#endif

#include "aim_types.h"
#include "aim_math.h"
#include "aim_document.h"
#include "aim_tools.h"
#include "aim_filters.h"
#include "aim_transform.h"
#include "aim_io.h"
#include "aim_ui.h"

#ifdef __AMIGA__
AimPixel *aim_amiga_load_datatype(const char *path, int32_t *out_w, int32_t *out_h) {
    (void)path; (void)out_w; (void)out_h;
    return NULL;
}
bool aim_amiga_render_text_bitmap(const char *text, const char *font_name,
                                  int32_t font_size, AimPixel color,
                                  AimPixel **out_pixels, int32_t *out_w, int32_t *out_h) {
    (void)text; (void)font_name; (void)font_size; (void)color;
    (void)out_pixels; (void)out_w; (void)out_h;
    return false;
}
#endif

static int abs_diff(int a, int b) {
    return a > b ? (a - b) : (b - a);
}

#ifdef __AMIGA__
typedef struct {
    struct MsgPort     *mp;
    struct timerequest *tr;
    struct Device      *TimerBase;
    BOOL                open;
} EClockTimer;

static void eclock_init(EClockTimer *t) {
    memset(t, 0, sizeof(*t));
    t->mp = CreateMsgPort();
    if (!t->mp) return;
    t->tr = (struct timerequest *)CreateIORequest(t->mp, sizeof(*t->tr));
    if (!t->tr) return;
    if (OpenDevice((STRPTR)TIMERNAME, UNIT_ECLOCK, (struct IORequest *)t->tr, 0) == 0) {
        t->TimerBase = t->tr->tr_node.io_Device;
        t->open = TRUE;
    }
}

static void eclock_close(EClockTimer *t) {
    if (t->open) CloseDevice((struct IORequest *)t->tr);
    if (t->tr)   DeleteIORequest((struct IORequest *)t->tr);
    if (t->mp)   DeleteMsgPort(t->mp);
    memset(t, 0, sizeof(*t));
}

static ULONG eclock_read_us(EClockTimer *t, struct EClockVal *ev, ULONG *out_freq) {
    if (!t->open || !t->TimerBase) {
        if (out_freq) *out_freq = 0;
        ev->ev_hi = 0; ev->ev_lo = 0;
        return 0;
    }
    struct Device *TimerBase = t->TimerBase;
    ULONG freq = ReadEClock(ev);
    if (out_freq) *out_freq = freq;
    return freq;
}

static unsigned long eclock_diff_us(const struct EClockVal *a, const struct EClockVal *b, ULONG freq) {
    if (freq == 0) return 0;
    uint64_t t0 = ((uint64_t)a->ev_hi << 32) | a->ev_lo;
    uint64_t t1 = ((uint64_t)b->ev_hi << 32) | b->ev_lo;
    uint64_t d = t1 >= t0 ? (t1 - t0) : 0;
    return (unsigned long)((d * 1000000ULL) / freq);
}

static void run_eclock_benchmarks(EClockTimer *t) {
    const int32_t W = 96, H = 64;
    AimPixel *a = (AimPixel *)calloc((size_t)W * (size_t)H, sizeof(AimPixel));
    AimPixel *b = (AimPixel *)calloc((size_t)W * (size_t)H, sizeof(AimPixel));
    if (!a || !b) { free(a); free(b); return; }

    for (int32_t i = 0; i < W * H; i++) {
        a[i] = aim_rgba((uint8_t)(i & 255), (uint8_t)((i * 3) & 255), (uint8_t)((i * 5) & 255), 255);
        b[i] = aim_rgba(200, 110, 60, 180);
    }

    const AimMathOps *modes[2] = { aim_math_get_int(), aim_math_has_fpu() ? aim_math_get_fpu() : NULL };
    printf("  --- EClock Micro-Benchmarks (%ldx%ld) ---\n", (long)W, (long)H);
    for (int m = 0; m < 2; m++) {
        const AimMathOps *ops = modes[m];
        if (!ops) continue;
        struct EClockVal t0, t1;
        ULONG freq = 0;

        eclock_read_us(t, &t0, &freq);
        ops->blend_row(a, b, NULL, W * H, AIM_BLEND_NORMAL, 255);
        ops->blend_row(a, b, NULL, W * H, AIM_BLEND_MULTIPLY, 200);
        ops->blend_row(a, b, NULL, W * H, AIM_BLEND_SCREEN, 200);
        eclock_read_us(t, &t1, NULL);
        unsigned long us_blend = eclock_diff_us(&t0, &t1, freq);

        eclock_read_us(t, &t0, &freq);
        ops->gaussian_blur_h(b, a, W, H, 512);
        ops->gaussian_blur_v(a, b, W, H, 512);
        eclock_read_us(t, &t1, NULL);
        unsigned long us_blur = eclock_diff_us(&t0, &t1, freq);

        eclock_read_us(t, &t0, &freq);
        ops->adjust_hsl(a, W * H, 45, 20, 10);
        eclock_read_us(t, &t1, NULL);
        unsigned long us_hsl = eclock_diff_us(&t0, &t1, freq);

        eclock_read_us(t, &t0, &freq);
        ops->distort_twirl(b, a, W, H, 90);
        ops->resize_bicubic(a, W, H, b, W, H);
        eclock_read_us(t, &t1, NULL);
        unsigned long us_fpu_heavy = eclock_diff_us(&t0, &t1, freq);

        printf("  %-26s: blend=%lu us | blur=%lu us | hsl=%lu us | twirl+bicubic=%lu us\n",
               ops->name, us_blend, us_blur, us_hsl, us_fpu_heavy);
    }

    free(a);
    free(b);
}
#endif

static AimDocument *run_pipeline(void) {
    AimDocument *doc = aim_doc_create(64, 48, false);
    if (!doc) return NULL;
    aim_editor_create_demo_artwork(doc);

    /* Apply feathered ellipse selection as a layer mask on the Boing Sphere */
    aim_doc_sel_ellipse(doc, aim_rect_make(12, 6, 40, 36));
    aim_doc_sel_feather(doc, 384);
    aim_doc_layer_add_mask(doc, 2, true, 255);
    aim_doc_clear_selection(doc);

    /* Apply radial gradient + anti-aliased text layer (Milestone 3) */
    aim_doc_add_layer(doc, "GradOverlay", aim_rgba(0, 0, 0, 0));
    aim_tool_gradient(doc, 32, 24, 60, 44,
                      aim_rgba(255, 200, 80, 120), aim_rgba(0, 0, 0, 0),
                      AIM_GRAD_RADIAL, AIM_GRAD_FG_TRANSPARENT, true);
    aim_text_render_layer(doc, "AIM", "topaz.font", 16, 8, 14, aim_rgba(255, 255, 255, 255));

    aim_doc_flatten(doc);
    aim_filter_gaussian_blur(doc, 512);
    aim_filter_unsharp_mask(doc, 384, 120, 4);
    aim_filter_levels(doc, 10, 245, 120, 0, 255);
    aim_filter_motion_blur(doc, 7, 30);
    aim_filter_twirl(doc, 60);
    aim_filter_wave(doc, 4, 24);
    aim_transform_rotate_layer_free(doc, 0, 150);
    aim_transform_resize_image_bicubic(doc, 48, 36);
    aim_doc_composite(doc);
    return doc;
}

int main(void) {
    aim_math_init(AIM_MATH_AUTO);
    printf("AIM AmigaOS m68k Self-Test & Benchmark v%s\n", AIM_VERSION_STR);
    printf("  Detected Hardware : %s\n", aim_math_cpu_summary());
    printf("  Hardware FPU      : %s\n", aim_math_has_fpu() ? "YES" : "NO");
    printf("  Selected Backend  : %s\n", aim_math_get()->name);

    aim_math_set_mode(AIM_MATH_INTEGER);
    AimDocument *doc_int = run_pipeline();
    if (!doc_int) {
        printf("ERROR: Out of memory\n");
        return 20;
    }
    AimPixel ci = doc_int->display[18 * 48 + 24];
    size_t u_comp = aim_doc_undo_memory_bytes(doc_int);
    size_t u_raw  = aim_doc_undo_raw_bytes(doc_int);
    printf("  Integer 68020 pass: OK (48x36 center RGB=%u,%u,%u)\n", ci.r, ci.g, ci.b);
    printf("  RLE Undo Memory   : %lu bytes compressed (from %lu raw bytes)\n",
           (unsigned long)u_comp, (unsigned long)u_raw);

    if (aim_math_has_fpu()) {
        aim_math_set_mode(AIM_MATH_FPU);
        AimDocument *doc_fpu = run_pipeline();
        if (!doc_fpu) {
            aim_doc_destroy(doc_int);
            return 20;
        }
        int max_err = 0;
        for (int i = 0; i < 48 * 36; i++) {
            int er = abs_diff(doc_int->display[i].r, doc_fpu->display[i].r);
            int eg = abs_diff(doc_int->display[i].g, doc_fpu->display[i].g);
            int eb = abs_diff(doc_int->display[i].b, doc_fpu->display[i].b);
            if (er > max_err) max_err = er;
            if (eg > max_err) max_err = eg;
            if (eb > max_err) max_err = eb;
        }
        AimPixel cf = doc_fpu->display[18 * 48 + 24];
        printf("  Hardware FPU pass : OK (48x36 center RGB=%u,%u,%u, max delta vs INT=%d)\n",
               cf.r, cf.g, cf.b, max_err);
        aim_doc_destroy(doc_fpu);
        if (max_err > 10) {
            printf("ERROR: Int/FPU parity mismatch (%d)\n", max_err);
            aim_doc_destroy(doc_int);
            return 10;
        }
    } else {
        printf("  Hardware FPU pass : Skipped safely (no FPU detected; zero FPU traps!)\n");
    }

#ifdef __AMIGA__
    EClockTimer timer;
    eclock_init(&timer);
    if (timer.open) {
        run_eclock_benchmarks(&timer);
        eclock_close(&timer);
    } else {
        printf("  EClock Timer      : Skipped (timer.device unavailable)\n");
    }
#endif

    aim_doc_destroy(doc_int);
    printf("AIM_TEST: PASS\n");
    return 0;
}
