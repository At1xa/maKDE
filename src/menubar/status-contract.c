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

#include "../objc-hook.h"
#include "../objc.h"
#include "mb-objc.h"
#include "status-contract.h"

static Method
appkitmethod(Class type, const char *name, const char *encoding, int meta)
{
	Class appkit = objc_getClass("NSApplication");
	const char *path = appkit ? class_getImageName(appkit) : NULL;
	Method m;
	Dl_info image;

	if (!type || !path)
		return NULL;
	m = meta ? class_getClassMethod(type, sel_registerName(name)) :
	           class_getInstanceMethod(type, sel_registerName(name));
	if (!m || strcmp(method_getTypeEncoding(m), encoding))
		return NULL;
	return dladdr(ptrauth_strip((void *)method_getImplementation(m),
	                            ptrauth_key_function_pointer),
	              &image) &&
	                       !strcmp(image.dli_fname, path) ?
	               m :
	               NULL;
}

static int
dispose(id item, id window)
{
	Method method;
	SEL term = sel_registerName("_termWindowIfOwner");

	if (!mak4_kind(window, "NSStatusBarWindow") ||
	    mb_getter(window, "statusItem") != item ||
	    MSG(BOOL, window, "isVisible"))
		return 0;
	if (MSG(long, window, "windowNumber") < 0)
		return 1;
	method = appkitmethod(objc_getClass("NSWindow"), "_termWindowIfOwner",
	                      "v16@0:8", 0);
	if (!method ||
	    method != class_getInstanceMethod(object_getClass(window), term))
		return 0;
	((void (*)(id, SEL))objc_msgSend)(window, term);
	return MSG(long, window, "windowNumber") == -1;
}

int
mak4_status_dispose_backings(void *value, void *retired_window)
{
	id item = value, window;
	Class base = objc_getClass("NSStatusItem");
	CFArrayRef windows;
	CFIndex i;
	int result = 1;

	if (!pthread_main_np() || !mak4_kind(item, "NSStatusItem") ||
	    !mak4_status_contract())
		return 0;
	if (!mak4_kind(object_getIvar(item, class_getInstanceVariable(
						    base, "_fView")),
	               "NSView"))
		return -1;
	if (object_getIvar(item, class_getInstanceVariable(base, "_fWindow")))
		return 0;
	if (retired_window && !dispose(item, retired_window))
		result = 0;
	windows = CFArrayCreateCopy(
		NULL,
		(CFArrayRef)MSG(
			id, MSG(id, CLS("NSApplication"), "sharedApplication"),
			"windows"));
	if (!windows)
		return 0;
	CFAutorelease(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = (id)CFArrayGetValueAtIndex(windows, i);
		if (window != retired_window &&
		    mak4_kind(window, "NSStatusBarWindow") &&
		    mb_getter(window, "statusItem") == item &&
		    !dispose(item, window))
			result = 0;
	}
	return result;
}

int
mak4_status_window_term(void *item, void *window)
{
	return pthread_main_np() && mak4_status_contract() &&
	       dispose(item, window);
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
	    !appkitmethod(bar, "_statusItems", "@16@0:8", 0) ||
	    !(storage = class_getInstanceVariable(bar, "_items")) ||
	    strcmp(ivar_getTypeEncoding(storage), "@\"NSPointerArray\""))
		return NULL;
	owner = MSG(id, (id)bar, "systemStatusBar");
	if (!mak4_kind(owner, "NSStatusBar") ||
	    !appkitmethod(object_getClass(owner), "_statusItems", "@16@0:8",
	                  0))
		return NULL;
	items = MSG(id, owner, "_statusItems");
	if (!mak4_kind(items, "NSPointerArray") ||
	    items != object_getIvar(owner, storage))
		return NULL;
	list = MSG(id, items, "allObjects");
	if (!mak4_kind(list, "NSArray"))
		return NULL;
	count = mak4_count(list);
	for (i = 0; i < count; i++)
		if (!mak4_kind(mak4_at(list, i), "NSStatusItem"))
			return NULL;
	return list;
}

int
mak4_status_contract(void)
{
	Class class = objc_getClass("NSStatusItem");
	Method method = appkitmethod(class, "_window", "@16@0:8", 0);
	const uint32_t *code;
	Dl_info image;
	ptrdiff_t offset;

	if (!method || class_getInstanceVariable(class, "_cgsItem"))
		return 0;
	code = ptrauth_strip((void *)method_getImplementation(method),
	                     ptrauth_key_function_pointer);
	if (!dladdr(code, &image) || image.dli_saddr != code ||
	    !image.dli_sname ||
	    strcmp(image.dli_sname, "-[NSStatusItem _window]") ||
	    !mb_ivar(class, "_fWindow", "@\"NSStatusBarWindow\"", &offset) ||
	    !mb_ivar(class, "_fView", "@\"NSView\"", NULL))
		return 0;
	return (code[0] & 0xffc003ffu) == 0xf9400000u &&
	       (ptrdiff_t)((code[0] >> 10) & 0xfffu) * 8 == offset &&
	       (code[1] & 0xfc000000u) == 0x14000000u;
}

double
mak4_status_preferred_position(void *item)
{
	static int admitted = -1;
	SEL selector = sel_registerName("_savedPreferredPosition");
	float position;

	if (admitted < 0)
		admitted =
			mak4_method(objc_getClass("NSStatusItem"),
			            "_savedPreferredPosition", "f16@0:8", 0) &&
			mak4_status_contract();
	if (!admitted || !item)
		return HUGE_VAL;
	position = ((float (*)(void *, SEL))objc_msgSend)(item, selector);
	return isfinite(position) && position < FLT_MAX ? position : HUGE_VAL;
}
