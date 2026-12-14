Retain panel owners and docking poses for live Spaces.

## Synopsis

```
#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include <sys/types.h>
#include "space-state.h"

void mak4_space_retain(struct mak4_space_state *state,
    struct mak4_docking *docking, CFSetRef keys);
pid_t mak4_space_front(const struct mak4_space_state *state, const char *key);
pid_t mak4_space_owner(const struct mak4_space_state *state, const char *key);
void mak4_space_set_front(struct mak4_space_state *state, const char *key,
    pid_t pid);
pid_t mak4_space_select_owner(struct mak4_space_state *state, const char *key,
    pid_t fallback);
int mak4_space_merge_fronts(struct mak4_space_state *destination,
    const struct mak4_space_state *source);
void mak4_space_forget_pid(struct mak4_space_state *state, pid_t pid);
void mak4_space_clear(struct mak4_space_state *state);
double mak4_space_reveal_default(struct mak4_space_state *state,
    const char *key, uint64_t space, int refresh, double fallback);
void mak4_space_reveals_invalidate(struct mak4_space_state *state);
void mak4_space_reveals_reset(struct mak4_space_state *state);
```

## Description

The panel records the front application and selected layout owner for each
native menu-Space target key. Each state starts zeroed and belongs to one thread at a time.

**mak4_space_retain** removes owner entries and saved docking poses whose
keys are absent from a valid, nonempty set of current target keys.
A null or empty set preserves all state during a transient topology failure.
Removing the current docking target clears its current pose too.
The next measurement adopts the surviving current desktop.

**mak4_space_set_front** records an application's PID for a target key.
**mak4_space_front** and **mak4_space_owner** return zero for unknown keys.
**mak4_space_select_owner** uses a saved front when available, otherwise
the caller's fallback, and records that selection.

**mak4_space_merge_fronts** fills missing destination fronts from the source.
The function returns nonzero if any front changed.
**mak4_space_forget_pid** clears both owner fields matching an exiting PID.
**mak4_space_clear** frees every target entry and can be called repeatedly.

**mak4_space_reveal_default** reads the reveal amount for an unknown or changed Space.
A nonzero *refresh* forces a read.
The cache accepts only amounts from zero through one.
A failed read returns *fallback* and leaves the entry invalid for the next call.

**mak4_space_reveals_invalidate** marks every entry invalid.
**mak4_space_reveals_reset** also clears every amount to zero.
Target pruning and **mak4_space_clear** release reveal state with owner state.

## Tests

**make test-fullscreen-invariants** checks owner merging, fallback selection and reveal recovery.
**make test-panel-reveal** checks live fullscreen reveal reads against an existing fullscreen app or TextEdit via Accessibility.

## See Also

- [Space Fronts](Space-Fronts.md)
- [Spaces](../Overviews/Spaces.md)
- [Update Schedule](Update-Schedule.md)
- [Tests](../Tools/Tests.md)
