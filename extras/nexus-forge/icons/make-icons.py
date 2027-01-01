#!/usr/bin/env python3
"""Makes the files of the program icon from nexus-forge.svg and nexus-forge-small.svg.

Needs Inkscape, ImageMagick 7 and Pillow. Run it after changing one of the drawings.
"""
import subprocess
import tempfile
from pathlib import Path

from PIL import Image

SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)
MAC_SIZES = (32, 64, 128, 256, 512, 1024)
LARGEST_SMALL = 40      # Up to this size, the grooves and the glow of the large drawing are a blur
ANVIL_TOP = 288         # In nexus-forge-small.svg
MAC_TILE = 824 / 1024   # Apple's icon grid: the part of the picture that the tile fills

HERE = Path(__file__).resolve().parent


def render(size: int, target: Path, for_mac: bool = False) -> None:
    is_small = size <= LARGEST_SMALL
    svg = (HERE / ("nexus-forge-small.svg" if is_small else "nexus-forge.svg")).read_text()

    def replace(old: str, new: str) -> None:
        nonlocal svg
        if svg.count(old) != 1:
            raise SystemExit(f"{old} is not in the drawing once")
        svg = svg.replace(old, new)

    if for_mac:
        view = (512 if is_small else 480) / MAC_TILE
        corner = (512 - view) / 2
        replace('viewBox="0 0 512 512"', f'viewBox="{corner} {corner} {view} {view}"')
    elif is_small:
        # Between two rows of pixels, the top of the anvil would be grey
        pixel = 512 / size
        replace("translate(0 0)", f"translate(0 {ANVIL_TOP // pixel * pixel - ANVIL_TOP})")

    source = target.with_suffix(".svg")
    source.write_text(svg)
    subprocess.run(["inkscape", source, "-w", str(size), "-h", str(size), "-o", target],
                   check=True, capture_output=True)


with tempfile.TemporaryDirectory() as folder:
    work = Path(folder)

    for size in SIZES:
        render(size, work / f"{size}.png")
        Image.open(work / f"{size}.png").save(HERE / f"nexus_forge_{size}x{size}.png", optimize=True)

    subprocess.run(["magick", *(work / f"{size}.png" for size in SIZES), HERE / "appicon.ico"], check=True)

    for size in MAC_SIZES:
        render(size, work / f"mac{size}.png", for_mac=True)
    pictures = [Image.open(work / f"mac{size}.png") for size in MAC_SIZES]
    pictures[-1].save(HERE / "appicon.icns", append_images=pictures[:-1])
