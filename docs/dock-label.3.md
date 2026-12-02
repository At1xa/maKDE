# dock-label(3)

Decode native process-label messages.

## Synopsis

```c
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach.h>
#include <mach/ndr.h>
#include <stdint.h>
#include "label-protocol.h"

const char *mak4_dock_label_decode(const struct mak4_label_request *request,
    CFStringRef *text);
```

## Description

The decoder validates the recovered HIServices process-label request before
reading its out-of-line string. The request and output pointers must be nonnull.
The caller authenticates the audit trailer and destroys the Mach message after
decoding; the decoder does not own the out-of-line allocation.

The envelope must use message ID `0x17925`, size 116, one out-of-line descriptor,
the native NDR representation and label slot 1. Descriptor size and payload
length must agree and must not exceed one mebibyte. An empty payload clears
the label and succeeds with null text.

A nonempty payload starts with `alea`, kind zero and a 64-bit UTF-16 character
count. The decoder requires enough bytes for that count and creates a string
from little-endian UTF-16. Unused bytes after the serialized string are allowed,
as in the native page-backed allocation.

The wire layout follows `_DSSetProcessLabel` in HIServices UUID
`d0411616d58f31329ee0d4234e59c6bf`. Compile-time checks enforce the recovered
message size and descriptor, process-serial and flags offsets.

## Return Values

Null means success. Successful nonnull text belongs to the caller and must be
released. A nonnull return is a borrowed diagnostic string; failure resets
text to null.

## Tests

**make test-label-protocol** checks Unicode surrogate pairs, clear messages,
malformed envelopes, truncated counts and size limits.
**make test-dock-daemon** verifies independent native badge messages and their
lifetime through the isolated compatibility service.

## Files

- `src/dock/label-protocol.c`: Envelope validation and string decoding.

- `src/dock/label-protocol.h`: Native label-protocol message layout and decoder declaration.

## See Also

- [dock(7)](dock.7)
