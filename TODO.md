# AIM — Amiga Image Manipulator To-Do List

## Milestone 1 — Core Foundation (Completed)
- [x] Multi-layer 32-bit RGBA compositing engine (up to 64 layers, dirty-rect tracking)
- [x] 12 Photoshop blend modes with full Porter-Duff alpha compositing
- [x] Dual math backend: pure 68020 integer/fixed-point + runtime-detected 68881/68882/040/060 FPU (`AimMathOps`)
- [x] Core paint & edit tools: Soft/Hard Brush, Eraser, Flood Fill, Eyedropper, Marquee, Move, Line, Rect
- [x] Filters & adjustments: Gaussian Blur, Sharpen, Edge Detect, Emboss, Brightness/Contrast, HSL, Levels, Grayscale, Invert
- [x] Region-based Undo/Redo stack
- [x] Portable file I/O: `.AIM` layered project, 32-bit TGA, 24-bit BMP, PPM, Amiga 24-bit IFF-ILBM, and `datatypes.library` import
- [x] AmigaOS 3 Intuition + GadTools + CyberGraphX floating studio UI
- [x] Linux SDL2 interactive preview & automated Int/FPU parity test suite
- [x] Containerized `m68k-amigaos-gcc` build + `objdump` FPU opcode isolation & `vamos` 68020/68040 verification

---

## Milestone 2 — Photoshop-Class Layer & Selection Features (Completed)
- [x] **Layer Masks**: Per-layer 8-bit alpha mask (paint on mask, toggle/apply/invert mask, save in `.AIM` v2)
- [x] **Layer Rename & Lock**: Editable layer name string gadget and Alpha-Lock / Lock-Pixels toggle in Layers panel
- [x] **Non-Rectangular Selections**: Elliptical marquee, Freehand Lasso, and Magic Wand (contiguous color selection) backed by an 8-bit selection mask (with feathering & invert selection)
- [x] **Clipboard & Transform**: Cut / Copy / Copy Merged / Paste as New Layer; Flip H/V, Rotate 90°/180°, Free Rotate (bilinear, FPU-accelerated) & Canvas/Image Resize
- [x] **Undo History Improvements**: Record layer structural operations (Add, Delete, Reorder, Merge, Move offset, Rename, Masks, Transforms) in addition to pixel edits

## Milestone 3 — Painting, Drawing & Typography (Completed)
- [x] **Gradient Tool**: Linear & radial gradients (FG->BG and FG->Transparent) with FPU-accelerated smooth interpolation & optional 4x4 Bayer dithering
- [x] **Clone Stamp & Smudge Tools**: Alt-click source sampling for retouching and soft smudge blending
- [x] **Text Tool**: Render Amiga bitmap/outline fonts (`diskfont.library` on AmigaOS + scalable anti-aliased fallback) onto editable raster layers with anti-aliasing
- [x] **Live Tool Previews**: Rubber-band preview while dragging Line, Rect, Ellipse, and Gradient; live brush size circle cursor & clone crosshair on canvas

## Milestone 4 — Interactive AmigaOS 3 UI & Polish (Completed)
- [x] **Custom Dropdown Menu Control**: Custom Intuition/CyberGraphX popup dropdown gadget (replacing `CYCLE_KIND` for Blend Modes, Gradient types, and Gradient color modes)
- [x] **Icon-Based Tool Palette**: 4x4 custom RTG pixel-art icon buttons (with active/pressed 3D bevel states and live hover tooltip strip) replacing plain text buttons for tool selection
- [x] **Context-Sensitive Tool Options Panel**: Dynamic per-tool modal settings area that adapts automatically to the active tool (Brush/Eraser/Clone/Smudge: Size/Hardness/Opacity/Strength; Gradient: Linear/Radial/Reflected/Diamond + FG->BG/FG->Alpha/Reverse/Dither; Fill/Wand: Tolerance & Sample Merged; Shapes: Fill/Stroke & Border Width; Text: Text/Font/Size)
- [x] **Custom Color Wheel Gadget**: 24-bit RTG HSV color wheel with interactive hue/saturation crosshair and Value/Brightness bar rendered via CyberGraphX `WritePixelArray`, plus FG/BG swatches & 8 customizable user swatches
- [x] **Interactive Filter Requesters**: Dedicated GadTools modal dialogs with live sliders and real-time canvas preview for Gaussian Blur, Brightness/Contrast, Hue/Saturation/Lightness, and Levels (with live 256-bin luminance histogram!)
- [x] **Canvas Scrollbars & Panning**: Window-border Intuition prop gadgets for smooth panning on large canvases + Spacebar-drag pan + mousewheel zoom (`NewMouse` `0x7A`/`0x7B`)
- [x] **Visual Layer Thumbnails**: Mini 28x20 RTG `WritePixelArray` thumbnails + clickable visibility badge in a custom visual layer list
- [x] **Workbench Integration**: Proper Workbench `WBStartup` ToolType handling (`SCREEN`, `NOFPU`, `FPU`) and `workbench.library` AppWindow drag-and-drop file loading
- [x] **New Document Dialog**: Custom width, height, and background (White / Transparent / Black) requester
- [x] **Window Layout Persistence**: Save/restore floating window positions, math mode, and custom swatches to `ENVARC:AIM.prefs`

## Milestone 5 — 68k & FPU Performance Optimization (Completed)
- [x] **68020/040/060 Profiling & Benchmarking**: Added `timer.device` `UNIT_ECLOCK` (`ReadEClock()`) micro-benchmarks in `AIM_Test` and an in-app `Engine -> Run INT vs FPU Bench...` dialog comparing 68020 Integer vs Hardware FPU across blend modes, Gaussian blur, HSL, Twirl, and Bicubic resampling
- [x] **68k Hot Loops**: Optimized 32-bit longword inner loops for unmasked `Normal` (op=255), `Multiply`, `Screen`, and checkerboard compositing with opaque fast-copy and transparent skip paths
- [x] **Direct VRAM / `LockBitMapTagList` Fast Path**: Added toggleable CyberGraphX `LockBitMapTags` direct VRAM blitter (`Engine -> Toggle Direct VRAM Blit`) with `LockLayerRom` single-ClipRect safety check supporting `RGBA32`, `ARGB32`, `BGRA32`, `RGB24`, `BGR24`, `RGB16`, and `RGB16PC` (with automatic `WritePixelArray` fallback)
- [x] **FPU-Accelerated Advanced Filters**: Implemented Motion Blur, Radial Blur (Spin & Zoom), Unsharp Mask, Twirl distortion, Wave ripple, and Catmull-Rom Bicubic resampling across both 68881/68882/040/060 FPU and pure 68020 Integer backends
- [x] **Memory Management for Classic Amigas**: Implemented lossless PackBits-style RLE compression for pixel-region, mask-region, and full structural Undo/Redo snapshots with live Undo RAM reporting in `Engine -> CPU / FPU / RAM Info...`

## Milestone 6 — File Formats, Compatibility & Packaging (Completed)
- [x] **`.AIM` Format v3**: PackBits RLE layer & mask compression (shrinks `img/aimLogo.aim` from 328 KB to 39.5 KB losslessly!) with full v1/v2 backward compatibility
- [x] **PNG & JPEG Support**: Native zero-dependency pure-integer PNG load/save (32-bit RGBA + Sub filter + DEFLATE; 1/2/4/8/16-bit + Adam7 + `PLTE`/`tRNS` decode) and Baseline JPEG load/save, plus hardened V43+ Amiga DataTypes fallback
- [x] **IFF-ILBM Enhanced**: ByteRun1 compression on 24-bit save + classic Amiga 1..8-bit Indexed Palette (`CMAP`, EHB `CAMG`, stencil & transparent color masking) import
- [x] **Real Hardware & Emulator Testing**: Verified live on AmigaOS 3 RTG Workbench (Picasso96/UAEGFX) plus automated `vamos` 68020 (no-FPU) and 68040 (hardware FPU) self-tests & stack/FPU opcode audits
- [x] **Release Packaging**: Built Aminet-ready `dist/AIM.lha` + `dist/AIM.readme` (`AIM`, GlowIcon+Planar `AIM.info` generated from `img/aimLogo.tga`, `AIM_Test`, `AIM.guide`, `AIM.readme`, and `Samples/`)

---

## Milestone 7 — "GIMP-ify" (Completed)
- [x] **Color to Alpha** (`Filter -> Color & Tone -> Color to Alpha...`):
  - Exact GIMP-style inverse alpha-blending solver (removes a target color while preserving smooth anti-aliased edges and semi-transparency)
  - Dark Studio live-preview dialog with target color swatch (`FG` / `White` / `Black`), **Transparency Threshold**, and **Opacity Threshold** sliders
  - Respects active selection mask and full Undo/Redo
- [x] **Crop Tool & Layer Cropping**:
  - Dedicated interactive **Crop Tool** in the 4x5 RTG tool palette with live rubber-band drag, rule-of-thirds guides, corner handles, and live `W x H` readout (`Return` / Crop button to commit, `ESC` to cancel)
  - Modal Tool Options toggle between **Canvas Crop** and **Layer Only** crop, plus **Delete Cropped** toggle
  - Menu actions: `Transform -> Crop Canvas to Sel`, `Layer -> Crop Layer to Image`, and `Layer -> Crop Layer to Sel` (all backed by full structural Undo/Redo)
- [x] **Polygon Selection Tool**:
  - Dedicated **Polygon Sel** tool in the 4x5 RTG tool palette with custom pixel-art icon
  - Click-to-place vertices with live rubber-band edge preview, `Backspace` to pop last vertex, click-start / double-click / `Return` / `Close` button to rasterize into the 8-bit selection mask, `ESC` / `Clear` to cancel
  - Works seamlessly with Feather, Invert, Copy/Cut, and Crop to Selection
- [x] **More Filters & Generators** (all with Dark Studio live-preview dialogs & Undo, organized into 4 clean Filter submenus):
  - **Add Noise** (`Filter -> Render & Style -> Add Noise...`): RGB Color & Monochrome modes, Uniform / Gaussian distribution, and Strength slider
  - **Lens Flare** (`Filter -> Render & Style -> Lens Flare...`): Adjustable X/Y center, Flare Radius, Normal/Bright intensity, 6-point starburst + rainbow halo + secondary bokeh ghosts
  - **Drop Shadow** (`Filter -> Render & Style -> Drop Shadow...`): Offset X/Y, Blur Radius, Opacity, Black/FG color, with **New Layer** toggle to insert shadow beneath the active layer
  - **Bevel & Chamfer** (`Filter -> Render & Style -> Bevel & Chamfer...`): Alpha-driven Chamfer 3-4 heightmap bevel with Width, Depth, Light Angle (0-360°), and Inner / Outer / Emboss styles
  - **More Distort Filters** (`Filter -> Distort`): **Pinch / Spherize**, **Concentric Ripple**, **Shear**, and **Pixelate / Mosaic** — FPU-accelerated with 68020 integer parity

---

## Nice to Haves (Completed)
- [x] **Pressure / Tablet Support**: Native AmigaOS 3.0+ Intuition `ExtIntuiMessage` / `TabletData` (`WA_TabletMessages`, `TABLETA_Pressure`) pressure sensitivity modulating brush size & opacity, with live `Engine -> Toggle Tablet Pressure`
- [x] **Preview text brush on canvas**: True-color anti-aliased live Text cursor preview rendered with the selected font, size, color, and live string directly at the mouse cursor (artifact-free patch restore)
- [x] **ARexx Port**: Classic AmigaOS `rexxsyslib.library` scripting port (`AIM.1`) supporting `NEW`, `OPEN`, `IMPORT`, `SAVE`, `EXPORT` (including `HAM8`/`HAM6`/`EHB`), `RESIZE`, `CROP`, `FLIP`, `ROTATE`, `BLUR`, `SHARPEN`, `GRAYSCALE`, `INVERT`, `NOISE`, `PIXELATE`, `COLORTOALPHA`, `FLATTEN`, `GETINFO`, and `QUIT`
- [x] **Custom Brush Presets & Shapes**: 6 procedural tips (`Round`, `Calligraphy`, `Square`, `Chalk`, `Star`, `Splatter`) + loadable grayscale bitmap & Photoshop `.abr` (v1/v2) brush tips with live **Scatter** and **Angle Jitter** sliders
- [x] **Multi-Document MDI Support**: Up to 8 simultaneous open canvas windows (`Project -> New Window (MDI)`, `Open in New Win...`, `Close Document`) with per-window zoom/pan/scrollbars and drag-and-drop layer transfer (via Move tool drop or `Layer -> Send Layer to Next Doc`)
- [x] **HAM6/HAM8/EHB Export**: Pure-integer median-cut quantizer + Floyd-Steinberg dithering + ByteRun1 planar `FORM ILBM` exporters for AGA **HAM8**, OCS/ECS **HAM6**, and **EHB** (64 colors), plus native HAM6/HAM8/EHB re-import!
