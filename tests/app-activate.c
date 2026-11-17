#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/panel/app-activate.h"

#define CHECK(x) do { if (!(x)) { \
	fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #x); \
	exit(1); \
} } while (0)

static CFDictionaryRef
make_window(int pid, int wid, int layer, double alpha, double width,
    double height, int shown)
{
	CFMutableDictionaryRef dict;
	CFNumberRef n_pid, n_wid, n_layer, n_alpha;
	CFDictionaryRef bounds;

	dict = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
	    &kCFTypeDictionaryValueCallBacks);
	CHECK(dict != NULL);
	n_pid = CFNumberCreate(NULL, kCFNumberIntType, &pid);
	n_wid = CFNumberCreate(NULL, kCFNumberIntType, &wid);
	n_layer = CFNumberCreate(NULL, kCFNumberIntType, &layer);
	n_alpha = CFNumberCreate(NULL, kCFNumberDoubleType, &alpha);
	bounds = CGRectCreateDictionaryRepresentation(
	    CGRectMake(0, 0, width, height));
	CFDictionarySetValue(dict, kCGWindowOwnerPID, n_pid);
	CFDictionarySetValue(dict, kCGWindowNumber, n_wid);
	CFDictionarySetValue(dict, kCGWindowLayer, n_layer);
	CFDictionarySetValue(dict, kCGWindowAlpha, n_alpha);
	CFDictionarySetValue(dict, kCGWindowBounds, bounds);
	if (shown)
		CFDictionarySetValue(dict, kCGWindowIsOnscreen, kCFBooleanTrue);
	CFRelease(n_pid);
	CFRelease(n_wid);
	CFRelease(n_layer);
	CFRelease(n_alpha);
	CFRelease(bounds);
	return dict;
}

static int
match_wid(uint32_t wid, void *ctx)
{
	uint32_t expected = *(uint32_t *)ctx;

	return wid == expected;
}

int
main(void)
{
	CFDictionaryRef desktop, internal, other_space, visible, zero_alpha;
	CFDictionaryRef other_pid;
	CFArrayRef all;
	const void *items[5];
	uint32_t mapped_wid = 3352;
	uint32_t none_wid = 0;

	desktop = make_window(73820, 3351, -2147483603, 1.0, 1440, 900, 1);
	internal = make_window(73820, 3363, 0, 1.0, 64, 64, 0);
	other_space = make_window(73820, 3352, 0, 1.0, 920, 464, 0);
	visible = make_window(73820, 3741, 0, 1.0, 920, 436, 1);
	zero_alpha = make_window(73820, 3742, 0, 0.0, 920, 436, 1);
	other_pid = make_window(99999, 4000, 0, 1.0, 800, 600, 1);

	/* An on-screen normal window wins wherever it is in the list. */
	items[0] = desktop;
	items[1] = internal;
	items[2] = other_space;
	items[3] = visible;
	all = CFArrayCreate(NULL, items, 4, &kCFTypeArrayCallBacks);
	CHECK(mak4_app_window_state_from_list(73820, all,
	    match_wid, &mapped_wid) == MAK4_APP_WINDOWS_ONSCREEN);
	CHECK(mak4_app_window_state_from_list(73820, all,
	    match_wid, &none_wid) == MAK4_APP_WINDOWS_ONSCREEN);
	CFRelease(all);

	/* Zero-alpha, desktop-layer and other-pid windows do not count. */
	items[0] = desktop;
	items[1] = zero_alpha;
	items[2] = other_pid;
	items[3] = internal;
	items[4] = other_space;
	all = CFArrayCreate(NULL, items, 5, &kCFTypeArrayCallBacks);
	CHECK(mak4_app_window_state_from_list(73820, all,
	    match_wid, &mapped_wid) == MAK4_APP_WINDOWS_OFFSCREEN);

	/* Unmapped internal layer-0 windows (not in any Space) count as NONE. */
	CHECK(mak4_app_window_state_from_list(73820, all,
	    match_wid, &none_wid) == MAK4_APP_WINDOWS_NONE);
	CFRelease(all);

	/* Invalid PID or a missing list never reports windows. */
	CHECK(mak4_app_window_state_from_list(0, NULL,
	    match_wid, &mapped_wid) == MAK4_APP_WINDOWS_NONE);
	CHECK(mak4_app_window_state_from_list(73820, NULL,
	    match_wid, &mapped_wid) == MAK4_APP_WINDOWS_NONE);

	/* Fallback runs only when native Dock is absent and windows are off-screen. */
	CHECK(mak4_app_needs_window_fallback(0, MAK4_APP_WINDOWS_OFFSCREEN) == 1);
	CHECK(mak4_app_needs_window_fallback(1, MAK4_APP_WINDOWS_OFFSCREEN) == 0);
	CHECK(mak4_app_needs_window_fallback(0, MAK4_APP_WINDOWS_ONSCREEN) == 0);
	CHECK(mak4_app_needs_window_fallback(0, MAK4_APP_WINDOWS_NONE) == 0);

	CFRelease(desktop);
	CFRelease(internal);
	CFRelease(other_space);
	CFRelease(visible);
	CFRelease(zero_alpha);
	CFRelease(other_pid);
	puts("PASS: app-activate window state and Dock-absent fallback");
	return 0;
}
