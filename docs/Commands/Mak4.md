Turn a macOS desktop into KDE with the selected Plasma theme.

## Synopsis

**mak4** [**-v**] [**-h** [*opt*]] *command* [*args*]

## Description

**mak4** themes macOS with a KDE Plasma look: a KDE panel, Apple's menu bar
and Dock, Finder, window buttons and icons.
Oxygen is the default theme; the first run installs Oxygen when no theme assets exist.
Each module toggles independently with **1**, **0** or **-s** (default **-s**).

## Options

- **-h** [*opt*]: Help: print the command summary, or usage for *opt*, then
  exit.

- **-v**: Verbose: print timings, diagnostics and full logs.
  Works before or after *command*.

## Commands

### Desktop

- **1**: Start the saved module selection in `~/.config/mak4/modules`.

- **0**: Stop active modules and restore native macOS.
  The saved selection stays.

- **-s**: Status of modules and native surfaces: `OK` (active), `NATV`
  (native), `HALT` (stopped by the panel) or `FAIL` (error), with RSS and PIDs.
  **mak4 -v -s** adds host, admitted UUID and install lines.

### Panel, menu bar and Dock

- **-p** [**1|0|-s**]: Panel: run the KDE panel in place of Apple's menu bar
  and Dock.

- **-p size** [*POINTS*]: Panel thickness, 20 to 256 (default 48).
- **-p opacity** [**adaptive|translucent|opaque**]: Opacity mode (default `adaptive`).
- **-p blur** [*STRENGTH*]: Blur strength, 0 to 15; 0 disables (default 15).
- **-p noise** [*STRENGTH*]: Blur noise, 0 to 14 (default 5).
- **-p contrast** [**1|0|reset** | *CONTRAST* *INTENSITY* *SATURATION*]: Background contrast, each 0 to 10.
- **-p floating** [**1|0**]: Floating panel (default `1`).
- **-p location** [**top|bottom**]: Screen edge (default `top`).

  Without a value, each setting prints its current value.
  A change reloads a running panel.

- **-m** [**1|0|-s**]: Menu bar: apply the theme to Apple's menu bar.
  Off while the panel runs.

- **-d** [**1|0|-s**]: Dock: apply the theme to Apple's Dock.
  Off while the panel runs.
- **-d background** **1|0|-s** [*DIR*]: Dock background from *DIR* (default `~/.local/share/mak4/assets/panel`).
- **-d finder-icon** **1|0|-s** [*IMAGE*]: KDE logo on Finder's Dock tile.
- **-d trash-icon** **1|0|-s** [*DIR*]: Empty and full Trash icons.

### Finder and window buttons

- **-f** [**1|0|-s**]: Finder: toggle all Finder changes.
- **-f preferences** **1|0|-s**: No animations, search the current folder, no
  `.DS_Store` on network and USB volumes.
  **0** restores the previous values saved in `~/.config/mak4/finder-preferences`;
  both relaunch Finder.
- **-f folder-previews** **1|0|-s**: Picture previews on plain folder icons.
  Files on disk are not changed.

- **-b** [**1|0|-s**] [**--pid** *PID* | *APP ...*]: Buttons: KDE close,
  minimize and maximize buttons in all eligible apps, or only in *APP* or
  *PID*.
  Lasts until logout.

### Themes and icons

- **-t** [**-s** | **--list** | *NAME*] [**--accent** *COLOR*] [**--decoration** *DECO*] [**--no-reload**] [**--rebuild**]: Theme: show, list or switch the
  theme (default **-s**).
  A missing *NAME* installs from `invent.kde.org` or the KDE Store when one
  match exists.
  Switching reloads active modules unless **--no-reload** is given;
  **--rebuild** re-exports all assets.

- **-t --icons** [**1|0|-s**] [*NAME ...*]: Theme app and folder icons.
  **1** applies themed icons; **0** clears the themed IconServices entries so
  macOS regenerates its stock icons. Both restart Dock and Finder.
  **-s** reports whether themed icons are applied.
  *NAME* limits targets to paths containing *NAME*.

## Environment

- `MAK4_THEME`, `MAK4_ICON_THEME`, `MAK4_COLOR_SCHEME`, `MAK4_LOOK_AND_FEEL`: Override the Plasma theme, icon theme, colour scheme or look-and-feel package.
- `MAK4_DATA_DIR`: Theme and asset directory (default `$XDG_DATA_HOME/mak4`, then `~/.local/share/mak4`).
- `MAK4_CONFIG_DIR`: Settings directory (default `$XDG_CONFIG_HOME/mak4`, then `~/.config/mak4`).
- `MAK4_KDE_STORE_URL`: KDE Store base URL.
- `MAK4_MENU_CONFIG`: JSON config for the panel or menu bar.
- `MAK4_PANEL_EXCLUDE`: Comma-separated bundle IDs that keep their own menus.
- `MAK4_TIMING`: Set to `1` to print timings.
- `NO_COLOR`: Disable colour in status output.

## Files

- `~/.config/mak4/modules`: Saved module selection for **mak4 1**.
- `~/.config/mak4/panel.json`: Panel settings.
- `~/.config/mak4/icons.tsv`: Optional icon mapping overlay.
- `~/.config/mak4/finder-preferences`: Finder values saved by **-f preferences 1**.
- `~/.local/share/mak4/`: KDE themes, icon themes, colour schemes and exported `assets/`.

## Examples

Start, inspect and stop:

```sh
mak4 1
mak4 -s
mak4 0
```

Switch theme and tune the panel:

```sh
mak4 -t breeze
mak4 -p size 64
mak4 -p blur 0
mak4 -p location bottom
```

Use single modules:

```sh
mak4 -m 1
mak4 -d trash-icon 0
mak4 -b 1 Finder
mak4 -t --icons 1 Finder
```

## See Also

- [Getting Started](../Overviews/Getting-Started.md)
- [Panel](../Overviews/Panel.md)
- [Dock](../Overviews/Dock.md)
- [Themes](../Overviews/Themes.md)
- [Window Buttons](../Overviews/Window-Buttons.md)

## Caveats

Some modules need Accessibility permission or an administrator password.
