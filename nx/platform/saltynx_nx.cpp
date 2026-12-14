// Publishes the frame rate in the format of SaltyNX's NX-FPS plugin, which can't see this game itself: it hooks
// NVN, EGL and Vulkan, and the port draws with deko3d. From our Buckshot Roulette port.
//
// SaltyNX gets into games before their own code runs. Homebrew starts differently, so the port connects to SaltyNX
// itself. Status Monitor then shows the first block in the shared page that starts with the magic number, and takes the
// game as running while plugin_active goes back to true after it cleared it.

#include "saltynx_nx.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

#include <switch.h>

namespace nx::saltynx {

namespace {

// NxFpsSharedBlock in SaltyNX's saltysd_core/source/NX-FPS-Common.hpp
struct __attribute__((packed)) ResolutionCalls {
    u16 width, height, calls;
};

struct __attribute__((packed)) Block {
    u32 magic;
    u8 fps;
    float fps_average;
    bool plugin_active;
    u8 fps_locked, fps_mode, zero_sync, patch_applied, api;
    u32 frame_ticks[10];
    u8 buffers, set_buffers, active_buffers, set_active_buffers, display_sync;
    ResolutionCalls render_calls[8], viewport_calls[8];
    bool force_original_refresh_rate, dont_force_60_in_docked, force_suspend;
    u8 current_refresh_rate;
    float read_speed;
    u8 fps_locked_docked;
    u64 frame_number;
    s8 expected_set_buffers;
};
static_assert(sizeof(Block) == 174);

constexpr u32 kMagic = 0x465053;
constexpr size_t kPageSize = 0x1000;

// Commands of the SaltySD port
constexpr u32 kEndSession = 0, kReserveSharedMemory = 6, kGetSharedMemory = 7;

constexpr Result kLimitReached = 0x10801, kOutOfSessions = 0xE01;

SharedMemory g_page;
std::atomic<Block*> g_block{nullptr};
char g_status[80] = "not tried"; // not a std::string: Connect runs before the global constructors

void SetStatus(const char* status) {
    std::snprintf(g_status, sizeof(g_status), "%s", status);
}

Block* FindBlock(u8* page) {
    for (size_t at = 0; at + sizeof(Block) <= kPageSize; at += 4) {
        auto* block = reinterpret_cast<Block*>(page + at);
        if (block->magic == kMagic) return block;
    }
    return nullptr;
}

void Use(Block* block) {
    block->api = 2; // it knows NVN, EGL and Vulkan; like our other ports this says EGL
    g_block = block;
}

// When a forwarder starts the port, SaltyNX treats it as a game: its page is mapped already, with a block that nobody fills.
bool FindInjected() {
    MemoryInfo info{};
    u32 page_info;
    for (u64 address = 0; R_SUCCEEDED(svcQueryMemory(&info, &page_info, address)); address = info.addr + info.size) {
        if ((info.type & 0xFF) == MemType_SharedMem && (info.perm & Perm_Rw) == Perm_Rw && info.size >= kPageSize && info.size <= 0x10000) {
            if (Block* block = FindBlock(reinterpret_cast<u8*>(info.addr))) {
                Use(block);
                SetStatus("the frame rate goes to the block SaltyNX made");
                return true;
            }
        }
        if (info.addr + info.size <= address) break; // the end of the address space
    }
    return false;
}

// SaltyNX frees the place a moment after we hang up, so this can take a few tries.
Result OpenSm(int times) {
    Result result = 0;
    for (; times > 0; times--)
        for (int i = 0; i < 2000 && R_FAILED(result = smInitialize()); i++) svcSleepThread(1000000);
    return result;
}

} // namespace

void Connect() {
    if (FindInjected()) return;

    // A process may have one connection of its own to a named port, and libnx's "sm:" is that one. Services that are
    // open keep working without it, and nothing else runs yet: close it for a moment.
    Handle port = INVALID_HANDLE;
    int closed = 0;
    Result result = svcConnectToNamedPort(&port, "SaltySD");
    for (; result == kLimitReached && closed < 4; closed++) {
        smExit();
        result = svcConnectToNamedPort(&port, "SaltySD");
    }
    for (int i = 0; i < 200 && result == kOutOfSessions; i++) { // Status Monitor is talking to it
        svcSleepThread(1000000);
        result = svcConnectToNamedPort(&port, "SaltySD");
    }
    if (R_FAILED(result)) {
        std::snprintf(g_status, sizeof(g_status), "no SaltyNX (%#x)", result);
        if (R_FAILED(result = OpenSm(closed))) fatalThrow(result);
        return;
    }

    Service service;
    serviceCreate(&service, port);
    Handle memory = INVALID_HANDLE;
    result = serviceDispatch(&service, kGetSharedMemory, .in_send_pid = true, .out_handle_attrs = {SfOutHandleAttr_HipcCopy},
                             .out_handles = &memory, );
    const u64 size = sizeof(Block);
    u64 offset = UINT64_MAX;
    if (R_SUCCEEDED(result) && R_FAILED(serviceDispatchInOut(&service, kReserveSharedMemory, size, offset, .in_send_pid = true)))
        offset = UINT64_MAX;
    serviceDispatch(&service, kEndSession, .in_send_pid = true);
    serviceClose(&service);
    if (const Result sm = OpenSm(closed); R_FAILED(sm)) fatalThrow(sm); // nothing works without it

    if (R_FAILED(result) || memory == INVALID_HANDLE) {
        std::snprintf(g_status, sizeof(g_status), "SaltyNX gave no shared memory (%#x)", result);
        return;
    }
    shmemLoadRemote(&g_page, memory, kPageSize, Perm_Rw);
    if (R_FAILED(result = shmemMap(&g_page))) {
        std::snprintf(g_status, sizeof(g_status), "SaltyNX's shared memory can't be mapped (%#x)", result);
        shmemClose(&g_page);
        return;
    }
    auto* page = static_cast<u8*>(shmemGetAddr(&g_page));
    Block* block = FindBlock(page);
    if (!block) {
        if (offset % 4 || offset > kPageSize - sizeof(Block)) {
            SetStatus("no room in SaltyNX's shared memory");
            shmemClose(&g_page);
            return;
        }
        block = reinterpret_cast<Block*>(page + offset);
        std::memset(block, 0, sizeof(Block));
        block->magic = kMagic;
    }
    Use(block);
    SetStatus("the frame rate goes to SaltyNX");
}

void Retry() {
    static int tries = 0;
    if (!g_block && tries < 30) {
        tries++;
        FindInjected();
    }
}

void Frame() {
    Block* block = g_block;
    if (!block) return;
    static u64 last = 0, second = 0, number = 0;
    static u32 frames = 0, index = 0;
    const u64 now = armGetSystemTick(), frequency = armGetSystemTickFreq();
    if (last) {
        block->frame_ticks[index] = static_cast<u32>(std::min<u64>(now - last, UINT32_MAX));
        index = (index + 1) % 10;
        u64 sum = 0;
        for (int i = 0; i < 10; i++) sum += block->frame_ticks[i];
        if (sum) block->fps_average = static_cast<float>(frequency) * 10.0f / static_cast<float>(sum);
    } else {
        second = now;
    }
    last = now;
    frames++;
    if (now - second >= frequency) {
        block->fps = static_cast<u8>(std::min<u32>(frames, 255));
        frames = 0;
        second = now;
    }
    block->magic = kMagic; // SaltyNX empties the page when another program starts
    block->frame_number = ++number;
    block->plugin_active = true;
}

const char* Status() {
    return g_status;
}

} // namespace nx::saltynx
