#include <CoreFoundation/CoreFoundation.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "factory.h"

struct hook { const char *selector, *encoding; IMP replacement, original; Method method; };

static id plain(id, SEL, id);
static id options(id, SEL, id, unsigned long long);
static id configured(id, SEL, id, id);
static struct hook hooks[] = {
	{ "initWithURL:", "@24@0:8@16", (IMP)plain, NULL, NULL },
	{ "initWithURL:options:", "@32@0:8@16Q24", (IMP)options, NULL, NULL },
	{ "initWithURL:iconConfiguration:", "@32@0:8@16@24", (IMP)configured, NULL, NULL },
};
#define NHOOKS (sizeof(hooks) / sizeof(*hooks))
static id (*replace_icon)(id, id);
static dispatch_group_t work;

int
mak4_folder_factory_generic(id icon)
{
	Class generic = objc_getClass("ISGenericFolderIcon"), type = objc_getClass("ISTypeIcon");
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
	return url && MSG(BOOL, url, "isFileURL") && mak4_folder_factory_generic(icon) ? replace_icon(icon, url) : icon;
}

static id
plain(id self, SEL cmd, id url)
{
	id icon;
	dispatch_group_enter(work);
	icon = replace(((id (*)(id, SEL, id))hooks[0].original)(self, cmd, url), url);
	dispatch_group_leave(work);
	return icon;
}

static id
options(id self, SEL cmd, id url, unsigned long long flags)
{
	id icon;
	dispatch_group_enter(work);
	icon = replace(((id (*)(id, SEL, id, unsigned long long))hooks[1].original)(self, cmd, url, flags), url);
	dispatch_group_leave(work);
	return icon;
}

static id
configured(id self, SEL cmd, id url, id configuration)
{
	id icon;
	dispatch_group_enter(work);
	icon = replace(((id (*)(id, SEL, id, id))hooks[2].original)(self, cmd, url, configuration), url);
	dispatch_group_leave(work);
	return icon;
}

static int
factory_state(int all)
{
	for (size_t i = 0; i < NHOOKS; i++) {
		int match = hooks[i].method && method_getImplementation(hooks[i].method) == hooks[i].replacement;
		if (all != match)
			return match;
	}
	return all;
}

int mak4_folder_factory_active(void) { return factory_state(1); }
int mak4_folder_factory_attached(void) { return factory_state(0); }

int
mak4_folder_factory_install(id (*callback)(id, id), dispatch_group_t group)
{
	Class factory = objc_getClass("ISIconFactory");
	Method type_method = class_getInstanceMethod(objc_getClass("ISTypeIcon"), sel_registerName("type"));

	if (!callback || !group || !factory || !type_method || strcmp(method_getTypeEncoding(type_method), "@16@0:8"))
		return 0;
	for (size_t i = 0; i < NHOOKS; i++) {
		hooks[i].method = class_getInstanceMethod(factory, sel_registerName(hooks[i].selector));
		if (!hooks[i].method || strcmp(method_getTypeEncoding(hooks[i].method), hooks[i].encoding))
			return 0;
	}
	replace_icon = callback;
	work = group;
	for (size_t i = 0; i < NHOOKS; i++)
		if (method_getImplementation(hooks[i].method) != hooks[i].replacement) {
			hooks[i].original = method_getImplementation(hooks[i].method);
			method_setImplementation(hooks[i].method, hooks[i].replacement);
		}
	return 1;
}

void
mak4_folder_factory_restore(void)
{
	for (size_t i = 0; i < NHOOKS; i++)
		if (hooks[i].method && hooks[i].original && method_getImplementation(hooks[i].method) == hooks[i].replacement)
			method_setImplementation(hooks[i].method, hooks[i].original);
}
