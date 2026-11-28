#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include "window-query.h"

CFArrayRef mak4_window_descriptions(CFArrayRef numbers) {
	CFMutableArrayRef ids;
	CFArrayRef res;
	CFIndex count;
	if (!numbers) return NULL;
	if (!(count = CFArrayGetCount(numbers))) return CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
	if (!(ids = CFArrayCreateMutable(NULL, count, NULL))) return NULL;
	for (CFIndex i = 0; i < count; i++) {
		CFTypeRef num = CFArrayGetValueAtIndex(numbers, i);
		int64_t val;
		if (CFGetTypeID(num) != CFNumberGetTypeID() || !CFNumberGetValue(num, kCFNumberSInt64Type, &val) ||
		    val <= 0 || val > UINT32_MAX) { CFRelease(ids); return NULL; }
		CFArrayAppendValue(ids, (const void *)(uintptr_t)val);
	}
	res = CGWindowListCreateDescriptionFromArray(ids);
	CFRelease(ids);
	return res;
}
