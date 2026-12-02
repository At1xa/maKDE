# research-index(7)

Current architecture, native contracts and analysis tools.

The manuals are in five sections.
Sections 3, 8 and 9 have a meaning of their own in this project.

- 1: Commands a user runs.

- 3: The functions and classes of one module of mak4.

- 7: How mak4 is built: architecture and rules.

- 8: Work on mak4 itself: tests and tools.

- 9: The Apple side: native routines with addresses, and the mak4 patches to those routines.

[terms(7)](terms.7) defines the words of the manuals.

Read in this order for current work:

1. [The work lists](../todo/README.md) - remaining work, one quire todo page per area.
2. [status-items(7)](status-items.7) - current retirement stages and priorities.
3. The manual for the task, from the list below.
4. [implementation(7)](implementation.7) - implementation map and ownership.
5. [runtime-failures(7)](runtime-failures.7) - failure and recovery contracts.

### Section 1

- [mak4(1)](mak4.1) — The command.

### Section 3

- [overview-wallpaper(3)](overview-wallpaper.3) — WindowManager panel fade and runtime retirement.

- [wifi-level(3)](wifi-level.3) — Classify CoreWLAN RSSI into tray signal quarters.

- [frame-piece(3)](frame-piece.3) — Classify uniform frame centers for colour fills.

- [space-fronts(3)](space-fronts.3) — Seed unvisited Space owners from native window order.

- [menu-control(3)](menu-control.3) — Commands between controllers and loaded menu runtimes.

- [menu-input(3)](menu-input.3) — Popup ownership, title hit testing and keyboard navigation.

- [native-events(3)](native-events.3) — Native menu event callbacks and method-hook retirement.

- [menu-session(3)](menu-session.3) — Popup switching, title gestures and deferred window close.

- [popup-hold(3)](popup-hold.3) — Preserve popup windows across a menu switch and retire hooks.

- [menu-view(3)](menu-view.3) — Menu drawing, tracking and accessibility view lifecycle.

- [menu-model(3)](menu-model.3) — Immutable menu titles, text lines and geometry.

- [status-entry(3)](status-entry.3) — Typed status-item storage and resource ownership.

- [popup-menu(3)](popup-menu.3) — Independent popup menus with original actions and delegates.

- [menu-accessibility(3)](menu-accessibility.3) — Menu accessibility identity and deferred actions.

- [hosted-panel(3)](hosted-panel.3) — Hosted menu and tray panel input and lifetime.

- [status-slot(3)](status-slot.3) — Hosted tray hit testing and dynamic slot class lifetime.

- [status-accessibility(3)](status-accessibility.3) — Public accessibility action selection for retired status items.

- [composition-cache(3)](composition-cache.3) — Child views, tray state and popup geometry kept on the panel's views.

- [fade-sources(3)](fade-sources.3) — The hosted tray windows that fade with the panel.

- [window-events(3)](window-events.3) — The coverage-window event watcher.

- [owner-watch(3)](owner-watch.3) — Call a block when an owner process exits.

- [retired-keys(3)](retired-keys.3) — List the keys of a cache that are not current.

- [source-layout(3)](source-layout.3) — Send each owner the frames of its sources once.

- [status-notice(3)](status-notice.3) — Coalesce status registration notices and cancel queued delivery.

- [status-launch(3)](status-launch.3) — Own status-injection subprocesses through panel shutdown.

- [space-state(3)](space-state.3) — Retain panel owners and docking poses only for live Spaces.

- [update-schedule(3)](update-schedule.3) — Queue one measure and one frame update at a time.

- [window-coverage(3)](window-coverage.3) — Tell whether a window covers a region of the screen.

### Section 7

- [panel(7)](panel.7) — The panel host.


- [terms(7)](terms.7) — Words the manuals use.

- [implementation(7)](implementation.7) — Implementation map and ownership.

- [menu-ownership(7)](menu-ownership.7) — What mak4 still takes from Apple's menu bar.

- [status-items(7)](status-items.7) — Status-item retirement stages.

- [tray(7)](tray.7) — Renderer ownership, KDE cells and native activation.

- [window-buttons(7)](window-buttons.7) — Oxygen window buttons and the appearance catalogs.

- [spaces(7)](spaces.7) — Space assignment and reveal lifecycle.

- [dock(7)](dock.7) — Dock service contracts and implementation coverage.

- [blur(7)](blur.7) — Backdrop rendering, native admission and regression probes.

- [panel-rasters(7)](panel-rasters.7) — Compact masks, cache bounds and measurement.

- [runtime-failures(7)](runtime-failures.7) — Panel and menu-bar failure recovery contracts.

- [performance(7)](performance.7) — Performance constraints and measurement commands.

- [research(7)](research.7) — Native-analysis workflow and evidence requirements.

- [server-retirement(7)](server-retirement.7) — Draining and unloading rebuilt WindowServer runtimes.

- [status-discovery(7)](status-discovery.7) — Logical status-item identity and server-window ownership.

### Section 8

- [raster-stretch-bench(8)](raster-stretch-bench.8) — Measure compact mask construction.

- [task-construction-probe(8)](task-construction-probe.8) — Measure task-view initialization and item population.

- [reclaim(8)](reclaim.8) — Release delegated injection mappings after kernel worker exit.

- [inject-reclaim-probe(8)](inject-reclaim-probe.8) — Test deferred mapping reclamation after an injected worker exits.

- [tests(8)](tests.8) — Run and write the tests.

- [status-swiftui-probe(8)](status-swiftui-probe.8) — Check SwiftUI status models without server windows.

### Section 9

- [dock-allocation(9)](dock-allocation.9) — Refuse native strip objects before allocation.

- [dock-minimize(9)](dock-minimize.9) — Minimize and restore ordering while Dock frames are retired.

- [menu-outputs(9)](menu-outputs.9) — WindowServer menu-bar output production and its gate.

- [menu-visibility(9)](menu-visibility.9) — WindowServer's answer to whether a Space's menu bar is visible.

- [menu-companions(9)](menu-companions.9) — Fullscreen title-bar placement while menu outputs are retired.

- [status-lifecycle(9)](status-lifecycle.9) — Native status-item registration, windows and wake.

- [window-drag(9)](window-drag.9) — WindowServer drag exclusion under the replacement panel.

- [finder-icons(9)](finder-icons.9) — Finder URL factory hooks and IconFoundation bitmap layouts.

Analysis programs are in the checkout's `scripts/`; their output goes to `build/probe/`.

