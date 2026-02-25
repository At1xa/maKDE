#!/usr/bin/env python3
"""Native loader and sandbox extension checks on disposable menu owners."""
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
    if success and result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    if not success and not result.returncode:
        raise RuntimeError("expected failure: " + result.stdout)
    return result.stdout

def line(process):
    if not select.select([process.stdout], [], [], 15)[0]:
        raise RuntimeError("menu owner did not respond")
    result = process.stdout.readline()
    if not result:
        raise RuntimeError("menu owner exited: " + process.stderr.read())
    return result.strip()

results = {}
with tempfile.TemporaryDirectory(prefix="mak4-menus-") as temporary:
    tmp = Path(temporary)
    upgrade_root = tmp / "upgrade"
    (upgrade_root / "build").mkdir(parents=True)
    (upgrade_root / "assets/oxygen-tray").mkdir(parents=True)
    upgrade_library = upgrade_root / "build/menubar-titles.dylib"
    upgrade_library.write_bytes((ROOT / "build/menubar-titles.dylib").read_bytes())
    run(["install_name_tool", "-id", "@rpath/mak4-test-upgrade.dylib", str(upgrade_library)])
    run(["codesign", "--force", "--sign", "-", str(upgrade_library)])
    (upgrade_root / "assets/oxygen-tray/colors").write_bytes((ROOT / "assets/oxygen-tray/colors").read_bytes())
    for sandbox in (False, True):
        bundle = tmp / ("sandbox.app" if sandbox else "plain.app")
        binary = bundle / "Contents/MacOS/target"
        binary.parent.mkdir(parents=True)
        binary.write_bytes((ROOT / "build/menubar-titles-test").read_bytes())
        binary.chmod(0o755)
        (bundle / "Contents/Info.plist").write_bytes(plistlib.dumps({
            "CFBundleIdentifier": "org.mak4.menu-test." + ("sandbox" if sandbox else "plain"),
            "CFBundleExecutable": "target", "CFBundlePackageType": "APPL", "LSBackgroundOnly": True,
        }))
        entitlement = tmp / "entitlements.plist"
        values = {"com.apple.security.cs.disable-library-validation": True}
        if sandbox:
            values["com.apple.security.app-sandbox"] = True
        entitlement.write_bytes(plistlib.dumps(values))
        run(["codesign", "--force", "--sign", "-", "--options", "runtime", "--entitlements", str(entitlement), str(bundle)])
        process = subprocess.Popen([str(binary), "--serve"], text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            assert line(process) == "ready"
            controller = [str(ROOT / "build/menubar-titles"), str(ROOT)]
            def command(verb, success=True, root=ROOT):
                return run([controller[0], str(root), verb, "--pid", str(process.pid)], success)
            def draw():
                os.kill(process.pid, signal.SIGUSR1)
                return json.loads(line(process))
            # Status/off must not load an otherwise missing image.
            command("status", success=False)
            command("off")
            stock = draw()
            command("on")
            own = draw()
            assert stock["pixels_sha256"] != own["pixels_sha256"], (stock, own)
            before = command("status")
            time.sleep(1)
            after = command("status")
            assert before == after, "idle time caused title drawing/cache work"
            # A rebuilt controller must still reach the image recorded for this
            # process, even when its current runtime hash has changed.
            command("status", root=upgrade_root)
            command("off", root=upgrade_root)
            assert draw()["pixels_sha256"] == stock["pixels_sha256"]
            command("on")
            command("on", root=upgrade_root)
            command("status")
            command("off")
            restored = draw()
            assert restored["pixels_sha256"] == stock["pixels_sha256"], (stock, restored)
            command("status", success=False)
            results["sandboxed" if sandbox else "unsandboxed"] = {
                "stock": stock, "mak4": own, "restored": restored,
                "idle_draws_unchanged": True, "restore_exact": True,
                "status_without_load": True, "restore_across_rebuild": True,
                "runtime_upgrade": True,
            }
        finally:
            process.terminate()
            process.wait(timeout=5)
print(json.dumps(results, indent=2))
print("PASS: native menu-owner loading, sandbox extensions, unchanged idle draw counters and exact stock restoration.")
