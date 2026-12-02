# source-layout(3)

Send each owner the frames of its sources once.

## Synopsis

```
#import <Foundation/Foundation.h>
#include "source-layout.h"

@interface MAK4SourceLayouts : NSObject
- (void)publish:(NSDictionary *)layouts
    sender:(BOOL (^)(NSString *port, NSArray *frames))sender;
- (void)forgetPort:(NSString *)port;
- (void)clear;
@end

#include <CoreFoundation/CoreFoundation.h>
#include "source-layout-state.h"

CFDictionaryRef
mak4_layout_placement(CFTypeRef window, CFTypeRef frame, CFTypeRef scale,
    CFTypeRef spacing, CFTypeRef popup, CFTypeRef cell, int visible,
    int drawn);

int
mak4_layout_has_window(CFArrayRef placements, CFTypeRef window);

struct mak4_layout_snapshot *
mak4_layout_snapshot_create(CFArrayRef frames);

int
mak4_layout_snapshot_matches(const struct mak4_layout_snapshot *snapshot,
    CFArrayRef frames);

void
mak4_layout_snapshot_free(struct mak4_layout_snapshot *snapshot);
```

## Description

A `MAK4SourceLayouts` object remembers the frames last delivered to each owner port.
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

`mak4_layout_placement()` returns the dictionary for one source.

| Argument | Required |
| --- | --- |
| *window*, *frame*, *scale* | yes |
| *spacing*, *popup*, *cell* | no, NULL is valid |
| *visible*, *drawn* | yes, as flags |

`mak4_layout_has_window()` tells whether *placements* has an entry for *window*.

### Snapshots

A snapshot holds the keys and values of a frame array in one allocation.
A snapshot retains the keys and values and copies none.

- `mak4_layout_snapshot_create()`: Makes a snapshot of *frames*.

- `mak4_layout_snapshot_matches()`: Compares a snapshot with *frames*, as Foundation compares objects.

- `mak4_layout_snapshot_free()`: Releases a snapshot.

## Return Values

`mak4_layout_placement()` returns a new dictionary.
The caller releases the dictionary.

`mak4_layout_snapshot_create()` returns NULL when an allocation fails.
`publish:sender:` then sends that port nothing and keeps the remembered frames.

`mak4_layout_has_window()` and `mak4_layout_snapshot_matches()` return 1 for yes and 0 for no.

## See Also

- [retired-keys(3)](retired-keys.3)
- [panel(7)](panel.7)
