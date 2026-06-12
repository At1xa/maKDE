# MAK4-CANDIDATES(7)

## NAME

mak4-candidates - dependencies under replacement review and proposed tools

## DESCRIPTION

This document separates current dependencies to examine from possible replacements
and additions. Nothing listed as a candidate is selected or installed by this
review. [DEPENDENCIES.md](DEPENDENCIES.md) records dependencies retained for now,
including REA and its supporting tools, C/C++/POSIX, KDE, Git and make.
Qt and Apple-specific dependencies remain outside this review's scope.
Native menu-bar retirement remains the priority.

## CURRENT DEPENDENCIES TO REVIEW

| Dependency | Use | Requirement |
| --- | --- | --- |
| Bash | Installed `mak4`, component scripts and service orchestration | Required by current command implementation |
| Perl, Time::HiRes | Millisecond timing in `mak4`; alarm wrapper in agent loop | Current CLI timing and optional automation |
| zlib | Compressed icon-cache backups; linked with `-lz` | Runtime library, normally supplied by the platform |
| FFmpeg (`ffmpeg`) | Video thumbnails and embedded artwork beyond native preview coverage | Optional preview fallback |
| FFmpeg (`ffprobe`) | Media duration used to choose a thumbnail position | Optional; code handles absence |
| Python 3 admin helper | Installed `research/tools/admin-pass`; research-only uses are retained with REA | Review the admin helper separately from the accepted research stack |
| pkg-config interface | Qt compiler/linker flags for asset exporters; implementation is not pinned | Review current usage |
| librsvg (`rsvg-convert`) | Rasterize Oxygen SVG icons in [asset scripts](../assets/build-oxygen.sh) | Review current usage |
| rsync | Installation and hardlink snapshots; [backup script](../scripts/backup.sh) | Review current usage |
| gzip/gunzip | Read compressed SVG source artwork | Review current usage |
| shasum / Digest::SHA | Build receipts, content identity and evidence validation | Review current usage |
| Unix text/file/process utilities | `awk`, `sed`, `grep`, `sort`, `cut`, `tr`, `head`, `tail`, `wc`, `find`, `xargs`, `cat`, `cp`, `mv`, `rm`, `ln`, `mkdir`, `rmdir`, `chmod`, `mktemp`, `touch`, `ls`, `du`, `date`, `sleep`, `dirname`, `basename`, `uname`, `ps`, `pgrep`, `kill`; scripts use host implementations | Review current usage |
| Codex CLI and Claude CLI | Optional unattended [agent script](../scripts/agents.sh), with external accounts/services | Review current usage |

See [preview.hpp](../src/preview.hpp), [iconcache.hpp](../src/iconcache.hpp),
[mak4](../mak4), [installer](../scripts/install.sh), and
[backup script](../scripts/backup.sh).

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
C/C++ is the default for native replacements under project instructions.
LuaJIT is evaluated here as requested; runtime-language policy is unchanged.

### Bash

**Current reason:** [mak4](../mak4) and component scripts coordinate processes,
installed paths, elevation, lifecycle ordering and command status. Bash directly
expresses the existing command pipelines and environment setup.

**C/C++:** A native command coordinator could remove shell startup, pipelines and
repeated parsing. There is no fundamental reason to keep Bash for long-running
runtime control. Replacing it requires preserving cancellation, partial failure,
restore ordering, exit codes and installed-path behavior across the commands.
Retain build/install scripts unless their cost or complexity warrants conversion;
convert a bounded runtime command path before attempting the whole frontend.

**LuaJIT:** Can express the same policy, with native process/filesystem calls or
bindings. It replaces one interpreter with another and saves no dependency unless
enough Bash/helper code is removed. No measured reason currently favors it over
the existing native executables. **Disposition:** investigate a native runtime
coordinator; keep build-time shell glue for now.

### Perl and Time::HiRes

**Current reason:** [mak4](../mak4) launches Perl for millisecond timestamps and
some elapsed-time arithmetic; [agents.sh](../scripts/agents.sh) uses Perl's alarm
to bound a turn. These are narrow facilities, not substantial Perl application
logic.

**C/C++:** Clock calls, integer arithmetic and a process supervisor can implement
these operations without Perl. A separate timestamp executable would still incur
process startup; keeping timing within a native coordinator removes that boundary.
Use a monotonic clock for elapsed time, retaining wall time where reset schedules
require it. Alarm replacement must preserve child exit/signal handling.

**LuaJIT:** FFI can call clocks and process APIs, but adding it solely for timing
or a timeout is unnecessary. **Disposition:** replace with native timing and
supervision; no functional justification for retaining Perl here is established.

### zlib

**Current reason:** [iconcache.hpp](../src/iconcache.hpp) already calls zlib from
C++ to read/write compressed restore backups. Restore accepts gzip backups and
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

[preview.hpp](../src/preview.hpp) first checks its thumbnail cache. For an uncached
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

**C/C++:** A direct demuxer integration could obtain duration and decode within one
operation, eliminating this extra executable invocation. Hand-parsing every media
container solely for duration is broader work. Omitting duration is already a
supported fallback but changes frame selection.

**LuaJIT:** Can orchestrate either operation but does not decode container metadata
by itself. **Disposition:** review alongside FFmpeg; stronger removal candidate
than the decoder because it only supplies a selection hint.

### Smaller media backend

Reading a movie container and decoding its compressed frames are separate jobs.
A small MP4 parser can locate compressed H.264 samples, but cannot turn them into
a picture without a decoder. A single-codec decoder cannot read every container
or extract cover metadata. That is why a tiny library is not automatically an
equivalent replacement for the fallback's mixed-format coverage.

| Option | What it replaces | Fit for mak4 |
| --- | --- | --- |
| Reduced FFmpeg C libraries: libavformat, libavcodec, libavutil, libswscale | General-purpose executables and unnecessary configured features; retains selected FFmpeg source | Best first prototype for broad fallback coverage. One native helper can obtain duration, decode and scale without ffprobe, encoders, playback, device capture or filter graphs. Final size depends on enabled codecs and must be measured. |
| [ffmpegthumbnailer](https://github.com/dirkvdb/ffmpegthumbnailer) | Thumbnail application logic | Still depends on FFmpeg plus image libraries. Its upstream README also covers HDR filter dependencies. Not an independent minimal decoder replacement. |
| [minimp4](https://github.com/lieff/minimp4) | MP4 mux/demux | Small container library, not a video decoder. Does not address Matroska/WebM fallback by itself; MP4 is often already served by native preview paths. |
| [libvpx](https://github.com/webmproject/libvpx) or [dav1d](https://code.videolan.org/videolan/dav1d) with a matching demuxer | VP8/VP9 or AV1 decoding respectively | Narrower codec choices; require container parsing, seeking, scaling and separate cover-art handling. Appropriate only after choosing a narrower supported-format set. No build/size comparison performed. |

The reduced-library proposal is supported by FFmpeg's
[configuration options](https://github.com/FFmpeg/FFmpeg/blob/master/configure):
disable programs, automatic external-library detection, networking and unrelated
components, then explicitly enable the demuxers/decoders/parsers needed by a
defined fixture set. Its [C decoding example](https://github.com/FFmpeg/FFmpeg/blob/master/doc/examples/demux_decode.c)
shows the format/codec API boundary. This is a proposed build profile, not a
verified configure command or a claim that all dependencies disappear.

Proposed native helper: `build/mak4-thumbnail`, using C for decode/scale and an
Objective-C++ adapter only where existing native image handling is needed. Keep
it outside the injected Finder process so corrupt media does not move the whole
decoder into Finder. The host can launch one bounded helper request instead of
ffprobe plus ffmpeg, receiving validated image bytes or a versioned RGBA buffer.
Prefer the buffer path to avoid a new PNG encoder: return dimensions/stride/pixel
format and exact byte count; validate multiplication/size bounds before creating
the native image. Parent-enforced timeout and child cleanup must cover decoder
loops, since an I/O interrupt callback alone cannot interrupt every decode call.

Inside the helper, open only local input, inspect streams/duration, prefer actual
attached pictures for audio, otherwise seek to the target video timestamp and
decode forward until a usable frame. Use `avcodec_send_packet`/
`avcodec_receive_frame`, rescale via libswscale, handle rotation and non-square
pixels, and release packets/frames/contexts on every return. No audio decoding,
encoding, muxing, network protocols, playback or libavfilter is inherently needed
for this limited path. Replacing `thumbnail=20` with simpler selection changes
the chosen frame; either implement an explicit bounded selection rule or accept
that difference after comparison. Validate color/range and HDR handling rather
than promising equivalence from successful decoding alone.

First establish an uncached fixture matrix: native successes, current fallback
successes, unsupported files, attached covers, no covers, rotated media, truncated
files and excessive dimensions. Measure installed dependency size, per-request
latency, peak RSS and lingering children for the existing command path versus
the candidate. Select only required formats; record the exact source pin,
configure output and enabled components, including license/deployment details
of the selected build. Keep existing behavior until this proves useful coverage.
Full FFmpeg removal is a separate decision if the chosen coverage can be met with
native APIs plus smaller container/codec libraries.

### Lilu and injection

[Lilu](https://github.com/acidanthera/Lilu) is a kernel extension offering kernel,
process and framework patching through plugin kexts. It is not an ordinary
user-process injection library. The inspected upstream
[build configuration](https://github.com/acidanthera/Lilu/blob/master/Lilu.xcodeproj/project.pbxproj)
selects `ARCHS = x86_64` and x86-specific disassembler settings, with x86/ACID32
valid architectures; it does not establish an Apple-silicon arm64e target.

Mak4's [loader](../src/inject/main.cpp) uses Mach task access, remote memory,
an arm64e bootstrap and authenticated target-process calls. Its restoration and
generation lifetime contracts are part of that user-process architecture.
The inference from the architecture mismatch is that Lilu cannot replace this
loader as supplied. Kernel/plugin integration would add a different lifecycle
and would not establish task access, library-validation compatibility, pointer
authentication or native bar retirement on the supported build.

**Disposition:** do not add Lilu as an injection dependency for this Apple-silicon
project. Its patching architecture may be useful reading, but reusing specific
code would require separate license/ABI review and a narrowly demonstrated need.

### Python admin helper

**Current reason:** [admin-pass](tools/admin-pass) provides an optional expiring
privileged session using peer-authenticated Unix sockets, an executable allowlist,
framed JSON requests, timeouts and captured child output. It is installed and used
by [cli.sh](../src/cli.sh) when `MAK4_ADMIN_PASS` is set. The normal elevation path
already uses the C broker [root.c](../src/root.c).

**C/C++:** The existing C broker establishes that an interpreter is unnecessary
for this class of operation. It is not drop-in equivalent: allowed commands,
expiry, request protocol, output handling and lifecycle differ. Either extend a
shared native broker with explicitly scoped sessions or port the remaining helper
contract. Preserve peer checks, bounded messages and failure/expiry behavior.

**LuaJIT:** Could bind sockets and process APIs, but retains an interpreter in the
privileged helper and does not simplify the native trust boundary. **Disposition:**
strong C replacement/consolidation candidate; no technical need for Python in
this helper is established. Research Python remains outside this review.

### pkg-config interface

**Current reason:** The [Makefile](../Makefile) asks installed Qt packages for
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

**Current reason:** [build-oxygen.sh](../assets/build-oxygen.sh) and
[build-tray.sh](../assets/build-tray.sh) rasterize recolored/filtered upstream SVG
artwork into shipped PNGs. This is asset generation, not panel-frame rendering.

**C/C++:** A native asset converter could use an existing SVG library. The project
already has Qt SVG exporters, making reuse worth checking before introducing
another renderer. Replacing librsvg entirely requires establishing coverage of
the actual Oxygen SVG features and intended colors, sizing and transparency.
Implementing an SVG renderer from scratch is not justified by the current need.

**LuaJIT:** Would still need a renderer through FFI or a subprocess; changing the
driver language does not remove SVG parsing/rasterization. **Disposition:**
investigate consolidating asset generation into existing C++ exporters; no
renderer parity is claimed until verified on the actual source assets.

### rsync

**Current reason:** [install.sh](../scripts/install.sh) synchronizes selected trees
with delayed updates/deletion; loaded dylibs must retain their old inodes while
replacement files are installed. [backup.sh](../scripts/backup.sh) uses hardlink
snapshots, Git-selected file lists and optional research trees.

**C/C++:** A scoped installer can replace rsync without implementing its network
protocol: traverse allowed trees, copy to temporary siblings, preserve required
metadata, rename completed files and delete only managed stale entries. Snapshot
replacement additionally needs link-dest equivalence, selection rules, interruption
cleanup and restore fidelity. These are distinct contracts; replacing the installer
does not establish backup parity.

**LuaJIT:** Can coordinate native file operations but must implement those same
contracts and adds a runtime. **Disposition:** plausible C/C++ installer replacement;
retain snapshot use until a replacement proves hardlink and restoration behavior.

### gzip / gunzip

**Current reason:** [build-oxygen.sh](../assets/build-oxygen.sh) decompresses `.svgz`
artwork before piping it through the native SVG filter and renderer.

**C/C++:** Existing zlib can decompress this input inside a native asset converter.
That removes the executable/pipeline boundary without adding a new library or
compression implementation. Validate truncated/error cases and bounded output.

**LuaJIT:** Could call zlib with FFI, retaining both zlib and a Lua runtime.
**Disposition:** remove the command dependency when consolidating asset generation;
no reason to introduce LuaJIT solely for decompression.

### shasum / Digest::SHA

**Current reason:** Build receipts, loaded-library identity and evidence scripts
need SHA-256; shell commands use shasum, which relies on Perl's Digest::SHA.
Identity checks have a real purpose; the external Perl command is incidental.

**C/C++:** Native code already uses SHA-256 in
[iconcache.hpp](../src/iconcache.hpp). A shared native hashing path can preserve
the algorithm and receipt format without the Perl dependency. Preserve byte
ordering, filename encoding, manifest formatting and error behavior for callers;
do not replace content hashes with timestamps or names.

**LuaJIT:** Could call the same hashing API through FFI, but adds a runtime for a
small operation already available natively. **Disposition:** strong native
replacement candidate, preferably integrated into receipt/library operations
rather than spawning a hash tool once per file.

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

**LuaJIT:** Can replace parsing and use FFI for OS calls; launching the same shell
commands would retain those dependencies. Its value would require a deliberate
shared scripting layer, which the project does not currently have.
**Disposition:** consolidate runtime operations in C/C++; keep ordinary build
utilities unless there is a concrete reason to remove them.

### Codex CLI and Claude CLI

**Current reason:** Optional [agents.sh](../scripts/agents.sh) delegates coding
work to external agents, interprets their status/usage output and schedules turns
and backups. Neither CLI is required by the installed product.

**C/C++:** A native scheduler could replace the Bash/Perl supervision around them.
Replacing the CLIs themselves would mean implementing clients for their external
services and agent/tool protocols; it does not replace the models or accounts.
No source evidence here establishes that this integration work is worthwhile.

**LuaJIT:** Could replace the scheduling glue, while retaining the agent services
and either their CLIs or new API clients. **Disposition:** keep the optional
clients separate from production dependencies; review scheduler code independently.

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
| [ptar](https://github.com/lpsantil/ptar), [sltar](https://github.com/Gottox/sltar) | Archive tools do not replace rsync snapshot/install semantics; sltar disclaims production use. |
| [slpm](https://github.com/radare/slpm) | No verified replacement for pinned Homebrew research packages on macOS arm64. |
| [sup](https://oldgit.suckless.org/sup/) | No established replacement for current reversible macOS elevation/session contracts. |
| [tiv](https://github.com/radare/tiv) | Optional terminal image inspection; its GDK-based viewer adds dependencies and does not establish visual correctness. |
| [Lopsub, via maan](https://people.tuebingen.mpg.de/maan/lopsub/) | Generate C option parsing and roff documentation from one specification. Candidate for growing native CLIs; needs linked library and macOS validation. |
| [DSS, via maan](https://people.tuebingen.mpg.de/maan/dss/) | Snapshot/retention reference using rsync link-dest. Does not establish parity with Git bundles, immutable directories or optional research snapshots. |

## SEE ALSO

[Retained dependencies](DEPENDENCIES.md), [implementation map](NOTES.md),
[research index](README.md),
[Perl/Python replacement plan](../PANEL_CHECKLIST.md#perl-and-python-replacement),
[retirement checklist](../PANEL_CHECKLIST.md).
