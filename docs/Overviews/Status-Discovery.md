Logical status-item identity and server-window ownership.

macOS status items can live in a real WindowServer window or a synthetic AppKit
scene window, so **mak4** tracks logical items separately from window IDs.
Run **make test-status-lifecycle AUTO_INSTALL=0** to inspect retirement and restoration in
an isolated process.

Status discovery must distinguish logical items from server windows.
On build `26B131`, local and scene items have different ownership paths.
The own-process census runs while mak4 keeps native menu outputs retired.

A local item has a real server window owned by the app PID at layer 25.
Its `_cgsItem` field has no registration object in this state.
A scene item uses synthetic AppKit window numbers above `UINT32_MAX`.
These numbers have no matching row in the server window list.
Scene replicants also use synthetic numbers, and the scene class has no
`_cgsItem` field.

A registration callback alone cannot supply a complete inventory for both paths.
App-side creation and lifecycle identity must cover these items before discovery
can discard its fallback sources.

## Verification

- **make test-status-lifecycle AUTO_INSTALL=0**: Exercises custom and scene status-item lifecycle, retirement and restoration (`tests/status-lifecycle.m`).
- **make test-status-banner AUTO_INSTALL=0**: Checks Control Center scene placement and banner retire guards (`tests/status-banner.m`).

On SkyLight UUID `995bcbdd56563d16bfa10ab357c2a13e`, the 512-byte range
starting at `0x185ca96cc` (SHA-256
`2bcccfed3c5eed60f8f68fa4af95ed28c9f8ea73c2a96777ddfeb83ecbd54d60`) contains the
transactional replicant-registration entry. Static decompilation of this range
alone does not prove a logical-item-to-owner mapping.

## Files

- `src/panel/status-discovery.c`: Fallback owner discovery.

- `src/menubar/status-lifecycle.c`: App-side creation, registration retirement and window lifecycle.

## See Also

- [Status Lifecycle](../Internals/Status-Lifecycle.md)
- [Status Items](Status-Items.md)
- [Research](Research.md)
