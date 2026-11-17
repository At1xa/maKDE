#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "image-uuid.h"
#include "notification-padding.h"
#include "work-area.h"

static double ntop;
static struct mkd_hook hrev, hth;
static const uint32_t *rrev, *rth, *srev, *sth;
static int checked;
extern id NSApp, NSApplicationDidChangeScreenParametersNotification;

static double
h_rev(id s, SEL c)
{
	IMP o = mkd_hook_orig(&hrev);
	if (ptrauth_strip(__builtin_return_address(0),
	                  ptrauth_key_return_address) ==
	    __atomic_load_n(&rrev, __ATOMIC_ACQUIRE))
		return ntop;
	return o ? ((double (*)(id, SEL))o)(s, c) : 0.0;
}

static double
h_th(id s, SEL c)
{
	IMP o = mkd_hook_orig(&hth);
	if (ptrauth_strip(__builtin_return_address(0),
	                  ptrauth_key_return_address) ==
	    __atomic_load_n(&rth, __ATOMIC_ACQUIRE))
		return ntop;
	return o ? ((double (*)(id, SEL))o)(s, c) : 0.0;
}

int
mkd_work_area_notifications(double top)
{
	const uint32_t *tx = NULL;
	size_t cnt = 0, ix;
	Method mrev, mth;
	if (!hrev.method || !hth.method) {
		if (!checked) {
			ix = mkd_main_image_text(NULL, &tx, &cnt) ?
			             mkd_notification_padding(tx, cnt) :
			             0;
			checked = 1;
			if (ix) {
				srev = tx + ix;
				sth = srev - 5;
			}
		}
		if (!srev)
			return 1;
		mrev = mkd_appkit_method(objc_getClass("NSScreen"),
		                         "_revealedMenuBarHeight", "d16@0:8",
		                         0);
		mth = mkd_appkit_method(
			object_getClass(MC("NSStatusBar", "systemStatusBar")),
			"thickness", "d16@0:8", 0);
		if (!mrev || !mth)
			return 0;
		__atomic_store_n(&rrev, srev, __ATOMIC_RELEASE);
		__atomic_store_n(&rth, sth, __ATOMIC_RELEASE);
		mkd_hook_install(&hrev, mrev, (IMP)h_rev);
		mkd_hook_install(&hth, mth, (IMP)h_th);
	}
	ntop = top > 0 ? top : 0;
	MV2(mkd_nc(), "postNotificationName:object:", id,
	    NSApplicationDidChangeScreenParametersNotification, id, NSApp);
	return 1;
}

void
mkd_work_area_notifications_restore(void)
{
	int had = hrev.method != NULL || hth.method != NULL;
	if (!had)
		return;
	__atomic_store_n(&rrev, NULL, __ATOMIC_RELEASE);
	__atomic_store_n(&rth, NULL, __ATOMIC_RELEASE);
	ntop = 0;
	(void)mkd_hook_remove(&hrev);
	(void)mkd_hook_remove(&hth);
	MV2(mkd_nc(), "postNotificationName:object:", id,
	    NSApplicationDidChangeScreenParametersNotification, id, NSApp);
}

int
mkd_work_area_ready(void)
{
	return !hrev.method && !hth.method;
}
