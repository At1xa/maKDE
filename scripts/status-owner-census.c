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
	Class base = object_getClass(item);
	Ivar registration;
	uint32_t window;
	size_t i;

	if (!item || !mak4_status_contract())
		return;
	for (i = 0; i < sizeof(fields) / sizeof(*fields); i++) {
		field = class_getInstanceVariable(base, fields[i]);
		if (!field) {
			fprintf(file, "  %s=absent\n", fields[i]);
			continue;
		}
		value = object_getIvar(item, field);
		fprintf(file, "  %s=%s pointer=%p", fields[i],
		    value ? object_getClassName(value) : "none",
		    (void *)value);
		if (!i && value)
			fprintf(file, " window=%ld",
			    number(value, "windowNumber"));
		if (i == 2 && value) {
			registration = class_getInstanceVariable(object_getClass(value),
			    "_windowID");
			if (registration && !strcmp(ivar_getTypeEncoding(registration), "I")) {
				memcpy(&window, (const char *)value +
				    ivar_getOffset(registration), sizeof(window));
				fprintf(file, " registeredWindow=%u", window);
			}
		}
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
	CFArrayRef server;
	CFIndex j;
	CFDictionaryRef record;
	long native, owner, layer, identity;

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
	server = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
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
		native = number(window, "windowNumber");
		for (j = 0; server && j < CFArrayGetCount(server); j++) {
			record = CFArrayGetValueAtIndex(server, j);
			identity = owner = layer = 0;
			CFNumberGetValue(CFDictionaryGetValue(record, kCGWindowNumber),
			    kCFNumberLongType, &identity);
			if (identity != native)
				continue;
			CFNumberGetValue(CFDictionaryGetValue(record, kCGWindowOwnerPID),
			    kCFNumberLongType, &owner);
			CFNumberGetValue(CFDictionaryGetValue(record, kCGWindowLayer),
			    kCFNumberLongType, &layer);
			fprintf(file, "  serverWindow=%ld owner=%ld layer=%ld\n",
			    identity, owner, layer);
		}
		view = object(item, "view");
		fprintf(file, "  visible=%d itemVisible=%d viewWindow=%ld\n",
		    visible(window), visible(item),
		    number(object(view, "window"), "windowNumber"));
		view = object(window, "contentView");
		views(file, view, 1);
	}
	if (server)
		CFRelease(server);
	fclose(file);
}

#ifdef MAK4_STATUS_CENSUS_MAIN
int
main(int argc, char **argv)
{
	id application, bar, item;
	Class local;
	Method initializer;
	SEL selector;

	application = object((id)objc_getClass("NSApplication"),
	    "sharedApplication");
	((void (*)(id, SEL, long))objc_msgSend)(application,
	    sel_registerName("setActivationPolicy:"), 2);
	bar = object((id)objc_getClass("NSStatusBar"), "systemStatusBar");
	if (argc == 2 && !strcmp(argv[1], "--local")) {
		local = objc_getClass("NSLocalStatusItem");
		selector = sel_registerName("_initWithStatusBar:length:priority:"
		    "systemInsertOrder:activeItem:");
		initializer = class_getInstanceMethod(local, selector);
		if (!mak4_status_contract() || !initializer ||
		    strcmp(method_getTypeEncoding(initializer),
		    "@56@0:8@16d24q32q40@48"))
			return 1;
		item = ((id (*)(id, SEL))objc_msgSend)((id)local,
		    sel_registerName("alloc"));
		item = ((id (*)(id, SEL, id, double, long, long, id))objc_msgSend)(
		    item, selector, bar, 32, 0, 0, nil);
	} else if (argc == 1) {
		item = ((id (*)(id, SEL, double))objc_msgSend)(bar,
		    sel_registerName("statusItemWithLength:"), 32);
	} else {
		return 2;
	}
	if (!item || !object(item, "button"))
		return 1;
	((void (*)(id, SEL, BOOL))objc_msgSend)(item,
	    sel_registerName("setVisible:"), YES);
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .1, false);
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
