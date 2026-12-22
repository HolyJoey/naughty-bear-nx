// Game-code idea 267 (rex/ppc/fixed_ctx.h): from here to fixed_ctx_off.h `ctx` is the guest registers in x27, and the functions' own first
// argument has another name. Included by the generated code (tools/fixed_ctx.py), again and again: no #pragma once.
//
// Not with Clang (naughty-bear-nx, 2026-12-22): it reads x27 anew at every use and takes each for another pointer, so it knows nothing of
// a value it wrote a line before. lfs / stfs copies then went through a double and back, and with the flush mode on (REX_FPCR_ONE_MODE) a
// small whole number copied that way became 0 (sub_831B5958: the game's own shader compiler made other shaders, a black screen). With
// Clang `ctx` stays the function's argument, as on the PC; x27 is still reserved and holds the same address.
#include <rex/ppc/fixed_ctx.h>
#if defined(REX_FIXED_CTX) && !defined(__clang__)
#undef REX_CTX_NAME
#define REX_CTX_NAME rex_ctx_arg
#define ctx (*rex_ctx_reg)
#if defined(RENUT_FIXED_CTX_CHECK)
#undef REX_FUNC_PROLOGUE
#define REX_FUNC_PROLOGUE() REX_CTX_CHECK(REX_CTX_NAME)
#endif
#endif
