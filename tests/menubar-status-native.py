#!/usr/bin/env python3
"""Load and restore the status preview in disposable signed status owners."""
import json
import os
from pathlib import Path
import plistlib
import select
import signal
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def run(args, success=True):
    result = subprocess.run(args, cwd=ROOT, text=True, capture_output=True, timeout=30)
    if bool(result.returncode == 0) != success:
        raise RuntimeError(result.stdout + result.stderr)
    return result.stdout


def line(process):
    if not select.select([process.stdout], [], [], 15)[0]:
        raise RuntimeError("status owner did not respond")
    value = process.stdout.readline()
    if not value:
        raise RuntimeError("status owner exited: " + process.stderr.read())
    return value.strip()


results = {}
with tempfile.TemporaryDirectory(prefix="mak4-status-native-") as directory:
    tmp = Path(directory)
    for sandbox in (False, True):
        name = "sandbox" if sandbox else "plain"
        bundle = tmp / (name + ".app")
        binary = bundle / "Contents/MacOS/owner"
        binary.parent.mkdir(parents=True)
        run(["clang++", "-arch", "arm64e", "-std=c++17", "-fobjc-arc",
             str(ROOT / "tests/menubar-status-owner.mm"), "-framework", "AppKit", "-o", str(binary)])
        (bundle / "Contents/Info.plist").write_bytes(plistlib.dumps({
            "CFBundleIdentifier": "org.mak4.status-native." + name,
            "CFBundleExecutable": "owner", "CFBundlePackageType": "APPL", "LSUIElement": True,
        }))
        entitlement = tmp / (name + ".plist")
        values = {"com.apple.security.cs.disable-library-validation": True}
        if sandbox:
            values["com.apple.security.app-sandbox"] = True
        entitlement.write_bytes(plistlib.dumps(values))
        run(["codesign", "--force", "--sign", "-", "--options", "runtime",
             "--entitlements", str(entitlement), str(bundle)])
        process = subprocess.Popen([str(binary)], text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            assert line(process) == "ready"

            def snapshot():
                os.kill(process.pid, signal.SIGUSR1)
                return json.loads(line(process))

            def command(verb, success=True):
                return run([str(ROOT / "build/menubar-status"), str(ROOT), verb,
                            "--pid", str(process.pid)], success)

            stock = snapshot()
            assert not stock["loaded"] and stock["restored"], stock
            command("status", False)
            command("refresh", False)
            command("off")
            assert not snapshot()["loaded"], "read-only commands injected an inactive runtime"
            assert "hosted=1" in command("on")
            hosted = snapshot()
            assert hosted["hosted"] and not hosted["restored"], hosted
            assert hosted["hostHeight"] >= 24, hosted
            time.sleep(0.25)
            before = command("status")
            time.sleep(0.5)
            assert command("status") == before, "idle time caused layout work"
            assert "hosted=1" in command("refresh")
            command("off")
            restored = snapshot()
            assert restored["restored"] and not restored["hosted"], restored
            results[name] = {"hosted": hosted, "restored": restored,
                             "idle_layouts_unchanged": True, "inactive_commands_did_not_load": True}
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
print(json.dumps(results, indent=2))
print("PASS: native status-owner loading, sandbox extensions, idle layout and restoration.")
