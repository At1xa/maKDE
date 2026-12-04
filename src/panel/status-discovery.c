#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <libproc.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>

#include "../menubar/notification-owner.h"
#include "../objc.h"
#include "status-discovery.h"

static int
eligible(pid_t pid)
{
	char path[PROC_PIDPATHINFO_MAXSIZE];
	const char *name;

	if (pid <= 0 || proc_pidpath(pid, path, sizeof(path)) <= 0)
		return 0;
	name = strrchr(path, '/');
	name = name ? name + 1 : path;
	return strcmp(name, "WindowServer") && strcmp(name, "panel-items") &&
	       !strstr(path, ".appex/");
}

static int
hasextras(pid_t pid)
{
	AXUIElementRef app = AXUIElementCreateApplication(pid);
	CFTypeRef bar = NULL;
	CFIndex count = 0;
	pid_t owner = 0;

	if (!app)
		return 0;
	AXUIElementSetMessagingTimeout(app, 0.1f);
	if (AXUIElementCopyAttributeValue(app, CFSTR("AXExtrasMenuBar"),
	                                  &bar) == kAXErrorSuccess &&
	    CFGetTypeID(bar) == AXUIElementGetTypeID() &&
	    AXUIElementGetPid(bar, &owner) == kAXErrorSuccess && owner == pid)
		AXUIElementGetAttributeValueCount(bar, kAXChildrenAttribute,
		                                  &count);
	if (bar)
		CFRelease(bar);
	CFRelease(app);
	return count > 0;
}

static void
prune_owners(CFMutableSetRef owners)
{
	CFIndex n = CFSetGetCount(owners), i;
	const void **vals;

	if (n <= 0 || !(vals = calloc((size_t)n, sizeof(*vals))))
		return;
	CFSetGetValues(owners, vals);
	for (i = 0; i < n; i++) {
		int pid = 0;

		if (!CFNumberGetValue((CFNumberRef)vals[i], kCFNumberIntType,
		                      &pid) ||
		    !eligible(pid))
			CFSetRemoveValue(owners, vals[i]);
	}
	free(vals);
}

CFSetRef
mak4_status_discover(CFSetRef hosted)
{
	CFMutableSetRef owners;
	CFArrayRef windows;
	CFIndex i, count;
	unsigned long j, acount;
	void *pool;

	pool = objc_autoreleasePoolPush();
	owners = CFSetCreateMutable(NULL, 0, &kCFTypeSetCallBacks);
	if (!owners) {
		objc_autoreleasePoolPop(pool);
		return NULL;
	}
	mak4_notification_owners(owners);
	mak4_status_client_owners(owners);
	prune_owners(owners);
	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	                                     kCGNullWindowID);
	if (windows) {
		count = CFArrayGetCount(windows);
		for (i = 0; i < count; i++) {
			CFDictionaryRef w =
				(CFDictionaryRef)CFArrayGetValueAtIndex(
					windows, i);
			CFNumberRef lnum = (CFNumberRef)CFDictionaryGetValue(
				w, kCGWindowLayer);
			CFNumberRef pnum = (CFNumberRef)CFDictionaryGetValue(
				w, kCGWindowOwnerPID);
			int layer = 0, pid = 0;

			if (lnum && pnum &&
			    CFNumberGetValue(lnum, kCFNumberIntType, &layer) &&
			    layer == 25 &&
			    CFNumberGetValue(pnum, kCFNumberIntType, &pid) &&
			    eligible(pid))
				CFSetAddValue(owners, pnum);
		}
		CFRelease(windows);
	}
	if (AXIsProcessTrusted()) {
		id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
		id apps = MSG(id, ws, "runningApplications");

		acount = mak4_count(apps);
		for (j = 0; j < acount; j++) {
			int pid = MSG(int, mak4_at(apps, j),
			              "processIdentifier");
			CFNumberRef num =
				CFNumberCreate(NULL, kCFNumberIntType, &pid);

			if (!num)
				continue;
			if (!CFSetContainsValue(owners, num) &&
			    (!hosted || !CFSetContainsValue(hosted, num)) &&
			    eligible(pid) && hasextras(pid))
				CFSetAddValue(owners, num);
			CFRelease(num);
		}
	}
	objc_autoreleasePoolPop(pool);
	return owners;
}
