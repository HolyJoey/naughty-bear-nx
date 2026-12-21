#!/bin/sh
# Builds rexglue-lite for WebAssembly (WASI): rexglue 0.15.0's code generator with a light XEX loader, no Xbox runtime.
# Needs: work/wasm/src/wasi-sdk-29.0-x86_64-linux and its LLVM source (work/wasm/src/yowasp-clang/llvm-src, see
# build-clang.sh), work/rexglue-sdk (tools/setup_sdk.sh: its source, submodules and build give version.h and the
# embedded templates). Result: work/lite-wasm/rexglue-lite (a .wasm). Run it: node tools/web/wasi-run.mjs <it> <manifest> 1
set -eu
cd "$(dirname "$0")/../.."
ROOT=$PWD
W=$ROOT/work/wasm/src/wasi-sdk-29.0-x86_64-linux
SYS=$W/share/wasi-sysroot
LLVM=$ROOT/work/wasm/src/yowasp-clang/llvm-src
RT=$ROOT/work/wasm/rt-eh

# 1. libc++ and libc++abi with WebAssembly exceptions (wasi-sdk's have none), and libunwind's wasm part.
if [ ! -f "$RT/lib/libunwind.a" ]; then
  cmake -G Ninja -S "$LLVM/runtimes" -B work/wasm/rt-build -DCMAKE_TOOLCHAIN_FILE="$W/share/cmake/wasi-sdk-p1.cmake" \
    -DCMAKE_SYSROOT="$SYS" -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_INSTALL_PREFIX="$RT" \
    -DCMAKE_C_FLAGS=-fwasm-exceptions -DCMAKE_CXX_FLAGS=-fwasm-exceptions -DCMAKE_C_COMPILER_WORKS=ON -DCMAKE_CXX_COMPILER_WORKS=ON \
    -DLLVM_ENABLE_RUNTIMES="libcxx;libcxxabi" -DLIBCXX_USE_COMPILER_RT=ON -DLIBCXXABI_USE_COMPILER_RT=ON \
    -DLIBCXX_ENABLE_SHARED=OFF -DLIBCXXABI_ENABLE_SHARED=OFF \
    -DLIBCXX_ENABLE_THREADS=ON -DLIBCXXABI_ENABLE_THREADS=ON -DLIBCXX_HAS_PTHREAD_API=ON -DLIBCXXABI_HAS_PTHREAD_API=ON \
    -DLIBCXX_ENABLE_EXCEPTIONS=ON -DLIBCXXABI_ENABLE_EXCEPTIONS=ON -DLIBCXXABI_USE_LLVM_UNWINDER=OFF -DLIBCXX_CXX_ABI=libcxxabi \
    -DLIBCXX_ENABLE_TIME_ZONE_DATABASE=OFF -DLIBCXX_INCLUDE_BENCHMARKS=OFF -DLIBCXX_INCLUDE_TESTS=OFF \
    -DLIBCXXABI_INCLUDE_TESTS=OFF -DLIBCXXABI_SILENT_TERMINATE=ON -DLIBCXX_ENABLE_STATIC_ABI_LIBRARY=ON
  ninja -C work/wasm/rt-build install
  "$W/bin/clang" --target=wasm32-wasip1 --sysroot="$SYS" -fwasm-exceptions -Os -std=c23 -DNDEBUG -D_LIBUNWIND_HIDE_SYMBOLS \
    -D_LIBUNWIND_HAS_NO_THREADS -I "$LLVM/libunwind/include" -c "$LLVM/libunwind/src/Unwind-wasm.c" -o work/wasm/rt-build/Unwind-wasm.o
  "$W/bin/llvm-ar" rcs "$RT/lib/libunwind.a" work/wasm/rt-build/Unwind-wasm.o
fi

# 2. rexglue 0.15.0 with the patch, in its own worktree.
if [ ! -d work/rexglue-web ]; then
  git -C work/rexglue-sdk worktree add --detach ../rexglue-web v0.15.0
  for s in cli11 excrypt inja libmspack simde spdlog tomlplusplus xxHash; do
    rmdir work/rexglue-web/thirdparty/$s && ln -s ../../rexglue-sdk/thirdparty/$s work/rexglue-web/thirdparty/$s
  done
  git -C work/rexglue-web apply "$ROOT/tools/web/rexglue-lite/rexglue-lite.patch"
fi

# 3. rexglue-lite.
cmake -G Ninja -S tools/web/rexglue-lite -B work/lite-wasm -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$W/share/cmake/wasi-sdk-p1.cmake" -DCMAKE_SYSROOT="$SYS" \
  -DCMAKE_C_FLAGS=-fwasm-exceptions -DCMAKE_CXX_FLAGS="-fwasm-exceptions -nostdinc++ -isystem $RT/include/c++/v1" \
  -DCMAKE_EXE_LINKER_FLAGS="-nostdlib++ -L$RT/lib -lc++ -lc++abi -lunwind" \
  -DREXGLUE_ROOT="$ROOT/work/rexglue-web" -DREXGLUE_GENERATED="$ROOT/work/rexglue-sdk/out/build/linux-amd64"
ninja -C work/lite-wasm
