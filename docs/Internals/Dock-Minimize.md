Animate windows toward replacement panel icons.

When a user minimizes a window while Dock is retired, this patch redirects the
animation to the matching panel task icon.
If no panel icon exists, the animation disables instead of flying to the old
Dock edge.

The panel publishes painted task-icon rectangles keyed by Process Serial
Number. Coordinates use WindowServer's top-left origin.
The transition selects the display with greatest source-window overlap.
A missing panel target disables the animation instead of using the old Dock
position.

`src/dock/minimize-target.c` supplies a native rectangle object containing the
selected panel icon. During `DOCKWindowTile updateTransition`, the replacement
rectangle supplies the destination. The original native rectangle is restored
after the call. `_iconRect` remains the source-window crop in normalized icon
units, separate from the screen destination.
The native window warp and completion path animate the window.

Target selection queries window geometry once per transition.
A retained snapshot of active transitions changes only at entry and completion.
Per-frame service performs no target IPC or target allocation.
Completion releases the target and active-set membership.

### Frame production

The replacement `DockBar updateWithContext:showDockWindow:transaction:`
processes queued system events and active window transitions.
The native strip frame producer, layout and floor drawing do not run through
this entry. The output-window flag stays false.
The surrounding native transaction machinery remains available to window
services.

With no queued event and no active window transition, the frame gate skips
native frame production. The native app-launch counter does not describe
window-animation work and cannot select this service path.
Restoration reinstalls the original frame and transition methods.
General system services and WindowServer remain running.

### Admitted native contract

Dock on macOS 27.2.1, build 26B131, has arm64e UUID
`C53975B1-2956-3ED4-B699-D4CE2E6A602C`.
Installation checks complete selector encodings and named ivar layouts before
changing methods.

- `DOCKWindowTile updateTransition`, `0x100025bc4`: Maps the normalized source crop into the animated rectangle and applies
  the window warp. The replacement supplies the rectangle for this call.

- `DockBar updateWithContext:showDockWindow:transaction:`, `0x10007549c`: Native strip producer, replaced by event and window-transition service.

- `DockBar accessingLockedEventQueue:`, `0x1001bbf80`: Invokes a block synchronously under the native queue lock.

- `DockEventQueue performWithContext:`, `0x10006d9fc`: Preserves system-event handling with the original frame context.

Exact-build assembly and bounded REA records are in
`build/probe/minimize-transition-contract.json`,
`build/probe/dock-event-access-contract.json` and
`build/probe/dock-frame-producer-contract.json`.

## Verification

- **make test-minimize-target AUTO_INSTALL=0**: Checks rectangle-source replacement, preservation of the normalized source
  crop, display selection, missing-target behavior, snapshots and restoration.

- **make test-dock-frame-service AUTO_INSTALL=0**: Checks that queued events and active transitions run while the original
  strip producer remains uncalled. Idle frames are skipped and restoration
  reinstalls the producer.

- **make test-minimize-latency-live AUTO_INSTALL=0**: Runs six cycles for an app launched during retirement and six for an app
  with a native tile before retirement. Measures actual window disappearance,
  rejects instant disappearance and checks consistent completion timing.
  Restores Dock retirement, the foreground app and disposable window state.

- **make test-dock-minimize-live AUTO_INSTALL=0**: Checks AppKit minimized state, WindowServer onscreen state and restored
  button visibility.

- **make build/finder-animation-probe AUTO_INSTALL=0**: Builds the live Finder check. The probe opens a disposable empty folder,
  minimizes and restores the window, then closes the window and restores foreground.

- **make test-dock-retirement-live AUTO_INSTALL=0**: Checks Dock strip retirement through fullscreen transitions.

Exact-build assembly and pseudocode are in
`build/probe/minimize-latency-rea` and the admitted Dock analysis.

## Files

- `src/dock/minimize-target.c`: Native animation target adapter and target registry.

- `src/panel/minimize-targets.c`: Painted task-icon geometry and publication.

- `scripts/minimize-latency`: Live fixture orchestration in LuaJIT.

## See Also

- [Dock](../Overviews/Dock.md)
- [Window Buttons](../Overviews/Window-Buttons.md)
- [Research](../Overviews/Research.md)
