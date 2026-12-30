/*
 * amiga_arexx.c — Classic AmigaOS ARexx Scripting Port (AIM.1) for AIM.
 *
 * Allows batch image processing and automation via standard Amiga ARexx scripts:
 *   ADDRESS 'AIM.1'
 *   OPEN 'Work:pic.png'
 *   RESIZE 320 256 BICUBIC
 *   SHARPEN 50
 *   EXPORT HAM8 'RAM:pic.iff'
 */

#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/rexxsyslib.h>
#include <rexx/storage.h>
#include <rexx/errors.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

extern struct RxsLib *RexxSysBase;

static BOOL cmd_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return FALSE;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

static const char *skip_ws(const char *s) {
    while (*s && (*s == ' ' || *s == '\t')) s++;
    return s;
}

static const char *next_token(const char *s, char *out, size_t out_sz) {
    s = skip_ws(s);
    size_t i = 0;
    if (*s == '"' || *s == '\'') {
        char q = *s++;
        while (*s && *s != q && i + 1 < out_sz) out[i++] = *s++;
        if (*s == q) s++;
    } else {
        while (*s && *s != ' ' && *s != '\t' && i + 1 < out_sz) out[i++] = *s++;
    }
    out[i] = '\0';
    return s;
}

BOOL amiga_arexx_open(AmigaApp *app) {
    if (!app) return FALSE;
    if (!RexxSysBase) {
        RexxSysBase = (struct RxsLib *)OpenLibrary((STRPTR)"rexxsyslib.library", 36);
    }
    if (!RexxSysBase) return FALSE;
    app->rexx_port = CreateMsgPort();
    if (!app->rexx_port) return FALSE;

    Forbid();
    for (int i = 1; i <= 9; i++) {
        char cand[8] = "AIM.1";
        cand[4] = (char)('0' + i);
        if (!FindPort((STRPTR)cand)) {
            strcpy(app->rexx_port_name, cand);
            app->rexx_port->mp_Node.ln_Name = app->rexx_port_name;
            app->rexx_port->mp_Node.ln_Pri  = 0;
            AddPort(app->rexx_port);
            Permit();
            return TRUE;
        }
    }
    Permit();

    DeleteMsgPort(app->rexx_port);
    app->rexx_port = NULL;
    app->rexx_port_name[0] = '\0';
    return FALSE;
}

void amiga_arexx_close(AmigaApp *app) {
    if (!app || !app->rexx_port) return;
    Forbid();
    RemPort(app->rexx_port);
    struct RexxMsg *rmsg;
    while ((rmsg = (struct RexxMsg *)GetMsg(app->rexx_port)) != NULL) {
        rmsg->rm_Result1 = RC_FATAL;
        rmsg->rm_Result2 = 0;
        ReplyMsg((struct Message *)rmsg);
    }
    Permit();
    DeleteMsgPort(app->rexx_port);
    app->rexx_port = NULL;
    app->rexx_port_name[0] = '\0';
}

static LONG execute_arexx_command(AmigaApp *app, const char *cmdline, char *res_buf, size_t res_sz) {
    if (!cmdline || !cmdline[0]) return RC_ERROR;
    char verb[32], a1[256], a2[256], a3[64], a4[64];
    const char *p = next_token(cmdline, verb, sizeof(verb));
    AimDocument *doc = app->editor.doc;

    if (cmd_eq(verb, "QUIT")) {
        app->running = FALSE;
        return RC_OK;
    }

    if (cmd_eq(verb, "GETINFO")) {
        if (!doc) return RC_ERROR;
        snprintf(res_buf, res_sz, "%ld %ld %ld %.180s",
                 (long)doc->width, (long)doc->height, (long)doc->layer_count, doc->filename);
        return RC_OK;
    }

    if (cmd_eq(verb, "NEW")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t nw = atoi(a1), nh = atoi(a2);
        if (nw < 16 || nh < 16 || nw > 2048 || nh > 2048) return RC_ERROR;
        bool white = !cmd_eq(a3, "TRANS") && !cmd_eq(a3, "BLACK");
        AimDocument *nd = aim_doc_create(nw, nh, white);
        if (!nd) return RC_ERROR;
        if (cmd_eq(a3, "BLACK")) aim_layer_fill(nd->layers[0], aim_rgba(0, 0, 0, 255));
        if (amiga_mdi_open_doc(app, nd) < 0) {
            aim_editor_set_doc(&app->editor, nd);
            if (app->active_doc_slot >= 0) app->docs[app->active_doc_slot].doc = nd;
            amiga_panels_sync_layers(app);
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_redraw_all(app);
        }
        return RC_OK;
    }

    if (cmd_eq(verb, "OPEN")) {
        next_token(p, a1, sizeof(a1));
        if (!a1[0]) return RC_ERROR;
        AimDocument *loaded = aim_io_load(a1, NULL);
        if (!loaded) return RC_WARN;
        aim_editor_set_doc(&app->editor, loaded);
        if (app->active_doc_slot >= 0) app->docs[app->active_doc_slot].doc = loaded;
        amiga_panels_sync_layers(app);
        amiga_canvas_sync_scrollbars(app);
        amiga_canvas_update_title(app);
        amiga_canvas_redraw_all(app);
        return RC_OK;
    }

    if (!doc) return RC_ERROR;

    if (cmd_eq(verb, "IMPORT")) {
        next_token(p, a1, sizeof(a1));
        if (!a1[0] || aim_io_import_layer(doc, a1) != AIM_OK) return RC_WARN;
        amiga_panels_sync_layers(app);
        amiga_canvas_redraw_all(app);
        return RC_OK;
    }

    if (cmd_eq(verb, "SAVE")) {
        next_token(p, a1, sizeof(a1));
        if (!a1[0]) return RC_ERROR;
        return (aim_io_save(doc, a1, AIM_FMT_AIM) == AIM_OK) ? RC_OK : RC_ERROR;
    }

    if (cmd_eq(verb, "EXPORT")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        if (!a1[0] || !a2[0]) return RC_ERROR;
        AimFileFormat fmt = AIM_FMT_PNG;
        if (cmd_eq(a1, "PNG"))                          fmt = AIM_FMT_PNG;
        else if (cmd_eq(a1, "JPG") || cmd_eq(a1, "JPEG")) fmt = AIM_FMT_JPEG;
        else if (cmd_eq(a1, "TGA"))                     fmt = AIM_FMT_TGA;
        else if (cmd_eq(a1, "BMP"))                     fmt = AIM_FMT_BMP;
        else if (cmd_eq(a1, "PPM"))                     fmt = AIM_FMT_PPM;
        else if (cmd_eq(a1, "ILBM") || cmd_eq(a1, "IFF")) fmt = AIM_FMT_ILBM24;
        else if (cmd_eq(a1, "HAM8"))                    fmt = AIM_FMT_HAM8;
        else if (cmd_eq(a1, "HAM6"))                    fmt = AIM_FMT_HAM6;
        else if (cmd_eq(a1, "EHB"))                     fmt = AIM_FMT_EHB;
        else if (cmd_eq(a1, "INDEXED") || cmd_eq(a1, "ILBM_IDX")) fmt = AIM_FMT_ILBM_IDX;
        else if (cmd_eq(a1, "TIFF") || cmd_eq(a1, "TIF")) fmt = AIM_FMT_TIFF;
        else if (cmd_eq(a1, "GIF"))                     fmt = AIM_FMT_GIF;
        else if (cmd_eq(a1, "PSD"))                     fmt = AIM_FMT_PSD;
        else return RC_ERROR;
        return (aim_io_save_ex(doc, a2, fmt, &app->export_opts) == AIM_OK) ? RC_OK : RC_ERROR;
    }

    if (cmd_eq(verb, "SCALELAYER")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        int32_t nw = atoi(a1), nh = atoi(a2);
        if (nw < 2 || nh < 2 || nw > 4096 || nh > 4096) return RC_ERROR;
        if (!aim_transform_scale_layer(doc, doc->active_layer, nw, nh, true)) return RC_ERROR;
        amiga_panels_draw_layers(app);
        amiga_canvas_redraw_all(app);
        return RC_OK;
    }

    if (cmd_eq(verb, "MOVELAYER")) {
        p = next_token(p, a1, sizeof(a1));
        next_token(p, a2, sizeof(a2));
        aim_doc_set_layer_offset(doc, doc->active_layer, atoi(a1), atoi(a2));
        amiga_canvas_redraw_all(app);
        return RC_OK;
    }

    if (cmd_eq(verb, "RESIZE")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        int32_t nw = atoi(a1), nh = atoi(a2);
        bool bicubic = cmd_eq(a3, "BICUBIC");
        bool ok = bicubic ? aim_transform_resize_image_bicubic(doc, nw, nh)
                          : aim_transform_resize_image(doc, nw, nh);
        if (!ok) return RC_ERROR;
        amiga_panels_sync_layers(app);
        amiga_canvas_sync_scrollbars(app);
        amiga_canvas_update_title(app);
        amiga_canvas_redraw_all(app);
        return RC_OK;
    }

    if (cmd_eq(verb, "CROP")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        p = next_token(p, a3, sizeof(a3));
        next_token(p, a4, sizeof(a4));
        if (!aim_transform_crop_canvas(doc, aim_rect_make(atoi(a1), atoi(a2), atoi(a3), atoi(a4)), true))
            return RC_ERROR;
        amiga_panels_sync_layers(app);
        amiga_canvas_sync_scrollbars(app);
        amiga_canvas_update_title(app);
        amiga_canvas_redraw_all(app);
        return RC_OK;
    }

    if (cmd_eq(verb, "FLIP")) {
        next_token(p, a1, sizeof(a1));
        bool h = cmd_eq(a1, "H") || cmd_eq(a1, "HORIZ");
        aim_transform_flip_layer(doc, doc->active_layer, h, !h);
        amiga_canvas_flush_dirty(app);
        return RC_OK;
    }

    if (cmd_eq(verb, "ROTATE")) {
        next_token(p, a1, sizeof(a1));
        int32_t deg = atoi(a1);
        if (deg == 90)       aim_transform_rotate_90(doc, true);
        else if (deg == -90 || deg == 270) aim_transform_rotate_90(doc, false);
        else if (deg == 180) aim_transform_rotate_180(doc);
        else                 aim_transform_rotate_layer_free(doc, doc->active_layer, deg * 10);
        amiga_canvas_sync_scrollbars(app);
        amiga_canvas_update_title(app);
        amiga_canvas_redraw_all(app);
        return RC_OK;
    }

    if (cmd_eq(verb, "FLATTEN")) {
        aim_doc_flatten(doc);
        amiga_panels_sync_layers(app);
        amiga_canvas_redraw_all(app);
        return RC_OK;
    }
    if (cmd_eq(verb, "BLUR")) {
        next_token(p, a1, sizeof(a1));
        int32_t rad = atoi(a1);
        if (rad < 1) rad = 2;
        aim_filter_gaussian_blur(doc, rad * 256);
        amiga_canvas_flush_dirty(app);
        return RC_OK;
    }
    if (cmd_eq(verb, "SHARPEN")) {
        next_token(p, a1, sizeof(a1));
        int32_t pct = atoi(a1);
        if (pct < 10) pct = 60;
        aim_filter_sharpen(doc, pct);
        amiga_canvas_flush_dirty(app);
        return RC_OK;
    }
    if (cmd_eq(verb, "GRAYSCALE")) {
        aim_filter_grayscale(doc);
        amiga_canvas_flush_dirty(app);
        return RC_OK;
    }
    if (cmd_eq(verb, "INVERT")) {
        aim_filter_invert(doc);
        amiga_canvas_flush_dirty(app);
        return RC_OK;
    }
    if (cmd_eq(verb, "NOISE")) {
        next_token(p, a1, sizeof(a1));
        int32_t s = atoi(a1);
        if (s < 1) s = 24;
        aim_filter_add_noise(doc, s, false, false);
        amiga_canvas_flush_dirty(app);
        return RC_OK;
    }
    if (cmd_eq(verb, "PIXELATE")) {
        next_token(p, a1, sizeof(a1));
        int32_t bs = atoi(a1);
        if (bs < 2) bs = 8;
        aim_filter_pixelate(doc, bs);
        amiga_canvas_flush_dirty(app);
        return RC_OK;
    }
    if (cmd_eq(verb, "COLORTOALPHA")) {
        p = next_token(p, a1, sizeof(a1));
        p = next_token(p, a2, sizeof(a2));
        next_token(p, a3, sizeof(a3));
        aim_filter_color_to_alpha(doc, aim_rgba(aim_clamp_u8(atoi(a1)),
                                                aim_clamp_u8(atoi(a2)),
                                                aim_clamp_u8(atoi(a3)), 255), 0, 255);
        amiga_canvas_flush_dirty(app);
        return RC_OK;
    }

    return RC_WARN;
}

void amiga_arexx_handle(AmigaApp *app) {
    if (!app || !app->rexx_port || !RexxSysBase) return;
    struct RexxMsg *rmsg;
    while ((rmsg = (struct RexxMsg *)GetMsg(app->rexx_port)) != NULL) {
        char res_buf[256];
        res_buf[0] = '\0';
        LONG rc = RC_OK;

        if ((rmsg->rm_Action & RXCODEMASK) == RXCOMM && rmsg->rm_Args[0]) {
            rc = execute_arexx_command(app, (const char *)rmsg->rm_Args[0],
                                       res_buf, sizeof(res_buf));
        }

        rmsg->rm_Result1 = rc;
        rmsg->rm_Result2 = 0;
        if (rc == RC_OK && (rmsg->rm_Action & RXFF_RESULT) && res_buf[0]) {
            rmsg->rm_Result2 = (LONG)CreateArgstring((CONST_STRPTR)res_buf, (ULONG)strlen(res_buf));
        }
        ReplyMsg((struct Message *)rmsg);
    }
}
