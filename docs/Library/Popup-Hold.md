Preserve popup windows across a menu switch and retire hooks.

## Synopsis

`int mkd_popup_hold_begin(Class popup);`

`void mkd_popup_hold_end(int early);`

`id mkd_popup_hold_take(void);`

`void mkd_popup_hold_release(id windows);`

`int mkd_popup_on_show(Class popup, void (*shown)(id window));`

`void mkd_popup_display(id window);`

`int mkd_popup_hold_remove(void);`

`struct MkdPopupHold mkd_popup_hold_status(void);`

## Description

The module holds closing popup windows until the replacement popup becomes
visible, so the two window changes reach the compositor together.
All calls and intercepted methods run on the main thread.
The owner uses the admitted AppKit `NSPopupMenuWindow` class.

`mkd_popup_hold_begin()` admits the class's close method and its own visibility
setter before installing wrappers.
The method encodings must be `v16@0:8` and `v20@0:8B16` respectively.
Inherited close behavior is preserved on the selected popup class without
modifying its superclass.

During a hold, close requests retain windows in arrival order.
Showing a different popup calls `mkd_popup_display()` to draw the window and
flush its Core Animation transaction before closing pending windows.
Showing a held window or hiding a window does not finish the hold.

`mkd_popup_hold_end()` releases pending windows in order.
The pending array is detached before calling native close methods, so reentrant
cleanup cannot replay that array.
A true *early* argument counts an unfinished switch only while a hold is active.
Repeated end calls do nothing.

`mkd_popup_hold_take()` transfers the pending windows to the caller and clears
the current hold. The caller must pass the result to `mkd_popup_hold_release()`
once, before removing the hooks. The [Tray](../Overviews/Tray.md) uses this
transfer when another owner must respond to a replayed click.

`mkd_popup_on_show()` installs a one-shot callback for the next popup shown
after display and flush. Pass a null callback to cancel the callback when a menu returns
without opening.

### Switch window

`MKD_POPUP_HOLD_MS` (200 ms, `src/menubar/popup-place.h`) bounds every switch
hold.
The Global Menu passes `MKD_POPUP_HOLD_MS` to WindowServer.
`src/menubar/server-popup.c` freezes the outgoing popup with
`WSWindowFreezeContent`.
`WSWindowThawContent` thaws that popup once the replacement orders in or the
hold expires.

The System Tray (`src/panel/panel-popup.c`) uses the same window for deferred
dismissals.
See [Menu Ownership](../Overviews/Menu-Ownership.md).

### Retirement

`mkd_popup_hold_remove()` cancels the callback and ends the hold.
The function restores close and visibility implementations when the module's
wrapper is still the current implementation.

A later wrapper can still chain through this module.
Removal preserves that wrapper and its original predecessor, returns zero and
keeps the module's hook state for a later retry.
Rehooking beneath the later wrapper preserves the same predecessor.
The runtime cannot unload this module until removal succeeds and calls have drained.

### Status

`mkd_popup_hold_status()` returns the number of switches, releases on a new
popup, early releases, retained windows and the current holding flag.
Counters survive removal and later reinstallation.

## Return Values

`mkd_popup_hold_begin()` returns one for an active hold and zero if the class,
method encodings or pending array allocation prevent a hold.
A different class is refused while hooks for another class remain.

`mkd_popup_on_show()` returns one on success and zero if the visibility hook
cannot be installed.

`mkd_popup_hold_remove()` returns one after both hooks have retired, including
repeated calls without hooks, and zero while another wrapper still chains through this module.

## Files

- `src/menubar/popup-hold.c` implements the wrappers, window retention and retirement.

- `tests/popup-place.c` checks ordering, visibility, callback cancellation,
  window transfer, inherited close, retained-window cleanup and retirement.

## See Also

- [Popup menus](Popup-Menu.md)
- [Runtime Failures](../Overviews/Runtime-Failures.md)
