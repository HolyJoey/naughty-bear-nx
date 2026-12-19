#!/usr/bin/env python3
"""naughtybear (2026-12-19): where each of Renut's hooks goes in Naughty Bear (XDK 2.0.9328), with the evidence.

Renut's hooks (app/src/renut_engine/gpu/d3d/hooks/*.cpp) are bound at Beautiful Katamari's addresses (XDK 2.0.5632). This
writes out/renut_map/naughtybear_map.txt: `<Katamari sub> <Naughty Bear address or -> <how sure> <evidence>`, from, in order:
  1. tools/renut_hook_map_naughtybear.txt, written by hand (wins over everything);
  2. the state tables: the render state table at 0x8330C790 (101 records of {getter, setter, default}, 12 bytes; indices
     0-9 share one stub pair, as Katamari's) and the sampler state table at 0x8330CC50 (20 records), found by scanning the
     image for runs of such records into the Direct3D library (0x82F20000-0x82F50000): SetRenderStateHook<i> and its
     getter take record i;
  3. the signature leads (tools/xdk_sigmatch.py find with the base's three tables, out/renut_map/leads_*.txt) inside the
     library, kept when every table that has one agrees and the instruction counts are within 25 %.
What is left is listed as `-` with Katamari's instruction count, for the hand map.

  python -I tools/renut_hook_map_naughtybear.py
"""
import glob
import json
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import xdk_sigmatch  # noqa: E402

HOOKS = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'd3d', 'hooks')
LINE = re.compile(r'^\s*BANJO_RENUT_(?:HOOK|HOOK_SHARED|HOOK_RAW|HOOK_RAW_SHARED)\((sub_[0-9A-F]{8}),\s*([^)]*?)\);\s*//\s*(\S+)')
BASE = 0x82000000
RENDER, RENDER_N = 0x8330C790, 101
SAMPLER, SAMPLER_N = 0x8330CC50, 20
LO, HI = 0x82F20000, 0x82F50000


def table(img, addr, n):
    w = struct.unpack_from('>%dI' % (3 * n), img, addr - BASE)
    return [(w[3 * i], w[3 * i + 1]) for i in range(n)]


def main():
    img = open(os.path.join(ROOT, 'out', 'renut_image.bin'), 'rb').read()
    render, sampler = table(img, RENDER, RENDER_N), table(img, SAMPLER, SAMPLER_N)
    sizes = xdk_sigmatch.sizes(os.path.join(ROOT, 'app', 'generated'))
    kat = json.load(open(os.path.join(ROOT, 'tools', 'xdk_2.0.5632_renut_sigs.json')))
    kat_n = {int(e['address'], 16): e['instructions'] for e in kat.values()}
    leads = {}
    for path in glob.glob(os.path.join(ROOT, 'out', 'renut_map', 'leads_*.txt')):
        for line in open(path):
            m = re.match(r'(\S+)\s+([0-9A-F]{8})\s', line)
            if m:
                leads.setdefault(m.group(1), set()).add(int(m.group(2), 16))
    hand = {}
    hand_path = os.path.join(ROOT, 'tools', 'renut_hook_map_naughtybear.txt')
    if os.path.exists(hand_path):
        for line in open(hand_path, encoding='utf-8'):
            if line.strip() and not line.startswith('#'):
                k, nb, why = line.split(None, 2)
                hand[k] = (nb, why.strip())
    out, counts = [], {}
    for path in sorted(glob.glob(os.path.join(HOOKS, '*.cpp'))):
        for line in open(path, encoding='utf-8'):
            m = LINE.match(line)
            if not m:
                continue
            sub, handler, name = m.groups()
            ka = int(sub[4:], 16)
            kn = kat_n.get(ka)
            st = re.match(r'(Set|Get)(Render|Sampler)StateHook<(\d+)>', handler.strip())
            if sub in hand:
                nb, why = hand[sub]
                kind, ev = 'hand', why
            elif st:
                i = int(st.group(3))
                tab = render if st.group(2) == 'Render' else sampler
                g, s = tab[i]
                a = s if st.group(1) == 'Set' else g
                nb = f'{a:08X}'
                kind = 'table'
                ev = f'{st.group(2).lower()} state {i} {st.group(1).lower()}ter, record {i} of the table at ' \
                     f'{RENDER if st.group(2) == "Render" else SAMPLER:08X}'
                if not LO <= a < HI:
                    nb, kind, ev = '-', 'stub', ev + f': {a:08X} is the shared stub'
            elif name in leads and len(leads[name]) == 1 and LO <= next(iter(leads[name])) < HI:
                a = next(iter(leads[name]))
                n = sizes.get(a)
                if kn and n and min(kn, n) / max(kn, n) >= 0.75:
                    nb, kind = f'{a:08X}', 'lead'
                    ev = f'xdk_sigmatch lead, every table agrees; {n} instructions, Katamari {kn}'
                else:
                    nb, kind = '-', 'todo'
                    ev = f'lead {a:08X} with {n} instructions against Katamari {kn}: read by hand'
            else:
                nb, kind, ev = '-', 'todo', f'Katamari {kn} instructions'
            counts[kind] = counts.get(kind, 0) + 1
            out.append(f'{sub} {nb:8s} {kind:5s} {name}: {ev}')
    dst = os.path.join(ROOT, 'out', 'renut_map', 'naughtybear_map.txt')
    with open(dst, 'w') as f:
        f.write('\n'.join(out) + '\n')
    claimed = {}
    for l in out:
        p = l.split()
        if p[1] != '-':
            claimed.setdefault(p[1], []).append(p[0])
    dup = {a: s for a, s in claimed.items() if len(s) > 1}
    print(counts, f'{len(dup)} addresses claimed twice' + (': ' + ', '.join(dup) if dup else ''))


if __name__ == '__main__':
    main()
