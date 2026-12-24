// naughty-bear-nx (2026-12-24): a check in the game's physics, before it asks whether two bodies may touch.
// The game's filter (sub_82A8A118) reads each body's flags through the pointer in its broad-phase entry. Once, in level
// 10-4 in an emulator, one of the two pointers led to memory the game never had, and the game stopped there; six more
// runs with the same input went well, so where the bad entry came from isn't known. Such a pair now doesn't touch, and
// the log gets both entries (the first eight times).

#if defined(__SWITCH__)

#include <rex/hook.h>
#include <rex/logging.h>

#include <atomic>
#include <cstdint>

extern "C" bool RexGmIsCommitted(uint64_t window_address);  // sdk/src/core/guest_memory_switch.h

extern "C" REX_FUNC(__imp__sub_82A8A118);

namespace {

constexpr uint32_t kFlags = 212;  // the flags' place in a body, the last word the filter reads

// A bit for each 4 KB page seen with memory behind it, so the lock in RexGmIsCommitted is taken once a page. The game
// gives no memory back (0 MB of decommits in every log), so a bit stays true.
std::atomic<uint32_t> g_pages[0x100000 / 32];

bool PageThere(const uint8_t* base, uint32_t address) {
  const uint32_t page = address >> 12;
  std::atomic<uint32_t>& word = g_pages[page / 32];
  const uint32_t bit = 1u << (page % 32);
  if (word.load(std::memory_order_relaxed) & bit)
    return true;
  if (page < 16 || !RexGmIsCommitted(reinterpret_cast<uint64_t>(base) + address))
    return false;
  word.fetch_or(bit, std::memory_order_relaxed);
  return true;
}

uint32_t Word(const uint8_t* base, uint32_t address) {
  return __builtin_bswap32(*reinterpret_cast<const uint32_t*>(base + address));
}

bool BodyThere(const uint8_t* base, uint32_t entry) {
  if (!PageThere(base, entry))
    return false;
  const uint32_t body = Word(base, entry);
  return !(body & 3) && body < 0xE0000000u && PageThere(base, body + kFlags);
}

void LogEntry(const uint8_t* base, const char* which, uint32_t entry) {
  if (!PageThere(base, entry) || !PageThere(base, entry + 63)) {
    REXLOG_WARN("[physics]   {} entry {:08X}: no memory there", which, entry);
    return;
  }
  uint32_t w[16];
  for (uint32_t i = 0; i < 16; ++i)
    w[i] = Word(base, entry + i * 4);
  REXLOG_WARN("[physics]   {} entry {:08X}: {:08X} {:08X} {:08X} {:08X} {:08X} {:08X} {:08X} {:08X} {:08X} {:08X} "
              "{:08X} {:08X} {:08X} {:08X} {:08X} {:08X}",
              which, entry, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11], w[12], w[13],
              w[14], w[15]);
}

}  // namespace

REX_HOOK_RAW(sub_82A8A118) {
  const uint32_t first = ctx.r4.u32, second = ctx.r5.u32;
  if (BodyThere(base, first) && BodyThere(base, second)) [[likely]] {
    __imp__sub_82A8A118(ctx, base);
    return;
  }
  static std::atomic<uint32_t> times{0};
  if (const uint32_t n = times.fetch_add(1, std::memory_order_relaxed); n < 8) {
    REXLOG_WARN("[physics] a pair with a body that isn't there, left out ({})", n + 1);
    LogEntry(base, "first", first);
    LogEntry(base, "second", second);
  }
  ctx.r3.u64 = 0;  // they don't touch
}

#endif
