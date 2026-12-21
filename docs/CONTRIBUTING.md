# Contributing to mkd

Welcome. You do not need SIP disabled or reverse-engineering experience to
contribute to `mkd`. Most unit tests, theme changes, config improvements and
documentation updates run locally on a stock macOS machine.

Before submitting a patch, read [AI_POLICY.md](AI_POLICY.md) and
[AGENTS.md](../AGENTS.md). See [ARCHITECTURE.md](ARCHITECTURE.md) for the
process-boundary map, invariants and own-process entry points.

## 2-minute local build and test

You can build and run the test suite without disabling SIP or installing
anything into `$PREFIX`:

```sh
make test
```

`make test` runs locally without auto-installing, requires no network access or
system modifications, and runs all C, Objective-C and LuaJIT checks. Run
`quire check` separately to validate manuals when `quire` is installed.
`quire` is an optional build-time tool: `make install` and `make test` succeed
without it. With `quire`, manuals generated from `docs/` are cached outside the
repository, staged into `build/man/` and installed into `$PREFIX/share/man`.

## Repository layout

| Path | What lives here |
|---|---|
| `src/` | Native C99 modules (`panel/`, `menubar/`, `dock/`, `finder/`, `buttons/`, `inject/`, `overview/`) and thin Objective-C where Cocoa requires it |
| `config/` | Default runtime configs (`panel.json`, `menubar.json`) and the macOS-to-KDE icon mapping table (`icons.tsv`) |
| `tests/` | Own-process C/Objective-C contract tests, LuaJIT checks and read-only live checks |
| `scripts/` | Exact-build reverse-engineering helpers (`scripts/reverse.lua`, Ghidra and `ipsw`), refactoring tools and benchmarks |
| `docs/` | Project manuals (`docs/Home.md`, `docs/Overviews/Research-Index.md`), images (`docs/images/`) and contributor guides |
| `docs/todo/` | Active worklists (`dock.md`, `overview.md`, `starter.md`) |

## Three day-1 workflows

### 1. Add or run a C unit test in `tests/`

Own-process C unit tests in `tests/` verify parsers, layout math, theme tables and
config handling without touching WindowServer.

1. Pick an existing test in `tests/` as a template (for example
   `tests/host-unit.c`).
2. Add your test source file in `tests/` and wire it into `Makefile` under the
   local test target.
3. Run the suite:
   ```sh
   make test
   ```
4. Keep tests deterministic, self-contained and fast.

### 2. Test a Plasma theme or `config/panel.json` change

The icon mapping table (`config/icons.tsv`) and panel configuration
(`config/panel.json`) can be iterated on quickly (see
[Themes](Overviews/Themes.md)):

1. Edit `config/panel.json` or `config/icons.tsv` (or test a KDE theme
   with `mkd -t NAME`).
2. Run local config and rendering checks with `make test`.
3. If you have `mkd` installed on a test machine, check live state before and
   after:
   ```sh
   pgrep -fl 'panel-items panel'
   mkd -s
   ```
4. Restore your test settings when done so the working tree stays clean.

### 3. Verify or port `mkd` to a new macOS build

`mkd` is fail-closed: injected modules validate the target binary's
`Image UUID` before patching any address. Porting to a new macOS build means
verifying each private contract on that exact build rather than guessing
offsets.

1. Run `scripts/reverse.lua setup`, `scripts/reverse.lua extract` and `scripts/reverse.lua ipsw`
   or `scripts/reverse.lua analyze` against the target system binary to inspect symbols,
   sections and exact-build addresses (tools and projects live under `$MKD_RESEARCH`,
   default `~/Library/mkd-re`).
2. Confirm the `Image UUID` admission entry and offset/pattern resolution in
   `src/inject/` and the target module.
3. Validate with the smallest own-process or live probe before changing
   production code.
4. Run `make test`, the focused live checks, and `make install`
   before committing.

## Code and documentation standards

- **Languages:** C99 first, Objective-C only where Cocoa requires it, and
  LuaJIT for test and research scripts. No Python or Rust.
- **Rules:** Follow [AGENTS.md](../AGENTS.md). Keep CG/SLS client display APIs
  out of WindowServer and keep rules app-agnostic.
- **Manuals:** Project documentation lives in `docs/` (start at
  [Research Index](Overviews/Research-Index.md)). Run `quire` after editing
  docs if you do not have the global pre-commit hook installed.
- **AI usage:** Follow [AI_POLICY.md](AI_POLICY.md) for every submission.
- **Starter tasks:** Looking for a self-contained first issue? See
  [docs/todo/starter.md](todo/starter.md).
