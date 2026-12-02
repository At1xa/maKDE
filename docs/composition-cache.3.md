# composition-cache(3)

Child views, tray state and popup geometry kept on the panel's views.

## Synopsis

```
#import <AppKit/AppKit.h>
#include "composition-cache.h"

NSView *
mak4_panel_child(NSView *parent, NSString *key, NSView *(^create)(void));

void
mak4_panel_remove_children(NSView *parent, NSSet *wanted);

int
mak4_panel_tray_changed(NSView *parent, NSArray *items, NSRect area,
    NSColor *color);

void
mak4_panel_popup_set(NSWindow *window, CGFloat edge, CGFloat spacing);

CGFloat
mak4_panel_popup_edge(NSWindow *window);

CGFloat
mak4_panel_popup_spacing(NSWindow *window);

int
mak4_panel_reveal(NSWindow *window, NSRect base, double amount,
    double height);
```

## Description

Each function keeps state on the view or window that the caller gives.
The state lives as long as that view or window.
Call the functions on the main thread.

### Children

`mak4_panel_child()` returns the subview of *parent* that has the name *key*.
Without such a subview, the function calls *create*, adds the new view to *parent* and stores the view.
With a null *create*, the function only finds a stored view and allocates nothing.

`mak4_panel_remove_children()` removes each stored subview whose key is not in *wanted*.
The function keeps a view that replaces a removed view during the removal.

### Tray

`mak4_panel_tray_changed()` records the *items*, *area* and *color* of the tray.
The result tells whether one of the three differs from the last record.

### Popups

`mak4_panel_popup_set()` records the popup *edge* and *spacing* of *window*.
`mak4_panel_popup_edge()` and `mak4_panel_popup_spacing()` return the two values.

### Reveal

`mak4_panel_reveal()` places *window* for a reveal *amount* from 0 to 1.

| Amount | Frame | Visible |
| --- | --- | --- |
| 1 | *base* | yes |
| between 0 and 1 | *base*, raised | yes |
| 0 | *base*, raised by *height* | no |

The raise is `(1 - amount) * height`, rounded.

## Return Values

- `mak4_panel_child()`: The view. Nil when no view is stored and *create* is null or returns nil.

- `mak4_panel_tray_changed()`: 1 when the record changed. 0 otherwise.

- `mak4_panel_popup_edge()`: The edge. NaN when no edge is set.

- `mak4_panel_popup_spacing()`: The spacing. 0 when no spacing is set.

- `mak4_panel_reveal()`: 1 when the frame or the visibility changed. 0 otherwise.

`mak4_panel_reveal()` changes nothing and returns 0 for a null *window*.
The same applies to an *amount* outside 0 to 1 and to a *height* of 0 or less.

## See Also

- [retired-keys(3)](retired-keys.3)
- [panel(7)](panel.7)
