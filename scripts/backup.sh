#!/bin/bash
# Snapshots of the parts of the project that cannot be regenerated: the git history,
# the working tree (uncommitted and untracked files included) and backups/, which
# restores the icon cache. KDE checkouts, generated assets and build/ come back with
# make. Files unchanged since the previous snapshot are hard links, so a snapshot
# costs only what changed.
#   backup.sh [--research] [DEST]   take a snapshot (--research adds research/local)
#   backup.sh list [DEST]           list snapshots with their own sizes
#   backup.sh restore SNAPSHOT DIR  rebuild a checkout from a snapshot
# DEST defaults to $MAK4_BACKUP_DIR or ~/Backups/mak4; the newest $MAK4_BACKUP_KEEP
# (default 30) snapshots are kept.
# Snapshot directories are locked (chflags uchg); chflags -R nouchg unlocks one.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
KEEP=${MAK4_BACKUP_KEEP:-30}
die() { echo "backup: $*" >&2; exit 1; }

create() {
  local research=0 dest snap prev refs
  if [[ ${1:-} == --research ]]; then research=1; shift; fi
  dest=${1:-${MAK4_BACKUP_DIR:-$HOME/Backups/mak4}}
  mkdir -p "$dest"
  prev=$(ls -1d "$dest"/[0-9]*[0-9]/ 2>/dev/null | tail -1 || true); prev=${prev%/}
  snap="$dest/$(date +%Y-%m-%d-%H%M%S)"
  [[ ! -e $snap ]] || die "$snap already exists"
  mkdir "$snap.partial"
  # History: a new bundle only when a ref moved.
  refs=$(git -C "$ROOT" for-each-ref --format='%(objectname) %(refname)' | "$ROOT/build/mak4-hash" | cut -c1-40)
  if [[ -n $prev && -f $prev/repo.bundle && $(cat "$prev/refs" 2>/dev/null) == "$refs" ]]; then
    ln "$prev/repo.bundle" "$snap.partial/repo.bundle"
  else
    git -C "$ROOT" bundle create -q "$snap.partial/repo.bundle" --all
  fi
  echo "$refs" >"$snap.partial/refs"
  git -C "$ROOT" rev-parse HEAD >"$snap.partial/HEAD"
  git -C "$ROOT" ls-files -co --exclude-standard -z |
    rsync -a --from0 --files-from=- ${prev:+--link-dest="$prev/tree"} "$ROOT/" "$snap.partial/tree/"
  [[ ! -d $ROOT/backups ]] || rsync -a ${prev:+--link-dest="$prev/backups"} "$ROOT/backups/" "$snap.partial/backups/"
  if [[ $research == 1 && -d $ROOT/research/local ]]; then
    rsync -a ${prev:+--link-dest="$prev/research-local"} "$ROOT/research/local/" "$snap.partial/research-local/"
  fi
  mv "$snap.partial" "$snap"
  # Locked directories make an accidental rm -rf fail. Files stay unlocked: link(2)
  # refuses immutable files, and the next snapshot hard-links them.
  find "$snap" -type d -exec chflags uchg {} +
  # A copy of this script restores without the checkout.
  cp "$0" "$dest/backup.sh"
  # du counts a hard-linked file once, under the first path given.
  echo "Snapshot $snap ($(du -sh ${prev:+"$prev"} "$snap" | tail -1 | cut -f1) new)"
  # Retention: the oldest snapshots beyond KEEP, and any interrupted ones.
  rm -rf "$dest"/*.partial
  local all=("$dest"/[0-9]*[0-9]/) i
  for ((i = 0; i < ${#all[@]} - KEEP; i++)); do chflags -R nouchg "${all[i]}"; rm -rf "${all[i]}"; done
}

list() {
  local dest=${1:-${MAK4_BACKUP_DIR:-$HOME/Backups/mak4}}
  [[ -d $dest ]] || die "no snapshots in $dest"
  # du counts each hard-linked file once, in the first snapshot listed that has it.
  du -sh "$dest"/[0-9]*[0-9]/ 2>/dev/null | sed "s|$dest/||; s|/$||"
}

restore() {
  local snap=${1:-} dir=${2:-}
  [[ -f $snap/repo.bundle && -n $dir ]] || die 'restore SNAPSHOT DIR'
  [[ ! -e $dir ]] || die "$dir already exists"
  git clone -q "$snap/repo.bundle" "$dir"
  git -C "$dir" remote remove origin
  rsync -a "$snap/tree/" "$dir/"
  [[ ! -d $snap/backups ]] || rsync -a "$snap/backups/" "$dir/backups/"
  [[ ! -d $snap/research-local ]] || rsync -a "$snap/research-local/" "$dir/research/local/"
  echo "Restored into $dir. Then: make -C '$dir' kde-sources assets && make -C '$dir' install"
}

case ${1:-} in
  list) shift; list "$@" ;;
  restore) shift; restore "$@" ;;
  -h|--help) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//' ;;
  *) create "$@" ;;
esac
