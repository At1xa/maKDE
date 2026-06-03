#!/bin/bash
# Lets Claude (Opus 5.5) and Codex (GPT 6.1, low reasoning) keep working on mak4
# unattended, taking turns: they share this checkout and the live desktop, so two
# never run at once. Each turn starts with a snapshot (scripts/backup.sh) and is
# logged in research/local/agents/.
#   agents.sh [ROUNDS]   run ROUNDS rounds of Claude then Codex (default 5)
# Stops early when research/local/agents/stop exists, or after two turns in a row
# that commit nothing. Each turn may run for $MAK4_AGENT_HOURS hours (default 2).
# Both agents run without permission prompts or sandbox; mak4 needs the live system.
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/.." && pwd)"
ROUNDS=${1:-5}
LOGS="$ROOT/research/local/agents"
CLAUDE_MODEL=${CLAUDE_MODEL:-claude-opus-5-5}
CODEX_MODEL=${CODEX_MODEL:-gpt-6.1-sol}
LIMIT=$(( ${MAK4_AGENT_HOURS:-2} * 3600 ))
PROMPT='Continue mak4 unattended. Read AGENTS.md, README.md and PANEL_CHECKLIST.md
and follow AGENTS.md exactly. Take the highest-priority unchecked checklist item
you can advance, make one focused change, validate it as AGENTS.md requires, run
make install and commit it. Keep the checklist current. Other agents commit to
this branch between your turns: build on their work and do not revert it unless
it is broken. Never push. If nothing can advance without the user, make no change
and say what is needed in one paragraph.'

[[ $ROUNDS =~ ^[0-9]+$ ]] || { echo 'usage: agents.sh [ROUNDS]' >&2; exit 2; }
mkdir -p "$LOGS"; rm -f "$LOGS/stop"
idle=0
# turn NAME COMMAND... -> runs one agent turn; success if it committed.
turn() {
  local name=$1 log before after rc=0; shift
  log="$LOGS/$(date +%Y-%m-%d-%H%M%S)-$name.log"
  "$ROOT/scripts/backup.sh" >/dev/null
  before=$(git -C "$ROOT" rev-parse HEAD)
  echo "$(date +%H:%M) $name started (log: $log)"
  (cd "$ROOT" && /usr/bin/perl -e 'alarm shift; exec @ARGV or die' "$LIMIT" "$@") >"$log" 2>&1 </dev/null || rc=$?
  after=$(git -C "$ROOT" rev-parse HEAD)
  if [[ $before == "$after" ]]; then
    echo "$(date +%H:%M) $name finished, exit $rc, no commit"; return 1
  fi
  echo "$(date +%H:%M) $name finished, exit $rc:"; git -C "$ROOT" log --oneline "$before..$after" | sed 's/^/  /'
}
for ((round = 1; round <= ROUNDS; round++)); do
  for agent in claude codex; do
    [[ ! -e $LOGS/stop ]] || { echo 'Stopped by research/local/agents/stop.'; exit 0; }
    case $agent in
      claude) set -- claude -p "$PROMPT" --model "$CLAUDE_MODEL" --dangerously-skip-permissions ;;
      codex) set -- codex exec -m "$CODEX_MODEL" -c model_reasoning_effort=low --dangerously-bypass-approvals-and-sandbox "$PROMPT" ;;
    esac
    if turn "$agent" "$@"; then idle=0; else idle=$((idle + 1)); fi
    if (( idle >= 2 )); then echo 'Two turns without a commit; stopping.'; exit 0; fi
  done
done
