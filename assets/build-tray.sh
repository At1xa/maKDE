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

# Plasma's names (plasma-pa, plasma-nm, bluedevil, powerdevil, mpris, the system tray).
NAMES=(audio-volume-high audio-volume-medium audio-volume-low audio-volume-muted
  network-wireless-connected-00 network-wireless-connected-25 network-wireless-connected-50
  network-wireless-connected-75 network-wireless-connected-100
  network-wireless-disconnected network-wireless-off
  network-bluetooth network-bluetooth-activated network-bluetooth-inactive
  battery-100-charged battery-missing media-playback-playing media-playback-paused
  go-up input-keyboard)
for level in 000 010 020 030 040 050 060 070 080 090 100; do NAMES+=(battery-$level battery-$level-charging); done

# The panel's text colour, as KSvg substitutes it for the icons' current-color-scheme.
text=$(awk -F= '/^\[Colors:Window\]/{w=1;next} /^\[/{w=0} w&&$1=="ForegroundNormal"{print $2}' "$COLORS")
[[ $text =~ ^[0-9]+,[0-9]+,[0-9]+$ ]] || { echo "No [Colors:Window] ForegroundNormal in $COLORS" >&2; exit 1; }
hex=$(IFS=,; set -- $text; printf '#%02x%02x%02x' "$1" "$2" "$3")

rm -rf "$OUT"
for name in "${NAMES[@]}"; do
  src="$ICONS/$name-symbolic.svg"
  [[ -f $src ]] || { echo "Missing $src" >&2; exit 1; }
  mkdir -p "$OUT/$name"
  for size in 22 44; do
    python3 -c '
import re, sys
s = open(sys.argv[1]).read()
style = "<style id=\"current-color-scheme\" type=\"text/css\">.ColorScheme-Text { color:%s; }</style>" % sys.argv[2]
s, n = re.subn(r"<style\b[^>]*\bid=\"current-color-scheme\"[^>]*>.*?</style>", style, s, flags=re.S)
if not n: sys.exit("no current-color-scheme in " + sys.argv[1])
sys.stdout.write(s)' "$src" "$hex" | rsvg-convert -w $size -h $size -o "$OUT/$name/$size.png"
  done
done
cp "$ROOT/oxygen-icons/COPYING.LIB" "$OUT/COPYING"
echo "text=$text" >"$OUT/colors" # labels (keyboard layout, battery percentage) use it too
{
  echo "Oxygen symbolic applet icons from KDE oxygen-icons ($(git -C "$ROOT/oxygen-icons" log -1 --format=%h 2>/dev/null || echo '?')),"
  echo "coloured with the Oxygen Plasma theme from KDE oxygen ($(git -C "$ROOT/oxygen" log -1 --format=%h 2>/dev/null || echo '?')), text $hex."
  echo "LGPL-3.0-or-later; see COPYING. Regenerate with assets/build-tray.sh (or make update-oxygen)."
} >"$OUT/SOURCE.txt"
echo "${#NAMES[@]} icons in $OUT (text $hex)"
