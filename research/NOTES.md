# Implementation reference

Target: macOS 14.5 (23F79), Apple silicon. Runtime hooks and private ABI checks
are specific to the tested system. See [REA.md](REA.md) for native analysis.

## Cache and backups

`src/iconcache.hpp` resolves IconServices bitmap variants through `ISIcon` and
`ISIconCache findStoreUnitForIcon:descriptor:UUID:validationToken:`. Store files
are `/Library/Caches/com.apple.iconservices.store/UUID.isdata`: a 36-byte v5 header
and premultiplied RGBA8 pixels. Variants depend on appearance, selection,
background style, point size and scale. Content-addressed files can be shared.

The root writer validates filenames, metadata, file types, bounds and checksums.
Backups retain originals and replacements with repository-relative paths where
applicable. Restore and verification use these manifests. Unchanged replacement
pixels and validated original backups are reused. New IconServices variants
require `update`; preserve backup directories.

## Folder previews

`src/preview.hpp` owns the picking and drawing algorithm shared by the CLI and
Finder. It skips hidden entries, symlinks, empty files and failed thumbnails;
up to four pictures use a 2×2 layout with width/85 frames, shadows and path-seeded
tilt. Ordinary icons fill spare tiles. ImageIO handles images; Quick Look and
ffmpeg cover other previewable formats. Thumbnails use a disk cache.

Finder's runtime returns a dynamic `ISImageBagIcon` subclass for ordinary folders
from the IconServices factory. Descriptor requests return cached image-bag sizes;
missing sizes are rendered by four background workers. Coalesced
`reloadIconsInView` calls refresh Finder. Directory FSEvents invalidate known
previews using directory and source-file metadata. Custom/special folders and
packages keep their own artwork. Initial load occurs at Finder launch via LLDB.

## Native loading and control

`src/inject/main.cpp` and `bootstrap.S` implement task access, an arm64e Mach
bootstrap, a proper pthread for `dlopen`, authenticated pointers, scoped sandbox
read extensions and worker-exit checking. Libraries are copied under content
hashes. Unconfirmed worker exit retains mappings; loaded code is not unmapped
while potentially in use.

Dock runtimes use `src/dock/port.hpp`. Menu title/bar/status runtimes use
`src/menubar/control-port.hpp`, named by runtime filename and owner PID.
Requests execute on the main run loop. An uncertain delivery is not replayed.
WindowServer uses an event-driven vnode channel. The shared menu controller
tracks loaded paths against process birth time and observes launches when watching.

## Oxygen panels and Dock

The existing injected Dock and bar are the accepted visual reference.
Replacement surfaces require exact KDE 6 Oxygen rendering, including its
transparency and screen-contact border rules. No custom replacement design
is approved.

`src/dock/frame.hpp` implements Oxygen FrameSvg composition from exported
`assets/oxygen-panel/pieces.tsv` and PNG pieces. Draw the center, apply its mask,
then paint enabled borders. Solid mask centers use fills. Border flags are
Top=1, Bottom=2, Left=4, Right=8; corners require both adjacent borders.

The native menu-bar runtime uses the north frame with its bottom border only.
It inserts a cached layer above `SLMenuBarBackdropLayer` and below native titles
and status items. Layer/display events handle reattachment, dimensions and
scale. Scoped layer setters repair removed/reordered panel children and adopt a
replacement native backdrop while restoring the retired layer’s class/material.
These repairs retain cached artwork and keep the panel below native foreground
text. The desktop-facing single separator is the preferred attached-bar style.

The Dock runtime themes `Dock.FloorLayer`. Nine-slice resizing handles animation;
a resettable 150 ms settle timer produces the exact final render. Display scale
is cached until reconfiguration. Finder's tile is found through Dock transactions
and `tileForIdentifer:`. Replacement imagery follows tile image changes.
`DOCKTrashTile changeState:` selects empty/full Oxygen artwork.

## Window buttons

`src/buttons/runtime.cpp` hooks `_NSThemeWidgetCell updateLayerWithFrame:inView:`
and draws Oxygen assets from `assets/oxygen-buttons`. Per-button tracking areas
provide individual hover states. Native macOS apps use the configured reversed
color assignment. The controller supplies scoped extensions to sandboxed owners
and an event-driven launch watcher. Runtime replacement restores prior hooks and
uses one model/asset path per owner.

## Menu replacement

`bar.mm` renders an independent app-menu panel from original NSMenuItems.
Cached CoreText lines share a model across displays. Native NSMenu tracking
retains validation, actions and submenus. Scoped tracking hooks implement root
mouse/arrow switching. Accessibility elements preserve item identity and expose
press/cancel. Nested tracking defers host disposal and cancels safely on restore.

`status.mm` moves each supported owner's native root into its own host panel.
Standard buttons retain actions through a scoped subclass; custom views keep
native classes/events. Root geometry changes and native window notifications
schedule coalesced layouts. A batched WindowServer query reads actual native
slots; fitting layouts preserve foreign-owner gaps. Hidden/unplaced slots hide
their hosts without changing the application’s status-item visibility preference.
Native window visibility notifications schedule layout, top hosts follow native
reveal displacement, and host height comes from each display’s resolved surface. Narrow layouts use local
packing, reported by `packedGroups`. Window events adopt new supported items
inside an already instrumented owner. `customViews` enables SwiftUI/legacy views.
Removed items are remembered weakly on their closed native windows across runtime
builds; a new item reusing a window remains eligible.

Control Center's custom module windows are bounded by a typed public
`setFrameTopLeftPoint:` wrapper on their named class. A hosted press associates
placement with the source. Weak window maps hold source anchors; restoration
reverses the vertical displacement. Native view trees and Oxygen overlays move
intact. Privacy indicator hosts retain native content. Native Cmd-drag receives
retargeted gestures only within its real bar's vertical span.

`titles.mm` changes only native top-bar text drawing; `icons.cpp` handles Oxygen
status glyphs. Public and native Wi-Fi callbacks coalesce fresh reads through a
session-aware channel. Native callback encodings are checked before hooking.
Battery notifications coalesce reads; artwork changes invalidate composites.

`surface-config.hpp` translates Plasma panel configuration to per-screen geometry.
`panel-geometry.hpp` implements thickness, length, alignment, screen-contact borders,
content insets and shadow placement with citations to Plasma 6.4.6. Fit/custom
content length is not yet shared between owners.

`panel-image.cpp` caches immutable rendered images, masks and directional artwork.
`panel-background.hpp` supplies one click-through background per display, owned by
`backgroundOwner` (Control Center by default), below transparent menu/status hosts.
Native-height attached status previews share the native/injected background and
create no extra window. Thick/detached status backgrounds stay below the native
menu window and hide on displays without visible native slots. Dedicated
backgrounds draw Oxygen’s shadow tiles, masked backdrop effects and cached frames.
The controller copies translucent and solid artwork into a content-addressed,
sandbox-readable directory. Restoring releases caches and background windows.

Adaptive opacity follows `Panel.qml`: the solid frame fades over the translucent
one with OutCubic for 200 ms. The translucent frame disappears at full opacity and
returns immediately when fading back. A discrete Core Animation hold handles the
endpoint without a completion timer; unchanged targets keep the existing fade.
Coverage uses one WindowServer snapshot for all displays, including layer-0
windows of the background owner. Fixed modes and pinned coverage skip that scan.
App/Space/display notifications trigger updates; standalone move/resize events
and Plasma's touching-window debounce remain pending.

`clock.hpp` contains the KDE Digital Clock layout rules. `panel/clock-renderer.hpp`
shares cached CoreText drawing between `bar.mm` and offscreen task/clock composition.
The menu owner schedules one timer to the next minute only while active.
Locale, timezone, system-clock and wake notifications invalidate clock content;
inactive owners defer rebuilding until activation. Clock drawing
resets graphics alpha after menu titles. Global Menu delegates use the cited
six-point frame margins. Hosted system icons reuse `icons.cpp` artwork and state
trackers. Shared clock/status reservation and native clock substitution are pending.

Widgets are outside replacement scope. Integrated Dock items exclude Trash.
Full native reservation, off-bar dragging, compressed cross-owner coordination,
complete accessibility and whole-system performance remain pending.

Fullscreen checks inspect the current foreground app first and reuse an existing
fullscreen app. Live recovery evidence is in `bar-visibility-compatibility.json`;
the injected Dock/bar are active and replacement previews are off.

## Independent panel Dock model

`src/panel/dock-items.mm` merges Dock preferences and public Workspace application
records into immutable snapshots. URL identities distinguish installed copies;
multiple processes aggregate running/active/hidden state. Finder and native pinned
order precede recent/transient apps and other items. Trash is excluded. Unchanged
snapshots retain the current revision. Workspace notifications, Dock preference
notifications and parent-directory vnode events coalesce without a polling timer.
The vnode path checks only the Dock plist’s metadata before scheduling a refresh.
Workspace events reuse cached preferences; preference events invalidate that cache.
URL tiles use native `url`/`label` fields; folder items retain `showas`, `displayas`,
`arrangement` and `preferreditemsize`, as verified by REA serialization exports.
Stopping invalidates queued events and removes observers. Application presses use
LaunchServices open/reopen with installation substitution disabled, so windowless
apps receive reopen delivery. Other URLs retain the native default-opening policy.
Command-click reveals file targets with public Workspace file-viewer selection.
Modifier flags belong to the mouse-tracking scope; AX/programmatic presses clear
that scope. Unsupported action values and non-file reveal targets fail before
calling Workspace. Finder selection acknowledgment is unavailable from this API.

Bookmarks take precedence over serialized paths and use Foundation resolution
without UI or volume mounting. Prepared preference rows cache resolved targets
across focus/hide/show events. Launch/termination events refresh bookmark targets
without rereading preferences; explicit actions resolve again at dispatch time.
No native bookmarks/preferences are rewritten. An external move can leave a
published URL/icon unchanged until a lifecycle/preference event or explicit refresh;
opening/reveal still resolves the latest bookmark. Foundation decides resolution
when an old path is occupied by a different file. Arbitrary filesystem path aliases
are not deduplicated. Evidence: [dock-actions.json](dock-actions.json).
`panel-items list|watch|open ITEM_ID|reveal ITEM_ID` exercises the backend without a panel window.

Live combined task placement and native Dock message/service receivers remain pending.
[Dock service evidence](dock-services.json) records the analyzed badge, custom-icon,
progress and transaction paths. Full replacement requires disabling native UI work,
not hiding windows, while preserving the required system-facing services.

## Oxygen task applet

`src/panel/task-applet.mm` renders the icons-only horizontal task applet from the
independent model. `tasks-export.cpp` uses QtSvg to export Oxygen’s
`widgets/tasks.svg` into ignored `assets/oxygen-tasks/`. Prefix selection follows
Plasma 6.4.6 `code/tools.js`; launcher, normal, focus and hover use supplied artwork.
KDE supplies no idle launcher frame. `task-geometry.hpp` uses `Task.qml` and
`layoutmetrics.js` normal-frame margins, default spacing and one-row geometry.
The shared FrameSvg renderer has a separate unmasked `renderFrame` path, retaining
fractional task borders and KSvg corner rounding/composition order. Masked panel
rendering and the `Assets` structure layout remain intact.

Native NSButtons retain identity across model updates/reordering; their labels,
selected state and presses are accessible. Hover swaps cached images. Icon lookup
happens during item adoption, never drawing. Removed buttons lose actions and are
disabled even when retained externally. Multiple views share decoded artwork and
bounded frame caches; model subscriptions share one Workspace/preferences observer
set and snapshot. The last subscription retires collection unless the CLI owns it.

`panel-items render OUTPUT [HEIGHT]` composes tasks and the shared KDE clock in a
2x PNG through the shared `panel/preview.mm` composition view, with the existing
Oxygen panel frame and Finder logo. No window is ordered front by `render`. This validates a
reusable component, not a complete desktop panel. Shared menu/status/task/clock
allocation, live placement, native suppression, task menus, drag/drop, minimized
window semantics, badge/progress/custom icons, KIconEffect hover processing, and
whole-frame comparison with a real Plasma session remain pending. Hidden apps
are not misrepresented as minimized windows.

The task SVG’s used `currentColor` role is ButtonFocus. Oxygen’s Button color group
has no focus override; its SVG default agrees with KColorScheme’s default focus
color. The relevant defaults/loading rules are in
[KColorScheme 6.19](https://raw.githubusercontent.com/KDE/kcolorscheme/v6.19.0/src/kcolorscheme.cpp).
Arbitrary palette overrides are not implemented by the task exporter.

## Shared row allocation and native reopen checks

`panel/row-geometry.hpp` allocates leading menu/tasks and trailing status/clock
slots inside the resolved panel content area, with Plasma’s four-point applet
spacing. Missing applets add no gaps. Overflow returns no slots; compression is
not implied. The task/clock compositor uses actual intrinsic widths. The menu
preview skips clock painting when its menu/clock row cannot fit, preserving menu
text. Clock drawing clips to its allocation and restores graphics state.
Cross-owner measurements/allocation and live combined placement remain pending.

`make test-panel-reopen` opens only the signed mak4 fixture, then verifies that a
panel press reaches its existing PID and creates a window through native reopen.
`make test-menu-layout` runs the menu regression suite in that ordinary foreground
fixture. Both capture the original fullscreen state before launch, restore the
original foreground app, and terminate only the fixture identified by bundle ID
and URL. They create no fullscreen test app. Evidence: `panel-layout.json`.

## Interactive replacement-component testing

`panel-items preview [HEIGHT] [SECONDS]` shows the real task/clock composition in
one nonactivating strip below the native menu bar. Defaults: 24 points, no expiry.
Ctrl-C, SIGTERM, SIGHUP or optional timed expiry closes the host and retires all
collection/clock observers. It reserves no screen space and changes no native UI
or services. This is an interactive component host; live menu/status composition,
clock actions, native suppression and full compatibility remain pending.

The PNG renderer and interactive host share layout/drawing; export explicitly
uses 2× panel/task artwork. First mouse reaches the task button without activating
the host. AX includes the task group and clock text, with window-relative clock
bounds. CoreText drawing sets an upright text matrix and restores the caller’s
matrix explicitly, since Quartz graphics-state save/restore does not cover it.
The user confirms upside-down task icons and incorrect glows. NSButton reports
`isFlipped=YES`; task drawing uses unflipped geometry and `respectFlipped:NO`.
Coordinate correction and real KDE visual comparison remain pending. Desktop
overview shrinks the host and fullscreen availability fails in the user test. Full component, mouse/AX reopen and
exit/focus coverage is recorded in [panel-preview.json](panel-preview.json).
