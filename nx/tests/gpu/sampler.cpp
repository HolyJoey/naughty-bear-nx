// A small profiler: loaded into the PC build with GAME_PRELOAD, it samples whatever runs, 500 times per second of CPU
// time, from SAMPLE_AFTER seconds on for 10 seconds. The stacks go to SAMPLE_FILE; sampler.sh makes a table of them.
#include <execinfo.h>
#include <signal.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <thread>

namespace {

constexpr int kDepth = 24, kMost = 100000;
struct Sample {
  int thread, depth;
  void* stack[kDepth];
};
Sample* g_samples;
std::atomic<int> g_count;

void Take(int, siginfo_t*, void*) {
  const int i = g_count++;
  if (i < kMost) {
    g_samples[i].thread = static_cast<int>(syscall(SYS_gettid));
    g_samples[i].depth = backtrace(g_samples[i].stack, kDepth);
  }
}

__attribute__((constructor)) void Start() {
  const char *after = getenv("SAMPLE_AFTER"), *file = getenv("SAMPLE_FILE");
  if (!after || !file) {
    return;
  }
  g_samples = new Sample[kMost];
  void* warm[4];
  backtrace(warm, 4);  // loads what it needs outside the signal
  std::thread([seconds = atoi(after), file] {
    sleep(seconds);
    struct sigaction action {};
    action.sa_sigaction = Take;
    action.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &action, nullptr);
    itimerval timer{{0, 2000}, {0, 2000}};
    setitimer(ITIMER_PROF, &timer, nullptr);
    sleep(10);
    timer = {};
    setitimer(ITIMER_PROF, &timer, nullptr);
    sleep(1);
    FILE* f = fopen(file, "w");
    for (int i = 0; i < g_count && i < kMost; ++i) {
      fprintf(f, "%d", g_samples[i].thread);
      for (int j = 2; j < g_samples[i].depth; ++j) fprintf(f, " %p", g_samples[i].stack[j]);
      fprintf(f, "\n");
    }
    fprintf(f, "maps\n");
    fflush(f);
    std::ifstream maps("/proc/self/maps");
    for (std::string line; std::getline(maps, line);) fprintf(f, "%s\n", line.c_str());
    fclose(f);
  }).detach();
}

}  // namespace
