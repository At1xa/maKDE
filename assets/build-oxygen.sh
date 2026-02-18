#!/bin/bash
# Builds assets/oxygen/CATEGORY/NAME/SIZE.png from KDE's oxygen-icons checkout.
#   assets/build-oxygen.sh [CATEGORY/NAME...]   (default: every icon in themes/*.tsv)
# Per size: Oxygen's own PNG where one exists (the small ones are hand-hinted);
# otherwise its hand-made small SVG for <=64 px, or its high-definition SVG
# (falling back to the regular SVG), rendered with rsvg-convert. Up to 1024 px.
set -euo pipefail
HERE="$(cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(dirname -- "$HERE")"
ICONS="${OXYGEN_ICONS:-$ROOT/oxygen-icons}"
OUT="$HERE/oxygen"
[[ -d "$ICONS/scalable" ]] || {
  echo "oxygen-icons checkout not found: $ICONS (set OXYGEN_ICONS)" >&2
  echo "git clone --depth 1 https://github.com/KDE/oxygen-icons.git" >&2
  exit 1
}
command -v rsvg-convert >/dev/null || { echo 'rsvg-convert is required (brew install librsvg)' >&2; exit 1; }
svg() { # DIR NAME -> first existing .svgz/.svg
  local f
  for f in "$1/$2.svgz" "$1/$2.svg"; do [[ -f "$f" ]] && { echo "$f"; return 0; }; done
  return 1
}
# KDE 4 drew SVG icons with Qt 4's QtSvg (SVG Tiny), which skips pattern fills.
# Oxygen's folders lay a "sand" bitmap pattern over the body, meant to be blended
# with lighten against BackgroundImage; renderers without BackgroundImage (rsvg)
# draw the raw grain as white specks. Drop pattern-filled shapes, as KDE 4 did.
qt4svg() { # FILE.svg[z] -> SVG on stdout
  { [[ $1 == *.svgz ]] && gunzip -c "$1" || cat "$1"; } | python3 -c '
import re, sys
s = sys.stdin.read()
ids = set(re.findall(r"<pattern\b[^>]*?\bid=\"([^\"]+)\"", s, re.S))
def drop(m):
    return "" if any("url(#%s)" % i in m.group(0) for i in ids) else m.group(0)
sys.stdout.write(re.sub(r"<(?:path|rect|ellipse|circle|polygon)\b[^>]*?/>", drop, s, flags=re.S))'
}
build() {
  local category="${1%%/*}" name="${1#*/}" dir="$OUT/$1" size src made=0
  rm -rf "$dir"
  mkdir -p "$dir"
  for size in 16 22 32 48 64 128 256 512 1024; do
    src="$ICONS/${size}x${size}/$category/$name.png"
    if [[ -f "$src" ]]; then cp "$src" "$dir/$size.png"; made=$((made + 1)); continue; fi
    if (( size <= 64 )) && src="$(svg "$ICONS/scalable/$category/small/${size}x${size}" "$name")"; then :
    elif (( size >= 128 )) && src="$(svg "$ICONS/scalable/$category/hidef" "$name")"; then :
    elif src="$(svg "$ICONS/scalable/$category" "$name")"; then :
    else continue
    fi
    qt4svg "$src" | rsvg-convert -w "$size" -h "$size" -o "$dir/$size.png"
    made=$((made + 1))
  done
  (( made > 0 )) || { rmdir "$dir"; echo "missing Oxygen icon: $1" >&2; return 1; }
  echo "$1: $made sizes"
}
if [[ $# -eq 0 ]]; then
  set -- $(cat "$ROOT"/themes/*.tsv | grep -v '^#' | awk -F'\t' 'NF >= 3 {print $3}' | sort -u)
fi
failed=0
for icon in "$@"; do build "$icon" || failed=1; done
cp "$ICONS/COPYING" "$OUT/COPYING"
printf 'Oxygen icons from KDE oxygen-icons (%s), LGPL-3.0-or-later; see COPYING.\n' \
  "$(git -C "$ICONS" log -1 --format='%h' 2>/dev/null || echo unknown)" >"$OUT/SOURCE.txt"
exit "$failed"
