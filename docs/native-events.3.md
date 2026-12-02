# native-events(3)

Scope native menu event hooks to popup tracking.

## Synopsis

`int mak4_native_events_install(const struct Mak4NativeEventCalls *calls);`

`int mak4_native_events_remove(void);`

`void mak4_native_events_cancel(NSMenu *menu);`

`struct Mak4NativeEventCounts mak4_native_events_counts(void);`

## Description

The module routes AppKit menu mouse, key, tracking-begin and cancellation
methods to callbacks while a replacement popup tracks.
Calls and callbacks run on the main thread.
Installation copies the callback table; the caller may use a local table.

`mak4_native_events_install()` validates the native method encodings before
installing wrappers.
Mouse, key and optional mouse-down methods take one object argument and
return a native boolean.
Optional begin and cancellation methods use the `v16@0:8` encoding.
A callback returning nonzero consumes an event or cancellation request.
A zero result calls the saved native implementation.

`mak4_native_events_cancel()` bypasses the module's cancellation callback
and calls the saved cancellation method when hooked.
This avoids recursive cancellation when a callback closes its popup.
A recursive cancellation request also passes to the saved method.

`mak4_native_events_remove()` disables callbacks before restoring methods.
Each wrapper preserves its predecessor before calling user code, so removal
inside a callback still permits native pass-through.
A later wrapper is left installed and its predecessor is retained.
Reinstallation under that wrapper preserves the original predecessor.
The owner must drain running calls and obtain successful removal before
unloading the module.

`mak4_native_events_counts()` returns cumulative mouse and key wrapper counts.
Removal and reinstallation preserve the counters.

## Return Values

`mak4_native_events_install()` returns one after installing the requested
hooks and zero if a required native contract is unavailable.
A failed admission leaves existing hooks and callbacks unchanged.

`mak4_native_events_remove()` returns one when all hooks have retired,
including repeated removal, and zero while a later wrapper still chains
through the module.

## Files

- `src/menubar/native-events.m`: Method admission, wrappers, cancellation and retirement.

- `tests/menubar-events.m`: Native consume and pass-through events, repeat installation, foreign
  wrapper chains, reentrant retirement and exact restoration.

- `scripts/menu-event-probe.m`: Native menu-event routing probe.

## See Also

- [Menu session](menu-session.3)
- [popup hold](popup-hold.3)
- [runtime failures](runtime-failures.7)
