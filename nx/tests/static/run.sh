#!/usr/bin/env bash
# The Switch program on the PC: every module linked into one file, the port's memory, threads, files and module table, no
# renderer. Needs the PC builds of the SDK and the game. Steer it with lines in work/run/pad.txt (see pc/src/pad_script.cpp).
set -eu
P=$(realpath "$(dirname "$(realpath "$0")")/../../..")
cmake -G Ninja -S "$P/nx" -B "$P/work/build-static" -DCMAKE_C_COMPILER=clang-21 -DCMAKE_CXX_COMPILER=clang++-21 > /dev/null
cmake --build "$P/work/build-static"
mkdir -p "$P/work/run"; cd "$P/work/run"; : > pad.txt
NBNX_PAD_SCRIPT=$PWD/pad.txt exec ../build-static/naughty-bear-static --app.root="$PWD" --title.game_root="$PWD/../game" \
  --ui.driver=sdl3 --hid.drivers=sdl3 --apu.driver=sdl3 "$@"
