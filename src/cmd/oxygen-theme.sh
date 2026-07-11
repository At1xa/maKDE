#!/bin/bash
# Applies a whole icon theme (default themes/oxygen.tsv) with appicon and foldericon,
# asking for administrator access once.
set -euo pipefail
ROOT="${MAK4_ROOT:-$(cd -- "$(dirname -- "$0")/../.." && pwd)}"
APP_CORE="$ROOT/build/appicon-core"
CORE="$ROOT/build/foldericon-core" # also writes app backups: the manifest format is shared
THEME="${THEME:-$ROOT/themes/oxygen.tsv}"
STATE="${STATE:-$ROOT/backups/$(basename -- "$THEME" .tsv)-theme}"
usage() {
  cat <<'HELP'
Usage:
  mak4 icon-theme on [NAME...]    theme every entry (or entries whose target contains NAME)
  mak4 icon-theme update [NAME...]   theme variants macOS rendered since, then apply
  mak4 icon-theme off [NAME...]  put Apple's icons back
  mak4 icon-theme status [NAME...]   byte-for-byte and measured-size audit of the live cache
  mak4 icon-theme list

DRY_RUN=1 prepares and size-checks replacements without writing the cache;
STATE=DIR puts its backups elsewhere.

Reads THEME (default themes/oxygen.tsv): KIND, TARGET, CATEGORY/NAME, NOTE.
Images come from assets/oxygen (assets/build-oxygen.sh regenerates them).
Backups: backups/oxygen-theme/<target>; keep them to undo. Targets that already
have an icon applied from another backup (for example backups/folder-oxygen)
are left alone. Run mak4 app-icon refresh afterwards.
HELP
}
source "$ROOT/src/cli.sh"
if [[ ! -f $ROOT/.installed ]]; then
  make -s -q -C "$ROOT" build/appicon-core 2>/dev/null || make -s -C "$ROOT" build/appicon-core >&2
fi
# Backup directory name for a target (pure bash; same names the old sed pipeline gave).
slug() {
  local s=$1
  [[ $s == / ]] && s=root
  s=${s/\/Applications\//}; s=${s%.app}; s=${s//[^A-Za-z0-9._-]/-}
  while [[ $s == -* ]]; do s=${s#-}; done
  printf '%s' "$s"
}
nth_line() { # N FILE -> line N, or nothing (no sed process per call)
  local i line=''
  { for ((i = 0; i < $1; i++)); do line=''; IFS= read -r line || break; done; } 2>/dev/null <"$2" || true
  printf '%s' "$line"
}
entries() { # prints KIND TARGET ICON for selected lines
  local kind target icon note pattern
  while IFS=$'\t' read -r kind target icon note; do
    [[ -z "$kind" || "$kind" == \#* ]] && continue
    if [[ $# -gt 0 ]]; then
      for pattern in "$@"; do [[ "$target" == *"$pattern"* ]] && break; pattern=; done
      [[ -n "$pattern" ]] || continue
    fi
    printf '%s\t%s\t%s\n' "$kind" "$target" "$icon"
  done <"$THEME"
}
core_target() { if [[ "$1" == app ]]; then printf 'app:%s' "$(cd -- "$2" && pwd -P)"; else printf '%s' "$2"; fi; }
# The state (applied/partial/none/invalid) of the backups outside this theme and of
# the theme backups DIR..., from one core run that hashes the live cache in parallel
# instead of one verify process per backup per lookup.
# Parallel arrays: bash 3.2 has no associative arrays.
STATE_DIRS=() STATE_OF=() FOREIGN_TARGETS=() FOREIGN_DIRS=()
load_backups() { # DIR...
  local meta dir target state all=()
  for meta in "$ROOT"/backups/*/manifest.tsv; do [[ -e "$meta" ]] && all+=("${meta%/manifest.tsv}"); done
  for dir in "$@"; do [[ -e "$dir/manifest.tsv" ]] && all+=("$dir"); done
  STATE_DIRS=() STATE_OF=()
  if [[ ${#all[@]} -gt 0 ]]; then
    while IFS=$'\t' read -r state dir; do STATE_OF+=("$state"); STATE_DIRS+=("$dir"); done < <("$CORE" status "${all[@]}")
  fi
  # Backups outside this theme that currently provide a target's icon.
  FOREIGN_TARGETS=() FOREIGN_DIRS=()
  for meta in "$ROOT"/backups/*/fit.txt "$ROOT"/backups/*/app.txt; do
    [[ -e "$meta" ]] || continue
    dir="${meta%/*}"
    [[ "$dir" == "$STATE"/* ]] && continue
    if [[ "$meta" == */fit.txt ]]; then target="$(nth_line 3 "$meta")"; target="${target:-folder}"
    else target="app:$(nth_line 1 "$meta")"; fi
    [[ "$(state_of "$dir")" == applied ]] && { FOREIGN_TARGETS+=("$target"); FOREIGN_DIRS+=("$dir"); }
  done
  return 0
}
state_of() { # DIR -> its state from load_backups ("invalid" if it was not there)
  local i
  for ((i = 0; i < ${#STATE_DIRS[@]}; i++)); do
    [[ "${STATE_DIRS[i]}" == "$1" ]] && { printf '%s' "${STATE_OF[i]}"; return 0; }
  done
  printf invalid
}
# A backup outside this theme that currently provides the target's icon.
foreign_backup() {
  local i
  for ((i = 0; i < ${#FOREIGN_DIRS[@]}; i++)); do
    [[ "${FOREIGN_TARGETS[i]}" == "$1" ]] && { printf '%s' "${FOREIGN_DIRS[i]}"; return 0; }
  done
  return 1
}
theme_dirs() { # NAME... -> the backup directory of each selected entry
  local kind target icon
  while IFS=$'\t' read -r kind target icon; do printf '%s\n' "$STATE/$(slug "$target")"; done < <(entries "$@")
}
load_selected() { # NAME...
  local dir dirs=()
  while IFS= read -r dir; do dirs+=("$dir"); done < <(theme_dirs "$@")
  load_backups ${dirs[@]+"${dirs[@]}"}
}
# Content-addressed bitmaps can be shared by targets. Where replacements differ,
# the live owner, then the earlier theme line, keeps the file; later backups
# forget it (recorded in their exclude.txt). Args: pending backup dirs.
resolve_shared() {
  local owners=() i dir
  load_backups "$STATE"/* # again: this run's updates changed which are fully applied
  for ((i = 0; i < ${#STATE_DIRS[@]}; i++)); do
    [[ "${STATE_OF[i]}" == applied ]] && owners+=("${STATE_DIRS[i]}")
  done
  local lines
  lines="$(for dir in ${owners[@]+"${owners[@]}"} "$@"; do awk -v d="$dir" '{print d "\t" $1 "\t" $3}' "$dir/manifest.tsv"; done |
    awk -F'\t' '!($2 in owner) {owner[$2]=$1; after[$2]=$3; next}
      $1 != owner[$2] && $3 != after[$2] {print $1 "\t" $2 "\t" owner[$2]}')"
  [[ -n "$lines" ]] || return 0
  local loser names
  for loser in $(printf '%s\n' "$lines" | cut -f1 | sort -u); do
    names=($(printf '%s\n' "$lines" | awk -F'\t' -v d="$loser" '$1 == d {print $2}'))
    "$CORE" forget "$loser" "${names[@]}"
    printf 'shared: %s gives %d bitmap(s) to %s\n' "${loser##*/}" "${#names[@]}" \
      "$(printf '%s\n' "$lines" | awk -F'\t' -v d="$loser" '$1 == d {print $3}' | sed 's|.*/||' | sort -u | tr '\n' ' ')"
  done
}
apply_dirs() { # one elevation for everything
  [[ $# -gt 0 ]] || { echo 'Nothing to apply.'; return 0; }
  if [[ -n "${DRY_RUN:-}" ]]; then # audit the prepared replacements only
    local dir
    local bad=0
    for dir in "$@"; do "$CORE" check-size "$dir" >/dev/null 2>&1 || { echo "FAIL size audit: $dir" >&2; bad=$((bad + 1)); }; done
    echo "Dry run: $(( $# - bad )) of $# prepared targets pass the size audit."
    return $(( bad > 0 ))
    return 0
  fi
  # A cache entry macOS regenerated since its backup makes the write refuse that backup
  # (the rest are written); covering the cached variants re-plans it for a second write.
  if ! elevate apply "$@" >/dev/null 2>&1; then
    update_cached "$@" >/dev/null
    elevate apply "$@" >/dev/null
  fi
  "$CORE" verify "$@" | tail -1
}
# Adds the variants macOS cached since each backup was made, in one core process per CPU,
# each taking a share: a process per target spent most of its time loading AppKit and
# IconServices. Prints new|same<TAB>DIR per backup.
update_cached() { # DIR...
  local i j share=() jobs; jobs=$(sysctl -n hw.ncpu)
  for ((i = 0; i < jobs; i++)); do
    share=(); for ((j = i; j <= $#; j += jobs)); do (( j == 0 )) || share+=("${!j}"); done
    [[ ${#share[@]} -eq 0 ]] || "$CORE" update-cached "${share[@]}" &
  done | grep -E '^(new|same)' || true
}
cmd="${1:---help}"
[[ $# -gt 0 ]] && shift
case "$cmd" in
  apply|update)
    [[ $EUID -ne 0 ]] || { echo 'Run as your normal login user; only the cache write is elevated.' >&2; exit 1; }
    mkdir -p "$STATE"
    load_selected "$@"
    dirs=() skipped=0 failed=0 n=0 jobs=$(sysctl -n hw.ncpu) names=() dirs_of=() steps=()
    out="$(mktemp -d "${TMPDIR:-/tmp}/mak4-apply.XXXXXX")"
    trap 'rm -rf "$out"' EXIT
    # apply writes an existing backup as it is (apply_dirs covers what changed since);
    # update first asks IconServices to render every variant, which mostly waits on it, and
    # a new target is prepared: those run one per CPU at a time, read back in theme order.
    while IFS=$'\t' read -r kind target icon; do
      image="$ROOT/assets/oxygen/$icon"
      [[ -d "$image" ]] || { echo "skip $target: missing $image (run assets/build-oxygen.sh)" >&2; failed=$((failed + 1)); continue; }
      [[ "$kind" == place || -d "$target" ]] || { echo "skip $target: not installed" >&2; skipped=$((skipped + 1)); continue; }
      t="$(core_target "$kind" "$target")"
      if other="$(foreign_backup "$t")"; then
        echo "keep $target: already themed by $other"; skipped=$((skipped + 1)); continue
      fi
      dir="$STATE/$(slug "$target")"
      # The table changed this target's icon: an untouched backup is simply rebuilt.
      # fit.txt stores the image relative to mak4 (portable), so resolve before comparing.
      stored="$(nth_line 2 "$dir/fit.txt")"
      [[ "$stored" == /* ]] || stored="$ROOT/$stored"
      # Same goes for rebuilt artwork (assets/build-oxygen.sh): its prepared bitmaps are stale.
      # Files only: installing renames files into the directories, which dates the directories.
      if [[ -d "$dir" && ( "$stored" != "$image" || -n "$(find "$image" -type f -newer "$dir/fit.txt" -print -quit)" ) ]]; then
        # Safe to rebuild only if no bitmap in the cache holds this backup's replacement.
        if [[ "$(state_of "$dir")" == none ]]; then rm -rf -- "$dir"
        else echo "skip $target: icon or artwork changed; mak4 icon-theme off '$target' first" >&2; failed=$((failed + 1)); continue; fi
      fi
      if [[ -d "$dir" && $cmd == apply ]]; then
        [[ "$(state_of "$dir")" != applied ]] || continue
        step=write
      elif [[ -d "$dir" ]]; then step=update
      elif [[ "$cmd" == apply ]]; then step=prepare
      else continue; fi
      names+=("$target -> $icon") dirs_of+=("$dir") steps+=("$step")
      if [[ $step == write ]]; then echo 0 >"$out/$n"; n=$((n + 1)); continue; fi
      {
        status=0
        if [[ $step == update ]]; then "$CORE" update "$dir" >/dev/null || status=$?
        elif [[ "$kind" == app ]]; then "$APP_CORE" prepare "$target" "$image" "$dir" match >/dev/null || status=$?
        else "$CORE" prepare "$image" "$dir" match "$t" >/dev/null || status=$?; fi
        echo $status >"$out/$n"
      } &
      n=$((n + 1))
      if (( n % jobs == 0 )); then wait; fi
    done < <(entries "$@")
    wait
    for ((i = 0; i < n; i++)); do
      dir="${dirs_of[i]}" status="$(cat "$out/$i" 2>/dev/null || echo 1)" target="${names[i]% -> *}"
      if [[ ${steps[i]} == write ]]; then :
      elif [[ ${steps[i]} == update ]]; then
        # Nothing new and already applied (update left the backup untouched).
        if [[ $status -eq 3 && "$(state_of "$dir")" == applied ]]; then continue; fi
        [[ $status -eq 0 || $status -eq 3 ]] || { echo "skip $target: update failed" >&2; failed=$((failed + 1)); continue; }
      else
        [[ $status -eq 0 ]] || { echo "skip $target: prepare failed" >&2; failed=$((failed + 1)); continue; }
      fi
      echo "ready ${names[i]} ($(wc -l <"$dir/manifest.tsv" | tr -d ' ') bitmaps)"
      dirs+=("$dir")
    done
    [[ ${#dirs[@]} -eq 0 ]] || resolve_shared "${dirs[@]}"
    apply_dirs ${dirs[@]+"${dirs[@]}"}
    echo "Themed ${#dirs[@]} targets; $skipped kept or not installed; $failed failed."
    [[ $failed -eq 0 ]]
    ;;
  restore)
    dirs=()
    while IFS=$'\t' read -r kind target icon; do
      dir="$STATE/$(slug "$target")"
      [[ -f "$dir/manifest.tsv" ]] && dirs+=("$dir")
    done < <(entries "$@")
    [[ ${#dirs[@]} -gt 0 ]] || { echo 'No theme backups to restore.'; exit 0; }
    elevate restore "${dirs[@]}" >/dev/null
    echo "Restored ${#dirs[@]} targets."
    ;;
  verify)
    # One audit per core at a time; results are reported in theme order.
    good=0 bad=0 n=0 jobs=$(sysctl -n hw.ncpu) targets=()
    out="$(mktemp -d "${TMPDIR:-/tmp}/mak4-verify.XXXXXX")"
    trap 'rm -rf "$out"' EXIT
    while IFS=$'\t' read -r kind target icon; do
      # Like apply: an app that is no longer installed has nothing themed to check.
      [[ "$kind" == place || -d "$target" ]] || continue
      dir="$STATE/$(slug "$target")"
      [[ -f "$dir/manifest.tsv" ]] || continue
      targets+=("$target")
      { "$CORE" verify-size "$dir" >"$out/$n" 2>&1 && touch "$out/$n.ok"; } &
      n=$((n + 1))
      if (( n % jobs == 0 )); then wait; fi
    done < <(entries "$@")
    wait
    for ((i = 0; i < n; i++)); do
      if [[ -e "$out/$i.ok" ]]; then good=$((good + 1))
      else bad=$((bad + 1)); printf 'FAIL %s\n%s\n' "${targets[i]}" "$(grep -v ' OK$' "$out/$i" | tail -3)"; fi
    done
    echo "verify: $good targets pass the byte-for-byte and measured-size audit; $bad fail."
    [[ $bad -eq 0 ]]
    ;;
  list)
    load_selected "$@"
    while IFS=$'\t' read -r kind target icon; do
      dir="$STATE/$(slug "$target")"
      state=-
      if [[ -f "$dir/manifest.tsv" ]]; then
        if [[ "$(state_of "$dir")" == applied ]]; then state=applied; else state=backup; fi
      fi
      printf '%-8s %-60s %s\n' "$state" "$target" "$icon"
    done < <(entries "$@")
    ;;
  -h|--help) usage ;;
  *) usage; exit 2 ;;
esac
