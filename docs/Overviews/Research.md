Exact-build native analysis with Ghidra, ipsw and LuaJIT wrappers.

## Synopsis

`scripts/reverse setup|extract|ui`

`scripts/reverse mcp [PROJECT] [--port N] [--allow-scripting]`

`scripts/reverse ipsw [ARG ...]`

`scripts/reverse analyze|decompile|symbols|label TARGET [ARGUMENT ...]`

## Description

Before patching any private macOS routine, **mak4** verifies the running binary
UUID, method encodings and instruction bytes with local `ipsw` and Ghidra
wrappers. Normal builds and offline tests do not require these tools.

Recover native behavior from the exact running binary. Do not infer producer
shutdown from rendering changes or substitute client-side visuals for ownership.
Use verified instruction bytes and own-process differential fixtures wherever
native computations can be isolated. Keep Apple bytes out of shipped code.

The wrappers and tool installer are pure LuaJIT with no shell or Ruby
dependencies. Research tools (`java`, `ghidra`, `reva` and `ipsw`), binaries
and Ghidra projects live under `$MAK4_RESEARCH` (default
`~/Library/mak4-re`). `scripts/proc.lua` provides LuaJIT FFI
`posix_spawnp` supervision and filesystem helpers. `scripts/research-tools.lua`
verifies and extracts the pinned archives (`java`, `ghidra` 12.2, `reva` and
`ipsw`). `scripts/research.lua` provides JSON, Mach-O UUID checks and process
helpers without third-party Lua modules.

### Wrappers and evidence

- `scripts/reverse`: Installs tools, serves ReVa headless (`mcp`) and forwards
  `ipsw` commands. The wrapper extracts dyld cache images via
  `ipsw dyld extract` (with `ExportDyld.java` fallback), thins universal
  binaries (`WindowManager`) via `xcrun lipo` and manages saved Ghidra projects.

- `build/objc-address`: Resolves implementations and image UUIDs without invoking the selected method.
  `build/appkit-selectors` reports runtime encodings.

Tool downloads, extracted images and projects live under `$MAK4_RESEARCH`:
`downloads`, `tools`, `binaries`, `projects` and `decompiled`. Save current probe
artifacts under a descriptive topic directory there. Do not add dated status
reports, agent transcripts, benchmark snapshots or duplicate documentation to
the research directory.

Record image UUID, architecture, SHA-256, address and exact instruction range.
Distinguish `ipsw` cache reads, saved-project exports, live own-process reads and
inferences. A tool error is not successful analysis. Validate assembly when a
decompiler loses ABI, rounding, pointer authentication or lifecycle detail.
Never call discovered methods merely because their names sound suitable.

Before installing a private hook, verify the target class, signature and relevant
instruction bytes. Respect process ownership and use own-process probes first.
WindowServer code must use server objects; CG and SLS client display APIs assert
in that process. Never use session teardown as menu-bar retirement.

`reverse decompile` requires a matching saved project and exports the project
read-only. Live Control Center labels require an explicit positive PID and
matching UUID. Compile dependencies (`upstream`) and research tool pins (`tools`)
are separated in `.quire/config.lua`; upgrade pinned research tools explicitly
with `quire deps upgrade --tools`.

## Options

`reverse --analysis-seconds N` sets a positive Ghidra per-file analysis timeout
(default 300 seconds). `reverse label --pid PID` selects the live Control Center
owner. `reverse label --classes CLASS ...` adds AppKit class-name filters.

`reverse mcp` serves ReVa headless on `127.0.0.1:8765` (override with
`--port N`) with analysis groups enabled and scripting disabled unless
`--allow-scripting` is passed. Prefer `reverse ipsw` for fast symbol, ObjC (`--arch arm64e -o -V` for universal binaries) and
arm64e disassembly lookups. In ReVa `get-decompilation`, pass
`includeIncomingReferences: false` with an explicit `limit` for fast
single-function reads; use `get-callers-decompiled` when callers are needed.

## Files

`$MAK4_RESEARCH` (default `~/Library/mak4-re`) holds downloads, research
tools, extracted binaries, saved projects and evidence outside the repository.

`~/ghidra_scripts/` holds the Ghidra headless scripts (`DecompileSelected.java`,
`ExportDyld.java`, `ImportObjC.java`, `ListSymbols.java`); override the directory
with `MAK4_GHIDRA_SCRIPTS`.

`scripts/research-tools.lua` defines and installs the pinned research tools.

`.quire/config.lua` separates compile dependencies (`upstream`) from research
tools (`tools`).

## Exit Status

Zero indicates success. Invalid arguments, rejected operations, mismatched UUIDs,
child failures, malformed responses and analysis errors produce a nonzero status.

## Examples

`scripts/reverse setup`

`scripts/reverse extract`

`scripts/reverse ipsw dyld symaddr /System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld/dyld_shared_cache_arm64e SkyLight`

`scripts/reverse decompile SkyLight 0x185e08bdc`

## See Also

- [Getting Started](Getting-Started.md)
- [Menu-bar ownership](Menu-Ownership.md)
- [Space contracts](Spaces.md)
- [Dock compatibility](Dock.md)
