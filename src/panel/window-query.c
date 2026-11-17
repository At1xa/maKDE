#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../menubar/skylight-build.h"
#include "window-query.h"

static pthread_once_t query_once = PTHREAD_ONCE_INIT;
static struct {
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
	sky.spaces = mkd_skylight_sym("SLSCopySpacesForWindows");
	sky.windows = mkd_skylight_sym("SLSCopyWindowsWithOptionsAndTags");
	sky.bounds = mkd_skylight_sym("SLSGetWindowBounds");
	sky.create_region = dlsym(RTLD_DEFAULT, "CGSNewRegionWithRect");
	sky.set_shape = mkd_skylight_sym("SLSSetWindowEventShape");
}

static int
connection(void)
{
	/* Front discovery runs concurrently with main-thread panel queries. */
	pthread_once(&query_once, resolve_queries);
	return mkd_skylight_conn();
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
mkd_window_descriptions_u32(const uint32_t *wids, size_t count)
{
	CFMutableArrayRef ids;
	CFArrayRef result;
	size_t i;

	if (!count)
		return CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
	if (!wids)
		return NULL;
	/* CoreGraphics expects raw window IDs in a non-retaining array. */
	ids = CFArrayCreateMutable(NULL, (CFIndex)count, NULL);
	if (!ids)
		return NULL;
	for (i = 0; i < count; i++)
		CFArrayAppendValue(ids, (const void *)(uintptr_t)wids[i]);
	result = CGWindowListCreateDescriptionFromArray(ids);
	CFRelease(ids);
	return result;
}

CFArrayRef
mkd_window_descriptions(CFArrayRef numbers)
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
mkd_window_spaces(uint32_t window)
{
	static int warned;
	int client = connection();
	CFArrayRef ids, spaces;

	if (!window)
		return NULL;
	if (!sky.spaces || !client) {
		if (!warned) {
			warned = 1;
			fputs("window-spaces: cannot query Spaces for "
			      "windows\n",
			      stderr);
		}
		return NULL;
	}
	ids = single_number(kCFNumberSInt32Type, &window);
	if (!ids)
		return NULL;
	spaces = sky.spaces(client, 7, ids);
	CFRelease(ids);
	if (!spaces && getenv("MKD_DEBUG"))
		fprintf(stderr, "window-spaces: no Spaces for window %u\n",
		        window);
	return spaces;
}

int
mkd_windows_have_space(const uint32_t *wids, size_t nwids)
{
	int client = connection(), has = 0;
	CFMutableArrayRef arr;
	CFArrayRef spaces;
	size_t i;

	if (!sky.spaces || !client || !wids || !nwids)
		return 1;
	arr = CFArrayCreateMutable(NULL, (CFIndex)nwids,
	                           &kCFTypeArrayCallBacks);
	if (!arr)
		return 1;
	for (i = 0; i < nwids; i++) {
		int32_t v = (int32_t)wids[i];
		CFNumberRef num =
			CFNumberCreate(NULL, kCFNumberSInt32Type, &v);
		if (num) {
			CFArrayAppendValue(arr, num);
			CFRelease(num);
		}
	}
	spaces = CFArrayGetCount(arr) ? sky.spaces(client, 7, arr) : NULL;
	CFRelease(arr);
	if (spaces) {
		CFIndex j, ns = CFArrayGetCount(spaces);
		for (j = 0; j < ns; j++) {
			CFTypeRef val = CFArrayGetValueAtIndex(spaces, j);
			int64_t sv = 0;
			if (val && CFGetTypeID(val) == CFNumberGetTypeID() &&
			    CFNumberGetValue(val, kCFNumberSInt64Type, &sv) &&
			    sv > 0) {
				has = 1;
				break;
			}
		}
		CFRelease(spaces);
	}
	return has;
}

CFArrayRef
mkd_space_window_ids(uint64_t space)
{
	static int warned;
	int client = connection();
	uint64_t set = 0, clear = 0;
	CFArrayRef ids, windows;

	if (!sky.windows || !client) {
		if (!warned) {
			warned = 1;
			fputs("window-spaces: cannot query windows for "
			      "Spaces\n",
			      stderr);
		}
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
mkd_panel_input_region(uint32_t window, CGRect bounds)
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
mkd_window_bounds(uint32_t window, CGRect *bounds)
{
	int client = connection();

	return client && sky.bounds && !sky.bounds(client, window, bounds);
}
