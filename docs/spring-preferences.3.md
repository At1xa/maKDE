# spring-preferences(3)

Maintain native spring-loading preference state.

## Synopsis

```c
#include <CoreFoundation/CoreFoundation.h>
#include "spring-preferences.h"
```

## Description

Initialize storage with `mak4_spring_init()` before starting observation.
The defaults are enabled and a delay of `0.668f`. Call `mak4_spring_stop()`
before releasing the storage. All calls and notification delivery use one run loop.

`mak4_spring_update()` applies already-read preference values. A valid boolean
updates enablement; an absent or invalid boolean preserves the previous value.
Delay resets to `0.668f` on each update. A numeric delay is doubled in single
precision and clamped to a minimum of `0.2f`.

`mak4_spring_refresh()` synchronizes the shared global preference domain and
reads `com.apple.springing.enabled` and `com.apple.springing.delay` for the
current user and any host. Synchronization failure clears `available`.
Successful refresh sets `available` and updates the fields without polling.

`mak4_spring_start()` replaces any previous observer and refreshes immediately.
The notification name must be nonnull. Production uses
`com.apple.springing.prefchanged` on the distributed notification center,
with immediate delivery and no object filter. `mak4_spring_stop()` removes
the observer, releases its notification name and clears availability.

The conversions follow Dock routine `0x100008d14`; observer registration follows
`0x1000120e0`. The module reads shared preferences and never writes user settings.

## Return Values

Start and refresh return 1 when the preference state is available, otherwise 0.
Conversion and teardown functions return no value.

## Tests

**make test-dock-daemon** checks defaults, conversions, clamping and invalid
types. An isolated distributed notification verifies refresh and observer
teardown without changing user preferences.

## Files

- `src/dock/spring-preferences.c`: Preference conversion, reading and observation.

- `src/dock/spring-preferences.h`: Shared state declaration and lifecycle interface.

## See Also

- [dock(7)](dock.7)
