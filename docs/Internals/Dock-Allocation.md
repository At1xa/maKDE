Refuse native strip objects before allocation.

## Synopsis

**make test-dock-allocation AUTO_INSTALL=0**

## Description

While the Plasma panel runs, this patch stops Dock from allocating new strip
tiles or window copies.
No native strip icons appear, while Dock services, Mission Control and Spaces
keep running.

`src/dock/lifecycle.c` replaces `allocWithZone:` on the metaclasses of
`DOCKProcessTile`, `DOCKFileTile` and `DockWindowCopy`. Each scoped allocator
returns `nil` without allocating an object. The native initializer and
deallocator do not run. Unrelated classes retain their allocation behavior.
Restoration restores each class's original allocator implementation.

The gate admits the native class through its constructor selector and full
Objective-C type encoding, then checks the allocator encoding
`@24@0:8^{_NSZone=}16`. An inherited allocator receives a method on the target
metaclass; the shared superclass method is unchanged. No private structure
offsets or instruction addresses select the gate.

### Native contract

Dock on macOS 27.2.1, build 26B131, has arm64e UUID
`C53975B1-2956-3ED4-B699-D4CE2E6A602C` and executable SHA-256
`522c82e356484f3efca80f08b9720ba074a7ec8e6c06e4cf64426182032b7ece`.

`DOCKProcessTile dealloc` occupies `0x1000494f0` through `0x100049573`.
The method calls its superclass deallocator at `0x10004955c`.
That path obtains the tile's Dock owner and calls `CFSetRemoveValue` at
`0x100028064`. A raw allocated tile has no initialized owner, so releasing
that object is unsafe.

The native process-tile caller allocates with `objc_alloc` at `0x10004d7b4`,
then invokes the initializer at `0x10004d7f4`. Returning `nil` from the scoped
allocator prevents both construction and deallocation of an unfinished tile.

### Own-process fixture

`tests/dock-allocation.c` includes the production gate and checks four
installation and restoration cycles. Each cycle blocks `objc_alloc`, `alloc`,
`allocWithZone:`, `new` and inherited-subclass allocation. No object initializer
or deallocator runs during the refused allocations. An unrelated class still
allocates normally; restoration permits initialization and normal destruction.

### Background input comparison

`dock_lifecycle_control()` accepts `frames-input-restore`,
`frames-input-retire` and `frames-input-status`. Restore forwards the latest
native background-event mask and shape, including subsequent updates. Retire
clears that mask and shape and resumes suppression. Allocation, window ordering
and Dock rectangle gates remain active in both modes.

A refused native mask change preserves the preceding mode. The own-process
allocation fixture also checks these controls, independent connection routing,
latest-state forwarding and failure rollback. These controls do not establish
which native gesture service consumes the background-event region.

## Files

- `build/probe/dock-allocation-26B131/`: Exact-build Objective-C metadata, caller assembly and REA instruction results.

## See Also

- [Dock services](../Overviews/Dock.md)
- [Native analysis](../Overviews/Research.md)

## Caveats

The allocation gate prevents new strip objects. Existing strip windows, detached
floor layers and tiles still require their own disposal and lifecycle replacement.
The gate does not establish complete native Dock-strip retirement.
