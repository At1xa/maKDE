Turn a macOS desktop into KDE with the selected Plasma theme.

## Synopsis

**mak4** [**-v**] [**-h** [*opt*]] *command* [*args*]

## Description

**mak4** replaces Apple's menu bar and Dock task strip on Apple silicon macOS
27.2.1 (build `26B131`) with a KDE Plasma panel.
The command also themes Finder, window buttons and icons, using Oxygen as the
bundled default theme.

While the panel runs, WindowServer makes no native menu-bar outputs and Apple's
Dock draws no frames of its own.
WindowServer compositing, Cocoa services, Dock services and Mission Control
stay running.
Modules toggle independently; **mak4 0** stops active modules and restores
modified native surfaces.

## Options

- **-h** [*opt*]: Print top-level command summary or usage for *opt*, then exit.
  *opt* **-h** also prints usage for *opt*.

- **-v**: Print millisecond phase timings, host and image diagnostics, full
  theme logs or retirement metrics.
  Works before or after *command*.

## Commands

### Desktop lifecycle

- **1**: Start `panel`, `finder` and `window-buttons`, stopping any standalone
  `menu-bar` or `dock` overrides.
  Active `finder` preferences and `icon-theme` stay separate.

- **0**: Stop active `mak4` modules and restore modified native macOS state.
  `icon-theme` is restored separately.

- **-s**: Inspect active modules and native surfaces without modifying state.
  Shows `OK`, `NATV` (untouched native), `HALT` (halted service) or `FAIL`
  (missing native menu-bar outputs or an unreachable `mak4-root` socket), plus
  timing, RSS and PIDs.
  `Admin helper` probes the `mak4-root` control socket when the helper runs,
  serving privileged calls and same-user task ports until restart.
  Emits a note when `./build/mak4` differs from the running binary.
  **mak4 -v -s** appends `host`, `admitted` Mach-O UUID and `install` lines.

### Panel, menu bar and Dock

Most module commands accept **1**, **0** or **-s** (default **-s**).

- **-p** [**1|0|-s**]: Start, stop or inspect the composed KDE panel.
  **1** stops any standalone `menu-bar`, retires native outputs and Dock frames
  and prints the status table; **0** restores native surfaces.
  **mak4 -v -p -s** also prints retirement metrics (`menubarOutputs`,
  `menuBarAgentWindows`, `shownStatusWindows`, `controlCentreStatusWindows`,
  `retiredClocks`).

- **-p size** [*POINTS*]: Read or set panel thickness (20 to 256 pt, default 48).
- **-p opacity** [**adaptive|translucent|opaque**]: Read or set opacity mode (default `adaptive`).
- **-p blur** [*STRENGTH* | **off**]: Read or set KWin blur strength (0 to 15, default 15).
- **-p noise** [*STRENGTH*]: Read or set KWin blur noise (0 to 14, default 5).
- **-p contrast** [**1|0|reset** | *CONTRAST* *INTENSITY* *SATURATION*]: Read, toggle, reset or set Background Contrast (0 to 10).
- **-p floating** [**1|0|true|false**]: Read or set floating panel geometry (default `1`).
- **-p location** [**top|bottom**]: Read or set screen edge placement (default `top`).
  All **-p** tuning commands reload an active panel immediately.

- **-m** [**1|0|-s**]: Control the standalone 24 pt KDE top bar (`config/menubar.json`) while keeping Apple's Dock.
  Refuses **1** while `panel` runs.

- **-d** [**1|0|-s**]: Style Apple's Dock when `panel` is off, toggling all parts.
- **-d background** **1|0|-s** [*DIR*]: Style the Dock background from *DIR* (default `assets/panel`).
- **-d finder-icon** **1|0|-s** [*IMAGE*]: Set the KDE logo on Finder's Dock tile.
- **-d trash-icon** **1|0|-s** [*DIR*]: Set empty and full Trash Dock icons.

### Finder and window buttons

- **-f** [**1|0|-s**]: Toggle all Finder customizations.
- **-f preferences** **1|0|-s**: Disable Finder animations, scope search to current folder and skip `.DS_Store` on network and USB volumes.
  Restores saved settings on **0**; both **1** and **0** relaunch Finder.
- **-f folder-previews** **1|0|-s**: Draw live picture previews on plain folder icons without modifying files on disk.
- **-b** [**1|0|-s**]: Theme close, minimize and maximize buttons across eligible Cocoa apps and start a session watcher (not persistent across reboots).
- **-b** **1|0|-s** *APP ...*: Theme or restore only named running apps.
- **-b** **1|0|-s --pid** *PID*: Theme or restore only process *PID*.

### Themes and icons

- **-t** [**-v**] [**-s** | **--list** | *NAME*] [**--accent** *COLOR*] [**--decoration** *DECO*] [**--no-reload**] [**--rebuild**]: Inspect, list or switch themes (default **-s**).
  Missing themes and components install automatically from `invent.kde.org` and
  the KDE Store when an exact or unique match exists.
  Switching exports assets to `~/.local/share/mak4/assets/`, updates colour
  arrays in `panel.json` while keeping other settings, and reloads active
  modules unless **--no-reload** is passed.
  Use **--rebuild** to force re-export and **-v** for per-role paths and full
  logs.

- **-t --icons** [**1|0|-s**] [*NAME ...*]: Apply, restore or verify persistent app and folder icon themes using saved backups.
  **1** and **0** restart Dock and Finder; **-s** checks live cache bytes
  without administrator rights.
  Optional *NAME ...* filters targets by path substring (for example `Finder`).

- **-t --folder set** [**--fit match|canvas**] [**--for** *TARGET*] [*IMAGE_OR_DIR* [*BACKUP_DIR*]]: Replace folder, drive or UTI icons (`folder`, `type:UTI` or directory path; default `assets/icons/places/folder`).
  Saves backups in *BACKUP_DIR* and reloads Dock and Finder.

- **-t --folder restore** *BACKUP_DIR*: Restore saved folder icons from *BACKUP_DIR* and reload Dock and Finder.

- **-t --folder** [**-s**] [*BACKUP_DIR* | *TARGET*]: Compare live cache bytes against *BACKUP_DIR*, or inspect cached entries for *TARGET* (default `folder`).

## Environment

- `MAK4_THEME`, `MAK4_ICON_THEME`, `MAK4_COLOR_SCHEME`, `MAK4_LOOK_AND_FEEL`: Override active Plasma theme, icon theme, colour scheme or look-and-feel package.
- `MAK4_DATA_DIR`: Override KDE data directory (default `$XDG_DATA_HOME/mak4` or `~/.local/share/mak4`).
- `MAK4_KDE_STORE_URL`: Override KDE Store base URL for theme searches and downloads.
- `MAK4_CONFIG_DIR`: Override settings directory containing `panel.json` (default `~/Library/Application Support/mak4`).
- `MAK4_MENU_CONFIG`: Explicit JSON config file for `panel` or `menu-bar` sessions.
- `MAK4_PANEL_EXCLUDE`: Comma-separated bundle IDs using accessibility menu fallback instead of Global Menu injection.
- `MAK4_ROOT`, `MAK4_RUNTIME_DIR`: Override root directory or extracted runtime bundle cache directory.
- `MAK4_TIMING`: Print millisecond phase timings to stderr when set to `1`.
- `NO_COLOR`: Disable ANSI colour in status tables.

## Files

- `~/Library/Application Support/mak4/panel.json`: Saved panel settings.
- `~/Library/Application Support/mak4/on/`: Persistent active marker for `icon-theme`.
- `~/.local/share/mak4/`: User KDE themes, icons, colour schemes, exported `assets/` and `backups/`.
- `~/Library/Caches/mak4/runtime-*/`: Extracted runtime binaries, libraries and assets.
- `$TMPDIR/mak4/on/`, `$TMPDIR/mak4/panel/`, `$TMPDIR/mak4/menu-bar-host/`: Session markers, process records and logs (cleared across restarts).
- `$TMPDIR/mak4/window-buttons.pid`, `$TMPDIR/mak4/window-buttons.log`: Window-buttons watcher record and log.
- `/var/run/mak4/`: Sockets for `mak4-root`.

## Examples

Start desktop modules, inspect status and restore macOS:

```sh
mak4 1
mak4 -s
mak4 -v -s
mak4 0
```

Switch themes and tune panel appearance:

```sh
mak4 -t breeze
mak4 -p size 64
mak4 -p opacity translucent
mak4 -p blur off
mak4 -p contrast 0.3 0.5 1.9
mak4 -p floating 0
mak4 -p location bottom
mak4 -v -p -s
```

Control individual modules:

```sh
mak4 -m 1
mak4 -m 0
mak4 -d trash-icon 0
mak4 -f preferences -s
mak4 -b 1 Finder
mak4 -t --icons 1 Finder
```

## See Also

- [Blur](../Overviews/Blur.md)
- [Dock](../Overviews/Dock.md)
- [Getting Started](../Overviews/Getting-Started.md)
- [Menu Ownership](../Overviews/Menu-Ownership.md)
- [Panel](../Overviews/Panel.md)
- [Research Index](../Overviews/Research-Index.md)
- [Runtime Failures](../Overviews/Runtime-Failures.md)
- [Terms](../Overviews/Terms.md)
- [Themes](../Overviews/Themes.md)
- [Window Buttons](../Overviews/Window-Buttons.md)

## Caveats

The panel is experimental.

Some components require Accessibility permission or administrator access.
Runtime loading requires SIP disabled, `-arm64e_preview_abi` in `boot-args`,
and `DisableLibraryValidation` enabled in
`/Library/Preferences/com.apple.security.libraryvalidation.plist`.
AMFI stays enabled; **mak4 0** never alters boot arguments or system
preferences.
Regular applications receive the Global Menu runtime unless listed in
`MAK4_PANEL_EXCLUDE`.
