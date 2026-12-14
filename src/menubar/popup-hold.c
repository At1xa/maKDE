#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "popup-hold.h"

static Class holdcls;
static struct mak4_hook chook, vhook;
static CFMutableArrayRef hwins;
static struct Mak4PopupHold hst;

void
mak4_popup_hold_end(int early)
{
	CFArrayRef pending = hwins;
	CFIndex i, n;

	if (early && hst.holding)
		hst.early++;
	hst.holding = 0;
	hwins = NULL;
	if (!pending)
		return;
	n = CFArrayGetCount(pending);
	for (i = 0; i < n; i++)
		((void (*)(id, SEL))chook.original)(
			(id)CFArrayGetValueAtIndex(pending, i),
			MAK4_SEL("close"));
	CFRelease(pending);
}

static void
hclose(id w, SEL s)
{
	if (hst.holding && hwins)
		CFArrayAppendValue(hwins, w);
	else
		((void (*)(id, SEL))chook.original)(w, s);
}

static void
hvis(id w, SEL s, BOOL v)
{
	CFIndex n;

	((void (*)(id, SEL, BOOL))vhook.original)(w, s, v);
	if (v && hst.holding && hwins && (n = CFArrayGetCount(hwins)) &&
	    !CFArrayContainsValue(hwins, CFRangeMake(0, n), w)) {
		if (mak4_responds(w, "displayIfNeeded"))
			MV(w, "displayIfNeeded");
		if (CLS("CATransaction"))
			MV(CLS("CATransaction"), "flush");
		hst.shown++;
		mak4_popup_hold_end(0);
	}
}

int
mak4_popup_hold_begin(Class pop)
{
	SEL cs = MAK4_SEL("close");
	Method cm, vm;

	if (hst.holding)
		return holdcls == pop;
	cm = pop ? mak4_method(pop, "close", "v16@0:8", 0) : NULL;
	vm = pop ? mak4_method(pop, "_setVisible:", "v20@0:8B16", 1) : NULL;
	if ((holdcls && holdcls != pop) || !cm || !vm)
		return 0;
	mak4_hook_install(&vhook, vm, (IMP)hvis);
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
	holdcls = pop;
	hwins = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	hst.holding = 1;
	hst.switches++;
	return 1;
}

int
mak4_popup_hold_remove(void)
{
	mak4_popup_hold_end(0);
	if (mak4_hook_remove(&chook) & mak4_hook_remove(&vhook)) {
		holdcls = Nil;
		return 1;
	}
	return 0;
}

struct Mak4PopupHold
mak4_popup_hold_status(void)
{
	struct Mak4PopupHold r = hst;

	r.count = hwins ? (unsigned long)CFArrayGetCount(hwins) : 0;
	return r;
}
