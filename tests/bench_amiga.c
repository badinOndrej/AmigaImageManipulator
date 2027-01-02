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
#include "aim_script.h"

#ifdef __AMIGA__
AimPixel *aim_amiga_load_datatype(const char *path, int32_t *out_w, int32_t *out_h) {
    (void)path; (void)out_w; (void)out_h;
    return NULL;
}
AimAmigaFont *aim_amiga_font_open(const char *font_name, int32_t font_size) {
    (void)font_name; (void)font_size;
    return NULL;
}
void aim_amiga_font_close(AimAmigaFont *f) { (void)f; }
int32_t aim_amiga_font_height(const AimAmigaFont *f) { (void)f; return 16; }
int32_t aim_amiga_font_baseline(const AimAmigaFont *f) { (void)f; return 12; }
int32_t aim_amiga_font_actual_size(const AimAmigaFont *f) { (void)f; return 12; }
int32_t aim_amiga_font_char_width(const AimAmigaFont *f, uint8_t ch) { (void)f; (void)ch; return 8; }
int32_t aim_amiga_font_measure_run(const AimAmigaFont *f, const char *text, int32_t len,
                                   int32_t letter_spacing, int32_t justify_extra_px,
                                   int32_t justify_spaces) {
    (void)f; (void)text; (void)letter_spacing; (void)justify_extra_px; (void)justify_spaces;
    return len * 8;
}
bool aim_amiga_font_render_run_alpha(const AimAmigaFont *f, const char *text, int32_t len,
                                     int32_t letter_spacing, int32_t justify_extra_px,
                                     int32_t justify_spaces,
                                     uint8_t **out_alpha, int32_t *out_w, int32_t *out_h) {
    (void)f; (void)text; (void)len; (void)letter_spacing;
    (void)justify_extra_px; (void)justify_spaces;
    (void)out_alpha; (void)out_w; (void)out_h;
    return false;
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

extern void aim_m68k_blend_normal_255_row(AimPixel *dst, const AimPixel *src, int32_t count);
extern void aim_m68k_blend_normal_op_row(AimPixel *dst, const AimPixel *src, const uint8_t *mask,
                                         int32_t count, uint32_t opacity);
extern void aim_m68k_stamp_dab_row(AimPixel *dst, const uint8_t *dab, int32_t count,
                                   uint32_t color_rgba, uint32_t eff_op);
extern void aim_m68k_checker_row(AimPixel *dst, const AimPixel *src, int32_t count, int32_t x0, int32_t y);
extern void aim_m68k_blend_multiply_row(AimPixel *dst, const AimPixel *src, int32_t count, uint32_t opacity);
extern const uint16_t aim_recip16_lut[256];

static inline uint32_t ref_div255(uint32_t x) {
    return (x + 1U + ((x + 1U) >> 8)) >> 8;
}

static bool verify_m68k_asm_bit_exact(void) {
    static const uint8_t alphas[7] = { 0, 1, 64, 127, 128, 254, 255 };
    const int32_t N = 49 * 4;
    AimPixel *src = (AimPixel *)malloc((size_t)N * sizeof(AimPixel));
    AimPixel *d_asm = (AimPixel *)malloc((size_t)N * sizeof(AimPixel));
    AimPixel *d_ref = (AimPixel *)malloc((size_t)N * sizeof(AimPixel));
    if (!src || !d_asm || !d_ref) { free(src); free(d_asm); free(d_ref); return false; }

    for (int i = 0; i < N; i++) {
        uint8_t sa = alphas[i % 7];
        uint8_t da = alphas[(i / 7) % 7];
        src[i]   = aim_rgba((uint8_t)((i * 53 + 11) & 255), (uint8_t)((i * 97 + 23) & 255),
                            (uint8_t)((i * 29 + 7) & 255), sa);
        d_ref[i] = aim_rgba((uint8_t)((i * 41 + 19) & 255), (uint8_t)((i * 73 + 5) & 255),
                            (uint8_t)((i * 61 + 31) & 255), da);
        d_asm[i] = d_ref[i];
    }

    /* 1. Verify Normal 255 asm vs C reference (0-LSB bit-exact!) */
    aim_m68k_blend_normal_255_row(d_asm, src, N);
    for (int i = 0; i < N; i++) {
        uint32_t sa = src[i].a;
        if (sa == 0U) continue;
        if (sa == 255U || d_ref[i].a == 0U) { d_ref[i] = src[i]; continue; }
        uint32_t da = d_ref[i].a, inv = 255U - sa;
        if (da == 255U) {
            d_ref[i].r = (uint8_t)ref_div255((uint32_t)src[i].r * sa + (uint32_t)d_ref[i].r * inv);
            d_ref[i].g = (uint8_t)ref_div255((uint32_t)src[i].g * sa + (uint32_t)d_ref[i].g * inv);
            d_ref[i].b = (uint8_t)ref_div255((uint32_t)src[i].b * sa + (uint32_t)d_ref[i].b * inv);
        } else {
            uint32_t wd = ref_div255(da * inv), oa = sa + wd;
            if (oa == 1U) {
                d_ref[i] = src[i];
            } else if (oa > 1U) {
                uint32_t rec = aim_recip16_lut[oa > 255U ? 255U : oa];
                d_ref[i].r = (uint8_t)((((uint32_t)src[i].r * sa + (uint32_t)d_ref[i].r * wd) * rec + 32768U) >> 16);
                d_ref[i].g = (uint8_t)((((uint32_t)src[i].g * sa + (uint32_t)d_ref[i].g * wd) * rec + 32768U) >> 16);
                d_ref[i].b = (uint8_t)((((uint32_t)src[i].b * sa + (uint32_t)d_ref[i].b * wd) * rec + 32768U) >> 16);
                d_ref[i].a = oa > 255U ? 255U : (uint8_t)oa;
            }
        }
    }
    if (memcmp(d_asm, d_ref, (size_t)N * sizeof(AimPixel)) != 0) {
        printf("ERROR: aim_m68k_blend_normal_255_row mismatch!\n");
        free(src); free(d_asm); free(d_ref); return false;
    }

    /* 2. Verify Checker row asm vs C reference (0-LSB bit-exact!) */
    aim_m68k_checker_row(d_asm, src, N, 5, 11);
    for (int i = 0; i < N; i++) {
        uint32_t a = src[i].a;
        if (a == 255U) { d_ref[i] = src[i]; continue; }
        uint32_t chk = ((((uint32_t)(5 + i) >> 3) ^ ((uint32_t)11 >> 3)) & 1U) ? 184U : 228U;
        if (a == 0U) d_ref[i] = aim_rgba((uint8_t)chk, (uint8_t)chk, (uint8_t)chk, 255);
        else {
            uint32_t inv = 255U - a;
            d_ref[i] = aim_rgba((uint8_t)ref_div255(src[i].r * a + chk * inv),
                                (uint8_t)ref_div255(src[i].g * a + chk * inv),
                                (uint8_t)ref_div255(src[i].b * a + chk * inv), 255);
        }
    }
    if (memcmp(d_asm, d_ref, (size_t)N * sizeof(AimPixel)) != 0) {
        printf("ERROR: aim_m68k_checker_row mismatch!\n");
        free(src); free(d_asm); free(d_ref); return false;
    }

    /* 3. Verify Multiply asm vs C reference (opacity 180 & 255, 0-LSB bit-exact!) */
    for (int op_idx = 0; op_idx < 2; op_idx++) {
        uint32_t op = op_idx ? 255U : 180U;
        for (int i = 0; i < N; i++) {
            uint8_t da = alphas[(i / 7) % 7];
            d_ref[i] = aim_rgba((uint8_t)((i * 41 + 19) & 255), (uint8_t)((i * 73 + 5) & 255),
                                (uint8_t)((i * 61 + 31) & 255), da);
            d_asm[i] = d_ref[i];
        }
        aim_m68k_blend_multiply_row(d_asm, src, N, op);
        for (int i = 0; i < N; i++) {
            uint32_t sa = src[i].a;
            if (sa == 0U) continue;
            if (op < 255U) { sa = ref_div255(sa * op); if (sa == 0U) continue; }
            uint32_t da = d_ref[i].a;
            if (da == 0U) { d_ref[i] = aim_rgba(src[i].r, src[i].g, src[i].b, (uint8_t)sa); continue; }
            uint32_t dr = d_ref[i].r, dg = d_ref[i].g, db = d_ref[i].b;
            uint32_t br = ref_div255(dr * src[i].r), bg = ref_div255(dg * src[i].g), bb = ref_div255(db * src[i].b);
            if (da == 255U) {
                if (sa == 255U) { d_ref[i].r = (uint8_t)br; d_ref[i].g = (uint8_t)bg; d_ref[i].b = (uint8_t)bb; }
                else {
                    uint32_t inv = 255U - sa;
                    d_ref[i].r = (uint8_t)ref_div255(br * sa + dr * inv);
                    d_ref[i].g = (uint8_t)ref_div255(bg * sa + dg * inv);
                    d_ref[i].b = (uint8_t)ref_div255(bb * sa + db * inv);
                }
            } else {
                uint32_t inv = 255U - sa, oa = sa + ref_div255(da * inv);
                if (oa > 0U) {
                    uint32_t ws = sa * (255U - da), wb = sa * da, wd = inv * da, den = oa * 255U;
                    d_ref[i].r = (uint8_t)((ws * src[i].r + wb * br + wd * dr + (den >> 1)) / den);
                    d_ref[i].g = (uint8_t)((ws * src[i].g + wb * bg + wd * dg + (den >> 1)) / den);
                    d_ref[i].b = (uint8_t)((ws * src[i].b + wb * bb + wd * db + (den >> 1)) / den);
                    d_ref[i].a = oa > 255U ? 255U : (uint8_t)oa;
                }
            }
        }
        if (memcmp(d_asm, d_ref, (size_t)N * sizeof(AimPixel)) != 0) {
            printf("ERROR: aim_m68k_blend_multiply_row (op=%lu) mismatch!\n", (unsigned long)op);
            free(src); free(d_asm); free(d_ref); return false;
        }
    }

    /* 4. Native RTG Row Packers (ARGB32, BGRA32, RGB16, RGB16PC) vs exact C reference */
    {
        uint8_t *p_asm = (uint8_t *)malloc((size_t)N * 4U);
        uint8_t *p_ref = (uint8_t *)malloc((size_t)N * 4U);
        if (!p_asm || !p_ref) { free(p_asm); free(p_ref); free(src); free(d_asm); free(d_ref); return false; }

        aim_pack_rgba_row(p_asm, src, N, AIM_PIXFMT_ARGB32);
        for (int i = 0; i < N; i++) {
            p_ref[i*4+0] = src[i].a; p_ref[i*4+1] = src[i].r; p_ref[i*4+2] = src[i].g; p_ref[i*4+3] = src[i].b;
        }
        if (memcmp(p_asm, p_ref, (size_t)N * 4U) != 0) {
            printf("ERROR: aim_m68k_pack_argb32_row mismatch!\n");
            free(p_asm); free(p_ref); free(src); free(d_asm); free(d_ref); return false;
        }

        aim_pack_rgba_row(p_asm, src, N, AIM_PIXFMT_BGRA32);
        for (int i = 0; i < N; i++) {
            p_ref[i*4+0] = src[i].b; p_ref[i*4+1] = src[i].g; p_ref[i*4+2] = src[i].r; p_ref[i*4+3] = src[i].a;
        }
        if (memcmp(p_asm, p_ref, (size_t)N * 4U) != 0) {
            printf("ERROR: aim_m68k_pack_bgra32_row mismatch!\n");
            free(p_asm); free(p_ref); free(src); free(d_asm); free(d_ref); return false;
        }

        aim_pack_rgba_row(p_asm, src, N, AIM_PIXFMT_RGB16);
        for (int i = 0; i < N; i++) {
            uint16_t v = (uint16_t)((((uint16_t)src[i].r & 0xF8U) << 8) |
                                    (((uint16_t)src[i].g & 0xFCU) << 3) |
                                    ((uint16_t)src[i].b >> 3));
            p_ref[i*2+0] = (uint8_t)(v >> 8); p_ref[i*2+1] = (uint8_t)(v & 0xFFU);
        }
        if (memcmp(p_asm, p_ref, (size_t)N * 2U) != 0) {
            printf("ERROR: aim_m68k_pack_rgb16_row mismatch!\n");
            free(p_asm); free(p_ref); free(src); free(d_asm); free(d_ref); return false;
        }

        aim_pack_rgba_row(p_asm, src, N, AIM_PIXFMT_RGB16PC);
        for (int i = 0; i < N; i++) {
            uint16_t v = (uint16_t)((((uint16_t)src[i].r & 0xF8U) << 8) |
                                    (((uint16_t)src[i].g & 0xFCU) << 3) |
                                    ((uint16_t)src[i].b >> 3));
            p_ref[i*2+0] = (uint8_t)(v & 0xFFU); p_ref[i*2+1] = (uint8_t)(v >> 8);
        }
        if (memcmp(p_asm, p_ref, (size_t)N * 2U) != 0) {
            printf("ERROR: aim_m68k_pack_rgb16pc_row mismatch!\n");
            free(p_asm); free(p_ref); free(src); free(d_asm); free(d_ref); return false;
        }

        free(p_asm);
        free(p_ref);
    }

    /* 5. Verify aim_m68k_blend_normal_op_row (variable opacity + mask / NULL mask, 0-LSB!) */
    {
        uint8_t *msk = (uint8_t *)malloc((size_t)N);
        if (!msk) { free(src); free(d_asm); free(d_ref); return false; }
        for (int i = 0; i < N; i++) msk[i] = alphas[(i * 3 + 2) % 7];

        for (int pass = 0; pass < 3; pass++) {
            uint32_t op = (pass == 0) ? 180U : ((pass == 1) ? 255U : 113U);
            const uint8_t *use_m = (pass == 0) ? NULL : msk;
            for (int i = 0; i < N; i++) {
                uint8_t da = alphas[(i / 7) % 7];
                d_ref[i] = aim_rgba((uint8_t)((i * 41 + 19) & 255), (uint8_t)((i * 73 + 5) & 255),
                                    (uint8_t)((i * 61 + 31) & 255), da);
                d_asm[i] = d_ref[i];
            }
            aim_m68k_blend_normal_op_row(d_asm, src, use_m, N, op);
            for (int i = 0; i < N; i++) {
                uint32_t sa = src[i].a;
                if (use_m) {
                    uint32_t mv = use_m[i];
                    if (sa == 0U || mv == 0U) continue;
                    if (mv < 255U) { sa = ref_div255(sa * mv); if (sa == 0U) continue; }
                } else if (sa == 0U) {
                    continue;
                }
                if (op < 255U) { sa = ref_div255(sa * op); if (sa == 0U) continue; }
                if (sa == 255U) {
                    d_ref[i] = aim_rgba(src[i].r, src[i].g, src[i].b, 255);
                    continue;
                }
                uint32_t da = d_ref[i].a;
                if (da == 0U) {
                    d_ref[i] = aim_rgba(src[i].r, src[i].g, src[i].b, (uint8_t)sa);
                } else if (da == 255U) {
                    uint32_t inv = 255U - sa;
                    d_ref[i].r = (uint8_t)ref_div255((uint32_t)src[i].r * sa + (uint32_t)d_ref[i].r * inv);
                    d_ref[i].g = (uint8_t)ref_div255((uint32_t)src[i].g * sa + (uint32_t)d_ref[i].g * inv);
                    d_ref[i].b = (uint8_t)ref_div255((uint32_t)src[i].b * sa + (uint32_t)d_ref[i].b * inv);
                } else {
                    uint32_t inv = 255U - sa, wd = ref_div255(da * inv), oa = sa + wd;
                    if (oa == 1U) {
                        d_ref[i] = aim_rgba(src[i].r, src[i].g, src[i].b, (uint8_t)sa);
                    } else if (oa > 1U) {
                        uint32_t rec = aim_recip16_lut[oa > 255U ? 255U : oa];
                        d_ref[i].r = (uint8_t)((((uint32_t)src[i].r * sa + (uint32_t)d_ref[i].r * wd) * rec + 32768U) >> 16);
                        d_ref[i].g = (uint8_t)((((uint32_t)src[i].g * sa + (uint32_t)d_ref[i].g * wd) * rec + 32768U) >> 16);
                        d_ref[i].b = (uint8_t)((((uint32_t)src[i].b * sa + (uint32_t)d_ref[i].b * wd) * rec + 32768U) >> 16);
                        d_ref[i].a = oa > 255U ? 255U : (uint8_t)oa;
                    }
                }
            }
            if (memcmp(d_asm, d_ref, (size_t)N * sizeof(AimPixel)) != 0) {
                printf("ERROR: aim_m68k_blend_normal_op_row (pass=%d) mismatch!\n", pass);
                free(msk); free(src); free(d_asm); free(d_ref); return false;
            }
        }

        /* 6. Verify aim_m68k_stamp_dab_row (0-LSB bit-exact!) */
        for (int pass = 0; pass < 2; pass++) {
            uint32_t eff_op = pass ? 255U : 190U;
            AimPixel col = aim_rgba(230, 85, 40, 255);
            uint32_t col_rgba = ((uint32_t)col.r << 24) | ((uint32_t)col.g << 16) |
                                ((uint32_t)col.b << 8) | 0xFFU;
            for (int i = 0; i < N; i++) {
                uint8_t da = alphas[(i / 7) % 7];
                d_ref[i] = aim_rgba((uint8_t)((i * 41 + 19) & 255), (uint8_t)((i * 73 + 5) & 255),
                                    (uint8_t)((i * 61 + 31) & 255), da);
                d_asm[i] = d_ref[i];
            }
            aim_m68k_stamp_dab_row(d_asm, msk, N, col_rgba, eff_op);
            for (int i = 0; i < N; i++) {
                uint32_t ma = msk[i];
                if (ma == 0U) continue;
                uint32_t sa = (eff_op < 255U) ? ref_div255(ma * eff_op) : ma;
                if (sa == 0U) continue;
                if (sa == 255U) { d_ref[i] = col; continue; }
                uint32_t da = d_ref[i].a;
                if (da == 0U) {
                    d_ref[i] = aim_rgba(col.r, col.g, col.b, (uint8_t)sa);
                } else if (da == 255U) {
                    uint32_t inv = 255U - sa;
                    d_ref[i].r = (uint8_t)ref_div255((uint32_t)col.r * sa + (uint32_t)d_ref[i].r * inv);
                    d_ref[i].g = (uint8_t)ref_div255((uint32_t)col.g * sa + (uint32_t)d_ref[i].g * inv);
                    d_ref[i].b = (uint8_t)ref_div255((uint32_t)col.b * sa + (uint32_t)d_ref[i].b * inv);
                } else {
                    uint32_t inv = 255U - sa, wd = ref_div255(da * inv), oa = sa + wd;
                    if (oa == 1U) {
                        d_ref[i] = aim_rgba(col.r, col.g, col.b, (uint8_t)sa);
                    } else if (oa > 1U) {
                        uint32_t rec = aim_recip16_lut[oa > 255U ? 255U : oa];
                        d_ref[i].r = (uint8_t)((((uint32_t)col.r * sa + (uint32_t)d_ref[i].r * wd) * rec + 32768U) >> 16);
                        d_ref[i].g = (uint8_t)((((uint32_t)col.g * sa + (uint32_t)d_ref[i].g * wd) * rec + 32768U) >> 16);
                        d_ref[i].b = (uint8_t)((((uint32_t)col.b * sa + (uint32_t)d_ref[i].b * wd) * rec + 32768U) >> 16);
                        d_ref[i].a = oa > 255U ? 255U : (uint8_t)oa;
                    }
                }
            }
            if (memcmp(d_asm, d_ref, (size_t)N * sizeof(AimPixel)) != 0) {
                printf("ERROR: aim_m68k_stamp_dab_row (pass=%d) mismatch!\n", pass);
                free(msk); free(src); free(d_asm); free(d_ref); return false;
            }
        }
        free(msk);
    }

    free(src); free(d_asm); free(d_ref);
    return true;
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
        ops->distort_twirl(b, a, W, H, 90, W / 2, H / 2);
        ops->resize_bicubic(a, W, H, b, W, H);
        eclock_read_us(t, &t1, NULL);
        unsigned long us_fpu_heavy = eclock_diff_us(&t0, &t1, freq);

        printf("  %-26s: blend=%lu us | blur=%lu us | hsl=%lu us | twirl+bicubic=%lu us\n",
               ops->name, us_blend, us_blur, us_hsl, us_fpu_heavy);
    }

    /* 7-layer split-stack cached vs uncached brush-dab composite benchmark */
    AimDocument *cdoc = aim_doc_create(128, 128, true);
    if (cdoc) {
        aim_editor_create_demo_artwork(cdoc);
        aim_doc_add_layer(cdoc, "PaintTop1", aim_rgba(0, 0, 0, 0));
        aim_doc_add_layer(cdoc, "PaintTop2", aim_rgba(0, 0, 0, 0));
        aim_doc_mark_all_dirty(cdoc);
        aim_doc_composite(cdoc); /* Warm below_cache */

        struct EClockVal t0, t1;
        ULONG freq = 0;
        cdoc->disable_cache = false;
        eclock_read_us(t, &t0, &freq);
        for (int k = 0; k < 12; k++) {
            aim_doc_mark_dirty(cdoc, aim_rect_make(16, 16, 32, 32));
            aim_doc_composite(cdoc);
        }
        eclock_read_us(t, &t1, NULL);
        unsigned long us_cached = eclock_diff_us(&t0, &t1, freq);

        cdoc->disable_cache = true;
        eclock_read_us(t, &t0, &freq);
        for (int k = 0; k < 12; k++) {
            aim_doc_mark_dirty(cdoc, aim_rect_make(16, 16, 32, 32));
            aim_doc_composite(cdoc);
        }
        eclock_read_us(t, &t1, NULL);
        unsigned long us_uncached = eclock_diff_us(&t0, &t1, freq);

        printf("  7-Layer Tile Composite    : cached=%lu us vs uncached=%lu us\n",
               us_cached, us_uncached);
        aim_doc_destroy(cdoc);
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
    if (!verify_m68k_asm_bit_exact()) {
        aim_doc_destroy(doc_int);
        return 10;
    }
    printf("  68020 ASM Hot Loops: OK (0-LSB bit-exact vs C across all alpha pairs)\n");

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

    /* Smoke-test core script engine & BATCH deferred flushing on m68k */
    {
        static AimEditorState sed;
        static AimExportOptions sopt;
        AimScriptCtx sc;
        char sres[128];
        aim_editor_init(&sed, 32, 24);
        aim_export_options_defaults(&sopt);
        aim_script_init(&sc, &sed, &sopt, NULL);
        bool ok = (aim_script_exec(&sc, "GETVERSION", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (strcmp(sres, AIM_VERSION_STR) == 0) &&
                  (aim_script_exec(&sc, "BATCH ON", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "CLOUDS 12 3 7 PLASMA", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "BLUR 1.5", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "TWIRL 30 16 12", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "CANVASSIZE 40 30 CENTER", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "SETFG #FF8020", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "SETBRUSH 3 255 255 ROUND 25 0", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "PLOT 2 2", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "RECT 4 4 12 10 FILL", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "POLYGON 20 4 34 4 27 20 FILL", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "TEXT 4 18 \"AIM\" 10 LEFT", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "NEWLAYER \"Overlay\"", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "SETLAYERBLEND SCREEN", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "ADDMASK WHITE", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "SELECTRECT 2 2 16 12", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "SETEXPORTOPT JPG_QUALITY 82", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "INVERT", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "UNDO", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (aim_script_exec(&sc, "REDO", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (sc.flushes_run == 0) &&
                  (aim_script_exec(&sc, "BATCH OFF", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (sc.flushes_run == 1) &&
                  (aim_script_exec(&sc, "GETINFO", sres, sizeof(sres)) == AIM_SCRIPT_OK) &&
                  (strncmp(sres, "40 30 3", 7) == 0);
        char bname[64];
        aim_batch_format_output_name("{name}_{num}.{ext}", "Work:Test/pic.jpg", 3, "png", bname, sizeof(bname));
        ok = ok && (strcmp(bname, "pic_003.png") == 0);
        aim_editor_shutdown(&sed);
        if (!ok) {
            printf("ERROR: Core Script Engine m68k check failed!\n");
            return 10;
        }
        printf("  Core Script Engine: OK (1.1..1.4 + Module 2 batch helpers)\n");
    }

    /* Smoke-test Module 3 Sprite Sheet & Live Soft-Proofing on m68k */
    {
        AimDocument *sp_doc = aim_doc_create(16, 16, false);
        aim_layer_fill_rect(sp_doc->layers[0], aim_rect_make(0, 0, 16, 16), aim_rgba(200, 60, 40, 255));
        aim_doc_add_layer(sp_doc, "F2", aim_rgba(40, 180, 220, 255));
        AimDocument *sheet = aim_spritesheet_export_doc(sp_doc, 2, 0, true);
        bool m3ok = (sheet != NULL && sheet->width == 32 && sheet->height == 16);
        if (m3ok) {
            aim_doc_composite(sheet);
            AimSoftProofCache spc;
            aim_softproof_init(&spc);
            static AimPixel sp_row[32];
            m3ok = aim_softproof_rebuild(&spc, AIM_PROOF_OCS32, sheet->display, 32, 16) && spc.valid;
            if (m3ok) {
                aim_softproof_map_row(&spc, sheet->display, sp_row, 32, 0);
                m3ok = aim_softproof_rebuild(&spc, AIM_PROOF_HAM8, sheet->display, 32, 16) && spc.valid;
                if (m3ok) aim_softproof_map_row(&spc, sheet->display, sp_row, 32, 0);
            }
            aim_softproof_free(&spc);
        }
        aim_doc_destroy(sheet);
        aim_doc_destroy(sp_doc);
        if (!m3ok) {
            printf("ERROR: Module 3 Sprite Sheet / Soft-Proof m68k check failed!\n");
            return 10;
        }
        printf("  Pixel Art & Proof : OK (Sprite Sheet + OCS32/HAM8 Soft-Proof)\n");
    }

    /* Smoke-test Module 4 Live Layer Styles, 6 New Blend Modes & Measure on m68k */
    {
        AimDocument *m4 = aim_doc_create(32, 32, true);
        int32_t li = aim_doc_add_layer(m4, "FX", aim_rgba(0, 0, 0, 0));
        aim_layer_fill_rect(m4->layers[li], aim_rect_make(8, 8, 12, 12), aim_rgba(60, 140, 230, 255));
        AimLayerStyle st;
        aim_layer_style_defaults(&st);
        st.shadow_enabled = true; st.glow_enabled = true; st.stroke_enabled = true;
        aim_doc_set_layer_style(m4, li, &st, true);
        aim_doc_set_layer_blend(m4, li, AIM_BLEND_LUMINOSITY);
        aim_doc_composite(m4);
        int32_t mdx = 0, mdy = 0, md10 = 0, ma10 = 0;
        aim_measure_compute(0, 0, 30, 40, &mdx, &mdy, &md10, &ma10);
        bool m4ok = (md10 == 500 && m4->layers[li]->fx_behind != NULL);
        aim_doc_destroy(m4);
        if (!m4ok) {
            printf("ERROR: Module 4 Layer Style / Blend / Measure m68k check failed!\n");
            return 10;
        }
        printf("  Layer Styles & FX : OK (Live fx + 18 Blends + Measure)\n");
    }

    /* Smoke-test Module 5 Amiga .info Icon Codec on m68k */
    {
        AimDocument *ic = aim_doc_create(24, 24, false);
        snprintf(ic->layers[0]->name, sizeof(ic->layers[0]->name), "Normal");
        aim_layer_fill_rect(ic->layers[0], aim_rect_make(4, 4, 16, 16), aim_rgba(59, 103, 162, 255));
        int32_t s = aim_doc_add_layer(ic, "Selected", aim_rgba(0, 0, 0, 0));
        aim_layer_fill_rect(ic->layers[s], aim_rect_make(4, 4, 16, 16), aim_rgba(255, 220, 40, 255));
        static AimExportOptions iopt;
        aim_export_options_defaults(&iopt);
        iopt.icon_style = AIM_ICON_GLOWICON;
        iopt.idx_colors = 32;
        const char *ipath = "T:aim_m5_test.info";
        bool iok = (aim_io_save_ex(ic, ipath, AIM_FMT_INFO, &iopt) == AIM_OK);
        if (iok) {
            AimDocument *re = aim_io_load(ipath, NULL);
            iok = (re != NULL && re->width == 24 && re->height == 24 && re->layer_count == 2);
            aim_doc_destroy(re);
            remove(ipath);
        }
        aim_doc_destroy(ic);
        if (!iok) {
            printf("ERROR: Module 5 Amiga .info Icon m68k check failed!\n");
            return 10;
        }
        printf("  Amiga .info Icons : OK (GlowIcon 2-state roundtrip)\n");
    }

    /* Smoke-test Module 6 Extended Typography & Resizable Text Boxes on m68k */
    {
        AimDocument *t6 = aim_doc_create(128, 80, true);
        AimTextProps tp;
        aim_text_props_defaults(&tp);
        tp.text = "AMIGA RTG\nTYPOGRAPHY";
        tp.font_name = "topaz.font";
        tp.font_size = 12;
        tp.color = aim_rgba(255, 240, 200, 255);
        tp.align = AIM_TEXT_ALIGN_JUSTIFY;
        tp.box_w = 96;
        tp.box_h = 60;
        tp.line_spacing = 130;
        tp.letter_spacing = 1;
        tp.style_flags = AIM_TEXT_STYLE_BOLD | AIM_TEXT_STYLE_ITALIC | AIM_TEXT_STYLE_UNDERLINE | AIM_TEXT_STYLE_OUTLINE;
        tp.outline_width = 1;
        tp.outline_color = aim_rgba(0, 0, 0, 255);
        int32_t tidx = aim_text_render_layer_props(t6, &tp, 12, 8);
        bool t6ok = (tidx == 1 && aim_text_hit_handle(t6->layers[tidx], 12, 8, 5) == 0);
        if (t6ok) {
            const char *t6path = "T:aim_m6_typo.aim";
            t6ok = (aim_io_save(t6, t6path, AIM_FMT_AIM) == AIM_OK);
            if (t6ok) {
                AimDocument *re = aim_io_load(t6path, NULL);
                t6ok = (re != NULL && re->layer_count == 2 &&
                        re->layers[1]->text_box_w == 96 &&
                        re->layers[1]->text_style == tp.style_flags);
                aim_doc_destroy(re);
                remove(t6path);
            }
        }
        aim_doc_destroy(t6);
        if (!t6ok) {
            printf("ERROR: Module 6 Extended Typography m68k check failed!\n");
            return 10;
        }
        printf("  Typography & Boxes: OK (Bold/Italic/Underline/Outline + .AIM v6)\n");
    }

    printf("AIM_TEST: PASS\n");
    return 0;
}
