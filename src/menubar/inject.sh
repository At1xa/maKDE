#!/bin/bash
# Runs as root. Installs the runtime and the Oxygen pieces where WindowServer's
# sandbox lets it map and read them, then calls the runtime inside WindowServer.
# Loading uses the shared native loader without pausing existing threads; each
# command goes through the runtime's request file (runtime.cpp) in ~0.1 s.
#   inject.sh COMMAND RUNTIME.dylib ASSET_DIR REPORT
set -euo pipefail
[[ $EUID -eq 0 ]] || { echo 'inject.sh must run as root.' >&2; exit 1; }
[[ $# -eq 4 ]] || { echo 'usage: inject.sh COMMAND RUNTIME.dylib ASSET_DIR REPORT' >&2; exit 2; }
cmd=$1 runtime=$2 assets=$3 report=$4
injector="$(cd -- "$(dirname -- "$runtime")" && pwd)/mak4-inject"
case "$cmd" in set|set-over|restore|verify|refresh|toggle|dump|titles-hide|titles-show|height-restore|outputs-retire|outputs-restore|outputs-status|outputs-trace|track-status|kawase-on|kawase-passive|kawase-off|kawase-status|kawase-trace|input-on|input-off|input-status) ;; *) [[ $cmd =~ ^height\ [0-9]{2,3}(\ [0-9]{1,10}){1,32}$ || $cmd =~ ^kawase-(on|passive)\ [0-9]{1,2}\ [0-9]{3}\ [0-9]{1,2}$ ]] || { echo "Unknown command: $cmd" >&2; exit 2; } ;; esac
safe='^/[A-Za-z0-9._/ -]+$'
for p in "$runtime" "$assets" "$report"; do [[ $p =~ $safe && $p != *..* ]] || { echo "Unsafe path: $p" >&2; exit 2; }; done
[[ -f "$runtime" && -f "$assets/pieces.tsv" ]] || { echo 'Runtime or Oxygen pieces missing.' >&2; exit 1; }
# com.apple.WindowServer.sb: file-map-executable is allowed under /Library/GPUBundles.
DEST=/Library/GPUBundles/poc-menubar
LLDB=/Library/Developer/CommandLineTools/usr/bin/lldb
[[ -x $LLDB ]] || LLDB=$(xcrun -f lldb)
# pgrep asks sysmond over XPC, which a root helper started from a tool sandbox
# cannot reach; ps reads the kernel's process table directly.
ws=$(ps -axo pid=,ucomm= | awk '$2=="WindowServer"{print $1; exit}')
[[ -n $ws ]] || { echo 'WindowServer is not running.' >&2; exit 1; }
install -d -o root -g wheel -m 755 "$DEST" "$DEST/oxygen"
new="$DEST/runtime-$("${runtime%/*}/mak4-hash" -a 256 "$runtime" | cut -c1-16).dylib"
[[ -f $new ]] || install -o root -g wheel -m 755 "$runtime" "$new"
loaded=
if [[ -f $DEST/loaded ]]; then
  read -r pid path <"$DEST/loaded" || true
  [[ $pid == "$ws" && -f $path ]] && loaded=$path
fi
call() { # DYLIB COMMAND: one attach, one call, detach (loads DYLIB if needed)
  local commands
  commands=$(mktemp /tmp/poc-menubar-lldb.XXXXXX)
  rm -f "$report"
  {
    # Index symbols once, skip Spotlight dSYM lookups and eager symbol parsing (as for the Dock).
    printf 'settings set symbols.enable-lldb-index-cache true\nsettings set symbols.enable-external-lookup false\n'
    printf 'settings set target.preload-symbols false\nsettings set target.memory-module-load-level minimal\n'
    printf 'process attach --pid %s\n' "$ws"
    printf 'thread select 1\n'
    printf 'script options=lldb.SBExpressionOptions(); options.SetTrapExceptions(False); options.SetTryAllThreads(False); options.SetTimeoutInMicroSeconds(10000000); print(lldb.frame.EvaluateExpression(%s, options))\n' \
      "'((int(*)(const char*,const char*,const char*))(void*)dlsym((void*)dlopen(\"$1\",2),\"menubar_run\"))(\"$2\",\"$DEST/oxygen\",\"$report\")'"
    printf 'process detach\nquit\n'
  } >"$commands"
  "$LLDB" -x -b -s "$commands" >"$report.log" 2>&1 || true
  rm -f "$commands"
  chmod 644 "$report.log"
}
send() { # DYLIB COMMAND: through the loaded runtime's request file (runtime.cpp), no lldb
  local request="${1%.dylib}.request" i
  rm -f "$report" "$report.ack"
  printf '%s.%s.%s\n%s\n%s\n' "$$" "$RANDOM" "$(date +%s)" "$2" "$report" >"$request.tmp"
  mv -f "$request.tmp" "$request"
  # Pickup is immediate; no ack means a runtime without the channel (older build).
  for ((i = 0; i < 50; i++)); do [[ -f $report.ack ]] && break; sleep 0.02; done
  if [[ ! -f $report.ack ]]; then rm -f "$request"; return 1; fi
  for ((i = 0; i < 3000; i++)); do [[ -f $report ]] && break; sleep 0.02; done
  rm -f "$request" "$report.ack"
  [[ -f $report ]]
}
run() { # DYLIB COMMAND: reports PASS/ERROR in $report
  if [[ $1 == "$loaded" ]] && send "$@"; then :
  else
    case ${MAK4_INJECTOR:-native} in
      native)
        # Constructors establish the sandbox-compatible file channel; layer work
        # stays on WindowServer's main queue through that channel.
        "$injector" "$ws" "$1" >"$report.log" 2>&1 || {
          echo 'ERROR: native WindowServer loading failed; see the loader log.' >"$report"; return 1;
        }
        send "$@" || { echo 'ERROR: WindowServer did not answer its request channel.' >"$report"; return 1; } ;;
      lldb) call "$@" ;;
      *) echo 'ERROR: MAK4_INJECTOR must be native or lldb.' >"$report"; return 2 ;;
    esac
  fi
  [[ -f $report ]] || { echo 'ERROR: the runtime did not report; see the LLDB log.' >"$report"; return 1; }
  ! grep -q '^ERROR:' "$report"
}
# The height override belongs to the image that applied it, so the last "height"
# request is recorded for this WindowServer and applied again by a replacement.
heights="$DEST/height" held=
if [[ -f $heights ]]; then read -r pid held <"$heights" || true; [[ $pid == "$ws" ]] || held=; fi
record() { # after a successful COMMAND
  case $1 in "height "*) printf "%s %s\n" "$ws" "$1" >"$heights" ;; height-restore) rm -f "$heights" ;; esac
}
# "height N", outputs-*, kawase-* and input-* also need the current runtime: older images lack them.
if [[ $cmd == set || $cmd == set-over || ( ( $cmd == toggle || $cmd == "height "* || $cmd == outputs-* || $cmd == track-* || ( $cmd == kawase-* && $cmd != kawase-off ) || ( $cmd == input-* && $cmd != input-off ) ) && $loaded != "$new" ) ]]; then
  [[ $cmd == toggle ]] && cmd=set
  if ! diff -rq "$assets" "$DEST/oxygen" >/dev/null 2>&1; then
    rm -rf "$DEST/oxygen" && ditto "$assets" "$DEST/oxygen"
    chown -R root:wheel "$DEST/oxygen" && chmod 755 "$DEST/oxygen" && chmod 644 "$DEST/oxygen"/*
  fi
  # A rebuilt runtime is a new image; the old one gives the menu bar back first
  # (it may already be off, which is fine).
  if [[ -n $loaded && $loaded != "$new" ]]; then
    run "$loaded" restore || true; run "$loaded" height-restore || true; run "$loaded" kawase-off || true; run "$loaded" input-off || true
    if [[ -n $held && $cmd != "height "* ]] && run "$new" "$held"; then loaded=$new; fi
  fi
  status=0; run "$new" "$cmd" || status=$?
  if [[ $status == 0 ]]; then
    record "$cmd"
    printf '%s %s\n' "$ws" "$new" >"$DEST/loaded.tmp"
    mv -f "$DEST/loaded.tmp" "$DEST/loaded"
  fi
  # Older builds are inert once restored; their files are not needed to unload them.
  for old in "$DEST"/*.dylib "$DEST"/*.request; do
    [[ -e $old && ${old%.*} != "${new%.dylib}" ]] && rm -f "$old"
  done
  exit $status
elif [[ -z $loaded && ( $cmd == restore || $cmd == height-restore || $cmd == outputs-restore || $cmd == kawase-off || $cmd == input-off ) ]]; then
  echo "PASS: Apple's menu bar (the Oxygen runtime is not loaded)." >"$report"
elif [[ -z $loaded ]]; then
  echo 'ERROR: the Oxygen menu bar runtime is not loaded in this WindowServer.' >"$report"
  exit 1
else
  run "$loaded" "$cmd" && record "$cmd"
fi
