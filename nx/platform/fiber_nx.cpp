// Fibers: threads of the game that switch between each other by themselves, each with its own stack.

#include <rex/platform/thread.h>

#include <cstdlib>

namespace rex::platform {

namespace {

struct Registers {
    u64 x19_x30[12];
    u64 sp;
    u64 fpcr;
    u64 d8_d15[8];
};

struct SwitchFiber : Fiber {
    Registers registers{};
    void* stack = nullptr;
    void (*entry)(void*) = nullptr;
    void* argument = nullptr;
};

thread_local SwitchFiber* t_current = nullptr;

// Saves what a function must preserve, and loads the same of the other fiber. Returns on the other fiber.
extern "C" void nxSwitchFiber(Registers* from, const Registers* to);
asm(R"(
    .section .text.nxSwitchFiber, "ax", %progbits
    .global nxSwitchFiber
    .type nxSwitchFiber, %function
    .align 4
nxSwitchFiber:
    stp  x19, x20, [x0, #0x00]
    stp  x21, x22, [x0, #0x10]
    stp  x23, x24, [x0, #0x20]
    stp  x25, x26, [x0, #0x30]
    stp  x27, x28, [x0, #0x40]
    stp  x29, x30, [x0, #0x50]
    mov  x2, sp
    mrs  x3, fpcr
    stp  x2, x3, [x0, #0x60]
    stp  d8, d9, [x0, #0x70]
    stp  d10, d11, [x0, #0x80]
    stp  d12, d13, [x0, #0x90]
    stp  d14, d15, [x0, #0xA0]
    ldp  x19, x20, [x1, #0x00]
    ldp  x21, x22, [x1, #0x10]
    ldp  x23, x24, [x1, #0x20]
    ldp  x25, x26, [x1, #0x30]
    ldp  x27, x28, [x1, #0x40]
    ldp  x29, x30, [x1, #0x50]
    ldp  x2, x3, [x1, #0x60]
    mov  sp, x2
    msr  fpcr, x3
    ldp  d8, d9, [x1, #0x70]
    ldp  d10, d11, [x1, #0x80]
    ldp  d12, d13, [x1, #0x90]
    ldp  d14, d15, [x1, #0xA0]
    ret
)");

[[noreturn]] void FiberMain() {
    t_current->entry(t_current->argument);
    std::abort(); // the entry of a fiber never returns
}

} // namespace

Fiber* Fiber::GetCurrent() {
    return t_current;
}

Fiber* Fiber::ConvertCurrentThread() {
    t_current = new SwitchFiber;
    return t_current;
}

Fiber* Fiber::Create(size_t stack_size, void (*entry)(void*), void* arg) {
    stack_size = (stack_size + 0xFFF) & ~size_t{0xFFF};
    void* stack = aligned_alloc(0x1000, stack_size);
    if (!stack) return nullptr;
    auto* fiber = new SwitchFiber;
    fiber->stack = stack;
    fiber->entry = entry;
    fiber->argument = arg;
    fiber->registers.sp = reinterpret_cast<u64>(stack) + stack_size;
    fiber->registers.x19_x30[11] = reinterpret_cast<u64>(&FiberMain);
    asm volatile("mrs %0, fpcr" : "=r"(fiber->registers.fpcr));
    return fiber;
}

void Fiber::SwitchTo(Fiber* target) {
    SwitchFiber* from = t_current;
    t_current = static_cast<SwitchFiber*>(target);
    nxSwitchFiber(&from->registers, &t_current->registers);
}

void Fiber::Destroy() {
    auto* fiber = static_cast<SwitchFiber*>(this);
    if (t_current == fiber) t_current = nullptr;
    free(fiber->stack);
    delete fiber;
}

} // namespace rex::platform
