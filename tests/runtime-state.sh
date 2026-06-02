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
printf 'PASS: ready\n' > "$tmp/report"; feature_line example "$tmp/report" 0 | grep -qx '\[ OK \] example'
printf 'PASS: partial\nERROR: failed\n' > "$tmp/report"
if feature_line example "$tmp/report" 0 >/dev/null; then exit 1; fi
: > "$tmp/report"
if feature_line example "$tmp/report" 0 >/dev/null; then exit 1; fi
printf 'PASS: ready\n' > "$tmp/report"
if feature_line example "$tmp/report" 1 >/dev/null; then exit 1; fi
echo 'PASS: dead, malformed and unrelated-process state removed; empty/error/nonzero reports fail.'

# Aggregate off must stop the replacement even if its later legacy build fails.
(
  : >"$DOCK_STATE/applied"
  panel_test_marker="$tmp/panel-off-called"
  panel() { printf '%s\n' "$1" >"$panel_test_marker"; }
  elevate_once() { return 1; } # no administrator password: never a dialog in tests
  make() { return 1; }
  if run_all off >/dev/null; then exit 1; fi
  [[ $(cat "$panel_test_marker") == off ]]
)
echo 'PASS: aggregate off tears down the replacement before any legacy build.'

# Off must actually retire a blocked owned child before forgetting its identity.
(
  PANEL_STATE="$tmp/panel-stop"; mkdir "$PANEL_STATE"
  bash -c 'trap "" TERM; exec sleep 30' &
  panel_test_pid=$!
  trap 'kill -KILL "$panel_test_pid" 2>/dev/null || true; wait "$panel_test_pid" 2>/dev/null || true' EXIT
  sleep 0.1
  printf '%s %s\n' "$panel_test_pid" "$(ps -o lstart= -p "$panel_test_pid" | xargs)" >"$PANEL_STATE/host.pid"
  panel_stop host
  [[ ! -e "$PANEL_STATE/host.pid" ]]
  if kill -0 "$panel_test_pid" 2>/dev/null; then exit 1; fi
)
echo 'PASS: blocked owned panel child stopped before its PID record is removed.'

# Exercise the real aggregate dispatcher, with every external runtime replaced
# by a local fixture. No user application or administrator broker is contacted.
cat >"$tmp/aggregate" <<'SH'
#!/bin/bash
set -euo pipefail
ROOT=$MAK4_TEST_ROOT
source "$MAK4_TEST_FUNCTIONS"
DOCK_STATE="$MAK4_TEST_STATE"; PANEL_STATE="$DOCK_STATE/panel"
mkdir -p "$PANEL_STATE"; : >"$DOCK_STATE/applied"
make() { printf '%s\n' "$*" >>"$MAK4_TEST_TRACE.builds"; return 0; }
tidy_state() { :; }
dock_load() { :; }
elevate_once() { :; } # the fixture needs no administrator password
panel() { echo "$1" >>"$MAK4_TEST_TRACE"; echo 'PASS: fixture replacement'; }
case $1 in
  on|off|status) run_all "$1" ;;
  *) echo 'PASS: fixture legacy runtime' ;;
esac
SH
chmod +x "$tmp/aggregate"
for panel_test_verb in on status off; do
  env MAK4_TEST_ROOT="$ROOT" MAK4_TEST_FUNCTIONS="$tmp/functions" MAK4_TEST_STATE="$tmp/aggregate-state" MAK4_TEST_TRACE="$tmp/aggregate.trace" "$tmp/aggregate" "$panel_test_verb" >"$tmp/aggregate-$panel_test_verb"
  grep -qx '\[ OK \] panel' "$tmp/aggregate-$panel_test_verb"
done
[[ $(cat "$tmp/aggregate.trace") == $'on\nstatus\noff' ]]
[[ $(grep -c 'build/panel-items' "$tmp/aggregate.trace.builds") == 3 ]]
[[ $(grep -c 'build/menubar-bar.dylib' "$tmp/aggregate.trace.builds") == 3 ]]
echo 'PASS: global on, status and off each dispatch and report the replacement exactly once.'

(
  PANEL_STATE="$tmp/size-state"; PANEL_CONFIG="$tmp/saved-panel.json"
  mkdir "$PANEL_STATE"
  build() { :; }
  panel size 72 >/dev/null
  [[ $(panel size) == 72 ]]
  cp "$PANEL_CONFIG" "$tmp/saved-before.json"
  if (panel size invalid) >/dev/null 2>&1; then exit 1; fi
  cmp -s "$PANEL_CONFIG" "$tmp/saved-before.json"
  panel size 56 >/dev/null
  [[ $(panel size) == 56 ]]
)
echo 'PASS: panel size persists, reads back and rejects invalid values without changing settings.'
