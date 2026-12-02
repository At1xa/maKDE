# menu-input(3)

Route popup events to replacement menu titles.

## Synopsis

`void mak4_menu_input_configure(void (*read)(struct Mak4MenuInput *state));`

`extern const struct Mak4NativeEventCalls mak4_menu_input_events;`

## Description

The module supplies native menu-event callbacks for a menu session.
Configure the layout reader before installing the callback table through
[the native event module](native-events.3).
The reader fills a borrowed snapshot of panels, source views, immutable model,
source slots, integration mode and panel height.
All calls run on the main thread.

A recorded tracking object belongs to the session.
Otherwise admission checks whether its named object ivar `_rootMenu` or its
first contextual implementation returns the presentation menu.
The begin callback records an admitted tracking object, preserving ownership
when the pointer leaves the popup's contextual content.

### Pointer events

In integrated mode, title lookup resolves the first placed source slot and
reads title rectangles directly from the immutable model.
The lookup allocates no temporary title arrays.
Source and title bounds include left and bottom edges and exclude right and
top edges.
Ordinary panels use their attached menu views for screen-point lookup.

Movement over an enabled title is consumed without switching the root popup.
Ordinary panel views also update hover state.

A title press goes through the view's press callback.
Presses older than the session's opening time are consumed without action.
A press elsewhere on the integrated panel cancels the popup before the host
acts on the control.
Other presses retain native popup behavior.

### Keyboard events

Left and Right navigate enabled titles, wrapping at the ends and reversing
direction for a right-to-left interface.
A selected custom view keeps native keyboard handling.
Right on a selected submenu and Left with an attached submenu also keep native
handling, so nested menus open and close before root title navigation.
Other keys pass through.

### Cancellation

The cancellation callback handles the presentation menu and menus owned by its
popup model.
Other menus retain native cancellation.
Handled cancellation uses the session's cancellation and wake-event lifecycle.

## Files

- `src/menubar/menu-input.m`: Tracking ownership, pointer routing, title lookup and keyboard navigation.

- `src/menubar/menu-sources.c`: Placed source lookup and slot-relative coordinates.

- `src/menubar/bar.c`: Current layout reader and native popup presentation.

- `tests/menu-session.m`: Named-root and contextual identity, pointer presses, disabled titles,
  submenu pass-through, stale events, wrapping and right-to-left navigation.

- `tests/menu-sources.c`: Slot coordinates and edge rules.

## See Also

- [Menu session](menu-session.3)
- [menu view](menu-view.3)
