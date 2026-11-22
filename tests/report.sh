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

rm -rf "$tmp/rows"; mkdir "$tmp/rows"
printf 'PASS: native menu bar retired\n' >"$tmp/rows/menu-bar"
printf '0\n' >"$tmp/rows/menu-bar.rc"
"$ROOT/build/mak4-report" row "$tmp/rows" "Menu bar" menu-bar >"$tmp/rows/out"
grep -q '^\[  OK  \] Menu bar ' "$tmp/rows/out"

printf 'OFF: menu bar stopped\n' >"$tmp/rows/menu-bar"
"$ROOT/build/mak4-report" row "$tmp/rows" "Menu bar" menu-bar >"$tmp/rows/out"
grep -q '^\[ STOP \] Menu bar ' "$tmp/rows/out"

printf 'ERROR: menu bar failed\n' >"$tmp/rows/menu-bar"
printf '1\n' >"$tmp/rows/menu-bar.rc"
if "$ROOT/build/mak4-report" row "$tmp/rows" "Menu bar" menu-bar >"$tmp/rows/out"; then
  exit 1
fi
grep -q '^\[ FAIL \] Menu bar ' "$tmp/rows/out"

echo 'PASS: empty/error/nonzero reports fail; successful reports pass.'
