#include "stats_nx.h"

#ifdef __SWITCH__
#include "saltynx_nx.h"
#endif

#include <chrono>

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
#endif
}
