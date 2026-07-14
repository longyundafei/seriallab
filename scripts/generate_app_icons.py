#!/usr/bin/env python3
"""Generate SerialLab PNG, macOS ICNS, and Windows ICO assets."""

from __future__ import annotations

import argparse
from pathlib import Path

from PIL import Image, ImageDraw


def resized(image: Image.Image, size: int) -> Image.Image:
    return image.resize((size, size), Image.Resampling.LANCZOS)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()

    args.output_dir.mkdir(parents=True, exist_ok=True)
    source = Image.open(args.source).convert("RGBA")
    width, height = source.size

    scale = 4
    mask = Image.new("L", (width * scale, height * scale), 0)
    draw = ImageDraw.Draw(mask)
    bounds = tuple(int(value * scale) for value in (88, 76, width - 88, height - 79))
    draw.rounded_rectangle(bounds, radius=210 * scale, fill=255)
    mask = mask.resize(source.size, Image.Resampling.LANCZOS)
    source.putalpha(mask)

    icon_1024 = resized(source, 1024)
    png_path = args.output_dir / "SerialLab.png"
    icon_1024.save(png_path, optimize=True)

    ico_path = args.output_dir / "SerialLab.ico"
    icon_1024.save(ico_path, format="ICO",
                   sizes=[(16, 16), (24, 24), (32, 32), (48, 48),
                          (64, 64), (128, 128), (256, 256)])

    icon_1024.save(args.output_dir / "SerialLab.icns", format="ICNS",
                   append_images=[resized(icon_1024, size)
                                  for size in (32, 64, 128, 256, 512)])

    print(f"Generated {png_path}, {ico_path}, and SerialLab.icns")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
