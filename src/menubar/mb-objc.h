/*
 * Shared internal ObjC/CF C99 helpers for src/menubar/ (must stay
 * __objc-free). Requires CoreFoundation/CoreFoundation.h, objc/message.h,
 * objc/runtime.h, stddef.h, string.h and ../objc.h; ../objc-hook.h for
 * mb_hook_admit; CoreGraphics/CGGeometry.h for rect helpers; stdlib.h for
 * mb_weak_free.
 */

struct mb_method {
	const char *name;
	IMP imp;
	const char *types;
};

static inline id
mb_dict(void)
{
	return mak4_dict();
}

static inline id
mb_arr(void)
{
	return mak4_arr();
}

static inline id
mb_u64(unsigned long long n)
{
	return mak4_u64(n);
}

static inline id
mb_bool(BOOL v)
{
	return mak4_boolean(v);
}

static inline id
mb_weak(id *location)
{
	id o = objc_loadWeakRetained(location);

	return mak4_ar(o);
}

static inline const char *
mb_utf8(id s)
{
	return mak4_utf8(s);
}

static inline int
mb_responds(id o, const char *name)
{
	return mak4_responds(o, name);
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

#ifdef MAK4_HOOK_API
static inline int
mb_hook_admit(struct mak4_hook *hook, const char *cls, const char *name,
              const char *enc, int cls_method, int own, IMP imp)
{
	return mak4_hook_admit(hook, cls, name, enc, cls_method, own, imp);
}
#endif

/* Hook that swaps a method on a subclass, or adds an override when inherited.
 */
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
	} else {
		h->original = method_setImplementation(own, imp);
	}
	h->hooked = 1;
	return 1;
}

static inline IMP
mb_addhook_next(const struct mb_addhook *h, SEL sel)
{
	return h->original ? h->original :
	                     class_getMethodImplementation(
				     class_getSuperclass(h->type), sel);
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
		method_setImplementation(
			m, class_getMethodImplementation(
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
		if (!types && base &&
		    (method = class_getInstanceMethod(base, sel)))
			types = method_getTypeEncoding(method);
		if (!types && protocol)
			types = protocol_getMethodDescription(protocol, sel,
			                                      NO, YES)
			                .types;
		if (!types || !class_addMethod(type, sel, m[i].imp, types))
			return 0;
	}
	return 1;
}

#ifdef _STDLIB_H_
static inline void
mb_weak_free(id **slot)
{
	if (!*slot)
		return;
	objc_storeWeak(*slot, 0);
	free(*slot);
	*slot = NULL;
}
#endif

static inline id
mb_nc(void)
{
	return mak4_nc();
}
static inline id
mb_dnc(void)
{
	return mak4_dnc();
}
static inline id
mb_ws_nc(void)
{
	return mak4_ws_nc();
}
static inline id
mb_screens(void)
{
	return mak4_screens();
}
static inline id
mb_assoc(id o, const void *k)
{
	return mak4_assoc(o, k);
}
static inline void
mb_setassoc(id o, const void *k, id v)
{
	mak4_setassoc(o, k, v);
}
static inline id
mb_weakmap(void)
{
	return mak4_weakmap();
}
static inline id
mb_weakset(void)
{
	return mak4_weakset();
}
static inline void
mb_add(id a, id o)
{
	mak4_add(a, o);
}
static inline BOOL
mb_has(id c, id o)
{
	return (BOOL)mak4_has(c, o);
}
static inline id
mb_get(id m, id k)
{
	return m ? MSG1(id, m, "objectForKey:", id, k) : 0;
}
static inline void
mb_set(id m, id k, id v)
{
	mak4_set(m, k, v);
}
static inline void
mb_del(id m, id k)
{
	mak4_del(m, k);
}
static inline BOOL
mb_eq(id a, id b)
{
	return (BOOL)mak4_eq(a, b);
}
static inline BOOL
mb_eqs(id a, const char *s)
{
	return (BOOL)mak4_eqs(a, s);
}
static inline id
mb_copy(id o)
{
	return mak4_copy(o);
}
static inline id
mb_ar(id o)
{
	return mak4_ar(o);
}
static inline BOOL
mb_visible(id w)
{
	return (BOOL)mak4_visible(w);
}
static inline long
mb_winnum(id w)
{
	return mak4_winnum(w);
}
static inline unsigned long long
mb_u64v(id o)
{
	return mak4_u64v(o);
}
static inline BOOL
mb_boolv(id o)
{
	return (BOOL)mak4_flag(o);
}
static inline double
mb_doublev(id o)
{
	return mak4_double(o);
}
#if defined(CGGEOMETRY_H_) || defined(CF_DEFINES_CG_TYPES)
static inline CGRect
mb_frame(id v)
{
	return mak4_frame(v);
}
static inline CGRect
mb_bounds(id v)
{
	return mak4_bounds(v);
}
static inline void
mb_setframe(id v, CGRect r)
{
	mak4_setframe(v, r);
}
static inline id
mb_rectval(CGRect r)
{
	return mak4_rectval(r);
}
#endif
#ifdef __BLOCKS__
static inline id
mb_addobs(id c, id n, id o, id q, void (^b)(id))
{
	return mak4_addobs(c, n, o, q, b);
}
#endif
