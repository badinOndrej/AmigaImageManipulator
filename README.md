# AIM — Amiga Image Manipulator v1.1.0

A Photoshop-style multi-layer 32-bit RGBA image editor built natively for **AmigaOS 3.0+ with RTG graphics** (`cybergraphics.library` V41+, compatible with both CyberGraphX and Picasso96) and **optional Motorola 68881/68882/68040/68060 math co-processor (FPU) acceleration**.

> **Performance Note:** Although AIM runs on any 68020+ RTG Amiga, full 32-bit RGBA multi-layer compositing and live-preview filters are CPU- and memory-bandwidth-intensive. AIM is intended for **accelerated Amigas** (fast 68060, PiStorm/Emu68, Vampire) or **emulated Amigas** (WinUAE, FS-UAE, Amiberry).

## Highlights

- **Unified Dark Studio MDI UI with Zero External GUI Dependencies**: Pure Intuition + GadTools + CyberGraphX multi-document workspace (up to 8 open canvas windows with drag-and-drop layer transfer) — 4×5 RTG pixel-art tool icons, context-sensitive dark tool options, live true-color Text cursor preview, 24-bit HSV Color Wheel + B/W reset + swatches, resizable/scrollable Layers panel, ASL File & Font requesters, Spacebar panning, mouse-wheel zoom, Intuition `TabletData` stylus pressure, ARexx port (`AIM.1`), Workbench ToolTypes, `AppWindow` drag-and-drop, and `ENVARC:AIM.prefs` persistence.
- **Custom Brush Presets & Shapes**: Built-in `Round`, `Calligraphy`, `Square`, `Chalk`, `Star`, and `Splatter` tips plus loadable grayscale bitmap & Photoshop `.abr` (v1/v2) brush tips with live **Scatter** and **Angle Jitter**.
- **Multi-Layer 32-Bit RGBA Compositing & Masking**:
  - Up to 64 layers per document with independent opacity, visibility, position offset, rename, Lock/Alpha-Lock, and per-layer 8-bit alpha masks (paint on mask, invert, apply, toggle).
  - 12 Photoshop blend modes: **Normal, Multiply, Screen, Overlay, Darken, Lighten, Add, Subtract, Difference, Soft Light, Hard Light, Color Dodge** with full Porter-Duff alpha compositing.
  - RLE-compressed pixel, mask, and structural Undo/Redo history tuned for classic Amiga Fast RAM.
- **18 Tools & Interactive Live-Preview Filters**:
  - Tools: Soft/Hard Brush, Eraser, Flood Fill, Eyedropper, Marquee, Elliptical Selection, Lasso, Polygon Selection, Magic Wand (+Invert/Feather), Move, Line, Rect, Ellipse, Gradient (Linear/Radial/Reflected/Diamond + 4×4 Bayer dither), Clone Stamp, Smudge, anti-aliased Text (`diskfont.library` + ASL Font Selector), and interactive Crop (Canvas & Layer crop).
  - Interactive Dark Studio filter dialogs: Gaussian/Motion/Radial Blur, Brightness/Contrast, Hue/Saturation/Lightness, Photoshop-style 3-pointer Levels + 256-bin Histogram, GIMP-style Color to Alpha, Sharpen, Unsharp Mask, Twirl, Wave, Pinch/Spherize, Concentric Ripple, Shear, Pixelate/Mosaic, Add Noise, Lens Flare, Drop Shadow (in-place or new layer below), Bevel & Chamfer (Inner/Outer/Emboss), plus instant Edge Detect, Emboss, Grayscale, Invert, and full Flip/Rotate/Scale/Resize/Crop transforms.
- **Runtime FPU Detection & Dual Math Engine**:
  - Single `68020+` binary runs safely on stock no-FPU Amigas *and* automatically accelerates on FPU-equipped machines (`68881`/`68882`/`68040`/`68060`).
  - Only `src/core/aim_math_fpu.c` compiles with `-m68020 -m68881` (zero FPSP transcendental traps); all other files compile with `-m68020 -msoft-float`.
  - Built-in `timer.device` `UNIT_ECLOCK` INT-vs-FPU benchmark in both `AIM` and `AIM_Test`.
- **Native Zero-Dependency File Formats**:
  - **`.AIM` v3** (RLE-compressed multi-layer project, backward-compatible with v1/v2), **32-bit PNG** (native load & save), **Baseline JPEG** (native load & save), **IFF-ILBM** (24-bit ByteRun1 save + 24-bit and 1..8-bit Indexed `CMAP`/EHB import), **32-bit TGA**, **24-bit BMP**, **PPM**, plus safe AmigaOS `datatypes.library` fallback.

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
