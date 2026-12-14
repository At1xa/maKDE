Seed unvisited Space owners from native window order.

## Synopsis

```
#include "space-fronts.h"

void mak4_space_seed_fronts(struct mak4_space_state *state, id topology,
    const struct mak4_space_target *targets, size_t count);
pid_t mak4_space_window_owner(id topology,
    const struct mak4_space_target *target, pid_t candidate, int *present);
```

## Description

The host reads screens and managed display topology on the main thread.
**mak4_space_copy_targets** gathers desktop and fullscreen targets in one traversal.
An active-only request keeps all targets if no current Space matches.
A fullscreen target uses the parent ID for activation and the WallSpace ID for placement.

The host records front applications on active Spaces first.
At startup a worker receives unresolved targets and a retained topology snapshot.
The worker writes to a separate state. The main thread merges only missing fronts.

**mak4_space_seed_fronts** preserves existing fronts and checks fullscreen owners in the supplied topology.
If any targets remain unresolved, the function scans windows in front-to-back order.
Only ordinary, nontransparent windows belonging to regular applications qualify.
A fullscreen window can belong to the WallSpace or its parent.

The scan reads application policy once per PID and removes each resolved target from consideration.
The scan stops when every target has a front.

**mak4_space_window_owner** checks the fullscreen owner first.
Otherwise the function searches the target's windows, using the parent Space for fullscreen targets.
The search can continue past the top window to check a candidate.

## Return Values

**mak4_space_window_owner** returns the first eligible PID or zero.
When *present* is non-null, the function records whether the candidate qualifies.

## Tests

**make test-fullscreen-invariants** checks target selection, fullscreen parent matching, missing current Spaces and owner merging.

## See Also

- [Space State](Space-State.md)
- [Spaces](../Overviews/Spaces.md)
- [Performance](../Overviews/Performance.md)
