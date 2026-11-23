#include <CoreFoundation/CoreFoundation.h>
#include "retired-keys.h"

struct scan { CFTypeRef current; CFMutableArrayRef retired; int set, failed; };

static void
visit(const void *key, const void *value, void *context)
{
	struct scan *scan = context;
	(void)value;
	if (scan->failed || (scan->current && (scan->set ?
	    CFSetContainsValue(scan->current, key) : CFDictionaryContainsKey(scan->current, key))))
		return;
	if (!scan->retired && !(scan->retired = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks))) {
		scan->failed = 1;
		return;
	}
	CFArrayAppendValue(scan->retired, key);
}

static CFArrayRef
retired_keys(CFDictionaryRef retained, CFTypeRef current, int set)
{
	struct scan scan = {current, NULL, set, 0};
	if (retained && CFDictionaryGetCount(retained))
		CFDictionaryApplyFunction(retained, visit, &scan);
	return scan.retired;
}

CFArrayRef mak4_retired_dictionary_keys(CFDictionaryRef r, CFDictionaryRef c) {
	return retired_keys(r, c, 0);
}
CFArrayRef mak4_retired_set_keys(CFDictionaryRef r, CFSetRef c) {
	return retired_keys(r, c, 1);
}
