# AIM — Amiga Image Manipulator v2.2.0

A Photoshop-class multi-layer 32-bit RGBA image editor built natively for **AmigaOS 3.0+ with RTG graphics** (`cybergraphics.library` V41+, compatible with both CyberGraphX and Picasso96) and **optional Motorola 68881/68882/68040/68060 math co-processor (FPU) acceleration**.

> **Performance Note:** Although AIM runs on any 68020+ RTG Amiga, full 32-bit RGBA multi-layer compositing and live-preview filters are CPU- and memory-bandwidth-intensive. AIM is intended for **accelerated Amigas** (fast 68060, PiStorm/Emu68, Vampire) or **emulated Amigas** (WinUAE, FS-UAE, Amiberry).

## Highlights

- **Zero-Dependency Studio MDI Workspace & Custom Themes**: Pure Intuition + GadTools + CyberGraphX multi-document workspace (up to 8 open canvas windows with `Window -> Tile` Grid/Horiz/Vert, `Cascade`, `F6`/`Shift+F6` cycling, live Document Switcher, and drag-and-drop layer transfer) — compact 5×5 themed RTG tool icons, context-sensitive tool options, single-key tool shortcuts (`V`/`M`/`L`/`W`/`C`/`B`/`E`/`G`/`I`/`S`/`T`/`R`/`P`/`J`/`H`/`O`/`U`), toggleable Rulers & draggable Snap Guides, configurable Tile Grid & 400%+ Pixel Grid, live canvas Status Bar (`X`/`Y` + sampled RGBA/Hex swatch), Zoom Fit (`Amiga+0`), bird's-eye **Navigator** minimap, **Visual Undo History** multi-step jump panel, 24-bit HSV Color Wheel + swatches, runtime **UI Themes** (**Dark Studio**, **Classic Workbench 3.x**, **Midnight Teal**), Intuition `TabletData` stylus pressure, Workbench ToolTypes, `AppWindow` drag-and-drop, and `ENVARC:AIM.prefs` persistence.
- **Multi-Layer 32-Bit RGBA Engine, Live Layer Styles, Groups, Clipping & Adjustments**:
  - Up to 64 layers per document with **18 Photoshop blend modes** (including Color Burn, Exclusion, Hue, Saturation, Color, Luminosity), per-layer 8-bit alpha masks, **Non-Destructive Live Layer Styles** (Drop Shadow, Outer Glow, Stroke/Outline), collapsible **Layer Groups**, **Clipping Masks**, drag-and-drop layer reordering, and live **Non-Destructive Adjustment Layers** (Brightness/Contrast, HSL, Levels, Invert).
  - **32×32 L1 Micro-Tile Compositor & Native RTG Blitter**: Split-stack composite cache (including Layer Groups, Clipping Masks, and Adjustment Layers), per-layer 32×32 sparse occupancy skip, 2 KB L1 scratch bands, screen-native RTG pixel packing (13 CGX/P96 formats) + hardware `ClipBlit` panning, viewport-clipped lazy compositing, true 2×2 half-res proxy (≤ 50% zoom), `IDCMP_MOUSEMOVE` coalescing, lazy 32×32 tile-backed brush undo, C1 quadratic Bézier brush curve smoothing, deferred idle thumbnails, native `WA_BusyPointer` wait indicators, persistent **Live Drag Preview** toggle, and RLE-compressed Undo/Redo with configurable Fast RAM budget and optional `T:` disk swap.
- **24 Tools, Extended Typography, Pixel Art/Animation & Selections**:
  - Move, Marquee, Ellipse Sel, Lasso, Polygon Sel, Magic Wand (`Shift`/`Alt`/`Shift+Alt` Add/Subtract/Intersect + Grow/Shrink/Border/Smooth/From Layer Alpha + `Edit -> Stroke Selection` + animated marching ants + `Q` Quick Mask mode), Crop, Bezier Pen/Paths, Brush (6 built-in tips + multi-tip `.abr` v1/v2 picker, live tip preview, Brush Dynamics, **Pixel-Perfect** 1px mode, **Bayer 4×4 Pattern Dither** brush, true 0% soft airbrush falloff), Eraser, Flood Fill, Gradient (Linear/Radial/Reflected/Diamond + Multi-Stop Gradient Editor & 6 presets), Eyedropper, Clone Stamp, Healing Brush, Smudge, Dodge, Burn, Sponge, Line, Rect, Ellipse, **Measure / Ruler** (`R`), and **Resizable Multi-Line Text Boxes** (`diskfont.library` + ASL Font Selector, 8-handle live reflow, direct on-canvas caret typing, Multi-Line Editor dialog, Left/Center/Right/Justify, Leading & Tracking, synthetic Bold, smooth anti-aliased Italic, Underline, and hollow Outline) + **Symmetry Painting** (Horiz/Vert/Quad/Radial 6/8).
  - **Retro Amiga & Animation Tools**: Sprite Sheet Import & Export, **Flipbook Animation Preview** with Onion Skinning, Animated **GIF89a** & Amiga **IFF-ANIM5** export, and **Live Soft-Proofing** (`AGA 256c`, `OCS 32c`, `HAM8`, `HAM6`, `EHB`).
- **Interactive Transforms, Movable-Pivot Filters & Generators**:
  - **Free Transform / 4-Corner Perspective Warp** (`Amiga+T`), anchor-grid **Canvas Size**, **Trim Transparent Borders**, arbitrary layer rotation/scaling, bilinear/bicubic image resizing, and interactive on-canvas clickable **Filter Pivot** (`+Reset Pvt`) across all center-based filters.
  - Live-preview filters (with 2×/3× draft preview on large canvases): Gaussian/Lens Bokeh/Selective Gaussian/Median Denoise/Motion/Radial Blur, Brightness/Contrast, HSL, 3-pointer Levels + Histogram, monotone cubic **Curves** (`RGB`/`R`/`G`/`B`/`A`), Color Balance, Channel Mixer (+Monochrome B&W), Gradient Map, Threshold, Posterize, Auto Levels/Contrast/White Balance, Color to Alpha, Sharpen, Unsharp Mask, Twirl, Wave, Pinch/Spherize, Concentric Ripple, Shear, Chromatic Aberration, Seamless Tile Offset, Pixelate, Vignette, Halftone/Bayer Dither, Oil Paint (Kuwahara), Clouds/Plasma/Marble, Add Noise, Lens Flare, Drop Shadow, Bevel & Chamfer, Edge Detect, Emboss, Grayscale, Invert.
- **Native File Formats, Amiga Icons, ARexx Macro Recorder & Batch Processor**:
  - Unified interactive **Export Options Dialog** for **JPEG**, **PNG**, **TIFF**, **GIF89a**, and **Indexed 2..256-color IFF-ILBM** with a 16×16 RTG **Indexed Palette Editor**, plus **Amiga Workbench Icon (`.info`)** load/save (**OS 3.5+ GlowIcons**, **NewIcons**, **Classic OS3 4c**, **MagicWB 8c**) directly as Normal/Selected layers.
  - Native **`.AIM` v6**, **Multi-Layer Adobe `.PSD`** (import & export, >64 layers & group visibility), **IFF-ILBM** (24-bit, AGA HAM8, OCS/ECS HAM6, EHB 64-color, 1..8-bit Indexed), **IFF-ANIM5**, **TGA**, **BMP**, **PPM**, plus AmigaOS `datatypes.library` fallback.
  - **90+ ARexx Automation Commands** (`AIM.1` port, `BATCH ON/OFF/FLUSH`, procedural drawing, filters/layers/exports), live **ARexx Macro Recorder**, interactive **Folder Batch Processor**, AmigaOS `clipboard.device` IFF-ILBM Copy/Paste (`iffparse.library`), Unsaved-Changes protection + `Open Recent`, and `locale.library` (`AIM.catalog` + `docs/AIM.cd`).
- **Runtime FPU Detection, Zero-Trap `-m68020-60` & Expanded 68020 ASM**:
  - Single `-m68020-60` binary runs safely on stock no-FPU Amigas *and* automatically accelerates on FPU-equipped machines (`68881`/`68882`/`68040`/`68060`) with **0 FPU leaks**, **0 68040/060 FPSP traps**, and **0 68060 64-bit ISP traps** (verified automatically via `objdump`), hand-tuned 68020 ASM hot loops (`aim_math_m68k.S`), symmetric pure-32-bit true Gaussian blur, and built-in `timer.device` `UNIT_ECLOCK` benchmarking.

## Building, Testing & Packaging

```bash
# 1. Run native Linux unit + Integer-vs-FPU parity + format roundtrip tests (28 suites)
make test

# 2. Build and launch the interactive Linux SDL2 preview
make run-linux

# 3. Cross-compile AmigaOS 3 m68k executable (build/amiga/AIM) using Podman
make amiga

# 4. Verify FPU opcode isolation and run AIM_Test under vamos (68020 & 68040)
make test-amiga

# 5. Build the Aminet-ready .lha release archive (dist/AIM.lha + dist/AIM.readme)
make package
```

## AmigaOS 3 CLI & Workbench ToolTypes

```
AIM [filename] [SCREEN] [NOFPU | FPU] [NOTABLET] [NOAREXX] [DEBUG]
```
- `SCREEN` — Open a dedicated 24-bit CyberGraphX RTG public screen instead of reusing an RTG Workbench screen.
- `NOFPU` — Force the 68020 integer/fixed-point backend even if an FPU is present.
- `FPU` — Request hardware FPU backend (falls back safely to integer if no FPU exists).
- `NOTABLET` — Disable Intuition `WA_TabletMessages` stylus pressure reporting.
- `NOAREXX` — Disable the public `AIM.1` ARexx port.

## License

MIT License — see [LICENSE](LICENSE) for full software terms and sample image attributions.
