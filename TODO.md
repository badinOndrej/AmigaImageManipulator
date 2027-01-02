# AIM — Roadmap (Post-v2.1.0)

AIM v2.1.0 is live on Aminet! This roadmap tracks the next wave of features and workflow upgrades, starting with comprehensive **ARexx scriptability & procedural drawing**.

---

## 1. Expanded ARexx Scriptability & Batch Drawing Engine (Next Up)
Turn `AIM.1` from a basic 20-command batch helper into a full-featured automation, procedural art, and batch-processing engine.

### 1.1 Shared Core Script Engine & Fast Batch Mode (Completed)
- [x] **Platform-Independent Command Dispatcher (`src/core/aim_script.c`)**: Extract ARexx command parsing & execution into core C99 so every command is shared between AmigaOS `amiga_arexx.c`, automated Linux/Valgrind unit tests, and `vamos` m68k tests.
- [x] **Deferred Redraw (`BATCH ON` / `BATCH OFF` / `BATCH FLUSH`)**: Suppress intermediate canvas compositing, window blits, and thumbnail rebuilds while a script executes hundreds of drawing or filter steps, flushing once cleanly on `BATCH OFF` (with automatic GUI safety recovery on canvas click if a script aborts mid-batch).
- [x] **Rich Query Commands (`OPTIONS RESULTS`)**:
  - `GETVERSION` — returns AIM version string.
  - `GETINFO` — document width, height, layer count, filename (existing).
  - `GETLAYERCOUNT`, `GETACTIVELAYER`, `GETLAYERINFO [idx]` — name, size, offset, opacity, blend mode, visibility, flags.
  - `GETPIXEL x y` — sampled composite `R G B A` (and `GETLAYERPIXEL x y [idx]` for active/indexed layer).
  - `GETSELECTION` — `0` or `1 x y w h`.
  - `GETCOLOR` — current FG & BG `R G B A`, plus `GETBATCH` (`0`/`1`).

### 1.2 Full Filter, Color/Tone & Generator Coverage (Completed)
Expose AIM's full filter and adjustment library to ARexx (all selection-aware and undo-safe):
- [x] **Color & Tone**: `BC <brightness> <contrast>`, `HSL <hue> <sat> <light>`, `LEVELS <in_b> <in_w> <gamma_x100> [out_b out_w]`, `COLORBALANCE <sR sG sB mR mG mB hR hG hB [luma]>`, `AUTOLEVELS`, `AUTOCONTRAST`, `AUTOWB`, `THRESHOLD <0..255>`, `POSTERIZE <2..32>`, `CHANNELMIXER <rR rG rB rC gR gG gB gC bR bG bB bC [mono]>`, `GRADIENTMAP <preset_idx> [REVERSE]`, `COLORTOALPHA <r g b [trans_th opaq_th]>`.
- [x] **Blur & Sharpen**: `BLUR <radius_px>` (existing, add fractional support), `UNSHARPMASK <radius> <amount> [threshold]`, `MOTIONBLUR <dist> <angle>`, `RADIALBLUR <strength> [ZOOM|SPIN] [px py]`, `LENSBLUR <radius> [bloom] [threshold]`, `SELECTIVEBLUR <radius> <threshold>`, `MEDIAN <radius> [threshold]`, `SHARPEN <pct>` (existing).
- [x] **Distort, Stylize & Render**: `TWIRL <deg> [px py]`, `WAVE <amp> <wavelength>`, `PINCH <pct> [px py]`, `RIPPLE <amp> <wavelength> [px py]`, `SHEAR <sx> <sy> [px py]`, `CHROMATIC <strength> [px py]`, `VIGNETTE <strength> [softness] [px py]`, `HALFTONE <cell> <angle> [BW|COLOR|BAYER]`, `TILEOFFSET <ox> <oy> [WRAP|CLEAR]`, `CLOUDS <scale> <octaves> [seed] [CLOUDS|PLASMA|MARBLE]`, `OILPAINT <radius> <levels>`, `LENSFLARE <px> <py> [radius] [intensity]`, `DROPSHADOW <ox> <oy> <blur> <opacity> [r g b] [NEWLAYER|INPLACE]`, `BEVEL <width> <depth> [angle] [style]`, `NOISE <strength> [MONO] [GAUSS]`, `PIXELATE <block>`, `EDGEDETECT`, `EMBOSS`, `GRAYSCALE`, `INVERT`.
- [x] **Transforms**: `PERSPECTIVE <x0 y0 x1 y1 x2 y2 x3 y3>` (4-corner homography warp), `CANVASSIZE <w> <h> [anchor]`.

### 1.3 Scriptable Drawing, Painting & Typography (Completed)
Allow ARexx scripts to draw procedural graphics, charts, badges, watermarks, and pixel art directly onto layers:
- [x] **Drawing State**:
  - `SETFG <r g b [a]>` / `SETBG <r g b [a]>` (also accept `#RRGGBB` / `#RRGGBBAA` hex!).
  - `SETBRUSH <diameter> [hardness] [opacity] [shape] [spacing] [rotation]` (`ROUND|CALLIGRAPHY|SQUARE|CHALK|STAR|SPLATTER`).
  - `LOADBRUSH <path> [abr_index]` — load custom grayscale brush tip or `.abr` tip.
  - `SETFONT <font_name> <size> [LEFT|CENTER|RIGHT]`.
- [x] **Paint & Vector Primitives**:
  - `PLOT <x> <y>` — set single pixel (exact FG color, fast for procedural/fractal scripts).
  - `DAB <x> <y>` / `ERASEDAB <x> <y>` — stamp active brush / eraser dab.
  - `LINE <x0> <y0> <x1> <y1>` / `ERASELINE <x0> <y0> <x1> <y1>` — brush-stroked line segment.
  - `POLYLINE <x0 y0 x1 y1 ...>` / `POLYGON <x0 y0 x1 y1 ...> [FILL|STROKE]` — multi-vertex stroked or filled polygon.
  - `RECT <x> <y> <w> <h> [FILL|OUTLINE [border_px]]`.
  - `ELLIPSE <x> <y> <w> <h> [FILL|OUTLINE [border_px]]`.
  - `FLOODFILL <x> <y> [tolerance]`.
  - `GRADIENT <x0> <y0> <x1> <y1> [LINEAR|RADIAL|REFLECTED|DIAMOND] [FGBG|FGALPHA|PRESET n] [DITHER]`.
  - `TEXT <x> <y> "<string>" [font] [size] [LEFT|CENTER|RIGHT]` — create an editable text layer with current FG color.
  - `FILLLAYER [r g b a]` / `CLEARLAYER` — fill or clear active layer (selection-aware).

### 1.4 Layers, Masks, Selections, Undo & Export Settings (Completed)
- [x] **Layer & Group Control**: `NEWLAYER [name]`, `DUPLICATELAYER`, `DELETELAYER [idx]`, `SELECTLAYER <idx|"name">`, `RENAMELAYER "<name>"`, `SETLAYEROPACITY <0..255>`, `SETLAYERBLEND <NORMAL|MULTIPLY|SCREEN|OVERLAY|DARKEN|LIGHTEN|ADD|SUBTRACT|DIFFERENCE|SOFTLIGHT|HARDLIGHT|COLORDODGE>`, `SETLAYERVISIBLE <0|1>`, `SETLAYERLOCK <0|1>`, `SETALPHALOCK <0|1>`, `REORDERLAYER <from> <to>`, `MERGEDOWN`, `NEWGROUP [name]`, `TOGGLECLIP`, `ADDMASK [WHITE|BLACK]`, `EDITMASK <0|1>`, `APPLYMASK`, `DELETEMASK`.
- [x] **Selection Control**: `SELECTRECT <x y w h> [REPLACE|ADD|SUB|INTERSECT]`, `SELECTELLIPSE <x y w h> [op]`, `SELECTALL`, `SELECTNONE`, `SELECTINVERT`, `SELECTWAND <x y> [tol] [MERGED]`, `SELECTFEATHER <radius>`, `SELECTGROW <px>`, `SELECTSHRINK <px>`, `SELECTBORDER <px>`, `SELECTALPHA [layer_idx]`.
- [x] **History & Document**: `UNDO`, `REDO`, `CLOSE [FORCE]`, `SETEXPORTOPT <key> <value>` (configure JPEG quality/4:2:0/gray/matte, PNG level/mode/PNG8, TIFF compression, GIF/Indexed colors & dither directly from scripts before `EXPORT`).

### 1.5 Dynamic Script Discovery & Showcase Scripts (Completed)
- [x] **Dynamic `ARexx` Menu**: Auto-scan `PROGDIR:Samples` and `PROGDIR:Scripts` for `*.rexx` files (plus `Rescan Scripts`) so user-added scripts appear in the `ARexx` menu without recompiling.
- [x] **New Sample Scripts**:
  - `Samples/ProceduralPoster.rexx` — generates a multi-layer retro Amiga poster from scratch using `NEW`, `BATCH ON`, `CLOUDS`, `GRADIENT`, `ELLIPSE`, `LINE`, `TEXT`, `DROPSHADOW`, `VIGNETTE`, and `BATCH OFF`.
  - `Samples/WatermarkBatch.rexx` — batch-stamps a semi-transparent text watermark + drop shadow across a folder of images and exports configured JPEGs.
- [x] **Full Documentation**: Update `docs/AIM.guide` Node 12 with the complete expanded ARexx command reference and examples.

---

## 2. Macro Recorder & Interactive Batch Processor (Completed)
- [x] **ARexx Macro Recorder (`ARexx -> Record Macro...`)**: Record interactive tool actions, layer operations, filters, and transforms directly to a human-readable `.rexx` script file that can be edited or replayed anytime.
- [x] **Interactive Batch Process Dialog**: Pick input drawer, output drawer, filename pattern, target format/export options, and an `.rexx` macro script with a live progress bar and Cancel button.

---

## 3. Pixel Art, Retro Amiga & Animation Tools (Completed)
- [x] **Sprite Sheet & Tile Grid**: Configurable `W×H` tile grid overlay (`8×8`, `16×16`, `32×32`, `64×64`, custom), Import Sprite Sheet → Layers, and Export Layers → Sprite Sheet.
- [x] **Flipbook Animation Preview & Animated GIF / IFF-ANIM Export**: Preview the layer stack as animation frames (adjustable 1–24 FPS + cyan/orange onion-skinning overlay) and export directly to animated GIF89a or Amiga IFF-ANIM5.
- [x] **Live Indexed / AGA / OCS Soft-Proofing**: Non-destructive viewport preview showing how the 32-bit canvas maps to 256-color AGA, 32-color OCS, HAM8, HAM6, or EHB while painting.
- [x] **Pixel-Perfect & Pattern Dither Brushes**: 1-pixel L-corner removal for crisp pixel art + ordered 4×4 Bayer dither brush mode.

---

## 4. Non-Destructive Layer Styles & Canvas Polish (Completed)
- [x] **Live Layer Effects (`.AIM` v6)**: Non-destructive Drop Shadow, Outer Glow, and Stroke/Outline attached to layers (re-computed automatically when editing text or painting).
- [x] **Additional Blend Modes & Selection Stroke**: `Hue`, `Saturation`, `Color`, `Luminosity`, `Color Burn`, `Exclusion`, plus `Edit -> Stroke Selection...` (inside/center/outside).
- [x] **Canvas Size Dialog & Trim**: Anchor-grid Canvas Size dialog (pad/crop without scaling), `Transform -> Trim Transparent Borders`, and a Measure / Ruler tool (pixel distance + angle in Status Bar).

---

## 5. AmigaOS Format & Power-User Additions (Completed)
- [x] **Amiga Icon (`.info`) Editor Support**: Load & save Classic Planar (OS 3.x 4c & MagicWB 8c), NewIcons (`IM1=`/`IM2=`), and AmigaOS 3.5+ GlowIcons (`FORM ICON`) directly as two-state (`Normal` / `Selected`) layers.
- [x] **Multi-Document Tabs / Window Tile & Cascade**: `Window -> Tile` (Grid / Horizontal / Vertical), `Window -> Cascade`, `F6`/`Shift+F6` cycling, and live quick document switcher menu.

---

## 6. Extended Typography & Resizable Text Boxes
Upgrade text layers from single-line point text into full Photoshop/DTP-style resizable text frames.
- [ ] **Resizable On-Canvas Text Boxes**: Drag out a bounding box when placing text (or grab 8 corner/edge handles on any existing text layer to resize and reposition it directly on the canvas), with automatic word-wrapping and live reflow inside the frame.
- [ ] **Multi-Line Text & Direct On-Canvas Editing**: Support multi-line paragraphs (`Return` for line breaks + automatic soft word-wrap) with direct on-canvas caret typing (arrows, Backspace/Delete) and a multi-line edit option in Tools & Options instead of a cramped single-line string gadget.
- [ ] **Paragraph & Character Controls**: Adjustable line spacing (leading), letter spacing (tracking), and Left / Center / Right / Justified alignment (persisted in `.AIM` v6 with full backward compatibility for `.AIM` v4/v5 text layers).
- [ ] **Synthetic Bold, Italic, Underline & Outline Styles**: Algorithmic/faked **Bold** (horizontal overstrike/thickening) and **Italic** (smooth anti-aliased slant shear, plus `SetSoftStyle` where supported) alongside **Underline** and **Outline** stroke, so *any* Amiga bitmap `diskfont.library` font can be styled Bold/Italic even when the font family has no dedicated bold/italic `.font` files.

