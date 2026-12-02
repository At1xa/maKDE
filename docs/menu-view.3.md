# menu-view(3)

Menu drawing, tracking and accessibility view lifecycle.

## Synopsis

`NSView *mak4_menu_view_create(NSRect frame, const struct Mak4MenuViewCalls *calls, const struct Mak4MenuAXCalls *ax);`

`struct Mak4MenuView *mak4_menu_view_data(NSView *view);`

`int mak4_menu_view_managed(NSView *view);`

`int mak4_menu_view_clear(void);`

## Description

The module creates a dynamic NSView subclass for owner-side menu surfaces.
The view retains its immutable menu model and accessibility elements.
Creation, mutation and class disposal run on the main thread.
Callback tables remain valid until the view is destroyed.

`mak4_menu_view_data()` gives borrowed state for a view created by this module.
The inline accessor supports the remaining popup-session integration without
message dispatch for every field read.
`mak4_menu_view_managed()` identifies this runtime's view class before cleanup.
The state includes source identity, remote placement, screen frame, hover index
and attachment state.

### Model and drawing

The view's **adopt:** method prepares accessibility identities before replacing
the current model.
Unchanged item identities keep their accessibility elements.
Changed labels notify accessibility clients after the new model is installed.

Drawing reads the immutable model and clips work to intersecting item rectangles.
Enabled items use highlighted text while hovered or selected by the popup session.
Disabled items draw at reduced alpha.
The clock callback runs with full alpha, independently of disabled menu items.
The background remains transparent.

### Input and accessibility

Tracking areas follow individual menu-item rectangles.
The view removes only areas owned by the view, preserving unrelated areas.
Hover changes invalidate the old and new title rectangles.
Mouse presses call the popup-session callback with the title index and timestamp.
The **openIndex:** and **invoke:** methods use the same open callback.

Detached views ignore opens.

Local hit testing converts through the view's window.
Remote hit testing subtracts the current hosted slot origin.
An absent slot or detached view yields no title.
Accessibility children respect the owner's active-Space callback.
The accessibility hit test returns the title element or the view itself.

### Teardown

Creation installs one main-menu KVO observation and reports that observation
through the accounting callback.
Changes request a coalesced owner rebuild through the change callback.
The **detach** method removes KVO once, removes owned tracking areas, invalidates
accessibility owners and releases the model and elements.
Repeated detach is harmless.
Destruction performs the same cleanup.

`mak4_menu_view_clear()` disposes the class after all views have gone.
Call after callbacks and autorelease pools have drained.
Retained views delay disposal until a later call.

## Return Values

`mak4_menu_view_create()` returns a new view, or nil on class or object allocation
failure.
Cocoa setup and callbacks can raise exceptions.

`mak4_menu_view_clear()` returns zero while views remain and one after disposal,
including repeated calls without a registered class.

## Files

- `src/menubar/menu-view.m`: Dynamic class, drawing, KVO, input and accessibility ownership.

- `src/menubar/bar.c`: Popup-session, Space and clock callbacks.

- `tests/menu-view.m`: Drawing, hover, remote hit testing, AX identity, KVO and tracking teardown,
  detached actions and class recreation.

## See Also

- [Menu model](menu-model.3)
- [menu accessibility](menu-accessibility.3)
- [popup menus](popup-menu.3)
