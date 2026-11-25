# mak4

KDE Plasma panel and desktop theming for Apple silicon macOS.

`mak4` replaces Apple's menu bar and Dock task strip with a single-window-per-Space
KDE panel featuring tasks, Global Menu, System Tray, clock, and KWin dual-Kawase
backdrop blur. It targets macOS 27.2.1 (build `26B131`) on Apple silicon using
admitted private runtime contracts.

Native menu-bar outputs, status-item registration, title windows, and Dock
frame production are retired in place without stopping `WindowServer`, `Dock`,
or system services. `mak4 off` stops all active replacements and restores
native macOS surfaces.

* **In-place retirement and restore** — retires native bar production cleanly
  and returns control on `mak4 off`.
* **Minimal native stack** — written in C99 with thin Objective-C for AppKit
  and LuaJIT for scripting and runtime plumbing.
* **Independent modules** — toggle the full desktop or individual components
  on, off, or back to native state.
* **Plasma theme rendering** — renders KDE SVG and icon themes using `librsvg`
  and `cairo`, with Oxygen as the default theme.

## Components

`mak4 on` enables `panel`, `overview`, `finder`, and `window-buttons` (stopping
any conflicting standalone `menu-bar` or `dock` overrides). `icon-theme` and
single-icon commands are controlled separately.

* **panel** — replacement KDE panel (Global Menu, System Tray, tasks, clock)
* **overview** — Mission Control wallpaper fade runtime in `WindowManager`
* **menu-bar** — standalone 24 pt KDE top bar keeping Apple's Dock
* **dock** — background, Finder logo, and Trash icons for Apple's Dock
* **finder** — live folder-icon picture previews and Finder preferences
* **window-buttons** — KDE close, minimize, and maximize titlebar buttons
* **icon-theme** — persistent IconServices application and folder icon theme
* **app-icon** — replace, reset, or verify a single application's icon
* **folder-icon** — replace or verify generic, UTI, or path folder icons

## Requirements

* Xcode Command Line Tools, `LuaJIT`, `librsvg`, `cairo`, `pkg-config`, and `ffmpeg`
* SIP and library-validation settings compatible with runtime loading (keep AMFI enabled)
* Accessibility permission for fallback menu inspection and window tracking

## Quick Start

```sh
make install
mak4 on
mak4 status
mak4 off
```

`make install` installs `mak4` into `HOMEBREW_PREFIX`, an existing prefix, or
`/usr/local` (override with `PREFIX=/path`). After installation, `mak4 build`
rebuilds and updates the install from any directory, and plain `make` keeps the
registered install updated unless `AUTO_INSTALL=0` is set. Run commands as your
normal login user; administrator rights are requested only when needed.

## Documentation

* `mak4 -h` and `mak4 <command> -h` — command overview and subcommand help
* `man mak4` (or `man -M man mak4` from a checkout) — full CLI reference
* `man mak4-research-index` (or `quire list`) — architecture, modules, and contracts
* [AGENTS.md](AGENTS.md) — build, test, and contribution rules
