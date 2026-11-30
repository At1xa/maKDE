/* Read-only: lists windows at menu/status levels near the top edge. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <stdio.h>
#include <string.h>
#include "../src/panel/status-discovery.h"

static int
intvalue(CFDictionaryRef dict, CFStringRef key, int fallback)
{
	CFNumberRef value = CFDictionaryGetValue(dict, key);
	int result = fallback;

	if (value && CFGetTypeID(value) == CFNumberGetTypeID())
		CFNumberGetValue(value, kCFNumberIntType, &result);
	return result;
}

static double
doublevalue(CFDictionaryRef dict, CFStringRef key, double fallback)
{
	CFNumberRef value = CFDictionaryGetValue(dict, key);
	double result = fallback;

	if (value && CFGetTypeID(value) == CFNumberGetTypeID())
		CFNumberGetValue(value, kCFNumberDoubleType, &result);
	return result;
}

static const char *
stringvalue(CFDictionaryRef dict, CFStringRef key, char *buf, size_t size,
            const char *fallback)
{
	CFStringRef value = CFDictionaryGetValue(dict, key);
	const char *direct;

	if (!value || CFGetTypeID(value) != CFStringGetTypeID())
		return fallback;
	if ((direct = CFStringGetCStringPtr(value, kCFStringEncodingUTF8)))
		return direct;
	if (CFStringGetCString(value, buf, (CFIndex)size,
	                       kCFStringEncodingUTF8))
		return buf;
	return fallback;
}

static void
printpid(const void *value, void *unused)
{
	int pid;

	(void)unused;
	if (CFNumberGetValue(value, kCFNumberIntType, &pid))
		printf("%d\n", pid);
}

int
main(int argc, char **argv)
{
	int all = argc == 2 && !strcmp(argv[1], "--all");
	int underbelly = argc == 2 && !strcmp(argv[1], "--underbelly");
	CFArrayRef list;
	CFIndex i, count;

	if (argc == 2 && !strcmp(argv[1], "--status-owners")) {
		CFSetRef owners = mak4_status_discover(NULL);

		CFSetApplyFunction(owners, printpid, NULL);
		CFRelease(owners);
		return 0;
	}
	list = CGWindowListCopyWindowInfo(
		(all || underbelly) ? kCGWindowListOptionAll :
				      kCGWindowListOptionOnScreenOnly,
		kCGNullWindowID);
	if (!list)
		return 0;
	count = CFArrayGetCount(list);
	for (i = 0; i < count; i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(list, i);
		CFDictionaryRef bounds;
		CGRect b = CGRectZero;
		char ownerbuf[256], namebuf[256];
		const char *owner, *name;
		int layer;

		if (!w || CFGetTypeID(w) != CFDictionaryGetTypeID())
			continue;
		layer = intvalue(w, kCGWindowLayer, 0);
		owner = stringvalue(w, kCGWindowOwnerName, ownerbuf,
		                    sizeof(ownerbuf), "(null)");
		name = stringvalue(w, kCGWindowName, namebuf, sizeof(namebuf),
		                   "");
		bounds = CFDictionaryGetValue(w, kCGWindowBounds);
		if (!bounds ||
		    CFGetTypeID(bounds) != CFDictionaryGetTypeID() ||
		    !CGRectMakeWithDictionaryRepresentation(bounds, &b))
			continue;
		if (underbelly) {
			if (strcmp(name, "underbelly"))
				continue;
		} else {
			if (layer < 20)
				continue;
			if (!(b.origin.y < 60 && b.origin.y > -60 &&
			      b.size.height <= 60))
				continue;
		}
		printf("%d %s pid=%d '%s' x=%.0f y=%.0f w=%.0f h=%.0f "
		       "alpha=%.2f #%d\n",
		       layer, owner, intvalue(w, kCGWindowOwnerPID, 0), name,
		       b.origin.x, b.origin.y, b.size.width, b.size.height,
		       doublevalue(w, kCGWindowAlpha, 0.0),
		       intvalue(w, kCGWindowNumber, 0));
	}
	CFRelease(list);
	return 0;
}
