#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <unistd.h>

#include "../src/objc.h"

extern id NSTemporaryDirectory(void);

static void
pump(double seconds)
{
	id end = MSG1(id, CLS("NSDate"),
	              "dateWithTimeIntervalSinceNow:", double, seconds);
	id loop = MSG(id, CLS("NSRunLoop"), "mainRunLoop");

	while (MSG(double, end, "timeIntervalSinceNow") > 0)
		MSG1(void, loop, "runUntilDate:", id,
		     MSG1(id, CLS("NSDate"),
		          "dateWithTimeIntervalSinceNow:", double, 0.01));
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	id ws, front, apps, finder, fm, path, url, leaf;
	char name[64];
	AXUIElementRef app, window = NULL;
	CFArrayRef windows = NULL;
	CFTypeRef title = NULL, minimized = NULL, close = NULL;
	CFIndex i;
	int attempt, ok = 0, rc = 0;

	MSG(id, CLS("NSApplication"), "sharedApplication");
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	front = MSG(id, ws, "frontmostApplication");
	apps = MSG1(id, CLS("NSRunningApplication"),
	            "runningApplicationsWithBundleIdentifier:", id,
	            STR("com.apple.finder"));
	finder = mak4_count(apps) ? mak4_at(apps, 0) : nil;
	if (!finder) {
		rc = 2;
		goto out;
	}
	snprintf(name, sizeof(name), "mak4-animation-%d", getpid());
	path = MSG1(id, NSTemporaryDirectory(),
	            "stringByAppendingPathComponent:", id, STR(name));
	fm = MSG(id, CLS("NSFileManager"), "defaultManager");
	if (!MSG4(BOOL, fm,
	          "createDirectoryAtPath:withIntermediateDirectories:"
	          "attributes:error:",
	          id, path, BOOL, NO, id, nil, id *, NULL)) {
		rc = 2;
		goto out;
	}
	url = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, path);
	MSG1(BOOL, ws, "openURL:", id, url);
	app = AXUIElementCreateApplication(
		MSG(pid_t, finder, "processIdentifier"));
	leaf = MSG(id, path, "lastPathComponent");
	for (attempt = 0; attempt < 100 && !window; attempt++) {
		pump(0.05);
		if (AXUIElementCopyAttributeValue(app, kAXWindowsAttribute,
		                                  (CFTypeRef *)&windows) !=
		    kAXErrorSuccess)
			continue;
		for (i = 0; i < CFArrayGetCount(windows); i++) {
			AXUIElementRef candidate =
				(AXUIElementRef)CFArrayGetValueAtIndex(windows,
				                                       i);

			if (AXUIElementCopyAttributeValue(
				    candidate, kAXTitleAttribute, &title) ==
			    kAXErrorSuccess) {
				if (CFEqual(title, (CFTypeRef)leaf))
					window = (AXUIElementRef)CFRetain(
						candidate);
				CFRelease(title);
			}
		}
		CFRelease(windows);
	}
	if (window) {
		ok = AXUIElementSetAttributeValue(
			     window, kAXMinimizedAttribute, kCFBooleanTrue) ==
		     kAXErrorSuccess;
		pump(0.8);
		ok &= AXUIElementCopyAttributeValue(
			      window, kAXMinimizedAttribute, &minimized) ==
		      kAXErrorSuccess;
		ok &= minimized == kCFBooleanTrue;
		if (minimized)
			CFRelease(minimized);
		minimized = NULL;
		ok &= AXUIElementSetAttributeValue(
			      window, kAXMinimizedAttribute,
			      kCFBooleanFalse) == kAXErrorSuccess;
		pump(0.8);
		ok &= AXUIElementCopyAttributeValue(
			      window, kAXMinimizedAttribute, &minimized) ==
		      kAXErrorSuccess;
		ok &= minimized == kCFBooleanFalse;
		if (minimized)
			CFRelease(minimized);
		if (AXUIElementCopyAttributeValue(window,
		                                  kAXCloseButtonAttribute,
		                                  &close) == kAXErrorSuccess) {
			AXUIElementPerformAction((AXUIElementRef)close,
			                         kAXPressAction);
			CFRelease(close);
		}
		CFRelease(window);
	}
	CFRelease(app);
	MSG2(BOOL, fm, "removeItemAtPath:error:", id, path, id *, NULL);
	if (front)
		MSG1(BOOL, front, "activateWithOptions:", unsigned long, 0UL);
	printf("%s: disposable Finder window minimizes and restores\n",
	       ok ? "PASS" : "FAIL");
	rc = !ok;
out:
	objc_autoreleasePoolPop(pool);
	return rc;
}
