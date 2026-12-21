Observe coverage windows without native menu outputs.

## Synopsis

```
#include <stddef.h>
#include <stdint.h>
#include "window-events.h"

struct mkd_window_events *
mkd_window_events_start(void (^changed)(uint32_t type, uint32_t window));

int
mkd_window_events_watch(struct mkd_window_events *events,
    const uint32_t *ids, size_t count);

void
mkd_window_events_stop(struct mkd_window_events *events);
```

## Description

The watcher subscribes to the caller's coverage windows on the main SkyLight
connection. The watcher does not enumerate windows or identify native menu
outputs. Lifecycle calls and subscription updates run on the main queue.
Only one watcher can be active in a process.

`mkd_window_events_start()` retains *changed* and registers four notifications
on the admitted SkyLight build.

- `0x324`: A watched window was destroyed.

- `0x326`: A watched window moved.

- `0x330`: A watched window left the screen.

- `0x32b`: A refresh notice. The watcher forwards this notice without a membership test.

`mkd_window_events_watch()` compares *ids* with the active sorted set and a
saved input order for that set.
If neither matches, the watcher sorts a copy and removes duplicates and zero IDs.
The caller's array stays unchanged.

The watcher skips the native request when the sets match.
A successful request replaces the subscribed set.
Allocation and request failures leave the previous set active.
An empty set withdraws the window subscriptions.

Callbacks run asynchronously on the main queue. Movement, destruction and
screen-exit callbacks are delivered only for IDs still in the subscribed set.
AX and Workspace observations discover new coverage windows; these callbacks
do not replace those observations.

`mkd_window_events_stop()` consumes *events*, unregisters the callbacks and
withdraws the subscribed set. NULL is permitted. Stop suppresses queued
callbacks and can run inside *changed*. The caller clears its consumed pointer.

Native callbacks carry a monotonically increasing token. The token resolves
through the active watcher under a lock; a late callback cannot dereference a
freed record or reach a replacement watcher. Queued deliveries retain their
record until delivery or cancellation completes.

## Return Values

- `mkd_window_events_start()`: The watcher, or NULL for admission, allocation or registration failure, or
  when a watcher is already active.

- `mkd_window_events_watch()`: 1 after committing a changed set, 0 for an unchanged set, or -1 on failure.

## Verification

**make test-panel-pure** checks subscription failure and recovery, queued
cancellation, stale native tokens and stop inside a callback.
**make test-window-events** (`tests/window-events-offscreen.c`) runs an
offscreen (`alphaValue = 0.0`) fixture. The fixture moves its own window,
withdraws the subscription and restarts the watcher without native menu
windows.

The contracts target SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e`.
`SLSRequestNotificationsForWindows` at `0x185cc2830` replaces the window list;
`CGXPostWindowNotification` at `0x185e191a4` sends a four-byte window ID.

## See Also

- [Window Coverage](Window-Coverage.md)
- [Panel](../Overviews/Panel.md)
- [Menu Outputs](../Internals/Menu-Outputs.md)
