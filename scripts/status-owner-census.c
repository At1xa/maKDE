#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <unistd.h>

#include "probe-helpers.h"
#include "../src/menubar/status-contract.h"

#ifndef MAK4_STATUS_CENSUS_OUTPUT
#error "Define MAK4_STATUS_CENSUS_OUTPUT under build/probe"
#endif

static id
object(id value, const char *name)
{
	SEL sel = sel_registerName(name);
	Method m = class_getInstanceMethod(object_getClass(value), sel);

	if (!m || strcmp(method_getTypeEncoding(m), "@16@0:8"))
		return nil;
	return ((id (*)(id, SEL))objc_msgSend)(value, sel);
}

static int
visible(id value)
{
	return ((BOOL (*)(id, SEL))objc_msgSend)(value, sel_registerName("isVisible"));
}

static id
at_index(id arr, unsigned long i)
{
	return ((id (*)(id, SEL, unsigned long))objc_msgSend)(arr, sel_registerName("objectAtIndex:"), i);
}

static void
views(FILE *file, id view, unsigned depth)
{
	id children;
	unsigned long count, i;

	if (!view || depth > 12)
		return;
	fprintf(file, "%*sview=%s window=%ld\n", depth * 2, "",
	    object_getClassName(view), msg_long(object(view, "window"), "windowNumber"));
	children = object(view, "subviews");
	count = msg_ulong(children, "count");
	for (i = 0; i < count; i++)
		views(file, at_index(children, i), depth + 1);
}

static void
itemfields(FILE *file, id item)
{
	static const char *fields[] = {"_fWindow", "_fView", "_cgsItem"};
	Class base = object_getClass(item);
	size_t i;

	if (!item || !mak4_status_contract())
		return;
	for (i = 0; i < sizeof(fields) / sizeof(*fields); i++) {
		Ivar field = class_getInstanceVariable(base, fields[i]);
		id value;

		if (!field) {
			fprintf(file, "  %s=absent\n", fields[i]);
			continue;
		}
		value = object_getIvar(item, field);
		fprintf(file, "  %s=%s pointer=%p", fields[i],
		    value ? object_getClassName(value) : "none", (void *)value);
		if (!i && value)
			fprintf(file, " window=%ld", msg_long(value, "windowNumber"));
		if (i == 2 && value) {
			Ivar reg = class_getInstanceVariable(object_getClass(value), "_windowID");
			uint32_t win;
			if (reg && !strcmp(ivar_getTypeEncoding(reg), "I")) {
				memcpy(&win, (const char *)value + ivar_getOffset(reg), sizeof(win));
				fprintf(file, " registeredWindow=%u", win);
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
	id app, windows, window, item, view, name;
	unsigned long count, i;
	CFArrayRef server;
	CFIndex j;

	snprintf(path, sizeof(path), "%s.%d.txt", MAK4_STATUS_CENSUS_OUTPUT, getpid());
	if (!(file = fopen(path, "w")))
		return;
	fprintf(file, "pid=%d contract=%d\n", getpid(), mak4_status_contract());
	app = object((id)objc_getClass("NSApplication"), "sharedApplication");
	windows = object(app, "windows");
	count = msg_ulong(windows, "count");
	server = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID);
	for (i = 0; i < count; i++) {
		long native;

		window = at_index(windows, i);
		if (msg_long(window, "level") != 25)
			continue;
		item = object(window, "statusItem");
		name = object(item, "autosaveName");
		autosave[0] = '\0';
		if (name)
			CFStringGetCString((CFStringRef)name, autosave, sizeof(autosave), kCFStringEncodingUTF8);
		native = msg_long(window, "windowNumber");
		fprintf(file, "window=%ld class=%s item=%s pointer=%p autosave=%s\n",
		    native, object_getClassName(window),
		    item ? object_getClassName(item) : "none", (void *)item, autosave);
		itemfields(file, item);
		for (j = 0; server && j < CFArrayGetCount(server); j++) {
			CFDictionaryRef rec = CFArrayGetValueAtIndex(server, j);
			long identity = 0, owner = 0, layer = 0;

			CFNumberGetValue(CFDictionaryGetValue(rec, kCGWindowNumber), kCFNumberLongType, &identity);
			if (identity != native)
				continue;
			CFNumberGetValue(CFDictionaryGetValue(rec, kCGWindowOwnerPID), kCFNumberLongType, &owner);
			CFNumberGetValue(CFDictionaryGetValue(rec, kCGWindowLayer), kCFNumberLongType, &layer);
			fprintf(file, "  serverWindow=%ld owner=%ld layer=%ld\n", identity, owner, layer);
		}
		view = object(item, "view");
		fprintf(file, "  visible=%d itemVisible=%d viewWindow=%ld\n",
		    visible(window), visible(item), msg_long(object(view, "window"), "windowNumber"));
		views(file, object(window, "contentView"), 1);
	}
	if (server)
		CFRelease(server);
	fclose(file);
}

#ifdef MAK4_STATUS_CENSUS_MAIN
int
main(int argc, char **argv)
{
	id app = object((id)objc_getClass("NSApplication"), "sharedApplication");
	id bar, item;

	msg_void_long(app, "setActivationPolicy:", 2);
	bar = object((id)objc_getClass("NSStatusBar"), "systemStatusBar");
	if (argc == 2 && !strcmp(argv[1], "--local")) {
		Class local = objc_getClass("NSLocalStatusItem");
		SEL sel = sel_registerName("_initWithStatusBar:length:priority:systemInsertOrder:activeItem:");
		Method init = class_getInstanceMethod(local, sel);

		if (!mak4_status_contract() || !init ||
		    strcmp(method_getTypeEncoding(init), "@56@0:8@16d24q32q40@48"))
			return 1;
		item = ((id (*)(id, SEL, id, double, long, long, id))objc_msgSend)(
		    msg_id((id)local, "alloc"), sel, bar, 32, 0, 0, nil);
	} else if (argc == 1) {
		item = msg_id_dbl(bar, "statusItemWithLength:", 32);
	} else {
		return 2;
	}
	if (!item || !object(item, "button"))
		return 1;
	msg_void_bool(item, "setVisible:", YES);
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .1, false);
	census();
	msg_void1(bar, "removeStatusItem:", item);
	return 0;
}
#else
__attribute__((constructor)) static void
start(void)
{
	dispatch_async(dispatch_get_main_queue(), ^{ census(); });
}
#endif
