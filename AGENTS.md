# Project instructions

Keep development and validation independent of GitHub. Do not add or run GitHub
Actions workflows. Use local build and test commands; preserve compatibility
with a future self-hosted Git remote. Use the user's confirmed commit identity.
Do not add AI co-author trailers to commits.

Always use the installed `suckless` and `antislop` skills when working on this
project. Read their `SKILL.md` files and the task-relevant references before
editing. Apply antislop while working; use `antislop-code` for code comments and
`antislop-ui` for interface changes. Explicit user instructions take precedence.

Installed skill locations in this workspace:

- `/Users/a1/.codex/skills/suckless/SKILL.md`
- `/Users/a1/.codex/skills/antislop/SKILL.md`
- `/Users/a1/.codex/skills/antislop-code/SKILL.md`
- `/Users/a1/.codex/skills/antislop-ui/SKILL.md`

Keep documentation about the current codebase, in man-page form. Keep history,
removed approaches and chronological work logs out of reference documentation.
Use `PANEL_CHECKLIST.md` for remaining work and `research/NOTES.md` for architecture.

The priority is native menu-bar retirement. Replace native production/lifecycle;
transparency, hidden views, native placeholders and covering the native bar do
not establish retirement. Keep general WindowServer/system services running.

Use Bash/C/C++/Objective-C++ for runtime work. Use exact-build REA and the smallest
own-process/live probe to validate private contracts before implementation.
Never call CG/SLS client display APIs from WindowServer. No app-specific rules.

Before live state changes, check `pgrep -fl 'panel-items panel'`. Preserve
existing user windows and settings, and restore test state. A WindowServer crash
or logout during development is acceptable and recoverable (log back in); never
stop, defer, or gate WindowServer injection on it. Use installed `mak4`.
For runtime changes, run `make test AUTO_INSTALL=0`, required focused checks,
`make install`, then commit. Keep commits focused. Documentation-only changes
need link/content validation rather than foreground runtime tests.
