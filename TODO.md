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
- [x] **Release Packaging**: Built Aminet-ready `dist/AIM-1.0.0-m68k.lha` (`AIM`, GlowIcon+Planar `AIM.info` generated from `img/aimLogo.tga`, `AIM_Test`, `AIM.guide`, `AIM.readme`, and `Samples/aimLogo.aim`)

---

## Nice to Haves
- [ ] **Pressure / Tablet Support**: Optional Wacom / Amiga `tablet.library` / Intuition `TabletData` pressure sensitivity for brush size & opacity
- [ ] **ARexx Port**: Classic Amiga ARexx scripting interface (`AIM.1`) for batch image processing and automation
- [ ] **Custom Brush Presets & Shapes**: Loadable grayscale brush tips (`.abr`/bitmap brushes) with scatter and angle jitter
- [ ] **Multi-Document MDI Support**: Multiple open canvas windows simultaneously with drag-and-drop layer transfer between documents
- [ ] **HAM6/HAM8/EHB Export**: Classic OCS/ECS/AGA planar export with median-cut quantization and Floyd-Steinberg dithering
