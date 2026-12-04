Turn a macOS desktop into KDE with the selected Plasma theme.

## Synopsis

**mak4** [**-v**] [**-h** [*opt*]] *command* [*args*]

## Description

**mak4** replaces Apple's menu bar and Dock task strip on Apple silicon macOS
27.2.1 (build `26B131`) with a KDE Plasma panel. The command also themes
Finder, window buttons and icons, using Oxygen as the bundled default theme.

While the panel runs, WindowServer makes no native menu-bar outputs and Apple's
Dock draws no frames of its own. General WindowServer compositing, Cocoa
services, Dock services and Mission Control remain running.

Modules and parts toggle independently between active KDE replacements and
native macOS surfaces. Running **mak4 0** stops active replacements and
restores modified native surfaces.

## Options

- **-h** [*opt*]: Print the top-level command summary or usage for *opt*, then exit.

- **-v**: Print elapsed milliseconds for setup steps, or full theme logs and metrics.
  Works before or after *command*.

## Commands

### Desktop lifecycle

- **mak4 1**: Start `panel`, `finder` and `window-buttons`, and stop any active
  standalone `menu-bar` or `dock` overrides. Active `finder` preferences stay
  untouched, and `icon-theme` stays separate.

- **mak4 0**: Stop active `mak4` modules and restore modified native macOS state. Modules
  already off are untouched, and `icon-theme` is restored separately.

- **mak4 -s**: Check active modules and native surfaces without modifying state. Halted
  services show as `HALT`, untouched native surfaces as `NATV`, and missing
  native menu-bar outputs as `FAIL`.

- **mak4 -h** [*opt*]: Print the top-level summary or detailed usage for *opt*.
  **mak4** *opt* **-h** also prints usage for *opt*.

Lifecycle tables show `OK`, `NATV`, `HALT` and `FAIL` states, timing, peak RSS,
retained RSS and PIDs. `Admin helper` names `mak4-root`, serving privileged calls
and same-user task ports until restart. Colour is omitted outside terminals or
with `NO_COLOR`.

### Panel, menu bar and Dock

Most module commands accept **1**, **0** or **-s**, defaulting to
**-s**.

- **mak4 -p** [**1|0|-s**]: Replace Apple's menu bar and Dock with the composed KDE panel.
  Turning `panel` on stops any active `menu-bar`, retires native outputs and Dock
  frames, and prints the full module table. Turning `panel` off restores native
  outputs and Dock frames. **-s** checks the live host, outputs, blur and Global
  Menu watcher. With **-v** (`mak4 -v -p -s`), **-s** also prints native
  retirement metrics (`menubarOutputs`, `menuBarAgentWindows`,
  `shownStatusWindows`, `controlCentreStatusWindows`, `retiredClocks`).

- **mak4 -p size** [*POINTS*]: Read or save panel thickness from 20 to 256 points (default 48).
  Reloads an active panel when updated.

- **mak4 -p opacity** [**adaptive|translucent|opaque**]: Read or save panel opacity mode (default `adaptive`).
  Reloads an active panel when updated.

- **mak4 -p blur** [*STRENGTH* | **off**]: Read or save KWin blur strength from 0 to 15 (default 15).
  Reloads an active panel when updated.

- **mak4 -p noise** [*STRENGTH*]: Read or save KWin blur noise strength from 0 to 14 (default 5).
  Reloads an active panel when updated.

- **mak4 -p contrast** [**1|0|reset** | *CONTRAST* *INTENSITY* *SATURATION*]: Read, toggle, reset or override Background Contrast values from 0 to 10.
  Reloads an active panel when updated.

- **mak4 -m** [**1|0|-s**]: Control the standalone 24 pt KDE top bar configured by `config/menubar.json`.
  Retires `MenuBarAgent` and native menu-bar outputs while keeping Apple's Dock,
  printing the full module table. Refuses **1** while `panel` runs.

- **mak4 -d** [**1|0|-s**]: Apply KDE styling to Apple's Dock when `panel` is off, toggling all parts.

- **mak4 -d background** **1|0|-s** [*DIR*]: Style the Dock background from *DIR* (default `assets/panel`).

- **mak4 -d finder-icon** **1|0|-s** [*IMAGE*]: Set the KDE logo on Finder's Dock tile.

- **mak4 -d trash-icon** **1|0|-s** [*DIR*]: Set empty and full Trash Dock icons.

### Finder and window buttons

- **mak4 -f** [**1|0|-s**]: Toggle all Finder customizations.

- **mak4 -f preferences** **1|0|-s**: Disable Finder animations, set search scope to the current folder, and skip
  `.DS_Store` on network and USB volumes. Restores saved settings on **0**;
  both **1** and **0** relaunch Finder.

- **mak4 -f folder-previews** **1|0|-s**: Draw live picture previews on plain folder icons in Finder without modifying
  files on disk.

- **mak4 -b** [**1|0|-s**]: Theme close, minimize and maximize buttons across eligible Cocoa applications
  and start a session watcher for future launches (not persistent across reboots).

- **mak4 -b** **1|0|-s** *APP ...*: Theme or restore only the named running applications.

- **mak4 -b** **1|0|-s --pid** *PID*: Theme or restore only process *PID*.

### Themes and icons

- **mak4 -t** [**-v**] [**-s** | **--list** | *NAME*] [**--accent** *COLOR*] [**--decoration** *DECO*] [**--no-reload**] [**--rebuild**]: Inspect, list or switch themes (default **-s**).
  Oxygen is the bundled default. Passing *NAME* switches to an installed theme,
  or searches KDE sources (`invent.kde.org` and the KDE Store) when not
  installed locally. An exact or unique match is installed automatically, and
  similar matches are listed otherwise. Missing components are installed
  automatically from the same sources.

  Switching exports runtime assets into `~/.local/share/mak4/assets/` without
  recompiling, updates colour arrays in `panel.json`, keeps non-colour settings,
  and reloads active modules unless **--no-reload** is passed. Pass **--rebuild**
  to force re-exporting assets, and **-v** for per-role paths, `panel.json`
  colours and full logs.

- **mak4 -t --icons** [**1|0|-s**] [*NAME ...*]: Theme application and folder icons across restarts.
  Applies or restores IconServices entries using saved backups, restarting Dock
  and Finder on **1** and **0**. **-s** checks live cache bytes against backups
  without administrator rights. When *NAME ...* is given, act only on targets
  whose path contains *NAME* (for example `Finder`).

- **mak4 -t --folder set** [**--fit match|canvas**] [**--for** *TARGET*] [*IMAGE_OR_DIR* [*BACKUP_DIR*]]: Replace folder, drive or type icons.
  The default image is `assets/icons/places/folder`; *TARGET* is `folder`,
  `type:UTI`, or a directory path. Saves a backup in *BACKUP_DIR* and reloads
  Dock and Finder automatically.

- **mak4 -t --folder restore** *BACKUP_DIR*: Restore saved folder icons from *BACKUP_DIR*.
  Reloads Dock and Finder automatically.

- **mak4 -t --folder** [**-s**] [*BACKUP_DIR* | *TARGET*]: Verify cached bytes or inspect entries.
  When given *BACKUP_DIR*, compares live cache bytes against saved backups.
  Otherwise shows cached IconServices entries for *TARGET* (default `folder`).

## Environment

- `MAK4_THEME`: Plasma theme name or directory.

- `MAK4_ICON_THEME`: KDE icon theme name or directory.

- `MAK4_COLOR_SCHEME`: KDE colour scheme name or file.

- `MAK4_LOOK_AND_FEEL`: Plasma look-and-feel package supplying `plasmarc` and `kdeglobals` defaults.

- `MAK4_DATA_DIR`: Override data directory for KDE themes, icons and colour schemes.

- `MAK4_KDE_STORE_URL`: Override the KDE Store base URL used for theme searches and downloads.

- `MAK4_CONFIG_DIR`: Override the settings directory containing `panel.json` (defaults to
  `~/Library/Application Support/mak4`).

- `MAK4_MENU_CONFIG`: Explicit JSON configuration file for `panel` or `menu-bar` sessions and
  previews.

- `MAK4_PANEL_EXCLUDE`: Comma-separated bundle identifiers using accessibility menu fallback instead
  of Global Menu injection.

- `NO_COLOR`: Disable ANSI colour in status tables.

- `MAK4_TIMING`: When `1`, print millisecond phase timings to standard error during `1` and
  `0`.

- `MAK4_ROOT`: Override the `mak4` root directory containing `build`, `config`, `themes`
  and `assets`.

- `MAK4_RUNTIME_DIR`: Override the cache directory where the embedded runtime bundle is extracted.

- `XDG_DATA_HOME`: Base directory for `mak4` KDE data when `MAK4_DATA_DIR` is unset (defaults to
  `~/.local/share`).

## Files

- `~/Library/Application Support/mak4/panel.json`: Saved panel settings; `config/panel.json` supplies defaults.

- `~/Library/Application Support/mak4/on/`: Persistent active marker for `icon-theme`.

- `~/.local/share/mak4/`: Default user KDE data directory for themes, downloaded archives, icons,
  colour schemes and runtime `assets/`.

- `config/menubar.json`: Default settings for the standalone `menu-bar` 24 pt top bar.

- `~/Library/Caches/mak4/runtime-*/`: Extracted runtime binaries, libraries, configurations, themes and assets.

- `~/.local/share/mak4/backups/`: Saved IconServices and Finder preference backups preserved across updates.

- `$TMPDIR/mak4/on/`: Session module markers, cleared across restarts.

- `$TMPDIR/mak4/panel/`: Panel process records and logs.

- `$TMPDIR/mak4/window-buttons.pid`: Session record for `window-buttons` watcher.

- `$TMPDIR/mak4/window-buttons.log`: Log output from `window-buttons` watcher.

- `$TMPDIR/mak4/menu-bar-host/`: Standalone menu-bar host records, status-owner state and logs.

- `/var/run/mak4/`: Sockets for `mak4-root`, brokering privileged calls and task ports until restart.

## Exit Status

Zero on success. Nonzero on invalid arguments, missing runtime components,
failed operations or failed status checks.

## Examples

```sh
mak4 1
mak4 -s
mak4 -t breeze
mak4 -t -s
mak4 -d trash-icon 0
mak4 -m 1
mak4 -m 0
mak4 -v -p -s
mak4 -f preferences -s
mak4 -b 1 Finder
mak4 -t --icons 1 Finder
mak4 -p size 64
mak4 -p opacity translucent
mak4 -p blur off
mak4 -p contrast 0.3 0.5 1.9
mak4 0
```

## See Also

- [Blur](Blur)
- [Dock](Dock)
- [Menu Ownership](Menu-Ownership)
- [Panel](Panel)
- [Research Index](Research-Index)
- [Runtime Failures](Runtime-Failures)
- [Terms](Terms)
- [Window Buttons](Window-Buttons)

## Caveats

The panel is experimental. `luajit` must be available on `PATH` for panel,
Dock and Finder runtime commands.

Some components require Accessibility permission or administrator access.
Runtime loading requires SIP disabled, `-arm64e_preview_abi` in `boot-args`,
and `DisableLibraryValidation` enabled in
`/Library/Preferences/com.apple.security.libraryvalidation.plist`.
AMFI stays enabled without an AMFI bypass boot argument; **mak4 0** does not
alter boot arguments or system preferences.

Regular applications receive the Global Menu runtime unless listed in
`MAK4_PANEL_EXCLUDE`.
