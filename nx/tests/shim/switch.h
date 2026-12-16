// PC stand-ins for the kernel calls threading_nx.cpp uses. No thread suspension here.
#pragma once
#include <cstdint>
#include <climits>
#include <ctime>
#include <sched.h>
#include <unistd.h>
#include <linux/futex.h>
#include <sys/syscall.h>
using u8=uint8_t; using u32=uint32_t; using u64=uint64_t; using s32=int32_t; using s64=int64_t;
using Handle=u32; using Result=u32;
#define R_FAILED(r) ((r)!=0)
#define R_SUCCEEDED(r) ((r)==0)
enum { SignalType_Signal=0, ArbitrationType_WaitIfEqual=2, InfoType_CoreMask=0, InfoType_ThreadTickCount=25, YieldType_WithCoreMigration=-1 };
enum ThreadActivity { ThreadActivity_Runnable, ThreadActivity_Paused };
constexpr Handle CUR_PROCESS_HANDLE=1, CUR_THREAD_HANDLE=2;
struct ThreadContext { struct { u64 x; } pc; };
inline Result svcWaitForAddress(void* a,u32,s64 v,s64 t){ timespec ts{t/1000000000,t%1000000000}; return syscall(SYS_futex,a,FUTEX_WAIT_PRIVATE,(u32)v,t<0?nullptr:&ts,nullptr,0)?1:0; }
inline Result svcSignalToAddress(void* a,u32,s32,s32 n){ syscall(SYS_futex,a,FUTEX_WAKE_PRIVATE,n<=0?INT_MAX:n,nullptr,nullptr,0); return 0; }
inline Result svcSetThreadActivity(Handle,ThreadActivity){return 1;}
inline Result svcGetThreadContext3(ThreadContext*,Handle){return 1;}
inline Result svcSetThreadPriority(Handle,u32){return 0;}
inline Result svcSetThreadCoreMask(Handle,s32,u32){return 0;}
inline Result svcGetInfo(u64* o,u32,Handle,u64){*o=7;return 0;}
inline Result svcGetThreadId(u64* o,Handle){*o=syscall(SYS_gettid);return 0;}
inline void svcSleepThread(s64 n){ if(n<=0){sched_yield();return;} timespec ts{n/1000000000,n%1000000000}; nanosleep(&ts,nullptr); }
inline Handle threadGetCurHandle(){return 3;}
inline u64 armGetSystemTick(){ timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec*1000000000ull+t.tv_nsec; }
inline u64 armTicksToNs(u64 t){return t;}

// --- Memory: pages shown at a second address, as svcMapProcessMemory does it ---
#include <cstdio>
#include <cstdlib>
#include <sys/mman.h>
enum { Perm_None = 0, Perm_R = 1, Perm_W = 2, Perm_Rw = 3, Perm_X = 4, MemType_Unmapped = 0, MemType_Heap = 5 };
enum InfoType { InfoType_AliasRegionAddress = 2, InfoType_AliasRegionSize, InfoType_HeapRegionAddress, InfoType_HeapRegionSize,
    InfoType_AslrRegionAddress = 12, InfoType_AslrRegionSize };
inline Result svcGetInfo(u64* o, InfoType t, Handle, u64) { *o = t == InfoType_AslrRegionSize ? 1ull << 47 : 0; return 0; }
#define INVALID_HANDLE ((Handle)0)
inline Handle envGetOwnProcessHandle() { return CUR_PROCESS_HANDLE; }
struct MemoryInfo { u64 addr, size; u32 type, attr, perm; };
inline Result svcQueryMemory(MemoryInfo* info, u32*, u64 address) {
    FILE* maps = fopen("/proc/self/maps", "r");
    char line[512];
    u64 free_from = 0;
    while (fgets(line, sizeof line, maps)) {
        unsigned long start, end;
        char perm[8];
        if (sscanf(line, "%lx-%lx %7s", &start, &end, perm) != 3) continue;
        if (address < start) { *info = {free_from, start - free_from, MemType_Unmapped, 0, 0}; fclose(maps); return 0; }
        if (address < end) {
            *info = {start, end - start, MemType_Heap, 0, u32((perm[0] == 'r') | (perm[1] == 'w') << 1 | (perm[2] == 'x') << 2)};
            fclose(maps);
            return 0;
        }
        free_from = end;
    }
    fclose(maps);
    *info = {free_from, ~0ull - free_from, MemType_Unmapped, 0, 0};
    return 0;
}
// As strict as the real kernel: memory can only be mapped again after svcMapProcessCodeMemory and a writable permission
#include <map>
#define MAKERESULT(module, description) 1
#include <vector>
struct CodeData { u64 size; bool writable; std::vector<u8> pages; };
inline std::map<u64, CodeData>& CodeMemory() { static std::map<u64, CodeData> list; return list; }
inline Result svcMapProcessCodeMemory(Handle, u64 to, u64 from, u64 size) {
    if (mremap((void*)from, 0, size, MREMAP_MAYMOVE | MREMAP_FIXED, (void*)to) != (void*)to) return 1;
    CodeMemory()[to] = {size, false, std::vector<u8>(size >> 12, Perm_Rw)};
    return mprotect((void*)from, size, PROT_NONE) ? 1 : 0;
}
inline Result svcUnmapProcessCodeMemory(Handle, u64 to, u64 from, u64 size) {
    if (!CodeMemory().erase(to)) return 1;
    munmap((void*)to, size);
    return mprotect((void*)from, size, PROT_READ | PROT_WRITE) ? 1 : 0;
}
inline Result svcSetProcessMemoryPermission(Handle, u64 address, u64 size, u32 perm) {
    auto it = CodeMemory().find(address);
    if (it == CodeMemory().end() || it->second.size != size) return 1;
    it->second.writable = perm & Perm_W;
    return 0;
}
inline Result svcSetMemoryPermission(void* at, u64 size, u32 perm) {
    const u64 address = (u64)at;
    auto it = CodeMemory().upper_bound(address);
    if (it == CodeMemory().begin()) return 0xd401;
    --it;
    if (!it->second.writable || address + size > it->first + it->second.size) return 0xd401;
    static const bool refuse = getenv("NO_READ_ONLY"); // to test the way without it
    if (refuse) return 0xd401;
    // The whole range has to have one permission
    const auto first = it->second.pages.begin() + ((address - it->first) >> 12), last = first + (size >> 12);
    for (auto page = first; page != last; ++page) if (*page != *first) return 0xd401;
    for (auto page = first; page != last; ++page) *page = perm;
    return mprotect(at, size, (perm & Perm_R ? PROT_READ : 0) | (perm & Perm_W ? PROT_WRITE : 0)) ? 1 : 0;
}
inline bool CanMapProcess(u64 address, u64 size) {
    auto it = CodeMemory().upper_bound(address);
    if (it == CodeMemory().begin()) return false;
    --it;
    return it->second.writable && address + size <= it->first + it->second.size;
}
inline void* virtmemFindCodeMemory(size_t size, size_t) {
    void* p = mmap(nullptr, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    munmap(p, size);
    return p;
}
// mremap with an old size of 0 shows the same shared pages a second time. The kernel maps them writable, whatever
// the permission of the pages it shows (mremap would copy it).
inline Result svcMapProcessMemory(void* to, Handle, u64 from, u64 size) {
    if (!CanMapProcess(from, size)) return 0xd401;
    if (mremap((void*)from, 0, size, MREMAP_MAYMOVE | MREMAP_FIXED, to) != to) return 1;
    return mprotect(to, size, PROT_READ | PROT_WRITE) ? 1 : 0;
}
inline Result svcUnmapProcessMemory(void* at, Handle, u64, u64 size) { return munmap(at, size) ? 1 : 0; }
struct VirtmemReservation { int unused; };
inline void virtmemLock() {}
inline void virtmemUnlock() {}
inline VirtmemReservation* virtmemAddReservation(void*, size_t) { return new VirtmemReservation; }
inline void virtmemRemoveReservation(VirtmemReservation* r) { delete r; }
inline void* shared_alloc(size_t align, size_t size) {
    u64 p = (u64)mmap(nullptr, size + align, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    return (void*)((p + align - 1) & ~(align - 1));
}
#ifdef SHARED_HEAP
#define aligned_alloc shared_alloc
#define free(p) ((void)(p))
#endif
