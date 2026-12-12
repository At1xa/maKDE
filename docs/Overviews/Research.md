Exact-build native analysis with Ghidra, ipsw and LuaJIT wrappers.

## Synopsis

`scripts/reverse setup|extract|ui`

`scripts/reverse index [TARGET ...] [--analysis-seconds N] [--overwrite]`

`scripts/reverse mcp [PROJECT] [--port N] [--allow-scripting]`

`scripts/reverse sym SYMBOL [IMAGE]`

`scripts/reverse disass TARGET VADDR_OR_SYMBOL [--cache]`

`scripts/reverse objc TARGET [CLASS]`

`scripts/reverse ipsw [ARG ...]`

`scripts/reverse analyze|decompile|symbols|label TARGET [ARGUMENT ...]`

## Description

Before patching any private macOS routine, **mak4** verifies the running binary
UUID, method encodings and instruction bytes with local `ipsw` and Ghidra
wrappers. Normal builds and tests do not require these tools.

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
`ipsw`), and patches `__swiftcall` into `AARCH64_apple.cspec` during setup.

### Wrappers and evidence

- `scripts/reverse setup` and `extract`: Installs pinned tools, configures
  `__swiftcall`, extracts dyld cache images via `ipsw dyld extract` (with
  `ExportDyld.java` fallback) and thins universal binaries via `xcrun lipo`.

- `scripts/reverse index`: Imports and analyzes targets into
  `mak4_<OSBUILD>.gpr`, skipping targets already imported unless `--overwrite`
  is given. Runs `DisableSlowAnalyzers.java` before analysis and
  `ApplySwiftABI.java` afterward.

- `scripts/reverse sym`, `disass` and `objc`: Runs `ipsw` under `LC_ALL=C` with
  clean routing across dyld cache frameworks and standalone binaries. `sym`
  demangles Swift symbols and passes `--` before selector names. `disass` uses
  `-q` by default (or `cache/` with `--cache`) and prepends an `[abi]` line for
  `x20`, `d0..d3` or `q0..q3` usage. `objc` dumps class interfaces from the dyld
  cache or standalone binaries.

- `build/objc-address`: Resolves implementations and image UUIDs without
  invoking the selected method. `build/appkit-selectors` reports runtime
  encodings.

Tool downloads, extracted images and projects live under `$MAK4_RESEARCH`:
`downloads`, `tools`, `binaries`, `cache`, `projects` and `decompiled`. Save
current probe artifacts under a descriptive topic directory there. Do not add
dated status reports, agent transcripts, benchmark snapshots or duplicate
documentation to the research directory.

Record image UUID, architecture, SHA-256, address and exact instruction range.
Distinguish `ipsw` cache reads, saved-project exports, live own-process reads and
inferences. A tool error is not successful analysis. Validate assembly when a
decompiler loses ABI, rounding, pointer authentication or lifecycle detail.
Never call discovered methods merely because names sound suitable.

Before installing a private hook, verify the target class, signature and
instruction bytes. Respect process ownership and use own-process probes first.
WindowServer code must use server objects; CG and SLS client display APIs assert
in that process. Never use session teardown as menu-bar retirement.

`reverse decompile` requires a matching saved project and exports the project
read-only. Live Control Center labels require an explicit positive PID and
matching UUID. Compile dependencies (`upstream`) and research tool pins (`tools`)
are separated in `.quire/config.lua`. Upgrade pinned research tools explicitly
with `quire deps upgrade --tools`.

## Options

`reverse --analysis-seconds N` sets a positive Ghidra per-file analysis timeout
(default 300 seconds for `analyze`, 180 seconds for `index`). `reverse index`
accepts `--overwrite` to re-import existing targets. `reverse label --pid PID`
selects the live Control Center owner, and `--classes CLASS ...` adds AppKit
class filters.

`reverse mcp` serves ReVa headless on `127.0.0.1:8765` (override with `--port N`)
and defaults to project `mak4_<OSBUILD>`. Analysis groups stay enabled while
scripting stays disabled unless `--allow-scripting` is passed. Resolve Mach-O
symbols and imports via `scripts/reverse sym` and pass raw hex addresses to
ReVa.

## Files

`$MAK4_RESEARCH` (default `~/Library/mak4-re`) holds downloads, research
tools, extracted binaries, caches, saved projects and evidence outside the
repository.

`scripts/` holds `DisableSlowAnalyzers.java` and `ApplySwiftABI.java` alongside
the LuaJIT wrappers. `~/ghidra_scripts/` holds `DecompileSelected.java`,
`ExportDyld.java`, `ImportObjC.java` and `ListSymbols.java`; override the
directory with `MAK4_GHIDRA_SCRIPTS`.

`scripts/research-tools.lua` defines and installs the pinned research tools.
`scripts/research.lua` provides JSON, Mach-O UUID checks and process helpers
without third-party Lua modules.

`.quire/config.lua` separates compile dependencies (`upstream`) from research
tools (`tools`).

## Exit Status

Zero indicates success. Invalid arguments, rejected operations, mismatched UUIDs,
child failures, malformed responses and analysis errors produce a nonzero status.

## Examples

`scripts/reverse setup`

`scripts/reverse extract`

`scripts/reverse index WindowManager Dock`

`scripts/reverse sym '-[NSWindow constrainFrameRect:toScreen:]' AppKit`

`scripts/reverse disass WindowManager 0x10047a85c`

`scripts/reverse objc SkyLight`

`scripts/reverse mcp`

`scripts/reverse decompile SkyLight 0x185e08bdc`

## See Also

- [Getting Started](Getting-Started.md)
- [Menu-bar ownership](Menu-Ownership.md)
- [Space contracts](Spaces.md)
- [Dock compatibility](Dock.md)
