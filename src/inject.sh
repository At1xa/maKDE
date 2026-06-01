# Shared runtime plumbing for the Dock, Finder and status-icon features. Sourced by mak4.
# Expects ROOT. Runtimes named finder-* go into Finder, menubar-icons-* into ControlCenter
# and TextInputMenuAgent, the rest into the Dock.
#
# The native Mach loader loads ordinary runtimes; LLDB handles launch-time loads.
# Every command after loading goes through build/dock-call to the port the runtime opened (port.hpp),
# which takes milliseconds. Runtimes load from a content-hashed copy, so a rebuilt
# runtime is a new image on its own port; the older build is released first.

DOCK_CALL="$ROOT/build/dock-call"
DOCK_STATE="${TMPDIR:-/tmp}/mak4"

# Trim lldb's attach: cache the symbol index across runs, skip Spotlight dSYM lookups,
# and don't eagerly parse symbol tables we never use (we only call dlopen). Most of the
# attach is lldb building a symbol vendor per linked image (~488 in the Dock); that floor
# (~2.4 s) is inherent to lldb and is paid once per Dock process, not per command.
LLDB_FAST='settings set symbols.enable-lldb-index-cache true
settings set symbols.enable-external-lookup false
settings set target.preload-symbols false
settings set target.memory-module-load-level minimal'

# Escape a value for a C string literal (never evaluated as shell).
cquote() {
  local s=$1
  s=${s//\\/\\\\}; s=${s//\"/\\\"}; s=${s//$'\n'/\\n}; s=${s//$'\r'/\\r}; s=${s//$'\t'/\\t}
  printf '"%s"' "$s"
}

# finder-* go into Finder, menubar-icons-* into the processes that own those status
# items; the rest into the Dock. Window buttons use the native app controller rather
# than these named runtime copies.
runtime_app() {
  case $1 in
    finder-*) echo Finder;; menubar-icons-cc) echo ControlCenter;; menubar-icons-input) echo TextInputMenuAgent;;
    *) echo Dock;;
  esac
}
# The two menubar-icons runtimes are one library; their copies (and ports) differ by name.
runtime_dylib() { case $1 in menubar-icons-*) echo "$ROOT/build/menubar-icons.dylib";; *) echo "$ROOT/build/$1.dylib";; esac; }
# The app's pid; waits up to 10 s for launchd to bring a restarting Dock or Finder back.
# The running app's pid, now: an app that is not running (Finder after Cmd-Q) fails at once.
app_pid() {
  pgrep -u "$UID" -x "$1" | head -1 | grep . && return
  echo "$1 is not running." >&2; return 1
}
# The pid of an app mak4 has just relaunched, waiting up to 10 s for it to appear.
launched_pid() {
  local i
  for ((i = 0; i < 50; i++)); do pgrep -u "$UID" -x "$1" | head -1 | grep . && return; sleep 0.2; done
  echo "$1 is not running." >&2; return 1
}
# make TARGET... unless "mak4 on/off/status" already built everything (MAK4_BUILT):
# parallel features must not rebuild, or hash, a dylib another job is writing.
build() { [[ -n ${MAK4_BUILT:-} ]] || make -s -C "$ROOT" "$@" >&2; }

# Runtimes mak4 still has; state for anything else is left from older versions.
RUNTIMES=(dock-background dock-tile dock-services finder-preview menubar-icons-cc menubar-icons-input)
# tidy_state -> drops state of dead processes and removed runtimes (releasing any still
# loaded), and runtime copies no record points at.
tidy_state() {
  local loaded name pid port keep dylib
  mkdir -p "$DOCK_STATE"
  # One process list for every record, and the records checked in parallel.
  local processes; processes=$(ps -U "$UID" -o pid=,comm=)
  for loaded in "$DOCK_STATE"/*.loaded; do
    [[ -f $loaded ]] || continue
    (
      name=$(basename "$loaded" .loaded); read -r pid port <"$loaded" || true
      if [[ " ${RUNTIMES[*]} " != *" $name "* ]]; then
        "$DOCK_CALL" "$port" release >/dev/null 2>&1 || true; rm -f "$loaded"
      elif [[ ! $pid =~ ^[0-9]+$ || $port != org.mak4.$name-* ]] ||
           ! grep -qE "^ *$pid .*/$(runtime_app "$name")\$" <<<"$processes" ||
           ! "$DOCK_CALL" "$port" ping >/dev/null 2>&1; then rm -f "$loaded"; fi
    ) &
  done
  wait
  for dylib in "$DOCK_STATE"/*.dylib; do
    [[ -f $dylib ]] || continue; keep=0
    for loaded in "$DOCK_STATE"/*.loaded; do
      [[ -f $loaded ]] && read -r pid port <"$loaded" && [[ org.mak4.$(basename "$dylib" .dylib) == "$port" ]] && keep=1
    done
    [[ $keep == 1 ]] || rm -f "$dylib"
  done
  rm -rf "$DOCK_STATE/sandboxed" # the earlier sandboxed-app loader
}

# dock_loaded NAME PID -> the port of the NAME runtime loaded in Dock PID, if any.
dock_loaded() {
  local pid='' port=''
  [[ -f $DOCK_STATE/$1.loaded ]] && read -r pid port <"$DOCK_STATE/$1.loaded"
  [[ $pid == "$2" && -n $port ]] && printf '%s' "$port"
}

# mark_loaded NAME PID PORT -> records it atomically (parallel features read it).
mark_loaded() {
  printf '%s %s\n' "$2" "$3" >"$DOCK_STATE/$1.loaded.$$" && mv -f "$DOCK_STATE/$1.loaded.$$" "$DOCK_STATE/$1.loaded"
}

# dock_load NAME... -> makes sure the current build of each runtime is loaded in its
# app (all NAMEs share one), loading all missing libraries in one invocation.
# MAK4_RELAUNCH=1 (Finder) restarts the app and loads while it launches instead;
# MAK4_RELAUNCH=wait waits for the app's next launch and loads into that;
# MAK4_RELAUNCH=force always relaunches (e.g. so Finder rereads its preferences).
dock_load() {
  local app pid='' name sum dylib port old dylibs=() names=() ports=() tmp i mode=${MAK4_RELAUNCH:-0}
  app=$(runtime_app "$1")
  if [[ $mode != wait ]]; then pid=$(app_pid "$app") || return 1; fi
  build build/dock-call build/mak4-inject $(for name in "$@"; do runtime_dylib "$name" | sed "s|^$ROOT/||"; done)
  mkdir -p "$DOCK_STATE"
  # A relaunch drops every runtime, so if any is missing all of them are loaded again.
  local all=0
  if [[ $mode == wait || $mode == force ]]; then all=1
  elif [[ $mode == 1 ]]; then
    for name in "$@"; do
      "$DOCK_CALL" "org.mak4.$name-$(/sbin/md5 -q "$(runtime_dylib "$name")")" ping 2>/dev/null || { all=1; echo "relaunch $app: $name runtime not answering (org.mak4.$name-$(/sbin/md5 -q "$(runtime_dylib "$name")"))" >&2; }
    done
  fi
  for name in "$@"; do
    sum=$(/sbin/md5 -q "$(runtime_dylib "$name")"); port="org.mak4.$name-$sum"
    if [[ $all == 0 ]] && "$DOCK_CALL" "$port" ping 2>/dev/null; then
      mark_loaded "$name" "$pid" "$port"; continue
    fi
    [[ $mode == wait ]] || { old=$(dock_loaded "$name" "$pid") && "$DOCK_CALL" "$old" release >/dev/null 2>&1; } || true
    dylib="$DOCK_STATE/$name-$sum.dylib"
    [[ -f $dylib ]] || cp "$(runtime_dylib "$name")" "$dylib"
    dylibs+=("$dylib"); names+=("$name"); ports+=("$port")
  done
  [[ ${#dylibs[@]} -gt 0 ]] || return 0
  tmp=$(mktemp -d "${TMPDIR:-/tmp}/mak4-dock.XXXXXXXX")
  {
    printf '%s\n' "$LLDB_FAST"
    for dylib in "${dylibs[@]}"; do printf 'expr -- (void*)dlopen(%s, 2)\n' "$(cquote "$dylib")"; done
    printf 'process detach\nquit\n'
  } >"$tmp/load"
  if [[ $mode == 1 || $mode == wait || $mode == force ]]; then
    relaunch_load "$app" "$([[ $mode == wait ]] && echo - || echo "$pid")" "$tmp" || true
    pid=$(launched_pid "$app") || { rm -rf "$tmp"; return 1; }
  else
    { printf 'process attach --pid %s\nthread select 1\n' "$pid"; cat "$tmp/load"; } >"$tmp/commands"
    case ${MAK4_INJECTOR:-native} in
      # A loader error can follow a successful dlopen (it could not confirm its worker
      # thread exited, say); the port check below decides, and prints the log on failure.
      native) "$ROOT/build/mak4-inject" "$pid" "${dylibs[@]}" >"$tmp/log" 2>&1 || true ;;
      lldb) /usr/bin/xcrun lldb -x -b -s "$tmp/commands" >"$tmp/log" 2>&1 || true ;;
      *) echo 'MAK4_INJECTOR must be native or lldb.' >&2; rm -rf "$tmp"; return 2 ;;
    esac
  fi
  for i in "${!names[@]}"; do
    if ! "$DOCK_CALL" "${ports[$i]}" ping 2>/dev/null; then
      cat "$tmp/log" >&2; echo "Could not load the ${names[$i]} runtime into $app; no security settings were changed." >&2
      rm -rf "$tmp"; return 1
    fi
    mark_loaded "${names[$i]}" "$pid" "${ports[$i]}"
    for dylib in "$DOCK_STATE/${names[$i]}"-*.dylib; do [[ $dylib == "${dylibs[$i]}" ]] || rm -f "$dylib"; done
  done
  rm -rf "$tmp"
}

# relaunch_load APP PID TMP -> quits APP (launchd starts it again) and runs TMP/load
# in the new process as it reaches NSApplicationMain, before it has drawn anything.
# Falls back to loading into the relaunched app late if the early stop is missed.
# PID "-" quits nothing and waits for the next launch, however long it takes.
relaunch_load() {
  local app=$1 old=$2 tmp=$3 lldb i new
  { printf '%s\n' "$LLDB_FAST"
    printf 'process attach --name %s --waitfor\n' "$app"
    printf 'breakpoint set -n NSApplicationMain\nprocess continue\nbreakpoint delete --force\n'
    cat "$tmp/load"; } >"$tmp/commands"
  /usr/bin/xcrun lldb -x -b -s "$tmp/commands" >"$tmp/log" 2>&1 & lldb=$!
  if [[ $old == - ]]; then # don't leave lldb waiting when the watch is stopped
    trap "kill $lldb 2>/dev/null; exit 130" INT TERM
    wait "$lldb" || true; trap - INT TERM; return 0
  fi
  # lldb must be waiting before the new process appears: its debugserver runs the
  # wait (it starts ~0.1 s in), and the attach request follows straight after.
  for ((i = 0; i < 100; i++)); do pgrep -P "$lldb" -x debugserver >/dev/null && break; sleep 0.05; done
  sleep 0.3
  kill "$old" 2>/dev/null || true
  for ((i = 0; i < 300; i++)); do kill -0 "$lldb" 2>/dev/null || break; sleep 0.1; done
  if kill -0 "$lldb" 2>/dev/null; then # missed the launch (or it never relaunched)
    kill "$lldb" 2>/dev/null; wait "$lldb" 2>/dev/null
    open -b com.apple.finder 2>/dev/null || true
    new=$(launched_pid "$app") || return 1
    sleep 1 # let it finish launching, then load late
    "$ROOT/build/mak4-inject" "$new" $(sed -n 's/^expr -- (void\*)dlopen("\(.*\)", 2)$/\1/p' "$tmp/load") >>"$tmp/log" 2>&1 || true
  else wait "$lldb" || true; fi
}

# dock_run NAME LOAD ARG... -> runs ARGs in the NAME runtime and prints its report.
# LOAD=1 loads the runtime first (applying); otherwise a Dock without it has nothing
# to verify or restore.
dock_run() {
  local name=$1 load=$2 app pid port; shift 2
  app=$(runtime_app "$name")
  if [[ $load == 1 ]]; then dock_load "$name" || return 1; fi
  pid=$(app_pid "$app") || return 1
  [[ -x $DOCK_CALL ]] || build build/dock-call
  local rc=0
  if port=$(dock_loaded "$name" "$pid"); then "$DOCK_CALL" "$port" "$@" || rc=$?; else rc=3; fi
  if [[ $rc == 3 ]]; then # no runtime in this process (never loaded, or the app restarted)
    if [[ " $* " == *" restore "* ]]; then echo "PASS: not applied in this $app process."; return 0; fi
    echo "ERROR: not applied in this $app process (it may have restarted; run on again)."; return 1
  fi
  return $rc
}

# dock_watch "set-callback" [APP] -> reapplies on every APP (default Dock) restart
# until Ctrl-C. The callback is a shell function name (APP already running).
dock_watch() {
  local apply=$1 app=${2:-Dock} last='' pid
  echo "Watching $app restarts; Ctrl-C stops. No login service installed."
  while :; do
    pid=$(pgrep -u "$UID" -x "$app" || true)
    if [[ -n $pid && $pid != "$last" ]]; then
      sleep 1
      if "$apply"; then last=$pid; else return 1; fi
    fi
    sleep 2
  done
}
