Exact-build native analysis with Ghidra, ipsw and LuaJIT wrappers.

## Synopsis

`scripts/reverse.lua setup|extract|ui`

`scripts/reverse.lua index [TARGET ...] [--analysis-seconds N] [--overwrite]`

`scripts/reverse.lua mcp [PROJECT] [--port N] [--allow-scripting]`

`scripts/reverse.lua sym SYMBOL [IMAGE]`

`scripts/reverse.lua disass TARGET VADDR_OR_SYMBOL [...] [--cache]`

`scripts/reverse.lua objc TARGET [CLASS]`

`scripts/reverse.lua lldb lookup|disass|expr ITEM [...] [--dlopen TARGET ...] [--bin PATH] [--no-cache]`

`scripts/reverse.lua ipsw [ARG ...]`

`scripts/reverse.lua analyze|decompile|symbols TARGET [ARGUMENT ...]`

## Description

Before patching any private macOS routine, **mkd** verifies the running binary
UUID, method encodings and instruction bytes with local `ipsw` and Ghidra
wrappers. Normal builds and tests do not require these tools.

Recover native behavior from the exact running binary. Do not infer producer
shutdown from rendering changes or substitute client-side visuals for ownership.
Use verified instruction bytes and own-process differential fixtures wherever
native computations can be isolated. Keep Apple bytes out of shipped code.

The wrappers and tool installer are pure LuaJIT with no shell or Ruby
dependencies. Research tools (`java`, `ghidra`, `reva` and `ipsw`), binaries
and Ghidra projects live under `$MKD_RESEARCH` (default
`~/Library/mkd-re`). `scripts/proc.lua` provides LuaJIT FFI
`posix_spawnp` supervision and filesystem helpers. `scripts/research-tools.lua`
verifies and extracts the pinned archives (`java`, `ghidra` 12.2, `reva` and
`ipsw`), and patches `__swiftcall` into `AARCH64_apple.cspec` during setup.

### Wrappers and evidence

- `scripts/reverse.lua setup` and `extract`: Installs pinned tools, configures
  `__swiftcall`, extracts dyld cache images via `ipsw dyld extract` (with
  `ExportDyld.java` fallback) and thins universal binaries via `xcrun lipo`.

- `scripts/reverse.lua index`: Imports and analyzes targets into
  `mkd_<OSBUILD>.gpr`, skipping targets already imported unless `--overwrite`
  is given. Runs `DisableSlowAnalyzers.java` before analysis and
  `ApplySwiftABI.java` afterward.

- `scripts/reverse.lua sym`, `disass` and `objc`: Runs `ipsw` under `LC_ALL=C` with
  clean routing across dyld cache frameworks, arbitrary framework paths and
  standalone binaries (including `MenuBarAgent`). `sym` demangles Swift symbols
  and passes `--` before selector names. `disass` accepts one or more addresses
  or symbols and uses `-q` by default (`--cache` enables `cache/`). `disass`
  prepends an `[abi]` line for `x20`, `d0..d3` or `q0..q3` usage. `objc` dumps class
  interfaces from the dyld cache or standalone binaries.

- `scripts/reverse.lua lldb`: Runs one batched `lldb --batch` session against a
  local debuggable binary (`build/panel-items` by default, or `--bin`). Pass
  `--dlopen TARGET` to load private frameworks. Output strips LLDB startup
  noise, annotates Swift symbols and ABI registers, and caches `lookup` and
  `disass` under `cache/lldb/<OSBUILD>/`.

Tool downloads, extracted images and projects live under `$MKD_RESEARCH`:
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
read-only. Compile dependencies (`upstream`) and research tool pins (`tools`)
are separated in `.quire/config.lua`. Upgrade pinned research tools explicitly
with `quire deps upgrade -t`.

## Options

`reverse --analysis-seconds N` sets a positive Ghidra per-file analysis timeout
(default 300 seconds for `analyze`, 180 seconds for `index`). `reverse index`
accepts `--overwrite` to re-import existing targets.

`reverse mcp` serves ReVa headless on `127.0.0.1:8765` (override with `--port N`)
and defaults to project `mkd_<OSBUILD>`. Analysis groups stay enabled while
scripting stays disabled unless `--allow-scripting` is passed. Resolve Mach-O
symbols and imports via `scripts/reverse.lua sym` and pass raw hex addresses to
ReVa.

ReVa MCP schemas enforce strict fields:

- `list-project-files`: requires `folderPath` (use `'/'` for root).
- `get-symbols`: takes `programPath`, `startIndex`, `maxCount` and
  `filterDefaultNames` (no `filter` key).
- `get-decompilation`: takes `programPath` and `functionNameOrAddress` (start
  with `limit: 20` or `signatureOnly: true`).
- `find-import-references`: takes `programPath` and `importName`.

## Files

`$MKD_RESEARCH` (default `~/Library/mkd-re`) holds downloads, research
tools, extracted binaries, caches, saved projects and evidence outside the
repository.

`scripts/` holds `DisableSlowAnalyzers.java` and `ApplySwiftABI.java` alongside
the LuaJIT wrappers. `~/ghidra_scripts/` holds `DecompileSelected.java`,
`ExportDyld.java`, `ImportObjC.java` and `ListSymbols.java`; override the
directory with `MKD_GHIDRA_SCRIPTS`.

`scripts/research-tools.lua` defines and installs the pinned research tools.
`scripts/research.lua` provides JSON, Mach-O UUID checks and process helpers
without third-party Lua modules.

`.quire/config.lua` separates compile dependencies (`upstream`) from research
tools (`tools`).

## Examples

`scripts/reverse.lua setup`

`scripts/reverse.lua extract`

`scripts/reverse.lua index WindowManager Dock`

`scripts/reverse.lua sym '-[NSWindow constrainFrameRect:toScreen:]' AppKit`

`scripts/reverse.lua disass WindowManager 0x10047a85c`

`scripts/reverse.lua objc SkyLight`

`scripts/reverse.lua objc MenuBarAgent WorkspaceController`

`scripts/reverse.lua lldb lookup 'openWithOptions|menuWindowFrame'`

`scripts/reverse.lua lldb disass '+[NSMenu(MenuBarAgent) _triggerActionForItemID:source:completionHandler:]'`

`scripts/reverse.lua mcp`

`scripts/reverse.lua decompile SkyLight 0x185e08bdc`

## See Also

- [Getting Started](Getting-Started.md)
- [Menu-bar ownership](Menu-Ownership.md)
- [Space contracts](Spaces.md)
- [Dock compatibility](Dock.md)
