#!/bin/bash
set -euo pipefail
ROOT="${MAK4_ROOT:-$(cd -- "$(dirname -- "$0")/../.." && pwd)}"
CORE="$ROOT/build/foldericon-core"
DEFAULT_IMAGE="$ROOT/assets/oxygen/places/folder"
usage() {
  cat <<'HELP'
Usage:
  mak4 folder-icon set [--fit match|canvas] [--for TARGET] [IMAGE|DIR] [BACKUP_DIR]
  mak4 folder-icon update BACKUP_DIR
  mak4 folder-icon restore BACKUP_DIR
  mak4 folder-icon verify BACKUP_DIR
  mak4 folder-icon verify-size BACKUP_DIR
  mak4 folder-icon inspect [TARGET]
  mak4 folder-icon render OUTPUT.png [SIZE [TARGET]]
  mak4 folder-icon refresh

Replaces the generic macOS folder icon (every plain folder) in the shared
IconServices cache. IMAGE defaults to the Oxygen folder in assets/oxygen/places/folder.
TARGET: folder (default, every plain folder); type:UTI for special folders and
devices (type:com.apple.home-folder, type:com.apple.trash-full, ...); or a path
whose own icon to change, such as / for Macintosh HD.
A directory is treated as several sizes of one artwork; the smallest rendition
that is not upscaled is chosen for each cached bitmap.
Fit: match (default) fits the artwork body inside the body measured from
Apple's own bitmap at each resolution; canvas fits the whole image to the canvas.
update themes folder variants macOS rendered since (from its sealed resources)
and adds them to the same backup. set/update/restore request administrator
access. Keep the backup directory to undo.
Refresh restarts your Dock and Finder. Uses private macOS APIs; tested on macOS 14.5.
HELP
}
source "$ROOT/src/cli.sh"
# Prints the applied backup (if any) whose target is $1.
applied_backup() {
  local meta target state dir dirs=()
  for meta in "$ROOT"/backups/*/fit.txt; do
    [[ -e "$meta" ]] || continue
    target="$(sed -n 3p "$meta")"
    [[ "${target:-folder}" == "$1" ]] && dirs+=("${meta%/fit.txt}")
  done
  [[ ${#dirs[@]} -gt 0 ]] || return 1
  # One core run checks them all (in parallel) instead of a verify per backup.
  while IFS=$'\t' read -r state dir; do
    [[ $state == applied ]] && { printf '%s\n' "$dir"; return 0; }
  done < <("$CORE" status "${dirs[@]}")
  return 1
}
case "${1:---help}" in
  set)
    shift
    fit=match
    target=folder
    positional=()
    while [[ $# -gt 0 ]]; do
      case "$1" in
        --fit)
          [[ $# -ge 2 ]] || { echo '--fit needs match or canvas' >&2; exit 2; }
          fit="$2"; shift 2 ;;
        --fit=*) fit="${1#--fit=}"; shift ;;
        --for)
          [[ $# -ge 2 ]] || { echo '--for needs a target' >&2; exit 2; }
          target="$2"; shift 2 ;;
        --for=*) target="${1#--for=}"; shift ;;
        --) shift; positional+=("$@"); break ;;
        --*) echo "Unknown option: $1" >&2; exit 2 ;;
        *) positional+=("$1"); shift ;;
      esac
    done
    [[ "$fit" == match || "$fit" == canvas ]] || { echo 'Fit must be match or canvas' >&2; exit 2; }
    [[ ${#positional[@]} -le 2 ]] || { usage; exit 2; }
    [[ ${#positional[@]} -ge 1 || "$target" == folder ]] || { echo 'IMAGE is required for --for targets' >&2; exit 2; }
    [[ $EUID -ne 0 ]] || { echo 'Run set as your normal login user; it elevates only the cache write.' >&2; exit 1; }
    # Sizing is measured from Apple's bitmaps, so a theme must not be stacked on another.
    if applied="$(applied_backup "$target")"; then
      printf 'An icon for %s is already applied from %s.\nRun mak4 folder-icon restore on it first, or mak4 folder-icon update to cover new variants.\n' "$target" "$applied" >&2
      exit 1
    fi
    image="${positional[0]:-$DEFAULT_IMAGE}"
    backup="${positional[1]:-$ROOT/backups/$(date +%Y%m%d-%H%M%S)-$$}"
    "$CORE" prepare "$image" "$backup" "$fit" "$target"
    backup="$(cd -- "$backup" && pwd)"
    elevate apply "$backup"
    "$CORE" verify "$backup"
    printf 'Applied. Keep this backup to undo: %s\nRun mak4 folder-icon refresh to reload Dock and Finder icons.\n' "$backup"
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
    printf 'Updated %s. Run mak4 folder-icon refresh to reload Dock and Finder icons.\n' "$backup"
    ;;
  restore)
    [[ $# -eq 2 ]] || { usage; exit 2; }
    backup="$(cd -- "$2" && pwd)"
    elevate restore "$backup"
    printf 'Restored surviving cache entries. Run mak4 folder-icon refresh.\n'
    ;;
  verify|verify-size)
    [[ $# -eq 2 ]] || { usage; exit 2; }
    "$CORE" "$@"
    ;;
  inspect)
    [[ $# -le 2 ]] || { usage; exit 2; }
    "$CORE" inspect "${2:-folder}"
    ;;
  render)
    [[ $# -ge 2 && $# -le 4 ]] || { usage; exit 2; }
    "$CORE" "$@"
    ;;
  refresh)
    [[ $# -eq 1 && $EUID -ne 0 ]] || { usage; exit 2; }
    /usr/bin/killall -u "$(id -un)" Dock Finder || true
    ;;
  -h|--help) usage ;;
  *) usage; exit 2 ;;
esac
