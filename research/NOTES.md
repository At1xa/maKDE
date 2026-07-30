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

The C command runs `build/appicon-core` and `build/foldericon-core` for
single-icon operations through `src/icons.c`; argument parsing, backup
discovery and lifecycle stay in C, and privileged writes use the same C broker.
`src/askpass.c` supplies sudo's graphical password prompt through a native
CFUserNotification secure text field. A session without graphics fails before
creating a dialog; cancellation emits nothing and returns failure. Successful
responses write only UTF-8 password bytes and a newline to sudo, then clear the
helper's conversion buffer. The dispatcher reuses the broker and tries
noninteractive sudo before setting `SUDO_ASKPASS` to `build/mak4-askpass`.
`src/report.c:rss()` reads resident memory through libproc
without starting a process. Direct `/bin/ps` execution is required when access
is denied, including for the root helper; the system's setuid executable can
read those tasks. Ordinary reads and missing tasks start no child process;
only permission denial enters the `ps` path.

`src/menubar/status-pixels.c` transports immutable IOSurface frames with an
optional owner control receive port through one C send/receive API. The host
receives an owned send right, allowing layout and input without a named owner
service. A session retains that right, allowing subsequent frames to omit it.
Callers that decline the return right release it during message cleanup.
Failed sends release any reply right returned by
Mach's pseudo-receive without consuming the owner's receive right.
`make probe-status-capability` tests task-inserted host send rights and the
pixel-carried return capability with lookup and registration denied in an
isolated owner. Production capability wiring remains in
[status transport](STATUS_ITEMS.md#stages).

`windowserver()` runs `build/mak4-windowserver` (`src/windowserver.c`) through
`mak4-root`, whose executable allowlist admits that path. The controller finds
WindowServer in the kernel process table, stages the content-hashed runtime and
artwork under `/Library/GPUBundles/poc-menubar`, loads the image with
`mak4-inject` (or LLDB when `MAK4_INJECTOR=lldb`), and controls it through the
request file. `loaded` and `height` records there are keyed by WindowServer
PID; a replacement image restores the old one and reapplies the recorded height.
The broker socket is named by the user ID and a SHA-256 prefix of the root path.

Theme orchestration runs in `src/theme.c` and the window-buttons service in
`src/mak4.c`. Remaining migration work is in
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
include process birth time. build/mak4-install installs binaries from the explicit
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

`src/menubar/status-lifecycle.m` owns creation and restoration of main-thread
base status items made after the integrated runtime starts. It admits AppKit's
UUID, getter instructions, ivar layouts and hook encodings before interception. Those items
have no native window or WindowServer registration; opaque identities address
their published pixels and input slots. Existing items still use the conversion
path in `status.mm`. Allocation failure during restoration retains windowless
state and supports retry. Remaining lifecycle work is listed in the
[status-item stages](STATUS_ITEMS.md#stages).

`status-contract.c` checks the native build and layout for status consumers.
`icon-owner.m` finds logical items in AppKit's admitted inventory and keeps weak
owner references, so the icon runtime does not retain native status windows.
Local lifecycle notifications cover windowless creation and replacement;
native window notifications remain for uncovered owners.

src/panel/panel-host.mm coordinates per-Space output windows, task allocation,
app-menu and status-owner layout, docking and fullscreen reveal. Configuration
lives in config/panel.json. surface-config.hpp and panel-geometry.hpp translate
Plasma geometry; panel-background.hpp embeds cached artwork, backdrop and shadow
in the task-panel window. Each Space has one panel window holding its
background, tasks, clock, the Global Menu titles and the
layers of converted tray items. Other tray owners' status windows draw
themselves at their slots.
Task selection uses each panel's front-app record and matches grouped process IDs;
Workspace activation updates the record without replacing it on Space-change events.
remote-surface.hpp carries owner messages: menu titles, tray sources and
pushed slot frames; remote-view.hpp holds a source's slot geometry.
`MAK4_PANEL_CHANNEL`, when set in an owner, suffixes the host port and the
status/surface notification names that owner uses, so a disposable test owner is
not adopted by the session's panel host. Tray sources receive native pointer
events; a press on a panel-drawn menu title goes to the owner's control port
without waiting for a reply. The windowless status-item plan that replaces the
tray sources is in [status items](STATUS_ITEMS.md).
The host's control endpoint receives context registrations directly (message 4)
and publishes exact output-window/Space pairs for the Dock fade hook (message 3).
Reveal callbacks in menu owners send only owner/Space wake-ups through message 7
using `menu-signal.c`'s retained endpoint and reusable packet buffer. The host
reads the native amount, compares its actual frame/visibility and updates popup
anchors only on geometry changes. Steady-state wake-ups do not run a full
measure; a target-array mismatch schedules cold topology reconciliation.
`composition-cache.m` indexes tray children and retains per-window popup geometry;
read-only lookups create no state, and a child dictionary is allocated only for
an actual child. `retired-keys.c` scans committed owners, child caches and pixel
caches without copying every key. It allocates a retained key list only when
entries become obsolete; allocation failure leaves the cache for a later retry.
Child cleanup preserves a replacement installed reentrantly during removal.
`owner-watch.c` retains one native exit subscription per announced PID and birth
time. Matching announcements reuse it without copying a new callback; a changed
or unknown birth replaces it. Cancellation releases the copied callback and
watch only after queued source handlers finish. Weak host callbacks compare the
current watch token before removing an owner, so a retired watch cannot remove
its replacement.
`source-layout.m` commits placement snapshots only after successful delivery
and prunes retired ports. `source-layout-state.c` builds visible and hidden
placements in one dictionary each and checks existing window identities with
Foundation equality. Boxed scale and popup values are shared within each window
pass; hidden raster placements share their zero rectangle and scale.
It stores each owner's frame
counts and retained key/value pairs in one allocation, without copied placement
dictionaries. All keys and full-width numeric identities retain Foundation
equality semantics. Snapshot allocation failure preserves the prior committed
state; cancellation or reentrant publication prevents stale commit. A host-only
fractional event source remains unverified.
`fade-sources.m` adds hosted tray windows after validating their declared PID
against WindowServer. The C query requests only declared native window IDs,
including off-screen windows. Membership queries run only on source changes or
a later metadata retry; Dock animation frames use the cached registry without IPC.
Window levels do not determine panel ownership or fade eligibility.
Native ownership is documented separately in
[MENU_BAR_RETIREMENT.md](MENU_BAR_RETIREMENT.md) and [NATIVE_BAR_SPACES.md](NATIVE_BAR_SPACES.md).

bar.mm draws application menu labels from NSMenuItem content and uses native
NSMenu tracking for actions, validation and submenus. Scoped tracking hooks
support switching, cancellation and accessibility. Native title ownership is
handled by native-title-owner.hpp. Integrated menu sources stay off screen; the
panel draws their published titles, and a press returns as `remote-open`, which
opens the native menu at the pushed slot. The panel host chooses the menu for
each Space locally from its front-app map.

Each desktop keeps its own docked state and window pose; only the current desktop
animates, and a switch makes the destination's state current without animation.
Fullscreen clears the active desktop owner, preserves its saved docked pose and
invalidates pending coverage callbacks. Returning adopts that pose directly.
Coverage counts only windows on the evaluated desktop (SLSCopySpacesForWindows),
because WindowServer shows both desktops' windows during a switch.
`window-coverage.c` owns the client-side coverage query and the layer, alpha and
rectangle rules. The host checks individual descriptors without allocating
singleton arrays; background consumers use the same C rule for a full snapshot.
`update-schedule.c` coalesces measurement and native-frame work independently.
Window events invalidate coverage when queued; completing discovery reuses it.
A Space switch measures synchronously and retains that coverage through its
queued discovery. New window events still invalidate a pending batch. Tickets
reject callbacks consumed synchronously or cancelled by stop, including after
restart.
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
Only docked and floating endpoints are prepared at setup. Other rounded poses
render on demand. Once every output reaches an endpoint, the C retention policy
releases tagged intermediate cache references while displayed images stay held
by their layers. Endpoint entries have eviction priority within the hard budget.
`raster-cache.c` owns the
rendered-image LRU, bounded by 64 MiB and 64 entries in the panel, and 8 MiB and
eight entries in WindowServer. Accounting uses CGImage row bytes times height;
decoded assets, layer backing and caller-held images are outside that budget.
Successful admission retains the image and copies its key before eviction.
Failed rendering or admission leaves displayed images valid; an image larger
than the budget is returned without cache ownership. Clear releases only cache
references. The panel serializes calls with its existing asset lock;
WindowServer uses its serialized layer/control path.
Panel blur masks use `raster-stretch.c`: an exact repeated middle becomes two
constant columns between symmetric retained caps, with a constant-pixel filter
guard. The compact image has power-of-two width. `mask-image.m` supplies its
point-sized caps to NSVisualEffectView; full-width fallback keeps the ordinary
image size and no caps. A host whose backing scale has not yet matched its
target display uses the ordinary mask. Cache identity distinguishes compact from ordinary
masks. Full-size masks used temporarily to render frame artwork are unchanged.
The clock has a small text backing under the shared body, rather
than forcing a full-width bitmap to resize on every animation step.

status.mm detaches owned views declaring `mak4WindowlessTrayView` without
creating a source window. `status-pixels.c` handles IOSurface allocation, locks,
comparison and audited Mach delivery. Rendering clears image rows, including row
padding, without touching allocation padding after the last row.
`status-view.m` bridges Cocoa layer drawing to that C core. Dirty view
notifications coalesce, unchanged pixels send
nothing, and the panel changes only the matching layer's contents. Accepted
item metadata bounds the host's surface cache; retired items reject late frames.
Native parents, constraints and classes are saved for restoration. The staged
validation and remaining input/lifecycle work are in
[status items](STATUS_ITEMS.md).

For unconverted items, status.mm moves native status roots into live source
panels, without a mak4 desktop capture/copy registry. Standard buttons retain
actions; custom views retain their native class. Distributed layout
messages carry destination Space and overview state. Integrated mode publishes
one live context per item instead of creating per-Space tray windows. The host
packs application applets to the left of system tray grids, using the grid flag
in each owner's width announcement rather than its application identity. The host
pushes source frames through the owner's existing control port on layout changes.
Tray sources draw themselves at the current Space's slots and take native input;
a source without a slot is ordered out. Every Space keeps its Global Menu owner
placed, so its popups anchor to that Space's slot. Source layouts are posted with
each panel frame, animation included, and reach an owner only when its list
changes.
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

`src/panel/clock-line.c` owns bounded CoreText line preparation for panel, menu
surface and native-slot clock renderers. Each caller owns its returned line;
clearing or replacing the cache leaves held lines valid. Text, current locale,
font, colour, pixel size and fitting height form the key. Failed preparation
preserves the prior cached line for retry. Renderer disable/clear releases its
three cache entries.

`preview-metrics.c` retains each preview's resolved frame, insets and borders
across intrinsic-size and layout requests. Bounds-size changes miss the cache;
successful surface-configuration changes invalidate it. Geometry remains
independent of task and clock widths. The preview's clock paint record retains
its lines and compares drawing dimensions and offsets before requesting a
redraw. Clearing the record releases both line references.

`row-geometry.c` supplies the shared C applet-row allocator. The preview keeps
one row result keyed by available width, task minimum and menu/task/status/clock
widths. It retains the natural required width separately from its compressed
task layout, so intrinsic sizing cannot adopt a temporary compressed width.
Input changes replace the cached row; invalid requests publish no overlapping
slots and later valid requests can recover.

src/panel/dock-items.mm collects pinned/running targets through preferences and
Workspace events. Open/reveal uses LaunchServices and bookmark resolution.
`task-model.m` separates activation from structural invalidation. Known active
PID/bundle identities update only selection fields without enumerating apps or
deep-comparing the model. Launch/termination, hide/unhide, preferences, badges
and unknown or replaced PID identities retain full snapshot reconciliation.
The model owns committed arrays; failed snapshots preserve them and structural
dirty state for the next event. Revision checks reject a snapshot superseded by
a nested publication. Scheduling and structural dirtiness remain independent.
task-applet.mm shares icon/frame caches and stable item views.
`task-theme.c` resolves the finite state/direction/hover prefix table and fixed
margins once per shared theme. Integer identities share aliased prefixes in
the existing 32-image LRU. `presentation-cache.m` retains each button's image
wrappers until theme, state, dimensions, scale or direction changes. Failed
wrapper preparation preserves the previous pair for retry. Task counts and
launcher presence are cached when items change, avoiding item walks in width
queries and layout. Item revisions
replace the cached task-button accessibility array; clock date/time changes
replace its cached accessibility string. Each button/preview clears its own
retained presentation state on destruction. Artwork and rendering paths are
unchanged.
DigitalClock.hpp and clock-renderer.hpp implement KDE clock geometry and cached
text drawing.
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
