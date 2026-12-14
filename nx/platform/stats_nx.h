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
};
extern Stats g_stats;

uint64_t Now(); // ns

} // namespace nx

extern "C" void nxOnFrame(); // called by the runtime's command processor
