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
report 'HALT: stopped\n' 0; grep -q '^\[ HALT \] job ' "$tmp/rows/out"
report 'OFF: legacy stopped\n' 0; grep -q '^\[ HALT \] job ' "$tmp/rows/out"
report 'NATV: untouched native\n' 0; grep -q '^\[ NATV \] job ' "$tmp/rows/out"
report 'PASS: subtool ready\nNATV: untouched native\n' 0; grep -q '^\[ NATV \] job ' "$tmp/rows/out"
report 'PASS: subtool ready\nHALT: halted after subtool\n' 0; grep -q '^\[ HALT \] job ' "$tmp/rows/out"
report 'PASS: subtool ready\nOFF: legacy halted after subtool\n' 0; grep -q '^\[ HALT \] job ' "$tmp/rows/out"
if report 'PASS: partial\nERROR: it broke\n' 0; then exit 1; fi
grep -qx '         it broke' "$tmp/rows/out"
if report '' 0; then exit 1; fi
if report 'PASS: ready\n' 1; then exit 1; fi
if report 'NATV: native\n' 1; then exit 1; fi
if report 'HALT: halted\n' 1; then exit 1; fi
if report 'NATV: native\nERROR: broke\n' 0; then exit 1; fi

rm -rf "$tmp/rows"; mkdir "$tmp/rows"
printf 'PASS: native menu bar retired\n' >"$tmp/rows/menu-bar"
printf '0\n' >"$tmp/rows/menu-bar.rc"
"$ROOT/build/mak4-report" row "$tmp/rows" "Menu bar" menu-bar >"$tmp/rows/out"
grep -q '^\[  OK  \] Menu bar ' "$tmp/rows/out"

printf 'HALT: menu bar halted\n' >"$tmp/rows/menu-bar"
"$ROOT/build/mak4-report" row "$tmp/rows" "Menu bar" menu-bar >"$tmp/rows/out"
grep -q '^\[ HALT \] Menu bar ' "$tmp/rows/out"

printf 'NATV: menu bar native\n' >"$tmp/rows/menu-bar"
"$ROOT/build/mak4-report" row "$tmp/rows" "Menu bar" menu-bar >"$tmp/rows/out"
grep -q '^\[ NATV \] Menu bar ' "$tmp/rows/out"

printf 'ERROR: menu bar failed\n' >"$tmp/rows/menu-bar"
printf '1\n' >"$tmp/rows/menu-bar.rc"
if "$ROOT/build/mak4-report" row "$tmp/rows" "Menu bar" menu-bar >"$tmp/rows/out"; then
  exit 1
fi
grep -q '^\[ FAIL \] Menu bar ' "$tmp/rows/out"

rm -rf "$tmp/rows"; mkdir "$tmp/rows"
"$ROOT/build/mak4-report" row "$tmp/rows" "Admin helper" - exe "$tmp/no-such-mak4-root" mak4-root >"$tmp/rows/out"
grep -q '^\[ HALT \] Admin helper ' "$tmp/rows/out"

rm -rf "$tmp/rows"; mkdir "$tmp/rows"
"$ROOT/build/mak4-report" row "$tmp/rows" "Admin helper" - >"$tmp/rows/out"
grep -q '^\[ HALT \] Admin helper ' "$tmp/rows/out"

dock_row() {
  rm -rf "$tmp/rows"; mkdir "$tmp/rows"
  printf '%b' "$1" >"$tmp/rows/dock-background"; printf '%s\n' "$2" >"$tmp/rows/dock-background.rc"
  printf '%b' "$3" >"$tmp/rows/dock-finder-icon"; printf '%s\n' "$4" >"$tmp/rows/dock-finder-icon.rc"
  printf '%b' "$5" >"$tmp/rows/dock-trash-icon"; printf '%s\n' "$6" >"$tmp/rows/dock-trash-icon.rc"
  "$ROOT/build/mak4-report" row "$tmp/rows" Dock - \
    -- Background dock-background \
    -- "Finder icon" dock-finder-icon \
    -- "Trash icon" dock-trash-icon >"$tmp/rows/out"
}

dock_row 'NATV: native\n' 0 'NATV: native\n' 0 'NATV: native\n' 0
grep -q '^\[ NATV \] Dock ' "$tmp/rows/out"
grep -q '^\[ NATV \] ├ Background ' "$tmp/rows/out"
grep -q '^\[ NATV \] └ Trash icon ' "$tmp/rows/out"

dock_row 'NATV: native\n' 0 'HALT: halted\n' 0 'NATV: native\n' 0
grep -q '^\[ HALT \] Dock ' "$tmp/rows/out"

dock_row 'HALT: halted\n' 0 'HALT: halted\n' 0 'HALT: halted\n' 0
grep -q '^\[ HALT \] Dock ' "$tmp/rows/out"

dock_row 'NATV: native\n' 0 'HALT: halted\n' 0 'PASS: active\n' 0
grep -q '^\[  OK  \] Dock ' "$tmp/rows/out"

dock_row 'PASS: active\n' 0 'HALT: halted\n' 0 'NATV: native\n' 0
grep -q '^\[  OK  \] Dock ' "$tmp/rows/out"

if dock_row 'NATV: native\n' 0 'ERROR: dock broke\n' 0 'PASS: active\n' 0; then
  exit 1
fi
grep -q '^\[ FAIL \] Dock ' "$tmp/rows/out"

if dock_row 'PASS: active\n' 0 'HALT: halted\n' 0 'NATV: native\n' 1; then
  exit 1
fi
grep -q '^\[ FAIL \] Dock ' "$tmp/rows/out"

rm -rf "$tmp/rows"; mkdir "$tmp/rows"
printf 'NATV: panel native\n' >"$tmp/rows/panel"; printf '0\n' >"$tmp/rows/panel.rc"
printf 'PASS: menu active\n' >"$tmp/rows/panel-global-menu"; printf '0\n' >"$tmp/rows/panel-global-menu.rc"
printf 'HALT: tray halted\n' >"$tmp/rows/panel-system-tray"; printf '0\n' >"$tmp/rows/panel-system-tray.rc"
"$ROOT/build/mak4-report" row "$tmp/rows" Panel panel \
  -- "Global Menu" panel-global-menu \
  -- "System Tray" panel-system-tray >"$tmp/rows/out"
grep -q '^\[ NATV \] Panel ' "$tmp/rows/out"

printf 'PASS: panel active\n' >"$tmp/rows/panel"; printf '0\n' >"$tmp/rows/panel.rc"
printf 'ERROR: menu failed\n' >"$tmp/rows/panel-global-menu"; printf '1\n' >"$tmp/rows/panel-global-menu.rc"
if "$ROOT/build/mak4-report" row "$tmp/rows" Panel panel \
  -- "Global Menu" panel-global-menu \
  -- "System Tray" panel-system-tray >"$tmp/rows/out"; then
  exit 1
fi
grep -q '^\[ FAIL \] Panel ' "$tmp/rows/out"

echo 'PASS: HALT/NATV/PASS/FAIL classification, overrides, empty groups and multi-part rollups.'
