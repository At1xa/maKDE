#!/bin/bash
# Builds assets/tray/NAME/{22,44}.png, the menu bar status icons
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
ICONS="${ICON_DIR:-${OXYGEN_ICONS:-$ROOT/oxygen-icons}}"
case $ICONS in /*) ;; *) ICONS="$ROOT/$ICONS" ;; esac
COLORS="${PLASMA_DIR:-${OXYGEN:-$ROOT/oxygen}/desktoptheme/oxygen}/colors"
OUT="$HERE/tray"
[[ -f $ICONS/index.theme ]] || { echo "icon theme not found: $ICONS (set ICON_DIR)" >&2; exit 1; }
[[ -x $ROOT/build/icon-lookup ]] || make -s -C "$ROOT" build/icon-lookup
SCHEME="${COLOR_FILE:-${OXYGEN:-$ROOT/oxygen}/color-schemes/Oxygen.colors}"
[[ -f $COLORS || -f $SCHEME ]] || { echo "neither $COLORS nor $SCHEME exists (set PLASMA_DIR or COLOR_FILE)" >&2; exit 1; }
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
  input-keyboard-virtual-on kdeconnect-tray brightness-high audio-headphones # src/menubar/module-icons.c
  audio-input-microphone juk preferences-desktop-display user-desktop user-identity)
for level in 000 010 020 030 040 050 060 070 080 090 100; do NAMES+=(battery-$level battery-$level-charging); done

# KSvg reads the Plasma theme's colors, or the selected colour scheme for a theme
# without one; KColorScheme fills missing keys with its built-in defaults
# (kcolorscheme.cpp defaultWindowColors and defaultSelectionColors).
[[ -f $COLORS ]] || COLORS=$SCHEME
color() { # GROUP KEY DEFAULT
  local value file=$COLORS
  value=$(awk -F= -v group="[Colors:$1]" -v key="$2" '$0==group{w=1;next} /^\[/{w=0} w&&$1==key{print $2}' "$file")
  echo "${value:-$3}"
}
# The panel's text colour, as KSvg substitutes it for the icons' current-color-scheme.
text=$(color Window ForegroundNormal 35,38,41)
[[ $text =~ ^[0-9]+,[0-9]+,[0-9]+$ ]] || { echo "bad [Colors:Window] ForegroundNormal: $text" >&2; exit 1; }
hex=$(IFS=,; set -- $text; printf '#%02x%02x%02x' "$1" "$2" "$3")
# Badges (taskmanager Badge.qml) use Kirigami.Theme backgroundColor/highlightColor.
background=$(color Window BackgroundNormal 239,240,241)
highlight=$(color Selection BackgroundNormal 61,174,233)

rm -rf "$OUT"
for name in "${NAMES[@]}"; do
  # The freedesktop lookup at the applets' 22 px design size.
  src=$("$ROOT/build/icon-lookup" "$ICONS" "$name-symbolic" 22) ||
    { echo "Missing $name-symbolic in $ICONS" >&2; exit 1; }
  mkdir -p "$OUT/$name"
  for size in 22 44; do
    "$ROOT/build/svg-filter" color "$hex" "$src" | rsvg-convert -w $size -h $size -o "$OUT/$name/$size.png"
  done
done
for license in COPYING.LIB COPYING LICENSE; do
  [[ -f $ICONS/$license ]] && { cp "$ICONS/$license" "$OUT/COPYING"; break; }
done
printf "text=%s\nbackground=%s\nhighlight=%s\n" "$text" "$background" "$highlight" >"$OUT/colors" # labels (keyboard layout, battery percentage) use text too
{
  echo "Oxygen symbolic applet icons from KDE oxygen-icons ($(git -C "$ICONS" log -1 --format=%h 2>/dev/null || echo '?')),"
  echo "coloured with the Oxygen Plasma theme from KDE oxygen ($(git -C "$ROOT/oxygen" log -1 --format=%h 2>/dev/null || echo '?')), text $hex."
  echo "LGPL-3.0-or-later; see COPYING. Regenerate with assets/build-tray.sh (or make update-oxygen)."
} >"$OUT/SOURCE.txt"
echo "${#NAMES[@]} icons in $OUT (text $hex)"
