Implementation map and ownership.

mkd has three layers: the **mkd** CLI controller, the panel host process, and
small runtimes loaded into WindowServer, Dock, Finder and regular applications.
mkd targets macOS 27.2.1 build 26B131 on Apple silicon.
Private runtime hooks admit the running image UUID, instruction signatures
and selector encodings before interception.
[Native ownership](Menu-Ownership.md) separates replacement widgets
from native services retained for compatibility.

## Loading and control

### CLI and assets

- `src/mkd.c`, `src/mkd-style.c`: Command dispatch, aggregate toggles, native menu-bar style payload staging and the window-buttons service.
  Aggregate toggles finish cache and preference writes before restarting owners.
  Startup runs Dock restart alongside Finder's launch-time runtime load.
  Shutdown restores caches and preferences before restarting Dock and Finder together.
  Failed restarts remain recorded until a toggle completes the requests.

- `src/theme.c`, `src/kde-core.c`, `src/icon-theme.c`, `src/icon-bitmap.c`: Theme tables, KDE INI/SVG helpers, Freedesktop icon lookup, artwork dates and shared-bitmap ownership.
  Native icon cores prepare replacements, restore manifests and audit bytes and sizes.
  Failed writes cover newly cached variants before retrying.
  Preparation and audits use bounded parallelism; foreign backups retain target ownership.

- `src/report.c`: Resident memory through libproc.
  Permission denial falls back to direct execution of the system's setuid **ps**.
  Ordinary reads and missing tasks start no child process.

### Injection and process control

- `src/windowserver.c`: Runs the admitted controller through **mkd-root**.
  The controller finds WindowServer, stages content-hashed artwork and runtime,
  loads through **mkd-inject**, and controls the runtime through a request file.
  Runtime and height records identify the WindowServer PID.
  Replacement restores the previous runtime and reapplies recorded height.

- `src/inject/cli.c`, `src/inject/inject.c`, `src/inject/bootstrap.S`: arm64e Mach and pthread loader, sandbox read extensions and authenticated calls.
  Unconfirmed worker exit retains mappings.
  Changed libraries have distinct paths and Objective-C class names.
  [Mapping reclamation](../Tools/Reclaim.md) defines worker-exit ownership.

- `src/menubar/menubar-ipc.c`, `src/menubar/menubar-ipc.h`: Menu-runtime control on the owner's main run loop.
  WindowServer instead uses an event-driven request file.
  Replaced WindowServer runtimes stay loaded; the runtime exports only `menubar_run`.
  Runtime records include process birth time.

- `src/cache-publish.c`: Validates complete artwork generations and publishes through atomic directory exchange.
  Replaced generations stay readable for pending path lookups.
  Parallel owners cannot remove another owner's artwork.

- `src/panel/process.c`: Panel process lifecycle in C through libproc, **posix_spawn** and kqueue exit events, without polling.
  Descriptor 3 carries startup acknowledgement from the child event loop.
  Startup waits at most ten seconds; failure kills and reaps the child.
  Identity is checked before TERM and KILL; inspection failures preserve records.

- `src/status-owners.c`: Lists native status-window owners through **top-windows --all** and libproc.
  Excludes the panel and WindowServer, deduplicates PIDs and applies controllers concurrently.
  Successful owners enter the restoration record; any failure makes the operation fail.

- `src/runtime-ctl.c`: Loads Dock, Finder and status-icon runtimes and owns shared process helpers.
  Content-hashed copies have distinct control ports.
  A responding runtime is reused; relaunch policy selects restart, forced restart or next-launch loading.
  Cleanup removes dead records and unrecorded copies.

**mkd-install** (`src/install.c`) installs the explicit production manifest and
runtime assets by replacement.
The broker socket includes the user ID and a SHA-256 prefix of the root path.
The runtime layout and recovery rules are in
[Runtime Failures](Runtime-Failures.md).

## Panel and menus

- `src/panel/panel-host.c`, `src/panel/panel-bootstrap.c`, `src/panel/panel-status.c`, `src/panel/panel-motion.c`, `src/panel/panel-mirrors.c`, `src/panel/panel-report.c`, `src/panel/host-state.c`: Composes the Global Menu, System Tray, Icon-Only Task Manager and Digital Clock widgets per Space.
  Handles floating or non-floating poses, top or bottom placement, bottom reveal timers and edge-aware popovers.
  The host selects each Space's menu from its front-application map.
  [Panel modules](Panel.md) define state and endpoint ownership.

- `src/menubar/status-menus.c`, `src/menubar/server-popup.c`: Intercept `MenuBarAgent`'s `MBMenuBarItemXPCClient` stream directly so Global Menu titles publish without per-app injection.
  WindowServer hooks anchor, hold and hover-filter native menu popups against top or bottom panels; there is no AX fallback, bridge or proxy.

- `src/panel/global-menu-widget.c`, `src/panel/panel-popup.c`: `MKDGlobalMenuWidget` title switching and the popup placement shared by the Global Menu, Icon-Only Task Manager and System Tray.

- `src/panel/tray-item-view.c`, `src/panel/tray-highlight.c`: `MKDTrayItemView` slots, widget layers and `AbstractItem` click animation, and the `CurrentItemHighLight`; see [Tray](Tray.md).
  [Menu Ownership](Menu-Ownership.md) defines the admitted boundary.

- `src/menubar/status-lifecycle.c`, `src/menubar/status-model.c`: Own base-item construction, custom-model retirement, backing gates and restoration.
  Admission checks build, layout, instructions and method encodings.
  Failed restoration retains windowless state for retry.
  [Status Lifecycle](../Internals/Status-Lifecycle.md) defines subclass and custom-view boundaries.

- `src/menubar/status-render.c`, `src/menubar/status-pixels.h`: Private reusable bitmap drawing, fixed module icons, immutable IOSurface publication and Cocoa rendering.
  Identical pixels reuse the published frame; changes allocate a fresh surface.
  Drawing failures preserve the previous published frame.
  Dirty notices coalesce and accepted metadata bounds host caches.

- `src/menubar/status-transport.c`, `src/menubar/status-transport.h`: Task-inserted host capability, unnamed owner receiver and authenticated handshake.
  Ordered metadata, width and withdrawal messages prevent legacy notices replacing bound content.
  Queue pressure retains unpublished state for retry; session replacement invalidates frame caches.
  [Status stages](Status-Items.md) define remaining transport requirements.

- `src/menubar/status.c`, `src/menubar/status-events.c`: Hosts uncovered views, builds synthetic AppKit input events and routes pixels, input and edge-aware popup placement.
  Restoration returns original parents, constraints, classes, geometry and actions.
  [Tray contracts](Tray.md) describe slot placement and module switching.

- `src/menubar/surface.c`, `src/menubar/panel-background.c`: Compute panel layout, GPU nine-slice composition, compact blur masks and window coverage.
  [Panel Rasters](Panel-Rasters.md) defines cache bounds and compaction measurements.

The WindowServer Kawase runtime (`src/menubar/kawase.c`, `src/menubar/server-channel.c`) replaces admitted Gaussian backdrop chains with
KWin passes, saturation and noise in display encoding.
QuartzCore supplies and recycles result surfaces.
[Blur contracts](Blur.md) distinguish content and Mission Control producers.

## Icon-Only Task Manager and Digital Clock

- `src/panel/clock.c`, `src/panel/clock.h`: Bounded CoreText preparation keyed by text, locale, font, colour, dimensions and pixel size.
  Callers own returned lines; replacement preserves held references.
  Preparation failure preserves prior state for retry.
  Clock changes use a timer to the next minute.

- `src/panel/preview.c`, `src/panel/clock-view.c`, `src/panel/tray-layout.c`, `src/panel/clock.h`: Cached preview metrics, clock view image LRU, upward or downward popover placement and shared widget-row allocation.
  Input changes invalidate cached geometry.
  Natural width remains separate from compressed layout width.
  Invalid requests publish no overlapping slots and later valid requests recover.

- `src/panel/dock-items.c`, `src/panel/dock-windows.c`, `src/panel/dock-menu.c`, `src/panel/dock-menu-icons.c`, `src/panel/dock-recent.c`: Pinned and running targets, window focus, context menus, 16 pt icons, recent documents and Dock tile plug-ins.
  Parsed preference tile rows stay cached across non-preference snapshots; known activation changes update selection without enumerating applications.
  Structural changes reconcile snapshots; failed or superseded snapshots preserve committed arrays.
  LaunchServices and bookmarks provide open and reveal actions.

- `src/panel/icon-task-manager.c`, `src/panel/task-artwork.c`, `src/panel/clock.h`: Icon-Only Task Manager (`MKDIconTaskManager`, `MKDIconTaskButton`) artwork resolution, icon and badge rendering, edge-aware context menus and retained button artwork wrappers.
  Failed preparation preserves the previous pair.
  Item revisions replace cached accessibility children; date changes replace Digital Clock accessibility text.
  Each button and preview releases retained state at destruction.

## Other runtimes

- `src/buttons/runtime.c`, `src/dock/frame.h`: Native button artwork and FrameSvg composition.
  [Dock compatibility](Dock.md) defines service ownership separately.

- `src/icon-cache.c`: IconServices variants, fitting and cache validation.
  Backups retain originals, replacements and checksums.
  Restoration accepts only the original or installed replacement bytes.

- `src/finder/preview.c`: Shared folder-thumbnail selection for CLI and Finder.
  Directory FSEvents and a bounded cache drive updates, with at most four workers.
  ImageIO and Quick Look provide thumbnails; FFmpeg covers other containers.

## See Also

- [Getting Started](Getting-Started.md)
- [Panel](Panel.md)
- [Runtime Failures](Runtime-Failures.md)
- [Terms](Terms.md)
- [Tests](../Tools/Tests.md)
