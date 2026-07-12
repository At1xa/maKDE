# MAK4-RESEARCH(7)

## NAME

mak4-research - exact-build native analysis and project-owned REA wrappers

## SYNOPSIS

`research/tools/rea [COMMAND ...]`

`research/tools/rea-session PLAN.json OUTPUT_DIRECTORY`

`research/tools/rea-swiftc [SWIFTC_ARGUMENT ...]`

`research/tools/rea-control-center [OUTPUT_DIRECTORY] [--placement]`

`research/tools/reverse setup|extract|ui`

`research/tools/reverse analyze|decompile|symbols|label TARGET [ARGUMENT ...]`

## DESCRIPTION

Recover native behavior from the exact running binary. Do not infer producer
shutdown from rendering changes or substitute client-side visuals for ownership.
Use verified instruction bytes and own-process differential fixtures wherever
native computations can be isolated. Keep Apple bytes out of shipped code.

The wrappers are maintained by this project in LuaJIT. They do not come from
REA. REA's pinned upstream checkout and packages remain under ignored
`research/local/rea`. The shared `research/tools/research.lua` module provides
JSON, argument-vector process execution, bounded child cleanup, SHA-256 and
Mach-O UUID validation without third-party Lua modules.
Research toolchain paths follow `HOMEBREW_PREFIX` or `brew --prefix`; the
checkout location is derived from the wrapper's path.

- `research/tools/reverse` manages extraction and saved Ghidra projects.
- `research/tools/rea` runs the pinned checkout-local REA CLI/MCP.
- `research/tools/rea-session PLAN.json OUTPUT_DIRECTORY` executes a plan in one
  persistent server. Plans contain objects with `name` and `arguments`; an empty
  plan discovers schemas. Outputs include errors and tool schemas.
- `build/objc-address` resolves implementations and image UUIDs without invoking
  the selected method. `build/appkit-selectors` reports runtime encodings.
- `research/tools/rea-swiftc` supplies the SDK and local module-map overlay.

Tool dependencies and extracted images live in ignored research/local directories:
rea, kde, binaries, projects, decompiled and tools. Save current probe artifacts
under a descriptive topic directory in local. Do not add dated status reports,
agent transcripts, benchmark snapshots or duplicate documentation to research/.

Record image UUID, architecture, SHA-256, address and exact instruction range.
Distinguish direct REA imports, saved-project exports, live own-process reads and
inferences. A tool error is not successful analysis. Validate assembly when a
decompiler loses ABI, rounding, pointer authentication or lifecycle detail.
Never call discovered methods merely because their names sound suitable.

Before installing a private hook, verify the target class, signature and relevant
instruction bytes. Respect process ownership and use own-process probes first.
WindowServer code must use server objects; CG/SLS client display APIs assert in
that process. Never use session teardown as menu-bar retirement.

The session runner accepts only its read-only tool allowlist, preserves complete
responses and refuses an output directory containing prior session evidence.
MCP requests have a 900-second response deadline; EOF initiates server cleanup.
`reverse decompile` requires a matching saved project and exports it read-only.
Live Control Center labels require an explicit positive PID and matching UUID.

## OPTIONS

`reverse --analysis-seconds N` sets a positive Ghidra per-file analysis timeout
(default 300 seconds). `reverse label --pid PID` selects the live Control Center
owner. `reverse label --classes CLASS ...` adds AppKit class-name filters.
`rea-control-center --placement` selects the admitted-build popup-placement survey;
other image UUIDs are rejected before using its fixed addresses.

## FILES

`research/local/` holds dependencies, extracted binaries, saved projects and
evidence. These files are ignored by Git.

`research/tools/homebrew/` holds research toolchain formulas.

## EXIT STATUS

Zero indicates success. Invalid arguments, rejected operations, mismatched UUIDs,
child failures, malformed responses and analysis errors produce a nonzero status.

## EXAMPLES

`make test-research-tools AUTO_INSTALL=0`

`research/tools/reverse decompile SkyLight 0x185e08bdc`

## SEE ALSO

[Menu-bar ownership](MENU_BAR_RETIREMENT.md),
[Space contracts](NATIVE_BAR_SPACES.md), [Dock compatibility](DOCK_COMPATIBILITY.md).
