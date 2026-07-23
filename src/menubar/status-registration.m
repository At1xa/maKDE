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
#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <string.h>

#include "status-registration.h"

static void setinstalled(id self, SEL selector, BOOL value);

static Method method;
static IMP original;
static NSMutableIndexSet *retired; /* item window numbers */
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

	memcpy(&value, (const char *)(__bridge const void *)object + offset,
	    sizeof(value));
	return value;
}

static int
isretired(id cgs)
{
	return [retired containsIndex:scalar(cgs, windowoffset)] ||
	    [retired containsIndex:scalar(cgs, parentoffset)];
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
	Ivar w, p;
	Method m;

	if (method)
		return 1;
	if (!cgs || !admitivar(cgs, "_windowID", "I", &w) ||
	    !admitivar(cgs, "_parentWindowID", "I", &p) ||
	    !admitivar(NSStatusItem.class, "_cgsItem", "@\"NSCGSStatusItem\"",
	    &cgsivar) ||
	    !admitivar(NSStatusItem.class, "_fWindow", "@\"NSStatusBarWindow\"",
	    &windowivar) ||
	    !admitivar(NSStatusItem.class, "_replicants", "@\"NSMutableArray\"",
	    &replicantsivar))
		return 0;
	m = class_getInstanceMethod(cgs, @selector(setInstalled:));
	if (!m || strcmp(method_getTypeEncoding(m), "v20@0:8B16"))
		return 0;
	windowoffset = ivar_getOffset(w);
	parentoffset = ivar_getOffset(p);
	if (!retired)
		retired = [NSMutableIndexSet new];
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
install(NSStatusItem *item, BOOL value)
{
	id cgs;

	if ((cgs = object_getIvar(item, cgsivar)))
		((void (*)(id, SEL, BOOL))original)(cgs, @selector(setInstalled:),
		    value);
	for (NSStatusItem *replicant in object_getIvar(item, replicantsivar))
		if ((cgs = object_getIvar(replicant, cgsivar)))
			((void (*)(id, SEL, BOOL))original)(cgs,
			    @selector(setInstalled:), value);
}

void
mak4_status_registration_closed(NSWindow *window, NSStatusItem *item)
{
	const void *key = sel_registerName("mak4MenubarStatusClosedItems");
	NSHashTable *closed = objc_getAssociatedObject(window, key);

	if (!closed) {
		closed = [NSHashTable weakObjectsHashTable];
		objc_setAssociatedObject(window, key, closed,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	}
	if (item)
		[closed addObject:item];
}

int
mak4_status_registration_retire(NSStatusItem *item)
{
	NSWindow *window;

	if (!method || !item || !(window = object_getIvar(item, windowivar)) ||
	    window.windowNumber <= 0)
		return 0;
	[retired addIndex:(NSUInteger)window.windowNumber];
	install(item, NO);
	return 1;
}

void
mak4_status_registration_restore(NSStatusItem *item)
{
	NSWindow *window;

	if (!method || !item || !(window = object_getIvar(item, windowivar)) ||
	    ![retired containsIndex:(NSUInteger)window.windowNumber])
		return;
	[retired removeIndex:(NSUInteger)window.windowNumber];
	install(item, item.visible);
}
