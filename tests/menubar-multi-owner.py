#!/usr/bin/env python3
"""Interleave two real native status owners, then compare hosted/native slots."""
import json
import os
from pathlib import Path
import plistlib
import select
import signal
import subprocess
import tempfile
import time

ROOT=Path(__file__).resolve().parents[1]
def run(args):
    r=subprocess.run(args,capture_output=True,text=True,timeout=30)
    if r.returncode:raise RuntimeError(r.stdout+r.stderr)
    return r.stdout
def line(owner):
    if not select.select([owner.stdout],[],[],5)[0]:raise RuntimeError("owner did not respond")
    return owner.stdout.readline().strip()
def snapshot(owner):
    os.kill(owner.pid,signal.SIGUSR1);return json.loads(line(owner))

state=Path(os.environ.get("TMPDIR",tempfile.gettempdir()))/"mak4/menu-status/bar.json"
saved=state.read_bytes() if state.exists() else None
owners=[]
with tempfile.TemporaryDirectory(prefix="mak4-multi-owner-") as directory:
    home=Path(directory);(home/"build").mkdir();(home/"config").mkdir()
    (home/"build/menubar-status.dylib").symlink_to(ROOT/"build/menubar-status.dylib")
    (home/"config/menubar.json").write_text(json.dumps({"location":"bottom","thickness":32}))
    def command(owner,verb):
        return run([str(ROOT/"build/menubar-status"),str(home),verb,"--pid",str(owner.pid)])
    try:
        for name in ("a","b"):
            bundle=home/(name+".app");binary=bundle/"Contents/MacOS/owner";binary.parent.mkdir(parents=True)
            run(["clang++","-arch","arm64e","-std=c++17","-fobjc-arc",str(ROOT/"tests/menubar-multi-owner.mm"),"-framework","AppKit","-o",str(binary)])
            (bundle/"Contents/Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier":"org.mak4.multi-owner."+name,
                "CFBundleExecutable":"owner","CFBundlePackageType":"APPL","LSUIElement":True}))
            entitlement=home/(name+".plist");entitlement.write_bytes(plistlib.dumps({"com.apple.security.cs.disable-library-validation":True}))
            run(["codesign","--force","--sign","-","--options","runtime","--entitlements",str(entitlement),str(bundle)])
            owner=subprocess.Popen([str(binary)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True);owners.append(owner)
            assert line(owner)=="ready";time.sleep(.2)
        for owner in owners:
            os.kill(owner.pid,signal.SIGUSR2);assert line(owner)=="added";time.sleep(.2)
        before=[snapshot(owner) for owner in owners]
        order=sorted((item["nativeX"],index) for index,rows in enumerate(before) for item in rows)
        assert [index for _,index in order] in ([0,1,0,1],[1,0,1,0]), ("native items did not interleave",before)
        for owner in owners:command(owner,"on")
        time.sleep(.2)
        after=[snapshot(owner) for owner in owners]
        flat=[item for rows in after for item in rows]
        assert all(item["hosted"] for item in flat),after
        for item in flat:
            assert abs(item["hostX"]-item["nativeX"])<.5,("native slot lost",item)
        flat.sort(key=lambda item:item["hostX"])
        assert all(a["hostX"]+a["hostWidth"]<=b["hostX"]+.5 for a,b in zip(flat,flat[1:])),("owners overlap",after)
        print(json.dumps({"native":before,"hosted":after},indent=2))
        for owner in owners:command(owner,"off")
        assert all(not item["hosted"] for owner in owners for item in snapshot(owner)),"native ownership not restored"
        print("PASS: interleaved native slots, two real owners, no overlap and exact native ownership restoration")
    finally:
        for owner in owners:
            try:
                if owner.poll() is None:command(owner,"off")
            except Exception:
                pass # Always terminate every disposable owner, even after a failed command.
            finally:
                owner.terminate();owner.wait(timeout=5)
        if saved is None:state.unlink(missing_ok=True)
        else:state.write_bytes(saved)
