/* Requires CoreFoundation. NULL: no obsolete keys or allocation failure. */
#ifndef MAK4_RETIRED_KEYS_H
#define MAK4_RETIRED_KEYS_H

#ifdef __cplusplus
extern "C" {
#endif

CFArrayRef mak4_retired_dictionary_keys(CFDictionaryRef retained,
    CFDictionaryRef current) CF_RETURNS_RETAINED;
CFArrayRef mak4_retired_set_keys(CFDictionaryRef retained,
    CFSetRef current) CF_RETURNS_RETAINED;

#ifdef __cplusplus
}
#endif
#endif
