#!/bin/bash
# Linux form of tools/build_switch.bat: builds the Switch NRO (app/out/switch/renut.nro) with devkitA64.
# build_switch.sh [extra cmake --build args]; env DEVKITPRO (default: the main project's work/devkitpro), BUILD_DIR,
# JOBS, GUARD_FORMS, IN_PLACE, CMAKE_EXTRA, as the .bat
root=$(cd "$(dirname "$0")/../.." && pwd)
export DEVKITPRO=${DEVKITPRO:-$HOME/naughty-bear-nx/work/devkitpro}
export TMPDIR=${TMPDIR:-$root/out/tmp}; mkdir -p "$TMPDIR"
build=${BUILD_DIR:-$root/app/out/switch}
if [ ! -f "$build/CMakeCache.txt" ]; then
  cmake -S "$root/app" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    "-DCMAKE_TOOLCHAIN_FILE=$root/tools/switch/cmake/switch-devkitA64.cmake" "-DREXSDK_DIR=$root/sdk" \
    "-DDEVKITPRO=$DEVKITPRO" -DPython3_EXECUTABLE=/usr/bin/python3 \
    -DBANJO_GLSLANG_VALIDATOR=/usr/bin/glslangValidator $CMAKE_EXTRA || exit 1
fi
in_place=$IN_PLACE
[ -z "$in_place" ] && [ "${GUARD_FORMS^^}" = ON ] && in_place=OFF
re=""
[ -n "$in_place" ] && ! grep -qix "SASRT_HOT_IN_PLACE:BOOL=$in_place" "$build/CMakeCache.txt" && re="-DSASRT_HOT_IN_PLACE=$in_place"
[ -n "$GUARD_FORMS" ] && ! grep -qix "SASRT_HOT_GUARD_FORMS:BOOL=$GUARD_FORMS" "$build/CMakeCache.txt" && re="$re -DSASRT_HOT_GUARD_FORMS=$GUARD_FORMS"
[ -n "$re" ] && { cmake $re "$build" || exit 1; }
cmake --build "$build" -j ${JOBS:-10} "$@"
