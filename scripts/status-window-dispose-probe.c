#include <time.h>
#include <unistd.h>

#include "../src/menubar/status-contract.h"
#include "../src/menubar/status-model.h"
#include "../tests/helpers.h"
#include "probe-helpers.h"

extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);

static unsigned observations, blocked, actions, resizeobservations;
static id pauseditem;
static IMP savedwake, savedmetrics, savedreplicas, savedadjust;

static void resized(id s, SEL sel, id n) { (void)s; (void)sel; (void)n; resizeobservations++; }
static void pressed(id s, SEL sel, id e) { (void)s; (void)sel; (void)e; actions++; }
static void observed(id s, SEL sel, id k, id o, id c, void *ctx) {
	(void)s; (void)sel; (void)k; (void)o; (void)c; (void)ctx; ++observations;
}

static void
paint(id self, SEL sel, CGRect rect)
{
	(void)self; (void)sel;
	msg_void(msg_cls("NSColor", actions & 1 ? "blueColor" : "redColor"), "setFill");
	msg_void_rect((id)objc_getClass("NSBezierPath"), "fillRect:", rect);
}

static void gatewake(id s, SEL sel) { if (s == pauseditem) blocked++; else ((void (*)(id, SEL))savedwake)(s, sel); }
static void gatemetrics(id s, SEL sel, id m) { if (s == pauseditem) blocked++; else ((void (*)(id, SEL, id))savedmetrics)(s, sel, m); }
static void gatereplicas(id s, SEL sel) { if (s == pauseditem) blocked++; else ((void (*)(id, SEL))savedreplicas)(s, sel); }
static void gateadjust(id s, SEL sel) { if (s == pauseditem) blocked++; else ((void (*)(id, SEL))savedadjust)(s, sel); }

static void
observe(id observer, id value, CFStringRef key)
{
	((void (*)(id, SEL, id, id, unsigned long, void *))objc_msgSend)(
	    value, sel_registerName("addObserver:forKeyPath:options:context:"),
	    observer, (id)key, 0, NULL);
}

static long number(id value) { return msg_long(value, "windowNumber"); }
static int listed(long num) { int r = probe_window_info(num, NULL); CHECK(r >= 0); return r; }
static CGRect bounds(long num) { CGRect f = CGRectZero; CHECK(probe_window_info(num, &f) >= 0); return f; }

static void
admit(const char *name, size_t size, const char *expected)
{
	char hash[CC_SHA256_DIGEST_LENGTH * 2 + 1];

	CHECK(mak4_status_contract());
	CHECK(probe_method_sha256("NSWindow", name, "v16@0:8", size, hash));
	CHECK(!strcmp(hash, expected));
	printf("AppKit=61f710be91323cc2883d066365fba1ad method=%s bytes=%zu sha256=%s\n", name, size, hash);
}

static unsigned
statuswindows(void)
{
	CFArrayRef windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID);
	CFIndex i;
	int owner, layer;
	unsigned count = 0;

	CHECK(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(windows, i);
		CHECK(CFNumberGetValue(CFDictionaryGetValue(w, kCGWindowOwnerPID), kCFNumberIntType, &owner));
		CHECK(CFNumberGetValue(CFDictionaryGetValue(w, kCGWindowLayer), kCFNumberIntType, &layer));
		count += owner == getpid() && layer == 25;
	}
	CFRelease(windows);
	return count;
}

static Method
method(const char *cls, const char *selector, const char *encoding)
{
	Method r = class_getInstanceMethod(objc_getClass(cls), sel_registerName(selector));
	CHECK(r && !strcmp(method_getTypeEncoding(r), encoding));
	return r;
}

static unsigned long
pixels(id view)
{
	void *pool = objc_autoreleasePoolPush();
	CGRect rect = msg_rect(view, "bounds");
	id bitmap = msg_id_rect(view, "bitmapImageRepForCachingDisplayInRect:", rect);
	unsigned char *data;
	unsigned long count, i, nonzero = 0;

	CHECK(bitmap);
	((void (*)(id, SEL, CGRect, id))objc_msgSend)(view,
	    sel_registerName("cacheDisplayInRect:toBitmapImageRep:"), rect, bitmap);
	data = ((unsigned char *(*)(id, SEL))objc_msgSend)(bitmap, sel_registerName("bitmapData"));
	count = msg_ulong(bitmap, "bytesPerRow") * msg_ulong(bitmap, "pixelsHigh");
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
	CFArrayRef c = (CFArrayRef)msg_id(view, "constraints");
	CFArrayRef kids = (CFArrayRef)msg_id(view, "subviews");
	unsigned count = c ? (unsigned)CFArrayGetCount(c) : 0;
	CFIndex i;

	for (i = 0; kids && i < CFArrayGetCount(kids); i++)
		count += constraintcount((id)CFArrayGetValueAtIndex(kids, i));
	return count;
}

static void
customcycles(id item, id view, id window, id observer)
{
	Ivar windowfield = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_fWindow");
	Ivar cgsfield = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_cgsItem");
	id registration, center, orphan = nil;
	Class itemclass = object_getClass(item), viewclass = object_getClass(view);
	CGRect before, after, frame, moved;
	void *pool;
	long original, restored;
	unsigned cycle, i, constraints = 0;
	double start, retiremax = 0, restoremax = 0, restorecallmax = 0;
	Method wake = method("NSStatusItem", "_wakeStatusItem", "v16@0:8");
	Method metrics = method("NSStatusItem", "_updateItemForMetrics:", "v24@0:8@16");
	Method replicas = method("NSStatusItem", "_updateReplicants", "v16@0:8");
	Method adjust = method("NSStatusItem", "_adjustLength", "v16@0:8");

	CHECK(mak4_status_model_hold(window));
	savedwake = method_setImplementation(wake, (IMP)gatewake);
	savedmetrics = method_setImplementation(metrics, (IMP)gatemetrics);
	savedreplicas = method_setImplementation(replicas, (IMP)gatereplicas);
	savedadjust = method_setImplementation(adjust, (IMP)gateadjust);
	center = msg_cls("NSNotificationCenter", "defaultCenter");
	((void (*)(id, SEL, id, SEL, id, id))objc_msgSend)(center,
	    sel_registerName("addObserver:selector:name:object:"), observer,
	    sel_registerName("windowResized:"), (id)CFSTR("NSWindowDidResizeNotification"), window);
	msg_id(view, "retain");
	for (cycle = 0; cycle < 8; cycle++) {
		pool = objc_autoreleasePoolPush();
		if (!cycle) {
			method("NSStatusBarWindow", "initForStatusItem:", "@24@0:8@16");
			orphan = msg_id1(msg_cls("NSStatusBarWindow", "alloc"), "initForStatusItem:", item);
			CHECK(orphan && number(orphan) > 0);
		}
		for (i = 0; i < 10; i++)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		original = number(window);
		before = bounds(original);
		frame = msg_rect(window, "frame");
		CHECK(original > 0 && !CGRectIsEmpty(before) && pixels(view));
		if (!cycle)
			constraints = constraintcount(msg_id(window, "contentView"));
		objc_autoreleasePoolPop(pool);
		start = milliseconds();
		pool = objc_autoreleasePoolPush();
		pauseditem = item;
		mak4_status_model_pause(window);
		registration = object_getIvar(item, cgsfield);
		CHECK(registration);
		msg_void_bool(registration, "setInstalled:", 0);
		msg_void(item, "_removeAllReplicants");
		msg_void1(window, "setStatusBarView:", nil);
		object_setIvarWithStrongDefault(item, windowfield, nil);
		object_setIvarWithStrongDefault(item, cgsfield, nil);
		msg_void(window, "close");
		CHECK(mak4_status_model_dispose(item, window));
		objc_autoreleasePoolPop(pool);
		for (i = 0; i < 20 && listed(original); i++)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		printf("retireCycle=%u number=%ld listed=%d\n", cycle, number(window), listed(original));
		CHECK(number(window) == -1 && !listed(original) && number(orphan) == -1 && statuswindows() == 0);
		if (milliseconds() - start > retiremax)
			retiremax = milliseconds() - start;
		for (i = 0; i < 8; i++) {
			msg_void(item, "_wakeStatusItem");
			msg_void(item, "_updateReplicants");
			msg_void(item, "_adjustLength");
			msg_void(window, "_commonAwake");
			msg_void1(item, "_updateItemForMetrics:", nil);
			msg_void_dbl(item, "setLength:", 32 + (i & 1));
			msg_void_rect(view, "setFrame:", CGRectMake(0, 0, 32, 22));
			moved = frame;
			moved.size.width += 1 + (i & 1);
			msg_void_rect_bool(window, "setFrame:display:", moved, 0);
			msg_void1(view, "mouseDown:", nil);
			CHECK(pixels(view));
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
			CHECK(number(window) == -1 && !listed(original));
			CHECK(!object_getIvar(item, cgsfield) && !object_getIvar(item, windowfield));
			CHECK(statuswindows() == 0);
		}
		msg_void_dbl(item, "setLength:", 32);
		msg_void_rect_bool(window, "setFrame:display:", frame, 0);
		start = milliseconds();
		pool = objc_autoreleasePoolPush();
		object_setIvarWithStrongDefault(item, windowfield, window);
		mak4_status_model_awake(window);
		msg_void1(window, "setStatusBarView:", view);
		pauseditem = nil;
		msg_void(item, "_adjustLength");
		msg_void(item, "_wakeStatusItem");
		if (milliseconds() - start > restorecallmax)
			restorecallmax = milliseconds() - start;
		for (i = 0; i < 10; i++)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		restored = number(window);
		after = bounds(restored);
		CHECK(restored > 0 && restored != original && listed(restored));
		CHECK(CGRectEqualToRect(before, after) && object_getIvar(item, cgsfield));
		CHECK(msg_id(view, "window") == window && pixels(view));
		CHECK(constraintcount(msg_id(window, "contentView")) == constraints);
		CHECK(object_getClass(item) == itemclass && object_getClass(view) == viewclass);
		if (milliseconds() - start > restoremax)
			restoremax = milliseconds() - start;
		printf("cycle=%u old=%ld restored=%ld observations=%u actions=%u\n",
		    cycle, original, restored, observations, actions);
		objc_autoreleasePoolPop(pool);
	}
	CHECK(actions == 64 && observations >= 64 && blocked >= 256 && resizeobservations >= 64);
	((void (*)(id, SEL, id, id, id))objc_msgSend)(center,
	    sel_registerName("removeObserver:name:object:"), observer,
	    (id)CFSTR("NSWindowDidResizeNotification"), window);
	method_setImplementation(wake, savedwake);
	method_setImplementation(metrics, savedmetrics);
	method_setImplementation(replicas, savedreplicas);
	method_setImplementation(adjust, savedadjust);
	mak4_status_model_forget(orphan);
	msg_void(orphan, "release");
	mak4_status_model_forget(window);
	mak4_status_model_unhook();
	msg_void(view, "release");
	printf("PASS: custom model cycles preserve pixels, actions, KVO and "
	    "native geometry; constraints=%u resizeCallbacks=%u retireMaxMs=%.3f "
	    "restoreCallMaxMs=%.3f restoreWithDrainMaxMs=%.3f\n",
	    constraints, resizeobservations, retiremax, restorecallmax, restoremax);
}

int
main(int argc, char **argv)
{
	void *pool, *lifecycle;
	id application, bar, item, button, window, registration, replacement, observer = nil;
	Class observerclass, itemclass = Nil, viewclass = Nil;
	Ivar cgsfield, windowfield;
	long original, restored;
	CGRect before, after;
	unsigned i;
	int cycles = argc == 2 && !strcmp(argv[1], "--custom-cycles");
	int custom = cycles || (argc == 2 && !strcmp(argv[1], "--custom-model"));
	int same = custom || (argc == 2 && !strcmp(argv[1], "--same-model"));

	if (argc > 2 || (argc == 2 && !same)) {
		fputs("usage: status-window-dispose-probe [--same-model|--custom-model|--custom-cycles]\n", stderr);
		return 2;
	}
	setvbuf(stdout, NULL, _IONBF, 0);
	pool = objc_autoreleasePoolPush();
	application = msg_cls("NSApplication", "sharedApplication");
	msg_void_long(application, "setActivationPolicy:", 2);
	admit("_termWindowIfOwner", 0x10c, "013562d2e3c61db3f58413a03c52f60b3d71bd5057fe93a78fb00ed74a192b22");
	if (same)
		admit("_commonAwake", 0x6f8, "9224ec5d8248fc3513fd2a2a42ca0ae4673605b072b88f90bbd67385ccbf51c0");
	lifecycle = objc_autoreleasePoolPush();
	bar = msg_cls("NSStatusBar", "systemStatusBar");
	item = msg_id_dbl(bar, "statusItemWithLength:", 32);
	CHECK(item);
	item = msg_id(item, "retain");
	if (custom) {
		if (cycles) {
			Class paintclass = objc_allocateClassPair(objc_getClass("NSView"), "Mak4RetirementPaintView", 0);
			SEL draw = sel_registerName("drawRect:");
			Method drawing = class_getInstanceMethod(objc_getClass("NSView"), draw);
			CHECK(paintclass);
			CHECK(class_addMethod(paintclass, draw, (IMP)paint, method_getTypeEncoding(drawing)));
			CHECK(class_addMethod(paintclass, sel_registerName("mouseDown:"), (IMP)pressed, "v24@0:8@16"));
			objc_registerClassPair(paintclass);
		}
		button = msg_id_rect(msg_cls(cycles ? "Mak4RetirementPaintView" : "NSView", "alloc"),
		    "initWithFrame:", CGRectMake(0, 0, 32, 22));
		msg_void1(item, "setView:", button);
		msg_void(button, "release");
		observerclass = objc_allocateClassPair(objc_getClass("NSObject"), "Mak4DisposeObserver", 0);
		CHECK(observerclass);
		CHECK(class_addMethod(observerclass, sel_registerName("observeValueForKeyPath:ofObject:change:context:"),
		    (IMP)observed, "v48@0:8@16@24@32^v40"));
		CHECK(class_addMethod(observerclass, sel_registerName("windowResized:"), (IMP)resized, "v24@0:8@16"));
		objc_registerClassPair(observerclass);
		observer = msg_id(msg_id((id)observerclass, "alloc"), "init");
		observe(observer, item, CFSTR("length"));
		observe(observer, button, CFSTR("frame"));
		itemclass = object_getClass(item);
		viewclass = object_getClass(button);
		CHECK(itemclass != objc_getClass("NSStatusItem") && viewclass != objc_getClass("NSView"));
	} else {
		button = msg_id(item, "button");
	}
	window = msg_id(msg_id(item, "_window"), "retain");
	CHECK(button && window);
	if (cycles) {
		objc_autoreleasePoolPop(lifecycle);
		customcycles(item, button, window, observer);
		msg_void2(item, "removeObserver:forKeyPath:", observer, (id)CFSTR("length"));
		msg_void2(button, "removeObserver:forKeyPath:", observer, (id)CFSTR("frame"));
		msg_void(observer, "release");
		msg_void1(bar, "removeStatusItem:", item);
		msg_void(window, "release");
		msg_void(item, "release");
		objc_autoreleasePoolPop(pool);
		return 0;
	}
	original = number(window);
	CHECK(original > 0 && listed(original));
	for (i = 0; i < 10; i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
	before = bounds(original);
	cgsfield = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_cgsItem");
	windowfield = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_fWindow");
	registration = object_getIvar(item, cgsfield);
	CHECK(registration);
	msg_void_bool(registration, "setInstalled:", 0);
	msg_void1(window, "setStatusBarView:", nil);
	object_setIvarWithStrongDefault(item, windowfield, nil);
	msg_void(window, "close");
	printf("closed=%ld listed=%d\n", number(window), listed(original));
	object_setIvarWithStrongDefault(item, cgsfield, nil);
	CHECK(custom ? mak4_status_window_term(item, window) : mak4_status_dispose_backings(item, window));
	objc_autoreleasePoolPop(lifecycle);
	for (i = 0; i < 10 && listed(original); i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
	printf("disposed=%ld originalListed=%d\n", number(window), listed(original));
	CHECK(number(window) == -1 && !listed(original));
	CHECK(custom ? mak4_status_window_term(item, window) : mak4_status_dispose_backings(item, window));
	CHECK(number(window) == -1 && !listed(original));
	object_setIvarWithStrongDefault(item, cgsfield, nil);
	if (same) {
		replacement = msg_id(window, "retain");
		msg_void(replacement, "_commonAwake");
	} else {
		replacement = msg_id1(msg_cls("NSStatusBarWindow", "alloc"), "initForStatusItem:", item);
	}
	CHECK(replacement);
	object_setIvarWithStrongDefault(item, windowfield, replacement);
	msg_void1(replacement, "setStatusBarView:", button);
	msg_void(item, "_adjustLength");
	msg_void(item, "_wakeStatusItem");
	restored = number(replacement);
	printf("restored=%ld listed=%d\n", restored, listed(restored));
	CHECK(restored > 0 && restored != original && listed(restored));
	CHECK(object_getIvar(item, cgsfield) && msg_id(item, custom ? "view" : "button") == button);
	CHECK(msg_id(button, "window") == replacement && (!same || replacement == window));
	for (i = 0; i < 10; i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
	after = bounds(restored);
	printf("before=%g,%g %gx%g after=%g,%g %gx%g\n", before.origin.x, before.origin.y,
	    before.size.width, before.size.height, after.origin.x, after.origin.y, after.size.width, after.size.height);
	CHECK(!CGRectIsEmpty(before) && CGRectEqualToRect(before, after));
	if (custom) {
		CHECK(object_getClass(item) == itemclass && object_getClass(button) == viewclass);
		msg_void_dbl(item, "setLength:", 40);
		msg_void_dbl(item, "setLength:", 32);
		CHECK(observations >= 2);
		msg_void2(item, "removeObserver:forKeyPath:", observer, (id)CFSTR("length"));
		msg_void2(button, "removeObserver:forKeyPath:", observer, (id)CFSTR("frame"));
		msg_void(observer, "release");
		printf("KVO item/view classes preserved, observations=%u\n", observations);
	}
	msg_void1(bar, "removeStatusItem:", item);
	msg_void(window, "release");
	msg_void(replacement, "release");
	msg_void(item, "release");
	objc_autoreleasePoolPop(pool);
	puts("PASS: retained model loses its backing and restores a new ID.");
	return 0;
}
