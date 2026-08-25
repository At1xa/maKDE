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

static size_t
deduplicate(uint32_t *ids, size_t count)
{
	size_t index, unique = 0;

	if (count)
		qsort(ids, count, sizeof(*ids), compare);
	for (index = 0; index < count; index++)
		if (!unique || ids[index] != ids[unique - 1])
			ids[unique++] = ids[index];
	return unique;
}

/* Requests the union of two sorted, duplicate-free lists. */
static int
submit(struct mak4_menu_window_set *windows, const uint32_t *menu,
    size_t nmenu, const uint32_t *extra, size_t nextra, uint32_t connection,
    mak4_menu_window_request request)
{
	uint32_t *merged;
	size_t i = 0, j = 0, n = 0, capacity;

	capacity = nmenu + nextra;
	if (capacity > UINT32_MAX)
		return -1;
	if (capacity > windows->merged_capacity) {
		if (!(merged = realloc(windows->merged,
		    capacity * sizeof(*merged))))
			return -1;
		windows->merged = merged;
		windows->merged_capacity = capacity;
	}
	while (i < nmenu || j < nextra) {
		if (j == nextra || (i < nmenu && menu[i] < extra[j]))
			windows->merged[n++] = menu[i++];
		else if (i == nmenu || extra[j] < menu[i])
			windows->merged[n++] = extra[j++];
		else
			windows->merged[n++] = menu[i++], j++;
	}
	if (!request || request(connection, n ? windows->merged : NULL,
	    (uint32_t)n))
		return -1;
	windows->registered = 1;
	return 0;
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
	size_t count = 0, unique, capacity;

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
	unique = deduplicate(windows->scratch, count);
	if (unique == windows->count &&
	    (!unique || !memcmp(windows->ids, windows->scratch,
	    unique * sizeof(*windows->ids))))
		return 0;
	if (submit(windows, windows->scratch, unique, windows->extra,
	    windows->extra_count, connection, request))
		return -1;
	ids = windows->ids;
	capacity = windows->capacity;
	windows->ids = windows->scratch;
	windows->capacity = windows->scratch_capacity;
	windows->count = unique;
	windows->scratch = ids;
	windows->scratch_capacity = capacity;
	return 1;
}

int
mak4_menu_windows_extra(struct mak4_menu_window_set *windows,
    const uint32_t *ids, size_t count, uint32_t connection,
    mak4_menu_window_request request)
{
	uint32_t *extra;
	size_t unique, capacity;

	if (!reserve(windows, count))
		return -1;
	if (count)
		memcpy(windows->scratch, ids, count * sizeof(*ids));
	unique = deduplicate(windows->scratch, count);
	if (unique == windows->extra_count &&
	    (!unique || !memcmp(windows->extra, windows->scratch,
	    unique * sizeof(*windows->extra))))
		return 0;
	if (submit(windows, windows->ids, windows->count, windows->scratch,
	    unique, connection, request))
		return -1;
	extra = windows->extra;
	capacity = windows->extra_capacity;
	windows->extra = windows->scratch;
	windows->extra_capacity = windows->scratch_capacity;
	windows->extra_count = unique;
	windows->scratch = extra;
	windows->scratch_capacity = capacity;
	return 1;
}

int
mak4_menu_windows_contains(const struct mak4_menu_window_set *windows,
    uint32_t window)
{
	return windows->count && bsearch(&window, windows->ids, windows->count,
	    sizeof(*windows->ids), compare) != NULL;
}

int
mak4_menu_windows_extra_contains(const struct mak4_menu_window_set *windows,
    uint32_t window)
{
	return windows->extra_count && bsearch(&window, windows->extra,
	    windows->extra_count, sizeof(*windows->extra), compare) != NULL;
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
	free(windows->extra);
	free(windows->merged);
	memset(windows, 0, sizeof(*windows));
}
