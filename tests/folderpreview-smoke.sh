#!/bin/bash
# Folder previews on temporary folders only: render, set, skip-own-icon, clear.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
FP=("$ROOT/mak4" folderpreview)
base="$(mktemp -d)"
tmp="$base/tree"
trap 'rm -rf "$base"' EXIT
mkdir -p "$tmp/four" "$tmp/one" "$tmp/none" "$tmp/dvd/VIDEO_TS" "$tmp/mine" "$tmp/repo/.git" "$tmp/repo/pics"
for s in 16 32 64 128; do cp "$ROOT/assets/oxygen/places/folder/$s.png" "$tmp/four/$s.png"; done
cp "$ROOT/assets/oxygen/places/folder/256.png" "$tmp/one/"
cp "$ROOT/assets/oxygen/places/folder/256.png" "$tmp/dvd/VIDEO_TS/"
cp "$ROOT/assets/oxygen/places/folder/256.png" "$tmp/repo/pics/"
echo text >"$tmp/none/a.txt"
"${FP[@]}" render "$tmp/four" "$base/four.png" | grep -q '4-file'
"${FP[@]}" render "$tmp/dvd" "$base/dvd.png" | grep -q '1-file'
# Ordinary-icon filler tiles fill the remaining grid when thumbnails fail.
printf 'not a png' >"$tmp/none/broken.png"
"${FP[@]}" render "$tmp/none" "$base/none.png" | grep -q '2-file'
# No size limit: a valid image over 5 MiB is previewed.
mkdir "$base/big"; cp "$ROOT/assets/oxygen/places/folder/256.png" "$base/big/small.png"
magick -size 1500x1500 xc: +noise Random "$base/big/large.png"; [[ $(stat -f %z "$base/big/large.png") -gt 5242880 ]]
"${FP[@]}" render "$base/big" "$base/big.png" | grep -q '2-file'
# Symlinks are skipped.
mkdir "$base/links"
cp "$ROOT/assets/oxygen/places/folder/256.png" "$base/links/real.png"
ln -s "$base/links/real.png" "$base/links/link.png"
"${FP[@]}" render "$base/links" "$base/links.png" | grep -q '1-file'
# A custom icon that is not ours must survive set and clear.
osascript -l JavaScript -e "ObjC.import('AppKit'); \$.NSWorkspace.sharedWorkspace.setIconForFileOptions(\$.NSImage.alloc.initWithContentsOfFile('$ROOT/assets/oxygen/places/user-home/256.png'), '$tmp/mine', 0)" >/dev/null
out="$("${FP[@]}" set --recursive "$tmp" | tail -1)"; [[ "$out" == "5 set,"* ]] || { echo "smoke: $out" >&2; exit 1; }
[[ -e "$tmp/four/Icon"$'\r' && -e "$tmp/mine/Icon"$'\r' && ! -e "$tmp/repo/pics/Icon"$'\r' ]]
"${FP[@]}" set "$tmp/four" | grep -q '1 unchanged'
"${FP[@]}" clear --recursive "$tmp" | tail -1 | grep -q '5 cleared'
[[ ! -e "$tmp/four/Icon"$'\r' && -e "$tmp/mine/Icon"$'\r' ]]
echo 'folderpreview smoke: OK'
