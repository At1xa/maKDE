/* Local status items register through NSCGSStatusItem. */
#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>

#include "../objc.h"
#include "../objc-hook.h"
#include "mb-objc.h"
#include "status-registration.h"

static struct mak4_hook hook;
static CFMutableSetRef retired;
static ptrdiff_t windowoffset, parentoffset;
static Ivar cgsivar, windowivar, replicantsivar;

static uint32_t scalar(id object, ptrdiff_t offset) { uint32_t v; memcpy(&v, (const char *)object + offset, sizeof(v)); return v; }
static const void *number(uintptr_t window) { return (const void *)window; }
static int isretired(id cgs) { return CFSetContainsValue(retired, number(scalar(cgs, windowoffset))) || CFSetContainsValue(retired, number(scalar(cgs, parentoffset))); }
static void setinstalled(id self, SEL selector, BOOL value) {
	if (value && isretired(self)) value = NO;
	((void (*)(id, SEL, BOOL))hook.original)(self, selector, value);
}

int
mak4_status_registration_hook(void)
{
	Class cgs = objc_getClass("NSCGSStatusItem"), item = objc_getClass("NSLocalStatusItem");

	if (hook.method)
		return 1;
	if (!cgs || !item || !mb_ivar(cgs, "_windowID", "I", &windowoffset) ||
	    !mb_ivar(cgs, "_parentWindowID", "I", &parentoffset) ||
	    !(cgsivar = class_getInstanceVariable(item, "_cgsItem")) ||
	    strcmp(ivar_getTypeEncoding(cgsivar), "@\"NSCGSStatusItem\"") ||
	    !(windowivar = class_getInstanceVariable(item, "_fWindow")) ||
	    strcmp(ivar_getTypeEncoding(windowivar), "@\"NSStatusBarWindow\"") ||
	    !(replicantsivar = class_getInstanceVariable(item, "_replicants")) ||
	    strcmp(ivar_getTypeEncoding(replicantsivar), "@\"NSSet\""))
		return 0;
	if (!retired)
		retired = CFSetCreateMutable(NULL, 0, NULL);
	return mb_hook_admit(&hook, "NSCGSStatusItem", "setInstalled:", "v20@0:8B16", 0, 0,
	    (IMP)setinstalled);
}

void mak4_status_registration_unhook(void) { mak4_hook_remove(&hook); }

static void
installone(id item, BOOL value)
{
	id cgs;

	if (mak4_kind(item, "NSLocalStatusItem") && (cgs = object_getIvar(item, cgsivar)))
		((void (*)(id, SEL, BOOL))hook.original)(cgs, sel_registerName("setInstalled:"), value);
}

static void
install(id item, BOOL value)
{
	id replicants = MSG(id, object_getIvar(item, replicantsivar), "allObjects");
	unsigned long i, n = mak4_count(replicants);

	installone(item, value);
	for (i = 0; i < n; i++)
		installone(mak4_at(replicants, i), value);
}

void
mak4_status_registration_closed(id window, id item)
{
	const void *key = sel_registerName("mak4MenubarStatusClosedItems");
	id closed = objc_getAssociatedObject(window, key);

	if (!closed) {
		closed = mb_weakset();
		mb_setassoc(window, key, closed);
	}
	if (item)
		MSG1(void, closed, "addObject:", id, item);
}

static long windownumber(id item) {
	id window;
	return hook.method && mak4_kind(item, "NSLocalStatusItem") && (window = object_getIvar(item, windowivar)) ?
	    MSG(long, window, "windowNumber") : 0;
}

int mak4_status_registration_retire(id item) {
	long window = windownumber(item);
	if (window <= 0) return 0;
	CFSetAddValue(retired, number((uintptr_t)window));
	install(item, NO);
	return 1;
}

void mak4_status_registration_restore(id item) {
	long window = windownumber(item);
	if (window <= 0 || !CFSetContainsValue(retired, number((uintptr_t)window))) return;
	CFSetRemoveValue(retired, number((uintptr_t)window));
	install(item, MSG(BOOL, item, "isVisible"));
}
