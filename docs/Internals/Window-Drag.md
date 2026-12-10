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

`src/menubar/server-sky.c` replaces those four instructions. For a positive top
strip, the entry keeps origin and width, raises height to the docked strip, and
runs the displaced instructions. When the top strip is zero (bottom panels),
the entry zeroes width and sets height to `-1` before SkyLight's `+1`. This
clears the top drag exclusion completely. Native Space eligibility, hidden
fullscreen menu behavior and cross-display clipping remain in the original
caller.

**outputs-retire** *R G B* [*TOP BOTTOM W H*] installs the drag exclusion with
the configured top strip.
When *TOP BOTTOM W H* are provided, `src/menubar/server-sky.c` also centralizes
work-area reservation in WindowServer.
WindowServer hooks menu-bar height, autohide queries, Dock rects and `0x4b1` and
`'mbhc'` broadcasts across injected and un-injected apps.
**outputs-restore** restores the original instructions and work-area state.

The entry calls no client display APIs. Display `+0xd8` stays unchanged.

## Validation

- **make test-suite AUTO_INSTALL=0**: Checks code-page remapping (`tests/code-page.c`) and WindowServer channel replacement (`tests/windowserver-replace.c`) offline.
- `scripts/windowserver outputs-status`: Inspects live drag-exclusion installation state without modifying windows.

## Files

- `src/menubar/server-sky.c`: Drag rectangle entry, instruction admission and code-page restoration.

## See Also

- [Menu Outputs](Menu-Outputs.md)
- [Menu Companions](Menu-Companions.md)
- [Menu Ownership](../Overviews/Menu-Ownership.md)
- [Window Tiling](Window-Tiling.md)
