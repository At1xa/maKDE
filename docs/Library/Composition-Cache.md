Child views, tray state and popup geometry kept on the panel's views.

## Synopsis

```
#include <CoreGraphics/CoreGraphics.h>
#include <objc/runtime.h>
#include "composition-cache.h"

id
mkd_panel_child(id parent, id key, id (^create)(void));

void
mkd_panel_transfer_children(id from_parent, id to_parent, const char *prefix);

void
mkd_panel_remove_children(id parent, id wanted);

int
mkd_panel_tray_changed(id parent, id items, CGRect area, id color);

void
mkd_panel_popup_set(id window, CGFloat edge, CGFloat spacing);

CGFloat
mkd_panel_popup_edge(id window);

CGFloat
mkd_panel_popup_spacing(id window);
```

## Description

Each function keeps state on the view or window that the caller gives.
The state lives as long as that view or window.
Call the functions on the main thread.

### Children

`mkd_panel_child()` returns the subview of *parent* whose identifier is *key*.
Without such a subview, the function calls *create*, sets the identifier, adds the new view to *parent* and stores the view.
With a null *create*, the function only finds an existing subview and allocates nothing.

`mkd_panel_transfer_children()` moves stored subviews from *from_parent* to *to_parent*.
When *prefix* is non-null, only keys starting with *prefix* move.
Any distinct view already stored under the same key in *to_parent* is removed before the moved view is added.

`mkd_panel_remove_children()` removes each stored subview whose key is not in *wanted*.
The function keeps a view that replaces a removed view during the removal.

### Tray

`mkd_panel_tray_changed()` records the *items*, *area* and *color* of the tray.
The result tells whether one of the three differs from the last record.

### Popups

`mkd_panel_popup_set()` records the popup *edge* and *spacing* of *window*.
`mkd_panel_popup_edge()` and `mkd_panel_popup_spacing()` return the two values.

## Return Values

- `mkd_panel_child()`: The view. Nil when no view is found and *create* is null or returns nil.

- `mkd_panel_tray_changed()`: 1 when the record changed. 0 otherwise.

- `mkd_panel_popup_edge()`: The edge. NaN when no edge is set.

- `mkd_panel_popup_spacing()`: The spacing. 0 when no spacing is set.

## Files

- `src/panel/composition-cache.h`: Composition cache declarations.

- `src/panel/source-layout.c`: Associated-object storage, child view management, tray change tracking and popup geometry.

## See Also

- [Retired Keys](Retired-Keys.md)
- [Panel](../Overviews/Panel.md)
