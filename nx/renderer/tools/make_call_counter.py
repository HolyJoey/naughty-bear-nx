#!/usr/bin/env python3
"""Writes a C++ file that counts calls of game functions, for the static PC build.

    make_call_counter.py OUT.cpp [--range 82F20000-82F50000] [ADDR ...]

Every function of the recompiled game in the range (and every ADDR given) gets a hook that counts its calls and keeps
the arguments of its first call. Every 5 seconds the counts of that period go to stderr as
"D3DTRACE <addr> <calls> first args r3..r8". In the 4th period the first 64 bytes of each function's code go to
work/tmp/call_counter_bytes.txt. Build with:

    cmake -S nx -B work/build-static -DNB_EXTRA_SOURCES=$PWD/OUT.cpp
"""
import argparse
import glob
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
# Functions a hook can't wrap (the recompiler gives them no __imp__ symbol).
SKIP = {"82F26A18"}


def game_functions(lo, hi):
    found = set()
    for path in glob.glob(os.path.join(ROOT, "pc/generated/default/naughtybear_recomp.*.cpp")):
        with open(path, errors="ignore") as f:
            for line in f:
                m = re.match(r"DEFINE_REX_FUNC\(sub_([0-9A-F]{8})\)", line)
                if m and lo <= int(m.group(1), 16) < hi:
                    found.add(m.group(1))
    return found


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--range", default="82F20000-82F50000")
    ap.add_argument("addrs", nargs="*")
    a = ap.parse_args()
    lo, hi = (int(x, 16) for x in a.range.split("-"))
    funcs = sorted((game_functions(lo, hi) | {x.upper() for x in a.addrs}) - SKIP)
    bytes_file = os.path.join(ROOT, "work/tmp/call_counter_bytes.txt")
    out = [
        "// Made by nx/renderer/tools/make_call_counter.py: counts calls of game functions",
        '#include "generated/default/naughtybear_init.h"',
        "#include <rex/ppc/hook.h>",
        "#include <algorithm>",
        "#include <atomic>",
        "#include <chrono>",
        "#include <cstdio>",
        "#include <thread>",
        "#include <vector>",
        f"static constexpr unsigned kCount = {len(funcs)};",
        "static const unsigned kAddr[kCount] = {" + ",".join("0x" + x for x in funcs) + "};",
        "static std::atomic<unsigned> g_calls[kCount];",
        "static uint32_t g_args[kCount][6];",
        "static uint8_t* g_base;",
        "static void Note(unsigned i, const PPCContext& ctx, uint8_t* base) {",
        "  g_base = base;",
        "  if (g_calls[i].fetch_add(1, std::memory_order_relaxed) == 0) {",
        "    const uint32_t a[6] = {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32};",
        "    std::copy(a, a + 6, g_args[i]);",
        "  }",
        "}",
        "static void DumpBytes() {",
        f'  FILE* f = fopen("{bytes_file}", "w");',
        "  if (!f) return;",
        "  for (unsigned i = 0; i < kCount; ++i) {",
        '    fprintf(f, "%08X ", kAddr[i]);',
        '    for (int k = 0; k < 64; ++k) fprintf(f, "%02X", g_base[kAddr[i] + k]);',
        '    fprintf(f, "\\n");',
        "  }",
        "  fclose(f);",
        "}",
        "static void Report() {",
        "  static unsigned last[kCount];",
        "  for (int round = 0;; ++round) {",
        "    std::this_thread::sleep_for(std::chrono::seconds(5));",
        "    if (round == 3 && g_base) DumpBytes();",
        "    std::vector<std::pair<unsigned, unsigned>> d;",
        "    for (unsigned i = 0; i < kCount; ++i) {",
        "      const unsigned c = g_calls[i].load();",
        "      if (c != last[i]) d.push_back({c - last[i], i});",
        "      last[i] = c;",
        "    }",
        "    std::sort(d.rbegin(), d.rend());",
        '    fprintf(stderr, "D3DTRACE round %d\\n", round);',
        "    for (auto [n, i] : d)",
        '      fprintf(stderr, "D3DTRACE %08X %7u  first args %08X %08X %08X %08X %08X %08X\\n", kAddr[i], n,',
        "              g_args[i][0], g_args[i][1], g_args[i][2], g_args[i][3], g_args[i][4], g_args[i][5]);",
        "  }",
        "}",
        "static struct Start { Start() { std::thread(Report).detach(); } } g_start;",
    ]
    for i, x in enumerate(funcs):
        out.append(f'extern "C" REX_FUNC(__imp__sub_{x});')
        out.append(f"REX_HOOK_RAW(sub_{x}) {{ Note({i}, ctx, base); __imp__sub_{x}(ctx, base); }}")
    with open(a.out, "w") as f:
        f.write("\n".join(out) + "\n")
    print(f"{len(funcs)} functions")


if __name__ == "__main__":
    main()
