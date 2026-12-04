#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"

static int
frame(AXUIElementRef element, CGRect *rect)
{
	CFTypeRef position = NULL, size = NULL;
	int result;

	result = AXUIElementCopyAttributeValue(element, kAXPositionAttribute,
	                                       &position) == kAXErrorSuccess &&
	         AXUIElementCopyAttributeValue(element, kAXSizeAttribute,
	                                       &size) == kAXErrorSuccess &&
	         CFGetTypeID(position) == AXValueGetTypeID() &&
	         CFGetTypeID(size) == AXValueGetTypeID() &&
	         AXValueGetValue(position, kAXValueCGPointType,
	                         &rect->origin) &&
	         AXValueGetValue(size, kAXValueCGSizeType, &rect->size);
	if (position)
		CFRelease(position);
	if (size)
		CFRelease(size);
	return result;
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	AXUIElementRef application;
	CFTypeRef menu = NULL, children = NULL;
	CGRect rect;
	CFIndex i;
	id ws, front;
	pid_t pid;
	int result = 1;

	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	front = MSG(id, ws, "frontmostApplication");
	pid = front ? MSG(pid_t, front, "processIdentifier") : 0;
	if (pid <= 0 || !AXIsProcessTrusted()) {
		objc_autoreleasePoolPop(pool);
		return 2;
	}
	application = AXUIElementCreateApplication(pid);
	if (AXUIElementCopyAttributeValue(application, kAXMenuBarAttribute,
	                                  &menu) != kAXErrorSuccess ||
	    !frame((AXUIElementRef)menu, &rect))
		goto done;
	printf("pid=%d menu=%g,%g %gx%g\n", pid, rect.origin.x, rect.origin.y,
	       rect.size.width, rect.size.height);
	if (CGRectIsEmpty(rect) ||
	    AXUIElementCopyAttributeValue((AXUIElementRef)menu,
	                                  kAXChildrenAttribute,
	                                  &children) != kAXErrorSuccess ||
	    CFGetTypeID(children) != CFArrayGetTypeID())
		goto done;
	for (i = 0; i < CFArrayGetCount((CFArrayRef)children); i++) {
		if (!frame((AXUIElementRef)CFArrayGetValueAtIndex(
				   (CFArrayRef)children, i),
		           &rect) ||
		    CGRectIsEmpty(rect))
			goto done;
		printf("item=%ld %g,%g %gx%g\n", (long)i, rect.origin.x,
		       rect.origin.y, rect.size.width, rect.size.height);
	}
	result = CFArrayGetCount((CFArrayRef)children) ? 0 : 1;
done:
	if (children)
		CFRelease(children);
	if (menu)
		CFRelease(menu);
	CFRelease(application);
	objc_autoreleasePoolPop(pool);
	return result;
}
