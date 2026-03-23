#!/usr/bin/env python3
"""Exercise the real cross-process control transport without injecting any owner."""
from pathlib import Path
import select
import subprocess

ROOT = Path(__file__).resolve().parents[1]
binary = str(ROOT / "build/menubar-control-port-test")
owner = subprocess.Popen([binary, "serve"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
try:
    assert select.select([owner.stdout], [], [], 5)[0], "owner did not start"
    assert owner.stdout.readline().strip() == "ready"
    for count, (command, argument) in enumerate([("verify", ""), ("set", "a path with spaces/ş"), ("restore", "")], 1):
        subprocess.run([binary, str(owner.pid), command, argument, f"main {count} {command} {argument}"],
                       check=True, timeout=5)
finally:
    owner.terminate()
    owner.wait(timeout=5)
# The endpoint goes away with its owner; absence never starts another owner.
result = subprocess.run([binary, str(owner.pid), "verify", "", ""], timeout=5, capture_output=True)
assert result.returncode == 3, result.stderr
print("PASS: cross-process menu commands, Unicode arguments, main-thread delivery and owner-exit cleanup")
