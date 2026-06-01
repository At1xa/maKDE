#!/bin/bash
# Live Finder folder-preview measurement. Uses a throwaway folder tree, opens it in
# Finder in icon view, samples Finder while the runtime renders, and reports the time
# until every preview appears and which threads did the work (the main thread must not
# do the directory scans or thumbnail work). Not part of `make test`: it touches Finder.
#
# Usage: tests/preview-live.sh [FOLDERS] [IMAGES] [IMAGE_SIZE]
#   Heavy images (default 6000 px) keep workers busy long enough for `sample Finder` to
#   catch preview:: frames; pass a smaller size for a quicker wall-clock number.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
mkdir -p "$ROOT/research/local/preview-live"
folders=${1:-24}
images=${2:-6}
size=${3:-6000}
base="$(mktemp -d "${TMPDIR:-/tmp}/mak4-live.XXXXXXXX")"
tree="$base/live"
mkdir -p "$tree"
close_window() {
  osascript -e "tell application \"Finder\" to close (every window whose name contains \"live\")" >/dev/null 2>&1 || true
}
trap 'close_window; rm -rf "$base"' EXIT
echo "Building $((folders * images)) ${size}px images in $folders folders..."
/opt/homebrew/bin/magick -size "${size}x${size}" gradient:red-blue "$base/src.jpg"
for i in $(seq -w 1 "$folders"); do
  d="$tree/folder-$i"; mkdir "$d"
  for j in $(seq 1 "$images"); do cp "$base/src.jpg" "$d/image-$j.jpg"; done
done

stat_field() { # FIELD -> the number before it in the last status line
  "$ROOT/mak4" folderpreview status 2>/dev/null | tail -1 |
    grep -oE "[0-9]+ $1" | head -1 | grep -oE '^[0-9]+' || true
}
rm -rf "$HOME/Library/Caches/mak4/thumbnails"
"$ROOT/mak4" folderpreview off >/dev/null
"$ROOT/mak4" folderpreview on >/dev/null
# "with previews" starts at 0 even though "folders seen" counts folders Finder asked
# about in earlier runs.
before_seen=$(stat_field "folders seen"); before_seen=${before_seen:-0}
echo "Baseline: $before_seen folders seen; previews reset. Rendering (cold cache)..."

sample_file="$base/finder.sample.txt"
start=$(python3 -c 'import time;print(time.time())')
( sample Finder 10 -f "$sample_file" >/dev/null 2>&1 || true ) &
sampler=$!
open "$tree"
# Ask for a big icon view so Finder requests previews at a size worth rendering.
osascript <<APPLESCRIPT >/dev/null 2>&1 || true
tell application "Finder"
  set w to front window
  set current view of w to icon view
  set toolbar visible of w to false
  set bounds of w to {60, 60, 1180, 820}
end tell
APPLESCRIPT

ready=0
for _ in $(seq 1 600); do
  seen=$(stat_field "folders seen"); seen=${seen:-0}
  with=$(stat_field "with previews"); with=${with:-0}
  waiting=$(stat_field "waiting"); waiting=${waiting:-1}
  if (( seen - before_seen >= folders && with >= folders && waiting == 0 )); then
    ready=1; break
  fi
  sleep 0.1
done
end=$(python3 -c 'import time;print(time.time())')
wall=$(python3 -c "print(f'{$end-$start:.2f}')")
echo "Time until every preview appeared: ${wall}s (ready=$ready)"
"$ROOT/mak4" folderpreview status 2>/dev/null | tail -1

# Window screenshot as visible evidence (never the full screen). Take the frontmost
# shareable Finder window big enough to be a browser window (icon view is ~1120x760).
win=$(/private/var/folders/yb/g3t_4r_d2y77vsgwfx64h9z00000gn/T/opencode/winls Finder 2>/dev/null |
  awk '$0 ~ /share=1/ { for (i = 1; i <= NF; i++) if ($i ~ /^[0-9]+x[0-9]+$/) { split($i, d, "x"); if (d[1] >= 500 && d[2] >= 300) { print $1; exit } } }')
if [[ -n $win ]]; then
  screencapture -x -o -l "$win" "$ROOT/research/local/preview-live/preview-live-window.png"
  echo "Finder window screenshot: research/local/preview-live/preview-live-window.png (window $win)"
else
  echo "No shareable Finder window found for a screenshot."
fi

wait "$sampler" 2>/dev/null || true
close_window
if [[ -f $sample_file ]]; then
  cp "$sample_file" "$ROOT/research/local/preview-live/finder-preview.sample.txt"
  echo "Finder sample: research/local/preview-live/finder-preview.sample.txt"
  echo "Threads running preview:: code in the sample (main thread must not appear):"
  # Thread headers look like "  1234 Thread_5678: Main Thread ..." or "  1234 Thread_5678".
  awk '
    /^[[:space:]]*[0-9]+ Thread_[0-9A-Fa-f]+/ {
      t=$2
      if (/Main Thread/) t="Main Thread"
      else t=(t ~ /:/ ? t : t " (" $3 ")")
    }
    /preview::/ { if (t) print t }
  ' "$sample_file" | sort | uniq -c | sort -rn || true
  echo "Main-thread preview:: frame count: $(awk '
    /^[[:space:]]*[0-9]+ Thread_[0-9A-Fa-f]+/ { m=/Main Thread/ }
    m && /preview::/ { c++ } END { print c+0 }
  ' "$sample_file")"
fi
