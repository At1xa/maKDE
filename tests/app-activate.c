#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>

#include "../src/panel/app-activate.h"

static CFDictionaryRef
make_window(int pid, int wid, int layer, double alpha, double width, double height, int shown)
{
	CFMutableDictionaryRef dict = CFDictionaryCreateMutable(NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFNumberRef n_pid = CFNumberCreate(NULL, kCFNumberIntType, &pid),
	    n_wid = CFNumberCreate(NULL, kCFNumberIntType, &wid),
	    n_layer = CFNumberCreate(NULL, kCFNumberIntType, &layer),
	    n_alpha = CFNumberCreate(NULL, kCFNumberDoubleType, &alpha);
	CFDictionaryRef bounds = CGRectCreateDictionaryRepresentation(CGRectMake(0, 0, width, height));

	CHECK(dict != NULL);
	CFDictionarySetValue(dict, kCGWindowOwnerPID, n_pid);
	CFDictionarySetValue(dict, kCGWindowNumber, n_wid);
	CFDictionarySetValue(dict, kCGWindowLayer, n_layer);
	CFDictionarySetValue(dict, kCGWindowAlpha, n_alpha);
	CFDictionarySetValue(dict, kCGWindowBounds, bounds);
	if (shown) CFDictionarySetValue(dict, kCGWindowIsOnscreen, kCFBooleanTrue);
	CFRelease(n_pid); CFRelease(n_wid); CFRelease(n_layer); CFRelease(n_alpha); CFRelease(bounds);
	return dict;
}

static int match_wid(uint32_t wid, void *ctx) { return wid == *(uint32_t *)ctx; }

int
main(void)
{
	CFDictionaryRef desktop = make_window(73820, 3351, -2147483603, 1.0, 1440, 900, 1),
	    internal = make_window(73820, 3363, 0, 1.0, 64, 64, 0),
	    other_space = make_window(73820, 3352, 0, 1.0, 920, 464, 0),
	    visible = make_window(73820, 3741, 0, 1.0, 920, 436, 1),
	    zero_alpha = make_window(73820, 3742, 0, 0.0, 920, 436, 1),
	    other_pid = make_window(99999, 4000, 0, 1.0, 800, 600, 1);
	const void *on_items[] = { desktop, internal, other_space, visible };
	const void *off_items[] = { desktop, zero_alpha, other_pid, internal, other_space };
	CFArrayRef all;
	uint32_t mapped_wid = 3352, none_wid = 0;

	/* An on-screen normal window wins wherever it is in the list. */
	all = CFArrayCreate(NULL, on_items, TEST_LEN(on_items), &kCFTypeArrayCallBacks);
	CHECK(mak4_app_window_state_from_list(73820, all, match_wid, &mapped_wid) == MAK4_APP_WINDOWS_ONSCREEN &&
	    mak4_app_window_state_from_list(73820, all, match_wid, &none_wid) == MAK4_APP_WINDOWS_ONSCREEN);
	CFRelease(all);

	/* Zero-alpha, desktop-layer, other-pid; unmapped internal layer-0 windows count as NONE. */
	all = CFArrayCreate(NULL, off_items, TEST_LEN(off_items), &kCFTypeArrayCallBacks);
	CHECK(mak4_app_window_state_from_list(73820, all, match_wid, &mapped_wid) == MAK4_APP_WINDOWS_OFFSCREEN &&
	    mak4_app_window_state_from_list(73820, all, match_wid, &none_wid) == MAK4_APP_WINDOWS_NONE);
	CFRelease(all);

	CHECK(mak4_app_window_state_from_list(0, NULL, match_wid, &mapped_wid) == MAK4_APP_WINDOWS_NONE &&
	    mak4_app_window_state_from_list(73820, NULL, match_wid, &mapped_wid) == MAK4_APP_WINDOWS_NONE);

	/* Fallback runs only when native Dock is absent and windows are off-screen. */
	CHECK(mak4_app_needs_window_fallback(0, MAK4_APP_WINDOWS_OFFSCREEN) == 1 &&
	    mak4_app_needs_window_fallback(1, MAK4_APP_WINDOWS_OFFSCREEN) == 0 &&
	    mak4_app_needs_window_fallback(0, MAK4_APP_WINDOWS_ONSCREEN) == 0 &&
	    mak4_app_needs_window_fallback(0, MAK4_APP_WINDOWS_NONE) == 0);

	CFRelease(desktop); CFRelease(internal); CFRelease(other_space);
	CFRelease(visible); CFRelease(zero_alpha); CFRelease(other_pid);
	puts("PASS: app-activate window state and Dock-absent fallback");
	return 0;
}
