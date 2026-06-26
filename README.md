# MAK4(1)

## NAME

mak4 — KDE 6 Oxygen components and a replacement panel for macOS

## SYNOPSIS

```bash
make install
mak4 on
mak4 panel size 48
mak4 status
mak4 off
```

## DESCRIPTION

mak4 runs on Apple silicon macOS 14.5. It provides an Oxygen panel, application
menus, tray, task icons and clock, together with independent Dock, Finder,
window-button and icon-cache components. Private runtime interfaces are admitted
against the supported system build.

The panel has one composed window per menu Space. The host owns its background,
body geometry, docking animation and input placement. Application menus and tray
owners supply live offscreen rendering contexts. Tasks, global menu, tray and
inert clock share body coordinates and a single animation transaction.

The default body is 48 points. Ordinary desktop panels float and dock when a
window touches them; fullscreen reveal uses an attached panel. Geometry and
artwork come from KDE/Plasma and Oxygen. The host prepares the rounded animation
poses, caches artwork and keeps its native window envelope fixed during docking.

## OWNERSHIP

The replacement is functional, but Apple's menu bar is not fully retired.
Native application title windows are retired in the admitted app runtimes.
WindowServer still produces native menu-bar outputs; native status registration
and original status windows remain. Reveal and Mission Control fade still use
native bar/Dock events. The replacement publishes its thickness through the
native display-height metric.

WindowServer remains the compositor. Full retirement requires replacing native
bar production and recreation while retaining required system interfaces and
restoration. See the [retirement checklist](PANEL_CHECKLIST.md) and
[dependency map](research/MENU_BAR_RETIREMENT.md).

## INSTALLATION

Requirements: Xcode Command Line Tools, supported macOS private interfaces, and
injection permissions for the selected components. Dock/WindowServer loading
requires SIP and library-validation settings compatible with the loader. Keep
AMFI enabled. Run commands as the login user; elevation is requested as needed.

`make install` installs under `/opt/homebrew` by default. After installation,
`mak4 build` rebuilds and updates that installation from any directory. Default
`make` updates a registered installation; `AUTO_INSTALL=0` keeps the build local.
Use installed `mak4`; run `mak4 panel on` to reload changed panel runtimes.
Installed runtimes operate without the checkout; rebuilding requires it.

## COMMANDS

| Command | Current purpose |
|---|---|
| `on`, `off`, `status`, `toggle` | Control the runtime group, including the panel |
| `build` | Rebuild and update the registered installation |
| `panel on\|off\|status\|toggle` | Control the composed replacement panel |
| `panel size [POINTS]` | Read or save body thickness |
| `panel test [SECONDS]` | Run the installed panel's foreground test |
| `checklist` | Show current coverage and retirement work |
| `dock-background`, `dock-icon`, `dock-trash` | Native Dock artwork components |
| `windowbuttons` | Oxygen close/minimize/zoom artwork in application windows |
| `folderpreview` | Finder folder-picture previews |
| `menubar-icons` | Replacement status artwork and native state/action adapters |
| `theme`, `appicon`, `foldericon` | IconServices theme and individual icon-cache operations |
| `finder-tweaks` | Finder preference controls |

`theme`, `appicon`, `foldericon` and `finder-tweaks` are controlled separately
from the runtime group. Native menu-bar styling and individual menu/status/task
previews are separate component commands; they do not establish bar retirement.
See `mak4 --help` and `man mak4` for exact arguments and restoration commands.

## CONFIGURATION

`config/panel.json` supplies integrated defaults. Persistent panel settings live
at `~/Library/Application Support/mak4/panel.json`. `MAK4_MENU_CONFIG` selects an
explicit configuration. The integrated panel uses the full-width top edge.

Panel settings include `thickness`, `floating`, `opacityMode`, `fontSize`, text
colours and exported `panelAssets`/`taskAssets`. Independent previews also expose
Plasma length/alignment settings. Full arbitrary KDE theme support is incomplete.

Clock actions, the Apple-logo menu, widgets and hot corners/settings adapters
are excluded from the replacement's scope. Native Dock service ownership is a
separate workstream.

## SOURCE LAYOUT

| Path | Responsibility |
|---|---|
| `mak4`, `src/cmd/` | Installed command dispatch and component orchestration |
| `src/panel/` | Composed panel, tasks, clock, input and popup placement |
| `src/menubar/` | App-menu/status adapters, Space/display contracts and native ownership |
| `src/inject/` | arm64e loader and runtime admission/loading |
| `src/dock/` | Dock runtimes, service implementation and shared frame renderer |
| `src/buttons/`, `src/finder/` | Window-button and Finder runtimes |
| `src/iconcache.hpp`, `src/preview.hpp` | Icon cache/restore and folder-preview support |
| `config/`, `themes/`, `profiles/`, `assets/` | Configuration and artwork inputs/outputs |
| `tests/` | Component, native-contract and foreground fixtures |
| `research/` | Implementation contracts, ownership checklist and analysis tools |
| `research/local/`, `build/` | Ignored native-analysis artifacts and build outputs |
| `scripts/` | Installation, snapshots and unattended agent turns |

`make kde-sources` fetches the KDE checkouts at the commits pinned in the
Makefile; `make assets` generates artwork.
Preserve `backups/` for icon-cache restoration. Runtime libraries are loaded by
content hash; menu/status control runs through owner main-loop message ports.

## VALIDATION

```bash
make test AUTO_INSTALL=0
make test-panel-host AUTO_INSTALL=0
```

Run foreground/native UI suites sequentially in an unlocked session. They can
activate existing applications or open menus/Mission Control. Check the running
panel before state-changing tests, restore foreground/test state.
General tests do not certify complete native producer shutdown. The checklist
separates implemented functionality from retirement and regression checks.

## MAINTENANCE

```bash
scripts/backup.sh [--research] [DEST]
scripts/backup.sh list [DEST]
scripts/backup.sh restore SNAPSHOT DIR
scripts/agents.lua start | run | stop [now] | status
```

`backup.sh` snapshots what cannot be regenerated: the git history, the working
tree including uncommitted files, and `backups/`. `--research` adds
`research/local/`. Unchanged files are hard links to the previous snapshot. DEST
defaults to `$MAK4_BACKUP_DIR` or `~/Backups/mak4`; the newest
`$MAK4_BACKUP_KEEP` (30) are kept. Snapshot directories are locked with
`chflags uchg`, so `rm -rf` fails on them; `chflags -R nouchg` unlocks one.
`backup.sh` is also copied into DEST. A restored checkout needs
`make kde-sources assets` before `make install`.

`agents.lua` keeps Codex and Claude working unattended, one at a time, without
permission prompts or sandbox. `start` runs it in the background and keeps the
Mac awake; `run` stays in the terminal, where Ctrl-C stops it. `stop` ends it
after the current turn, `stop now` ends the turn too; `status` prints the latest
log lines. Codex works on running cost and Claude on dependency replacement; the
goals, models, order and limits are settings at the top of the script. The
first agent in order with usage available takes each turn; when neither has
any, the loop sleeps until the earliest reset. A turn lasts at most three hours;
two turns in a row without a commit rest that agent for five. Each turn follows
a snapshot, with another every half hour, and is logged in
`research/local/agents/` (`loop.log` for the loop itself). A turn runs in its own
process group, which is ended with it; a process an agent starts in a new
session escapes that. `CLAUDE_MODEL` and `CODEX_MODEL` override the models.

## SEE ALSO

[Project instructions](AGENTS.md), [implementation map](research/NOTES.md),
[retirement checklist](PANEL_CHECKLIST.md),
[native menu ownership](research/MENU_BAR_RETIREMENT.md),
[REA workflow](research/REA.md), [Dock services](research/DOCK_COMPATIBILITY.md).
