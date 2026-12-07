Self-contained starter and mid-level tasks that do not require
reverse-engineering background or SIP changes.

See [CONTRIBUTING.md](../CONTRIBUTING.md) for the 2-minute offline build and
test setup (`make test AUTO_INSTALL=0` and `make test-manuals`).

## Offline C unit tests

- Expand edge-case coverage for `config/panel.json` and `config/menubar.json`
  parsing in `tests/` (missing keys, invalid types, empty widget lists).
- Add unit tests for `themes/*.tsv` parsing and asset path resolution in
  `tests/`.
- Add layout math tests for panel geometry, icon spacing and multi-display
  bounds calculations.

## Plasma theme and SVG rendering

- Audit Plasma theme SVG element fallbacks (panel background, margins and
  borders) against installed KDE themes and add regression tests for missing
  hints.
- Verify high-DPI (2x Retina) SVG rasterization sharpness for panel widgets and
  window buttons.
- Test and document theme switching edge cases with `mak4 -t NAME` when
  multiple KDE themes match a query.

## Config ergonomics

- Improve validation error messages when `config/panel.json` or
  `config/menubar.json` contains unknown keys or malformed values.
- Document every supported key and default value in `config/panel.json` with
  minimal copy-pasteable examples.

## macOS build verification probes

- Add or refine small, read-only own-process probes in `scripts/` that report
  binary `Image UUID`s and macOS build metadata to speed up new-build triage.
- Verify fail-closed behavior on mismatched `Image UUID`s in offline tests.

## Documentation examples

- Add concrete, end-to-end configuration recipes (custom panel widget order,
  theme switching, folder icon previews) to `docs/`.
- Verify all cross-links and command examples with `make test-manuals`.
