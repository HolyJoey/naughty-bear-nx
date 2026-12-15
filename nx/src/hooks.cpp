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
