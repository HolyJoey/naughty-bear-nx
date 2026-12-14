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
// protection of single pages (write watches for textures), and catching the faults that follow.
// The log goes to the screen and to sdmc:/switch/naughty-bear-nx/memprobe.log, flushed line by line.

#include <malloc.h>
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

extern "C" {
alignas(16) u8 __nx_exception_stack[0x4000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;
}

static jmp_buf g_fault_return;
static volatile bool g_fault_armed;
static volatile u64 g_fault_address;
static volatile u32 g_fault_esr;

extern "C" void __libnx_exception_handler(ThreadExceptionDump* dump) {
    if (!g_fault_armed) return; // a real crash: libnx ends the process
    g_fault_armed = false;
    g_fault_address = dump->far.x;
    g_fault_esr = dump->esr;
    longjmp(g_fault_return, 1);
}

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
        if (released) free(store);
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

int main() {
    consoleInit(nullptr);
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/naughty-bear-nx", 0777);
    g_log = fopen("sdmc:/switch/naughty-bear-nx/memprobe.log", "w");
    Probe();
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
