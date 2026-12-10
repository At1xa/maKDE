Refuse native strip objects before allocation.

## Synopsis

`dock_frames_retire()`

`dock_frames_restore()`

## Description

While the Plasma panel runs, this patch stops Dock from allocating new strip
tiles or window copies.
No native strip icons appear, while Dock services, Mission Control and Spaces
keep running.

`src/dock/retire.c` replaces `allocWithZone:` on the metaclasses of
`DOCKProcessTile`, `DOCKFileTile` and `DockWindowCopy`. Each scoped allocator
returns `nil` without allocating an object. The native initializer and
deallocator do not run. Unrelated classes retain their allocation behavior.
`dock_frames_restore()` restores each class's original allocator implementation.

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

## Files

- `src/dock/retire.c`, `src/dock/retire.h`: Tile allocation gate, strip window disposal and restoration.

## See Also

- [Dock services](../Overviews/Dock.md)
- [Native analysis](../Overviews/Research.md)

## Caveats

The allocation gate prevents new strip objects. Existing strip windows, detached
floor layers and tiles still require their own disposal and lifecycle replacement.
The gate does not establish complete native Dock-strip retirement.
