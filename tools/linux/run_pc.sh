#!/bin/bash
# Linux form of tools/run_pc.ps1: runs the PC build muted and minimized for SECONDS, with captures every EVERY seconds,
# into out/pc_runs/<name>/. run_pc.sh <name> [seconds] [extra --key=value ...]; env GAME (default app/assets), EVERY.
root=$(cd "$(dirname "$0")/../.." && pwd)
name=${1:-run}; secs=${2:-90}; shift 2 2>/dev/null
dir=$root/app/out/pc; logs=$root/out/pc_runs/$name
mkdir -p "$logs"; rm -f "$logs/$name.log"
start=$(date +%s)
(cd "$dir" && LD_LIBRARY_PATH="$root/sdk/out/linux-amd64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" exec ./renut --log_file="$logs/$name.log" --audio_mute=true --window_start_minimized=true \
  --fullscreen=false --game_data_root="${GAME:-$root/app/assets}" --user_data_root="$root/out/pc_user" \
  --nfsmw_captura_cada_s=${EVERY:-15} --nfsmw_captura_max=60 --log_file_writer=false "$@" \
  > "$logs/stdout.txt" 2> "$logs/stderr.txt") &
pid=$!
echo "started pid $pid"
while kill -0 $pid 2>/dev/null && [ $(( $(date +%s) - start )) -lt $secs ]; do sleep 2; done
if kill -0 $pid 2>/dev/null; then kill $pid; sleep 2; kill -0 $pid 2>/dev/null && kill -9 $pid; echo "stopped pid $pid after $secs s"
else wait $pid; echo "exited by itself with code $?"; fi
find "$dir" "$dir/capturas" -maxdepth 1 -name '*.png' -newermt "@$start" -exec mv -f {} "$logs/" \; 2>/dev/null
tail -25 "$logs/$name.log" 2>/dev/null
