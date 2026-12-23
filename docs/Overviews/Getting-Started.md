Build, test and navigate mkd.

## Description

**mkd** replaces the macOS menu bar and Dock task strip with a KDE Plasma
panel while keeping WindowServer, Cocoa, Dock services and Mission Control
running.
See [Mkd](../Commands/Mkd.md) for supported macOS builds, commands and options.

## Core Ideas

- **Modules and toggles**: Each desktop surface toggles independently.
  Run **mkd 1** to start the desktop modules, **mkd -s** to inspect live
  state, and **mkd 0** to restore native macOS surfaces.
  See [Mkd](../Commands/Mkd.md).

- **Panel host and runtimes**: One host process draws a KDE panel on each
  Space.
  Small runtimes loaded into WindowServer, Dock, Finder and regular
  applications retire native bars and forward menus, tray items and window
  buttons to the panel.
  See [Panel](Panel.md) and [Implementation](Implementation.md).

- **Admission and retirement**: Every private hook checks the running Apple
  image UUID, method encodings and instruction bytes before changing native
  code.
  Retirement stops native production instead of hiding Apple's windows behind
  the panel.
  See [Menu Ownership](Menu-Ownership.md) and [Terms](Terms.md).

- **Themes and configuration**: Oxygen is the default theme, installed into `~/.local/share/makde/` on first run.
  **mkd -t** switches Plasma themes, icon themes and colour schemes without
  recompiling, writes theme definitions to `~/.config/makde/themes/`, and
  updates `~/.config/makde/config.json`.
  See [Configuration](Configuration.md), [Themes](Themes.md) and
  [Mkd](../Commands/Mkd.md).

- **Offline core and exporters**: Pure-C layout, hashing and icon models build
  and test on stock macOS with SIP enabled.
  Asset exporters run directly without loading any injected runtime.
  See [Tests](../Tools/Tests.md).

## Use Cases

- **Saved desktop**: Run **mkd 1** to start the modules saved in
  `~/.config/makde/config.json`.
  Run **mkd 0** to stop active modules and restore native macOS; the selection stays.

- **Single-surface toggles**: Enable individual modules with `-p`, `-m`, `-d`,
  `-b`, `-f` or `-ti`.
  Each surface runs independently without forcing every system hook on.

- **Offline asset export and testing**: Run `make test` or invoke
  exporters such as **panel-export**, **tasks-export**, **buttons-export** and
  **icon-export** without changing live state.

## Build and Test Safely

Run the own-process test suite to verify builds and contracts without touching
the live desktop or installing binaries:

```sh
make test
```

Inspect the live desktop without changing state:

```sh
mkd -s
```

Start the desktop modules or restore native macOS surfaces:

```sh
mkd 1
mkd 0
```

## Where to Go Next

- **Run commands, edit `config.json` or switch themes**:
  [Mkd](../Commands/Mkd.md), [Configuration](Configuration.md) and
  [Themes](Themes.md).

- **Read the codebase map and file ownership**: [Implementation](Implementation.md).

- **Understand the panel host, spaces and animation**: [Panel](Panel.md) and [Spaces](Spaces.md).

- **Understand the system tray and status-item retirement**: [Tray](Tray.md) and [Status Items](Status-Items.md).

- **Understand Dock retirement and service handoff**: [Dock](Dock.md).

- **Tune or debug KWin Kawase backdrop blur**: [Blur](Blur.md).

- **Theme Oxygen window buttons**: [Window Buttons](Window-Buttons.md).

- **Run own-process and live test suites**: [Tests](../Tools/Tests.md).

- **Read native Apple contracts and WindowServer patches**: [Research](Research.md), [Menu Outputs](../Internals/Menu-Outputs.md) and [Status Lifecycle](../Internals/Status-Lifecycle.md).

- **Look up manual terminology**: [Terms](Terms.md).

## See Also

- [Configuration](Configuration.md)
- [Implementation](Implementation.md)
- [Mkd](../Commands/Mkd.md)
- [Research Index](Research-Index.md)
- [Terms](Terms.md)
- [Tests](../Tools/Tests.md)
- [Themes](Themes.md)
