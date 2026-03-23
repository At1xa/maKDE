#!/usr/bin/env python3
"""Run native status-window checks in a registered disposable foreground app."""
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="mak4-status-tests-") as directory:
    app = Path(directory) / "Status Tests.app"
    binary = app / "Contents/MacOS/status-tests"
    binary.parent.mkdir(parents=True)
    shutil.copy2(root / "build/menubar-status-test", binary)
    (app / "Contents/Info.plist").write_bytes(plistlib.dumps({
        "CFBundleIdentifier": "org.mak4.tests.status",
        "CFBundleName": "mak4 status tests",
        "CFBundleExecutable": "status-tests",
        "CFBundlePackageType": "APPL",
    }))
    subprocess.run(["codesign", "--force", "--sign", "-", str(app)], check=True, capture_output=True)
    result = subprocess.run([str(binary), str(root / "build/menubar-status-test.dylib"),
                             str(root / "build/menubar-status-second.dylib")], cwd=root, timeout=120)
    raise SystemExit(result.returncode)
