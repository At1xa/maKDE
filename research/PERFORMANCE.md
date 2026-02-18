# Native runtime cleanup and performance (2026-10-11)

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
| 1.03 s | 0 |

The rendering, directory scanning and Quick Look calls happen on Finder's four
background `std::thread` workers; the 10 s sample shows no `preview::` frames on the
main thread and shows the work split across four worker threads (and their dispatch
queues). The live run reported 36 folders seen, 30 with previews, 36 renders, 3 MiB
cached, 0 waiting. Evidence: `research/evidence/preview-live.log` and
`research/evidence/finder-preview.sample.txt`. A window screenshot was not taken
because the display was locked at capture time.
