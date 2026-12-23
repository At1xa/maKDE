# maKDE

KWin userspace for macOS.

<p align="center"><img src="docs/images/screenshot.png" alt="maKDE desktop with Plasma panel, KDE window buttons and Dolphin-style Finder"></p>

<p align="center">
  <img src="https://img.shields.io/badge/C99%20%2B%20LuaJIT-00599C" alt="C99 + LuaJIT">
  <img src="https://img.shields.io/badge/platform-macOS%20Apple%20Silicon-2A6CB0" alt="macOS Apple Silicon">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-3B2F7E" alt="AGPL-3.0"></a>
</p>

<p align="center">
  <a href="#install"><b>Install</b></a> ·
  <a href="#usage"><b>Usage</b></a> ·
  <a href="docs/Overviews/Configuration.md"><b>Configuration</b></a> ·
  <a href="#documentation"><b>Documentation</b></a> ·
  <a href="docs/ARCHITECTURE.md"><b>Architecture</b></a> ·
  <a href="#project-status"><b>Project status</b></a> ·
  <a href="#contributing"><b>Contributing</b></a> ·
  <a href="#uninstall"><b>Uninstall</b></a>
</p>

maKDE replaces Apple's menu bar and Dock with a KDE Plasma panel and themes
Finder, window buttons and icons. Native menu bar and Dock stop producing frames.

## Features

- **Plasma panel:** Global Menu (with macOS Help search popup), System Tray, Icon-Only Task Manager and Digital Clock widgets, with floating or docked poses on the top or bottom screen edge.
- **KDE window buttons:** replaces traffic light buttons with KDE buttons.
- **Dolphin-style Finder:** live picture previews on folder icons and KDE
  Finder defaults.
- **Any Plasma theme:** Oxygen is the default theme.
- **Modular:** toggle each module independently.
- **Fast:** written in C99 (with thin Objective-C only where Cocoa requires it);
  LuaJIT is used only for build, test and research scripts.

## Install

maKDE (`mkd`) is tested on macOS 27.2.1 (build `26B131`) Apple Silicon.
Releases are versioned by macOS version (e.g. `27.2.1v1`). Bug reports are
accepted only for the latest binary release or the latest commit on `master`.

Worst-case failure is a WindowServer crash, which logs you out. maKDE injects
into macOS system processes and matches functions across small binary shifts;
on untested macOS versions it refuses to load rather than patching unknown
offsets.

### Homebrew (recommended)

```sh
brew tap At1xa/makde https://github.com/At1xa/maKDE
brew install --cask --no-quarantine At1xa/makde/makde
```

### Build from source

```sh
xcode-select --install
brew install luajit librsvg cairo pkg-config ffmpeg
git clone https://github.com/At1xa/maKDE.git maKDE
cd maKDE
make install
```

`quire` is an optional build-time tool: `make install` and tests succeed without
it. With `quire`, manuals generated from `docs/` are cached outside the
repository, staged into `build/man/` and installed into `$PREFIX/share/man`.

On first run with no theme assets, `mkd` downloads and installs the default
`oxygen` theme into `~/.local/share/makde/`.

### System setup

The `panel`, `menu bar`, `dock`, `window buttons` and `folder previews` run
inside system processes. They need SIP off, arm64e code enabled and library
validation disabled.

1. Hold the power button until **Loading startup options**
   appears.
2. Select **Options**, then open **Utilities → Startup Security Utility** and
   set **Reduced Security**.
3. Open **Utilities → Terminal** and run:
   ```sh
   csrutil clear
   csrutil disable
   nvram boot-args="-arm64e_preview_abi"
   reboot
   ```
4. After restarting into macOS, disable Library Validation (keeps AMFI enabled)
   and reboot once:
   ```sh
   sudo defaults write /Library/Preferences/com.apple.security.libraryvalidation.plist DisableLibraryValidation -bool true
   reboot
   ```

After rebooting, `csrutil status` prints `disabled`, `nvram boot-args` prints
`-arm64e_preview_abi`, and `defaults read /Library/Preferences/com.apple.security.libraryvalidation.plist DisableLibraryValidation`
prints `1`.

## Usage

```sh
mkd 1                                   # start saved module selection
mkd 0                                   # back to native macOS
mkd -s                                  # check modules and native surfaces
mkd -p size 64 blur 0 location bottom   # tune one or more panel settings
mkd -p 0 -m 1 -d 1                      # chain actions in one call
mkd -t NAME                             # switch theme, or install from KDE sources
mkd -ti 1                               # theme app and folder icons
```

Every module (`-p`, `-m`, `-d`, `-f`, `-b`, `-ti`) takes `1`, `0` and `-s`
(default `-s`). Short flags may be bundled (`mkd -ph`, `mkd -pmdh`,
`mkd -pvs`, `mkd -pfb 1`, `mkd -tl`) and chained (`mkd 0 -ti 0`).
`mkd -t NAME` switches to a configured or installed theme, or searches KDE
sources and installs an exact or unique match (listing close matches when
ambiguous).

### Common use cases

- **Saved desktop:** `mkd 1` starts the modules saved in
  `~/.config/makde/config.json` (updated whenever you toggle a module);
  `mkd 0` stops them and restores native macOS, keeping the saved selection.
- **Single modules:** turn on one module and keep native macOS for the
  rest, for example `mkd -b 1` (KDE window buttons only), `mkd -f 1`
  (Dolphin-style Finder previews only), or `mkd -ti 1` (themed app and
  folder icons only).
- **Local exporters and tests (SIP enabled):** build and run the pure-C unit
  suite (`make test`), render Plasma/Aurorae/icon artwork with
  standalone exporters (`panel-export`, `tasks-export`, `buttons-export`,
  `icon-export`), or inspect live surfaces read-only (`mkd -s`) with no
  system-process injection.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the layered module map, IPC
boundaries, and standalone tool breakdown, or run `mkd -h` / `man mkd`.

## Files and layout

| Area | Paths | Purpose |
|---|---|---|
| Installed binaries | `$PREFIX/bin/mkd`, `$PREFIX/libexec/makde` | CLI entry point, helper binaries and injected dylibs |
| Installed data | `$PREFIX/share/makde`, `$PREFIX/share/man` | Installed runtime data and manuals |
| User data | `~/.local/share/makde/` | Downloaded KDE packages (`kde/`), active exported `assets/` and per-theme `cache/` (default `oxygen` on first run) |
| User settings | `~/.config/makde/` | [`config.json`](docs/Overviews/Configuration.md) (active theme, saved modules, panel/menubar settings, icon overrides) and `themes/<name>.json` theme definitions (`MKD_CONFIG_DIR`, then `$XDG_CONFIG_HOME/makde`) |
| Configuration | `config/panel.json`, `config/menubar.json`, `config/icons.tsv` | Default panel layout, menu bar rules and macOS-to-KDE icon mapping |
| KDE sources | `vendor/` | Upstream Oxygen theme and KDE reference sources |
| Build and research | `build/` (including test rasters in `build/assets/` and manuals in `build/man/`), `~/Library/mkd-re/`, `~/ghidra_scripts/` | Local build outputs, persistent Ghidra/`ipsw` research workspace (`$MKD_RESEARCH`) and Ghidra scripts |

Source layout:

- `src/panel/` — Plasma panel runtime, SVG rendering and the Global Menu, Icon-Only Task Manager, System Tray and Digital Clock widgets
- `src/menubar/` — native menu bar retirement and Global Menu controller
- `src/dock/` — Dock retirement hooks and lifecycle control
- `src/finder/` — Dolphin-style folder previews and Finder defaults
- `src/buttons/` — KDE window button provider and decoration rendering
- `src/inject/` — process injection, `Image UUID` admission and offset resolution
- `tests/` — own-process C unit tests and live verification probes

## Project status

Active development. The Plasma panel, native menu bar retirement, KDE window
buttons, theme switching and Dolphin-style Finder previews are ready for daily
use on tested builds. Remaining work is tracked in [docs/todo/dock.md](docs/todo/dock.md)
(Dock retirement) and [docs/todo/overview.md](docs/todo/overview.md) (KWin overview blur).

Injection is fail-closed: on an untested macOS build or mismatched `Image UUID`,
hooks refuse to load instead of writing into unknown addresses.

## Documentation

- [Getting Started](docs/Overviews/Getting-Started.md): first-time setup, architecture overview and daily workflow
- [Configuration](docs/Overviews/Configuration.md): complete `config.json` and `themes/NAME.json` reference (all keys, values, defaults and CLI flags)
- [Architecture](docs/ARCHITECTURE.md): process boundaries, IPC dataflows, invariants and source map
- [Themes](docs/Overviews/Themes.md): Plasma themes, icon theming and folder artwork
- [docs/Home.md](docs/Home.md): full documentation index
- [docs/Commands/Mkd.md](docs/Commands/Mkd.md): every command (`man mkd`)
- [docs/Overviews/Research-Index.md](docs/Overviews/Research-Index.md): how mkd works

## Contributing

Issues and pull requests are welcome for C modules, own-process tests, Plasma
themes, documentation and macOS build ports. Start with
[docs/CONTRIBUTING.md](docs/CONTRIBUTING.md), read [docs/AI_POLICY.md](docs/AI_POLICY.md) before
submitting, and check [docs/todo/starter.md](docs/todo/starter.md) for self-contained
entry points.

## Uninstall

```sh
mkd 0 -ti 0
```

If installed via Homebrew:

```sh
brew uninstall --cask makde
```

If built from source:

```sh
P=$(brew --prefix)      # or the PREFIX you installed to
rm -rf "$P/bin/mkd" "$P/libexec/makde" "$P/share/makde" "$P"/share/man/man*/mkd*
```

To also remove settings, theme definitions and cached assets:

```sh
rm -rf ~/.config/makde ~/.local/share/makde
```

To restore Library Validation and turn SIP back on, run:

```sh
sudo defaults delete /Library/Preferences/com.apple.security.libraryvalidation.plist DisableLibraryValidation
```

Then run `nvram -d boot-args` and `csrutil enable` from the Recovery Terminal and
restart.

## License

[AGPL-3.0](LICENSE)
