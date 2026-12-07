Dependencies retained for the current replacement review.

## DESCRIPTION

These dependencies are retained for now: REA and its supporting research tools,
standard C libraries and POSIX interfaces, KDE artwork/sources, Git and make.
Research setup through Homebrew is retained with REA. Other current dependencies
and proposed tools are in todo/candidates.

## RETAINED BUILD AND PLATFORM DEPENDENCIES

| Dependency | Use / identity | Requirement |
| --- | --- | --- |
| Standard C libraries and POSIX interfaces | Native programs and injected runtimes | Toolchain/platform prerequisites |
| make | Build, asset generation, tests and installation; [Makefile](../Makefile) | Retained for now |
| Git | Source acquisition, pinned KDE checkouts and commits | Retained for now |
| KDE oxygen | Oxygen fallback theme artwork and colours; pin `4ac6bae59ccc4140cad2dc585f2946aa78f99b7f` | Retained for now |
| KDE oxygen-icons | Oxygen fallback tray and folder artwork; pin `acf76c74a1ab863a6cdf31d36ec29bbc710eed58` | Retained for now |
| KDE libplasma | Geometry/reference source; Makefile selects `refs/tags/v6.4.6` | Retained for now |
| Homebrew | Research tool setup and formula-prefix discovery (build/research only) | Retained for now |

KDE repositories supply source and artwork assets. Generated fallback assets
ship with the installation, and the running system supplies the selected theme;
Oxygen is the default and fallback. Pins are defined in the
[Makefile](../Makefile). The top-level build uses make.

## RESEARCH TOOLING

| Dependency | Use / checkout selection |
| --- | --- |
| REA | CLI/MCP research backend; [upstream](https://github.com/morluto/rea), revision `e5ee3ac658cd10ba23700e1757c86ce0a4520406` selected by [wrapper](../scripts/rea) |
| Node.js | REA runtime; formula selects `24.18.0` |
| npm | REA `ci` and `build:cached`; local package declares `npm@11.16.0` |
| Ghidra | Exact-image import, decompilation and symbol analysis; formula selects `12.1.4` |
| Temurin/OpenJDK | Ghidra Java runtime; formula selects `25.0.4.1` |
| LuaJIT | Project-written REA/Ghidra wrappers, JSON and process supervision; Apple CommonCrypto supplies SHA-256 through FFI |

Formula selections pin the local checkout configuration. See
[formula sources](../scripts/homebrew/mak4-ghidra.rb),
[Java](../scripts/homebrew/mak4-java.rb), [Node](../scripts/homebrew/mak4-research-node.rb)
and [reverse](../scripts/reverse).

## SEE ALSO

[Replacement candidates](candidates.md), [implementation map](../docs/Overviews/Implementation.md),
[native analysis](../docs/Overviews/Research.md), [research index](../docs/Overviews/Research-Index.md).
