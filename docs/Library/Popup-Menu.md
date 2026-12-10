Independent popup menus with original actions and delegates.

## Synopsis

`NSObject *mak4_popup_menu_create(NSMenu *source, NSMenu *snapshot);`

`NSMenu *mak4_popup_menu_display(NSObject *popup);`

`int mak4_popup_menu_owns(NSObject *popup, NSMenu *source);`

`int mak4_popup_menu_clear(void);`

`CGFloat mak4_popup_menu_top_padding(id menu);`

`void mak4_popup_menu_prepare(id menu);`

`CGPoint mak4_popup_menu_location(id menu, CGFloat x, CGFloat edge, int toppanel);`

`int mak4_popup_menu_present(id menu, CGFloat x, CGFloat edge, int toppanel);`

`int mak4_popup_anchor_clear(void);`

## Description

The module creates an independent popup presentation of an owner's menu tree.
The original menu retains action, validation and delegate responsibility.
All calls run on the main thread.

`mak4_popup_menu_create()` takes the original *source* and an independent copied
*snapshot*.
The factory moves the snapshot's items into its presentation menu.
The source and snapshot must be different objects.
`mak4_popup_menu_display()` returns that presentation menu.

### Actions and attributes

Each shown item maps to its original item.
Choosing a mapped item calls the original menu's action entry point, preserving
the original sender and action notifications.
Disabled, hidden and removed original items reject actions.
Unmapped items retain native action handling while the popup owner exists.

Source add, remove and change notifications synchronize the shown menu.
Attributes include titles, images, state, enabled and hidden flags, key
equivalents, indentation, badges, tooltips and represented objects.
Menu font, width, state column, context plugins, layout direction and selection
settings come from the snapshot.

Submenus have their own delegate and presentation pairs.
Removed child delegates remain alive until the root popup finishes because
AppKit can still be dismissing their windows.
`mak4_popup_menu_owns()` includes those retained source menus.

### Delegate forwarding

Update, open, close, highlight, key-equivalent and confinement callbacks receive
the original menu and original items.
Lazy item-count and item-update callbacks are advertised only when the source
delegate implements both methods.
Lazy source placeholders match AppKit's original item identities.
Synchronization guards unwind when a source delegate raises an exception.

Callback scopes retain popup state until return, even when a source delegate
releases the last session reference synchronously.
The presentation's owner is weak.
Popup destruction removes source observers and clears the presentation delegate.
A retained presentation remains inert after its popup owner disappears.

### Anchoring and presentation

`mak4_popup_menu_top_padding()` measures the top padding of *menu*.
`mak4_popup_menu_prepare()` updates *menu* layout before presentation.
`mak4_popup_menu_location()` computes the popup origin from *x*, *edge* and *toppanel*.
`mak4_popup_menu_present()` prepares *menu* and opens the popup at that origin.

For bottom panels, `mak4_popup_menu_present()` installs scoped `NSPopupMenuWindow` hooks (`_safePositioningRectForScreen:`, `setFrame:display:animate:` and `updateWindowFrameTo:offset:animated:completion:`) to keep the popup anchored above the panel edge.
`mak4_popup_anchor_clear()` removes those `NSPopupMenuWindow` hooks during runtime teardown.

### Class lifetime

The delegate and presentation classes register dynamically for each loaded
runtime.
Allocation hooks count instances of both dynamic classes.
`mak4_popup_menu_clear()` disposes both classes after their objects have gone.
Call after callbacks and autorelease pools have drained.
Retained objects delay disposal until a later call.

## Return Values

`mak4_popup_menu_create()` returns a popup owner, or nil if an argument is nil or
class or root object allocation fails.
Nested Cocoa construction can raise an exception.

`mak4_popup_menu_display()` returns the shown menu, or nil for a nil popup.

`mak4_popup_menu_owns()` returns one for a retained source menu and zero otherwise.

`mak4_popup_menu_clear()` returns zero while objects remain and one after
disposal, including repeated calls without registered classes.

## Files

- `src/menubar/popup-anchor.h`: Popup preparation, location, presentation and anchor-hook teardown interface.

- `src/menubar/popup.c`: Dynamic classes, source mappings, observer ownership and `NSPopupMenuWindow` bottom-anchoring hooks.

- `tests/popup-menu.m`: Action identity, notifications, attributes, forwarding, exceptions, synchronous
  release, menu copying and observer cleanup.

## See Also

- [Menu Model](Menu-Model.md)
- [Menu Ownership](../Overviews/Menu-Ownership.md)
