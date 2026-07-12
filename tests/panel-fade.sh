#!/bin/bash
# Live: with the installed panel on and native menu-bar outputs retired, opening and
# closing Mission Control must fade the panel windows to zero and restore them.
set -euo pipefail
P=${MAK4_PREFIX:-$(cd -- "$(dirname -- "$(command -v mak4)")/.." && pwd)}/libexec/mak4
S="${TMPDIR:-/tmp}/mak4"
status() { luajit "$P/src/runtime" "$P" "$S" run dock-background 0 fade-status "$P/assets/oxygen-panel"; }
field() { sed -n "s/.* $1=\([0-9.e-]*\)[,.].*/\1/p" <<<"$2"; }
pgrep -fq 'panel-items panel' || { echo 'panel-fade: the installed panel is not running' >&2; exit 1; }
outputs=$(mak4 panel status 2>&1 || true)
[[ $outputs == *'native menu-bar outputs retired; 0 output(s)'* ]] ||
  { echo 'panel-fade: native menu-bar outputs are not retired' >&2; exit 1; }
before=$(status)
open -a 'Mission Control'; sleep 1.5
during=$(status)
open -a 'Mission Control'; sleep 1.5
after=$(status)
echo "$after"
(( $(field fades "$during") > $(field fades "$before") )) || { echo 'panel-fade: no fade on entering Mission Control' >&2; exit 1; }
(( $(field applied "$during") > $(field applied "$before") )) || { echo 'panel-fade: fade reached no panel window' >&2; exit 1; }
[[ $(field minAlpha "$after") == 0 ]] || { echo 'panel-fade: panel windows never reached alpha 0' >&2; exit 1; }
[[ $(field alpha "$after") == 1 ]] || { echo 'panel-fade: panel windows were not restored to alpha 1' >&2; exit 1; }
echo 'PASS: Mission Control fades the panel with native menu-bar outputs retired.'
