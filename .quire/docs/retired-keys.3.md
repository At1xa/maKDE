list the keys of a cache that are not current

## SYNOPSIS

```
#include <CoreFoundation/CoreFoundation.h>
#include "retired-keys.h"

CFArrayRef
mak4_retired_dictionary_keys(CFDictionaryRef retained,
    CFDictionaryRef current);

CFArrayRef
mak4_retired_set_keys(CFDictionaryRef retained, CFSetRef current);
```

## DESCRIPTION

Each function reads the dictionary *retained* and collects every key that *current* lacks.
The caller removes those keys from the cache.

`mak4_retired_dictionary_keys()`
: *current* is a dictionary.

`mak4_retired_set_keys()`
: *current* is a set.

A null *current* makes every key of *retained* obsolete.
Neither function copies a key.
Neither function allocates an array unless a key is obsolete.

## RETURN VALUES

Each function returns a new array of the obsolete keys.
The caller releases the array.
Each function returns NULL in two cases:

1. No key is obsolete.
2. An allocation fails.

## SEE ALSO

composition-cache(3), source-layout(3)

## CAVEATS

NULL does not identify which of the two cases occurred.
After a failed allocation, the cache keeps the obsolete entries until the next call.
