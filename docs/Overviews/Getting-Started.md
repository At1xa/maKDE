Build, test and navigate mak4.

## Description

**mak4** replaces the macOS menu bar and Dock task strip with a KDE Plasma
panel while keeping WindowServer, Cocoa, Dock services and Mission Control
running.
See [Mak4](../Commands/Mak4.md) for supported macOS builds, commands and options.

## Core Ideas

- **Modules and toggles**: Each desktop surface toggles independently.
  Run **mak4 1** to start the desktop modules, **mak4 -s** to inspect live
  state, and **mak4 0** to restore native macOS surfaces.
  See [Mak4](../Commands/Mak4.md).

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

- **Themes and configuration**: Oxygen is the bundled default theme.
  **mak4 -t** switches Plasma themes, icon themes and colour schemes without
  recompiling, and updates `~/Library/Application Support/mak4/panel.json`.
  See [Themes](Themes.md) and [Mak4](../Commands/Mak4.md).

- **Offline core and exporters**: Pure-C layout, hashing and icon models build
  and test on stock macOS with SIP enabled.
  Asset exporters run directly without loading any injected runtime.
  See [Tests](../Tools/Tests.md).

## Use Cases

- **Full KDE desktop**: Run **mak4 1** to enable the Plasma panel, native menu
  bar and Dock strip retirement, KDE window buttons and Finder folder previews.
  Run **mak4 0** to restore native macOS surfaces.

- **Single-surface toggles**: Enable individual modules with `-p`, `-m`, `-d`,
  `-b`, `-f` or `-t --icons`.
  Each surface runs independently without forcing every system hook on.

- **Offline asset export and testing**: Run `make test AUTO_INSTALL=0` or invoke
  exporters such as **panel-export**, **tasks-export**, **buttons-export** and
  **icon-export** without changing live state.

## Build and Test Safely

Run the own-process test suite to verify builds and contracts without touching
the live desktop or installing binaries:

```sh
make test AUTO_INSTALL=0
```

Inspect the live desktop without changing state:

```sh
mak4 -s
```

Start the desktop modules or restore native macOS surfaces:

```sh
mak4 1
mak4 0
```

## Where to Go Next

- **Run commands, change themes or tune panel settings**: [Mak4](../Commands/Mak4.md) and [Themes](Themes.md).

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

- [Implementation](Implementation.md)
- [Mak4](../Commands/Mak4.md)
- [Research Index](Research-Index.md)
- [Terms](Terms.md)
- [Tests](../Tools/Tests.md)
- [Themes](Themes.md)
