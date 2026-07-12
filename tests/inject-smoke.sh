#!/bin/bash
# Loads only into a disposable child with get-task-allow, never a desktop process.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/mak4-inject-test.XXXXXXXX")
pid=''
trap '[[ -z $pid ]] || { kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; }; rm -rf "$TMP"' EXIT
cat >"$TMP/target.cpp" <<'CPP'
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
int main() {
    // Cold loads must also work with the fatal Mach guards enabled after reboot.
    if (task_set_exc_guard_behavior(mach_task_self(),TASK_EXC_GUARD_MP_DELIVER|TASK_EXC_GUARD_MP_FATAL)!=KERN_SUCCESS) return 1;
    CFRunLoopRun();
}
CPP
cat >"$TMP/runtime.cpp" <<'CPP'
#include <cstdio>
#include <cstdlib>
#include <pthread.h>
#include <unistd.h>
static void slowThreadCleanup(void *) {
    // The command has completed, but native pthread teardown still owns the
    // worker. Reclamation uncertainty must neither fail nor stall that command.
    usleep(2000000);
    char path[4096];snprintf(path,sizeof path,"%s.teardown",getenv("MAK4_INJECT_TEST_MARKER"));
    FILE *file=fopen(path,"w");if(file){fputs("finished\n",file);fclose(file);}
}
__attribute__((constructor)) static void loaded() {
    usleep(25000);
    // Exercise pthread TLS rather than merely running trivial shellcode.
    if (!pthread_self()) abort();
    FILE *f = fopen(getenv("MAK4_INJECT_TEST_MARKER"), "w");
    if (!f) abort();
    fputs("loaded\n", f); fclose(f);
    pthread_key_t key;
    if(pthread_key_create(&key,slowThreadCleanup) || pthread_setspecific(key,(void *)1))abort();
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
[[ ! -e $TMP/marker.teardown ]] # successful cold load returned before slow native teardown
kill -0 "$pid"
# A second dlopen succeeds and the target remains alive.
"$ROOT/build/mak4-inject" "$pid" "$TMP/runtime.dylib"
kill -0 "$pid"
# Fast detached workers must keep their port identity until exit is checked, even
# when their original borrowed pthread port name would already have been recycled.
cat >"$TMP/guarded-loader.cpp" <<'CPP'
#include <mach/mach.h>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include "api.hpp"
int main(int argc,char **argv) {
    if (argc!=3 || task_set_exc_guard_behavior(mach_task_self(),TASK_EXC_GUARD_MP_DELIVER|TASK_EXC_GUARD_MP_FATAL)!=KERN_SUCCESS) return 2;
    try {
        for (int i=0;i<64;++i) injection::run(atoi(argv[1]),argv[2]);
        return 0;
    } catch (const std::exception &error) { fprintf(stderr,"%s\n",error.what()); return 1; }
}
CPP
clang++ -arch arm64e -std=c++17 -O2 -DMAK4_INJECT_LIBRARY -I"$ROOT/src/inject" "$TMP/guarded-loader.cpp" "$ROOT/src/inject/main.cpp" "$ROOT/src/inject/bootstrap.S" -o "$TMP/guarded-loader"
codesign --force --sign - --entitlements "$ROOT/src/inject/entitlements.plist" "$TMP/guarded-loader"
# Guard the controller itself: the reported INVALID_NAME was in controller
# cleanup, not in the disposable target's code. Exercise 64 loads per controller.
"$TMP/guarded-loader" "$pid" "$TMP/runtime.dylib"
kill -0 "$pid"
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
# Exercise the production loader, hashed image name, and real runtime port.
cat >"$TMP/load.lua" <<'LUA'
package.path = arg[1] .. '/src/?.lua;' .. package.path
local runtime = require('runtime')
runtime.setup(arg[1], arg[2])
local options = {pid = tonumber(arg[3]), dylib = arg[1] .. '/build/dock-background.dylib'}
os.exit(runtime.load({'native-test'}, '0', options) and 0 or 1)
LUA
luajit "$TMP/load.lua" "$ROOT" "$TMP/state" "$pid"
port=$(luajit "$ROOT/src/runtime" "$ROOT" "$TMP/state" loaded native-test "$pid")
"$ROOT/build/dock-call" "$port" ping
# A second load uses the existing port, with no injection.
luajit "$TMP/load.lua" "$ROOT" "$TMP/state" "$pid"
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
