#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>

#include "../objc.h"
#include "appkit-method.h"
#include "notification-padding.h"
#include "work-area.h"

static double reserved;
static IMP original;
static Method method;
static double notification_top;
static Method revealed_method, thickness_method;
static IMP revealed_original, thickness_original;
static const uint32_t *revealed_return, *thickness_return;

extern id NSApp, NSApplicationDidChangeScreenParametersNotification;

static void
screenschanged(void)
{
	MSG2(void, MSG(id, CLS("NSNotificationCenter"), "defaultCenter"),
	    "postNotificationName:object:", id,
	    NSApplicationDidChangeScreenParametersNotification, id, NSApp);
}

static double
revealedheight(id self, SEL command)
{
	return ptrauth_strip(__builtin_return_address(0),
	    ptrauth_key_return_address) == revealed_return ? notification_top :
	    ((double (*)(id, SEL))revealed_original)(self, command);
}

static double
statusthickness(id self, SEL command)
{
	return ptrauth_strip(__builtin_return_address(0),
	    ptrauth_key_return_address) == thickness_return ?
	    notification_top :
	    ((double (*)(id, SEL))thickness_original)(self, command);
}

int
mak4_work_area_notifications(double top)
{
	id bar;
	const uint32_t *text;
	unsigned long bytes;
	size_t index;

	if (!revealed_original) {
		text = (const uint32_t *)getsectiondata(
		    (const struct mach_header_64 *)_dyld_get_image_header(0),
		    "__TEXT", "__text", &bytes);
		index = text ? mak4_notification_padding(text,
		    bytes / sizeof(*text)) : 0;
		if (!index)
			return 1;
		revealed_return = text + index;
		thickness_return = revealed_return - 5;
		bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
		revealed_method = mak4_appkit_method(objc_getClass("NSScreen"),
		    "_revealedMenuBarHeight", "d16@0:8", 0);
		thickness_method = mak4_appkit_method(object_getClass(bar),
		    "thickness", "d16@0:8", 0);
		if (!revealed_method || !thickness_method)
			return 0;
		revealed_original = method_setImplementation(revealed_method,
		    (IMP)revealedheight);
		thickness_original = method_setImplementation(thickness_method,
		    (IMP)statusthickness);
	}
	notification_top = top > 0 ? top : 0;
	screenschanged();
	return 1;
}

void
mak4_work_area_notifications_restore(void)
{
	if (!revealed_original)
		return;
	method_setImplementation(revealed_method, revealed_original);
	method_setImplementation(thickness_method, thickness_original);
	revealed_original = thickness_original = NULL;
	revealed_return = thickness_return = NULL;
	notification_top = 0;
	screenschanged();
}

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
