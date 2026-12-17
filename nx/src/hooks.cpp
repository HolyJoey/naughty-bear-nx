// Game functions that the port changes. The recompiled ones are weak, so these take their place.

#include "generated/default/naughtybear_init.h"

#include <rex/ppc/hook.h>

#include <chrono>
#include <thread>

extern "C" REX_FUNC(__imp__sub_82F26A18);
extern "C" REX_FUNC(__imp__sub_82B63988);
extern "C" REX_FUNC(__imp__sub_829DF6C0);
extern "C" REX_FUNC(__imp__sub_8259BD38);

// In the port's menu (port_menu.cpp), for its "Xbox LIVE messages" setting
extern "C" void nxOnUnpacked(uint8_t* data, uint32_t size, uint32_t before);
extern "C" void nxOnTextKey(const uint8_t* text);
extern "C" void nxOnPromptClosed();

// One turn of Direct3D's wait for the GPU. It spins for about 500 cycles on a hardware thread of its own; here that would
// keep one of three cores from the threads it waits for.
REX_HOOK_RAW(sub_82F26A18) {
    std::this_thread::sleep_for(std::chrono::microseconds(50));
    __imp__sub_82F26A18(ctx, base);
}

// Unpacks one piece of a game package (r4 bytes) to where the pointer at r6 points, and moves that pointer on. Afterwards
// the port looks at the piece: see nxOnUnpacked.
REX_HOOK_RAW(sub_82B63988) {
    const uint32_t size = ctx.r4.u32;
    const uint32_t where = ctx.r6.u32;
    const uint32_t start = __builtin_bswap32(*reinterpret_cast<const uint32_t*>(base + where));
    __imp__sub_82B63988(ctx, base);
    thread_local uint32_t last_end = 0; // a piece that follows the last one belongs to the same package
    const uint32_t before = start == last_end ? 256 : 0;
    last_end = start + size;
    nxOnUnpacked(base + start, size, before);
}

// Gives the text to show for a UI string: "$$key" becomes the text of that key in the player's language. Called when a
// screen or prompt puts up its texts; the port watches for the Xbox LIVE prompt (see nxOnTextKey).
REX_HOOK_RAW(sub_829DF6C0) {
    if (ctx.r5.u32) nxOnTextKey(base + ctx.r5.u32);
    __imp__sub_829DF6C0(ctx, base);
}

// The scripts' PopUserPrompt: a prompt has been answered and is going away
REX_HOOK_RAW(sub_8259BD38) {
    nxOnPromptClosed();
    __imp__sub_8259BD38(ctx, base);
}

// Half-size 3D (gpu.xenos.half_size_scene): marks the game's 720p 1x surfaces, except the back buffer, with bit 12 of
// the RB_COLOR_INFO / RB_DEPTH_INFO word they keep at +28, which the GPU ignores. Direct3D copies that word into the
// registers when the surface is set, so the mark reaches the runtime in order with the draws. The back buffer is at
// the scene's EDRAM place too, and is told apart as render target 0 of the last resolve before a swap (into the
// front buffer). Map of these functions: nx/renderer/xdk-d3d.md
extern "C" REX_FUNC(__imp__sub_82F2A030);
extern "C" REX_FUNC(__imp__sub_82F2A380);
extern "C" REX_FUNC(__imp__sub_82F398F0);
extern "C" REX_FUNC(__imp__sub_82F33AE8);

namespace {
uint32_t g_back_buffer, g_last_resolve_target;

uint32_t LoadBe(uint8_t* base, uint32_t address) {
    return __builtin_bswap32(*reinterpret_cast<uint32_t*>(base + address));
}

void MarkScene(uint8_t* base, uint32_t surface, bool depth) {
    if (!surface) {
        return;
    }
    const uint32_t surface_info = LoadBe(base, surface + 24);  // RB_SURFACE_INFO: pitch 1360 for 1280 wide, 1x
    const bool hd = (surface_info & 0x3FFF) == 1360 && !((surface_info >> 16) & 3);
    const bool mark = hd && (depth || surface != g_back_buffer);
    const uint32_t info = LoadBe(base, surface + 28);
    const uint32_t marked = mark ? info | 0x1000 : info & ~0x1000u;
    if (marked != info) {
        *reinterpret_cast<uint32_t*>(base + surface + 28) = __builtin_bswap32(marked);
    }
}
}  // namespace

// D3DDevice_SetRenderTarget(device, index, surface)
REX_HOOK_RAW(sub_82F2A030) {
    MarkScene(base, ctx.r5.u32, false);
    __imp__sub_82F2A030(ctx, base);
}

// D3DDevice_SetDepthStencilSurface(device, surface)
REX_HOOK_RAW(sub_82F2A380) {
    MarkScene(base, ctx.r4.u32, true);
    __imp__sub_82F2A380(ctx, base);
}

// D3DDevice_Resolve(device, flags, ...): render target 0 is at device + 0x3148
REX_HOOK_RAW(sub_82F398F0) {
    g_last_resolve_target = LoadBe(base, ctx.r3.u32 + 0x3148);
    __imp__sub_82F398F0(ctx, base);
}

// The swap (writes the front buffer's address into the ring)
REX_HOOK_RAW(sub_82F33AE8) {
    if (g_last_resolve_target) {
        g_back_buffer = g_last_resolve_target;
    }
    __imp__sub_82F33AE8(ctx, base);
}
