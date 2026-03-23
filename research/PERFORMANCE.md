# Native runtime cleanup and performance (2026-10-11)

## Compatibility continuation (2026-10-17)

Public and native Wi-Fi callbacks now share one coalesced fresh read. A new
regression reproduced duplicate reads when a late old-session callback replaced
a newer session's queued marker; session validation plus compare/exchange fixes
that case. Real-thread tests and ThreadSanitizer pass. Battery notification bursts
also share a queued read, and an assets-directory change invalidates rendered
composites as well as decoded icons. The latest icon runtime is applied.

Loaded menu runtimes now expose a main-loop CFMessagePort for explicit commands.
This eliminates repeated loader workers once the endpoint exists, including in
the tested sandbox owner and live Control Center. First-load worker-exit
verification can still fail and retain mappings; the endpoint does not repair
that underlying loader lifecycle issue. No uncertain command is silently replayed.
Input, drawing and menu tracking do not use this control channel.

Fitting status slots preserve WindowServer's native cross-owner spacing rather
than packing every owner's windows together. A regression with two interleaved
signed AppKit owners fails before the fix and passes afterward without overlaps.
Compressed bars still fall back to local packing (`packedGroups`); global
cross-owner compression remains unfinished. New status items are adopted from
occlusion, move and resize notifications, with an installation-generation guard and no
polling. Real AppKit tests check adoption, removal and unchanged idle layouts.

The native Control Center module uses a scoped public window-setter wrapper for
vertical bounds. REA, Java and helper model processes are research tools; none
is required by the rendering path. These checks establish specific correctness
and idle-work properties, **not complete replacement performance parity**.
Whole-bar input latency, CPU/GPU/memory/wakeups and native reservation remain
promotion gates. Earlier entries below describe the implementation at that time.

## Signal and surface follow-up (2026-10-17)

Wi-Fi signal handoff now schedules one main-queue drain for a pending burst and
uses its newest report. It avoids the former stale middle-state result when
reports return to the displayed level before the queue runs. Unchanged icons
still skip image updates. No polling timer was added. Session/interface
invalidation and power-state precedence are tested, including concurrent
delivery with ThreadSanitizer. This proves queue correctness, not RF-to-screen
latency: zero actual quality callbacks were observed in the live capture.
The tracker now also wraps the native delegate's existing UI-state and scan-result
callbacks, forwarding first and coalescing fresh RSSI reads. Exact runtime ABI
checks and restoration tests pass, including ThreadSanitizer and a callback
already in flight during restart. Both hooks passed the live encoding checks.
No extra scan, polling timer or private UI proxy client was added. End-to-end
signal latency and CPU impact remain unmeasured.

Narrow floating status surfaces clamp the native right inset to the remaining
width after fitting the hosted owner group. Lifecycle tests (21 checks), icon
overlay migration and signed ordinary/sandboxed owner loading pass. The
disposable SwiftUI probe also retains model updates and anchored popovers
through movement/restoration. These are functional checks; no new native versus
replacement performance benchmark was performed. Ghidra/REA analysis costs are
development-only and do not run in the menu-bar rendering path.

## Menu surface follow-up (2026-10-12)

The independent preview caches one CoreText model shared across all displays,
coalesces menu mutations, redraws only changed hover regions, and detaches its
observers on restore. Native tracking hooks exist only during its popup session;
mouse/arrow navigation needs no polling timer, global event tap or AX IPC.

The existing title-only gate passed again with research analysis processes
stopped: native 18.160 ms, mak4 16.024 ms median for 10,000 warm draws over seven
rounds. Raw results are `menubar-titles-benchmark-2026-10-12.json`. Native app
loading, sandbox extensions, unchanged idle drawing and exact restoration passed.

This establishes the title renderer's drawing result. The complete replacement
still needs status behavior, reservation and whole input/display/resource gates;
the preview is not promoted on this microbenchmark alone.

The status preview adds no idle timer. Its disposable real-AppKit test verifies
unchanged layout counts while idle and coalesced width updates (one layout in
the recorded run), plus stale-work rejection after reapply. It still performs
one batched WindowServer geometry query for visible items per layout event.
Self-generated frame notifications do not schedule a second pass. Owner discovery is
explicit, and custom system/third-party views are skipped. These checks are
lifecycle/resource safeguards, not a stock-versus-replacement CPU/GPU or input
latency benchmark. Whole-bar performance parity remains unproven.
Signed ordinary and sandboxed disposable status owners also passed native
injection, unchanged idle layout counts and restoration. Results are in
`menubar-status-native.json`; lifecycle evidence is in
`evidence/menu-replacement/status-preview.log`.
Native injector worker-exit checking now retains a thread right through the
check, avoiding recycled borrowed port names, and releases it afterward. A
64-load disposable-child stress check plus signed ordinary/sandboxed owner
integrations pass. This is a resource-lifecycle fix; no end-to-end latency
improvement is claimed from those tests.

The older named-app/LLDB button loader, sandbox-token helper and Finder button
launch-time load have been removed. A one-time release of previously named
runtimes remains for upgrades. The native runtime releases an older button hook
before saving AppKit's implementation, including a hook installed from a different
path. The watcher restarts on the next global `on` when its controller/runtime
fingerprint changes.

The controller shares app selection between CLI and service commands. Initial
loads provide scoped sandbox read extensions directly; no code-signing entitlement
query is needed. The watcher reuses extension tokens. Button views cache their
kind and clear that cache on restore. The button colour set is reversed for native
macOS apps (see the README); the bundle-identifier check runs once per process.

## Measurement

`make benchmark-buttons` uses disposable background-only AppKit bundles so a
running desktop watcher cannot race the measurements. Five warm runs measure
9,000 button updates each. The saved before results use the original source and
the same isolated benchmark; the after results include the hook-handoff regression
check. Timings include normal scheduler noise and are specific to this machine.

| Metric | Before | After |
| --- | ---: | ---: |
| Unsandboxed warm draw median, 9,000 updates | 9.787 ms | 6.224 ms |
| Sandboxed warm draw median, 9,000 updates | 9.745 ms | 5.355 ms |
| Unsandboxed repeated command internal median | 0.155 ms | 0.157 ms |
| Sandboxed repeated command internal median | 12.362 ms | 10.221 ms |

Raw results: `windowbuttons-benchmark-before.json` and
`windowbuttons-benchmark.json`. Initial load latency did not consistently improve;
this change primarily reduces redraw work and repeated sandboxed command overhead.
The old runtime fails the new different-image handoff/stock-restore check; the
new runtime passes it.

## Dock and menu bar

The Dock caches display scale until a display reconfiguration and resets one
settle timer during animation instead of queuing a timer block per layout.
Repeated Dock/menu-bar applies reuse decoded pieces and existing renders.
Dock commands omit an extra ping before the real request. WindowServer loading
uses the shared native injector by default, followed by the existing vnode file
channel; explicit `MAK4_INJECTOR=lldb` remains available for diagnostics.

`make test` and `make test-inject` pass. Native loading and menu-bar file-channel
main-queue delivery were exercised in a disposable child. Live WindowServer
loading and Dock animation timing were not measured in this change.

## Experimental menu-title replacement

`make test-menubar-titles` alternates stock AppKit and mak4 rendering on the same
real `NSMenuBarItemView`, seven rounds of 10,000 warmed draws into a bitmap
context. On this Mac, the recorded run measured **32.526 ms stock / 29.228 ms mak4**
(medians), about 10% less drawing time. The benchmark fails if mak4's median is
slower. This measures warmed title drawing, not whole-bar performance, initial
text construction, menu opening latency or end-to-end app switching.

Disposable native-loader tests passed for both sandboxed and unsandboxed menu
owners. They verify different replacement pixels, exact stock pixels after off,
unchanged title draw/build counts over an idle interval, status without injection,
and restoration across changed runtime hashes. Title tests also verify native
menu model/actions/shortcuts, changed and attributed titles/fonts, Unicode/RTL
text, geometry changes and runtime handoff.

`make test-menubar-layers` uses actual CoreAnimation layers with a controlled
context inventory. It checks event-driven root attachment, geometry updates,
backdrop opacity clamping, surface-only scale changes, shared bitmaps, retired-root cleanup and full restoration, including
queued events after off. The new background runtime creates no polling timer. Bars of the same dimensions
share one rendered bitmap; its cache retains at most eight size/scale variants.
Live WindowServer apply/status/dump and off/on/status passed; the appearance and
bar dimensions were preserved. Live Space/display transitions remain unmeasured.

Raw evidence: `menubar-titles-benchmark.json`, `menubar-titles-native.json` and
`evidence/menu-replacement/`. These results do not establish the user's required
whole-bar speed parity; the full replacement is still incomplete.

## Folder previews

One algorithm lives in `src/preview.hpp`, shared by the folderpreview CLI and the
Finder runtime. It shows the file types KDE previews by default (all thumbnailers
except text), skips symlinks and empty files, has no size cap, decodes images with
ImageIO directly, and draws with KDE 4's frames (frame width/85, per-file tilt
seed). Folders with fewer than four pictures fill the remaining tiles with their
ordinary icons (a mak4 addition). This is the same look the runtime always drew;
the two unused alternative backends were removed, so the picking and drawing code
has one path now. The per-thread UTI cache in `utiFor()` stops the type database
being queried again for an extension already seen.

### Standalone benchmark (render time, CPU, memory)

`make benchmark-previews` builds disposable fixtures (4 JPEGs plus one large valid
JPEG with 6 MiB of trailing padding, mp4/mkv/webm clips, 4 one-page PDFs, 4 FLAC
with and 4 without cover art, 240 empty subfolders), clears the mak4 thumbnail
cache for the cold cell, and repeats 7 times per cell inside an isolated `HOME`.

Medians, n = 7 (cold = mak4 disk cache cleared; warm = cached). CPU is the median
of that folder's 7 cold cumulative CPU deltas (it includes the ffmpeg child for
videos); peak memory is the largest RSS across that folder's cold runs:

| Folder | cold | warm | median cold CPU | peak MiB |
| --- | ---: | ---: | ---: | ---: |
| images | 9.37 ms | 3.98 ms | 12.15 ms | 21.5 |
| videos | 120.94 ms | 3.43 ms | 115.12 ms | 24.7 |
| pdfs | 37.15 ms | 2.43 ms | 7.33 ms | 25.0 |
| audio (cover art) | 8.96 ms | 3.82 ms | 11.96 ms | 22.2 |
| audio (no art) | 5.95 ms | 5.45 ms | 12.85 ms | 20.4 |
| subfolders (240) | 0.18 ms | 0.17 ms | 0.19 ms | 24.7 |

Cold cost is dominated by decoding and thumbnail work (videos fork ffmpeg; PDFs go
through Quick Look); a warm run is a cache read, so every folder is a few
milliseconds. Audio without cover art has no thumbnail at all, so its filler-icon
tiles are the whole cost. Scanning a folder of 240 entries costs ~0.18 ms.

Raw results: `research/preview-benchmark.json`, `research/evidence/preview-benchmark.log`.

### Live Finder wall-clock and main-thread proof

`tests/preview-live.sh` opens one Finder window of 24 folders × 6 heavy (6000 px)
JPEGs on a cold cache, samples Finder while the previews render, and times how long
until every preview appears:

| Time until every preview appeared | Main-thread `preview::` frames in a 10 s `sample Finder` |
| ---: | ---: |
| 0.90 s | 0 |

The rendering, directory scanning and Quick Look calls happen on Finder's four
background `std::thread` workers; the 10 s sample shows no `preview::` frames on the
main thread and shows the work split across four worker threads (and their dispatch
queues). The live run reported 61 folders seen, 32 with previews, 54 renders, 3 MiB
cached, 0 waiting. Evidence: `research/evidence/preview-live.log` and
`research/evidence/finder-preview.sample.txt`. A window screenshot was not taken
because the display was locked at capture time.
