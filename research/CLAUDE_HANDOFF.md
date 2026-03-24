# Claude execution handoff

Continue implementation in `/Users/a1/Documents/Source/downloaded/mak4`, branch
`menubar-replacement`. Starting code commit: `d581de5`. This is an execution task,
not another setup/planning pass. Inspect other agents' changes before editing.
Read this file, `HANDOFF.md` and `REA.md`; the user's live observations below take
precedence over earlier visual/pass claims.

## Product and desktop constraints

Build one native-compatible top panel combining the global application menu on
its left, then application/task icons, with system status applets and clock on
its right. Use KDE 6 Oxygen's actual artwork, geometry, states and rendering rules;
do not invent another design. The existing injected Dock/bar are the accepted
reference. Default: thin, attached, one bottom separator. Also support thicker
panels containing Dock items, excluding Trash. Floating is optional later. Exclude optional desktop/Notification Center
widgets and the Apple-logo menu; the required panel applets are included. Preserve native application/system interaction and
achieve native-or-better total latency/resource use; this is not yet demonstrated.

Keep T3 running. Opening/closing other programs is authorized. Before fullscreen
testing inspect the existing foreground/fullscreen state, reuse an existing
fullscreen app, and restore focus/state. Do not create another fullscreen fixture
when one already exists. Native Dock/menu services are still required today.

## What actually exists

The new command is an incomplete task/clock test host, NOT the full replacement:

```bash
./mak4 panel-items preview 48
./mak4 panel-items preview 24
```

Run one at a time. These persist until Ctrl-C. An optional final seconds argument
requests expiry: `preview 48 60` closes after 60 seconds. No sudo is needed for
this host. It leaves native UI/services active and uses a temporary strip below
the native menu. No preview/test/helper is intentionally left running by this pass.
The existing injected Oxygen desktop remains the live baseline.

`src/panel/preview.mm` owns only `MAK4TaskApplet` plus the shared clock. Its row
allocator receives `{0,tasksWidth,0,clockWidth}`: there are literally no menu or
status applets in this host. `applet-render.hpp` uses that same composition view
for 2x PNGs. App open/reopen, Command-click Finder reveal, bookmark resolution,
coalesced model events and first-mouse/AX activation are implemented.

## User acceptance failures and diagnosis

1. **Application icons are upside down — confirmed user defect, unresolved.**
   Offscreen runtime probe on this machine gives `NSView.isFlipped=NO` and
   `NSButton.isFlipped=YES`. `MAK4TaskButton` inherits NSButton without overriding
   `isFlipped`; `task-applet.mm` converts icon Y into bottom-origin coordinates
   and draws the icon with `respectFlipped:NO`. Frame-image drawing also lacks
   explicit flipped handling. This is a concrete coordinate mismatch to fix and
   verify. Use one coherent coordinate convention, including icon and FrameSvg
   placement. Do not flip source assets or the whole desktop. The shared clock's
   text-matrix fix does NOT fix task icons. Earlier claims that startup captures
   established upright icons are withdrawn.

2. **Underglows/task indicators are wrong — confirmed visual defect.**
   The same button-coordinate mismatch can invert directional frames, but this
   does not prove it is the only cause. Compare `widgets/tasks.svg` rendering with
   real KDE/KSvg: north/south state prefixes, FrameSvg pieces/margins/composition,
   icon geometry, active/running/launcher/hover states and KIconEffect. Existing
   tests largely assert our implementation's own output and are not visual parity
   evidence. KIconEffect hover treatment remains unimplemented. Copy KDE rules;
   do not compensate with hand-tuned glow offsets/colors.

3. **It automatically closed — explained by the supplied timed command.**
   The recommended command included `60`; `preview.mm` deliberately schedules a
   one-shot expiry for that argument. The persistent commands above omit it.
   Stop tests also intentionally flash/close several short-lived hosts. Normal
   replacement mode must persist; do not make the user guess that a sample is timed.

4. **Desktop switcher/overview shrinks the strip as it fades — unresolved.**
   The user wants disappearance through transparency without resizing. The host
   is an ordinary floating NSPanel with `MoveToActiveSpace | FullScreenAuxiliary |
   IgnoresCycle`; it implements no Mission Control/Spaces/Show Desktop lifecycle
   or explicit fade-only policy. OS overview transforms are a likely cause, not
   yet verified. Determine the exact transition, inspect native Dock/bar behavior
   with REA, and implement it. The local SDK documents `Stationary` as unaffected
   by Exposé; that is a candidate to investigate, not proof of the required fade
   behavior. Test on-screen/presentation geometry, not just NSWindow.frame.

5. **Wi-Fi, volume, Bluetooth, battery, etc. are missing — integration absent.**
   These are system status/tray applets. Existing `src/menubar/status.mm`,
   `icons.cpp` and Control Center adapters host native content/actions in separate
   owner processes, but are not composed into this task host. Integrate the
   working paths and their event-driven state with shared row measurements.
   Preserve menus, sliders, privacy indicators, AX and third-party items.
   Hosting native views alone does not fulfill native UI shutdown.

6. **App name, File/Edit/View/Window/Help are missing — integration absent.**
   This is the global application menu/menu bar, not an Apple Dock feature.
   KDE already supplies `org.kde.plasma.appmenu` (Global Menu). Its source is
   available locally; use KDE visuals while preserving macOS menu semantics.
   `src/menubar/bar.mm` already retains NSMenu models/actions/submenus in app-owner
   previews. Integrate that work to the LEFT of task icons, tracking the frontmost
   application, enabled state, dynamic menus, keyboard and AX. Use REA on
   AppKit/WindowServer contracts where needed, rather than investigating Dock for
   app-menu ownership. No Apple-logo menu is requested.

7. **The strip is absent in fullscreen — unresolved compatibility failure.**
   Auxiliary flags are present but do not establish cross-process fullscreen
   Space membership, native top-edge reveal, z-order or per-display ownership.
   Current host only observes screen-parameter changes, not active-Space/menu
   reveal lifecycle. Implement and test native-compatible availability/reveal in
   an existing fullscreen app; avoid a permanently focused overlay. The latest
   preview live test began outside fullscreen, so it did NOT certify this.

8. **Native Dock/bar are not disabled — core requirement unimplemented.**
   No native UI shutdown occurs. Native placeholders, reservations and services
   remain. The end state must stop native UI creation/render/update work, not
   hide/move/alpha-zero windows. Analyze the needed Dock service endpoints and
   provide compatibility before retiring their implementation. The native menu
   bar is inside WindowServer: never terminate the compositor to remove its UI.
   Do not boot out/kill Dock blindly: it owns Spaces/fullscreen/desktop services.
   Resource measurements must count all retained native work and helper processes.

9. **The panel sits below the old bar — explicit test-host placement.**
   `preview.mm` uses `screen.visibleFrame` and places at `maxY(visible)-height`,
   with no screen reservation changes. Integrated mode must occupy the actual
   old bar location using full-screen/per-display geometry, coordinated native
   suppression and correct work-area reservation/restoration. Moving the test
   window over a still-running native bar does not meet this requirement.

## Execute next

First fix the button coordinate convention and validate upright asymmetric
artwork and Oxygen indicators in a REAL window. Add a reference image with
readable TOP/UP and non-symmetric edges; pixel equality with our own previous
render cannot prove orientation. Test first click, hover and AX after the change.
Keep the persistent preview easy to invoke, with an explicit stop/recovery path.

Then compose Global Menu + tasks + system tray + clock using the existing row
allocator and actual cross-owner measurements. Implement desktop-overview and
fullscreen lifecycle and true native top placement. Continue REA on native
UI/service ownership, then implement reversible native UI suppression with
compatibility tests. Do not declare 1:1, exact KDE fidelity, native shutdown or
performance parity from the component tests. Keep notes current-status only.

## Source, research and verification pointers

- UI: `src/panel/{preview.mm,task-applet.mm,task-image.hpp,task-geometry.hpp,
  row-geometry.hpp,clock-renderer.hpp}`.
- Native owners: `src/menubar/{bar.mm,status.mm,icons.cpp,panel-background.hpp,
  surface-config.hpp}`. Cross-owner allocation/live composition is pending.
- KDE references: `research/local/kde/plasma-desktop/applets/taskmanager/package/
  contents/ui/Task.qml`, `ui/code/tools.js`, `ui/code/layoutmetrics.js`;
  `research/local/kde/plasma-workspace/applets/appmenu/package/contents/ui/
  {main.qml,MenuDelegate.qml}`; Oxygen `oxygen/desktoptheme/oxygen/widgets/tasks.svg`.
- REA is already set up: pinned `e5ee3ac658cd10ba23700e1757c86ce0a4520406`,
  Ghidra 12.1.4, Java 25.0.4.1, isolated Node 24.18.0. Read `research/REA.md`.
  Use `research/tools/rea-session PLAN.json NEW_OUTPUT_DIR`; reuse saved evidence
  and read-only framework projects. Do not reinstall or repeat completed sessions.
- Dock opening worker: `research/local/panel-layout/rea-launch/0x10003f5cc.c`;
  native Dock UUID `485b91459ff03738b6fddc9d9eb50e6c`. Private call signatures are
  not authorized merely by finding a decompilation. Admission/ABI validation is
  required. Service/reservation evidence: `research/dock-services.json`,
  `dock-reservation.json`, `dock-actions.json` and `REA.md`.
- Administrator broker, only when needed: `research/tools/admin-pass start`;
  reuse `MAK4_ADMIN_PASS=1` commands; `research/tools/admin-pass stop` at end.
  It requests authentication once and stores no password. Brew package changes
  are authorized. Preserve the user's OpenCode server.
- Claude `--model opus` read-only review works; bounded OpenCode
  `opencode/big-pickle` reviews currently have no final report. Verify helper
  findings. Do not claim an exact Opus version that the installed CLI cannot verify.
- Passing baseline: `make test`, `make test-panel-preview`,
  `make test-menu-layout`. Counts: 35 model, 27 task, 14 row/clock and 15 preview
  checks. Live preview tests cover first physical click and AX same-PID reopen,
  plus expiry/SIGINT/SIGTERM/SIGHUP cleanup. These passes do NOT override the
  user's visual findings or validate fullscreen/overview/native shutdown.
- Evidence/logs: `research/panel-preview.json` and ignored
  `research/local/panel-preview/`. Current visual acceptance is FAILED.
