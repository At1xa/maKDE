# status-swiftui-probe(8)

Check SwiftUI status models without server windows.

## Synopsis

**make probe-status-swiftui-model**

**make probe-status-swiftui-state**

**make probe-status-swiftui-popup**

**make probe-status-swiftui-input**

**make probe-status-swiftui-lifecycle**

**make probe-status-swiftui-runtime**

**make probe-status-swiftui-accessibility**

**make probe-status-swiftui-late-accessibility**

**make probe-status-swiftui-extended**

**make probe-status-swiftui-fullscreen**

**make probe-status-swiftui-display**

**make probe-status-swiftui-scale**

**make probe-status-swiftui-repaint**

**make probe-status-swiftui-topology**

## Description

The original backing probes run `scripts/custom-status-probe.swift` with the C backing probe
injected into that fixture alone.
For those backing probes, native placement must be active: stop the installed
panel before running and
restore its prior state afterward.
The fixture's synchronous setup has an explicit autorelease-pool boundary
so temporary backing references drain.
The closed rehosting panel also gives up its server backing.

- **probe-status-swiftui-model**: Checks zero own-process layer-25 windows during retirement and detached
  hosting-view rendering under wake and replication pressure.
  Restores the same window model and hosting view with a fresh server ID.

- **probe-status-swiftui-state**: Keeps the hosting view attached to its original window model without server
  backing while the fixture changes its observed state.
  Checks zero own-process layer-25 windows, changed fitting width and changed
  raster contents before restoration.
  Restores both original window models before the fixture's popup checks.
  The fixture must then pass its existing anchoring, movement and restoration
  checks too.

- **probe-status-swiftui-popup**: Keeps both source windows retired through the fixture's first popup.
  The unbacked model reports logical visibility so SwiftUI presents the popup.
  Checks that the real popup's parent is that model and that neither native
  registration nor source backing returns.
  The source census excludes only the window obtained from that popup.

- **probe-status-swiftui-input**: Forwards a mouse press and release directly to the hosting view while both
  source windows remain retired.
  Requires the button's action to open the popup before the fixture sets its
  presentation binding.
  Restores native backing before the subsequent movement and restoration checks.

- **probe-status-swiftui-lifecycle**: Uses the production C lifecycle to retire and restore the fixture's item.
  Keeps live hosting-view constraints through state mutation and requires the
  updated fitting width to survive native restoration.

### Runtime probes

- **probe-status-swiftui-runtime**: Loads the status runtime and receives its actual IOSurface publications.
  Requires a changed frame after observed state changes, before manual drawing
  or input can mask a stale renderer.
  Sends mouse input through `remote-input` and checks popup presentation
  without source backing.

  Moves the slot by -250,-300 points and opens a second popup at the new
  anchor before native restoration.
  Checks zero source backings at each popup and after movement.
  Changes slot scale from 1 to 2 and back before the second popup.
  Requires 160 by 96 and 80 by 48 pixel publications with unchanged logical
  identity, no source backing and no native registration.
  Waits for the second popup's dismissal before restoring the same native
  model and view parent.

- **probe-status-swiftui-accessibility**: Uses a separate public AX client to enable the fixture's accessibility tree.
  Checks the actual button label and enabled state from runtime metadata.
  Invokes `remote-ax` before and after slot movement, requires two anchored
  popups without native source backing, and checks native restoration.
  The requester must already have accessibility access; the probe changes no
  permissions and requests no permission prompt.

- **probe-status-swiftui-late-accessibility**: Runs the accessibility probe with the first external AX request delayed
  until source retirement. Scale, movement, popup and native restoration checks
  remain active.

### Extended fixture

- **probe-status-swiftui-extended**: Creates two SwiftUI buttons and a toggle after loading the status runtime.
  A separate C AX requester enables SwiftUI accessibility without changing
  saved settings or starting VoiceOver. Each control must activate through
  its own forwarded identifier; Tab and Space must navigate the buttons.

  Moves the slot, changes its pixel scale and posts an own-process active-Space
  notification. The model must retain the assigned geometry through AppKit's
  deferred layout. Extended mouse, drag, motion and two-axis scroll callbacks
  must arrive afterward. Two retirement and restoration cycles preserve
  the same window model and restore the native layout implementation.

  The fixture uses an isolated pixel receiver and does not change the user's
  desktops, displays or saved accessibility settings.

### Live fullscreen fixture

- **probe-status-swiftui-fullscreen**: Requires the installed panel. Creates a new fullscreen Space using only
  the fixture's window, then returns to the original desktop. The C census
  requires the installed panel on the exact active Space, no native menu-bar
  outputs and no fixture status-source windows at either stage.

  The SwiftUI hosting view must retain its unbacked model, clear native
  registration fields, assigned geometry and a working forwarded button
  action after both transitions. Native model restoration and a second
  retirement cycle then run as in the extended fixture.

  The probe closes its window and restores the original Space and foreground
  application on success or a failed live assertion. The probe changes no display
  modes or saved settings and leaves the user's other windows alone.

### Live display fixture

- **probe-status-swiftui-display**: Loads the installed runtime and keeps the retired SwiftUI item alive while
  the main display changes resolution and returns to its original mode.
  Both stages check the unbacked model, clear registration, assigned slot
  geometry and a forwarded control action. The census requires the installed
  panel on the active Space, zero native menu outputs and zero fixture sources.

  The C [display probe](display-mode-probe.8) preserves application
  window frames and verifies display-mode restoration. A fixture-owned window
  changes size on display restoration to exercise the frame-restoration path.
  The fixture also checks
  the original display frame and foreground application before native model
  restoration. Accessibility access must already be available.

- **probe-status-swiftui-scale**: Runs the live display fixture with a required backing-scale change.
  Slot publication uses the actual screen scale. The C receiver records the
  newest frame's dimensions. Required sizes are 110 by 48 pixels at 1x and
  220 by 96 at 2x.

  Native registration and source
  backing must stay retired at both scales. Transparent frames are rejected.

  An unchanged-scale transition may reuse an existing frame.

- **probe-status-swiftui-repaint**: Requires visible button text and a new pixel publication after a SwiftUI
  accessibility action, both before and after keyboard navigation. Layer-updating
  views with children use AppKit's bitmap cache to capture native drawing
  subviews that are absent from the layer tree. Leaf layer views keep direct
  layer capture. The diagnostic changes no displays.

  **make test-status-bitmap** checks bitmap-capture orientation for flipped
  and unflipped views at 1x, 1.5x and 2x. The cache's actual pixel dimensions must
  match the panel request independently of the source window's scale.
  The test also checks premultiplied translucent content, transparent margins,
  empty redraws, unchanged pixels, bitmap reuse and exception recovery.

  Matching-size captures reuse one cleared bitmap; retirement and exceptions
  release that bitmap. Switching to direct rendering also releases the cache. A deferred window
  supplies view ownership without server backing.

`inputToPopupMs` measures event forwarding through the return of popup presentation.
The measurement excludes completion of the native popup animation.

The native routines, instruction hashes and build admission are documented in
[status-lifecycle(9)](status-lifecycle.9).

## Environment

- **MAK4_SWIFT_STATUS_STATE**: **attached** selects the state probe with an unbacked model.
  **detached** tests the same state mutation with no window object attached.
  The detached diagnostic exits nonzero when the view fails to reflect the
  state change.

- **MAK4_SWIFT_STATUS_POPUP**: A nonempty value selects the popup probe.

- **MAK4_SWIFT_STATUS_INPUT**: A nonempty value selects the input and popup probe.

- **MAK4_SWIFT_STATUS_LIFECYCLE**: A nonempty value selects the production lifecycle for the input probe.

- **MAK4_SWIFT_STATUS_RUNTIME**: Path to the status runtime dylib; selects the complete rendering and input
  path. The runtime make target sets this path to the local test dylib.

- **MAK4_SWIFT_STATUS_AX**: A nonempty value selects accessibility activation in the runtime probe.

- **MAK4_SWIFT_STATUS_LATE_AX**: A nonempty value delays the external AX request until the fixture confirms
  zero native status windows after retirement. Use with the accessibility
  target. The input check waits at most two seconds for enabled button metadata
  before invoking the action. Slot movement and restoration checks remain active.

- **MAK4_SWIFTUI_PIXEL_DUMP**: Optional existing directory for received fixture IOSurfaces, encoded as PNG
  files named by publication sequence. The C receiver saves pixels while holding
  the surface read lock. Captures contain only the fixture's own status content.

## Files

- `build/probe/status-model-rebuild/swift.txt`: Backing, state and restoration results, including state-update timing.

- `build/probe/status-model-rebuild/swift-fixture.json`: The fixture's popup, movement and restoration results.

## Exit Status

Zero means the selected probe and the fixture both passed.
Nonzero means an assertion, fixture check, load or child process failed.

## See Also

- [status-items(7)](status-items.7)

## Caveats

The probes cover their own fixtures.
The original accessibility probe covers one button. The extended fixture
covers multiple controls and extended input callbacks, but does not run
VoiceOver or prove a complete forwarded accessibility hierarchy.

The original runtime probe covers moved slots and scale publications.
The live fullscreen fixture covers creation of a fullscreen Space and its
desktop return. The live display fixture covers a main-display resolution
round trip. The live scale fixture covers a 2x-to-1x round trip. The topology
fixture covers virtual display connection and disconnection via
`CGVirtualDisplay`. Tiled Spaces remain unproved.

The state probe restores native backing before popup checks; popup and input
probes restore backing before movement checks.
