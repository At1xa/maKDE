Dependencies under replacement review and proposed tools.

## DESCRIPTION

This document separates current dependencies to examine from possible replacements
and additions. Nothing listed as a candidate is selected or installed by this
review. todo/dependencies records dependencies retained for now,
including REA and its supporting tools, C/C++/POSIX, KDE, Git and make.
Qt and Apple-specific dependencies remain outside this review's scope.
Native menu-bar retirement remains the priority.

## CURRENT DEPENDENCIES TO REVIEW

| Dependency | Use | Requirement |
| --- | --- | --- |
| Bash | Icon commands, administrator prompting, build and test glue | Required by remaining shell helpers |
| zlib | Compressed icon-cache backups; linked with `-lz` | Runtime library, normally supplied by the platform |
| FFmpeg (`ffmpeg`) | Video thumbnails and embedded artwork beyond native preview coverage | Optional preview fallback |
| FFmpeg (`ffprobe`) | Media duration used to choose a thumbnail position | Optional; code handles absence |
| pkg-config interface | Qt compiler/linker flags for asset exporters; implementation is not pinned | Review current usage |
| librsvg (`rsvg-convert`) | Rasterize fallback theme SVG icons in [asset scripts](../mak4/assets/build-oxygen.sh) | Review current usage |
| Unix text/file/process utilities | `awk`, `sed`, `grep`, `sort`, `cut`, `tr`, `head`, `tail`, `wc`, `find`, `xargs`, `cat`, `cp`, `mv`, `rm`, `ln`, `mkdir`, `rmdir`, `chmod`, `mktemp`, `touch`, `ls`, `du`, `date`, `sleep`, `dirname`, `basename`, `uname`, `ps`, `pgrep`, `kill`; scripts use host implementations | Review current usage |

See [preview.hpp](../mak4/src/preview.hpp), [iconcache.hpp](../mak4/src/iconcache.hpp),
[mak4](../mak4/src/mak4.c) and [installer](../mak4/src/install.c).

Transitive dependencies of FFmpeg and librsvg vary by installation and have not
been fully audited. Host-provided portable tools are listed by upstream name;
listing them does not imply a separate installation.

## REPLACEMENT CRITERIA

The following are source-based engineering judgments, not measured performance
results. Existing usage explains why a dependency is present; it does not by
itself justify retaining it. Prefer removal where a small native implementation
can preserve behavior. Do not replace established codecs, formats or file-copy
contracts merely to change the calling language.

Distinguish removing an executable, removing an interpreter and removing a
library. Calling zlib or FFmpeg from C/C++ removes a command boundary at most;
it retains the underlying implementation. The same applies to LuaJIT FFI.

[LuaJIT FFI](https://luajit.org/ext_ffi.html) calls C functions and manipulates C
structures. It can express orchestration around native libraries, but it does
not supply SVG rendering, codecs, compression or snapshot semantics. Introducing
it also introduces a runtime and bindings to maintain. No LuaJIT implementation,
macOS integration probe or performance comparison has been run for this review.
C is the default for native replacements; Objective-C supports Cocoa integration.
C++ and Objective-C++ require a significant advantage over C or Objective-C for
the specific use case. Runtime scripting uses LuaJIT; Bash is limited to build,
installation and test glue.

### Bash

**Current reason:** The C [command](../mak4/src/mak4.c) still invokes Bash helpers
for app icons, folder icons and administrator prompting. Theme orchestration
and the WindowServer controller run in C; runtime loading and process helpers
use LuaJIT. Build, installation and test glue also use Bash.

**Disposition:** Replace remaining runtime Bash with C or LuaJIT, preserving
argument handling, elevation, process identity and restoration. Keep build,
installation and test glue in Bash.

### zlib

**Current reason:** [iconcache.hpp](../mak4/src/iconcache.hpp) already calls zlib from
C++ to read/write compressed restore backups, and [svg-filter](../mak4/src/svg-filter.cpp)
reads `.svgz` artwork through it. Restore accepts gzip backups and
checks decompression completion and size limits.

**C/C++:** The integration is already native. Removing the library would require
another compatible gzip/DEFLATE implementation, or a backup-format change while
retaining a way to restore existing files. Writing our own compressor/decoder
adds format and corruption-handling work without an identified project benefit.

**LuaJIT:** Would call the same library through FFI or require another compressor;
it does not remove the format dependency. **Disposition:** retain zlib unless a
specific library-size, compatibility or deployment problem is demonstrated.

### FFmpeg executable

**Current reason:** FFmpeg supplies pictures for the Finder folder-preview
feature. For example, a folder containing movies can show miniature frames from
those movies on its folder icon. FFmpeg is not involved in panel rendering,
menu-bar replacement, tray icons, animation, screen recording or video playback.

[preview.hpp](../mak4/src/preview.hpp) first checks its thumbnail cache. For an uncached
video, it asks macOS Quick Look for a thumbnail. Only if that fails and the file
is recognized as video does it run FFmpeg. It extracts one frame, scales it to the
thumbnail bounds and returns PNG bytes. When available, ffprobe supplies duration
so extraction starts about 20% into the video instead of at an opening black frame;
the FFmpeg thumbnail filter selects a representative frame from a small batch.

There is a second use for audio folder previews: display embedded album artwork,
not a generated waveform. A native FLAC parser and AVFoundation handle their
respective paths first. Other audio types reaching the fallback use FFmpeg to
extract the first video/image stream. The source mentions Matroska/WebM video
and Ogg/Opus/WMA audio as examples; actual success depends on the file, installed
decoders and native preview providers, not just its extension.

FFmpeg is optional: the code searches existing Homebrew/local executable paths
and returns no thumbnail if it is absent. The folder composer can use other
previewable files or ordinary file icons. Removing FFmpeg therefore reduces
folder-preview coverage when native extraction fails; it does not break the
panel. Cached thumbnails can mask this difference, so compare uncached inputs
when deciding whether the fallback is useful. Missing-thumbnail results are also
cached, which must be accounted for when rechecking coverage.

Measured on a disposable 10 s 1280x720 H.264 fixture: ffprobe took 30 ms, ffmpeg
frame extraction with PNG output took 70-80 ms, and an FFmpeg process start alone
took 30-50 ms. PNG encoding added no measurable time over raw RGBA output. Quick
Look handles this fixture, so the measured path applies only to uncached
containers native preview cannot open.

**C/C++:** Linking the relevant FFmpeg libraries could replace spawning the tool,
but retains FFmpeg and adds explicit demuxing, decoding, seek, conversion and
cleanup code. An independent replacement needs a defined format/codec coverage
target; the language itself provides none. Removing the fallback is a deliberate
feature reduction, not equivalent replacement. Process-cost and robustness
measurements should decide whether library integration is worthwhile.

**LuaJIT:** Spawning FFmpeg preserves the dependency; FFI integration needs the
same native libraries and lifecycle work. **Disposition:** retain coverage for
now; compare the executable with direct native library use only if measurements
identify this path as a material cost.

### ffprobe executable

**Current reason:** `ffmpegFrame()` reads duration with ffprobe and seeks to 20%
before extracting a frame. If ffprobe is absent, the code starts at zero.

On the same fixture ffprobe measured 30 ms per invocation; direct demuxing would
move that read into the decode process.

**C/C++:** A direct demuxer integration could obtain duration and decode within one
operation, eliminating this extra executable invocation. Hand-parsing every media
container solely for duration is broader work. Omitting duration is already a
supported fallback but changes frame selection.

ffprobe ships with FFmpeg, so dropping the call removes no installed dependency.
It runs once per uncached video that Quick Look cannot open. Without it the frame
comes from the opening seconds, often black, instead of KDE ffmpegthumbs' 20%.

**LuaJIT:** Can orchestrate either operation but does not decode container metadata
by itself. **Disposition:** retain the call while the FFmpeg executable is used;
the reduced-library helper below obtains duration in-process.

### Smaller media backend

Evaluated 2026-11-28 and adopted: `build/mak4-thumbnail` (`src/thumbnail.c`,
about 36 KB) replaces the ffprobe call and the ffmpeg PNG pipeline. It links
FFmpeg's libavformat, libavcodec, libavutil and libswscale, runs out of the
Finder process and returns BGRA with dimensions instead of a PNG.

It reproduces the old command's frame: input seek 20% in, the thumbnail
filter's most-representative-of-20 rule over the decoded planes (deeper
samples reduced to 8 bits), display rotation, and a fit that keeps the aspect
ratio. Conversion uses the frame's colour matrix and range. Covers are read
from the first video stream and only shrink.

`make probe-thumbnail` builds disposable fixtures and compares both paths.
H.264 and HEVC Matroska, VP9 and 10-bit AV1 WebM, rotated MP4, HDR10 HEVC,
full-range H.264 and odd sizes are byte-identical. Peak RSS is 7 to 29 MB
against 10 to 47 MB, and wall time is equal or lower. Audio without a cover
and unreadable files give no image on both paths. A truncated Matroska file
now yields a frame where the old command yielded none.

The decoding libraries stay: minimp4, libvpx or dav1d each cover one
container or codec family and would need their own demuxing, seeking,
scaling and cover handling to reach the same coverage. A reduced FFmpeg
build would shrink the dependency only if mak4 vendored FFmpeg instead of
using Homebrew's.

### Lilu and injection

[Lilu](https://github.com/acidanthera/Lilu) is a kernel extension offering kernel,
process and framework patching through plugin kexts. It is not an ordinary
user-process injection library. The inspected upstream
[build configuration](https://github.com/acidanthera/Lilu/blob/master/Lilu.xcodeproj/project.pbxproj)
selects `ARCHS = x86_64` and x86-specific disassembler settings, with x86/ACID32
valid architectures; it does not establish an Apple-silicon arm64e target.

Mak4's [loader](../mak4/src/inject/main.cpp) uses Mach task access, remote memory,
an arm64e bootstrap and authenticated target-process calls. Its restoration and
generation lifetime contracts are part of that user-process architecture.
The inference from the architecture mismatch is that Lilu cannot replace this
loader as supplied. Kernel/plugin integration would add a different lifecycle
and would not establish task access, library-validation compatibility, pointer
authentication or native bar retirement on the supported build.

**Disposition:** do not add Lilu as an injection dependency for this Apple-silicon
project. Its patching architecture may be useful reading, but reusing specific
code would require separate license/ABI review and a narrowly demonstrated need.

### pkg-config interface

**Current reason:** The [Makefile](../mak4/Makefile) asks installed Qt packages for
compiler/linker flags used by asset exporters. This avoids embedding their complete
include/library layout in our build rules.

**C/C++:** Could hardcode flags or implement a metadata reader. Hardcoding loses
installation-layout flexibility; another reader adds ownership of metadata and
dependency-resolution behavior. A compatible C implementation could be evaluated
without changing the interface; the current implementation is not pinned here.

**LuaJIT:** Would need to parse the same metadata or invoke the existing tool.
No runtime benefit exists because queries occur during builds. **Disposition:**
retain the interface; establish the installed implementation before proposing a
package replacement. Librarian is incompatible, so is not a direct substitute.

### librsvg / rsvg-convert

**Current reason:** [build-oxygen.sh](../mak4/assets/build-oxygen.sh) and
[build-tray.sh](../mak4/assets/build-tray.sh) rasterize recolored/filtered upstream SVG
artwork into shipped PNGs. This is asset generation, not panel-frame rendering.

**C/C++:** QtSvg 6.12, which the Qt exporters already link, was tried as the
rasterizer with `QSvgRenderer::render` into each target size. Over the shipped
Oxygen icon set, 110 of the 260 SVG-rendered PNGs differ from librsvg's by more
than two levels on average and several by 40-110 (kopete, kmail2,
applications-office, media-optical, including 16 and 22 px media-optical-dvd-video):
QtSvg drops mesh gradients, caps mask and filter buffers and leaves some references
unresolved. Implementing an SVG renderer from scratch is not justified.

**LuaJIT:** Would still need a renderer through FFI or a subprocess; changing the
driver language does not remove SVG parsing/rasterization. **Disposition:**
retain librsvg for asset generation; it runs only when assets are rebuilt.

### Unix text, file and process utilities

**Current reason:** Shell orchestration uses host utilities for parsing, copying,
permissions, traversal, process discovery and waits. They are not third-party
libraries loaded by the panel and usually need no additional installation.

**C/C++:** Replace operations within their owning native command, rather than
writing clones of every utility. Parsing (`awk`, `sed`, `grep`, `sort`, `cut`,
`tr`, `head`, `tail`, `wc`) can become in-memory field/string processing. File and
path work (`find`, `xargs`, `cat`, `cp`, `mv`, `rm`, `ln`, `mkdir`, `rmdir`, `chmod`,
`mktemp`, `touch`, `ls`, `du`, `dirname`, `basename`) can use filesystem/POSIX APIs.
Timing/system/process work (`date`, `sleep`, `uname`, `ps`, `pgrep`, `kill`) can
use clock, system and process APIs. Preserve PID birth-time identity, atomic
replacement, symlink rules and failure handling where current code relies on them.
Not every build-time invocation needs replacing; repeated runtime subprocesses
are the useful boundary to measure.

**LuaJIT:** Required for runtime scripting; use FFI or native C/Objective-C
helpers for OS operations. Launching the same shell commands retains their
dependencies. **Disposition:** consolidate repeated runtime operations in their
owning native helper or LuaJIT; keep ordinary build utilities.

## APPLICABLE CANDIDATES

These retain the applicable entries from the
[suckless other-projects list](https://suckless.org/other_projects/).
Desktop/network/input tools, personal workflow applications, mail/chat/music/
flashcards and presentation/web frameworks are outside this consideration.

| Candidate | Applicability and current limit |
| --- | --- |
| [gendoc](https://bztsrc.gitlab.io/gendoc/) | C tool for an optional self-contained HTML research reference. Check existing Markdown tables, links and code blocks. Does not generate the authoritative roff manual in its C implementation. |
| [smu](https://github.com/Gottox/smu), [Markdown fork](https://github.com/karlb/smu/) | Alternative small HTML renderer; verify document syntax coverage. Select one renderer if needed. |
| [Kelp](https://kelp.sourceforge.net/tutor.html) | Named annotations for external disassembly/decompiled source; maintain UUID/address/evidence links. Requires index regeneration. |
| [ired](https://github.com/radare/ired) | Optional binary byte inspection; does not replace decompilation, ABI recovery or live debugging. |
| [librarian](https://github.com/maandree/librarian) | Candidate flag-query tool; incompatible metadata makes it unsuitable as a direct pkg-config replacement. Upstream points to Codeberg. |
| [bus](https://github.com/maandree/bus) | IPC reference only. Synchronous broadcast can block on listeners; unsuitable for panel input/animation paths. |
| [SSFN](https://gitlab.com/bztsrc/scalable-font2) | Standalone font renderer; converted font format and unproved native text parity prevent adopting it for the panel. |
| [spp](https://github.com/trufae/spp) | Template preprocessor if an actual shared-source generation need arises; none identified. |
| [alt](https://github.com/radare/alt) | Language/AST experiment; no established need in native contract analysis. |
| [dietline](https://github.com/radare/radare2/blob/master/libr/cons/dietline.c), srw (see suckless catalog) | Relevant only to a future interactive research CLI; current tools are command-oriented. |
| [bug](https://vicerveza.homeunix.net/~viric/soft/bug/) | Task tracking overlap; retain PANEL_CHECKLIST.md as the authoritative remaining-work list. Upstream was unavailable during review. |
| [slpm](https://github.com/radare/slpm) | No verified replacement for pinned Homebrew research packages on macOS arm64. |
| [sup](https://oldgit.suckless.org/sup/) | No established replacement for current reversible macOS elevation/session contracts. |
| [tiv](https://github.com/radare/tiv) | Optional terminal image inspection; its GDK-based viewer adds dependencies and does not establish visual correctness. |
| [Lopsub, via maan](https://people.tuebingen.mpg.de/maan/lopsub/) | Generate C option parsing and roff documentation from one specification. Candidate for growing native CLIs; needs linked library and macOS validation. |

## SEE ALSO

[Retained dependencies](DEPENDENCIES.md), [implementation map](man/mak4-implementation.7.md),
[research index](man/mak4-research-index.7.md),
[retirement checklist](PANEL_CHECKLIST.md).
