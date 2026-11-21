Dependencies retained for the current replacement review.

## DESCRIPTION

These dependencies are accepted for now: REA and its supporting research tools,
standard C/C++ libraries and POSIX interfaces, KDE sources/assets, Git and make.
Research setup through Homebrew is retained with REA. Acceptance here means
outside the current replacement review, not a claim of comprehensive validation.
Qt and Apple-specific dependencies remain outside this inventory's scope.
Other current dependencies and proposed tools are in todo/candidates.

## RETAINED BUILD AND PLATFORM DEPENDENCIES

| Dependency | Use / identity | Requirement |
| --- | --- | --- |
| Standard C/C++ libraries and POSIX interfaces | Native programs and injected runtimes | Toolchain/platform prerequisites |
| make | Build, asset generation, tests and installation; [Makefile](../mak4/Makefile) | Retained for now |
| Git | Source acquisition, pinned KDE checkouts and commits | Retained for now |
| KDE oxygen | Oxygen fallback theme artwork and colours; pin `4ac6bae59ccc4140cad2dc585f2946aa78f99b7f` | Retained for now |
| KDE oxygen-icons | Oxygen fallback tray and folder artwork; pin `acf76c74a1ab863a6cdf31d36ec29bbc710eed58` | Retained for now |
| KDE kguiaddons | KColorUtils/KColorSpaces source compiled into button exporter; pin `3309faa29c96ee580b313c7b4ab0ac08038386c1` | Retained for now |
| KDE libplasma | Geometry/reference source; Makefile selects `refs/tags/v6.4.6` | Retained for now |
| Homebrew | Research tool setup and formula-prefix discovery; not required by the running panel | Retained for now |

KDE repositories supply source/assets rather than requiring a running KDE desktop.
Generated fallback assets ship with the installation; the running system supplies
the selected theme. Oxygen is the default and fallback, not a bundled theme.
Pins are defined in the [Makefile](../mak4/Makefile). The top-level build uses make,
without CMake.

## RESEARCH TOOLING

| Dependency | Use / checkout selection |
| --- | --- |
| REA | CLI/MCP research backend; [upstream](https://github.com/morluto/rea), revision `e5ee3ac658cd10ba23700e1757c86ce0a4520406` selected by [wrapper](../mak4/scripts/rea) |
| Node.js | REA runtime; formula selects `24.18.0` |
| npm | REA `ci` and `build:cached`; local package declares `npm@11.16.0` |
| Ghidra | Exact-image import, decompilation and symbol analysis; formula selects `12.1.4` |
| Temurin/OpenJDK | Ghidra Java runtime; formula selects `25.0.4.1` |
| LuaJIT | Project-written REA/Ghidra wrappers, JSON and process supervision; Apple CommonCrypto supplies SHA-256 through FFI |

Formula selections are checkout configuration, not claims about latest upstream
releases. See [formula sources](../mak4/scripts/homebrew/mak4-ghidra.rb),
[Java](../mak4/scripts/homebrew/mak4-java.rb), [Node](../mak4/scripts/homebrew/mak4-research-node.rb)
and [reverse](../mak4/scripts/reverse).

[REA package inventory](evidence/contracts/rea-packages.tsv) records every package
entry in the inspected local lockfile, plus the root manifest dependency groups.
It includes development, optional and platform-specific entries; a lock entry
does not establish that a package is installed or used by macOS native analysis.
The local `package.json` and `package-lock.json` SHA-256 values identify the input.
These packages belong to the research backend, not production mak4 binaries.

## SEE ALSO

[Replacement candidates](CANDIDATES.md), [implementation map](man/mak4-implementation.7.md),
[native analysis](man/mak4-research.7.md), [research index](man/mak4-research-index.7.md).
