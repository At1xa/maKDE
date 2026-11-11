#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include "../src/objc.h"
#include <dispatch/dispatch.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

struct hook {
	const char *selector, *encoding;
	Method method;
	IMP original, trace;
};

static id plain(id, SEL, id);
static id options(id, SEL, id, unsigned long long);
static id configured(id, SEL, id, id);
static struct hook hooks[] = {
    {"initWithURL:", "@24@0:8@16", NULL, NULL, (IMP)plain},
    {"initWithURL:options:", "@32@0:8@16Q24", NULL, NULL, (IMP)options},
    {"initWithURL:iconConfiguration:", "@32@0:8@16@24", NULL, NULL,
     (IMP)configured},
};
static FILE *output;

static id
record(SEL cmd, id url, id icon)
{
	flockfile(output);
	fprintf(output, "%s %s -> %s\n", sel_getName(cmd),
		MSG(const char *, MSG(id, url, "path"), "UTF8String"),
		object_getClassName(icon));
	if (class_getInstanceMethod(object_getClass(icon),
				    sel_registerName("type")))
		fprintf(output, "type=%s\n",
			MSG(const char *,
			    MSG(id, MSG(id, icon, "type"), "description"),
			    "UTF8String"));
	fflush(output);
	funlockfile(output);
	return icon;
}

static id
plain(id self, SEL cmd, id url)
{
	return record(
	    cmd, url,
	    ((id (*)(id, SEL, id))hooks[0].original)(self, cmd, url));
}

static id
options(id self, SEL cmd, id url, unsigned long long flags)
{
	return record(
	    cmd, url,
	    ((id (*)(id, SEL, id, unsigned long long))hooks[1].original)(
		self, cmd, url, flags));
}

static id
configured(id self, SEL cmd, id url, id configuration)
{
	return record(cmd, url,
		      ((id (*)(id, SEL, id, id))hooks[2].original)(
			  self, cmd, url, configuration));
}

static void
restore(void *unused)
{
	size_t i;
	(void)unused;
	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++)
		if (method_getImplementation(hooks[i].method) ==
		    hooks[i].trace)
			method_setImplementation(hooks[i].method,
						 hooks[i].original);
	fputs("restored\n", output);
	fflush(output);
}

__attribute__((constructor)) static void
start(void)
{
	size_t i;
	Class type = objc_getClass("ISIconFactory");
	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++) {
		hooks[i].method = class_getInstanceMethod(
		    type, sel_registerName(hooks[i].selector));
		if (!hooks[i].method ||
		    strcmp(method_getTypeEncoding(hooks[i].method),
			   hooks[i].encoding))
			return;
	}
	output = fopen("/private/tmp/mak4-finder-factory-probe.txt", "a");
	if (!output)
		return;
	fputs("start\n", output);
	fflush(output);
	for (i = 0; i < sizeof(hooks) / sizeof(*hooks); i++)
		hooks[i].original =
		    method_setImplementation(hooks[i].method, hooks[i].trace);
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW, 8 * NSEC_PER_SEC),
			 dispatch_get_main_queue(), NULL, restore);
}
