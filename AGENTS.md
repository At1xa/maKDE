# Project instructions

Use the `suckless` skill.

Local build and test only, independent of any Git host. Use the existing Git
identity for commits.

Project manuals live in docs/ (start at docs/Overviews/Research-Index.md) and
remaining work lives in docs/todo/ (start at docs/todo/README.md). Only
README.md, LICENSE and AGENTS.md stay at the repository root; images live in
docs/images/.

The priority is native menu-bar retirement: replace native production and
lifecycle while keeping general WindowServer and system services running.

Native code is C, with Objective-C only where Cocoa requires it. Tooling, tests,
research wrappers and benchmarks use LuaJIT (`scripts/proc.lua`), never use anything else.
Use `scripts/live-probe.lua` for compact read-only live snapshots.

Validate private contracts with exact-build analysis (`scripts/reverse.lua`: Ghidra
and `ipsw`) and the smallest own-process or live probe before implementing. Keep
CG/SLS client display APIs out of WindowServer, and keep rules app-agnostic.

Before live state changes, check `mkd -s` (or `mkd -v -s` for host, admitted
UUID and install diagnostics) alongside `pgrep -fl 'panel-items panel'`.
Preserve the user's windows and settings and restore test state. A WindowServer
crash or logout is recoverable; proceed with WindowServer injection as needed.
Use the installed `mkd`.

For runtime changes: `make test` (does not auto-install, and includes all
LuaJIT checks), the focused live checks, `make install`, then a focused commit.
Do not invoke individual `tests/*.lua` scripts manually unless isolating a
specific failure.
