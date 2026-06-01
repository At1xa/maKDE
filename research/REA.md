# Native analysis

Recover native behavior from the exact running binary. Do not infer producer
shutdown from rendering changes or substitute client-side visuals for ownership.
Use verified instruction bytes and own-process differential fixtures wherever
native computations can be isolated. Keep Apple bytes out of shipped code.

## Tools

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

## Evidence requirements

Record image UUID, architecture, SHA-256, address and exact instruction range.
Distinguish direct REA imports, saved-project exports, live own-process reads and
inferences. A tool error is not successful analysis. Validate assembly when a
decompiler loses ABI, rounding, pointer authentication or lifecycle detail.
Never call discovered methods merely because their names sound suitable.

Before installing a private hook, verify the target class, signature and relevant
instruction bytes. Respect process ownership and use own-process probes first.
WindowServer code must use server objects; CG/SLS client display APIs assert in
that process. Never use session teardown as menu-bar retirement.

Native topic contracts are in [MENU_BAR_RETIREMENT.md](MENU_BAR_RETIREMENT.md),
[NATIVE_BAR_SPACES.md](NATIVE_BAR_SPACES.md) and [DOCK_COMPATIBILITY.md](DOCK_COMPATIBILITY.md).
