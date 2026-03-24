# Performance status

Full replacement performance parity is unproven. Promotion requires native-or-
better menu-open/app-switch latency and total CPU, GPU, memory and wakeups with
analysis tools stopped. Full replacement must disable native UI creation, rendering
and update work; hidden or alpha-zero native windows do not satisfy that gate.
The native bar remains available during development. The user test fails visual,
overview/fullscreen and combined-content acceptance; native UI shutdown is absent.
See [Claude execution handoff](CLAUDE_HANDOFF.md) for the current issue list.

## Current safeguards

- Menu titles use cached CoreText lines; mutations coalesce into one shared model.
- Menu/status input stays inside the owner, without AX IPC or polling.
- Status layouts are event-driven and use one batched native-window geometry query.
  Native-height attached hosts reuse the injected/native background, avoiding
  duplicate images, backdrop effects and a full-width translucent window. Hidden
  native slots keep their hosts offscreen. Injected layer repairs reuse cached art.
- Width changes coalesce; unchanged idle layout counts are checked.
- New status items use deferred, generation-checked window notifications.
- Wi-Fi public/native bursts share fresh reads; stale sessions/interfaces are
  rejected. Real-thread and ThreadSanitizer checks pass.
- Unchanged icon states skip artwork updates; asset changes invalidate composites.
- Battery notifications coalesce reads.
- Loaded menu commands reuse a main-loop CFMessagePort; first load uses the native
  injector. Unconfirmed worker exit retains mappings safely.
- Oxygen panel images and decoded pieces are reused. Dock animation uses GPU
  nine-slice resizing and one resettable settle timer.
- Replacement panels load only needed directional pieces. Solid opaque mask
  centers release source bitmaps. A bounded image cache supplies immutable
  panel renders. One background per display avoids repeated alpha composition
  under overlapping status hosts. Unchanged layout does not request drawing;
  drawing performs no file reads.
- Adaptive opacity uses Core Animation for its fade and endpoint visibility.
  Duplicate targets keep the current animation. Coverage takes one WindowServer
  snapshot per update across displays; fixed modes and pinned states skip it.
- The independent Dock model uses Workspace/preference events and vnode metadata
  checks, coalesces event bursts, and publishes only changed immutable snapshots.
  App lifecycle/activation events reuse cached preferences; only preference events
  or an explicit refresh invalidate them. Resolved bookmark targets are cached for
  activation/hide/unhide events. Launch/termination rebuilds the prepared target
  rows from cached preferences. Explicit open/reveal resolves only its selected
  bookmark, without UI or mounting. No polling or per-target vnode watchers are added.
  It has no polling timer or native tile/rendering dependency. A three-second live
  idle watch emitted only its initial snapshot; this is not a performance benchmark.
- Task applet views share decoded Oxygen pieces and a bounded immutable frame
  cache across displays. Icons are cached by item identity; drawing reads neither
  files nor application state. Unchanged snapshots skip view updates. Reordering
  reuses buttons, while removed tasks release their icon/view slots. The last
  model subscriber stops collection unless an explicit CLI watcher remains.
- The shared Digital Clock renderer caches time/date lines. Only the active menu
  owner schedules a next-minute timer; inactive owners retain cached glyphs and
  handle locale/timezone/clock/wake invalidation lazily. Disabling the clock removes
  its environment observers as well as its timer. Drawing clips to its slot,
  reads no files/state, and skips nonintersecting dirty regions.
- Application activation uses one LaunchServices open/reopen operation instead of
  a process scan followed by direct activation. End-to-end native parity remains
  unmeasured. Command-click reveal makes one public Workspace dispatch; no
  filesystem search or application launch is added by the adapter.
- Interactive task/clock testing and PNG export use one composition view and the
  same frame caches. Export forces 2× artwork independently of the display scale.
  The temporary host uses AppKit event dispatch, signal sources and a one-shot
  expiry without exit polling. Stop removes subscriptions, minute timers and
  environment/wake observers. Background rasterization happens on size/scale
  changes; steady drawing uses cached imagery/glyphs. No native work is suppressed
  by the test host, so its resource use does not establish replacement parity.
- Finder preview rendering uses background workers and bounded caches.

## Recorded measurements

Measurements are local component results on the tested machine, not a
whole-system replacement benchmark.

| Component | Recorded result | Artifact |
| --- | --- | --- |
| Menu titles, 10,000 warm draws, median of seven rounds | native 18.160 ms; mak4 16.024 ms | `menubar-titles-benchmark-2026-10-12.json` |
| Window buttons, 9,000 warm updates | 6.224 ms plain; 5.355 ms sandbox | `windowbuttons-benchmark.json` |
| Window-button repeated command | 0.157 ms plain; 10.221 ms sandbox | `windowbuttons-benchmark.json` |
| Finder: 24 folders × 6 large JPEGs | all previews visible in 0.90 s; zero main-thread preview frames in 10 s sample | `evidence/preview-live.log` |

Standalone folder-preview medians, seven runs per cell:

| Folder | Cold | Warm | Cold CPU | Peak RSS |
| --- | ---: | ---: | ---: | ---: |
| Images | 9.37 ms | 3.98 ms | 12.15 ms | 21.5 MiB |
| Videos | 120.94 ms | 3.43 ms | 115.12 ms | 24.7 MiB |
| PDFs | 37.15 ms | 2.43 ms | 7.33 ms | 25.0 MiB |
| Audio with cover | 8.96 ms | 3.82 ms | 11.96 ms | 22.2 MiB |
| Audio without cover | 5.95 ms | 5.45 ms | 12.85 ms | 20.4 MiB |
| 240 subfolders | 0.18 ms | 0.17 ms | 0.19 ms | 24.7 MiB |

Cold clears the isolated thumbnail cache. CPU includes media helper work.
Raw data: `preview-benchmark.json`. Native Wi-Fi callbacks have been observed;
RF-to-screen latency and their total CPU cost remain unmeasured.

## Verification commands

```bash
make test        # fast checks
make test-live   # foreground suites; run serially with native bar visible
make test-panel-preview # serial interactive input/exit checks
make benchmark-buttons benchmark-previews
```

Run foreground integrations sequentially. Stop REA/Ghidra and model helpers before
benchmarking. Separate first-load cost, warm rendering, input latency and idle
resource use. Test attached thin/thick panels, display scale, app switching,
fullscreen, Spaces and restoration. Inspect the current foreground app before
fullscreen checks and reuse it when already fullscreen. Dock items in the replacement exclude Trash;
widgets require no implementation or performance budget.

Background tests cover cache consistency and the settled opaque-frame composition. KDE 6
rendering fidelity and compositor behavior remain separate acceptance gates;
the existing injected Dock and bar remain the visual reference.
