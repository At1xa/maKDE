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
report() { # OUTPUT RC -> mak4-report's verdict on a job that wrote OUTPUT and exited RC
  rm -rf "$tmp/rows"; mkdir "$tmp/rows"; printf "$1" >"$tmp/rows/job"; echo "$2" >"$tmp/rows/job.rc"
  "$ROOT/build/mak4-report" row "$tmp/rows" job >"$tmp/rows/out"
}
report 'PASS: ready\n' 0; grep -q '^\[ OK \] job ' "$tmp/rows/out"
if report 'PASS: partial\nERROR: it broke\n' 0; then exit 1; fi; grep -qx '       it broke' "$tmp/rows/out"
if report '' 0; then exit 1; fi
if report 'PASS: ready\n' 1; then exit 1; fi
echo 'PASS: dead, malformed and unrelated-process state removed; empty/error/nonzero reports fail.'

(
  PANEL_STATE="$tmp/panel-identity"; mkdir "$PANEL_STATE"
  printf '%s %s\n' "$$" "$(ps -o lstart= -p "$$" | xargs)" >"$PANEL_STATE/host.pid"
  panel_alive host
  printf '%s wrong start time\n' "$$" >"$PANEL_STATE/host.pid"
  if panel_alive host; then exit 1; fi
  printf '999999 missing process\n' >"$PANEL_STATE/host.pid"
  if panel_alive host; then exit 1; fi
)
echo 'PASS: panel identity accepts padded start times and rejects reused or absent PIDs.'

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
make() { [[ -z ${MAK4_TEST_FAIL:-} ]] || return 1; printf '%s\n' "$*" >>"$MAK4_TEST_TRACE.builds"; }
tidy_state() { :; }
dock_load() { :; }
elevate_once() { [[ -z ${MAK4_TEST_FAIL:-} ]]; } # never a password dialog in tests
panel() { echo "$1" >>"$MAK4_TEST_TRACE"; echo 'PASS: fixture replacement'; }
case $1 in
  on|off|status) run_all "$1" ;;
  panel) panel "$2" ;;
  *) echo 'PASS: fixture legacy runtime' ;;
esac
SH
chmod +x "$tmp/aggregate"
for panel_test_verb in on status off; do
  env MAK4_TEST_ROOT="$ROOT" MAK4_TEST_FUNCTIONS="$tmp/functions" MAK4_TEST_STATE="$tmp/aggregate-state" MAK4_TEST_TRACE="$tmp/aggregate.trace" "$tmp/aggregate" "$panel_test_verb" >"$tmp/aggregate-$panel_test_verb"
  grep -qE '^\[ OK \] +panel ' "$tmp/aggregate-$panel_test_verb"
done
[[ $(cat "$tmp/aggregate.trace") == $'on\nstatus\noff' ]]
[[ $(grep -c 'build/panel-items' "$tmp/aggregate.trace.builds") == 3 ]]
[[ $(grep -c 'build/menubar-bar.dylib' "$tmp/aggregate.trace.builds") == 3 ]]
echo 'PASS: global on, status and off each dispatch and report the replacement exactly once.'

# Aggregate off must stop the replacement even if its later legacy build fails.
if env MAK4_TEST_FAIL=1 MAK4_TEST_ROOT="$ROOT" MAK4_TEST_FUNCTIONS="$tmp/functions" MAK4_TEST_STATE="$tmp/failing-state" MAK4_TEST_TRACE="$tmp/failing.trace" "$tmp/aggregate" off >/dev/null; then exit 1; fi
[[ $(cat "$tmp/failing.trace") == off ]]
echo 'PASS: aggregate off tears down the replacement before any legacy build.'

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
