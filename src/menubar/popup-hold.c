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

void
mkd_popup_hold_end(int early)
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
			MKD_SEL("close"));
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
		if (mkd_responds(w, "displayIfNeeded"))
			MV(w, "displayIfNeeded");
		if (CLS("CATransaction"))
			MV(CLS("CATransaction"), "flush");
		hst.shown++;
		mkd_popup_hold_end(0);
	}
}

int
mkd_popup_hold_begin(Class pop)
{
	SEL cs = MKD_SEL("close");
	Method cm, vm;

	if (hst.holding)
		return holdcls == pop;
	cm = pop ? mkd_method(pop, "close", "v16@0:8", 0) : NULL;
	vm = pop ? mkd_method(pop, "_setVisible:", "v20@0:8B16", 1) : NULL;
	if ((holdcls && holdcls != pop) || !cm || !vm)
		return 0;
	mkd_hook_install(&vhook, vm, (IMP)hvis);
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
mkd_popup_hold_remove(void)
{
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
