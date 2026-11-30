turn a macOS desktop into KDE with the selected Plasma theme

## SYNOPSIS

**mak4** [**-v** | **--verbose**] [**-V** | **--version**] [**-h** | **--help**] *command* [*args*]

## DESCRIPTION

**mak4** replaces Apple's menu bar and Dock task strip on Apple silicon macOS
27.2.1 (build `26B131`) with a KDE Plasma panel. The command also themes
Finder, window buttons and icons, using Oxygen as the default theme.

While the panel runs, WindowServer makes no native menu-bar outputs and Apple's
Dock draws no frames of its own. General WindowServer compositing, Cocoa
services, Dock services and Mission Control remain running.

Modules and parts toggle independently between active KDE replacements and
native macOS surfaces. Running **mak4 off** stops active replacements and
restores modified native surfaces.

## OPTIONS

**-h**, **--help**
: Print the top-level command overview or subcommand help and exit.

**-v**, **--verbose**
: Print elapsed milliseconds for each setup step.

**-V**, **--version**
: Print the installed build identifier or development checkout notice and exit.

## COMMANDS

### Desktop lifecycle

**mak4 on**
: Start `panel`, `overview`, `finder` and `window-buttons`, and stop any active
standalone `menu-bar` or `dock` overrides. Active `finder` preferences stay
untouched, and `icon-theme` stays separate.

**mak4 off**
: Stop active `mak4` modules and restore modified native macOS state. Modules
already off are untouched, and `icon-theme` is restored separately.

**mak4 status**
: Check active modules and native surfaces without modifying state. Halted
services show as `HALT`, untouched native surfaces as `NATV`, and missing
native menu-bar outputs as `FAIL`.

**mak4 build**
: Rebuild and reinstall from the registered source checkout with **make
install**. Installation places the launcher in `bin`, runtime files in
`libexec/mak4`, manuals in `share/man` and bundled KDE themes in the data
directory. Re-enable active modules afterwards to load updated runtimes; see
implementation(7).

**mak4 help** [*command*]
: Print the top-level overview or detailed usage for *command*.

**mak4 theme** [**-v**|**--verbose**] [**status|list**|*NAME*] [**--decoration** *DECO*] [**--no-reload**]
: Show the active theme, list presets (`oxygen`, `breeze`, `breeze-dark`) or
export runtime assets into `~/.local/share/mak4/assets/` without recompiling.
Pass **-v** or **--verbose** for per-role paths, `panel.json` colours and full
logs. Switching updates colour arrays in `panel.json`, keeps all non-colour
settings, and reloads active modules unless **--no-reload** is passed.

Lifecycle tables show `OK`, `NATV`, `HALT` and `FAIL` states, timing, peak RSS,
retained RSS and PIDs. `Admin helper` names `mak4-root`, serving privileged calls
and same-user task ports until restart. Colour is omitted outside terminals or
with `NO_COLOR`.

### Panel and overview

Most module commands accept **on**, **off** or **status**, defaulting to
**status**.

**mak4 panel** [**on|off|status**]
: Replace Apple's menu bar and Dock with the composed KDE panel (tasks, Global
Menu, System Tray, clock and KWin blur). Turning `panel` on stops any active
`menu-bar`, retires native outputs and Dock frames, and prints the full module
table. Turning `panel` off restores native outputs and Dock frames; **status**
checks the live host, outputs, blur and Global Menu watcher.

**mak4 panel verify**
: Run live panel status checks and verify native retirement invariants. Prints
`menubarOutputs`, `menuBarAgentWindows`, `shownStatusWindows`,
`controlCentreStatusWindows` and `retiredClocks` with `PASS:` or `ERROR:`.

**mak4 panel size** [*POINTS*]
: Read or save panel thickness from 20 to 256 points (default 48). Reloads an
active panel when updated.

**mak4 overview** [**on|off|status**]
: Control the Mission Control wallpaper fade runtime in `WindowManager`.
Requires administrator rights for **on** and **off**.

### Menu bar and Dock

**mak4 menu-bar** [**on|off|status**]
: Control the standalone 24 pt KDE top bar configured by `config/menubar.json`.
Retires `MenuBarAgent` and native menu-bar outputs while keeping Apple's Dock,
printing the full module table. Refuses **on** while `panel` runs.

**mak4 dock** [**on|off|status**]
: Apply KDE styling to Apple's Dock when `panel` is off, toggling all parts.

**mak4 dock verify**
: Verify all active Dock parts (`background`, `finder-icon`, `trash-icon`).

**mak4 dock test-layout**
: Verify live Dock resize hooks.

**mak4 dock frames-retire**
: Retire native Dock frame production.

**mak4 dock frames-restore**
: Restore native Dock frame production.

**mak4 dock background** **on|off|status** [*DIR*]
: Style the Dock background from *DIR* (default `assets/panel`).

**mak4 dock finder-icon** **on|off|status** [*IMAGE*]
: Set the KDE logo on Finder's Dock tile.

**mak4 dock trash-icon** **on|off|status** [*DIR*]
: Set empty and full Trash Dock icons.

### Finder, window buttons and icon theme

**mak4 finder** [**on|off|status**]
: Toggle all Finder customizations.

**mak4 finder preferences** **on|off|status**
: Disable Finder animations, set search scope to the current folder, and skip
`.DS_Store` on network and USB volumes. Restores saved settings on **off**;
both **on** and **off** relaunch Finder.

**mak4 finder folder-previews** **on|off|status**
: Draw live picture previews on plain folder icons in Finder without modifying
files on disk.

**mak4 window-buttons** [**on|off|status**]
: Theme close, minimize and maximize buttons across eligible Cocoa applications
and start a session watcher for future launches (not persistent across reboots).

**mak4 window-buttons** **on|off|status** *APP ...*
: Theme or restore only the named running applications.

**mak4 window-buttons** **on|off|status --pid** *PID*
: Theme or restore only process *PID*.

**mak4 icon-theme** [**on|off|status**]
: Theme application and folder icons in IconServices across restarts using
saved backups, restarting Dock and Finder on **on** and **off**. **status**
checks live cache bytes against backups without administrator rights.

**mak4 icon-theme** **on|off|status** *NAME ...*
: Apply, restore or check only targets whose path contains *NAME* (for example
`Finder`).

**mak4 icon-theme verify** [*NAME ...*]
: Run the full byte-for-byte and measured-size cache audit.

**mak4 icon-theme list** [*NAME ...*]
: List configured theme targets and current backup state.

**mak4 icon-theme update** [*NAME ...*]
: Cover icon variants rendered since the theme was applied and reapply.

### Single icons

Single-icon commands modify IconServices outside `icon-theme`. Keep printed
backup directories for **restore**.

**mak4 app-icon set** *APP* *IMAGE_OR_DIR* [*BACKUP_DIR*]
: Replace one application icon (`APP` is a `.app` path or bundle ID). Pass
**--size small|large|match** before *APP* (default `large`).

**mak4 app-icon reset** *APP*
: Reset *APP* to its bundle icon without needing a backup.

**mak4 app-icon update** *BACKUP_DIR*
: Cover newly cached variants for *BACKUP_DIR*.

**mak4 app-icon restore** *BACKUP_DIR*
: Restore saved icons from *BACKUP_DIR*.

**mak4 app-icon verify** *BACKUP_DIR*
: Verify cached bytes against *BACKUP_DIR*.

**mak4 app-icon verify-size** *BACKUP_DIR*
: Audit small-mode square pixel bounds.

**mak4 app-icon inspect** *APP*
: Show cached IconServices entries for *APP*.

**mak4 app-icon render** *APP* *OUTPUT.png*
: Render the current IconServices icon for *APP* to PNG.

**mak4 app-icon refresh**
: Restart Dock and Finder to reload icons.

**mak4 folder-icon set** [*IMAGE_OR_DIR* [*BACKUP_DIR*]]
: Replace generic folder icons (default `assets/icons/places/folder`). Pass
**--fit match|canvas** and **--for** *TARGET* (`folder`, `type:UTI`, or a path)
before *IMAGE_OR_DIR*.

**mak4 folder-icon update** *BACKUP_DIR*
: Cover newly cached folder variants for *BACKUP_DIR*.

**mak4 folder-icon restore** *BACKUP_DIR*
: Restore saved folder icons from *BACKUP_DIR*.

**mak4 folder-icon verify** *BACKUP_DIR*
: Verify cached folder bytes against *BACKUP_DIR*.

**mak4 folder-icon verify-size** *BACKUP_DIR*
: Audit matched body pixel bounds.

**mak4 folder-icon inspect** [*TARGET*]
: Show cached entries for *TARGET* (default `folder`).

**mak4 folder-icon render** *OUTPUT.png* [*SIZE* [*TARGET*]]
: Render the current IconServices icon for *TARGET* to PNG.

**mak4 folder-icon refresh**
: Restart Dock and Finder to reload icons.

## ENVIRONMENT

`MAK4_THEME`
: Plasma theme name or directory.

`MAK4_ICON_THEME`
: KDE icon theme name or directory.

`MAK4_COLOR_SCHEME`
: KDE colour scheme name or file.

`MAK4_DATA_DIR`
: Override data directory for KDE themes, icons and colour schemes.

`MAK4_LOOK_AND_FEEL`
: Plasma look-and-feel package supplying `plasmarc` and `kdeglobals` defaults.

`MAK4_MENU_CONFIG`
: Explicit JSON configuration file for `panel` or `menu-bar` sessions and
previews.

`MAK4_PANEL_EXCLUDE`
: Comma-separated bundle identifiers using accessibility menu fallback instead
of Global Menu injection.

`NO_COLOR`
: Disable ANSI colour in status tables.

`MAK4_TIMING`
: When `1`, print millisecond phase timings to standard error during `on` and
`off`.

`MAK4_ROOT`
: Override the `mak4` root directory containing `build`, `config`, `themes`
and `assets`.

`XDG_DATA_HOME`
: Base directory for `mak4` KDE data when `MAK4_DATA_DIR` is unset (defaults to
`~/.local/share`).

## FILES

`~/Library/Application Support/mak4/panel.json`
: Saved panel settings; `config/panel.json` supplies defaults.

`~/Library/Application Support/mak4/on/`
: Persistent active marker for `icon-theme`.

`~/.local/share/mak4/`
: Default user KDE data directory for themes, downloaded archives, icons,
colour schemes and runtime `assets/`.

`config/menubar.json`
: Default settings for the standalone `menu-bar` 24 pt top bar.

`PREFIX/libexec/mak4/.source-root`
: Registered source checkout path used by **mak4 build**.

`PREFIX/libexec/mak4/.build-receipt`
: SHA-256 build manifest checked by **mak4 --version**.

`PREFIX/libexec/mak4/backups/`
: Saved IconServices and Finder preference backups preserved across updates.

`$TMPDIR/mak4/on/`
: Session module markers, cleared across restarts.

`$TMPDIR/mak4/panel/`
: Panel process records and logs.

`$TMPDIR/mak4/window-buttons.pid`
: Session record for `window-buttons` watcher.

`$TMPDIR/mak4/window-buttons.log`
: Log output from `window-buttons` watcher.

`$TMPDIR/mak4/overview/`
: Overview active marker.

`$TMPDIR/mak4/menu-bar-host/`
: Standalone menu-bar host records, status-owner state and logs.

`/var/run/mak4/`
: Sockets for `mak4-root`, brokering privileged calls and task ports until restart.

## EXIT STATUS

Zero on success. Nonzero on invalid arguments, missing runtime components,
failed operations or failed status checks.

## EXAMPLES

```sh
mak4 on
mak4 status
mak4 theme status
mak4 dock trash-icon off
mak4 menu-bar on
mak4 menu-bar off
mak4 panel verify
mak4 finder preferences status
mak4 window-buttons on Finder
mak4 icon-theme on Finder
mak4 panel size 64
mak4 off
```

## SEE ALSO

make(1), blur(7), dock(7), menu-ownership(7), panel(7), research-index(7),
runtime-failures(7), terms(7), window-buttons(7)

## CAVEATS

The panel is experimental. `luajit` must be available on `PATH` for panel,
Dock and Finder runtime commands.

Some components require Accessibility permission or administrator access.
Runtime loading also requires SIP and library-validation settings compatible
with the loader. Keep AMFI enabled because disabling AMFI can break Firefox
and LibreWolf; **mak4 off** does not alter boot arguments.

Regular applications receive the Global Menu runtime unless listed in
`MAK4_PANEL_EXCLUDE`.
