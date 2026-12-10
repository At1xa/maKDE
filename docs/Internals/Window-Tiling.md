WindowManager window-tiling work-area reserve under the replacement panel.

`src/overview/tiling-reserve.c` patches WindowManager so native window tiling
reserves the configured top or bottom panel thickness.
The patch covers maximize, half, quarter, drag hotzones and preview outlines.
The patch also clears retired-Dock insets and bypasses AppKit screen constraining.

The contract belongs to WindowManager on macOS 27.2.1 build `26B131` (`arm64e`,
UUID `DA715308-D70A-37C0-B020-1431A99E41A1`).

### Import redirection and screen constraining

WindowManager imports `SLSGetDisplayMenubarHeight` and
`CGSGetMenuBarAutohideEnabled` through its authenticated GOT/stub tables.
`src/overview/tiling-reserve.c` redirects both imports:

- `SLSGetDisplayMenubarHeight()`: Returns the configured top panel thickness in
  top-panel mode.
- `CGSGetMenuBarAutohideEnabled`: Writes the 1-byte `uint8_t *` out parameter.
  In top-panel mode, the hook reports autohide disabled so `Display.Storage`
  keeps the top reserve.
  In bottom-panel mode, the hook reports autohide enabled so `Display.Storage`
  drops the 24–30 pt native menu-bar reserve while keeping hardware display
  `safeArea` on notched displays.

`_WMResizeTargetGeometry` constructs the target frame geometry for
`_WMClientResizeWindowRequest`.
While active, `src/overview/tiling-reserve.c` forces
`disableScreenConstraining` to `1` so WindowManager resize frames honor the
computed panel bounds.
Un-injected AppKit applications receive matching `NSScreen.visibleFrame`
geometry centrally from WindowServer.

### Layout frame and retired Dock

WindowManager's `Display.Storage` layout frame subtracts the configured bottom
panel thickness at both the display-reconfiguration and autohide-rebuild sites.

When `no_dock` is set in panel mode:

- `src/overview/tiling-reserve.c` saves the live Dock inset state and zeroes
  `dockInfo` (`currentInset`, `maximumInset` and `isDockDisplay`) at all three
  `Display.Storage` producers (`ScreenDisplayProvider` reconfiguration,
  autohide rebuild and `setDockInfo`).
  Both preview outlines and tiled windows avoid stale Dock space and double
  bottom subtraction.
- `src/dock/retire.c` suppresses and zeros
  `-[_TtC8DockCore8WVExpose setDockInfoWithDisplayID:currentInset:maximumInset:orientation:]`
  during Dock retirement and replays the saved values during `lc_restore()`.

In menu-bar-only mode (**mak4 -m 1**, `no_dock` cleared), `src/overview/tiling-reserve.c`
leaves or restores native Dock insets intact.
When WindowManager teardown runs, saved `ScreenDisplayProvider` Dock insets, code
pages and imports are restored before unloading `overview-wallpaper.dylib`.

`WindowTilingHotzoneDragModifier` (`TilingOverlayWindow` preview outlines) and
`WindowTilingSingleSpaceModifier` consume `TilingAvailableFrameComponent` and
`Display.Storage`.
Preview outlines and maximize, half and quarter tiled frames stay aligned for
both top and bottom panels.

### Control flow and refresh

1. **panel-items server-settings** emits `outputs-retire`, `kawase-*` and
   `overview-tiling <top> <bottom>` (and **panel-items tiling** prints
   `<top> <bottom>`).
2. **mak4** forwards `<top> <bottom> <no_dock>` to
   **mak4-windowserver overview-tiling**, which invokes
   `mak4_overview_call("tiling", ...)` in WindowManager.
3. Because `com.apple.WindowManager.sb` lacks `distributed-notification-post`,
   the unsandboxed **mak4** process posts the distributed
   `AppleInterfaceMenuBarHidingChangedNotification` to trigger an immediate
   `Display.Storage` rebuild.

**mak4-windowserver overview-tiling-status** queries `mak4_overview_call("tiling-status", ...)`
to inspect active reserves, hook hit counts, layout height and Dock inset state.
**mak4-windowserver overview-unload** and **restore** restore the original
imports, code pages and Dock insets synchronously before unloading
`overview-wallpaper.dylib`.

## Validation

- **make test-tiling-reserve AUTO_INSTALL=0**: Verifies reserve parsing,
  ARM64 pattern admission against the local WindowManager binary, inactive
  status formatting and fail-closed rejection outside WindowManager.
- **make test-server-settings AUTO_INSTALL=0**: Checks `overview-tiling`
  setting generation and forwarding.

## Files

- `src/overview/tiling-reserve.c`: WindowManager import redirection,
  `Display.Storage` bottom subtraction, producer-side Dock inset suppression and
  `disableScreenConstraining` enforcement.
- `src/overview/tiling-reserve.h`: Tiling reserve and status interface.
- `src/overview/overview-wallpaper.c`: `tiling` and `tiling-status` runtime call
  dispatch and teardown.
- `src/dock/retire.c`: Dock `WVExpose setDockInfoWithDisplayID:...` suppression
  and restoration.
- `src/panel/server-settings.c`: Top and bottom reserve calculation.
- `src/windowserver.c`: `overview-tiling` and `overview-tiling-status` command
  handling.
- `src/mak4.c`: `no_dock` forwarding and distributed notification refresh.
- `tests/tiling-reserve.c`: Reserve parsing, admission and fail-closed checks.

## See Also

- [Overview Wallpaper](../Library/Overview-Wallpaper.md)
- [Window Drag](Window-Drag.md)
- [Panel](../Overviews/Panel.md)
- [Dock](../Overviews/Dock.md)
