#ifndef MAK4_MB_OBJC_H
#define MAK4_MB_OBJC_H

#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "../objc-hook.h"

/* Shared internal ObjC/CF C99 helpers for src/menubar/ (must stay __objc-free). */

struct mb_method {
	const char *name;
	IMP imp;
	const char *types;
};

static inline id
mb_dict(void)
{
	return MSG(id, CLS("NSMutableDictionary"), "dictionary");
}

static inline id
mb_arr(void)
{
	return MSG(id, CLS("NSMutableArray"), "array");
}

static inline id
mb_u64(unsigned long long n)
{
	return MSG1(id, CLS("NSNumber"), "numberWithUnsignedLongLong:",
	    unsigned long long, n);
}

static inline id
mb_bool(BOOL v)
{
	return MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, v);
}

static inline id
mb_weak(id *location)
{
	id o = objc_loadWeakRetained(location);

	return o ? MSG(id, o, "autorelease") : 0;
}

static inline const char *
mb_utf8(id s)
{
	return s ? MSG(const char *, s, "UTF8String") : "";
}

static inline int
mb_responds(id o, const char *name)
{
	return o && MSG1(BOOL, o, "respondsToSelector:", SEL,
	    sel_registerName(name));
}

static inline id
mb_getter(id o, const char *name)
{
	SEL sel;
	Method m;

	if (!o)
		return 0;
	sel = sel_registerName(name);
	m = class_getInstanceMethod(object_getClass(o), sel);
	if (!m || strcmp(method_getTypeEncoding(m), "@16@0:8"))
		return 0;
	return ((id (*)(id, SEL))objc_msgSend)(o, sel);
}

static inline int
mb_flag(id o, const char *name)
{
	SEL sel;
	Method m;

	if (!o)
		return -1;
	sel = sel_registerName(name);
	m = class_getInstanceMethod(object_getClass(o), sel);
	if (!m || strcmp(method_getTypeEncoding(m), "B16@0:8"))
		return -1;
	return ((BOOL (*)(id, SEL))objc_msgSend)(o, sel);
}

static inline int
mb_flagor(id o, const char *name, int fallback)
{
	int v = mb_flag(o, name);

	return v < 0 ? fallback : v;
}

static inline int
mb_ivar(Class type, const char *name, const char *enc, ptrdiff_t *off)
{
	Ivar ivar;

	if (!type || !(ivar = class_getInstanceVariable(type, name)) ||
	    (enc && strcmp(ivar_getTypeEncoding(ivar), enc)))
		return 0;
	if (off)
		*off = ivar_getOffset(ivar);
	return 1;
}

static inline int
mb_hook_admit(struct mak4_hook *hook, const char *cls, const char *name,
    const char *enc, int cls_method, int own, IMP imp)
{
	Class type;
	Method m;

	if (hook->method)
		return 1;
	type = objc_getClass(cls);
	if (!type)
		return 0;
	if (cls_method) {
		m = class_getClassMethod(type, sel_registerName(name));
		if (!m || strcmp(method_getTypeEncoding(m), enc))
			return 0;
	} else if (!(m = mak4_method(type, name, enc, own)))
		return 0;
	mak4_hook_install(hook, m, imp);
	return 1;
}

/* Hook that swaps a method on a subclass, or adds an override when inherited. */
struct mb_addhook {
	Class type;
	IMP original;
	int added, hooked;
};

static inline int
mb_addhook_install(struct mb_addhook *h, Class type, const char *name,
    const char *enc, IMP imp)
{
	SEL sel = sel_registerName(name);
	Method own, inherited;

	if (h->hooked)
		return 1;
	if (!type || (h->type && h->type != type))
		return 0;
	own = class_getInstanceMethod(type, sel);
	inherited = class_getInstanceMethod(class_getSuperclass(type), sel);
	if (!own || (enc && strcmp(method_getTypeEncoding(own), enc)))
		return 0;
	h->type = type;
	if (own == inherited) {
		if (!class_addMethod(type, sel, imp,
		    enc ? enc : method_getTypeEncoding(own)))
			return 0;
		h->added = 1;
	} else
		h->original = method_setImplementation(own, imp);
	h->hooked = 1;
	return 1;
}

static inline IMP
mb_addhook_next(const struct mb_addhook *h, SEL sel)
{
	return h->original ? h->original :
	    class_getMethodImplementation(class_getSuperclass(h->type), sel);
}

static inline int
mb_addhook_remove(struct mb_addhook *h, const char *name, IMP ours, int final)
{
	SEL sel = sel_registerName(name);
	Method m;

	if (!h->hooked)
		return 1;
	m = class_getInstanceMethod(h->type, sel);
	if (!m || method_getImplementation(m) != ours)
		return 0;
	if (h->added) {
		if (!final)
			return 0;
		method_setImplementation(m, class_getMethodImplementation(
		    class_getSuperclass(h->type), sel));
		h->hooked = h->added = 0;
		return 1;
	}
	method_setImplementation(m, h->original);
	h->hooked = 0;
	return 1;
}

static inline int
mb_add_methods(Class type, Class base, Protocol *protocol,
    const struct mb_method *m, size_t n)
{
	size_t i;
	SEL sel;
	Method method;
	const char *types;

	for (i = 0; i < n; i++) {
		sel = sel_registerName(m[i].name);
		types = m[i].types;
		if (!types && base && (method = class_getInstanceMethod(base, sel)))
			types = method_getTypeEncoding(method);
		if (!types && protocol)
			types = protocol_getMethodDescription(protocol, sel, NO, YES).types;
		if (!types || !class_addMethod(type, sel, m[i].imp, types))
			return 0;
	}
	return 1;
}

static inline void
mb_weak_free(id **slot)
{
	if (!*slot)
		return;
	objc_storeWeak(*slot, 0);
	free(*slot);
	*slot = NULL;
}

static inline id mb_nc(void) { return MSG(id, CLS("NSNotificationCenter"), "defaultCenter"); }
static inline id mb_dnc(void) { return MSG(id, CLS("NSDistributedNotificationCenter"), "defaultCenter"); }
static inline id mb_ws_nc(void) { return MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"), "notificationCenter"); }
static inline id mb_screens(void) { return MSG(id, CLS("NSScreen"), "screens"); }
static inline id mb_assoc(id o, const void *k) { return objc_getAssociatedObject(o, k); }
static inline void mb_setassoc(id o, const void *k, id v) { objc_setAssociatedObject(o, k, v, OBJC_ASSOCIATION_RETAIN_NONATOMIC); }
static inline id mb_weakmap(void) { return MSG(id, CLS("NSMapTable"), "weakToStrongObjectsMapTable"); }
static inline id mb_weakset(void) { return MSG(id, CLS("NSHashTable"), "weakObjectsHashTable"); }
static inline void mb_add(id a, id o) { MSG1(void, a, "addObject:", id, o); }
static inline BOOL mb_has(id c, id o) { return c && MSG1(BOOL, c, "containsObject:", id, o); }
static inline id mb_get(id m, id k) { return m ? MSG1(id, m, "objectForKey:", id, k) : 0; }
static inline void mb_set(id m, id k, id v) { MSG2(void, m, "setObject:forKey:", id, v, id, k); }
static inline void mb_del(id m, id k) { MSG1(void, m, "removeObjectForKey:", id, k); }
static inline BOOL mb_eq(id a, id b) { return a && MSG1(BOOL, a, "isEqual:", id, b); }
static inline BOOL mb_eqs(id a, const char *s) { return mb_eq(a, STR(s)); }
static inline id mb_copy(id o) { return o ? MSG(id, o, "copy") : 0; }
static inline id mb_ar(id o) { return o ? MSG(id, o, "autorelease") : 0; }
static inline CGRect mb_frame(id v) { return MSG(CGRect, v, "frame"); }
static inline CGRect mb_bounds(id v) { return MSG(CGRect, v, "bounds"); }
static inline void mb_setframe(id v, CGRect r) { MSG1(void, v, "setFrame:", CGRect, r); }
static inline BOOL mb_visible(id w) { return w && MSG(BOOL, w, "isVisible"); }
static inline long mb_winnum(id w) { return w ? MSG(long, w, "windowNumber") : 0; }
static inline unsigned long long mb_u64v(id o) { return MSG(unsigned long long, o, "unsignedLongLongValue"); }
static inline BOOL mb_boolv(id o) { return MSG(BOOL, o, "boolValue"); }
static inline double mb_doublev(id o) { return MSG(double, o, "doubleValue"); }
static inline id mb_rectval(CGRect r) { return MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect, r); }
static inline id mb_addobs(id c, id n, id o, id q, void (^b)(id)) {
	return MSG4(id, c, "addObserverForName:object:queue:usingBlock:", id, n, id, o, id, q, void (^)(id), b);
}

#endif
