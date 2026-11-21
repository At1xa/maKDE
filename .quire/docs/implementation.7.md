implementation map and ownership

mak4 targets macOS 14.5 on Apple silicon.
Private runtime hooks admit the running image UUID, instruction signatures
and selector encodings before interception.
[Native ownership](menu-ownership.7.md) separates replacement components
from native services retained for compatibility.

## Loading and control

`src/mak4.c`
: Command dispatch, aggregate toggles and the window-buttons service.
  Aggregate toggles finish cache and preference writes before restarting owners.
  Startup runs Dock restart alongside Finder's launch-time runtime load.
  Shutdown restores caches and preferences before restarting Dock and Finder together.
  Failed restarts remain recorded until a toggle completes the requests.

`src/theme.c`, `src/icons.c`
: Theme tables, backup metadata, artwork dates and shared-bitmap ownership.
  Native icon cores prepare replacements, restore manifests and audit bytes and sizes.
  Failed writes cover newly cached variants before retrying.
  Preparation and audits use bounded parallelism; foreign backups retain target ownership.

`src/askpass.c`
: Graphical sudo prompt through a secure CFUserNotification field.
  Cancellation emits nothing and returns failure.
  Success writes UTF-8 password bytes and a newline, then clears the conversion buffer.
  Dispatch tries noninteractive sudo before setting `SUDO_ASKPASS`.

`src/report.c`
: Resident memory through libproc.
  Permission denial falls back to direct execution of the system's setuid **ps**.
  Ordinary reads and missing tasks start no child process.

`src/windowserver.c`
: Runs the admitted controller through **mak4-root**.
  The controller finds WindowServer, stages content-hashed artwork and runtime,
  loads through **mak4-inject** or LLDB, and controls the runtime through a request file.
  Runtime and height records identify the WindowServer PID.
  Replacement restores the previous runtime and reapplies recorded height.

`src/inject/main.cpp`, `src/inject/bootstrap.S`
: arm64e Mach and pthread loader, sandbox read extensions and authenticated calls.
  Unconfirmed worker exit retains mappings.
  Changed libraries have distinct paths and Objective-C class names.
  [Mapping reclamation](reclaim.8.md) defines worker-exit ownership.

`src/menubar/control-port.hpp`
: Menu-runtime control on the owner's main run loop.
  WindowServer instead uses an event-driven request file.
  Replaced WindowServer runtimes stay loaded; the runtime exports only `menubar_run`.
  Runtime records include process birth time.

`src/cache-publish.c`
: Validates complete artwork generations and publishes through atomic directory exchange.
  Replaced generations stay readable for pending path lookups.
  Parallel owners cannot remove another owner's artwork.

`src/panel/process.c`
: Panel process lifecycle in C through libproc, **posix_spawn** and kqueue exit events, without polling.
  Descriptor 3 carries startup acknowledgement from the child event loop.
  Startup waits at most ten seconds; failure kills and reaps the child.
  Identity is checked before TERM and KILL; inspection failures preserve records.

`src/status-owners`
: Lists native status-window owners through **top-windows --all** and libproc.
  Excludes the panel and WindowServer, deduplicates PIDs and applies controllers concurrently.
  Successful owners enter the restoration record; any failure makes the operation fail.

`src/runtime.lua`, `src/proc.lua`
: Loads Dock, Finder and status-icon runtimes and owns shared process helpers.
  Content-hashed copies have distinct control ports.
  A responding runtime is reused; relaunch policy selects restart, forced restart or next-launch loading.
  Cleanup removes dead records and unrecorded copies.

**build/mak4-install** installs the explicit production manifest and runtime
assets by replacement.
The broker socket includes the user ID and a SHA-256 prefix of the root path.
The runtime layout and recovery rules are in
runtime-failures(7).

## Panel and menus

`src/panel/panel-host.mm`
: Composes menu, tray, task and clock content per Space.
  The host selects each Space's menu from its front-application map.
  [Panel modules](panel.7.md) define state and endpoint ownership.

`src/menubar/bar.mm`
: Reads NSMenuItem content and preserves NSMenu actions, validation and submenus.
  Scoped tracking hooks provide switching, cancellation and accessibility.
  Integrated sources publish titles; panel presses return through `remote-open` at pushed slots.
  [Menu input](menu-input.3.md) defines tracking ownership.

`src/menubar/appkit-method.c`
: Admits AppKit methods by exact image UUID and runtime encoding.
  Shared by title lifecycle and the own-process native probes.

`src/menubar/native-titles.m`
: Retires title replicants and gates their recreation.
  Retired source requests publish zero title-window IDs while native policy remains active.
  Restoration rebuilds current menus and displays and republishes fresh source IDs.
  [Menu ownership](menu-ownership.7.md) defines the admitted boundary.

`src/menubar/status-lifecycle.m`, `src/menubar/status-model.c`
: Own base-item construction, custom-model retirement, backing gates and restoration.
  Admission checks build, layout, instructions and method encodings.
  Failed restoration retains windowless state for retry.
  [Status lifecycle](status-lifecycle.9.md) defines subclass and custom-view boundaries.

`src/menubar/status-contract.c`, `src/menubar/icon-owner.m`
: Admit native status consumers and enumerate logical items with weak references.
  Local lifecycle notifications include windowless creation and replacement.
  Native window notifications cover uncovered owners.

`src/menubar/status-canvas.c`, `src/menubar/status-pixels.c`, `src/menubar/status-view.m`
: Private reusable bitmap drawing, immutable IOSurface publication and Cocoa rendering.
  Identical pixels reuse the published frame; changes allocate a fresh surface.
  Drawing failures preserve the previous published frame.
  Dirty notices coalesce and accepted metadata bounds host caches.

`src/menubar/status-transport.c`, `src/menubar/status-offer.c`
: Task-inserted host capability, unnamed owner receiver and authenticated handshake.
  Ordered metadata, width and withdrawal messages prevent legacy notices replacing bound content.
  Queue pressure retains unpublished state for retry; session replacement invalidates frame caches.
  [Status stages](status-items.7.md) define remaining transport requirements.

`src/menubar/status.mm`
: Hosts uncovered views and routes pixels, input and popup placement.
  Restoration returns original parents, constraints, classes, geometry and actions.
  [Tray contracts](tray.7.md) describe slot placement and module switching.

`src/menubar/icons.cpp`
: Replacement icon views and native state observers.
  Original icon views remain retained for restoration.
  Owned views use KDE cells and the admitted module action bridge.

`src/menubar/raster-cache.c`, `src/menubar/raster-stretch.c`, `src/menubar/mask-image.m`
: Bounded rendered-image cache and compact blur masks.
  [Panel rasters](panel-rasters.7.md) defines cache bounds and compaction measurements.

The WindowServer Kawase runtime replaces admitted Gaussian backdrop chains with
KWin passes, saturation and noise in display encoding.
QuartzCore supplies and recycles result surfaces.
[Blur contracts](blur.7.md) distinguish content and Mission Control producers.

## Tasks and clock

`src/panel/clock-line.c`
: Bounded CoreText preparation keyed by text, locale, font, colour, dimensions and pixel size.
  Callers own returned lines; replacement preserves held references.
  Preparation failure preserves prior state for retry.
  Clock changes use a timer to the next minute.

`src/panel/preview-metrics.c`, `src/panel/row-geometry.c`
: Cached preview metrics and shared applet-row allocation.
  Input changes invalidate cached geometry.
  Natural width remains separate from compressed layout width.
  Invalid requests publish no overlapping slots and later valid requests recover.

`src/panel/dock-items.mm`, `src/panel/task-model.m`
: Pinned and running targets from preferences and Workspace events.
  Known activation changes update selection without enumerating applications.
  Structural changes reconcile snapshots; failed or superseded snapshots preserve committed arrays.
  LaunchServices and bookmarks provide open and reveal actions.

`src/panel/task-theme.c`, `src/panel/presentation-cache.m`
: Shared theme resolution and retained button artwork wrappers.
  Failed preparation preserves the previous pair.
  Item revisions replace cached accessibility children; date changes replace clock accessibility text.
  Each button and preview releases retained state at destruction.

## Other runtimes

`src/buttons/runtime.cpp`, `src/dock/frame.hpp`, `src/dock/services.cpp`
: Native button artwork, FrameSvg composition and Dock styling.
  [Dock compatibility](dock.7.md) defines service ownership separately.

`src/iconcache.hpp`
: IconServices variants and cache validation.
  Backups retain originals, replacements and checksums.
  Restoration accepts only the original or installed replacement bytes.

`src/preview.hpp`
: Shared folder-thumbnail selection for CLI and Finder.
  Directory FSEvents and a bounded cache drive updates, with at most four workers.
  ImageIO and Quick Look provide thumbnails; FFmpeg covers other containers.

## SEE ALSO

terms(7), tests(8)
