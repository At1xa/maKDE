#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "popup-hold.h"

static Class holdcls;
static struct mkd_hook chook, vhook;
static CFMutableArrayRef hwins;
static struct MkdPopupHold hst;
static void (*on_show)(id window);

id
mkd_popup_hold_take(void)
{
	id pending = (id)hwins;

	hst.holding = 0;
	hwins = NULL;
	return pending;
}

void
mkd_popup_hold_release(id windows)
{
	CFArrayRef pending = (CFArrayRef)windows;
	CFIndex i, n;

	if (!pending)
		return;
	n = CFArrayGetCount(pending);
	for (i = 0; i < n; i++) {
		id w = (id)CFArrayGetValueAtIndex(pending, i);
		if (chook.original)
			((void (*)(id, SEL))chook.original)(w,
			                                    MKD_SEL("close"));
		else
			MV(w, "close");
	}
	CFRelease(pending);
}

void
mkd_popup_hold_end(int early)
{
	if (early && hst.holding)
		hst.early++;
	mkd_popup_hold_release(mkd_popup_hold_take());
}

static void
hclose(id w, SEL s)
{
	if (hst.holding && hwins)
		CFArrayAppendValue(hwins, w);
	else if (chook.original)
		((void (*)(id, SEL))chook.original)(w, s);
}

void
mkd_popup_display(id window)
{
	if (mkd_responds(window, "displayIfNeeded"))
		MV(window, "displayIfNeeded");
	MV(CLS("CATransaction"), "flush");
}

static void
hvis(id w, SEL s, BOOL v)
{
	void (*shown)(id);
	CFIndex n;

	((void (*)(id, SEL, BOOL))vhook.original)(w, s, v);
	if (!v)
		return;
	n = hwins ? CFArrayGetCount(hwins) : 0;
	if ((!n && !on_show) ||
	    (n && CFArrayContainsValue(hwins, CFRangeMake(0, n), w)))
		return;
	shown = on_show;
	on_show = NULL;
	mkd_popup_display(w);
	if (n) {
		hst.shown++;
		mkd_popup_hold_end(0);
	}
	if (shown)
		shown(w);
}

static int
install_visibility(Class pop)
{
	Method vm;

	if (!pop || (holdcls && holdcls != pop) ||
	    !(vm = mkd_method(pop, "_setVisible:", "v20@0:8B16", 1)))
		return 0;
	mkd_hook_install(&vhook, vm, (IMP)hvis);
	holdcls = pop;
	return 1;
}

/* A remote owner acknowledges presentation once the window can replace
 * the previous popup. A menu may also return without showing a window. */
int
mkd_popup_on_show(Class pop, void (*shown)(id))
{
	if (shown && !install_visibility(pop))
		return 0;
	on_show = shown;
	return 1;
}

int
mkd_popup_hold_begin(Class pop)
{
	SEL cs = MKD_SEL("close");
	Method cm;

	if (hst.holding)
		return holdcls == pop;
	cm = pop ? mkd_method(pop, "close", "v16@0:8", 0) : NULL;
	if (!cm || !install_visibility(pop))
		return 0;
	if (!chook.method) {
		chook.original =
			class_addMethod(pop, cs, (IMP)hclose, "v16@0:8") ?
				method_getImplementation(cm) :
				method_setImplementation(
					class_getInstanceMethod(pop, cs),
					(IMP)hclose);
		chook.method = class_getInstanceMethod(pop, cs);
		chook.replacement = (IMP)hclose;
	}
	hwins = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	if (!hwins)
		return 0;
	hst.holding = 1;
	hst.switches++;
	return 1;
}

int
mkd_popup_hold_remove(void)
{
	on_show = NULL;
	mkd_popup_hold_end(0);
	if (mkd_hook_remove(&chook) & mkd_hook_remove(&vhook)) {
		holdcls = Nil;
		return 1;
	}
	return 0;
}

struct MkdPopupHold
mkd_popup_hold_status(void)
{
	struct MkdPopupHold r = hst;

	r.count = hwins ? (unsigned long)CFArrayGetCount(hwins) : 0;
	return r;
}
