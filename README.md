# AIM — Amiga Image Manipulator v2.1.0

A Photoshop-class multi-layer 32-bit RGBA image editor built natively for **AmigaOS 3.0+ with RTG graphics** (`cybergraphics.library` V41+, compatible with both CyberGraphX and Picasso96) and **optional Motorola 68881/68882/68040/68060 math co-processor (FPU) acceleration**.

> **Performance Note:** Although AIM runs on any 68020+ RTG Amiga, full 32-bit RGBA multi-layer compositing and live-preview filters are CPU- and memory-bandwidth-intensive. AIM is intended for **accelerated Amigas** (fast 68060, PiStorm/Emu68, Vampire) or **emulated Amigas** (WinUAE, FS-UAE, Amiberry).

## Highlights

- **Zero-Dependency Studio MDI Workspace & Custom Themes**: Pure Intuition + GadTools + CyberGraphX multi-document workspace (up to 8 open canvas windows with drag-and-drop layer transfer) — 4×6 themed RTG tool icons, context-sensitive tool options, single-key tool shortcuts (`V`/`M`/`L`/`W`/`C`/`B`/`E`/`G`/`I`/`S`/`T`/`P`/`J`/`H`/`O`/`U`), toggleable Rulers & draggable Snap Guides, 400%+ Pixel Grid, live canvas Status Bar (`X`/`Y` + sampled RGBA/Hex swatch), Zoom Fit (`Amiga+0`), bird's-eye **Navigator** minimap, **Visual Undo History** multi-step jump panel, 24-bit HSV Color Wheel + swatches, runtime **UI Themes** (**Dark Studio**, **Classic Workbench 3.x**, **Midnight Teal**), Intuition `TabletData` stylus pressure, Workbench ToolTypes, `AppWindow` drag-and-drop, and `ENVARC:AIM.prefs` persistence.
- **Multi-Layer 32-Bit RGBA Engine, Groups, Clipping & Adjustment Layers**:
  - Up to 64 layers per document with 12 Photoshop blend modes, per-layer 8-bit alpha masks, collapsible **Layer Groups** (pass-through & isolated blending), **Clipping Masks**, drag-and-drop layer reordering, and live **Non-Destructive Adjustment Layers** (Brightness/Contrast, HSL, Levels, Invert).
  - **32×32 L1 Micro-Tile Compositor & Native RTG Blitter**: Split-stack composite cache (including Layer Groups, Clipping Masks, and Adjustment Layers), per-layer 32×32 sparse occupancy skip, 2 KB L1 scratch bands, screen-native RTG pixel packing (13 CGX/P96 formats) + hardware `ClipBlit` panning, viewport-clipped lazy compositing, true 2×2 half-res proxy (≤ 50% zoom), `IDCMP_MOUSEMOVE` coalescing, lazy 32×32 tile-backed brush undo, C1 quadratic Bézier brush curve smoothing, deferred idle thumbnails, native `WA_BusyPointer` wait indicators, persistent **Live Drag Preview** toggle, and RLE-compressed Undo/Redo with configurable Fast RAM budget and optional `T:` disk swap.
- **23 Tools, Extended Brush Engine, Selections & Symmetry**:
  - Move, Marquee, Ellipse Sel, Lasso, Polygon Sel, Magic Wand (`Shift`/`Alt`/`Shift+Alt` Add/Subtract/Intersect + Grow/Shrink/Border/Smooth/From Layer Alpha + animated marching ants + `Q` Quick Mask mode), Crop, Bezier Pen/Paths, Brush (6 built-in tips + multi-tip `.abr` v1/v2 picker, live tip preview, Brush Dynamics, true 0% soft airbrush falloff), Eraser, Flood Fill, Gradient (Linear/Radial/Reflected/Diamond + Multi-Stop Gradient Editor & 6 presets), Eyedropper, Clone Stamp, Healing Brush, Smudge, Dodge, Burn, Sponge, Line, Rect, Ellipse, and **Editable Text Layers** (`diskfont.library` + ASL Font Selector) + **Symmetry Painting** (Horiz/Vert/Quad/Radial 6/8).
- **Interactive Transforms, Movable-Pivot Filters & Generators**:
  - **Free Transform / 4-Corner Perspective Warp** (`Amiga+T`), arbitrary layer rotation/scaling, bilinear/bicubic image resizing, and interactive on-canvas clickable **Filter Pivot** (`+Reset Pvt`) across all center-based filters.
  - Live-preview filters (with 2×/3× draft preview on large canvases): Gaussian/Lens Bokeh/Selective Gaussian/Median Denoise/Motion/Radial Blur, Brightness/Contrast, HSL, 3-pointer Levels + Histogram, monotone cubic **Curves** (`RGB`/`R`/`G`/`B`/`A`), Color Balance, Channel Mixer (+Monochrome B&W), Gradient Map, Threshold, Posterize, Auto Levels/Contrast/White Balance, Color to Alpha, Sharpen, Unsharp Mask, Twirl, Wave, Pinch/Spherize, Concentric Ripple, Shear, Chromatic Aberration, Seamless Tile Offset, Pixelate, Vignette, Halftone/Bayer Dither, Oil Paint (Kuwahara), Clouds/Plasma/Marble, Add Noise, Lens Flare, Drop Shadow, Bevel & Chamfer, Edge Detect, Emboss, Grayscale, Invert.
- **Native File Formats, Export Options, Palette Editor & AmigaOS Integration**:
  - Unified interactive **Export Options Dialog** for **JPEG** (Quality, 4:4:4/4:2:0, Grayscale, alpha matte), **PNG** (Fast/Balanced/Best, RGBA32/RGB24/Grayscale/Indexed PNG8+tRNS, 5 row filters), **TIFF** (Uncompressed/PackBits/Deflate, RGB/RGBA, MM/II), **GIF89a** (2..256 colors, transparency, 4-pass interlacing, 4 dithers), and **Indexed 2..256-color IFF-ILBM** with a 16×16 RTG **Indexed Palette Editor** (lockable colors & Bayer/Floyd-Steinberg/Atkinson dithering).
  - Native **`.AIM` v5**, **Multi-Layer Adobe `.PSD`** (import & export, >64 layers & group visibility), **IFF-ILBM** (24-bit, AGA HAM8, OCS/ECS HAM6, EHB 64-color, 1..8-bit Indexed), **TGA**, **BMP**, **PPM**, plus AmigaOS `datatypes.library` fallback.
  - AmigaOS `clipboard.device` IFF-ILBM Copy/Paste (`iffparse.library`), Unsaved-Changes protection + `Open Recent`, dedicated **ARexx** menu + public `AIM.1` port + bundled `.rexx` scripts, and `locale.library` (`AIM.catalog` + `docs/AIM.cd`).
- **Runtime FPU Detection, Zero-Trap `-m68020-60` & Expanded 68020 ASM**:
  - Single `-m68020-60` binary runs safely on stock no-FPU Amigas *and* automatically accelerates on FPU-equipped machines (`68881`/`68882`/`68040`/`68060`) with **0 FPU leaks**, **0 68040/060 FPSP traps**, and **0 68060 64-bit ISP traps** (verified automatically via `objdump`), hand-tuned 68020 ASM hot loops (`aim_math_m68k.S`), symmetric pure-32-bit true Gaussian blur, and built-in `timer.device` `UNIT_ECLOCK` benchmarking.

## Building, Testing & Packaging

```bash
# 1. Run native Linux unit + Integer-vs-FPU parity + format roundtrip tests (21 suites)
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
