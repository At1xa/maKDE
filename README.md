# mak4

KWin userspace for macOS.

<p align="center"><img src="assets/screenshot.png" alt="mak4 desktop with Plasma panel, KDE window buttons and Dolphin-style Finder"></p>

<p align="center">
  <img src="https://img.shields.io/badge/C99%20%2B%20LuaJIT-00599C" alt="C99 + LuaJIT">
  <img src="https://img.shields.io/badge/platform-macOS%20Apple%20Silicon-2A6CB0" alt="macOS Apple Silicon">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-AGPL--3.0-3B2F7E" alt="AGPL-3.0"></a>
</p>

<p align="center">
  <a href="#install"><b>Install</b></a> ·
  <a href="#usage"><b>Usage</b></a> ·
  <a href="#documentation"><b>Documentation</b></a> ·
  <a href="ARCHITECTURE.md"><b>Architecture</b></a> ·
  <a href="#project-status"><b>Project status</b></a> ·
  <a href="#contributing"><b>Contributing</b></a> ·
  <a href="#uninstall"><b>Uninstall</b></a>
</p>

mak4 replaces Apple's menu bar and Dock with a KDE Plasma panel and themes
Finder, window buttons and icons. Native menu bar and Dock stop producing frames.

## Features

- **Plasma panel:** Global Menu (with macOS Help search popup), System Tray, task manager and clock, with floating or docked poses on the top or bottom screen edge.
- **KDE window buttons:** replaces traffic light buttons with KDE buttons.
- **Dolphin-style Finder:** live picture previews on folder icons and KDE
  Finder defaults.
- **Any Plasma theme:** Oxygen is the default theme.
- **Modular:** toggle each module independently.
- **Fast:** written in C99 (with thin Objective-C only where Cocoa requires it);
  LuaJIT is used only for build, test and research scripts.

## Install

mak4 is tested on macOS 27.2.1 (build `26B131`) Apple Silicon.

Worst-case failure is a WindowServer crash, which logs you out. mak4 injects
into macOS system processes and matches functions across small binary shifts;
on untested macOS versions it refuses to load rather than patching unknown
offsets.

```sh
xcode-select --install
brew install luajit librsvg cairo pkg-config ffmpeg
git clone https://github.com/At1xa/mak4.git mak4
cd mak4
make install
```

`quire` is an optional build-time tool: `make install` and tests succeed without
it, and build and install man pages from `docs/` when `quire` is installed.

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
mak4 1                      # panel, Finder and window buttons
mak4 0                      # back to native macOS
mak4 -s                     # check modules and native surfaces
mak4 -p NAME [VALUE]         # tune size, opacity, blur, noise, contrast, floating, location
mak4 -t NAME                # switch theme, or search and install from KDE sources
mak4 -t --icons 1           # theme app and folder icons
mak4 -t --folder set IMAGE
```

Every module (`-p`, `-m`, `-d`, `-f`, `-b`, `-t --icons`) takes `1`, `0` and `-s`.
`mak4 -t NAME` switches to an installed theme, or searches KDE sources and
installs an exact or unique match (listing close matches when ambiguous).

### Common use cases

- **Full KDE desktop:** `mak4 1` starts the Plasma panel, retires the native
  menu bar and Dock strip, enables KDE window buttons and applies Finder folder
  previews; `mak4 0` restores native macOS.
- **Individual surfaces only:** toggle a single module without starting the
  rest, for example `mak4 -b 1` (KDE window buttons only), `mak4 -f 1`
  (Dolphin-style Finder previews only), or `mak4 -t --icons 1` (themed app and
  folder icons only).
- **Local exporters and tests (SIP enabled):** build and run the pure-C unit
  suite (`make test AUTO_INSTALL=0`), render Plasma/Aurorae/icon artwork with
  standalone exporters (`panel-export`, `tasks-export`, `buttons-export`,
  `icon-export`), or inspect live surfaces read-only (`mak4 -s`) with no
  system-process injection.

See [ARCHITECTURE.md](ARCHITECTURE.md) for the layered module map, IPC
boundaries, and standalone tool breakdown.

## Files and layout

| Area | Paths | Purpose |
|---|---|---|
| Installed binaries | `$PREFIX/bin/mak4`, `$PREFIX/libexec/mak4` | CLI entry point, helper binaries and injected dylibs |
| Installed data | `$PREFIX/share/mak4` | Installed themes, icons and runtime assets |
| Configuration | `config/panel.json`, `config/menubar.json` | Panel layout, widgets and menu bar rules |
| Themes | `themes/`, `vendor/` | Icon mapping table (`icons.tsv`) and upstream KDE sources |
| Build and research | `build/`, `~/Library/mak4-re/`, `~/ghidra_scripts/` | Local build outputs, persistent Ghidra/`ipsw` research workspace (`$MAK4_RESEARCH`) and Ghidra scripts |

Source layout:

- `src/panel/` — Plasma panel runtime, SVG rendering, task manager, tray and clock
- `src/menubar/` — native menu bar retirement and global menu bridge
- `src/dock/` — Dock retirement hooks and lifecycle control
- `src/finder/` — Dolphin-style folder previews and Finder defaults
- `src/buttons/` — KDE window button provider and decoration rendering
- `src/inject/` — process injection, `Image UUID` admission and offset resolution
- `tests/` — own-process C unit tests and live verification probes

## Project status

Active development. The Plasma panel, native menu bar retirement, KDE window
buttons, theme switching and Dolphin-style Finder previews are ready for daily
use on tested builds. Remaining work is tracked in [todo/dock.md](todo/dock.md)
(Dock retirement) and [todo/overview.md](todo/overview.md) (KWin overview blur).

Injection is fail-closed: on an untested macOS build or mismatched `Image UUID`,
hooks refuse to load instead of writing into unknown addresses.

## Documentation

- [Getting Started](docs/Overviews/Getting-Started.md): first-time setup, architecture overview and daily workflow
- [Architecture](ARCHITECTURE.md): process boundaries, IPC dataflows, invariants and source map
- [Themes and Config](docs/Overviews/Themes.md): Plasma themes, icon theming, folder artwork and `panel.json`
- [docs/Home.md](docs/Home.md): full documentation index
- [docs/Commands/Mak4.md](docs/Commands/Mak4.md): every command (`man mak4`)
- [docs/Overviews/Research-Index.md](docs/Overviews/Research-Index.md): how mak4 works

## Contributing

Issues and pull requests are welcome for C modules, own-process tests, Plasma
themes, documentation and macOS build ports. Start with
[CONTRIBUTING.md](CONTRIBUTING.md), read [AI_POLICY.md](AI_POLICY.md) before
submitting, and check [todo/starter.md](todo/starter.md) for self-contained
entry points.

## Uninstall

```sh
mak4 0
mak4 -t --icons 0
P=$(brew --prefix)      # or the PREFIX you installed to
rm -rf "$P/bin/mak4" "$P/libexec/mak4" "$P/share/mak4" "$P"/share/man/man*/mak4*
```

To restore Library Validation and turn SIP back on, run:

```sh
sudo defaults delete /Library/Preferences/com.apple.security.libraryvalidation.plist DisableLibraryValidation
```

Then run `nvram -d boot-args` and `csrutil enable` from the Recovery Terminal and
restart.

## License

[AGPL-3.0](LICENSE)
