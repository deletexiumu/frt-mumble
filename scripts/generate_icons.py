#!/usr/bin/env python3
#
# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

"""Generates the application icons and the installer's pictures from the alliance logo, icons/frt_logo.png.

Requires Pillow and numpy: pip3 install pillow numpy
"""

import base64
import io
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
ICONS = ROOT / "icons"
THEME = ROOT / "themes" / "Default"
INSTALLER = ROOT / "installer"

# Up to this size the scratches and the lettering of the logo are only noise.
SMALL_SIZE = 48
# Where the lettering is that small icons go without (left, top, right, bottom).
LETTERING = (78, 112, 236, 180)
ICO_SIZES = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]


def silhouette(logo: Image.Image) -> Image.Image:
    """The outline of the logo as a mask without the scratches, which are transparent in the logo."""
    solid = logo.getchannel("A").point(lambda a: 255 if a > 96 else 0)
    solid = solid.filter(ImageFilter.MaxFilter(5)).filter(ImageFilter.MinFilter(5))
    bordered = Image.new("L", (solid.width + 2, solid.height + 2), 0)
    bordered.paste(solid, (1, 1))
    ImageDraw.floodfill(bordered, (0, 0), 128)
    mask = bordered.crop((1, 1, solid.width + 1, solid.height + 1)).point(lambda v: 0 if v == 128 else 255)
    # Drops specks outside of the ring
    mask = mask.filter(ImageFilter.MinFilter(5)).filter(ImageFilter.MaxFilter(5))
    return mask.filter(ImageFilter.GaussianBlur(0.8))


def crop_square(image: Image.Image, mask: Image.Image) -> Image.Image:
    """Crops to the logo itself, keeping it centered in a square."""
    left, top, right, bottom = mask.getbbox()
    side = max(right - left, bottom - top) + 2
    x, y = (left + right - side) // 2, (top + bottom - side) // 2
    result = Image.new("RGBA", (side, side), (255, 255, 255, 0))
    result.paste(image, (-x, -y))
    return result


def regular_logo(logo: Image.Image, mask: Image.Image) -> Image.Image:
    """The logo on white, so that no background shows through the scratches."""
    result = Image.new("RGBA", logo.size, "white")
    result.alpha_composite(logo)
    result.putalpha(mask)
    return crop_square(result, mask)


def small_logo(logo: Image.Image, mask: Image.Image) -> Image.Image:
    """The logo without scratches and lettering."""
    pixels = np.array(logo.convert("RGB")).astype(int)
    left, top, right, bottom = LETTERING
    height, width = pixels.shape[:2]
    # The lettering crosses the ring's inner edge: rebuild that edge as part of a circle through its
    # points above and below the lettering.
    center_x, center_y, radius = 268, 243, 169
    ys, xs = np.mgrid[top:bottom, left:right]
    inside = (xs - center_x) ** 2 + (ys - center_y) ** 2 < radius**2
    pixels[top:bottom, left:right] = np.where(inside[..., None], 255, 20)
    result = Image.fromarray(pixels.astype(np.uint8), "RGB").convert("RGBA")
    assert result.size == (width, height)
    result.putalpha(mask)
    return crop_square(result, mask)


def scaled(regular: Image.Image, small: Image.Image, size: int) -> Image.Image:
    if size > SMALL_SIZE:
        return regular.resize((size, size), Image.LANCZOS)
    result = small.resize((size, size), Image.LANCZOS)
    return result.filter(ImageFilter.UnsharpMask(radius=0.6, percent=60, threshold=0))


def macos_icon(regular: Image.Image, small: Image.Image, size: int) -> Image.Image:
    """The logo on the rounded tile of macOS icons (824 of 1024 pixels wide)."""
    over = 4
    big = size * over
    tile_size = round(big * 824 / 1024)
    offset = (big - tile_size) // 2
    ramp = Image.linear_gradient("L").resize((tile_size, tile_size))
    tile = Image.composite(
        Image.new("RGB", ramp.size, (222, 224, 229)), Image.new("RGB", ramp.size, (252, 252, 253)), ramp
    )
    shape = Image.new("L", ramp.size, 0)
    ImageDraw.Draw(shape).rounded_rectangle((0, 0, tile_size - 1, tile_size - 1), round(tile_size * 0.225), fill=255)

    canvas = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    shadow = Image.new("L", (big, big), 0)
    shadow.paste(shape.point(lambda v: v * 80 // 255), (offset, offset + round(big * 0.01)))
    canvas.putalpha(shadow.filter(ImageFilter.GaussianBlur(big * 0.01)))
    tile = tile.convert("RGBA")
    tile.putalpha(shape)
    canvas.alpha_composite(tile, (offset, offset))
    canvas = canvas.resize((size, size), Image.LANCZOS)

    logo_size = round(size * 824 / 1024 * 0.86)
    logo = scaled(regular, small, logo_size)
    canvas.alpha_composite(logo, ((size - logo_size) // 2, (size - logo_size) // 2))
    return canvas


def write_svg(regular: Image.Image, path: Path) -> None:
    """The logo is a bitmap, the SVG only wraps it for the code that expects one."""
    data = io.BytesIO()
    regular.resize((512, 512), Image.LANCZOS).quantize(64, Image.Quantize.FASTOCTREE).save(data, "PNG", optimize=True)
    encoded = base64.b64encode(data.getvalue()).decode("ascii")
    path.write_text(
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        "<!-- Generated by scripts/generate_icons.py -->\n"
        '<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink"'
        ' width="512" height="512" viewBox="0 0 512 512">\n'
        f'<image width="512" height="512" xlink:href="data:image/png;base64,{encoded}"/>\n'
        "</svg>\n",
        encoding="utf-8",
    )


def write_ico(regular: Image.Image, small: Image.Image, path: Path) -> None:
    images = [scaled(regular, small, size) for size in ICO_SIZES]
    images[-1].save(path, format="ICO", sizes=[image.size for image in images], append_images=images[:-1],
                    bitmap_format="bmp")


def write_icns(regular: Image.Image, small: Image.Image, path: Path) -> None:
    # 16@2x, 32@2x, 128, 128@2x, 256, 256@2x, 512, 512@2x
    kinds = {b"ic11": 32, b"ic12": 64, b"ic07": 128, b"ic13": 256, b"ic08": 256, b"ic14": 512, b"ic09": 512,
             b"ic10": 1024}
    entries = b""
    for kind, size in kinds.items():
        data = io.BytesIO()
        macos_icon(regular, small, size).save(data, "PNG", optimize=True)
        entries += kind + struct.pack(">I", len(data.getvalue()) + 8) + data.getvalue()
    path.write_bytes(b"icns" + struct.pack(">I", len(entries) + 8) + entries)


def write_installer_pictures(regular: Image.Image) -> None:
    dark = (17, 17, 19)

    def ripples(draw: ImageDraw.ImageDraw, x: int, y: int, first: int, step: int, scale: int) -> None:
        for index in range(4):
            radius = (first + index * step) * scale
            shade = 90 - index * 20
            box = (x * scale - radius, y * scale - radius, x * scale + radius, y * scale + radius)
            draw.ellipse(box, outline=(shade, shade, shade + 4), width=scale)

    over = 4
    dialog = Image.new("RGB", (493 * over, 312 * over), "white")
    side = Image.new("RGB", (164 * over, 312 * over), dark)
    ripples(ImageDraw.Draw(side), 82, 156, 78, 18, over)
    dialog.paste(side, (0, 0))
    dialog = dialog.resize((493, 312), Image.LANCZOS)
    logo = regular.resize((136, 136), Image.LANCZOS)
    dialog.paste(logo, (82 - 68, 156 - 68), logo)
    dialog.save(INSTALLER / "dlgbmp.bmp")

    banner = Image.new("RGB", (493, 58), "white")
    logo = regular.resize((50, 50), Image.LANCZOS)
    banner.paste(logo, (493 - 50 - 8, 4), logo)
    banner.save(INSTALLER / "bannrbmp.bmp")


def main() -> None:
    logo = Image.open(ICONS / "frt_logo.png").convert("RGBA")
    mask = silhouette(logo)
    regular, small = regular_logo(logo, mask), small_logo(logo, mask)

    write_svg(regular, ICONS / "mumble.svg")
    write_svg(regular, THEME / "mumble.svg")
    write_ico(regular, small, ICONS / "mumble.ico")
    write_ico(regular, small, THEME / "mumble.ico")
    write_icns(regular, small, ICONS / "mumble.icns")
    write_icns(regular, small, THEME / "mumble.icns")
    regular.resize((512, 512), Image.LANCZOS).save(THEME / "mumble.png", optimize=True)
    macos_icon(regular, small, 128).save(THEME / "mumble.osx.png", optimize=True)
    write_installer_pictures(regular)


if __name__ == "__main__":
    main()
