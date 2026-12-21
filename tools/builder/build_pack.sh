#!/bin/sh
# Builds Naughty Bear for the Switch from YOUR OWN copy of the game (Linux, macOS, Steam Deck).
# Usage: sh build_pack.sh "/path/to/Naughty Bear.iso"      (or the Games on Demand package, or a folder with default.xex)
# The "switch" folder for your SD card appears next to this script.
case "$1" in
  "") echo "Pass your copy of the game: sh build_pack.sh \"/path/to/Naughty Bear.iso\""; exit 1 ;;
  /*) GAME="$1" ;;
  *) GAME="$PWD/$1" ;;
esac
cd "$(dirname "$0")" || exit 1
if ! command -v python3 >/dev/null 2>&1; then
  echo "Python 3 is needed (python3 not found)."
  exit 1
fi
shift
python3 builder/build_pack.py "$GAME" --out . "$@" || { echo "Building failed."; exit 1; }
