Build, test and navigate mak4.

## Description

**mak4** replaces the macOS menu bar and Dock task strip with a KDE Plasma
panel while keeping WindowServer, Cocoa, Dock services and Mission Control
running.
See [Mak4](Mak4) for supported macOS builds, commands and options.

## Core Ideas

- **Modules and toggles**: Each desktop surface toggles independently.
  Run **mak4 1** to start the desktop modules, **mak4 -s** to inspect live
  state, and **mak4 0** to restore native macOS surfaces.
  See [Mak4](Mak4).

- **Panel host and runtimes**: One host process draws a KDE panel on each
  Space.
  Small runtimes loaded into WindowServer, Dock, Finder and regular
  applications retire native bars and forward menus, tray items and window
  buttons to the panel.
  See [Panel](Panel) and [Implementation](Implementation).

- **Admission and retirement**: Every private hook checks the running Apple
  image UUID, method encodings and instruction bytes before changing native
  code.
  Retirement stops native production instead of hiding Apple's windows behind
  the panel.
  See [Menu Ownership](Menu-Ownership) and [Terms](Terms).

- **Themes and configuration**: Oxygen is the bundled default theme.
  **mak4 -t** switches Plasma themes, icon themes and colour schemes without
  recompiling, and updates `~/Library/Application Support/mak4/panel.json`.
  See [Themes](Themes) and [Mak4](Mak4).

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

- **Run commands, change themes or tune panel settings**: [Mak4](Mak4) and [Themes](Themes).

- **Read the codebase map and file ownership**: [Implementation](Implementation).

- **Understand the panel host, spaces and animation**: [Panel](Panel) and [Spaces](Spaces).

- **Understand the system tray and status-item retirement**: [Tray](Tray) and [Status Items](Status-Items).

- **Understand Dock retirement and service handoff**: [Dock](Dock).

- **Tune or debug KWin Kawase backdrop blur**: [Blur](Blur).

- **Theme Oxygen window buttons**: [Window Buttons](Window-Buttons).

- **Run own-process and live test suites**: [Tests](Tests).

- **Read native Apple contracts and WindowServer patches**: [Research](Research), [Menu Outputs](Menu-Outputs) and [Status Lifecycle](Status-Lifecycle).

- **Look up manual terminology**: [Terms](Terms).

## See Also

- [Implementation](Implementation)
- [Mak4](Mak4)
- [Research Index](Research-Index)
- [Terms](Terms)
- [Tests](Tests)
- [Themes](Themes)
