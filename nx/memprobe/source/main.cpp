// Memory probe: can the Switch lay out memory the way the recompiled game needs it?
//
// The Xbox 360 shows its 512 MB of physical memory at several addresses. The runtime keeps that layout in one
// 4.5 GB range of host addresses:
//   0xA0000000, 0xC0000000   physical from 0
//   0xE0000000               physical from 0x1000
//   0x100000000              physical from 0 (the runtime's own view)
// Everything else in the range is ordinary memory, filled in as the game allocates it.
//
// This checks, on the real kernel: mapping those views, that they show the same bytes, their speed, changing the
// protection of single pages (write watches for textures), and catching the faults that follow. Then what the thread
// code needs: pausing a thread, reading its registers, and tpidr_el0.
// The log goes to the screen and to sdmc:/switch/naughty-bear/memprobe.log, flushed line by line.

#include <malloc.h>
#include "../../platform/fault_nx.h"

#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <switch.h>

static FILE* g_log;

static void Log(const char* fmt, ...) {
    char line[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof line, fmt, args);
    va_end(args);
    puts(line);
    consoleUpdate(nullptr);
    if (g_log) {
        fprintf(g_log, "%s\n", line);
        fflush(g_log);
    }
}

// --- Faults ---------------------------------------------------------------------------------------------------

// The port's own fault code (nx/platform/fault_nx.cpp), so this tests what the game will use

static jmp_buf g_fault_return;
static volatile bool g_fault_armed;
static volatile u64 g_fault_address;
static volatile u32 g_fault_esr;
static bool (*g_fault_fix)(); // set: repair the cause and continue, as a write watch does
static volatile int g_faults_fixed;

static void OnFault(nx::Fault& fault) {
    g_fault_address = fault.address;
    g_fault_esr = fault.esr;
    if (g_fault_fix && g_fault_fix()) {
        g_faults_fixed = g_faults_fixed + 1;
        return;
    }
    if (g_fault_armed) {
        g_fault_armed = false;
        longjmp(g_fault_return, 1);
    }
    svcBreak(BreakReason_Panic, fault.pc, fault.address); // a real crash
}

// Fills every register it can, writes to `address` (which faults), and counts the registers that changed
extern "C" int WriteWithAllRegisters(u32* address);
asm(R"(
    .text
    .global WriteWithAllRegisters
    .type WriteWithAllRegisters, %function
    .align 4
WriteWithAllRegisters:
    stp  x29, x30, [sp, #-176]!
    stp  x19, x20, [sp, #16]
    stp  x21, x22, [sp, #32]
    stp  x23, x24, [sp, #48]
    stp  x25, x26, [sp, #64]
    stp  x27, x28, [sp, #80]
    stp  d8, d9, [sp, #96]
    stp  d10, d11, [sp, #112]
    stp  d12, d13, [sp, #128]
    stp  d14, d15, [sp, #144]
    str  x18, [sp, #160]
    .irp n, 2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30
    mov  x\n, #(\n * 257 + 1)
    .endr
    .irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    movi v\n\().16b, #(\n + 100)
    .endr
    cmp  x2, x2                     // Z and C set
    str  w2, [x0]                   // the fault
    mov  x0, #0
    cinc x0, x0, ne
    cinc x0, x0, cc
    .irp n, 2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30
    mov  x1, #(\n * 257 + 1)
    cmp  x\n, x1
    cinc x0, x0, ne
    .endr
    .irp n, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    movi v0.16b, #(\n + 100)
    cmeq v0.16b, v0.16b, v\n\().16b
    uminv b0, v0.16b
    fmov w1, s0
    cmp  w1, #255
    cinc x0, x0, ne
    .endr
    ldr  x18, [sp, #160]
    ldp  d14, d15, [sp, #144]
    ldp  d12, d13, [sp, #128]
    ldp  d10, d11, [sp, #112]
    ldp  d8, d9, [sp, #96]
    ldp  x27, x28, [sp, #80]
    ldp  x25, x26, [sp, #64]
    ldp  x23, x24, [sp, #48]
    ldp  x21, x22, [sp, #32]
    ldp  x19, x20, [sp, #16]
    ldp  x29, x30, [sp], #176
    ret
)");

// True when the write went through, false when it faulted
static bool TryWrite(volatile u32* address, u32 value) {
    if (setjmp(g_fault_return)) return false;
    g_fault_armed = true;
    *address = value;
    g_fault_armed = false;
    return true;
}

static bool TryRead(volatile u32* address) {
    if (setjmp(g_fault_return)) return false;
    g_fault_armed = true;
    (void)*address;
    g_fault_armed = false;
    return true;
}

// --- Helpers --------------------------------------------------------------------------------------------------

static int g_failed;

static bool Check(const char* what, Result rc) {
    if (R_SUCCEEDED(rc)) {
        Log("ok    %s", what);
        return true;
    }
    Log("FAIL  %s: 0x%x (%04d-%04d)", what, rc, 2000 + R_MODULE(rc), R_DESCRIPTION(rc));
    g_failed++;
    return false;
}

static bool Expect(const char* what, bool ok) {
    Log("%s  %s", ok ? "ok  " : "FAIL", what);
    if (!ok) g_failed++;
    return ok;
}

static double Ms(u64 ticks) {
    return armTicksToNs(ticks) / 1e6;
}

static void Speed(const char* name, u8* base, size_t size) {
    u64 t0 = armGetSystemTick();
    memset(base, 0x5A, size);
    u64 t1 = armGetSystemTick();
    u64 sum = 0;
    for (size_t i = 0; i < size; i += 64) sum += *(volatile u64*)(base + i);
    u64 t2 = armGetSystemTick();
    // Random reads: shows the cost of address translation
    u32 x = 12345;
    const int kReads = 1000000;
    for (int i = 0; i < kReads; i++) {
        x = x * 1664525 + 1013904223;
        sum += *(volatile u32*)(base + ((u64)x * size >> 32 & ~3ull));
    }
    u64 t3 = armGetSystemTick();
    double mb = size / 1048576.0;
    Log("      %-14s write %5.0f MB/s, read %5.0f MB/s, random read %5.1f ns (%llx)", name, mb / Ms(t1 - t0) * 1000,
        mb / Ms(t2 - t1) * 1000, Ms(t3 - t2) * 1e6 / kReads, (unsigned long long)(sum & 0xF));
}

static void Describe(const char* name, void* address) {
    MemoryInfo info;
    u32 page;
    if (R_SUCCEEDED(svcQueryMemory(&info, &page, (u64)address)))
        Log("      %-14s %p type 0x%x attr 0x%x perm 0x%x size 0x%lx", name, address, info.type, info.attr,
            info.perm, info.size);
}

// --- The probe ------------------------------------------------------------------------------------------------

struct View {
    const char* name;
    u64 guest;
    u64 physical;
    bool mapped;
};

// Heap memory as code data at a new address, which is what svcMapProcessMemory accepts
static u8* Share(u8* heap, size_t size) {
    const Handle self = envGetOwnProcessHandle();
    Log("      heap page mapped directly: 0x%x (0xd401 expected)", [&] {
        virtmemLock();
        void* to = virtmemFindAslr(0x1000, 0x1000);
        Result rc = svcMapProcessMemory(to, self, (u64)heap, 0x1000);
        if (R_SUCCEEDED(rc)) svcUnmapProcessMemory(to, self, (u64)heap, 0x1000);
        virtmemUnlock();
        return rc;
    }());
    virtmemLock();
    void* shared = virtmemFindCodeMemory(size, 0x10000);
    Result rc = svcMapProcessCodeMemory(self, (u64)shared, (u64)heap, size);
    virtmemUnlock();
    if (!Check("MapProcessCodeMemory", rc)) return nullptr;
    if (!Check("make it writable", svcSetProcessMemoryPermission(self, (u64)shared, size, Perm_Rw))) return nullptr;
    return (u8*)shared;
}

static void Probe() {
    u64 total = 0, used = 0, aslr = 0, aslr_size = 0, heap = 0, heap_size = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&aslr, InfoType_AslrRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&aslr_size, InfoType_AslrRegionSize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&heap, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&heap_size, InfoType_HeapRegionSize, CUR_PROCESS_HANDLE, 0);
    u32 hos = hosversionGet();
    Log("HOS %u.%u.%u, applet type %d, memory %lu MB, used %lu MB", HOSVER_MAJOR(hos), HOSVER_MINOR(hos),
        HOSVER_MICRO(hos), (int)appletGetAppletType(), total >> 20, used >> 20);
    Log("address space 0x%lx + 0x%lx, heap 0x%lx + 0x%lx", aslr, aslr_size, heap, heap_size);

    Handle self = envGetOwnProcessHandle();
    Log("own process handle 0x%x", self);
    static const struct { unsigned id; const char* name; } kCalls[] = {
        {0x02, "SetMemoryPermission"},        {0x2C, "MapPhysicalMemory"}, {0x4B, "CreateCodeMemory"},
        {0x73, "SetProcessMemoryPermission"}, {0x74, "MapProcessMemory"},  {0x75, "UnmapProcessMemory"},
        {0x77, "MapProcessCodeMemory"},
    };
    for (auto& call : kCalls) Log("      svc 0x%02x %-27s %s", call.id, call.name, envIsSyscallHinted(call.id) ? "yes" : "NO");
    if (!self || !envIsSyscallHinted(0x74) || !envIsSyscallHinted(0x75)) {
        Expect("the launcher allows MapProcessMemory", false);
        return;
    }

    // Physical memory
    size_t physical_size = 0x20000000;
    u8* physical = (u8*)memalign(0x200000, physical_size);
    while (!physical && physical_size > 0x1000000) {
        physical_size >>= 1;
        physical = (u8*)memalign(0x200000, physical_size);
    }
    if (!Expect("physical memory", physical != nullptr)) return;
    Log("      %zu MB%s", physical_size >> 20, physical_size < 0x20000000 ? " (applet mode? hold R on a game for full memory)" : "");

    // The heap itself can't be mapped again, so it becomes code data first
    physical = Share(physical, physical_size);
    if (!physical) return;

    // The 4.5 GB range, starting at a multiple of 4 GB
    const u64 kRange = 0x120000000ull, kAlign = 0x100000000ull;
    virtmemLock();
    u8* found = (u8*)virtmemFindAslr(kRange + kAlign, 0x200000);
    u8* base = found ? (u8*)(((u64)found + kAlign - 1) & ~(kAlign - 1)) : nullptr;
    VirtmemReservation* reservation = base ? virtmemAddReservation(base, kRange) : nullptr;
    virtmemUnlock();
    if (!Expect("4.5 GB of addresses", reservation != nullptr)) return;
    Log("      base %p", base);

    View views[] = {
        {"0xA0000000", 0xA0000000ull, 0, false},
        {"0xC0000000", 0xC0000000ull, 0, false},
        {"0xE0000000", 0xE0000000ull, 0x1000, false},
        {"0x100000000", 0x100000000ull, 0, false},
    };
    bool all = true;
    for (auto& view : views) {
        u64 t0 = armGetSystemTick();
        Result rc = svcMapProcessMemory(base + view.guest, self, (u64)physical + view.physical, physical_size - view.physical);
        u64 t1 = armGetSystemTick();
        char what[64];
        snprintf(what, sizeof what, "view %s (%.2f ms)", view.name, Ms(t1 - t0));
        view.mapped = Check(what, rc);
        all &= view.mapped;
    }

    if (all) {
        Describe("physical", physical);
        Describe("view A", base + views[0].guest);

        // The same bytes everywhere
        bool same = true;
        for (size_t offset = 0x1000; offset < physical_size; offset += 0x10000) {
            u32 value = (u32)offset * 2654435761u;
            View& writer = views[(offset >> 16) & 3];
            *(volatile u32*)(base + writer.guest + offset - writer.physical) = value;
            for (auto& view : views) same &= *(volatile u32*)(base + view.guest + offset - view.physical) == value;
            same &= *(volatile u32*)(physical + offset) == value;
        }
        Expect("all views show the same bytes", same);

        size_t speed_size = physical_size < 0x8000000 ? physical_size : 0x8000000;
        Speed("heap", physical, speed_size);
        Speed("view A", base + views[0].guest, speed_size);
        Speed("view 4 GB", base + views[3].guest, speed_size);

        // Protecting single pages. Either way of doing it is enough.
        u8* page = base + views[0].guest + 0x10000;
        Result rc = svcSetMemoryPermission(page, 0x1000, Perm_R);
        Log("      SetMemoryPermission on a view: 0x%x", rc);
        if (R_SUCCEEDED(rc)) {
            Expect("write to a read only page faults", !TryWrite((u32*)page, 1));
            Expect("fault address is right", g_fault_address == (u64)page);
            Expect("other views can still be written", TryWrite((u32*)(base + views[1].guest + 0x10000), 2));
            Check("page writable again", svcSetMemoryPermission(page, 0x1000, Perm_Rw));
            Expect("write goes through again", TryWrite((u32*)page, 3));
        }
        rc = svcSetProcessMemoryPermission(self, (u64)page, 0x1000, Perm_R);
        Log("      SetProcessMemoryPermission on a view: 0x%x", rc);
        if (R_SUCCEEDED(rc)) svcSetProcessMemoryPermission(self, (u64)page, 0x1000, Perm_Rw);

        // The other way: take the page out of the view, and put it back after the fault
        page = base + views[0].guest + 0x20000;
        u64 source = (u64)physical + 0x20000;
        if (Check("take one page out of a view", svcUnmapProcessMemory(page, self, source, 0x1000))) {
            Expect("read of the missing page faults", !TryRead((u32*)page));
            Log("      fault at 0x%lx, esr 0x%x", (u64)g_fault_address, (u32)g_fault_esr);
            if (Check("put the page back", svcMapProcessMemory(page, self, source, 0x1000)))
                Expect("write goes through again", TryWrite((u32*)page, 4));

            // As a write watch works: the handler puts the page back, and the thread never notices
            static u8* s_page;
            static u64 s_source;
            static Handle s_self;
            s_page = page;
            s_source = source;
            s_self = self;
            g_fault_fix = [] { return R_SUCCEEDED(svcMapProcessMemory(s_page, s_self, s_source, 0x1000)); };
            if (R_SUCCEEDED(svcUnmapProcessMemory(page, self, source, 0x1000))) {
                int changed = WriteWithAllRegisters((u32*)page);
                Log("      registers changed by a fault: %d", changed);
                Expect("continue after a fault, all registers intact", changed == 0 && g_faults_fixed == 1);
                Expect("the write arrived", *(u32*)(physical + 0x20000) == 2 * 257 + 1);
                u64 start = armGetSystemTick();
                for (int i = 0; i < 1000; i++) {
                    svcUnmapProcessMemory(page, self, source, 0x1000);
                    *(volatile u32*)page = i;
                }
                Log("      unmap, fault, map, continue: %.2f us", Ms(armGetSystemTick() - start));
            }
            g_fault_fix = nullptr;
            const int kRounds = 1000;
            u64 t0 = armGetSystemTick();
            for (int i = 0; i < kRounds; i++) {
                if (R_FAILED(svcUnmapProcessMemory(page, self, source, 0x1000)) ||
                    R_FAILED(svcMapProcessMemory(page, self, source, 0x1000))) {
                    Expect("unmap and map 1000 times", false);
                    break;
                }
            }
            Log("      unmap and map one page: %.2f us", Ms(armGetSystemTick() - t0) * 1000 / kRounds);
        }
    }

    // Ordinary guest memory, filled in piece by piece from the heap
    const size_t kPiece = 0x10000;
    const int kPieces = 256;
    u8* store = (u8*)memalign(0x1000, kPiece * kPieces);
    if (store) store = Share(store, kPiece * kPieces);
    if (Expect("16 MB for ordinary memory", store != nullptr)) {
        int mapped = 0;
        Result rc = 0;
        u64 t0 = armGetSystemTick();
        // Backwards, so no two pieces are neighbours in both places
        for (; mapped < kPieces; mapped++) {
            rc = svcMapProcessMemory(base + 0x40000000 + mapped * kPiece, self, (u64)store + (kPieces - 1 - mapped) * kPiece, kPiece);
            if (R_FAILED(rc)) break;
        }
        u64 t1 = armGetSystemTick();
        char what[64];
        snprintf(what, sizeof what, "%d of %d pieces of 64 KB (%.2f us each)", mapped, kPieces, Ms(t1 - t0) * 1000 / kPieces);
        Check(what, rc);
        Expect("the gap after them faults", !TryRead((u32*)(base + 0x40000000 + kPieces * kPiece)));
        bool released = true;
        for (int i = 0; i < mapped; i++)
            released &= R_SUCCEEDED(svcUnmapProcessMemory(base + 0x40000000 + i * kPiece, self, (u64)store + (kPieces - 1 - i) * kPiece, kPiece));
        Expect("release them", released);
    }

    bool clean = true;
    for (auto& view : views)
        if (view.mapped)
            clean &= R_SUCCEEDED(svcUnmapProcessMemory(base + view.guest, self, (u64)physical + view.physical, physical_size - view.physical));
    Expect("release the views", clean);
    virtmemLock();
    virtmemRemoveReservation(reservation);
    virtmemUnlock();
    if (clean) free(physical); // still mapped elsewhere otherwise
}

// --- Threads --------------------------------------------------------------------------------------------------

static volatile bool g_stop;
static volatile u64 g_counter;
static volatile int g_tls_lost;

extern "C" void SpinHere();
extern "C" void SpinEnd();
// Counts in a loop whose address is known
asm(R"(
    .text
    .global SpinHere
    .global SpinEnd
    .align 4
SpinHere:
    ldr  x3, [x0]
    add  x3, x3, #1
    str  x3, [x0]
    ldrb w4, [x1]
    cbz  w4, SpinHere
SpinEnd:
    ret
)");

static void Spinner(void*) {
    ((void (*)(volatile u64*, volatile bool*))SpinHere)(&g_counter, &g_stop);
}

// tpidr_el0 is free for programs, and Clang's thread_local needs it. It must survive thread switches.
static void TlsUser(void* argument) {
    asm volatile("msr tpidr_el0, %0" :: "r"(argument));
    for (int i = 0; i < 200; i++) {
        svcSleepThread(i % 4 ? 0 : 1000000);
        u64 value;
        asm volatile("mrs %0, tpidr_el0" : "=r"(value));
        if (value != (u64)argument) g_tls_lost = g_tls_lost + 1;
    }
}

static void Threads() {
    Log("threads:");
    Thread spinner;
    if (Check("start a thread on another core", threadCreate(&spinner, Spinner, nullptr, nullptr, 0x4000, 0x3B, 1))) {
        threadStart(&spinner);
        svcSleepThread(20000000);
        if (Check("pause it", svcSetThreadActivity(spinner.handle, ThreadActivity_Paused))) {
            ThreadContext context;
            if (Check("read its registers", svcGetThreadContext3(&context, spinner.handle)))
                Expect("it is where it should be", context.pc.x >= (u64)SpinHere && context.pc.x < (u64)SpinEnd);
            u64 before = g_counter;
            svcSleepThread(20000000);
            Expect("it stands still", g_counter == before);
            Check("let it run", svcSetThreadActivity(spinner.handle, ThreadActivity_Runnable));
            svcSleepThread(20000000);
            Expect("it runs again", g_counter != before);
        }
        u64 cores = 0;
        svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
        Log("      cores 0x%lx", cores);
        Check("allow it on every core", svcSetThreadCoreMask(spinner.handle, 0, (u32)cores));
        g_stop = true;
        threadWaitForExit(&spinner);
        threadClose(&spinner);
    }

    Thread users[6];
    int started = 0;
    for (auto& user : users) {
        if (R_FAILED(threadCreate(&user, TlsUser, (void*)(0x1000ull + started), nullptr, 0x4000, 0x3B, started % 3))) break;
        threadStart(&user);
        started++;
    }
    for (int i = 0; i < started; i++) {
        threadWaitForExit(&users[i]);
        threadClose(&users[i]);
    }
    Expect("tpidr_el0 survives thread switches", started == 6 && g_tls_lost == 0);
}

int main() {
    consoleInit(nullptr);
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/naughty-bear", 0777);
    g_log = fopen("sdmc:/switch/naughty-bear/memprobe.log", "w");
    nx::SetFaultHandler(OnFault);
    Probe();
    Threads();
    Log("%s (%d failed). Press + to exit.", g_failed ? "DONE WITH FAILURES" : "ALL OK", g_failed);
    if (g_log) fclose(g_log);
    g_log = nullptr;

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    while (appletMainLoop()) {
        padUpdate(&pad);
        if (padGetButtonsDown(&pad) & HidNpadButton_Plus) break;
        consoleUpdate(nullptr);
    }
    consoleExit(nullptr);
    return 0;
}
