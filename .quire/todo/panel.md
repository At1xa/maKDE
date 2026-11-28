High-priority panel and Dock replacement bugs (above overview blur replacement).

## 1. Touch Bar / hotkey system banners do not appear (easiest)

Touch Bar and hotkey buttons for display brightness up/down, keyboard brightness
up/down, volume up/down, mute, and other paths using
`ControlCenterApp.SystemBannerWindow` do not show up at all; they must appear
relative to the tray buttons they sit below.

- Commit `8104369` (`src/menubar/status.c`) hooked
  `ControlCenterApp.SystemBannerWindow`'s `setFrame:display:` via
  `bannerentry()` (`controller.statusItem` -> `_sceneIdentifier` /
  `controlcenter` fallback), but the bug is still present.
- Pull/edit `8104369` until verified live: check why `SystemBannerWindow` is
  still suppressed or invisible (`SystemBannerService` status-item resolution,
  `NSHostedViewSceneWindow` retirement, `isMenuBarVisible`, window `space` /
  level, or `setFrame:display:animate:` / `orderFront*`).

## 2. Full native Dock right-click menu parity on panel app icons

Right-clicking app icons in the panel does not expose all options that the
native Dock provides (per-app windows, Options, Show All Windows, Hide,
Quit/Force Quit, app-supplied `applicationDockMenu:` items, etc.).

- Use exact-build REA on `Dock` and AppKit/HIToolbox to extract how the native
  Dock builds and dispatches every context-menu item.
- Implement it directly from `panel-items` talking to the target apps — never
  relaying information through the `Dock` process.

## 3. Minimize animations target disabled Dock positions + injection audit

Minimizing apps animates toward their disabled native Dock icon positions
instead of their icons in the `mak4` panel, showing native minimize-target
state is still active and wasting memory.

- Locate where minimize target positions are stored/computed (apps, `Dock`,
  and/or `WindowServer`) and disable the redundant native storage modularly so
  positions are stored in no more places than native macOS.
- If stored/computed in `WindowServer`, inject `mak4`'s target calculation logic
  directly into `WindowServer` so targets are computed in place without repeated
  re-injection.
- Audit all other `mak4` injections for the same pattern so no injection needs
  repeated updates except when `mak4` modules are toggled.
