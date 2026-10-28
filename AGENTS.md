# Project instructions

Use the `suckless` and `antislop` skills.

No GitHub: no Actions workflows, local build and test only, nothing tied to one
Git host. Agent runners and repository snapshot managers are out of scope.
Use the existing Git identity for commits. Do not ask for confirmation or repeat
the identity unless it is missing or the user requests a change.

Research is outside the checkout, in `$MAK4_RESEARCH` or `../mak4-research`:
`work/` holds remaining work, one list per area, and `man/` the manuals' sources,
read and written through quire. Start at mak4-research-index(7). Analysis
programs are in `scripts/`; their output goes to `build/probe/`.

The priority is native menu-bar retirement: replace native production and
lifecycle. Transparency, hidden views, placeholders and covering the native bar
are not retirement. Keep general WindowServer and system services running.

Native code is C, with Objective-C only where Cocoa requires it; C++ needs a
stated, concrete advantage. The codebase is migrating off C++ and
Objective-C++: write new code as C modules with plain headers, and when you
change C++ move that logic into such a module, leaving thin glue. Runtime
scripting is LuaJIT; Bash is for build, install and test glue only.

Validate private contracts with exact-build REA and the smallest own-process or
live probe before implementing. Never call CG/SLS client display APIs from
WindowServer. No app-specific rules.

Before live state changes, check `pgrep -fl 'panel-items panel'`. Preserve the
user's windows and settings and restore test state. A WindowServer crash or
logout is recoverable; never stop, defer or gate WindowServer injection on it.
Use the installed `mak4`.

For runtime changes: `make test AUTO_INSTALL=0`, the focused checks, `make
install`, then a focused commit. Documentation-only changes need link and
content checks, not foreground runtime tests.
