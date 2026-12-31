# AIM — Feature Roadmap (v2.1.0)

Everything from Milestones 1–7 and the original Nice-to-Haves shipped in **AIM v1.1.0** (see [TODO.md](TODO.md)), Modules 1–4 shipped in **AIM v1.5.0**, Modules 5–7 shipped in **AIM v2.0.0**, and Module 8 shipped in **AIM v2.1.0** targeting smoother usability on real 68040/68060 + RTG hardware.

---

## 1. Performance & Large-Canvas Speedups (Completed)
- [x] **Split-Stack Composite Cache (Below / Above Active Layer)**: Lazily caches per-tile flattened composites below (`0 .. active-1`) and above (`active+1 .. N-1` for Normal layers, with transparent-tile skip) so painting/editing on a 7+ layer document only re-blends the active layer!
- [x] **Tiled Dirty-Region Compositor**: 64×64 tile dirty bitmask so disjoint strokes and layer offset drags only composite & blit touched tiles.
- [x] **Fast Draft Live Preview in Filter Dialogs**: Automatic 2×/3× downsampled (4×–9× fewer pixels) live preview during slider drags across all 18 live-preview filters on large layers (> 256×256), snapping immediately to full resolution on release / Apply.
- [x] **Hand-Tuned 68020/060 Assembly Hot Loops**: Pure 68020 assembly (`src/core/aim_math_m68k.S`, zero FPU opcodes, 0-LSB bit-exact parity verified under `vamos`) for `Normal` (op=255), `Multiply`, and transparency `Checkerboard` row compositing.
- [x] **Configurable Undo Memory Budget & Disk Swap**: Configurable Fast RAM budget (`2 MB` / `8 MB` / `32 MB` / `Unlimited`) with optional `T:` disk swap spilling older compressed RLE undo steps to disk and restoring on demand (persisted in `ENVARC:AIM.prefs`, configurable in `Engine` menu).

---

## 2. Painting, Retouching & Typography (Completed)
- [x] **Editable Text Layers (`.AIM` v4)**: Preserve text string, font name, size, alignment (Left/Center/Right), anchor, and color as layer metadata so text layers can be edited or re-styled later in-place with full Undo/Redo and automatic rasterization fallback (backward-compatible with `.AIM` v1–v3).
- [x] **Dodge, Burn & Sponge Tools**: Local Shadows/Midtones/Highlights exposure (`Dodge` / `Burn`) and saturation (`Sponge` Saturate/Desaturate) brush tools.
- [x] **Healing Brush**: Seamless texture-matching clone retouching (Alt-click source anchor; transfers high-frequency source detail while matching destination local tone).
- [x] **Symmetry Painting**: Toggleable Horizontal, Vertical, Quad (4-Way), Radial 6-Way, and Radial 8-Way live mirror painting guides & mirrored strokes (`View -> Symmetry`).
- [x] **Bezier Pen / Paths Tool**: Draw smooth cubic Bézier curves with editable tangent handles; stroke path with active brush or convert path to anti-aliased selection (`Stroke` / `To Sel` / `Clear`).
- [x] **Extended Brush Engine**: Spacing %, Rotation angle, Size/Opacity jitter (`Brush Dynamics` dialog), live 22×22 brush tip thumbnail preview in Tools & Options, and multi-tip `.abr` v1/v2 picker dialog with live tip previews.
- [x] **Multi-Stop Gradient Editor**: Custom color stops and opacity stops for gradients (`Multi-Stop` mode + `Edit Stops...` dialog with draggable stop pointers, RGBA/Alpha sliders, `Use FG`, `+ Add` / `- Del`, and 6 built-in presets).

---

## 3. Color & Tone Adjustments (Completed)
- [x] **Curves Tool**: Interactive Fritsch-Carlson monotone cubic spline editor (`Filter -> Color & Tone -> Curves...`, `Amiga+K`) with live 256-bin histogram backdrop and independent Master (RGB), Red, Green, Blue, and Alpha channels.
- [x] **Color Balance**: Cyan/Red, Magenta/Green, and Yellow/Blue bipolar sliders split across Shadows, Midtones, and Highlights with Preserve Luminosity toggle.
- [x] **Auto Levels / Auto Contrast / Auto White Balance**: One-click per-channel histogram stretch, unified luminance contrast stretch, and gray-world color balance (`Filter -> Auto Adjust`).
- [x] **Threshold, Posterize & Channel Mixer**: Interactive Threshold (0–255), Posterize (2–32 levels), and Channel Mixer (R/G/B weights `-200..+200%`, Constant `-100..+100%`, plus Monochrome B&W mode).
- [x] **Gradient Map**: Map image luminance to FG/BG, custom Multi-Stop ramps, or built-in presets with Reverse toggle and direct `Edit Stops...` integration.

---

## 4. Layers, Masks & Selections (Completed)
- [x] **Selection Modifiers & Operations**: `Shift` (Add), `Alt` (Subtract), and `Shift+Alt` (Intersect) across Marquee, Ellipse, Lasso, Polygon, and Magic Wand; plus `Grow`, `Shrink`, `Border`, `Smooth`, and `Selection from Layer Alpha` (`Edit -> Selection`).
- [x] **Animated Marching Ants & Quick Mask Mode**: Lightweight 5 Hz `IDCMP_INTUITICKS` XOR-delta animated selection outline (zero CPU overhead when no selection) and rubylith red Quick Mask overlay (`Q` key / `Edit -> Selection -> Quick Mask Mode`) to paint selections directly with Brush & Eraser.
- [x] **Layer Groups / Folders**: Collapsible layer folders (`Layer -> New Layer Group`, `Group / Ungroup Layer`, `[-]`/`[+]` toggle in Layers panel) with pass-through or isolated group blending, opacity, and group masks.
- [x] **Clipping Masks**: Clip a layer's (or chain of layers') visibility to the alpha channel of the non-clipped base layer beneath it (`Layer -> Toggle Clipping Mask`, cyan hook indicator in Layers panel).
- [x] **Drag-and-Drop Layer Reordering**: Drag rows directly up/down inside the Layers & Masks list with a gold drop-insertion bar instead of clicking Up/Down repeatedly.
- [x] **Non-Destructive Adjustment Layers**: Live Levels, Brightness/Contrast, HSL, and Invert adjustment layers (`Layer -> Adjustment Layer`) that can be toggled, masked, clipped, or re-edited at any time (persisted in `.AIM` v5).

---

## 5. Transforms, Filters & Generators (Completed)
- [x] **Interactive On-Canvas Filter Pivot Point**: Click/drag directly on the canvas (including outside the active layer's bounds) to place a visible crosshair pivot for all center-based filters — **Twirl**, **Pinch / Spherize**, **Concentric Ripple**, **Radial Blur (Spin/Zoom)**, **Lens Flare** (replacing X/Y sliders), **Shear**, **Vignette**, and **Chromatic Aberration** — plus a **`Reset Pvt`** button to snap back to the active layer's center.
- [x] **Free Transform / Perspective & 4-Corner Warp**: Interactive on-canvas 4-corner bounding box (`Transform -> Free Transform / Persp...`, `Amiga+T`) with **Persp**, **Scale**, and **Rotate** modes, **Flip H/V**, **Reset**, and exact pure-integer 3×3 projective homography warping pixels + layer masks.
- [x] **More Filters & Stylize Effects**:
  - **Lens Blur (Bokeh)**: Circular aperture disc blur with adjustable radius, specular highlight bloom, and threshold (`Filter -> Blur & Sharpen -> Lens Blur (Bokeh)...`).
  - **Selective Gaussian Blur**: Edge-preserving bilateral blur (radius + edge threshold) smoothing flat regions while preserving sharp edges (`Filter -> Blur & Sharpen -> Selective Gaussian...`).
  - **Median / Smart Denoise**: Fast sliding-histogram median filter with optional edge-preserving smart threshold (`Filter -> Blur & Sharpen -> Median / Denoise...`).
  - **Vignette & Chromatic Aberration**: Pivot-aware radial edge darkening/brightening (`Render & Style -> Vignette...`) and radial R/B dispersion (`Distort -> Chromatic Aberration...`).
  - **Halftone / Newsprint Dots & Retro Bayer Dither**: Rotated B&W/Color halftone dots and ordered Bayer 4×4 dither (`Render & Style -> Halftone / Dither...`).
  - **Seamless Tile Offset**: Wrap-around or clear-edge pixel shift with 1-click `+50%` seam-check button (`Distort -> Tile Offset...`).
  - **Perlin / Plasma Clouds Generator**: Multi-octave tileable FG/BG Clouds, Plasma RGB, and Marble/Turbulence (`Render & Style -> Clouds / Plasma...`).
  - **Oil Paint / Kuwahara Painterly Filter**: 4-quadrant min-variance painterly brushstrokes (`Render & Style -> Oil Paint (Kuwahara)...`).

---

## 6. AmigaOS Integration & File Formats (Completed)
- [x] **Expanded Export Formats & Interactive Export Options Dialog**: Unified Dark Studio export settings dialog (`amiga_dialog_export_options`) before saving:
  - **JPEG**: Quality slider (1–100%), chroma subsampling (4:4:4 / 4:2:0), grayscale toggle, and background matte color (White / Black / FG / BG) for transparent areas.
  - **PNG**: Compression level (Fast / Balanced / Best), color mode (RGBA 32-bit / RGB 24-bit / Grayscale / Indexed PNG8), and row filter strategy (None / Sub / Up / Paeth / Adaptive).
  - **TIFF**: Uncompressed, PackBits RLE, or Deflate compression, RGB 24-bit / RGBA 32-bit, and Big-Endian (`MM`) / Little-Endian (`II`) byte order (load & save).
  - **GIF**: Palette size (2–256 colors), transparency index toggle, dithering mode (None / Bayer / Floyd-Steinberg / Atkinson), and 4-pass interlacing (GIF89a load & save).
- [x] **AmigaOS `clipboard.device` IFF-ILBM Support**: Native `PRIMARY_CLIP` IFF-ILBM read/write (`src/amiga/amiga_clipboard.c`) mirroring Cut/Copy/Copy Merged and adding `Edit -> Paste System Clipboard` (plus automatic fallback on Paste).
- [x] **Indexed 2..256-Color Palette Export & Palette Editor**: Interactive 16×16 RTG Indexed Palette Editor (`amiga_dialog_palette_editor`) with lockable color badges, transparency slot, Re-Quantize, FG pick/set, and Bayer / Floyd-Steinberg / Atkinson dithering for ECS/AGA 2..256-color IFF-ILBM, PNG8, and GIF.
- [x] **Basic `.PSD` Import / Export**: Native multi-layer Adobe Photoshop `.PSD` read/write (`aim_load_psd` / `aim_save_psd`) preserving layers, names, offsets, opacity, visibility, clipping, and common blend modes with PackBits RLE channels.
- [x] **Unsaved-Changes Protection & Recent Files**: `Save | Discard | Cancel` prompt before closing modified documents or quitting, title-bar `*` dirty indicator, and `Project -> Open Recent` submenu (up to 6 MRU entries persisted in `ENVARC:AIM.prefs`).
- [x] **ARexx Script Menu & Sample Scripts**: Dedicated `ARexx` top-level menu launching `SYS:Rexxc/RX` asynchronously (`SYS_Asynch`) with `Run ARexx Script...` plus 3 bundled scripts in `Samples/` (`BatchResize.rexx`, `ConvertToHAM8.rexx`, `ThumbnailSheet.rexx`).
- [x] **AmigaOS Localization (`locale.library`)**: Native `locale.library` V38+ `AIM.catalog` loader (`src/amiga/amiga_locale.c`) with CatComp descriptor (`docs/AIM.cd`) packaged in the distribution.

---

## 7. Studio UI & Ergonomics (Completed)
- [x] **Single-Key Tool Shortcuts**: Classic Photoshop/GIMP keys (`V` Move, `M` Marquee/Ellipse, `L` Lasso/Poly, `W` Wand, `C` Crop, `B` Brush, `E` Eraser, `G` Gradient/Fill, `I` Eyedropper, `S` Clone, `T` Text, `P` Pen, `J` Heal, `H` Smudge, `O` Dodge/Burn/Sponge, `U` Shapes) when no text input gadget is active.
- [x] **Rulers, Guides & Pixel Grid**: Toggleable top/left canvas rulers (`View -> Toggle Rulers`), draggable snap guides pulled right off the rulers (and movable/deletable with Move tool; `View -> Guides`), and a crisp pixel grid overlay at `400%+` zoom (`View -> Toggle Pixel Grid`, zoom expanded to `12%..800%`).
- [x] **Status Info Bar & Navigator Window**: Live canvas bottom info bar showing cursor `(X, Y)`, live sampled RGBA/Hex swatch & readout, zoom `%`, and doc size; Zoom Fit-to-Window (`View -> Zoom Fit Window`, `Amiga+0` / `Ctrl+0`); and a floating **Navigator** bird's-eye minimap (`View -> Navigator Window`) with click/drag red viewport panning and `- / Fit / 100% / +` zoom buttons.
- [x] **Visual Undo History Panel**: Scrollable floating **Undo History** panel (`View -> Undo History Window`) showing named undo states with 1-click multi-step jump backward/forward (`aim_doc_undo_jump`) and Undo/Redo buttons.
- [x] **Custom UI Themes**: Runtime-switchable **Dark Studio**, **Classic Workbench 3.x**, and **Midnight Teal** themes (`View -> UI Theme`), persisted in `ENVARC:AIM.prefs` alongside view options.

---

## 8. Deep 68040 / 68060 & RTG Performance Optimization (Completed)
Target: substantially lower Fast RAM and Zorro/RTG bus pressure to improve interactive responsiveness on real 25 MHz 68040 and 50 MHz 68060 RTG systems.

### 8.1 RTG Blitter & Native Pixel Format (Completed)
- [x] **Screen-Native RTG Display Buffer**: Query `GetCyberMapAttr(..., CYBRMATTR_PIXFMT)` once per screen and pack the final composited + checkerboard output directly into the screen's native format (`RGB16` / `RGB16PC` 565, `ARGB32`, `BGRA32`, etc.) instead of always calling `WritePixelArray(..., RECTFMT_RGBA)` — eliminating per-pixel CPU format conversion in CyberGraphX/Picasso96 and halving Zorro VRAM bus bandwidth on 16-bit RTG screens.
- [x] **Hardware-Accelerated Panning (`ScrollRasterBF` / VRAM Backing Bitmap)**: Shift existing on-screen pixels inside RTG VRAM during canvas panning (`ClipBlit`) and only composite/upload the newly exposed edge strip instead of re-blitting the full viewport.

### 8.2 L1 Cache & Compositor Bandwidth (Completed)
- [x] **L1-Cache-Sized Micro-Tile Compositing**: Shrunk compositor tiles from 64×64 (16 KB) to 32×32 (4 KB) with a 32×16 (2 KB) L1-resident scratch band for multi-layer blending + zero-copy direct fast path when split-cache reduces a tile to 1 active layer.
- [x] **Per-Layer Non-Empty Tile Bitmask (Sparse Skipping)**: Maintained a 32×32 per-layer occupancy map (`AimLayer::occ_tiles`) so empty transparent regions on sparse layers skip immediately without streaming zeros from Fast RAM (preserved across layer moves/visibility/opacity changes and lazily refreshed on edits/undo).
- [x] **Split-Stack Cache Support with Groups, Clipping & Adjustment Layers**: Replaced the blanket `!doc_has_mod4_layers(doc)` cache bypass with exact active dependency block computation (`compute_active_cache_block` + `can_cache_above_range`) so `below_cache` and `above_cache` stay active and bit-exact even with Layer Groups, Clipping Masks, and Adjustment Layers.
- [x] **Zero-Division Reciprocal LUT for Semi-Transparent `SrcOver`**: Evaluated premultiplied storage vs straight RGBA and eliminated 40-cycle `divu.w` calls in semi-transparent `Normal` compositing (`aim_math_int.c` & `aim_math_m68k.S`) via a 512-byte 16-bit reciprocal LUT (`aim_recip16_lut` + single `mulu.w`, verified `max_q=255, err<=1` vs exact division and 0-LSB bit-exact C↔ASM parity).

### 8.3 68040 / 68060 CPU & Assembly Tuning (Completed)
- [x] **Eliminate 68040/68060 Unimplemented Instruction Traps (FPSP / ISP)**: Switched all AmigaOS builds to `-m68020-60` (still 100% 68020/030/040/060 compatible in one binary) with an automated `objdump` gate in `make test-amiga`, eliminating all **176** 68040/060 FPSP trap opcodes (`92 × fmovecrx` + `84 × fintrz`) down to **0**, and eliminating 64-bit `int64_t` math from per-pixel loops (`int_sin_deg10_q16` 0.5° Q16 LUT, pure 32-bit Q12 Catmull-Rom `int_resize_bicubic`, `int_distort_twirl`, `int_radial_blur`, and opaque zero-division `bilerp_premul`).
- [x] **Expand `aim_math_m68k.S` Assembly Hot Loops & Hybrid FPU/INT Dispatch**: Added 0-LSB verified pure-68020 zero-division assembly kernels for variable-opacity/masked `Normal` blending (`aim_m68k_blend_normal_op_row`) and brush dab stamping (`aim_m68k_stamp_dab_row`) alongside the 8.1 native RTG packers; delegated 8-bit pixel loops in `aim_math_fpu.c` (`blend_row`, `composite_checker_row`, `gaussian_blur_h/v`, `adjust_hsl`, `convolve_3x3`) to the ASM/integer hot loops so FPU mode is never slower than Integer mode on compositing while retaining trap-free Hardware FPU for geometric/bicubic/radial/gradient math.
- [x] **Symmetric-Folded Pure-32-bit True Gaussian Blur**: Kept 100% true mathematical Gaussian blur (preserving exact Gaussian appearance instead of Box Blur) while eliminating 64-bit `__muldi3`/`__udivdi3` via Q14 32-bit weights (`sum = 16384`), symmetric kernel folding (`w[i] * (left + right)`, halving multiplies), branch-free interior scanlines, and an opaque zero-division fast path (**~5.7× speedup** in `vamos`).

### 8.4 Interactive Responsiveness & Perceived Speed (Completed)
- [x] **Native AmigaOS Wait Indicators (Busy Pointer + Status Bar/Title Feedback)**: Display the native AmigaOS 3.0+ `WA_BusyPointer` stopwatch cursor across all AIM windows plus a live `"Working: ..."` status bar/title-bar banner during file Open/Save/Export, heavy filters, transforms, flatten/merge, and Undo/Redo.
- [x] **`IDCMP_MOUSEMOVE` Event Coalescing**: Drain queued mouse-move events across the canvas port (coalescing Pan/Move/Crop/Hover to the latest coordinate while recording every intermediate brush stroke segment and flushing once per burst), floating studio panels (`shared_port`: Layer Opacity, Navigator drag, Color Wheel, Tool sliders), and interactive Filter / Levels / Curves dialogs so slow CPUs never accumulate input lag.
- [x] **Half-Resolution Working Proxy When Zoomed Out (≤ 50%)**: Added a true 2×2 half-resolution compositor path (`aim_doc_composite_viewport_ex`, ~4× fewer pixels blended/checkerboarded/RTG-packed per tile) active during interactive drags, Layer Opacity scrubs, and brush strokes when zoomed out ≤ 50%, automatically refined to crisp full-resolution on mouse-up (`amiga_canvas_refine_draft`).
- [x] **Viewport-Clipped Lazy Compositing**: Switched document open (`amiga_mdi_open_doc`), `aim_doc_set_native_format`, and `amiga_canvas_flush_dirty` to strictly composite/pack only dirty 32×32 tiles intersecting the visible window viewport, deferring off-screen dirty tiles in `tile_dirty[]` until scrolled into view, displayed in Navigator, or saved/exported.
- [x] **Deferred Layer & Navigator Thumbnail Updates**: Debounced single-row layer thumbnail (`amiga_panels_refresh_active_thumb`) and Navigator refreshes (`amiga_defer_thumbs`) to idle `IDCMP_INTUITICKS` ticks (~800 ms after mouse-up, pushed out on new `SELECTDOWN`) so consecutive strokes never stall waiting for thumbnail regeneration.
- [x] **Lazy 32×32 Tile-Backed Brush Undo, Smooth Curve Interpolation & Live Drag Preview Toggle**: Brush strokes snapshot only touched 32×32 tiles (`aim_doc_undo_begin_lazy_region`), interpolate fast mouse moves with C1 quadratic Bézier midpoints (`stroke_smooth_to`), draw the brush cursor via 8-way symmetric 16-segment hardware lines (also avoiding Amiberry-Lite's AArch64 JIT negative-index wraparound bug), and provide a persistent `Live Drag Preview` toggle (`Engine -> Toggle Live Drag Preview` + checkbox in all filter/Levels/Curves dialogs).
