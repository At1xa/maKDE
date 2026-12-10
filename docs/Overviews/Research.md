Exact-build native analysis and project-owned REA wrappers.

## Synopsis

`scripts/rea [COMMAND ...]`

`scripts/rea-session PLAN.json OUTPUT_DIRECTORY`

`scripts/rea-control-center [OUTPUT_DIRECTORY] [--placement]`

`scripts/reverse setup|extract|ui`

`scripts/reverse analyze|decompile|symbols|label TARGET [ARGUMENT ...]`

## Description

Before patching any private macOS routine, **mak4** verifies the running binary
UUID, method encodings and instruction bytes with local REA and Ghidra wrappers.
Normal builds and offline tests do not require these tools.

Recover native behavior from the exact running binary. Do not infer producer
shutdown from rendering changes or substitute client-side visuals for ownership.
Use verified instruction bytes and own-process differential fixtures wherever
native computations can be isolated. Keep Apple bytes out of shipped code.

The wrappers and tool installer are maintained by this project in pure LuaJIT
with no shell scripts or Ruby dependencies.
REA's pinned upstream checkout and research tools (`java`, `ghidra`, `node`)
live under ignored `$MAK4_RESEARCH/local/`.
`scripts/proc.lua` provides pure LuaJIT FFI `posix_spawnp` process supervision
and filesystem helpers.
`scripts/research-tools.lua` downloads, checksum-verifies and extracts the
pinned research archives.
`scripts/research.lua` provides JSON, Mach-O UUID validation and session helpers
without third-party Lua modules.

- `scripts/reverse`: Manages extraction and saved Ghidra projects.

- `scripts/rea`: Runs the pinned checkout-local REA CLI/MCP.

- `scripts/rea-session PLAN.json OUTPUT_DIRECTORY`: Executes a plan in one persistent server.
  Plans contain objects with `name` and `arguments`; an empty plan discovers schemas.
  Outputs include errors and tool schemas.

- `build/objc-address`: Resolves implementations and image UUIDs without invoking the selected method.
  `build/appkit-selectors` reports runtime encodings.

Tool dependencies and extracted images live in directories under `$MAK4_RESEARCH/local`:
rea, kde, binaries, projects, decompiled and tools. Save current probe artifacts
under a descriptive topic directory in local. Do not add dated status reports,
agent transcripts, benchmark snapshots or duplicate documentation to the research directory.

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
`reverse decompile` requires a matching saved project and exports the project read-only.
Live Control Center labels require an explicit positive PID and matching UUID.

## Options

`reverse --analysis-seconds N` sets a positive Ghidra per-file analysis timeout
(default 300 seconds). `reverse label --pid PID` selects the live Control Center
owner. `reverse label --classes CLASS ...` adds AppKit class-name filters.
`rea-control-center --placement` selects the admitted-build popup-placement survey;
other image UUIDs are rejected before using its fixed addresses.

## Files

`$MAK4_RESEARCH/local/` holds dependencies, extracted binaries, saved projects and
evidence. These files are ignored by Git.

`~/ghidra_scripts/` holds the Ghidra headless scripts (`DecompileSelected.java`,
`ExportDyld.java`, `ImportObjC.java`, `ListSymbols.java`); override the directory
with `MAK4_GHIDRA_SCRIPTS`.

`scripts/research-tools.lua` defines and installs the pinned research tools.

## Exit Status

Zero indicates success. Invalid arguments, rejected operations, mismatched UUIDs,
child failures, malformed responses and analysis errors produce a nonzero status.

## Examples

`scripts/reverse decompile SkyLight 0x185e08bdc`

## See Also

- [Getting Started](Getting-Started.md)
- [Menu-bar ownership](Menu-Ownership.md)
- [Space contracts](Spaces.md)
- [Dock compatibility](Dock.md)
