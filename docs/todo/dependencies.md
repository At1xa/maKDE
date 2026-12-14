Dependencies retained for the current replacement review.

## DESCRIPTION

These dependencies are retained for now: Ghidra, `ipsw` and Java research tools,
standard C libraries and POSIX interfaces, KDE artwork/sources, Git, make and
LuaJIT. Other current dependencies and proposed tools are in [replacement candidates](candidates.md).

## RETAINED BUILD AND PLATFORM DEPENDENCIES

| Dependency | Use / identity | Requirement |
| --- | --- | --- |
| Standard C libraries and POSIX interfaces | Native programs and injected runtimes | Toolchain/platform prerequisites |
| make | Build, asset generation, tests and installation; [Makefile](../../Makefile) | Retained for now |
| Git | Source acquisition, pinned KDE checkouts and commits | Retained for now |
| KDE oxygen | Oxygen fallback theme artwork and colours; pin `4ac6bae59ccc4140cad2dc585f2946aa78f99b7f` | Retained for now |
| KDE oxygen-icons | Oxygen fallback tray and folder artwork; pin `acf76c74a1ab863a6cdf31d36ec29bbc710eed58` | Retained for now |
| KDE libplasma | Geometry/reference source; Makefile selects `refs/tags/v6.4.6` | Retained for now |
| LuaJIT | Research wrappers, process runner ([proc.lua](../../scripts/proc.lua)), tool setup ([research-tools.lua](../../scripts/research-tools.lua)) and tests | Retained for now |

KDE repositories supply source and artwork assets. Generated fallback assets
ship with the installation, and the running system supplies the selected theme;
Oxygen is the default and fallback. Pins are defined in the
[Makefile](../../Makefile). The top-level build uses make.

## RESEARCH TOOLING

| Dependency | Use / checkout selection |
| --- | --- |
| Ghidra | Exact-image import, decompilation and symbol analysis; [research-tools.lua](../../scripts/research-tools.lua) pins `12.2` |
| ReVa | Headless Ghidra MCP server extension (`scripts/reverse.lua mcp`); [upstream](https://github.com/cyberkaida/reverse-engineering-assistant), [research-tools.lua](../../scripts/research-tools.lua) pins `v7.3.2` |
| ipsw | Dyld shared cache extraction, Mach-O and symbol inspection; [upstream](https://github.com/blacktop/ipsw), [research-tools.lua](../../scripts/research-tools.lua) pins `v3.1.761` |
| Temurin/OpenJDK | Ghidra Java runtime; [research-tools.lua](../../scripts/research-tools.lua) pins `25.0.4.1` |
| LuaJIT | Project-written Ghidra and `ipsw` wrappers, JSON and process supervision; Apple CommonCrypto supplies SHA-256 through FFI |

Pinned archive URLs and SHA-256 digests live in pure LuaJIT in
[research-tools.lua](../../scripts/research-tools.lua), orchestrated via
[proc.lua](../../scripts/proc.lua) and [reverse.lua](../../scripts/reverse.lua). Tools and
extracted binaries stay under `$MAK4_RESEARCH` (default `~/Library/mak4-re`).
`.quire/config.lua` separates compile dependencies (`upstream`) from research
tools (`tools`, upgraded via `quire deps upgrade --tools`).

## SEE ALSO

[Replacement candidates](candidates.md), [implementation map](../Overviews/Implementation.md),
[native analysis](../Overviews/Research.md), [research index](../Overviews/Research-Index.md).
