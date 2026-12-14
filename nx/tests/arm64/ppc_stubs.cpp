// What recompiled code needs from the runtime, as far as the instruction tests go.
#include <rex/ppc/context.h>
#include <rex/ppc/mmio.h>
#include <rex/ppc/recompiled_code.h>
#include <cstdio>
#include <cstdlib>

namespace rex::ppc {
namespace detail {
MMIORecipient mmio_slots[2]{{nullptr, [](void*, u32) { return 0u; }, [](void*, u32, u32) {}},
                            {nullptr, [](void*, u32) { return 0u; }, [](void*, u32, u32) {}}};
}
u32 MMIOLoad32(u32) { return 0; }
void MMIOStore32(u32, u32) {}
void Trap(PPCContext&, u8*, u16) {}
PPCFunc* ResolveFunction(u32 address) {
    std::printf("no function at %08X\n", address);
    std::abort();
}
} // namespace rex::ppc
