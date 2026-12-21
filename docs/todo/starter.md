Self-contained starter and mid-level tasks that do not require
reverse-engineering background or SIP changes.

See [CONTRIBUTING.md](../CONTRIBUTING.md) for the 2-minute offline build and
test setup (`make test`).

## Offline C unit tests

- Expand edge-case coverage for `config/panel.json` and `config/menubar.json`
  parsing in `tests/` (missing keys, invalid types, empty widget lists).
- Add unit tests for `config/icons.tsv` parsing and asset path resolution in
  `tests/`.
- Add layout math tests for panel geometry, icon spacing and multi-display
  bounds calculations.

## Plasma theme and SVG rendering

- Audit Plasma theme SVG element fallbacks (panel background, margins and
  borders) against installed KDE themes and add regression tests for missing
  hints.
- Verify high-DPI (2x Retina) SVG rasterization sharpness for panel widgets and
  window buttons.
- Test and document theme switching edge cases with `mkd -t NAME` when
  multiple KDE themes match a query.

## Config ergonomics

- Improve validation error messages when `config/panel.json` or
  `config/menubar.json` contains unknown keys or malformed values.
- Document every supported key and default value in `config/panel.json` with
  minimal copy-pasteable examples.

## macOS build verification

- Expand offline contract tests in `tests/` (`tests/binary-contract.c`,
  `tests/native-abi-contracts.c`) that check fail-closed behavior on mismatched
  `Image UUID`s and binary admission checks.

## Documentation examples

- Add concrete, end-to-end configuration recipes (custom panel widget order,
  theme switching, folder icon previews) to `docs/`.
- Verify all cross-links and command examples with `quire`.
