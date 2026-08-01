#include <CoreGraphics/CoreGraphics.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "menu-window-set.h"

static int
number(CFDictionaryRef info, CFStringRef key, int64_t *value)
{
	CFTypeRef number = CFDictionaryGetValue(info, key);

	return number && CFGetTypeID(number) == CFNumberGetTypeID() &&
	    CFNumberGetValue(number, kCFNumberSInt64Type, value);
}

static int
identifier(CFDictionaryRef info, uint32_t *window)
{
	int64_t value;

	if (!number(info, kCGWindowNumber, &value) || value <= 0 ||
	    value > UINT32_MAX)
		return 0;
	*window = (uint32_t)value;
	return 1;
}

static int
compare(const void *a, const void *b)
{
	uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;

	return (x > y) - (x < y);
}

static int
reserve(struct mak4_menu_window_set *windows, size_t count)
{
	size_t capacity;
	uint32_t *scratch;

	if (count < windows->scratch_capacity)
		return 1;
	if (windows->scratch_capacity > SIZE_MAX / 2)
		return 0;
	capacity = windows->scratch_capacity ?
	    windows->scratch_capacity * 2 : 4;
	if (capacity > UINT32_MAX)
		capacity = UINT32_MAX;
	if (count >= capacity || capacity > SIZE_MAX / sizeof(*scratch))
		return 0;
	scratch = realloc(windows->scratch, capacity * sizeof(*scratch));
	if (!scratch)
		return 0;
	windows->scratch = scratch;
	windows->scratch_capacity = capacity;
	return 1;
}

int
mak4_menu_windows_refresh(struct mak4_menu_window_set *windows,
    CFArrayRef snapshot, uint32_t connection, mak4_menu_window_request request)
{
	CFDictionaryRef info;
	CFTypeRef name;
	CFIndex i, length;
	int64_t layer;
	uint32_t window, *ids;
	size_t count = 0, unique = 0, index, capacity;

	if (!snapshot)
		return -1;
	length = CFArrayGetCount(snapshot);
	for (i = 0; i < length; i++) {
		info = CFArrayGetValueAtIndex(snapshot, i);
		name = CFDictionaryGetValue(info, kCGWindowName);
		if (!name || !CFEqual(name, CFSTR("Menubar")) ||
		    !number(info, kCGWindowLayer, &layer) || layer != 24 ||
		    !identifier(info, &window))
			continue;
		if (!reserve(windows, count))
			return -1;
		windows->scratch[count++] = window;
	}
	if (count)
		qsort(windows->scratch, count, sizeof(*windows->scratch),
		    compare);
	for (index = 0; index < count; index++)
		if (!unique ||
		    windows->scratch[index] != windows->scratch[unique - 1])
			windows->scratch[unique++] = windows->scratch[index];
	if (unique == windows->count &&
	    (!unique || !memcmp(windows->ids, windows->scratch,
	    unique * sizeof(*windows->ids))))
		return 0;
	if (!request || request(connection, unique ? windows->scratch : NULL,
	    (uint32_t)unique))
		return -1;
	ids = windows->ids;
	capacity = windows->capacity;
	windows->ids = windows->scratch;
	windows->capacity = windows->scratch_capacity;
	windows->count = unique;
	windows->scratch = ids;
	windows->scratch_capacity = capacity;
	windows->registered = 1;
	return 1;
}

int
mak4_menu_windows_contains(const struct mak4_menu_window_set *windows,
    uint32_t window)
{
	return windows->count && bsearch(&window, windows->ids, windows->count,
	    sizeof(*windows->ids), compare) != NULL;
}

CFDictionaryRef
mak4_menu_window_visible(CFArrayRef snapshot, uint32_t window)
{
	CFDictionaryRef info;
	CFTypeRef visible;
	CFIndex i, count;
	uint32_t candidate;
	double value;

	if (!snapshot)
		return NULL;
	count = CFArrayGetCount(snapshot);
	for (i = 0; i < count; i++) {
		info = CFArrayGetValueAtIndex(snapshot, i);
		if (!identifier(info, &candidate) || candidate != window)
			continue;
		visible = CFDictionaryGetValue(info, kCGWindowIsOnscreen);
		if (visible == kCFBooleanTrue)
			return info;
		if (visible && CFGetTypeID(visible) == CFNumberGetTypeID() &&
		    CFNumberGetValue(visible, kCFNumberDoubleType, &value) &&
		    value != 0)
			return info;
	}
	return NULL;
}

void
mak4_menu_windows_stop(struct mak4_menu_window_set *windows,
    uint32_t connection, mak4_menu_window_request request)
{
	if (windows->registered && request)
		request(connection, NULL, 0);
	free(windows->ids);
	free(windows->scratch);
	memset(windows, 0, sizeof(*windows));
}
