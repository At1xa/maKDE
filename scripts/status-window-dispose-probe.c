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

static id
object(id value, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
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
admit(void)
{
	static const char expected[] =
	    "013562d2e3c61db3f58413a03c52f60b3"
	    "d71bd5057fe93a78fb00ed74a192b22";
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	char hash[sizeof(digest) * 2 + 1];
	Method method;
	const void *code;
	size_t i;

	CHECK(mak4_status_contract());
	method = class_getInstanceMethod(objc_getClass("NSWindow"),
	    sel_registerName("_termWindowIfOwner"));
	CHECK(method && !strcmp(method_getTypeEncoding(method), "v16@0:8"));
	code = ptrauth_strip((void *)method_getImplementation(method),
	    ptrauth_key_function_pointer);
	CC_SHA256(code, 0x10c, digest);
	for (i = 0; i < sizeof(digest); i++)
		snprintf(hash + 2 * i, 3, "%02x", digest[i]);
	CHECK(!strcmp(hash, expected));
	printf("AppKit=61f710be91323cc2883d066365fba1ad "
	    "term=0x183f7e518 bytes=268 sha256=%s\n", hash);
}

int
main(void)
{
	void *pool, *lifecycle;
	id application, bar, item, button, window, registration, replacement;
	Ivar cgsfield, windowfield;
	long original, restored;
	unsigned i;

	setvbuf(stdout, NULL, _IONBF, 0);
	pool = objc_autoreleasePoolPush();
	application = object((id)objc_getClass("NSApplication"),
	    "sharedApplication");
	((void (*)(id, SEL, long))objc_msgSend)(application,
	    sel_registerName("setActivationPolicy:"), 2);
	admit();
	lifecycle = objc_autoreleasePoolPush();
	bar = object((id)objc_getClass("NSStatusBar"), "systemStatusBar");
	item = ((id (*)(id, SEL, double))objc_msgSend)(bar,
	    sel_registerName("statusItemWithLength:"), 32);
	CHECK(item);
	item = object(item, "retain");
	button = object(item, "button");
	window = object(object(item, "_window"), "retain");
	CHECK(button && window);
	original = number(window);
	CHECK(original > 0 && listed(original));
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
	CHECK(mak4_status_dispose_backings(item, window));
	objc_autoreleasePoolPop(lifecycle);
	for (i = 0; i < 10 && listed(original); i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
	printf("disposed=%ld originalListed=%d\n", number(window),
	    listed(original));
	CHECK(number(window) == -1 && !listed(original));
	CHECK(mak4_status_dispose_backings(item, window));
	CHECK(number(window) == -1 && !listed(original));
	object_setIvarWithStrongDefault(item, cgsfield, nil);
	replacement = object((id)objc_getClass("NSStatusBarWindow"), "alloc");
	replacement = ((id (*)(id, SEL, id))objc_msgSend)(replacement,
	    sel_registerName("initForStatusItem:"), item);
	CHECK(replacement);
	object_setIvarWithStrongDefault(item, windowfield, replacement);
	((void (*)(id, SEL, id))objc_msgSend)(replacement,
	    sel_registerName("setStatusBarView:"), button);
	perform(item, "_wakeStatusItem");
	restored = number(replacement);
	printf("restored=%ld listed=%d\n", restored, listed(restored));
	CHECK(restored > 0 && restored != original && listed(restored));
	CHECK(object_getIvar(item, cgsfield));
	CHECK(object(item, "button") == button);
	CHECK(object(button, "window") == replacement);
	((void (*)(id, SEL, id))objc_msgSend)(bar,
	    sel_registerName("removeStatusItem:"), item);
	perform(window, "release");
	perform(replacement, "release");
	perform(item, "release");
	objc_autoreleasePoolPop(pool);
	puts("PASS: retained model loses its backing and restores a new ID.");
	return 0;
}
