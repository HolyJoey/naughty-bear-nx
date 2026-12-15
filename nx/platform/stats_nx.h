// Numbers for the log and the loading screen, counted where things happen.
#pragma once

#include <atomic>
#include <cstdint>

namespace nx {

struct Stats {
    std::atomic<uint64_t> frames{0};        // finished by the game
    std::atomic<uint64_t> last_frame{0};    // when, in ns
    std::atomic<uint64_t> slowest_frame{0}; // in ns, since the last time somebody took it
    std::atomic<uint64_t> bytes_read{0};    // from the game files
    std::atomic<uint64_t> guest_memory{0};  // given to the game, in bytes
    // Memory the graphics code has a copy of (memory_nx.cpp)
    std::atomic<uint64_t> watches_set{0};   // times a range was taken out of a view
    std::atomic<uint64_t> watches_ended{0}; // times a range was put back
    std::atomic<uint64_t> watch_writes{0};  // faults
    std::atomic<uint64_t> watch_reads{0};
    std::atomic<uint64_t> paused_ticks{0};  // HOME menu and sleep, which the game's clock leaves out (system_nx.cpp)
};
extern Stats g_stats;

uint64_t Now(); // ns

} // namespace nx

// Called by the runtime
extern "C" void nxOnFrame();
extern "C" void nxOnWatchFault(bool is_write);
