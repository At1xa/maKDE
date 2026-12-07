Current architecture, native contracts and analysis tools.

New to mak4? Start with [Getting Started](Getting-Started) for core concepts,
safe local builds and a quick tour of the manuals.

## Reading Guide

- **Use mak4 or switch themes**: [Mak4](Mak4) and [Themes](Themes).

- **Build and run tests safely**: [Tests](Tests).

- **Find which source file owns a feature**: [Implementation](Implementation).

- **Understand the panel, tray, Dock, blur and Spaces**: [Panel](Panel), [Tray](Tray), [Dock](Dock), [Blur](Blur) and [Spaces](Spaces).

- **Check failure and recovery rules**: [Runtime Failures](Runtime-Failures).

- **Track remaining work**: [The work lists](../../todo/README.md) and [Status Items](Status-Items).

- **Look up manual terms**: [Terms](Terms).

The pages live in five section folders mapped to manual sections in `.quire/config.lua`:

- Commands: Commands a user runs.

- Library: The functions and classes of one module of mak4.

- Overviews: How mak4 is built: architecture and rules.

- Tools: Work on mak4 itself: tests and tools.

- Internals: The Apple side: native routines with addresses, and the mak4 patches to those routines.

### Commands

- [Mak4](Mak4) — The command.

### Library

- [Overview Wallpaper](Overview-Wallpaper) — WindowManager panel fade and runtime retirement.

- [WiFi Level](WiFi-Level) — Classify CoreWLAN RSSI into tray signal quarters.

- [Frame Piece](Frame-Piece) — Classify uniform frame centers for colour fills.

- [Space Fronts](Space-Fronts) — Seed unvisited Space owners from native window order.

- [Menu Control](Menu-Control) — Commands between controllers and loaded menu runtimes.

- [Menu Input](Menu-Input) — Popup ownership, title hit testing and keyboard navigation.

- [Native Events](Native-Events) — Native menu event callbacks and method-hook retirement.

- [Menu Session](Menu-Session) — Popup switching, title gestures and deferred window close.

- [Popup Hold](Popup-Hold) — Preserve popup windows across a menu switch and retire hooks.

- [Menu View](Menu-View) — Menu drawing, tracking and accessibility view lifecycle.

- [Menu Model](Menu-Model) — Immutable menu titles, text lines and geometry.

- [Status Entry](Status-Entry) — Typed status-item storage and resource ownership.

- [Popup Menu](Popup-Menu) — Independent popup menus with original actions and delegates.

- [Menu Accessibility](Menu-Accessibility) — Menu accessibility identity and deferred actions.

- [Hosted Panel](Hosted-Panel) — Hosted menu and tray panel input and lifetime.

- [Status Slot](Status-Slot) — Hosted tray hit testing and dynamic slot class lifetime.

- [Status Accessibility](Status-Accessibility) — Public accessibility action selection for retired status items.

- [Composition Cache](Composition-Cache) — Child views, tray state and popup geometry kept on the panel's views.

- [Fade Sources](Fade-Sources) — The hosted tray windows that fade with the panel.

- [Window Events](Window-Events) — The coverage-window event watcher.

- [Owner Watch](Owner-Watch) — Call a block when an owner process exits.

- [Retired Keys](Retired-Keys) — List the keys of a cache that are not current.

- [Source Layout](Source-Layout) — Send each owner the frames of its sources once.

- [Status Notice](Status-Notice) — Coalesce status registration notices and cancel queued delivery.

- [Status Launch](Status-Launch) — Own status-injection subprocesses through panel shutdown.

- [Space State](Space-State) — Retain panel owners and docking poses only for live Spaces.

- [Update Schedule](Update-Schedule) — Queue one measure and one frame update at a time.

- [Window Coverage](Window-Coverage) — Tell whether a window covers a region of the screen.

### Overviews

- [Getting Started](Getting-Started) — Build, test and navigate mak4.

- [Themes](Themes) — Plasma themes, icon themes, folder artwork and panel configuration.

- [Panel](Panel) — The panel host.

- [Terms](Terms) — Words the manuals use.

- [Implementation](Implementation) — Implementation map and ownership.

- [Menu Ownership](Menu-Ownership) — What mak4 still takes from Apple's menu bar.

- [Status Items](Status-Items) — Status-item retirement stages.

- [Tray](Tray) — Renderer ownership, KDE cells and native activation.

- [Window Buttons](Window-Buttons) — Oxygen window buttons and the appearance catalogs.

- [Spaces](Spaces) — Space assignment and reveal lifecycle.

- [Dock](Dock) — Dock service contracts and implementation coverage.

- [Blur](Blur) — Backdrop rendering, native admission and regression probes.

- [Panel Rasters](Panel-Rasters) — Compact masks, cache bounds and measurement.

- [Runtime Failures](Runtime-Failures) — Panel and menu-bar failure recovery contracts.

- [Performance](Performance) — Performance constraints and measurement commands.

- [Research](Research) — Native-analysis workflow and evidence requirements.

- [Server Retirement](Server-Retirement) — Draining and unloading rebuilt WindowServer runtimes.

- [Status Discovery](Status-Discovery) — Logical status-item identity and server-window ownership.

### Tools

- [Raster Stretch Bench](Raster-Stretch-Bench) — Measure compact mask construction.

- [Task Construction Probe](Task-Construction-Probe) — Measure task-view initialization and item population.

- [Reclaim](Reclaim) — Release delegated injection mappings after kernel worker exit.

- [Inject Reclaim Probe](Inject-Reclaim-Probe) — Test deferred mapping reclamation after an injected worker exits.

- [Tests](Tests) — Run and write the tests.

### Internals

- [Dock Allocation](Dock-Allocation) — Refuse native strip objects before allocation.

- [Dock Minimize](Dock-Minimize) — Minimize and restore ordering while Dock frames are retired.

- [Menu Outputs](Menu-Outputs) — WindowServer menu-bar output production and its gate.

- [Menu Visibility](Menu-Visibility) — WindowServer's answer to whether a Space's menu bar is visible.

- [Menu Companions](Menu-Companions) — Fullscreen title-bar placement while menu outputs are retired.

- [Status Lifecycle](Status-Lifecycle) — Native status-item registration, windows and wake.

- [Window Drag](Window-Drag) — WindowServer drag exclusion under the replacement panel.

- [Finder Icons](Finder-Icons) — Finder URL factory hooks and IconFoundation bitmap layouts.

Analysis programs are in the checkout's `scripts/`; their output goes to `build/probe/`.
