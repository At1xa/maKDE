#!/bin/bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT

report() {
  rm -rf "$tmp/rows"; mkdir "$tmp/rows"
  printf '%b' "$1" >"$tmp/rows/job"
  printf '%s\n' "$2" >"$tmp/rows/job.rc"
  "$ROOT/build/mak4-report" row "$tmp/rows" job job >"$tmp/rows/out"
}
report 'PASS: ready\n' 0; grep -q '^\[  OK  \] job ' "$tmp/rows/out"
if report 'PASS: partial\nERROR: it broke\n' 0; then exit 1; fi
grep -qx '         it broke' "$tmp/rows/out"
if report '' 0; then exit 1; fi
if report 'PASS: ready\n' 1; then exit 1; fi
echo 'PASS: empty/error/nonzero reports fail; successful reports pass.'
