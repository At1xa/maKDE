/*
 * Objective-C runtime hooking, dynamic class creation, and table binding.
 * Requires objc/runtime.h, stddef.h and string.h; ptrauth.h for
 * MAK4_CLASS_STUB.
 *
 * A later wrapper may retain our implementation as its predecessor, so
 * removal must leave its chain intact. Dynamic classes remain owned by their
 * runtime, which disposes them after the last instance is destroyed.
 */

#define MAK4_CLASS_STUB(sym, cls_name, init_fn)                            \
        const struct {                                                     \
                uintptr_t isa;                                             \
                Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671) \
                               initializer)(void *, uintptr_t);            \
        } sym __asm("_OBJC_CLASS_$_" cls_name) = { 1, (init_fn) }

/* Type encodings of the common method shapes. */
#define MAK4_ENC_VOID "v16@0:8"
#define MAK4_ENC_ID "@16@0:8"
#define MAK4_ENC_BOOL "B16@0:8"
#define MAK4_ENC_VOID_ID "v24@0:8@16"
#define MAK4_ENC_VOID_BOOL "v20@0:8B16"
#define MAK4_ENC_RECT "{CGRect={CGPoint=dd}{CGSize=dd}}"

struct mak4_hook {
	Method method;
	IMP original, replacement;
};

struct mak4_method_desc {
	const char *name;
	IMP imp;
	const char *encoding;
};

struct mak4_hook_desc {
	const char *cls, *name, *encoding;
	int cls_method, own;
	IMP imp;
};

struct mak4_ivar_desc {
	unsigned cls_idx;
	const char *name, *encoding;
	size_t prefix;
	Ivar *ivar_out;
	ptrdiff_t *off_out;
};

struct mak4_method_spec {
	IMP imp;
	const char *spec;
};

static inline Method
mak4_method(Class type, const char *name, const char *encoding, int own)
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

static inline void
mak4_hook_install(struct mak4_hook *hook, Method method, IMP replacement)
{
	if (hook->method)
		return;
	hook->method = method;
	hook->replacement = replacement;
	hook->original = method_setImplementation(method, replacement);
}

static inline int
mak4_hook_remove(struct mak4_hook *hook)
{
	if (!hook->method)
		return 1;
	if (method_getImplementation(hook->method) != hook->replacement)
		return 0;
	method_setImplementation(hook->method, hook->original);
	/* A running callback may still need original while it unwinds. */
	hook->method = NULL;
	return 1;
}

static inline int
mak4_hook_admit(struct mak4_hook *hook, const char *cls, const char *name,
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
	} else if (!(m = mak4_method(type, name, enc, own))) {
		return 0;
	}
	mak4_hook_install(hook, m, imp);
	return 1;
}

static inline int
mak4_hook_table_install(struct mak4_hook *hooks,
                        const struct mak4_hook_desc *desc, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++) {
		if (!mak4_hook_admit(&hooks[i], desc[i].cls, desc[i].name,
		                     desc[i].encoding, desc[i].cls_method,
		                     desc[i].own, desc[i].imp)) {
			while (i--)
				mak4_hook_remove(&hooks[i]);
			return 0;
		}
	}
	return 1;
}

static inline int
mak4_hook_table_remove(struct mak4_hook *hooks, size_t n)
{
	size_t i;
	int ok = 1;

	for (i = 0; i < n; i++)
		if (!mak4_hook_remove(&hooks[i]))
			ok = 0;
	return ok;
}

static inline Class
mak4_class_allocate(Class parent, const char *prefix, const void *identity)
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
mak4_class_ivar(Class type, const char *name, size_t size,
                const char *encoding)
{
	unsigned char alignment = 0;

	while (((size_t)1 << alignment) < sizeof(void *))
		alignment++;
	return class_addIvar(type, name, size, alignment, encoding);
}

static inline int
mak4_class_method(Class type, const char *name, IMP implementation,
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
mak4_define_class(const char *super_name, const char *name, size_t data_size,
                  const struct mak4_method_desc *methods, size_t count,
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
	if (data_size && !mak4_class_ivar(type, "data", data_size, "?")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	for (i = 0; i < count; i++) {
		if (!mak4_class_method(type, methods[i].name, methods[i].imp,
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

static inline Class
mak4_define_class_spec(const char *super_name, const char *name,
                       size_t data_size, const struct mak4_method_spec *specs,
                       size_t count, ptrdiff_t *offset)
{
	Class c = mak4_define_class(super_name, name, data_size, NULL, 0,
	                            offset);
	size_t i, n;
	const char *s, *p, *e;
	char b[64], enc[64];

	for (i = 0; c && i < count; i++) {
		s = specs[i].spec;
		e = strchr(s, '|');
		if (e) {
			n = (size_t)(e - s);
			if (n >= sizeof(enc))
				n = sizeof(enc) - 1;
			memcpy(enc, s, n);
			enc[n] = '\0';
		}
		for (s = e ? e + 1 : s; *s; s = *p ? p + 1 : p) {
			p = strchr(s, ' ');
			if (!p)
				p = s + strlen(s);
			n = (size_t)(p - s);
			if (n >= sizeof(b))
				n = sizeof(b) - 1;
			memcpy(b, s, n);
			b[n] = '\0';
			mak4_class_method(c, b, specs[i].imp, e ? enc : NULL);
		}
	}
	return c;
}

static inline int
mak4_bind_ivars(Class const *classes, const struct mak4_ivar_desc *desc,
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

static inline id
mak4_weak_ivar_get(id object, ptrdiff_t offset)
{
	return object ? objc_loadWeak((id *)((char *)object + offset)) : 0;
}

static inline void
mak4_weak_ivar_set(id object, ptrdiff_t offset, id value)
{
	if (object)
		objc_storeWeak((id *)((char *)object + offset), value);
}

/* The data ivar of an object made by mak4_define_class at offset. */
static inline void *
mak4_class_data(id object, ptrdiff_t offset)
{
	return object ? (char *)(void *)object + offset : NULL;
}
