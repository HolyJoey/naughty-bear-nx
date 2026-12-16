// The GPU profile: with the profile file there, the GPU writes the time after every draw, dispatch, copy and barrier,
// and every 30 pictures the log lists what took the most of its time. Each picture waits for the GPU to finish, so
// the frame rate drops a little; the times are those of the GPU.
#include "objects.h"

#include <sys/stat.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace dkvk {

namespace {

constexpr uint32_t kMarks = 1 << 15;  // a picture's
constexpr uint32_t kEvery = 30;  // in a level that is about 20 s

struct Label {
  std::string name;
  double ns = 0, longest = 0;
  uint64_t count = 0;
};

std::mutex g_mutex;
Memory g_memory;
std::vector<uint32_t> g_marks;  // the label of each mark of this picture
std::vector<Label> g_labels;
std::unordered_map<std::string, uint32_t> g_ids;
uint32_t g_pictures = 0;
bool g_on = false;

}  // namespace

bool ProfileOn() {
  static std::once_flag once;
  std::call_once(once, [] {
    struct stat st;
    if (!g_options.profile_file.empty() && stat(g_options.profile_file.c_str(), &st) == 0 &&
        CreateMemory(kMarks * 16, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, g_memory) == VK_SUCCESS) {
      g_on = true;
      g_marks.reserve(kMarks);
      Log("GPU profile on");
    }
  });
  return g_on;
}

void ProfileMark(DkCmdBuf cmd, const std::string& label) {
  if (!ProfileOn()) {
    return;
  }
  std::lock_guard lock(g_mutex);
  if (g_marks.size() >= kMarks) {
    return;
  }
  auto [it, added] = g_ids.try_emplace(label, static_cast<uint32_t>(g_labels.size()));
  if (added) {
    g_labels.push_back({label});
  }
  dkCmdBufReportCounter(cmd, DkCounter_Timestamp, g_memory.gpu + g_marks.size() * 16);
  g_marks.push_back(it->second);
}

void ProfilePicture() {
  if (!g_on) {
    return;
  }
  dkQueueWaitIdle(g_device.queue);
  std::lock_guard lock(g_mutex);
  // The time from one mark to the next is the work between them, of the later mark's label
  // Marks of command buffers the GPU has not run yet are still 0 (cleared after reading): those are left out
  auto* reports = reinterpret_cast<volatile uint64_t*>(g_memory.cpu);
  for (size_t i = 1; i < g_marks.size(); ++i) {
    const uint64_t before = reports[(i - 1) * 2 + 1], after = reports[i * 2 + 1];
    Label& label = g_labels[g_marks[i]];
    label.count++;
    if (!before || !after || after <= before) {
      continue;
    }
    const double ns = static_cast<double>(dkTimestampToNs(after - before));
    if (ns > 200e6) {
      continue;
    }
    label.ns += ns;
    if (ns > label.longest) {
      label.longest = ns;
    }
  }
  for (size_t i = 0; i < g_marks.size() * 2; ++i) reports[i] = 0;
  g_marks.clear();
  if (++g_pictures % kEvery) {
    return;
  }
  double total = 0;
  for (const Label& l : g_labels) total += l.ns;
  std::vector<const Label*> top;
  for (const Label& l : g_labels) top.push_back(&l);
  std::sort(top.begin(), top.end(), [](const Label* a, const Label* b) { return a->ns > b->ns; });
  Log("GPU profile: %.1f ms of GPU work a picture (the last %u)", total / kEvery / 1e6, kEvery);
  for (size_t i = 0; i < top.size() && i < 16 && top[i]->ns > 0; ++i) {
    Log("GPU profile: %6.2f ms, %5.1f times a picture, longest %.2f ms: %s", top[i]->ns / kEvery / 1e6,
        static_cast<double>(top[i]->count) / kEvery, top[i]->longest / 1e6, top[i]->name.c_str());
  }
  for (Label& l : g_labels) l.ns = 0, l.longest = 0, l.count = 0;
}

}  // namespace dkvk
