# mak4

mak4 gives macOS the KDE Oxygen appearance. Each feature can be applied,
verified and restored independently.

```bash
make install
mak4 --help
man mak4
mak4 panel on
mak4 panel size 64
mak4 panel test 20
mak4 off
```

After the first install, use `mak4 build` from any directory to build and update
the system installation. Default `make` also updates the registered installation;
`AUTO_INSTALL=0` builds without installing. Explicit test targets stay local.
Run `mak4 panel on` to load updated runtimes. `mak4 checklist` shows current
limitations and verification notes. The installed runtimes do not need the source
checkout; rebuilding still does.

Tested environment: macOS 14.5, Apple silicon, Xcode Command Line Tools.
Keep AMFI enabled: `amfi_get_out_of_my_way=1` can break Firefox/LibreWolf startup
and page loading ([Mozilla bug 1946176](https://bugzilla.mozilla.org/show_bug.cgi?id=1946176)).
`mak4 off` restores runtime changes; it does not remove externally configured
boot arguments. Removing that argument requires a reboot before taking effect.
Dock and WindowServer injection require SIP disabled and compatible library
validation settings. Run the CLI as the login user; commands request elevation
when required. Cache changes can require Finder/Dock refresh.

## Features

Components remain available independently of the replacement panel. Use
`mak4 FEATURE on`, `mak4 FEATURE off` or `mak4 FEATURE status`, for example:

```bash
mak4 dock-background on
mak4 dock-trash off
mak4 windowbuttons on Finder
mak4 menubar-icons on sound wifi
mak4 menubar-icons off bluetooth
mak4 theme on Finder
mak4 theme off Finder
```

`man mak4` documents each component's commands, application/icon selectors and
restore options. Icon-cache tools use `set`/`restore`/`verify` rather than the
runtime actions; see `mak4 appicon --help` and `mak4 foldericon --help`.
Global `on/off/status` controls the runtime group, including the panel;
`theme`, `appicon`, `foldericon` and `finder-tweaks` are controlled separately.

| Feature | Current behavior |
| --- | --- |
| `dock-background` | Oxygen panel artwork in the native Dock |
| `dock-icon` | KDE logo for Finder's Dock tile |
| `dock-trash` | Oxygen empty/full Trash artwork |
| `folderpreview` | KDE-style folder picture previews in Finder |
| `windowbuttons` | Oxygen close, minimize and zoom buttons in GUI apps |
| `finder-tweaks` | Finder preference settings |
| `menubar` | Oxygen background in the native top menu bar |
| `menubar-icons` | Oxygen system status icons and input-menu text |
| `menubar-titles` | Opt-in cached CoreText title renderer in native app menus |
| `menubar-preview` | Opt-in independent app-menu surface |
| `menubar-status-preview` | Opt-in surface for one app's native status items |
| `panel-items` | Interactive Oxygen task/clock preview, Dock-item model and activation |
| `panel` / `kde-dock` | Integrated replacement, toggle and persistent size control |
| `theme` | Oxygen icon theme through IconServices |
| `appicon` | Individual application artwork through IconServices |
| `foldericon` | Folder, drive and type artwork through IconServices |

The integrated panel participates in global `on/off/status`. Experimental
component previews remain separate. Native rendering shutdown and full visual
and behavioral parity are unfinished; see [PANEL_CHECKLIST.md](PANEL_CHECKLIST.md).
Oxygen is the default. Custom exported panel/task bundles can be selected through
`panelAssets` and `taskAssets`; full arbitrary KDE theme support remains open.

## Replacement requirements and current scope

The replacement targets native menu and status behavior with KDE 6 Oxygen
rendering. KDE source and artwork supply the visual specification. Widgets,
hot corners (including settings adapters), clock actions and the Apple-logo menu
are permanently excluded. The integrated desktop panel floats by default;
its revealed fullscreen form attaches to the screen edge. The default body is
48 points. Icon sizes follow KDE's theme margins and Kirigami size steps.
Applications appear first at the left,
followed by the global menu. The clock has no click action. These implemented
components still need the broader acceptance checks listed in the checklist.
Full compatibility and whole-system performance parity remain acceptance gates.
Replacement mode must disable native UI creation/rendering/update work and preserve
required system interfaces. Hiding the native surfaces does not meet that requirement;
full native-bar shutdown remains unfinished and takes priority over native Dock
replacement. On the verified macOS 14.5 AppKit build, integrated mode now retires
native application menu-title windows and blocks their recreation. Turning it off
rebuilds native windows from the current menu. Other AppKit builds retain the
hiding fallback. WindowServer backgrounds, native status slots, fullscreen reveal
ownership and fullscreen titlebar clearance still require replacement.

The menu preview retains original NSMenu models, actions, shortcuts and native
submenu tracking. Mouse/arrow root switching, accessibility press/cancel,
dynamic updates, per-display geometry and restoration have automated checks.
Status hosting moves intact native content trees, preserving custom view events
and Oxygen overlays. New items inside an instrumented owner are adopted from
window events. Fitting native slots preserve spacing between owners.

Control Center module placement is bounded to the screen with its native
shadow margin. Restore returns open modules to their native vertical anchor.
Live checks cover Control Center, Wi-Fi, Bluetooth, battery and sound at three
positions, plus inactive Now Playing. Active media controls remain unverified.
Cmd-drag uses native tracking when the host overlaps the native bar; off-bar
reordering is pending. Native placeholders and reservation remain in place.

```bash
mak4 menubar-preview on Finder
mak4 menubar-preview status Finder
mak4 menubar-preview off Finder
mak4 menubar-status-preview inspect ControlCenter
mak4 menubar-status-preview on ControlCenter
mak4 menubar-status-preview refresh ControlCenter
mak4 menubar-status-preview off ControlCenter
```

Configure previews in `config/menubar.json` and reapply. The options are Plasma
6's own panel settings, computed with the same rules as `PanelView`
(`src/menubar/panel-geometry.hpp`, cited against Plasma 6.4.6):

| Key | Values (default) | Plasma setting |
| --- | --- | --- |
| `location` | `top`, `bottom` (`top`) | Position |
| `thickness` | points, clamped to 20 … half the screen height (`24`) | Panel height |
| `lengthMode` | `fill`, `fit`, `custom` (`fill`) | Width: fill / fit content / custom |
| `alignment` | `left`, `center`, `right` (`center`) | Alignment |
| `offset`, `minLength`, `maxLength` | points; custom length only, offset ignored when centred | Ruler |
| `floating` | boolean (`false`) | Floating: 8 pt gap on every side (Oxygen has no floating hints) |
| `opacityMode` | `adaptive`, `opaque`, `translucent` (`adaptive`) | Panel opacity (`PanelView::OpacityMode`) |
| `panelCovered` | boolean; pins the covered state, for testing | — |

Borders follow Plasma's screen-contact rule: a docked panel drops the border on
its own edge, and any border that reaches a screen edge is dropped too. So the
default full-width top panel shows only Oxygen's desktop-facing separator; a
shorter or floating panel draws its free ends. Applets go inside Plasma's content
insets (KSvg fixed margins plus `smallSpacing`, limited by `spacingAtMinSize`).

The attached native-height status preview reuses the injected/native bar background.
Thicker or detached previews use one click-through background per display from
`backgroundOwner` (default `com.apple.controlcenter`), below the native menu window.
Status hosts follow their native slots’ visibility and top-edge reveal displacement,
including fullscreen auto-hide. Each display supplies its own host height.
The complete app-menu preview supplies its own background below its menu surface;
its fullscreen and input ownership coordination remain pending.
Its layer holds cached Oxygen imagery; unchanged geometry requires no new
application-side background rasterization. `panelAssets: false` uses a plain `background` color instead.
Font, text and selection colors are configurable. Content length is not yet
shared between owners, so `fit` and `custom` take their longest allowed length.
The background also carries what KWin draws for a Plasma panel: the blurred and
contrast-adjusted backdrop inside the Oxygen mask (`blurStrength` 0–15, KWin's
default 15; `contrast` uses Oxygen's plasmarc values) and the panel shadow from
Oxygen's `shadow-*` tiles (`shadow: false` to omit).
The same background is Plasma's adaptive opacity: `opacityMode` selects `adaptive`
(the default — translucent, and fully opaque while a window covers the panel),
`opaque` or `translucent`, and the translucent and opaque Oxygen frames Plasma
cross-fades overlap during the animation. At the fully opaque endpoint only the
solid frame is drawn, matching `Panel.qml`. The fade uses Kirigami's 200 ms
`longDuration` and OutCubic curve; unchanged targets do not restart it. macOS only lets a window reach a top panel in
full screen, so `panelCovered: true` (or `opacityMode: opaque`) shows the opaque
appearance without one; the covered state is otherwise re-read when an app comes
forward, the Space changes, or an app is hidden or quits. Adaptive updates share
one WindowServer snapshot across displays; fixed-opacity modes skip the scan.
Window movement or resizing without one of these events is not yet observed. The floating animation
when `floating: true` transitions between docked and floating is not implemented
yet.
The KDE clock renderer is shared by the app-menu preview and offscreen task/clock
composition. A common row allocator prevents occupied slots from overlapping.
Cross-owner allocation and replacement of the native clock remain pending.
`customViews: true` also hosts legacy and SwiftUI custom status views.
`packedGroups` reports local compaction; shared compressed layouts are pending.
Status commands require a named running owner or `--pid PID`.

## Independent Dock-item model

Test the interactive components for one minute:

```bash
mak4 panel-items preview 48 60
mak4 panel-items preview 24 60
```

The first command tests the thick strip; the second tests the thin strip. Run one
at a time. Click an application to open/reopen it; Command-click a file target to
reveal it in Finder. Ctrl-C stops early. Omit the seconds argument to keep the
preview running. No sudo is needed. Known issues: inverted task icons/incorrect indicators,
desktop-overview scaling and fullscreen availability. Visual acceptance is not
complete. The temporary nonactivating strip sits below
the native menu bar on the initial main display. The existing Dock, menu bar and
status services remain active. This is the real task/clock component; live app-menu
and status integration, clock actions and native UI shutdown remain pending.

```bash
mak4 panel-items list
mak4 panel-items watch
mak4 panel-items open 'ITEM_ID_FROM_LIST'
mak4 panel-items reveal 'FILE_ITEM_ID_FROM_LIST'
mak4 panel-items render /tmp/oxygen-tasks.png 48
```

This backend reads pinned/recent apps and file/folder/URL targets from Dock
preferences, combines running apps from Workspace, and excludes Trash. It runs
without injection or native tile objects. Workspace and preference events coalesce;
unchanged snapshots produce no output. `open` asks LaunchServices to open/reopen
the selected app installation, including a running app without windows. File and
URL targets retain the native URL-opening policy. `reveal` selects a file target
in Finder. Task Command-click uses the same reveal action; AX and programmatic
presses always use ordinary activation. Bookmark targets follow Foundation move
resolution, without prompts, mounts or native preference writes. Resolved targets
are cached for focus/hide/show updates and refreshed for launches, terminations,
preference changes and explicit actions. `render` writes a 2× offscreen PNG of the same task/clock composition used by
`preview`, over the existing Oxygen panel artwork and live app list. It creates no visible desktop surface.
The reusable native task view uses Oxygen’s task FrameSvg states and KDE 6 icon
margins, with stable buttons, hover, primary activation, Command-click and accessibility presses.
Multiple views share model updates and artwork caches. Shared panel allocation and
live task-app integration are pending; the native Dock remains active.
Dock-owned system service coverage is documented in
[Dock compatibility](research/DOCK_COMPATIBILITY.md).

## Runtime features

```bash
mak4 menubar-icons on | off | status [ICON...]
mak4 menubar-icons list
mak4 menubar-icons watch
mak4 menubar-titles on | off | status [APP...]
mak4 menubar-titles watch
mak4 windowbuttons on | off | status [APP...]
mak4 folderpreview on | off | status
mak4 folderpreview watch
```

Supported system icons: sound, Wi-Fi, Bluetooth, battery, Now Playing, Control
Center and keyboard. Wi-Fi uses public CoreWLAN events and the existing native
delegate callbacks, with typed ABI checks, coalesced fresh reads and session
invalidation. `list` reports RSSI and event counters. Native three-bar and KDE
quarter-scale glyphs have different thresholds.

`menubar-titles` changes text in the top screen bar, not window titles or
traffic lights. It retains native layout, tracking and actions. The standalone
menu preview controls geometry. Window buttons are a separate feature; native
macOS apps use the configured reversed Oxygen button color assignment.

Finder folder previews use four background workers, directory-level FSEvents,
coalesced reloads and a bounded image cache. Picking/drawing is shared with the
standalone preview command. Up to four pictures use KDE-style frames, shadows
and path-seeded tilt; other file icons fill unused tiles. Images use ImageIO;
other supported formats use Quick Look and ffmpeg. Thumbnails are cached under
`~/Library/Caches/mak4/thumbnails`. Initial runtime loading relaunches Finder;
subsequent commands reuse the loaded runtime. Stop launch watchers before `off`.

## Cache features

```bash
mak4 appicon --help
mak4 foldericon --help
mak4 folderpreview --help
mak4 theme --help
```

IconServices bitmaps live in `/Library/Caches/com.apple.iconservices.store`.
Cache commands save original/replacement images and checksums in `backups/`.
The root writer validates targets and rolls back interrupted writes. Preserve
backups for restoration. `update BACKUP` covers variants generated later;
`verify BACKUP` checks the live cache; `restore BACKUP` restores saved originals.
Cache eviction and OS updates can require reapplication. Folder custom-icon
mode uses mak4 markers and preserves unrelated custom icons.

## Source and generated files

| Path | Purpose |
| --- | --- |
| `mak4`, `src/cli.sh`, `src/cmd/` | CLI dispatch and feature commands |
| `src/inject/` | Native arm64e Mach/pthread loader |
| `src/iconcache.hpp`, `src/fit.hpp` | Cache access, backups and icon fitting |
| `src/preview.hpp`, `src/finder/` | Folder previews and Finder runtime |
| `src/dock/` | Dock runtimes and shared Oxygen frame renderer |
| `src/buttons/` | Button runtime, controller and watcher |
| `src/menubar/` | Native theming, previews, status events and control channel |
| `config/menubar.json` | Replacement surface configuration |
| `themes/oxygen.tsv` | Icon theme mapping |
| `research/tools/` | REA, Ghidra, probes and admin-pass utilities |
| `research/local/` | Ignored analysis checkouts, Apple binaries and raw sessions |
| `build/`, generated `assets/` | Rebuildable outputs |
| `oxygen/`, `oxygen-icons/`, `kguiaddons/` | Ignored KDE source dependencies |

`make kde-sources` obtains KDE dependencies; `make assets` generates artwork.
Source artwork and licensing metadata stay tracked. Native loads use
content-hashed libraries and scoped sandbox read extensions. Loaded menu
runtimes receive commands on a main-loop CFMessagePort; input and drawing remain
in-process. WindowServer uses its event-driven file channel. Finder launch-time
loading uses LLDB. Unconfirmed loader-worker exit retains mappings safely.

## Verification and reference

```bash
make test        # fast, no foreground windows
make test-live   # foreground suites, run alone with the native bar visible
make test-menu-layout # menu regressions in a controlled normal foreground fixture
make test-panel-reopen # same-PID reopen/window creation and foreground restoration
make test-panel-preview # interactive clicks/AX, focus preservation and clean exit
```

Run foreground AppKit/live interaction tests sequentially with an unlocked,
visible native menu bar. Before fullscreen checks, inspect the current foreground
app; reuse it if it is already fullscreen. Never close T3.
The opt-in native module check opens modules without changing settings:

```bash
research/tools/controlcenter-check PID NEW_OUTPUT_DIRECTORY
research/tools/controlcenter-check PID NEW_OUTPUT_DIRECTORY --module WiFi
```

- [Agent handoff](research/HANDOFF.md): current task state and next gates.
- [Implementation reference](research/NOTES.md): current runtime architecture.
- [REA workflow](research/REA.md): decompilation commands and validated findings.
- [Performance](research/PERFORMANCE.md): measurements, safeguards and open gates.
