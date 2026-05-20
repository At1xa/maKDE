/*
 * A status item drawn by the panel leaves WindowServer's system status bar.
 * AppKit 14.5 registers an item through its NSCGSStatusItem (_cgsItem):
 * -setInstalled: marks it in a transaction whose commit calls
 * SLSTransactionSystemStatusBarRegisterSortedWindow (replicants:
 * ...RegisterReplicantWindow) while installed and
 * SLSTransactionSystemStatusBarUnregisterWindow otherwise. Showing an item
 * again installs it, so -setInstalled: keeps a retired item's registrations,
 * and its replicants' (parent window), out.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <string.h>

#include "../objc.h"
#include "status-registration.h"

static void setinstalled(id self, SEL selector, BOOL value);

static Method method;
static IMP original;
static CFMutableSetRef retired; /* item window numbers */
static ptrdiff_t windowoffset, parentoffset;
static Ivar cgsivar, windowivar, replicantsivar;

static int
admitivar(Class class, const char *name, const char *type, Ivar *out)
{
	Ivar v;

	if (!(v = class_getInstanceVariable(class, name)) ||
	    strcmp(ivar_getTypeEncoding(v), type))
		return 0;
	*out = v;
	return 1;
}

static uint32_t
scalar(id object, ptrdiff_t offset)
{
	uint32_t value;

	memcpy(&value, (const char *)object + offset, sizeof(value));
	return value;
}

static const void *
number(uintptr_t window)
{
	return (const void *)window;
}

static int
isretired(id cgs)
{
	return CFSetContainsValue(retired, number(scalar(cgs, windowoffset))) ||
	    CFSetContainsValue(retired, number(scalar(cgs, parentoffset)));
}

static void
setinstalled(id self, SEL selector, BOOL value)
{
	if (value && isretired(self))
		value = NO;
	((void (*)(id, SEL, BOOL))original)(self, selector, value);
}

int
mak4_status_registration_hook(void)
{
	Class cgs = objc_getClass("NSCGSStatusItem");
	Class item = objc_getClass("NSStatusItem");
	Ivar w, p;
	Method m;

	if (method)
		return 1;
	if (!cgs || !item || !admitivar(cgs, "_windowID", "I", &w) ||
	    !admitivar(cgs, "_parentWindowID", "I", &p) ||
	    !admitivar(item, "_cgsItem", "@\"NSCGSStatusItem\"", &cgsivar) ||
	    !admitivar(item, "_fWindow", "@\"NSStatusBarWindow\"",
	    &windowivar) ||
	    !admitivar(item, "_replicants", "@\"NSMutableArray\"",
	    &replicantsivar))
		return 0;
	m = class_getInstanceMethod(cgs, sel_registerName("setInstalled:"));
	if (!m || strcmp(method_getTypeEncoding(m), "v20@0:8B16"))
		return 0;
	windowoffset = ivar_getOffset(w);
	parentoffset = ivar_getOffset(p);
	if (!retired)
		retired = CFSetCreateMutable(NULL, 0, NULL);
	original = method_getImplementation(m);
	method = m;
	method_setImplementation(m, (IMP)setinstalled);
	return 1;
}

void
mak4_status_registration_unhook(void)
{
	if (method && method_getImplementation(method) == (IMP)setinstalled) {
		method_setImplementation(method, original);
		method = NULL;
	}
}

static void
installone(id item, BOOL value)
{
	id cgs;

	if ((cgs = object_getIvar(item, cgsivar)))
		((void (*)(id, SEL, BOOL))original)(cgs,
		    sel_registerName("setInstalled:"), value);
}

static void
install(id item, BOOL value)
{
	id replicants;
	unsigned long i, n;

	installone(item, value);
	replicants = object_getIvar(item, replicantsivar);
	n = replicants ? MSG(unsigned long, replicants, "count") : 0;
	for (i = 0; i < n; i++)
		installone(MSG1(id, replicants, "objectAtIndex:", unsigned long,
		    i), value);
}

void
mak4_status_registration_closed(id window, id item)
{
	const void *key = sel_registerName("mak4MenubarStatusClosedItems");
	id closed = objc_getAssociatedObject(window, key);

	if (!closed) {
		closed = MSG(id, CLS("NSHashTable"), "weakObjectsHashTable");
		objc_setAssociatedObject(window, key, closed,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	}
	if (item)
		MSG1(void, closed, "addObject:", id, item);
}

static long
windownumber(id item)
{
	id window;

	if (!method || !item || !(window = object_getIvar(item, windowivar)))
		return 0;
	return MSG(long, window, "windowNumber");
}

int
mak4_status_registration_retire(id item)
{
	long window = windownumber(item);

	if (window <= 0)
		return 0;
	CFSetAddValue(retired, number((uintptr_t)window));
	install(item, NO);
	return 1;
}

void
mak4_status_registration_restore(id item)
{
	long window = windownumber(item);

	if (window <= 0 || !CFSetContainsValue(retired,
	    number((uintptr_t)window)))
		return;
	CFSetRemoveValue(retired, number((uintptr_t)window));
	install(item, MSG(BOOL, item, "isVisible"));
}
