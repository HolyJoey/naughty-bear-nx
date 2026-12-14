// The kernel enters a faulted thread at __libnx_exception_entry (this replaces the one in libnx, which can't continue
// a thread). Until svcReturnFromException, no other thread can fault, so nothing is handled there. Instead:
//
// 1. The entry saves all registers on the thread's stack and returns from the exception, into nxFaultMain.
// 2. nxFaultMain calls the handler as normal code.
// 3. To continue, it runs an undefined instruction on purpose (nxFaultResume). The entry knows that address and puts
//    every saved register back, which ordinary code couldn't do.
//
// The frame the kernel passes in x1 (ThreadExceptionFrameA64) holds x0-x8, lr, sp, pc and pstate. svcReturnFromException
// loads those from it, all other registers stay as they are.

#include "fault_nx.h"

#include <switch.h>

asm(R"(
    .section .text.__libnx_exception_entry, "ax", %progbits
    .global __libnx_exception_entry
    .type __libnx_exception_entry, %function
    .align 4
__libnx_exception_entry:
    cbz  x1, 9f
    ldr  x2, [x1, #0x58]
    adrp x3, nxFaultResume
    add  x3, x3, :lo12:nxFaultResume
    cmp  x2, x3
    b.eq 5f

    // A fault. The frame may lie right below the stack pointer, so stay well clear of it.
    ldr  x2, [x1, #0x50]
    sub  x2, x2, #0x1000
    and  x2, x2, #~15
    str  w0, [x2, #0x118]
    ldp  x3, x4, [x1, #0x00]
    stp  x3, x4, [x2, #0x00]
    ldp  x3, x4, [x1, #0x10]
    stp  x3, x4, [x2, #0x10]
    ldp  x3, x4, [x1, #0x20]
    stp  x3, x4, [x2, #0x20]
    ldp  x3, x4, [x1, #0x30]
    stp  x3, x4, [x2, #0x30]
    ldr  x3, [x1, #0x40]
    stp  x3, x9, [x2, #0x40]
    stp  x10, x11, [x2, #0x50]
    stp  x12, x13, [x2, #0x60]
    stp  x14, x15, [x2, #0x70]
    stp  x16, x17, [x2, #0x80]
    stp  x18, x19, [x2, #0x90]
    stp  x20, x21, [x2, #0xA0]
    stp  x22, x23, [x2, #0xB0]
    stp  x24, x25, [x2, #0xC0]
    stp  x26, x27, [x2, #0xD0]
    stp  x28, x29, [x2, #0xE0]
    ldp  x3, x4, [x1, #0x48]       // lr, sp
    stp  x3, x4, [x2, #0xF0]
    ldr  x3, [x1, #0x58]           // pc
    str  x3, [x2, #0x100]
    ldr  w3, [x1, #0x60]           // pstate
    ldr  w4, [x1, #0x6C]           // esr
    str  w3, [x2, #0x108]
    str  w4, [x2, #0x10C]
    ldr  x3, [x1, #0x70]           // far
    str  x3, [x2, #0x110]
    mrs  x3, fpcr
    mrs  x4, fpsr
    str  w3, [x2, #0x120]
    str  w4, [x2, #0x124]
    add  x3, x2, #0x130
    st1  {v0.16b-v3.16b}, [x3], #64
    st1  {v4.16b-v7.16b}, [x3], #64
    st1  {v8.16b-v11.16b}, [x3], #64
    st1  {v12.16b-v15.16b}, [x3], #64
    st1  {v16.16b-v19.16b}, [x3], #64
    st1  {v20.16b-v23.16b}, [x3], #64
    st1  {v24.16b-v27.16b}, [x3], #64
    st1  {v28.16b-v31.16b}, [x3], #64

    str  x2, [x1, #0x00]           // x0 = the saved registers
    str  xzr, [x1, #0x48]          // lr
    str  x2, [x1, #0x50]           // sp
    adrp x3, nxFaultMain
    add  x3, x3, :lo12:nxFaultMain
    str  x3, [x1, #0x58]           // pc
    mov  w0, wzr
    svc  #0x28                     // svcReturnFromException

5:  // Continue. x0 pointed to the saved registers.
    ldr  x2, [x1, #0x00]
    add  x3, x2, #0x130
    ld1  {v0.16b-v3.16b}, [x3], #64
    ld1  {v4.16b-v7.16b}, [x3], #64
    ld1  {v8.16b-v11.16b}, [x3], #64
    ld1  {v12.16b-v15.16b}, [x3], #64
    ld1  {v16.16b-v19.16b}, [x3], #64
    ld1  {v20.16b-v23.16b}, [x3], #64
    ld1  {v24.16b-v27.16b}, [x3], #64
    ld1  {v28.16b-v31.16b}, [x3], #64
    ldr  w3, [x2, #0x120]
    ldr  w4, [x2, #0x124]
    msr  fpcr, x3
    msr  fpsr, x4
    ldp  x3, x4, [x2, #0x00]
    stp  x3, x4, [x1, #0x00]
    ldp  x3, x4, [x2, #0x10]
    stp  x3, x4, [x1, #0x10]
    ldp  x3, x4, [x2, #0x20]
    stp  x3, x4, [x1, #0x20]
    ldp  x3, x4, [x2, #0x30]
    stp  x3, x4, [x1, #0x30]
    ldp  x3, x9, [x2, #0x40]
    str  x3, [x1, #0x40]
    ldp  x10, x11, [x2, #0x50]
    ldp  x12, x13, [x2, #0x60]
    ldp  x14, x15, [x2, #0x70]
    ldp  x16, x17, [x2, #0x80]
    ldp  x18, x19, [x2, #0x90]
    ldp  x20, x21, [x2, #0xA0]
    ldp  x22, x23, [x2, #0xB0]
    ldp  x24, x25, [x2, #0xC0]
    ldp  x26, x27, [x2, #0xD0]
    ldp  x28, x29, [x2, #0xE0]
    ldp  x3, x4, [x2, #0xF0]
    stp  x3, x4, [x1, #0x48]
    ldr  x3, [x2, #0x100]
    str  x3, [x1, #0x58]
    ldr  w3, [x2, #0x108]
    str  w3, [x1, #0x60]
    mov  w0, wzr
    svc  #0x28

9:  // Nothing to work with: let the system's crash report have it
    mov  w0, #0xF801
    svc  #0x28

    .section .text.nxFaultResume, "ax", %progbits
    .global nxFaultResume
    .type nxFaultResume, %function
    .align 4
nxFaultResume:
    udf  #0
)");

extern "C" [[noreturn]] void nxFaultResume(nx::Fault* fault);

namespace nx {
static FaultHandler g_handler;
void SetFaultHandler(FaultHandler handler) {
    __atomic_store_n(&g_handler, handler, __ATOMIC_RELEASE);
}
} // namespace nx

extern "C" [[noreturn, gnu::used]] void nxFaultMain(nx::Fault* fault) {
    if (nx::FaultHandler handler = __atomic_load_n(&nx::g_handler, __ATOMIC_ACQUIRE)) {
        handler(*fault);
        nxFaultResume(fault);
    }
    svcBreak(BreakReason_Panic, fault->pc, fault->address);
    __builtin_trap();
}
