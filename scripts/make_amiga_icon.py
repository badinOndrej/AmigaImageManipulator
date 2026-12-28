#!/usr/bin/env python3
"""
make_amiga_icon.py — Generate genuine AmigaOS 3.x Workbench .info icons from
img/aimLogo.tga:
  - Classic 2-bitplane (4-color) DiskObject Image for stock AmigaOS 3.0/3.1
  - Full-color OS 3.5/3.9/3.2 GlowIcon (IFF FORM ICON: FACE + IMAG) chunk
    for rich 256-color transparent rendering on RTG Workbenches (or OS3.1+icon.lib)
  - Supports WBTOOL (AIM.info, Stack=65536, ToolTypes), WBDRAWER (AIM.info),
    and WBPROJECT (AIM.guide.info, DefaultTool=SYS:Utilities/MultiView).
"""

import struct
import sys
from PIL import Image

WB_DISK   = 1
WB_DRAWER = 2
WB_TOOL   = 3
WB_PROJECT = 4


def pad_even(data: bytes) -> bytes:
    return data + (b"\x00" if (len(data) & 1) else b"")


def encode_planar_4color(im_rgba: Image.Image) -> bytes:
    """Convert RGBA image to Amiga 2-bitplane (4-color Workbench palette) Image struct."""
    w, h = im_rgba.size
    row_words = (w + 15) // 16
    row_bytes = row_words * 2
    plane0 = bytearray(row_bytes * h)
    plane1 = bytearray(row_bytes * h)

    # Classic Workbench 3.x 4-color palette:
    # 0 = background/transparent grey, 1 = black/dark navy, 2 = white, 3 = accent blue/red
    px = im_rgba.load()
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a < 80:
                pen = 0
            else:
                lum = (r * 54 + g * 183 + b * 19) >> 8
                sat = max(r, g, b) - min(r, g, b)
                if lum < 85:
                    pen = 1
                elif sat > 60:
                    pen = 3
                elif lum > 195:
                    pen = 2
                else:
                    pen = 3
            if pen & 1:
                plane0[y * row_bytes + (x >> 3)] |= (0x80 >> (x & 7))
            if pen & 2:
                plane1[y * row_bytes + (x >> 3)] |= (0x80 >> (x & 7))

    # struct Image (20 bytes) + plane0 + plane1
    img_hdr = struct.pack(
        ">hhhhhIBBI",
        0, 0, w, h, 2,  # LeftEdge, TopEdge, Width, Height, Depth
        1,              # ImageData (non-zero placeholder -> data follows)
        0x03, 0x00,     # PlanePick=3, PlaneOnOff=0
        0               # NextImage=NULL
    )
    assert len(img_hdr) == 20
    return img_hdr + bytes(plane0) + bytes(plane1)


def encode_glowicon_imag(im_rgba: Image.Image) -> bytes:
    """Build an OS3.5+ IFF IMAG chunk (uncompressed 8-bit indexed + RGB palette)."""
    w, h = im_rgba.size
    # Quantize opaque pixels to <= 254 colors, reserve index 0 as transparent
    rgb = im_rgba.convert("RGB")
    pal_im = rgb.quantize(colors=200, method=Image.Quantize.MEDIANCUT)
    raw_pal = pal_im.getpalette()[:200 * 3]
    num_colors = len(raw_pal) // 3
    if num_colors < 1:
        num_colors = 1
        raw_pal = [0, 0, 0]

    # Palette index 0 = transparent, 1..num_colors = quantized colors
    palette_bytes = bytes([0, 0, 0]) + bytes(raw_pal)
    total_colors = num_colors + 1

    px_a = im_rgba.load()
    px_i = pal_im.load()
    pixels = bytearray(w * h)
    for y in range(h):
        for x in range(w):
            if px_a[x, y][3] < 64:
                pixels[y * w + x] = 0
            else:
                pixels[y * w + x] = min(px_i[x, y] + 1, total_colors - 1)

    # IMAG payload: transColor(1), numColors-1(1), flags(1: bit0=hasTrans, bit1=hasPal),
    # imgComp(1: 0=uncomp), palComp(1: 0=uncomp), depth(1: 8), imgSize-1(2), palSize-1(2)
    flags = 0x03  # transparent color 0 + palette included
    imag_hdr = struct.pack(
        ">BBBBBBHH",
        0,                  # transparent color index
        total_colors - 1,   # numColors - 1
        flags,
        0,                  # image uncompressed
        0,                  # palette uncompressed
        8,                  # bits per pixel
        len(pixels) - 1,    # image size - 1
        len(palette_bytes) - 1,  # palette size - 1
    )
    payload = imag_hdr + bytes(pixels) + palette_bytes
    return b"IMAG" + struct.pack(">I", len(payload)) + pad_even(payload)


def build_glowicon_form(normal_im: Image.Image, selected_im: Image.Image) -> bytes:
    """Build OS3.5+ IFF FORM ICON chunk (FACE + 2 IMAG chunks)."""
    w, h = normal_im.size
    # FACE chunk: width-1(1), height-1(1), flags(1: 0=frameless), aspect(1: 0x11), maxPalBytes-1(2)
    face_data = struct.pack(">BBBBH", w - 1, h - 1, 0x01, 0x11, 256 * 3 - 1)
    face_chunk = b"FACE" + struct.pack(">I", len(face_data)) + pad_even(face_data)

    imag1 = encode_glowicon_imag(normal_im)
    imag2 = encode_glowicon_imag(selected_im)

    body = b"ICON" + face_chunk + imag1 + imag2
    return b"FORM" + struct.pack(">I", len(body)) + body


def make_selected_variant(im_rgba: Image.Image) -> Image.Image:
    """Create a bright/highlighted selected icon state."""
    sel = im_rgba.copy()
    px = sel.load()
    w, h = sel.size
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a >= 64:
                px[x, y] = (min(255, r + 35), min(255, g + 35), min(255, b + 55), a)
    return sel


def pack_amiga_str(s: str) -> bytes:
    raw = s.encode("latin-1", errors="replace") + b"\x00"
    return struct.pack(">I", len(raw)) + raw


def write_amiga_icon(out_path: str, icon_type: int, normal_im: Image.Image,
                     stack_size: int = 65536, default_tool: str = "",
                     tool_types: list[str] | None = None,
                     drawer_rect: tuple[int, int, int, int] | None = None) -> None:
    w, h = normal_im.size
    selected_im = make_selected_variant(normal_im)

    # DiskObject (78 bytes):
    #   do_Magic (2) = 0xE310, do_Version (2) = 1
    #   do_Gadget (44 bytes): Next(4), L(2), T(2), W(2), H(2), Flags(2), Act(2), Type(2),
    #                         Render(4), SelectRender(4), Text(4), MutEx(4), SpecInfo(4), ID(2), UserData(4)
    #   do_Type (1), pad (1), do_DefaultTool (4), do_ToolTypes (4),
    #   do_CurrentX (4), do_CurrentY (4), do_DrawerData (4), do_ToolWindow (4), do_StackSize (4)
    has_drawer = 1 if (icon_type == WB_DRAWER and drawer_rect) else 0
    has_deftool = 1 if default_tool else 0
    has_tt = 1 if (tool_types and len(tool_types) > 0) else 0

    gadget = struct.pack(
        ">IhhhhHHHIIIIIHI",
        0,              # NextGadget
        0, 0, w, h,     # Left, Top, Width, Height
        0x0006,         # GFLG_GADGIMAGE | GFLG_GADGHIMAGE
        0x0003,         # GACT_RELVERIFY | GACT_IMMEDIATE
        0x0001,         # GTYP_BOOLGADGET
        1,              # GadgetRender (non-zero -> image1 follows)
        1,              # SelectRender (non-zero -> image2 follows)
        0, 0, 0, 0, 0   # GadgetText, MutualExclude, SpecialInfo, GadgetID, UserData
    )
    assert len(gadget) == 44
    disk_obj = struct.pack(">HH", 0xE310, 1) + gadget + struct.pack(
        ">BBIIIIIII",
        icon_type, 0,
        has_deftool,
        has_tt,
        0x80000000,     # NO_ICON_POSITION X
        0x80000000,     # NO_ICON_POSITION Y
        has_drawer,
        0,              # do_ToolWindow
        stack_size
    )
    assert len(disk_obj) == 78

    out = bytearray(disk_obj)

    # OldDrawerData (56 bytes = 48-byte NewWindow + 8-byte CurrentX/CurrentY) if WBDRAWER
    if has_drawer and drawer_rect:
        lx, ty, dw, dh = drawer_rect
        # struct NewWindow (48 bytes):
        #   Left,Top,Width,Height (4*h=8), DetailPen,BlockPen (2*B=2),
        #   IDCMPFlags,Flags,FirstGadget,CheckMark,Title,Screen,BitMap (7*I=28),
        #   MinW,MinH,MaxW,MaxH (4*h=8), Type (H=2) -> 8+2+28+8+2 = 48 bytes
        nw = struct.pack(
            ">hhhhBBIIIIIIIhhhhH",
            lx, ty, dw, dh,
            255, 255,                   # DetailPen, BlockPen
            0, 0, 0, 0, 0, 0, 0,        # 7 ULONG pointers/flags
            0, 0, 0, 0, 0               # MinW, MinH, MaxW, MaxH, Type
        )
        drawer_data = nw + struct.pack(">ii", 0, 0)
        assert len(nw) == 48 and len(drawer_data) == 56
        out += drawer_data

    # Classic 2-bitplane normal & selected images
    out += encode_planar_4color(normal_im)
    out += encode_planar_4color(selected_im)

    # DefaultTool string (if WBPROJECT)
    if has_deftool:
        out += pack_amiga_str(default_tool)

    # ToolTypes array
    if has_tt and tool_types:
        out += struct.pack(">I", (len(tool_types) + 1) * 4)
        for tt in tool_types:
            out += pack_amiga_str(tt)

    # Append OS3.5/3.9/3.2 GlowIcon FORM ICON chunk!
    out += build_glowicon_form(normal_im, selected_im)

    with open(out_path, "wb") as f:
        f.write(out)


def make_drawer_icon_image(logo_im: Image.Image) -> Image.Image:
    """Create a 46x46 folder/drawer icon featuring a mini AIM badge."""
    im = Image.new("RGBA", (46, 46), (0, 0, 0, 0))
    px = im.load()
    # Classic blue-slate RTG drawer folder body
    for y in range(10, 42):
        for x in range(3, 43):
            if y < 14 and x > 20:
                continue
            if y == 10 or (y == 14 and x > 20) or x == 3:
                px[x, y] = (140, 152, 178, 255)
            elif y == 41 or x == 42:
                px[x, y] = (28, 32, 44, 255)
            else:
                px[x, y] = (68, 78, 102, 255)
    badge = logo_im.resize((24, 24), Image.Resampling.LANCZOS)
    im.alpha_composite(badge, (11, 16))
    return im


def make_guide_icon_image(logo_im: Image.Image) -> Image.Image:
    """Create a 46x46 AmigaGuide document icon featuring a mini AIM badge."""
    im = Image.new("RGBA", (46, 46), (0, 0, 0, 0))
    px = im.load()
    for y in range(4, 42):
        for x in range(7, 39):
            if x > 31 and y < 12 and (x - 31) > (y - 4):
                continue
            if y == 4 or x == 7:
                px[x, y] = (255, 255, 255, 255)
            elif y == 41 or x == 38:
                px[x, y] = (40, 44, 56, 255)
            else:
                px[x, y] = (232, 236, 244, 255)
    badge = logo_im.resize((22, 22), Image.Resampling.LANCZOS)
    im.alpha_composite(badge, (12, 14))
    return im


def main() -> None:
    if len(sys.argv) < 3:
        print("Usage: make_amiga_icon.py <logo.tga> <out_dir>")
        sys.exit(1)

    logo_path = sys.argv[1]
    out_dir   = sys.argv[2]

    logo = Image.open(logo_path).convert("RGBA")
    tool_im = logo.resize((46, 46), Image.Resampling.LANCZOS)

    # 1. AIM executable tool icon (with 64KB stack + ToolTypes)
    write_amiga_icon(
        f"{out_dir}/AIM/AIM.info",
        WB_TOOL,
        tool_im,
        stack_size=65536,
        tool_types=["(SCREEN)", "(NOFPU)", "(FPU)"]
    )
    # 2. AIM drawer icon
    write_amiga_icon(
        f"{out_dir}/AIM.info",
        WB_DRAWER,
        make_drawer_icon_image(logo),
        stack_size=4096,
        drawer_rect=(80, 60, 380, 220)
    )
    # 3. AIM.guide AmigaGuide project icon
    write_amiga_icon(
        f"{out_dir}/AIM/AIM.guide.info",
        WB_PROJECT,
        make_guide_icon_image(logo),
        stack_size=16384,
        default_tool="SYS:Utilities/MultiView"
    )
    print(f"Generated AmigaOS 3 GlowIcons+Planar .info files in {out_dir}")


if __name__ == "__main__":
    main()
