#!/bin/bash
set -euo pipefail
ROOT="${MAK4_ROOT:-$(cd -- "$(dirname -- "$0")/../.." && pwd)}"
CORE="$ROOT/build/appicon-core"
usage() {
  cat <<'HELP'
Usage:
  mak4 app-icon set [--size small|large|match] APP IMAGE|DIR [BACKUP_DIR]
  mak4 app-icon reset APP
  mak4 app-icon update BACKUP_DIR
  mak4 app-icon restore BACKUP_DIR
  mak4 app-icon verify BACKUP_DIR
  mak4 app-icon verify-size BACKUP_DIR
  mak4 app-icon inspect APP
  mak4 app-icon render APP OUTPUT.png
  mak4 app-icon refresh

Changes rendered system-app icons in the shared IconServices cache.
APP accepts a .app path or bundle ID. set/reset/restore request administrator access.
reset re-renders an app's own bundle icon over the cache (the default), so a
third-party app needs no stored backup to undo a theme.
Size: small matches measured stock Settings body bounds at each resolution.
Match fits the artwork body into the body measured from each of the app's own
cache bitmaps (like foldericon); IMAGE may be a directory of sizes; update themes
variants rendered later. Large preserves full-canvas fitting (default). Small excludes source padding/shadow
when measuring the artwork body; it is not an OS size-class switch.
verify-size strictly checks a small-mode square icon against native pixel bounds.
Keep the backup directory for restore. Refresh restarts your Dock and Finder.
Uses private macOS APIs: tested on macOS 14.5, not a permanent bundle edit.
HELP
}
source "$ROOT/src/cli.sh"
case "${1:---help}" in
  set)
    shift
    size=large
    positional=()
    while [[ $# -gt 0 ]]; do
      case "$1" in
        --size)
          [[ $# -ge 2 ]] || { echo '--size needs small or large' >&2; exit 2; }
          size="$2"; shift 2 ;;
        --size=*) size="${1#--size=}"; shift ;;
        --) shift; positional+=("$@"); break ;;
        --*) echo "Unknown option: $1" >&2; exit 2 ;;
        *) positional+=("$1"); shift ;;
      esac
    done
    [[ "$size" == small || "$size" == large || "$size" == match ]] || { echo 'Size must be small, large, or match' >&2; exit 2; }
    [[ ${#positional[@]} -eq 2 || ${#positional[@]} -eq 3 ]] || { usage; exit 2; }
    [[ $EUID -ne 0 ]] || { echo 'Run set as your normal login user; it elevates only the cache write.' >&2; exit 1; }
    if [[ ${#positional[@]} -eq 3 ]]; then backup="${positional[2]}"; else backup="$ROOT/backups/$(date +%Y%m%d-%H%M%S)-$$"; fi
    if [[ "$size" == match ]]; then "$CORE" prepare "${positional[0]}" "${positional[1]}" "$backup" match
    else "$CORE" prepare "${positional[0]}" "${positional[1]}" "$backup" "$size" "$ROOT/profiles/macos14-settings.tsv"; fi
    backup="$(cd -- "$backup" && pwd)"
    elevate apply "$backup"
    "$CORE" verify "$backup"
    printf 'Applied. Keep this backup to undo: %s\nRun mak4 app-icon refresh to reload Dock and Finder icons.\n' "$backup"
    ;;
  reset)
    [[ $# -eq 2 ]] || { usage; exit 2; }
    [[ $EUID -ne 0 ]] || { echo 'Run reset as your normal login user; it elevates only the cache write.' >&2; exit 1; }
    names=()
    while IFS= read -r line; do [[ -n $line ]] && names+=("$line"); done < <("$CORE" reset-list "$2")
    [[ ${#names[@]} -gt 0 ]] || { echo "No cache entries resolved for $2; nothing to reset." >&2; exit 1; }
    elevate reset-delete "${names[@]}"
    /usr/bin/killall -u "$(id -un)" Dock Finder 2>/dev/null || true
    printf 'Reset %s to its bundle icon; Dock and Finder reloaded. No backup needed.\n' "$2"
    ;;
  update)
    [[ $# -eq 2 && $EUID -ne 0 ]] || { usage; exit 2; }
    backup="$(cd -- "$2" && pwd)"
    status=0
    "$CORE" update "$backup" || status=$?
    if [[ $status -eq 3 ]]; then exit 0; fi
    [[ $status -eq 0 ]] || exit "$status"
    elevate apply "$backup"
    "$CORE" verify "$backup"
    printf 'Updated %s. Run mak4 app-icon refresh to reload Dock and Finder icons.\n' "$backup"
    ;;
  restore)
    [[ $# -eq 2 ]] || { usage; exit 2; }
    backup="$(cd -- "$2" && pwd)"
    elevate restore "$backup"
    printf 'Restored surviving cache entries. Run mak4 app-icon refresh.\n'
    ;;
  verify|verify-size|inspect)
    [[ $# -eq 2 ]] || { usage; exit 2; }
    "$CORE" "$@"
    ;;
  render)
    [[ $# -eq 3 ]] || { usage; exit 2; }
    "$CORE" "$@"
    ;;
  refresh)
    [[ $# -eq 1 && $EUID -ne 0 ]] || { usage; exit 2; }
    /usr/bin/killall -u "$(id -un)" Dock Finder || true
    ;;
  -h|--help) usage ;;
  *) usage; exit 2 ;;
esac
