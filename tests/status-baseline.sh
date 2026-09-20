#!/bin/bash
set -euo pipefail

(( $# == 2 )) || { echo 'usage: status-baseline.sh INSTALLED_MAK4 OUTPUT.json' >&2; exit 2; }
mak4=$1
output=$2
restore=0

cleanup() {
	local status=$?
	trap - EXIT
	if (( restore )); then
		"$mak4" panel on || status=1
	fi
	exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

[[ -x $mak4 ]] || { echo "Installed mak4 missing: $mak4" >&2; exit 1; }
if pgrep -fl 'panel-items panel'; then
	restore=1
	"$mak4" panel off
else
	status=$?
	(( status == 1 )) || { echo 'Cannot determine panel state; baseline not run.' >&2; exit 1; }
fi

mkdir -p "$(dirname "$output")"
if [[ -e $output ]]; then
	archive=$(mktemp "${output}.previous.XXXXXX")
	mv "$output" "$archive"
	printf 'Previous report: %s\n' "$archive"
fi
MAK4_PANEL_CHANNEL=status-baseline ./build/status-baseline-probe "$output"
[[ -s $output ]]
