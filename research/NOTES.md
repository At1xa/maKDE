# Implementation map

Target: macOS 14.5 on Apple silicon. Private runtime hooks require validated
UUIDs, instruction signatures and selector encodings for the running system.

## Loading and control

src/inject/main.cpp and bootstrap.S provide the arm64e Mach/pthread loader,
scoped sandbox read extensions and authenticated calls. Content-hashed libraries
remain mapped while in use. Unconfirmed worker exit retains mappings.
Menu runtimes use src/menubar/control-port.hpp on the owner's main run loop;
WindowServer uses an event-driven request file. Runtime records include process
birth time. scripts/install.sh installs binaries and assets by replacement.

## Panel

src/panel/panel-host.mm coordinates per-Space output windows, task allocation,
app-menu and status-owner layout, docking and fullscreen reveal. Configuration
lives in config/panel.json. surface-config.hpp and panel-geometry.hpp translate
Plasma geometry; panel-background.hpp embeds cached artwork, backdrop and shadow
in the task-panel window. Each Space has one panel window: its background,
tasks and clock share that window with CALayerHosts for menus and tray items.
remote-surface.hpp publishes source-window layer contexts; remote-view.hpp
embeds them and sends pointer events to the owner without waiting for a reply.
The host's control endpoint receives context registrations directly (message 4)
and publishes exact output-window/Space pairs for the Dock fade hook (message 3).
Window levels do not determine panel ownership or fade eligibility.
Native ownership is documented separately in
[MENU_BAR_RETIREMENT.md](MENU_BAR_RETIREMENT.md) and [NATIVE_BAR_SPACES.md](NATIVE_BAR_SPACES.md).

bar.mm draws application menu labels from NSMenuItem content and uses native
NSMenu tracking for actions, validation and submenus. Scoped tracking hooks
support switching, cancellation and accessibility. Native title ownership is
handled by native-title-owner.hpp. Integrated menu sources stay offscreen and
force AppKit occlusion visibility so their hosted layers keep updating. The
panel host chooses the menu for each Space locally from its front-app map.

The host is the sole geometry and animation owner. Every output has a fixed
native envelope and one body-local composition containing tasks, clock, menu
and tray. One disabled-actions transaction updates artwork and the body; the
animation path uses cached surfaces and never sends owner layout messages,
queries window coverage or rebuilds Space topology. Producers retain constant
local geometry. Input carries the composed screen frame; popup code can ask
host endpoint message 5 for that same frame. Menu sources do not accept animated
placement notifications. Tray messages carry dimensions and lifecycle only.
The nine rounded Oxygen poses are prepared at setup and retained in the bounded
artwork cache. The clock has a small text backing under the shared body, rather
than forcing a full-width bitmap to resize on every animation step.

status.mm moves native status roots into offscreen source panels. Standard buttons
retain actions; custom views retain their native class. Distributed layout
messages carry destination Space and overview state. Integrated mode publishes
one live context per item instead of creating per-Space tray windows. The host
forwards down, up and drag events through the owner's existing control port;
the owner queues them as AppKit events so nested tracking sees releases.
Restore returns roots, geometry, actions and child windows. Menu and module
popups use the visible panel slot rather than the source's offscreen position.

icons.cpp owns replacement icon views and state observers. Native icon views are
detached; opacity and native layout are not used as rendering gates. Owned views
use KDE cells for hover and input and the admitted native module action bridge.
See [TRAY.md](TRAY.md) for the complete tray contract and validation boundaries.

The status host clamps padded-slot mouse coordinates into itemContentView,
updates NSApp.currentEvent and installs a placement-1 tracking monitor through
release. This preserves custom controls that dequeue events in their own loop.
`make test-status-tracking` checks that contract without foreground activation.

## Tasks and clock

src/panel/dock-items.mm collects pinned/running targets through preferences and
Workspace events. Open/reveal uses LaunchServices and bookmark resolution.
task-applet.mm shares icon/frame caches and stable item views. DigitalClock.hpp
and clock-renderer.hpp implement KDE clock geometry and cached text drawing.
Clock changes are event-driven with a timer to the next minute.
Dock compatibility is defined in [DOCK_COMPATIBILITY.md](DOCK_COMPATIBILITY.md).

## Other runtimes

src/buttons/runtime.cpp replaces window-button artwork, with appearance derived
per window. src/dock/frame.hpp composes Oxygen FrameSvg pieces. src/dock/runtime.cpp
provides native Dock styling; service ownership is a separate component.

src/iconcache.hpp reads IconServices variants and validates cache writes.
Backups retain originals, replacements and checksums; keep them for restoration.
src/preview.hpp shares folder-thumbnail selection and rendering between the CLI
and Finder. Four workers, directory FSEvents and a bounded cache support previews.
ImageIO, Quick Look and ffmpeg supply thumbnails. Finder reloads changed views.

## Validation

`make test` runs the normal suite. Foreground and native-menu suites are opt-in
and run sequentially with the required native UI visible. Test artifacts are
measurements of their own scenario; live acceptance remains with the user.
