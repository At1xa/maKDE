#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../src/menubar/status-contract.h"

#ifndef MAK4_STATUS_CENSUS_OUTPUT
#error "Define MAK4_STATUS_CENSUS_OUTPUT under build/probe"
#endif

static id
object(id value, const char *name)
{
	SEL selector = sel_registerName(name);
	Method method;

	method = class_getInstanceMethod(object_getClass(value), selector);
	if (!method || strcmp(method_getTypeEncoding(method), "@16@0:8"))
		return nil;
	return ((id (*)(id, SEL))objc_msgSend)(value, selector);
}

static long
number(id value, const char *name)
{
	return ((long (*)(id, SEL))objc_msgSend)(value,
	    sel_registerName(name));
}

static int
visible(id value)
{
	return ((BOOL (*)(id, SEL))objc_msgSend)(value,
	    sel_registerName("isVisible"));
}

static void
views(FILE *file, id view, unsigned depth)
{
	id children, child;
	unsigned long count, i;

	if (!view || depth > 12)
		return;
	fprintf(file, "%*sview=%s window=%ld\n", depth * 2, "",
	    object_getClassName(view), number(object(view, "window"),
	    "windowNumber"));
	children = object(view, "subviews");
	count = number(children, "count");
	for (i = 0; i < count; i++) {
		child = ((id (*)(id, SEL, unsigned long))objc_msgSend)(
		    children, sel_registerName("objectAtIndex:"), i);
		views(file, child, depth + 1);
	}
}

static void
itemfields(FILE *file, id item)
{
	const char *fields[] = {"_fWindow", "_fView", "_cgsItem"};
	Ivar field;
	id value;
	Class base = objc_getClass("NSStatusItem");
	size_t i;

	if (!item || !mak4_status_contract())
		return;
	for (i = 0; i < sizeof(fields) / sizeof(*fields); i++) {
		field = class_getInstanceVariable(base, fields[i]);
		value = object_getIvar(item, field);
		fprintf(file, "  %s=%s pointer=%p", fields[i],
		    value ? object_getClassName(value) : "none",
		    (void *)value);
		if (!i && value)
			fprintf(file, " window=%ld",
			    number(value, "windowNumber"));
		fputc('\n', file);
	}
}

static void
census(void)
{
	char path[1024], autosave[256];
	FILE *file;
	id application, windows, window, item, view, name;
	unsigned long count, i;

	snprintf(path, sizeof(path), "%s.%d.txt", MAK4_STATUS_CENSUS_OUTPUT,
	    getpid());
	if (!(file = fopen(path, "w")))
		return;
	fprintf(file, "pid=%d contract=%d\n", getpid(),
	    mak4_status_contract());
	application = object((id)objc_getClass("NSApplication"),
	    "sharedApplication");
	windows = object(application, "windows");
	count = number(windows, "count");
	for (i = 0; i < count; i++) {
		window = ((id (*)(id, SEL, unsigned long))objc_msgSend)(
		    windows, sel_registerName("objectAtIndex:"), i);
		if (number(window, "level") != 25)
			continue;
		item = object(window, "statusItem");
		name = object(item, "autosaveName");
		autosave[0] = '\0';
		if (name)
			CFStringGetCString((CFStringRef)name, autosave,
			    sizeof(autosave), kCFStringEncodingUTF8);
		fprintf(file, "window=%ld class=%s item=%s pointer=%p "
		    "autosave=%s\n",
		    number(window, "windowNumber"),
		    object_getClassName(window),
		    item ? object_getClassName(item) : "none", (void *)item,
		    autosave);
		itemfields(file, item);
		view = object(item, "view");
		fprintf(file, "  visible=%d itemVisible=%d viewWindow=%ld\n",
		    visible(window), visible(item),
		    number(object(view, "window"), "windowNumber"));
		view = object(window, "contentView");
		views(file, view, 1);
	}
	fclose(file);
}

#ifdef MAK4_STATUS_CENSUS_MAIN
int
main(void)
{
	id application, bar, item;

	application = object((id)objc_getClass("NSApplication"),
	    "sharedApplication");
	((void (*)(id, SEL, long))objc_msgSend)(application,
	    sel_registerName("setActivationPolicy:"), 2);
	bar = object((id)objc_getClass("NSStatusBar"), "systemStatusBar");
	item = ((id (*)(id, SEL, double))objc_msgSend)(bar,
	    sel_registerName("statusItemWithLength:"), 32);
	if (!item || !object(item, "button"))
		return 1;
	census();
	((void (*)(id, SEL, id))objc_msgSend)(bar,
	    sel_registerName("removeStatusItem:"), item);
	return 0;
}
#else
__attribute__((constructor)) static void
start(void)
{
	dispatch_async(dispatch_get_main_queue(), ^{ census(); });
}
#endif
