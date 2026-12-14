Queue one measure and one frame update at a time.

## Synopsis

```
#include <stdint.h>
#include "update-schedule.h"

enum { MKD_UPDATE_MEASURE, MKD_UPDATE_FRAMES, MKD_UPDATE_COUNT };

uint64_t
mkd_update_request(struct mkd_update_schedule *schedule, int kind,
    int coverage_changed);

int
mkd_update_begin(struct mkd_update_schedule *schedule, int kind,
    uint64_t ticket);

void
mkd_update_invalidate(struct mkd_update_schedule *schedule);

int
mkd_update_coverage(struct mkd_update_schedule *schedule);

void
mkd_update_cancel(struct mkd_update_schedule *schedule);
```

## Description

A schedule queues each kind of work one time, however many requests arrive.
A schedule also records whether the window coverage needs a new query.
Start with a zeroed `struct mkd_update_schedule`.
Use the schedule on the main thread.

The two kinds of work are independent:

- `MKD_UPDATE_MEASURE`: Measure the panel.

- `MKD_UPDATE_FRAMES`: Read the native frames.

### Tickets

1. `mkd_update_request()` asks for work of *kind* and returns a ticket.
2. The caller queues a callback that holds the ticket.
3. The callback gives the ticket to `mkd_update_begin()`.
4. The callback does the work when `mkd_update_begin()` returns 1.

Synchronous work gives the ticket 0 to `mkd_update_begin()`.
Ticket 0 always starts the work and voids the queued ticket.

`mkd_update_cancel()` voids every ticket and clears the coverage mark.

### Coverage

- `mkd_update_request()`: Sets the coverage mark when *coverage_changed* is not 0.

- `mkd_update_invalidate()`: Sets the coverage mark and requests no work.

- `mkd_update_coverage()`: Reports the coverage mark, then clears the mark.

## Return Values

- `mkd_update_request()`: A ticket. 0 when work of *kind* is in the queue.

- `mkd_update_begin()`: 1 when the work must start. 0 when *ticket* is void.

- `mkd_update_coverage()`: 1 when the coverage mark was set. 0 otherwise.

## See Also

- [Window Coverage](Window-Coverage.md)
- [Panel](../Overviews/Panel.md)
