// Guest memory on the Switch.
//
// The runtime wants one 4.5 GB range of addresses that shows a "file" at several places: the Xbox 360's physical memory
// appears at 0xA0000000, 0xC0000000, 0xE0000000 and 0x100000000, and the program area twice. Horizon has no shared
// memory files, but svcMapProcessMemory can show pages at more addresses. The kernel allows that for code and its data
// only, not for the heap, so every block first becomes code data (Share), the way a program gets loaded.
//
// - Physical memory (the part of the file from 4 GB) is one such block, mapped into each view right away.
// - Everything below is mapped in blocks of 64 KB when the game commits them. Blocks are never taken back: the 360
//   gives the game 512 MB in total, and it reuses its addresses.
//
// Page protection is not applied: these views can't be made read only. Nothing depends on it until the GPU backend
// needs write watches.

#include <rex/logging/log_category.h>
#include <rex/math.h>
#include <rex/memory/virtual_memory.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include <switch.h>

#include "stats_nx.h"

namespace rex::memory {

namespace {

constexpr size_t kPage = 0x1000;
constexpr size_t kBlock = 0x10000;
constexpr size_t kPhysicalStart = 0x100000000;
constexpr size_t kPhysicalSize = 0x20001000; // 512 MB, and the page the 0xE0000000 view reaches past it
constexpr size_t kPoolChunk = 0x1000000;
constexpr FileMappingHandle kTheMapping = 1;

struct View {
    uintptr_t start;
    size_t size;
    size_t offset; // in the file
    VirtmemReservation* reservation;
};

struct Piece {
    size_t size;
    uintptr_t source;
};

std::mutex g_mutex;
bool g_exists = false;
u8* g_physical = nullptr;
std::vector<uintptr_t> g_blocks; // shareable address of each 64 KB of the file below 4 GB, 0 when not there yet
std::vector<View> g_views;
std::map<uintptr_t, Piece> g_pieces; // what is mapped, by address
struct Chunk {
    void* heap;
    u8* shared;
    size_t size;
};
std::vector<Chunk> g_chunks; // the first one is the physical memory
u8* g_pool = nullptr;
size_t g_pool_left = 0;
size_t g_committed = 0;

Handle Self() {
    return envGetOwnProcessHandle();
}

// Turns heap memory into memory that can be mapped more than once. From here on it is only there at the returned
// address, the heap address faults.
u8* Share(void* heap, size_t size) {
    virtmemLock();
    void* shared = virtmemFindCodeMemory(size, 0x10000);
    ::Result rc = shared ? svcMapProcessCodeMemory(Self(), reinterpret_cast<u64>(shared), reinterpret_cast<u64>(heap), size)
                         : MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    virtmemUnlock();
    if (R_SUCCEEDED(rc)) {
        // Writable, it changes from code to data
        rc = svcSetProcessMemoryPermission(Self(), reinterpret_cast<u64>(shared), size, Perm_Rw);
        if (R_SUCCEEDED(rc)) {
            g_chunks.push_back({heap, static_cast<u8*>(shared), size});
            return static_cast<u8*>(shared);
        }
        svcUnmapProcessCodeMemory(Self(), reinterpret_cast<u64>(shared), reinterpret_cast<u64>(heap), size);
    }
    REXSYS_ERROR("Sharing {:#x} bytes at {} failed: {:#x}", size, heap, rc);
    return nullptr;
}

void FreeChunks() {
    for (const Chunk& chunk : g_chunks) {
        if (R_SUCCEEDED(svcUnmapProcessCodeMemory(Self(), reinterpret_cast<u64>(chunk.shared),
                                                  reinterpret_cast<u64>(chunk.heap), chunk.size)))
            free(chunk.heap);
    }
    g_chunks.clear();
}

bool IsFree(uintptr_t start, size_t size) {
    const uintptr_t end = start + size;
    while (start < end) {
        MemoryInfo info;
        u32 page;
        if (R_FAILED(svcQueryMemory(&info, &page, start)) || info.type != MemType_Unmapped) return false;
        start = info.addr + info.size;
    }
    return true;
}

// The heap and alias regions belong to the kernel's own calls, even where nothing is mapped yet
bool IsAllowed(uintptr_t start, size_t size) {
    u64 region, region_size;
    svcGetInfo(&region, InfoType_AslrRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&region_size, InfoType_AslrRegionSize, CUR_PROCESS_HANDLE, 0);
    if (start < region || start + size > region + region_size) return false;
    constexpr std::pair<InfoType, InfoType> kTaken[] = {{InfoType_HeapRegionAddress, InfoType_HeapRegionSize},
                                                        {InfoType_AliasRegionAddress, InfoType_AliasRegionSize}};
    for (auto [address, length] : kTaken) {
        svcGetInfo(&region, address, CUR_PROCESS_HANDLE, 0);
        svcGetInfo(&region_size, length, CUR_PROCESS_HANDLE, 0);
        if (start < region + region_size && region < start + size) return false;
    }
    return true;
}

bool Map(uintptr_t address, uintptr_t source, size_t size) {
    const ::Result rc = svcMapProcessMemory(reinterpret_cast<void*>(address), Self(), source, size);
    if (R_FAILED(rc)) {
        REXSYS_ERROR("svcMapProcessMemory({:#x}, {:#x}, {:#x}) failed: {:#x}", address, source, size, rc);
        return false;
    }
    g_pieces[address] = {size, source};
    return true;
}

// Takes [start, end) out of what is mapped. A piece that reaches past it keeps the rest.
bool Unmap(uintptr_t start, uintptr_t end) {
    auto it = g_pieces.upper_bound(start);
    if (it != g_pieces.begin()) --it;
    bool ok = true;
    while (it != g_pieces.end() && it->first < end) {
        const auto [address, piece] = *it;
        const uintptr_t piece_end = address + piece.size;
        if (piece_end <= start) {
            ++it;
            continue;
        }
        const uintptr_t from = std::max(start, address);
        const uintptr_t to = std::min(end, piece_end);
        const ::Result rc =
            svcUnmapProcessMemory(reinterpret_cast<void*>(from), Self(), piece.source + (from - address), to - from);
        if (R_FAILED(rc)) {
            REXSYS_ERROR("svcUnmapProcessMemory({:#x}, {:#x}) failed: {:#x}", from, to - from, rc);
            ok = false;
            ++it;
            continue;
        }
        it = g_pieces.erase(it);
        if (from > address) g_pieces[address] = {from - address, piece.source};
        if (to < piece_end) it = g_pieces.insert_or_assign(to, Piece{piece_end - to, piece.source + (to - address)}).first;
    }
    return ok;
}

View* FindView(uintptr_t address) {
    for (View& view : g_views)
        if (address >= view.start && address < view.start + view.size) return &view;
    return nullptr;
}

// Gives every block of [first, last) memory
bool FillBlocks(size_t first, size_t last) {
    for (size_t block = first; block < last; block++) {
        if (g_blocks[block]) continue;
        if (g_pool_left < kBlock) {
            void* chunk = aligned_alloc(kBlock, kPoolChunk);
            if (!chunk) {
                REXSYS_ERROR("Out of memory: {} MB of guest memory in use", g_committed >> 20);
                return false;
            }
            u8* shared = Share(chunk, kPoolChunk);
            if (!shared) {
                free(chunk);
                return false;
            }
            g_pool = shared;
            g_pool_left = kPoolChunk;
        }
        std::memset(g_pool, 0, kBlock);
        g_blocks[block] = reinterpret_cast<uintptr_t>(g_pool);
        g_pool += kBlock;
        g_pool_left -= kBlock;
        g_committed += kBlock;
        nx::g_stats.guest_memory = g_committed;
    }
    return true;
}

bool IsMapped(uintptr_t address) {
    auto it = g_pieces.upper_bound(address);
    if (it == g_pieces.begin()) return false;
    --it;
    return address < it->first + it->second.size;
}

bool Commit(View& view, uintptr_t start, uintptr_t end) {
    if (view.offset >= kPhysicalStart) return true; // there from the beginning
    const size_t first = (view.offset + (start - view.start)) / kBlock;
    const size_t last = (view.offset + (end - view.start) + kBlock - 1) / kBlock;
    if (!FillBlocks(first, last)) return false;
    const auto address_of = [&](size_t block) { return view.start + (block * kBlock - view.offset); };
    for (size_t block = first; block < last;) {
        if (IsMapped(address_of(block))) {
            block++;
            continue;
        }
        // One call for blocks that are neighbours in the heap too
        size_t count = 1;
        while (block + count < last && g_blocks[block + count] == g_blocks[block] + count * kBlock &&
               !IsMapped(address_of(block + count)))
            count++;
        if (!Map(address_of(block), g_blocks[block], count * kBlock)) return false;
        block += count;
    }
    return true;
}

} // namespace

size_t GetPageSize() {
    return kPage;
}

size_t GetAllocationGranularity() {
    return kPage;
}

bool IsWritableExecutableMemorySupported() {
    return false;
}

void* AllocFixed(void* base_address, size_t length, AllocationType allocation_type, PageAccess access) {
    std::lock_guard lock(g_mutex);
    const auto address = reinterpret_cast<uintptr_t>(base_address);
    const uintptr_t start = address & ~(kPage - 1);
    const uintptr_t end = rex::RoundUpNonZero(address + length, kPage);
    View* view = base_address ? FindView(start) : nullptr;
    if (!view || end > view->start + view->size) {
        REXSYS_ERROR("AllocFixed outside of guest memory: {} {:#x}", base_address, length);
        return nullptr;
    }
    if (allocation_type == AllocationType::kReserve) return base_address;
    // The register blocks of the GPU and the sound chip: the game must fault there, not read memory
    if (access == PageAccess::kNoAccess && view->offset >= kPhysicalStart) return Unmap(start, end) ? base_address : nullptr;
    return Commit(*view, start, end) ? base_address : nullptr;
}

bool DeallocFixed(void*, size_t, DeallocationType) {
    return true;
}

bool Protect(void*, size_t, PageAccess, PageAccess* out_old_access) {
    if (out_old_access) *out_old_access = PageAccess::kReadWrite;
    return true;
}

bool QueryProtect(void* base_address, size_t& length, PageAccess& out_access) {
    MemoryInfo info;
    u32 page;
    const auto address = reinterpret_cast<uintptr_t>(base_address);
    length = 0;
    out_access = PageAccess::kNoAccess;
    if (R_FAILED(svcQueryMemory(&info, &page, address)) || info.type == MemType_Unmapped) return false;
    length = info.addr + info.size - address;
    if (info.perm & Perm_W)
        out_access = PageAccess::kReadWrite;
    else if (info.perm & Perm_X)
        out_access = PageAccess::kExecuteReadOnly;
    else if (info.perm & Perm_R)
        out_access = PageAccess::kReadOnly;
    return true;
}

FileMappingHandle CreateFileMappingHandle(const std::filesystem::path&, size_t length, PageAccess, bool) {
    std::lock_guard lock(g_mutex);
    if (g_exists || length < kPhysicalStart + kPhysicalSize) return kFileMappingHandleInvalid;
    if (Self() == INVALID_HANDLE) {
        REXSYS_ERROR("The launcher gave no process handle, so guest memory can't be mapped");
        return kFileMappingHandleInvalid;
    }
    // Aligned to 2 MB on both sides, the kernel can use large pages
    const size_t size = rex::RoundUpNonZero(kPhysicalSize, size_t{0x200000});
    void* heap = aligned_alloc(0x200000, size);
    if (!heap) {
        REXSYS_ERROR("No room for the 512 MB of the Xbox 360. Start the homebrew menu through a game, not the album.");
        return kFileMappingHandleInvalid;
    }
    g_physical = Share(heap, size);
    if (!g_physical) {
        free(heap);
        return kFileMappingHandleInvalid;
    }
    std::memset(g_physical, 0, kPhysicalSize);
    g_blocks.assign(kPhysicalStart / kBlock, 0);
    g_committed = kPhysicalSize;
    nx::g_stats.guest_memory = g_committed;
    g_exists = true;
    return kTheMapping;
}

std::filesystem::path CreateFileMappingName(std::string_view prefix) {
    return std::filesystem::path(prefix);
}

void RemoveStaleFileMappings(std::string_view) {}

void CloseFileMappingHandle(FileMappingHandle handle, const std::filesystem::path&) {
    std::lock_guard lock(g_mutex);
    if (handle != kTheMapping || !g_exists) return;
    g_exists = false;
    // What is still mapped somewhere can't be freed
    if (!g_pieces.empty()) return;
    FreeChunks();
    g_blocks.clear();
    g_pool = nullptr;
    g_pool_left = 0;
    g_physical = nullptr;
}

void* MapFileView(FileMappingHandle handle, void* base_address, size_t length, PageAccess, size_t file_offset) {
    std::lock_guard lock(g_mutex);
    const auto address = reinterpret_cast<uintptr_t>(base_address);
    if (handle != kTheMapping || !address || (address | length | file_offset) % kPage) return nullptr;
    if (!IsAllowed(address, length)) return nullptr;

    virtmemLock();
    // Free and reserved in one step, or a new thread's stack could land here
    VirtmemReservation* reservation = IsFree(address, length) ? virtmemAddReservation(base_address, length) : nullptr;
    virtmemUnlock();
    if (!reservation) return nullptr;

    const bool is_physical = file_offset >= kPhysicalStart;
    if (is_physical && !Map(address, reinterpret_cast<uintptr_t>(g_physical) + (file_offset - kPhysicalStart), length)) {
        virtmemLock();
        virtmemRemoveReservation(reservation);
        virtmemUnlock();
        return nullptr;
    }
    g_views.push_back({address, length, file_offset, reservation});
    return base_address;
}

bool UnmapFileView(FileMappingHandle, void* base_address, size_t) {
    std::lock_guard lock(g_mutex);
    const auto address = reinterpret_cast<uintptr_t>(base_address);
    const auto view = std::ranges::find(g_views, address, &View::start);
    if (view == g_views.end()) return false;
    if (!Unmap(view->start, view->start + view->size)) return false;
    virtmemLock();
    virtmemRemoveReservation(view->reservation);
    virtmemUnlock();
    g_views.erase(view);
    return true;
}

} // namespace rex::memory
