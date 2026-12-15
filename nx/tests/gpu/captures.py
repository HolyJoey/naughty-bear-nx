#!/usr/bin/env python3
"""Turns the images dkvk saved (Options::capture_dir) into PNGs next to them, and says which are all black.
captures.py <folder>"""
import pathlib, re, sys
from PIL import Image

for raw in sorted(pathlib.Path(sys.argv[1]).glob('*.raw')):
    m = re.match(r'f(\d+)_(\d+)_(\d+)x(\d+)_(\d+)\.raw$', raw.name)
    if not m:
        continue
    width, height, vk = int(m[3]), int(m[4]), int(m[5])
    data = raw.read_bytes()
    if vk in (37, 43):  # R8G8B8A8 UNORM, SRGB
        image = Image.frombytes('RGBA', (width, height), data[:width * height * 4])
    elif vk in (44, 50):  # B8G8R8A8
        image = Image.frombytes('RGBA', (width, height), data[:width * height * 4], 'raw', 'BGRA')
    else:
        print(f'{raw.name}: format {vk} not read here')
        continue
    rgb = image.convert('RGB')
    lo, hi = zip(*rgb.getextrema())
    print(f'{raw.name}: {"all black" if max(hi) == 0 else f"colours from {lo} to {hi}"}')
    rgb.save(raw.with_suffix('.png'))
