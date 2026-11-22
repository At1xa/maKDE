# MAK4(1)

## NAME

mak4 — KDE Plasma components and a replacement panel for macOS

## SYNOPSIS

```bash
make install
mak4 on
mak4 panel size 48
mak4 status
mak4 off
```

## DESCRIPTION

mak4 runs on Apple silicon macOS 27.2.1 (build 26B131). It provides a KDE Plasma panel,
application menus, tray, task icons and clock, together with independent Dock,
Finder, window-button and icon-cache components. Private runtime interfaces are
admitted against the supported system build.

The panel renders the selected KDE Plasma theme. Oxygen is the default and
fallback when no other theme is selected; `make kde-sources` fetches the pinned
KDE repositories into `vendor/` and `src/theme-export.lua` exports the configured
theme artwork.

The panel has one composed window per menu Space. The host owns its background,
body geometry, docking animation and input placement. Application menus and tray
owners supply live offscreen rendering contexts. Tasks, global menu, tray and
inert clock share body coordinates and a single animation transaction.

The default body is 48 points. Ordinary desktop panels float and dock when a
window touches them; fullscreen reveal uses an attached panel. Geometry and
artwork come from KDE/Plasma and the selected theme. The host prepares the
rounded animation poses, caches artwork and keeps its native window envelope
fixed during docking.

## OWNERSHIP

On macOS 27.2.1 (`26B131`), running `panel` or `menu-bar` retires Apple's native
menu bar without stopping WindowServer or system services: WindowServer omits
native `Menubar` outputs, `MenuBarAgent` bar windows and unretired status
windows are absent, the native clock window is retired, and native application
title windows are retired in admitted app runtimes. Replacement thickness is
published through the native display-height metric, and `mak4 panel verify`
checks these live retirement and Kawase blur invariants.

General WindowServer compositing, Cocoa services, Mission Control and reveal
coordination stay active and restore cleanly on `off`. See the retirement
checklist and [mak4-menu-ownership(7)](man/man7/mak4-menu-ownership.7).

## INSTALLATION

Requirements: Xcode Command Line Tools, LuaJIT on PATH, supported macOS private
interfaces, and injection permissions for the selected components.
Dock/WindowServer loading requires SIP and library-validation settings compatible
with the loader. Keep AMFI enabled. Run commands as the login user; elevation is
requested as needed.

`make install` uses `HOMEBREW_PREFIX`, an existing installation prefix, or
`/usr/local`, in that order. Override it with `make install PREFIX=...`.
After installation, `mak4 build` rebuilds and updates that installation from any
directory. Default `make` updates a registered installation; `AUTO_INSTALL=0`
keeps the build local. Use installed `mak4`; run `mak4 panel on` to reload changed
panel runtimes. Installed runtimes operate without the checkout; rebuilding
requires it.

## COMMANDS

| Command | Current purpose |
|---|---|
| `on`, `off`, `status`, `toggle` | Control the runtime group, including the panel |
| `build` | Rebuild and update the registered installation |
| `panel on\|off\|status\|toggle\|verify` | Control and verify the composed replacement panel and live retirement |
| `panel size [POINTS]` | Read or save body thickness |
| `panel try [SECONDS]` | Temporarily run the composed replacement panel and restore |
| `menu-bar on\|off\|status` | Standalone Global Menu bar and native menu/status retirement |
| `dock` | Native Dock artwork, layout verification and frame control components |
| `window-buttons` | Theme close/minimize/zoom artwork in application windows |
| `finder` | Finder preference and folder-preview controls |
| `icon-theme`, `app-icon`, `folder-icon` | IconServices theme and individual icon-cache operations |

`icon-theme`, `app-icon`, `folder-icon` and `finder` are controlled separately
from the runtime group. Individual menu, status and task previews are separate
component commands and do not establish bar retirement.
See `mak4 --help` and `man mak4` for exact arguments and restoration commands.

## CONFIGURATION

`config/panel.json` supplies integrated defaults. Persistent panel settings live
at `~/Library/Application Support/mak4/panel.json`. `MAK4_MENU_CONFIG` selects an
explicit configuration. The integrated panel uses the full-width top edge.

Panel settings include `thickness`, `floating`, `opacityMode`, `fontSize`, text
colours and exported `panelAssets`/`taskAssets` theme directories. Independent
previews also expose Plasma length/alignment settings. Arbitrary KDE theme
selection is incomplete; Oxygen is the current default and fallback.

Clock actions, the Apple-logo menu, widgets and hot corners/settings adapters
are excluded from the replacement's scope. Native Dock service ownership is a
separate workstream.

## SOURCE LAYOUT

| Path | Responsibility |
|---|---|
| `mak4`, `src/mak4.c` | Command dispatch, module lifecycle and component orchestration |
| `src/panel/` | Composed panel, tasks, clock, input and popup placement |
| `src/menubar/` | App-menu/status adapters, Space/display contracts and native ownership |
| `src/inject/` | arm64e loader and runtime admission/loading |
| `src/dock/` | Dock runtimes, service implementation and shared frame renderer |
| `src/buttons/`, `src/finder/` | Window-button and Finder runtimes |
| `src/iconcache.hpp`, `src/preview.hpp` | Icon cache/restore and folder-preview support |
| `src/theme-export.lua`, `vendor/` | LuaJIT theme asset exporter and pinned KDE checkouts |
| `config/`, `themes/`, `profiles/`, `assets/` | Configuration and artwork inputs/outputs |
| `tests/` | Component, native-contract and foreground fixtures |
| `scripts/` | Analysis and probe programs; their output goes to `build/probe/` |
| `man/` | Manuals, generated from Markdown by quire |
| `build/` | Ignored build outputs |
| `.quire/` | Quire config, Markdown manual sources (`docs/`) and todo pages (`todo/`) |
| `evidence/` | Recorded REA contract dumps and measurements |
| `build/rea/` | Gitignored REA analysis cache (Ghidra projects, extracted binaries, decompilations); `MAK4_REA_DIR` overrides |

`make kde-sources` fetches the KDE checkouts at the commits pinned in the
Makefile; `make assets` generates artwork.
Preserve `backups/` for icon-cache restoration. Runtime libraries are loaded by
content hash; menu/status control runs through owner main-loop message ports.

## VALIDATION

```bash
make test AUTO_INSTALL=0
make test-panel-host AUTO_INSTALL=0
```

Run foreground/native UI suites sequentially in an unlocked session. They can
activate existing applications or open menus/Mission Control. Check the running
panel before state-changing tests and restore foreground/test state. General tests
do not certify complete native producer shutdown; the checklist separates
implemented functionality from retirement and regression checks. See
[AGENTS.md](AGENTS.md) for the working rules and
[mak4-runtime-failures(7)](man/man7/mak4-runtime-failures.7) for recovery contracts.

## SEE ALSO

[Project instructions](AGENTS.md),
[mak4-research-index(7)](man/man7/mak4-research-index.7),
[mak4-implementation(7)](man/man7/mak4-implementation.7),
[mak4-menu-ownership(7)](man/man7/mak4-menu-ownership.7),
[mak4-research(7)](man/man7/mak4-research.7), [mak4-dock(7)](man/man7/mak4-dock.7).

`make install` installs the manuals; read one with `man mak4-research-index`,
or from the checkout with `man -M man mak4-research-index`.
