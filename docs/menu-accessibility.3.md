# menu-accessibility(3)

Menu accessibility identity and deferred actions.

## Synopsis

`NSAccessibilityElement *mak4_menu_ax_create(NSView *view, NSInteger index, const struct Mak4MenuAXCalls *calls);`

`void mak4_menu_ax_bind(NSAccessibilityElement *element, NSView *view, NSInteger index);`

`NSArray *mak4_menu_ax_update(NSView *view, NSArray *elements, const struct Mak4MenuAXModel *before, const struct Mak4MenuAXModel *after, const struct Mak4MenuAXCalls *calls);`

`void mak4_menu_defer(dispatch_block_t block);`

`int mak4_menu_ax_clear(void);`

## Description

The module registers a dynamic NSAccessibilityElement subclass for the loaded
menu runtime.
Every element holds its owner view weakly and reads current menu data through
the supplied callback table.
All calls run on the main thread.
The callback table outlives its elements.

`mak4_menu_ax_create()` creates a menu-bar item element for *view* and *index*.
Labels, enabled state, selection and geometry come from current owner data.
Remote frames offset the item rectangle by the current hosted slot.
Local frames use the view and window coordinate conversions.
An absent owner, invalid index or missing geometry gives an empty frame.

`mak4_menu_ax_bind()` changes the owner and index without replacing the element.
A negative index disables a removed element and withdraws its queued press.

`mak4_menu_ax_update()` reconciles elements by menu-item identity.
The two model descriptors supply counts and synchronous identity callbacks;
their contexts remain valid and their identities stay stable during the call.
The function prepares every element before rebinding retained elements.
Retained identities follow their new indices; removed identities become invalid.
Failed element creation leaves existing bindings unchanged.

### Deferred actions

Accessibility press returns before native menu tracking begins.
The newest accepted press supersedes previous queued presses.
Delivery follows the element's current identity and index, so reordering cannot
redirect the request to another menu item.

Disabled items and owners outside the eligible Space reject presses.
Delivery checks eligibility again before opening.
Owner removal, element removal and cancellation suppress stale delivery.

Cancellation first withdraws a queued press on the same element.
Otherwise the owner callback cancels that element's open menu.
The owner supplies label, enabled, selected, active-Space, geometry, open and
cancel callbacks through `Mak4MenuAXCalls`.

`mak4_menu_defer()` schedules a block in the main run loop's common modes and
wakes the loop.
The nested AppKit menu loop can continue servicing dismissal work.

`mak4_menu_ax_clear()` disposes the class only after all elements have gone.
Call after owner callbacks and autorelease pools have drained.
Retained elements delay disposal until a later call.

## Return Values

`mak4_menu_ax_create()` returns a new element, or nil on allocation failure.

`mak4_menu_ax_update()` returns the replacement element array, or nil if element
creation fails.

`mak4_menu_ax_clear()` returns zero while elements remain and one after disposal,
including repeated calls without a class.

## Files

- `src/menubar/menu-accessibility.m`: Dynamic accessibility class, identity reconciliation and deferred actions.

- `src/menubar/bar.c`: Menu-model and popup-session callbacks.

- `tests/menu-accessibility.m`: Weak owners, frames, cancellation, supersession, stale requests and reordering.

## See Also

- [Hosted panels](hosted-panel.3)
- [menu ownership](menu-ownership.7)
