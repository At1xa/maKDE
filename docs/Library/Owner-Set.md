Track menu owner arrivals and departures.

## Synopsis

`src/menubar/owner-ctl.h`

## Description

The menu owner observer keeps one `mak4_owner_set` on its observation thread (`src/menubar/owner-ctl.c`).
The set starts zeroed and retains its allocation between observations.

- mak4_owner_set_begin(): Marks the previous observation's owners absent.

- mak4_owner_set_seen(): Marks a PID present. Returns 1 for a new owner, 0 for an existing owner
  and -1 if storage cannot grow. Repeated PIDs count once.

- mak4_owner_set_end(): Calls the supplied block once for each absent owner and removes those owners.
  The block must not modify the set. A null block discards departures.

- mak4_owner_set_clear(): Releases storage and zeroes the set.

The observer queues runtime setup for arrivals and record cleanup for departures.
An owner that returns after an absent observation is a new arrival.
An unchanged PID between observations remains the same member; process lifetime
validation belongs to [Owner Record](Owner-Record.md) in `src/menubar/owner-ctl.c`.

## See Also

- [Menu Control](Menu-Control.md)
- [Implementation](../Overviews/Implementation.md)
