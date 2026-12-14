// Catching memory faults on the Switch and carrying on afterwards.
#pragma once

#include <cstddef>
#include <cstdint>

namespace nx {

// The registers of a thread at the moment it faulted. The layout is known to the assembly in fault_nx.cpp.
struct Fault {
    uint64_t x[31];
    uint64_t sp;
    uint64_t pc;
    uint32_t pstate;
    uint32_t esr;
    uint64_t address; // what it tried to reach
    uint32_t kind;    // ThreadExceptionDesc
    uint32_t pad0;
    uint32_t fpcr;
    uint32_t fpsr;
    uint64_t pad1;
    alignas(16) uint8_t v[32][16];

    bool IsDataAbort() const { return (esr >> 26 & 0x3E) == 0x24; }
    bool IsWrite() const { return IsDataAbort() && (esr & 1u << 6); }
};

static_assert(offsetof(Fault, sp) == 0xF8 && offsetof(Fault, pc) == 0x100 && offsetof(Fault, pstate) == 0x108);
static_assert(offsetof(Fault, address) == 0x110 && offsetof(Fault, kind) == 0x118 && offsetof(Fault, fpcr) == 0x120);
static_assert(offsetof(Fault, v) == 0x130 && sizeof(Fault) == 0x330);

// Runs on the thread that faulted, on its own stack, as ordinary code: it may lock, allocate and longjmp away.
// Returning continues the thread with the registers as they are in `fault` by then.
using FaultHandler = void (*)(Fault& fault);
void SetFaultHandler(FaultHandler handler);

} // namespace nx
