#include <CoreFoundation/CoreFoundation.h>

#include "retired-keys.h"

struct scan {
	CFTypeRef current;
	CFMutableArrayRef retired;
	int set, failed;
};

static void
visit(const void *key, const void *value, void *context)
{
	struct scan *scan = context;
	int present;

	(void)value;
	if (scan->failed)
		return;
	present = scan->current && (scan->set ?
	    CFSetContainsValue(scan->current, key) :
	    CFDictionaryContainsKey(scan->current, key));
	if (present)
		return;
	if (!scan->retired)
		scan->retired = CFArrayCreateMutable(NULL, 0,
		    &kCFTypeArrayCallBacks);
	if (!scan->retired) {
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

CFArrayRef
mak4_retired_dictionary_keys(CFDictionaryRef retained, CFDictionaryRef current)
{
	return retired_keys(retained, current, 0);
}

CFArrayRef
mak4_retired_set_keys(CFDictionaryRef retained, CFSetRef current)
{
	return retired_keys(retained, current, 1);
}
