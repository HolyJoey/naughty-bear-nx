// Records what the game's code does, for Clang's profile-guided optimisation: linked into the recording NRO only
// (tools/pgo/build.py). LLVM's own profile runtime does the format; this writes it to the SD card, the whole session
// each minute (the counts only grow), through a .tmp file, so that a console switched off keeps the last full one:
//   sdmc:/naughty-bear-pgo/<N>.profraw
// Merge the files with llvm-profdata of the same LLVM version.
#include <stdio.h>
#include <sys/stat.h>
#include <switch.h>
#include "InstrProfiling.h"
#include "InstrProfilingInternal.h"

int __llvm_profile_runtime = 0;  // what the compiled code refers to, to pull the runtime in

// Where the counts are: the linker's markers around the sections (as InstrProfilingPlatformLinux.c, which needs a Linux libc)
#define SECTION(type, what, name)                                        \
  extern type __start_##name[] __attribute__((visibility("hidden"), weak)); \
  extern type __stop_##name[] __attribute__((visibility("hidden"), weak));  \
  type *__llvm_profile_begin_##what(void) { return __start_##name; }     \
  type *__llvm_profile_end_##what(void) { return __stop_##name; }
SECTION(const __llvm_profile_data, data, __llvm_prf_data)
SECTION(const char, names, __llvm_prf_names)
SECTION(char, counters, __llvm_prf_cnts)
SECTION(char, bitmap, __llvm_prf_bits)
SECTION(const VTableProfData, vtables, __llvm_prf_vtab)
SECTION(const char, vtabnames, __llvm_prf_vns)
SECTION(ValueProfNode, vnodes, __llvm_prf_vnds)
ValueProfNode *CurrentVNode = NULL, *EndVNode = NULL;
int __llvm_write_binary_ids(ProfDataWriter *writer) { return 0; }

static char g_file[64], g_part[72], g_buffer[1 << 18];

static uint32_t Write(ProfDataWriter *self, ProfDataIOVec *parts, uint32_t count) {
  FILE *f = (FILE *)self->WriterCtx;
  static const char zeros[256];
  for (uint32_t i = 0; i < count; ++i) {
    size_t left = parts[i].ElmSize * parts[i].NumElm;
    if (parts[i].Data) {
      if (left && fwrite(parts[i].Data, 1, left, f) != left) return 1;
    } else if (parts[i].UseZeroPadding) {
      for (; left; left -= left < sizeof zeros ? left : sizeof zeros)
        if (!fwrite(zeros, left < sizeof zeros ? left : sizeof zeros, 1, f)) return 1;
    } else if (left && fseek(f, (long)left, SEEK_CUR)) {
      return 1;
    }
  }
  return 0;
}

static void Dump(void) {
  FILE *f = fopen(g_part, "wb");
  if (!f) return;
  setvbuf(f, g_buffer, _IOFBF, sizeof g_buffer);
  ProfDataWriter writer = {Write, f};
  const int bad = lprofWriteData(&writer, NULL, 0);
  if (fclose(f) || bad) return;
  remove(g_file);
  rename(g_part, g_file);
}

static void Loop(void *unused) {
  (void)unused;
  svcSleepThread(30000000000ll);  // the port has the card mounted by now
  mkdir("sdmc:/naughty-bear-pgo", 0777);
  struct stat st;
  for (int n = 1; n < 10000; ++n) {
    snprintf(g_file, sizeof g_file, "sdmc:/naughty-bear-pgo/%d.profraw", n);
    if (stat(g_file, &st)) break;
  }
  snprintf(g_part, sizeof g_part, "%s.tmp", g_file);
  for (;;) {
    Dump();
    svcSleepThread(60000000000ll);
  }
}

__attribute__((constructor, used)) static void Start(void) {
  static Thread thread;
  if (R_SUCCEEDED(threadCreate(&thread, Loop, NULL, NULL, 0x8000, 0x3B, -2))) threadStart(&thread);
}
