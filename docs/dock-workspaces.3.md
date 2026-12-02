# dock-workspaces(3)

Validate and count published ordinary desktops.

## Synopsis

```c
#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include "native-spaces.h"

int mak4_dock_workspace_count(CFArrayRef displays, int32_t *count);
int mak4_dock_workspace_read(int32_t *count);
```

## Description

The parser counts ordinary desktops in a managed-display snapshot. Each display
must have a nonempty `Spaces` array of dictionaries. Each Space must have a
nonnegative numeric `type` and a positive numeric `id64`.

Only type zero contributes to the count. Fullscreen and tiled Spaces do not
count as ordinary desktops. Duplicate desktop identifiers reject the snapshot,
as do malformed data, an empty result and counts exceeding `INT32_MAX`.
A CoreFoundation set tracks the validated desktop identifiers.

The reader obtains a fresh snapshot through `SLSCopyManagedDisplaySpaces`.
Symbol resolution runs once and admits both that routine and the main-connection
function through the shared SkyLight UUID check. The recovered Dock contract
at `0x100064658` counts `allUserSpaces`, excluding fullscreen and tiled Spaces.

Both output pointers must be nonnull. No snapshot is cached between calls,
so desktop creation and removal are reflected in the next successful read.

## Return Values

One means the output contains the ordinary desktop count. Zero means the
snapshot, native connection or image admission was unavailable or invalid.
Both functions reset the output count to zero before checking input.

## Tests

**make test-dock-daemon** covers multiple displays, fullscreen exclusion,
changed snapshots, malformed values and duplicate identifiers. The isolated
workspace RPC is compared with the independent native HIServices count.

## Files

- `src/dock/native-spaces.c`: Snapshot validation and native reading.

- `src/dock/native-spaces.h`: Snapshot validation and native reading declarations.

## See Also

- [dock-geometry(3)](dock-geometry.3)
- [dock(7)](dock.7)

## Caveats

Call the native reader from client processes only. Never call client display
or connection APIs from WindowServer. Admission requires SkyLight UUID
`995bcbdd56563d16bfa10ab357c2a13e`.
