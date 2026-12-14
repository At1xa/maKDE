Tell whether a window covers a region of the screen.

## Synopsis

```
#include <CoreGraphics/CoreGraphics.h>
#include "spaces.h"

CGRect
mak4_coverage_region(CGRect panel, CGRect screen,
    const char *location, double distance);

double
mak4_coverage_primary_height(void);

CFArrayRef
mak4_space_coverage_windows(uint64_t space);

int
mak4_coverage_owner_eligible(pid_t pid);

int
mak4_coverage_needed(CFDictionaryRef configuration);

CFArrayRef
mak4_background_coverage(CFDictionaryRef configuration);

int
mak4_window_covers(CFDictionaryRef info, CGRect region,
    double primary_height);

int
mak4_windows_cover(CFArrayRef windows, CGRect region,
    double primary_height);
```

## Description

With adaptive opacity, the opacity of the panel depends on whether a window covers the panel.
The functions list the windows and apply the rule.

### Panel geometry

`mak4_coverage_region()` moves the panel inward by *distance* and intersects
the result with *screen*. A `bottom` location moves upward; other locations
move downward. A disjoint region returns a zero rectangle.

`mak4_coverage_primary_height()` returns the top edge of AppKit's first screen,
the shared reference for Cocoa and window-list coordinates. No screen returns zero.

### The list

`mak4_space_coverage_windows()` (`src/menubar/surface.c`) returns descriptions for ordered-in and sticky
windows on *space*, including windows on inactive Spaces. The list omits desktop elements and uses the keys of `CGWindowListCopyWindowInfo`.

`mak4_coverage_owner_eligible()` returns 1 for running regular applications
(`activationPolicy == 0`, not hidden, positive PID other than the caller).

`mak4_coverage_needed()` tells whether *configuration* needs the list.
*configuration* does not need the list in two cases:

1. The key `panelCovered` is present.
2. The value of `opacityMode` is `opaque` or `translucent`.

`mak4_background_coverage()` returns the list when *configuration* needs the list.

### The rule

`mak4_window_covers()` tells whether the window *info* covers *region*.
A window covers *region* when the window passes four tests:

1. The layer is 0.
2. The alpha is above 0.
3. The bounds are not empty.
4. The bounds intersect *region*.

The origin of *region* is at the bottom left.
*primary_height* is the height of the primary display.
The function uses *primary_height* to flip the bounds of the window.

During minimization the Dock can move the window-list bounds over the panel.
For a matching window with a valid ID, the function also checks the live layout
bounds when available. A tile crossing the panel alone does not count.

`mak4_windows_cover()` tells whether one window of *windows* covers *region*.

## Return Values

- `mak4_space_coverage_windows()`: A new array. The caller releases the array.

- `mak4_background_coverage()`: A new array. NULL when *configuration* does not need the list.

`mak4_coverage_owner_eligible()`, `mak4_coverage_needed()`,
- `mak4_window_covers()`, `mak4_windows_cover()`: 1 for yes. 0 for no, for a null argument and for an empty *region*.

## See Also

- [Update Schedule](Update-Schedule.md)
- [Panel](../Overviews/Panel.md)

## Caveats

Call `mak4_space_coverage_windows()` and `mak4_background_coverage()` in a client process only.
Do not make the query in WindowServer.
