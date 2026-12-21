Send each owner the frames of its sources once.

## Synopsis

```
#import <Foundation/Foundation.h>
#include "source-layout.h"

@interface MKDSourceLayouts : NSObject
- (void)publish:(NSDictionary *)layouts
    sender:(BOOL (^)(NSString *port, NSArray *frames))sender;
- (void)forgetPort:(NSString *)port;
- (void)clear;
@end

#include <CoreFoundation/CoreFoundation.h>
#include "source-layout.h"

CFDictionaryRef
mkd_layout_placement(CFTypeRef window, CFTypeRef frame, CFTypeRef tray_frame,
    CFTypeRef scale, CFTypeRef spacing, CFTypeRef popup, CFTypeRef cell,
    int visible, int drawn);

int
mkd_layout_has_window(CFArrayRef placements, CFTypeRef window);
```

## Description

A `MKDSourceLayouts` object remembers the frames last delivered to each owner port.
Use the object on the main thread.

`publish:sender:` takes the frames for each port and does three things:

1. Forgets every port that *layouts* lacks.
2. Calls *sender* for each port whose frames differ from the delivered frames.
3. Remembers the frames of a port when *sender* returns YES.

*sender* receives the rectangle and the cell size of a frame as strings.

`forgetPort:` forgets one port.
`clear` forgets all ports.
Each of the two stops a publish in progress.
So does a nested call of `publish:sender:`.

### Placements

`mkd_layout_placement()` returns the dictionary for one source.

| Argument | Required |
| --- | --- |
| *window*, *frame*, *scale* | yes |
| *tray_frame*, *spacing*, *popup*, *cell* | no, NULL is valid |
| *visible*, *drawn* | yes, as flags |

`mkd_layout_has_window()` tells whether *placements* has an entry for *window*.

## Return Values

`mkd_layout_placement()` returns a new dictionary.
The caller releases the dictionary.

`mkd_layout_has_window()` returns 1 for yes and 0 for no.

## Files

- `src/panel/source-layout.h`: Placement helper declarations.

- `src/panel/tray-item-view.c`: `MKDSourceLayouts`, placement dictionary construction and key helpers.

## See Also

- [Retired Keys](Retired-Keys.md)
- [Panel](../Overviews/Panel.md)
