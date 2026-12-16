// Frame graph logger for the static PC build (add with NB_EXTRA_SOURCES): NB_FG_FRAME=<n> logs that frame's render
// targets, depth, resolves, draw counts and swap. Map of the functions: nx/renderer/xdk-d3d.md
#include "generated/default/naughtybear_init.h"
#include <rex/ppc/hook.h>
#include <cstdio>
#include <cstdlib>
static unsigned g_frame, g_want = ~0u, g_draws;
static bool On() { return g_frame == g_want; }
static uint32_t W(uint8_t* base, uint32_t a) { return __builtin_bswap32(*reinterpret_cast<uint32_t*>(base + a)); }
static void Flush() { if (On() && g_draws) fprintf(stderr, "FG   %u draws\n", g_draws); g_draws = 0; }
static void Obj(const char* what, uint8_t* base, uint32_t o, int words) {
  fprintf(stderr, " %s %08X", what, o);
  if (o) { fprintf(stderr, " ["); for (int i = 0; i < words; ++i) fprintf(stderr, "%s%08X", i ? " " : "", W(base, o + 4 * i)); fprintf(stderr, "]"); }
}
static struct Init { Init() { if (const char* f = getenv("NB_FG_FRAME")) g_want = atoi(f); } } g_init;
#define WRAP(addr) extern "C" REX_FUNC(__imp__sub_##addr); REX_HOOK_RAW(sub_##addr)
WRAP(82F33AE8) { Flush(); if (On()) fprintf(stderr, "FG SWAP frame %u\n", g_frame); ++g_frame; __imp__sub_82F33AE8(ctx, base); }
WRAP(82F2A030) { if (On()) { Flush(); fprintf(stderr, "FG RT%u", ctx.r4.u32); Obj("surface", base, ctx.r5.u32, 12); fprintf(stderr, "\n"); } __imp__sub_82F2A030(ctx, base); }
WRAP(82F2A380) { if (On()) { Flush(); fprintf(stderr, "FG DEPTH"); Obj("surface", base, ctx.r4.u32, 12); fprintf(stderr, "\n"); } __imp__sub_82F2A380(ctx, base); }
WRAP(82F398F0) {
  if (On()) {
    Flush(); fprintf(stderr, "FG RESOLVE flags %08X", ctx.r4.u32);
    if (ctx.r5.u32) fprintf(stderr, " rect %d,%d-%d,%d", W(base, ctx.r5.u32), W(base, ctx.r5.u32 + 4), W(base, ctx.r5.u32 + 8), W(base, ctx.r5.u32 + 12));
    Obj("dest", base, ctx.r6.u32, 13);
    if (ctx.r7.u32) fprintf(stderr, " point %d,%d", W(base, ctx.r7.u32), W(base, ctx.r7.u32 + 4));
    fprintf(stderr, " level %u slice %u\n", ctx.r8.u32, ctx.r9.u32);
  }
  __imp__sub_82F398F0(ctx, base);
}
WRAP(82F38D78) { ++g_draws; __imp__sub_82F38D78(ctx, base); }
WRAP(82F383D0) { ++g_draws; __imp__sub_82F383D0(ctx, base); }
WRAP(82F388E8) { ++g_draws; __imp__sub_82F388E8(ctx, base); }
