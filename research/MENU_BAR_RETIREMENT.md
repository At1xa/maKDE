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
| `dock/menubar-fade.hpp` | Wraps Dock imports `SLSTransactionSetMenuBarSystemOverrideAlpha` and `SLSTransactionClearMenuBarSystemOverrideAlphas`; applies window alpha to exact mak4 output IDs in the same transaction | Retain native transaction timing only if independent of native bar production, otherwise replace its event source; this fade is not native bar retirement |
| `space-windows.hpp` | Uses `SLSAddWindowsToSpaces`/`SLSRemoveWindowsFromSpaces`; maps desktops/fullscreen walls from managed Space dictionaries | General WindowServer integration to retain; it does not retire native menu packages |
| `panel-host.mm` | Records each Space's front app using Workspace/AX/window data; owns composition, geometry, input and popup anchors | Continue with native bar outputs absent; validate unvisited/new Spaces and app/owner restarts |
| `server-height.hpp` | Writes the admitted server display menu-height field, rebuilds display configuration and posts safe-aperture notification 127 | Preserve independent native metric publication and restoration after producer shutdown |
| `work-area.hpp` | Hooks `NSScreen.visibleFrame` in injected apps to reserve thickness | Determine whether native metric publication makes this redundant; verify uninjected and fullscreen apps before removal |
| `status.mm` | Adopts native item views/roots; leaves native placeholders/windows; uses original status windows for native event delivery and ordering; retains `NSStatusItem` registrations | Replace the original-window/action dependency, registration, persistence/order and wake/recreation lifecycle before teardown |
| `icons.cpp` | Installs owned `NSStatusItem.view` artwork; reads native state/controllers and invokes native module actions | Keep required state/action service adapters without requiring native registered bar slots; cover clock lifecycle as well as visible artwork |
| `status.mm` popup/module bridge | Uses native menu/module windows and event loops; composed frame comes with input or from host endpoint message 5 | Preserve menu/popover placement and interaction when original status windows/registrations are gone |
| `menubar/runtime.cpp` and optional menu-bar commands | Can alter native backdrop/title opacity or replace native layer contents | Not a retirement mechanism; keep out of the supported replacement path |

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
exports and runtime admission checks support this map; shutdown is not yet probed.

| Native interface | Established contract / remaining limit |
|---|---|
| `NSMenuBarDisplayWindow._ensureReplicantWindows`, `0x184b6b204` | Lazy title-source producer; current hook gates it and retires replicants |
| `SLSTransactionSetMenuBars`, encoder `0x185f64c90`, decoder `0x185d5727c` | Publishes per-bar/global settings and source window IDs; source publication is distinct from the server's final output |
| `rebuild_one_menu_bar`, `0x185cf6a30` | Creates native `Menubar` output through `WSWindowCreate`; server-owned menu Space stores its output at `+0x60` |
| `managed_space_add_window`, `0x185dfc588` | Internal server-object contract; cannot be called with a client's numeric Space ID |
| `reposition_one_menu_bar`, `0x185cf94cc` | Returns when Space `+0x60` is null; replacement ports its movement arithmetic, not ownership |
| `update_menu_bar_alpha_on_space`, `0x185cfa954` | Returns when Space `+0x60` is null, before walking status items; status alpha updates therefore also stop on this path |
| `PKGManagedSpaceSetFrontConnection`, `0x185e02334` | Can set Space `+0xb3` when front-connection handling defers a rebuild; explicit rebuild and divest paths clear it and request a rebuild. This byte is not a durable retirement gate |
| Coordinated fullscreen reveal, `0x185e07918` | Builds its notification recipient list from fullscreen tile-entry connections (`0x185e0827c`) and posts to that list (`0x185d1a2c8`). A non-tile panel host cannot assume it receives these events; live delivery remains to be verified |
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
then executes the two null-output branches and the `+0xb3` rebuild guard with an
own-process synthetic Space. A guarded rebuild leaves the existing output
pointer unchanged, so the guard alone does not tear down an existing output.
The probe does not exercise other consumers, active server state, teardown,
recreation or restoration. The alpha result does not establish that registered
status items continue to fade without an output.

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
