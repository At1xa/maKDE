#include <CommonCrypto/CommonDigest.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/menubar/status-contract.h"

#define CHECK(e) do { \
        if (!(e)) { \
                fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, \
                    #e); \
                exit(1); \
        } \
} while (0)

extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);

static unsigned observations;

static void
observed(id self, SEL selector, id key, id object, id change, void *context)
{
	(void)self;
	(void)selector;
	(void)key;
	(void)object;
	(void)change;
	(void)context;
	++observations;
}

static id
object(id value, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
}

static void
observe(id observer, id value, CFStringRef key)
{
	typedef void (*Observe)(id, SEL, id, id, unsigned long, void *);
	SEL selector;

	selector = sel_registerName("addObserver:forKeyPath:options:context:");
	((Observe)objc_msgSend)(value, selector, observer, (id)key, 0, NULL);
}

static long
number(id value)
{
	return ((long (*)(id, SEL))objc_msgSend)(value,
	    sel_registerName("windowNumber"));
}

static void
perform(id value, const char *name)
{
	((void (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
}

static int
listed(long number)
{
	CFArrayRef windows;
	CFDictionaryRef window;
	CFIndex i;
	long candidate;
	int found = 0;

	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
	CHECK(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = CFArrayGetValueAtIndex(windows, i);
		if (CFNumberGetValue(CFDictionaryGetValue(window,
		    kCGWindowNumber), kCFNumberLongType, &candidate) &&
		    candidate == number)
			found = 1;
	}
	CFRelease(windows);
	return found;
}

static void
admit(const char *name, size_t size, const char *expected)
{
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	char hash[sizeof(digest) * 2 + 1];
	Method method;
	const void *code;
	size_t i;

	CHECK(mak4_status_contract());
	method = class_getInstanceMethod(objc_getClass("NSWindow"),
	    sel_registerName(name));
	CHECK(method && !strcmp(method_getTypeEncoding(method), "v16@0:8"));
	code = ptrauth_strip((void *)method_getImplementation(method),
	    ptrauth_key_function_pointer);
	CC_SHA256(code, (CC_LONG)size, digest);
	for (i = 0; i < sizeof(digest); i++)
		snprintf(hash + 2 * i, 3, "%02x", digest[i]);
	CHECK(!strcmp(hash, expected));
	printf("AppKit=61f710be91323cc2883d066365fba1ad "
	    "method=%s bytes=%zu sha256=%s\n", name, size, hash);
}

static CGRect
bounds(long number)
{
	CFArrayRef windows;
	CFDictionaryRef window;
	CFIndex i;
	long candidate;
	CGRect frame = CGRectZero;

	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
	CHECK(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = CFArrayGetValueAtIndex(windows, i);
		if (CFNumberGetValue(CFDictionaryGetValue(window,
		    kCGWindowNumber), kCFNumberLongType, &candidate) &&
		    candidate == number)
			CHECK(CGRectMakeWithDictionaryRepresentation(
			    CFDictionaryGetValue(window, kCGWindowBounds),
			    &frame));
	}
	CFRelease(windows);
	return frame;
}

int
main(int argc, char **argv)
{
	void *pool, *lifecycle;
	id application, bar, item, button, window, registration, replacement;
	id observer = nil;
	Class observerclass, itemclass = Nil, viewclass = Nil;
	Ivar cgsfield, windowfield;
	long original, restored;
	CGRect before, after;
	unsigned i;
	int custom = argc == 2 && !strcmp(argv[1], "--custom-model");
	int same = custom || (argc == 2 && !strcmp(argv[1], "--same-model"));

	if (argc > 2 || (argc == 2 && !same)) {
		fputs("usage: status-window-dispose-probe "
		    "[--same-model|--custom-model]\n",
		    stderr);
		return 2;
	}
	setvbuf(stdout, NULL, _IONBF, 0);
	pool = objc_autoreleasePoolPush();
	application = object((id)objc_getClass("NSApplication"),
	    "sharedApplication");
	((void (*)(id, SEL, long))objc_msgSend)(application,
	    sel_registerName("setActivationPolicy:"), 2);
	admit("_termWindowIfOwner", 0x10c,
	    "013562d2e3c61db3f58413a03c52f60b3"
	    "d71bd5057fe93a78fb00ed74a192b22");
	if (same)
		admit("_commonAwake", 0x6f8,
		    "9224ec5d8248fc3513fd2a2a42ca0ae4"
		    "673605b072b88f90bbd67385ccbf51c0");
	lifecycle = objc_autoreleasePoolPush();
	bar = object((id)objc_getClass("NSStatusBar"), "systemStatusBar");
	item = ((id (*)(id, SEL, double))objc_msgSend)(bar,
	    sel_registerName("statusItemWithLength:"), 32);
	CHECK(item);
	item = object(item, "retain");
	if (custom) {
		button = ((id (*)(id, SEL, CGRect))objc_msgSend)(
		    object((id)objc_getClass("NSView"), "alloc"),
		    sel_registerName("initWithFrame:"),
		    CGRectMake(0, 0, 32, 22));
		((void (*)(id, SEL, id))objc_msgSend)(item,
		    sel_registerName("setView:"), button);
		perform(button, "release");
	} else {
		button = object(item, "button");
	}
	if (custom) {
		observerclass = objc_allocateClassPair(
		    objc_getClass("NSObject"), "Mak4DisposeObserver", 0);
		CHECK(observerclass);
		CHECK(class_addMethod(observerclass,
		    sel_registerName("observeValueForKeyPath:"
		    "ofObject:change:context:"),
		    (IMP)observed, "v48@0:8@16@24@32^v40"));
		objc_registerClassPair(observerclass);
		observer = object(object((id)observerclass, "alloc"), "init");
		observe(observer, item, CFSTR("length"));
		observe(observer, button, CFSTR("frame"));
		itemclass = object_getClass(item);
		viewclass = object_getClass(button);
		CHECK(itemclass != objc_getClass("NSStatusItem"));
		CHECK(viewclass != objc_getClass("NSView"));
	}
	window = object(object(item, "_window"), "retain");
	CHECK(button && window);
	original = number(window);
	CHECK(original > 0 && listed(original));
	for (i = 0; i < 10; i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
	before = bounds(original);
	cgsfield = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	    "_cgsItem");
	windowfield = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	    "_fWindow");
	registration = object_getIvar(item, cgsfield);
	CHECK(registration);
	((void (*)(id, SEL, signed char))objc_msgSend)(registration,
	    sel_registerName("setInstalled:"), 0);
	((void (*)(id, SEL, id))objc_msgSend)(window,
	    sel_registerName("setStatusBarView:"), nil);
	object_setIvarWithStrongDefault(item, windowfield, nil);
	perform(window, "close");
	printf("closed=%ld listed=%d\n", number(window), listed(original));
	object_setIvarWithStrongDefault(item, cgsfield, nil);
	CHECK(custom ? mak4_status_window_term(item, window) :
	    mak4_status_dispose_backings(item, window));
	objc_autoreleasePoolPop(lifecycle);
	for (i = 0; i < 10 && listed(original); i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
	printf("disposed=%ld originalListed=%d\n", number(window),
	    listed(original));
	CHECK(number(window) == -1 && !listed(original));
	CHECK(custom ? mak4_status_window_term(item, window) :
	    mak4_status_dispose_backings(item, window));
	CHECK(number(window) == -1 && !listed(original));
	object_setIvarWithStrongDefault(item, cgsfield, nil);
	if (same) {
		replacement = object(window, "retain");
		perform(replacement, "_commonAwake");
	} else {
		replacement = object((id)objc_getClass("NSStatusBarWindow"),
		    "alloc");
		replacement = ((id (*)(id, SEL, id))objc_msgSend)(replacement,
		    sel_registerName("initForStatusItem:"), item);
	}
	CHECK(replacement);
	object_setIvarWithStrongDefault(item, windowfield, replacement);
	((void (*)(id, SEL, id))objc_msgSend)(replacement,
	    sel_registerName("setStatusBarView:"), button);
	perform(item, "_adjustLength");
	perform(item, "_wakeStatusItem");
	restored = number(replacement);
	printf("restored=%ld listed=%d\n", restored, listed(restored));
	CHECK(restored > 0 && restored != original && listed(restored));
	CHECK(object_getIvar(item, cgsfield));
	CHECK(object(item, custom ? "view" : "button") == button);
	CHECK(object(button, "window") == replacement);
	CHECK(!same || replacement == window);
	for (i = 0; i < 10; i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
	after = bounds(restored);
	printf("before=%g,%g %gx%g after=%g,%g %gx%g\n",
	    before.origin.x, before.origin.y, before.size.width,
	    before.size.height, after.origin.x, after.origin.y,
	    after.size.width, after.size.height);
	CHECK(!CGRectIsEmpty(before) && CGRectEqualToRect(before, after));
	if (custom) {
		CHECK(object_getClass(item) == itemclass);
		CHECK(object_getClass(button) == viewclass);
		((void (*)(id, SEL, double))objc_msgSend)(item,
		    sel_registerName("setLength:"), 40);
		((void (*)(id, SEL, double))objc_msgSend)(item,
		    sel_registerName("setLength:"), 32);
		CHECK(observations >= 2);
		((void (*)(id, SEL, id, id))objc_msgSend)(item,
		    sel_registerName("removeObserver:forKeyPath:"),
		    observer, (id)CFSTR("length"));
		((void (*)(id, SEL, id, id))objc_msgSend)(button,
		    sel_registerName("removeObserver:forKeyPath:"),
		    observer, (id)CFSTR("frame"));
		perform(observer, "release");
		printf("KVO item/view classes preserved, observations=%u\n",
		    observations);
	}
	((void (*)(id, SEL, id))objc_msgSend)(bar,
	    sel_registerName("removeStatusItem:"), item);
	perform(window, "release");
	perform(replacement, "release");
	perform(item, "release");
	objc_autoreleasePoolPop(pool);
	puts("PASS: retained model loses its backing and restores a new ID.");
	return 0;
}
