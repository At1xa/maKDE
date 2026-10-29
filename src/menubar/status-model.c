#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <pthread.h>
#include <string.h>

#include "status-contract.h"
#include "status-model.h"

static Method awake;
static IMP original;
static int termination;

static void
automatictermination(int disable)
{
	id process;

	process = ((id (*)(id, SEL))objc_msgSend)(
	    (id)objc_getClass("NSProcessInfo"),
	    sel_registerName("processInfo"));
	((void (*)(id, SEL, id))objc_msgSend)(process,
	    sel_registerName(disable ? "disableAutomaticTermination:" :
	        "enableAutomaticTermination:"),
	    (id)CFSTR("mak4 custom status models"));
}

static const void *
key(void)
{
	return sel_registerName("mak4StatusModelPaused");
}

static void
awaken(id self, SEL selector)
{
	if (objc_getAssociatedObject(self, key()) != (id)kCFBooleanTrue)
		((void (*)(id, SEL))original)(self, selector);
}

int
mak4_status_model_hold(void *value)
{
	static const unsigned char expected[CC_SHA256_DIGEST_LENGTH] = {
		0x92, 0x24, 0xec, 0x5d, 0x82, 0x48, 0xfc, 0x35,
		0x13, 0xfd, 0x2a, 0x2a, 0x42, 0xca, 0x0a, 0xe4,
		0x67, 0x36, 0x05, 0xb0, 0x72, 0xb8, 0x8f, 0x90,
		0xbb, 0xd6, 0x73, 0x85, 0xcc, 0xbf, 0x51, 0xc0
	};
	unsigned char hash[sizeof(expected)];
	id window = value;
	Method method;
	IMP implementation;
	const void *code;
	Class class;

	if (!window || !pthread_main_np() || !mak4_status_contract())
		return 0;
	for (class = object_getClass(window); class &&
	    class != objc_getClass("NSStatusBarWindow");
	    class = class_getSuperclass(class))
		;
	if (!class)
		return 0;
	method = class_getInstanceMethod(object_getClass(window),
	    sel_registerName("_commonAwake"));
	if (!method || strcmp(method_getTypeEncoding(method), "v16@0:8"))
		return 0;
	implementation = method_getImplementation(method);
	if (!awake) {
		code = ptrauth_strip((void *)implementation,
		    ptrauth_key_function_pointer);
		CC_SHA256(code, 0x6f8, hash);
		if (memcmp(hash, expected, sizeof(hash)))
			return 0;
		awake = class_getInstanceMethod(objc_getClass("NSWindow"),
		    sel_registerName("_commonAwake"));
		if (!awake ||
		    method_getImplementation(awake) != implementation) {
			awake = NULL;
			return 0;
		}
		original = method_setImplementation(awake, (IMP)awaken);
	} else if (implementation != (IMP)awaken) {
		return 0;
	}
	if (!termination) {
		automatictermination(1);
		termination = 1;
	}
	mak4_status_model_pause(window);
	return 1;
}

int
mak4_status_model_dispose(void *value, void *retired)
{
	id item = value, application, window;
	CFArrayRef windows;
	CFIndex i;
	Class base = objc_getClass("NSStatusItem");
	Method method;
	SEL selector = sel_registerName("statusItem");
	int result = 1;

	if (!item || !retired || !pthread_main_np() || !mak4_status_contract())
		return 0;
	if (object_getIvar(item,
	    class_getInstanceVariable(base, "_fWindow")) ||
	    object_getIvar(item, class_getInstanceVariable(base, "_cgsItem")))
		return 0;
	if (!mak4_status_window_term(item, retired))
		return 0;
	application = ((id (*)(id, SEL))objc_msgSend)(
	    (id)objc_getClass("NSApplication"),
	    sel_registerName("sharedApplication"));
	windows = (CFArrayRef)((id (*)(id, SEL))objc_msgSend)(application,
	    sel_registerName("windows"));
	windows = CFArrayCreateCopy(NULL, windows);
	if (!windows)
		return 0;
	CFAutorelease(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = (id)CFArrayGetValueAtIndex(windows, i);
		if (window == retired)
			continue;
		method = class_getInstanceMethod(object_getClass(window),
		    selector);
		if (!method ||
		    strcmp(method_getTypeEncoding(method), "@16@0:8") ||
		    ((id (*)(id, SEL))objc_msgSend)(window, selector) != item)
			continue;
		if (!mak4_status_model_hold(window) ||
		    !mak4_status_window_term(item, window))
			result = 0;
	}
	return result;
}

void
mak4_status_model_awake(void *window)
{
	if (!window || !objc_getAssociatedObject(window, key()))
		return;
	objc_setAssociatedObject(window, key(), (id)kCFBooleanFalse,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	((void (*)(id, SEL))original)(window,
	    sel_registerName("_commonAwake"));
}

void
mak4_status_model_pause(void *window)
{
	objc_setAssociatedObject(window, key(), (id)kCFBooleanTrue,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

void
mak4_status_model_forget(void *window)
{
	objc_setAssociatedObject(window, key(), nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

void
mak4_status_model_unhook(void)
{
	if (awake && method_getImplementation(awake) == (IMP)awaken) {
		method_setImplementation(awake, original);
		awake = NULL;
	}
	if (termination) {
		automatictermination(0);
		termination = 0;
	}
}

int
mak4_status_view_requires_window(void *value)
{
	id view = value;
	Class class;
	CFArrayRef children;
	CFIndex i;

	for (class = object_getClass(view); class;
	    class = class_getSuperclass(class))
		if (strstr(class_getName(class), "NSHostingView"))
			return 1;
	children = (CFArrayRef)((id (*)(id, SEL))objc_msgSend)(view,
	    sel_registerName("subviews"));
	for (i = 0; children && i < CFArrayGetCount(children); i++)
		if (mak4_status_view_requires_window(
		    (void *)CFArrayGetValueAtIndex(children, i)))
			return 1;
	return 0;
}
