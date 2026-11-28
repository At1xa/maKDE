# mak4

`mak4` is a reimplementation of KWin userspace functionality for macOS 27 on
Apple silicon, providing an easily toggleable KDE Plasma panel and desktop
theming. Rather than proxying or relaying data out of macOS processes, `mak4`
replaces native UI production in place, avoiding proxy overhead.

It targets macOS 27.2.1 on Apple silicon using admitted private runtime
contracts.

## Table of Contents

- [Highlights](#highlights)
- [Components](#components)
- [Requirements](#requirements)
- [Quick Start](#quick-start)
- [Documentation](#documentation)

## Highlights

- **In-place retirement and restore** — retires native bar production cleanly
  and returns control on `mak4 off`.
- **Minimal native stack** — written in C99 with thin Objective-C for AppKit
  and LuaJIT for scripting and runtime plumbing.
- **Independent modules** — toggle the full desktop or individual components
  on, off, or back to native state.
- **Plasma theme rendering** — renders KDE SVG and icon themes using `librsvg`
  and `cairo`, with Oxygen as the default theme.

## Components

`mak4 on` enables `panel`, `finder`, and `window-buttons` (stopping any
conflicting standalone `menu-bar` or `dock` overrides). `icon-theme` and
single-icon commands are controlled separately.

- **panel** — replacement KDE panel (Global Menu, System Tray, tasks, clock,
  and Mission Control wallpaper fade)
- **overview** — *(planned)* replace Mission Control's blur with KDE Overview's
  blur
- **menu-bar** — black injection (`on`) and disable functionality (`halt`) for
  Apple's menu bar
- **dock** — background, Finder logo, and Trash icons for Apple's Dock, plus
  disable functionality
- **finder** — live folder-icon picture previews and Dolphin-style preferences
  from KDE
- **window-buttons** — KDE close, minimize, and maximize titlebar buttons
- **icon-theme** — persistent IconServices application and folder icon Plasma
  theme
- **app-icon** — replace, reset, or verify a single application's icon
- **folder-icon** — replace or verify generic, UTI, or path folder icons

## Requirements

### Runtime Dependencies

- `luajit`, `librsvg`, `cairo`, and `ffmpeg`
- SIP and `arm64e` preview ABI settings compatible with runtime loading (only
  required for runtime-injected components; see [SIP Setup](#sip-setup))
- Accessibility permission (used for fallback Global Menu inspection, window
  tracking/activation, and tray discovery)

### Build Dependencies

- Xcode Command Line Tools (`clang`, `make`, macOS SDK)
- `pkg-config` (plus the headers provided by the runtime dependencies above)

Install dependencies on macOS with Homebrew:

```sh
xcode-select --install
brew install luajit librsvg cairo pkg-config ffmpeg
```

## Quick Start

### SIP Setup

Disabling SIP and enabling the `arm64e` preview ABI is required **only** for
runtime-loaded components (`panel`, `menu-bar`, `dock`, `finder` folder
previews, and `window-buttons`). Theme and icon commands (`icon-theme`,
`app-icon`, `folder-icon`, and `finder` preferences) work without disabling SIP.

To configure SIP on Apple silicon:

1. Shut down your Mac, then press and hold the power button until **Loading
   startup options** appears.
2. Select **Options** and open **Utilities → Terminal**.
3. Run:
   ```sh
   csrutil disable
   nvram boot-args="-arm64e_preview_abi"
   ```
4. Reboot normally.

### Compiling from Source

```sh
make install
mak4 on
```

`make install` installs `mak4` into `HOMEBREW_PREFIX`, an existing prefix, or
`/usr/local` (override with `PREFIX=/path`). After installation, `mak4 build`
rebuilds and updates the install from any directory, and plain `make` keeps the
registered install updated unless `AUTO_INSTALL=0` is set. Run commands as your
normal login user; administrator rights are requested only when needed.

Native menu-bar outputs, status-item registration, title windows, and Dock
frame production are retired in place without stopping `WindowServer`, `Dock`,
or system services. `mak4 off` stops all active replacements and restores
native macOS surfaces.

### Downloading a Release

Prebuilt releases are not yet published. Build from source using the steps
above.

## Documentation

Project documentation is handled through `quire`.
