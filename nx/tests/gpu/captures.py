#!/usr/bin/env python3
"""Turns the images dkvk saved (Options::capture_dir) into PNGs next to them, and says which are all black.
captures.py <folder>"""
import pathlib, re, struct, sys
from PIL import Image

for raw in sorted(pathlib.Path(sys.argv[1]).glob('*.bin')):  # texel buffers: the gamma ramp is 256 A2B10G10R10 words
    m = re.match(r'f(\d+)_b(\d+)_(\d+)_(\d+)\.bin$', raw.name)
    if m and int(m[4]) == 64:
        words = struct.unpack(f'<{len(raw.read_bytes()) // 4}I', raw.read_bytes())
        rgb = [(w & 1023, w >> 10 & 1023, w >> 20 & 1023) for w in words]
        print(f'{raw.name}: {len(rgb)} entries, first {rgb[:2]}, middle {rgb[len(rgb) // 2]}, last {rgb[-1]}')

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
    elif vk == 64:  # A2B10G10R10 UNORM: R in the low bits
        words = struct.unpack(f'<{width * height}I', data[:width * height * 4])
        image = Image.frombytes('RGB', (width, height), bytes(b for w in words for b in ((w & 1023) >> 2, (w >> 12) & 255, (w >> 22) & 255)))
    elif vk == 9:  # R8
        image = Image.frombytes('L', (width, height), data[:width * height])
    else:
        print(f'{raw.name}: format {vk} not read here')
        continue
    rgb = image.convert('RGB')
    lo, hi = zip(*rgb.getextrema())
    print(f'{raw.name}: {"all black" if max(hi) == 0 else f"colours from {lo} to {hi}"}')
    rgb.save(raw.with_suffix('.png'))
