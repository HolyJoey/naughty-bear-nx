#!/usr/bin/env python3
"""naughtybear (2026-12-19): the facts of generated functions that survive an XDK change, for placing hooks by hand.

For each function: its instruction count, what it calls (bl targets with their sizes, imports by name), who calls it
(how many callers, the first few), and the large displacements its loads and stores use (device fields, 0x100 and up).
With --size N it lists the functions of --lo..--hi within 20 % of N instructions instead.

  python -I tools/fn_facts.py ADDR [ADDR ...]
  python -I tools/fn_facts.py --size 217 [--lo 82F20000 --hi 82F50000] [--imports VdSwap]
"""
import argparse
import glob
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEF = re.compile(r'^(?:DEFINE_REX_FUNC|PPC_FUNC_IMPL)\(\s*__imp__sub_([0-9A-F]{8})\)|^DEFINE_REX_FUNC\(sub_([0-9A-F]{8})\)')
INSN = re.compile(r'^\t// ([a-z][a-z0-9.]*)\s*(.*)$')
IMP = re.compile(r'__imp__([A-Za-z][A-Za-z0-9_]+)\(')


def load(gen):
    funcs = {}
    for path in glob.glob(os.path.join(gen, '*_recomp.*.cpp')):
        cur = None
        for line in open(path, encoding='utf-8', errors='replace'):
            m = DEF.match(line)
            if m:
                cur = int(m.group(1) or m.group(2), 16)
                funcs[cur] = {'n': 0, 'bl': [], 'imp': set(), 'disp': set(), 'b': []}
                continue
            if cur is None:
                continue
            if line.startswith('}'):
                cur = None
                continue
            m = INSN.match(line)
            if m:
                f = funcs[cur]
                f['n'] += 1
                op, args = m.groups()
                if op == 'bl':
                    f['bl'].append(int(args, 16))
                elif op == 'b' and args.startswith('0x'):
                    f['b'].append(int(args, 16))
                d = re.search(r'(-?\d+)\(r(\d+)\)', args)
                if d and int(d.group(2)) != 1 and abs(int(d.group(1))) >= 0x100 and op[0] in 'ls':
                    f['disp'].add(f'{op} {int(d.group(1)):#x}')
                continue
            for im in IMP.findall(line):
                if not im.startswith('sub_'):
                    funcs[cur]['imp'].add(im)
    callers = {}
    for a, f in funcs.items():
        for t in f['bl'] + f['b']:
            callers.setdefault(t, set()).add(a)
    return funcs, callers


def show(a, funcs, callers):
    f = funcs.get(a)
    if not f:
        print(f'{a:08X}: no such function')
        return
    bl = ', '.join(f'{t:08X}({funcs[t]["n"] if t in funcs else "?"})' for t in dict.fromkeys(f['bl']))
    cs = sorted(callers.get(a, ()))
    print(f'{a:08X} {f["n"]} insns; calls {bl or "-"}; tail {",".join(f"{t:08X}" for t in f["b"] if t not in range(a, a + 4 * f["n"])) or "-"}')
    print(f'   imports {",".join(sorted(f["imp"])) or "-"}; {len(cs)} callers {" ".join(f"{c:08X}" for c in cs[:8])}')
    if f['disp']:
        print(f'   fields {" ".join(sorted(f["disp"])[:24])}')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('addr', nargs='*')
    ap.add_argument('--size', type=int)
    ap.add_argument('--lo', default='82F20000')
    ap.add_argument('--hi', default='82F50000')
    ap.add_argument('--imports')
    ap.add_argument('--gen', default=os.path.join(ROOT, 'app', 'generated'))
    a = ap.parse_args()
    funcs, callers = load(a.gen)
    if a.size:
        lo, hi = int(a.lo, 16), int(a.hi, 16)
        for ad in sorted(funcs):
            n = funcs[ad]['n']
            if lo <= ad < hi and 0.8 * a.size <= n <= 1.25 * a.size and (not a.imports or a.imports in funcs[ad]['imp']):
                show(ad, funcs, callers)
    for s in a.addr:
        show(int(s, 16), funcs, callers)


if __name__ == '__main__':
    main()
