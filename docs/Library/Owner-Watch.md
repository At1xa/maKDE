Call a block when an owner process exits.

## Synopsis

```
#include <sys/types.h>
#include "owner-watch.h"

struct mak4_owner_watch *
mak4_owner_watch_update(struct mak4_owner_watch *old, pid_t pid,
    void (^exited)(const struct mak4_owner_watch *));

void
mak4_owner_watch_stop(struct mak4_owner_watch *watch);
```

## Description

A watch calls a block on the main queue when one process exits.
The panel host keeps one watch for each owner with menu or tray content.
The exit removes all of that content, as the termination of an app does.
A late notice from an exiting owner therefore leaves no content behind.
The host stops the watch when the owner retires its last content.

Call both functions on the main queue.

`mak4_owner_watch_update()` returns the watch for *pid*.

- Same process: The function returns *old*. *old* keeps the block that *old* holds.

- Other process: The function stops *old* and returns a new watch that calls *exited*.

*old* watches the same process when the PID and a nonzero birth time are equal.

`mak4_owner_watch_stop()` cancels *watch*.
The queued handlers run first.
The function then releases the block and the watch.
The function ignores a null watch and a stopped watch.

The *exited* block receives the watch that fired.
A stopped watch can fire one more time.
Compare the argument with the current watch before the removal of an owner.

## Return Values

`mak4_owner_watch_update()` returns the watch.
The function stops *old* and returns NULL in three cases:

1. *pid* is not positive.
2. *exited* is NULL.
3. An allocation fails.

## See Also

- [Panel](../Overviews/Panel.md)
- [Terms](../Overviews/Terms.md)
