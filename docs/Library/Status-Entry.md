Typed status-item storage and resource ownership.

## Synopsis

`NSObject *mak4_status_entry_create(void);`

`struct Mak4StatusEntry *mak4_status_entry_data(NSObject *entry);`

`int mak4_status_entry_clear(void);`

## Description

The module registers a dynamic NSObject subclass whose inline data records
everything needed to render or restore one status item.
Creation, access and class disposal run on the main thread.

`mak4_status_entry_create()` returns a new zeroed entry with a NaN popup edge.
The popup edge remains unavailable until a host supplies placement.

`mak4_status_entry_data()` returns borrowed typed storage for that entry's
lifetime.
The inline accessor uses the registered class's data offset without a message
send or function call at each field access.
Pass only an entry created by this module.

### Ownership

Strong fields retain native windows, root views, constraints, buttons, hosted
panels, observers, appearance and highlight layers.
The status item itself is weak, so the application can remove the item while
the runtime retains its entry.
Compiler-generated ownership operations manage the typed strong and weak fields.

The entry owns its canvas context and published pixel reference.
Destruction clears the canvas, releases the surface and clears every object
field before completing NSObject teardown.
Other consumers retaining a published surface keep a valid immutable frame.
The live-instance count covers superclass teardown, including reentrant releases.

`status-lifecycle.m` initializes and reads the same storage through the runtime's
factory and data callbacks.
Lifecycle synchronization uses direct typed fields instead of KVC dictionaries
and boxed geometry values.
The callbacks preserve each loaded runtime's storage offset.

### Custom view replacement

A retired item owns the saved constraints and autoresizing translation setting
of its current custom view. Replacement returns those settings to the departing
view, then captures the replacement view settings. Native restoration activates
only the current view constraints and restores that view's translation setting.

The lifecycle fixture swaps two constrained custom views repeatedly, including
transitions through a standard status button, without native backing. The
fixture checks enabled and disabled translation, detached view settings and
native restoration after an attachment failure and retry.

### Observer accounting

The status report counts active entry, local, workspace and distributed
notification subscriptions. Removing subscriptions decrements the same count.
Restoration returns the count to zero; repeated setup cannot accumulate
subscriptions in the report. The created-item fixture checks this invariant
with and without a pixel receiver.

### Class lifetime

`mak4_status_entry_clear()` disposes the class only when no entries remain.
Call after callbacks and autorelease pools have drained.
A retained entry delays disposal until a later call.
Creation after disposal registers a fresh class.

## Return Values

`mak4_status_entry_create()` returns a new entry, or nil on class or object
allocation failure.

`mak4_status_entry_clear()` returns zero while entries remain and one after
disposal, including repeated calls without a registered class.

## Files

- `src/menubar/status-entry.h`: Typed storage and inline accessor.

- `src/menubar/status-entry.c`: Dynamic class, resource cleanup and class disposal.

- `tests/status-entry.m`: Weak item, retained roots, canvas and pixel ownership, reentrant destruction
  and class recreation.

## See Also

- [Hosted panels](Hosted-Panel.md)
- [Status Lifecycle](../Internals/Status-Lifecycle.md)
- [Runtime Failures](../Overviews/Runtime-Failures.md)
