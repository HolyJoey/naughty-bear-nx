// The trail: to find the draw the GPU stops at. With the trail file there, the GPU finishes each draw, dispatch and
// copy before the next and writes its number to memory; when a flush times out (the GPU stopped), the last number
// written says where, and the steps around it are logged with their shaders (work/gpu/glsl/<key>.glsl). Slow.
#include "objects.h"

#include <cstdio>

#include <sys/stat.h>

#include <array>
#include <mutex>

namespace dkvk {

namespace {

struct Step {
  uint32_t number = 0;
  const char* what = "";
  uint64_t shaders[2] = {};  // vertex or compute, fragment
  uint32_t a = 0, b = 0;
};

constexpr uint32_t kSteps = 1 << 16;
std::array<Step, kSteps> g_steps;
std::atomic<uint32_t> g_next{1};
Memory g_memory;
bool g_on = false;

}  // namespace

bool TrailOn() {
  static std::once_flag once;
  std::call_once(once, [] {
    struct stat st;
    if (!g_options.trail_file.empty() && stat(g_options.trail_file.c_str(), &st) == 0 &&
        CreateMemory(DK_MEMBLOCK_ALIGNMENT, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, g_memory) == VK_SUCCESS) {
      g_on = true;
      Log("trail on: the GPU finishes each step before the next");
    }
  });
  return g_on;
}

bool SafeOn() {
  static const bool on = [] {
    struct stat st;
    const bool exists = !g_options.safe_file.empty() && stat(g_options.safe_file.c_str(), &st) == 0;
    if (exists) {
      Log("safe mode on: the GPU finishes everything before each step and drops its caches");
    }
    return exists;
  }();
  return on;
}

bool QuarterOn() {
  static const bool on = [] {
    struct stat st;
    const bool exists = !g_options.quarter_file.empty() && stat(g_options.quarter_file.c_str(), &st) == 0;
    if (exists) {
      Log("quarter test on: draws go to the top left quarter of their targets");
    }
    return exists;
  }();
  return on;
}

void TrailStep(DkCmdBuf cmd, const Pipeline* pipeline, const char* what, uint32_t a, uint32_t b) {
  if (ProfileOn()) {
    char label[96];
    if (pipeline && pipeline->compute) {
      snprintf(label, sizeof(label), "%s %016llx", what, static_cast<unsigned long long>(pipeline->stages[DkStage_Compute].key));
    } else if (pipeline) {
      snprintf(label, sizeof(label), "%s %016llx %016llx", what, static_cast<unsigned long long>(pipeline->stages[DkStage_Vertex].key),
               static_cast<unsigned long long>(pipeline->stages[DkStage_Fragment].key));
    } else {
      snprintf(label, sizeof(label), "%s", what);
    }
    dkCmdBufBarrier(cmd, DkBarrier_Primitives, 0);
    ProfileMark(cmd, label);
  }
  if (!TrailOn()) {
    return;
  }
  const uint32_t number = g_next++;
  Step& step = g_steps[number % kSteps];
  step = {number, what, {}, a, b};
  if (pipeline) {
    step.shaders[0] = pipeline->stages[pipeline->compute ? DkStage_Compute : DkStage_Vertex].key;
    step.shaders[1] = pipeline->compute ? 0 : pipeline->stages[DkStage_Fragment].key;
  }
  // Waits for the draws and dispatches before (not a full barrier: that would start an entry of the command FIFO)
  dkCmdBufBarrier(cmd, DkBarrier_Primitives, 0);
  dkCmdBufReportValue(cmd, number, g_memory.gpu);
}

void TrailReport() {
  if (!g_on) {
    return;
  }
  static std::atomic<bool> once{false};
  if (once.exchange(true)) {
    return;
  }
  const uint32_t done = *reinterpret_cast<volatile uint32_t*>(g_memory.cpu), last = g_next - 1;
  Log("trail: the GPU finished step %u; %u steps were made", done, last);
  for (uint32_t n = done > 3 ? done - 3 : 1; n <= done + 4 && n <= last; ++n) {
    const Step& s = g_steps[n % kSteps];
    if (s.number == n) {
      Log("trail: %s step %u: %s %u %u, shaders %016llx %016llx", n <= done ? "finished" : "not finished", n, s.what, s.a, s.b,
          static_cast<unsigned long long>(s.shaders[0]), static_cast<unsigned long long>(s.shaders[1]));
    }
  }
}

}  // namespace dkvk
