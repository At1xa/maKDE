#import <AppKit/AppKit.h>
#include <ApplicationServices/ApplicationServices.h>
#include <stdio.h>
#include <stdlib.h>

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
	    AXValueGetValue(position, kAXValueCGPointType, &rect->origin) &&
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
	@autoreleasepool {
		AXUIElementRef application;
		CFTypeRef menu = NULL, children = NULL;
		CGRect rect;
		CFIndex i;
		pid_t pid;
		int result = 1;

		pid = NSWorkspace.sharedWorkspace.frontmostApplication.processIdentifier;
		if (pid <= 0 || !AXIsProcessTrusted())
			return 2;
		application = AXUIElementCreateApplication(pid);
		if (AXUIElementCopyAttributeValue(application, kAXMenuBarAttribute,
		    &menu) != kAXErrorSuccess || !frame(menu, &rect))
			goto done;
		printf("pid=%d menu=%g,%g %gx%g\n", pid, rect.origin.x,
		    rect.origin.y, rect.size.width, rect.size.height);
		if (CGRectIsEmpty(rect) ||
		    AXUIElementCopyAttributeValue(menu, kAXChildrenAttribute,
		    &children) != kAXErrorSuccess ||
		    CFGetTypeID(children) != CFArrayGetTypeID())
			goto done;
		for (i = 0; i < CFArrayGetCount(children); i++) {
			if (!frame((AXUIElementRef)CFArrayGetValueAtIndex(children, i),
			    &rect) || CGRectIsEmpty(rect))
				goto done;
			printf("item=%ld %g,%g %gx%g\n", i, rect.origin.x,
			    rect.origin.y, rect.size.width, rect.size.height);
		}
		result = CFArrayGetCount(children) ? 0 : 1;
done:
		if (children)
			CFRelease(children);
		if (menu)
			CFRelease(menu);
		CFRelease(application);
		return result;
	}
}
