JSON configuration format, options, defaults and reload rules.

## Syntax

**mkd** stores user settings in `config.json` and theme definitions in
`themes/NAME.json`.
Colour fields accept `"#RRGGBB"` strings or `[r, g, b]` arrays with channels
from `0` to `1`.
`mkd_config_save()` writes atomically, normalizes colours to `"#RRGGBB"`, fills
omitted defaults and preserves extra keys.

**mkd -p** *KEY* *VALUE* and **mkd -m** *KEY* *VALUE* validate, save once and
reload active surfaces unless **-n** is passed.
Hand-edited JSON applies on the next **mkd -p 1** or **mkd -m 1**.

## Location

Lookup order:

1. `$MKD_MENU_CONFIG` (standalone `panel` or `menubar` JSON file)
2. `$MKD_CONFIG_DIR/config.json`
3. `$XDG_CONFIG_HOME/makde/config.json`
4. `~/.config/makde/config.json`

`mkd_config_resolve_section()` merges `panel` and `menubar` onto
`config/panel.json` and `config/menubar.json`.
Theme definitions live beside `config.json` in `themes/NAME.json`.

## Root

Top-level keys of `config.json`:

- `"theme": "<string>"` — Active theme matching `themes/NAME.json` (updated by
  **mkd -t**).
  Default: `"oxygen"`.

The six module objects are `panel`, `menubar`, `dock`, `finder`,
`windowButtons` and `icons`.

## Panel

Controls the replacement KDE panel (**mkd -p**).
`mkd_surface_validate()` rejects removed legacy keys `edge`, `height`, `x`,
`y`, `width` and `panelStyle`.

### Geometry

- `"enabled": true | false` — Start panel on **mkd 1** (**mkd -p 1|0**).
  Default: `true`.
- `"location": "top" | "bottom"` — Screen edge (**mkd -p location**).
  - `"top"`: reserves top work area; opens popups downward.
  - `"bottom"`: reserves bottom work area; opens popups upward; enables
    bottom-edge hover reveal.
  Default: `"top"`.
- `"thickness": <integer>` — Height in points (**mkd -p size**).
  CLI `20..256`; JSON `>= 0`, clamped between `20` and half screen height.
  Default: `48`.
- `"floating": true | false` — Floating pose (**mkd -p floating**).
  - `true`: 8 pt margin; docks flush when covered.
  - `false`: permanently docked flush, zero margin.
  Default: `true`.
- `"lengthMode": "fill" | "fit" | "custom"` — Horizontal span mode.
  - `"fill"`: full screen width; ignores `alignment`, `offset`, `minLength` and
    `maxLength`.
  - `"fit"`: fits widgets between `thickness` and screen width.
  - `"custom"`: clamps widgets between `minLength` and `maxLength` within
    `screen width - offset`.
  Default: `"fill"`.
- `"alignment": "left" | "center" | "right"` — Placement for `"fit"` and
  `"custom"`.
  - `"left"`: left edge plus `offset`.
  - `"center"`: centered; ignores `offset`.
  - `"right"`: right edge minus `offset`.
  Default: `"center"`.
- `"offset": <number>` — Edge shift in points (`>= 0`) for `"custom"` with
  `"left"` or `"right"` alignment.
  Default: `0`.
- `"minLength": <number>` — Minimum width (`>= 0`, floor `10` pt) for
  `"custom"`; `0` uses screen width.
  Default: `0`.
- `"maxLength": <number>` — Maximum width (`>= 0`, cap `screen width - offset`)
  for `"custom"`; `0` uses screen width.
  Default: `0`.
- `"fullscreenReveal": true | false` — Reveal on fullscreen edge hover (**mkd
  -p fullscreen-reveal**).
  Default: `true`.

Example:

```json
"panel": {
  "location": "bottom",
  "thickness": 44,
  "floating": false,
  "lengthMode": "custom",
  "alignment": "center",
  "minLength": 600,
  "maxLength": 1200
}
```

### Backdrop

- `"opacityMode": "adaptive" | "translucent" | "opaque"` — Backdrop policy
  (**mkd -p opacity**).
  - `"adaptive"`: translucent with blur until covered, then opaque.
  - `"translucent"`: always translucent with blur.
  - `"opaque"`: always solid without blur.
  Default: `"adaptive"`.
- `"blurStrength": <integer>` — Kawase blur `0..15`; `0` disables (**mkd -p
  blur**).
  Default: `15`.
- `"noiseStrength": <integer>` — Blur noise `0..14`; `0` halves HiDPI capture
  scale (**mkd -p noise**).
  Default: `5`.
- `"saturation": <number>` — Blur saturation `100..500` when
  `backgroundContrast` is `false` and contrast overrides are `null`.
  Default: unset.
- `"backgroundContrast": true | false` — KWin contrast pass (**mkd -p contrast
  1|0**).
  Default: `true`.
- `"contrast": <number> | null` — Contrast `0..10` (**mkd -p contrast** *C* *I*
  *S*); `null` uses `plasmarc` or `0.45` dark and `0.3` light.
  Default: `null`.
- `"intensity": <number> | null` — Intensity `0..10` (**mkd -p contrast** *C*
  *I* *S*); `null` uses `plasmarc` or `0.6` dark and `1.4` light.
  Default: `null`.
- `"contrastSaturation": <number> | null` — Contrast saturation `0..10` (**mkd
  -p contrast** *C* *I* *S*); `null` uses `plasmarc` or `1.7`.
  Default: `null`.
- `"shadow": true | false` — Plasma drop shadow (**mkd -p shadow**).
  Default: `true`.

**mkd -p contrast reset** enables `backgroundContrast` and clears `contrast`,
`intensity` and `contrastSaturation` to `null`.

Example:

```json
"panel": {
  "opacityMode": "adaptive",
  "blurStrength": 12,
  "noiseStrength": 0,
  "backgroundContrast": true,
  "contrast": 0.45,
  "intensity": 0.6,
  "contrastSaturation": 1.7
}
```

### Typography and Features

- `"font": "<string>"` — Font family or PostScript name for Global Menu and
  Digital Clock (**mkd -p font**); `""` or CLI `default` uses Apple's menu bar
  font.
  Default: `""`.
- `"useThemeFont": true | false` — Uses the theme's `kdeglobals` font when
  `font` is empty (**mkd -p theme-font**).
  Default: `false`.
- `"fontSize": <integer>` — Menu and clock text size `8..32` pt (**mkd -p
  font-size**).
  Default: `14`.
- `"clock": true | false` — Shows the KDE Digital Clock widget.
  Default: `false`.
- `"customViews": true | false` — Hosts third-party custom status-item views in
  the System Tray.
  Default: `true`.
- `"dockTilePlugins": true | false` — Runs closed-app `NSDockTilePlugIn`
  helpers in an isolated process.
  Default: `true`.

### Colors

**mkd -t** updates these four keys while preserving all other `panel` settings:

- `"background": "#RRGGBB" | [r, g, b]` — Panel surface colour.
  Default: `"#292e33"`.
- `"text": "#RRGGBB" | [r, g, b]` — Menu and label text colour.
  Default: `"#e6e7e8"`.
- `"selection": "#RRGGBB" | [r, g, b]` — Active item highlight colour.
  Default: `"#386699"`.
- `"selectionText": "#RRGGBB" | [r, g, b]` — Highlighted text colour.
  Default: `"#e6e7e8"`.

### panel.taskManager

- `"enabled": true | false` — Shows the Icon-Only Task Manager (**mkd -p
  tasks**).
  Default: `true`.
- `"iconSpacing": 0 | 1 | 2` — Extra gap between task buttons (**mkd -p
  tasks-spacing**): `0` = 0 pt, `1` = 4 pt, `2` = 8 pt.
  Default: `0`.
- `"showBadges": true | false` — Draws Dock notification badges (**mkd -p
  tasks-badges**).
  Default: `true`.
- `"showToolTips": true | false` — Shows hover tooltips (**mkd -p
  tasks-tooltips**).
  Default: `true`.
- `"showOnlyCurrentDesktop": true | false` — Lists only apps on the active
  Space (**mkd -p tasks-current-desktop**).
  Default: `false`.
- `"showOnlyMinimized": true | false` — Lists only minimized apps (**mkd -p
  tasks-minimized**).
  Default: `false`.
- `"middleClickAction": "none" | "newInstance" | "close" | "toggleMinimized"`
  — Task button middle-click (**mkd -p tasks-middle-click**).
  - `"none"`: ignore click.
  - `"newInstance"`: open a new window.
  - `"close"`: close the app window.
  - `"toggleMinimized"`: minimize or restore windows.
  Default: `"newInstance"`.

Example:

```json
"taskManager": {
  "enabled": true,
  "iconSpacing": 1,
  "middleClickAction": "close"
}
```

### panel.globalMenu

- `"enabled": true | false` — Shows the Global Menu (**mkd -p menu**).
  Default: `true`.
- `"compactView": true | false` — Collapses the menu bar into one button
  (**mkd -p menu-compact**).
  Default: `false`.

### panel.systemTray

- `"enabled": true | false` — Shows the System Tray (**mkd -p tray**).
  Default: `true`.
- `"iconSpacing": 0 | 1 | 2` — Grid cell spacing (**mkd -p tray-spacing**);
  cell width is `22 + 4 * iconSpacing` pt (`22`, `26` or `30` pt).
  Default: `2`.
- `"scaleIconsToFit": true | false` — Scales tray icons to panel thickness
  (**mkd -p tray-scale**).
  Default: `false`.
- `"reverseIconOrder": true | false` — Reverses non-expander tray order (**mkd
  -p tray-reverse**).
  Default: `false`.
- `"showAllItems": true | false` — Shows every item, ignoring `hiddenItems`
  (**mkd -p tray-show-all**).
  Default: `false`.
- `"hiddenItems": ["<string>", ...]` — Case-insensitive list of tray items to
  hide (never hides the Control Center expander).
  Matches `applet` ID, `autosaveName` or `axLabel`.
  Default: `[]`.
- `"shownItems": ["<string>", ...]` — Case-insensitive list of tray items
  protected from overflow eviction; matches the same fields as `hiddenItems`.
  Default: `[]`.

Built-in `applet` IDs for `hiddenItems` and `shownItems`:

```text
Hardware: wifi, bluetooth, battery, energymode, sound, hearing, display,
          keyboard, keyboardbrightness, airdrop, screenmirroring, audiovideo,
          facetime, vpn, ppp, wwan, eject
Services: focus, spotlight, siri, weather, timer, userswitcher, stagemanager,
          nowplaying, timemachine, passwords, accessibility, voicecontrol,
          musicrecognition, shortcuts, scriptmenu, darkmode, nightshift,
          truetone, screenshot, lockscreen, sleep, screensaver, ringlight
```

Example:

```json
"systemTray": {
  "enabled": true,
  "iconSpacing": 2,
  "hiddenItems": ["siri", "spotlight"],
  "shownItems": ["wifi", "battery", "sound"]
}
```

## Menubar

Controls native menu-bar styling (**mkd -m**; mutually exclusive with `panel`):

- `"enabled": true | false` — Start menu-bar styling on **mkd 1**.
  Default: `false`.
- `"thickness": <integer>` — Menu-bar height `20..64` pt (**mkd -m size**).
  Default: `24`.
- `"floating": true | false` — Floating pill menu bar (**mkd -m floating**).
  Default: `false`.
- `"opacityMode": "adaptive" | "translucent" | "opaque"` — Maps to opacity
  `0.85`, `0.70` or `1.0` (**mkd -m opacity**).
  Default: `"adaptive"`.
- `"blurStrength": <integer>` — Kawase blur `0..15`; `0` disables (**mkd -m
  blur**).
  Default: `15`.
- `"noiseStrength": <integer>` — Blur noise `0..14` (**mkd -m noise**).
  Default: `5`.
- `"backgroundContrast": true | false` — Contrast pass toggle (**mkd -m
  contrast 1|0**).
  Default: `true`.
- `"contrast": <number> | null` — Contrast factor `0..10` (**mkd -m contrast**
  *C* *I* *S*).
  Default: `null`.
- `"intensity": <number> | null` — Intensity factor `0..10` (**mkd -m
  contrast** *C* *I* *S*).
  Default: `null`.
- `"contrastSaturation": <number> | null` — Contrast saturation `0..10` (**mkd
  -m contrast** *C* *I* *S*).
  Default: `null`.
- `"font": "<string>"` — Font family or PostScript name (**mkd -m font**).
  Default: `""`.
- `"useThemeFont": true | false` — Use theme font when `font` is empty (**mkd
  -m theme-font**).
  Default: `false`.
- `"fontSize": <integer>` — Menu-bar text size `8..32` pt (**mkd -m
  font-size**).
  Default: `14`.
- `"background": "#RRGGBB" | [r, g, b]` — Fill colour.
  Default: `"#292e33"`.
- `"text": "#RRGGBB" | [r, g, b]` — Text colour.
  Default: `"#f2f2f2"`.
- `"selection": "#RRGGBB" | [r, g, b]` — Highlight colour.
  Default: `"#386699"`.

`src/mkd-style.c` also honours optional `"border"` (colour), `"radius"`
(`0..32`), `"opacity"` (`0..1`) and `"saturation"` (`100..500`) keys.

## Dock

Controls native Dock theming (**mkd -d**; mutually exclusive with `panel`).
Holds three part objects: `background`, `finderIcon` and `trashIcon`.

- `"enabled": true | false` — Start that Dock part on **mkd 1**.
  Default: `false`.
- `"path": "<string>"` — Optional custom asset directory or image saved by
  **mkd -d** *PART* **1** *PATH* (clear with `default`).
  Default: omitted.

Example:

```json
"dock": {
  "background": { "enabled": true, "path": "/path/to/dock-assets" },
  "finderIcon": { "enabled": true },
  "trashIcon": { "enabled": false }
}
```

## Finder and Window Buttons

- `"finder.preferences.enabled": true | false` — Dolphin-style Finder defaults
  (**mkd -f preferences**); enabled keys persist across **mkd 0** until `false`
  or **mkd -f preferences 0**.
  Default: `true`.
- `"finder.folderPreviews.enabled": true | false` — Live folder previews on
  **mkd 1** (**mkd -f folder-previews**).
  Default: `true`.
- `"windowButtons.enabled": true | false` — KDE window buttons on **mkd 1**
  (**mkd -b**).
  Default: `true`.

## Icons

Controls persistent icon theming (**mkd -ti**).

- `"enabled": true | false` — Updated by **mkd -ti 1** and **mkd -ti 0**;
  unchanged by **mkd 1** or **mkd 0**.
  Default: `false`.
- `"places": { "<target>": "<category/icon>" }` — Extra place overrides layered
  over `config/icons.tsv` (`"folder"`, `"host"`, `"type:UTI"` or directory
  path).
  Default: `{}`.
- `"apps": { "<bundle-path>": "<category/icon>" }` — Extra app overrides
  layered over `config/icons.tsv` (bundle path such as
  `"/Applications/Safari.app"`).
  Default: `{}`.

Example:

```json
"icons": {
  "enabled": true,
  "places": { "/Users/alice/Projects": "places/folder-development" },
  "apps": { "/Applications/Safari.app": "apps/internet-web-browser" }
}
```

## Theme Definitions

**mkd -t** writes `~/.config/makde/themes/NAME.json` with these string fields:

- `"name": "<string>"` — Theme name matching the filename slug.
- `"lookAndFeel": "<string>"` — Look-and-Feel ID, or `""` for standalone themes
  and colour schemes.
- `"plasmaTheme": "<string>"` — Plasma Desktop Theme name.
- `"colorScheme": "<string>"` — KDE colour scheme name.
- `"colorFile": "<string>"` — Resolved `.colors` or desktop-theme `colors`
  path.
- `"iconTheme": "<string>"` — Icon theme name.
- `"decoration": "<string>"` — Aurorae decoration path, or `""` for built-in
  buttons.
- `"accent": "<string>"` — Saved `"#rrggbb"` accent override, or `""`.
- `"font": "<string>"` — Optional font family from `contents/defaults`.

Example:

```json
{
  "name": "oxygen",
  "lookAndFeel": "org.kde.oxygen",
  "plasmaTheme": "oxygen",
  "colorScheme": "OxygenDark",
  "colorFile": "/Users/alice/.local/share/makde/kde/color-schemes/OxygenDark.colors",
  "iconTheme": "oxygen",
  "decoration": "",
  "accent": ""
}
```

## See Also

- [Mkd](../Commands/Mkd.md)
- [Themes](Themes.md)
- [Panel](Panel.md)
- [Tray](Tray.md)
- [Blur](Blur.md)
- [Dock](Dock.md)
