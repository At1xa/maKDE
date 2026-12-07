Logical status-item identity and server-window ownership.

macOS status items can live in a real WindowServer window or a synthetic AppKit
scene window, so **mak4** tracks logical items separately from window IDs.
Run **make probe-status-owner-census AUTO_INSTALL=0** to inspect both paths in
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

- **make probe-status-owner-census AUTO_INSTALL=0**: Creates the system-selected scene item and records its AppKit fields.
  The census matches each window number against the server list.
  Matching records include the server ID, owner PID and layer.

- **build/status-owner-census --local**: Creates a local item after checking the existing item contract and
  initializer encoding. The local probe records the same fields as the default probe.

Both probes remove their own item on exit.
Output is in `build/probe/status-owner-census/own.PID.txt`.

The exact-build REA input is SkyLight UUID
`995bcbdd56563d16bfa10ab357c2a13e`.
The 512-byte range starting at `0x185ca96cc` has SHA-256
`2bcccfed3c5eed60f8f68fa4af95ed28c9f8ea73c2a96777ddfeb83ecbd54d60`.
The range contains the transactional replicant-registration entry.
REA reads its assembly and pseudocode as a raw ARM64 input.
The decompilation has unresolved callees and adjacent-function warnings;
this output does not prove a logical-item-to-owner mapping by itself.

- **luajit scripts/rea-macho-range.lua** *image address length output*: Copies an exact virtual-address range from a thin 64-bit Mach-O image.
  The extractor checks load-command and file-backed segment bounds, then prints the image
  UUID and the extracted bytes' SHA-256.
  This allows REA to inspect code from cache images whose absent link-edit data
  prevents direct import.

## Files

- `src/panel/status-discovery.c`: Fallback owner discovery.

- `src/menubar/status-registration.c`: Local registration retirement.

- `src/menubar/status-lifecycle.c`: App-side creation and window lifecycle.

- `scripts/status-owner-census.c`: Own-process ownership probe.

- `scripts/rea-macho-range.lua`: Bounded code extraction for REA.

## See Also

- [Status Lifecycle](../Internals/Status-Lifecycle.md)
- [Status Items](Status-Items.md)
- [Research](Research.md)
