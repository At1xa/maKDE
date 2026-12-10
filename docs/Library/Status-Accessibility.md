Forward public status-item accessibility actions.

## Synopsis

```c
#include "status-ax.h"

id mak4_status_accessibility(id view, int menu);
id mak4_status_accessibility_request(const char *request);
int mak4_status_accessibility_request_context(id view, int menu, id request,
                                              long window,
                                              void (^set_event)(NSEvent *),
                                              BOOL (^present)(void));
int mak4_status_navigate(id root, unsigned long type, unsigned keycode,
                         unsigned long flags, long window,
                         void (^set_event)(NSEvent *));
```

## Description

Call on the main thread with own-process Cocoa accessibility objects.
`src/menubar/status-ax.c` traverses the view's accessibility tree up to
16 descendant levels to select action targets, build owner metadata, forward
control actions and handle keyboard navigation.
`mak4_status_accessibility()` prefers an explicit root label and otherwise uses
the unique target's label.
`mak4_status_accessibility_request_context()` and `mak4_status_navigate()` retain
a scoped mouse or keyboard event on the active slot.

### Owner metadata and action identity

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

`mak4_status_navigate()` in `src/menubar/status-ax.c` cycles published control identities with
Tab, Shift-Tab and Left or Right. Space and Return activate the focused
identity through the same owner action context. Reordering preserves focus;
removal or replacement invalidates activation until navigation selects a new
control. Disabled controls are skipped in both directions; an all-disabled
list clears focus. A retained identity string keeps no action object alive.

The module uses the published descriptor list for both focus and activation,
so targets omitted from metadata cannot shift the selected action.

### Panel children

`src/panel/tray-accessibility.c` exposes a group with individual public accessibility
children for multi-control metadata. Child objects keep their identity across
label, enabled-state and frame changes. Geometry follows the panel slot without
another owner request. Hidden, withdrawn and off-Space slots reject activation.

A removed child also rejects activation when a client still retains its old
accessibility object. Existing native menus and single-action slots keep their
previous behavior. Neither path creates a native status backing.

## Return Values

`mak4_status_accessibility()` returns an action-metadata dictionary or `nil`.

`mak4_status_accessibility_request()` decodes `remote-ax` tokens into an array or `nil`.

`mak4_status_accessibility_request_context()` and `mak4_status_navigate()` return 1 when handled and 0 otherwise.

## Tests

**make test-status-extended-input AUTO_INSTALL=0** checks keyboard control
navigation, reordering, replacement, reverse cycling and disabled controls.

**make test-status-accessibility-runtime AUTO_INSTALL=0** loads the real runtime and retires a
custom owner with two controls. The fixture forwards both child actions and rejects
disabled and stale requests. A single slider forwards increment and decrement,
preserves the current event and rejects disabled or removed targets. Restoration returns the original window model and view parent.
The fixture checks zero layer-25 source windows throughout retirement.

## See Also

- [Status Lifecycle](../Internals/Status-Lifecycle.md)

## Caveats

The adapter forwards press, increment and decrement actions. Other accessibility
operations are not yet forwarded.
Late SwiftUI accessibility activation and live VoiceOver acceptance remain
separate checks. The runtime fixture does not establish cross-Space placement.
