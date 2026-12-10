#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>

#include "../objc.h"
#include "image-uuid.h"
#include "notification-padding.h"
#include "work-area.h"

static double resv, ntop;
static IMP ovf, orev, oth;
static Method mvf, mrev, mth;
static const uint32_t *rrev, *rth;
extern id NSApp, NSApplicationDidChangeScreenParametersNotification;
#define RET(r, o)                                                 \
        return ptrauth_strip(__builtin_return_address(0),         \
                             ptrauth_key_return_address) == (r) ? \
                       ntop :                                     \
                       ((double (*)(id, SEL))(o))(s, c)
#define POST()                                             \
        MV2(mak4_nc(), "postNotificationName:object:", id, \
            NSApplicationDidChangeScreenParametersNotification, id, NSApp)

static double
h_rev(id s, SEL c)
{
	RET(rrev, orev);
}

static double
h_th(id s, SEL c)
{
	RET(rth, oth);
}

int
mak4_work_area_notifications(double top)
{
	const uint32_t *tx;
	unsigned long nb;
	size_t ix;
	if (!orev) {
		tx = (const uint32_t *)getsectiondata(
			(const struct mach_header_64 *)_dyld_get_image_header(
				0),
			"__TEXT", "__text", &nb);
		if (!(ix = tx ? mak4_notification_padding(tx, nb / 4) : 0))
			return 1;
		rrev = tx + ix;
		rth = rrev - 5;
		mrev = mak4_appkit_method(objc_getClass("NSScreen"),
		                          "_revealedMenuBarHeight", "d16@0:8",
		                          0);
		mth = mak4_appkit_method(
			object_getClass(MC("NSStatusBar", "systemStatusBar")),
			"thickness", "d16@0:8", 0);
		if (!mrev || !mth)
			return 0;
		orev = method_setImplementation(mrev, (IMP)h_rev);
		oth = method_setImplementation(mth, (IMP)h_th);
	}
	ntop = top > 0 ? top : 0;
	POST();
	return 1;
}

void
mak4_work_area_notifications_restore(void)
{
	if (!orev)
		return;
	method_setImplementation(mrev, orev);
	method_setImplementation(mth, oth);
	orev = oth = NULL;
	rrev = rth = NULL;
	ntop = 0;
	POST();
}

static CGRect
h_vf(id s, SEL c)
{
	CGRect f = ((CGRect (*)(id, SEL))ovf)(s, c);
	double top;
	if (resv > 0 &&
	    CGRectGetMaxY(f) > (top = CGRectGetMaxY(mak4_frame(s)) - resv))
		f.size.height =
			top > CGRectGetMinY(f) ? top - CGRectGetMinY(f) : 0;
	return f;
}

void
mak4_work_area_reserve(double h)
{
	resv = h > 0 ? h : 0;
	if (!mvf &&
	    !(mvf = class_getInstanceMethod(objc_getClass("NSScreen"),
	                                    sel_registerName("visibleFrame"))))
		return;
	if (resv > 0 && !ovf) {
		ovf = method_setImplementation(mvf, (IMP)h_vf);
	} else if (resv <= 0 && ovf) {
		method_setImplementation(mvf, ovf);
		ovf = NULL;
	}
}

double
mak4_work_area_reserved(void)
{
	return resv;
}
