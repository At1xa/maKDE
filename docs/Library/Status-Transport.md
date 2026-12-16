Authenticated tray control and pixel transport.

`src/menubar/status-transport.c` binds each status owner to the panel through
Mach capabilities. The handshake authenticates the owner process and transfers
control and pixel endpoints. Each packet retains its audit-token checks.

The owner control port is a native main-run-loop Mach source. Default,
event-tracking and modal loops receive commands directly, including while an
earlier command is tracking a popup. Handshake and run-loop delivery share the
same packet decoder.

Stopping an owner invalidates the source and disposes its receive right.
Active callbacks retain the owner until return. A replaced or stopped owner
cannot receive subsequent commands; pending publication retries retain their
own reference until completion.

Host enrollment and metadata callbacks run on the main queue. Queue pressure
retains uncommitted layout and frame state for retry, as described in
[Runtime Failures](../Overviews/Runtime-Failures.md).

## Tests

**make test-status-transport** checks sandboxed endpoints, host and owner
replacement, pixels and bidirectional queue recovery.

**make test-status-transport-app** checks AppKit rendering, action masks,
accessibility, menu actions and native restoration.

**make test-status-transport** runs own-process checks in **make test-suite**.
The fixture sends a second command during nested tracking callbacks, checks retry
scheduling and verifies host offer lifetime without native popups or live app
changes. **make test-status-transport-live** and **make test-status-transport-app**
run the privileged cross-process `task_for_pid` offer and AppKit checks in
**make test-live**.

## See Also

- [Tray](../Overviews/Tray.md)
- [Status Items](../Overviews/Status-Items.md)
