#!/bin/bash
# State cleanup and result handling without contacting any user app.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
sed -e '/^ROOT=/d' -e '/# --- dispatch/,$d' "$ROOT/mak4" > "$tmp/functions"
source "$tmp/functions"
DOCK_STATE="$tmp/state"; mkdir "$DOCK_STATE"
printf '%s org.mak4.dock-tile-old\n' "$$" > "$DOCK_STATE/dock-tile.loaded"
printf 'bad org.mak4.finder-preview-old\n' > "$DOCK_STATE/finder-preview.loaded"
printf '999999 org.mak4.finder-search-old\n' > "$DOCK_STATE/finder-search.loaded"
touch "$DOCK_STATE/dock-tile-old.dylib"
tidy_state
[[ ! -e "$DOCK_STATE/dock-tile.loaded" && ! -e "$DOCK_STATE/finder-preview.loaded" && ! -e "$DOCK_STATE/finder-search.loaded" && ! -e "$DOCK_STATE/dock-tile-old.dylib" ]]
report() { # OUTPUT RC -> mak4-report's verdict on a job that wrote OUTPUT and exited RC
  rm -rf "$tmp/rows"; mkdir "$tmp/rows"; printf "$1" >"$tmp/rows/job"; echo "$2" >"$tmp/rows/job.rc"
  "$ROOT/build/mak4-report" row "$tmp/rows" job job >"$tmp/rows/out"
}
report 'PASS: ready\n' 0; grep -q '^\[  OK  \] job ' "$tmp/rows/out"
if report 'PASS: partial\nERROR: it broke\n' 0; then exit 1; fi; grep -qx '         it broke' "$tmp/rows/out"
if report '' 0; then exit 1; fi
if report 'PASS: ready\n' 1; then exit 1; fi
echo 'PASS: dead, malformed and unrelated-process state removed; empty/error/nonzero reports fail.'

(
  PANEL_STATE="$tmp/panel-identity"; mkdir "$PANEL_STATE"
  printf '%s %s\n' "$$" "$(LC_ALL=C ps -o lstart= -p "$$" | xargs)" >"$PANEL_STATE/host.pid"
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
  printf '%s %s\n' "$panel_test_pid" "$(LC_ALL=C ps -o lstart= -p "$panel_test_pid" | xargs)" >"$PANEL_STATE/host.pid"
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
mkdir -p "$PANEL_STATE" "$DOCK_STATE/on"; SETTINGS="$DOCK_STATE/settings"; mkdir -p "$SETTINGS/on"
is_on() { return 0; } # every module counts as on, so every step runs
make() { [[ -z ${MAK4_TEST_FAIL:-} ]] || return 1; printf '%s\n' "$*" >>"$MAK4_TEST_TRACE.builds"; }
tidy_state() { :; }
dock_load() { :; }
elevate_once() { [[ -z ${MAK4_TEST_FAIL:-} ]]; } # never a password dialog in tests
panel() { echo "$1" >>"$MAK4_TEST_TRACE"; echo 'PASS: fixture replacement'; }
case $1 in
  on|off|status) run_all "$1" ;;
  only) run_all "$2" panel ;;
  panel) panel "$2" ;;
  *) echo "$*" >>"$MAK4_TEST_TRACE.modules"; [[ ${@: -1} == off ]] && echo 'OFF: fixture off' || echo 'PASS: fixture on' ;;
esac
SH
chmod +x "$tmp/aggregate"
for panel_test_verb in on status off; do
  env MAK4_TEST_ROOT="$ROOT" MAK4_TEST_FUNCTIONS="$tmp/functions" MAK4_TEST_STATE="$tmp/aggregate-state" MAK4_TEST_TRACE="$tmp/aggregate.trace" "$tmp/aggregate" "$panel_test_verb" >"$tmp/aggregate-$panel_test_verb"
  grep -qE '^\[ +(OK|STOP) +\] Panel ' "$tmp/aggregate-$panel_test_verb"
done
[[ $(cat "$tmp/aggregate.trace") == $'on\nstatus\noff' ]]
[[ $(grep -c 'build/panel-items' "$tmp/aggregate.trace.builds") == 3 ]]
[[ $(grep -c 'build/menubar-bar.dylib' "$tmp/aggregate.trace.builds") == 3 ]]
echo 'PASS: global on, status and off each dispatch and report the replacement exactly once.'
# The panel replaces Apple's bar and Dock: on turns their Oxygen look off and the rest on.
modules=('menu-bar background' 'menu-bar extras' 'dock background' 'dock finder-icon' 'dock trash-icon'
  'finder preferences' 'finder folder-previews' window-buttons icon-theme)
expected() {
  local verb module
  for verb in on status off; do
    for module in "${modules[@]}"; do
      if [[ $verb == on && ( $module == menu-bar* || $module == dock* ) ]]; then echo "$module off"; else echo "$module $verb"; fi
    done
  done | sort
}
[[ $(sort "$tmp/aggregate.trace.modules") == "$(expected)" ]]
echo 'PASS: global on turns menu-bar and Dock theming off and the rest on; status and off reach every module.'

# mak4 panel VERB reports like mak4 VERB, with only the panel's job and rows.
for panel_test_verb in on status off; do
  env MAK4_TEST_ROOT="$ROOT" MAK4_TEST_FUNCTIONS="$tmp/functions" MAK4_TEST_STATE="$tmp/only-state" MAK4_TEST_TRACE="$tmp/only.trace" "$tmp/aggregate" only "$panel_test_verb" >"$tmp/only-$panel_test_verb"
  grep -qE '^\[ +(OK|STOP) +\] Panel ' "$tmp/only-$panel_test_verb"
  grep -qE '^\[ +[A-Z]+ +\] ├ Global Menu' "$tmp/only-$panel_test_verb"
  if grep -qE '\] (Menu bar|Dock|Finder|Window buttons|Icon theme) ' "$tmp/only-$panel_test_verb"; then exit 1; fi
done
[[ $(cat "$tmp/only.trace") == $'on\nstatus\noff' && ! -e $tmp/only.trace.modules && ! -e $tmp/only.trace.builds ]]
echo 'PASS: panel on, status and off run only the panel and report its rows.'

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

# panel on must retire WindowServer's native outputs and apply the panel's KWin
# blur every time; panel off must restore both and Apple's height.
(
  trace="$tmp/panel-trace"; : >"$trace"
  fake="$tmp/panel-root"; mkdir -p "$fake/build" "$fake/assets/oxygen-panel"
  cat >"$fake/build/panel-items" <<'SH'
#!/bin/bash
case $1 in
  reserve) echo 48 ;;
  displays) echo 1 ;;
  blur) echo '15 150 5' ;;
esac
SH
  chmod +x "$fake/build/panel-items"
  for prog in menubar-bar menubar-status mak4-hash; do
    printf '#!/bin/bash\nexit 0\n' >"$fake/build/$prog"; chmod +x "$fake/build/$prog"
  done
  ROOT="$fake" PANEL_STATE="$tmp/panel-out-state" DOCK_STATE="$tmp/panel-out-dock"
  PANEL_CONFIG="$tmp/panel-out.json" MAK4_ICONS_APPLIED=1
  mkdir -p "$PANEL_STATE" "$DOCK_STATE"; : >"$DOCK_STATE/applied"
  build() { :; }
  panel_stop() { :; }
  panel_stop_legacy_previews() { :; }
  panel_status() { :; }
  panel_spawn() { :; }
  dock_run() { :; }
  menubar_icons() { :; }
  windowserver() { printf '%s\n' "$*" >>"$trace"; }
  panel on >/dev/null
  panel off >/dev/null
  grep -qx 'height 48 1' "$trace"
  grep -qx 'outputs-retire' "$trace"
  grep -qx 'input-on' "$trace"
  grep -qx 'kawase-on 15 150 5' "$trace"
  grep -qx 'kawase-off' "$trace"
  grep -qx 'outputs-restore' "$trace"
  grep -qx 'height-restore' "$trace"
  grep -qx 'input-off' "$trace"
)
echo 'PASS: panel on retires native outputs every time and off restores them.'

# Apple's bar styling and the panel exclude each other; neither reaches WindowServer.
(
  DOCK_STATE="$tmp/exclusive"; SETTINGS="$DOCK_STATE/settings"; PANEL_STATE="$DOCK_STATE/panel"
  mkdir -p "$DOCK_STATE/on" "$SETTINGS/on" "$PANEL_STATE"
  build() { :; }
  windowserver() { echo "$*" >>"$tmp/exclusive.trace"; }
  panel_stop() { :; }; panel_stop_legacy_previews() { :; }; panel_status() { :; }
  panel_spawn() { :; }; dock_run() { :; }; menubar_icons() { :; }; ROOT="$tmp/no-root"
  : >"$(mark menu-bar/background)"
  if (panel on) >/dev/null 2>&1; then exit 1; fi
  rm -f "$(mark menu-bar/background)"
  panel_alive() { [[ $1 == host ]]; }
  if do_module menu-bar/background on >/dev/null; then exit 1; fi
  [[ ! -e $tmp/exclusive.trace ]]
)
echo 'PASS: menu-bar styling and the panel refuse to start over each other.'
