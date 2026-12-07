Dispatch and cancel fallback accessibility menu actions.

## Synopsis

`src/panel/menu-actions.h`

## Description

The fallback menu view uses one `mak4_menu_actions` to own queued AX requests.
The owner serializes calls to the C API; AX requests run on the selected queue.
A null queue selects the global interactive queue, where cancellation can run
while a press waits in the target application's tracking loop.

- mak4_menu_actions_create(): Allocates the state, dispatch group and retained queue. Returns null on
  allocation or mutex initialization failure.

- mak4_menu_actions_press(): Retains the target, withdraws the previous request and queues AXPress.
  A withdrawn request that has not reached dispatch sends no AX action.
  The worker sets a one-second messaging timeout before sending the press.

- mak4_menu_actions_cancel(): Withdraws pending presses. For a dispatched press, queues AXCancel on
  that target's menu children. Repeated cancellation sends no further requests.
  A press already in flight cannot be withdrawn from AppKit's event loop.

- mak4_menu_actions_wait(): Waits until the supplied dispatch deadline. Returns nonzero when all pending
  requests have completed; a timeout leaves the requests alive.

- mak4_menu_actions_free(): Cancels the current request and releases storage after pending workers
  complete. The caller must make no further calls using that state.
  Destruction does not wait on the caller's thread.

`src/panel/ax-menu-view.c` keeps Cocoa drawing, hit testing and runtime-owner
commands separate from AX action lifetime. The owner's native AX menu bar
remains authoritative; the fallback view adds no duplicate AX elements.

## See Also

- [Panel](../Overviews/Panel.md)
- [Menu Ownership](../Overviews/Menu-Ownership.md)
