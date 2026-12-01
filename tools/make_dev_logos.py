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

RES = pathlib.Path(__file__).resolve().parent.parent / "res"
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


def main():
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
