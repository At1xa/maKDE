Coordinate popup tracking and title presses.

## Synopsis

`void mak4_menu_session_open(NSView *view, NSInteger index, const struct Mak4MenuSessionCalls *calls);`

`void mak4_menu_session_press(NSView *view, NSInteger index, double timestamp, const struct Mak4MenuSessionCalls *calls);`

`void mak4_menu_session_cancel(int withdraw);`

`void mak4_menu_session_dispose(NSView *view);`

`void mak4_menu_session_present(NSObject *popup, NSMenu *source, NSMenu *menu);`

`void mak4_menu_session_track(id tracker);`

## Description

The module owns one synchronous popup tracking session on the main thread.
The caller supplies tracking, publication and native cancellation callbacks.
The callback table must remain valid until tracking returns.

`mak4_menu_session_open()` retains an attached menu view while its tracking
callback runs.
A different title requested inside tracking replaces the pending title and
cancels the active popup.
The outer loop opens the last pending title after tracking returns.
A detached pending view is discarded.
The popup close hold spans a valid switch.

`mak4_menu_session_press()` cancels a press on the active title.
A press on the most recently closed title with a timestamp no later than its
close is discarded.
The last closed view is weak and does not extend the view's lifetime.

`mak4_menu_session_cancel()` calls the native cancellation callback and posts
one tagged application event to wake tracking.
A true *withdraw* argument also discards the pending title.
Cleanup removes the tagged wake events and preserves unrelated application
events in their original order.

`mak4_menu_session_dispose()` cancels a tracked view and clears presentation state when the view matches the active session.

`mak4_menu_session_present()` records the active popup, source menu and presentation menu, clearing the tracked object when the menu becomes nil.
`mak4_menu_session_track()` records the active tracking object for the session.
Cleanup clears presentation state when preparation or tracking raises an exception and discards a failed switch.

## Return Values

`mak4_menu_session_selected()` reports whether a view and title are active.

`mak4_menu_session_closed()` reports whether a press belongs to the last
closed title's gesture.

## Files

- `src/menubar/menu-model.c`: Tracking coordinator and retained state.

- `src/menubar/bar.c`: Native tracking and publication callbacks.

- `tests/menu-session.m`: Switching, stale presses, cancellation, wake preservation, exception
  cleanup, detached targets and deferred disposal.

## See Also

- [Menu View](Menu-View.md)
- [Popup Hold](Popup-Hold.md)
- [popup menus](Popup-Menu.md)
