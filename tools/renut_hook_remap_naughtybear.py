#!/usr/bin/env python3
"""naughtybear (2026-12-19): moves Renut's hook table (app/src/renut_engine/gpu/d3d/hooks/*.cpp, at Beautiful Katamari's
addresses) to Naughty Bear's functions, from out/renut_map/naughtybear_map.txt (tools/renut_hook_map_naughtybear.py: the
hand map, the state tables, the signature leads). A hook the map places becomes BANJO_RENUT_HOOK(sub_<here>, ...) with a
`// naughtybear:` note; one it does not becomes BANJO_RENUT_UNHOOKED_* (compiled, registered nowhere), with the reason.
The form of tools/renut_hook_remap_katamari.py. One run per hook state of the tree: it reads Katamari's addresses.

  python -I tools/renut_hook_remap_naughtybear.py [--dry-run]
"""
import argparse
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOOKS = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'd3d', 'hooks')
LINE = re.compile(r'^(\s*)BANJO_RENUT_(HOOK|HOOK_SHARED|HOOK_RAW|HOOK_RAW_SHARED)\((sub_[0-9A-F]{8})([,)])(.*)$')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dry-run', action='store_true')
    a = ap.parse_args()
    m = {}
    for line in open(os.path.join(ROOT, 'out', 'renut_map', 'naughtybear_map.txt')):
        p = line.split(None, 3)
        m[p[0]] = (None if p[1] == '-' else f'sub_{p[1]}', p[2], p[3].strip())
    counts, report = {}, []
    for name in sorted(os.listdir(HOOKS)):
        if not name.endswith('.cpp'):
            continue
        path = os.path.join(HOOKS, name)
        text = open(path, encoding='utf-8', newline='').read()
        nl = '\r\n' if '\r\n' in text else '\n'
        lines = text.split(nl)
        for k, line in enumerate(lines):
            g = LINE.match(line)
            if not g:
                continue
            indent, kind, kat, sep, rest = g.groups()
            target, how, why = m.get(kat, (None, 'none', 'not in the map'))
            why = why.split(': ', 1)[-1]
            rest = re.sub(r'\s*// katamari-nx:.*$', '', rest)
            if target:
                kind = {'HOOK_SHARED': 'HOOK', 'HOOK_RAW_SHARED': 'HOOK_RAW'}.get(kind, kind)
                new = f'{indent}BANJO_RENUT_{kind}({target}{sep}{rest}  // naughtybear: Katamari {kat}, {how}: {why}'
            else:
                new = f'{indent}BANJO_RENUT_UNHOOKED_{kind}({kat}{sep}{rest}  // naughtybear: not hooked ({how}: {why})'
            counts[how] = counts.get(how, 0) + 1
            report.append(f'{name:14s} {kat} -> {target or "-":12s} {how}')
            lines[k] = new
        if not a.dry_run:
            open(path, 'w', encoding='utf-8', newline='').write(nl.join(lines))
    open(os.path.join(ROOT, 'out', 'renut_map', 'remap_report.txt'), 'w').write('\n'.join(report) + '\n')
    print(counts)


if __name__ == '__main__':
    main()
