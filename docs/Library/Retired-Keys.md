List the keys of a cache that are not current.

## Synopsis

```
#include <CoreFoundation/CoreFoundation.h>
#include "source-layout.h"

CFArrayRef
mkd_retired_set_keys(CFDictionaryRef retained, CFSetRef current);
```

## Description

`mkd_retired_set_keys()` reads the dictionary *retained* and collects every key that the set *current* lacks.
The caller (`src/panel/panel-host.c`, with `MKDTrayItemView` in `src/panel/tray-item-view.c`) removes those keys from the cache.

A null *current* makes every key of *retained* obsolete.
The function copies no key and allocates no array unless a key is obsolete.

## Return Values

Returns a new array of the obsolete keys, which the caller releases, or NULL when no key is obsolete or an allocation fails.

## See Also

- [Composition Cache](Composition-Cache.md)
- [Source Layout](Source-Layout.md)

## Caveats

NULL does not identify which of the two cases occurred.
After a failed allocation, the cache keeps the obsolete entries until the next call.
