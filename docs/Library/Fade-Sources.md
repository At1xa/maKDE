The hosted tray windows that fade with the panel.

## Synopsis

```
#import <Foundation/Foundation.h>
#include <stdint.h>
#include "fade-sources.h"

@interface MAK4FadeSources : NSObject
@property(nonatomic) BOOL publicationPending;
- (BOOL)updateSurfaces:(NSDictionary *)surfaces;
- (NSString *)windowsOnSpace:(uint64_t)space;
@end
```

## Description

A `MAK4FadeSources` object keeps the list of hosted tray windows.
The panel host publishes the list for the Dock fade hook.
A Dock animation frame reads the published list and sends no message.
Use the object on the main thread.

`updateSurfaces:` takes the surfaces that each owner declares, with the PID as the key.
The method accepts a window that passes four tests:

1. The surface is not a raster.
2. The `context` and the `window` of the surface are whole numbers in range.
3. Only one PID declares the window.
4. WindowServer reports that PID as the owner of the window.

The method asks WindowServer about the declared windows only, on screen or off.
The method asks in two cases: the declared windows changed, or WindowServer did not yet report a window.
The level of a window has no effect.

`windowsOnSpace:` returns one line for each accepted window.
A line holds the window ID, a space character and *space*.
The result is empty when *space* is 0.

`publicationPending` becomes YES when the accepted windows change.
The host sets the property to NO after publication of the list.

## Return Values

`updateSurfaces:` returns `publicationPending`.

## See Also

- [Panel](../Overviews/Panel.md)
- [Terms](../Overviews/Terms.md)
