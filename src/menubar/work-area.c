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

static double ntop;
static IMP orev, oth;
static Method mrev, mth;
static const uint32_t *rrev, *rth, *srev, *sth;
static int checked;
extern id NSApp, NSApplicationDidChangeScreenParametersNotification;
#define RET(r, o)                                                 \
        return ptrauth_strip(__builtin_return_address(0),         \
                             ptrauth_key_return_address) == (r) ? \
                       ntop :                                     \
                       ((double (*)(id, SEL))(o))(s, c)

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
mkd_work_area_notifications(double top)
{
	const uint32_t *tx;
	unsigned long nb;
	size_t ix;
	if (!orev) {
		if (!checked) {
			tx = (const uint32_t *)getsectiondata(
				(const struct mach_header_64 *)
					_dyld_get_image_header(0),
				"__TEXT", "__text", &nb);
			ix = tx ? mkd_notification_padding(tx, nb / 4) : 0;
			checked = 1;
			if (ix) {
				srev = tx + ix;
				sth = srev - 5;
			}
		}
		if (!srev)
			return 1;
		rrev = srev;
		rth = sth;
		mrev = mkd_appkit_method(objc_getClass("NSScreen"),
		                         "_revealedMenuBarHeight", "d16@0:8",
		                         0);
		mth = mkd_appkit_method(
			object_getClass(MC("NSStatusBar", "systemStatusBar")),
			"thickness", "d16@0:8", 0);
		if (!mrev || !mth)
			return 0;
		orev = method_setImplementation(mrev, (IMP)h_rev);
		oth = method_setImplementation(mth, (IMP)h_th);
	}
	ntop = top > 0 ? top : 0;
	MV2(mkd_nc(), "postNotificationName:object:", id,
	    NSApplicationDidChangeScreenParametersNotification, id, NSApp);
	return 1;
}

void
mkd_work_area_notifications_restore(void)
{
	if (!orev)
		return;
	method_setImplementation(mrev, orev);
	method_setImplementation(mth, oth);
	orev = oth = NULL;
	rrev = rth = NULL;
	ntop = 0;
	MV2(mkd_nc(), "postNotificationName:object:", id,
	    NSApplicationDidChangeScreenParametersNotification, id, NSApp);
}
