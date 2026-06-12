# MAK4-DEPENDENCIES(7)

## NAME

mak4-dependencies - non-Qt, non-Apple dependencies and applicable tooling candidates

## DESCRIPTION

This reference inventories dependencies used by the checkout, including optional
research and maintenance workflows. Qt and Apple frameworks, SDKs, services and
platform-specific commands are excluded. Portable tools supplied with macOS are
included by their upstream name; inclusion does not imply a separate installation.
Candidates are not dependencies until integrated. No candidate below is approved
as a runtime replacement. Native menu-bar retirement remains the priority.

## RUNTIME AND COMMANDS

| Dependency | Use | Requirement |
| --- | --- | --- |
| Bash | Installed `mak4`, component scripts and service orchestration | Required by current command implementation |
| Perl, Time::HiRes | Millisecond timing in `mak4`; alarm wrapper in agent loop | Current CLI timing and optional automation |
| zlib | Compressed icon-cache backups; linked with `-lz` | Runtime library, normally supplied by the platform |
| FFmpeg (`ffmpeg`) | Video thumbnails and embedded artwork beyond native preview coverage | Optional preview fallback |
| FFmpeg (`ffprobe`) | Media duration used to choose a thumbnail position | Optional; code handles absence |
| Python 3 | Installed `research/tools/admin-pass` and research wrappers | Admin helper is installed; research commands require it when invoked |
| Standard C/C++ libraries and POSIX interfaces | Native programs and injected runtimes | Toolchain/platform prerequisites |

The foreground panel is native code. These script dependencies describe command
and helper paths, not an interpreted panel renderer. See
[preview.hpp](../src/preview.hpp), [iconcache.hpp](../src/iconcache.hpp),
[mak4](../mak4) and [installer](../scripts/install.sh).

## BUILD, ASSETS AND MAINTENANCE

| Dependency | Use / identity |
| --- | --- |
| make | Build, asset generation, tests and installation; [Makefile](../Makefile) |
| Git | Source acquisition, pinned KDE checkouts, commits and backup bundles |
| pkg-config interface | Qt compiler/linker flags for asset exporters; implementation is not pinned |
| librsvg (`rsvg-convert`) | Rasterize Oxygen SVG icons in [asset scripts](../assets/build-oxygen.sh) |
| KDE oxygen | Panel theme, colors and source artwork; pin `4ac6bae59ccc4140cad2dc585f2946aa78f99b7f` |
| KDE oxygen-icons | Tray and folder artwork; pin `acf76c74a1ab863a6cdf31d36ec29bbc710eed58` |
| KDE kguiaddons | KColorUtils/KColorSpaces source compiled into button exporter; pin `3309faa29c96ee580b313c7b4ab0ac08038386c1` |
| KDE libplasma | Geometry/reference source; Makefile selects `refs/tags/v6.4.6` |
| rsync | Installation and hardlink snapshots; [backup script](../scripts/backup.sh) |
| gzip/gunzip | Read compressed SVG source artwork |
| shasum / Digest::SHA | Build receipts, content identity and evidence validation |
| Unix text/file/process utilities | `awk`, `sed`, `grep`, `sort`, `cut`, `tr`, `head`, `tail`, `wc`, `find`, `xargs`, `cat`, `cp`, `mv`, `rm`, `ln`, `mkdir`, `rmdir`, `chmod`, `mktemp`, `touch`, `ls`, `du`, `date`, `sleep`, `dirname`, `basename`, `uname`, `ps`, `pgrep`, `kill`; scripts use host implementations |
| Homebrew | Research tool setup and formula-prefix discovery; not required by the running panel |

KDE repositories supply source/assets rather than requiring a running KDE desktop.
Generated assets ship with the installation. Compiler/SDK details belong to the
excluded Apple toolchain. No CMake invocation is part of the current top-level
build. No external test framework is required by the native test suite.

## RESEARCH AND OPTIONAL AUTOMATION

| Dependency | Use / checkout selection |
| --- | --- |
| REA | CLI/MCP research backend; [upstream](https://github.com/morluto/rea), revision `e5ee3ac658cd10ba23700e1757c86ce0a4520406` selected by [wrapper](tools/rea) |
| Node.js | REA runtime; formula selects `24.18.0` |
| npm | REA `ci` and `build:cached`; local package declares `npm@11.16.0` |
| Ghidra | Exact-image import, decompilation and symbol analysis; formula selects `12.1.4` |
| Temurin/OpenJDK | Ghidra Java runtime; formula selects `25.0.4.1` |
| Python 3 standard library | `reverse`, `rea`, `rea-session`, admin and probe wrappers; no third-party Python imports established in these wrappers |
| OpenCode | Optional `reverse` analysis command, not required for ordinary Ghidra exports |
| Codex CLI and Claude CLI | Optional unattended [agent script](../scripts/agents.sh), with external accounts/services |

Formula selections are checkout configuration, not claims about latest upstream
releases. See [formula sources](tools/homebrew/mak4-ghidra.rb),
[Java](tools/homebrew/mak4-java.rb), [Node](tools/homebrew/mak4-research-node.rb)
and [reverse](tools/reverse).

[REA package inventory](evidence/contracts/rea-packages.tsv) records every package
entry in the inspected local lockfile, plus the root manifest dependency groups.
It includes development, optional and platform-specific entries; a lock entry
does not establish that a package is installed or used by macOS native analysis.
The local `package.json` and `package-lock.json` SHA-256 values identify the input.
These packages belong to the research backend, not production mak4 binaries.

This is a checkout-level inventory. Transitive system/package-manager dependencies
of FFmpeg, librsvg, Homebrew and bundled Ghidra components vary by installation;
their complete installed closure has not been audited here.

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

## SUCKLESS SKILL CANDIDATES

The installed suckless skill catalogs these additional relevant libraries and
documentation tools. They are not currently mak4 dependencies.

| Repository / project | Possible use and admission limit |
| --- | --- |
| [libgrapheme](https://git.suckless.org/libgrapheme/) | Unicode segmentation/case handling for C text code. Skill records failed line-break conformance tests on macOS arm64 for 3.0.0 and rejects installation; do not treat as admitted. |
| [libdither](https://github.com/robertkist/libdither) | Image dithering if an explicit asset requirement needs it. Skill records a pinned build/smoke pass, not comprehensive correctness or an existing need. |
| [werc / wman](https://werc.cat-v.org/) | Optional man-page web publishing. Adds a Plan 9 command environment and CGI server; greater operational cost than local generated HTML. |
| [plan9port](https://github.com/9fans/plan9port), [9base](https://git.suckless.org/9base/) | Supporting tools only if werc/wman is selected. Skill leaves stable 9base arm64 admission unverified. |

Skill recipes and admission evidence live outside this checkout at
`/Users/a1/.codex/skills/suckless/references/libraries.md` and
`/Users/a1/.codex/skills/suckless/references/dependencies.md`. Other cataloged
web applications do not serve this project's current documentation/code needs.
No candidate is selected solely because it is listed by suckless.

## SEE ALSO

[Implementation map](NOTES.md), [native analysis](REA.md),
[research index](README.md), [retirement checklist](../PANEL_CHECKLIST.md).
