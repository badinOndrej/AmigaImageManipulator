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
#include <workbench/startup.h>
#include <devices/inputevent.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>

const char g_amiga_ver[] = "$VER: AIM " AIM_VERSION_STR " (28.12.2026) Amiga Image Manipulator RTG";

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
                AimDocument *loaded = aim_io_load(path, NULL);
                if (loaded) {
                    aim_editor_set_doc(&app->editor, loaded);
                    amiga_panels_sync_layers(app);
                    amiga_canvas_sync_scrollbars(app);
                    amiga_canvas_redraw_all(app);
                }
            }
        }
        ReplyMsg((struct Message *)amsg);
    }
}

static void handle_canvas_mouse(AmigaApp *app, ULONG cl, UWORD code, UWORD qual, WORD mx, WORD my) {
    struct Window *win = app->win_canvas;
    if (!win) return;

    int32_t vx = (int32_t)mx - (int32_t)win->BorderLeft;
    int32_t vy = (int32_t)my - (int32_t)win->BorderTop;
    int32_t inner_w = win->Width - win->BorderLeft - win->BorderRight;
    int32_t inner_h = win->Height - win->BorderTop - win->BorderBottom;
    bool inside = (vx >= 0 && vy >= 0 && vx < inner_w && vy < inner_h);
    int32_t dx, dy;
    aim_editor_view_to_doc(&app->editor, vx, vy, &dx, &dy);

    /* Spacebar + Left-Drag panning */
    if (app->space_held || app->panning) {
        if (cl == IDCMP_MOUSEBUTTONS && code == SELECTDOWN && inside) {
            app->panning = TRUE;
            app->pan_start_mx = mx;
            app->pan_start_my = my;
            app->pan_orig_x = app->editor.pan_x;
            app->pan_orig_y = app->editor.pan_y;
            return;
        } else if (cl == IDCMP_MOUSEMOVE && app->panning) {
            app->editor.pan_x = app->pan_orig_x + (mx - app->pan_start_mx);
            app->editor.pan_y = app->pan_orig_y + (my - app->pan_start_my);
            amiga_canvas_sync_scrollbars(app);
            amiga_canvas_redraw_all(app);
            return;
        } else if (cl == IDCMP_MOUSEBUTTONS && code == SELECTUP && app->panning) {
            app->panning = FALSE;
            return;
        }
    }

    bool is_sel_tool = (app->editor.active_tool == AIM_TOOL_MARQUEE ||
                        app->editor.active_tool == AIM_TOOL_ELLIPSE_SEL ||
                        app->editor.active_tool == AIM_TOOL_LASSO ||
                        app->editor.active_tool == AIM_TOOL_WAND);

    if (cl == IDCMP_MOUSEBUTTONS) {
        if (code == SELECTDOWN && inside) {
            bool alt_held = (qual & (IEQUALIFIER_LALT | IEQUALIFIER_RALT)) != 0;
            if (app->editor.active_tool == AIM_TOOL_TEXT) {
                amiga_panels_commit_strings(app);
                aim_editor_pointer_down_ex(&app->editor, dx, dy, alt_held);
                amiga_panels_sync_layers(app);
                amiga_canvas_flush_dirty(app);
                return;
            }
            aim_editor_pointer_down_ex(&app->editor, dx, dy, alt_held);
            if (app->editor.active_tool == AIM_TOOL_EYEDROPPER) {
                amiga_colorwheel_redraw(app);
            } else if (is_sel_tool) {
                amiga_canvas_redraw_all(app);
            } else {
                amiga_canvas_flush_dirty(app);
                amiga_canvas_update_overlay(app);
            }
        } else if (code == SELECTUP && app->editor.dragging) {
            aim_editor_pointer_up(&app->editor, dx, dy);
            if (is_sel_tool) {
                amiga_canvas_redraw_all(app);
            } else {
                amiga_canvas_flush_dirty(app);
                amiga_panels_draw_layers(app);
                amiga_canvas_update_overlay(app);
            }
        }
    } else if (cl == IDCMP_MOUSEMOVE) {
        aim_editor_pointer_hover(&app->editor, dx, dy, inside);
        if (app->editor.dragging) {
            aim_editor_pointer_move(&app->editor, dx, dy);
            if (is_sel_tool) {
                amiga_canvas_redraw_all(app);
            } else if (aim_tool_has_rubberband(app->editor.active_tool)) {
                amiga_canvas_update_overlay(app);
            } else {
                amiga_canvas_flush_dirty(app);
                amiga_canvas_update_overlay(app);
            }
        } else {
            amiga_canvas_update_overlay(app);
        }
    }
}

static void handle_rawkey(AmigaApp *app, UWORD code) {
    /* Spacebar down (0x40) / up (0xC0) for hand-panning */
    if (code == 0x40) { app->space_held = TRUE; return; }
    if (code == 0xC0) { app->space_held = FALSE; app->panning = FALSE; return; }

    switch (code) {
    case 0x45: /* ESC: clear selection */
        if (app->editor.doc) {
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
        break;
    }
}

int main(int argc, char **argv) {
    AimMathMode req_math = AIM_MATH_AUTO;
    BOOL force_custom_screen = FALSE;
    char initial_file[256];
    initial_file[0] = '\0';

    if (!open_libraries()) return 20;

    static AmigaApp app;
    memset(&app, 0, sizeof(app));
    app.running = TRUE;

    /* Load saved preferences before parsing CLI/ToolType overrides */
    aim_prefs_load(&app.prefs, "ENVARC:AIM.prefs");
    req_math = app.prefs.math_mode;

    if (argc == 0 && IconBase) {
        /* Launched from Workbench: inspect ToolTypes & passed icon args */
        struct WBStartup *wbs = (struct WBStartup *)argv;
        if (wbs && wbs->sm_NumArgs >= 1) {
            BPTR old_dir = CurrentDir(wbs->sm_ArgList[0].wa_Lock);
            struct DiskObject *dobj = GetDiskObject(wbs->sm_ArgList[0].wa_Name);
            if (dobj) {
                if (FindToolType((STRPTR *)dobj->do_ToolTypes, (STRPTR)"SCREEN")) force_custom_screen = TRUE;
                if (FindToolType((STRPTR *)dobj->do_ToolTypes, (STRPTR)"NOFPU"))  req_math = AIM_MATH_INTEGER;
                if (FindToolType((STRPTR *)dobj->do_ToolTypes, (STRPTR)"FPU"))    req_math = AIM_MATH_FPU;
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
            if (str_eq_ci(argv[i], "NOFPU"))       req_math = AIM_MATH_INTEGER;
            else if (str_eq_ci(argv[i], "FPU"))    req_math = AIM_MATH_FPU;
            else if (str_eq_ci(argv[i], "SCREEN")) force_custom_screen = TRUE;
            else if (argv[i][0] != '-')            snprintf(initial_file, sizeof(initial_file), "%s", argv[i]);
        }
    }

    aim_math_init(req_math);

    app.shared_port = CreateMsgPort();
    if (!app.shared_port) {
        close_libraries();
        return 20;
    }

    if (!amiga_open_screen(&app, force_custom_screen)) {
        DeleteMsgPort(app.shared_port);
        close_libraries();
        return 20;
    }

    aim_editor_init(&app.editor, 480, 360);
    memcpy(app.editor.swatches, app.prefs.swatches, sizeof(app.editor.swatches));
    if (initial_file[0]) {
        AimDocument *loaded = aim_io_load(initial_file, NULL);
        if (loaded) aim_editor_set_doc(&app.editor, loaded);
    }

    if (!amiga_canvas_open(&app) || !amiga_panels_open(&app) ||
        !amiga_colorwheel_open(&app) || !amiga_menus_create(&app)) {
        amiga_menus_destroy(&app);
        amiga_colorwheel_close(&app);
        amiga_panels_close(&app);
        amiga_canvas_close(&app);
        aim_editor_shutdown(&app.editor);
        amiga_close_screen(&app);
        DeleteMsgPort(app.shared_port);
        close_libraries();
        return 20;
    }

    /* Register Workbench AppWindow for drag-and-drop image opening (when on WB) */
    if (!app.own_screen && WorkbenchBase) {
        app.app_port = CreateMsgPort();
        if (app.app_port) {
            app.app_win = AddAppWindowA(1, 0, app.win_canvas, app.app_port, NULL);
        }
    }

    amiga_menus_attach_all(&app);
    amiga_canvas_redraw_all(&app);

    ULONG ui_mask  = 1UL << app.shared_port->mp_SigBit;
    ULONG app_mask = app.app_port ? (1UL << app.app_port->mp_SigBit) : 0UL;

    while (app.running) {
        ULONG sigs = Wait(ui_mask | app_mask | SIGBREAKF_CTRL_C);
        if (sigs & SIGBREAKF_CTRL_C) {
            app.running = FALSE;
            break;
        }
        if (app_mask && (sigs & app_mask)) {
            handle_app_messages(&app);
        }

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

            if (cl == IDCMP_CLOSEWINDOW && win == app.win_canvas) {
                app.running = FALSE;
            } else if (cl == IDCMP_MENUPICK) {
                amiga_menus_handle(&app, code);
            } else if (cl == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(win);
                GT_EndRefresh(win, TRUE);
                if (win == app.win_canvas)      amiga_canvas_redraw_all(&app);
                else if (win == app.win_tools)  amiga_panels_draw_tools(&app);
                else if (win == app.win_layers) amiga_panels_draw_layers(&app);
                else if (win == app.win_color)  amiga_colorwheel_redraw(&app);
            } else if (cl == IDCMP_NEWSIZE) {
                if (win == app.win_canvas) {
                    amiga_canvas_sync_scrollbars(&app);
                    amiga_canvas_redraw_all(&app);
                } else if (win == app.win_layers) {
                    amiga_panels_draw_layers(&app);
                }
            } else if (cl == IDCMP_INACTIVEWINDOW) {
                if (win == app.win_canvas) {
                    aim_editor_pointer_hover(&app.editor, 0, 0, false);
                    amiga_canvas_update_overlay(&app);
                } else if (win == app.win_tools || win == app.win_layers) {
                    amiga_panels_commit_strings(&app);
                }
            } else if (cl == IDCMP_GADGETUP || cl == IDCMP_GADGETDOWN) {
                struct Gadget *g = (struct Gadget *)iaddr;
                if (win == app.win_canvas && g) {
                    amiga_canvas_handle_scrollbar(&app, g->GadgetID);
                } else {
                    amiga_panels_handle_gadget(&app, g, code);
                }
            } else if (cl == IDCMP_MOUSEBUTTONS || cl == IDCMP_MOUSEMOVE) {
                if (cl == IDCMP_MOUSEMOVE && iaddr != NULL &&
                    (win == app.win_tools || win == app.win_layers)) {
                    amiga_panels_handle_gadget(&app, (struct Gadget *)iaddr, code);
                } else if (win == app.win_canvas) {
                    handle_canvas_mouse(&app, cl, code, qual, mx, my);
                } else if (win == app.win_tools) {
                    amiga_panels_handle_tools_mouse(&app, cl, code, mx, my);
                } else if (win == app.win_layers) {
                    amiga_panels_handle_layers_mouse(&app, cl, code, mx, my);
                } else if (win == app.win_color) {
                    amiga_colorwheel_handle_mouse(&app, cl, code, qual, mx, my);
                }
            } else if (cl == IDCMP_RAWKEY) {
                if (win == app.win_layers && (code == 0x7A || code == 0x7B)) {
                    amiga_panels_scroll_layers(&app, (code == 0x7A) ? -1 : 1);
                } else {
                    handle_rawkey(&app, code);
                }
            }
        }
    }

    if (app.app_win)  { RemoveAppWindow(app.app_win); app.app_win = NULL; }
    if (app.app_port) { DeleteMsgPort(app.app_port);  app.app_port = NULL; }
    amiga_menus_destroy(&app);
    amiga_colorwheel_close(&app);
    amiga_panels_close(&app);
    amiga_canvas_close(&app);
    aim_editor_shutdown(&app.editor);
    amiga_close_screen(&app);
    DeleteMsgPort(app.shared_port);
    close_libraries();
    return 0;
}
