# mak4 — a macOS desktop, re-dressed as KDE Oxygen

`mak4` (mac + kde4) turns macOS into the KDE Oxygen look, one piece at a time.
Every feature flips on and off independently from a single CLI:

```bash
./mak4 <feature> on | off | status [args]   # one piece
./mak4 status | on | off                     # every runtime piece at once
./mak4 --help
```

| Feature | Changes | Mechanism |
| --- | --- | --- |
| `dock-background` | Dock background → Oxygen panel | code in Dock |
| `dock-icon` | Finder's Dock tile → KDE logo | code in Dock |
| `dock-trash` | Dock Trash, empty/full → Oxygen | code in Dock |
| `folderpreview` | KDE 4 folder picture previews | code in Finder |
| `windowbuttons` | close/minimize/zoom → Oxygen's window buttons | native code in every GUI app |
| `finder-tweaks` | Finder animations off, search the current folder, no `.DS_Store` on network/USB | Finder preferences |
| `menubar` | menu bar background → Oxygen panel | code in WindowServer |
| `menubar-titles` | experimental app menu title renderer | code in the menu owner |
| `menubar-icons` | sound, Wi-Fi, Bluetooth, battery, now playing, Control Center, keyboard → Oxygen's tray icons | code in ControlCenter and TextInputMenuAgent |
| `theme` | the whole Oxygen icon set | IconServices cache |
| `appicon` | one app's icon, including Apple apps | IconServices cache |
| `foldericon` | folders, special folders, drives, type icons | IconServices cache |

`on` = apply, `off` = restore, `status` = verify. Cache features also take their
own richer commands (e.g. `./mak4 appicon inspect Safari`).

Requirements:
- macOS 14.5 on Apple silicon (the only tested setup) with Xcode Command Line Tools.
- SIP disabled for the Dock and menu bar features.

`make` builds everything into `build/`; `make test` runs the tests without
privileged writes. `make test-inject` exercises native injection into a disposable
arm64e child with `get-task-allow` (requires debugger permission). Run `mak4` as your login user — each command asks for
administrator access itself when it needs it. After cache changes,
`./mak4 appicon refresh` restarts Finder and the Dock.

## Layout

```
mak4                 the single CLI
Makefile             one build tree -> build/
src/
  cli.sh             build + elevation helpers (elevate, elevate_run)
  inject.sh          loads Dock/app runtimes (native; LLDB at launch) and talks to them
  inject/            task_for_pid loader + arm64e Mach/pthread bootstrap
  iconcache.hpp      cache lookup, backups, validated root writer, verification
  fit.hpp            measured fitting, targets, size audits
  appicon.cpp foldericon.cpp folderpreview.cpp     cache cores
  preview.hpp        folder-preview picking and drawing (CLI and runtime)
  cmd/               the cache front-ends mak4 dispatches to
  dock/
    tile.cpp         Finder-tile and Trash runtime (one shared code path)
    background.cpp   Oxygen Dock panel runtime
    frame.hpp        Oxygen panel (KSvg FrameSvg) renderer
    port.hpp call.cpp  the runtimes' message port and its client, build/dock-call
    image.hpp export.cpp
  finder/
    preview.cpp      live folder previews runtime (loaded into Finder)
  buttons/
    runtime.cpp      Oxygen window buttons runtime (any AppKit app)
    export.cpp       renders assets/oxygen-buttons from Oxygen's code + kguiaddons' KColorUtils
    controller.mm    native app commands + event-driven launch watcher
    service.sh       login-user launch agent
  menubar/
    runtime.cpp      Oxygen menu bar runtime (loaded into WindowServer)
    inject.sh        the privileged WindowServer loader
    icons.cpp        Oxygen status icons (loaded into ControlCenter and TextInputMenuAgent)
assets/              generated from the KDE checkouts by `make assets` (gitignored):
  oxygen/ icon set   oxygen-panel/ panel frame   oxygen-buttons/   oxygen-tray/ status icons
assets/sources/      source artwork (e.g. the iOS 6 Settings icon)
backups/             one backup per target: original = Apple default, replacement = current
themes/oxygen.tsv    the icon theme table    profiles/  tests/  research/
oxygen/ oxygen-icons/ kguiaddons/   KDE checkouts (`make kde-sources`, gitignored)
```

## How the cache features work

IconServices renders every icon variant into
`/Library/Caches/com.apple.iconservices.store/UUID.isdata`: a 36-byte v5 header
then premultiplied RGBA8 pixels. That cache lives outside the sealed system
volume. The cache features:
1. Resolve a target's bitmaps through `ISIcon` and
   `ISIconCache findStoreUnitForIcon:…`, generating them first.
2. Save originals, replacements and SHA-256 checksums to a backup directory.
3. Overwrite the pixels in place as root. The writer refuses unexpected names,
   links, layouts or contents, and rolls back on failure.

`off`/`restore BACKUP` puts the originals back; `status`/`verify BACKUP` checks
the live cache. Each backup holds both looks (the Apple default and the current
Oxygen one), so keep the backups.

Each variant is a separate bitmap: appearance × selected × background style × size
× scale. Variants macOS renders later come from Apple's artwork; `update BACKUP`
themes them. Bitmaps are content-addressed, so targets with identical Apple
artwork share a file; `theme` records the shares in `exclude.txt`. Cache eviction
or macOS updates can bring stock icons back; reapply or run `update`.

### appicon

```bash
./mak4 appicon set [--size small|large|match] APP IMAGE|DIR [BACKUP]
./mak4 appicon update|verify|verify-size|restore BACKUP
./mak4 appicon inspect APP
./mak4 appicon render APP OUT.png
./mak4 appicon refresh
```

`APP` is a path or bundle ID; ImageIO reads the image (including WebP). Size
modes: `large` (default) fits the whole image to the canvas; `small` fits the
image's opaque body to stock System Settings' measured body per size
([`profiles/macos14-settings.tsv`](profiles/macos14-settings.tsv)); `match` fits
into this app's own bitmaps (as `foldericon` does; `theme` uses this).

Applied now: System Settings uses the iOS 6 icon
([`assets/sources/IOS_6_Settings_icon_iPad.webp`](assets/sources));
restore with `backups/settings`. foobar2000 uses its earlier logo
(`backups/foobar-previous-logo`).

### foldericon

```bash
./mak4 foldericon set [--fit match|canvas] [--for TARGET] [IMAGE|DIR] [BACKUP]
./mak4 foldericon update|verify|verify-size|restore BACKUP
./mak4 foldericon inspect [TARGET]
./mak4 foldericon render OUT.png [SIZE] [TARGET]
```

| TARGET | Icon |
| --- | --- |
| `folder` (default) | every plain folder |
| `type:UTI` | a type icon, e.g. `type:com.apple.home-folder`, `type:com.apple.trash-full` |
| `PATH` | what IconServices resolves for that path, e.g. `/` (Macintosh HD) |

The default image is Oxygen's `places/folder`; applied now in `backups/folder-oxygen`.
`set` refuses to stack on an applied image; restore first. Special folders resolve
by type (UTIs in `CoreTypes.bundle`'s Info.plist). Not covered: dotted folder names
(per-extension icons), the Finder sidebar (SF Symbols), and folders with a Get-Info
custom icon.

**Sizing** — `match` (default): a body is the bounding box of pixels with alpha ≥ 128
(excludes shadows); the source body is fitted inside each Apple bitmap's body,
aspect-ratio preserved, whole-pixel centred; from a directory of sizes the one
needing the least downscaling wins; the plan goes to `BACKUP/layout.tsv`.
`--fit canvas` fits the whole image. `verify-size` audits the live cache (plan and
pixel-mass checks; worst cases over 1,750 bitmaps: 0.22 px, −4.2% / +2.3%).

### theme

```bash
./mak4 theme on   [NAME...]      # apply every entry (or those whose target matches NAME)
./mak4 theme off  [NAME...]      # put Apple's icons back
./mak4 theme status [NAME...]    # byte-for-byte and measured-size audit
./mak4 theme list
./mak4 theme update [NAME...]    # theme variants macOS rendered since, then apply
DRY_RUN=1 STATE=/tmp/x ./mak4 theme on   # prepare and audit only
```

[`themes/oxygen.tsv`](themes/oxygen.tsv) has one tab-separated line per target:
`KIND TARGET CATEGORY/NAME NOTE` (`#?` lines are disabled suggestions). It covers
places, drives, Apple apps (mapped to KDE counterparts) and installed third-party
apps. Targets already themed by another backup are kept. Backups go to
`backups/oxygen-theme/<target>`.

[`assets/build-oxygen.sh`](assets/build-oxygen.sh) regenerates
`assets/oxygen/CATEGORY/NAME/SIZE.png` from the `oxygen-icons` checkout (needs
`rsvg-convert`). The icons are LGPL-3.0-or-later (`assets/oxygen/COPYING`).

**KDE sources and assets.** Nothing KDE ships is kept in this repo. `make` clones
three upstream checkouts beside the sources (`make kde-sources`, gitignored):
`oxygen` (invent.kde.org/plasma/oxygen: Plasma theme, colours, look-and-feel),
`oxygen-icons` (the icon theme) and `kguiaddons` (KColorUtils for the window
buttons). The Oxygen look-and-feel (`oxygen/lookandfeel/org.kde.oxygen`) takes its
Plasma theme from the first and its icon theme from the second. Every asset drawn
from them is generated into `assets/` when missing (`make assets`, gitignored; needs
Qt6 and `rsvg-convert`); `make update-oxygen` pulls all three and regenerates
everything. The panel pieces are rendered with QtSvg from
`desktoptheme/oxygen/widgets/panel-background.svg` (corners at 2x, gradient centres
and stretched borders with 1024 samples, element sizes rounded as KSvg does).

### folderpreview

```bash
./mak4 folderpreview on | off | status      # every folder, drawn live by Finder
./mak4 folderpreview watch                  # keep it on across Finder restarts (foreground)
./mak4 folderpreview render DIR OUT.png     # render one preview to a PNG
./mak4 folderpreview set|clear|watch DIR... # older: previews as custom icons
```

`on` loads a runtime into Finder (like the Dock features) that draws the preview for
every plain folder on a local disk: no custom icon, not a special folder or package.
Folder icons answer Finder from memory, about 1 µs a request against ~19 µs for
IconServices' own folder icon. Thumbnails are rendered by four background workers at
utility priority (32 new folders: 1.6 s with one worker, 0.5 s with four). Hidden files
such as `.DS_Store` don't count as changes, so moving a window redraws nothing.
Nothing is written to the folders or the icon cache. The first `on` in a Finder
relaunches it once (about 10 s), so that the runtime is in place before Finder draws
any folder; after that `on`/`off`/`status` take milliseconds and never restart it.
Previews render on a background thread — the main thread only answers the folder
icon requests, measured at 0 `preview::` frames in `sample Finder` — and are redrawn
within about a second when a folder's files change (FSEvents, like KDE's KDirWatch).
Finder restarts drop the runtime; `watch` reloads it into each new Finder as it
launches. A Finder relaunch triggered by other features no longer needs a dock-icon
reapply: the Dock runtime hooks `-[Tile removeReplacementAppImage]` and `-[Tile
setImage:]` and puts the logo back itself (see `dock-icon`).

The preview itself: a 2×2 tile layout (up to four pictures, one filling the area when
only one) with native margins. It examines at most 500 entries (hidden files skipped;
symlinks and empty files skipped), falls back into `VIDEO_TS`, passes over a file whose
thumbnail fails until four pictures are found, and covers every format KDE previews by
default (all thumbnailers but text): images (raw, HEIF, AVIF, WebP, SVG, PSD...),
videos (Quick Look, or ffmpeg for e.g. Matroska and WebM, a frame 20% in), audio cover
art (FLAC read by mak4, AVFoundation for MP3/M4A/AIFF/WAV, ffmpeg for the rest; a track
without art has no picture), PDF/PostScript, fonts, EPUB and OpenDocument. When a
folder has fewer than four pictures, its first other files fill the remaining tiles
with their ordinary icons (a mak4 addition; KDE leaves them out). There is no file size
limit (a huge image only costs time once, and that run is cached). Thumbnails are
cached like KDE's `~/.cache/thumbnails` (128/256/512/1024 px pools) in
`~/Library/Caches/mak4/thumbnails`, so a cached preview renders in milliseconds. Images
are decoded with ImageIO directly; the rest use Quick Look, then ffmpeg for videos it
cannot open. Each picture is shrunk to fit its tile with a white rounded frame of
width/85 around it when its corners are opaque, a 50% shadow and a ±8° tilt seeded by
the file's path. The drawing follows KDE 4.14's folder-thumbnail slave, so the look
matches KDE 4. With `set`, the preview is instead written as the folder's custom icon
(`Icon\r`) with an `xattr` marker; custom icons without the marker are never touched,
and git work trees are skipped unless `--include-git`. No administrator access is
needed. See [`research/PERFORMANCE.md`](research/PERFORMANCE.md) for the benchmark.

### windowbuttons

```bash
./mak4 windowbuttons on | off | status [APP...]   # all GUI apps, or named apps
./mak4 windowbuttons watch                         # foreground launch watcher
make benchmark-buttons                            # disposable AppKit app benchmark
make update-oxygen                                # pull the KDE checkouts, re-render all artwork
```

Oxygen's close, minimize and maximize buttons replace the traffic lights, with
Oxygen's states: inactive window, hover (only the button under the pointer: red glow
for close, blue for the others), pressed and disabled. Dark-appearance windows get the
dark set (`OxygenDark.colors`); the drawing follows KDE 4.14's kwin Oxygen client
(20 px buttons, close on the Window palette, the others on Button, KDE 4's inactive
contrast and tint), audited against kde-workspace KDE/4.11 and kdelibs KDE/4.14. Native
macOS apps get the **reversed** colour set: any `com.apple.*` bundle, plus foobar2000
(`com.foobar2000.mac`), because these apps draw a transparent title bar over the
desktop, so the usual set would disappear against it. A dark appearance gives them the
light buttons, and the reverse. All other apps keep the usual set. The bundle
identifier decides this; the check runs once per process. The images are rendered by
[`src/buttons/export.cpp`](src/buttons/export.cpp) from Oxygen's own drawing code
(`oxygenbutton.cpp`, `oxygendecohelper.cpp`, `oxygenhelper.cpp`) and KDE's colour
maths built from source (the `kguiaddons` checkout's `KColorUtils`, LGPL), with the
Oxygen colour scheme. The runtime hooks `-[_NSThemeWidgetCell updateLayerWithFrame:inView:]`.
The native controller handles sandboxed apps too: its worker consumes read extensions
only on the first load and calls the runtime directly when a message port is unavailable.
No button command uses LLDB or a separate token helper. Repeated applies keep the image
cache; redraws cache each view's button kind and skip unchanged layer contents. New
builds release earlier button hooks before taking over, so `off` restores AppKit.
With no app names, `on` also installs an event-driven login-user launch watcher;
`off` removes it. Named-app commands do not install a watcher. Entitlement inspection
is unnecessary: the loader supplies the same narrowly scoped read extensions on every
initial load, including unsandboxed apps, and reuses them in the watcher.

### finder-tweaks

```bash
./mak4 finder-tweaks on | off | status
```

Finder preferences, read at launch, so `on`/`off` relaunch Finder (mak4's Finder
runtimes come back with it): `DisableAllAnimations`, `FXDefaultSearchScope=SCcf`
(Finder's own search looks in the current folder), and `DSDontWriteNetworkStores` /
`DSDontWriteUSBStores`. The previous values are kept in `backups/finder-tweaks/previous`
and restored by `off`. Not part of `mak4 on/off`.

### menubar-icons

```bash
./mak4 menubar-icons on | off | status [ICON...]   # all icons, or the named ones
./mak4 menubar-icons list                          # what each icon shows now
./mak4 menubar-icons watch                         # put them back after restarts (foreground)
make update-oxygen                                 # pull the KDE checkouts, re-render all artwork
```

ICON: `sound wifi bluetooth battery nowplaying controlcenter keyboard`. The menu bar's
status icons become what Plasma's system tray shows with the Oxygen look-and-feel:
`oxygen-icons`' symbolic applet icons (`applets/22x22`, drawn at their 22 px design
size), recoloured the way KSvg does with the Oxygen Plasma theme's text colour
(`oxygen/desktoptheme/oxygen/colors`), and picked by Plasma's own rules:

| ICON | Shows | Rule (Plasma applet) |
| --- | --- | --- |
| `sound` | `audio-volume-muted/low/medium/high` | muted or 0, ≤25%, ≤75%, more (plasma-pa) |
| `wifi` | `network-wireless-connected-00…100`, `-disconnected`, `-off` | signal 2×(RSSI+100)% in quarters (plasma-nm) |
| `bluetooth` | `network-bluetooth`, `-activated`, `-inactive` | on, a device connected, off (bluedevil) |
| `battery` | `battery-000…100`, `-charging`, `battery-100-charged` | 10% steps; on AC; full on AC (powerdevil) |
| `nowplaying` | `media-playback-playing/paused` | MediaRemote's playing state (mpris) |
| `controlcenter` | `go-up` | the system tray's expander |
| `keyboard` | the layout's short name, e.g. `tr` | the keyboard-layout applet's label |

`on`/`off` with names change only those icons; the ones that are on are remembered
(`$TMPDIR/mak4/menubar-icons.on`) for `status` and `watch`. Part of `mak4 on/off/status`.
The icons are meant for the dark Oxygen panel (`menubar`).

**Performance.** mak4 tracks every state itself, from the system's events: CoreAudio
property listeners (default output, volume, mute), powerd's notify(3) keys (percentage,
power source), a private CoreWLAN client (power, link, signal), IOBluetooth power and
connection notifications, and MediaRemote's playing notification. Nothing polls. An
event costs a property read and a compare; a layer is touched only when the icon
actually changes. Wi-Fi reports coalesce into the newest pending level before a
main-thread drain, including bursts that return to the displayed level. `list`
reports the last direct RSSI read, callback count and monitoring errors; a zero
callback count does not establish live signal tracking. On supported Control
Center builds, verified native UI-state and scan-result callbacks also trigger
coalesced reads; their original behavior is forwarded and restored on off.
`make test-menubar-wifi-native` checks that lifecycle without touching live apps.
macOS's own work for a replaced icon is switched off rather than drawn
over. ControlCenter's items are SwiftUI hosting views that re-render from `-layout`;
for a replaced item that layout is skipped, so SwiftUI no longer re-evaluates or
redraws it (measured on the Sound item over 40 volume changes: 57 layouts, 16.3 ms
with Apple's icon; 0.33 ms with Oxygen's). Apple's view stays in place, transparent,
for clicks, menus and accessibility: ControlCenter `lockFocus`-es it, so hiding or
removing it crashes ControlCenter. `controlcenter` keeps Apple's view live, because
SwiftUI also shows the camera/microphone privacy dot there; only its static glyph is
made transparent after a layout. In TextInputMenuAgent, `-[TIMPrivate titleImage]`,
where Apple renders the input-source image anew on every call, is replaced: one cached
image per input source. ControlCenter's own modules keep observing the same state for
the Control Center panel; that is not changed.

### menubar-titles (experimental)

```bash
./mak4 menubar-titles on Finder             # one named menu owner
./mak4 menubar-titles on                    # currently running regular GUI apps
./mak4 menubar-titles status [APP...]
./mak4 menubar-titles off [APP...]
./mak4 menubar-titles watch                  # foreground launch watcher; Ctrl-C stops
```

This replaces `NSMenuBarItemView`'s title drawing with mak4's own cached CoreText
renderer inside the app. AppKit keeps the menu model, layout, tracking,
accessibility, submenus and action routing. Clicks and shortcuts use their existing
path. Title text takes `assets/oxygen-tray/colors`' `text=R,G,B` theme color;
disabled titles are dimmed. Dynamic titles, attributed text, font changes and
native truncation bounds invalidate the per-view cache. Removing a view frees its
cached line. Applying a newer runtime releases the previous drawing hook first;
restoring reproduces stock title pixels.

The native controller handles sandboxed apps with a scoped read extension and
records the runtime path against the process's birth time, so `off` and `status`
can reach an earlier build after recompilation. Nothing polls for title changes.
`watch` observes GUI app launches; stop it before turning titles off. No login
service is installed. This experimental feature is opt-in and is outside the
standard `mak4 on/off/status` set.

It is a component of the menu-bar replacement, not a complete replacement.
Apple's logo, selection highlights, clock and third-party status items still use
their current renderers. The existing `menubar` and `menubar-icons` features supply
the Oxygen background and system tray icons. The current implementation targets
the AppKit APIs verified on macOS 14.5, Apple silicon.

`make test-menubar-titles` checks the real AppKit menu view, native menu actions
and shortcuts, changing titles/fonts, RTL and Unicode text, pixel-exact restore,
and a seven-round drawing comparison that fails when mak4's median is slower.
`make test-menubar-titles-native` tests loading, sandbox extensions, idle draw
counts and restoring across runtime rebuilds in disposable apps.
`make test-menubar-layers` checks background lifecycle events with real
CoreAnimation layers. Measurements and their limits are in
[`research/PERFORMANCE.md`](research/PERFORMANCE.md).

### Independent menu surface (preview)

```bash
./mak4 menubar-preview on Finder
./mak4 menubar-preview status Finder
./mak4 menubar-preview off Finder
```

Activate Finder to see the preview. Edit `config/menubar.json`, then apply again
to change its height, font, colors or position. `edge` accepts `top`, `bottom`
or `floating`; floating placement uses `x`, `y` and `width`, in points measured
from each screen's bottom left corner. Height is bounded to 18–96 points.
The default is a 32-point bar at the bottom of each display.
`appleMenu` includes AppKit's real system menu in the surface.

This is a separate panel with cached CoreText lines, event-driven menu updates
and direct access to the app's original menu models and actions. The shared
native controller handles loading, sandbox extensions and restoring across
builds. Loaded menu runtimes accept subsequent configuration commands through
their main-loop message port, avoiding another injected worker for each command.
It keeps the native bar available while the replacement is developed.
Native mouse and arrow-key events switch root menus without polling; standard
accessibility press/cancel also work. Status items, native screen reservation
and complete performance parity remain unfinished. It is outside the
standard runtime feature set. `make test-menubar-bar` exercises layout, menu
mutations, original actions, submenu tracking, accessibility and removal.

The reproducible Ghidra/REA workflow, Claude/OpenCode helpers and local project
paths are documented in [`research/HANDOFF.md`](research/HANDOFF.md).
`research/tools/rea` runs the pinned REA checkout locally; its MCP mode needs no
agent restart or global registration. See [`research/REA.md`](research/REA.md).

### Status item surfaces (preview)

```bash
./mak4 menubar-status-preview inspect ControlCenter
./mak4 menubar-status-preview on APP
./mak4 menubar-status-preview refresh APP
./mak4 menubar-status-preview off APP
```

Use an explicit running app name or `--pid PID`. This preview moves standard
AppKit status buttons owned by that app into themed panels using the same JSON
position and background. It preserves native menu models and button actions,
centers the original 24-point content inside a 24–96-point panel, and restores
the original views on `off`. Width changes trigger coalesced layout work, and
new items are adopted from native window visibility events. `refresh` explicitly
rescans an owner. There is no idle polling.

Custom views (`item.view`, such as Control Center's SwiftUI items and
Caffeine's legacy item) are skipped by default. `"customViews": true` in
`config/menubar.json` also moves them: the whole native root moves, so the view
keeps handling its own clicks, its popovers anchor to the panel, and a popover
open during `off` moves back with the item. `custom=N` in the reply counts them.
Control Center's native module popup has also been tested at top, bottom and
floating positions. A scoped public window-setter hook flips or bounds its
placement while preserving native content, size and the measured ten-point shadow
margin. `hosted=0` means no items moved. Native Cmd-drag starts when the host
overlaps the native bar; it is refused elsewhere because native WindowServer
dragging would treat the cursor as removing the item. The original top-bar placeholders
and screen reservation remain, so this is not yet a complete replacement.
`inspect` reports native view classes without moving them; its bounded JSON
explicitly reports omitted windows. `make test-menubar-status` checks native
actions, popup anchors, dynamic widths, tracking teardown and exact restoration.
`make test-menubar-status-native` verifies live loading and restoration in
signed ordinary and sandboxed disposable owners.
`make test-menubar-multi-owner` verifies native interleaving with two real owners.
Fitting native slots retain their cross-owner spacing; `packedGroups` reports
local compaction when slots cannot fit. Shared ordering on compressed bars is
still unfinished. For an opt-in real Control Center check, run
`research/tools/controlcenter-check PID NEW_OUTPUT_DIRECTORY`; it opens the
native module without changing settings and restores the previous configuration.
Recorded checks and remaining compatibility gaps are in
[`research/controlcenter-compatibility-2026-10-17.json`](research/controlcenter-compatibility-2026-10-17.json).

## Dock, Finder and menu bar features

These load a small C++ library into the live process and change its layers (or, in
Finder, the folder icons it is handed); nothing on disk in Apple's bundles changes.
Ordinary Dock, app and WindowServer loads use `build/mak4-inject`: `task_for_pid`,
a new Mach bootstrap thread, and `pthread_create_from_mach_thread` to run `dlopen`
on a proper pthread. The loader checks the shared-cache identity and uses arm64e
authenticated thread-state and function pointers. It never pauses existing threads.
Dock and unsandboxed app commands then use CFMessagePort; sandboxed button commands
use the native worker, and WindowServer uses its sandbox-compatible event-driven file
channel. Finder launch-time loading still uses LLDB. `MAK4_INJECTOR=lldb` selects the
LLDB loader for Dock and menu bar diagnostics; window buttons always use the native
controller. Worker mappings are reclaimed only after confirmed worker exit; a timed-out
worker's mappings remain to avoid unmapping running code. Debugger permissions and
existing SIP/library-validation requirements still apply.

Repeated Dock and menu bar applies reuse decoded panel pieces and rendered images.
The Dock uses GPU nine-slice resizing during animation and a single resettable timer
for the final exact render; display scale is refreshed on display reconfiguration,
rather than querying the display mode on every layout.
All have `on`/`off`/`status`;
the Dock features add `watch` (reapply after Dock restarts), `menubar` adds
`refresh` and `dump`. The menu bar runtime follows layer creation, bar geometry
and display changes without a periodic context scan; only a WindowServer
restart (logout) clears it, after which `mak4 on` or `mak4 menubar on` re-applies.
The Dock features survive a Dock restart only when `watch` (or `mak4 on`) runs again.
`dock-icon` additionally hooks `-[Tile removeReplacementAppImage]`/`-[Tile setImage:]`
so the Finder logo survives Finder quits and appearance changes without any reapply.
The Dock features need debugger permission; `menubar` installs into
`/Library/GPUBundles` and runs inside WindowServer as root (SIP off,
library-validation off). See [`research/NOTES.md`](research/NOTES.md) for the
reverse-engineering notes, including the in-progress work to move the bar to the
bottom and the Dock to the top. 

```bash
./mak4 dock-icon on
./mak4 dock-background on
./mak4 dock-trash on
./mak4 menubar on
./mak4 status          # every runtime feature's state
./mak4 off             # turn them all off
```
