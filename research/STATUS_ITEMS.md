# MAK4-STATUS-ITEMS(7)

## NAME

mak4-status-items - status-item ownership and performance migration

## SYNOPSIS

`mak4 panel on`

`mak4 panel off`

`/opt/homebrew/libexec/mak4/build/panel-items status`

## DESCRIPTION

The goal is a standalone panel whose process owns rendering, layout, animation,
input routing and accessibility for its composition. One panel window per menu
Space contains the background, tasks, Global Menu, tray and clock. Existing
features, app actions, settings and native restoration must remain intact.

The performance target is the least work required by those features: no idle
polling, duplicate rendering, per-frame owner messages, redundant service
queries or native producers for components the panel replaces. A component is
retired when its production and lifecycle stop. Transparency, off-screen
placement, empty native windows and covering native output do not establish
retirement.

The panel currently shares responsibilities with status owners, the Dock and
system services. App-specific models and actions execute in their owner
processes. System services supply state, privacy-protected data and OS actions.
The target is to make panel presentation independent of those processes and
remove unnecessary round trips. Required data/action boundaries remain until
an equivalent panel-owned implementation preserves the feature and its access
rights. Moving arbitrary app code into the panel or stopping general system
services is not a valid substitute.

### Current ownership and target

| Boundary | Current implementation | Required target |
|---|---|---|
| Composition | One panel window per menu Space draws converted items and Global Menu titles | All panel content belongs to that composition; no owner source windows or separate overview blur producer |
| System icons | Panel draws Control Center's six Oxygen items and keyboard layout | Keep rendering, hover and animation in the panel; remove unnecessary owner rendering, watchers and metadata work |
| System state | Panel tracks battery, sound, playing state and keyboard; owner reports Wi-Fi, Bluetooth and expander state | One necessary subscription per state source; move remaining state into the panel where access and equivalent behavior are established |
| Third-party pixels | Converted custom views and plain buttons render IOSurfaces in their owners on change | Change-driven, immutable surfaces with minimal metadata and no redundant rendering or copies |
| Sandboxed owners | Owners refused bootstrap lookup/control registration retain hosted source windows and notification-based slot delivery | Direct capability transport for pixels, input and control; windowless rendering in the panel |
| Geometry and animation | Host reads reveal, moves its windows directly, caches popup geometry and compares source placements before serialization; an owner supplies amount-free wake-ups | Establish a host-only fractional event source, retire hosted sources and reduce owner geometry updates to genuine popup/content needs |
| Status lifecycle | Covered base constructors create no native status window; pre-existing items and uncovered subclasses retain model windows | Logical item identity and inventory independent of native windows and WindowServer registration |
| Global Menu | Host draws titles; owner retains native menu models and closed anchor windows | Windowless anchors and direct actions, retaining menu behavior |
| Mission Control | Dock's native transaction applies the same alpha to panel windows and verified hosted tray sources | Every tray item is part of the panel composition; no separate source membership or owner disappearance step |
| Implementation | Core transport, geometry and state logic are C; Cocoa integration is Objective-C; substantial runtime logic remains in C++/Objective-C++ | C modules with plain headers; Objective-C where Cocoa requires it; existing C++ files reduced to glue |

### Performance priorities

Implementation work prioritizes performance and retirement while preserving the
current feature set. New UI features are not the current priority.

1. **Eliminate sandboxed source windows.** Establish both pixel and control/input
   transport. Access to the pixel service alone is insufficient: the owner also
   needs a working return path. Validate the smallest own-process sandbox fixture
   before production use. Preserve the hosted item until the windowless path can
   publish and receive its required layout/input. Remove distributed layout
   notifications and source-window composition once coverage is complete.
2. **Retire pre-existing status model windows.** Cover every admitted AppKit
   window reader, subclass initialization, discovery, replication and restoration.
   Replace window-based identity with stable logical identity without changing
   Apple's saved order, visibility or actions.
3. **Remove redundant IPC and service work.** Keep layout, animation and unchanged
   state entirely in the panel. Separate content metadata, cell size, popup
   anchors and visibility so a panel move does not trigger owner layout/rendering
   or republish unchanged data. Coalesce state bursts, keep only one required
   subscription/read in flight, and retain caches until their inputs change.
4. **Retire Global Menu anchor windows.** Answer frame/conversion/popup queries
   from the host's slot without a native model window or additional compositor
   producer. Preserve native models, tracking, actions and cancellation.
5. **Remove the interim implementation.** Delete hosted input windows,
   layer-context publication and tray source geometry protocols
   after their replacements cover every required owner. Move touched logic out
   of status.mm, panel-host.mm, remote-view.hpp and icons.cpp into C/Objective-C
   modules rather than extending those implementations.
6. **Verify layout and measure the complete result.** Use Plasma 6.8.2 code for
   every geometry value, including panel containment margins around the tray.
   The plasma-desktop 6.8.2 source is installed under research/local/plasma-6.8.2.
   Compare installed CPU, memory, wakeups, rendering and end-to-end
   interaction latency with Apple's bar in equivalent states. Absolute maximum
   performance is a target, not an established measurement.

Use compact storage only where bounds are established. Native window IDs are
32-bit; logical item identities are 64-bit and must not be narrowed. Prefer
eliminating windows, allocations, work and messages before tuning scalar sizes.
Do not trade overflow safety, identity integrity or equivalent behavior for a
smaller type.

### Hot-path worklist

The implementation order is reveal/layout, panel raster memory, WindowServer
hooks, status rendering, then task/model and snapshot work. These are performance
changes with the existing feature set retained.

| Path | Current implementation | Remaining work |
|---|---|---|
| Fullscreen reveal | The owner callback only signals owner/Space identity. It performs no topology query, geometry gate, model-window layout or menu JSON publication. A retained endpoint and reusable binary buffer serve the common path; restricted delivery falls back to an amount-free notice. The host reads SLSGetSpaceMenuBarReveal and compares actual frame/visibility before movement or anchor publication, without a full measure. | Validate an independent fractional event source in the host before removing the coordinated owner callback. A probe finding no callbacks does not establish that no reliable notification exists. Owner popup anchors still follow changed point geometry. |
| Composition/layout | Popup edge/spacing are computed once per window from its resolved surface. Active panels and tray identifiers are cached; tray views use an index. Source placements compare typed fields before rect strings or JSON. Failed sends remain uncommitted, owner churn prunes cache entries, and canceled publication cannot repopulate them. | Reduce transient placement dictionaries/boxing and remove source-window/frame protocols after their replacements cover all owners. |
| Panel raster memory | raster-cache.c bounds panel cache ownership to 64 MiB/64 entries and WindowServer to 8 MiB/eight entries. Panel blur masks use exact repeated-column compaction and NSVisualEffectView capInsets; nonuniform masks fall back intact. Frame artwork and preparation of every pose remain full-width. | Compact translucent/opaque frames in both consumers, preserving exact border/mask semantics; retain necessary endpoint/in-flight poses. Measure physical/dirty memory and rendering cost. A single contentsCenter is not admitted for the current nonuniform frame. |
| WindowServer root discovery and hooks | runtime.cpp scans all CAContexts and layer trees on reattachment and materializes layer names; the global setName: hook inspects named mutations. | Retain discovered roots and use consistency checks; rediscover on topology change or failed validation. Use native string equality and a cheap common-path gate. Establish the actual root-depth bound before reducing it. Keep CG/SLS client display calls out of WindowServer. |
| Status rendering | Dirty renders allocate and clear a surface/context, then compare complete pixels to suppress unchanged publication. Published IOSurfaces remain immutable; owner and host references share backing storage. | Reduce allocation/clear/comparison work while preserving immutable in-flight frames. Surface reuse needs an explicit receiver/queue lifetime contract; an unchecked hash cannot replace exact equality. Measure dirty-region approaches against these small cells. |
| Legacy desktop copies | No mak4 desktop capture/copy producer or per-item copy registry remains. Hosted sources retain their live view/context path. | Retire the remaining hosted source windows and contexts when windowless coverage is complete. |
| Task model and artwork | Activation-only events update selection records without application enumeration or deep comparison. Structural events and unknown/replaced PID identities retain full reconciliation. Theme prefixes/margins are resolved once; integer prefix identities key a 32-image LRU. Buttons retain normal/hover images and skip image requests for unchanged theme/state/size/scale/direction. Rendering and artwork are unchanged. | Preserve event coverage and failure recovery. |
| Preview/clock metrics | Intrinsic size and layout both evaluate metrics; height changes can rebuild clock drawing. Clock accessibility text is cached by its date/time inputs, and task-button arrays are cached per item revision. | Cache resolved geometry/metrics and invalidate from the relevant size, configuration, font, locale and content setters. Check other owner-churn retention. |
| Window snapshots | Native frame discovery, source validation and coverage have separate snapshots; source validation already reuses unchanged membership. | Share compatible snapshots per event batch or query exact IDs. Preserve off-screen discovery and ownership validation: OnScreenOnly is not valid for every caller. Keep coverage invalidation separate from reveal-only movement. |

The existing status-owner removal path erases `_statusSent`. Placement-port
snapshots are pruned from the set of currently published owners. No performance
claim should count those entries as an unbounded cache without checking their
current cleanup paths.

Raster byte measurements and the compact-artwork boundary are in
[panel rasters](PANEL_RASTERS.md).

### Registration

Converted items are unregistered from WindowServer's status bar through
status-registration.m. Showing one again cannot register it while converted;
unhosting restores registration when the item is visible.

Main-thread base NSStatusItem instances created while the runtime is active use
status-lifecycle.m. On the admitted AppKit build, construction suppresses the
native status window and replaces wake, replication and metrics handling.
AppKit retains ownership of the item, button/custom view, menu, target/action
and visibility preference. Such an item has neither `_fWindow` nor `_cgsItem`.
Its monotonic 64-bit identity is outside the native window-ID range.

Pre-existing items and uncovered subclasses still retain native model windows.
Those windows are not on-screen tray producers for converted items, but their
existence, window-dependent readers and discovery remain retirement work.
Owner discovery combines logical inventory with native layer-25 window owners
and WindowServer registration notifications. It must become independent of
those native windows.

Restoration allocates the required native windows before moving views. Failed
allocation retains working windowless models and hooks for retry; partial
attachment rolls back. AppKit's manually managed object ivars use
object_setIvarWithStrongDefault. Later method wrappers retain their predecessor
across unhook/rehook. Weak item references avoid retaining released app items.

### Rendering and transport

An owner's runtime detaches supported content into a windowless hierarchy.
The owner retains its original parent, constraints, appearance and classes for
restoration. Dirty content schedules one coalesced pass. Only dirty items render;
an unchanged rendering sends no frame. Dirty state is separate from pending
layout scheduling so a failed render can recover on a later content change.

status-pixels.c owns IOSurface allocation, locks, comparison and Mach transport.
An IOSurface send right carries immutable pixels; the queued message retains the
surface until receipt. The receiver validates the kernel audit token's UID and
uses its PID for owner identity. Each owner/item pair addresses one cached frame.
Late frames for retired items are rejected. Queue pressure uses a receiver-ready
retry handshake; failed sends release temporary rights and add no polling timer.

A pixel delivery updates only the item's layer contents. It does not require a
panel layout or a backdrop redraw. The receiver's dispatch source owns receive
right cleanup through its cancel handler. Owner exit removes metadata, frames,
process records and watches. Watch tokens and process birth-time checks reject
stale callbacks and recycled-PID injection completions.

A sandboxed owner with `restricted=1` retains the hosted path. The host sends
slots through `org.mak4.panel.source-layout`, naming the owner's runtime port.
The owner window draws at that slot and receives native input. This path needs
replacement; its working output remains until an admitted windowless path
succeeds. A restarted publisher receives its layout again.

### Plain status buttons

A plain NSStatusBarButton uses its wrapper as a windowless root. AppKit's width
constraint still follows title/image/length changes; a required height and the
status appearance preserve rendering. The owner centres the button on whole
device pixels inside the host's cell. The root's own origin stays zero.

The runtime judges forwarded presses using the button's sendActionOn: mask,
delivers its action with the event current, and respects disabled state.
Icon.active pixels indicate hover, press and menu tracking. The C highlight
implementation uses a byte lookup table. Native menu selection artwork is not
part of the replacement rendering.

Custom views with supported rendering/input are converted through the same
transport. SwiftUI/NSHostingView-dependent content retains the hosted path
until equivalent rendering, input and lifecycle are covered.

### Geometry, input and popups

tray-grid.c lays out all owners as one Plasma 6.8.2 system tray, with a separate
Control Centre expander column. Geometry and Qt rounding are specified in
[tray geometry](TRAY.md#kde-geometry). tray-layout.m caches the cells until its
inputs change. Current cells use the full panel thickness; panel containment
margins must follow plasma-desktop 6.8.2 containments/panel/main.qml:
getMargins uses the selected panel SVG's fixed margins, bounded by
spacingAtMinSize, unless the applet has CanFillArea. Port that containment
contract, including margin-area selection, before changing the tray thickness.

Each raster placement carries the full cell, including for an unshown slot.
The owner keeps its content width and offsets input and popup anchoring by the
drawn origin. Malformed cells leave the last valid cell intact. A surface of a
different size is centred unscaled. Unchanged pixels are not republished merely
because the slot moves.

Press, release, hover and scroll events retain their timestamps. The owner
handles its own target/action, custom input, menu tracking and popovers.
Control Center module placement uses popup-place.c and the host's popup edge.
A deferred anchor object answers window/frame/conversion queries without
ordering a WindowServer window in. No shown slot means no popover presentation.
The remaining slot messages and native model-window readers are covered by the
performance priorities above.

### Ordering

Apple's saved positions determine item order. On the admitted AppKit build,
mak4_status_preferred_position reads -[NSStatusItem _preferredPosition]: the
saved distance from the trailing edge, or no saved position. Owners publish the
position and the item's creation sequence. status-order.c sorts saved positions
nearest the clock first, then unsaved items oldest first across all owners.
Native window frames do not determine order.

Drag reordering with saved positions and drag removal remain compatibility
work. They must not disturb existing preferences while retirement/performance
work proceeds; feature expansion is not scheduled ahead of that work.

### Accessibility

Converted slots expose labelled accessibility buttons in the panel. Labels
come from the owner's accessibility label, button title, tooltip or process
name. Disabled controls and custom views with neither a menu nor an
accessibility press implementation report an unavailable action. Label/action
exceptions are contained; subsequent updates can recover.

tray-accessibility.m exposes attached, visible, nonempty, labelled slots on the
active Space. A press sends the opaque identity to the published runtime port.
The owner checks panel mode, live raster identity, visibility and slot placement,
then presents its menu or invokes its action. Plain buttons send target/action
directly; their AppKit accessibility press refuses a windowless button.
Delivery is asynchronous and is not replayed on failure. Removed items and
retired runtimes reject stale requests. Hosted sources retain their native path.
Rich custom accessibility, explicit keyboard traversal and VoiceOver acceptance
remain compatibility work.

### System icons from state

The panel draws battery, sound, playing state and keyboard from its own state
subscriptions. It draws Wi-Fi, Bluetooth and the expander from owner-reported
icon metadata. A panel-drawn item tells its owner to stop pixel rendering;
state subscriptions also stop there where the panel replaces them. Input and
module presentation remain owner actions.

tray-applets.c caches each rendered cell by icon, label, size, scale, hover and
colour. tray-art.c caches Oxygen artwork and Icon.active variants. Battery
notifications coalesce; CoreAudio queries only changed properties; keyboard
updates follow input-source notifications; MediaRemote allows at most one read
in flight. tray-expander.m runs its turn/cross-fade in the panel's layer tree.

### Mission Control

The Dock's native override-alpha transaction sets panel alpha with the exact
native animation value. Hosted tray windows join that same transaction through
fade-sources.m. A source must have a real 32-bit window ID and context, belong
to its declaring PID in the WindowServer snapshot, and not be rasterized.
Unrelated windows and conflicting declarations are excluded.

Membership validation runs only when declared source identities change or a
failed snapshot needs retry on a later metadata event. Pixel/geometry changes
with the same identities reuse the accepted set. Snapshot failure preserves
known surviving sources, removes withdrawn identities and admits no new ones.
Source publication, removal, panel topology and active-Space changes update the
Dock's registry. Unchanged source identities require no registry message. The animation
wrapper performs no IPC, window discovery, owner rendering or run-loop pumping.

This synchronization preserves existing hosted applets during migration. The
remaining target is to remove those windows entirely by making their pixels
part of the panel composition.

### Stages

The stage numbers identify implementation boundaries, not a chronological log.
Each runtime change requires focused checks, `make test AUTO_INSTALL=0`,
installation, installed off/on verification and a focused commit.

| Stage | Current coverage | Remaining work |
|---|---|---|
| 1: contracts | Exact-build AppKit/Control Center contracts and own-process fixtures | Admit additional private contracts before using them |
| 2: pixels | Mach IOSurface transport, immutable frames, unchanged suppression and send-failure cleanup | Sandboxed pixel and control/input capability transport |
| 3: owned rendering | Oxygen views require no source panel; system applets are drawn by the host | Remove any redundant conversion-time rendering and owner publication |
| 4: input | Forwarded input, actions, native menus and popup slot anchoring | Remove unnecessary messages without changing event semantics |
| 5: third-party content | Custom views and plain buttons convert | Cover SwiftUI-dependent content and sandboxed owners |
| 6: modules | Control Center module placement and switching use the slot | Preserve behavior while removing native anchor dependencies |
| 7: lifecycle | Covered base constructors are windowless; converted registrations are retired | Pre-existing windows, subclasses, discovery, replication and exact restoration |
| 8: compatibility | Saved order, visibility APIs and basic accessibility | Drag reorder/removal, richer accessibility and keyboard acceptance; preserve current behavior during performance work |
| 9: Global Menu | Titles drawn by host; owner models/actions retained | Retire model/anchor windows and redundant layout IPC |
| 10: system state | Six Control Center icons and keyboard drawn by host | Consolidate necessary state/action boundaries and remove redundant owner work |
| 11: cleanup | Hosted windows and legacy geometry/context paths remain | Delete them after coverage; finish the C migration of affected runtime logic |

### Verification

- `make test-fade-sources`: exact source ownership, raster exclusion, duplicate
  and malformed metadata, unchanged membership without another snapshot,
  snapshot failure/recovery, removal and replacement.
- `make test-remote-surface`: separate-process source admission and exact native
  transaction alpha forwarding without IPC inside the animation hook.
- `make test-panel-fade`: installed Mission Control fade and restoration.
- `make test-status-pixels`, `test-status-drawing`, `test-status-created`,
  `test-status-lifecycle`, `test-status-registration`, `test-icon-owner`:
  surface lifetime, unchanged/failed rendering, input, windowless construction,
  registration, removal and native restoration.
- `make test-status-order`, `test-tray-grid`, `test-tray-accessibility` and the
  `test-tray-*` state/rendering fixtures: saved order, KDE cells, accessibility
  recovery, change-driven state and cached drawing.
- Installed inspection: window lists, owner render/publish counters, pixel
  rejects, quiet CPU/wakeups/memory, fullscreen reveal, Space switches, Mission
  Control, popup placement, owner restart and `panel off` restoration. Compare
  equivalent configurations; isolated layout timing is not end-to-end latency.

Failure ownership and recovery contracts are in
[runtime failures](RUNTIME_FAILURES.md). Visual acceptance and VoiceOver
acceptance remain separate from fixture and transaction validation.

## FILES

`src/menubar/status-pixels.c`, `status-contract.c`, `status-order.c`,
`status-lifecycle.m`, `status-registration.m`, `status-view.m`, `status-views.m`,
`status-accessibility.m` - owner model, rendering, transport and compatibility.

`src/panel/tray-grid.c`, `tray-layout.m`, `tray-applets.c`, `tray-art.c`,
`tray-battery.c`, `tray-sound.c`, `tray-playing.c`, `tray-keyboard.c`,
`tray-expander.m`, `tray-accessibility.m`, `fade-sources.m` - panel composition,
state and hosted-source transition handling.

`src/menubar/menu-notice.c`, `menu-signal.c`, `src/panel/source-layout.m`,
`src/panel/composition-cache.m` - amount-free reveal wake-ups, notice compatibility,
typed placement delivery/cleanup, indexed children and cached popup geometry.

`research/local/decompiled`, `research/local/status-item-rea`,
`research/local/plasma-6.8.2` - exact-build REA and KDE source inputs. Private
AppKit contracts target UUID `61f710be91323cc2883d066365fba1ad`; Control Center
contracts target UUID `222bb8872e443d95bed581f8c80d8805`. Recovered encodings,
entry words and own-process admission checks remain required before use.

## SEE ALSO

[Tray](TRAY.md), [architecture](NOTES.md),
[native ownership](MENU_BAR_RETIREMENT.md), [Space lifecycle](NATIVE_BAR_SPACES.md),
[native analysis](REA.md), [checklist](../PANEL_CHECKLIST.md).
