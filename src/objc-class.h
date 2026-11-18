#ifndef MAK4_OBJC_CLASS_H
#define MAK4_OBJC_CLASS_H

/* Requires objc/runtime.h, stddef.h and stdio.h. Classes remain owned by
 * their runtime, which disposes them after the last instance is destroyed. */
static inline Class
mak4_class_allocate(Class parent, const char *prefix, const void *identity)
{
	char name[96];
	unsigned suffix = 0;

	do {
		snprintf(name, sizeof(name), "%s%p_%u", prefix, identity, suffix++);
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
		method = class_getInstanceMethod(class_getSuperclass(type), selector);
		if (!method)
			return 0;
		encoding = method_getTypeEncoding(method);
	}
	return class_addMethod(type, selector, implementation, encoding);
}

#endif
