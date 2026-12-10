Plasma themes, icon themes, folder artwork and panel configuration.

## Description

**mak4** ships with Oxygen as the default theme and can switch to any KDE Plasma
theme, icon theme or colour scheme without recompiling.
Theme switching exports SVG and colour assets into `~/.local/share/mak4/assets/`,
updates colour arrays in `~/Library/Application Support/mak4/panel.json`,
preserves non-colour settings and reloads active modules.

## Plasma Themes

Switch to an installed Plasma theme or fetch one from KDE sources
(`invent.kde.org` and the KDE Store):

```sh
mak4 -t --list
mak4 -t breeze
mak4 -t -s
```

When a requested name is missing locally, **mak4 -t** installs an exact or
unique remote match automatically.
Ambiguous queries print close matches instead of guessing.
Pass **--accent** *COLOR* to override the colour accent or **--decoration** *DECO*
to select a window decoration.
Pass **--no-reload** to skip live reloads, or **--rebuild** to force asset
re-export.

## Icon Themes and Folder Artwork

Application and folder icons are toggled separately from the panel and persist
across restarts.
Original IconServices entries are backed up under `~/.local/share/mak4/backups/`
before any replacement runs.

```sh
mak4 -t --icons 1
mak4 -t --icons -s
mak4 -t --icons 1 Finder
mak4 -t --icons 0
```

Replace individual folder, drive or UTI icons without enabling the full icon
theme:

```sh
mak4 -t --folder set --for folder path/to/folder.png backup-dir
mak4 -t --folder -s backup-dir
mak4 -t --folder restore backup-dir
```

`themes/icons.tsv` maps macOS targets to KDE/freedesktop icon names using four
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
the optional user overlay at `~/Library/Application Support/mak4/icons.tsv`.

## Panel and Menu Bar Configuration

Default JSON templates live in `config/panel.json` (the 48 pt full panel) and
`config/menubar.json` (the 24 pt standalone top bar).
Runtime edits are saved to `~/Library/Application Support/mak4/panel.json`.
Adjust common settings from the CLI without editing JSON by hand:

```sh
mak4 -p size 48
mak4 -p opacity adaptive
mak4 -p blur 15
mak4 -p noise 5
mak4 -p contrast 1
mak4 -p floating 1
mak4 -p location top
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

- `text`, `selectionText`, `background`, `selection`: Normalized RGB colour arrays updated by **mak4 -t**.

- `fullscreenReveal`: Reveals the panel on fullscreen spaces (`true` or `false`).

- `customViews`: Enables hosted custom status views (`true` or `false`).

Override paths with `MAK4_THEME`, `MAK4_ICON_THEME`, `MAK4_COLOR_SCHEME`,
`MAK4_CONFIG_DIR` or `MAK4_MENU_CONFIG`.
See [Mak4](../Commands/Mak4.md) for the complete environment variable list.

## Files

- `config/panel.json`: Default full-panel configuration template.

- `config/menubar.json`: Default standalone 24 pt menu-bar configuration.

- `themes/icons.tsv`: Tab-separated macOS-to-KDE/freedesktop icon mapping table for places and apps.

- `~/Library/Application Support/mak4/icons.tsv`: Optional user icon mapping overlay loaded after the base table.

- `~/Library/Application Support/mak4/panel.json`: Active user panel settings.

- `~/.local/share/mak4/`: Installed KDE themes, icon themes, colour schemes, exported `assets/` and `backups/`.

## See Also

- [Mak4](../Commands/Mak4.md)
- [Getting Started](Getting-Started.md)
- [Panel](Panel.md)
- [Window Buttons](Window-Buttons.md)
- [Blur](Blur.md)
