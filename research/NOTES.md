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
scale. The desktop-facing single separator is the preferred attached-bar style.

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
slots; fitting layouts preserve foreign-owner gaps. Narrow layouts use local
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
It draws Oxygen's shadow tiles, masked backdrop effects and cached frame images.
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

`clock.hpp` contains the KDE Digital Clock layout rules. `bar.mm` draws cached
locale time/date lines and schedules one timer for the next minute. Clock drawing
resets graphics alpha after menu titles. Global Menu delegates use the cited
six-point frame margins. Hosted system icons reuse `icons.cpp` artwork and state
trackers. Shared clock/status reservation and native clock substitution are pending.

Widgets are outside replacement scope. Integrated Dock items exclude Trash.
Full native reservation, off-bar dragging, compressed cross-owner coordination,
complete accessibility and whole-system performance remain pending.
