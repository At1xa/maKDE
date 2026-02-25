# Notes

Reference facts for macOS 14.5 (23F79), Apple silicon (Mac14,7), SIP disabled, authenticated root enabled.

## IconServices cache

- **Files:** `/Library/Caches/com.apple.iconservices.store/UUID.isdata`.
  - Header (36 bytes): three uint32 (version 5, payload bytes, scale), then six floats (point w/h, minimum w/h, icon w/h).
  - Pixels: premultiplied RGBA8; pixel size = point size × scale.
- **Lookup:**
  1. Build an `ISIcon` (`initWithURL:`, `initWithType:` or `initWithBundleURL:`).
  2. Call `generateImageWithDescriptor:` to render missing variants.
  3. Resolve the UUID with `ISIconCache findStoreUnitForIcon:descriptor:UUID:validationToken:`.
  - The per-user `store.index` (`$DARWIN_USER_CACHE_DIR/com.apple.iconservices`) is a bounded LRU view, so never rely on it alone.
- **Writing:** overwriting the pixels in place with the header kept is picked up by new processes.
- **Descriptors:** a variant is keyed by its `ISImageDescriptor` digest.
  - Variants in use: appearance {0,1,2} × selected {0,1} × backgroundStyle {0 Finder, 1 `NSWorkspace iconForFile:`} × size {16,18,24,32,48,64,96,128,256,512} × scale {1,2}.
  - A descriptor requested for the first time is rendered from Apple's resources, hence `update`.
- **Shared files:** bitmaps are content-addressed. Targets with identical Apple artwork share files: Downloads/Drop Box (28), `/`/internal volumes (14), the MacBook model types (14), audio CD/CD (10), DVD/CD (1).
- **Folders:**
  - A plain folder resolves to `ISGenericFolderIcon` (`public.folder`).
  - A name containing a dot resolves to `ISTagIcon` (per-extension icon).
  - `/` resolves to `ISCustomIcon`, and the Data volume to `ISVolumeIcon` (`com.apple.storage-internal`).
  - Special folders resolve to `ISTypeIcon` by UTI.
- **Source-level overrides don't work:**
  - The sealed volume blocks editing `CoreTypes.bundle`.
  - LaunchServices ignores a third-party bundle exporting `public.folder`.
  - `+[ISCustomIconManager overrideTypeMapping]` is a constant empty dictionary.
- **Measured bodies** (alpha ≥ 128):
  - Apple folder at 256 px: 236×197 at (10,31).
  - Oxygen folder, hidef SVG at 1024 px: 920×765.
  - Stock Settings and Finder Dock image: 206×206 at (25,25) on 256 px.
- **Size audit:** after resampling, thin or soft artwork crosses a threshold box differently, so the audit uses alpha-weighted centre and alpha mass. Measured worst cases over 1,750 bitmaps: centre 0.224 px, mass 0.958–1.023.

## Folder previews

Source: KDE 4.14 `kde-runtime` `kioslave/thumbnail/thumbnail.cpp` (`thumbForDirectory`, `drawSubThumbnail`, `drawPictureFrame`, `createSubThumbnail`); Dolphin 4.14 only lists `directorythumbnail` in `PreviewSettings/Plugins`. The layout uses `tiles = 2` (four pictures).

One algorithm lives in `src/preview.hpp`; the folderpreview CLI and the Finder runtime share it. It shows the file types KDE previews by default (`previewable()`, every thumbnailer except text), it skips symlinks and empty files, it skips a file whose thumbnail fails until four pictures are found, and it has no size cap. Images are decoded with ImageIO directly (Quick Look covers the rest, then ffmpeg for videos it cannot open). The drawing is KDE 4's (frame width/85, per-file tilt seed). Folders with fewer than four pictures fill the remaining tiles with their ordinary icons (a mak4 addition; KDE leaves them out). Constants are in the README; measured medians and the live Finder timing are in `research/PERFORMANCE.md`.

## Finder folder previews (runtime library loaded with LLDB)

- **Hook:** Finder gets folder icons from `[ISIconFactory initWithURL:]` (main thread and the `TIconFetcher` queues). Plain folders come back as `ISGenericFolderIcon`; custom-icon, special folders and packages are other classes, so they are left alone. The runtime returns one icon object per path: a dynamic subclass of `ISImageBagIcon` (`[ISIcon initWithImages:]` with `IFImage initWithCGImage:scale:`) whose `imageForDescriptor:`/`imageForImageDescriptor:` answer from a bag of rendered sizes.
- **Never forward to the IconServices icon:** Finder prepares images on the object it holds. Answering from the original `ISGenericFolderIcon` returns placeholders, and Finder re-requests forever (Finder at 200% CPU, main thread starved). Fall back to the subclass's own bag (the plain folder's images) instead.
- **Redraw:** `-[TBaseBrowserViewController reloadIconsInView]` (icon, list, column, gallery and desktop controllers all implement it) makes views ask their icons for images again; `setNeedsDisplay` and `NSWorkspace noteFileSystemChanged:` don't. Finder asks for images on the main thread many times per draw, so a missing size is queued to a worker and the reload is coalesced (150 ms).
- **Content changes:** Finder does not refetch a folder's icon when files inside it change, so the runtime runs one directory-level FSEvents stream on `/` and re-checks folders it has previews for (folder mtime plus the pictured files' size/mtime).
- **Loading early:** icons Finder fetched before the hook stay plain, so mak4 relaunches Finder once: `process attach --name Finder --waitfor`, break on `NSApplicationMain`, `dlopen`. In an lldb `-s` script, `breakpoint delete` asks for confirmation and eats the next line (use `--force`), and `thread select 1` after a waitfor attach ends the script.
- **Dock side effect:** when Finder quits, the Dock's own code (main queue) calls `-[Tile removeReplacementAppImage]` (Swift class `Tile`, superclass of `DOCKDesktopTile`) on the same Finder tile object, which runs `-[DOCKTileLayer _removeReplacementAppImage]` and `_resetSavedImage`. The tile is not recreated. `tile.cpp` hooks `removeReplacementAppImage` and `setImage:` (a new tile, appearance changes) and puts the replacement back, so no shell reapply is needed. An appearance change calls `setImage:` on every tile but keeps replacements; it does rebuild `Dock.FloorLayer`'s sublayers (the background re-inserts its layer in the layout hook).
- **Menu bar material:** WindowServer un-hides `SLMenuBarBackdropLayer` on its own (within seconds, e.g. on app switches) but leaves its opacity alone, so the runtime sets opacity 0.

- **Formats and speed:** the preview takes every thumbnailer KDE enables by default (`PreviewJob::defaultPlugins()`, all except text), and it skips files whose thumbnail fails until four are drawn. Quick Look covers most formats; Matroska/WebM fall back to Homebrew ffmpeg. Thumbnails are cached on disk (KDE pools 128/256/512/1024, file mtime stamped on the PNG). An `ISImageBagIcon` resamples non-exact sizes on every request (~50 µs; exact ~3 µs), and IconServices' own folder icon costs ~19 µs a request, so the runtime caches each answer per request size (~1 µs).
- **Relaunch loads everything:** relaunching Finder drops all its runtimes, so when any Finder runtime is missing mak4 loads all of them (`finder-preview`, `buttons-Finder`) in the launch-time attach and switches back on what was on.

### Thread-safety and cache audit (Task 4)

Re-read `src/finder/preview.cpp` for locking, memory growth and main-thread work:

- **Lock discipline is sound.** One `std::mutex` guards the shared `entries`
  map, the `jobs` queue and `cacheBytes`; a second (`plainLock`) guards the
  `plainResolved` bag. Neither lock is held across a render, a Quick Look call or
  a disk read, so workers never serialize on I/O behind a lock.
- **Nothing runs on Finder's main thread.** `choose()`, `signature()`,
  `thumbnail()` and `renderPreview()` run only on the four long-lived `std::thread`
  workers or the FSEvents dispatch queue. `sample Finder` during a live render
  shows zero main-thread `preview::` frames (the earlier
  "main-thread frames" count was a sample-format awk false positive; thread headers
  like `1234 Thread_5678` have no colon). The only ImageIO frames on the main
  thread are one-time IconServices/AppKit placeholder-resource loads and the
  window-buttons runtime's window `loadImage` — not folder previews.
- **Caches are bounded and self-repairing.** `resolved` and `plainResolved` are
  capped at 16 entries; on release the backing images are dropped. `entryLimit` is
  4096 folders, `cacheLimit` 128 MiB of thumbnails. Evicted entries come back on
  the next Finder request (the workers re-run `choose`/`signature`), so a bounded
  cache never leaves a folder permanently plain.
- **The type lookup is cached.** `utiFor()` keeps one UTI per file extension per
  thread, so `previewable()`, `isVideo()` and `conformsTo()` do not query the type
  database again for an extension they have already seen.
- **Finder relaunches** re-create the runtime; the shared state starts empty and
  the counters (`* folders seen`) are cumulative over the process, not the runtime.

## Finder search (Cmd-F) — the terminal fzf feature was removed; kept for a future in-Finder search

- File > Find is `cmdFindFile:` with a nil target; only `TGlobalWindowController` implements it (Find by Name is `cmdAlternateFindFile:`, toolbar focus `cmdSetFocusToSearchField:`). A probe dylib that dumps `NSApp.mainMenu` items with their actions found it.
- Testing: a System Events keystroke goes to the frontmost app (it may not be Finder); clicking the menu item through Accessibility works with Finder in the background.

## Window buttons (any AppKit app)

- KDE 4 vs modern Oxygen (kde-workspace KDE/4.11 `kwin/clients/oxygen`): buttons 20 px (modern 21), shadow/glow shifted −1.4 (modern −0.2), no +1 slab offset, glyphs drawn in a 22-unit window, close uses Window/WindowText while the others use Button/ButtonText, inactive text is the Inactive palette with KDE 4's contrast reduction (not Disabled), and KDE 4's 12-step `tint`.
- Never call a variadic selector (`initWithObjects:`) through the fixed-argument `msg` helper: arm64 passes variadic arguments on the stack, so it crashes.

- The traffic lights are `_NSThemeWidget` views; `-[_NSThemeWidgetCell updateLayerWithFrame:inView:]` sets the layer contents. Replacing the contents (gravity center, no masking) with the Oxygen image works in Finder and TextEdit. AppKit hovers all three together, so each button gets an `NSTrackingArea` for per-button hover.
- Sandboxed apps: `dlopen` from mak4's state dir fails with "file system sandbox blocked open()". An unsandboxed helper issues `sandbox_extension_issue_file("com.apple.app-sandbox.read", dir)` tokens; the app consumes them with `sandbox_extension_consume` via LLDB before `dlopen`. They also can't register CFMessagePort names, so commands go through an exported `mak4_buttons_call` via LLDB.
- Oxygen's `windecoButton` calls `setWindow(0,0,18,18)` after `translate(0,1)`; Qt applies world transforms in window units, so the port scales first.

## Dock (runtime library loaded with LLDB)

- **Loading:** the library must be built `-arch arm64e` (boot-args `-arm64e_preview_abi`). Use `SBExpressionOptions.SetTrapExceptions(False)` so handled C++ exceptions don't stop the expression.
- **Attach cost:** ~4 s, almost all symbol loading for ~476 images. `symbols.enable-lldb-index-cache true` plus `symbols.enable-external-lookup false` (no Spotlight dSYM search) roughly halves it; `target.preload-symbols false` does nothing. So mak4 only attaches to `dlopen`; the runtime's constructor opens a CFMessagePort (`org.mak4.<dylib stem>`) on the Dock main run loop and `build/dock-call` drives it (~20 ms). The Dock is not sandboxed, so registering the port works.
- **Two runtimes in one Dock:** dyld coalesces weak/inline symbols across images, so per-runtime entry points must have internal linkage (`static`), or one runtime's port answers with the other's handler. A rebuilt runtime is loaded from a content-hashed copy, since `dlopen` of an already-loaded path returns the old image.
- **Finder tile:**
  1. `DOCKInstallTransaction.dockContents` gives a row with `type == finder`.
  2. Look up its `id` with `tileForIdentifer:` (Apple's spelling); the ids are dynamic.
  3. That returns a `DOCKDesktopTile` with bundle id `com.apple.finder`.
  - `setReplacementAppImage:` (CGImage) / `removeReplacementAppImage` set and clear the image.
- **Background:** `Dock.FloorLayer` named `floor`.
  - Layers to hide: ivars `_materialLayer`, `_shadowLayer`, `_innerRimLayer`, `_rim`, `_captureOnlyLayer`.
  - Geometry follows `layoutSublayers`. Resize it with `updateFrame:tileSize:`; setting `bounds` doesn't resize.
  - The Dock lays the floor out every frame while its length animates (~20 layouts per app launch or quit). An exact panel render is ~8 ms of main-thread time, so the runtime nine-slices the last exact image (`contentsCenter`) during the animation and renders exactly once, 150 ms after the geometry settles.
- **Trash:** `DOCKTrashTile`, ivar `_trashFull`. Hook `changeState:` (BOOL) to follow empty/full.
- **Autohide:** use the CoreDock SPI (cDock author's gist) to reveal the Dock for live captures.
- **References:** cDock source and the cDock 5.3.6 binary's ObjC metadata (w0lfschild / jslegendre).

## Oxygen panel frame (KSvg FrameSvg)

- **Source:** `oxygen/desktoptheme/oxygen/widgets/panel-background.svg`.
  - Prefixes: `north|south|west|east`, each with `mask-` pieces.
  - Hints: `hint-stretch-borders`, `PREFIX-hint-compose-over-border`.
  - The panel is black with alpha 0–178.
- **Composition:** draw the centre over the whole frame, apply the mask with DestinationIn, then draw the enabled borders.
  - The mask centres are solid opaque black, so they are filled instead of resampled from 1024x1024 (pixel-identical; render 15 -> 8 ms at 2x).
  - A disabled border has zero size and isn't drawn.
  - A corner needs both of its borders.
  - The mask centre covers only the content rect.
- **Enabled borders (Plasma `PanelView::updateEnabledBorders`):** borders touching the screen edge are disabled. A full-width top panel keeps only `BottomBorder`.
  - KSvg values: Top=1, Bottom=2, Left=4, Right=8.
  - Oxygen omits `mask-north-bottomright`.
- **Theme variants:**
  - `widgets/`: compositing without blur.
  - `translucent/`: with KWin blur.
  - `opaque/`: no compositing.
  - Current KWin blur ignores the theme's `[ContrastEffect]`. It uses BlurStrength 15, NoiseStrength 5, Saturation 150 (`colorTransformMatrix`, `src/plugins/blur/blur.cpp`).
- **Accuracy:** `frame.hpp` against QtSvg: Dock south 772×108, mean 0.013/255 RGB; menu bar north 2880×48, mean 0.006/255 RGB, 0.31 alpha, max 3.

## WindowServer menu bar

- **Windows:**
  - WindowServer (`_windowserver`) owns the `Menubar` window (level 24).
  - Apps render their menu titles in-process (HIToolbox `HIMenuBarView`); WindowServer composites them.
  - Status items are level-25 windows of Control Centre, TextInputMenuAgent and the apps.
- **Layers:** found in WindowServer via `+[CAContext allContexts]`; there's one tree per menu bar (4 here):
  ```
  SLMenuBarOnScreenRootLayer
  ├─ SLMenuBarBackdropLayer        IOSurface, bg gray 0.87
  │  └─ SLMenuBarEnhancementLayer  black 18%, darkenBlendMode
  ├─ SLMenuBarAXBackstopLayer / SLMenuBarFSBackstopLayer   hidden
  ├─ SLMenuBarSelectionPillContainer → SLMenuBarPill_* → CUIMenuBarSelectionLayer
  └─ SLMenuBarTextGroupLayer
     ├─ SLMenuBarTextLayer         IOSurface, app menus
     ├─ SLMenuBarAppleLogoLayer    IOSurface, 44×24pt
     └─ SLMenuBarShadowLayer       opacity 0.3, vibrantLightSourceOver
  ```
- **The material is not a live blur.** Windows below the bar at any level don't affect it, and its colour (37,36,34) is unrelated to the wallpaper strip under it (112,151,254).
- **SkyLight symbols** (not exported; resolve with lldb `image lookup`):
  - `update_menu_bar_layers(PKGManagedMenuSpace*, unsigned, AppMenuBarInfo_t const*, CGXWindow*)` and `configure_menu_bar_layers_for_background` (inlined).
  - `rebuild_one_menu_bar`, `rebuild_space_menu_bar`, `resize_one_pill`, `set_menu_bars`.
  - `PKGMenuBarContext::PKGMenuBarContext(PKGManagedMenuSpace*, CGXWindow*, double)`, `CGXFullMenuBarRect`, `WSDisplayGetMenubarHeight`, `CGXDumpMenuBars`.
- **Loading code:**
  - Attach as root.
  - `com.apple.WindowServer.sb` allows `file-map-executable` only under `/System/Library/CoreServices`, `/System/Library/Extensions`, `/Library/GPUBundles` and `/System/Library/HIDPlugins`. Install the library in `/Library/GPUBundles`.
  - Library validation is off (`/Library/Preferences/com.apple.security.libraryvalidation.plist`).
  - WindowServer reads any file its Unix permissions allow (not `~/Documents`, which is 700), so assets go beside the library. It writes only under `/private/tmp`.
  - Call on thread 1 (`ws_main_thread`, idle in `mach_msg2_trap`), inside `CATransaction begin/commit` and `flush`. The screen freezes for about a second per attach.
  - The same path doesn't reload, so the file name is content-hashed. Call it through `(void*)dlsym((void*)dlopen(path,2), "menubar_run")`.
  - Precedent: g3nsvrv/skylight-patcher.
- **Open issues in `menubar/`:**
  - With the backdrop hidden, a uniform (58,49,43) still shows under the panel. That's Apple's material colour, and its source isn't found yet.
  - New roots and geometry changes now reapply through layer/display events; see the replacement execution notes below.
  - Not done yet:
    - Use the translucent variant with a blur.
    - Replace the Apple logo with `places/start-here-kde`.
    - Bar at the bottom, Dock at the top, reversed Dock animations, south frame for a bottom bar, all toggleable.

## Bar-at-bottom / Dock-at-top (in progress)

Goal: menu bar to the bottom, Dock to the top, Dock show/hide animation reversed
(emerge from the top), the menu bar reflection/shadow moved to the top, the Oxygen
panel frames follow the new edges, all toggleable.

### Dock (process: Dock, injected with LLDB like dockbackground)
- **Flip works.** On the Dock's CAContext root layer (the one whose sublayers include
  `Dock.FloorLayer` named `floor`), `setAnchorPoint:{0,0}` + `setBounds:` to the display
  size + `setPosition:{0,0}` + `setGeometryFlipped:YES` moves every tile and the floor to
  the top edge. Confirmed visually. `setGeometryFlipped:NO` restores. (/tmp/rev/flip.cpp)
- The Dock has **no "top" orientation code** (binary strings only have bottom/left/right;
  `setOrientation:` handles 0/1/2). CoreDock's `kCoreDockOrientationTop=1` is dead on the
  Dock side. So top must be done by flipping, not by orientation.
- **Reveal trigger is the open problem.** When autohidden, the Dock reports its hidden
  rect to WindowServer via `SLSSetDockRectWithOrientation(cid, rect, orient, pinning)`.
  Read back with `SLSGetDockRectWithOrientation(cid, &rect, &orient, &pinning)` (4 args;
  3 args segfaults): hidden bottom Dock = rect `445,900 550x0`, orient `5`, pin `2`
  (y=900 is the bottom edge, top-left origin). Setting that rect's y to 0 did **not**
  move the reveal to the top — so the reveal hot edge is not driven by this rect alone.
- The autohide **reveal is a WindowServer tracking region** attached to the Dock's window
  (`SLSAddTrackingRegion`, which the Dock imports under the `CGS*` alias; WindowServer side
  is `(anonymous namespace)::tracking_region`, `WSWindowCopyTrackingRegions`,
  `WSSessionStructuralRegionData::update_inside_regions`). The Dock registers it at the
  bottom edge from C++ (`gDockObj`), so flipping the layer doesn't move it. Relocating it
  needs either WindowServer-side region manipulation or intercepting the Dock's
  registration. Not yet solved.

### Injection constraints found the hard way
- The Dock runs hardened+PAC. Its `__DATA_CONST/__auth_got` is read-only and **cannot be
  made writable** even with `VM_PROT_COPY` (vm_protect returns KERN_PROTECTION_FAILURE;
  mprotect EACCES; lldb WriteMemory also fails). So **GOT/symbol-rebinding hooks and
  `dyld_dynamic_interpose` do not work** on Apple's hardened binaries here.
- What does work (and is what dockbackground/menubar already rely on): **ObjC method
  swizzling** (`method_setImplementation`, method lists live in writable DATA) and direct
  CALayer/SkyLight messaging from an injected dylib. C++ internals (gDockObj, tracking
  region setup) are not reachable this way.
- `CS_DEBUGGED` is set on the Dock after any debugger attach (csops flags 0x...4821), but
  that governs code *signing* enforcement, not the DATA_CONST page protection above.

### Menu bar (process: WindowServer, the existing menubar tool)
- Not started. Plan: reposition the `SLMenuBar*` layers to the bottom, flip
  `SLMenuBarShadowLayer` (the reflection, opacity 0.3) to the top, report the menu bar
  rect at the bottom (`CGSSetMenuBarBounds` is imported) so maximized windows reserve the
  bottom, and render the Oxygen south frame instead of north. All still to verify.

### Full requirement list (user, 2026-10-03) and status
1. Menu bar -> bottom edge. (not started; WindowServer)
2. Dock -> top (flip). DONE mechanism: flip Dock root CAContext layer (anchor/bounds/
   position + setGeometryFlipped:YES). Re-apply after any Dock restart.
3. Reverse Dock show/hide animation (emerge from top). Reportedly already correct once
   the root is flipped (user confirmed animation looked right; only trigger was wrong).
4. Menu bar reflection/shadow (SLMenuBarShadowLayer) -> top. (not started)
5. Oxygen theme follows new edges: Dock uses south frame (DONE via dockbackground, flips
   with the root). Menu bar should use the matching frame at the bottom. (menu bar TBD)
6. Everything toggleable.
7. Dock tooltip "arrows" (DOCKLabelLayer pointer triangle pointing at the app name)
   rotated 180 deg. (not started)
8. **Reveal trigger -> top. THE HARD PART, still open.**

### Reveal trigger analysis (key blocker)
- Not driven by SLSSetDockRectWithOrientation (swept orient 0..8 with a top rect; reveal
  never moved). CGWarpMouseCursorPosition does NOT trigger reveal (tracking/bg-event
  evaluation is HID-event driven), so reveal cannot be tested programmatically -- the
  human must move the cursor. Verify fixes structurally, user confirms behaviour.
- The Dock registers its reveal zone itself (imports only SLSAddTrackingRegion, plus
  CGSSetBackgroundEventMaskAndShape; no remove/disable import). The reveal DECISION lives
  in the Dock's C++ (gDockObj), which is NOT reachable by ObjC swizzling, and Dock code/
  DATA_CONST is not patchable (hardened+PAC). So the fix must be WindowServer-side.
- Candidate WS-side fix: relocate the Dock window's reveal tracking region / background
  event shape from the bottom strip to the top strip, inside WindowServer (where we already
  inject for the menu bar). WSWindowCopyTrackingRegions + (anonymous namespace)::
  tracking_region exist. RISK: a WindowServer crash logs the user out. Do read-only recon
  first, never guess object layout.

## Backup audit (Task 4)

Audited every backup under `backups/` (222 MiB: `oxygen-theme` 217 MiB,
`folder-oxygen`, `settings`, `finder-tweaks`). All 107 `oxygen-theme` target
directories are `applied` and still referenced by `themes/oxygen.tsv`; there are
no orphans, stale targets, duplicates or uncompressed leftovers. A cross-backup
content check found only ~0.5 MiB of identical files (IconServices stores shared
bitmaps per backup, but almost all differ).

The app targets hold ~62 MiB of `original/` (Apple's bitmaps), and the user's
premise is right that macOS can regenerate them from the bundle. But `original/`
is also what `theme off` writes back and what `update`/`verify-size` measure
against; dropping it would turn restore into a delete-and-let-IconServices-
regenerate path and change update/verify-size semantics. Those two need the
original bytes and cannot be regenerated without writing the live cache, so the
backups are kept as the only record of Apple's exact bitmaps. Decision: keep the
backups (dataset is already gzip-compressed; there is nothing safely removable).

## Menu bar status icons (ControlCenter, TextInputMenuAgent)

- **Owners:** Sound, Wi-Fi, Bluetooth, Battery, Now Playing, Control Center (`BentoBox`),
  the clock and `AudioVideoModule` are `NSStatusBarWindow`s of ControlCenter, found by
  `-[NSStatusBarWindow statusItem].autosaveName`. The input menu is TextInputMenuAgent's.
  Neither process is sandboxed, so CFMessagePort works (port.hpp).
- **ControlCenter items are SwiftUI:** `NSStatusBarContentView > NSView > NSHostingView<…StatusItemView…>`.
  All items share one specialized hosting-view class. Glyphs are `CGDrawingView`s whose
  `CGDrawingLayer` contents SwiftUI sets directly (a `CATintedImage`); `drawRect:` is never
  called, so hooking it does nothing. The battery uses `SwiftUI.ImageLayer` + a shape layer.
  `renderInContext:` skips `CATintedImage`, so in-process snapshots look clean when the
  screen is not: check with a real screenshot.
- **Freezing SwiftUI:** the hosting view re-renders from `-layout` (one call per state
  change). Skipping `layout` for a host keeps its glyph object unchanged across volume
  changes; calling it again re-renders. Writing the `isHiddenForReuse` ivar directly does
  not freeze (SwiftUI removes and re-adds the glyph view).
- **Never hide or remove the host:** ControlCenter computes the item's accessibility
  frame and then `-[NSView lockFocus]`-es it from a notification (`0x10034eff4` →
  `0x100350dcc` in 14.5's binary); a hidden host made AppKit raise there and ControlCenter
  aborted. `alphaValue = 0` keeps it drawable and clickable.
- **Posted clicks** (CGEventPost) are dropped without Accessibility permission, and
  `-[NSWindow sendEvent:]` with synthesized events does not exercise SwiftUI's click path,
  so clicks on the items are checked by hand.
- **Input menu:** `-[TIMPrivate titleImage]` renders a new `NSImage` on every call;
  `-[AppleTextInputMenu titleImage]` forwards to it. `-[TIMPrivate sendIconChangedNotification]`
  posts `AppleTextInputMenuDidChangeTitleIconNotification`; the app delegate then re-reads
  the image and sets it on the button.
- **State sources:** CoreAudio `'vmvc'` (virtual main volume) and `kAudioDevicePropertyMute`;
  powerd posts `com.apple.system.powersources.percent` (IOKit's private
  `kIOPSNotifyPercentChange`), `.source` and `.attach`; a separate `CWWiFiClient` (setting
  the delegate of `sharedWiFiClient` would take ControlCenter's events); IOBluetooth's
  `IOBluetoothHostControllerPoweredOn/OffNotification` and device connect notifications;
  MediaRemote `kMRMediaRemoteNowPlayingApplicationIsPlayingDidChangeNotification` (never
  unregister: that is process-wide and would stop ControlCenter's own).
- **Artwork:** Plasma's Oxygen look-and-feel uses icon theme `oxygen` (oxygen-icons) and
  Plasma theme `oxygen`. Its tray icons are oxygen-icons' `applets/*/NAME-symbolic.svg`,
  coloured through `<style id="current-color-scheme">` (`.ColorScheme-Text`), which KSvg
  replaces with the Plasma theme's colours. Some files spread that style over several
  lines. The 22 px design scaled to 16 pt thins its 1 px strokes; draw it at 22 pt.

## Native runtime loader (2026-10-10)

`src/inject/main.cpp` and `bootstrap.S` replace ordinary Dock/app LLDB loads.
The loader verifies the shared cache UUID, slide and base, allocates separate RX
code and RW request/stack mappings, and starts a new Mach thread with Apple's
arm64e PC/SP accessors. That thread calls `pthread_create_from_mach_thread`; a
signed worker pointer runs `dlopen` on a detached pthread. Existing threads keep
running. Main-loop CFMessagePort registration works from runtime constructors.

The bootstrap thread is terminated after completion; its stack is reclaimed.
Code/request mappings remain until target exit, because completion is published
before the pthread has returned through the copied code. Timeout also leaves
these mappings alive: a loader worker cannot safely be cancelled inside dyld.
Failures are reported without automatically retrying with LLDB.

`make test-inject` validates real arm64e injection, repeat/multiple loads, pthread
TLS, dlopen failure and input rejection against an entitled disposable child.
Finder's NSApplicationMain breakpoint, sandbox token/call expressions and
WindowServer's main-thread entry point continue to use LLDB; those are separate
execution contracts. `MAK4_INJECTOR=lldb` selects the previous ordinary loader.

Pointer-authentication reference: Apple's XNU `osfmk/mach/arm/_structs.h` and
libpthread `src/pthread.c` (pthread_create_from_mach_thread).

## Menu-bar replacement implementation (menubar-replacement branch)

Implemented an in-process title renderer in `src/menubar/titles.mm` and a native
controller in `src/menubar/title-controller.mm`. Runtime introspection and LLDB
symbol/disassembly inspection on macOS 14.5 established:

- Modern AppKit menu titles are drawn by `NSMenuBarItemView`, in the menu owner.
  `NSMenuBarImpl` and `NSMenuBarTrackingSession` handle layout/input. Carbon's
  `HIMenuBarView` also exists; a title hook does not replace Carbon-only bars.
- `_applicableTitle`, `_effectiveFont`, `_titleFieldFrameRect` and `menuItem` are
  exposed methods. The disassembled `_invalidateLineCache` helper uses direct
  dispatch and has no Objective-C method entry. The renderer therefore checks
  title, attributed title, font, enabled state and native geometry against its
  per-view cache, with one drawing hook and no invalidation hook.
- `ensureRepresentationViewForDisplayID:` gives a backing view; the objects
  passed to `forEachRepresentationViewDo:` are `NSMenuBarRepresentation`s, whose
  `backingView` contains the title views. Those are needed to redraw existing
  menus because their hosted windows are not necessarily in `NSApp.windows`.
- `off` restores the original drawing IMP and clears all owned caches. A unique
  dynamically registered cache class avoids Objective-C name collisions between
  different loaded builds. Upgrade tests retire an earlier build before capturing
  AppKit's original implementation.

The WindowServer background runtime now watches named root creation, display
reconfiguration and existing root bounds. Only tracked root/backdrop objects get
setter subclasses; the global `CALayer setName:` hook is removed on restore.
Backdrop opacity updates stay transparent immediately, surface-only scale changes
trigger a refresh, and matching bar dimensions share one bitmap (eight cached
variants at most). Retiring a root restores
its original classes and material, removes its panel and releases its bitmap.
The former two-second context-scan timer is removed from the new runtime. Timers
from an already loaded older build cannot be canceled because that build did not
retain their handles; its restore makes them inert, and logout clears them.

Live apply/status/dump confirmed five WindowServer bars with the new layer
classes. Title apply/status/restore worked in Finder, LibreWolf, Alacritty,
foobar2000 and T3 Code. One Finder load reported an unconfirmed native worker
exit; its mappings were retained by the existing loader. Status showed the
renderer had applied; a repeat apply and subsequent restore succeeded.

The independent logo, selection, clock and arbitrary status-item rendering paths
remain unimplemented. Whole-bar latency, display/Space transitions and Carbon-only
clients have not been benchmarked. No Ghidra/DecompAI project was present or
created in this session; the implementation above is based on live runtime
inspection and the local symbols, not a claimed decompilation of the entire bar.
