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
in the task-panel window. Each Space has one integrated panel composition.
Native ownership is documented separately in
[MENU_BAR_RETIREMENT.md](MENU_BAR_RETIREMENT.md) and [NATIVE_BAR_SPACES.md](NATIVE_BAR_SPACES.md).

bar.mm draws application menu labels from NSMenuItem content and uses native
NSMenu tracking for actions, validation and submenus. Scoped tracking hooks
support switching, cancellation and accessibility. Native title ownership is
handled by native-title-owner.hpp.

status.mm moves native status roots into managed host panels. Standard buttons
retain actions; custom views retain their native class. Distributed layout
messages carry destination Space and overview state. Space copies forward input
to the live item. Restore returns roots, geometry, actions and child windows.
Custom module placement follows its source host and is bounded to the display.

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
