#!/usr/bin/env python3
"""naughtybear (2026-12-19): places Renut's hooks in a game whose XDK no signature table covers, by link order.

The XDK links its Direct3D library in the same order in every game, so the hooked functions of a reference table
(tools/xdk_*_renut_sigs.json: name, address and instruction count of each bound hook) come in the same order in this game.
Anchors are the table's leads (tools/xdk_sigmatch.py find) that keep that order (the longest increasing run of them);
between two anchors, the reference's hooks are aligned to this game's functions in the same address window by size
(dynamic programming, the score of a pair the ratio of the smaller instruction count to the larger, gaps on this
game's side free, since it also holds the functions nobody hooks). Every placement is a candidate: the output says how
sure it is (anchor, the size ratio, the window's crowding) and each one is read by hand before it is bound.

  python -I tools/hook_align_order.py --gen app/generated --table tools/xdk_2.0.5632_renut_sigs.json \
      --leads out/renut_map/leads_5632_renut.txt [--leads ...] --lo 82F20000 --hi 82F50000 > out/renut_map/align.txt
"""
import argparse
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import xdk_sigmatch  # noqa: E402


def lis(pairs):
    """Longest run of (ref address, game address) pairs increasing in both."""
    pairs = sorted(pairs)
    best, prev = [], []
    for i, (_, g) in enumerate(pairs):
        best.append(1)
        prev.append(-1)
        for j in range(i):
            if pairs[j][1] < g and best[j] + 1 > best[i]:
                best[i], prev[i] = best[j] + 1, j
    if not pairs:
        return []
    i = max(range(len(pairs)), key=lambda k: best[k])
    out = []
    while i >= 0:
        out.append(pairs[i])
        i = prev[i]
    return out[::-1]


def align(refs, games):
    """refs: [(name, n)], games: [(addr, n)]: each ref to a game function in order, maximising the summed size ratio."""
    R, G = len(refs), len(games)
    NEG = -1e9
    # score[i][j]: best for refs[:i] within games[:j]
    score = [[0.0] * (G + 1)] + [[NEG] * (G + 1) for _ in range(R)]
    take = [[False] * (G + 1) for _ in range(R + 1)]
    for i in range(1, R + 1):
        rn = refs[i - 1][1]
        for j in range(1, G + 1):
            skip = score[i][j - 1]
            gn = games[j - 1][1]
            pair = score[i - 1][j - 1] + min(rn, gn) / max(rn, gn) if score[i - 1][j - 1] > NEG else NEG
            if pair >= skip:
                score[i][j], take[i][j] = pair, True
            else:
                score[i][j] = skip
    out = {}
    i, j = R, G
    while i > 0 and j > 0:
        if take[i][j]:
            out[refs[i - 1][0]] = games[j - 1]
            i, j = i - 1, j - 1
        else:
            j -= 1
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--gen', required=True)
    ap.add_argument('--table', required=True)
    ap.add_argument('--leads', action='append', default=[])
    ap.add_argument('--lo', required=True)
    ap.add_argument('--hi', required=True)
    a = ap.parse_args()
    lo, hi = int(a.lo, 16), int(a.hi, 16)
    table = json.load(open(a.table))
    refs = sorted((int(e['address'], 16), name, e['instructions']) for name, e in table.items())
    sizes = xdk_sigmatch.sizes(a.gen)
    games = sorted((ad, n) for ad, n in sizes.items() if lo <= ad < hi)
    gsize = dict(games)
    votes = {}
    for path in a.leads:
        for line in open(path):
            m = re.match(r'(\S+)\s+([0-9A-F]{8})\s', line)
            if m:
                votes.setdefault(m.group(1), set()).add(int(m.group(2), 16))
    ref_addr = {name: ad for ad, name, _ in refs}
    pairs = [(ref_addr[n], next(iter(v))) for n, v in votes.items()
             if n in ref_addr and len(v) == 1 and lo <= next(iter(v)) < hi]
    anchors = lis(pairs)
    anchor_of = {r: g for r, g in anchors}
    print(f'# {len(refs)} reference hooks, {len(games)} functions in {a.lo}-{a.hi}, {len(pairs)} single leads in range, '
          f'{len(anchors)} kept as anchors (in order)')
    bounds = [(0, lo)] + anchors + [(1 << 32, hi)]
    for (r0, g0), (r1, g1) in zip(bounds, bounds[1:]):
        if r0 in anchor_of:
            name = next(n for ad, n, _ in refs if ad == r0)
            rn = next(c for ad, _, c in refs if ad == r0)
            print(f'{name:48s} {g0:08X}  anchor  ref {rn} here {gsize.get(g0)}')
        between = [(n, c) for ad, n, c in refs if r0 < ad < r1]
        window = [(ad, n) for ad, n in games if g0 < ad < g1]
        if not between:
            continue
        got = align(between, window)
        for n, c in between:
            if n in got:
                ad, gn = got[n]
                print(f'{n:48s} {ad:08X}  order   ref {c} here {gn}  ratio {min(c, gn) / max(c, gn):.2f}  '
                      f'window {len(between)}/{len(window)}')
            else:
                print(f'{n:48s} -         none    ref {c}  window {len(between)}/{len(window)}')


if __name__ == '__main__':
    main()
