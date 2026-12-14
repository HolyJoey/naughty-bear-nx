// thread_local in code built by Clang.
//
// Clang reads the thread pointer from tpidr_el0. devkitA64's GCC, and with it libnx and libstdc++, calls
// __aarch64_read_tp instead, as Horizon gives programs no such register by itself. Both use the same layout from there
// on, so tpidr_el0 only has to hold the same value, in every thread, before any of our code runs.
//
// The linker sends every threadCreate here (--wrap=threadCreate), also those of libnx itself and of pthreads.

#include <cstdlib>

#include <switch.h>

#include "saltynx_nx.h"

extern "C" {

void* __aarch64_read_tp();
Result __real_threadCreate(Thread* thread, ThreadFunc entry, void* argument, void* stack, size_t stack_size, int priority,
                           int core);

struct StartArguments {
    ThreadFunc entry;
    void* argument;
};

static void SetThreadPointer() {
    asm volatile("msr tpidr_el0, %0" ::"r"(__aarch64_read_tp()));
}

static void StartThread(void* parameter) {
    SetThreadPointer();
    const StartArguments start = *static_cast<StartArguments*>(parameter);
    free(parameter);
    start.entry(start.argument);
}

Result __wrap_threadCreate(Thread* thread, ThreadFunc entry, void* argument, void* stack, size_t stack_size, int priority,
                           int core) {
    auto* start = static_cast<StartArguments*>(malloc(sizeof(StartArguments)));
    if (!start) return MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    *start = {entry, argument};
    const Result rc = __real_threadCreate(thread, StartThread, start, stack, stack_size, priority, core);
    if (R_FAILED(rc)) free(start);
    return rc;
}

// The main thread. libnx calls this before the global constructors.
void userAppInit() {
    SetThreadPointer();
    nx::saltynx::Connect();
}

} // extern "C"
