Hosted tray hit testing and dynamic slot class lifetime.

## Synopsis

`NSView *mak4_status_slot_create(NSRect frame, NSButton *button, NSView *content);`

`int mak4_status_slot_clear(void);`

## Description

`mak4_status_slot_create()` creates a transparent view with a dynamic NSView
subclass belonging to the loaded runtime.
Creation and class disposal run on the main thread.
The view holds weak references to *button* and *content* in its own ivars.

- *button*: The entire slot routes input to a visible button, including areas outside the
button's native height. Disabled buttons retain their native action policy.

- *content*: When no button exists, hit testing enters custom content directly, including
content below a native root with zero height.
Content must remain in the slot's window.

If neither target accepts the hit, the slot uses the inherited NSView hit test.
The view does not retain either target.
The C runtime bridge in `src/menubar/weak-ivar.c` explicitly registers weak
references and clears those references when targets disappear.

`mak4_status_slot_clear()` disposes the class only after every slot has gone.
Call after owner callbacks and autorelease pools have drained.
A retained slot delays disposal until a later call, including while autorelease
references remain.
Creation after disposal registers a fresh class.

## Return Values

`mak4_status_slot_create()` returns a new view, or nil if class or view allocation
fails.

`mak4_status_slot_clear()` returns zero while any slot still uses the class and
one after disposal, including repeated calls without a class.

## Files

- `src/menubar/status-slot.c`: Dynamic class, weak target ivars and hit testing.

- `src/menubar/status-slot.h`: Factory and disposal API.

- `tests/status-slot.m`: Full-slot button input, custom roots, weak targets, disposal and recreation.

## See Also

- [Runtime Failures](../Overviews/Runtime-Failures.md)
- [hosted panels](Hosted-Panel.md)
- [Tray](../Overviews/Tray.md)
