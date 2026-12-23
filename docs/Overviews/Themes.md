Plasma themes, icon themes, folder artwork and panel configuration.

## Description

**mkd** uses Oxygen as the default theme and can switch to any KDE Plasma
theme, icon theme or colour scheme without recompiling.
The repository carries no generated assets: on first run with no theme assets,
**mkd** installs `oxygen` into `~/.local/share/makde/`.
Theme switching exports SVG and colour assets into `~/.local/share/makde/assets/`
and writes `~/.config/makde/themes/NAME.json`.

`src/theme-switch.c` runs `tasks-export` for the Icon-Only Task Manager
frames and `tasks-export --tabbar` for the System Tray `widgets/tabbar.svg`
active-tab frames; see [Tray](Tray.md).
Cached exports are keyed by `CACHE_TAG` (`v6.8.4-20`).

**mkd -t** updates colour arrays in `~/.config/makde/config.json`, preserves non-colour
settings and reloads active modules.
Offline tests render their rasters into `build/assets/` instead.

## Plasma Themes

Switch to an installed Plasma theme or fetch one from KDE sources
(`invent.kde.org` and the KDE Store):

```sh
mkd -tl
mkd -t breeze
mkd -t https://store.kde.org/p/2111456
mkd -ts
```

When a requested name is missing locally, **mkd -t** installs an exact or
unique remote match automatically.
Ambiguous queries print close matches instead of guessing.

Pass a KDE Store or Pling product URL (`https://store.kde.org/p/<id>` or
`https://www.pling.com/p/<id>`) to install that package directly.
This supports Global Themes (auto-fetching missing companion components),
Plasma Desktop Themes, colour schemes, icon themes and Aurorae decorations.
Pass **-a** *COLOR* (`#RRGGBB`, `R,G,B`, or `none`) to override the colour
accent or **-d** *DECO* (decoration name or store URL) to select a window
decoration.
Pass **-n** to skip live reloads, or **-r** to force asset re-export.

## Icon Themes and Folder Artwork

Application and folder icons are toggled separately from the panel and persist
across restarts.
**mkd -ti 0** clears the themed IconServices entries so macOS
regenerates its stock icons; no copies of the original icons are kept.

```sh
mkd -ti 1
mkd -tis
mkd -ti 1 Finder
mkd -ti 0
```

`config/icons.tsv` maps macOS targets to KDE/freedesktop icon names using four
tab-separated columns (`KIND`, `TARGET`, `ICON`, `NOTE`).
Lines starting with `#` are comments.

- `place`: Targets `folder`, `host`, `type:UTI` or a directory path such as `/`.
  `place host auto` resolves the current Mac's hardware model UTI at runtime
  and selects `devices/computer-laptop` on laptops or `devices/computer` on
  desktops.

- `app`: Targets an application bundle path such as `/Applications/Safari.app`.

- `ICON`: Names `CATEGORY/NAME` inside the active icon theme, such as `places/folder`
  or `apps/konqueror`, or `auto` for `place host`.

To map extra apps or places without editing the shipped table, add entries
under `icons.places` and `icons.apps` in `~/.config/makde/config.json`.

## Panel and Menu Bar Configuration

Default JSON templates live in `config/panel.json` (the 48 pt full panel) and
`config/menubar.json` (native menu-bar styling for **mkd -m**).
Runtime edits are saved under `panel` and `menubar` in `~/.config/makde/config.json`.
See [Configuration](Configuration.md) for the complete `config.json` schema,
accepted values, defaults and CLI key mapping.
Adjust one or more common settings from the CLI without editing JSON by hand:

```sh
mkd -p size 48 opacity adaptive blur 15 noise 5 contrast 1 floating 1 location top
```

Key fields in `config/panel.json`:

- `location`: Panel edge (`top` or `bottom`, default `top`).

- `thickness`: Panel height in points (20 to 256, default `48`).

- `lengthMode`: Span mode (`fill`).

- `alignment`: Horizontal placement (`center`).

- `floating`: Enables floating panel geometry (`true` or `false`, default `true`).

- `opacityMode`: `adaptive`, `translucent` or `opaque`.

- `integrated`: Enables integrated Global Menu and System Tray hosting (`true` or `false`).

- `clock`: Enables the Digital Clock widget (`true` or `false`).

- `font`: Custom font family or PostScript name for the Global Menu and Digital Clock (default `""`, which uses Apple's native menu bar font).

- `useThemeFont`: Uses the active KDE theme's font when `font` is empty (`true` or `false`, default `false`). Falls back to Apple's native menu bar font if the theme font is not installed.

- `fontSize`: Menu and label size in points (default `14`).

- `text`, `selectionText`, `background`, `selection`: Normalized RGB colour arrays updated by **mkd -t**.

- `fullscreenReveal`: Reveals the panel on fullscreen spaces (`true` or `false`).

- `customViews`: Enables hosted custom status views (`true` or `false`).

- `dockTilePlugins`: Loads closed-app Dock tile plug-ins in an isolated helper process (`true` or `false`, default `true`).

Override paths with `MKD_THEME`, `MKD_ICON_THEME`, `MKD_COLOR_SCHEME`,
`MKD_CONFIG_DIR` or `MKD_MENU_CONFIG`.
See [Mkd](../Commands/Mkd.md) for the complete environment variable list.

## Files

- `config/panel.json`: Default full-panel configuration template.

- `config/menubar.json`: Default **mkd -m** menu-bar styling.

- `config/icons.tsv`: Tab-separated macOS-to-KDE/freedesktop icon mapping table for places and apps.

- `~/.config/makde/config.json`: Active theme, saved modules, panel and menu-bar
  settings, and optional `icons.places` / `icons.apps` mapping overrides.

- `~/.config/makde/themes/NAME.json`: Per-theme definitions.

- `~/.local/share/makde/`: Downloaded KDE packages (`kde/`), exported active
  `assets/` and per-theme `cache/`.

- `build/assets/`: Rasters rendered for offline tests.

## See Also

- [Mkd](../Commands/Mkd.md)
- [Configuration](Configuration.md)
- [Getting Started](Getting-Started.md)
- [Panel](Panel.md)
- [Window Buttons](Window-Buttons.md)
- [Blur](Blur.md)
