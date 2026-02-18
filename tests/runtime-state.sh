#!/bin/bash
# State cleanup and result handling without contacting any user app.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
sed -e '/^ROOT=/d' -e '/# --- dispatch/,$d' "$ROOT/mak4" > "$tmp/functions"
source "$tmp/functions"
DOCK_STATE="$tmp/state"; mkdir "$DOCK_STATE"
DOCK_CALL="$tmp/call"
printf '#!/bin/bash\nexit 3\n' > "$DOCK_CALL"; chmod +x "$DOCK_CALL"
printf '%s org.mak4.dock-tile-old\n' "$$" > "$DOCK_STATE/dock-tile.loaded"
printf 'bad org.mak4.finder-preview-old\n' > "$DOCK_STATE/finder-preview.loaded"
printf '999999 org.mak4.finder-search-old\n' > "$DOCK_STATE/finder-search.loaded"
touch "$DOCK_STATE/dock-tile-old.dylib"
tidy_state
[[ ! -e "$DOCK_STATE/dock-tile.loaded" && ! -e "$DOCK_STATE/finder-preview.loaded" && ! -e "$DOCK_STATE/finder-search.loaded" && ! -e "$DOCK_STATE/dock-tile-old.dylib" ]]
printf 'PASS: ready\n' > "$tmp/report"; feature_line example "$tmp/report" 0 | grep -q '^PASS'
printf 'PASS: partial\nERROR: failed\n' > "$tmp/report"
if feature_line example "$tmp/report" 0 >/dev/null; then exit 1; fi
: > "$tmp/report"
if feature_line example "$tmp/report" 0 >/dev/null; then exit 1; fi
printf 'PASS: ready\n' > "$tmp/report"
if feature_line example "$tmp/report" 1 >/dev/null; then exit 1; fi
echo 'PASS: dead, malformed and unrelated-process state removed; empty/error/nonzero reports fail.'
