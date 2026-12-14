The hosted tray windows that fade with the panel.

## Synopsis

```
#include <objc/runtime.h>
#include <stdint.h>
#include "fade-sources.h"

id mak4_fade_sources_create(void);
int mak4_fade_sources_update(id sources, id surfaces);
id mak4_fade_sources_windows(id sources, uint64_t space);
void mak4_fade_sources_set_pending(id sources, int pending);
```

## Description

The panel host publishes the list of hosted tray windows for the Dock fade hook.
A Dock animation frame reads the published list and sends no message.
Use these functions on the main thread.

`mak4_fade_sources_update()` takes a dictionary of surface arrays keyed by owner PID.
The host accepts a window that passes four tests:

1. The surface is a dictionary describing a hosted window, with no raster flag or a numeric false flag.
2. The context and window IDs are positive whole numbers that fit in 32 bits.
3. Only one PID declares the window.
4. WindowServer reports that PID as the owner of the window.

The host asks WindowServer about the declared windows only, on screen or off.
The host repeats the query when the declarations change or a previous result omitted a window.
If the query fails, the host keeps only verified windows whose declared owner has not changed.
The next update retries the query.

`mak4_fade_sources_windows()` returns one line per accepted window in ascending window ID order.
Each line holds the window ID, a space character and *space*.
The result is empty when *space* is 0.

A change to the accepted window IDs marks publication pending.
The host calls `mak4_fade_sources_set_pending()` with zero after successful publication.

## Return Values

`mak4_fade_sources_create()` returns an autoreleased object or nil on failure.
`mak4_fade_sources_update()` returns nonzero while publication is pending.
`mak4_fade_sources_windows()` returns an autoreleased string or nil on failure.

## See Also

- [Panel](../Overviews/Panel.md)
- [Terms](../Overviews/Terms.md)
