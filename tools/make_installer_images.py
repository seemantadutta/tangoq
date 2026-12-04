#!/usr/bin/env python3
"""Make the images of the Windows installer, for TangoQ and TangoQ Dev.

Draws the side image (dialog.bmp) and the top banner (banner.bmp) from the
app icon and the skin's TangoQ wordmark, and the Dev copies with the sticker
of res/images/tangoq_dev_sticker.svg after the name. The bitmaps are twice the
size the installer shows, so that they stay sharp when Windows scales the
installer up (150% and more). Run this after changing the icon, the wordmark
or the sticker, and commit the results. Needs rsvg-convert
("brew install librsvg").
"""

import pathlib
import re
import struct
import subprocess
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
RES = ROOT / "res"
OUT = ROOT / "packaging/wix/images"
APP_ICON = RES / "images/icons/scalable/apps/tangoq.svg"
WORDMARK = RES / "skins/TangoQ/classic/style/tangoq_logo.svg"
STICKER = RES / "images/tangoq_dev_sticker.svg"
SCALE = 2

# The installer's sizes, in its own pixels at 100%.
DIALOG = (493, 312)
BANNER = (493, 58)
# Where the wordmark sits in the skin logo's viewBox, and its aspect.
WORDMARK_BOX = (205, 45, 610, 155)


def inner(svg_path):
    """Return the viewBox and the content of an SVG file."""
    svg = svg_path.read_text(encoding="utf-8")
    view_box = re.search(r'viewBox="([^"]+)"', svg).group(1)
    start = svg.index(">", svg.index("<svg")) + 1
    return view_box, svg[start : svg.rindex("</svg>")]


def placed(svg_path, x, y, width, height, view_box=None, recolor=None):
    """Return the SVG content placed in this box."""
    own_box, content = inner(svg_path)
    for old, new in (recolor or {}).items():
        content = content.replace(old, new)
    box = view_box or own_box
    return (
        f'<svg x="{x}" y="{y}" width="{width}" height="{height}" '
        f'viewBox="{box}">{content}</svg>'
    )


def wordmark(x, y, height, recolor=None):
    """Return the wordmark at this height, and its width."""
    bx, by, bw, bh = WORDMARK_BOX
    width = height * bw / bh
    return (
        placed(WORDMARK, x, y, width, height, f"{bx} {by} {bw} {bh}", recolor),
        width,
    )


def sticker(x, y, width):
    return placed(STICKER, x, y, width, width * 104 / 240)


def dialog_svg(dev):
    """The side image: the dark panel on the left, white on the right."""
    width, height = DIALOG
    panel = 164
    icon = 92
    name, name_width = wordmark(0, 0, 34)
    name_x = (panel - name_width) / 2
    parts = [
        '<defs><linearGradient id="g" x1="0" y1="0" x2="0" y2="1">'
        '<stop offset="0" stop-color="#151d3d"/>'
        '<stop offset="1" stop-color="#0a0e1c"/></linearGradient></defs>',
        f'<rect width="{width}" height="{height}" fill="#ffffff"/>',
        f'<rect width="{panel}" height="{height}" fill="url(#g)"/>',
        placed(APP_ICON, (panel - icon) / 2, 82, icon, icon),
        wordmark(name_x, 198, 34)[0],
    ]
    if dev:
        pill = 56
        parts.append(sticker((panel - pill) / 2, 246, pill))
    return parts


def banner_svg(dev):
    """The banner: white, with the name on the right, and the DEV sticker
    below it for TangoQ Dev. The installer writes the page title and its
    description over the left side; the description can run to about 406 of
    the 493 pixels, so the logo keeps to the strip right of that."""
    width, height = BANNER
    right = width - 8
    name_height = 18
    _, name_width = wordmark(0, 0, name_height)
    x = right - name_width
    # The wordmark's light letters are for dark backgrounds.
    dark = {"#e8ecf6": "#0c1122"}
    parts = [f'<rect width="{width}" height="{height}" fill="#ffffff"/>']
    if dev:
        pill = 40
        pill_height = pill * 104 / 240
        gap = 4
        top = (height - name_height - gap - pill_height) / 2
        parts.append(wordmark(x, top, name_height, dark)[0])
        parts.append(sticker(right - pill, top + name_height + gap, pill))
    else:
        parts.append(
            wordmark(x, (height - name_height) / 2, name_height, dark)[0]
        )
    return parts


def render(parts, size):
    """Return the drawing as an RGBA PNG at SCALE times this size."""
    width, height = size
    svg = (
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" '
        f'height="{height}" viewBox="0 0 {width} {height}">'
        + "".join(parts)
        + "</svg>"
    )
    return subprocess.run(
        ["rsvg-convert", "-w", str(width * SCALE), "-h", str(height * SCALE)],
        input=svg.encode("utf-8"),
        stdout=subprocess.PIPE,
        check=True,
    ).stdout


def read_png_rgba(png):
    """Return (width, height, rows of RGBA bytes) of an 8-bit RGB(A) PNG."""
    pos, idat = 8, b""
    while pos < len(png):
        length, kind = struct.unpack(">I4s", png[pos : pos + 8])
        data = png[pos + 8 : pos + 8 + length]
        if kind == b"IHDR":
            width, height, depth, color = struct.unpack(">IIBB", data[:10])
            assert depth == 8 and color in (2, 6), "an 8-bit RGB(A) PNG"
            bpp = 4 if color == 6 else 3
        elif kind == b"IDAT":
            idat += data
        pos += 12 + length
    raw, stride, rows, prev = zlib.decompress(idat), width * bpp, [], None
    for y in range(height):
        kind = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1 : (y + 1) * (stride + 1)])
        prev = prev or bytearray(stride)
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if kind == 1:
                line[i] = (line[i] + a) & 255
            elif kind == 2:
                line[i] = (line[i] + b) & 255
            elif kind == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif kind == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pred) & 255
        prev = line
        if bpp == 3:
            line = bytearray(
                b"".join(
                    line[x : x + 3] + b"\xff" for x in range(0, stride, 3)
                )
            )
        rows.append(line)
    return width, height, rows


def write_bmp(png, path):
    """Write the PNG as a 24-bit BMP, the format the installer reads."""
    width, height, rows = read_png_rgba(png)
    stride = (width * 3 + 3) & ~3
    pixels = bytearray()
    for row in reversed(rows):  # BMP rows are stored bottom up
        line = bytearray()
        for x in range(width):
            r, g, b, a = row[x * 4 : x * 4 + 4]
            # Over white, though the drawings are opaque.
            line += bytes((v * a + 255 * (255 - a)) // 255 for v in (b, g, r))
        pixels += line + b"\0" * (stride - len(line))
    header = struct.pack("<2sIHHI", b"BM", 54 + len(pixels), 0, 0, 54)
    info = struct.pack(
        "<IiiHHIIiiII",
        40,
        width,
        height,
        1,
        24,
        0,
        len(pixels),
        3780,
        3780,
        0,
        0,
    )
    path.write_bytes(header + info + bytes(pixels))


def main():
    for dev, suffix in ((False, ""), (True, "_dev")):
        write_bmp(render(dialog_svg(dev), DIALOG), OUT / f"dialog{suffix}.bmp")
        write_bmp(render(banner_svg(dev), BANNER), OUT / f"banner{suffix}.bmp")


if __name__ == "__main__":
    main()
