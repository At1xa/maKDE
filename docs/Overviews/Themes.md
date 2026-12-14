Plasma themes, icon themes, folder artwork and panel configuration.

## Description

**mkd** uses Oxygen as the default theme and can switch to any KDE Plasma
theme, icon theme or colour scheme without recompiling.
The repository carries no generated assets: on first run with no theme assets,
**mkd** installs `oxygen` into `~/.local/share/makde/`.
Theme switching exports SVG and colour assets into `~/.local/share/makde/assets/`,
updates colour arrays in `~/.config/makde/panel.json`,
preserves non-colour settings and reloads active modules.
Offline tests render their rasters into `build/assets/` instead.

## Plasma Themes

Switch to an installed Plasma theme or fetch one from KDE sources
(`invent.kde.org` and the KDE Store):

```sh
mkd -t --list
mkd -t breeze
mkd -t -s
```

When a requested name is missing locally, **mkd -t** installs an exact or
unique remote match automatically.
Ambiguous queries print close matches instead of guessing.
Pass **--accent** *COLOR* to override the colour accent or **--decoration** *DECO*
to select a window decoration.
Pass **--no-reload** to skip live reloads, or **--rebuild** to force asset
re-export.

## Icon Themes and Folder Artwork

Application and folder icons are toggled separately from the panel and persist
across restarts.
**mkd -t --icons 0** clears the themed IconServices entries so macOS
regenerates its stock icons; no copies of the original icons are kept.

```sh
mkd -t --icons 1
mkd -t --icons -s
mkd -t --icons 1 Finder
mkd -t --icons 0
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

To map extra apps or places without editing the shipped table, add rows to
the optional user overlay at `~/.config/makde/icons.tsv`.

## Panel and Menu Bar Configuration

Default JSON templates live in `config/panel.json` (the 48 pt full panel) and
`config/menubar.json` (native menu-bar styling for **mkd -m**).
Runtime edits are saved to `~/.config/makde/panel.json`.
Adjust common settings from the CLI without editing JSON by hand:

```sh
mkd -p size 48
mkd -p opacity adaptive
mkd -p blur 15
mkd -p noise 5
mkd -p contrast 1
mkd -p floating 1
mkd -p location top
```

Key fields in `config/panel.json`:

- `location`: Panel edge (`top` or `bottom`, default `top`).

- `thickness`: Panel height in points (20 to 256, default `48`).

- `lengthMode`: Span mode (`fill`).

- `alignment`: Horizontal placement (`center`).

- `floating`: Enables floating panel geometry (`true` or `false`, default `true`).

- `opacityMode`: `adaptive`, `translucent` or `opaque`.

- `integrated`: Enables integrated Global Menu and tray hosting (`true` or `false`).

- `clock`: Enables the built-in panel clock (`true` or `false`).

- `fontSize`: Menu and label size in points (default `14`).

- `text`, `selectionText`, `background`, `selection`: Normalized RGB colour arrays updated by **mkd -t**.

- `fullscreenReveal`: Reveals the panel on fullscreen spaces (`true` or `false`).

- `customViews`: Enables hosted custom status views (`true` or `false`).

Override paths with `MKD_THEME`, `MKD_ICON_THEME`, `MKD_COLOR_SCHEME`,
`MKD_CONFIG_DIR` or `MKD_MENU_CONFIG`.
See [Mkd](../Commands/Mkd.md) for the complete environment variable list.

## Files

- `config/panel.json`: Default full-panel configuration template.

- `config/menubar.json`: Default **mkd -m** menu-bar styling.

- `config/icons.tsv`: Tab-separated macOS-to-KDE/freedesktop icon mapping table for places and apps.

- `~/.config/makde/icons.tsv`: Optional user icon mapping overlay loaded after the base table.

- `~/.config/makde/panel.json`: Active user panel settings.

- `~/.local/share/makde/`: Installed KDE themes, icon themes, colour schemes and exported `assets/`.

- `build/assets/`: Rasters rendered for offline tests.

## See Also

- [Mkd](../Commands/Mkd.md)
- [Getting Started](Getting-Started.md)
- [Panel](Panel.md)
- [Window Buttons](Window-Buttons.md)
- [Blur](Blur.md)
