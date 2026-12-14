// Game functions that the port changes. The recompiled ones are weak, so these take their place.

#include "generated/default/naughtybear_init.h"

#include <rex/ppc/hook.h>

#include <chrono>
#include <thread>

extern "C" REX_FUNC(__imp__sub_82F26A18);

// One turn of Direct3D's wait for the GPU. It spins for about 500 cycles on a hardware thread of its own; here that would
// keep one of three cores from the threads it waits for.
REX_HOOK_RAW(sub_82F26A18) {
    std::this_thread::sleep_for(std::chrono::microseconds(50));
    __imp__sub_82F26A18(ctx, base);
}
