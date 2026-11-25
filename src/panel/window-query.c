#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>

#include "window-query.h"

CFArrayRef
mak4_window_descriptions(CFArrayRef numbers)
{
	CFMutableArrayRef ids;
	CFArrayRef result;
	CFTypeRef number;
	CFIndex i, count;
	int64_t value;

	if (!numbers)
		return NULL;
	count = CFArrayGetCount(numbers);

	if (!count)
		return CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
	ids = CFArrayCreateMutable(NULL, count, NULL);
	if (!ids)
		return NULL;
	for (i = 0; i < count; i++) {
		number = CFArrayGetValueAtIndex(numbers, i);
		if (CFGetTypeID(number) != CFNumberGetTypeID() ||
		    !CFNumberGetValue(number, kCFNumberSInt64Type, &value) ||
		    value <= 0 || value > UINT32_MAX) {
			CFRelease(ids);
			return NULL;
		}
		CFArrayAppendValue(ids, (const void *)(uintptr_t)value);
	}
	result = CGWindowListCreateDescriptionFromArray(ids);
	CFRelease(ids);
	return result;
}
