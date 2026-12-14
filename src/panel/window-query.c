#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "../menubar/skylight-build.h"
#include "window-query.h"

static pthread_once_t query_once = PTHREAD_ONCE_INIT;
static struct {
	int (*connection)(void);
	CFArrayRef (*spaces)(int, uint32_t, CFArrayRef);
	CFArrayRef (*windows)(int, uint32_t, CFArrayRef, uint32_t, uint64_t *,
	                      uint64_t *);
	int (*bounds)(int, uint32_t, CGRect *);
	int (*create_region)(const CGRect *, CFTypeRef *);
	void (*set_shape)(int, uint32_t, CFTypeRef);
} sky;

static void
resolve_queries(void)
{
	sky.connection = mak4_skylight_sym("SLSMainConnectionID");
	sky.spaces = mak4_skylight_sym("SLSCopySpacesForWindows");
	sky.windows = mak4_skylight_sym("SLSCopyWindowsWithOptionsAndTags");
	sky.bounds = mak4_skylight_sym("SLSGetWindowBounds");
	sky.create_region = dlsym(RTLD_DEFAULT, "CGSNewRegionWithRect");
	sky.set_shape = mak4_skylight_sym("SLSSetWindowEventShape");
}

static int
connection(void)
{
	/* Front discovery runs concurrently with main-thread panel queries. */
	pthread_once(&query_once, resolve_queries);
	return sky.connection ? sky.connection() : 0;
}

static CFArrayRef
single_number(CFNumberType type, const void *value)
{
	CFNumberRef number = CFNumberCreate(NULL, type, value);
	CFArrayRef array;

	if (!number)
		return NULL;
	array = CFArrayCreate(NULL, (const void **)&number, 1,
	                      &kCFTypeArrayCallBacks);
	CFRelease(number);
	return array;
}

CFArrayRef
mak4_window_descriptions(CFArrayRef numbers)
{
	CFMutableArrayRef ids;
	CFArrayRef result;
	CFIndex i, count;

	if (!numbers)
		return NULL;
	count = CFArrayGetCount(numbers);
	if (!count)
		return CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);

	/* CoreGraphics expects raw window IDs in a non-retaining array. */
	ids = CFArrayCreateMutable(NULL, count, NULL);
	if (!ids)
		return NULL;
	for (i = 0; i < count; i++) {
		CFNumberRef number = CFArrayGetValueAtIndex(numbers, i);
		int64_t window;

		if (!number || CFGetTypeID(number) != CFNumberGetTypeID() ||
		    !CFNumberGetValue(number, kCFNumberSInt64Type, &window) ||
		    window <= 0 || window > UINT32_MAX) {
			CFRelease(ids);
			return NULL;
		}
		CFArrayAppendValue(ids, (const void *)(uintptr_t)window);
	}
	result = CGWindowListCreateDescriptionFromArray(ids);
	CFRelease(ids);
	return result;
}

CFArrayRef
mak4_window_spaces(uint32_t window)
{
	int client = connection();
	CFArrayRef ids, spaces;

	if (!sky.spaces || !client) {
		fputs("window-spaces: cannot query Spaces for windows\n",
		      stderr);
		return NULL;
	}
	ids = single_number(kCFNumberSInt32Type, &window);
	if (!ids)
		return NULL;
	spaces = sky.spaces(client, 7, ids);
	CFRelease(ids);
	if (!spaces)
		fprintf(stderr, "window-spaces: no Spaces for window %u\n",
		        window);
	return spaces;
}

CFArrayRef
mak4_space_window_ids(uint64_t space)
{
	int client = connection();
	uint64_t set = 0, clear = 0;
	CFArrayRef ids, windows;

	if (!sky.windows || !client) {
		fputs("window-spaces: cannot query windows for Spaces\n",
		      stderr);
		return NULL;
	}
	if (!space)
		return NULL;
	ids = single_number(kCFNumberSInt64Type, &space);
	if (!ids)
		return NULL;
	windows = sky.windows(client, 0, ids, 2, &set, &clear);
	CFRelease(ids);
	return windows;
}

int
mak4_panel_input_region(uint32_t window, CGRect bounds)
{
	CFTypeRef region = NULL;
	int client = connection();

	if (!window || !client || !sky.create_region || !sky.set_shape ||
	    sky.create_region(&bounds, &region) || !region)
		return -1;
	sky.set_shape(client, window, region);
	CFRelease(region);
	return 0;
}

int
mak4_window_bounds(uint32_t window, CGRect *bounds)
{
	int client = connection();

	return client && sky.bounds && !sky.bounds(client, window, bounds);
}
