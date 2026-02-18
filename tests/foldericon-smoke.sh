#!/bin/bash
# No privileged writes: prepares replacements into a temporary directory and audits them.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
CORE="$ROOT/build/foldericon-core"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
fails() { if "$@" >/dev/null 2>&1; then echo "smoke: expected failure: $*" >&2; exit 1; fi; }
[[ $("$ROOT/mak4" foldericon inspect | grep -c '\.isdata') -gt 0 ]]
"$CORE" prepare "$ROOT/assets/oxygen/places/folder" "$tmp/match" >/dev/null
"$CORE" check-size "$tmp/match" | tail -1
[[ $(wc -l <"$tmp/match/manifest.tsv") -eq $(ls "$tmp/match/original" | wc -l) ]]
# Hand-hinted renditions are chosen at their own sizes.
grep -q $'^[^\t]*\t24@1\t.*\t22.png$' "$tmp/match/layout.tsv"
grep -q $'^[^\t]*\t16@1\t.*\t16.png$' "$tmp/match/layout.tsv"
"$CORE" prepare "$ROOT/assets/oxygen/places/folder/1024.png" "$tmp/canvas" canvas >/dev/null
fails "$CORE" check-size "$tmp/canvas"
fails "$CORE" prepare "$ROOT/assets/oxygen/places/folder" "$tmp/match"
# A fresh backup already covers every resolvable variant: update has nothing to add.
status=0; "$CORE" update "$tmp/match" >/dev/null || status=$?
[[ $status -eq 3 ]]
fails "$CORE" update "$tmp/canvas/original"
fails "$ROOT/mak4" foldericon set --fit huge
"$CORE" render "$tmp/folder.png" 64 >/dev/null
[[ -s "$tmp/folder.png" ]]
echo 'smoke: OK'
