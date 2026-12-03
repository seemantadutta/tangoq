#!/usr/bin/env python3
"""Make the logos and icons of TangoQ Dev.

Puts the sticker of res/images/tangoq_dev_sticker.svg in the top left corner of
the TangoQ logos. Run this on macOS after changing the sticker or a logo, and
commit the results. Needs rsvg-convert ("brew install librsvg") and iconutil.
"""

import pathlib
import struct
import subprocess
import tempfile
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
RES = ROOT / "res"
WIX_IMAGES = ROOT / "packaging/wix/images"
STICKER = RES / "images/tangoq_dev_sticker.svg"
MAC_ICON = RES / "osx/tangoq_icon.svg"
APP_ICON = RES / "images/icons/scalable/apps/tangoq.svg"
ICO_SIZES = (16, 24, 32, 48, 64, 128, 256)
ICNS_SIZES = (16, 32, 128, 256, 512)


def with_sticker(logo, x, y, scale):
    """Return the SVG of the logo with the sticker at this position."""
    sticker = STICKER.read_text(encoding="utf-8")
    sticker = sticker[sticker.index("<rect") : sticker.rindex("</svg>")]
    svg = logo.read_text(encoding="utf-8")
    end = svg.rindex("</svg>")
    return (
        f"{svg[:end]}"
        f'  <g transform="translate({x} {y}) scale({scale})">\n'
        f"  {sticker.rstrip()}\n"
        f"  </g>\n</svg>\n"
    )


def render(svg, size):
    """Return the SVG as a square PNG."""
    return subprocess.run(
        ["rsvg-convert", "-w", str(size), "-h", str(size)],
        input=svg.encode("utf-8"),
        stdout=subprocess.PIPE,
        check=True,
    ).stdout


def write_ico(svg, path):
    """Write a Windows icon file with one PNG per size."""
    images = [render(svg, size) for size in ICO_SIZES]
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = len(header) + 16 * len(images)
    entries = b""
    for size, png in zip(ICO_SIZES, images):
        # A side of 256 is stored as 0
        entries += struct.pack(
            "<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32, len(png), offset
        )
        offset += len(png)
    path.write_bytes(header + entries + b"".join(images))


def write_icns(svg, path):
    """Write a macOS icon file."""
    with tempfile.TemporaryDirectory() as tmp:
        iconset = pathlib.Path(tmp) / "icon.iconset"
        iconset.mkdir()
        for size in ICNS_SIZES:
            name = f"icon_{size}x{size}"
            (iconset / f"{name}.png").write_bytes(render(svg, size))
            (iconset / f"{name}@2x.png").write_bytes(render(svg, 2 * size))
        subprocess.run(
            ["iconutil", "-c", "icns", str(iconset), "-o", str(path)],
            check=True,
        )


def read_png_rgba(png):
    """Return (width, height, rows of RGBA bytes) of an 8-bit RGBA PNG."""
    pos, idat = 8, b""
    while pos < len(png):
        length, kind = struct.unpack(">I4s", png[pos : pos + 8])
        data = png[pos + 8 : pos + 8 + length]
        if kind == b"IHDR":
            width, height, depth, color = struct.unpack(">IIBB", data[:10])
            assert depth == 8 and color == 6, "rsvg-convert writes 8-bit RGBA"
        elif kind == b"IDAT":
            idat += data
        pos += 12 + length
    raw, stride, rows, prev = zlib.decompress(idat), width * 4, [], None
    for y in range(height):
        kind = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1 : (y + 1) * (stride + 1)])
        prev = prev or bytearray(stride)
        for i in range(stride):
            a = line[i - 4] if i >= 4 else 0
            b = prev[i]
            c = prev[i - 4] if i >= 4 else 0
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
        rows.append(line)
        prev = line
    return width, height, rows


def sticker_on_bmp(source, target, x, y, width, shift=None):
    """Copy a 24-bit BMP with the sticker drawn on it at (x, y).

    shift is (first column, last column, distance): those columns move left by
    the distance first, and the columns they leave are filled with white.
    """
    bmp = bytearray(source.read_bytes())
    offset = struct.unpack("<I", bmp[10:14])[0]
    bmp_width, bmp_height = struct.unpack("<ii", bmp[18:26])
    assert struct.unpack("<H", bmp[28:30])[0] == 24, "a 24-bit BMP"
    stride = (bmp_width * 3 + 3) & ~3
    if shift:
        first, last, distance = shift
        for row in range(bmp_height):
            start = offset + row * stride
            moved = bmp[start + first * 3 : start + (last + 1) * 3]
            bmp[
                start
                + (first - distance) * 3 : start
                + (last + 1 - distance) * 3
            ] = moved
            white = b"\xff" * (distance * 3)
            bmp[start + (last + 1 - distance) * 3 : start + (last + 1) * 3] = (
                white
            )
    sticker = STICKER.read_text(encoding="utf-8")
    height = round(width * 104 / 240)
    png = subprocess.run(
        ["rsvg-convert", "-w", str(width), "-h", str(height)],
        input=sticker.encode("utf-8"),
        stdout=subprocess.PIPE,
        check=True,
    ).stdout
    w, h, rows = read_png_rgba(png)
    for sy in range(h):
        # BMP rows are stored bottom up.
        row = offset + (bmp_height - 1 - (y + sy)) * stride
        for sx in range(w):
            r, g, b, a = rows[sy][sx * 4 : sx * 4 + 4]
            if a == 0:
                continue
            i = row + (x + sx) * 3
            for k, value in enumerate((b, g, r)):
                bmp[i + k] = (value * a + bmp[i + k] * (255 - a)) // 255
    target.write_bytes(bytes(bmp))


def main():
    # The Windows installer's images, so that they read "TangoQ DEV": below
    # the name in the dark panel, which is too narrow for it to sit beside, and
    # after the logo in the banner, which moves left to make room. The
    # banner's left side holds the page title.
    sticker_on_bmp(
        WIX_IMAGES / "dialog.bmp", WIX_IMAGES / "dialog_dev.bmp", 55, 246, 56
    )
    sticker_on_bmp(
        WIX_IMAGES / "banner.bmp",
        WIX_IMAGES / "banner_dev.bmp",
        426,
        18,
        52,
        shift=(326, 478, 60),
    )

    write_icns(
        with_sticker(MAC_ICON, 84, 92, 2.1), RES / "osx/application_dev.icns"
    )

    app_icon = with_sticker(APP_ICON, 4, 6, 1.2)
    APP_ICON.with_name("tangoq_dev.svg").write_text(app_icon, encoding="utf-8")
    write_ico(app_icon, RES / "images/icons/ic_tangoq_dev.ico")

    for logo in sorted(
        (RES / "skins/TangoQ").glob("*/style/tangoq_logo*.svg")
    ):
        if not logo.stem.endswith("_dev"):
            logo.with_name(f"{logo.stem}_dev.svg").write_text(
                with_sticker(logo, 13, 27, 0.42), encoding="utf-8"
            )


if __name__ == "__main__":
    main()
