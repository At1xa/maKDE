WindowServer drag exclusion under the replacement panel.

This patch stops users from dragging app windows underneath the docked Plasma
panel.
WindowServer's top drag exclusion expands to the panel height while the cached
native menu-bar height stays unchanged.

The panel reserves its docked top strip in WindowServer's native drag exclusion
region. Native menu height stays unchanged. AppKit caches the published height;
changing that height leaves native menus misplaced after panel shutdown.

The contract belongs to SkyLight UUID
`995bcbdd-5656-3d16-bfa1-0ab357c2a13e`.

`windowDragCreateAllowedAndMenuBarRegions` builds the allowed region from the
window's eligible Spaces and unions menu rectangles into an exclusion region.
Its menu block at `0x185dca2e0` calls `menu_bar_bounds_for_space` at
`0x185dca384`. Instructions at `0x185dca388` save the returned rectangle in
`d10`, `d9`, `d8` and `d11`, adding one point to the height.

`src/menubar/window-drag.c` replaces those four instructions. The entry keeps
the returned origin and width, takes the greater of native height and the
panel's docked top strip, then executes the displaced instructions. The native
addition of one point remains. Native Space eligibility, hidden fullscreen
menu behavior and cross-display clipping remain in the original caller.

**outputs-retire** installs the exclusion with the configured top strip.
**outputs-restore** restores the original instructions.

The entry calls no client display APIs. Display `+0xd8` stays unchanged.

## Validation

- **make probe-window-drag AUTO_INSTALL=0**: Admits the SkyLight UUID, rectangle instructions and adjacent call site.
  Exercises the entry with a negative display origin, a taller panel, a smaller
  panel and zero reservation. Remaps the own-process code page and compares
  the entire restored page with its original bytes.

- **build/probe/window-drag/live** *height*: Drags a disposable Cocoa window toward the top of the primary display.
  Restores the pointer and foreground application and closes the window.
  Requires event-posting access. A 48 pt panel stopped the window at 49 pt;
  the native baseline stopped the window at 25 pt.

## Files

- `src/menubar/window-drag.c`: Drag rectangle entry and instruction admission.

- `scripts/window-drag-probe.c`: Own-process entry and page-restoration probe.

- `scripts/window-drag-live.c`: Live drag probe with a disposable window.
  An optional report path instead of `fullscreen` checks native input targets
  across the title bar of a window placed at the requested top coordinate.
  Run this check with a nonfloating panel to exclude its visible floating body.

## See Also

- [Menu Outputs](Menu-Outputs.md)
- [Menu Companions](Menu-Companions.md)
- [Menu Ownership](../Overviews/Menu-Ownership.md)
