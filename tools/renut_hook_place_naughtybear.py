#!/usr/bin/env python3
"""naughtybear (2026-12-19): the second pass after tools/renut_hook_remap_naughtybear.py. Hooks the first pass left
BANJO_RENUT_UNHOOKED_* (and those katamari-nx left so, at N&B's addresses or the base's placeholders) are placed from
the "Second pass" part of tools/renut_hook_map_naughtybear.txt, keyed by the name on their UNHOOKED line. A placed
line becomes BANJO_RENUT_<kind>(sub_<here>...) with a `// naughtybear:` note; a key not found is reported.

  python -I tools/renut_hook_place_naughtybear.py [--dry-run]
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HOOKS = os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'd3d', 'hooks')
LINE = re.compile(r'^(\s*)BANJO_RENUT_UNHOOKED_(HOOK|HOOK_SHARED|HOOK_RAW|HOOK_RAW_SHARED)\((sub_\w+)([,)])(.*)$')


def load():
    out, on = {}, False
    for line in open(os.path.join(ROOT, 'tools', 'renut_hook_map_naughtybear.txt')):
        if line.startswith('# Second pass'):
            on = True
            continue
        if not on or line.startswith('#') or not line.strip():
            continue
        key, addr, why = line.split(None, 2)
        out[key] = (addr, why.strip())
    return out


def main():
    dry = '--dry-run' in sys.argv
    place = load()
    done = set()
    for name in sorted(os.listdir(HOOKS)):
        if not name.endswith('.cpp'):
            continue
        path = os.path.join(HOOKS, name)
        text = open(path, encoding='utf-8', newline='').read()
        nl = '\r\n' if '\r\n' in text else '\n'
        lines = text.split(nl)
        for k, line in enumerate(lines):
            g = LINE.match(line)
            if not g or g.group(3) not in place:
                continue
            indent, kind, key, sep, rest = g.groups()
            addr, why = place[key]
            kind = {'HOOK_SHARED': 'HOOK', 'HOOK_RAW_SHARED': 'HOOK_RAW'}.get(kind, kind)
            rest = re.sub(r'\s*// (naughtybear|katamari-nx): not hooked.*$', '', rest)
            note = f'naughtybear: {key}, hand: {why}'
            if rest.rstrip().endswith('{'):
                rest = rest.rstrip() + f'  // {note}'
            else:
                rest = f'{rest}  // {note}'
            lines[k] = f'{indent}BANJO_RENUT_{kind}(sub_{addr}{sep}{rest}'
            done.add(key)
            print(f'{name:14s} {key} -> sub_{addr}')
        if not dry:
            open(path, 'w', encoding='utf-8', newline='').write(nl.join(lines))
    for key in sorted(set(place) - done):
        print('not found:', key)


if __name__ == '__main__':
    main()
