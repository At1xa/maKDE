# space-state(3)

Retain panel owners and docking poses for live Spaces.

## Synopsis

`#include <CoreFoundation/CoreFoundation.h>`

`#include <stdint.h>`

`#include <sys/types.h>`

`#include "src/panel/space-state.h"`

`void mak4_space_retain(struct mak4_space_state *state, struct mak4_docking *docking, CFSetRef keys);`

`CFStringRef mak4_space_fronts(const struct mak4_space_state *state);`

`void mak4_space_forget_pid(struct mak4_space_state *state, pid_t pid);`

`void mak4_space_clear(struct mak4_space_state *state);`

`double mak4_space_reveal(struct mak4_space_state *state, const char *key, uint64_t space, int refresh);`

`void mak4_space_reveals_invalidate(struct mak4_space_state *state);`

`void mak4_space_reveals_reset(struct mak4_space_state *state);`

## Description

The panel records the front application and selected layout owner for each
native menu-Space target key.
The state starts zeroed and is used only on the host's main thread.

**mak4_space_retain** removes owner entries and saved docking poses whose
keys are absent from a valid, nonempty set of current target keys.
A null or empty set preserves all state, since a transient topology failure
must not discard the user's surviving Space state.
Removing the current docking target clears its current pose too.
The next measure adopts the surviving current desktop.

**mak4_space_set_front** records an application's PID for a target key.
**mak4_space_front** and **mak4_space_owner** return zero for unknown keys.
**mak4_space_select_owner** uses a saved front when available, otherwise
the caller's fallback, and records that selection.
**mak4_space_count** reports the number of retained target entries.

**mak4_space_fronts** returns a retained string in the existing
`KEY=PID KEY=PID` wire format, sorted by key.
Targets without a front are omitted.
The caller releases the returned string.

**mak4_space_forget_pid** clears both owner fields matching an exiting PID.
**mak4_space_clear** frees every target entry and can be called repeatedly.
Allocation failure aborts rather than publishing partial state.

**mak4_space_reveal** returns the cached reveal amount for a target and Space.
An unknown or changed Space starts hidden and reads the admitted getter.
A nonzero *refresh* forces a read; invalid values preserve the last amount.
The cache accepts only amounts from zero through one.

**mak4_space_reveals_invalidate** preserves amounts and forces the next read.
**mak4_space_reveals_reset** also clears every amount to hidden.
Target pruning and **mak4_space_clear** release reveal state with owner state.

## Tests

**make test-space-state AUTO_INSTALL=0** checks pruning, surviving poses,
empty topology, deterministic publication, owner exit and reveal cache lifecycle.
One thousand transient target keys are created and removed while the
retained target count stays at one.

**make test-space-reveal AUTO_INSTALL=0** checks image admission, invalid amounts
and symbol lookup reuse.

## Files

- `src/panel/space-state.c`: Owner storage, publication and live-target retention.

- `src/panel/space-reveal.c`: Admitted client reveal getter.

- `src/panel/docking.c`: Saved poses and pruning by target key.

- `tests/space-state.c`: Own-process state and lifetime checks.

## See Also

- [spaces(7)](spaces.7)
- [update-schedule(3)](update-schedule.3)
- [tests(8)](tests.8)
