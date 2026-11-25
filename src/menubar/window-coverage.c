#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "../objc.h"
#include "../panel/window-query.h"
#include "../panel/window-spaces.h"
#include "window-coverage.h"

CGRect
mak4_coverage_region(CGRect panel, CGRect screen, const char *location,
                     double distance)
{
	panel.origin.y += location && !strcmp(location, "bottom") ? distance : -distance;
	panel = CGRectIntersection(panel, screen);
	return CGRectIsNull(panel) ? CGRectZero : panel;
}

double
mak4_coverage_primary_height(void)
{
	id first = MSG(id, MSG(id, CLS("NSScreen"), "screens"), "firstObject");

	return first ? CGRectGetMaxY(MSG(CGRect, first, "frame")) : 0;
}

int
mak4_coverage_needed(CFDictionaryRef configuration)
{
	CFTypeRef mode;

	if (!configuration || CFDictionaryContainsKey(configuration, CFSTR("panelCovered")))
		return 0;
	mode = CFDictionaryGetValue(configuration, CFSTR("opacityMode"));
	return !mode || (!CFEqual(mode, CFSTR("opaque")) && !CFEqual(mode, CFSTR("translucent")));
}

CFArrayRef
mak4_background_coverage(CFDictionaryRef configuration)
{
	return mak4_coverage_needed(configuration) ? mak4_coverage_windows() : NULL;
}

CFArrayRef
mak4_coverage_windows(void)
{
	return CGWindowListCopyWindowInfo(
		kCGWindowListOptionOnScreenOnly |
			kCGWindowListExcludeDesktopElements,
		kCGNullWindowID);
}

CFArrayRef
mak4_space_coverage_windows(uint64_t space)
{
	CFArrayRef ids = mak4_space_window_ids(space);
	CFArrayRef windows;

	if (!ids)
		return NULL;
	windows = mak4_window_descriptions(ids);
	CFRelease(ids);
	return windows;
}

int
mak4_coverage_owner_eligible(pid_t pid)
{
	id app;

	if (pid <= 0 || pid == getpid())
		return 0;
	app = MSG1(id, CLS("NSRunningApplication"),
	           "runningApplicationWithProcessIdentifier:", pid_t, pid);
	if (!app)
		return 0;
	return MSG(long, app, "activationPolicy") == 0 &&
	       !MSG(BOOL, app, "isHidden");
}

static double
number(CFDictionaryRef info, CFStringRef key)
{
	CFTypeRef value = CFDictionaryGetValue(info, key);
	double result = 0;

	if (!value)
		return 0;
	if (CFGetTypeID(value) == CFBooleanGetTypeID())
		return CFBooleanGetValue(value);
	if (CFGetTypeID(value) == CFNumberGetTypeID())
		CFNumberGetValue(value, kCFNumberDoubleType, &result);
	return result;
}

int
mak4_window_covers(CFDictionaryRef info, CGRect region, double primary_height)
{
	CFDictionaryRef description;
	CGRect bounds;

	if (!info || region.size.width <= 0 || region.size.height <= 0 ||
	    trunc(number(info, kCGWindowLayer)) != 0 || number(info, kCGWindowAlpha) <= 0)
		return 0;
	description = CFDictionaryGetValue(info, kCGWindowBounds);
	if (!description || CFGetTypeID(description) != CFDictionaryGetTypeID() ||
	    !CGRectMakeWithDictionaryRepresentation(description, &bounds) ||
	    bounds.size.width <= 0 || bounds.size.height <= 0)
		return 0;
	bounds.origin.y = primary_height - bounds.origin.y - bounds.size.height;
	return CGRectIntersectsRect(bounds, region);
}

int
mak4_windows_cover(CFArrayRef windows, CGRect region, double primary_height)
{
	CFIndex i, count;

	if (!windows || region.size.width <= 0 || region.size.height <= 0)
		return 0;
	for (i = 0, count = CFArrayGetCount(windows); i < count; i++)
		if (mak4_window_covers(CFArrayGetValueAtIndex(windows, i), region, primary_height))
			return 1;
	return 0;
}
