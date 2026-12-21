Own status-injection subprocesses through panel shutdown.

## Synopsis

`#include <Foundation/Foundation.h>`

`#include "src/panel/status-launch.h"`

`struct mkd_status_launches *mkd_status_launches_create(void);`

`int mkd_status_launch(struct mkd_status_launches *launches, NSString *root, NSString *state, pid_t pid, void (^finished)(int success));`

`void mkd_status_launches_stop(struct mkd_status_launches *launches);`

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

`mkd_status_launches_stop()` cancels pending exit notifications and waits
synchronously for each child. The main run loop does not run during this wait.
The session removes a finished child before calling its completion block,
so the block can stop the session without waiting for the same child twice.
The remaining children receive no completion callbacks.

Stop accepts NULL. Each dispatch source retains the session until cancellation
finishes.

mkd drains the host's process supervisor on shutdown (`src/panel/process.c`).
Drain sends TERM and waits up to 30 seconds without sending KILL.
If the host remains alive, drain returns failure and retains its PID record.
Other supervised processes keep the ordinary TERM-then-KILL stop policy.

`mkd -p 0` waits for host shutdown before restoring recorded status
owners, so a pending subprocess cannot publish a new status record after
restoration starts.
If a native injection times out with a worker still running, its controller
waits for that worker's exit before returning the exception.
The host's drain therefore retains ownership through late target work too.

## Tests

**make test-process-lifecycle** checks startup tokens, owner exit notifications
and record removal. Disposable children exercise shutdown with pending work,
failure reporting and a fresh session after stop.
The test stops a session from a completion callback while a second child is
pending.
The test also checks that a drain timeout retains the live child and its
ownership record.

## Files

- `src/panel/status-launch.c`: Foundation subprocess handling, locked PID records and launch-session lifetime.

- `src/panel/status-launch.h`: Restoration PID record helpers.

- `tests/process-lifecycle.c` and `tests/process-lifecycle-child.c` check the launcher and drain supervisor with disposable subprocesses.

## See Also

- [Owner Watch](Owner-Watch.md)
- [Panel](../Overviews/Panel.md)
- [Runtime Failures](../Overviews/Runtime-Failures.md)
- [Tests](../Tools/Tests.md)
