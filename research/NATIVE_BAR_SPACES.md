# Native menu Space lifecycle

## Recovered contracts

Verified SkyLight UUID: `995bcbdd56563d16bfa10ab357c2a13e`.
AppKit UUID: `61f710be91323cc2883d066365fba1ad`.

1. **Menu content sources are distinct from on-screen bar windows.**
   `NSMenuBarDisplayWindow::_ensureReplicantWindows` (`0x184b6b204`) requests
   backing views for its display. Its callback (`0x184b6b304`) creates/reuses
   up to four `NSMenuBarReplicantWindow` objects and applies their frames.
   Those four branches are backing-view variants, not four desktop Spaces.
   `NSMenuBarReplicantWindow::initWithView:` (`0x184b6ae08`) sets collection
   behavior to **4** (Managed), prevents activation, sets window-manager type
   4, and excludes the source from the visible-window list. Its behavior is
   not `CanJoinAllSpaces | FullScreenAuxiliary | Stationary`.

2. **Publication is transactional.** The callback at `0x184402330` takes the
   per-bar and global settings from `NSCGSTransaction`, invokes
   `SLSTransactionSetMenuBars`, then clears the transaction's two settings
   objects. SkyLight's encoder at `0x185f64c90` emits command byte `0x60`.
   The per-bar dictionary decoder (`0x185d5727c`) accepts source window IDs
   for light/dark and inactive light/dark variants, reveal and geometry data.
   Publication is not ordinary `orderFrontRegardless` on a sticky panel.

3. **WindowServer owns an output for each managed menu Space.**
   `rebuild_one_menu_bar` (`0x185cf6a30`) creates a `Menubar` output with
   `WSWindowCreate` at `0x185cf6ba0`, configures its compositor context,
   sets level 24 and native tags, and attaches it through
   `managed_space_add_window` at `0x185cf7314`.
   That helper (`0x185dfc588`) resolves a fullscreen managed Space through
   its `+0x140` menu-space member before adding the window using a
   `WSWindowActionGroup`. This is a WindowServer-internal object contract,
   not an ABI callable with a numeric Space ID from the panel process.
   Source IDs, context, geometry and reveal belong to that output's Space.

4. **Reveal movement is also per managed menu Space.**
   `reposition_one_menu_bar` (`0x185cf94cc`) gets the output from Space
   `+0x60`, reads companion height/maximum offset and the native stationary
   policy, computes travel, and calls `WSWindowMove`. A stationary native
   menu-bar policy is a server decision; it must not be equated with
   `NSWindowCollectionBehaviorStationary` on a client panel.

5. **Status items have their own assignment and clone lifecycle.**
   `PKGSystemStatusBarUpdateSpaceAssignmentAndPositioning` (`0x185e9ce40`)
   runs assignment/cleanup, collects changed Spaces, then repositions/clips
   and updates visibility for those Spaces (`0x185e9d044`).
   `CreateCloneOfWindow` (`0x185e9d284`) creates a level-25
   `SystemStatusItemClone`, obtains a capture surface, captures the source
   content and installs captured content on the clone. The registration
   callback (`0x185e9d130`) links the clone to the original item and target
   Space; it does not move the original NSView into multiple windows.

   **Important qualification:** the recovered caller is
   `PKGTransactionSetSafeApertureSpaceReveal` (`0x185ca8e70`), with reveal,
   existing-clone, display and appearance gates. It clones only on the
   admitted branch, moves the selected windows into the target Space, updates
   selection, assignment and positioning, then rebuilds that Space's bar.
   This does not prove that Apple eagerly clones every status item for every
   desktop, or establish a general transition-start notification for clients.

## Replacement implementation

src/menubar/space-windows.hpp assigns owned windows using UUID-admitted
SLSAddWindowsToSpaces and SLSRemoveWindowsFromSpaces. Persistent outputs target
ordinary desktops and fullscreen wall Spaces. One live status root serves each
item; inactive-desktop copies forward presses and move it to the current target.
Snapshots are not proven identical to native compositor captures for every owner.

Destination-tagged layouts prevent applying another Space's geometry. Output
identities persist across topology updates; transient empty snapshots do not
destroy all windows. Fullscreen outputs start hidden. Native reveal events carry
the wall ID, distinct from parent and content tile. Getters seed state; callbacks
supply fractional progress. See native-presentation.hpp and reveal-state.hpp.

The reveal arithmetic ports float32 companion conversion, FCSEL NaN/tie selection
and FRINTA half-away rounding from reposition_one_menu_bar, 0x185cf9564..0x185cf95b8.
`make test-native-reveal` validates UUID and instruction SHA-256 before comparing
own-process original bytes. This validates arithmetic, not native ownership or
absence of transition flashes. Space gestures and unified Mission Control fade
require installed-panel acceptance.

## How per-desktop menus and the Mission Control fade work (Oct 31, Claude)

Recovered with lldb disassembly on the admitted AppKit/SkyLight builds.

- `-[NSMenuBarPresentationInstance _appendMenuBarSettingsTo:]` builds, per menu-bar
  display window, one dictionary: `kSLMenuBarImageWindowLight/Dark` and
  `kSLMenuBarInactiveImageWindowLight/Dark` (the replicant windows from
  `_replicantWindows:forHostingWindow:`), `kSLMenuBarFirstMenuMaxX` (from
  `frameForViewAtMenuIndex:`), the available status-bar width,
  `_createMenuTitlesArrayForWindow:`, reveal (`isRevealedOnUserSpace:inFullScreen:`).
- `+[NSCGSSpace setMenuBarSettings:globalSettings:]` stores them as
  `NSCGSSpacePerMenuBarSettings` / `NSCGSSpaceGlobalSettings`; the transaction callback
  (AppKit 0x184402330) calls `SLSTransactionSetMenuBars(transaction, perBar, global)`
  (command byte 0x60; decoder `PKGGetPerMenuBarDataFromDictionary` 0x185d5727c).
- WindowServer keeps one `Menubar` output per managed menu Space
  (`rebuild_one_menu_bar`) and composites the front connection's image windows into it.

Consequences:
1. The app renders its titles once; each Space's output shows its own front app's
   images. Switching desktops changes which output is visible; nothing is re-rendered.
   That is why Apple's titles never flash on a switch.
2. The output (backdrop + titles) and the system status items are moved and faded by
   WindowServer's menu-bar machinery in Mission Control; clients do nothing.
3. The bar's height is Display+0xd8 (server-height.hpp), which mak4 already sets.

Apple-exact path for mak4's goals (decision pending with the user): render the KDE
menu titles into the app's own replicant (image) windows instead of separate panel
windows, keep status items in their registered NSStatusBarWindows, and draw the KDE
background/tasks in WindowServer's per-Space output or as a menu-bar companion
(`SLSTransactionSetMenuBarCompanionWindow`, unrecovered). This keeps WindowServer's
per-Space bar as the compositor; WindowServer itself cannot be stopped.

## Mission Control fade and companion windows (Oct 31, Claude)

- Companion windows (`SLSTransactionSetMenuBarCompanionWindow`, server
  `PKGTransactionSetMenuBarCompanionWindow` 0x185ca698c) are accepted only for a tile
  Space (type 5, fullscreen) whose parent is a managed menu space; otherwise WindowServer
  logs "Space ID %lld does not support companion windows". Not a desktop mechanism.
- The fade is `SLSTransactionSetMenuBarSystemOverrideAlpha(alpha, transaction, spaceID)`
  (command 0x24; 0x25 clears). Server `_CGXSetMenuBarSystemOverrideAlpha` (0x185d009d0)
  stores it on the session (+0x19c, space 0 = all) or the managed menu space (+0x98), then
  `update_menu_bar_alpha_on_space` (0x185cfa954) sets `CGXWindow::set_window_list_system_alpha`
  on exactly two things per Space: the Menubar output (space+0x60) and every system status
  item window on that Space (`WalkStatusItemsOnSpace` / `UpdateAlphaOfStatusItemList`).
  The caller is presumably the Dock's Mission Control (not yet confirmed in Dock).
- So a surface fades with the bar only if it is (1) content of the Space's Menubar output
  or (2) a registered system status item window. Separate client panels never are.

Build order agreed with the user (Oct 31): take over WindowServer's bar part.
1. Menus: each app's Global Menu runtime renders the KDE titles into the app's own menu-bar
   image windows (the replicant sources AppKit publishes with SLSTransactionSetMenuBars),
   instead of separate strip windows. Gives per-Space menus with no refresh, and the fade.
   (Today native-title-owner.hpp retires those windows; this reverses that.)
2. Tray: leave status items in their registered NSStatusBarWindows (WindowServer positions
   and fades them); apply KDE slot widths through the item length and Oxygen artwork through
   the owned views, instead of moving views into mak4 host panels.
3. Background and tasks: must become Menubar-output content. Open REA: how the output's
   layers (SLMenuBarBackdropLayer etc.) are fed, and how input in the bar region is routed,
   so KDE background/tasks can be drawn there by the WindowServer runtime without a skin
   over Apple's material (Apple's backdrop is replaced, not covered).

### Step 1 design notes (menus into the image windows)

- `NSMenuBarDisplayWindow` (per display) owns up to four `NSMenuBarReplicantWindow`s
  (light/dark x active/inactive variants), each holding an `_NSMenuBarBackingView`
  (`arrangedSubviews`, `insertArrangedSubview:atIndex:`, `_layoutSubtreeWithOldSize:`) whose
  arranged subviews are `NSMenuBarItemView` (an `NSMenuItemView`) per top-level title.
- Replicant window overrides: nonactivating, `_setWindowTag`, `_wantsAsyncContext`,
  `_windowManagerAware`, excluded from ordering groups and fullscreen transitions.
- Plan: keep these windows (stop retiring them in native-title-owner.hpp) and make the
  item views draw KDE titles (panel font, colours, MenuDelegate 6 pt margins, hover per
  applet-hover) with KDE widths, so `frameForViewAtMenuIndex:` / FirstMenuMaxX and native
  menu tracking follow the KDE layout. Menus start after the task applet: give the backing
  view a leading inset equal to the host's task width (needs a host -> app message, as
  menu-layout does today). Native tracking then opens real NSMenus at the KDE positions.
- Each variant must render its own state (inactive = dimmed text; dark/light from the panel
  colours, since the KDE panel has one scheme). Verify which variant WindowServer shows when.
- After step 1, bar.mm's own strip windows and the per-Space strip placement go away.

### Step 2 REA: how AppKit lays out and draws the titles (Nov 1, Claude; AppKit 14.5)

- `-[NSMenuBarItemView _ensureValidLineCache]` (0x19851d3d8) builds the title line from
  `_applicableTitle` with attributes {font: `_effectiveFont`, color: `NSColor.textColor`}
  into `_cachedLine` / `_cachedLineWidth`. `_effectiveFont` (0x19851e4d8) =
  `_effectiveFontRespectingPreferredParameters:YES`.
- `-[NSMenuBarItemView idealWidth]` (0x19851de84) = ceil(max(_cachedLineWidth, title field
  intrinsicContentSize.width)).
- `-[_NSMenuBarBackingView _layoutSubtreeWithOldSize:]` is empty; positions come from
  `-[NSMenuBarRepresentation _layoutEachTitle:withExtra:withBlock:]` (0x198483640):
  x starts at 20; for title i of width w: frame [x, x+w] (moved past the display aperture
  [ivar+0, ivar+0x10] when it would overlap, i.e. the notch); the block gets the left pad:
  10 for i==0, min(floor(extra/2),10) for i==1, floor(extra/2) otherwise; then
  x += w + (i==0 ? min(extra,20) : extra). `extra` comes from
  `_attemptLayoutWithStatusBarWidth:initialTitleExtra:minTitleExtra:` (shrinks when crowded).
- KDE mapping (MenuDelegate 6+6 margins, adjacent rects): title extra = 12; the Apple menu
  (index 0, `_isAppleMenu`) becomes the task-applet slot: draw nothing, width =
  menuStart - 26 so title 1's frame (x - 6) starts at the panel's menu start.
  Font: hook `_effectiveFontRespectingPreferredParameters:` -> panel font (config fontSize);
  colour: the line cache's textColor -> panel text colour (all four variants).
- Still to recover before coding: `_attemptLayoutWithStatusBarWidth:...` (initial/min extra,
  condensed/reduced font fallbacks), what drawRect: draws besides _cachedLine, how the
  Apple-menu click is routed (the task slot must not open the Apple menu), and the
  selection/highlight drawn by WindowServer's pill layer (user wants applet-style text
  brightening, no box).

## Result: the "KDE inside WindowServer's bar" attempt failed and was removed (Oct 30)

User test of `mak4 bar on` (background replace + KDE titles via NSMenuBarItemView hooks):
- Titles were not KDE and menus were not clickable. kdeDraws=0 / kdeFrames=0 in every app
  except LibreWolf: AppKit's menu-bar item views are not what draws the titles on screen.
  WindowServer draws them itself (SLMenuBarTextLayer / SLMenuBarTextGroupLayer) from the
  title data apps publish (_createMenuTitlesArrayForWindow:); the step-2 premise was wrong.
- Replacing the backdrop contents flashed Apple's bar colour (WindowServer re-sets the
  material through paths the setContents: intercept does not cover). The old `menubar set`
  skin (an extra layer above the backdrop) did not flash.
- The user rejected the direction: it was a worse version of the old injected bar.
All code was removed (kde-titles.hpp, bar.mm menuOutput mode, runtime.cpp replace/pill mode,
`mak4 bar`). The research above stays as reference; do not retry this design.

## Separate-panel work after the failed attempt (Oct 30, Claude)

Per-Space menus without a switch-time update (implemented, untested live):
- No client getter for a Space's front connection (exports: only SLSSpaceSetFrontPSN; the
  managed-space dictionaries carry id64/uuid/type/ManagedSpaceID only). WindowServer sets the
  front connection when an app becomes frontmost on a Space, so the panel host records it on
  activation and Space change (`recordFront`), seeds unvisited Spaces from each Space's topmost
  ordinary window (`seedFronts`; the app WindowServer activates on entering), and broadcasts
  `org.mak4.panel.fronts` ("display:space=pid ..."). bar.mm shows a strip on the current Space
  while its app is active and on any other Space while it is that Space's front app; the host
  sends menu-layout placements to those owners too.

Mission Control fade (REA in progress):
- Status items join the bar's fade through WindowServer's system status bar:
  SLSTransactionSystemStatusBarRegisterSortedWindow -> PKGTransactionSystemStatusBarRegisterSortedWindow
  (0x185ca983c: window id, int, CFString, int, int, float, packed) -> SystemStatusBarRegisterWindow
  (0x185e9d894) + PKGSetNeedsSystemStatusBarFullRebuild. The legacy _XSystemStatusBarRegisterWindow
  returns 0x3ee (unsupported). Registered windows are also positioned by WindowServer
  (sorted/layout index from the right), so registering panel windows would hand their layout to
  WindowServer. Next: recover the positioning (UpdateSpaceAssignmentAndPositioning, layout index,
  preferred position) to see whether a registered window can keep its own frame, and how the
  Dock sets/animates the override alpha (Dock binary).

### Single panel window
- Integrated output now uses one host window per Space. Menus and tray items are live
  CALayerHosts in that window; source windows remain ordered in offscreen with forced
  AppKit occlusion visibility. The host selects the front app's menu locally for each Space.
  remote-surface.hpp carries context descriptors and asynchronous control-port mouse input;
  remote-view.hpp owns the layer hosts. Source apps keep AppKit tracking and actions.
- tests/remote-surface.mm launches a separate owner and verifies hosted pixels change
  after forwarded input, including a release consumed inside a nested tracking loop.
  tests/menubar-status.mm verifies offscreen tray geometry and currentEvent/release routing.
  User acceptance of desktop interaction, popup placement and Space transitions is pending.
- Live census: every app keeps one menu strip window per Space (5 each) and Control Centre
  6-7 tray host windows per Space; the panel host has one window per Space. The user sees these
  as separate layers (and they move separately in Mission Control).
- Probe (/tmp/probe/remote.mm): process A `+[CAContext remoteContextWithOptions:]` with a red
  layer; process B a window with `CALayerHost.contextId = A's contextId` -> B's own window
  capture reads red at the centre. Cross-process layer hosting works for ordinary user processes.
- Plan: one panel window per Space (the host's), containing background, tasks, a CALayerHost for
  the menu strip published by that Space's front app (bar.mm publishes its strip layer through a
  remote CAContext) and CALayerHosts for the tray items published by status.mm (no more host
  panels in Control Centre). Input arrives at the host window and is forwarded to the owner over
  the existing control channels (menu press at index/x; tray down/up). Per-Space front choice
  then happens inside one process (no cross-process show/hide race at a switch).
- Mission Control: one window moves/fades as one object. Exact Apple fade still needs the Dock's
  override-alpha values (WindowServer applies them only to Menubar outputs and registered status
  items); REA the Dock side next.
- Live content probe (research/local/evidence/scratch/remote2.mm): a layer-backed AppKit view
  in a source window. Exporting `view.layer` itself through a new remote CAContext shows
  nothing (the layer belongs to the window's tree). Hosting the source window's own layer
  context (`[view.layer valueForKey:@"context"].contextId`, source window ordered in off-screen)
  updates once and then freezes: AppKit stops displaying a window it considers occluded.
  With `-[NSWindow _setOcclusionStateIsVisible:YES]` on the source window, the host shows
  every redraw (verified green/blue alternation every 0.5 s). Recipe for stage 1 (tray):
  status.mm keeps each item in a source window (off-screen, occlusion forced visible), the
  panel host shows it with CALayerHost(contextId) inside its own window; presses on the host
  slot are forwarded to status.mm, which delivers them to the source window; module popups
  are placed from the host slot frame (boundModule), not the off-screen source frame.

### Mission Control fade: implemented (Oct 31, Claude; untested live)
- Dock (stripped, arm64e slice) imports SLSTransactionSetMenuBarSystemOverrideAlpha,
  SLSTransactionClearMenuBarSystemOverrideAlphas and SLSTransactionSetWindowSystemAlpha; e.g.
  0x10010e8bc clears, 0x10010e908/948 set with values loaded from its animation object (+0x60/+0x64).
- SLSTransactionSetWindowSystemAlpha(transaction, window id, alpha) encodes command 0x0e.
- src/dock/menubar-fade.hpp (in the dock-background runtime, `fade-on|off|status`): replaces the
  Dock's two __auth_got slots (IA-signed, slot-address discriminator) with wrappers that call the
  original, then set the same system alpha on the panel host's exact output windows in the
  same transaction; clear resets them to 1. Host endpoint message 3 supplies window/Space
  pairs. Shared window levels are never used as an ownership test.
- Window registration is prepared before installing the wrappers, then updated by the host
  through `org.mak4.panel.fade` when outputs are built or closed. Animation wrappers perform
  no IPC, window discovery or event-loop pumping while the Dock's transaction is open.
  Clear restores the registered outputs without discarding the registration. Hook functions
  and state have internal linkage so content-hashed runtime generations cannot coalesce them.
- Per-Space windows are now Managed|Stationary|IgnoresCycle so Mission Control leaves them in
  place (membership test still exact).

Import-page mapping contract (live LLDB, Dock arm64e UUID
485B9145-9FF0-3738-B6FD-DC9D9EB50E6C, macOS 14.5 / 23F79): the set-alpha
slot is at __auth_got + 0x2318 (unslid 0x100376318). Its __DATA_CONST page
rejects vm_protect and VM_PROT_COPY with KERN_PROTECTION_FAILURE. An anonymous
page populated with identical bytes, protected read-only, and mach_vm_remap'ed
over the original with VM_FLAGS_FIXED|VM_FLAGS_OVERWRITE succeeds. Live memcmp
returned zero and LLDB reported r-- at the original address; fade-on then passed.
src/dock/import-page.hpp prepares the replacement slot in that copy before the
remap. Other slots retain their exact bytes and original addresses, preserving
their pointer-authentication discriminators. tests/dock-import-page.cpp verifies
read-only protection, neighboring bytes and complete restoration in-process.
