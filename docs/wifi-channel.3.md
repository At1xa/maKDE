# wifi-channel(3)

Coalesce wireless reports across monitoring sessions.

## Synopsis

```c
#include <stdint.h>
#include "wifi-channel.h"
```

## Description

`mak4_wifi_channel_create()` allocates a channel with no active session or
interface. Allocation or mutex initialization failure aborts the process.
`mak4_wifi_channel_destroy()` frees the channel after all reporters have stopped.

### Sessions

`mak4_wifi_channel_start()` discards pending reports and returns a fresh,
nonzero even session number. Starting again invalidates the previous session.
`mak4_wifi_channel_stop()` invalidates the live session and clears pending data.
`mak4_wifi_channel_session()` returns the current session number.

`mak4_wifi_channel_follow()` copies the selected interface name and discards
pending reports. An empty name disables publication. The name must be nonnull.
`mak4_wifi_channel_clear()` discards a pending report without changing the session.

### Reports and drains

`mak4_wifi_channel_post()` accepts only the active session and selected
interface. A null report name means the selected interface. Accepted reports
replace the pending level; the newest report wins within a batch.
The function returns 1 only when the caller must schedule a main-thread drain.

A drain calls `mak4_wifi_channel_rearm()` before `mak4_wifi_channel_take()`.
Rearming first lets a concurrent report schedule another drain instead of
leaving data without a wakeup. Taking returns 1 and writes the newest pending
level, or returns 0 without changing the output.

### Fresh interface reads

`mak4_wifi_channel_request_read()` coalesces refresh requests for the current
session and returns 1 when the caller must schedule a read. Stale, stopped
and duplicate requests return 0.

The scheduled callback calls `mak4_wifi_channel_begin_read()` before reading
CoreWLAN state. The function clears only its own queued session and returns
whether that session remains active. An old callback cannot clear a newer
session's request; rearming before the read allows later events to queue again.

Control operations and drains run on the main thread. Reports may arrive
concurrently from CoreWLAN. One mutex serializes session, interface, pending
level and drain state; no Cocoa calls run while that mutex is held.

## Tests

`build/wifi-events-test` checks bursts, interface changes, stale sessions,
reporting between rearm and take, and concurrent reporters. Read tests check
restart, stale callbacks, duplicate suppression and rearming before refresh.

## Files

- `src/menubar/wifi-channel.c`, `src/menubar/wifi-channel.h`: Channel state, synchronization and C callers.

## See Also

- [wifi-level(3)](wifi-level.3)
- [tray(7)](tray.7)
