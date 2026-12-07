Watch and coalesce status registration notices.

## Synopsis

```
#include "status-notice.h"

struct mak4_status_notice *
mak4_status_notice_start(void (^changed)(void));

void
mak4_status_notice_stop(struct mak4_status_notice *notice);
```

## Description

`mak4_status_notice_start()` admits the SkyLight image and registers for
connection notification `0x335`, saving the *changed* block.
Start and stop a notice on the main queue.
The notification has no payload and reports changes to the native status list.

On SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e`,
`ResortStatusBarItems` (`0x185e9b0d0`) and `RemoveCondemnedStatusItems`
(`0x185e9b4b8`) post the notification without reading a menu output window.
General status registration remains available when menu outputs are retired.

Concurrent notices coalesce before dispatch, with two main-queue blocks
per pending burst.
Delivery waits two queue turns so an already queued stop cancels delivery.
Each registration has a unique callback token, resolved under a lock before
accessing its notice.
A late callback for a stopped registration cannot reach a replacement notice.

`mak4_status_notice_stop()` retires the token, unregisters the native callback,
cancels pending delivery and releases the block.
Queued work retains its notice until the queued work finishes.
The block can stop its own notice.

A stopped notice cannot be reused or stopped again.
A new notice has its own pending delivery state.

## Return Values

`mak4_status_notice_start()` returns the notice, or NULL if admission,
registration or allocation fails, or the block is NULL.
`mak4_status_notice_stop()` accepts NULL.

## Tests

**make test-status-notice AUTO_INSTALL=0** checks burst coalescing,
registration failure, late callbacks, restart, callback-owned cancellation
and concurrent shutdown.
The test uses mocked native registration with the production callback code.

**make test-status-notice-live AUTO_INSTALL=0** creates and removes an
own-process status item and receives native list notifications.
An ordinary own-process window produces no status notification.
The fixture has no autosave name and does not activate.

## Files

- `src/panel/status-notice.c`: Native registration, token lifetime and queued delivery.

- `tests/status-notice.c`: Burst, cancellation, restart and callback lifetime checks.

- `tests/status-notice-live.c`: Native registration and removal fixture.

## See Also

- [Panel](../Overviews/Panel.md)
- [Runtime Failures](../Overviews/Runtime-Failures.md)
- [Tray](../Overviews/Tray.md)
