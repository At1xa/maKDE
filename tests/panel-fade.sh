#!/bin/bash
# Live: with the installed panel on and native menu-bar outputs retired, opening and
# closing Mission Control must fade the panel windows to zero and restore them.
set -euo pipefail
P=${MAK4_PREFIX:-$(cd -- "$(dirname -- "$(command -v mak4)")/.." && pwd)}/libexec/mak4
S="${TMPDIR:-/tmp}/mak4"
report=$(mktemp -d /private/tmp/mak4-panel-fade.XXXXXX)
opened=0
cleanup() {
  if (( opened )); then open -a 'Mission Control'; sleep 1.5; fi
  rm -rf -- "$report"
}
trap cleanup EXIT
status() { luajit "$P/src/runtime" "$P" "$S" run dock-background 0 fade-status "$P/assets/oxygen-panel"; }
field() { sed -n "s/.* $1=\([0-9.e-]*\)[,.].*/\1/p" <<<"$2"; }
wait_alpha() {
  local expected=$1 deadline=$((SECONDS + 10)) current=''
  while (( SECONDS < deadline )); do
    current=$(status) || return 1
    if [[ $(field alpha "$current") == "$expected" ]]; then
      printf '%s\n' "$current"
      return 0
    fi
    sleep .1
  done
  printf 'panel-fade: timed out waiting for alpha %s: %s\n' "$expected" "$current" >&2
  return 1
}
pgrep -fq 'panel-items panel' || { echo 'panel-fade: the installed panel is not running' >&2; exit 1; }
MAK4_REPORT_DIR="$report" mak4 panel status >"$report/status" 2>&1
outputs=$(cat "$report/panel")
[[ $outputs == *'native menu-bar outputs retired; 0 output(s)'* ]] ||
  { echo 'panel-fade: native menu-bar outputs are not retired' >&2; exit 1; }
[[ $outputs == *'overview=0'* ]] ||
  { echo 'panel-fade: leave Mission Control before running the test' >&2; exit 1; }
before=$(wait_alpha 1)
open -a 'Mission Control'; opened=1
during=$(wait_alpha 0)
open -a 'Mission Control'; opened=0
after=$(wait_alpha 1)
echo "$after"
(( $(field fades "$during") > $(field fades "$before") )) || { echo 'panel-fade: no fade on entering Mission Control' >&2; exit 1; }
(( $(field applied "$during") > $(field applied "$before") )) || { echo 'panel-fade: fade reached no panel window' >&2; exit 1; }
[[ $(field minAlpha "$after") == 0 ]] || { echo 'panel-fade: panel windows never reached alpha 0' >&2; exit 1; }
[[ $(field alpha "$after") == 1 ]] || { echo 'panel-fade: panel windows were not restored to alpha 1' >&2; exit 1; }
echo 'PASS: Mission Control fades the panel with native menu-bar outputs retired.'
