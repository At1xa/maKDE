# Native panel checklist

## Apple processes to replace, one at a time

Running on this Mac (macOS 14.5, checked 2026-10-30). Order of work: the menu
bar's pieces first, then the Dock's. A process is done when its replacement does
everything it did, for every app, and Apple's part is stopped or retired. No
app-specific special cases: if the replacement is right for one app it is right
for all of them. "Verify" means the role still needs REA before work starts.

| # | Apple process | What it does for the bar / Dock | Status |
|---|---|---|---|
| 1 | AppKit, inside every app | The app's menu-bar titles; its own status items and their per-desktop copies (NSStatusItemReplicant) | Titles replaced by the Global Menu runtime. Status items hosted in the tray; per-desktop copies are pictures that drop clicks (bug, open) |
| 2 | WindowServer (menu-bar part, cannot be stopped) | Per-desktop Menubar windows, the menu-bar height every app and the window-drag limit use, fullscreen reveal | Height set to the panel's lower edge (56). Native Menubar windows still drawn behind the panel; reveal still Apple's |
| 3 | ControlCenter | Wi-Fi, Bluetooth, Sound, Battery, Clock, Focus, Now Playing, Display, Control Centre and other system status items, and their dropdown panels | Items hosted in the tray (clicks unreliable, see 1); Clock replaced by KDE Digital Clock. Process still owns them |
| 4 | SystemUIServer | Older system menu extras (verify which ones are live here) | Not started |
| 5 | TextInputMenuAgent | Input-source (keyboard layout) menu | Not started |
| 6 | Spotlight | Menu-bar search icon and its window | Not started |
| 7 | AirPlayUIAgent | Screen Mirroring menu extra | Not started |
| 8 | NotificationCenter | Notification banners and the notification list (widgets are out of scope) | Banners follow the WindowServer height (untested) |
| 9 | Dock | The Dock itself, plus Mission Control, Spaces and fullscreen desktops, Launchpad, Cmd-Tab app switcher (verify each) | Panel task applet replaces the Dock strip; Dock services daemon partial; Spaces/Mission Control still Apple's |
| 10 | WallpaperAgent | Desktop wallpaper | mak4-wallpaper replaces it only while Apple's is off |
| 11 | WindowManager | Stage Manager, desktop widgets, click-wallpaper-to-show-desktop | Out of scope unless the Dock work needs it (verify) |


Keep items open until the installed build works on the desktop. User reports
override earlier test results. Oxygen is the default; geometry comes from KDE.

- [x] Restore browser compatibility before further replacement work (AMFI
  argument removed; user confirmed browsers work). Firefox
  launch and LibreWolf page loading fail with the active AMFI-disabling boot
  argument. Remove `amfi_get_out_of_my_way=1`, preserve other boot args, reboot,
  and verify. Do not require AMFI disabled for future ownership work. See the
  current browser diagnosis in [HANDOFF.md](research/HANDOFF.md).

Permanent exclusions: hot corners (including their settings adapters), clock
actions, widgets, Finder/Notification Centre clock actions and the Apple-logo
menu. These are not future work or prerequisites for replacing Apple's Dock.

- [ ] **First priority: fully replace the native menu bar.** Retire native title
  rendering and WindowServer bar production, replace status/reveal ownership,
  and publish the replacement's actual height for fullscreen layout. Preserve
  menu actions, shortcuts, accessibility and reversible restoration. Hidden or
  transparent native surfaces do not count as completion. Native Dock replacement
  is secondary; do not keep expanding Dock RPC coverage ahead of this work.
  Oct 28 read-only audit still finds WindowServer Menubar windows and original
  system status slots, including Clock; native display metrics publish 24 pt
  while the replacement is 48 pt. No compositor/status/reveal shutdown or native
  height publication is implemented by this pass. Evidence and repeatable audit:
  `research/local/menu-retirement-oct28/live.json`,
  `research/tools/menu-retirement-audit.mm`.
- [x] Retire native application menu-title windows on the verified AppKit build,
  blocking their recreation and rebuilding them on off. Installed Finder and
  LibreWolf report `nativeTitlesRetired=1`, `nativeTitleWindows=0` and
  `suppressedTitleViews=0`. Own-process regression preserves actions/shortcuts
  through 128 menu/display changes; the integrated signed fixture verifies
  accessibility popup open/cancel and native title restoration. This completes
  the app-side title-window step, not WindowServer/status/reveal retirement.
- [ ] Replace native Dock services, then stop Apple's Dock process.
  Implement client messages, Spaces/fullscreen, registration/reservations and
  WindowServer ownership handoff with restoration, so applications and the system interact
  with the replacement normally. Hiding native surfaces does not count.
  The daemon handles badges, initial client registration, workspace-count and orientation queries;
  three constant boolean getters and four native no-op setters are also ported.
  Spring enabled/time settings now follow the shared global preferences and
  native change notification; actual drag-hover spring loading remains open.
  Apps still address Apple's Dock until native service names are handed over.
  Other contracts remain open.
  Wallpaper: DONE - mak4-wallpaper hosts the desktop picture (Apple's Dock owns
  the wallpaper windows, which die when it stops); survives Dock bootout, verified.
  Privileged ownership and service handoff still require implementation/testing
  with AMFI enabled; disabling AMFI broke Gecko browser compatibility.
  Protocol evidence: [Dock compatibility](research/DOCK_COMPATIBILITY.md).
- [ ] Use the native Dock's early Space-transition events, recovered with REA;
  eliminate flashes on desktop gestures and fullscreen entry/exit. Preserve
  polling only where the recovered native mechanism requires it; add none
  independently or redundantly.
- [ ] Fullscreen titlebars/traffic lights clear the actual panel height, including
  thick panels; native titlebar movement still follows Apple's shorter bar.
  Publish the panel height through the native layout contract, not just its frame.
  Match native macOS reveal/hide and fullscreen transition timing, easing and
  motion through REA. Verify across apps and displays.
- [x] Animate the replacement panel's fullscreen reveal/hide over T3 without
  injecting T3, using native window-move events and reveal progress (confirmed
  by the user). Decoration-height clearance remains open above.
- [x] Default panel thickness is 48; preserve the user's saved size (currently 48).
- [ ] Match KDE task icon sizing, spacing and left inset from upstream code.
  Geometry now equals Task.qml/layoutmetrics.js and the panel containment
  (32 pt: inset 5, task 36, icon 22 at 7,6; `mak4 panel status` prints it live).
  macOS app artwork is fitted to Kirigami's icon square (KDE theme icons fill
  their canvas; macOS icons keep ~20% margins). Finder now follows KDE's Kickoff
  applet rules instead of the task rules: 36 pt slot, 32 pt icon 12 pt from the
  panel edge at 48, then 4 pt spacing (see HANDOFF.md). Awaiting user
  confirmation.
- [x] Control Centre uses KDE's Show hidden icons arrow, with expansion flip
  (confirmed by the user).
- [ ] Applets have KDE's hover effect; global-menu labels use that same effect
  (applets confirmed by the user; menu titles use the applet brightening, no box).
- [ ] Match Oxygen task glows, indicators, floating outer frame and shadow.
- [ ] Float on ordinary desktops; attach during fullscreen reveal. Persist on all
  Spaces, keeping panel and menu together; recover the reported workspace 1/2
  split. Match the native desktop-switcher fade and stacking from REA: the switcher
  must pass over the translucent panel, rather than making it vanish at the end.
- [ ] Apps are leftmost, followed immediately by the global menu. Verify hitboxes
  for every applet, including native custom views and fullscreen reveal.
- [ ] Global menus retain native tracking/dismissal behavior across apps, actions,
  Escape, outside clicks, repeated title clicks, Space changes and teardown.
  Include Alacritty's stuck half-open menu and accessibility fallback cancellation.
  Match KDE popup styling.
- [x] App-icon right clicks open context menus on the installed panel; Escape
  dismisses them. Actions still need broader application compatibility checks.
- [ ] Global on/off/status/toggle covers every replacement runtime and restores
  owned native state; current previews always run the installed build.
- [ ] Support other KDE themes, including asset inheritance and FrameSvg variants.
- [ ] Check compatibility and performance after native service replacement and
  after the user's brew upgrade; include multiple displays and scale changes.

- [x] Clock is inert; widgets, Finder and Notification Centre actions are excluded.
- [x] System installation, concise --help, man page, build identity and automatic
  installation after production builds. Test from anywhere: `mak4 panel test 20`.
- [x] Persistent size control: `mak4 panel size 48`; explicit panel toggle exists.

Later: move the global menu into window decorations; cover compact/mini native
traffic-light variants. Neither should displace the priorities above.

Use Bash, C, C++ or Objective-C; no new Python/Swift. Keep KDE code/assets close
to upstream, remove superseded approaches, keep T3 running and restore test state.
- [ ] Windows stay below the panel unless fullscreen (injected visibleFrame
  reserves the panel thickness; verified in Finder). Excluded apps not covered.
