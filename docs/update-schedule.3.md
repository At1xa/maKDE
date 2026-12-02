# update-schedule(3)

Queue one measure and one frame update at a time.

## Synopsis

```
#include <stdint.h>
#include "update-schedule.h"

enum { MAK4_UPDATE_MEASURE, MAK4_UPDATE_FRAMES, MAK4_UPDATE_COUNT };

uint64_t
mak4_update_request(struct mak4_update_schedule *schedule, int kind,
    int coverage_changed);

int
mak4_update_begin(struct mak4_update_schedule *schedule, int kind,
    uint64_t ticket);

void
mak4_update_invalidate(struct mak4_update_schedule *schedule);

int
mak4_update_coverage(struct mak4_update_schedule *schedule);

void
mak4_update_cancel(struct mak4_update_schedule *schedule);
```

## Description

A schedule queues each kind of work one time, however many requests arrive.
A schedule also records whether the window coverage needs a new query.
Start with a zeroed `struct mak4_update_schedule`.
Use the schedule on the main thread.

The two kinds of work are independent:

- `MAK4_UPDATE_MEASURE`: Measure the panel.

- `MAK4_UPDATE_FRAMES`: Read the native frames.

### Tickets

1. `mak4_update_request()` asks for work of *kind* and returns a ticket.
2. The caller queues a callback that holds the ticket.
3. The callback gives the ticket to `mak4_update_begin()`.
4. The callback does the work when `mak4_update_begin()` returns 1.

Synchronous work gives the ticket 0 to `mak4_update_begin()`.
Ticket 0 always starts the work and voids the queued ticket.

`mak4_update_cancel()` voids every ticket and clears the coverage mark.

### Coverage

- `mak4_update_request()`: Sets the coverage mark when *coverage_changed* is not 0.

- `mak4_update_invalidate()`: Sets the coverage mark and requests no work.

- `mak4_update_coverage()`: Reports the coverage mark, then clears the mark.

## Return Values

- `mak4_update_request()`: A ticket. 0 when work of *kind* is in the queue.

- `mak4_update_begin()`: 1 when the work must start. 0 when *ticket* is void.

- `mak4_update_coverage()`: 1 when the coverage mark was set. 0 otherwise.

## See Also

- [window-coverage(3)](window-coverage.3)
- [panel(7)](panel.7)
