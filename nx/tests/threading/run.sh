#!/usr/bin/env bash
# Runs the Switch threading code on the PC with both sanitizers. The kernel calls are stand-ins (shim/switch.h), so
# suspending another thread is not covered.
# ThreadSanitizer reports one "thread leak": the last ended thread, which is only freed by the next Thread::Create.
set -u
T=$(dirname "$(realpath "$0")"); P=$T/../../..
out_dir=$P/work/nxtest/threading; mkdir -p "$out_dir"
cd "$P/work/rexglue-nx" || exit 1
T=$(dirname "$(realpath "$0")"); P=$T/../../..
for san in thread address,undefined; do
  out=$out_dir/test-${san%%,*}; rm -f "$out"
  clang++-21 -std=c++23 -g -O1 -fsanitize=$san -DSPDLOG_USE_STD_FORMAT -I$T/shim -Iinclude -Isrc -Isrc/base $(for d in thirdparty/*/include; do echo -I$d; done) \
    $T/test.cpp $P/nx/platform/threading_nx.cpp src/base/threading.cpp src/base/timer_queue.cpp src/base/clock_posix.cpp -o "$out" -lpthread 2>&1 | grep -E 'error|undefined' | head
  echo "== $san"; timeout 250 "$out" > "$out.txt" 2>&1; echo "exit $?"; head -45 "$out.txt"
done
