Draining and unloading rebuilt WindowServer runtimes.

When a developer rebuilds the WindowServer dylib, **mak4** drains active
requests, releases GPU resources and unloads the old image without restarting
WindowServer.
Run **make test-server-unload AUTO_INSTALL=0** to verify the unload cycle in an
isolated process.

A replacement WindowServer runtime retires the previous image before loading
its replacement. Retirement restores menu output production and drag geometry,
removes blur hooks and stops the previous image's request channel.

The loader reapplies saved output retirement before a status or trace request
against a replacement image. Only an explicit output restore or a new output
retirement command supersedes the saved command. Saved records from another
WindowServer process are ignored.

The channel in `src/menubar/server-channel.c` owns its directory descriptor,
dispatch source and queue. Source cancellation closes the descriptor and drops
the source's reference to the image's call group. Each queued request enters
the same group until the request handler returns.

The shared unload sequence waits a grace second and drains the call group.
GPU timing and cache-eviction callbacks enter that group. The final main-queue
check refuses retirement while blur hooks or drag hooks remain.

After the group drains, `mak4_kawase_destroy` releases cached textures, shader
pipelines, timestamp buffers, noise textures and render-thread records. The
runtime deletes its pthread key. The continuation pages remain mapped because
the tail continuations can still be executing native instructions; those pages
contain no pointers into the retired image.

The unload sequence queues only system functions after its final callback,
then drops the load references. The image contains no Objective-C metadata or
thread-local variables.

Images predating the retirement command keep their restore-only path. The
loader cannot add unloading support to an image already mapped by an older
build. Per-app menu and tray runtimes still contain Objective-C metadata and
require migration before unloading.

## Validation

- **make test-windowserver-replace AUTO_INSTALL=0**: Checks saved retirement replay before status and trace requests, explicit
  restore, replacement settings and stale records without a live server.

- **make test-server-unload AUTO_INSTALL=0**: Loads the actual WindowServer runtime in the test process, retires the
  runtime, drains the channel and checks dyld's image list. Repeats the cycle
  three times with the same path.

- **make probe-kawase-hook AUTO_INSTALL=0**: Checks the renderer against the KWin model and exact restored native output.

- **make probe-kawase-unload AUTO_INSTALL=0**: Loads the runtime into the CARenderer probe and runs renderer comparisons
  with active GPU resources. Retires the image and checks that the image is
  unmapped. A subsequent render equals stock output exactly.

## Files

- `src/menubar/server-channel.c`: Request ownership, cancellation and unload scheduling.

- `src/menubar/kawase.c`: Renderer resources and final release.

- `src/windowserver.c`: Retires the previous runtime during replacement.

## See Also

- [Reclaim](../Tools/Reclaim.md)
- [Runtime Failures](Runtime-Failures.md)
- [Blur](Blur.md)
