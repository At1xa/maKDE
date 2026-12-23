The panel host.

The panel host replaces Apple's menu bar and Dock task strip with one KDE
Plasma panel window in each Space.
Control the panel with **mkd -p 1**, **mkd -p 0** and **mkd -p -s**.
Configure appearance with **mkd -p** options or in
`~/.config/makde/config.json`; see [Configuration](Configuration.md).
Only the panel host changes the geometry and the animation of the panel.

### Startup

The host acknowledges transport registration after creating both status
receivers. Owner setup can then begin while the host finishes its windows and
Dock session. The launcher records the PID only after final readiness; the
command joins all startup jobs before success or rollback.

### Window

A panel is hidden, floating or docked.
When `floating` is `false`, desktop panels stay docked flush to the screen edge without floating margins or coverage docking transitions.
When `location` is `bottom`, panels attach to the bottom edge, clamp bottom work area, and open popups, menus and previews upward.

Top and bottom work-area reserves are centralized inside WindowServer and
WindowManager, giving un-injected AppKit applications exact
`NSScreen.visibleFrame` bounds without per-app swizzling.
WindowServer handles menu height, autohide, Dock rect, broadcast hooks and
drag exclusion in `src/menubar/server-sky.c` ([Window Drag](../Internals/Window-Drag.md)).

`src/mkd.c` backs up and restores `NSGlobalDomain _HIHideMenuBar`.
WindowManager applies layout reserves in [Window Tiling](../Internals/Window-Tiling.md).
WindowManager tiling covers maximize, half and quarter snaps, and preview outlines.
Mission Control fades the whole panel and hosted tray windows together in the native transaction.
A visible panel retains its blur throughout the fade; raster failures cannot hide only the backdrop.

A panel window holds one composition with five parts:

1. The background: artwork, backdrop and shadow.
2. The Icon-Only Task Manager.
3. The Digital Clock.
4. The Global Menu (`globalMenu`: `enabled`, `compactView`).
5. The System Tray (`systemTray`: `enabled`, `iconSpacing`, `scaleIconsToFit`, `reverseIconOrder`, `showAllItems`, `hiddenItems`, `shownItems`).

`taskManager` configures `enabled`, `iconSpacing`, `showBadges`, `showToolTips`,
`showOnlyCurrentDesktop`, `showOnlyMinimized` and `middleClickAction`.
These match KDE Plasma 6 options for `icontasks`, `appmenu` and `systemtray`.

The status windows of other tray owners draw at the slots of those windows.
The frame of a panel window is fixed.
The composition moves inside the frame.
The input region follows the visible panel body and excludes shadow padding.
Clicks beneath the body reach application title bars, including while docked.

Application launches override `ELECTRON_RUN_AS_NODE` with an empty value in
the launch environment. This keeps a panel started by a Node worker from
launching desktop applications as workers. Other environment values remain.

### Owners

- Owner to host: The tray sources of the owner. Global Menu titles come from `MenuBarAgent`; see [Menu Ownership](Menu-Ownership.md).

- Host to owner: The frame of each slot of the owner.

The host sends a frame one time, after the panel settles.
The host does not wait for a reply.
The host does not send an unchanged frame.

Tray sources receive native pointer events.
A press on a Global Menu title goes to `MenuBarAgent`.
One click changes from a menu to a tray item, and from a tray item to a menu.
The Global Menu has no per-app runtime and no AX fallback, bridge or proxy.

The Icon-Only Task Manager, System Tray and Global Menu share popup placement
through `mkd_popup_place()` and `mkd_ws_popup_place()`; see [Popup Menu](../Library/Popup-Menu.md).

### Messages

The composition and fade messages of the host are:

- 3: Publishes each panel window with the Space of the window, for the Dock fade hook.

- 4: Registers a context.

WindowServer wakes the host through a Darwin notification on top panels.
On `top` panels, the host reads native WallSpace reveal and updates panel frames.
On `bottom` panels, a bottom-edge pointer hover timer (gated cleanly on an active fullscreen Space so desktop idle emits zero wakeups) drives fullscreen reveal.
The host moves popup anchors only after a geometry change.

Reveal notices use a Mach-port run-loop source in common, tracking and modal
modes, so a nested event loop cannot defer a fullscreen hover reveal.

### Tasks

Each panel records the front app of the Space.
The record selects the highlighted task.
The record matches grouped process IDs.

Finder and ordinary applications use the same icon-size and vertical-position
calculation. Finder's separate launcher slot changes placement only.
Unchanged icon geometry does not invalidate task drawing.

- Workspace activation: Updates the record.

- Space change: Keeps the record.

### Desktops

Each desktop keeps a docked state and a window pose.

- Current desktop: Animates.

- Other desktops: Do not animate.

- Desktop switch: Makes the state of the destination current, without animation. A coverage change in the switch measurement settles the destination pose before its first layout.

- Fullscreen entry: Keeps the saved pose of the desktop. Fullscreen coverage cannot change that saved state.

- Fullscreen exit: Adopts the saved pose directly.

### Coverage

Adaptive opacity and floating docking follow [Window Coverage](../Library/Window-Coverage.md).
The host counts only regular, non-hidden windows on each evaluated Space
(`mkd_space_coverage_windows` and `mkd_coverage_owner_eligible`).

- Window event: Marks the coverage as changed. The next measure makes a new query and applies the touching state without a timed debounce.

- Space switch: Adopts the active desktop, refreshes panel backdrop material with a
  transaction flush, and schedules a frame refresh without recomputing coverage.

- Touching window leaves: The host watches each window touching a panel through its WindowServer connection.
  Notices `0x324` (destroyed) and `0x326` (moved) mark coverage changed;
  `0x32b` refreshes frames without recalculating coverage.
  AppKit's fullscreen exit shows a display-sized transition window while the Space changes; its removal undocks the panel at once.

- Coverage change: Animates, except during a Space change.

- Fixed opacity, animation step — No coverage query.

The host shares a window list across panels on the same Space.
During one measurement, opacity can reuse the docking result for the same
Space, window list and panel region. A missing result triggers a fresh scan.

- Rule: [Window Coverage](../Library/Window-Coverage.md)

- Queue: [Update Schedule](../Library/Update-Schedule.md)

### Animation

One transaction, with actions disabled, updates the artwork and the composition.
An animation step uses cached surfaces.
An animation step makes no coverage query and does not rebuild the list of Spaces.

- Docked pose, floating pose — Prepared at setup.

- Other poses: Rendered on demand. Released when the panel settles.

## Environment

- `MKD_MENU_CONFIG`: The panel configuration path, defaulting to `config/panel.json`.
  Relative paths resolve against the runtime root; absolute paths are read directly.

- `MKD_PANEL_CHANNEL`: A suffix for the host port and for the notification names of an owner.
  A test owner sets the variable. The host of the session then does not adopt the test owner.

## Files

- `src/panel/panel-host.c`, `src/panel/host-state.c`: The host.

- `src/panel/window-query.h`, `src/panel/dock-items.c`: Event shape helper and child launch environment overrides.

- `config/panel.json`: The configuration of the host.

- `src/menubar/surface.c`, `src/menubar/panel-geometry.h`: Read and validate shared JSON configuration and convert Plasma geometry.
  Menu and status owners require readable artwork when configured and an
  integrated panel. Menu owners also validate the font.

- `src/menubar/surface.h`: Shared geometry and colour configuration interface.

- `src/menubar/panel-background.c`: Puts the cached artwork, backdrop and shadow in the panel window.

- `src/menubar/remote.h`: The messages of an owner.

- `src/panel/tray-item-view.c`: `MKDTrayItemView`, the slot geometry, widget layer (`hasWidgetLayer`) and click animation of one System Tray item.

- `src/menubar/menubar-items.c`, `src/panel/tray-layout.c`, `src/panel/tray-applets.c`, `src/panel/applet-*.c`: Shared macOS menu bar catalog, KDE System Tray category ordering, and modular system monitors.

- `src/panel/tray-highlight.c`: The System Tray `CurrentItemHighLight`.

- `src/panel/global-menu-widget.c`: `MKDGlobalMenuWidget`, the Global Menu titles.

- `src/panel/icon-task-manager.c`: `MKDIconTaskManager` and its `MKDIconTaskButton` buttons.

## Examples

Start, inspect and stop the panel:

```sh
mkd -p 1
mkd -v -p -s
mkd -p 0
```

## See Also

- [Composition Cache](../Library/Composition-Cache.md)
- [Fade Sources](../Library/Fade-Sources.md)
- [Getting Started](Getting-Started.md)
- [Implementation](Implementation.md)
- [Mkd](../Commands/Mkd.md)
- [Owner Watch](../Library/Owner-Watch.md)
- [Retired Keys](../Library/Retired-Keys.md)
- [Source Layout](../Library/Source-Layout.md)
- [Terms](Terms.md)
- [Window Drag](../Internals/Window-Drag.md)
- [Window Tiling](../Internals/Window-Tiling.md)
