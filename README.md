# AIM — Amiga Image Manipulator v1.5.0

A Photoshop-style multi-layer 32-bit RGBA image editor built natively for **AmigaOS 3.0+ with RTG graphics** (`cybergraphics.library` V41+, compatible with both CyberGraphX and Picasso96) and **optional Motorola 68881/68882/68040/68060 math co-processor (FPU) acceleration**.

> **Performance Note:** Although AIM runs on any 68020+ RTG Amiga, full 32-bit RGBA multi-layer compositing and live-preview filters are CPU- and memory-bandwidth-intensive. AIM is intended for **accelerated Amigas** (fast 68060, PiStorm/Emu68, Vampire) or **emulated Amigas** (WinUAE, FS-UAE, Amiberry).

## Highlights

- **Unified Dark Studio MDI UI with Zero External GUI Dependencies**: Pure Intuition + GadTools + CyberGraphX multi-document workspace (up to 8 open canvas windows with drag-and-drop layer transfer) — 4×6 RTG pixel-art tool icons, context-sensitive dark tool options, live true-color Text cursor preview, 24-bit HSV Color Wheel + B/W reset + swatches, resizable/scrollable Layers panel with drag-and-drop reordering, ASL File & Font requesters, Spacebar panning, mouse-wheel zoom, Intuition `TabletData` stylus pressure, ARexx port (`AIM.1`), Workbench ToolTypes, `AppWindow` drag-and-drop, and `ENVARC:AIM.prefs` persistence.
- **Extended Brush Engine & Multi-Stop Gradients**: Built-in `Round`, `Calligraphy`, `Square`, `Chalk`, `Star`, and `Splatter` tips plus multi-tip Photoshop `.abr` (v1/v2) picker & bitmap tips, live tip thumbnail, Brush Dynamics (`Spacing`, `Rotation`, `Scatter`, `Angle/Size/Opacity Jitter`), true soft 0% airbrush falloff, and a Multi-Stop Gradient Editor with 6 built-in presets.
- **Multi-Layer 32-Bit RGBA Compositing, Groups, Clipping & Adjustment Layers**:
  - Up to 64 layers per document with 12 Photoshop blend modes, per-layer 8-bit alpha masks, collapsible **Layer Groups** (pass-through & isolated blending), **Clipping Masks**, and live **Non-Destructive Adjustment Layers** (Brightness/Contrast, HSL, Levels, Invert).
  - Split-stack composite cache + 64×64 tile dirty compositor + 68020 ASM hot loops + RLE-compressed Undo/Redo with configurable Fast RAM budget and optional `T:` disk swap.
- **23 Tools, Selections & Interactive Live-Preview Filters**:
  - Tools: Move, Marquee, Ellipse Sel, Lasso, Polygon Sel, Magic Wand (`Shift`/`Alt`/`Shift+Alt` Add/Subtract/Intersect + Grow/Shrink/Border/Smooth/From Layer Alpha + animated marching ants + `Q` Quick Mask mode), Crop, Bezier Pen/Paths, Brush, Eraser, Flood Fill, Gradient, Eyedropper, Clone Stamp, Healing Brush, Smudge, Dodge, Burn, Sponge, Line, Rect, Ellipse, and Editable Text Layers (`diskfont.library` + ASL Font Selector) + Symmetry Painting (Horiz/Vert/Quad/Radial 6/8).
  - Interactive Dark Studio filter dialogs (with 2×/3× draft live preview on large canvases): Gaussian/Motion/Radial Blur, Brightness/Contrast, HSL, 3-pointer Levels + Histogram, monotone cubic **Curves** (`RGB`/`R`/`G`/`B`/`A`), **Color Balance**, **Channel Mixer** (+Monochrome B&W), **Gradient Map**, **Threshold**, **Posterize**, **Auto Levels/Contrast/White Balance**, Color to Alpha, Sharpen, Unsharp Mask, Twirl, Wave, Pinch/Spherize, Concentric Ripple, Shear, Pixelate/Mosaic, Add Noise, Lens Flare, Drop Shadow, Bevel & Chamfer, plus Edge Detect, Emboss, Grayscale, Invert, and full transforms.
- **Runtime FPU Detection & Dual Math Engine**:
  - Single `68020+` binary runs safely on stock no-FPU Amigas *and* automatically accelerates on FPU-equipped machines (`68881`/`68882`/`68040`/`68060`).
  - Only `src/core/aim_math_fpu.c` compiles with `-m68020 -m68881` (zero FPSP transcendental traps); all other files compile with `-m68020 -msoft-float`.
  - Built-in `timer.device` `UNIT_ECLOCK` INT-vs-FPU benchmark in both `AIM` and `AIM_Test`.
- **Native Zero-Dependency File Formats**:
  - **`.AIM` v5** (RLE-compressed multi-layer project with editable text, layer groups, clipping masks & adjustment layers, backward-compatible with v1–v4), **32-bit PNG** (native load & save), **Baseline JPEG** (native load & save), **IFF-ILBM** (24-bit ByteRun1, AGA HAM8, OCS/ECS HAM6, EHB 64-color, and 1..8-bit Indexed `CMAP`), **32-bit TGA**, **24-bit BMP**, **PPM**, plus safe AmigaOS `datatypes.library` fallback.

## Building, Testing & Packaging

```bash
# 1. Run native Linux unit + Integer-vs-FPU parity + format roundtrip tests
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
AIM [filename] [SCREEN] [NOFPU | FPU]
```
- `SCREEN` — Force opening a dedicated 24-bit CyberGraphX RTG public screen instead of reusing an RTG Workbench screen.
- `NOFPU` — Force the 68020 integer/fixed-point backend even if an FPU is present.
- `FPU` — Request hardware FPU backend (falls back safely to integer if no FPU exists).

## License

MIT License — see [LICENSE](LICENSE) for full software terms and sample image attributions.
