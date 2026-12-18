Bottom and top anchored popup menu presentation.

## Synopsis

`CGFloat mkd_popup_menu_top_padding(id menu);`

`void mkd_popup_menu_prepare(id menu);`

`CGPoint mkd_popup_menu_location(id menu, CGFloat x, CGFloat edge, int toppanel);`

`int mkd_popup_menu_present(id menu, CGFloat x, CGFloat edge, int toppanel);`

`int mkd_popup_anchor_clear(void);`

## Description

The module prepares and presents `NSMenu` popups anchored to a top or bottom panel edge.
All calls run on the main thread.

The Icon-Only Task Manager, Global Menu and System Tray share the panel edge,
spacing and display bounds through `mkd_popup_slot()`.
`mkd_popup_place()` aligns visible content after subtracting shadow margins.
For the Global Menu, WindowServer (`src/menubar/server-popup.c`) applies the
same geometry in its downward coordinates through `mkd_ws_popup_place()`.
The server subtracts the window-local `event_shape` margins when AppKit orders,
moves or resizes the popup; see [Menu Ownership](../Overviews/Menu-Ownership.md).
A late move of the old window leaves the replacement free to claim the new slot.

`mkd_popup_menu_top_padding()` measures the top padding of *menu*.
`mkd_popup_menu_prepare()` runs *menu*'s delegate update hooks and updates layout before presentation.
`mkd_popup_menu_location()` computes the popup origin from *x*, *edge* and *toppanel*.
`mkd_popup_menu_present()` prepares *menu* and opens the popup at that origin.

For bottom panels or explicitly anchored popups, `mkd_popup_menu_present()` installs scoped `NSPopupMenuWindow` hooks (`_safePositioningRectForScreen:`, `setFrame:display:animate:` and `updateWindowFrameTo:offset:animated:completion:`) to keep the popup anchored against the panel edge.
`mkd_popup_anchor_clear()` removes those `NSPopupMenuWindow` hooks during runtime teardown.

## Return Values

`mkd_popup_menu_present()` returns one if an item was selected and zero otherwise.

`mkd_popup_anchor_clear()` returns one after all hooks retire, including repeated calls without hooks.
The call returns zero while a popup is open or another wrapper chains through the module.

## Files

- `src/menubar/popup-anchor.h`: Popup preparation, location, presentation and anchor-hook teardown interface.

- `src/menubar/popup.c`: Delegate preparation, location math and `NSPopupMenuWindow` anchoring hooks.

- `src/menubar/popup-place.h`, `src/menubar/server-popup-place.h`: Shared placement geometry, `mkd_popup_place()` and `mkd_ws_popup_place()`.

- `tests/popup-place.c` compares placement across both panel edges, offset displays and changing menu heights.

- `tests/popup-menu.m`: Bottom popup presentation, dynamic and tall menus, Help menu preparation and anchor-hook cleanup.

## See Also

- [Popup Hold](Popup-Hold.md)
- [Menu Ownership](../Overviews/Menu-Ownership.md)
