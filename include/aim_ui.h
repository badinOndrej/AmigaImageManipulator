#ifndef AIM_UI_H
#define AIM_UI_H

#include "aim_types.h"
#include "aim_document.h"
#include "aim_tools.h"
#include "aim_transform.h"

struct AimMacroRecorder;

/*
 * Shared platform-independent editor state used by both the AmigaOS 3
 * Intuition/GadTools/CyberGraphX frontend and the Linux SDL2 frontend.
 */
typedef struct AimEditorState {
    AimDocument *doc;
    struct AimMacroRecorder *macro_rec;
    AimToolType active_tool;
    AimBrush brush;
    AimClipboard clipboard;

    AimPixel fg_color;
    AimPixel bg_color;
    int32_t fg_hue;          /* 0..359 */
    uint8_t fg_sat;          /* 0..255 */
    uint8_t fg_val;          /* 0..255 */
    AimPixel swatches[8];    /* User-customizable 8-color swatch bar */

    uint8_t fill_tolerance;
    uint8_t wand_tolerance;
    bool wand_sample_merged;

    /* Shape tool settings */
    bool shape_filled;
    int32_t shape_border;

    /* Gradient tool settings */
    AimGradientType grad_type;
    AimGradientMode grad_mode;
    bool grad_reverse;
    bool grad_dither;
    AimGradientRamp grad_ramp;

    /* Clone Stamp / Healing anchor & Smudge settings */
    bool clone_has_src;
    int32_t clone_src_x;
    int32_t clone_src_y;
    int32_t clone_offset_x;
    int32_t clone_offset_y;

    uint8_t smudge_strength;
    AimSmudgeState smudge;

    /* Dodge / Burn / Sponge tone settings */
    AimToneRange tone_range;
    uint8_t tone_exposure;     /* 10..255 */
    bool sponge_saturate;      /* true=Saturate, false=Desaturate */

    /* Symmetry painting */
    AimSymmetryMode sym_mode;
    int32_t sym_cx;            /* <0 means auto canvas center */
    int32_t sym_cy;

    /* Bezier Pen / Paths state */
    AimBezierNode path_nodes[AIM_MAX_PATH_NODES];
    int32_t path_count;
    bool path_closed;
    int32_t path_active_node;

    /* Text tool defaults (Module 2 + Module 6 Extended Typography) */
    char text_string[AIM_TEXT_MAX_LEN];
    char font_name[48];
    int32_t font_size;
    AimTextAlign text_align;
    int32_t text_line_spacing;   /* % of font_size (60..300, default 120) */
    int32_t text_letter_spacing; /* -4..+32 px (default 0) */
    uint8_t text_style;          /* AIM_TEXT_STYLE_* bitmask */
    uint8_t text_outline_width;  /* 1..8 px (default 1) */
    AimPixel text_outline_color; /* Outline RGBA (default black) */

    /* Viewport zoom (100 = 1:1, 50 = 50%, 200 = 200%, 400 = 400%) & pan */
    int32_t zoom_pct;
    int32_t pan_x;
    int32_t pan_y;

    /* Pointer drag & hover state (for live rubber-band & brush cursor previews) */
    bool dragging;
    int32_t drag_start_x;
    int32_t drag_start_y;
    int32_t last_doc_x;
    int32_t last_doc_y;
    bool stroke_has_mid;
    int32_t stroke_mid_x;
    int32_t stroke_mid_y;
    bool pp_active;
    bool pp_has_prev;
    int32_t pp_prev_x, pp_prev_y;
    int32_t pp_cur_x, pp_cur_y;
    AimPixel pp_cur_backup;
    int32_t move_orig_ox;
    int32_t move_orig_oy;
    AimRect move_content_bbox; /* Tight non-transparent local bbox of layer being moved */

    bool hover_valid;
    int32_t hover_doc_x;
    int32_t hover_doc_y;

    /* Freehand / polygon lasso point accumulator & selection modifier backup */
    AimPoint *lasso_pts;
    int32_t lasso_count;
    bool poly_active;
    AimSelOp active_sel_op;
    uint8_t *sel_op_backup;
    int32_t sel_op_w;
    int32_t sel_op_h;

    /* Interactive Crop tool state */
    bool crop_has_rect;
    AimRect crop_rect;
    bool crop_layer_only;
    bool crop_delete_pixels;

    /* Measure / Ruler tool state (Module 4) */
    bool measure_active;
    int32_t measure_x0, measure_y0;
    int32_t measure_x1, measure_y1;

    /* Tablet stylus pressure sensitivity (1..255) */
    bool tablet_pressure_enabled;
    bool tablet_active;
    uint8_t tablet_pressure;

    /* Status bar text */
    char status_text[128];
} AimEditorState;

void aim_editor_init(AimEditorState *ed, int32_t doc_w, int32_t doc_h);
void aim_editor_shutdown(AimEditorState *ed);
void aim_editor_set_doc(AimEditorState *ed, AimDocument *new_doc);

void aim_editor_swap_colors(AimEditorState *ed);
void aim_editor_reset_colors(AimEditorState *ed);
void aim_editor_zoom_in(AimEditorState *ed);
void aim_editor_zoom_out(AimEditorState *ed);
void aim_editor_zoom_reset(AimEditorState *ed);
void aim_editor_zoom_fit(AimEditorState *ed, int32_t view_w, int32_t view_h);

/* Coordinate conversion between viewport pixels and document pixels */
void aim_editor_view_to_doc(const AimEditorState *ed, int32_t vx, int32_t vy,
                            int32_t *doc_x, int32_t *doc_y);
void aim_editor_doc_to_view(const AimEditorState *ed, int32_t dx, int32_t dy,
                            int32_t *vx, int32_t *vy);

/* Pointer events in document coordinates */
void aim_editor_pointer_down(AimEditorState *ed, int32_t doc_x, int32_t doc_y);
void aim_editor_pointer_down_ex(AimEditorState *ed, int32_t doc_x, int32_t doc_y, bool alt_held);
void aim_editor_pointer_down_mod(AimEditorState *ed, int32_t doc_x, int32_t doc_y,
                                 bool shift_held, bool alt_held);
void aim_editor_pointer_move(AimEditorState *ed, int32_t doc_x, int32_t doc_y);
void aim_editor_pointer_up(AimEditorState *ed, int32_t doc_x, int32_t doc_y);
void aim_editor_pointer_hover(AimEditorState *ed, int32_t doc_x, int32_t doc_y, bool inside);
void aim_editor_set_pressure(AimEditorState *ed, uint8_t pressure, bool is_tablet);

/* Polygon selection, Bezier path & interactive crop helpers */
bool aim_editor_poly_add_vertex(AimEditorState *ed, int32_t doc_x, int32_t doc_y);
bool aim_editor_poly_finish(AimEditorState *ed);
void aim_editor_poly_pop_vertex(AimEditorState *ed);
void aim_editor_poly_cancel(AimEditorState *ed);
bool aim_editor_crop_apply(AimEditorState *ed);
void aim_editor_crop_cancel(AimEditorState *ed);
bool aim_editor_path_stroke(AimEditorState *ed);
bool aim_editor_path_to_selection(AimEditorState *ed);
void aim_editor_path_pop_node(AimEditorState *ed);
void aim_editor_path_clear(AimEditorState *ed);
int32_t aim_editor_symmetry_points(const AimEditorState *ed, int32_t x, int32_t y,
                                   AimPoint out[8]);

/* Helper: does active tool show a circular brush cursor? */
bool aim_tool_uses_brush_cursor(AimToolType tool);
/* Helper: does active tool show a rubber-band drag preview? */
bool aim_tool_has_rubberband(AimToolType tool);

/* Pure 32-bit integer Measure tool geometry (dist & angle in tenths of px / deg) */
void aim_measure_compute(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                         int32_t *out_dx, int32_t *out_dy,
                         int32_t *out_dist_x10, int32_t *out_angle_deg_x10);

/* Generate a rich multi-layer demo canvas showcasing blend modes & opacity */
void aim_editor_create_demo_artwork(AimDocument *doc);

#endif /* AIM_UI_H */
