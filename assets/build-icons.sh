#!/bin/bash
# Builds assets/icons/CATEGORY/NAME/SIZE.png from KDE's oxygen-icons checkout.
#   assets/build-icons.sh [CATEGORY/NAME...]   (default: every icon in themes/*.tsv)
# Per size: Oxygen's own PNG where one exists (the small ones are hand-hinted);
# otherwise its hand-made small SVG for <=64 px, or its high-definition SVG
# (falling back to the regular SVG), rendered with rsvg-convert. Up to 1024 px.
set -euo pipefail
HERE="$(cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(dirname -- "$HERE")"
ICONS="${ICON_DIR:-${OXYGEN_ICONS:-$ROOT/oxygen-icons}}"
OUT="$HERE/icons"
case $ICONS in /*) ;; *) ICONS="$ROOT/$ICONS" ;; esac
[[ -f "$ICONS/index.theme" ]] || { echo "icon theme not found: $ICONS (set ICON_DIR)" >&2; exit 1; }
[[ -x $ROOT/build/icon-lookup ]] || make -s -C "$ROOT" build/icon-lookup
command -v rsvg-convert >/dev/null || { echo 'rsvg-convert is required (brew install librsvg)' >&2; exit 1; }
[[ -x $ROOT/build/svg-filter ]] || make -s -C "$ROOT" build/svg-filter
svg() { # DIR NAME -> first existing .svgz/.svg
  local f
  for f in "$1/$2.svgz" "$1/$2.svg"; do [[ -f "$f" ]] && { echo "$f"; return 0; }; done
  return 1
}
# KDE 4 drew SVG icons with Qt 4's QtSvg (SVG Tiny), which skips pattern fills.
# Oxygen's folders lay a "sand" bitmap pattern over the body, meant to be blended
# with lighten against BackgroundImage; renderers without BackgroundImage (rsvg)
# draw the raw grain as white specks. Drop pattern-filled shapes, as KDE 4 did.
qt4svg() { "$ROOT/build/svg-filter" qt4 "$1"; } # FILE.svg[z] -> SVG on stdout
build() {
  local category="${1%%/*}" name="${1#*/}" dir="$OUT/$1" size src made=0
  rm -rf "$dir"
  mkdir -p "$dir"
  for size in 16 22 32 48 64 128 256 512 1024; do
    # An installed theme: the freedesktop lookup, scaled to the size.
    if [[ ! -d $ICONS/scalable ]]; then
      src=$("$ROOT/build/icon-lookup" "$ICONS" "$name" "$size") || continue
      case $src in
      *.png) sips -z "$size" "$size" "$src" --out "$dir/$size.png" >/dev/null ;;
      *) rsvg-convert -w "$size" -h "$size" -o "$dir/$size.png" "$src" ;;
      esac
      made=$((made + 1))
      continue
    fi
    # Oxygen's source checkout keeps hand-hinted per-size artwork.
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
  (( made > 0 )) || { rmdir "$dir"; echo "missing icon: $1" >&2; return 1; }
  echo "$1: $made sizes"
}
if [[ $# -eq 0 ]]; then
  set -- $(cat "$ROOT"/themes/*.tsv | grep -v '^#' | awk -F'\t' 'NF >= 3 {print $3}' | sort -u)
fi
failed=0
for icon in "$@"; do build "$icon" || failed=1; done
for license in COPYING COPYING.LIB LICENSE; do
  [[ -f $ICONS/$license ]] && { cp "$ICONS/$license" "$OUT/COPYING"; break; }
done
printf 'Oxygen icons from KDE oxygen-icons (%s), LGPL-3.0-or-later; see COPYING.\n' \
  "$(git -C "$ICONS" log -1 --format='%h' 2>/dev/null || echo unknown)" >"$OUT/SOURCE.txt"
exit "$failed"
