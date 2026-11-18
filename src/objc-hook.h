#ifndef MAK4_OBJC_HOOK_H
#define MAK4_OBJC_HOOK_H

/* Requires objc/runtime.h and string.h. A later wrapper may retain our
 * implementation as its predecessor, so removal must leave its chain intact. */
struct mak4_hook {
	Method method;
	IMP original, replacement;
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
	    (own && parent && method == class_getInstanceMethod(parent, selector)))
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

#endif
