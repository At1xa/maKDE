#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "factory.h"

struct hook {
	const char *selector, *encoding;
	IMP replacement, original;
	Method method;
};

static id plain(id, SEL, id);
static id options(id, SEL, id, unsigned long long);
static id configured(id, SEL, id, id);
static struct hook hooks[] = {
    {"initWithURL:", "@24@0:8@16", (IMP)plain, NULL, NULL},
    {"initWithURL:options:", "@32@0:8@16Q24", (IMP)options, NULL, NULL},
    {"initWithURL:iconConfiguration:", "@32@0:8@16@24", (IMP)configured, NULL,
     NULL},
};
static id (*replace_icon)(id, id);
static dispatch_group_t work;

int
mak4_folder_factory_generic(id icon)
{
	Class generic = objc_getClass("ISGenericFolderIcon");
	Class type = objc_getClass("ISTypeIcon");
	const char *name;

	if (!icon)
		return 0;
	if (generic && MSG1(BOOL, icon, "isKindOfClass:", Class, generic))
		return 1;
	if (!type || object_getClass(icon) != type)
		return 0;
	name = MSG(const char *, MSG(id, icon, "type"), "UTF8String");
	return name && !strcmp(name, "public.folder");
}

static id
replace(id icon, id url)
{
	if (url && MSG(BOOL, url, "isFileURL") &&
	    mak4_folder_factory_generic(icon))
		return replace_icon(icon, url);
	return icon;
}

static id
plain(id self, SEL cmd, id url)
{
	id icon;

	dispatch_group_enter(work);
	icon = ((id (*)(id, SEL, id))hooks[0].original)(self, cmd, url);
	icon = replace(icon, url);
	dispatch_group_leave(work);
	return icon;
}

static id
options(id self, SEL cmd, id url, unsigned long long flags)
{
	id icon;

	dispatch_group_enter(work);
	icon = ((id (*)(id, SEL, id, unsigned long long))hooks[1].original)(
	    self, cmd, url, flags);
	icon = replace(icon, url);
	dispatch_group_leave(work);
	return icon;
}

static id
configured(id self, SEL cmd, id url, id configuration)
{
	id icon;

	dispatch_group_enter(work);
	icon = ((id (*)(id, SEL, id, id))hooks[2].original)(self, cmd, url,
							    configuration);
	icon = replace(icon, url);
	dispatch_group_leave(work);
	return icon;
}

int
mak4_folder_factory_active(void)
{
	size_t i;

	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++)
		if (!hooks[i].method ||
		    method_getImplementation(hooks[i].method) !=
			hooks[i].replacement)
			return 0;
	return 1;
}

int
mak4_folder_factory_attached(void)
{
	size_t i;

	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++)
		if (hooks[i].method &&
		    method_getImplementation(hooks[i].method) ==
			hooks[i].replacement)
			return 1;
	return 0;
}

int
mak4_folder_factory_install(id (*callback)(id, id), dispatch_group_t group)
{
	Class factory = objc_getClass("ISIconFactory");
	Method type_method;
	struct hook *h;
	size_t i;

	if (!callback || !group || !factory)
		return 0;
	type_method = class_getInstanceMethod(objc_getClass("ISTypeIcon"),
					      sel_registerName("type"));
	if (!type_method ||
	    strcmp(method_getTypeEncoding(type_method), "@16@0:8"))
		return 0;
	/* Resolve every selector and ABI before changing any method. */
	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++) {
		h = &hooks[i];
		h->method = class_getInstanceMethod(
		    factory, sel_registerName(h->selector));
		if (!h->method ||
		    strcmp(method_getTypeEncoding(h->method), h->encoding))
			return 0;
	}
	replace_icon = callback;
	work = group;
	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++) {
		h = &hooks[i];
		if (method_getImplementation(h->method) != h->replacement)
			h->original = method_setImplementation(h->method,
							       h->replacement);
	}
	return 1;
}

void
mak4_folder_factory_restore(void)
{
	struct hook *h;
	size_t i;

	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++) {
		h = &hooks[i];
		if (h->method && h->original &&
		    method_getImplementation(h->method) == h->replacement)
			method_setImplementation(h->method, h->original);
	}
}
