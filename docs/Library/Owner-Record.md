Store and verify runtime owner lifetimes.

## Synopsis

`src/menubar/owner-ctl.h`

## Description

`mak4_owner_read()` (`src/menubar/owner-ctl.c`) classifies a process and its runtime record.
A record contains the process birth time as decimal seconds and microseconds
on the first line, then the runtime path on the second line.
The record is named `PID.loaded` in the supplied directory.

The birth time must match the current process lifetime. Malformed, overflowing
or out-of-range microsecond fields are invalid. A valid timestamp from another
lifetime is stale. An exited process requires no restoration.

An accepted runtime path names a regular file inside the supplied directory.
Its basename must start with the requested runtime name followed by a hyphen.

mak4_owner_write() publishes the supplied owner birth time and runtime path.
The writer creates a unique temporary file beside the destination, checks
writing and closing, then renames the complete file over the record.
Concurrent readers see a complete old or new record. Failed publication
preserves the previous record and removes the temporary file.
The writer returns 0 on success or -1 with errno on failure.

mak4_owner_unsent() classifies a command that did not reach the runtime.
Restoration accepts an unrecorded or stale owner as already native.
For setup, the menu controller can accept authoritative AX menu actions
when the runtime is unavailable; the status controller requires its runtime.

The controller reports failed publication as a failed command, even when
runtime setup already succeeded. Runtime restoration remains available
through the active owner until a later attempt records that lifetime.

## Caveats

Atomic publication does not make the record durable across power loss.
The record identifies a process lifetime; the record does not prove native production
has retired or that accessibility can replace publication lifecycle.

## See Also

- [Owner Set](Owner-Set.md)
- [Menu Control](Menu-Control.md)
- [Menu Ownership](../Overviews/Menu-Ownership.md)
