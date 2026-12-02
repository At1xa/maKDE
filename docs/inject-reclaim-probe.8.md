# inject-reclaim-probe(8)

Test mapping reclamation after worker exit.

## Synopsis

**make probe-inject-reclaim AUTO_INSTALL=0**

## Description

The probe allocates two mappings in its own process and starts a pthread.
The pthread publishes an owned thread send right and returns.
A thread-local destructor waits one second before the kernel thread exits.

An independent process checks the target PID and birth time, acquires the
target task and copies the worker send right.
The process waits for kernel thread exit before releasing both mappings.
The target checks that the mappings stay readable while the worker lives
and disappear after the independent process finishes.
The probe also checks release of exactly one offered send reference while
preserving the owner's retained reference.

The target runs the own-process experiment and the production helper in
foreground and detached modes.
Detached mode also checks that the launcher returns while the worker still
lives and before either mapping is released.

A second probe starts a raw Mach bootstrap thread with a one-second delay
before publishing its creation result.
Cleanup must return within half a second while the thread and its mappings
remain alive.
After publication, the helper terminates the bootstrap and frees its stack,
code and request mappings and one offered reference.
The probe covers both pending-worker cleanup and cleanup requested before
creator publication with no pending worker.

The probe also injects one bootstrap-termination failure in the loader's
cleanup call and verifies that the helper reclaims the stack and mappings.
Unconfirmed-disposition cases wait in the calling process rather than
delegating to the helper, including a failed first termination attempt.

The probe uses public Mach interfaces and touches no desktop application.
The probe executable has debugger and get-task-allow entitlements for the
own-process experiment.

## Files

- `scripts/inject-reclaim-probe.c`: Probe and independent cleanup process.

- `scripts/inject-reclaim-probe.plist`: Probe entitlements.

- `scripts/inject-bootstrap-probe.c`: Delayed bootstrap publication and stack ownership probe.

- `build/probe/inject-reclaim.txt`: Result and elapsed time.

- `build/probe/inject-bootstrap.txt`: Delayed bootstrap cleanup results.

## Exit Status

The probe exits zero when reclamation follows worker exit.
An allocation, identity, task, thread or mapping check failure exits nonzero.

## See Also

- [runtime-failures(7)](runtime-failures.7)
- [tests(8)](tests.8)

## Caveats

The probe does not test process exit during handoff.
The injection smoke test checks a real command timeout with a late target
write and two seconds of native teardown.
The exception must return after worker exit and offered-reference cleanup,
before simulated restoration writes its final state.
Successful commands still return before delayed teardown.
Target exit during an unconfirmed call must return promptly.

