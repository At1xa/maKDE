# hosted-panel(3)

Hosted menu and tray panel input and lifetime.

## Synopsis

`NSPanel *mak4_hosted_panel_create(NSRect frame, const struct Mak4HostedPanelCalls *calls);`

`void mak4_hosted_panel_content(NSPanel *panel, NSView *content);`

`void mak4_hosted_panel_frame(NSWindow *panel, NSRect frame);`

`void mak4_hosted_panel_input(NSPanel *panel, int hosted);`

`void mak4_hosted_current_event(NSEvent *event);`

`int mak4_hosted_panel_clear(void);`

## Description

The module creates a dynamic NSPanel subclass for the loaded runtime.
Menu and tray hosts share unconstrained window placement.
Tray hosts also use custom-content input and composed popup coordinates.
Creation and class disposal run on the main thread.

`mak4_hosted_panel_create()` copies the optional callbacks into the panel.
The pointer callback receives movement, entry and exit events.
The press callback receives left-button presses and releases, plus the last
pointer-event timestamp.
Callbacks remain valid until the panel is destroyed.

`mak4_hosted_panel_content()` stores a weak reference to the custom content.
The C runtime bridge in `src/menubar/weak-ivar.c` registers and loads weak ivars
explicitly; weak-layout metadata alone does not provide weak stores.
Content must remain in the panel's window to receive retargeted events.

The panel retargets mouse presses, releases and drags to the nearest content
point within the native status-item bounds.
Command-modified events retain native dragging behavior.
The early local monitor retargets tracking-loop events until release.
Closing or destroying the panel removes that monitor.

`mak4_hosted_current_event()` updates AppKit's current event only when the
setter has the expected method encoding.
Retargeted presses use this path before dispatch to the content.

`mak4_hosted_panel_frame()` sets the panel's composed frame.
An empty frame uses native screen-coordinate conversion.
A nonempty frame anchors popup coordinates at the item's position in the
replacement panel.
Windows outside this module are ignored.

`mak4_hosted_panel_input()` keeps hosted custom content visible to AppKit's
occlusion handling.

`mak4_hosted_panel_clear()` disposes the class after every panel has gone,
including autorelease references.
Call after owner callbacks and autorelease pools have drained.
A retained panel delays disposal until a later call.
Creation after disposal registers a fresh class.

## Return Values

`mak4_hosted_panel_create()` returns a new panel, or nil if class or panel
allocation fails.

`mak4_hosted_panel_clear()` returns zero while panels still use the class and
one after disposal, including repeated calls without a class.

## Files

- `src/menubar/hosted-panel.m`: Dynamic panel class, retargeting and monitor cleanup.

- `src/menubar/weak-ivar.c`: Explicit weak-reference storage for dynamic classes.

- `tests/hosted-panel.m`: Geometry, event preservation, weak content, monitor cleanup and class lifetime.

- `tests/menubar-status.m`: Tracking-loop release and native item restoration.

## See Also

- [Tray slots](status-slot.3)
- [tray(7)](tray.7)
- [status lifecycle](status-lifecycle.9)
