date: December 6, 2026

turn a macOS desktop into KDE with the selected Plasma theme

## SYNOPSIS

**mak4 on|off|status**

**mak4** *module* [*part*] **on|off|status** [*arguments*]

## DESCRIPTION

LuaJIT must be available on PATH for panel lifecycle commands.

mak4 replaces Apple's menu bar and Dock task strip with a KDE panel and themes
Finder, window buttons and icons. Oxygen is the default theme, obtained
separately. Modules and their parts turn on and off independently.

The panel is experimental. Apple's Dock process and status-item registration
stay in use. While the panel runs, WindowServer makes no native menu-bar
outputs and the Dock draws no frames of its own.

## COMMANDS

**mak4 on**
: Turn on the panel, overview, Finder, window buttons and icon theme, turning off
standalone menu-bar and Dock overrides. Active icon theme and Finder
preferences stay untouched.

**mak4 off**
: Put everything back. Modules that are already off are not touched.

**mak4 status**
: Check active modules without starting overrides; stopped services show as
HALT and untouched native surfaces as NATV. When `Menu bar` is off and `Panel`
is not running, status verifies the native menu bar is present.

Top-level and panel commands report every module and part; colour is omitted
outside terminals or when NO_COLOR is set:

OK
: Green: active module or part.

NATV
: Cyan: untouched native macOS surface (`Menu bar` and `Dock` without `panel` or
standalone overrides; `Finder`, `Window buttons`, `Icon theme` when off).

HALT
: Yellow: halted `mak4` service (`Panel`, `Overview`, `Admin helper`), or native
`Menu bar` or `Dock` disabled while `Panel` runs.

FAIL
: Red: failed operation, failed status check, or missing native menu bar when
`Menu bar` should be native.

Each line also shows TIME, PEAK RSS of run processes including root commands, and
RSS of retained mak4 processes. The last column lists the PID and name of
started or injected processes.

Unchanged rows show - for time; memory inside Apple's processes is uncounted.
Admin helper is mak4-root, serving administrator requests until restart.
realtime shows the parallel run's wall-clock time, largest peak and retained
mak4 RSS.

**mak4 build**
: Build and install from the registered source checkout and its dependencies.
Re-enable active modules to load the new build.

### Modules

on turns a module or part on, off restores changes, and status checks state.
Halted services and `Panel`-disabled native surfaces show as HALT; untouched
native surfaces show as NATV.

**mak4 panel on|off|status|verify**
: KDE panel replacing Apple's menu bar and Dock: tasks, Global Menu, System
Tray and clock. Turning panel on stops any active `menu-bar` first. Startup
publishes panel height to WindowServer, retires native menu-bar outputs and
installs KWin blur; off restores native outputs. verify checks the live retired
state (zero WindowServer Menubar outputs, zero MenuBarAgent bar windows, zero
unretired status windows, and retired native clock). Prints panel and Admin
helper rows like mak4 on.

**mak4 panel size** [*POINTS*]
: Read or save the panel thickness, from 20 to 256 points. The default is 48.
Changing the size reloads an active panel.

**mak4 panel try** [*SECONDS*]
: Run the panel for SECONDS (default 20), then restore native state.
Replaces any active panel; run mak4 panel on afterwards to keep the panel.

**mak4 overview on|off|status**
: Mission Control wallpaper fade runtime in `WindowManager`. Requires
administrator rights; status checks the active marker and live runtime.

### Native menu bar and Dock

**mak4 menu-bar on|off|status**
: Standalone KDE top 24 pt bar, configured by `config/menubar.json`, running
`panel-items menubar` for Global Menu, System Tray and digital clock. Retires
MenuBarAgent and WindowServer native menu-bar outputs without replacing or
changing Apple's Dock. `mak4 menu-bar on` refuses while `panel` runs;
`mak4 panel on` stops an active `menu-bar` first.

**mak4 dock** [**background|finder-icon|trash-icon**] **on|off|status**
: The theme look for Apple's Dock, for use without the panel.

**mak4 dock verify|test-layout|frames-retire|frames-restore**
: Verify Dock background, test layout hooks, or retire and restore Dock frames.

**mak4 dock background on|off|status** [*DIR*]
: The Dock's background. DIR selects exported panel artwork; the default fallback
is `assets/panel`.

**mak4 dock finder-icon on|off|status** [*IMAGE*]
: The KDE logo on Finder's Dock tile. IMAGE replaces the bundled logo.

**mak4 dock trash-icon on|off|status** [*IMAGE_OR_DIR*]
: Theme empty and full Trash icons. IMAGE_OR_DIR replaces the bundled artwork.

**mak4 finder** [**preferences|folder-previews**] **on|off|status**
: Finder changes.

**mak4 finder preferences on|off|status**
: No Finder animations, searches in the current folder, and no .DS_Store files on
network and USB volumes. The previous values are kept and put back by off.
Both relaunch Finder.

**mak4 finder folder-previews on|off|status**
: Live previews of a folder's pictures drawn on the folder's icon in Finder.
Writes no custom icons. Turning folder previews on may relaunch Finder.

### Window buttons and icon theme

**mak4 window-buttons on|off|status** [*APP* ...]
: Theme close, minimize and maximize buttons. Without APP, every eligible
application, and new applications at launch. With names, only those
applications, for example
`mak4 window-buttons on Finder`;
--pid PID selects a process.

**mak4 icon-theme on|off|status** [*NAME* ...]
: Theme application and folder icons, written to the system's icon cache and
kept across restarts. Omit NAME for the whole theme; a NAME selects targets
containing that NAME, for example Finder. Backups keep Apple's artwork for off.
Turning the icon theme on or off restarts Dock and Finder to reload icons.

Status checks the live cache against the saved theme bytes without rendering
icons or requesting administrator rights.

**mak4 icon-theme verify** [*NAME* ...]
: Run the full byte and rendered-size audit.

**mak4 icon-theme list**
: List the theme's targets and their state.

**mak4 icon-theme update** [*NAME* ...]
: Cover icon variants macOS rendered since the theme was applied.

### Single icons

These commands change the icon cache outside the icon theme. Keep printed
backup directories to restore Apple's artwork.

**mak4 app-icon set** [**--size small|large|match**] *APP* *IMAGE_OR_DIR* [*BACKUP_DIR*]
: Set one application's icon. APP accepts an application path or bundle ID.

**mak4 app-icon restore|verify|update** *BACKUP_DIR*
: Restore or verify the backup's icons, or cover newly cached variants.

**mak4 app-icon reset APP**
: Reset the icon to the application's bundle artwork. Needs no backup.

**mak4 folder-icon set** [**--fit match|canvas**] [**--for** *TARGET*] [*IMAGE_OR_DIR*] [*BACKUP_DIR*]
: Set generic folder icons, or a path or file type with --for TARGET. The
defaults are generic folders and the default theme's artwork.

**mak4 folder-icon restore|verify|update** *BACKUP_DIR*
: Restore saved folder artwork, audit cache bytes, or update new variants.

mak4 app-icon --help and mak4 folder-icon --help list the inspection,
rendering and size-audit commands. Their refresh commands restart Dock and
Finder to reload cached artwork.

## OPTIONS

**-h**, **--help**
: Print a short command overview.

**-v**
: Before on, off or status: also show the time of each step.

**--version**
: Print the installed build ID.

## INSTALLATION

From a source checkout, run
`make install`.
The prefix follows HOMEBREW_PREFIX, an existing installation prefix, or
`/usr/local`, in that order. Override the prefix with
`make install PREFIX=/absolute/path`.
The prefix must be writable by the installing user.

Installs a launcher in `bin`, a runtime bundle in `libexec/mak4` and mak4(1) in
`share/man/man1`; runtime commands need no checkout.
After installation, default
**make**
updates that install;
**AUTO_INSTALL=0**
skips installing.

Explicit development and test targets do not update the installation; use
**make install**
or
**mak4 build**
to install their changes.
**DESTDIR**
stages an install without enrolling automatic updates.

The build exports theme artwork in `assets/` with `src/theme-export.lua` and
pinned KDE sources under `vendor/`. `THEME_SOURCE` (default `vendor/oxygen`),
`PLASMA_THEME` (`oxygen`), `ICON_THEME` (`vendor/oxygen-icons`), `COLOR_SCHEME`
(`Oxygen`) and `DECORATION` select sources and trigger regeneration on change.
Old `oxygen-ROLE` directories under `assets`, such as `oxygen-panel`, keep working.

Run mak4 off before uninstalling, keeping backups until all icons are restored.

## ENVIRONMENT

`MAK4_THEME`
: Plasma theme name or directory.

`MAK4_ICON_THEME`
: KDE icon theme name or directory.

`MAK4_COLOR_SCHEME`
: KDE colour scheme file or name.

`MAK4_DATA_DIR`
: Override data directory for theme assets and configuration.

`MAK4_LOOK_AND_FEEL`
: Plasma look-and-feel package (`plasmarc`).

`MAK4_PANEL_CONFIG`
: Override the persistent panel settings file.

`MAK4_MENU_CONFIG`
: Use an explicit panel configuration for a session or preview.

## FILES

*~/Library/Application Support/mak4/panel.json*
: Saved panel settings; `config/panel.json` supplies defaults.
panelAssets and taskAssets select exported theme directories (pieces.tsv and
PNG artwork), optionally outside the installation.

`config/menubar.json`
: Default settings for the standalone `menu-bar` 24 pt top bar.

*$TMPDIR/mak4/on/*
: Active module markers, cleared across restarts.

*~/Library/Application Support/mak4/on/*
: Whether the icon theme is on.

*$TMPDIR/mak4/panel/*
: Panel process records and logs.

*$TMPDIR/mak4/overview/*
: Overview active marker.

*$TMPDIR/mak4/menu-bar-host/*
: Standalone menu-bar host records, status-owner state and logs.

`/var/run/mak4/`
: Socket of mak4-root, which runs mak4's own root commands after one password
until restart.

`PREFIX/libexec/mak4/build/mak4-askpass`
: Secure sudo helper; cancellation or headless sessions fail without writing a
password.

`PREFIX/libexec/mak4/backups/`
: Icon and Finder preference backups, preserved across updates.

## EXIT STATUS

Zero on success. Nonzero for invalid arguments, an unavailable component,
a failed operation or a failed status check.

## EXAMPLES

```
mak4 on
mak4 status
mak4 dock trash-icon off
mak4 menu-bar on
mak4 menu-bar off
mak4 panel verify
mak4 finder preferences status
mak4 window-buttons on Finder
mak4 icon-theme on Finder
mak4 panel size 64
mak4 panel try 30
mak4 off
```

## NOTES

Some components require Accessibility permission or administrator access.
Native injection also depends on macOS security settings.
Keep AMFI enabled: disabling AMFI can break Firefox and LibreWolf.
mak4 off does not change system boot arguments.
Every regular app gets the Global Menu runtime.

Apps listed in MAK4_PANEL_EXCLUDE (bundle identifiers, comma-separated) use the accessibility fallback instead.

## SEE ALSO

make(1)
