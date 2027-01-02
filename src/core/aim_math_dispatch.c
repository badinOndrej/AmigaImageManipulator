/*
 * aim_math_dispatch.c — Runtime CPU/FPU detection and math backend dispatch.
 */

#include "aim_math.h"
#include <stdio.h>
#include <string.h>

#ifdef __AMIGA__
#include <exec/execbase.h>
#include <proto/exec.h>
extern struct ExecBase *SysBase;
#ifndef AFF_68060
#define AFF_68060 (1L << 7)
#endif
#endif

static bool g_has_fpu = false;
static AimMathMode g_math_mode = AIM_MATH_AUTO;
static const AimMathOps *g_active_ops = NULL;
static char g_cpu_summary[64] = "Unknown CPU";

static void detect_hardware(void) {
#ifdef __AMIGA__
    UWORD flags = SysBase ? SysBase->AttnFlags : 0;
    const char *cpu = "68000";
    if (flags & AFF_68060)      cpu = "68060";
    else if (flags & AFF_68040) cpu = "68040";
    else if (flags & AFF_68030) cpu = "68030";
    else if (flags & AFF_68020) cpu = "68020";
    else if (flags & AFF_68010) cpu = "68010";

    const char *fpu = "No FPU";
    if (flags & AFF_FPU40) {
        g_has_fpu = true;
        fpu = (flags & AFF_68060) ? "060 FPU" : "040 FPU";
    } else if (flags & AFF_68882) {
        g_has_fpu = true;
        fpu = "68882 FPU";
    } else if (flags & AFF_68881) {
        g_has_fpu = true;
        fpu = "68881 FPU";
    } else {
        g_has_fpu = false;
    }
    snprintf(g_cpu_summary, sizeof(g_cpu_summary), "%s + %s", cpu, fpu);
#else
    g_has_fpu = true;
    snprintf(g_cpu_summary, sizeof(g_cpu_summary), "Host CPU + Hardware FPU");
#endif
}

void aim_math_init(AimMathMode requested) {
    detect_hardware();
    if (!aim_math_set_mode(requested)) {
        g_math_mode = AIM_MATH_INTEGER;
        g_active_ops = aim_math_get_int();
    }
}

bool aim_math_has_fpu(void) {
    if (!g_active_ops) detect_hardware();
    return g_has_fpu;
}

const AimMathOps *aim_math_get(void) {
    if (!g_active_ops) {
        aim_math_init(AIM_MATH_AUTO);
    }
    return g_active_ops;
}

bool aim_math_set_mode(AimMathMode mode) {
    if (!g_active_ops) detect_hardware();
    if (mode == AIM_MATH_FPU) {
        if (!g_has_fpu) return false;
        g_math_mode = AIM_MATH_FPU;
        g_active_ops = aim_math_get_fpu();
        return true;
    }
    if (mode == AIM_MATH_INTEGER) {
        g_math_mode = AIM_MATH_INTEGER;
        g_active_ops = aim_math_get_int();
        return true;
    }
    /* AIM_MATH_AUTO */
    g_math_mode = AIM_MATH_AUTO;
    g_active_ops = g_has_fpu ? aim_math_get_fpu() : aim_math_get_int();
    return true;
}

AimMathMode aim_math_get_mode(void) {
    return g_math_mode;
}

const char *aim_math_cpu_summary(void) {
    if (!g_active_ops) detect_hardware();
    return g_cpu_summary;
}

const char *aim_blend_mode_name(AimBlendMode mode) {
    static const char *names[AIM_BLEND_COUNT] = {
        "Normal",
        "Multiply",
        "Screen",
        "Overlay",
        "Darken",
        "Lighten",
        "Add",
        "Subtract",
        "Difference",
        "Soft Light",
        "Hard Light",
        "Color Dodge",
        "Color Burn",
        "Exclusion",
        "Hue",
        "Saturation",
        "Color",
        "Luminosity"
    };
    if ((int)mode < 0 || mode >= AIM_BLEND_COUNT) return "Normal";
    return names[mode];
}

const char *aim_tool_name(AimToolType tool) {
    static const char *names[AIM_TOOL_COUNT] = {
        "Move",
        "Rect Sel",
        "Ellipse Sel",
        "Lasso",
        "Polygon Sel",
        "Wand",
        "Crop",
        "Bezier Pen",
        "Brush",
        "Eraser",
        "Fill",
        "Gradient",
        "Eyedropper",
        "Clone",
        "Heal Brush",
        "Smudge",
        "Dodge",
        "Burn",
        "Sponge",
        "Line",
        "Rect",
        "Ellipse",
        "Text",
        "Measure"
    };
    if ((int)tool < 0 || tool >= AIM_TOOL_COUNT) return "Move";
    return names[tool];
}
