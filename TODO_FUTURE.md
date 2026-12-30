# AIM — Feature Roadmap (Completed in v2.0.0)

Everything from Milestones 1–7 and the original Nice-to-Haves shipped in **AIM v1.1.0** (see [TODO.md](TODO.md)), Modules 1–4 shipped in **AIM v1.5.0**, and Modules 5–7 are now shipped in **AIM v2.0.0**.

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
