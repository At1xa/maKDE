Current architecture, native contracts and analysis tools.

New to mak4? Start with [Getting Started](Getting-Started.md) for core concepts,
safe local builds and a quick tour of the manuals.

## Reading Guide

- **Use mak4 or switch themes**: [Mak4](../Commands/Mak4.md) and [Themes](Themes.md).

- **Build and run tests safely**: [Tests](../Tools/Tests.md).

- **Find which source file owns a feature**: [Implementation](Implementation.md).

- **Understand the panel, tray, Dock, blur and Spaces**: [Panel](Panel.md), [Tray](Tray.md), [Dock](Dock.md), [Blur](Blur.md) and [Spaces](Spaces.md).

- **Check failure and recovery rules**: [Runtime Failures](Runtime-Failures.md).

- **Track remaining work**: [The work lists](../../todo/README.md) and [Status Items](Status-Items.md).

- **Look up manual terms**: [Terms](Terms.md).

The pages live in five section folders mapped to manual sections in `.quire/config.lua`:

- Commands: Commands a user runs.

- Library: The functions and classes of one module of mak4.

- Overviews: How mak4 is built: architecture and rules.

- Tools: Work on mak4 itself: tests and tools.

- Internals: The Apple side: native routines with addresses, and the mak4 patches to those routines.

### Commands

- [Mak4](../Commands/Mak4.md) — The command.

### Library

- [Overview Wallpaper](../Library/Overview-Wallpaper.md) — WindowManager panel fade and runtime retirement.

- [WiFi Level](../Library/WiFi-Level.md) — Classify CoreWLAN RSSI into tray signal quarters.

- [Frame Piece](../Library/Frame-Piece.md) — Classify uniform frame centers for colour fills.

- [Space Fronts](../Library/Space-Fronts.md) — Seed unvisited Space owners from native window order.

- [Menu Control](../Library/Menu-Control.md) — Commands between controllers and loaded menu runtimes.

- [Menu Input](../Library/Menu-Input.md) — Popup ownership, title hit testing and keyboard navigation.

- [Native Events](../Library/Native-Events.md) — Native menu event callbacks and method-hook retirement.

- [Menu Session](../Library/Menu-Session.md) — Popup switching, title gestures and deferred window close.

- [Popup Hold](../Library/Popup-Hold.md) — Preserve popup windows across a menu switch and retire hooks.

- [Menu View](../Library/Menu-View.md) — Menu drawing, tracking and accessibility view lifecycle.

- [Menu Model](../Library/Menu-Model.md) — Immutable menu titles, text lines and geometry.

- [Status Entry](../Library/Status-Entry.md) — Typed status-item storage and resource ownership.

- [Popup Menu](../Library/Popup-Menu.md) — Independent popup menus with original actions and delegates.

- [Menu Accessibility](../Library/Menu-Accessibility.md) — Menu accessibility identity and deferred actions.

- [Hosted Panel](../Library/Hosted-Panel.md) — Hosted menu and tray panel input and lifetime.

- [Status Slot](../Library/Status-Slot.md) — Hosted tray hit testing and dynamic slot class lifetime.

- [Status Accessibility](../Library/Status-Accessibility.md) — Public accessibility action selection for retired status items.

- [Composition Cache](../Library/Composition-Cache.md) — Child views, tray state and popup geometry kept on the panel's views.

- [Fade Sources](../Library/Fade-Sources.md) — The hosted tray windows that fade with the panel.

- [Window Events](../Library/Window-Events.md) — The coverage-window event watcher.

- [Owner Watch](../Library/Owner-Watch.md) — Call a block when an owner process exits.

- [Retired Keys](../Library/Retired-Keys.md) — List the keys of a cache that are not current.

- [Source Layout](../Library/Source-Layout.md) — Send each owner the frames of its sources once.

- [Status Notice](../Library/Status-Notice.md) — Coalesce status registration notices and cancel queued delivery.

- [Status Launch](../Library/Status-Launch.md) — Own status-injection subprocesses through panel shutdown.

- [Space State](../Library/Space-State.md) — Retain panel owners and docking poses only for live Spaces.

- [Update Schedule](../Library/Update-Schedule.md) — Queue one measure and one frame update at a time.

- [Window Coverage](../Library/Window-Coverage.md) — Tell whether a window covers a region of the screen.

### Overviews

- [Getting Started](Getting-Started.md) — Build, test and navigate mak4.

- [Themes](Themes.md) — Plasma themes, icon themes, folder artwork and panel configuration.

- [Panel](Panel.md) — The panel host.

- [Terms](Terms.md) — Words the manuals use.

- [Implementation](Implementation.md) — Implementation map and ownership.

- [Menu Ownership](Menu-Ownership.md) — What mak4 still takes from Apple's menu bar.

- [Status Items](Status-Items.md) — Status-item retirement stages.

- [Tray](Tray.md) — Renderer ownership, KDE cells and native activation.

- [Window Buttons](Window-Buttons.md) — Oxygen window buttons and the appearance catalogs.

- [Spaces](Spaces.md) — Space assignment and reveal lifecycle.

- [Dock](Dock.md) — Dock service contracts and implementation coverage.

- [Blur](Blur.md) — Backdrop rendering, native admission and regression probes.

- [Panel Rasters](Panel-Rasters.md) — Compact masks, cache bounds and measurement.

- [Runtime Failures](Runtime-Failures.md) — Panel and menu-bar failure recovery contracts.

- [Performance](Performance.md) — Performance constraints and measurement commands.

- [Research](Research.md) — Native-analysis workflow and evidence requirements.

- [Server Retirement](Server-Retirement.md) — Draining and unloading rebuilt WindowServer runtimes.

- [Status Discovery](Status-Discovery.md) — Logical status-item identity and server-window ownership.

### Tools

- [Raster Stretch Bench](../Tools/Raster-Stretch-Bench.md) — Measure compact mask construction.

- [Task Construction Probe](../Tools/Task-Construction-Probe.md) — Measure task-view initialization and item population.

- [Reclaim](../Tools/Reclaim.md) — Release delegated injection mappings after kernel worker exit.

- [Inject Reclaim Probe](../Tools/Inject-Reclaim-Probe.md) — Test deferred mapping reclamation after an injected worker exits.

- [Tests](../Tools/Tests.md) — Run and write the tests.

### Internals

- [Dock Allocation](../Internals/Dock-Allocation.md) — Refuse native strip objects before allocation.

- [Dock Minimize](../Internals/Dock-Minimize.md) — Minimize and restore ordering while Dock frames are retired.

- [Menu Outputs](../Internals/Menu-Outputs.md) — WindowServer menu-bar output production and its gate.

- [Menu Visibility](../Internals/Menu-Visibility.md) — WindowServer's answer to whether a Space's menu bar is visible.

- [Menu Companions](../Internals/Menu-Companions.md) — Fullscreen title-bar placement while menu outputs are retired.

- [Status Lifecycle](../Internals/Status-Lifecycle.md) — Native status-item registration, windows and wake.

- [Window Drag](../Internals/Window-Drag.md) — WindowServer drag exclusion under the replacement panel.

- [Finder Icons](../Internals/Finder-Icons.md) — Finder URL factory hooks and IconFoundation bitmap layouts.

Analysis programs are in the checkout's `scripts/`; their output goes to `build/probe/`.
