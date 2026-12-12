# Project instructions

Use the `suckless` skill.

Local build and test only, independent of any Git host. Use the existing Git
identity for commits.

Project manuals live in docs/ (start at docs/Overviews/Research-Index.md) and
remaining work lives in todo/ (start at todo/README.md).

The priority is native menu-bar retirement: replace native production and
lifecycle while keeping general WindowServer and system services running.

Native code is C, with Objective-C only where Cocoa requires it. Tooling, tests,
research wrappers and benchmarks use LuaJIT (`scripts/proc.lua`), never shell
scripts or Ruby, and never in runtime hot paths.

Validate private contracts with exact-build analysis (`scripts/reverse`: Ghidra
and `ipsw`) and the smallest own-process or live probe before implementing. Keep
CG/SLS client display APIs out of WindowServer, and keep rules app-agnostic.

Before live state changes, check `mak4 -s` (or `mak4 -v -s` for host, admitted
UUID and install diagnostics) alongside `pgrep -fl 'panel-items panel'`.
Preserve the user's windows and settings and restore test state. A WindowServer
crash or logout is recoverable; proceed with WindowServer injection as needed.
Use the installed `mak4`.

For runtime changes: `make test` (offline only — never auto-installs, and
includes all LuaJIT checks and `test-manuals` when `quire` is installed), the
focused live checks, `make install`, then a focused commit. Do not invoke
individual `tests/*.lua` scripts or `quire sync`/`check`/`lint` manually unless
isolating a specific failure: `hooks/check.lua` auto-syncs and lints `quire`
on doc edits, `.git/hooks/pre-commit` syncs on commit, and `make test` runs
everything offline. Documentation-only changes need only `make test-manuals`.
`quire` is optional: `make install` and `make test` succeed without it.
