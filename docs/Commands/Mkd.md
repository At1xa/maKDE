Turn a macOS desktop into KDE with the selected Plasma theme.

## Synopsis

**mkd** [**-v**] [**-h** [*CMD ...*]] *CMD* [*ARGS ...*]

## Description

**mkd** themes macOS with a KDE Plasma look: a KDE panel, Apple's menu bar
and Dock, Finder, window buttons and icons.
Oxygen is the default theme; the first run installs Oxygen into
`~/.local/share/makde/` when no theme assets exist.

Each module toggles independently with **1**, **0** or **-s** (default **-s**).
Short flags bundle together, such as **-ph**, **-pmdh**, **-pvs**, **-ti 1**,
**-pfb 1** or **-md 0**.
Multiple actions chain in one call, such as **mkd -p 0 -d 1 -m 1** or
**mkd 0 -ti 0**.
All actions are validated before any change runs.

Toggling **-p**, **-m**, **-d**, **-f** or **-b** updates the saved selection
in `~/.config/makde/config.json`.
`MKD_NO_PROFILE=1` and targeted **-b** app or PID calls skip saving.
The default selection is `panel`, `finder` and `window-buttons`.
Enabling **-p** stops **-m** and **-d**; enabling **-m** or **-d** requires
stopping **-p** first (**mkd -p 0**).

Icon theming (**-ti**) persists independently and is not changed by **mkd 1**
or **mkd 0**.
Finder preferences (**-f preferences**) also persist across **mkd 0** and
**mkd 1** according to `finder.preferences.enabled` in
`~/.config/makde/config.json`.
Those keys are only reverted when disabled in that file or via
**mkd -f preferences 0**.

## Options

- **-h** [*CMD ...*]: Help: print the command summary or usage for each named
  *CMD*, then exit.
  Bundled forms work too, such as **mkd -ph**, **mkd -pmdh** and **mkd -tih**.

- **-v**: Verbose: print phase timings, full logs for failed modules and extra
  diagnostics.
  Adds host, admitted UUID, install drift and saved-module lines to **-s**,
  and retirement counters plus active panel settings to **-p -s**.
  Also expands **-t -s** asset details and prints one entry per line for
  **-t -l**.
  Works before, inside or after *CMD*.

## Commands

### Desktop

- **1**: Start the saved module selection in `~/.config/makde/config.json`.

- **0**: Stop active modules and restore native macOS.
  Keeps the saved module selection; icons (**-ti**) and enabled Finder
  preferences (`finder.preferences.enabled`) persist unless explicitly
  disabled.

- **-s**: Status of modules and native surfaces: `OK` (active), `NATV`
  (native), `HALT` (stopped by the panel) or `FAIL` (error), with RSS and PIDs.
  **mkd -vs** (or **mkd -v -s**) adds host, admitted UUID, install and saved
  module lines.

### Panel

- **-p** [**1|0|-s**]: Panel: run the KDE panel in place of Apple's menu bar
  and Dock.
  **mkd -pvs** (or **mkd -p -v -s**) also prints native menu-bar retirement
  counters and all active panel settings.

- **-p** [**-n**] *KEY* [*VALUE*] [*KEY* [*VALUE*] ...]: Read or update one or
  more panel settings in `~/.config/makde/config.json`:
  - **size** [*POINTS*]: Panel thickness, 20 to 256 (default `48`).
  - **opacity** [**adaptive|translucent|opaque**]: Opacity mode (default `adaptive`).
  - **blur** [*STRENGTH*]: Blur strength, 0 to 15; 0 disables (default `15`).
  - **noise** [*STRENGTH*]: Blur noise, 0 to 14 (default `5`).
  - **contrast** [**1|0|reset** | *CONTRAST* *INTENSITY* *SATURATION*]: Background
    contrast, each number 0 to 10 (default `1`).
  - **floating** [**1|0**]: Floating panel (default `1`).
  - **location** [**top|bottom**]: Screen edge (default `top`).
  - **shadow** [**1|0**]: Panel drop shadow (default `1`).
  - **fullscreen-reveal** [**1|0**]: Reveal panel on fullscreen hover (default
    `1`).
  - **font** [*NAME*|""]: Custom panel font family (empty uses system font).
  - **font-size** [*POINTS*]: Font size, 8 to 36 (default `14`).
  - **theme-font** [**1|0**]: Use theme `kdeglobals` font (default `0`).
  - **tasks** [**1|0**]: Enable Icon-Only Task Manager (default `1`).
  - **tasks-spacing** [**0|1|2**]: Task icon spacing: small, normal, large
    (default `0`).
  - **tasks-badges** [**1|0**]: Show app notification badges (default `1`).
  - **tasks-tooltips** [**1|0**]: Show task hover tooltips (default `1`).
  - **tasks-current-desktop** [**1|0**]: Show only current-Space apps
    (default `0`).
  - **tasks-minimized** [**1|0**]: Show only minimized apps (default `0`).
  - **tasks-middle-click** [**none|newInstance|close|toggleMinimized**]:
    Task middle-click action (default `newInstance`).
  - **menu** [**1|0**]: Enable Global Menu (default `1`).
  - **menu-compact** [**1|0**]: Show Global Menu as one button (default `0`).
  - **tray** [**1|0**]: Enable System Tray (default `1`).
  - **tray-spacing** [**0|1|2**]: Tray icon spacing: small, normal, large
    (default `2`).
  - **tray-scale** [**1|0**]: Scale tray icons to panel thickness (default
    `0`).
  - **tray-reverse** [**1|0**]: Reverse tray icon order (default `0`).
  - **tray-show-all** [**1|0**]: Show all tray items, ignoring hidden list
    (default `0`).

  Omitting *VALUE* prints the current value of each named *KEY*.
  Updating settings saves once and reloads a running panel once unless **-n**
  is given (for example **mkd -pn size 64 blur 0**).

### Menu bar and Dock

- **-m** [**1|0|-s**]: Menu bar: apply the active theme to Apple's menu bar.
  Conflicts with **-p**; stop the panel with **mkd -p 0** first.

- **-m** [**-n**] *KEY* [*VALUE*] [*KEY* [*VALUE*] ...]: Read or update
  menu-bar settings in `~/.config/makde/config.json`.
  Keys are `size` (20..64), `opacity`, `blur`, `noise`, `contrast`,
  `floating`, `shadow`, `font`, `font-size` and `theme-font`.
  Omitting *VALUE* prints the current value.
  Updates save once and reload an active menu bar unless **-n** is given.

- **-d** [**1|0|-s**]: Dock: apply the active theme to Apple's Dock.
  Off while the panel runs.
- **-d background** **1|0|-s** [*DIR* | **default**]: Dock background from *DIR*
  (saved in `~/.config/makde/config.json`; `default` resets to active theme
  assets).
- **-d finder-icon** **1|0|-s** [*IMAGE* | **default**]: KDE logo on Finder's
  Dock tile (saved in `config.json`).
- **-d trash-icon** **1|0|-s** [*DIR* | **default**]: Empty and full Trash
  icons (saved in `config.json`).

### Finder and window buttons

- **-f** [**1|0|-s**]: Finder: toggle all Finder changes.
- **-f preferences** **1|0|-s**: Disable Finder animations, search the current
  folder, and disable `.DS_Store` on network and USB volumes.
  `finder.preferences.enabled` in `~/.config/makde/config.json` controls these
  keys persistently, so **mkd 0** leaves enabled keys intact.
  Setting `finder.preferences.enabled` to `false` or running **-f preferences
  0** deletes the keys and relaunches Finder.
- **-f folder-previews** **1|0|-s**: Picture previews on plain folder icons.
  Files on disk are not changed.

- **-b** [**1|0|-s**] [**-p** *PID* | *APP ...*]: Buttons: KDE close, minimize
  and maximize buttons in all eligible apps, or only in *APP* or *PID*.
  Lasts until logout.
  Targeted **-p** *PID* or *APP* calls do not update the saved module selection.

### Themes and icons

- **-t** [**-s** | **-l** | *NAME* | *URL*] [**-a** *COLOR*] [**-d** *DECO*] [**-n**] [**-r**]:
  Theme: show, list or switch the active KDE theme (default **-s**).
  Passing **-a**, **-d** or **-r** without *NAME* updates the active theme from
  `~/.config/makde/config.json` and reloads active modules unless **-n** is given.
  Theme definitions live in `~/.config/makde/themes/NAME.json` and downloaded
  packages and exported assets live in `~/.local/share/makde/`.
  A missing *NAME* installs from `invent.kde.org` or the KDE Store when one
  match exists.

  A KDE Store or Pling *URL* (`https://store.kde.org/p/<id>` or
  `https://www.pling.com/p/<id>`) fetches and applies that package directly.
  Supported packages include Global Themes, Plasma Desktop Themes, colour
  schemes, icon themes and Aurorae decorations.
  - **-s**: Show the active theme, its components and asset status.
  - **-l**: List configured theme definitions and discovered KDE packages.
  - **-a** *COLOR*: Override accent colour (`#RRGGBB`, `R,G,B`, or `none`).
  - **-d** *DECO*: Select an Aurorae window decoration by name or store URL.
  - **-n**: Skip reloading active modules after switching.
  - **-r**: Force re-exporting cached theme assets.

- **-t -i** [**1|0|-s**] [*NAME ...*]: Theme app and folder icons from the
  active KDE theme (also bundled as **-ti**).
  **1** applies themed icons; **0** clears the themed IconServices entries so
  macOS regenerates its stock icons.
  Both restart Dock and Finder.
  **-s** reports whether themed icons are applied.
  *NAME* limits targets to paths containing *NAME*.

## Environment

- `MKD_THEME`, `MKD_ICON_THEME`, `MKD_COLOR_SCHEME`, `MKD_LOOK_AND_FEEL`,
  `MKD_ACCENT_COLOR`: Override the Plasma theme, icon theme, colour scheme,
  look-and-feel package or accent colour.
- `MKD_DATA_DIR`: Theme packages and exported asset directory (default
  `$XDG_DATA_HOME/makde`, then `~/.local/share/makde`).
- `MKD_CONFIG_DIR`: Settings directory (default `$XDG_CONFIG_HOME/makde`, then
  `~/.config/makde`).
- `MKD_KDE_STORE_URL`: KDE Store base URL.
- `MKD_MENU_CONFIG`: Override JSON config path for the panel or menu bar.
- `MKD_PANEL_EXCLUDE`: Comma-separated bundle IDs that keep their own menus.
- `MKD_NO_PROFILE`: Set to `1` to prevent module toggles from updating
  `enabled` flags in `~/.config/makde/config.json`.
- `MKD_THEME_NO_AUTO`: Set to `1` to skip installing `oxygen` on first run.
- `MKD_THEME_NO_RELOAD`: Set to `1` to skip live reloads after theme switches.
- `MKD_VERBOSE`: Set to `1` (equivalent to **-v**).
- `MKD_TIMING`: Set to `1` to print phase timings.
- `NO_COLOR`: Disable colour in status output.

## Files

- `~/.config/makde/config.json`: Active `theme` and per-module `enabled` flags
  (`panel`, `menubar`, `dock`, `finder`, `windowButtons`, `icons`).
  Also holds all `panel` and `menubar` settings (with `#RRGGBB` hex colors)
  and `icons` overrides (`places`, `apps`).
- `~/.config/makde/themes/NAME.json`: Per-theme definitions (one JSON file per
  configured or installed theme).
- `~/.local/share/makde/`: Installed theme packages, exported `assets/` and
  per-theme `cache/`.

## Exit Status

- `0`: Success (including `OK`, `NATV` and `HALT` status checks).
- `1`: Runtime, module, network or I/O failure.
- `2`: Invalid CLI flag, unknown option or invalid argument.

## Examples

Start, inspect and stop:

```sh
mkd 1
mkd -s
mkd -vs
mkd 0
```

Bundle flags and chain actions:

```sh
mkd -ph
mkd -pmdh
mkd -pvs
mkd -p 0 -m 1 -d 1
mkd -md 0
mkd 0 -ti 0
```

Switch themes, tune multiple panel settings in one reload, and theme icons:

```sh
mkd -tl
mkd -t breeze -a '#3daee9'
mkd -t https://store.kde.org/p/2111456
mkd -p size 64 blur 0 location bottom
mkd -ti 1
```

Use single modules or test without changing saved modules:

```sh
mkd -d trash-icon 0
mkd -b 1 Finder
mkd -b 1 -p 1234
MKD_NO_PROFILE=1 mkd -f 1
```

## See Also

- [Getting Started](../Overviews/Getting-Started.md)
- [Panel](../Overviews/Panel.md)
- [Dock](../Overviews/Dock.md)
- [Themes](../Overviews/Themes.md)
- [Window Buttons](../Overviews/Window-Buttons.md)

## Caveats

System-process modules require SIP disabled, `-arm64e_preview_abi` in
`boot-args`, and Library Validation disabled.
Hooks are fail-closed and verify running Apple image Mach-O UUIDs before
patching.
Some modules need Accessibility permission or an administrator password.
Window buttons (**-b**) and injected runtimes last until logout.
Finder preferences (**-f preferences**) and icon theming (**-ti**) persist
across restarts until turned off.
