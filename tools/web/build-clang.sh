#!/bin/sh -ex
# Clang and lld 21.1.8 compiled to WebAssembly (WASI), making ARM64 code: the compiler for the builder website. The same
# version as the scripts download from LLVM's releases, so both make the same code (tools/builder/).
# After YoWASP's build.sh (ISC, github.com/YoWASP/clang), with the AArch64 target instead of WebAssembly.
# llvm-21.1.8-wasi.patch is YoWASP's own change to LLVM (Apache-2.0 WITH LLVM-exception, github.com/YoWASP/llvm-project,
# c37f6c36): files, signals and processes, which WASI lacks; nothing of how code is made.
# Everything goes into work/llvm-wasm. Result: nb-build/bin/llvm (clang, ld.lld and more in one), nb-build/usr/include.
mkdir -p "$(dirname "$0")/../../work/llvm-wasm"
PATCH=$(cd "$(dirname "$0")" && pwd)/llvm-21.1.8-wasi.patch
cd "$(dirname "$0")/../../work/llvm-wasm"
if ! [ -d llvm-src ]; then git clone --depth 1 --branch llvmorg-21.1.8 https://github.com/llvm/llvm-project.git llvm-src; fi
if ! [ -f llvm-src/.wasi-patched ]; then git -C llvm-src apply "$PATCH"; touch llvm-src/.wasi-patched; fi
if ! [ -d wasi-sdk-29.0-x86_64-linux ]; then
  curl -L https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-29/wasi-sdk-29.0-x86_64-linux.tar.gz | tar xzf -
fi
W=$PWD/wasi-sdk-29.0-x86_64-linux
T=wasm32-wasip1
CF="--sysroot $W/share/wasi-sysroot -mcpu=lime1 -D_WASI_EMULATED_MMAN -flto=thin"
LF="--sysroot $W/share/wasi-sysroot -lwasi-emulated-mman -Wl,--max-memory=4294967296 -Wl,-z,stack-size=8388608,--stack-first -flto=thin -Wl,--strip-all"
cat > Toolchain-NB.cmake <<END
set(CMAKE_SYSTEM_NAME WASI)
set(CMAKE_SYSTEM_VERSION 1)
set(CMAKE_SYSTEM_PROCESSOR wasm32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_C_COMPILER $W/bin/clang)
set(CMAKE_C_COMPILER_TARGET $T)
set(CMAKE_CXX_COMPILER $W/bin/clang++)
set(CMAKE_CXX_COMPILER_TARGET $T)
set(CMAKE_LINKER $W/bin/wasm-ld)
set(CMAKE_AR $W/bin/ar)
set(CMAKE_RANLIB $W/bin/ranlib)
set(CMAKE_C_FLAGS "$CF")
set(CMAKE_CXX_FLAGS "$CF")
set(CMAKE_EXE_LINKER_FLAGS "$LF")
END
if ! [ -f tblgen/bin/llvm-tblgen -a -f tblgen/bin/clang-tblgen ]; then
  cmake -G Ninja -B tblgen -S llvm-src/llvm -DCMAKE_BUILD_TYPE=Release -DLLVM_TARGETS_TO_BUILD=AArch64 \
    -DLLVM_ENABLE_PROJECTS=clang -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF \
    -DCLANG_INCLUDE_TESTS=OFF -DCMAKE_C_COMPILER=clang-21 -DCMAKE_CXX_COMPILER=clang++-21
  cmake --build tblgen --target llvm-tblgen --target clang-tblgen
fi
cmake -G Ninja -B nb-build -S llvm-src/llvm -DCMAKE_TOOLCHAIN_FILE=$PWD/Toolchain-NB.cmake \
  -DLLVM_NATIVE_TOOL_DIR=$PWD/tblgen/bin -DCMAKE_BUILD_TYPE=MinSizeRel -DLLVM_ENABLE_ASSERTIONS=OFF \
  -DLLVM_BUILD_SHARED_LIBS=OFF -DLLVM_ENABLE_PIC=OFF -DLLVM_BUILD_STATIC=ON -DLLVM_ENABLE_THREADS=OFF \
  -DLLVM_BUILD_RUNTIME=OFF -DLLVM_BUILD_TOOLS=OFF -DLLVM_INCLUDE_UTILS=OFF -DLLVM_BUILD_UTILS=OFF \
  -DLLVM_INCLUDE_RUNTIMES=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF \
  -DLLVM_INCLUDE_DOCS=OFF -DLLVM_TARGETS_TO_BUILD=AArch64 -DLLVM_DEFAULT_TARGET_TRIPLE=aarch64-none-elf \
  -DLLVM_TOOL_LLVM_DRIVER_BUILD=ON -DLLVM_ENABLE_PROJECTS="clang;lld" -DCLANG_ENABLE_ARCMT=OFF \
  -DCLANG_ENABLE_STATIC_ANALYZER=OFF -DCLANG_INCLUDE_TESTS=OFF -DCLANG_BUILD_TOOLS=OFF -DCLANG_BUILD_EXAMPLES=OFF \
  -DCLANG_INCLUDE_DOCS=OFF -DCLANG_LINKS_TO_CREATE="clang;clang++" -DLLD_BUILD_TOOLS=OFF \
  -DLLVM_PARALLEL_LINK_JOBS=1 -DLLVM_TOOL_LLVM_GSYMUTIL_BUILD=OFF -DCLANG_TOOL_CLANG_INSTALLAPI_BUILD=OFF -DDEFAULT_SYSROOT=/usr -DCLANG_RESOURCE_DIR=/usr
cmake --build nb-build --target llvm-driver
cmake --build nb-build --target clang-resource-headers
ls -la nb-build/bin
