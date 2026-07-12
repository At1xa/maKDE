# MAK4-RESEARCH-INDEX(7)

## NAME

mak4-research-index - current architecture, native contracts and analysis tools

## DESCRIPTION

Each document describes the current implementation or a specific native contract.
Implementation details belong in source comments beside their code.

| Document | Scope |
| --- | --- |
| [Panel checklist](../PANEL_CHECKLIST.md) | Remaining work and acceptance criteria |
| [NOTES.md](NOTES.md) | Implementation map and ownership |
| [DEPENDENCIES.md](DEPENDENCIES.md) | Dependencies retained for the current replacement review |
| [CANDIDATES.md](CANDIDATES.md) | Dependencies to examine for replacement and proposed tools |
| [TRAY.md](TRAY.md) | Renderer ownership, KDE cells and admitted native activation |
| [REA.md](REA.md) | Native-analysis workflow and evidence requirements |
| [MENU_BAR_RETIREMENT.md](MENU_BAR_RETIREMENT.md) | Native menu production and display-height contracts |
| [NATIVE_BAR_SPACES.md](NATIVE_BAR_SPACES.md) | Space assignment and reveal lifecycle |
| [DOCK_COMPATIBILITY.md](DOCK_COMPATIBILITY.md) | Dock service contracts and implementation coverage |
| [PERFORMANCE.md](PERFORMANCE.md) | Performance constraints and measurement commands |
| [KWIN_BLUR.md](KWIN_BLUR.md) | Backdrop rendering, native admission and regression probes |

`tools/` contains reusable analysis programs. `local/` is ignored tooling state:
extracted binaries, saved analysis projects, decompilations and tool dependencies.
Generated test output belongs under `local/`, not beside these documents. Unique
findings and reproducibility inputs are retained in [evidence/](evidence/README.md)
and local/evidence, with hashes and a path map. Raw inputs are not working instructions.
