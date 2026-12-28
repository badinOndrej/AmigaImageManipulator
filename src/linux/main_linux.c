/*
 * main_linux.c — Interactive Linux SDL2 preview/editor for AIM (v0.4.0).
 * Showcases all Milestone 4 widgets: RTG 16x16 icon tool palette, modal
 * context-sensitive tool options, 24-bit HSV color wheel + value bar + 8 swatches,
 * custom popup Blend Mode dropdown, live RTG layer thumbnails, live histogram,
 * Spacebar-drag panning, and mousewheel zoom.
 */

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "aim_types.h"
#include "aim_math.h"
#include "aim_document.h"
#include "aim_tools.h"
#include "aim_filters.h"
#include "aim_transform.h"
#include "aim_io.h"
#include "aim_ui.h"
#include "aim_widgets.h"

#define WIN_W 1180
#define WIN_H 760
#define TOP_BAR_H 34
#define LEFT_W 212
#define RIGHT_W 276
#define ICON_SZ 32
#define CW_SIZE 136
#define VB_W    18
#define THUMB_W 28
#define THUMB_H 20

static const uint8_t FONT5X7[64][7] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00},{0x04,0x04,0x04,0x04,0x04,0x00,0x04},
    {0x0A,0x0A,0x00,0x00,0x00,0x00,0x00},{0x0A,0x1F,0x0A,0x0A,0x1F,0x0A,0x00},
    {0x04,0x0F,0x14,0x0E,0x05,0x1E,0x04},{0x18,0x19,0x02,0x04,0x08,0x13,0x03},
    {0x0C,0x12,0x14,0x08,0x15,0x12,0x0D},{0x04,0x04,0x00,0x00,0x00,0x00,0x00},
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02},{0x08,0x04,0x02,0x02,0x02,0x04,0x08},
    {0x00,0x0A,0x04,0x1F,0x04,0x0A,0x00},{0x00,0x04,0x04,0x1F,0x04,0x04,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x04,0x08},{0x00,0x00,0x00,0x1F,0x00,0x00,0x00},
    {0x00,0x00,0x00,0x00,0x00,0x00,0x04},{0x01,0x02,0x02,0x04,0x08,0x08,0x10},
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},{0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
    {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F},{0x1F,0x02,0x04,0x06,0x01,0x11,0x0E},
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},{0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},{0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},{0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    {0x00,0x00,0x04,0x00,0x00,0x04,0x00},{0x00,0x00,0x04,0x00,0x00,0x04,0x08},
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02},{0x00,0x00,0x1F,0x00,0x1F,0x00,0x00},
    {0x08,0x04,0x02,0x01,0x02,0x04,0x08},{0x0E,0x11,0x01,0x06,0x04,0x00,0x04},
    {0x0E,0x11,0x17,0x15,0x17,0x10,0x0E},{0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},{0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},
    {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},{0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},{0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},{0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},
    {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},{0x11,0x12,0x14,0x18,0x14,0x12,0x11},
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},{0x11,0x1B,0x15,0x15,0x11,0x11,0x11},
    {0x11,0x19,0x15,0x13,0x11,0x11,0x11},{0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},{0x0E,0x11,0x11,0x11,0x15,0x12,0x0D},
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},{0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},{0x11,0x11,0x11,0x11,0x11,0x11,0x0E},
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},{0x11,0x11,0x11,0x15,0x15,0x1B,0x11},
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},{0x11,0x11,0x0A,0x04,0x04,0x04,0x04},
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},{0x0E,0x08,0x08,0x08,0x08,0x08,0x0E},
    {0x10,0x08,0x08,0x04,0x02,0x02,0x01},{0x0E,0x02,0x02,0x02,0x02,0x02,0x0E},
    {0x04,0x0A,0x11,0x00,0x00,0x00,0x00},{0x00,0x00,0x00,0x00,0x00,0x00,0x1F}
};

static void draw_text(SDL_Renderer *ren, int x, int y, const char *s, SDL_Color col) {
    SDL_SetRenderDrawColor(ren, col.r, col.g, col.b, 255);
    while (*s) {
        int c = toupper((unsigned char)*s);
        if (c >= 32 && c < 96) {
            const uint8_t *g = FONT5X7[c - 32];
            for (int r = 0; r < 7; r++)
                for (int b = 0; b < 5; b++)
                    if (g[r] & (1 << (4 - b))) SDL_RenderDrawPoint(ren, x + b, y + r);
        }
        x += 6; s++;
    }
}

static void draw_button(SDL_Renderer *ren, SDL_Rect rc, const char *label, bool active) {
    if (active) SDL_SetRenderDrawColor(ren, 84, 128, 212, 255);
    else        SDL_SetRenderDrawColor(ren, 64, 68, 82, 255);
    SDL_RenderFillRect(ren, &rc);
    SDL_SetRenderDrawColor(ren, 120, 126, 145, 255);
    SDL_RenderDrawRect(ren, &rc);
    SDL_Color tc = { 235, 238, 248, 255 };
    draw_text(ren, rc.x + 5, rc.y + (rc.h - 7) / 2, label, tc);
}

static void draw_dropdown_btn(SDL_Renderer *ren, SDL_Rect rc, const char *label) {
    SDL_SetRenderDrawColor(ren, 68, 73, 88, 255);
    SDL_RenderFillRect(ren, &rc);
    SDL_SetRenderDrawColor(ren, 134, 140, 160, 255);
    SDL_RenderDrawRect(ren, &rc);
    SDL_Color tc = { 240, 244, 255, 255 };
    draw_text(ren, rc.x + 6, rc.y + (rc.h - 7) / 2, label, tc);
    int ax = rc.x + rc.w - 13, ay = rc.y + rc.h / 2 - 2;
    SDL_SetRenderDrawColor(ren, 230, 235, 248, 255);
    for (int i = 0; i < 4; i++) SDL_RenderDrawLine(ren, ax + i, ay + i, ax + 6 - i, ay + i);
}

static void draw_slider(SDL_Renderer *ren, SDL_Rect rc, const char *label, int val, int min_v, int max_v) {
    SDL_Color tc = { 200, 206, 224, 255 };
    char buf[48];
    snprintf(buf, sizeof(buf), "%s: %d", label, val);
    draw_text(ren, rc.x, rc.y - 11, buf, tc);

    SDL_SetRenderDrawColor(ren, 34, 36, 46, 255);
    SDL_RenderFillRect(ren, &rc);
    int fill_w = (max_v > min_v) ? ((val - min_v) * rc.w) / (max_v - min_v) : 0;
    if (fill_w < 0) fill_w = 0;
    if (fill_w > rc.w) fill_w = rc.w;
    SDL_Rect bar = { rc.x, rc.y, fill_w, rc.h };
    SDL_SetRenderDrawColor(ren, 92, 146, 230, 255);
    SDL_RenderFillRect(ren, &bar);
    SDL_SetRenderDrawColor(ren, 120, 126, 145, 255);
    SDL_RenderDrawRect(ren, &rc);
}

static bool hit_rect(SDL_Rect r, int mx, int my) {
    return mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h;
}

static int slider_val_from_x(SDL_Rect r, int mx, int min_v, int max_v) {
    int t = mx - r.x;
    if (t < 0) t = 0;
    if (t > r.w) t = r.w;
    return min_v + (t * (max_v - min_v)) / (r.w > 0 ? r.w : 1);
}

static void blit_rgba(SDL_Renderer *ren, SDL_Texture *tex, const AimPixel *pix, int w, int h, SDL_Rect dst) {
    (void)h;
    SDL_UpdateTexture(tex, NULL, pix, w * (int)sizeof(AimPixel));
    SDL_RenderCopy(ren, tex, NULL, &dst);
}

int main(int argc, char **argv) {
    aim_math_init(AIM_MATH_AUTO);

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_Window *win = SDL_CreateWindow(
        "AIM " AIM_VERSION_STR " - Amiga Image Manipulator (Linux SDL2 Studio)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, WIN_W, WIN_H, SDL_WINDOW_SHOWN);
    if (!win) { SDL_Quit(); return 1; }

    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);

    AimEditorState ed;
    aim_editor_init(&ed, 560, 420);
    if (argc > 1) {
        AimDocument *loaded = aim_io_load(argv[1], NULL);
        if (loaded) aim_editor_set_doc(&ed, loaded);
    }

    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                         ed.doc->width, ed.doc->height);
    SDL_Texture *icon_tex  = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, ICON_SZ, ICON_SZ);
    SDL_Texture *wheel_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, CW_SIZE, CW_SIZE);
    SDL_Texture *vbar_tex  = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, VB_W, CW_SIZE);
    SDL_Texture *thumb_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, THUMB_W, THUMB_H);

    AimPixel wheel_buf[CW_SIZE * CW_SIZE];
    AimPixel vbar_buf[VB_W * CW_SIZE];
    AimPixel icon_buf[ICON_SZ * ICON_SZ];
    AimPixel thumb_buf[THUMB_W * THUMB_H];
    int cached_val = -1, cached_h = -1, cached_s = -1;
    int tex_w = ed.doc->width, tex_h = ed.doc->height;

    SDL_Rect canvas_area = { LEFT_W, TOP_BAR_H, WIN_W - LEFT_W - RIGHT_W, WIN_H - TOP_BAR_H };
    ed.pan_x = (canvas_area.w - ed.doc->width) / 2;
    ed.pan_y = (canvas_area.h - ed.doc->height) / 2;

    /* Left panel: 4x4 icons + modal options + HSV wheel */
    int opt_y = 224;
    SDL_Rect sl_opt1 = { 12, opt_y + 18, 186, 13 };
    SDL_Rect sl_opt2 = { 12, opt_y + 52, 186, 13 };
    SDL_Rect sl_opt3 = { 12, opt_y + 86, 186, 13 };
    SDL_Rect dd_gtype = { 12, opt_y + 14, 186, 20 };
    SDL_Rect dd_gmode = { 12, opt_y + 42, 186, 20 };
    SDL_Rect btn_grev = { 12, opt_y + 70, 90, 22 };
    SDL_Rect btn_gdth = { 108, opt_y + 70, 90, 22 };

    SDL_Rect rc_wheel = { 12, 356, CW_SIZE, CW_SIZE };
    SDL_Rect rc_vbar  = { 158, 356, VB_W, CW_SIZE };
    SDL_Rect rc_swap  = { 118, 504, 78, 22 };

    int rx = WIN_W - RIGHT_W + 12;
    SDL_Rect dd_blend   = { rx, 56, 250, 22 };
    SDL_Rect sl_lopac   = { rx, 100, 250, 13 };
    SDL_Rect btn_lvis   = { rx, 122, 80, 22 };
    SDL_Rect btn_llock  = { rx + 85, 122, 80, 22 };
    SDL_Rect btn_lalock = { rx + 170, 122, 80, 22 };
    SDL_Rect btn_lnew   = { rx, 150, 46, 22 };
    SDL_Rect btn_ldup   = { rx + 51, 150, 46, 22 };
    SDL_Rect btn_ldel   = { rx + 102, 150, 46, 22 };
    SDL_Rect btn_lup    = { rx + 153, 150, 46, 22 };
    SDL_Rect btn_ldown  = { rx + 204, 150, 46, 22 };
    SDL_Rect btn_lmerge = { rx, 178, 60, 22 };
    SDL_Rect btn_madd   = { rx + 64, 178, 58, 22 };
    SDL_Rect btn_medit  = { rx + 126, 178, 60, 22 };
    SDL_Rect btn_mapply = { rx + 190, 178, 60, 22 };

    static const char *top_labels[11] = {
        "UNDO", "REDO", "COPY", "PASTE", "FEATH", "BLUR", "ROT+15", "FLIP H", "INV", "SAVE", "FPU/INT"
    };
    SDL_Rect top_btns[11];
    for (int i = 0; i < 11; i++) top_btns[i] = (SDL_Rect){ 6 + i * 84, 5, 80, 24 };

    bool running = true;
    int active_drag = 0; /* 1..4 sliders, 10=wheel, 11=vbar, 12=pan */
    int open_popup = 0;  /* 0=none, 1=blend, 2=grad_type, 3=grad_mode */
    int hovered_tool = -1;
    bool space_held = false;
    int pan_sx = 0, pan_sy = 0, pan_ox = 0, pan_oy = 0;
    uint32_t hist[256];
    aim_widget_compute_histogram(ed.doc, hist);

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = false;
            else if (ev.type == SDL_KEYUP && ev.key.keysym.sym == SDLK_SPACE) {
                space_held = false;
                if (active_drag == 12) active_drag = 0;
            } else if (ev.type == SDL_KEYDOWN) {
                SDL_Keycode k = ev.key.keysym.sym;
                bool ctrl = (ev.key.keysym.mod & KMOD_CTRL) != 0;
                if (k == SDLK_SPACE) space_held = true;
                else if (k == SDLK_ESCAPE) { open_popup = 0; aim_doc_clear_selection(ed.doc); }
                else if (k == SDLK_z && ctrl) aim_doc_undo(ed.doc);
                else if (k == SDLK_y && ctrl) aim_doc_redo(ed.doc);
                else if (k == SDLK_c && ctrl) aim_clip_copy(ed.doc, &ed.clipboard);
                else if (k == SDLK_x && ctrl) aim_clip_cut(ed.doc, &ed.clipboard);
                else if (k == SDLK_v && ctrl) aim_clip_paste(ed.doc, &ed.clipboard);
                else if (k == SDLK_a && ctrl) aim_doc_sel_all(ed.doc);
                else if (k == SDLK_i && ctrl) aim_doc_sel_invert(ed.doc);
                else if (k == SDLK_LEFTBRACKET && ed.brush.diameter > 2) ed.brush.diameter -= 2;
                else if (k == SDLK_RIGHTBRACKET && ed.brush.diameter < 96) ed.brush.diameter += 2;
                else if (k == SDLK_x && !ctrl) aim_editor_swap_colors(&ed);
                else if (k == SDLK_d && !ctrl) aim_editor_reset_colors(&ed);
                else if (k == SDLK_EQUALS || k == SDLK_PLUS) aim_editor_zoom_in(&ed);
                else if (k == SDLK_MINUS) aim_editor_zoom_out(&ed);
                else if (k == SDLK_1) aim_editor_zoom_reset(&ed);
            } else if (ev.type == SDL_MOUSEWHEEL) {
                if (ev.wheel.y > 0) aim_editor_zoom_in(&ed);
                else if (ev.wheel.y < 0) aim_editor_zoom_out(&ed);
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                int mx = ev.button.x, my = ev.button.y;

                /* Handle open custom dropdown popups first */
                if (open_popup == 1) {
                    SDL_Rect pop = { dd_blend.x, dd_blend.y + dd_blend.h, dd_blend.w, AIM_BLEND_COUNT * 18 };
                    if (hit_rect(pop, mx, my)) {
                        int idx = (my - pop.y) / 18;
                        if (idx >= 0 && idx < AIM_BLEND_COUNT) aim_doc_set_layer_blend(ed.doc, ed.doc->active_layer, (AimBlendMode)idx);
                    }
                    open_popup = 0;
                    continue;
                } else if (open_popup == 2) {
                    SDL_Rect pop = { dd_gtype.x, dd_gtype.y + dd_gtype.h, dd_gtype.w, AIM_GRAD_TYPE_COUNT * 18 };
                    if (hit_rect(pop, mx, my)) {
                        int idx = (my - pop.y) / 18;
                        if (idx >= 0 && idx < AIM_GRAD_TYPE_COUNT) ed.grad_type = (AimGradientType)idx;
                    }
                    open_popup = 0;
                    continue;
                } else if (open_popup == 3) {
                    SDL_Rect pop = { dd_gmode.x, dd_gmode.y + dd_gmode.h, dd_gmode.w, AIM_GRAD_MODE_COUNT * 18 };
                    if (hit_rect(pop, mx, my)) {
                        int idx = (my - pop.y) / 18;
                        if (idx >= 0 && idx < AIM_GRAD_MODE_COUNT) ed.grad_mode = (AimGradientMode)idx;
                    }
                    open_popup = 0;
                    continue;
                }

                /* Top bar */
                for (int i = 0; i < 11; i++) {
                    if (hit_rect(top_btns[i], mx, my)) {
                        switch (i) {
                        case 0: aim_doc_undo(ed.doc); break;
                        case 1: aim_doc_redo(ed.doc); break;
                        case 2: aim_clip_copy(ed.doc, &ed.clipboard); break;
                        case 3: aim_clip_paste(ed.doc, &ed.clipboard); break;
                        case 4: aim_doc_sel_feather(ed.doc, 768); break;
                        case 5: aim_filter_gaussian_blur(ed.doc, 640); break;
                        case 6: aim_transform_rotate_layer_free(ed.doc, ed.doc->active_layer, 150); break;
                        case 7: aim_transform_flip_layer(ed.doc, ed.doc->active_layer, true, false); break;
                        case 8: aim_filter_invert(ed.doc); break;
                        case 9:
                            aim_io_save(ed.doc, "aim_artwork.aim", AIM_FMT_AIM);
                            aim_io_save(ed.doc, "aim_artwork.tga", AIM_FMT_TGA);
                            break;
                        case 10:
                            aim_math_set_mode(aim_math_get()->is_fpu ? AIM_MATH_INTEGER : AIM_MATH_FPU);
                            aim_doc_mark_all_dirty(ed.doc);
                            break;
                        }
                    }
                }

                /* 4x4 RTG Icon palette clicks */
                for (int i = 0; i < AIM_TOOL_COUNT; i++) {
                    SDL_Rect ir = { 16 + (i % 4) * (ICON_SZ + 14), 50 + (i / 4) * (ICON_SZ + 6), ICON_SZ, ICON_SZ };
                    if (hit_rect(ir, mx, my)) ed.active_tool = (AimToolType)i;
                }

                /* Context-sensitive modal tool options clicks */
                if (ed.active_tool == AIM_TOOL_GRADIENT) {
                    if (hit_rect(dd_gtype, mx, my)) open_popup = 2;
                    else if (hit_rect(dd_gmode, mx, my)) open_popup = 3;
                    else if (hit_rect(btn_grev, mx, my)) ed.grad_reverse = !ed.grad_reverse;
                    else if (hit_rect(btn_gdth, mx, my)) ed.grad_dither = !ed.grad_dither;
                } else if (ed.active_tool == AIM_TOOL_FILL || ed.active_tool == AIM_TOOL_WAND) {
                    if (hit_rect(sl_opt1, mx, my)) {
                        active_drag = 1;
                        uint8_t v = (uint8_t)slider_val_from_x(sl_opt1, mx, 0, 255);
                        if (ed.active_tool == AIM_TOOL_WAND) ed.wand_tolerance = v; else ed.fill_tolerance = v;
                    } else if (ed.active_tool == AIM_TOOL_WAND && hit_rect(sl_opt2, mx, my)) {
                        ed.wand_sample_merged = !ed.wand_sample_merged;
                    }
                } else if (ed.active_tool == AIM_TOOL_RECT || ed.active_tool == AIM_TOOL_ELLIPSE) {
                    if (hit_rect(dd_gtype, mx, my)) ed.shape_filled = !ed.shape_filled;
                    else if (hit_rect(sl_opt2, mx, my)) { active_drag = 2; ed.shape_border = slider_val_from_x(sl_opt2, mx, 1, 32); }
                } else if (ed.active_tool == AIM_TOOL_TEXT) {
                    if (hit_rect(sl_opt1, mx, my)) { active_drag = 1; ed.font_size = slider_val_from_x(sl_opt1, mx, 8, 96); }
                } else {
                    if (hit_rect(sl_opt1, mx, my))      { active_drag = 1; ed.brush.diameter = slider_val_from_x(sl_opt1, mx, 1, 96); }
                    else if (hit_rect(sl_opt2, mx, my)) { active_drag = 2; ed.brush.hardness = (uint8_t)slider_val_from_x(sl_opt2, mx, 0, 255); }
                    else if (hit_rect(sl_opt3, mx, my)) {
                        active_drag = 3;
                        uint8_t v = (uint8_t)slider_val_from_x(sl_opt3, mx, 1, 255);
                        if (ed.active_tool == AIM_TOOL_SMUDGE) ed.smudge_strength = v; else ed.brush.opacity = v;
                    }
                }

                /* HSV Color Wheel, Value Bar, Swatches */
                if (hit_rect(rc_wheel, mx, my)) {
                    active_drag = 10;
                    aim_widget_color_wheel_pick(mx - rc_wheel.x, my - rc_wheel.y, CW_SIZE, ed.fg_val,
                                                &ed.fg_hue, &ed.fg_sat, &ed.fg_color);
                } else if (hit_rect(rc_vbar, mx, my)) {
                    active_drag = 11;
                    int t = my - rc_vbar.y; if (t < 0) t = 0; if (t >= CW_SIZE) t = CW_SIZE - 1;
                    ed.fg_val = (uint8_t)(255 - (t * 255) / (CW_SIZE - 1));
                    ed.fg_color = aim_hsv_to_rgb(ed.fg_hue, ed.fg_sat, ed.fg_val);
                } else if (hit_rect(rc_swap, mx, my)) {
                    aim_editor_swap_colors(&ed);
                } else if (mx >= 12 && my >= 538 && my < 558) {
                    int si = (mx - 12) / 23;
                    if (si >= 0 && si < AIM_SWATCH_COUNT) {
                        if (SDL_GetModState() & KMOD_SHIFT) ed.swatches[si] = ed.fg_color;
                        else {
                            ed.fg_color = ed.swatches[si];
                            aim_rgb_to_hsv(ed.fg_color, &ed.fg_hue, &ed.fg_sat, &ed.fg_val);
                        }
                    }
                } else if (hit_rect(dd_blend, mx, my)) open_popup = 1;
                else if (hit_rect(sl_lopac, mx, my)) {
                    active_drag = 4;
                    aim_doc_set_layer_opacity(ed.doc, ed.doc->active_layer, (uint8_t)slider_val_from_x(sl_lopac, mx, 0, 255));
                } else if (hit_rect(btn_lvis, mx, my)) {
                    AimLayer *l = aim_doc_active_layer(ed.doc);
                    if (l) aim_doc_set_layer_visible(ed.doc, ed.doc->active_layer, !l->visible);
                } else if (hit_rect(btn_llock, mx, my)) {
                    AimLayer *l = aim_doc_active_layer(ed.doc);
                    if (l) aim_doc_set_layer_locked(ed.doc, ed.doc->active_layer, !l->locked);
                } else if (hit_rect(btn_lalock, mx, my)) {
                    AimLayer *l = aim_doc_active_layer(ed.doc);
                    if (l) aim_doc_set_layer_alpha_lock(ed.doc, ed.doc->active_layer, !l->alpha_locked);
                } else if (hit_rect(btn_lmerge, mx, my)) aim_doc_merge_down(ed.doc, ed.doc->active_layer);
                else if (hit_rect(btn_lnew, mx, my))     aim_doc_add_layer(ed.doc, NULL, aim_rgba(0, 0, 0, 0));
                else if (hit_rect(btn_ldup, mx, my))     aim_doc_duplicate_layer(ed.doc, ed.doc->active_layer);
                else if (hit_rect(btn_ldel, mx, my))     aim_doc_delete_layer(ed.doc, ed.doc->active_layer);
                else if (hit_rect(btn_lup, mx, my))      aim_doc_move_layer(ed.doc, ed.doc->active_layer, ed.doc->active_layer + 1);
                else if (hit_rect(btn_ldown, mx, my))    aim_doc_move_layer(ed.doc, ed.doc->active_layer, ed.doc->active_layer - 1);
                else if (hit_rect(btn_madd, mx, my)) {
                    AimLayer *l = aim_doc_active_layer(ed.doc);
                    if (l) {
                        if (!l->mask) aim_doc_layer_add_mask(ed.doc, ed.doc->active_layer, ed.doc->has_selection, 255);
                        else          aim_doc_layer_remove_mask(ed.doc, ed.doc->active_layer);
                    }
                } else if (hit_rect(btn_medit, mx, my)) {
                    AimLayer *l = aim_doc_active_layer(ed.doc);
                    if (l && l->mask) aim_doc_layer_set_editing_mask(ed.doc, ed.doc->active_layer, !l->editing_mask);
                } else if (hit_rect(btn_mapply, mx, my)) aim_doc_layer_apply_mask(ed.doc, ed.doc->active_layer);
                else if (hit_rect(canvas_area, mx, my)) {
                    if (space_held) {
                        active_drag = 12; pan_sx = mx; pan_sy = my; pan_ox = ed.pan_x; pan_oy = ed.pan_y;
                    } else {
                        int32_t dx, dy;
                        aim_editor_view_to_doc(&ed, mx - canvas_area.x, my - canvas_area.y, &dx, &dy);
                        aim_editor_pointer_down_ex(&ed, dx, dy, (SDL_GetModState() & KMOD_ALT) != 0);
                    }
                } else {
                    int row = 0;
                    for (int32_t i = ed.doc->layer_count - 1; i >= 0; i--, row++) {
                        SDL_Rect lr = { rx, 212 + row * 28, 250, 26 };
                        if (hit_rect(lr, mx, my)) {
                            if (mx < rx + 18) aim_doc_set_layer_visible(ed.doc, i, !ed.doc->layers[i]->visible);
                            else ed.doc->active_layer = i;
                            break;
                        }
                    }
                }
            } else if (ev.type == SDL_MOUSEMOTION) {
                int mx = ev.motion.x, my = ev.motion.y;
                hovered_tool = -1;
                for (int i = 0; i < AIM_TOOL_COUNT; i++) {
                    SDL_Rect ir = { 16 + (i % 4) * (ICON_SZ + 14), 50 + (i / 4) * (ICON_SZ + 6), ICON_SZ, ICON_SZ };
                    if (hit_rect(ir, mx, my)) hovered_tool = i;
                }
                if (active_drag == 1) {
                    if (ed.active_tool == AIM_TOOL_FILL) ed.fill_tolerance = (uint8_t)slider_val_from_x(sl_opt1, mx, 0, 255);
                    else if (ed.active_tool == AIM_TOOL_WAND) ed.wand_tolerance = (uint8_t)slider_val_from_x(sl_opt1, mx, 0, 255);
                    else if (ed.active_tool == AIM_TOOL_TEXT) ed.font_size = slider_val_from_x(sl_opt1, mx, 8, 96);
                    else ed.brush.diameter = slider_val_from_x(sl_opt1, mx, 1, 96);
                } else if (active_drag == 2) {
                    if (ed.active_tool == AIM_TOOL_RECT || ed.active_tool == AIM_TOOL_ELLIPSE)
                        ed.shape_border = slider_val_from_x(sl_opt2, mx, 1, 32);
                    else ed.brush.hardness = (uint8_t)slider_val_from_x(sl_opt2, mx, 0, 255);
                } else if (active_drag == 3) {
                    uint8_t v = (uint8_t)slider_val_from_x(sl_opt3, mx, 1, 255);
                    if (ed.active_tool == AIM_TOOL_SMUDGE) ed.smudge_strength = v; else ed.brush.opacity = v;
                } else if (active_drag == 4) {
                    aim_doc_set_layer_opacity(ed.doc, ed.doc->active_layer, (uint8_t)slider_val_from_x(sl_lopac, mx, 0, 255));
                } else if (active_drag == 10) {
                    aim_widget_color_wheel_pick(mx - rc_wheel.x, my - rc_wheel.y, CW_SIZE, ed.fg_val,
                                                &ed.fg_hue, &ed.fg_sat, &ed.fg_color);
                } else if (active_drag == 11) {
                    int t = my - rc_vbar.y; if (t < 0) t = 0; if (t >= CW_SIZE) t = CW_SIZE - 1;
                    ed.fg_val = (uint8_t)(255 - (t * 255) / (CW_SIZE - 1));
                    ed.fg_color = aim_hsv_to_rgb(ed.fg_hue, ed.fg_sat, ed.fg_val);
                } else if (active_drag == 12) {
                    ed.pan_x = pan_ox + (mx - pan_sx);
                    ed.pan_y = pan_oy + (my - pan_sy);
                } else if (ed.dragging) {
                    int32_t dx, dy;
                    aim_editor_view_to_doc(&ed, mx - canvas_area.x, my - canvas_area.y, &dx, &dy);
                    aim_editor_pointer_move(&ed, dx, dy);
                } else {
                    bool in = hit_rect(canvas_area, mx, my);
                    int32_t dx = 0, dy = 0;
                    if (in) aim_editor_view_to_doc(&ed, mx - canvas_area.x, my - canvas_area.y, &dx, &dy);
                    aim_editor_pointer_hover(&ed, dx, dy, in);
                }
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                active_drag = 0;
                if (ed.dragging) {
                    int32_t dx, dy;
                    aim_editor_view_to_doc(&ed, ev.button.x - canvas_area.x, ev.button.y - canvas_area.y, &dx, &dy);
                    aim_editor_pointer_up(&ed, dx, dy);
                    aim_widget_compute_histogram(ed.doc, hist);
                }
            }
        }

        if (ed.doc->width != tex_w || ed.doc->height != tex_h) {
            SDL_DestroyTexture(tex);
            tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                    ed.doc->width, ed.doc->height);
            tex_w = ed.doc->width; tex_h = ed.doc->height;
            aim_doc_mark_all_dirty(ed.doc);
        }
        AimRect dirty = aim_doc_composite(ed.doc);
        if (!aim_rect_empty(dirty)) {
            SDL_Rect upd = { dirty.x, dirty.y, dirty.w, dirty.h };
            const AimPixel *ptr = ed.doc->display + (size_t)dirty.y * (size_t)ed.doc->width + (size_t)dirty.x;
            SDL_UpdateTexture(tex, &upd, ptr, ed.doc->width * (int)sizeof(AimPixel));
            aim_widget_compute_histogram(ed.doc, hist);
        }

        SDL_SetRenderDrawColor(ren, 34, 36, 44, 255);
        SDL_RenderClear(ren);

        /* Canvas */
        SDL_RenderSetClipRect(ren, &canvas_area);
        SDL_Rect dst = { canvas_area.x + ed.pan_x, canvas_area.y + ed.pan_y,
                         (ed.doc->width * ed.zoom_pct) / 100, (ed.doc->height * ed.zoom_pct) / 100 };
        SDL_RenderCopy(ren, tex, NULL, &dst);

        if (ed.dragging && ed.active_tool == AIM_TOOL_LASSO && ed.lasso_pts && ed.lasso_count >= 2) {
            SDL_SetRenderDrawColor(ren, 255, 255, 110, 255);
            for (int32_t i = 1; i < ed.lasso_count; i++) {
                int32_t vx0, vy0, vx1, vy1;
                aim_editor_doc_to_view(&ed, ed.lasso_pts[i - 1].x, ed.lasso_pts[i - 1].y, &vx0, &vy0);
                aim_editor_doc_to_view(&ed, ed.lasso_pts[i].x, ed.lasso_pts[i].y, &vx1, &vy1);
                SDL_RenderDrawLine(ren, canvas_area.x + vx0, canvas_area.y + vy0,
                                   canvas_area.x + vx1, canvas_area.y + vy1);
            }
        } else if (ed.doc->has_selection && ed.doc->sel_mask) {
            SDL_SetRenderDrawColor(ren, 255, 255, 110, 255);
            AimRect s = ed.doc->selection;
            for (int32_t y = s.y; y < s.y + s.h; y++) {
                const uint8_t *row = ed.doc->sel_mask + (size_t)y * (size_t)ed.doc->width;
                for (int32_t x = s.x; x < s.x + s.w; x++) {
                    if (row[x] < 128) continue;
                    bool edge = (x == 0 || row[x - 1] < 128) || (x + 1 >= ed.doc->width || row[x + 1] < 128) ||
                                (y == 0 || ed.doc->sel_mask[(size_t)(y - 1) * (size_t)ed.doc->width + (size_t)x] < 128) ||
                                (y + 1 >= ed.doc->height || ed.doc->sel_mask[(size_t)(y + 1) * (size_t)ed.doc->width + (size_t)x] < 128);
                    if (edge && (((x + y) & 3) < 2)) {
                        int32_t vx, vy;
                        aim_editor_doc_to_view(&ed, x, y, &vx, &vy);
                        SDL_RenderDrawPoint(ren, canvas_area.x + vx, canvas_area.y + vy);
                    }
                }
            }
        }

        if (ed.dragging && aim_tool_has_rubberband(ed.active_tool)) {
            int32_t vx0, vy0, vx1, vy1;
            aim_editor_doc_to_view(&ed, ed.drag_start_x, ed.drag_start_y, &vx0, &vy0);
            aim_editor_doc_to_view(&ed, ed.last_doc_x, ed.last_doc_y, &vx1, &vy1);
            int sx0 = canvas_area.x + vx0, sy0 = canvas_area.y + vy0;
            int sx1 = canvas_area.x + vx1, sy1 = canvas_area.y + vy1;
            SDL_SetRenderDrawColor(ren, 120, 235, 255, 255);
            if (ed.active_tool == AIM_TOOL_LINE || ed.active_tool == AIM_TOOL_GRADIENT) {
                SDL_RenderDrawLine(ren, sx0, sy0, sx1, sy1);
            } else if (ed.active_tool == AIM_TOOL_RECT) {
                SDL_Rect rr = { sx0 < sx1 ? sx0 : sx1, sy0 < sy1 ? sy0 : sy1, abs(sx1 - sx0) + 1, abs(sy1 - sy0) + 1 };
                SDL_RenderDrawRect(ren, &rr);
            } else if (ed.active_tool == AIM_TOOL_ELLIPSE) {
                int cx = (sx0 + sx1) / 2, cy = (sy0 + sy1) / 2;
                int erx = abs(sx1 - sx0) / 2, ery = abs(sy1 - sy0) / 2;
                if (erx > 0 && ery > 0) {
                    for (int a = 0; a < 72; a++) {
                        int x0 = cx + (erx * (int)(100 * SDL_cos(a * 3.14159 / 36.0))) / 100;
                        int y0 = cy + (ery * (int)(100 * SDL_sin(a * 3.14159 / 36.0))) / 100;
                        int x1 = cx + (erx * (int)(100 * SDL_cos((a + 1) * 3.14159 / 36.0))) / 100;
                        int y1 = cy + (ery * (int)(100 * SDL_sin((a + 1) * 3.14159 / 36.0))) / 100;
                        SDL_RenderDrawLine(ren, x0, y0, x1, y1);
                    }
                }
            }
        }
        if (ed.hover_valid && aim_tool_uses_brush_cursor(ed.active_tool)) {
            int32_t vx, vy;
            aim_editor_doc_to_view(&ed, ed.hover_doc_x, ed.hover_doc_y, &vx, &vy);
            int cx = canvas_area.x + vx, cy = canvas_area.y + vy;
            int r = (ed.brush.diameter * ed.zoom_pct) / 200;
            if (r < 2) r = 2;
            SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
            int x = r, y = 0, err = 1 - r;
            while (x >= y) {
                SDL_RenderDrawPoint(ren, cx + x, cy + y); SDL_RenderDrawPoint(ren, cx + y, cy + x);
                SDL_RenderDrawPoint(ren, cx - y, cy + x); SDL_RenderDrawPoint(ren, cx - x, cy + y);
                SDL_RenderDrawPoint(ren, cx - x, cy - y); SDL_RenderDrawPoint(ren, cx - y, cy - x);
                SDL_RenderDrawPoint(ren, cx + y, cy - x); SDL_RenderDrawPoint(ren, cx + x, cy - y);
                y++; if (err < 0) err += 2 * y + 1; else { x--; err += 2 * (y - x) + 1; }
            }
        }
        SDL_RenderSetClipRect(ren, NULL);

        /* Panels BG */
        SDL_SetRenderDrawColor(ren, 46, 49, 60, 255);
        SDL_RenderFillRect(ren, &(SDL_Rect){ 0, 0, WIN_W, TOP_BAR_H });
        SDL_RenderFillRect(ren, &(SDL_Rect){ 0, TOP_BAR_H, LEFT_W, WIN_H - TOP_BAR_H });
        SDL_RenderFillRect(ren, &(SDL_Rect){ WIN_W - RIGHT_W, TOP_BAR_H, RIGHT_W, WIN_H - TOP_BAR_H });

        for (int i = 0; i < 11; i++) draw_button(ren, top_btns[i], top_labels[i], i == 10 && aim_math_get()->is_fpu);
        draw_text(ren, WIN_W - 224, 13, aim_math_get()->is_fpu ? "ENGINE: FPU" : "ENGINE: INT68020", (SDL_Color){160,224,180,255});

        /* Left: 4x4 RTG Icon Palette + Tooltip */
        SDL_Color hdr = { 230, 234, 245, 255 };
        draw_text(ren, 12, 38, "TOOLS", hdr);
        for (int i = 0; i < AIM_TOOL_COUNT; i++) {
            SDL_Rect ir = { 16 + (i % 4) * (ICON_SZ + 14), 50 + (i / 4) * (ICON_SZ + 6), ICON_SZ, ICON_SZ };
            aim_widget_render_tool_icon((AimToolType)i, icon_buf, ICON_SZ,
                                        ed.active_tool == (AimToolType)i, hovered_tool == i);
            blit_rgba(ren, icon_tex, icon_buf, ICON_SZ, ICON_SZ, ir);
        }
        SDL_SetRenderDrawColor(ren, 34, 37, 46, 255);
        SDL_RenderFillRect(ren, &(SDL_Rect){ 12, 202, 186, 16 });
        draw_text(ren, 18, 207, aim_tool_name(hovered_tool >= 0 ? (AimToolType)hovered_tool : ed.active_tool), hdr);

        /* Context-Sensitive Modal Tool Options */
        if (ed.active_tool == AIM_TOOL_GRADIENT) {
            draw_dropdown_btn(ren, dd_gtype, aim_grad_type_name(ed.grad_type));
            draw_dropdown_btn(ren, dd_gmode, aim_grad_mode_name(ed.grad_mode));
            draw_button(ren, btn_grev, "REVERSE", ed.grad_reverse);
            draw_button(ren, btn_gdth, "DITHER",  ed.grad_dither);
        } else if (ed.active_tool == AIM_TOOL_FILL || ed.active_tool == AIM_TOOL_WAND) {
            draw_slider(ren, sl_opt1, "TOLERANCE",
                        ed.active_tool == AIM_TOOL_WAND ? ed.wand_tolerance : ed.fill_tolerance, 0, 255);
            if (ed.active_tool == AIM_TOOL_WAND) draw_button(ren, sl_opt2, "SAMPLE MERGED", ed.wand_sample_merged);
        } else if (ed.active_tool == AIM_TOOL_RECT || ed.active_tool == AIM_TOOL_ELLIPSE) {
            draw_button(ren, dd_gtype, ed.shape_filled ? "FILLED: ON" : "FILLED: OFF", ed.shape_filled);
            draw_slider(ren, sl_opt2, "BORDER PX", ed.shape_border, 1, 32);
        } else if (ed.active_tool == AIM_TOOL_TEXT) {
            draw_slider(ren, sl_opt1, "FONT SIZE", ed.font_size, 8, 96);
            draw_text(ren, 12, opt_y + 44, ed.text_string, hdr);
        } else {
            draw_slider(ren, sl_opt1, "SIZE", ed.brush.diameter, 1, 96);
            draw_slider(ren, sl_opt2, "HARDNESS", ed.brush.hardness, 0, 255);
            if (ed.active_tool == AIM_TOOL_SMUDGE) draw_slider(ren, sl_opt3, "STRENGTH", ed.smudge_strength, 10, 255);
            else draw_slider(ren, sl_opt3, "OPACITY", ed.brush.opacity, 1, 255);
        }

        /* 24-bit HSV Color Wheel + Value Bar + Swatches */
        draw_text(ren, 12, 342, "COLOR WHEEL", hdr);
        if (cached_val != 255) {
            aim_widget_render_color_wheel(wheel_buf, CW_SIZE, 255, aim_rgba(46, 49, 60, 255));
            cached_val = 255;
        }
        blit_rgba(ren, wheel_tex, wheel_buf, CW_SIZE, CW_SIZE, rc_wheel);
        int32_t wcx, wcy;
        aim_widget_color_wheel_pos(ed.fg_hue, ed.fg_sat, CW_SIZE, &wcx, &wcy);
        SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
        SDL_RenderDrawRect(ren, &(SDL_Rect){ rc_wheel.x + wcx - 3, rc_wheel.y + wcy - 3, 7, 7 });

        if (cached_h != ed.fg_hue || cached_s != (int)ed.fg_sat) {
            aim_widget_render_value_bar(vbar_buf, VB_W, CW_SIZE, ed.fg_hue, ed.fg_sat);
            cached_h = ed.fg_hue; cached_s = (int)ed.fg_sat;
        }
        blit_rgba(ren, vbar_tex, vbar_buf, VB_W, CW_SIZE, rc_vbar);
        int vmy = rc_vbar.y + ((255 - (int)ed.fg_val) * (CW_SIZE - 1)) / 255;
        SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
        SDL_RenderDrawRect(ren, &(SDL_Rect){ rc_vbar.x - 2, vmy - 2, VB_W + 4, 5 });

        SDL_SetRenderDrawColor(ren, ed.bg_color.r, ed.bg_color.g, ed.bg_color.b, 255);
        SDL_RenderFillRect(ren, &(SDL_Rect){ 52, 508, 44, 20 });
        SDL_SetRenderDrawColor(ren, ed.fg_color.r, ed.fg_color.g, ed.fg_color.b, 255);
        SDL_RenderFillRect(ren, &(SDL_Rect){ 12, 500, 44, 24 });
        SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
        SDL_RenderDrawRect(ren, &(SDL_Rect){ 12, 500, 44, 24 });
        draw_button(ren, rc_swap, "SWAP", false);
        for (int i = 0; i < AIM_SWATCH_COUNT; i++) {
            SDL_Rect sr = { 12 + i * 23, 538, 20, 18 };
            SDL_SetRenderDrawColor(ren, ed.swatches[i].r, ed.swatches[i].g, ed.swatches[i].b, 255);
            SDL_RenderFillRect(ren, &sr);
            SDL_SetRenderDrawColor(ren, 24, 26, 34, 255);
            SDL_RenderDrawRect(ren, &sr);
        }

        /* Right panel: Layers + Custom Blend Dropdown + Thumbnails + Histogram */
        draw_text(ren, rx, 40, "LAYERS & MASKS", hdr);
        AimLayer *act = aim_doc_active_layer(ed.doc);
        draw_dropdown_btn(ren, dd_blend, act ? aim_blend_mode_name(act->blend_mode) : "Normal");
        draw_slider(ren, sl_lopac, "LAYER OPACITY", act ? act->opacity : 255, 0, 255);
        draw_button(ren, btn_lvis,   "VISIBLE", act && act->visible);
        draw_button(ren, btn_llock,  "LOCK",    act && act->locked);
        draw_button(ren, btn_lalock, "A-LOCK",  act && act->alpha_locked);
        draw_button(ren, btn_lnew, "+NEW", false);
        draw_button(ren, btn_ldup, "DUP", false);
        draw_button(ren, btn_ldel, "DEL", false);
        draw_button(ren, btn_lup,  "UP", false);
        draw_button(ren, btn_ldown,"DN", false);
        draw_button(ren, btn_lmerge, "MERGE", false);
        draw_button(ren, btn_madd,   (act && act->mask) ? "-MASK" : "+MASK", act && act->mask);
        draw_button(ren, btn_medit,  "ED MSK", act && act->editing_mask);
        draw_button(ren, btn_mapply, "APPLY", false);

        int row = 0;
        for (int32_t i = ed.doc->layer_count - 1; i >= 0 && row < 12; i--, row++) {
            AimLayer *l = ed.doc->layers[i];
            SDL_Rect lr = { rx, 212 + row * 28, 250, 26 };
            SDL_SetRenderDrawColor(ren, i == ed.doc->active_layer ? 74 : 52,
                                        i == ed.doc->active_layer ? 118 : 56,
                                        i == ed.doc->active_layer ? 202 : 70, 255);
            SDL_RenderFillRect(ren, &lr);
            SDL_SetRenderDrawColor(ren, l->visible ? 102 : 84, l->visible ? 212 : 88, l->visible ? 132 : 104, 255);
            SDL_RenderFillRect(ren, &(SDL_Rect){ lr.x + 4, lr.y + 7, 10, 12 });

            aim_widget_render_layer_thumb(l, thumb_buf, THUMB_W, THUMB_H);
            blit_rgba(ren, thumb_tex, thumb_buf, THUMB_W, THUMB_H,
                      (SDL_Rect){ lr.x + 18, lr.y + 3, THUMB_W, THUMB_H });

            char lbl[48];
            int pct = ((int)l->opacity * 100 + 127) / 255;
            char mf = l->mask ? (l->editing_mask ? '*' : (l->mask_enabled ? 'M' : 'm')) : ' ';
            snprintf(lbl, sizeof(lbl), "%c %-10.10s %3d%%", mf, l->name, pct);
            draw_text(ren, lr.x + 52, lr.y + 9, lbl, hdr);
        }

        /* Live Luminance Histogram at bottom of right panel */
        SDL_Rect hbox = { rx, WIN_H - 94, 250, 74 };
        draw_text(ren, rx, hbox.y - 12, "HISTOGRAM", hdr);
        SDL_SetRenderDrawColor(ren, 26, 28, 36, 255);
        SDL_RenderFillRect(ren, &hbox);
        uint32_t hmax = 1;
        for (int i = 0; i < 256; i++) if (hist[i] > hmax) hmax = hist[i];
        SDL_SetRenderDrawColor(ren, 150, 180, 232, 255);
        for (int c = 0; c < hbox.w; c++) {
            int bin = (c * 255) / (hbox.w - 1);
            int bh = (int)(((uint64_t)hist[bin] * (uint64_t)(hbox.h - 4)) / hmax);
            if (bh > 0) SDL_RenderDrawLine(ren, hbox.x + c, hbox.y + hbox.h - 2,
                                           hbox.x + c, hbox.y + hbox.h - 2 - bh);
        }

        /* Render open custom dropdown popup on top */
        if (open_popup == 1) {
            for (int i = 0; i < AIM_BLEND_COUNT; i++) {
                SDL_Rect pr = { dd_blend.x, dd_blend.y + dd_blend.h + i * 18, dd_blend.w, 18 };
                draw_button(ren, pr, aim_blend_mode_name((AimBlendMode)i), act && act->blend_mode == (AimBlendMode)i);
            }
        } else if (open_popup == 2) {
            for (int i = 0; i < AIM_GRAD_TYPE_COUNT; i++) {
                SDL_Rect pr = { dd_gtype.x, dd_gtype.y + dd_gtype.h + i * 18, dd_gtype.w, 18 };
                draw_button(ren, pr, aim_grad_type_name((AimGradientType)i), ed.grad_type == (AimGradientType)i);
            }
        } else if (open_popup == 3) {
            for (int i = 0; i < AIM_GRAD_MODE_COUNT; i++) {
                SDL_Rect pr = { dd_gmode.x, dd_gmode.y + dd_gmode.h + i * 18, dd_gmode.w, 18 };
                draw_button(ren, pr, aim_grad_mode_name((AimGradientMode)i), ed.grad_mode == (AimGradientMode)i);
            }
        }

        SDL_RenderPresent(ren);
    }

    SDL_DestroyTexture(thumb_tex);
    SDL_DestroyTexture(vbar_tex);
    SDL_DestroyTexture(wheel_tex);
    SDL_DestroyTexture(icon_tex);
    SDL_DestroyTexture(tex);
    aim_editor_shutdown(&ed);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
