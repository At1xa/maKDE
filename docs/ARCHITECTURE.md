# mkd Architecture

![mkd architecture](images/architecture.png)

Regenerate this diagram with `quire diagram` from [`.quire/architecture.lua`](../.quire/architecture.lua).

`mkd` is a modular KWin/Plasma userspace for macOS (targeting macOS 27.2.1 build `26B131` on Apple silicon). Instead of embedding heavy UI or theme logic inside Apple system processes, every subsystem is isolated into a small, self-contained module organized by privilege boundary and lifetime:

- **1. Control Plane & Tooling** (`src/mkd.c`, `src/theme.c`, `src/inject/`, `src/windowserver.c`): CLI dispatch, per-surface toggles, theme/asset publishing, arm64e injection, and WindowServer lifecycle control.
- **2. Replacement Host & Compat Daemon** (`panel-items`, `panel-session`, `mkd-dockd`): Unprivileged user-space processes that render one Plasma panel per Space and handle `com.apple.dock.server` MIG compatibility while the native Dock strip is retired.
- **3. IPC & Fail-Closed Contract Layer** (`status-transport.c`, `protocol.c`, `space-state.c`, `image-uuid.c`): Authenticated Mach/IOSurface pixel transport, Dock receive-right handoff, Darwin reveal and fade notifications, and Mach-O `Image UUID` and ARM64 instruction gates.
- **4. Injected macOS System Runtimes** (`menubar.dylib`, `overview-wallpaper.dylib`, `dock-*.dylib`, `finder-preview.dylib`, `menubar-*`, `window-buttons.dylib`): Thin hooks inside `WindowServer`, `WindowManager`, `Dock`, `Finder`, and AppKit owners that stop native frame production, reserve tiling work area, and forward state out-of-process.
- **Own-Process / No-SIP Core** (`src/util.c`, `src/dock/frame-piece.h`, `src/menubar/menu-model.c`, standalone exporters, `tests/`): Pure-C geometry, hashing, and models, deterministic SVG/PNG asset exporters, and own-process unit tests that build and run on stock macOS with SIP enabled.

## How the Boundary Works

Heavy drawing, Plasma theme composition, task lists, hover previews, and configuration state live outside Apple system processes in `panel-items` and `mkd-dockd`. Injected runtimes stay small and app-agnostic: they verify the loaded Apple binary's `Image UUID`, Objective-C selector encodings, and ARM64 instruction bytes before patching, retire native menu-bar/Dock output at production rather than hiding windows behind overlays, and stream menu titles, IOSurface status frames, and fade alpha over typed Mach/Darwin contracts.

Because all desktop modules read published generations from `~/.local/share/makde/` and `~/.config/makde/config.json`, switching themes (`mkd -t NAME`) re-renders artwork locally in parallel and atomically swaps asset directories without recompiling or restarting system services. The repository carries no generated assets: on first run with no theme assets, `mkd` installs the default `oxygen` theme into `~/.local/share/makde/`, and offline test rasters build into `build/assets/`.

## Use Cases & Independent Operation

Modules are decoupled so `mkd` supports three distinct operating scopes without forcing all hooks on at once:

1. **Saved Desktop (`mkd 1` / `mkd 0`)**: `mkd 1` starts the module selection saved in `~/.config/makde/config.json`. `mkd 0` stops active modules and restores native surfaces without clearing that selection.
2. **Modular / Per-Surface Desktop**: Every surface toggles independently (`-p` KDE panel, `-m` native menu-bar theming, `-d` Dock, `-b` window buttons, `-f` Finder previews & defaults, `-ti` app/folder icon theming). For example:
   - Use KDE window buttons only (`mkd -b 1`) while keeping the native menu bar and Dock.
   - Use Dolphin-style Finder folder previews and KDE icons (`mkd -f 1 -ti 1`) without injecting into `WindowServer` or `Dock`.
   - Switch Plasma themes, colour schemes, on the fly (`mkd -t NAME`).
3. **Standalone Local Tools & No-SIP Development**: The asset exporters (`panel-export`, `tasks-export`, `buttons-export`, `aurorae-export`, `icon-export`, `icon-lookup`, `svg-filter`), FFmpeg thumbnailer (`mkd-thumbnail`), icon-cache utilities (`appicon-core`, `foldericon-core`), pure-C unit tests (`make test`), and read-only status inspection (`mkd -s`) run independently on stock macOS with SIP enabled and perform zero live system injection.

## Core Modules

### 1. Control Plane & Tooling

| Module | Primary Sources | Artifact(s) | Responsibility |
| --- | --- | --- | --- |
| CLI & Supervision | [`src/mkd.c`](../src/mkd.c), [`src/mkd-style.c`](../src/mkd-style.c), [`src/root.c`](../src/root.c), [`src/runtime-ctl.c`](../src/runtime-ctl.c), [`src/report.c`](../src/report.c), [`src/status-owners.c`](../src/status-owners.c) | `mkd`, `mkd-root` | Command dispatch, aggregate and per-surface toggles, menu-bar style payload staging, privilege handoff, diagnostics, and panel lifecycle supervision. |
| Theme & SVG Pipeline | [`src/theme.c`](../src/theme.c), [`src/theme-switch.c`](../src/theme-switch.c), [`src/kde-svg.c`](../src/kde-svg.c), [`src/kde-core.c`](../src/kde-core.c), [`src/icon-theme.c`](../src/icon-theme.c), [`src/cache-publish.c`](../src/cache-publish.c) | `mkd`, exporters | Resolves Plasma and icon themes and colour schemes, renders SVG and PNG generations, and publishes them atomically. |
| Mach Injector | [`src/inject/inject.c`](../src/inject/inject.c), [`src/inject/cli.c`](../src/inject/cli.c), [`src/inject/bootstrap.S`](../src/inject/bootstrap.S), [`src/inject/reclaim-main.c`](../src/inject/reclaim-main.c) | `mkd-inject`, `mkd-reclaim` | Performs arm64e Mach task injection, pointer-authenticated bootstrap, and clean mapping reclamation. |
| WindowServer Controller | [`src/windowserver.c`](../src/windowserver.c), [`src/digest.h`](../src/digest.h) | `mkd-windowserver` | Stages content-hashed dylibs and drives `WindowServer` runtime state through an event-driven request file. |

### 2. Replacement Host & Compat Daemon

| Module | Primary Sources | Artifact(s) | Responsibility |
| --- | --- | --- | --- |
| Panel Host & Session | [`src/panel/panel-host.c`](../src/panel/panel-host.c), [`src/panel/host-state.c`](../src/panel/host-state.c), [`src/panel/items-cli.c`](../src/panel/items-cli.c), [`src/panel/session.c`](../src/panel/session.c) | `panel-items`, `panel-session` | Hosts one Plasma panel window per desktop Space and fullscreen WallSpace, coordinating top and bottom placement, floating and docked geometry, reveal, and reload. |
| Global Menu, System Tray & Icon-Only Task Manager | [`src/panel/icon-task-manager.c`](../src/panel/icon-task-manager.c), [`src/panel/dock-items.c`](../src/panel/dock-items.c), [`src/panel/dock-menu-icons.c`](../src/panel/dock-menu-icons.c), [`src/panel/dock-recent.c`](../src/panel/dock-recent.c), [`src/panel/tray-grid.c`](../src/panel/tray-grid.c), [`src/panel/tray-applets.c`](../src/panel/tray-applets.c), [`src/panel/tray-art.c`](../src/panel/tray-art.c), [`src/panel/preview.c`](../src/panel/preview.c), [`src/panel/tray-item-view.c`](../src/panel/tray-item-view.c), [`src/panel/tray-highlight.c`](../src/panel/tray-highlight.c), [`src/panel/global-menu-widget.c`](../src/panel/global-menu-widget.c), [`src/panel/panel-popup.c`](../src/panel/panel-popup.c) | `panel-items` | Renders the Icon-Only Task Manager, hover previews, System Tray cells with the `CurrentItemHighLight` and click animation, and Global Menu titles with Help search, and routes user actions back to owners. |
| Dock Compat Daemon | [`src/dock/compat-daemon.c`](../src/dock/compat-daemon.c), [`src/dock/protocol.c`](../src/dock/protocol.c), [`src/dock/app-menu.c`](../src/dock/app-menu.c) | `mkd-dockd` | Holds the handed-off `com.apple.dock.server` MIG receive right while the panel runs, serving registration and badge labels directly and forwarding other requests to Dock. |

### 3. IPC & Fail-Closed Contract Layer

| Module | Primary Sources | Artifact(s) | Responsibility |
| --- | --- | --- | --- |
| Authenticated Mach Transport | [`src/menubar/status-transport.c`](../src/menubar/status-transport.c), [`src/menubar/status-render.c`](../src/menubar/status-render.c), [`src/menubar/status-pixels.h`](../src/menubar/status-pixels.h) | `menubar-status`, `menubar-status.dylib`, `panel-items` | Streams menu titles, immutable IOSurface tray frames, and slot-frame feedback over authenticated Mach ports. |
| Fullscreen & Fade Sync | [`src/panel/space-state.c`](../src/panel/space-state.c), [`src/dock/fade-channel.c`](../src/dock/fade-channel.c), [`src/menubar/server-sky.c`](../src/menubar/server-sky.c) | `menubar.dylib`, `dock-background.dylib`, `panel-items` | Coordinates `org.makde.panel.reveal` Darwin notifications and Mission Control fade alpha messages (`msg 3`). |
| UUID & Instruction Gate | [`src/menubar/image-uuid.c`](../src/menubar/image-uuid.c), [`src/menubar/arm64-match.h`](../src/menubar/arm64-match.h), [`src/objc-hook.h`](../src/objc-hook.h), [`src/dock/import-page.c`](../src/dock/import-page.c) | All injected dylibs | Verifies exact Mach-O `Image UUID`, selector encodings, and ARM64 instruction signatures before applying any patch. |

### 4. Injected macOS System Runtimes

| Target Process | Primary Sources | Artifact(s) | Responsibility |
| --- | --- | --- | --- |
| `WindowServer` | [`src/menubar/server-sky.c`](../src/menubar/server-sky.c), [`src/menubar/kawase.c`](../src/menubar/kawase.c), [`src/menubar/server-popup.c`](../src/menubar/server-popup.c), [`src/menubar/server-channel.c`](../src/menubar/server-channel.c), [`src/menubar/surface.c`](../src/menubar/surface.c), [`src/menubar/native-overview.c`](../src/menubar/native-overview.c) | `menubar.dylib` | Retires native menu-bar output production, places fullscreen companions, renders dual-Kawase panel blur, anchors and holds Global Menu popups, serves the vnode request channel, and enforces drag exclusion. |
| `WindowManager` | [`src/overview/overview-wallpaper.c`](../src/overview/overview-wallpaper.c), [`src/overview/tiling-reserve.c`](../src/overview/tiling-reserve.c), [`src/dock/menubar-fade.c`](../src/dock/menubar-fade.c) | `overview-wallpaper.dylib` | Mirrors Mission Control fade alpha onto panel windows and reserves panel work area for window tiling, drag hotzones, and preview outlines. |
| `Dock` | [`src/dock/server-handoff.c`](../src/dock/server-handoff.c), [`src/dock/retire.c`](../src/dock/retire.c), [`src/dock/minimize-target.c`](../src/dock/minimize-target.c), [`src/dock/tile.c`](../src/dock/tile.c), [`src/dock/services.c`](../src/dock/services.c) | `dock-background.dylib`, `dock-tile.dylib`, `dock-services.dylib` | Hands off `com.apple.dock.server`, gates strip animation and tile allocation, and completes minimizes without the native strip while preserving Spaces, Mission Control, Launchpad, and wallpaper. |
| `Finder` | [`src/finder/preview.c`](../src/finder/preview.c), [`src/finder/preview.h`](../src/finder/preview.h) | `finder-preview.dylib` | Supplies KDE folder picture previews and watches theme asset generations for live updates. |
| Status Owners & AppKit Windows | [`src/menubar/popup.c`](../src/menubar/popup.c), [`src/menubar/status.c`](../src/menubar/status.c), [`src/menubar/status-menus.c`](../src/menubar/status-menus.c), [`src/menubar/status-replay.c`](../src/menubar/status-replay.c), [`src/menubar/status-cc.c`](../src/menubar/status-cc.c), [`src/menubar/status-events.c`](../src/menubar/status-events.c), [`src/buttons/runtime.c`](../src/buttons/runtime.c), [`src/buttons/controller.c`](../src/buttons/controller.c) | `menubar-status.dylib`, `window-buttons.dylib`, `menubar-status`, `window-buttons` | Forwards Global Menu titles via `MenuBarAgent` and status items over Mach transport, and installs KDE window buttons through an AppKit provider. |

## Shared C99 Core & Headers

Pure-C modules and headers live at the root of `src/` and in self-contained subfiles that compile and test in-process without live system injection:

- [`src/util.c`](../src/util.c) / [`src/util.h`](../src/util.h): Checked allocators, fail-fast error helpers, and filesystem/string utilities.
- [`src/arg.h`](../src/arg.h): Portable POSIX option-parsing macros.
- [`src/digest.h`](../src/digest.h): Content hashing for deterministic dylib staging and cache keys.
- [`src/asset-path.h`](../src/asset-path.h): Canonical asset-root resolution across source trees and installed prefixes.
- [`src/objc.h`](../src/objc.h), [`src/objc-hook.h`](../src/objc-hook.h): Typed C99 wrappers for Objective-C runtime messaging, class lookup, and method swizzling.
- [`src/image.h`](../src/image.h), [`src/icon-bitmap.c`](../src/icon-bitmap.c), [`src/icon-cache.c`](../src/icon-cache.c), [`src/kde-core.c`](../src/kde-core.c): CoreGraphics and ImageIO bitmap loading, icon fitting, IconServices cache helpers, and KDE metadata parsing.
- [`src/menubar/image-uuid.c`](../src/menubar/image-uuid.c), [`src/menubar/arm64-match.h`](../src/menubar/arm64-match.h): Loaded Mach-O UUID verification and ARM64 instruction pattern matching.
- [`src/dock/frame-piece.h`](../src/dock/frame-piece.h), [`src/menubar/wifi-level.h`](../src/menubar/wifi-level.h), [`src/menubar/work-area.c`](../src/menubar/work-area.c), [`src/menubar/surface.c`](../src/menubar/surface.c): Pure-C geometry, 9-slice frame, signal-level, work-area reserve, and window-coverage logic verified in-process in [`tests/`](../tests/).

## Standalone Exporters & Tools

Standalone utilities and asset exporters built by [`Makefile`](Makefile) that can be invoked directly without enabling desktop injection:

| Binary | Primary Source(s) | Purpose |
| --- | --- | --- |
| `panel-export` | [`src/dock/export.c`](../src/dock/export.c), [`src/kde-svg.c`](../src/kde-svg.c) | Renders Plasma panel 9-slice SVG pieces and `pieces.tsv` metrics. |
| `tasks-export` | [`src/panel/tasks-export.c`](../src/panel/tasks-export.c), [`src/kde-svg.c`](../src/kde-svg.c) | Renders Icon-Only Task Manager button states, System Tray `widgets/tabbar` active frames (`--tabbar`) and `pieces.tsv` metrics. |
| `buttons-export` | [`src/buttons/export.c`](../src/buttons/export.c) | Exports KDE window-button assets from Breeze/Oxygen geometry. |
| `aurorae-export` | [`src/buttons/aurorae-export.c`](../src/buttons/aurorae-export.c), [`src/kde-svg.c`](../src/kde-svg.c) | Exports Aurorae SVG window-decoration button themes. |
| `icon-export` | [`src/icon-export.c`](../src/icon-export.c), [`src/kde-svg.c`](../src/kde-svg.c) | Renders themed application and folder icons from [`config/icons.tsv`](../config/icons.tsv). |
| `icon-lookup` | [`src/icon-lookup.c`](../src/icon-lookup.c) | Resolves icon names across inherited KDE icon themes. |
| `svg-filter` | [`src/svg-filter.c`](../src/svg-filter.c) | Applies Plasma stylesheet colour substitution to SVG sources. |
| `mkd-thumbnail` | [`src/thumbnail.c`](../src/thumbnail.c) | Generates media thumbnails via FFmpeg for formats Quick Look leaves unhandled. |
| `appicon-core` / `foldericon-core` | [`src/appicon.c`](../src/appicon.c), [`src/foldericon.c`](../src/foldericon.c) | Writes fitted custom application and folder icons into macOS icon caches. |
| `dock-call` | [`src/dock/call-main.c`](../src/dock/call-main.c), [`src/dock/call.c`](../src/dock/call.c) | Sends control calls to injected Dock runtimes. |
| `top-windows` | [`src/top-windows.c`](../src/top-windows.c) | Enumerates top-level window metadata. |
| `mkd-install` | [`src/install.c`](../src/install.c) | Installs built binaries, injected dylibs, assets, and manuals into a prefix. |

## Core Dataflows

### Menu & Tray IPC

```mermaid
flowchart LR
    owner["Status / Menu Owner"] -->|"titles, IOSurface pixels"| transport["Mach Transport"]
    transport -->|"ordered Mach msgs"| panel["panel Host"]
    panel -->|"click / remote-open"| owner
```

- Owners publish menu titles ([`src/menubar/bar.c`](../src/menubar/bar.c)) and immutable IOSurface status frames ([`src/menubar/status-render.c`](../src/menubar/status-render.c), [`src/menubar/status-pixels.h`](../src/menubar/status-pixels.h)) over an authenticated Mach channel ([`src/menubar/status-transport.c`](../src/menubar/status-transport.c)).
- The `panel` host renders Global Menu titles and the System Tray grid ([`src/panel/tray-grid.c`](../src/panel/tray-grid.c)), pushes settled slot frames back without blocking, and routes clicks to the owner's control port (`remote-open`) so native `NSMenu` and Control Center popups anchor to the visible panel cell.
- The Global Menu reads per-app titles from `MenuBarAgent` ([`src/menubar/status-menus.c`](../src/menubar/status-menus.c)) with zero per-app injection and no fallback, bridge or proxy path. WindowServer ([`src/menubar/server-popup.c`](../src/menubar/server-popup.c)) anchors and holds its popups; see [Menu Ownership](Overviews/Menu-Ownership.md).

### Dock Service Handoff

```mermaid
flowchart LR
    apps["macOS Apps & Services"] -->|"com.apple.dock.server MIG"| dockd["mkd-dockd"]
    dockd -->|"badges & registration"| panel["panel Host"]
    dockd -->|"unhandled MIG msgs"| dock["Native Dock (Spaces / Mission Control)"]
```

- While Dock strip retirement is active, [`src/dock/server-handoff.c`](../src/dock/server-handoff.c) transfers the `com.apple.dock.server` MIG receive right to `mkd-dockd` ([`src/dock/compat-daemon.c`](../src/dock/compat-daemon.c)).
- `mkd-dockd` serves badge labels and app registrations for the Icon-Only Task Manager while forwarding Spaces, Mission Control, Launchpad, and wallpaper requests back to native `Dock`, returning the receive right cleanly on exit.

### Theme Switch & Asset Pipeline

```mermaid
flowchart LR
    cmd["mkd -t NAME"] -->|"resolves theme & colours"| sources["KDE Sources & icons.tsv"]
    sources -->|"renders SVGs & metrics"| exporters["Parallel Exporters"]
    exporters -->|"atomic publish"| reload["~/.local/share/makde + panel.json -> Reload"]
```

- `mkd -t NAME` ([`src/theme-switch.c`](../src/theme-switch.c)) resolves local or remote KDE Plasma themes, icon themes, and colour schemes alongside [`config/icons.tsv`](../config/icons.tsv).
- Parallel exporters (`panel-export`, `tasks-export`, `buttons-export`/`aurorae-export`, `icon-export`) render assets and publish complete generations atomically ([`src/cache-publish.c`](../src/cache-publish.c)) into `~/.local/share/makde/` while preserving non-colour settings in `panel.json`, then trigger live reload across active modules.

## Dependencies

| Category | Components | Scope |
| --- | --- | --- |
| Required Build | Clang (C99 / Objective-C ARC, `arm64e`), POSIX `make`, `librsvg`, `cairo`, `zlib`, `libbsm`, `LuaJIT` | Builds all core binaries, exporters, injected dylibs, and runs `make test`. |
| Optional Build | `FFmpeg` (`libavformat`, `libavcodec`, `libavutil`, `libswscale`), `quire` (with optional `raylib` for PNG diagrams) | `FFmpeg` builds `mkd-thumbnail`; `quire` generates/checks manuals and renders `.quire/architecture.lua`. |
| System Frameworks | `AppKit`, `CoreFoundation`, `CoreGraphics`, `CoreServices`, `CoreText`, `QuartzCore`, `IOSurface`, `ImageIO`, `ApplicationServices`, `QuickLook`, `Security`, `Metal`, `SkyLight` (private SPIs) | Linked by native hosts, exporters, and injected dylibs (declared in [`.quire/deps`](../.quire/deps)). |
| Runtime / SIP Scope | Pure-C unit tests and exporters run on stock macOS with SIP enabled; live `WindowServer`, `Dock`, `Finder`, and AppKit injection requires `-arm64e_preview_abi` and SIP disabled for task ports. | Keeps local development and CI isolated from live system state. |

## Architecture Invariants

1. **No CG/SLS client display APIs inside `WindowServer`.** Server-side runtimes ([`src/menubar/server-sky.c`](../src/menubar/server-sky.c), [`src/menubar/surface.c`](../src/menubar/surface.c), [`src/menubar/kawase.c`](../src/menubar/kawase.c)) operate strictly on admitted server objects and QuartzCore and SkyLight internals; client display APIs stay in the `panel` host or CLI.
2. **Fail-closed Mach-O `Image UUID` and instruction verification before every native patch.** Every hook in `WindowServer`, `Dock`, `AppKit`, `QuartzCore`, `ControlCenter`, and `MenuBarAgent` verifies the exact loaded binary UUID ([`src/menubar/image-uuid.c`](../src/menubar/image-uuid.c)), selector encodings ([`src/objc-hook.h`](../src/objc-hook.h)), and target instruction bytes ([`src/menubar/arm64-match.h`](../src/menubar/arm64-match.h)) before writing a patch.
3. **Native retirement at production.** Native menu-bar outputs and Dock strip tiles are retired at production ([`src/menubar/server-sky.c`](../src/menubar/server-sky.c), [`src/dock/retire.c`](../src/dock/retire.c)) so retired surfaces consume zero composition work.
4. **Preserve Apple system services.** Retiring the Dock strip keeps Spaces, Mission Control, Launchpad, and wallpaper running natively. `mkd-dockd` forwards unhandled `com.apple.dock.server` MIG messages to Dock and returns the receive right on exit ([`src/dock/server-handoff.c`](../src/dock/server-handoff.c)).
5. **App-agnostic runtime rules.** Menu forwarding, window coverage, tray hosting, and window-button hooks operate on general AppKit and SkyLight contracts across all applications.

## Notes

- **Untested macOS builds fail closed**: If a system binary's `Image UUID` or instruction pattern does not match, hooks refuse to load instead of patching unknown offsets.
- **Reversible by design**: `mkd 0` restores native menu bar, Dock, Finder defaults, and window buttons; `mkd -ti 0` clears themed IconServices entries so macOS regenerates stock icons.
- **Documentation & manuals**: Detailed per-module contracts live under [`docs/Overviews/`](Overviews/) and [`docs/Library/`](Library/); see [`docs/Home.md`](Home.md) for the complete index and [`docs/Commands/Mkd.md`](Commands/Mkd.md) for every CLI option.

## Where to Change X

| Task | Primary Source Files | Overview Documentation |
| --- | --- | --- |
| Change panel layout, work-area reserve, tiling, or animation | [`src/panel/panel-host.c`](../src/panel/panel-host.c), [`src/panel/host-state.c`](../src/panel/host-state.c), [`src/menubar/panel-geometry.h`](../src/menubar/panel-geometry.h), [`src/menubar/work-area.c`](../src/menubar/work-area.c), [`src/overview/tiling-reserve.c`](../src/overview/tiling-reserve.c) | [`docs/Overviews/Panel.md`](Overviews/Panel.md), [`docs/Internals/Window-Tiling.md`](Internals/Window-Tiling.md) |
| Tune or debug panel Kawase blur & material | [`src/menubar/kawase.c`](../src/menubar/kawase.c), [`src/menubar/surface.c`](../src/menubar/surface.c), [`src/menubar/panel-background.c`](../src/menubar/panel-background.c) | [`docs/Overviews/Blur.md`](Overviews/Blur.md) |
| Add or run a pure-C unit test (no SIP change) | [`tests/`](../tests/), [`src/dock/frame-piece.h`](../src/dock/frame-piece.h), [`src/menubar/wifi-level.h`](../src/menubar/wifi-level.h), [`src/menubar/menu-model.c`](../src/menubar/menu-model.c) | [`docs/Overviews/Implementation.md`](Overviews/Implementation.md) |
| Fix a KDE theme, colour, or icon mapping | [`src/theme-switch.c`](../src/theme-switch.c), [`src/theme.c`](../src/theme.c), [`src/icon-export.c`](../src/icon-export.c), [`config/icons.tsv`](../config/icons.tsv) | [`docs/Overviews/Themes.md`](Overviews/Themes.md) |
| Port hooks to a new macOS build | [`src/menubar/image-uuid.c`](../src/menubar/image-uuid.c), [`src/menubar/arm64-match.h`](../src/menubar/arm64-match.h), [`src/objc-hook.h`](../src/objc-hook.h), [`src/dock/import-page.c`](../src/dock/import-page.c) | [`docs/Overviews/Implementation.md`](Overviews/Implementation.md), [`docs/Overviews/Spaces.md`](Overviews/Spaces.md) |
| Debug WindowServer menu retirement or fullscreen reveal | [`src/windowserver.c`](../src/windowserver.c), [`src/menubar/server-sky.c`](../src/menubar/server-sky.c), [`src/menubar/surface.c`](../src/menubar/surface.c), [`src/panel/space-state.c`](../src/panel/space-state.c) | [`docs/Overviews/Server-Retirement.md`](Overviews/Server-Retirement.md), [`docs/Overviews/Spaces.md`](Overviews/Spaces.md) |
| Debug Dock strip retirement or MIG handoff | [`src/dock/server-handoff.c`](../src/dock/server-handoff.c), [`src/dock/compat-daemon.c`](../src/dock/compat-daemon.c), [`src/dock/protocol.c`](../src/dock/protocol.c), [`src/dock/retire.c`](../src/dock/retire.c) | [`docs/Overviews/Dock.md`](Overviews/Dock.md) |
| Debug system tray rendering, clicks, or popups | [`src/menubar/status.c`](../src/menubar/status.c), [`src/menubar/status-replay.c`](../src/menubar/status-replay.c), [`src/menubar/status-cc.c`](../src/menubar/status-cc.c), [`src/menubar/popup.c`](../src/menubar/popup.c), [`src/menubar/status-transport.c`](../src/menubar/status-transport.c), [`src/panel/tray-grid.c`](../src/panel/tray-grid.c) | [`docs/Overviews/Tray.md`](Overviews/Tray.md), [`docs/Overviews/Status-Items.md`](Overviews/Status-Items.md), [`docs/Library/Popup-Menu.md`](Library/Popup-Menu.md) |
| Debug KDE window buttons | [`src/buttons/runtime.c`](../src/buttons/runtime.c), [`src/buttons/controller.c`](../src/buttons/controller.c), [`src/buttons/contract.c`](../src/buttons/contract.c) | [`docs/Overviews/Window-Buttons.md`](Overviews/Window-Buttons.md) |
