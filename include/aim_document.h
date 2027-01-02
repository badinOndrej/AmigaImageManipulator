#ifndef AIM_DOCUMENT_H
#define AIM_DOCUMENT_H

#include "aim_types.h"
#include "aim_layer.h"

typedef enum AimUndoKind {
    AIM_UNDO_NONE = 0,
    AIM_UNDO_PIXEL_REGION,
    AIM_UNDO_MASK_REGION,
    AIM_UNDO_DOC_SNAPSHOT,
    AIM_UNDO_LAYER_OFFSET
} AimUndoKind;

/* RLE-compressed pixel/mask buffer for Fast RAM-friendly Undo on classic Amigas */
typedef struct AimRleBuf {
    uint8_t *data;
    size_t   comp_size;
    size_t   raw_size;
} AimRleBuf;

typedef struct AimCompressedLayer {
    char name[AIM_LAYER_NAME_LEN];
    int32_t width, height, offset_x, offset_y;
    uint8_t opacity;
    AimBlendMode blend_mode;
    bool visible, locked, alpha_locked;
    bool has_mask, mask_enabled, editing_mask;
    bool is_text_layer;
    char text_string[AIM_TEXT_MAX_LEN];
    char text_font[48];
    int32_t text_size, text_x, text_y;
    AimPixel text_color;
    AimTextAlign text_align;
    int32_t text_box_w, text_box_h;
    int32_t text_line_spacing, text_letter_spacing;
    uint8_t text_style, text_outline_width;
    AimPixel text_outline_color;
    bool is_group, group_collapsed, clipped;
    uint16_t group_id, parent_group_id;
    AimAdjKind adj_kind;
    int32_t adj_p0, adj_p1, adj_p2;
    AimLayerStyle style;
    AimRleBuf pixels_rle;
    AimRleBuf mask_rle;
} AimCompressedLayer;

typedef struct AimDocSnapshot {
    int32_t width;
    int32_t height;
    int32_t layer_count;
    int32_t active_layer;
    AimCompressedLayer *layers[AIM_MAX_LAYERS];
} AimDocSnapshot;

#define AIM_TILE_SIZE  32
#define AIM_TILE_SHIFT 5
#define AIM_MAX_GUIDES 32

typedef struct AimGuide {
    bool vertical;   /* true = vertical line at x=pos; false = horizontal at y=pos */
    int32_t pos;     /* Document coordinate */
} AimGuide;

typedef struct AimUndoEntry {
    AimUndoKind kind;
    int32_t layer_index;
    AimRect rect;
    AimRleBuf before_rle;
    AimRleBuf after_rle;
    uint8_t *pending_raw;    /* Fast raw backup held only during an active stroke */
    uint8_t **lazy_tiles;    /* Optional per-32x32-tile backup captured on-demand during strokes */
    int32_t lazy_cols;
    int32_t lazy_rows;
    int32_t lazy_layer_w;
    int32_t lazy_layer_h;
    int32_t lazy_ox;
    int32_t lazy_oy;
    size_t  lazy_item_sz;
    int32_t old_ox, old_oy;
    int32_t new_ox, new_oy;
    AimDocSnapshot *before_snap;
    AimDocSnapshot *after_snap;
    bool swapped;            /* True if RLE/snapshot payload is spilled to disk */
    size_t swap_bytes;       /* Size of spilled payload on disk */
    char swap_path[64];
    char label[32];
} AimUndoEntry;

typedef struct AimDocument {
    char filename[256];
    int32_t width;
    int32_t height;

    AimLayer *layers[AIM_MAX_LAYERS];
    int32_t layer_count;
    int32_t active_layer;

    /* Composited RGBA result (with alpha) and display buffer (over checkerboard) */
    AimPixel *composite;
    AimPixel *display;

    /* Optional screen-native RTG display buffer (packed in-cache per composited tile) */
    AimNativePixFmt native_fmt;
    uint8_t *native_display;
    int32_t native_bpp;
    int32_t native_stride;

    /* 64x64 Tiled Dirty-Region Tracker & Split-Stack Composite Cache */
    AimRect dirty;
    int32_t tile_cols;
    int32_t tile_rows;
    uint8_t *tile_dirty;        /* 1 byte per 64x64 tile */
    AimPixel *below_cache;      /* Lazily populated composite of layers [0 .. active-1] */
    uint8_t *below_tile_valid;  /* 1 byte per tile: 0=stale, 1=valid */
    AimPixel *above_cache;      /* Lazily populated composite of Normal layers [active+1 .. N-1] */
    uint8_t *above_tile_state;  /* 0=stale, 1=valid non-empty, 2=valid fully transparent */
    int32_t cache_active_layer;
    int32_t cache_block_lo;
    int32_t cache_block_hi;
    int32_t cache_layer_count;
    int32_t cache_w, cache_h;
    uint32_t below_sig;
    uint32_t above_sig;
    bool above_can_cache;
    bool disable_cache;         /* Diagnostic/test toggle to force uncached compositing */
    uint32_t cache_hits;
    uint32_t cache_misses;

    bool show_checkerboard;
    AimPixel backdrop_color;

    /* 8-bit selection mask (width * height, 0..255) + tight bounding box + Quick Mask */
    uint8_t *sel_mask;
    AimRect selection;
    bool has_selection;
    bool quick_mask;
    uint16_t next_group_id;

    /* Full structural + pixel Undo/Redo stack with configurable RAM budget & T: swap */
    AimUndoEntry undo_stack[AIM_MAX_UNDO];
    int32_t undo_count;
    int32_t undo_pos;
    size_t undo_mem_limit;      /* Max in-RAM compressed undo bytes (0 = unlimited) */
    bool undo_disk_swap;        /* Spill older entries to T: / /tmp when over budget */

    /* Draggable snap guides (Module 7) */
    AimGuide guides[AIM_MAX_GUIDES];
    int32_t guide_count;

    bool modified;
} AimDocument;

AimDocument *aim_doc_create(int32_t width, int32_t height, bool white_background);
void aim_doc_destroy(AimDocument *doc);

/* Layer management (all record structural undo entries automatically) */
int32_t aim_doc_add_layer(AimDocument *doc, const char *name, AimPixel fill);
int32_t aim_doc_insert_layer(AimDocument *doc, int32_t index, AimLayer *layer);
int32_t aim_doc_duplicate_layer(AimDocument *doc, int32_t index);
bool aim_doc_delete_layer(AimDocument *doc, int32_t index);
bool aim_doc_move_layer(AimDocument *doc, int32_t from_index, int32_t to_index);
bool aim_doc_merge_down(AimDocument *doc, int32_t index);
bool aim_doc_flatten(AimDocument *doc);
AimLayer *aim_doc_active_layer(AimDocument *doc);

/* Layer properties & mask controls */
void aim_doc_rename_layer(AimDocument *doc, int32_t index, const char *new_name);
void aim_doc_set_layer_visible(AimDocument *doc, int32_t index, bool visible);
void aim_doc_set_layer_opacity(AimDocument *doc, int32_t index, uint8_t opacity);
void aim_doc_set_layer_blend(AimDocument *doc, int32_t index, AimBlendMode mode);
void aim_doc_set_layer_offset(AimDocument *doc, int32_t index, int32_t ox, int32_t oy);
void aim_doc_set_layer_offset_tight(AimDocument *doc, int32_t index, int32_t ox, int32_t oy, AimRect local_bbox);
void aim_doc_set_layer_locked(AimDocument *doc, int32_t index, bool locked);
void aim_doc_set_layer_alpha_lock(AimDocument *doc, int32_t index, bool alpha_locked);
void aim_doc_set_layer_clipped(AimDocument *doc, int32_t index, bool clipped);

/* Layer Groups & Non-Destructive Adjustment Layers (Module 4) */
int32_t aim_doc_add_group(AimDocument *doc, const char *name);
void aim_doc_set_layer_group(AimDocument *doc, int32_t index, uint16_t parent_group_id);
void aim_doc_toggle_group_collapse(AimDocument *doc, int32_t index);
int32_t aim_doc_add_adjustment_layer(AimDocument *doc, AimAdjKind kind,
                                     int32_t p0, int32_t p1, int32_t p2);
bool aim_doc_update_adjustment_layer(AimDocument *doc, int32_t index,
                                     int32_t p0, int32_t p1, int32_t p2);
const char *aim_adj_kind_name(AimAdjKind kind);

/* Non-Destructive Live Layer Effects & Selection Stroke (Module 4) */
bool aim_doc_set_layer_style(AimDocument *doc, int32_t index, const AimLayerStyle *style, bool record_undo);
bool aim_doc_stroke_selection(AimDocument *doc, int32_t width_px, uint8_t position,
                              AimPixel color, uint8_t opacity);

bool aim_doc_layer_add_mask(AimDocument *doc, int32_t index, bool from_selection, uint8_t fill_val);
bool aim_doc_layer_remove_mask(AimDocument *doc, int32_t index);
bool aim_doc_layer_apply_mask(AimDocument *doc, int32_t index);
bool aim_doc_layer_invert_mask(AimDocument *doc, int32_t index);
void aim_doc_layer_set_mask_enabled(AimDocument *doc, int32_t index, bool enabled);
void aim_doc_layer_set_editing_mask(AimDocument *doc, int32_t index, bool editing);

/* Dirty region tracking, tiled split-stack cache & compositing */
void aim_doc_mark_dirty(AimDocument *doc, AimRect rect);
void aim_doc_mark_all_dirty(AimDocument *doc);
void aim_doc_invalidate_caches(AimDocument *doc);
void aim_doc_get_cache_stats(const AimDocument *doc, uint32_t *hits, uint32_t *misses);
bool aim_doc_resize_surfaces(AimDocument *doc, int32_t new_w, int32_t new_h);
AimRect aim_doc_composite(AimDocument *doc);
AimRect aim_doc_composite_viewport(AimDocument *doc, AimRect clip_rect, bool half_y);
AimRect aim_doc_composite_viewport_ex(AimDocument *doc, AimRect clip_rect, bool half_x, bool half_y);

/* Screen-native RTG pixel format packing & per-document native display cache */
int32_t     aim_native_pixfmt_bpp(AimNativePixFmt fmt);
const char *aim_native_pixfmt_name(AimNativePixFmt fmt);
void        aim_pack_rgba_row(uint8_t *dst, const AimPixel *src, int32_t count, AimNativePixFmt fmt);
bool        aim_doc_set_native_format(AimDocument *doc, AimNativePixFmt fmt);

/* Selection API (modifiers, grow/shrink/border/smooth, layer alpha & Quick Mask) */
void aim_doc_set_selection(AimDocument *doc, AimRect rect);
void aim_doc_clear_selection(AimDocument *doc);
void aim_doc_sel_all(AimDocument *doc);
void aim_doc_sel_ellipse(AimDocument *doc, AimRect bounds);
void aim_doc_sel_polygon(AimDocument *doc, const AimPoint *pts, int32_t count);
void aim_doc_sel_magic_wand(AimDocument *doc, int32_t x, int32_t y, uint8_t tolerance, bool sample_merged);
void aim_doc_sel_invert(AimDocument *doc);
void aim_doc_sel_feather(AimDocument *doc, int32_t radius_fp8);
void aim_doc_sel_combine(AimDocument *doc, const uint8_t *base_mask, AimSelOp op);
void aim_doc_sel_grow(AimDocument *doc, int32_t px);
void aim_doc_sel_shrink(AimDocument *doc, int32_t px);
void aim_doc_sel_border(AimDocument *doc, int32_t width_px);
void aim_doc_sel_smooth(AimDocument *doc, int32_t radius_px);
bool aim_doc_sel_from_layer_alpha(AimDocument *doc, int32_t layer_index, AimSelOp op);
void aim_doc_set_quick_mask(AimDocument *doc, bool enabled);
void aim_doc_sel_recompute_bounds(AimDocument *doc);
uint8_t aim_doc_sel_alpha_at(const AimDocument *doc, int32_t x, int32_t y);
AimRect aim_doc_effective_clip(const AimDocument *doc);

/* Undo / Redo (pixel region, mask region, and full structural snapshots) */
void aim_doc_undo_clear(AimDocument *doc);
bool aim_doc_undo_begin_region(AimDocument *doc, int32_t layer_index, AimRect rect, const char *label);
bool aim_doc_undo_begin_lazy_region(AimDocument *doc, int32_t layer_index, const char *label);
void aim_doc_undo_touch_rect(AimDocument *doc, AimRect doc_rect);
bool aim_doc_undo_begin_snapshot(AimDocument *doc, const char *label);
bool aim_doc_undo_begin_offset(AimDocument *doc, int32_t layer_index, const char *label);
bool aim_doc_undo_commit(AimDocument *doc);
bool aim_doc_undo(AimDocument *doc);
bool aim_doc_redo(AimDocument *doc);
bool aim_doc_undo_jump(AimDocument *doc, int32_t target_pos);
bool aim_doc_can_undo(const AimDocument *doc);
bool aim_doc_can_redo(const AimDocument *doc);
const char *aim_doc_undo_label(const AimDocument *doc);
const char *aim_doc_undo_step_label(const AimDocument *doc, int32_t index);
size_t aim_doc_undo_memory_bytes(const AimDocument *doc);
size_t aim_doc_undo_raw_bytes(const AimDocument *doc);
size_t aim_doc_undo_disk_bytes(const AimDocument *doc);
void   aim_doc_set_undo_budget(AimDocument *doc, size_t max_ram_bytes, bool disk_swap);

/* Guides & Snapping (Module 7) */
int32_t aim_doc_add_guide(AimDocument *doc, bool vertical, int32_t pos);
bool    aim_doc_remove_guide(AimDocument *doc, int32_t index);
void    aim_doc_clear_guides(AimDocument *doc);
int32_t aim_doc_find_guide(const AimDocument *doc, bool vertical, int32_t pos, int32_t tol);
void    aim_doc_snap_point(const AimDocument *doc, int32_t *x, int32_t *y, int32_t tol);

/* Sample composited pixel */
AimPixel aim_doc_sample_pixel(const AimDocument *doc, int32_t x, int32_t y);

#endif /* AIM_DOCUMENT_H */
