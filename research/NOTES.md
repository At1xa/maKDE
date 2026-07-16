# Implementation map

Target: macOS 14.5 on Apple silicon. Private runtime hooks require validated
UUIDs, instruction signatures and selector encodings for the running system.

## Loading and control

The C front end (`src/mak4.c`) calls the native theme controller in
`src/theme.c`. Theme tables, backup metadata, artwork dates and shared-bitmap
ownership are read in-process. Native icon cores prepare replacements, write
and restore selected manifests, and audit cache bytes and bitmap sizes. Failed
writes cover newly cached variants before retrying. Preparation, cache coverage
and size audits run with bounded parallelism. Foreign applied backups retain
ownership of their targets.

The C command executes `src/cmd/appicon.sh` and `src/cmd/foldericon.sh` for
single-icon operations; both source `src/cli.sh` for elevation. C elevation and
the shell helper use `src/askpass.sh` for sudo's graphical password prompt.
`src/report.c:rss()` uses a shell-backed `ps` fallback when libproc cannot read
resident memory. These are the remaining active shell boundaries.

`windowserver()` runs `build/mak4-windowserver` (`src/windowserver.c`) through
`mak4-root`, whose executable allowlist admits that path. The controller finds
WindowServer in the kernel process table, stages the content-hashed runtime and
artwork under `/Library/GPUBundles/poc-menubar`, loads the image with
`mak4-inject` (or LLDB when `MAK4_INJECTOR=lldb`), and controls it through the
request file. `loaded` and `height` records there are keyed by WindowServer
PID; a replacement image restores the old one and reapplies the recorded height.
The broker socket is named by the user ID and a SHA-256 prefix of the root path.

`src/cmd/oxygen-theme.sh` and `src/buttons/service.sh` have no current runtime
callers; their functionality is in `src/theme.c` and `src/mak4.c` respectively.
The installer still copies them as part of the source directory and includes
them in its receipt. Remaining migration work is in
[runtime language migration](../PANEL_CHECKLIST.md#runtime-language-migration).

Aggregate toggles finish cache and preference writes before restarting their
owners. Startup restarts Dock alongside Finder's launch-time runtime load;
the debugger loads previews into that one new Finder at NSApplicationMain.
Shutdown restores the cache and preferences before restarting Dock and Finder
together. Individual module commands perform their own restarts immediately.
Failed restarts stay recorded under the runtime state directory until a toggle
completes them; status reports these pending requests.

Menu controllers validate cached artwork against every source piece. Complete
generations are published by the C helper in `src/cache-publish.c` with an
atomic directory exchange. Replaced generations stay readable for in-flight
path lookups; parallel owners can publish the same content without removing
one another's artwork.

src/inject/main.cpp and bootstrap.S provide the arm64e Mach/pthread loader,
scoped sandbox read extensions and authenticated calls. Content-hashed libraries
remain mapped while in use. Unconfirmed worker exit retains mappings.
Fingerprints give changed libraries distinct load paths and Objective-C class
names, so an owner does not reuse an already mapped generation after a rebuild.
Menu runtimes use src/menubar/control-port.hpp on the owner's main run loop;
WindowServer uses an event-driven request file. Replaced WindowServer runtimes
stay loaded, so menubar.dylib exports only menubar_run: weak header definitions
would otherwise be coalesced with an older image's state. Runtime records
include process birth time. scripts/install.sh installs binaries from the explicit
production manifest and runtime assets by replacement.

`src/panel-process` exposes `alive FILE`, `stop FILE`, `legacy ROOT` and
`spawn FILE LOG COMMAND [ARG...]`. Its LuaJIT module uses posix_spawn and
libproc/libc without a shell or a subprocess per shutdown poll. A startup pipe
passes descriptor 3 to the child; the host and menu watcher acknowledge from
their event loops after installing windows/observers. Startup waits at most ten
seconds and records the PID only after acknowledgement. Failed startup kills
and reaps its child; stdout/stderr go to LOG and stdin is /dev/null.
Other descriptors are excluded from inheritance. `panel-session` creates a
separate session and ignores terminal hangup before executing the service.
Records retain the reporting tool's PID/start-time format. Inspection failures
retain records and prevent signalling; TERM precedes KILL, with identity
rechecked before either signal. `legacy` sends TERM to the user's processes
whose `KERN_PROCARGS2` argv is `ROOT/build/panel-items preview ROOT`.

`src/status-owners` lists the processes that own native status-item windows at
layer 25. It runs `build/top-windows --all` through posix_spawn with no shell,
drops duplicate PIDs, resolves each executable path with `proc_pidpath`, and
excludes the panel host and WindowServer before printing the remaining PIDs.
Missing paths mean the process exited. `apply TOOL RECORD LOG COMMAND...` runs
`COMMAND on --pid PID` for every listed owner at once, appends output to LOG and
the succeeding PIDs to RECORD, and reports each failure. `restore RECORD LOG
COMMAND...` runs `COMMAND off --pid PID` at once for each unique recorded PID
that still runs. Either exits nonzero if any owner fails.

`src/runtime ROOT STATE` loads and calls the Dock, Finder and status-icon
runtimes (`src/runtime.lua`). `finder-*` runtimes go into Finder,
`menubar-icons-cc` into ControlCenter, `menubar-icons-input` into
TextInputMenuAgent and the rest into the Dock. `load NAME...` copies each
library to `STATE/NAME-MD5.dylib`, whose stem names its port
`org.mak4.NAME-MD5`, releases the previous port and loads all missing copies
with one `mak4-inject` call; a port that answers `ping` is not loaded again.
`MAK4_RELAUNCH=1` relaunches the app when a runtime is missing, `force` always
relaunches and `wait` waits for the next launch; LLDB stops the new process at
NSApplicationMain and loads there. `run NAME 0|1 ARG...` sends ARG to the
recorded port through `build/dock-call`. `tidy` drops records whose process,
runtime name or port no longer answers, releases removed runtimes and deletes
unrecorded copies. `src/proc.lua` holds the shared libproc and posix_spawn helpers.

## Panel

src/panel/panel-host.mm coordinates per-Space output windows, task allocation,
app-menu and status-owner layout, docking and fullscreen reveal. Configuration
lives in config/panel.json. surface-config.hpp and panel-geometry.hpp translate
Plasma geometry; panel-background.hpp embeds cached artwork, backdrop and shadow
in the task-panel window. Each Space has one panel window: its background,
tasks and clock share that window with CALayerHosts for menus and tray items.
Task selection uses each panel's front-app record and matches grouped process IDs;
Workspace activation updates the record without replacing it on Space-change events.
remote-surface.hpp publishes source-window layer contexts; remote-view.hpp
embeds them. `MAK4_PANEL_CHANNEL`, when set in an owner, suffixes the host port
and the status/surface notification names that owner uses, so a disposable test
owner is not adopted by the session's panel host. Tray sources receive native pointer events; menu sources still use
the owner's event port without waiting for a reply.
WindowServer's tagged hosted-input hook and the source-alpha probes are described
in [HOSTED_INPUT.md](HOSTED_INPUT.md). Source suppression and native event delivery
are integrated for tray sources; menu sources remain offscreen.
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

Each desktop keeps its own docked state and window pose; only the current desktop
animates, and a switch makes the destination's state current without animation.
Fullscreen clears the active desktop owner, preserves its saved docked pose and
invalidates pending coverage callbacks. Returning adopts that pose directly.
Coverage counts only windows on the evaluated desktop (SLSCopySpacesForWindows),
because WindowServer shows both desktops' windows during a switch.
Adaptive opacity uses the same per-Space coverage contract, updates only current
panels and settles immediately on Space changes. Ordinary coverage changes animate.
The host is the sole geometry and animation owner. Every output has a fixed
native envelope and one body-local composition containing tasks, clock, menu
and tray. One disabled-actions transaction updates artwork and the body; the
animation path uses cached surfaces without querying window coverage or rebuilding
Space topology. Changed source frames are pushed once per owner without a reply,
and only once the panel settles; unchanged frames send nothing. Producers retain
constant local content geometry and take their screen frame from their own
source window, which sits at its slot. Tray dimension/lifecycle broadcasts are
separate from the frame push. Menus and tray items switch in one click, in either
direction.
The nine rounded Oxygen poses are prepared at setup and retained in the bounded
artwork cache. The clock has a small text backing under the shared body, rather
than forcing a full-width bitmap to resize on every animation step.

status.mm moves native status roots into source panels. Standard buttons
retain actions; custom views retain their native class. Distributed layout
messages carry destination Space and overview state. Integrated mode publishes
one live context per item instead of creating per-Space tray windows. The host
packs application applets to the left of system tray grids, using the grid flag
in each owner's width announcement rather than its application identity. The host
pushes source frames through the owner's existing control port on layout changes.
Tray and Global Menu sources sit over the current Space's slots at system alpha zero, with client
alpha one and tag bit 61. WindowServer delivers native input while the panel
shows only their hosted contexts. WindowServer's tag writer enforces zero
system alpha through its internal setter; ordinary clients cannot set it.
Hidden slots and Mission Control disable source input while keeping contexts
mapped. Source occlusion cannot discard the mirrored content. The host never
relays pointer events for these native sources.
Restore returns roots, geometry, actions and child windows. Menu and module
popups use the source's actual frame, which matches the visible panel slot.
Source windows report the composed item frame from convertRectToScreen:, so
owners anchor popups to the visible icon; global monitors in an owner ignore
presses on its own hosted items. See [TRAY.md](TRAY.md).
Restoration reads WindowServer's current height into AppKit's named active and
cached presentation-height fields before rebuilding native title windows, then
refreshes the screen configuration. Hidden presentation state is preserved.

The WindowServer Kawase runtime replaces admitted Gaussian backdrop chains with
KWin's passes, saturation and noise in the display encoding. QuartzCore supplies
and recycles the result surfaces. Content blur retains native processing;
Mission Control's separate blur producer remains outside the hook.
The native contract and validation commands are in [KWIN_BLUR.md](KWIN_BLUR.md).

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
Before writing, restoration accepts only a cache matching the original or the
installed replacement. A changed cache is rejected rather than overwritten.
src/preview.hpp shares folder-thumbnail selection and rendering between the CLI
and Finder. Directory FSEvents and a bounded cache support previews. Up to four
workers start one per queued job, so small batches stay serial. ImageIO and Quick
Look supply most thumbnails; ffmpeg covers containers they cannot open. Finder
reloads changed views.

## Validation

Tests are C, C++, Objective-C++, LuaJIT or Bash. A failure names the property it checks
and exits non-zero; tests/check.hpp prints one line per check. No test writes
images or reports for later inspection. Scope is the integrated full-width top
panel.

`make test` needs no foreground activation:

| Program | Checks |
|---|---|
| panel.cpp, panel-appearance.cpp, clock.cpp, panel-row.mm | Plasma geometry, docking curves, opacity states, clock and row layout as arithmetic |
| panel-background.mm | Background layers inside the host window, fixed envelope while docking, panelOpacity, coverage |
| panel-preview.mm, task-applet.mm, panel-items.mm | Content view slots, task frames/badges/actions, task model, theme asset loading |
| reveal-state.cpp | Reveal state and SkyLight travel rounding |
| space-windows.mm, native-titles.mm, remote-surface.mm | Per-Space windows, title-window retirement, hosted surfaces |
| menubar-*.mm, wifi-events.cpp, dock-import-page.cpp | Status/menu adapters, control port, Wi-Fi events, import-page writes |
| backup.cpp, preview.cpp, folderpreview-smoke.sh, mak4-cli.c, mak4-lifecycle.c, report.sh | Icon-cache backups, folder previews, command lifecycle and reporting |
| research-tools.lua | Research wrapper UUID/hash checks, JSON, process cleanup, MCP framing and evidence preservation |

Opt-in suites run alone in an unlocked session and restore foreground state:
`test-panel-host`, `test-panel-integrated`, `test-panel-fullscreen`,
`test-panel-reopen`, `test-panel-fallback`, `test-menu-layout` and `test-live`
drive real windows, menus or Mission Control. `test-native-reveal` compares
travel() bit-for-bit with the extracted SkyLight instructions. Live acceptance
remains with the user.
