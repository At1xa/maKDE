#!/bin/bash
set -euo pipefail
ROOT="${MAK4_ROOT:-$(cd -- "$(dirname -- "$0")/../.." && pwd)}"
CORE="$ROOT/build/folderpreview-core"
usage() {
  cat <<'HELP'
Usage (for every folder at once use "mak4 folderpreview on|off|status|watch",
which draws previews live in Finder without writing anything):
  ./folderpreview set [--recursive] [--include-git] [--force] DIR...
  ./folderpreview clear [--recursive] DIR...
  ./folderpreview watch [--include-git] DIR...
  ./folderpreview render [--size PX] DIR OUTPUT.png

KDE 4 Dolphin-style folder previews: up to four images or videos from the
folder drawn on its (themed) icon in tilted white frames, set as the folder's
custom icon. Folders with your own custom icons are never touched; clear only
removes previews this tool made. Folders inside git work trees are skipped
unless --include-git (the custom icon is an Icon\r file inside the folder).
watch keeps previews current as files change (foreground; Ctrl-C to stop).
No administrator access is needed.
HELP
}
source "$ROOT/src/cli.sh"
case "${1:---help}" in
  set|clear|watch|render) "$CORE" "$@" ;;
  -h|--help) usage ;;
  *) usage; exit 2 ;;
esac
