#!/usr/bin/env python3
"""naughtybear: the absolute data addresses a function forms (lis rX,hi then addi/lwz/stw/lhz/... rY,lo(rX)), read from
the code generator's image dump (out/renut_image.bin, loaded at 0x82000000).
  python -I tools/ppc_abs_refs.py <hex start> <insn count> [...]"""
import struct, sys
img = open('out/renut_image.bin', 'rb').read()
BASE = 0x82000000
OPS = {14: 'addi', 32: 'lwz', 36: 'stw', 34: 'lbz', 38: 'stb', 40: 'lhz', 44: 'sth', 48: 'lfs', 52: 'stfs', 58: 'ld', 62: 'std', 24: 'ori'}
args = sys.argv[1:]
for i in range(0, len(args), 2):
    start, n = int(args[i], 16), int(args[i + 1])
    hi = {}
    out = []
    for k in range(n):
        a = start + 4 * k
        w = struct.unpack('>I', img[a - BASE:a - BASE + 4])[0]
        op, rt, ra, imm = w >> 26, (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF
        if op == 15 and ra == 0:  # lis
            hi[rt] = imm << 16
            continue
        if op in OPS:
            base = ra if op != 24 else rt
            src = (w >> 21) & 31 if op == 24 else ra
            if src in hi:
                lo = imm if op == 24 else (imm - 0x10000 if imm & 0x8000 else imm)
                out.append(f'{a:08X} {OPS[op]} {(hi[src] + lo) & 0xFFFFFFFF:08X}')
    print(f'{start:08X}:', *out, sep='\n  ')
