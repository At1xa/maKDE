# Handoff: unattended agents and protected backups

Requested by the user and not yet implemented. `mak4-root` already lasts until
restart (`src/root.c`, socket `/var/run/mak4/$UID-<md5 of ROOT>.sock`).

## Protect snapshots from the agents

`scripts/backup.sh` writes to `~/Backups/mak4`, outside the checkout, but the
agents run as the same user without a sandbox.

- After `mv "$snap.partial" "$snap"`, set `chflags uchg` on every **directory** of
  the snapshot (`find "$snap" -type d -exec chflags uchg {} +`). Do not flag
  files: link(2) refuses immutable files, which would break `--link-dest`.
- Retention must run `chflags -R nouchg` on a snapshot before `rm -rf`.
- Copy `scripts/backup.sh` into DEST on each run so `restore` works without the
  checkout.
- While an agent turn runs, take a snapshot every 30 minutes (background loop in
  `turn()`, killed when the turn ends).

## Agent loop with goals (`scripts/agents.sh`)

Run forever until `research/local/agents/stop`. At each turn boundary: Codex if
its usage is available, else Claude if available, else sleep until the earliest
reset. One agent at a time.

- Codex goal: reduce measured cost. `mak4 -v on/off/status` times, idle CPU and
  RSS of panel-items, menubar-bar, window-buttons and the injected runtimes;
  commit with before/after numbers. Model `gpt-6.1-sol`,
  `-c model_reasoning_effort=low`.
- Claude goal: implement `PANEL_CHECKLIST.md` items in order, one per turn.
- Codex limit: `codex exec --json` emits
  `{"type":"error","message":"You've hit your usage limit. ... try again at 3:40 AM."}`.
  Parse the time with `date -j -f '%I:%M %p'` (next day if already past); fall
  back to 30 minutes. A limited attempt fails at once and costs nothing.
- Claude limit: run with `--output-format stream-json --verbose`; a
  `rate_limit_event` carries `rate_limit_info.status`
  (`allowed`, `allowed_warning`, `rejected`) and epoch `resetsAt`.
- An agent with two turns in a row without a commit pauses until its next reset.
