# status-launch(3)

Own status-injection subprocesses through panel shutdown.

## Synopsis

`#include <Foundation/Foundation.h>`

`#include "src/panel/status-launch.h"`

`struct mak4_status_launches *mak4_status_launches_create(void);`

`int mak4_status_launch(struct mak4_status_launches *launches, NSString *root, NSString *state, pid_t pid, void (^finished)(int success));`

`void mak4_status_launches_stop(struct mak4_status_launches *launches);`

## Description

Each panel host owns a launch session used only on the main thread.
Creation returns null on allocation failure.
Launching returns nonzero after starting a subprocess and zero on failure.

Before starting the status controller, the launcher appends the target PID
to `status.pids` under the same file lock used for owner removal.
A record failure prevents injection.
The record remains available for restoration even if the command fails.

Completion runs on the main run loop and reports success only when the command
succeeded and the target's birth time still matches.
The host clears its pending launch and allows a failed rebind to retry on
a later owner notice.

Stop marks the session stopped, prevents later icon-to-status stages and
waits for launched subprocesses to exit while servicing the main run loop.
The C helper `mak4_runloop_poll()` runs pending work with a zero run-loop
timeout, then pauses for one millisecond. A timed enclosing run can lose its
timeout when a callback drains a longer nested run. Polling without that
timeout keeps shutdown and completion-driven stops able to return.

The running status transport remains available during this drain.
Stopped sessions do not invoke the caller's completion block.
Stop releases the session, and null is accepted.
Queued completion blocks retain the session until discarded.

mak4 drains the host's process supervisor on shutdown (src/panel/process.c).
Drain sends TERM and waits up to 30 seconds without sending KILL.
If the host remains alive, drain returns failure and retains its PID record.
Other supervised processes keep the ordinary TERM-then-KILL stop policy.

`mak4 panel off` waits for host shutdown before restoring recorded status
owners, so a pending subprocess cannot publish a new status record after
restoration starts.
If a native injection times out with a worker still running, its controller
waits for that worker's exit before returning the exception.
The host's drain therefore retains ownership through late target work too.

## Tests

**make test-status-launch AUTO_INSTALL=0** uses disposable subprocesses to
check pending records, shutdown during each stage, suppressed callbacks,
failure reporting and a fresh session after stop.
The test also stops a session from its completion callback.
The C run-loop fixture runs a longer nested call inside a poll, then checks
that the poll returns and later queued work runs. A two-second alarm bounds
the regression: the former timed poll remains asleep in this case.

**make test-panel-process AUTO_INSTALL=0** checks that a drain timeout
retains the live child and its ownership record.

## Files

- `src/panel/status-launch.m`: Foundation subprocess handling and launch-session lifetime.

- `src/panel/status-record.c`: Locked append and removal of restoration PIDs.

- `src/panel/runloop-poll.c`: Run pending main-loop work without a nesting-sensitive timeout.

- `tests/status-launch.m`: Disposable icon and status subprocess fixtures.

## See Also

- [owner-watch(3)](owner-watch.3)
- [panel(7)](panel.7)
- [runtime-failures(7)](runtime-failures.7)
- [tests(8)](tests.8)
