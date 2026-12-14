#!/usr/bin/env bash
# Runs the ARM64 parts of the port on an emulated CPU like the Switch's. Unpacks the emulator and libraries into
# work/arm64, installs nothing.
#   run.sh fiber   the port's fibers
#   run.sh ppc     the SDK's tests of every recompiled PowerPC instruction (about 5 minutes to build)
set -eu
T=$(dirname "$(realpath "$0")"); P=$(realpath "$T/../../.."); A=$P/work/arm64; S=$A/usr/aarch64-linux-gnu
if [ ! -x "$A/usr/bin/qemu-aarch64" ]; then
  mkdir -p "$P/work/debs/arm" "$A"; cd "$P/work/debs/arm"
  apt-get download qemu-user libc6-arm64-cross libc6-dev-arm64-cross linux-libc-dev-arm64-cross libstdc++-14-dev-arm64-cross \
    libstdc++6-arm64-cross libgcc-s1-arm64-cross libgcc-14-dev-arm64-cross
  for deb in *.deb; do dpkg-deb -x "$deb" "$A"; done
fi
SDK=$P/work/rexglue-nx; TP=$P/work/rexglue-sdk/thirdparty; G=$A/usr/lib/gcc-cross/aarch64-linux-gnu/14
CXX="clang++-21 --target=aarch64-linux-gnu"
FLAGS="-std=c++23 -O2 -march=armv8-a+crc+crypto -mtune=cortex-a57 -fno-strict-aliasing -w -nostdinc++
  -isystem $S/include/c++/14 -isystem $S/include/c++/14/aarch64-linux-gnu -isystem $S/include
  -I$SDK/include -I$SDK/src -I$P/work/build-nx/include -I$T -isystem $TP -isystem $TP/simde -isystem $TP/catch2/extras"
LINK="-fuse-ld=lld-21 -B$G -B$S/lib -L$G -L$S/lib -Wl,--sysroot=$A"
emulate() { "$A/usr/bin/qemu-aarch64" -cpu cortex-a57 -L "$S" "$@"; }

case ${1:-fiber} in
fiber)
  mkdir -p "$P/work/nxtest"
  $CXX $FLAGS $LINK "$T/fiber.cpp" "$P/nx/platform/fiber_nx.cpp" -o "$P/work/nxtest/fiber-arm64"
  emulate "$P/work/nxtest/fiber-arm64"
  ;;
ppc)
  O=$P/work/nxtest/ppc; B=$SDK/tools/binutils/powerpc-none-elf; mkdir -p "$O"/{obj,bin,gen,arm}
  for source in "$SDK"/tests/ppc/asm/*.s; do
    name=$(basename "$source" .s)
    $B-as -a32 -be -mregnames -mpower7 -maltivec -mvsx -mvmx128 -R -o "$O/obj/$name.o" "$source"
    $B-ld -A powerpc:common32 -melf32ppc -EB -nostdlib --oformat=binary -Ttext=0x82010000 -e 0x82010000 \
      -o "$O/bin/$name.bin" "$O/obj/$name.o"
    $B-nm --numeric-sort "$O/obj/$name.o" > "$O/bin/$name.map"
  done
  "$P/work/rexglue-sdk/out/install/linux-amd64/bin/rexglue" recompile-tests --output="$O/gen" --bin-dir="$O/bin" \
    --asm-dir="$SDK/tests/ppc/asm" --case-files=8
  # Plain memory in place of the kernel's, so nothing else of the runtime is needed
  for source in "$O"/gen/*.cpp; do
    perl -0pe 's/rex::kernel::GuestAddressSpace& GetPPCTestMemory\(\) \{.*?\n\}\n/TestMemory& GetPPCTestMemory() { static TestMemory memory; return memory; }\n/s;
      s/rex::kernel::GuestAddressSpace/TestMemory/g; s/<rex\/kernel\/heap\.h>/"ppc_memory.h"/; s/<catch2\/catch_test_macros\.hpp>/<catch_amalgamated.hpp>/' \
      "$source" > "$O/arm/$(basename "$source")"
  done
  cd "$O/arm"
  printf '%s\0' *.cpp "$T/ppc_stubs.cpp" "$TP/catch2/extras/catch_amalgamated.cpp" |
    xargs -0 -P"$(nproc)" -I{} sh -c "$(echo $CXX $FLAGS) -I$O/gen -DREX_PHYSICAL_OFFSET_IN_CODE=0 -c {} -o \$(basename {} .cpp).o"
  $CXX $LINK ./*.o -o ppc-arm64
  emulate ./ppc-arm64
  ;;
esac
