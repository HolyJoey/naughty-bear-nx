#include "stats_nx.h"

#ifdef __SWITCH__
#include "saltynx_nx.h"
#endif

#include <chrono>
#include <cstdio>

namespace nx {

Stats g_stats;

uint64_t Now() {
    return static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch() / std::chrono::nanoseconds(1));
}

} // namespace nx

extern "C" void nxOnFrame() {
    const uint64_t now = nx::Now();
    const uint64_t before = nx::g_stats.last_frame.exchange(now);
    // Only one thread finishes frames, so a plain compare is enough
    if (before && now - before > nx::g_stats.slowest_frame) nx::g_stats.slowest_frame = now - before;
    nx::g_stats.frames++;
#ifdef __SWITCH__
    nx::saltynx::Frame();
#else
    if (nx::g_stats.frames % 300 == 0)
        fprintf(stderr, "watched memory, all so far: %lu set, %lu ended, faults: %lu writes, %lu reads\n", nx::g_stats.watches_set.load(),
                nx::g_stats.watches_ended.load(), nx::g_stats.watch_writes.load(), nx::g_stats.watch_reads.load());
#endif
}

extern "C" void nxOnWatchFault(bool is_write) {
    (is_write ? nx::g_stats.watch_writes : nx::g_stats.watch_reads)++;
}
