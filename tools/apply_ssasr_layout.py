#!/usr/bin/env python3
"""naughtybear (2026-12-19): takes ssasr-nx's D3D device layout (Sonic & SEGA All-Stars Racing, XDK 2.0.9328, the XDK
of Naughty Bear's D3D9 2.0.9328 QFE 0) into this tree. ssasr-nx tags every offset it moved `(ssasr-nx: old->new)`.
Input: out/tmp/ssasr/<file>.diff, `diff -U0` of the base at 680dee40 (ports 282-283, the point ssasr-nx started from)
against ssasr-nx f96b8fa1. A hunk whose added lines carry the tag and that replaces line for line is applied here
when each removed line occurs exactly once in this tree's file; everything else is listed for a hand look.

  python -I tools/apply_ssasr_layout.py [--dry-run]
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'app', 'src')
FILES = ['renut_engine/gpu/d3d/hooks/device.cpp', 'renut_engine/gpu/d3d/d3d_native_state.cpp',
         'renut_engine/gpu/d3d/d3d_native.h', 'renut_engine/gpu/d3d/d3d.h', 'renut_engine/gpu/d3d/hooks/draw.cpp',
         'renut_engine/gpu/d3d/hooks/state.cpp', 'renut_engine/gpu/render/draw.h', 'renut_engine/gpu/render/draw.cpp',
         'renut_engine/gpu/d3d/hooks/resource.cpp', 'renut_engine/gpu/backend/queued.cpp']
GAME_VA = re.compile(r'\b(sub_8|0x8[23][0-9A-Fa-f]{6}\b)')  # ssasr-nx's game addresses, never Naughty Bear's
TAG = re.compile(r'ssasr-nx: (0x[0-9A-Fa-f]+|\d+)\s*->')


def hunks(path):
    cur = None
    for line in open(path, encoding='utf-8', errors='replace'):
        line = line.rstrip('\n')
        if line.startswith('@@'):
            if cur:
                yield cur
            cur = ([], [])
        elif cur is not None and line.startswith('-'):
            cur[0].append(line[1:])
        elif cur is not None and line.startswith('+'):
            cur[1].append(line[1:])
    if cur:
        yield cur


def main():
    dry = '--dry-run' in sys.argv
    applied, review = 0, []
    for rel in FILES:
        name = os.path.basename(rel)
        if name == 'draw.cpp':  # two of them: hooks/ and render/
            name = rel.split('/')[-2] + '_' + name
        diff = os.path.join(ROOT, 'out', 'tmp', 'ssasr', name + '.diff')
        path = os.path.join(SRC, rel)
        text = open(path, encoding='utf-8', newline='').read()
        for old, new in hunks(diff):
            if not any(TAG.search(l) for l in new):
                continue
            if len(old) != len(new):
                review.append((rel, 'not line for line', old, new))
                continue
            for o, n in zip(old, new):
                if o == n:
                    continue
                if GAME_VA.search(n):
                    review.append((rel, 'a game address: set by hand', [o], [n]))
                    continue
                if not TAG.search(n):
                    review.append((rel, 'untagged line in a tagged hunk', [o], [n]))
                    continue
                count = text.count(o + '\n') + text.count(o + '\r\n')
                if count != 1:
                    review.append((rel, f'old line found {count} times here', [o], [n]))
                    continue
                text = text.replace(o, n, 1)
                applied += 1
        if not dry:
            open(path, 'w', encoding='utf-8', newline='').write(text)
    out = os.path.join(ROOT, 'out', 'tmp', 'ssasr', 'review.txt')
    with open(out, 'w') as f:
        for rel, why, old, new in review:
            f.write(f'=== {rel}: {why}\n')
            f.writelines(f'- {l}\n' for l in old)
            f.writelines(f'+ {l}\n' for l in new)
    print(f'applied {applied} lines; {len(review)} for review in {out}')


if __name__ == '__main__':
    main()
