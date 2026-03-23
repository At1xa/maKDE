#!/bin/bash
# Loads only into a disposable child with get-task-allow, never a desktop process.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/mak4-inject-test.XXXXXXXX")
pid=''
trap '[[ -z $pid ]] || { kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; }; rm -rf "$TMP"' EXIT
cat >"$TMP/target.cpp" <<'CPP'
#include <CoreFoundation/CoreFoundation.h>
int main() { CFRunLoopRun(); }
CPP
cat >"$TMP/runtime.cpp" <<'CPP'
#include <cstdio>
#include <cstdlib>
#include <pthread.h>
__attribute__((constructor)) static void loaded() {
    // Exercise pthread TLS rather than merely running trivial shellcode.
    if (!pthread_self()) abort();
    FILE *f = fopen(getenv("MAK4_INJECT_TEST_MARKER"), "w");
    if (!f) abort();
    fputs("loaded\n", f); fclose(f);
}
CPP
cat >"$TMP/entitlements.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>com.apple.security.get-task-allow</key><true/></dict></plist>
PLIST
make -s -C "$ROOT" build/mak4-inject build/dock-call build/dock-background.dylib build/menubar.dylib
clang++ -arch arm64e "$TMP/target.cpp" -framework CoreFoundation -o "$TMP/target"
clang++ -arch arm64e -dynamiclib "$TMP/runtime.cpp" -o "$TMP/runtime.dylib"
codesign --force --sign - --entitlements "$TMP/entitlements.plist" "$TMP/target"
codesign --force --sign - "$TMP/runtime.dylib"
MAK4_INJECT_TEST_MARKER="$TMP/marker" "$TMP/target" & pid=$!
sleep 0.1
"$ROOT/build/mak4-inject" "$pid" "$TMP/runtime.dylib"
[[ $(cat "$TMP/marker") == loaded ]]
kill -0 "$pid"
# A second dlopen succeeds and the target remains alive.
"$ROOT/build/mak4-inject" "$pid" "$TMP/runtime.dylib"
kill -0 "$pid"
# Fast detached workers must keep their port identity until exit is checked, even
# when their original borrowed pthread port name would already have been recycled.
repeated=()
for ((i=0;i<64;i++)); do repeated+=("$TMP/runtime.dylib"); done
"$ROOT/build/mak4-inject" "$pid" "${repeated[@]}"
kill -0 "$pid"
# Multiple libraries and a dlopen failure exercise completion/error handling.
cp "$TMP/runtime.dylib" "$TMP/second.dylib"
"$ROOT/build/mak4-inject" "$pid" "$TMP/runtime.dylib" "$TMP/second.dylib"
printf 'not a Mach-O library\n' >"$TMP/invalid.dylib"
if "$ROOT/build/mak4-inject" "$pid" "$TMP/invalid.dylib"; then exit 1; fi
kill -0 "$pid"
if "$ROOT/build/mak4-inject" invalid "$TMP/runtime.dylib"; then exit 1; fi
if "$ROOT/build/mak4-inject" "$pid" relative.dylib; then exit 1; fi
# Exercise the production shell loader, hashed image name, and real runtime port.
source "$ROOT/src/inject.sh"
DOCK_STATE="$TMP/state"
TEST_PID=$pid
runtime_app() { echo native-test; }
app_pid() { echo "$TEST_PID"; }
runtime_dylib() { echo "$ROOT/build/dock-background.dylib"; }
dock_load native-test
port=$(dock_loaded native-test "$pid")
"$ROOT/build/dock-call" "$port" ping
# A second shell load uses the existing port, with no injection.
dock_load native-test
kill -0 "$pid"
# WindowServer-style channel: native constructors install a vnode listener,
# then requests execute on the child's main queue without another injection.
cp "$ROOT/build/menubar.dylib" "$TMP/menu.dylib"
"$ROOT/build/mak4-inject" "$pid" "$TMP/menu.dylib"
printf 'test-1\nverify\n%s\n' "$TMP/menu-report" >"$TMP/menu.request.tmp"
mv "$TMP/menu.request.tmp" "$TMP/menu.request"
for ((i=0;i<100;i++)); do [[ -f $TMP/menu-report ]] && break; sleep 0.02; done
[[ -f $TMP/menu-report.ack ]]
rg -q '^ERROR: No Oxygen menu bar' "$TMP/menu-report"
kill -0 "$pid"
echo 'Native injection passed, including the runtime port, shell loader and menu-bar file channel.'  
