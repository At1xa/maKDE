# Contributing to mak4

Welcome. You do not need SIP disabled or reverse-engineering experience to
contribute to `mak4`. Most unit tests, theme changes, config improvements and
documentation updates run completely offline on a stock macOS machine.

Before submitting a patch, read [AI_POLICY.md](AI_POLICY.md) and
[AGENTS.md](AGENTS.md). See [ARCHITECTURE.md](ARCHITECTURE.md) for the
process-boundary map, invariants and offline-safe entry points.

## 2-minute offline build and test

You can build and run the offline test suite and manual checks without
disabling SIP or installing anything into `$PREFIX`:

```sh
make test
```

`make test` runs locally without auto-installing, requires no network access or
system modifications, and includes all C tests, LuaJIT policy/exporter tests
and manual checks. `quire` is an optional build-time tool: `make install` and
`make test` succeed without it, and generate, install and check man pages from
`docs/` when `quire` is installed.

## Repository layout

| Path | What lives here |
|---|---|
| `src/` | Native C99 modules (`panel/`, `menubar/`, `dock/`, `finder/`, `buttons/`, `inject/`, `overview/`) and thin Objective-C where Cocoa requires it |
| `config/` | Default runtime configs (`panel.json`, `menubar.json`) |
| `themes/` | macOS-to-KDE icon mapping table (`icons.tsv`) |
| `tests/` | Offline C unit tests and live verification probes |
| `scripts/` | Exact-build reverse-engineering helpers (`scripts/reverse`, Ghidra and `ipsw`), probes and packaging scripts |
| `docs/` | Project manuals (`docs/Home.md`, `docs/Overviews/Research-Index.md`) |
| `todo/` | Active worklists (`dock.md`, `overview.md`, `starter.md`) |

## Three day-1 workflows

### 1. Add or run a C unit test in `tests/`

Offline C unit tests in `tests/` verify parsers, layout math, theme tables and
config handling without touching WindowServer.

1. Pick an existing test in `tests/` as a template (for example
   `tests/asset-path.c`).
2. Add your test source file in `tests/` and wire it into `Makefile` under the
   offline test target.
3. Run the suite:
   ```sh
   make test
   ```
4. Keep tests deterministic, self-contained and fast.

### 2. Test a Plasma theme or `config/panel.json` change

Theme tables (`themes/`) and panel configuration (`config/panel.json`) can be
iterated on quickly (see [docs/Overviews/Themes.md](docs/Overviews/Themes.md)):

1. Edit `config/panel.json` or a theme entry in `themes/` (or test a KDE theme
   with `mak4 -t NAME`).
2. Run offline config and rendering checks with `make test`.
3. If you have `mak4` installed on a test machine, check live state before and
   after:
   ```sh
   pgrep -fl 'panel-items panel'
   mak4 -s
   ```
4. Restore your test settings when done so the working tree stays clean.

### 3. Verify or port `mak4` to a new macOS build

`mak4` is fail-closed: injected modules validate the target binary's
`Image UUID` before patching any address. Porting to a new macOS build means
verifying each private contract on that exact build rather than guessing
offsets.

1. Run `scripts/reverse setup`, `scripts/reverse extract` and `scripts/reverse ipsw`
   or `scripts/reverse analyze` against the target system binary to inspect symbols,
   sections and exact-build addresses (tools and projects live under `$MAK4_RESEARCH`,
   default `~/Library/mak4-re`).
2. Confirm the `Image UUID` admission entry and offset/pattern resolution in
   `src/inject/` and the target module.
3. Validate with the smallest own-process or live probe before changing
   production code.
4. Run `make test`, the focused live checks, and `make install`
   before committing.

## Code and documentation standards

- **Languages:** C99 first, Objective-C only where Cocoa requires it, and
  LuaJIT for test and research scripts. No Python or Rust.
- **Rules:** Follow [AGENTS.md](AGENTS.md). Keep CG/SLS client display APIs
  out of WindowServer and keep rules app-agnostic.
- **Manuals:** Project documentation lives in `docs/` (start at
  [docs/Overviews/Research-Index.md](docs/Overviews/Research-Index.md)). Run
  `make test-manuals` after editing docs.
- **AI usage:** Follow [AI_POLICY.md](AI_POLICY.md) for every submission.
- **Starter tasks:** Looking for a self-contained first issue? See
  [todo/starter.md](todo/starter.md).
