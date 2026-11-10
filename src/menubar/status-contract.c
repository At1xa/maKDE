#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <float.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../objc.h"
#include "status-contract.h"

static int
iskind(id object, Class base)
{
	Class class;

	for (class = object_getClass(object); class;
	    class = class_getSuperclass(class))
		if (class == base)
			return 1;
	return 0;
}

static id
object(id value, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
}

static Method
appkitmethod(Class type, const char *name, const char *encoding, int meta)
{
	Class appkit = objc_getClass("NSApplication");
	const char *path = appkit ? class_getImageName(appkit) : NULL;
	Method method;
	Dl_info image;
	IMP implementation;

	if (!type || !path)
		return NULL;
	method = meta ? class_getClassMethod(type, sel_registerName(name)) :
	    class_getInstanceMethod(type, sel_registerName(name));
	if (!method || strcmp(method_getTypeEncoding(method), encoding))
		return NULL;
	implementation = method_getImplementation(method);
	return dladdr(ptrauth_strip((void *)implementation,
	    ptrauth_key_function_pointer), &image) &&
	    !strcmp(image.dli_fname, path) ? method : NULL;
}

static int
dispose(id item, id window)
{
	Method method;
	SEL selector;
	long number;

	if (!iskind(window, objc_getClass("NSStatusBarWindow")))
		return 0;
	selector = sel_registerName("statusItem");
	method = class_getInstanceMethod(object_getClass(window), selector);
	if (!method || strcmp(method_getTypeEncoding(method), "@16@0:8") ||
	    object(window, "statusItem") != item)
		return 0;
	if (MSG(BOOL, window, "isVisible"))
		return 0;
	selector = sel_registerName("windowNumber");
	number = ((long (*)(id, SEL))objc_msgSend)(window, selector);
	if (number < 0)
		return 1;
	selector = sel_registerName("_termWindowIfOwner");
	method = appkitmethod(objc_getClass("NSWindow"), "_termWindowIfOwner",
	    "v16@0:8", 0);
	if (!method || method != class_getInstanceMethod(object_getClass(window),
	    selector))
		return 0;
	((void (*)(id, SEL))objc_msgSend)(window, selector);
	return ((long (*)(id, SEL))objc_msgSend)(window,
	    sel_registerName("windowNumber")) == -1;
}

int
mak4_status_dispose_backings(void *value, void *retired_window)
{
	id item = value, window, application;
	Class base = objc_getClass("NSStatusItem");
	CFArrayRef windows;
	CFIndex i;
	Method method;
	Ivar field;
	int result = 1;

	if (!pthread_main_np() || !iskind(item, base) ||
	    !mak4_status_contract())
		return 0;
	field = class_getInstanceVariable(base, "_fView");
	if (!iskind(object_getIvar(item, field),
	    objc_getClass("NSStatusBarButton")))
		return -1;
	field = class_getInstanceVariable(base, "_fWindow");
	if (object_getIvar(item, field))
		return 0;
	if (retired_window && !dispose(item, retired_window))
		result = 0;
	application = object((id)objc_getClass("NSApplication"),
	    "sharedApplication");
	windows = (CFArrayRef)object(application, "windows");
	for (i = 0; windows && i < CFArrayGetCount(windows); i++) {
		window = (id)CFArrayGetValueAtIndex(windows, i);
		if (window == retired_window ||
		    !iskind(window, objc_getClass("NSStatusBarWindow")))
			continue;
		method = class_getInstanceMethod(object_getClass(window),
		    sel_registerName("statusItem"));
		if (method &&
		    !strcmp(method_getTypeEncoding(method), "@16@0:8") &&
		    object(window, "statusItem") == item &&
		    !dispose(item, window))
			result = 0;
	}
	return result;
}

int
mak4_status_window_term(void *item, void *window)
{
	if (!pthread_main_np() || !mak4_status_contract())
		return 0;
	return dispose(item, window);
}

void *
mak4_status_native_items(void)
{
	Class bar = objc_getClass("NSStatusBar");
	Ivar storage;
	id owner, items, list;
	unsigned long i, count;

	if (!pthread_main_np() ||
	    !appkitmethod(bar, "systemStatusBar", "@16@0:8", 1) ||
	    !appkitmethod(bar, "_statusItems", "@16@0:8", 0))
		return NULL;
	storage = class_getInstanceVariable(bar, "_items");
	if (!storage || strcmp(ivar_getTypeEncoding(storage),
	    "@\"NSPointerArray\""))
		return NULL;
	owner = object((id)bar, "systemStatusBar");
	if (!iskind(owner, bar) || !appkitmethod(object_getClass(owner),
	    "_statusItems", "@16@0:8", 0))
		return NULL;
	items = object(owner, "_statusItems");
	if (!iskind(items, objc_getClass("NSPointerArray")) ||
	    items != object_getIvar(owner, storage))
		return NULL;
	list = object(items, "allObjects");
	if (!iskind(list, objc_getClass("NSArray")))
		return NULL;
	count = MSG(unsigned long, list, "count");
	for (i = 0; i < count; i++)
		if (!iskind(MSG1(id, list, "objectAtIndex:", unsigned long, i),
		    objc_getClass("NSStatusItem")))
			return NULL;
	return list;
}

int
mak4_status_contract(void)
{
	static const struct {
		const char *name, *encoding;
	} fields[] = {{"_fWindow", "@\"NSStatusBarWindow\""},
	              {"_fView", "@\"NSView\""}};
	Class class = objc_getClass("NSStatusItem");
	Method method;
	Ivar field;
	const uint32_t *code;
	Dl_info image;
	ptrdiff_t offset;
	size_t i;

	method = appkitmethod(class, "_window", "@16@0:8", 0);
	if (!method || class_getInstanceVariable(class, "_cgsItem"))
		return 0;
	code = ptrauth_strip((void *)method_getImplementation(method),
	    ptrauth_key_function_pointer);
	if (!dladdr(code, &image) || image.dli_saddr != code ||
	    !image.dli_sname || strcmp(image.dli_sname, "-[NSStatusItem _window]"))
		return 0;
	for (i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
		field = class_getInstanceVariable(class, fields[i].name);
		if (!field ||
		    strcmp(ivar_getTypeEncoding(field), fields[i].encoding))
			return 0;
	}
	offset = ivar_getOffset(class_getInstanceVariable(class, "_fWindow"));
	return (code[0] & 0xffc003ffu) == 0xf9400000u &&
	    (ptrdiff_t)((code[0] >> 10) & 0xfffu) * 8 == offset &&
	    (code[1] & 0xfc000000u) == 0x14000000u;
}

/*
 * -[NSStatusItem _savedPreferredPosition]: the autosaved
 * distance from the bar's trailing edge, FLT_MAX without one, as
 * _wakeStatusItem registers it. HUGE_VAL without a position or contract.
 */
double
mak4_status_preferred_position(void *item)
{
	static int admitted = -1;
	SEL selector;
	Method method;
	float position;

	selector = sel_registerName("_savedPreferredPosition");
	if (admitted < 0) {
		method = class_getInstanceMethod(objc_getClass("NSStatusItem"),
		    selector);
		admitted = method &&
		    !strcmp(method_getTypeEncoding(method), "f16@0:8") &&
		    mak4_status_contract();
	}
	if (!admitted || !item)
		return HUGE_VAL;
	position = ((float (*)(void *, SEL))objc_msgSend)(item, selector);
	return isfinite(position) && position < FLT_MAX ? position : HUGE_VAL;
}
