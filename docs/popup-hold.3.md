# popup-hold(3)

Preserve popup windows across a menu switch and retire hooks.

## Synopsis

`int mak4_popup_hold_begin(Class popup);`

`void mak4_popup_hold_end(int early);`

`int mak4_popup_hold_remove(void);`

`struct Mak4PopupHold mak4_popup_hold_status(void);`

## Description

The module holds closing popup windows until the replacement popup becomes
visible, so the two window changes reach the compositor together.
All calls and intercepted methods run on the main thread.
The owner uses the admitted AppKit `NSPopupMenuWindow` class.

`mak4_popup_hold_begin()` admits the class's close method and its own visibility
setter before installing wrappers.
The method encodings must be `v16@0:8` and `v20@0:8B16` respectively.
Inherited close behavior is preserved on the selected popup class without
modifying its superclass.

During a hold, close requests retain windows in arrival order.
Showing a different popup releases the pending windows through the saved close
implementation.
Showing a held window or hiding a window does not finish the hold.
A one-shot timer releases pending windows after 100 milliseconds when no
replacement popup appears.
Repeated begin calls during the same hold do not create more timers.

`mak4_popup_hold_end()` cancels the timer and releases pending windows in order.
The pending array is detached before calling native close methods, so reentrant
cleanup cannot replay that array.
A true *early* argument counts an unfinished switch only while a hold is active.
Repeated end calls do nothing.

### Retirement

`mak4_popup_hold_remove()` first ends the hold, releasing retained windows and
cancelling the timer.
The function restores close and visibility implementations when the module's
wrapper is still the current implementation.

A later wrapper can still chain through this module.
Removal preserves that wrapper and its original predecessor, returns zero and
keeps the module's hook state for a later retry.
Rehooking beneath the later wrapper preserves the same predecessor.
The runtime cannot unload this module until removal succeeds and calls have drained.

### Status

`mak4_popup_hold_status()` returns the number of switches, releases on a new
popup, early releases, retained windows and the current holding flag.
Counters survive removal and later reinstallation.

## Return Values

`mak4_popup_hold_begin()` returns one for an active hold and zero if the class,
method encodings or timer allocation cannot be admitted.
A different class is refused while hooks for another class remain.

`mak4_popup_hold_remove()` returns one after both hooks have retired, including
repeated calls without hooks, and zero while another wrapper still chains through this module.

## Files

- `src/menubar/popup-hold.m`: Method wrappers, retained windows, fallback timer and retirement.

- `tests/popup-hold.m`: Ordering, visibility, timeout, inherited close, retained-window cleanup,
  retirement and foreign-wrapper rehook.

- `tests/menubar-bar.m`: Windowless owner publication, host actions, build replacement and withdrawal.
  Popup method restoration is checked by `tests/popup-hold.m`.

## See Also

- [Popup menus](popup-menu.3)
- [menu view](menu-view.3)
- [runtime failures](runtime-failures.7)
