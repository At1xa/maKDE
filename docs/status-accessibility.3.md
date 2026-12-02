# status-accessibility(3)

Forward public status-item accessibility actions.

## Synopsis

```c
#include "status-ax-target.h"

void *mak4_status_ax_target(void *root);
int mak4_status_ax_targets(void *root, void *targets, unsigned capacity);
int mak4_status_ax_enabled(void *value);
```

## Description

Call on the main thread with own-process Cocoa accessibility objects.
The C traversal keeps no cached action objects and allocates no heap storage.
The caller supplies an array of object pointers for `mak4_status_ax_targets()`.

`mak4_status_ax_target()` prefers the root's explicit action.
Otherwise the function selects a unique action among the root's accessibility
children, stopping descent at each action.
Selection rejects multiple action targets rather than guessing.
Traversal is limited to 256 objects and 16 descendant levels.
Cycles, repeated objects and oversized trees fail closed.

`mak4_status_ax_targets()` uses the same traversal to enumerate all actions
in accessibility-child order. An incomplete traversal copies no partial list.

`mak4_status_ax_enabled()` checks control enablement for views and public
accessibility enablement for other accessibility objects.
Disabled controls remain disabled.
Missing enablement selectors do not disable an otherwise valid object.

### Owner metadata and action identity

The Cocoa bridge in `status-accessibility.c` preserves an explicit root label
and otherwise uses the unique target's label.
Single press-action items keep their existing slot action. A single slider or
incrementor publishes a child to preserve its role and adjustment actions.
A multi-control item publishes `axControls`: each control has an opaque identity,
label, native role, scalar value, enabled state and frame in the rendered root.

Identities belong to the current owner root. A weak map preserves identity while
the same action object remains present. Replacement objects receive new identities.
Publication prunes targets outside the current tree. An action request resolves
its identity against a fresh traversal, so removal and replacement reject stale
requests even before replacement metadata reaches the host.

`remote-ax` takes `ITEM` for the unique action or menu, and `ITEM CONTROL` for
a published child action. `ITEM CONTROL increment` and `ITEM CONTROL decrement`
forward public adjustment actions. Other action names are rejected. A child
request cannot bypass a newly attached menu.

The owner preserves the scoped current mouse event and native button dispatch.
Application exceptions reject the action and restore the prior event.

### Keyboard navigation

`src/menubar/status-navigation.c` cycles published control identities with
Tab, Shift-Tab and Left or Right. Space and Return activate the focused
identity through the same owner action context. Reordering preserves focus;
removal or replacement invalidates activation until navigation selects a new
control. Disabled controls are skipped in both directions; an all-disabled
list clears focus. A retained identity string keeps no action object alive.

The module uses the published descriptor list for both focus and activation,
so targets omitted from metadata cannot shift the selected action.
**make test-status-navigation** checks reordering, replacement, reverse cycling
and disabled controls.

### Panel children

`tray-accessibility.m` exposes a group with individual public accessibility
children for multi-control metadata. Child objects keep their identity across
label, enabled-state and frame changes. Geometry follows the panel slot without
another owner request. Hidden, withdrawn and off-Space slots reject activation.

A removed child also rejects activation when a client still retains its old
accessibility object. Existing native menus and single-action slots keep their
previous behavior. Neither path creates a native status backing.

## Return Values

`mak4_status_ax_target()` returns a borrowed action object or null.

`mak4_status_ax_targets()` returns the copied target count, or -1 for an invalid,
incomplete or oversized tree or insufficient caller storage.
Targets belong to the current accessibility tree; do not retain the list as an
activation cache.

`mak4_status_ax_enabled()` returns 1 for an enabled object and 0 for a disabled
or null object.

## Tests

**make test-status-ax-target** checks traversal, disabled controls, multiple
targets, caller capacity and cycles.

**make test-tray-accessibility** checks child navigation, role and value
forwarding, geometry, identity reuse, replacement and disabled or withdrawn actions.

**make test-status-accessibility-runtime** loads the real runtime and retires a
custom owner with two controls. The fixture forwards both child actions and rejects
disabled and stale requests. A single slider forwards increment and decrement,
preserves the current event and rejects disabled or removed targets. Restoration returns the original window model and view parent.
The fixture checks zero layer-25 source windows throughout retirement.

**make probe-status-swiftui-accessibility** checks the real retired SwiftUI
button's metadata, popup action and moved-slot anchoring.
See [status-swiftui-probe(8)](status-swiftui-probe.8).

## See Also

- [status-lifecycle(9)](status-lifecycle.9)

## Caveats

The adapter forwards press, increment and decrement actions. Other accessibility
operations are not yet forwarded.
Late SwiftUI accessibility activation and live VoiceOver acceptance remain
separate checks. The runtime fixture does not establish cross-Space placement.
