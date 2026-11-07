#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../objc.h"
#include "work-area.h"

static double reserved;
static IMP original;
static Method method;

static CGRect
visibleframe(id self, SEL command)
{
	CGRect frame = ((CGRect (*)(id, SEL))original)(self, command);
	double top;

	if (reserved <= 0)
		return frame;
	top = CGRectGetMaxY(MSG(CGRect, self, "frame")) - reserved;
	if (CGRectGetMaxY(frame) > top)
		frame.size.height = top - CGRectGetMinY(frame) > 0 ?
		    top - CGRectGetMinY(frame) : 0;
	return frame;
}

void
mak4_work_area_reserve(double height)
{
	reserved = height > 0 ? height : 0;
	if (!method && !(method = class_getInstanceMethod(
	    objc_getClass("NSScreen"), sel_registerName("visibleFrame"))))
		return;
	if (reserved > 0 && !original)
		original = method_setImplementation(method, (IMP)visibleframe);
	else if (reserved <= 0 && original) {
		method_setImplementation(method, original);
		original = NULL;
	}
}

double
mak4_work_area_reserved(void)
{
	return reserved;
}
