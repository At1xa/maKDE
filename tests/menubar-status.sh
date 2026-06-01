#!/bin/bash
# Native status-window checks, run inside a throwaway registered app (it comes to
# the foreground). Live: run through `make test-live`.
set -euo pipefail
cd "$(dirname "$0")/.."
source tests/lib.sh
directory=$(mktemp -d "${TMPDIR:-/tmp}/mak4-status-tests.XXXXXX")
trap 'rm -rf "$directory"' EXIT
binary=$(make_app "$directory" 'Status Tests' org.mak4.tests.status build/menubar-status-test)
"$binary" "$PWD/build/menubar-status-test.dylib" "$PWD/build/menubar-status-second.dylib"
