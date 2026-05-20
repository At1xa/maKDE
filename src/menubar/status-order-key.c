#include <CoreFoundation/CoreFoundation.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>

#include "status-order-key.h"

uint64_t
mak4_status_order_key(void *item, uint32_t window, uint64_t fallback)
{
	const void *key = sel_registerName("mak4StatusOrderSequence");
	CFNumberRef stored;
	uint64_t sequence = window ? window : fallback;

	if (!item)
		return sequence;
	stored = (CFNumberRef)objc_getAssociatedObject(item, key);
	if (stored) {
		CFNumberGetValue(stored, kCFNumberSInt64Type, &sequence);
		return sequence;
	}
	if (!sequence)
		return 0;
	stored = CFNumberCreate(NULL, kCFNumberSInt64Type, &sequence);
	if (!stored)
		abort();
	objc_setAssociatedObject(item, key, (id)stored,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	CFRelease(stored);
	return sequence;
}
