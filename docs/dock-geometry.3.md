# dock-geometry(3)

Read the native published Dock rectangle.

## Synopsis

```c
#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include "native-geometry.h"

int mak4_dock_geometry_read(struct mak4_dock_geometry *geometry);
```

## Description

The reader obtains the rectangle, reason and orientation published by
WindowServer through `SLSGetDockRectWithOrientation`. The output structure
holds a `CGRect frame` and two `int32_t` fields, `reason` and `orientation`.
The output argument must be nonnull.

Symbol resolution runs once and requires the admitted SkyLight UUID for both
the geometry reader and main-connection function. The reader establishes this
client's native connection before calling the recovered interface.

Null rectangles, nonfinite coordinates, negative dimensions and unwritten
reason or orientation fields reject the result. Zero dimensions are valid:
retired Dock frames can publish an empty rectangle.

The admitted routine is `0x185d56548` in SkyLight UUID
`995bcbdd56563d16bfa10ab357c2a13e`. The recovered signature is
`void(cid, CGRect *, int32_t *, int32_t *)`.

## Return Values

One means the output contains valid geometry. Zero means build admission,
connection establishment or geometry validation failed. Failure leaves the
caller's output unchanged.

## Tests

**make test-dock-daemon** checks isolated native client-registration callbacks
and geometry payloads, malformed requests and callback replacement lifetimes.
The test uses its own compatibility service and preserves user settings.

## Files

- `src/dock/native-geometry.c`: Build admission, symbol resolution and geometry validation.

- `src/dock/native-geometry.h`: Native client-registration message layout.

## See Also

- [dock(7)](dock.7)

## Caveats

Call from client processes only. Never call the client display or connection
APIs from WindowServer. Until role handoff, published geometry describes the
native Dock rather than the replacement panel.
