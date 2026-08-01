# MAK4-RESEARCH-INDEX(7)

## NAME

mak4-research-index - current architecture, native contracts and analysis tools

## DESCRIPTION

Each document describes the current implementation, a native contract, or a
review record. Implementation details belong in source comments beside their code.

Read in this order for current work:

1. [Panel checklist](../PANEL_CHECKLIST.md) - remaining work and acceptance criteria.
2. [Status items](STATUS_ITEMS.md) - current retirement stages and priorities.
3. The topic document for the task: [tray](TRAY.md),
   [menu ownership](MENU_BAR_RETIREMENT.md), [Space lifecycle](NATIVE_BAR_SPACES.md),
   [blur](KWIN_BLUR.md), [panel rasters](PANEL_RASTERS.md),
   [Dock compatibility](DOCK_COMPATIBILITY.md).
4. [NOTES.md](NOTES.md) - implementation map and ownership.
5. [RUNTIME_FAILURES.md](RUNTIME_FAILURES.md) - failure and recovery contracts.

| Document | Scope |
| --- | --- |
| [Panel checklist](../PANEL_CHECKLIST.md) | Remaining work and acceptance criteria |
| [STATUS_ITEMS.md](STATUS_ITEMS.md) | Status-item retirement stages |
| [NOTES.md](NOTES.md) | Implementation map and ownership |
| [TRAY.md](TRAY.md) | Renderer ownership, KDE cells and native activation |
| [MENU_BAR_RETIREMENT.md](MENU_BAR_RETIREMENT.md) | Native menu production and display-height contracts |
| [NATIVE_BAR_SPACES.md](NATIVE_BAR_SPACES.md) | Space assignment and reveal lifecycle |
| [DOCK_COMPATIBILITY.md](DOCK_COMPATIBILITY.md) | Dock service contracts and implementation coverage |
| [KWIN_BLUR.md](KWIN_BLUR.md) | Backdrop rendering, native admission and regression probes |
| [PANEL_RASTERS.md](PANEL_RASTERS.md) | Compact masks, cache bounds and measurement |
| [RUNTIME_FAILURES.md](RUNTIME_FAILURES.md) | Panel and menu-bar failure recovery contracts |
| [REA.md](REA.md) | Native-analysis workflow and evidence requirements |

Reference records, not current work:

| Document | Scope |
| --- | --- |
| [PERFORMANCE.md](PERFORMANCE.md) | Performance constraints and measurement commands |
| [CANDIDATES.md](CANDIDATES.md) | Dependencies to examine for replacement and proposed tools |
| [DEPENDENCIES.md](DEPENDENCIES.md) | Dependencies retained for the current replacement review |

`tools/` contains reusable analysis programs. `local/` is ignored tooling state:
extracted binaries, saved analysis projects, decompilations and tool dependencies.
Generated test output belongs under `local/`, not beside these documents. Unique
findings and reproducibility inputs are retained in [evidence/](evidence/README.md)
and local/evidence, with hashes and a path map. Raw inputs are not working instructions.
