#!/bin/bash
# Builds assets/oxygen-tray/NAME/{22,44}.png, the menu bar status icons
# (src/menubar/icons.cpp), the way Plasma draws its system tray with the Oxygen
# look-and-feel (oxygen/lookandfeel/org.kde.oxygen: icon theme "oxygen", Plasma
# theme "oxygen"): oxygen-icons' symbolic applet icons (applets/22x22), recoloured
# like KSvg does with the Oxygen Plasma theme's colours
# (oxygen/desktoptheme/oxygen/colors), at their 22 px design size for 1x and 2x.
# Needs rsvg-convert (brew install librsvg). make update-oxygen pulls both KDE
# checkouts and runs this.
set -euo pipefail
HERE="$(cd -- "$(dirname -- "$0")" && pwd)"
ROOT="$(dirname -- "$HERE")"
ICONS="${OXYGEN_ICONS:-$ROOT/oxygen-icons}/applets/22x22"
COLORS="${OXYGEN:-$ROOT/oxygen}/desktoptheme/oxygen/colors"
OUT="$HERE/oxygen-tray"
[[ -d $ICONS ]] || { echo "oxygen-icons checkout not found: $ICONS (set OXYGEN_ICONS)" >&2; exit 1; }
[[ -f $COLORS ]] || { echo "oxygen checkout not found: $COLORS (set OXYGEN)" >&2; exit 1; }
command -v rsvg-convert >/dev/null || { echo 'rsvg-convert is required (brew install librsvg)' >&2; exit 1; }
[[ -x $ROOT/build/svg-filter ]] || make -s -C "$ROOT" build/svg-filter

# Plasma's names (plasma-pa, plasma-nm, bluedevil, powerdevil, mpris, the system tray).
NAMES=(audio-volume-high audio-volume-medium audio-volume-low audio-volume-muted
  network-wireless-connected-00 network-wireless-connected-25 network-wireless-connected-50
  network-wireless-connected-75 network-wireless-connected-100
  network-wireless-disconnected network-wireless-off
  network-bluetooth network-bluetooth-activated network-bluetooth-inactive
  battery-missing media-playback-playing media-playback-paused
  input-keyboard
  arrow-down arrow-up # ExpanderArrow.qml, TopEdge: "Show hidden icons" and its flip
  kdeconnect-tray brightness-high audio-headphones preferences-desktop-display user-identity) # src/menubar/module-icons.c
# Module icons without symbolic artwork, as KIconLoader falls back to them: the
# plain icon at its 22 px design (scalable/CATEGORY/small/22x22), not recoloured.
PLAIN=(apps/preferences-desktop-accessibility mimetypes/audio-x-generic apps/preferences-system-windows)
for level in 000 010 020 030 040 050 060 070 080 090 100; do NAMES+=(battery-$level battery-$level-charging); done

# The panel's text colour, as KSvg substitutes it for the icons' current-color-scheme.
text=$(awk -F= '/^\[Colors:Window\]/{w=1;next} /^\[/{w=0} w&&$1=="ForegroundNormal"{print $2}' "$COLORS")
[[ $text =~ ^[0-9]+,[0-9]+,[0-9]+$ ]] || { echo "No [Colors:Window] ForegroundNormal in $COLORS" >&2; exit 1; }
hex=$(IFS=,; set -- $text; printf '#%02x%02x%02x' "$1" "$2" "$3")
# Badges (taskmanager Badge.qml) use Kirigami.Theme backgroundColor/highlightColor.
# KColorScheme fills keys missing from the theme with its built-in defaults
# (kcolorscheme.cpp defaultWindowColors/defaultSelectionColors).
color() { # GROUP KEY DEFAULT
  local value
  value=$(awk -F= -v group="[Colors:$1]" -v key="$2" '$0==group{w=1;next} /^\[/{w=0} w&&$1==key{print $2}' "$COLORS")
  echo "${value:-$3}"
}
background=$(color Window BackgroundNormal 239,240,241)
highlight=$(color Selection BackgroundNormal 61,174,233)

rm -rf "$OUT"
for name in "${NAMES[@]}"; do
  src="$ICONS/$name-symbolic.svg"
  [[ -f $src ]] || { echo "Missing $src" >&2; exit 1; }
  mkdir -p "$OUT/$name"
  for size in 22 44; do
    "$ROOT/build/svg-filter" color "$hex" "$src" | rsvg-convert -w $size -h $size -o "$OUT/$name/$size.png"
  done
done
for icon in "${PLAIN[@]}"; do
  name=${icon#*/} src="${ICONS%/applets/22x22}/scalable/${icon%%/*}/small/22x22/${icon#*/}.svgz"
  [[ -f $src ]] || { echo "Missing $src" >&2; exit 1; }
  mkdir -p "$OUT/$name"
  for size in 22 44; do
    rsvg-convert -w $size -h $size -o "$OUT/$name/$size.png" "$src"
  done
done
cp "$ROOT/oxygen-icons/COPYING.LIB" "$OUT/COPYING"
printf "text=%s\nbackground=%s\nhighlight=%s\n" "$text" "$background" "$highlight" >"$OUT/colors" # labels (keyboard layout, battery percentage) use text too
{
  echo "Oxygen symbolic applet icons from KDE oxygen-icons ($(git -C "$ROOT/oxygen-icons" log -1 --format=%h 2>/dev/null || echo '?')),"
  echo "coloured with the Oxygen Plasma theme from KDE oxygen ($(git -C "$ROOT/oxygen" log -1 --format=%h 2>/dev/null || echo '?')), text $hex."
  echo "LGPL-3.0-or-later; see COPYING. Regenerate with assets/build-tray.sh (or make update-oxygen)."
} >"$OUT/SOURCE.txt"
echo "$((${#NAMES[@]} + ${#PLAIN[@]})) icons in $OUT (text $hex)"
