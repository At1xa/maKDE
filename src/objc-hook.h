/*
 * Objective-C runtime hooking, dynamic class creation, and table binding.
 * Requires objc/runtime.h, stddef.h and string.h.
 *
 * A later wrapper may retain our implementation as its predecessor, so
 * removal must leave its chain intact. Dynamic classes remain owned by their
 * runtime, which disposes them after the last instance is destroyed.
 */

/* Type encoding of CGRect for method registration. */
#define MKD_ENC_RECT "{CGRect={CGPoint=dd}{CGSize=dd}}"

struct mkd_hook {
	Method method;
	SEL sel;
	IMP original, replacement;
};

struct mkd_addhook {
	Class type;
	IMP orig;
	int added, hooked;
};

struct mkd_method_desc {
	const char *name;
	IMP imp;
	const char *encoding;
};

struct mkd_hook_desc {
	const char *cls, *name, *encoding;
	int cls_method, own;
	IMP imp;
};

struct mkd_ivar_desc {
	unsigned cls_idx;
	const char *name, *encoding;
	size_t prefix;
	Ivar *ivar_out;
	ptrdiff_t *off_out;
};

static inline Method
mkd_method(Class type, const char *name, const char *encoding, int own)
{
	Method method;
	Class parent;
	SEL selector = sel_registerName(name);

	if (!type)
		return NULL;
	method = class_getInstanceMethod(type, selector);
	parent = class_getSuperclass(type);
	if (!method || strcmp(method_getTypeEncoding(method), encoding) ||
	    (own && parent &&
	     method == class_getInstanceMethod(parent, selector)))
		return NULL;
	return method;
}

static inline IMP
mkd_hook_orig(const struct mkd_hook *hook)
{
	return __atomic_load_n(&hook->original, __ATOMIC_ACQUIRE);
}

static inline void
mkd_hook_install(struct mkd_hook *hook, Method method, IMP replacement)
{
	IMP prev;

	if (__atomic_load_n(&hook->method, __ATOMIC_ACQUIRE))
		return;
	hook->sel = method_getName(method);
	hook->replacement = replacement;
	/* Publish original before swap so concurrent callers never read NULL.
	 */
	__atomic_store_n(&hook->original, method_getImplementation(method),
	                 __ATOMIC_RELEASE);
	prev = method_setImplementation(method, replacement);
	if (prev != hook->original)
		__atomic_store_n(&hook->original, prev, __ATOMIC_RELEASE);
	__atomic_store_n(&hook->method, method, __ATOMIC_RELEASE);
}

static inline int
mkd_hook_active(const struct mkd_hook *hook)
{
	Method m =
		hook ? __atomic_load_n(&hook->method, __ATOMIC_ACQUIRE) : NULL;

	return m && method_getImplementation(m) == hook->replacement;
}

static inline int
mkd_hook_remove(struct mkd_hook *hook)
{
	Method m = __atomic_load_n(&hook->method, __ATOMIC_ACQUIRE);

	if (!m)
		return 1;
	if (method_getImplementation(m) != hook->replacement)
		return 0;
	method_setImplementation(m, mkd_hook_orig(hook));
	/* Running callbacks may still read original and sel while unwinding.
	 */
	__atomic_store_n(&hook->method, NULL, __ATOMIC_RELEASE);
	return 1;
}

static inline int
mkd_addhook_set(struct mkd_addhook *h, Class t, const char *sel,
                const char *enc, IMP imp)
{
	SEL s = sel_registerName(sel);
	Method own, sup;
	IMP prev;

	if (h->hooked)
		return 1;
	if (!t || (h->type && h->type != t) ||
	    !(own = class_getInstanceMethod(t, s)) ||
	    strcmp(method_getTypeEncoding(own), enc))
		return 0;
	h->type = t;
	sup = class_getInstanceMethod(class_getSuperclass(t), s);
	if (own == sup) {
		__atomic_store_n(&h->orig, NULL, __ATOMIC_RELEASE);
		if (!class_addMethod(t, s, imp, enc))
			return 0;
		h->added = 1;
	} else if (sup && method_getImplementation(own) ==
	                          method_getImplementation(sup)) {
		__atomic_store_n(&h->orig, NULL, __ATOMIC_RELEASE);
		method_setImplementation(own, imp);
		h->added = 1;
	} else {
		__atomic_store_n(&h->orig, method_getImplementation(own),
		                 __ATOMIC_RELEASE);
		prev = method_setImplementation(own, imp);
		if (prev != h->orig)
			__atomic_store_n(&h->orig, prev, __ATOMIC_RELEASE);
	}
	h->hooked = 1;
	return 1;
}

static inline IMP
mkd_addhook_next(const struct mkd_addhook *h, SEL s)
{
	IMP o = __atomic_load_n(&h->orig, __ATOMIC_ACQUIRE);

	return o ? o :
	           class_getMethodImplementation(class_getSuperclass(h->type),
	                                         s);
}

static inline int
mkd_addhook_rm(struct mkd_addhook *h, const char *sel, IMP ours, int fin)
{
	SEL s = sel_registerName(sel);
	Method m;

	if (!h->hooked)
		return 1;
	if (h->added && !fin)
		return 1;
	if (!(m = class_getInstanceMethod(h->type, s)) ||
	    method_getImplementation(m) != ours)
		return 0;
	method_setImplementation(
		m, h->added ? class_getMethodImplementation(
				      class_getSuperclass(h->type), s) :
			      __atomic_load_n(&h->orig, __ATOMIC_ACQUIRE));
	h->hooked = h->added = 0;
	return 1;
}

static inline int
mkd_hook_admit(struct mkd_hook *hook, const char *cls, const char *name,
                const char *enc, int cls_method, int own, IMP imp)
{
	Class type;
	Method m;

	if (hook->method)
		return 1;
	if (!(type = objc_getClass(cls)))
		return 0;
	if (cls_method) {
		m = class_getClassMethod(type, sel_registerName(name));
		if (!m || strcmp(method_getTypeEncoding(m), enc))
			return 0;
	} else if (!(m = mkd_method(type, name, enc, own))) {
		return 0;
	}
	mkd_hook_install(hook, m, imp);
	return 1;
}

static inline int
mkd_hook_table_install(struct mkd_hook *hooks,
                        const struct mkd_hook_desc *desc, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		if (!mkd_hook_admit(&hooks[i], desc[i].cls, desc[i].name,
		                     desc[i].encoding, desc[i].cls_method,
		                     desc[i].own, desc[i].imp)) {
			while (i--)
				mkd_hook_remove(&hooks[i]);
			return 0;
		}
	}
	return 1;
}

static inline int
mkd_hook_table_remove(struct mkd_hook *hooks, size_t n)
{
	size_t i;
	int ok = 1;

	for (i = 0; i < n; i++)
		if (!mkd_hook_remove(&hooks[i]))
			ok = 0;
	return ok;
}

static inline Class
mkd_class_allocate(Class parent, const char *prefix, const void *identity)
{
	static const char hex[] = "0123456789abcdef";
	char name[96], digits[12];
	unsigned suffix = 0, n, p;
	uintptr_t v = (uintptr_t)identity;
	size_t base = 0, i;

	while (prefix[base] && base < 64) {
		name[base] = prefix[base];
		base++;
	}
	name[base++] = '0';
	name[base++] = 'x';
	for (i = sizeof(v) * 2; i > 0; i--)
		name[base++] = hex[(v >> ((i - 1) * 4)) & 0xf];
	name[base++] = '_';
	do {
		n = suffix++;
		p = 0;
		do {
			digits[p++] = (char)('0' + (n % 10));
			n /= 10;
		} while (n);
		for (i = 0; i < p; i++)
			name[base + i] = digits[p - 1 - i];
		name[base + p] = '\0';
	} while (objc_lookUpClass(name));
	return objc_allocateClassPair(parent, name, 0);
}

static inline int
mkd_class_ivar(Class type, const char *name, size_t size,
                const char *encoding)
{
	unsigned char alignment = 0;

	while (((size_t)1 << alignment) < sizeof(void *))
		alignment++;
	return class_addIvar(type, name, size, alignment, encoding);
}

static inline int
mkd_class_method(Class type, const char *name, IMP implementation,
                  const char *encoding)
{
	SEL selector = sel_registerName(name);
	Method method;

	if (!encoding) {
		method = class_getInstanceMethod(class_getSuperclass(type),
		                                 selector);
		if (!method)
			return 0;
		encoding = method_getTypeEncoding(method);
	}
	return class_addMethod(type, selector, implementation, encoding);
}

static inline Class
mkd_define_class(const char *super_name, const char *name, size_t data_size,
                  const struct mkd_method_desc *methods, size_t count,
                  ptrdiff_t *offset)
{
	Class super_cls, type;
	Ivar iv;
	size_t i;

	if ((type = objc_lookUpClass(name))) {
		if (offset && data_size &&
		    (iv = class_getInstanceVariable(type, "data")))
			*offset = ivar_getOffset(iv);
		return type;
	}
	if (!(super_cls = objc_getClass(super_name)) ||
	    !(type = objc_allocateClassPair(super_cls, name, 0)))
		return Nil;
	if (data_size && !mkd_class_ivar(type, "data", data_size, "?")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	for (i = 0; i < count; i++) {
		if (!mkd_class_method(type, methods[i].name, methods[i].imp,
		                       methods[i].encoding)) {
			objc_disposeClassPair(type);
			return Nil;
		}
	}
	objc_registerClassPair(type);
	if (offset && data_size &&
	    (iv = class_getInstanceVariable(type, "data")))
		*offset = ivar_getOffset(iv);
	return type;
}

struct runtime_class {
	Class type;
	ptrdiff_t offset;
};

static inline Class
mkd_define_runtime_class(struct runtime_class *rc, const char *super_name,
                         const char *name, size_t data_size,
                         const struct mkd_method_desc *methods, size_t count)
{
	if (!rc->type)
		rc->type = mkd_define_class(super_name, name, data_size,
		                            methods, count, &rc->offset);
	return rc->type;
}

static inline int
mkd_bind_ivars(Class const *classes, const struct mkd_ivar_desc *desc,
                size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		Class c = classes[desc[i].cls_idx];
		Ivar iv =
			c ? class_getInstanceVariable(c, desc[i].name) : NULL;
		const char *e;

		if (!iv)
			return 0;
		if (desc[i].encoding) {
			e = ivar_getTypeEncoding(iv);
			if (!e ||
			    (desc[i].prefix ? strncmp(e, desc[i].encoding,
			                              desc[i].prefix) :
			                      strcmp(e, desc[i].encoding)))
				return 0;
		}
		if (desc[i].ivar_out)
			*desc[i].ivar_out = iv;
		if (desc[i].off_out)
			*desc[i].off_out = ivar_getOffset(iv);
	}
	return 1;
}

/* The data ivar of an object made by mkd_define_class at offset. */
static inline void *
mkd_class_data(id object, ptrdiff_t offset)
{
	return object ? (char *)(void *)object + offset : NULL;
}
