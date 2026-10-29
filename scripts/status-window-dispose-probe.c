#include <CommonCrypto/CommonDigest.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../src/menubar/status-contract.h"
#include "../src/menubar/status-model.h"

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
static id pauseditem;
static IMP savedwake, savedmetrics, savedreplicas, savedadjust;
static unsigned blocked, actions;
static unsigned resizeobservations;

static void
resized(id self, SEL selector, id notification)
{
	(void)self;
	(void)selector;
	(void)notification;
	resizeobservations++;
}

static void
paint(id self, SEL selector, CGRect rect)
{
	id color;

	(void)self;
	(void)selector;
	color = ((id (*)(id, SEL))objc_msgSend)((id)objc_getClass("NSColor"),
	    sel_registerName(actions & 1 ? "blueColor" : "redColor"));
	((void (*)(id, SEL))objc_msgSend)(color, sel_registerName("setFill"));
	((void (*)(id, SEL, CGRect))objc_msgSend)(
	    (id)objc_getClass("NSBezierPath"), sel_registerName("fillRect:"),
	    rect);
}

static void
pressed(id self, SEL selector, id event)
{
	(void)self;
	(void)selector;
	(void)event;
	actions++;
}

static void
gatewake(id self, SEL selector)
{
	if (self == pauseditem)
		blocked++;
	else
		((void (*)(id, SEL))savedwake)(self, selector);
}

static void
gatemetrics(id self, SEL selector, id metrics)
{
	if (self == pauseditem)
		blocked++;
	else
		((void (*)(id, SEL, id))savedmetrics)(self, selector, metrics);
}

static void
gatereplicas(id self, SEL selector)
{
	if (self == pauseditem)
		blocked++;
	else
		((void (*)(id, SEL))savedreplicas)(self, selector);
}

static void
gateadjust(id self, SEL selector)
{
	if (self == pauseditem)
		blocked++;
	else
		((void (*)(id, SEL))savedadjust)(self, selector);
}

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

static unsigned
statuswindows(void)
{
	CFArrayRef windows;
	CFDictionaryRef window;
	CFIndex i;
	int owner, layer;
	unsigned count = 0;

	windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll,
	    kCGNullWindowID);
	CHECK(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = CFArrayGetValueAtIndex(windows, i);
		CHECK(CFNumberGetValue(CFDictionaryGetValue(window,
		    kCGWindowOwnerPID), kCFNumberIntType, &owner));
		CHECK(CFNumberGetValue(CFDictionaryGetValue(window,
		    kCGWindowLayer), kCFNumberIntType, &layer));
		count += owner == getpid() && layer == 25;
	}
	CFRelease(windows);
	return count;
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

static Method
method(const char *class, const char *selector, const char *encoding)
{
	Method result = class_getInstanceMethod(objc_getClass(class),
	    sel_registerName(selector));

	CHECK(result && !strcmp(method_getTypeEncoding(result), encoding));
	return result;
}

static unsigned long
pixels(id view)
{
	void *pool = objc_autoreleasePoolPush();
	CGRect rect;
	id bitmap;
	unsigned char *data;
	unsigned long count, i, nonzero = 0;

	rect = ((CGRect (*)(id, SEL))objc_msgSend)(view,
	    sel_registerName("bounds"));
	bitmap = ((id (*)(id, SEL, CGRect))objc_msgSend)(view,
	    sel_registerName("bitmapImageRepForCachingDisplayInRect:"), rect);
	CHECK(bitmap);
	((void (*)(id, SEL, CGRect, id))objc_msgSend)(view,
	    sel_registerName("cacheDisplayInRect:toBitmapImageRep:"),
	    rect, bitmap);
	data = ((unsigned char *(*)(id, SEL))objc_msgSend)(bitmap,
	    sel_registerName("bitmapData"));
	count = ((unsigned long (*)(id, SEL))objc_msgSend)(bitmap,
	    sel_registerName("bytesPerRow")) *
	    ((unsigned long (*)(id, SEL))objc_msgSend)(bitmap,
	    sel_registerName("pixelsHigh"));
	for (i = 0; data && i < count; i++)
		nonzero += data[i] != 0;
	objc_autoreleasePoolPop(pool);
	return nonzero;
}

static double
milliseconds(void)
{
	struct timespec now;

	CHECK(!clock_gettime(CLOCK_MONOTONIC, &now));
	return now.tv_sec * 1000.0 + now.tv_nsec / 1000000.0;
}

static unsigned
constraintcount(id view)
{
	CFArrayRef constraints = (CFArrayRef)object(view, "constraints");
	CFArrayRef children = (CFArrayRef)object(view, "subviews");
	unsigned count = constraints ?
	    (unsigned)CFArrayGetCount(constraints) : 0;
	CFIndex i;

	for (i = 0; children && i < CFArrayGetCount(children); i++)
		count += constraintcount(
		    (id)CFArrayGetValueAtIndex(children, i));
	return count;
}

static void
customcycles(id item, id view, id window, id observer)
{
	Ivar windowfield, cgsfield;
	id registration, center, orphan = nil;
	Class itemclass = object_getClass(item);
	Class viewclass = object_getClass(view);
	CGRect before, after, frame, moved;
	void *pool;
	long original, restored;
	unsigned cycle, i, constraints = 0;
	double start, retiremax = 0, restoremax = 0, restorecallmax = 0;
	Method wake, metrics, replicas, adjust;

	windowfield = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	    "_fWindow");
	cgsfield = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	    "_cgsItem");
	wake = method("NSStatusItem", "_wakeStatusItem", "v16@0:8");
	metrics = method("NSStatusItem", "_updateItemForMetrics:",
	    "v24@0:8@16");
	replicas = method("NSStatusItem", "_updateReplicants", "v16@0:8");
	adjust = method("NSStatusItem", "_adjustLength", "v16@0:8");
	CHECK(mak4_status_model_hold(window));
	savedwake = method_setImplementation(wake, (IMP)gatewake);
	savedmetrics = method_setImplementation(metrics, (IMP)gatemetrics);
	savedreplicas = method_setImplementation(replicas, (IMP)gatereplicas);
	savedadjust = method_setImplementation(adjust, (IMP)gateadjust);
	center = object((id)objc_getClass("NSNotificationCenter"),
	    "defaultCenter");
	((void (*)(id, SEL, id, SEL, id, id))objc_msgSend)(center,
	    sel_registerName("addObserver:selector:name:object:"), observer,
	    sel_registerName("windowResized:"),
	    (id)CFSTR("NSWindowDidResizeNotification"), window);
	object(view, "retain");
	for (cycle = 0; cycle < 8; cycle++) {
		pool = objc_autoreleasePoolPush();
		if (!cycle) {
			method("NSStatusBarWindow", "initForStatusItem:",
			    "@24@0:8@16");
			orphan = ((id (*)(id, SEL, id))objc_msgSend)(
			    object((id)objc_getClass("NSStatusBarWindow"),
			        "alloc"),
			    sel_registerName("initForStatusItem:"), item);
			CHECK(orphan && number(orphan) > 0);
		}
		for (i = 0; i < 10; i++)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		original = number(window);
		before = bounds(original);
		frame = ((CGRect (*)(id, SEL))objc_msgSend)(window,
		    sel_registerName("frame"));
		CHECK(original > 0 && !CGRectIsEmpty(before) && pixels(view));
		if (!cycle)
			constraints = constraintcount(
			    object(window, "contentView"));
		objc_autoreleasePoolPop(pool);
		start = milliseconds();
		pool = objc_autoreleasePoolPush();
		pauseditem = item;
		mak4_status_model_pause(window);
		registration = object_getIvar(item, cgsfield);
		CHECK(registration);
		((void (*)(id, SEL, signed char))objc_msgSend)(registration,
		    sel_registerName("setInstalled:"), 0);
		perform(item, "_removeAllReplicants");
		((void (*)(id, SEL, id))objc_msgSend)(window,
		    sel_registerName("setStatusBarView:"), nil);
		object_setIvarWithStrongDefault(item, windowfield, nil);
		object_setIvarWithStrongDefault(item, cgsfield, nil);
		perform(window, "close");
		CHECK(mak4_status_model_dispose(item, window));
		objc_autoreleasePoolPop(pool);
		for (i = 0; i < 20 && listed(original); i++)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		printf("retireCycle=%u number=%ld listed=%d\n", cycle,
		    number(window), listed(original));
		CHECK(number(window) == -1 && !listed(original));
		CHECK(number(orphan) == -1);
		CHECK(statuswindows() == 0);
		if (milliseconds() - start > retiremax)
			retiremax = milliseconds() - start;
		for (i = 0; i < 8; i++) {
			perform(item, "_wakeStatusItem");
			perform(item, "_updateReplicants");
			perform(item, "_adjustLength");
			perform(window, "_commonAwake");
			((void (*)(id, SEL, id))objc_msgSend)(item,
			    sel_registerName("_updateItemForMetrics:"), nil);
			((void (*)(id, SEL, double))objc_msgSend)(item,
			    sel_registerName("setLength:"), 32 + (i & 1));
			((void (*)(id, SEL, CGRect))objc_msgSend)(view,
			    sel_registerName("setFrame:"),
			    CGRectMake(0, 0, 32, 22));
			moved = frame;
			moved.size.width += 1 + (i & 1);
			((void (*)(id, SEL, CGRect, signed char))objc_msgSend)(
			    window, sel_registerName("setFrame:display:"),
			    moved, 0);
			((void (*)(id, SEL, id))objc_msgSend)(view,
			    sel_registerName("mouseDown:"), nil);
			CHECK(pixels(view));
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
			CHECK(number(window) == -1 && !listed(original));
			CHECK(!object_getIvar(item, cgsfield));
			CHECK(!object_getIvar(item, windowfield));
			CHECK(statuswindows() == 0);
		}
		((void (*)(id, SEL, double))objc_msgSend)(item,
		    sel_registerName("setLength:"), 32);
		((void (*)(id, SEL, CGRect, signed char))objc_msgSend)(window,
		    sel_registerName("setFrame:display:"), frame, 0);
		start = milliseconds();
		pool = objc_autoreleasePoolPush();
		object_setIvarWithStrongDefault(item, windowfield, window);
		mak4_status_model_awake(window);
		((void (*)(id, SEL, id))objc_msgSend)(window,
		    sel_registerName("setStatusBarView:"), view);
		pauseditem = nil;
		perform(item, "_adjustLength");
		perform(item, "_wakeStatusItem");
		if (milliseconds() - start > restorecallmax)
			restorecallmax = milliseconds() - start;
		for (i = 0; i < 10; i++)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		restored = number(window);
		after = bounds(restored);
		CHECK(restored > 0 && restored != original);
		CHECK(listed(restored));
		CHECK(CGRectEqualToRect(before, after));
		CHECK(object_getIvar(item, cgsfield));
		CHECK(object(view, "window") == window && pixels(view));
		CHECK(constraintcount(object(window, "contentView")) ==
		    constraints);
		CHECK(object_getClass(item) == itemclass);
		CHECK(object_getClass(view) == viewclass);
		if (milliseconds() - start > restoremax)
			restoremax = milliseconds() - start;
		printf("cycle=%u old=%ld restored=%ld "
		    "observations=%u actions=%u\n",
		    cycle, original, restored, observations, actions);
		objc_autoreleasePoolPop(pool);
	}
	CHECK(actions == 64 && observations >= 64 && blocked >= 256);
	CHECK(resizeobservations >= 64);
	((void (*)(id, SEL, id, id, id))objc_msgSend)(center,
	    sel_registerName("removeObserver:name:object:"), observer,
	    (id)CFSTR("NSWindowDidResizeNotification"), window);
	method_setImplementation(wake, savedwake);
	method_setImplementation(metrics, savedmetrics);
	method_setImplementation(replicas, savedreplicas);
	method_setImplementation(adjust, savedadjust);
	mak4_status_model_forget(orphan);
	perform(orphan, "release");
	mak4_status_model_forget(window);
	mak4_status_model_unhook();
	perform(view, "release");
	printf("PASS: custom model cycles preserve pixels, actions, KVO and "
	    "native geometry; constraints=%u resizeCallbacks=%u "
	    "retireMaxMs=%.3f "
	    "restoreCallMaxMs=%.3f restoreWithDrainMaxMs=%.3f\n",
	    constraints, resizeobservations, retiremax, restorecallmax,
	    restoremax);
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
	int cycles = argc == 2 && !strcmp(argv[1], "--custom-cycles");
	int custom = cycles || (argc == 2 &&
	    !strcmp(argv[1], "--custom-model"));
	int same = custom || (argc == 2 && !strcmp(argv[1], "--same-model"));

	if (argc > 2 || (argc == 2 && !same)) {
		fputs("usage: status-window-dispose-probe "
		    "[--same-model|--custom-model|--custom-cycles]\n",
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
		if (cycles) {
			Class paintclass = objc_allocateClassPair(
			    objc_getClass("NSView"),
			    "Mak4RetirementPaintView", 0);
			SEL draw = sel_registerName("drawRect:");
			Method drawing = class_getInstanceMethod(
			    objc_getClass("NSView"), draw);

			CHECK(paintclass);
			CHECK(class_addMethod(paintclass, draw, (IMP)paint,
			    method_getTypeEncoding(drawing)));
			CHECK(class_addMethod(paintclass,
			    sel_registerName("mouseDown:"), (IMP)pressed,
			    "v24@0:8@16"));
			objc_registerClassPair(paintclass);
		}
		button = ((id (*)(id, SEL, CGRect))objc_msgSend)(
		    object((id)objc_getClass(cycles ?
		    "Mak4RetirementPaintView" : "NSView"), "alloc"),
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
		CHECK(class_addMethod(observerclass,
		    sel_registerName("windowResized:"), (IMP)resized,
		    "v24@0:8@16"));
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
	if (cycles) {
		objc_autoreleasePoolPop(lifecycle);
		customcycles(item, button, window, observer);
		((void (*)(id, SEL, id, id))objc_msgSend)(item,
		    sel_registerName("removeObserver:forKeyPath:"), observer,
		    (id)CFSTR("length"));
		((void (*)(id, SEL, id, id))objc_msgSend)(button,
		    sel_registerName("removeObserver:forKeyPath:"), observer,
		    (id)CFSTR("frame"));
		perform(observer, "release");
		((void (*)(id, SEL, id))objc_msgSend)(bar,
		    sel_registerName("removeStatusItem:"), item);
		perform(window, "release");
		perform(item, "release");
		objc_autoreleasePoolPop(pool);
		return 0;
	}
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
