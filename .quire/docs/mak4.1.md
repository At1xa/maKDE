date: November 8, 2026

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
: Turn on the panel, Finder, window buttons and the icon theme. Turn off the
theme look for Apple's menu bar and Dock, which the panel replaces. The icon
theme and Finder preferences are left alone when already on.

**mak4 off**
: Put everything back. Modules that are already off are not touched.

**mak4 status**
: Check every module that is on; modules that are off show as STOP without being
contacted.

Top-level and panel commands report every module and its parts.
Each line shows the state: OK in green, FAIL in red, STOP in yellow for off.
Colour is omitted when not writing to a terminal or when NO_COLOR is set.

Each line also shows TIME and the PEAK RSS of the processes the module ran, root
commands included. Next comes the RSS of the mak4 processes the module leaves
running.
The last column lists the PID and name of each process the module started or
injected into.

A module or part that did nothing shows - for its time. Memory used inside
Apple's processes is not separable and is not counted. Admin helper is
mak4-root, which serves administrator requests until restart. realtime shows the
wall-clock time of the whole run, whose modules run in parallel. realtime also
shows the run's largest peak and the memory of everything mak4 leaves running.

**mak4 build**
: Build and install from the registered source checkout. Requires the checkout
and its build dependencies. Turn an active module on again to load its new
build.

### Modules

on turns a module or part on, off restores what on changed, and status checks
the module or part. A module or part that is off shows as STOP.

**mak4 panel on|off|status**
: The KDE panel replacing Apple's menu bar and Dock: application tasks, the
front application's menu (Global Menu), status items (System Tray) and a clock.
Turning the panel on publishes the panel height to WindowServer, retires
WindowServer's native menu-bar outputs and installs the panel's KWin blur. off
restores the native outputs.
Prints the panel's rows and the Admin helper row in the format of mak4 on.

**mak4 panel size** [*POINTS*]
: Read or save the panel thickness, from 20 to 256 points. The default is 48.
Changing the size reloads an active panel.

**mak4 panel try** [*SECONDS*]
: Run the panel for SECONDS (default 20), then stop the panel and restore native
state. Replaces any active panel; run mak4 panel on afterwards to keep the panel.

### Native menu bar and Dock

**mak4 menu-bar** [**background|extras**] **on|off|status**
: The theme look for Apple's menu bar, for use without the panel.

**mak4 menu-bar background on|off|status**
: The bar's background. Requests administrator access when needed.

**mak4 menu-bar extras on|off|status** [*EXTRA* ...]
: The status icons (menu bar extras), each with an Oxygen tray icon: sound, wifi, bluetooth, battery,
nowplaying, controlcenter and keyboard. The Control Center modules are
audiovideo, accessibility, airdrop, display, hearing, keyboardbrightness,
musicrecognition, screenmirroring, stagemanager and userswitcher.
Omit EXTRA for all extras; status without names checks the
extras that are on. off restores Apple's artwork and keeps
the status item. The panel's System Tray shows the same icons.

**mak4 dock** [**background|finder-icon|trash-icon**] **on|off|status**
: The theme look for Apple's Dock, for use without the panel.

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
Turning the icon theme on or off restarts Dock and Finder so Dock and Finder
show the new icons.

Status checks the live cache against the saved theme bytes without rendering
icons or requesting administrator rights.

**mak4 icon-theme verify** [*NAME* ...]
: Run the full byte and rendered-size audit.

**mak4 icon-theme list**
: List the theme's targets and their state.

**mak4 icon-theme update** [*NAME* ...]
: Cover icon variants macOS rendered since the theme was applied.

### Single icons

These commands change the icon cache outside the icon theme. Keep the backup
directories the commands print to restore Apple's artwork.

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

The installation contains a launcher in `bin`, a runtime bundle in
`libexec/mak4`, and the mak4(1) page in `share/man/man1`. Runtime commands do
not need the checkout.
After installation, a successful default
**make**
updates that installation. Use
**AUTO_INSTALL=0**
to build without installing.

Explicit development and test targets do not update the installation; use
**make install**
or
**mak4 build**
to install their changes.
**DESTDIR**
stages an install without enrolling automatic updates.

The build generates theme artwork in `assets/` with `assets/build-icons.sh`.
The build variables THEME_SOURCE (default oxygen), PLASMA_THEME (oxygen),
ICON_THEME (oxygen-icons) and COLOR_SCHEME (Oxygen) select the sources.
Changing these variables regenerates `assets/`. Configurations that still name
the old oxygen-ROLE directory names under `assets`, such as oxygen-panel,
keep working.

Run mak4 off before removing the installation. Keep the installation's backups
until every icon change has been restored.

## ENVIRONMENT

`MAK4_PANEL_CONFIG`
: Override the persistent panel settings file.

`MAK4_MENU_CONFIG`
: Use an explicit panel configuration for a session or preview.

## FILES

*~/Library/Application Support/mak4/panel.json*
: Saved panel settings; `config/panel.json` supplies defaults.
panelAssets and taskAssets select exported theme directories containing
pieces.tsv and PNG artwork. Absolute paths may point outside the installation.

*$TMPDIR/mak4/on/*
: Which modules are on; a restart clears the record with the modules.

*~/Library/Application Support/mak4/on/*
: Whether the icon theme is on.

*$TMPDIR/mak4/panel/*
: Panel process records and logs.

`/var/run/mak4/`
: Socket of mak4-root, which runs mak4's own root commands after one password
until restart.

`PREFIX/libexec/mak4/build/mak4-askpass`
: Native secure-input helper for sudo. Cancellation and sessions without graphics
return failure without writing a password.

`PREFIX/libexec/mak4/backups/`
: Backups for icon and Finder preference changes. Updates preserve the backups.

## EXIT STATUS

Zero on success. Nonzero for invalid arguments, an unavailable component,
a failed operation or a failed status check.

## EXAMPLES

```
mak4 on
mak4 status
mak4 dock trash-icon off
mak4 menu-bar extras on sound wifi
mak4 menu-bar extras off bluetooth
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
