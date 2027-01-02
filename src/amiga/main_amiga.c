/*
 * main_amiga.c — AIM (Amiga Image Manipulator) AmigaOS 3.x RTG Entry Point.
 *
 * Supports Workbench ToolTypes (icon.library), Workbench AppWindow drag-and-drop
 * (workbench.library), ENVARC:AIM.prefs window layout persistence, Spacebar
 * panning, NewMouse wheel zoom, custom RTG widgets, and optional 68881+ FPU.
 */

#include "amiga_app.h"

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/cybergraphics.h>
#include <proto/asl.h>
#include <proto/datatypes.h>
#include <proto/diskfont.h>
#include <proto/icon.h>
#include <proto/wb.h>
#include <proto/utility.h>
#include <proto/rexxsyslib.h>
#include <workbench/startup.h>
#include <devices/inputevent.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

const char g_amiga_ver[] = "$VER: AIM " AIM_VERSION_STR " (02.01.2027) Amiga Image Manipulator RTG";

/* Request automatic 64 KB stack via libnix swapstack so launching from a
 * default 4 KB Workbench icon or Shell never overflows the stack! */
unsigned long __stack = 65536;

struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase       *GfxBase       = NULL;
struct Library       *GadToolsBase  = NULL;
struct Library       *CyberGfxBase  = NULL;
struct Library       *AslBase       = NULL;
struct Library       *DataTypesBase = NULL;
struct Library       *DiskfontBase  = NULL;
struct Library       *IconBase      = NULL;
struct Library       *WorkbenchBase = NULL;
struct Library       *KeymapBase    = NULL;
struct RxsLib        *RexxSysBase   = NULL;
/* UtilityBase is auto-opened by libnix before main() (used by libnix strcasecmp);
 * defining it here would shadow libnix's auto-opener and leave it NULL during init! */
extern struct Library *UtilityBase;

static BOOL open_libraries(void) {
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((STRPTR)"intuition.library", 39);
    GfxBase       = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 39);
    GadToolsBase  = OpenLibrary((STRPTR)"gadtools.library", 39);
    CyberGfxBase  = OpenLibrary((STRPTR)"cybergraphics.library", 41);
    AslBase       = OpenLibrary((STRPTR)"asl.library", 38);
    DataTypesBase = OpenLibrary((STRPTR)"datatypes.library", 39);
    DiskfontBase  = OpenLibrary((STRPTR)"diskfont.library", 36);
    IconBase      = OpenLibrary((STRPTR)"icon.library", 36);
    WorkbenchBase = OpenLibrary((STRPTR)"workbench.library", 36);
    KeymapBase    = OpenLibrary((STRPTR)"keymap.library", 36);
    amiga_locale_open();

    if (!IntuitionBase || !GfxBase || !GadToolsBase || !CyberGfxBase) {
        if (IntuitionBase) {
            struct EasyStruct es = {
                sizeof(struct EasyStruct), 0,
                (STRPTR)"AIM Startup Error",
                (STRPTR)"AIM requires AmigaOS 3.0+ (V39)\nand cybergraphics.library V41+ (CyberGraphX or Picasso96).",
                (STRPTR)"OK"
            };
            EasyRequestArgs(NULL, &es, NULL, NULL);
        }
        return FALSE;
    }
    return TRUE;
}

static void close_libraries(void) {
    amiga_locale_close();
    if (RexxSysBase)   { CloseLibrary((struct Library *)RexxSysBase); RexxSysBase = NULL; }
    if (KeymapBase)    { CloseLibrary(KeymapBase);    KeymapBase    = NULL; }
    if (WorkbenchBase) { CloseLibrary(WorkbenchBase); WorkbenchBase = NULL; }
    if (IconBase)      { CloseLibrary(IconBase);      IconBase      = NULL; }
    if (DiskfontBase)  { CloseLibrary(DiskfontBase);  DiskfontBase  = NULL; }
    if (DataTypesBase) { CloseLibrary(DataTypesBase); DataTypesBase = NULL; }
    if (AslBase)       { CloseLibrary(AslBase);       AslBase       = NULL; }
    if (CyberGfxBase)  { CloseLibrary(CyberGfxBase);  CyberGfxBase  = NULL; }
    if (GadToolsBase)  { CloseLibrary(GadToolsBase);  GadToolsBase  = NULL; }
    if (GfxBase)       { CloseLibrary((struct Library *)GfxBase); GfxBase = NULL; }
    if (IntuitionBase) { CloseLibrary((struct Library *)IntuitionBase); IntuitionBase = NULL; }
}

static BOOL str_eq_ci(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return FALSE;
        a++; b++;
    }
    return *a == '\0' && *b == '\0';
}

void amiga_save_prefs(AmigaApp *app) {
    if (!app) return;
    if (app->win_canvas) {
        app->prefs.win_canvas = (AimWindowGeom){
            app->win_canvas->LeftEdge, app->win_canvas->TopEdge,
            app->win_canvas->Width, app->win_canvas->Height
        };
    }
    if (app->win_tools) {
        app->prefs.win_tools = (AimWindowGeom){
            app->win_tools->LeftEdge, app->win_tools->TopEdge,
            app->win_tools->Width, app->win_tools->Height
        };
    }
    if (app->win_layers) {
        app->prefs.win_layers = (AimWindowGeom){
            app->win_layers->LeftEdge, app->win_layers->TopEdge,
            app->win_layers->Width, app->win_layers->Height
        };
    }
    if (app->win_color) {
        app->prefs.win_color = (AimWindowGeom){
            app->win_color->LeftEdge, app->win_color->TopEdge,
            app->win_color->Width, app->win_color->Height
        };
    }
    app->prefs.math_mode = aim_math_get_mode();
    memcpy(app->prefs.swatches, app->editor.swatches, sizeof(app->prefs.swatches));
    aim_prefs_save(&app->prefs, "ENVARC:AIM.prefs");
}

static void handle_app_messages(AmigaApp *app) {
    if (!app->app_port) return;
    struct AppMessage *amsg;
    while ((amsg = (struct AppMessage *)GetMsg(app->app_port)) != NULL) {
        for (LONG i = 0; i < amsg->am_NumArgs; i++) {
            struct WBArg *arg = &amsg->am_ArgList[i];
            char path[256];
            path[0] = '\0';
            if (arg->wa_Lock && NameFromLock(arg->wa_Lock, (STRPTR)path, sizeof(path))) {
                if (arg->wa_Name && arg->wa_Name[0]) {
                    AddPart((STRPTR)path, arg->wa_Name, sizeof(path));
                }
                amiga_busy_begin(app, NULL, "Loading dropped file...");
                AimDocument *loaded = aim_io_load(path, NULL);
                if (loaded) {
                    amiga_busy_set_msg(app, "Rendering canvas...");
                    if (amiga_mdi_open_doc(app, loaded) < 0) {
                        aim_editor_set_doc(&app->editor, loaded);
                        if (app->active_doc_slot >= 0) app->docs[app->active_doc_slot].doc = loaded;
                        if (app->prefs.native_rtg_blit && app->rtg_native_fmt != AIM_PIXFMT_NONE) {
                            aim_doc_set_native_format(loaded, app->rtg_native_fmt);
                        }
                        amiga_panels_sync_layers(app);
                        amiga_canvas_sync_scrollbars(app);
                        amiga_canvas_redraw_all(app);
                    }
                    amiga_busy_end(app, NULL);
                    amiga_record_recent_file(app, path);
                } else {
                    amiga_busy_end(app, NULL);
                }
            }
        }
        ReplyMsg((struct Message *)amsg);
    }
}

/* Record a single intermediate freehand stroke point (brush/eraser/clone/heal/smudge/tone/lasso)
 * WITHOUT triggering composite/blit yet so queued MOUSEMOVE bursts flush in one pass! */
static void handle_canvas_freehand_point(AmigaApp *app, WORD mx, WORD my) {
    struct Window *win = app->win_canvas;
    if (!win) return;
    int32_t vox, voy, inner_w, inner_h;
    amiga_canvas_viewport_rect(app, win, &vox, &voy, &inner_w, &inner_h);
    int32_t vx = (int32_t)mx - vox;
    int32_t vy = (int32_t)my - voy;
    bool inside = (vx >= 0 && vy >= 0 && vx < inner_w && vy < inner_h);
    int32_t dx, dy;
    aim_editor_view_to_doc(&app->editor, vx, vy, &dx, &dy);
    aim_editor_pointer_hover(&app->editor, dx, dy, inside);
    if (app->editor.dragging) {
        aim_editor_pointer_move(&app->editor, dx, dy);
    }
}

static void flush_canvas_freehand_burst(AmigaApp *app) {
    if (!app || !app->win_canvas) return;
    if (app->editor.active_tool == AIM_TOOL_LASSO) {
        amiga_canvas_redraw_all(app);
    } else {
        /* Keep brush dabs full-res (small dirty rect -> fast, zero full-stroke refine stall on SELECTUP!) */
        amiga_canvas_flush_dirty_interactive(app, FALSE);
    }
}

static void handle_canvas_mouse(AmigaApp *app, ULONG cl, UWORD code, UWORD qual, WORD mx, WORD my) {
    struct Window *win = app->win_canvas;
    if (!win) return;

    int32_t vox, voy, inner_w, inner_h;
    amiga_canvas_viewport_rect(app, win, &vox, &voy, &inner_w, &inner_h);
    int32_t vx = (int32_t)mx - vox;
    int32_t vy = (int32_t)my - voy;
    bool inside = (vx >= 0 && vy >= 0 && vx < inner_w && vy < inner_h);
    int32_t dx, dy;
    aim_editor_view_to_doc(&app->editor, vx, vy, &dx, &dy);

    /* Dragging a new guide off the top/left ruler or moving an existing guide */
    if (app->guide_dragging) {
        AimDocument *gdoc = app->editor.doc;
        if (cl == IDCMP_MOUSEMOVE) {
            app->guide_drag_pos = app->guide_drag_vert ? dx : dy;
            if (gdoc && app->guide_drag_idx >= 0 && app->guide_drag_idx < gdoc->guide_count) {
                gdoc->guides[app->guide_drag_idx].pos = app->guide_drag_pos;
            }
            amiga_canvas_redraw_all(app);
            return;
        } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTUP) {
            app->guide_dragging = FALSE;
            if (gdoc) {
                int32_t pos = app->guide_drag_vert ? dx : dy;
                int32_t max_c = app->guide_drag_vert ? gdoc->width : gdoc->height;
                if (inside && pos >= 0 && pos <= max_c) {
                    if (app->guide_drag_idx >= 0 && app->guide_drag_idx < gdoc->guide_count) {
                        gdoc->guides[app->guide_drag_idx].pos = pos;
                    } else {
                        app->prefs.show_guides = true;
                        aim_doc_add_guide(gdoc, app->guide_drag_vert != FALSE, pos);
                    }
                } else if (app->guide_drag_idx >= 0) {
                    /* Dragged guide back onto ruler / outside viewport -> delete it! */
                    aim_doc_remove_guide(gdoc, app->guide_drag_idx);
                }
            }
            app->guide_drag_idx = -1;
            amiga_canvas_redraw_all(app);
            return;
        }
    }

    if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN && app->editor.doc) {
        /* Pull horizontal guide from top ruler or vertical guide from left ruler */
        if (app->prefs.show_rulers) {
            if (my >= win->BorderTop && my < voy && mx >= vox && mx < vox + inner_w) {
                app->guide_dragging  = TRUE;
                app->guide_drag_idx  = -1;
                app->guide_drag_vert = FALSE;
                app->guide_drag_pos  = dy;
                app->prefs.show_guides = true;
                return;
            }
            if (mx >= win->BorderLeft && mx < vox && my >= voy && my < voy + inner_h) {
                app->guide_dragging  = TRUE;
                app->guide_drag_idx  = -1;
                app->guide_drag_vert = TRUE;
                app->guide_drag_pos  = dx;
                app->prefs.show_guides = true;
                return;
            }
        }
        /* Grab existing guide with Move tool */
        if (inside && !app->space_held && app->editor.active_tool == AIM_TOOL_MOVE &&
            app->prefs.show_guides && app->editor.doc->guide_count > 0) {
            int32_t z = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;
            int32_t tol = (5 * 100) / z;
            if (tol < 2) tol = 2;
            int32_t gi = aim_doc_find_guide(app->editor.doc, true, dx, tol);
            if (gi >= 0) {
                app->guide_dragging  = TRUE;
                app->guide_drag_idx  = gi;
                app->guide_drag_vert = TRUE;
                app->guide_drag_pos  = dx;
                return;
            }
            gi = aim_doc_find_guide(app->editor.doc, false, dy, tol);
            if (gi >= 0) {
                app->guide_dragging  = TRUE;
                app->guide_drag_idx  = gi;
                app->guide_drag_vert = FALSE;
                app->guide_drag_pos  = dy;
                return;
            }
        }
    }

    /* Optional guide snapping for alignment-sensitive tools */
    if (inside && app->editor.doc && app->prefs.show_guides && app->prefs.snap_guides &&
        app->editor.doc->guide_count > 0) {
        AimToolType t = app->editor.active_tool;
        if (t == AIM_TOOL_MARQUEE || t == AIM_TOOL_ELLIPSE_SEL || t == AIM_TOOL_CROP ||
            t == AIM_TOOL_LINE || t == AIM_TOOL_RECT || t == AIM_TOOL_ELLIPSE ||
            t == AIM_TOOL_PEN || t == AIM_TOOL_TEXT || t == AIM_TOOL_MOVE) {
            int32_t z = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;
            int32_t stol = (6 * 100) / z;
            if (stol < 3) stol = 3;
            aim_doc_snap_point(app->editor.doc, &dx, &dy, stol);
        }
    }

    /* Spacebar + Left-Drag panning */
    if (app->space_held || app->panning) {
        if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN && inside) {
            app->panning = TRUE;
            amiga_canvas_update_overlay(app); /* Cleanly erase brush/text overlay before panning */
            app->pan_start_mx = mx;
            app->pan_start_my = my;
            app->pan_orig_x = app->editor.pan_x;
            app->pan_orig_y = app->editor.pan_y;
            return;
        } else if (cl == IDCMP_MOUSEMOVE && app->panning) {
            amiga_canvas_set_pan(app,
                                 app->pan_orig_x + (mx - app->pan_start_mx),
                                 app->pan_orig_y + (my - app->pan_start_my));
            return;
        } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTUP && app->panning) {
            app->panning = FALSE;
            amiga_canvas_sync_scrollbars(app);
            if (inside) {
                amiga_canvas_win_to_doc(app, mx, my, &dx, &dy);
                app->editor.hover_doc_x = dx;
                app->editor.hover_doc_y = dy;
                app->editor.hover_valid = true;
            }
            amiga_canvas_update_overlay(app);
            return;
        }
    }

    bool is_sel_tool = (app->editor.active_tool == AIM_TOOL_MARQUEE ||
                        app->editor.active_tool == AIM_TOOL_ELLIPSE_SEL ||
                        app->editor.active_tool == AIM_TOOL_LASSO ||
                        app->editor.active_tool == AIM_TOOL_POLY_SEL ||
                        app->editor.active_tool == AIM_TOOL_WAND);

    if (cl == IDCMP_MOUSEBUTTONS) {
        if (code == SELECTDOWN && inside) {
            /* Push out any pending idle thumbnail refresh whenever user starts a new stroke/click */
            if (app->defer_layers_thumb || app->defer_nav_thumb) {
                app->defer_ticks = 8;
            }
            bool shift_held = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
            bool alt_held   = (qual & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) != 0;
            if (app->editor.active_tool == AIM_TOOL_TEXT && app->editor.doc) {
                amiga_panels_commit_strings(app);
                AimLayer *act = aim_doc_active_layer(app->editor.doc);
                int32_t z = app->editor.zoom_pct > 0 ? app->editor.zoom_pct : 100;
                int32_t htol = (7 * 100) / z;
                if (htol < 5) htol = 5;

                /* 1. Check 8 resize handles (or Alt+drag move / click-to-type) on active text layer */
                if (!app->text_place_new && act && act->is_text_layer && act->visible && !act->locked) {
                    int32_t hhit = aim_text_hit_handle(act, dx, dy, htol);
                    if (hhit >= 0 && hhit <= 7) {
                        AimRect fr;
                        if (aim_text_layer_frame(act, &fr)) {
                            app->text_edit_active = FALSE;
                            app->text_edit_undo_saved = FALSE;
                            app->text_box_dragging = TRUE;
                            app->text_drag_mode = hhit;
                            app->text_drag_orig = fr;
                            app->text_drag_cur  = fr;
                            app->text_drag_start_dx = dx;
                            app->text_drag_start_dy = dy;
                            amiga_canvas_redraw_all(app);
                            return;
                        }
                    } else if (hhit == 8) {
                        if (alt_held) {
                            AimRect fr;
                            if (aim_text_layer_frame(act, &fr)) {
                                app->text_edit_active = FALSE;
                                app->text_edit_undo_saved = FALSE;
                                app->text_box_dragging = TRUE;
                                app->text_drag_mode = 8;
                                app->text_drag_orig = fr;
                                app->text_drag_cur  = fr;
                                app->text_drag_start_dx = dx;
                                app->text_drag_start_dy = dy;
                                amiga_canvas_redraw_all(app);
                                return;
                            }
                        }
                        /* Direct on-canvas click-to-place-caret editing */
                        app->text_edit_active = TRUE;
                        app->text_edit_undo_saved = FALSE;
                        app->text_caret_pos = aim_text_caret_from_point(act, dx, dy);
                        amiga_panels_sync_text_from_layer(app, FALSE);
                        amiga_panels_draw_tools(app);
                        amiga_canvas_redraw_all(app);
                        return;
                    }
                }

                /* 2. Clicked another existing editable text layer -> select & begin direct typing */
                int32_t hit_txt = (!app->text_place_new)
                                  ? aim_text_hit_test(app->editor.doc, dx, dy) : -1;
                if (hit_txt >= 0) {
                    app->editor.doc->active_layer = hit_txt;
                    AimLayer *nl = aim_doc_active_layer(app->editor.doc);
                    app->text_edit_active = TRUE;
                    app->text_edit_undo_saved = FALSE;
                    app->text_caret_pos = nl ? aim_text_caret_from_point(nl, dx, dy) : 0;
                    amiga_panels_sync_text_from_layer(app, FALSE);
                    amiga_panels_sync_layers(app);
                    amiga_panels_draw_tools(app);
                    amiga_canvas_redraw_all(app);
                } else {
                    /* 3. Drag out a new resizable text box (or single-click for point text) */
                    app->text_edit_active = FALSE;
                    app->text_edit_undo_saved = FALSE;
                    app->text_box_dragging = TRUE;
                    app->text_drag_mode = -2;
                    app->text_drag_orig = aim_rect_make(dx, dy, 0, 0);
                    app->text_drag_cur  = aim_rect_make(dx, dy, 0, 0);
                    app->text_drag_start_dx = dx;
                    app->text_drag_start_dy = dy;
                    amiga_canvas_redraw_all(app);
                }
                return;
            }
            aim_editor_pointer_down_mod(&app->editor, dx, dy, shift_held, alt_held);
            if (app->editor.active_tool == AIM_TOOL_EYEDROPPER) {
                amiga_colorwheel_redraw(app);
            } else if (app->editor.active_tool == AIM_TOOL_POLY_SEL ||
                       app->editor.active_tool == AIM_TOOL_PEN) {
                amiga_panels_draw_tools(app);
                amiga_canvas_redraw_all(app);
            } else if (app->editor.active_tool == AIM_TOOL_CROP) {
                amiga_canvas_redraw_all(app);
                amiga_canvas_update_title(app);
            } else if (app->editor.active_tool == AIM_TOOL_MEASURE) {
                amiga_panels_draw_tools(app);
                amiga_canvas_redraw_all(app);
            } else if (is_sel_tool) {
                amiga_canvas_redraw_all(app);
            } else {
                amiga_canvas_flush_dirty_interactive(app, FALSE);
            }
        } else if (code == SELECTUP && app->text_box_dragging) {
            int32_t mode = app->text_drag_mode;
            AimRect cur  = app->text_drag_cur;
            app->text_box_dragging = FALSE;
            app->text_drag_mode = 0;

            if (app->editor.doc) {
                if (mode == -2) {
                    /* Create new resizable text box (if dragged >= 14px) or point text (single click).
                     * Never replicate settings from a previously selected text layer! */
                    if (app->text_from_existing_layer) {
                        amiga_panels_reset_new_text_defaults(app);
                    }
                    app->text_place_new = FALSE;
                    AimTextProps tp;
                    aim_text_props_defaults(&tp);
                    tp.text           = app->editor.text_string;
                    tp.font_name      = app->editor.font_name;
                    tp.font_size      = app->editor.font_size;
                    tp.color          = app->editor.fg_color;
                    tp.align          = app->editor.text_align;
                    tp.line_spacing   = app->editor.text_line_spacing;
                    tp.letter_spacing = app->editor.text_letter_spacing;
                    tp.style_flags    = app->editor.text_style;
                    tp.outline_width  = app->editor.text_outline_width;
                    tp.outline_color  = app->editor.text_outline_color;
                    int32_t px = app->text_drag_start_dx;
                    int32_t py = app->text_drag_start_dy;
                    if (cur.w >= 14 || cur.h >= 14) {
                        px = cur.x;
                        py = cur.y;
                        tp.box_w = cur.w >= 32 ? cur.w : 32;
                        int32_t min_h = tp.font_size + 8;
                        tp.box_h = cur.h >= min_h ? cur.h : min_h;
                    }
                    int32_t idx = aim_text_render_layer_props(app->editor.doc, &tp, px, py);
                    if (idx >= 0) {
                        AimLayer *nl = app->editor.doc->layers[idx];
                        app->text_from_existing_layer = TRUE;
                        app->text_edit_active = TRUE;
                        app->text_edit_undo_saved = FALSE;
                        app->text_caret_pos = nl ? (int32_t)strlen(nl->text_string) : 0;
                    }
                } else if (mode >= 0 && mode <= 8) {
                    AimLayer *act = aim_doc_active_layer(app->editor.doc);
                    if (act && act->is_text_layer && !act->locked) {
                        AimTextProps tp;
                        aim_text_props_from_layer(act, &tp);
                        int32_t new_tx = cur.x - act->offset_x;
                        int32_t new_ty = cur.y - act->offset_y;
                        if (mode <= 7) {
                            tp.box_w = cur.w >= 24 ? cur.w : 24;
                            tp.box_h = cur.h >= 16 ? cur.h : 16;
                        }
                        aim_text_update_layer_props(app->editor.doc, app->editor.doc->active_layer,
                                                    &tp, new_tx, new_ty, true);
                    }
                }
                amiga_panels_sync_layers(app);
                amiga_panels_draw_tools(app);
                amiga_canvas_redraw_all(app);
            }
            return;
        } else if (code == SELECTUP && app->editor.dragging) {
            /* Multi-Document MDI: dragging active layer with Move tool and releasing over
             * another open AIM canvas window clones & drops the layer into that document! */
            if (app->editor.active_tool == AIM_TOOL_MOVE && amiga_mdi_doc_count(app) >= 2) {
                int32_t sx = app->screen->MouseX;
                int32_t sy = app->screen->MouseY;
                int32_t src_slot = app->active_doc_slot;
                for (int32_t i = 0; i < AIM_MAX_DOCS; i++) {
                    if (i == src_slot || !app->docs[i].used || !app->docs[i].win) continue;
                    struct Window *tw = app->docs[i].win;
                    if (sx >= tw->LeftEdge + tw->BorderLeft &&
                        sx <  tw->LeftEdge + tw->Width - tw->BorderRight &&
                        sy >= tw->TopEdge + tw->BorderTop &&
                        sy <  tw->TopEdge + tw->Height - tw->BorderBottom) {
                        /* Restore original layer position in source doc before transferring */
                        aim_doc_set_layer_offset(app->editor.doc, app->editor.doc->active_layer,
                                                 app->editor.move_orig_ox, app->editor.move_orig_oy);
                        app->editor.dragging = false;
                        aim_doc_undo_commit(app->editor.doc);
                        amiga_canvas_redraw_slot(app, src_slot);

                        int32_t tvx = sx - (tw->LeftEdge + tw->BorderLeft);
                        int32_t tvy = sy - (tw->TopEdge + tw->BorderTop);
                        int32_t tz  = app->docs[i].zoom_pct > 0 ? app->docs[i].zoom_pct : 100;
                        int32_t tdx = ((tvx - app->docs[i].pan_x) * 100) / tz;
                        int32_t tdy = ((tvy - app->docs[i].pan_y) * 100) / tz;
                        amiga_mdi_transfer_layer(app, src_slot, i, tdx, tdy, TRUE);
                        return;
                    }
                }
            }
            aim_editor_pointer_up(&app->editor, dx, dy);
            if (app->move_used_draft && app->editor.doc) {
                aim_doc_mark_dirty(app->editor.doc, app->move_draft_dirty);
                app->move_used_draft = FALSE;
                app->move_draft_dirty = aim_rect_make(0, 0, 0, 0);
            }
            if (app->editor.active_tool == AIM_TOOL_CROP) {
                amiga_panels_draw_tools(app);
                amiga_canvas_update_title(app);
                amiga_canvas_redraw_all(app);
            } else if (app->editor.active_tool == AIM_TOOL_PEN ||
                       app->editor.active_tool == AIM_TOOL_MEASURE) {
                amiga_panels_draw_tools(app);
                amiga_canvas_redraw_all(app);
            } else if (is_sel_tool) {
                amiga_canvas_redraw_all(app);
            } else {
                amiga_canvas_flush_dirty(app);
                amiga_canvas_draw_status_bar(app);
                if (app->prefs.show_rulers) amiga_canvas_draw_rulers(app);
                amiga_canvas_update_overlay(app);
                amiga_defer_thumbs(app, TRUE, TRUE);
                if (app->win_history) amiga_history_redraw(app);
            }
        }
    } else if (cl == IDCMP_MOUSEMOVE) {
        aim_editor_pointer_hover(&app->editor, dx, dy, inside);
        if (app->text_box_dragging) {
            int32_t mode = app->text_drag_mode;
            AimRect r = app->text_drag_orig;
            if (mode == -2) {
                int32_t x0 = app->text_drag_start_dx < dx ? app->text_drag_start_dx : dx;
                int32_t y0 = app->text_drag_start_dy < dy ? app->text_drag_start_dy : dy;
                int32_t x1 = app->text_drag_start_dx > dx ? app->text_drag_start_dx : dx;
                int32_t y1 = app->text_drag_start_dy > dy ? app->text_drag_start_dy : dy;
                r = aim_rect_make(x0, y0, x1 - x0, y1 - y0);
            } else if (mode == 8) {
                r.x += (dx - app->text_drag_start_dx);
                r.y += (dy - app->text_drag_start_dy);
            } else if (mode >= 0 && mode <= 7) {
                int32_t x0 = r.x, y0 = r.y, x1 = r.x + r.w, y1 = r.y + r.h;
                int32_t ddx = dx - app->text_drag_start_dx;
                int32_t ddy = dy - app->text_drag_start_dy;
                if (mode == 0 || mode == 6 || mode == 7) x0 += ddx;
                if (mode == 2 || mode == 3 || mode == 4) x1 += ddx;
                if (mode == 0 || mode == 1 || mode == 2) y0 += ddy;
                if (mode == 4 || mode == 5 || mode == 6) y1 += ddy;
                if (x1 - x0 < 24) {
                    if (mode == 0 || mode == 6 || mode == 7) x0 = x1 - 24;
                    else x1 = x0 + 24;
                }
                if (y1 - y0 < 16) {
                    if (mode == 0 || mode == 1 || mode == 2) y0 = y1 - 16;
                    else y1 = y0 + 16;
                }
                r = aim_rect_make(x0, y0, x1 - x0, y1 - y0);
            }
            amiga_canvas_xor_text_box(app);
            app->text_drag_cur = r;
            amiga_canvas_xor_text_box(app);
            return;
        }
        if (!app->editor.dragging) {
            amiga_canvas_draw_status_bar(app);
            if (app->prefs.show_rulers) amiga_canvas_draw_rulers(app);
        }
        if (app->editor.dragging) {
            aim_editor_pointer_move(&app->editor, dx, dy);
            if (app->editor.active_tool == AIM_TOOL_CROP) {
                amiga_canvas_update_overlay(app);
                amiga_canvas_update_title(app);
            } else if (app->editor.active_tool == AIM_TOOL_MOVE) {
                amiga_canvas_flush_dirty_interactive(app, TRUE);
            } else if (app->editor.active_tool == AIM_TOOL_PEN ||
                       app->editor.active_tool == AIM_TOOL_MEASURE) {
                amiga_canvas_redraw_all(app);
                if (app->editor.active_tool == AIM_TOOL_MEASURE) {
                    amiga_panels_draw_tools(app);
                }
            } else if (is_sel_tool) {
                amiga_canvas_redraw_all(app);
            } else if (aim_tool_has_rubberband(app->editor.active_tool)) {
                amiga_canvas_update_overlay(app);
            } else {
                amiga_canvas_flush_dirty_interactive(app, FALSE);
            }
        } else {
            amiga_canvas_update_overlay(app);
        }
    }
}

static void select_tool_shortcut(AmigaApp *app, AimToolType tool) {
    if (!app || app->editor.active_tool == tool) return;
    if (app->text_edit_active) amiga_text_stop_editing(app);
    AimToolType prev = app->editor.active_tool;
    app->editor.active_tool = tool;
    app->text_place_new = FALSE;
    if (tool == AIM_TOOL_TEXT) {
        AimLayer *act_t = app->editor.doc ? aim_doc_active_layer(app->editor.doc) : NULL;
        if (act_t && act_t->is_text_layer) {
            amiga_panels_sync_text_from_layer(app, FALSE);
        } else if (app->text_from_existing_layer) {
            amiga_panels_reset_new_text_defaults(app);
        }
    }
    amiga_panels_sync_tools(app);
    amiga_canvas_update_title(app);
    amiga_canvas_draw_status_bar(app);
    if (prev == AIM_TOOL_TEXT || tool == AIM_TOOL_TEXT) {
        amiga_canvas_redraw_all(app);
    } else {
        amiga_canvas_update_overlay(app);
    }
}

static void handle_rawkey(AmigaApp *app, UWORD code, UWORD qual) {
    /* Spacebar up (0xC0) always clears hand-panning */
    if (code == 0xC0) { app->space_held = FALSE; app->panning = FALSE; return; }
    if (code & 0x80) return; /* Ignore other key-up transitions */

    /* Direct on-canvas typing intercepts keys (including Space, Return, Arrows, Backspace, Delete, Esc) */
    if (app->text_edit_active && amiga_text_handle_rawkey(app, code, qual)) {
        return;
    }

    /* Spacebar down (0x40) for hand-panning */
    if (code == 0x40) { app->space_held = TRUE; return; }

    /* Ctrl+0 -> Zoom Fit-to-Window */
    if (code == 0x0A && (qual & IEQUALIFIER_CONTROL)) {
        amiga_canvas_zoom_fit(app);
        return;
    }
    /* F6 / Shift+F6 -> Next / Previous MDI Document Window */
    if (code == 0x55) {
        BOOL shift = (qual & (IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT)) != 0;
        amiga_mdi_cycle(app, shift ? -1 : 1);
        return;
    }

    /* Do not hijack Amiga/Ctrl menu shortcuts */
    BOOL mod_cmd = (qual & (IEQUALIFIER_RCOMMAND | IEQUALIFIER_LCOMMAND | IEQUALIFIER_CONTROL)) != 0;

    switch (code) {
    case 0x44: /* Return: commit polygon selection, Bezier path stroke, or active crop */
        if (app->editor.poly_active) {
            aim_editor_poly_finish(&app->editor);
            amiga_panels_draw_tools(app);
            amiga_canvas_redraw_all(app);
        } else if (app->editor.active_tool == AIM_TOOL_PEN && app->editor.path_count >= 2) {
            if (aim_editor_path_stroke(&app->editor)) {
                amiga_panels_draw_layers(app);
                amiga_canvas_redraw_all(app);
            }
        } else if (app->editor.active_tool == AIM_TOOL_CROP && app->editor.crop_has_rect) {
            if (aim_editor_crop_apply(&app->editor)) {
                amiga_panels_sync_layers(app);
                amiga_canvas_sync_scrollbars(app);
                amiga_canvas_update_title(app);
                amiga_canvas_redraw_all(app);
            }
            amiga_panels_draw_tools(app);
        }
        break;
    case 0x41: /* Backspace: remove last polygon vertex or Bezier node */
        if (app->editor.poly_active) {
            aim_editor_poly_pop_vertex(&app->editor);
            amiga_panels_draw_tools(app);
            amiga_canvas_redraw_all(app);
        } else if (app->editor.active_tool == AIM_TOOL_PEN && app->editor.path_count > 0) {
            aim_editor_path_pop_node(&app->editor);
            amiga_panels_draw_tools(app);
            amiga_canvas_redraw_all(app);
        }
        break;
    case 0x45: /* ESC: cancel active polygon/path/crop, or clear selection */
        if (app->editor.poly_active) {
            aim_editor_poly_cancel(&app->editor);
            amiga_panels_draw_tools(app);
            amiga_canvas_redraw_all(app);
        } else if (app->editor.path_count > 0 && app->editor.active_tool == AIM_TOOL_PEN) {
            aim_editor_path_clear(&app->editor);
            amiga_panels_draw_tools(app);
            amiga_canvas_redraw_all(app);
        } else if (app->editor.crop_has_rect) {
            aim_editor_crop_cancel(&app->editor);
            amiga_panels_draw_tools(app);
            amiga_canvas_update_title(app);
            amiga_canvas_redraw_all(app);
        } else if (app->editor.doc) {
            aim_doc_clear_selection(app->editor.doc);
            amiga_canvas_redraw_all(app);
        }
        break;
    case 0x1A: /* '[' smaller brush */
        if (app->editor.brush.diameter > 2) {
            app->editor.brush.diameter -= 2;
            amiga_panels_sync_tools(app);
            amiga_canvas_update_overlay(app);
        }
        break;
    case 0x1B: /* ']' larger brush */
        if (app->editor.brush.diameter < 96) {
            app->editor.brush.diameter += 2;
            amiga_panels_sync_tools(app);
            amiga_canvas_update_overlay(app);
        }
        break;
    case 0x32: /* 'X' swap FG/BG */
        aim_editor_swap_colors(&app->editor);
        amiga_colorwheel_redraw(app);
        break;
    case 0x22: /* 'D' reset FG/BG to Black & White */
        aim_editor_reset_colors(&app->editor);
        amiga_colorwheel_redraw(app);
        break;
    case 0x10: /* 'Q' toggle Quick Mask rubylith mode */
        if (app->editor.doc) {
            aim_doc_set_quick_mask(app->editor.doc, !app->editor.doc->quick_mask);
            amiga_canvas_update_title(app);
            amiga_canvas_redraw_all(app);
        }
        break;
    case 0x7A: /* NewMouse wheel up -> Zoom In */
        aim_editor_zoom_in(&app->editor);
        amiga_canvas_sync_scrollbars(app);
        amiga_canvas_update_title(app);
        amiga_canvas_redraw_all(app);
        break;
    case 0x7B: /* NewMouse wheel down -> Zoom Out */
        aim_editor_zoom_out(&app->editor);
        amiga_canvas_sync_scrollbars(app);
        amiga_canvas_update_title(app);
        amiga_canvas_redraw_all(app);
        break;
    default:
        /* Single-Key Photoshop/GIMP Tool Shortcuts (Module 7) */
        if (!mod_cmd) {
            switch (code) {
            case 0x34: select_tool_shortcut(app, AIM_TOOL_MOVE); break;       /* V */
            case 0x37: /* M: Marquee / Ellipse Sel */
                select_tool_shortcut(app, (app->editor.active_tool == AIM_TOOL_MARQUEE)
                                          ? AIM_TOOL_ELLIPSE_SEL : AIM_TOOL_MARQUEE);
                break;
            case 0x28: /* L: Lasso / Polygon Sel */
                select_tool_shortcut(app, (app->editor.active_tool == AIM_TOOL_LASSO)
                                          ? AIM_TOOL_POLY_SEL : AIM_TOOL_LASSO);
                break;
            case 0x11: select_tool_shortcut(app, AIM_TOOL_WAND); break;       /* W */
            case 0x33: select_tool_shortcut(app, AIM_TOOL_CROP); break;       /* C */
            case 0x35: select_tool_shortcut(app, AIM_TOOL_BRUSH); break;      /* B */
            case 0x12: select_tool_shortcut(app, AIM_TOOL_ERASER); break;     /* E */
            case 0x24: /* G: Gradient / Fill */
                select_tool_shortcut(app, (app->editor.active_tool == AIM_TOOL_GRADIENT)
                                          ? AIM_TOOL_FILL : AIM_TOOL_GRADIENT);
                break;
            case 0x17: select_tool_shortcut(app, AIM_TOOL_EYEDROPPER); break; /* I */
            case 0x21: select_tool_shortcut(app, AIM_TOOL_CLONE); break;      /* S */
            case 0x14: select_tool_shortcut(app, AIM_TOOL_TEXT); break;       /* T */
            case 0x13: select_tool_shortcut(app, AIM_TOOL_MEASURE); break;    /* R */
            case 0x19: select_tool_shortcut(app, AIM_TOOL_PEN); break;        /* P */
            case 0x26: select_tool_shortcut(app, AIM_TOOL_HEAL); break;       /* J */
            case 0x25: select_tool_shortcut(app, AIM_TOOL_SMUDGE); break;     /* H */
            case 0x18: /* O: Dodge / Burn / Sponge */
                if (app->editor.active_tool == AIM_TOOL_DODGE)      select_tool_shortcut(app, AIM_TOOL_BURN);
                else if (app->editor.active_tool == AIM_TOOL_BURN)  select_tool_shortcut(app, AIM_TOOL_SPONGE);
                else                                                select_tool_shortcut(app, AIM_TOOL_DODGE);
                break;
            case 0x16: /* U: Rect / Ellipse / Line */
                if (app->editor.active_tool == AIM_TOOL_RECT)         select_tool_shortcut(app, AIM_TOOL_ELLIPSE);
                else if (app->editor.active_tool == AIM_TOOL_ELLIPSE) select_tool_shortcut(app, AIM_TOOL_LINE);
                else                                                  select_tool_shortcut(app, AIM_TOOL_RECT);
                break;
            default:
                break;
            }
        }
        break;
    }
}

int main(int argc, char **argv) {
    AimMathMode req_math = AIM_MATH_AUTO;
    BOOL force_custom_screen = FALSE;
    BOOL enable_arexx = TRUE;
    BOOL enable_tablet = TRUE;
    BOOL debug_trace = FALSE;
    char initial_file[256];
    initial_file[0] = '\0';

    if (argc > 0) {
        for (int i = 1; i < argc; i++) {
            if (str_eq_ci(argv[i], "DEBUG")) debug_trace = TRUE;
        }
    }

    if (debug_trace) { printf("[AIM] 1: open_libraries\n"); fflush(stdout); }
    if (!open_libraries()) return 20;

    static AmigaApp app;
    memset(&app, 0, sizeof(app));
    aim_export_options_defaults(&app.export_opts);
    app.running = TRUE;
    app.debug_trace = debug_trace;

    /* Load saved preferences before parsing CLI/ToolType overrides */
    if (debug_trace) { printf("[AIM] 2: prefs_load\n"); fflush(stdout); }
    aim_prefs_load(&app.prefs, "ENVARC:AIM.prefs");
    amiga_theme_apply(&app, app.prefs.ui_theme);
    req_math = app.prefs.math_mode;

    if (argc == 0 && IconBase) {
        /* Launched from Workbench: inspect ToolTypes & passed icon args */
        struct WBStartup *wbs = (struct WBStartup *)argv;
        if (wbs && wbs->sm_NumArgs >= 1) {
            BPTR old_dir = CurrentDir(wbs->sm_ArgList[0].wa_Lock);
            struct DiskObject *dobj = GetDiskObject(wbs->sm_ArgList[0].wa_Name);
            if (dobj) {
                if (FindToolType((STRPTR *)dobj->do_ToolTypes, (STRPTR)"SCREEN"))  force_custom_screen = TRUE;
                if (FindToolType((STRPTR *)dobj->do_ToolTypes, (STRPTR)"NOFPU"))   req_math = AIM_MATH_INTEGER;
                if (FindToolType((STRPTR *)dobj->do_ToolTypes, (STRPTR)"FPU"))     req_math = AIM_MATH_FPU;
                if (FindToolType((STRPTR *)dobj->do_ToolTypes, (STRPTR)"TABLET"))   enable_tablet = TRUE;
                if (FindToolType((STRPTR *)dobj->do_ToolTypes, (STRPTR)"NOTABLET")) enable_tablet = FALSE;
                if (FindToolType((STRPTR *)dobj->do_ToolTypes, (STRPTR)"NOAREXX"))  enable_arexx = FALSE;
                FreeDiskObject(dobj);
            }
            CurrentDir(old_dir);
            if (wbs->sm_NumArgs >= 2 && wbs->sm_ArgList[1].wa_Lock) {
                if (NameFromLock(wbs->sm_ArgList[1].wa_Lock, (STRPTR)initial_file, sizeof(initial_file))) {
                    AddPart((STRPTR)initial_file, wbs->sm_ArgList[1].wa_Name, sizeof(initial_file));
                }
            }
        }
    } else {
        for (int i = 1; i < argc; i++) {
            if (str_eq_ci(argv[i], "NOFPU"))        req_math = AIM_MATH_INTEGER;
            else if (str_eq_ci(argv[i], "FPU"))     req_math = AIM_MATH_FPU;
            else if (str_eq_ci(argv[i], "SCREEN"))  force_custom_screen = TRUE;
            else if (str_eq_ci(argv[i], "TABLET"))   enable_tablet = TRUE;
            else if (str_eq_ci(argv[i], "NOTABLET")) enable_tablet = FALSE;
            else if (str_eq_ci(argv[i], "NOAREXX"))  enable_arexx = FALSE;
            else if (str_eq_ci(argv[i], "DEBUG"))   debug_trace = TRUE;
            else if (argv[i][0] != '-')             snprintf(initial_file, sizeof(initial_file), "%s", argv[i]);
        }
    }
    app.tablet_hw_enabled = enable_tablet;

    if (debug_trace) { printf("[AIM] 3: math_init\n"); fflush(stdout); }
    aim_math_init(req_math);

    app.shared_port = CreateMsgPort();
    app.canvas_port = CreateMsgPort();
    if (!app.shared_port || !app.canvas_port) {
        if (app.canvas_port) DeleteMsgPort(app.canvas_port);
        if (app.shared_port) DeleteMsgPort(app.shared_port);
        close_libraries();
        return 20;
    }

    if (debug_trace) { printf("[AIM] 4: open_screen\n"); fflush(stdout); }
    if (!amiga_open_screen(&app, force_custom_screen)) {
        DeleteMsgPort(app.canvas_port);
        DeleteMsgPort(app.shared_port);
        close_libraries();
        return 20;
    }

    if (debug_trace) { printf("[AIM] 5: editor_init\n"); fflush(stdout); }
    aim_editor_init(&app.editor, 480, 360);
    app.editor.text_string[0] = '\0'; /* Clean blank slate for new on-canvas text boxes */
    aim_macro_init(&app.macro_rec);
    aim_softproof_init(&app.soft_proof);
    app.editor.macro_rec = &app.macro_rec;
    memcpy(app.editor.swatches, app.prefs.swatches, sizeof(app.editor.swatches));
    if (initial_file[0]) {
        AimDocument *loaded = aim_io_load(initial_file, NULL);
        if (loaded) {
            aim_editor_set_doc(&app.editor, loaded);
            aim_prefs_add_recent(&app.prefs, initial_file);
        }
    }

    if (debug_trace) { printf("[AIM] 6: canvas_open\n"); fflush(stdout); }
    BOOL ok = amiga_canvas_open(&app);
    if (ok) {
        if (debug_trace) { printf("[AIM] 7: panels_open\n"); fflush(stdout); }
        ok = amiga_panels_open(&app);
    }
    if (ok) {
        if (debug_trace) { printf("[AIM] 8: colorwheel_open\n"); fflush(stdout); }
        ok = amiga_colorwheel_open(&app);
    }
    if (ok) {
        if (debug_trace) { printf("[AIM] 9: menus_create\n"); fflush(stdout); }
        ok = amiga_menus_create(&app);
    }
    if (!ok) {
        if (debug_trace) { printf("[AIM] FAIL during UI open\n"); fflush(stdout); }
        amiga_arexx_close(&app);
        amiga_menus_destroy(&app);
        amiga_colorwheel_close(&app);
        amiga_panels_close(&app);
        amiga_canvas_close(&app);
        aim_softproof_free(&app.soft_proof);
        if (app.app_port) { DeleteMsgPort(app.app_port); app.app_port = NULL; }
        aim_editor_shutdown(&app.editor);
        amiga_close_screen(&app);
        DeleteMsgPort(app.canvas_port);
        DeleteMsgPort(app.shared_port);
        close_libraries();
        return 20;
    }

    if (debug_trace) { printf("[AIM] 10: menus_attach_all\n"); fflush(stdout); }
    amiga_menus_attach_all(&app);

    /* Register Workbench AppWindow & ARexx port AFTER all windows & menus are open */
    if (!app.own_screen && WorkbenchBase) {
        if (debug_trace) { printf("[AIM] 11: AddAppWindow\n"); fflush(stdout); }
        app.app_port = CreateMsgPort();
        if (app.app_port && app.active_doc_slot >= 0 && app.docs[app.active_doc_slot].win) {
            app.docs[app.active_doc_slot].app_win =
                AddAppWindowA((ULONG)(app.active_doc_slot + 1), (ULONG)app.active_doc_slot,
                              app.docs[app.active_doc_slot].win, app.app_port, NULL);
        }
    }
    if (enable_arexx) {
        if (debug_trace) { printf("[AIM] 12: arexx_open\n"); fflush(stdout); }
        amiga_arexx_open(&app);
    }

    if (debug_trace) { printf("[AIM] 13: canvas_redraw_all\n"); fflush(stdout); }
    amiga_canvas_redraw_all(&app);
    if (debug_trace) { printf("[AIM] 14: entering Wait() loop\n"); fflush(stdout); }

    ULONG ui_mask     = 1UL << app.shared_port->mp_SigBit;
    ULONG canvas_mask = 1UL << app.canvas_port->mp_SigBit;
    ULONG app_mask    = app.app_port  ? (1UL << app.app_port->mp_SigBit)  : 0UL;
    ULONG rexx_mask   = app.rexx_port ? (1UL << app.rexx_port->mp_SigBit) : 0UL;

    while (app.running) {
        ULONG sigs = Wait(ui_mask | canvas_mask | app_mask | rexx_mask | SIGBREAKF_CTRL_C);
        if (sigs & SIGBREAKF_CTRL_C) {
            app.running = FALSE;
            break;
        }
        if (app_mask && (sigs & app_mask)) {
            handle_app_messages(&app);
        }
        if (rexx_mask && (sigs & rexx_mask)) {
            amiga_arexx_handle(&app);
        }

        /* 1. Raw Intuition messages for MDI canvas windows (safe for ExtIntuiMessage / TabletData!)
         *    Coalesce queued MOUSEMOVE events:
         *      - Pan, Move, Crop, Rubber-band, Guide & Hover keep only the latest (mx, my).
         *      - Freehand brush/paint strokes record EVERY intermediate stroke segment so smooth
         *        curves & tablet pressure are preserved, then composite/blit ONCE per burst! */
        BOOL have_cmove = FALSE;
        int32_t cm_slot = -1;
        UWORD cm_code = 0, cm_qual = 0;
        WORD cm_mx = 0, cm_my = 0;
        BOOL have_fh_burst = FALSE;
        BOOL have_cscroll = FALSE;
        int32_t cs_slot = -1;
        UWORD cs_gid = 0;
        BOOL got_canvas_input = FALSE;
        BOOL got_idle_tick = FALSE;

        struct IntuiMessage *cimsg;
        while ((cimsg = (struct IntuiMessage *)GetMsg(app.canvas_port)) != NULL) {
            ULONG cl   = cimsg->Class;
            UWORD code = cimsg->Code;
            UWORD qual = cimsg->Qualifier;
            APTR  iaddr = cimsg->IAddress;
            WORD  mx   = cimsg->MouseX;
            WORD  my   = cimsg->MouseY;
            struct Window *win = cimsg->IDCMPWindow;

            if (app.tablet_hw_enabled && (cl == IDCMP_MOUSEBUTTONS || cl == IDCMP_MOUSEMOVE)) {
                struct ExtIntuiMessage *eim = (struct ExtIntuiMessage *)cimsg;
                if (IntuitionBase->LibNode.lib_Version >= 39 &&
                    cimsg->ExecMessage.mn_Length >= sizeof(struct ExtIntuiMessage) &&
                    eim->eim_TabletData && eim->eim_TabletData->td_TagList && UtilityBase) {
                    struct TagItem *ptag = FindTagItem(TABLETA_Pressure,
                                                       eim->eim_TabletData->td_TagList);
                    if (ptag) {
                        LONG raw_p = (LONG)ptag->ti_Data;
                        uint8_t p8 = (raw_p <= 0) ? 1 : (uint8_t)((ULONG)raw_p >> 23);
                        if (p8 < 1) p8 = 1;
                        aim_editor_set_pressure(&app.editor, p8, true);
                    }
                } else {
                    aim_editor_set_pressure(&app.editor, 255, false);
                }
            }
            ReplyMsg((struct Message *)cimsg);

            int32_t doc_slot = amiga_mdi_find_window(&app, win);
            if (doc_slot < 0) continue;

            BOOL is_freehand_drag = (app.editor.dragging && !app.panning &&
                                     (app.editor.active_tool == AIM_TOOL_BRUSH ||
                                      app.editor.active_tool == AIM_TOOL_ERASER ||
                                      app.editor.active_tool == AIM_TOOL_CLONE ||
                                      app.editor.active_tool == AIM_TOOL_HEAL ||
                                      app.editor.active_tool == AIM_TOOL_SMUDGE ||
                                      app.editor.active_tool == AIM_TOOL_DODGE ||
                                      app.editor.active_tool == AIM_TOOL_BURN ||
                                      app.editor.active_tool == AIM_TOOL_SPONGE ||
                                      app.editor.active_tool == AIM_TOOL_LASSO));

            if (cl == IDCMP_MOUSEMOVE) {
                got_canvas_input = TRUE;
                if (is_freehand_drag) {
                    if (doc_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, doc_slot);
                    handle_canvas_freehand_point(&app, mx, my);
                    have_fh_burst = TRUE;
                } else {
                    have_cmove = TRUE;
                    cm_slot = doc_slot; cm_code = code; cm_qual = qual; cm_mx = mx; cm_my = my;
                }
                continue;
            }
            if (cl == IDCMP_MOUSEBUTTONS) {
                got_canvas_input = TRUE;
                /* Safety recovery if an external ARexx script aborted while BATCH ON was active */
                if (app.script_ctx.batch_mode) aim_script_end_batch(&app.script_ctx);
            }
            if ((cl == IDCMP_GADGETDOWN || cl == IDCMP_GADGETUP) && iaddr) {
                struct Gadget *g = (struct Gadget *)iaddr;
                if (g->GadgetID == GID_CANVAS_HSCROLL || g->GadgetID == GID_CANVAS_VSCROLL) {
                    have_cscroll = TRUE;
                    cs_slot = doc_slot;
                    cs_gid = g->GadgetID;
                    continue;
                }
            }

            /* Flush any pending coalesced move/freehand/scroll before processing a discrete event */
            if (have_fh_burst) {
                flush_canvas_freehand_burst(&app);
                have_fh_burst = FALSE;
            }
            if (have_cmove) {
                if (cm_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, cm_slot);
                handle_canvas_mouse(&app, IDCMP_MOUSEMOVE, cm_code, cm_qual, cm_mx, cm_my);
                have_cmove = FALSE;
            }
            if (have_cscroll) {
                if (cs_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, cs_slot);
                amiga_canvas_handle_scrollbar(&app, cs_gid);
                have_cscroll = FALSE;
            }

            if (cl == IDCMP_CLOSEWINDOW) {
                amiga_canvas_refine_draft(&app);
                if (amiga_confirm_close_doc(&app, doc_slot)) {
                    amiga_mdi_close_slot(&app, doc_slot);
                }
            } else if (cl == IDCMP_ACTIVEWINDOW) {
                if (doc_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, doc_slot);
            } else if (cl == IDCMP_INACTIVEWINDOW) {
                if (win == app.win_canvas) {
                    amiga_canvas_refine_draft(&app);
                    aim_editor_pointer_hover(&app.editor, 0, 0, false);
                    amiga_canvas_update_overlay(&app);
                }
            } else if (cl == IDCMP_MENUPICK) {
                if (doc_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, doc_slot);
                amiga_canvas_refine_draft(&app);
                amiga_menus_handle(&app, code);
            } else if (cl == IDCMP_REFRESHWINDOW) {
                BeginRefresh(win);
                EndRefresh(win, TRUE);
                amiga_canvas_redraw_slot(&app, doc_slot);
            } else if (cl == IDCMP_NEWSIZE) {
                if (doc_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, doc_slot);
                amiga_canvas_sync_scrollbars(&app);
                amiga_canvas_redraw_slot(&app, doc_slot);
            } else if (cl == IDCMP_GADGETUP || cl == IDCMP_GADGETDOWN) {
                struct Gadget *g = (struct Gadget *)iaddr;
                if (g) {
                    if (doc_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, doc_slot);
                    amiga_canvas_handle_scrollbar(&app, g->GadgetID);
                }
            } else if (cl == IDCMP_MOUSEBUTTONS || cl == IDCMP_MOUSEMOVE) {
                if (doc_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, doc_slot);
                handle_canvas_mouse(&app, cl, code, qual, mx, my);
            } else if (cl == IDCMP_RAWKEY) {
                if (doc_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, doc_slot);
                handle_rawkey(&app, code, qual);
            } else if (cl == IDCMP_INTUITICKS) {
                got_idle_tick = TRUE;
                if (doc_slot == app.active_doc_slot &&
                    app.editor.doc && app.editor.doc->has_selection &&
                    !app.editor.doc->quick_mask && !app.editor.dragging && !app.panning) {
                    app.ants_tick++;
                    if ((app.ants_tick & 1) == 0) {
                        amiga_canvas_step_ants(&app);
                    }
                }
            }
        }
        if (have_fh_burst) {
            flush_canvas_freehand_burst(&app);
        }
        if (have_cmove) {
            if (cm_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, cm_slot);
            handle_canvas_mouse(&app, IDCMP_MOUSEMOVE, cm_code, cm_qual, cm_mx, cm_my);
        }
        if (have_cscroll) {
            if (cs_slot != app.active_doc_slot) amiga_mdi_activate_slot(&app, cs_slot);
            amiga_canvas_handle_scrollbar(&app, cs_gid);
        }
        /* Run deferred thumbnail refreshes ONLY after draining all user input, and ONLY when idle */
        if (got_idle_tick && !got_canvas_input &&
            (app.defer_layers_thumb || app.defer_nav_thumb)) {
            BOOL ui_idle = (!app.editor.dragging && !app.panning && !app.nav_dragging &&
                            !app.layers_drag_opac && !app.layers_drag_scroll &&
                            app.layers_drag_from < 0 && app.color_drag_part == 0 &&
                            app.tools_drag_slider == 0);
            if (ui_idle) {
                if (app.defer_ticks > 0) {
                    app.defer_ticks--;
                }
                if (app.defer_ticks == 0) {
                    if (app.defer_layers_thumb) {
                        app.defer_layers_thumb = FALSE;
                        if (app.win_layers) amiga_panels_refresh_active_thumb(&app);
                    }
                    if (app.defer_nav_thumb) {
                        app.defer_nav_thumb = FALSE;
                        if (app.win_nav) amiga_navigator_redraw(&app);
                    }
                }
            } else {
                app.defer_ticks = 8;
            }
        }

        /* 2. GadTools-filtered messages for floating Studio panels (Tools, Layers, Color, Nav, History)
         *    Coalesce queued MOUSEMOVE bursts per panel so Layer Opacity, Navigator drag, Color Wheel,
         *    and Tool slider scrubs never pile up input lag! */
        BOOL have_smove = FALSE;
        struct Window *sm_win = NULL;
        UWORD sm_code = 0, sm_qual = 0;
        WORD sm_mx = 0, sm_my = 0;

        struct IntuiMessage *imsg;
        while ((imsg = GT_GetIMsg(app.shared_port)) != NULL) {
            ULONG cl      = imsg->Class;
            UWORD code    = imsg->Code;
            UWORD qual    = imsg->Qualifier;
            APTR  iaddr   = imsg->IAddress;
            WORD  mx      = imsg->MouseX;
            WORD  my      = imsg->MouseY;
            struct Window *win = imsg->IDCMPWindow;
            GT_ReplyIMsg(imsg);

            if (cl == IDCMP_MOUSEMOVE) {
                if (have_smove && sm_win != win) {
                    if (sm_win == app.win_tools)        amiga_panels_handle_tools_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
                    else if (sm_win == app.win_layers)  amiga_panels_handle_layers_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
                    else if (sm_win == app.win_color)   amiga_colorwheel_handle_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_qual, sm_mx, sm_my);
                    else if (sm_win == app.win_nav)     amiga_navigator_handle_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
                    else if (sm_win == app.win_history) amiga_history_handle_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
                }
                have_smove = TRUE;
                sm_win = win; sm_code = code; sm_qual = qual; sm_mx = mx; sm_my = my;
                continue;
            }

            if (have_smove) {
                if (sm_win == app.win_tools)        amiga_panels_handle_tools_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
                else if (sm_win == app.win_layers)  amiga_panels_handle_layers_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
                else if (sm_win == app.win_color)   amiga_colorwheel_handle_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_qual, sm_mx, sm_my);
                else if (sm_win == app.win_nav)     amiga_navigator_handle_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
                else if (sm_win == app.win_history) amiga_history_handle_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
                have_smove = FALSE;
            }

            if (cl == IDCMP_MENUPICK) {
                amiga_canvas_refine_draft(&app);
                amiga_menus_handle(&app, code);
            } else if (cl == IDCMP_CLOSEWINDOW) {
                if (win == app.win_nav)          amiga_navigator_close(&app);
                else if (win == app.win_history) amiga_history_close(&app);
            } else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(win);
                GT_EndRefresh(win, TRUE);
                if (win == app.win_tools)        amiga_panels_draw_tools(&app);
                else if (win == app.win_layers)  amiga_panels_draw_layers(&app);
                else if (win == app.win_color)   amiga_colorwheel_redraw(&app);
                else if (win == app.win_nav)     amiga_navigator_redraw(&app);
                else if (win == app.win_history) amiga_history_redraw(&app);
            } else if (cl == IDCMP_NEWSIZE) {
                if (win == app.win_layers) amiga_panels_draw_layers(&app);
            } else if (cl == IDCMP_INACTIVEWINDOW) {
                if (win == app.win_tools || win == app.win_layers) {
                    amiga_panels_commit_strings(&app);
                }
                if (win == app.win_layers) {
                    BOOL was_opac = app.layers_drag_opac;
                    app.layers_drag_opac = FALSE;
                    app.layers_drag_scroll = FALSE;
                    if (was_opac) amiga_canvas_refine_draft(&app);
                    if (app.layers_drag_from >= 0) {
                        app.layers_drag_from = -1;
                        app.layers_drag_to = -1;
                        app.layers_drag_moved = FALSE;
                        amiga_panels_draw_layers(&app);
                    }
                } else if (win == app.win_tools) {
                    app.tools_drag_slider = 0;
                } else if (win == app.win_nav) {
                    app.nav_dragging = FALSE;
                }
            } else if (cl == IDCMP_GADGETUP || cl == IDCMP_GADGETDOWN) {
                amiga_panels_handle_gadget(&app, (struct Gadget *)iaddr, code);
            } else if (cl == IDCMP_MOUSEBUTTONS) {
                if (win == app.win_tools) {
                    amiga_panels_handle_tools_mouse(&app, cl, code, mx, my);
                } else if (win == app.win_layers) {
                    amiga_panels_handle_layers_mouse(&app, cl, code, mx, my);
                } else if (win == app.win_color) {
                    amiga_colorwheel_handle_mouse(&app, cl, code, qual, mx, my);
                } else if (win == app.win_nav) {
                    amiga_navigator_handle_mouse(&app, cl, code, mx, my);
                } else if (win == app.win_history) {
                    amiga_history_handle_mouse(&app, cl, code, mx, my);
                }
            } else if (cl == IDCMP_RAWKEY) {
                if (win == app.win_layers && (code == 0x7A || code == 0x7B)) {
                    amiga_panels_scroll_layers(&app, (code == 0x7A) ? -1 : 1);
                } else if (win == app.win_history && (code == 0x7A || code == 0x7B)) {
                    amiga_history_scroll(&app, (code == 0x7A) ? -1 : 1);
                } else {
                    handle_rawkey(&app, code, qual);
                }
            }
        }
        if (have_smove) {
            if (sm_win == app.win_tools)        amiga_panels_handle_tools_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
            else if (sm_win == app.win_layers)  amiga_panels_handle_layers_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
            else if (sm_win == app.win_color)   amiga_colorwheel_handle_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_qual, sm_mx, sm_my);
            else if (sm_win == app.win_nav)     amiga_navigator_handle_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
            else if (sm_win == app.win_history) amiga_history_handle_mouse(&app, IDCMP_MOUSEMOVE, sm_code, sm_mx, sm_my);
        }
    }

    amiga_arexx_close(&app);
    amiga_menus_destroy(&app);
    amiga_history_close(&app);
    amiga_navigator_close(&app);
    amiga_colorwheel_close(&app);
    amiga_panels_close(&app);
    amiga_canvas_close(&app);
    aim_softproof_free(&app.soft_proof);
    if (app.macro_rec.active) aim_macro_stop(&app.macro_rec);
    if (app.app_port) { DeleteMsgPort(app.app_port); app.app_port = NULL; }
    aim_editor_shutdown(&app.editor);
    amiga_close_screen(&app);
    DeleteMsgPort(app.canvas_port);
    DeleteMsgPort(app.shared_port);
    close_libraries();
    return 0;
}
