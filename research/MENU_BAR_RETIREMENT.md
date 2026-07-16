# MAK4-MENU-OWNERSHIP(7)

## NAME

mak4-menu-ownership — current Apple bar dependencies and retirement boundaries

## DESCRIPTION

The replacement has its own composed output window per menu Space. WindowServer
composites these ordinary client-owned windows through its general window/Space
services. This is already a WindowServer connection; it is not ownership of
WindowServer's separate native menu-bar producer.

Native application title-window retirement is implemented on the admitted AppKit
build. Native WindowServer outputs, status registrations and reveal production
remain. Stopping WindowServer, ControlCenter or every related agent is not a bar
shutdown plan: those processes also provide unrelated compositor/system services.

A replacement may keep `NSMenu`/`NSStatusItem` as application-facing compatibility
APIs and retain system state/action providers. Their Apple bar windows,
registration/publication and recreation lifecycles must be retired or redirected
to mak4. Empty, hidden, offscreen or transparent native windows are not retirement.

## CURRENT DEPENDENCY MAP

| Source | Connection to Apple / WindowServer | Required boundary |
|---|---|---|
| `native-title-owner.hpp` | Replaces `NSMenuBarDisplayWindow._ensureReplicantWindows`; calls `_removeAllReplicants`; restores through display/layout methods | Keep validated producer retirement and exact rebuild; extend coverage to new owners and configuration changes |
| `bar.mm::retireNativeTitles` | Requires admitted producer retirement; unsupported integrated setup returns an error before changing the active runtime | Preserve rejection and exact restoration; no title-view suppression path |
| `bar.mm` menu model and tracking | Reads `NSMenu`/`NSMenuItem`; uses native popup tracking, menu presentation and scoped input hooks | Preserve data/actions/shortcuts; identify presentation/publication paths that still require native bar objects |
| `panel-host.mm::MAK4AXMenuView` | Queries the uninjected app's native AX menu bar and invokes AX actions | Establish a model/action adapter independent of native rendered bars for owners not covered by title retirement |
| `native-presentation.hpp` | Reads menu height, managed Spaces, front-bar visibility and per-Space native reveal; uses AppKit menu/fullscreen presentation objects | Keep general Space/display queries; replace bar-specific visibility/reveal inputs before shutdown |
| `native-visibility.hpp` | Registers SkyLight connection notifications `0x515`/`0x516` emitted by native menu visibility policy | Prove or replace notification production without native bar outputs |
| `native-menu-frames.hpp` | Finds native `Menubar` windows and watches `0x326`/`0x32b`/`0x32f`; host reads their movement/reveal for owners without a menu runtime | Remove this dependency through an output-independent reveal contract |
| `native-overview.hpp` | Observes Dock's native AX overview notifications | May retain overview service, but verify behavior without Apple's bar producer |
| `dock/menubar-fade.hpp` | Wraps Dock imports `SLSTransactionSetMenuBarSystemOverrideAlpha` and `SLSTransactionClearMenuBarSystemOverrideAlphas`; applies window alpha to exact mak4 output IDs in the same transaction | Independent of native outputs: the Dock's transaction fades the panel with every output retired (`make test-panel-fade`); this fade is not native bar retirement |
| `space-windows.hpp` | Uses `SLSAddWindowsToSpaces`/`SLSRemoveWindowsFromSpaces`; maps desktops/fullscreen walls from managed Space dictionaries | General WindowServer integration to retain; it does not retire native menu packages |
| `panel-host.mm` | Records each Space's front app using Workspace/AX/window data; owns composition, geometry, input and popup anchors | Continue with native bar outputs absent; validate unvisited/new Spaces and app/owner restarts |
| `server-height.hpp` | Writes the admitted server display menu-height field, rebuilds display configuration and posts safe-aperture notification 127 | Preserve independent native metric publication and restoration after producer shutdown |
| `server-outputs.hpp` | Gates `rebuild_one_menu_bar`'s output decision into its null-output branch through a remapped SkyLight code page, marks every menu Space for recreation and rebuilds them; requests `outputs-retire`, `outputs-restore`, `outputs-status`; installs `server-companions.hpp` with the gate | Verified live and run by `panel on`/`off`; status windows and the overview fade still need an output-independent contract |
| `server-companions.hpp` | Patches `reposition_one_menu_bar`'s null-output block to place fullscreen companions with Apple's walk and the published height | Verified live: with outputs retired, real pointer-at-top reveals the title bar to y=48 and back; placement tracks the native animation (`outputs-trace`) | Cover display/scale changes and split-screen tiles |
| `work-area.hpp` | Hooks `NSScreen.visibleFrame` in injected apps to reserve thickness | Determine whether native metric publication makes this redundant; verify uninjected and fullscreen apps before removal |
| `status.mm` | Adopts native item views/roots; leaves native placeholders/windows; uses original status windows for native event delivery and ordering; retains `NSStatusItem` registrations | Replace the original-window/action dependency, registration, persistence/order and wake/recreation lifecycle before teardown |
| `icons.cpp` | Installs owned `NSStatusItem.view` artwork; reads native state/controllers and invokes native module actions | Keep required state/action service adapters without requiring native registered bar slots; cover clock lifecycle as well as visible artwork |
| `status.mm` popup/module bridge | Uses native menu/module windows and event loops; composed frame comes with input or from host endpoint message 5 | Preserve menu/popover placement and interaction when original status windows/registrations are gone |
| `menubar/runtime.cpp` and optional menu-bar commands | Can alter native backdrop/title opacity or replace native layer contents | Not a retirement mechanism. The runtime refuses `set`, `set-over`, `refresh` and `titles-hide`/`titles-show` while outputs are retired, and `outputs-retire` while styling is applied; `mak4` refuses `menu-bar background on` while the panel runs and `panel on` while that styling is on |

## OBSERVED OWNERSHIP

The current installed census finds seven native WindowServer `Menubar` windows and
nine original system slots: eight belonging to ControlCenter and one to
TextInputMenuAgent. The display metric reports the configured 48 pt thickness.
All six loaded app-menu runtimes report `nativeTitlesRetired=1`,
`nativeTitleWindows=0`.

ControlCenter reports seven hosted entries, including one inert clock entry;
TextInputMenuAgent reports one. SystemUIServer is running but has no responding
status runtime in the live query. Spotlight and AirPlayUIAgent are running;
that alone does not establish whether either has a separate active bar producer.

These observations do not prove coverage of all apps, extras or future items.
The current window census uses selected owner/name/level classifications. Use
producer-level registration and teardown evidence for retirement acceptance.

## VERIFIED NATIVE CONTRACTS

Admitted SkyLight UUID: `995bcbdd56563d16bfa10ab357c2a13e`.
Admitted AppKit UUID: `61f710be91323cc2883d066365fba1ad`.
Addresses identify the analysed images, not portable callable ABIs. Existing REA
exports and runtime admission checks support this map; live shutdown is not yet verified.

| Native interface | Established contract / remaining limit |
|---|---|
| `NSMenuBarDisplayWindow._ensureReplicantWindows`, `0x184b6b204` | Lazy title-source producer; current hook gates it and retires replicants |
| `SLSTransactionSetMenuBars`, encoder `0x185f64c90`, decoder `0x185d5727c` | Publishes per-bar/global settings and source window IDs; source publication is distinct from the server's final output |
| `rebuild_one_menu_bar`, `0x185cf6a30` | Creates native `Menubar` output through `WSWindowCreate`; server-owned menu Space stores its output at `+0x60`. The only other `0x1814` creator, `0x185c7b498`, is the privacy indicator |
| Output decision, `0x185cf6b60..0x185cf6b78` | Reached when bar bounds change or Space `+0xb2` is set. Reads byte `+0x150` of the session object at `+0x20 → +0x90`, which only `session_will_destroy` (`0x185dd905c`) writes. When set: stores a null output, releases the previous one, invalidates menu capture, clears `+0xb2`, then still runs reveal and status visibility; later output uses in the function are null-checked. `server-outputs.hpp` takes this branch by replacing the byte load at `0x185cf6b6c`, without touching the session |
| Space `+0xb2` | Recreate flag; Apple sets it when a Space's appearance changes (`0x185c5c424`) |
| Rebuild reveal, `0x185cf76a8..` | `effective_reveal` gives the target (Space `+0x88`); the current value (`+0x80`) animates through `managed_menu_space_synchronized_set_menu_bar_reveal` (`0x185e07918`). Begin/end post `0x524`/`0x525`. Fullscreen tiled Spaces post a coordinated notification to tile connections; other Spaces rebuild on each step |
| `rebuild_menu_bars_passing_test`, `0x185cf6614` | `(type, BOOL(^)(space))`: walks `PKGForEachManagedMenuSpace` (`0x185df9bf4`), skips collapsing Spaces (`+0x2b`), rebuilds and flushes. `CGXSetProcessListWantsToHideMenuBar` (`0x185cff7ec`) calls it with type 0 and a block returning 1 |
| `managed_menu_space_clear_menu_data`, `0x185e03e80` | Releases the output and destroys the context at Space `+0xc8`, but also resets reveal state, other windows and animation; it is not an established selective teardown |
| `PKGMenuBarContext::~PKGMenuBarContext`, `0x185cfdd70` | Releases fourteen object fields and leaves allocation disposal to its caller; selective teardown and restoration in WindowServer remain unverified |
| Rebuild reveal setup, `0x185cf76a8` | The rebuild starts synchronized reveal updates and animation callbacks after the `+0xb3` return; suppressing the whole function also suppresses this setup |
| `managed_space_add_window`, `0x185dfc588` | Internal server-object contract; cannot be called with a client's numeric Space ID |
| `reposition_one_menu_bar`, `0x185cf94cc` | Returns when Space `+0x60` is null; replacement ports its movement arithmetic, not ownership |
| `update_menu_bar_alpha_on_space`, `0x185cfa954` | Returns when Space `+0x60` is null, before walking status items; status alpha updates therefore also stop on this path |
| Rebuild flush, `0x185cf921c` / `0x185ddd6e0` | Flush-region calculation asks for the output's canonical resolution; a null output logs and returns zero. The batch flush skips null window entries. Other consumers and complete rebuild behavior still need proof |
| `PKGManagedSpaceSetFrontConnection`, `0x185e02334` | Can set Space `+0xb3` when front-connection handling defers a rebuild; explicit rebuild and divest paths clear it and request a rebuild. This byte is not a durable retirement gate |
| Coordinated fullscreen reveal, `0x185e07918` | Builds its notification recipient list from fullscreen tile-entry connections (`0x185e0827c`) and posts to that list (`0x185d1a2c8`). A non-tile panel host cannot assume it receives these events; live delivery remains to be verified |
| `update_menu_status_on_space`, `0x185cf9b94` | Emits visibility notifications `0x515`/`0x516`; both known calls are inside `rebuild_one_menu_bar`, after its `+0xb3` return. Suppressing rebuild through that guard also skips these calls |
| `PKGSystemStatusBarUpdateSpaceAssignmentAndPositioning`, `0x185e9ce40` | Native status placement, cleanup and clone lifecycle remain active |
| Transactional system-status registration, `0x185ca983c` / `0x185e9d894` | Registers native status windows and schedules rebuild; general client-window creation is not equivalent registration |
| `NSStatusItem._uninstall`, `0x1845712f8` | Invalidates navigation, can clear autosaved state, closes the original window and removes replicants; not safe to invoke blindly as a detach operation |
| `NSStatusItem._wakeStatusItem`, `0x184570110` | Native registration/window recreation path requiring a replacement policy |
| `WSDisplayGetMenubarHeight`, `0x185e97a7c` | Reads server `Display+0xd8` |
| `SLSGetDisplayMenubarHeight`, `0x185eac5bc` | Reads the published shared display metric |
| `_CGXSpaceResetMenuBar`, `0x185f75714` | Updates native menu packages; does not establish retirement |

A producer gate alone does not retire existing outputs. Destroying existing
outputs alone does not prevent recreation. Recover both contracts, including
consumers that assume a native output exists, before choosing a shutdown hook.
Do not infer safe teardown or null-output handling from decompiler names.

`make probe-menu-null` checks the admitted SkyLight UUID and instruction bytes,
then executes the two null-output branches, null resolution and flush, and the
`+0xb3` rebuild guard with own-process fixtures. A guarded rebuild leaves the
existing output pointer unchanged, so the guard alone does not tear it down.
The probe does not exercise other consumers, active server state, teardown,
recreation or restoration. The alpha result does not establish that registered
status items continue to fade without an output.

`make probe-menu-creation` checks the admitted `WSWindowCreate` call site and
remaps a modified copy of its SkyLight code page in its own process, preserving
all other page bytes. It does not execute the changed instruction or establish
that the technique works or is safe in WindowServer. A creation gate must also
retire the existing menu context and preserve reveal and restoration.

`make probe-menu-context` checks the SkyLight UUID and SHA-256 of the destructor
at `0x185cfdd70..0x185cfde04` and clear routine at
`0x185e03e80..0x185e04028`. With synthetic objects it confirms that the
destructor releases fourteen fields, and that clearing menu data removes the
output/context pointers and resets reveal to one. It does not exercise a server
context or the release of an actual server window.

`make probe-menu-gate` runs `serverOutputs::write` in its own process: it checks
the decision bytes and routine prefixes, remaps the gate page with the changed
word, executes `rebuild_one_menu_bar`'s guarded return from that page, restores
it and compares the whole page with the original. It does not rebuild Spaces,
which needs WindowServer's session.

`research/tools/windowserver "outputs-retire R G B"` (the panel background,
0-255 sRGB) applies the gate in WindowServer and rebuilds every menu Space; it restores production and reports an error if any output remains.
`outputs-restore` removes the gate and rebuilds; `outputs-status` reports the
gate, the number of outputs and, while placement is installed, its stub entries,
placements and moved companion windows; `outputs-trace` adds the per-placement
detail. A WindowServer restart starts without the gate.

Live result with the installed panel: WindowServer keeps running, no `Menubar`
window is recreated across desktop, fullscreen and Mission Control changes, and
the published 48 pt height, window placement, global menu and tasks continue.
Two consumers interact with the output:

- `reposition_one_menu_bar` (`0x185cf94cc`) returns at its null-output check,
  before computing travel and before `PKGManagedMenuSpaceWalkMenuBarCompanionWindows`
  places companions. Without placement, fullscreen title bars stay at the top
  edge, as if the bar had no height. `outputs-retire` installs WindowServer-side
  placement for this path ([below](#fullscreen-companion-placement)). Verified live
  with a physical mouse: with outputs retired, the native reveal fires on
  pointer-at-top and mak4's placement tracks it frame by frame, the title-bar
  companion animating from `y=-44` (hidden) down to `y=48` (under the 48 pt panel)
  and back. `outputs-trace` shows `reveal`/`cur` ramping 0→1→0 with `tgt=1`,
  `f134=1`.
- System-status placement clips every original status window to 0×0 at the
  display's right edge; owners also create zero-size windows. Hosted items keep
  their actions. Restoring returns the windows to their slots; one zero-size,
  Space-less ControlCenter window may remain.
- `_XIsMenuBarVisibleOnSpace` (`0x185fdc740`) answers "not visible" for a Space
  without an output. AppKit's `+[NSMenu _requestMenuBarVisibility:alreadyInState:
  completionBlock:]` then waits for a reveal that never completes, and Control
  Center presents modules only from that block, so no popup opened.
  `outputs-retire` installs WindowServer's answer from the reveal
  ([below](#menu-bar-visibility)).

The reveal trigger survives retirement. WindowServer's menu-bar cursor tracking
is driven by HID input, not the output: `track-status` shows the tracking rect
armed to the full display `{0,0,1440,900}` with and without outputs, and the
rebuild reveal gate (`managedDisplay +0x190`/`+0x198`/`+0x1a8`) clear in both, so
the gated rebuild reaches `effective_reveal` (`0x185cf9330`) and a real
pointer-at-top sets the front connection's reveal target normally. Earlier
`outputs-trace` runs that showed `reveal`/`cur` stuck at 0 used synthetic
`CGEvent`/`CGWarp` motion, which does not drive that HID tracking; the user's
first 0 px report predated the per-image state fix. `native-menu-frames.hpp`
still receives no movement, but the panel host's own reveal is driven by
`0x515`/`0x516`, which are posted once a real reveal begins.
The gate is installed by `panel on` and removed by `panel off`; fullscreen
companion placement, reveal and the visibility answer are verified live; every
Control Center item opens its module with outputs retired. The original status
windows still exist, clipped to 0×0, so the status lifecycle still needs an
output-independent contract.

## MENU BAR VISIBILITY

`+[NSMenuBarPresentationInstance _isFrontMenuBarVisible]` asks
`CGSIsMenuBarVisibleOnSpace` (MIG `0x7334`) for the active Space. The server
handler `_XIsMenuBarVisibleOnSpace` (`0x185fdc740`) loads the Space's output at
`0x185fdc7a4` and branches to the reply store `0x185fdc824` with 0 when it is null.
With an output it answers the output window's flag (`+0x87c` bit 9) and, for a
stationary bar, `min(reveal Space+0x80, session +0x20 → +0xe0 → +0x290 → +0xe0) > 0`.

`server-visibility.hpp` replaces the four words at `0x185fdc7a4` with a branch to a
stub. A Space with an output runs Apple's words and resumes at `0x185fdc7b4`; one
without answers from the reveal (stationary: the same minimum; otherwise the reveal
alone), the flag being the replacement panel's. `outputs-retire` installs it after
companion placement and before the gate; `outputs-restore` removes it once outputs
are back. `outputs-status` counts output-less answers. Measured with outputs
retired: `_isFrontMenuBarVisible` 0 and `alreadyInState` 0 before, 1 and 1 after,
as with Apple's outputs.

## FULLSCREEN COMPANION PLACEMENT

Fullscreen title bars and toolbars are menu-bar companion windows. WindowServer
places them in `reposition_one_menu_bar` (`0x185cf94cc`), reached from every
menu-bar rebuild, including `managed_tiled_space_move_menu_bar` (`0x185e084f4`)
after a coordinated fullscreen reveal step. With outputs retired the function
returns at its null-output check, so companions are never moved.

`server-companions.hpp` places companions inside WindowServer while outputs are
retired; this is the only supported method:

- Both null checks (`0x185cf9510` Space, `0x185cf951c` output) branch to the
  block at `0x185cf95bc`, which loads the rect behind GOT `0x1ed552a70`
  (`CGRectZero`) into `d8/d14/d9/d10` and jumps to the epilogue `0x185cf9b10`.
  The block becomes `ldr x16,#8; br x16; .quad stub`. The stub receives the
  untouched `x0` (Space) and `d0` (reveal), places companions for a non-null
  Space, loads the same rect and continues at the epilogue. The return value
  and travel output (`x2`, never written) stay as the native null path leaves
  them; Spaces with an output never reach the block.
- Inputs are the native ones: `calculate_menu_bar_max_companion_height`
  (`0x185cfc0c4`), `menu_bar_bounds_for_space` (`0x185cf8e94`, from the published
  `Display+0xd8` height), `PKGManagedMenuSpaceGetMaximumCompanionWindowOffset`
  (`0x185e08af4`), `PKGManagedMenuSpaceUsesStationaryMenuBar` (`0x185e08854`) and
  the reveal passed to the function. Travel is `menuReveal::travel`, which
  `make test-native-reveal` matches bit for bit with `0x185cf9564..0x185cf95b4`.
- Placement is Apple's: `PKGManagedMenuSpaceWalkMenuBarCompanionWindows`
  (`0x185e081d0`) with the companion block `0x185cfc1a8`, whose captures are mode
  (`+0x20`, session `+0x20 → +0xe0 → +0x290 → +0x10`), bar bounds
  (`+0x28..+0x40`), travel (`+0x48`) and Space (`+0x50`). None of these read the
  output. The invoke takes `(block, PKGSpace, CGXWindow)` and reads only those
  captures, so a compiler block calls it with a literal holding them. The walk
  acts only on tiled (fullscreen) Spaces.
- The maximum companion offset is client-supplied. On the admitted SkyLight build,
  the getter's block (`0x185e08bdc..0x185e08bf8`) takes the maximum float at each
  tile entry's `+0x58`, starting from zero. `PKGTileSpaceSetMenuBarCompanionWindow`
  stores the companion at `+0x48` and its supplied offset at `+0x58`
  (`0x185e10be0..0x185e10be4`), then rebuilds the Space's menu bar. A zero limit
  does not establish that output creation omitted initialization.
- `outputs-retire` installs it before the gate; `outputs-restore` removes it
  after outputs are rebuilt, and a failed retire removes it with the gate.
  Installation admits the SkyLight UUID, the null checks, null block, epilogue,
  mode load, capture stores and each routine's first instructions. A
  replacement runtime re-points the stub to its own image.
- `outputs-trace` reports, since install, each placement's Space, type, reveal,
  bar rect, companion height, offset, stationary flag, mode and travel, and each
  moved companion window's frame before and after, bounded at 200 lines.

`make probe-menu-companions` patches the null block in its own process, calls
`reposition_one_menu_bar` with an output-less Space and a recorder in place of
placement, and checks that the Space and reveal reach it, the null-Space path
skips it, the native rect returns and travel is not written. Removal restores the
page byte for byte. Placement on real tiled Spaces needs WindowServer and is not
exercised by the probe.

Not used: placement by app runtimes (AppKit) or by the panel host (accessibility
or client window moves), keeping or hiding a native output, and session state.
Those would miss apps without a runtime, add a cross-process move per reveal frame
and lag the native frame; the WindowServer path costs one placement walk inside
a rebuild that already runs.

## STATUS LIFECYCLE PROBE

`make probe-status-lifecycle` creates and removes an item in its own prohibited-
activation process. It admits AppKit UUID, selector encoding and SHA-256 of the
first 16 instruction bytes for `_uninstall` and `_wakeStatusItem`. Results are
written to ignored `research/local/status-lifecycle/result.json`.

On the admitted build, `_uninstall` clears `_cgsItem`; the retained button and
its action remain usable without restoring registration. The button getter and
public visibility toggle do not restore registration in this fixture.
`_wakeStatusItem` does restore it. The original native window remains in the
WindowServer census after `_uninstall`, although no longer visible. Thus that
call alone does not retire native production or the original window. The probe
uses no autosave name and does not establish saved-order/settings preservation.
A generic compatibility lifecycle and native-window teardown still need proof.
In an own-process fixture, closing the retained window again leaves its window ID
listed and wake reuses that ID. Clearing `_fWindow` before wake causes AppKit's
status registration to trap, so that field cannot simply be cleared as teardown.
`make probe-status-window` removes the own-process window from AppKit's window
list, requests its release, constructs a new `NSStatusBarWindow`, attaches the
retained button and wakes registration with a new window ID. The button action
still fires, but the original window remains listed. This does not establish
saved settings, custom-view behavior or a complete restoration contract.

## IMPLEMENTATION GATES

1. Prove output-independent reveal/fade, display metrics and Space lifecycle
   with the smallest admitted-build probe. Keep normal WindowServer services.
2. Implement an item compatibility lifecycle that preserves APIs, actions,
   settings/order, custom views, accessibility and owner restarts without native
   status registration/windows/clones.
3. Implement validated native producer gates and teardown/restoration for app
   publication, native status production and WindowServer menu outputs.
4. Test creation pressure: new app, item, Space, fullscreen wall, display/scale,
   appearance and front-app changes must not recreate native bar production.
5. Verify exact restoration and recovery, including persistent item settings,
   off/on, partial failure, host/owner restart and native metric restoration.

## VALIDATION

`build/menu-retirement-audit PANEL_HEIGHT` inventories native outputs/selected
system slots and compares published height. It deliberately never certifies
retirement from an empty census. Controller `status` queries report only the
owners that respond; do not use `inspect` as a read-only substitute when it may
load a runtime. Save raw probe artifacts under ignored `research/local`.

Before changing live state, check the running panel. Never call CG/SLS client
display APIs inside WindowServer or use session teardown to retire the bar.

## SEE ALSO

[Panel checklist](../PANEL_CHECKLIST.md), [implementation map](NOTES.md),
[native Space contracts](NATIVE_BAR_SPACES.md), [native analysis](REA.md),
[tray contract](TRAY.md).
