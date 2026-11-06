#!/bin/bash
# The real cross-process control channel, between two copies of the test program.
# No other app is touched.
set -euo pipefail
test=${1:-build/menubar-control-port-test}

# Start a stand-in owner and wait (up to 5 s) for it to say "ready".
exec {owner_out}< <("$test" serve)
owner=$!
trap 'kill "$owner" 2>/dev/null || true; wait "$owner" 2>/dev/null || true' EXIT
read -r -t 5 line <&"$owner_out" || { echo 'FAIL: owner did not start'; exit 1; }
[[ $line == ready ]] || { echo "FAIL: owner said '$line', expected 'ready'"; exit 1; }

# Each command must arrive with its argument intact, Unicode and spaces included.
count=0
for pair in 'verify|' 'set|a path with spaces/ş' 'restore|'; do
  count=$((count + 1)); command=${pair%%|*} argument=${pair#*|}
  "$test" "$owner" "$command" "$argument" "main $count $command $argument" \
    || { echo "FAIL: '$command' was not delivered"; exit 1; }
done
echo 'PASS: commands, Unicode arguments and main-thread delivery'

# Once the owner exits, its endpoint is gone (exit 3) and nothing restarts it.
kill "$owner"; wait "$owner" 2>/dev/null || true
trap - EXIT
status=0; "$test" "$owner" verify '' '' 2>/dev/null || status=$?
[[ $status == 3 ]] || { echo "FAIL: after the owner exited, got exit $status, expected 3"; exit 1; }
echo 'PASS: the endpoint disappears with its owner'
