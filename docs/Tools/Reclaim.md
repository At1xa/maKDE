Release injection mappings after native worker exit.

## Synopsis

**mak4-reclaim --detach** *pid birth code code-size data data-size* [*offered-right*]

**mak4-reclaim --foreground** *pid birth code code-size data data-size* [*offered-right*]

Either form also accepts *bootstrap-id stack stack-size* after *offered-right*.

## Description

After a command completes, the native loader delegates temporary code and
request mappings when its worker has not exited during the short exit check.
The command result remains separate from mapping reclamation.
The helper neither repeats the command nor stops the worker.

The helper acquires the task for *pid* only when the process birth time matches
*birth*, in microseconds since the epoch.
The request at *data* supplies the owned worker thread port name.
The helper copies that right, releases the controller's reference in the
target, and waits for a kernel dead-name notification.
The helper then releases the mappings at *code* and *data* with their sizes.

If *offered-right* is present and nonzero, the helper releases one send
reference in the target after worker exit and before mapping reclamation.
The owner's retained session reference remains intact.

An exception with an unconfirmed worker uses the same C cleanup directly
on the loader's original task right before propagating the exception.
The loader waits for worker exit, so restoration cannot overtake a timed-out
command that is still running.
The reply deadline ends command polling but does not end lifetime ownership.
Target exit ends the wait without requiring mapping reclamation.

The status controller transfers the offered reference before executing the
injected handshake, using the original borrowed task.
A rejected task identity leaves the reference with the offering controller.
After transfer, the offering controller never releases that reference again.

If pthread creation has not published a worker port, the helper checks the
request every 100 ms.
The check ends when a worker port or creation failure is published.
If the target exits, its mappings need no reclamation.

### Bootstrap and modes

When *bootstrap-id* is nonzero, the helper also owns bootstrap cleanup.
The helper waits for the creator's `started` publication before terminating
that thread and freeing its stack.
The thread's kernel identity is matched within the validated target task.
The loader leaves the bootstrap alive during this handoff, including when
the worker has already finished before the creator publishes completion.
Zero values for all three bootstrap arguments delegate no bootstrap.

If the loader cannot terminate a completed bootstrap, the loader delegates
cleanup rather than freeing code or request storage that thread may use.
Unconfirmed cleanup waits for termination to succeed or the thread to exit.

**--detach** returns after starting an independent cleanup process.
The loader closes inherited descriptors and redirects standard descriptors
to `/dev/null` before starting the helper.
**--foreground** waits for reclamation in the calling process.
The probe uses this mode to check the result.

## Environment

- **MAK4_RECLAIMER**: Loader-side override of the helper executable path.
  Without the variable, the loader uses `mak4-reclaim` beside its executable.
  Temporary injection test controllers use the override.

## Files

- `src/inject/reclaim.c`: Mapping ownership, thread exit checks and helper launch.

- `src/inject/reclaim-main.c`: Helper command and detached process.

- `src/inject/request.h`: Request layout shared with the native loader and bootstrap.

## Exit Status

Foreground mode exits zero after successful reclamation or target exit.
An identity mismatch also exits zero without touching the current process.
Reclamation failures exit nonzero and are reported to syslog.
Invalid arguments exit two.

Detached mode reports launch of the cleanup process, not completed reclamation.
The loader reports helper-launch failure and retains unconfirmed mappings.

## See Also

- [Inject Reclaim Probe](Inject-Reclaim-Probe.md)
- [Runtime Failures](../Overviews/Runtime-Failures.md)

## Caveats

This helper owns delegated code, request mappings, the worker thread right
and the optional offered send reference and bootstrap stack.
