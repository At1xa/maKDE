#include <ApplicationServices/ApplicationServices.h>
#include <CommonCrypto/CommonDigest.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/menubar/status-contract.h"
#include "../src/menubar/status-model.h"
#include "../src/menubar/status-pixels.h"

#ifndef MAK4_SWIFT_STATUS_OUTPUT
#error "Define MAK4_SWIFT_STATUS_OUTPUT under build/probe"
#endif

static id
object(id value, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
}

#ifdef MAK4_SWIFT_STATUS_MAIN
static volatile sig_atomic_t interrupted, child;

static int
retired(void)
{
	FILE *file = fopen(MAK4_SWIFT_STATUS_OUTPUT, "r");
	char line[1024];
	int ready = 0;

	if (!file)
		return 0;
	while (fgets(line, sizeof(line), file))
		if (strstr(line, "lateAXReady=1"))
			ready = 1;
	fclose(file);
	return ready;
}

static void
stop(int signal)
{
	interrupted = signal;
	if (child > 0)
		kill(child, SIGTERM);
}

int
main(int argc, char **argv)
{
	struct sigaction action = {0};
	id previous, workspace;
	char line[1024];
	FILE *file;
	int status, passed = 0, axunavailable = 0;
	int late = getenv("MAK4_SWIFT_STATUS_LATE_AX") != NULL;
	int ax = getenv("MAK4_SWIFT_STATUS_AX") &&
	    *getenv("MAK4_SWIFT_STATUS_AX");
	pid_t waited;
	AXUIElementRef accessible = NULL;
	CFTypeRef children = NULL;

	if (argc != 4) {
		fputs("usage: status-swiftui-dispose-probe "
		    "DYLIB FIXTURE JSON\n",
		    stderr);
		return 2;
	}
	workspace = object((id)objc_getClass("NSWorkspace"),
	    "sharedWorkspace");
	previous = object(object(workspace, "frontmostApplication"), "retain");
	action.sa_handler = stop;
	sigemptyset(&action.sa_mask);
	sigaction(SIGINT, &action, NULL);
	sigaction(SIGTERM, &action, NULL);
	sigaction(SIGHUP, &action, NULL);
	unlink(MAK4_SWIFT_STATUS_OUTPUT);
	child = fork();
	if (!child) {
		signal(SIGINT, SIG_DFL);
		signal(SIGTERM, SIG_DFL);
		signal(SIGHUP, SIG_DFL);
		alarm(30);
		setenv("DYLD_INSERT_LIBRARIES", argv[1], 1);
		execl(argv[2], argv[2], argv[3], (char *)NULL);
		_exit(127);
	}
	if (child > 0 && ax && !late)
		accessible = AXUIElementCreateApplication(child);
	do {
		if (child > 0 && ax && late && !accessible && retired())
			accessible = AXUIElementCreateApplication(child);
		waited = child > 0 ? waitpid(child, &status,
		    ax ? WNOHANG : 0) : -1;
		if (!waited && !accessible && ax)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .02, 0);
		if (!waited && accessible) {
			AXError error;

			error = AXUIElementCopyAttributeValue(accessible,
			    kAXChildrenAttribute, &children);
			if (children) {
				CFRelease(children);
				children = NULL;
			}
			if (error == kAXErrorAPIDisabled && !axunavailable) {
				fputs("AX requester is not trusted.\n",
				    stderr);
				axunavailable = 1;
			}
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .02, 0);
		}
	} while (!waited || (waited < 0 && errno == EINTR));
	if (accessible)
		CFRelease(accessible);
	((signed char (*)(id, SEL, unsigned long))objc_msgSend)(previous,
	    sel_registerName("activateWithOptions:"), 0);
	((void (*)(id, SEL))objc_msgSend)(previous,
	    sel_registerName("release"));
	if ((file = fopen(MAK4_SWIFT_STATUS_OUTPUT, "r"))) {
		while (fgets(line, sizeof(line), file)) {
			fputs(line, stdout);
			if (!strncmp(line, "PASS:", 5))
				passed = 1;
		}
		fclose(file);
	}
	return interrupted ? 128 + interrupted :
	    waited > 0 && WIFEXITED(status) && !WEXITSTATUS(status) && passed
	        ? 0 : 1;
}
#else
extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);
static void check(int value, const char *expression, int line);
#define CHECK(e) check(!!(e), #e, __LINE__)

static FILE *report;
static id pauseditem, pausedwindow;
static IMP wake, metrics, replicas, awake;
static IMP removeitem, finishlaunch, closepanel;
static void *fixturepool;
static id stateview, stateparent, statehost, stateitem, statewindow;
static id stateconstraints;
static IMP frontpanel, fitting;
static Method fittingmethod;
static CGSize initialsize;
static int statemode, statephase;
static unsigned fitcalls;
static CFRunLoopTimerRef statetimer;
static uint64_t pixelhash, initialhash;
static CFAbsoluteTime statestart;
static int popupmode;
static unsigned popups;
static IMP showpopup, movepanel;
static id statepopupwindow;
static id statepopover;
static int inputmode;
static int axmode;
static CFAbsoluteTime inputstart;
static int lifecyclemode;
static int (*lifecyclehook)(void (*)(void), int);
static int (*lifecycleretire)(void *);
static int (*lifecycleunhook)(void);
static const char *(*runtimecall)(const char *, const char *);
static void (*runtimeunhook)(void);
static CFDictionaryRef (*runtimestate)(void *);
static CFDictionaryRef (*runtimeaccessibility)(void *, int);
static mach_port_t runtimepixels;
static uint64_t runtimeidentity, runtimehash;
static unsigned runtimeframes;
static size_t runtimewidth, runtimeheight;
static int runtimechanged;
static const char *runtimepath;

static void
runtimeinit(void)
{
	void *library;
	FILE *config;
	char service[256];

	library = dlopen(runtimepath, RTLD_NOW | RTLD_LOCAL);
	CHECK(library);
	runtimecall = dlsym(library, "mak4_menubar_status_call");
	runtimestate = dlsym(library, "mak4_status_lifecycle_state");
	runtimeaccessibility = dlsym(library, "mak4_status_accessibility");
	lifecycleretire = dlsym(library, "mak4_status_lifecycle_retire");
	lifecycleunhook = dlsym(library, "mak4_status_lifecycle_unhook");
	runtimeunhook = dlsym(library, "mak4_status_model_unhook");
	CHECK(runtimecall && runtimestate && lifecycleretire &&
	    lifecycleunhook && runtimeunhook && runtimeaccessibility);
	snprintf(service, sizeof(service), "org.mak4.panel.status-pixels.%s",
	    getenv("MAK4_PANEL_CHANNEL"));
	CHECK(mak4_status_pixels_listen(service, &runtimepixels) ==
	    KERN_SUCCESS);
	config = fopen("build/probe/status-model-rebuild/runtime/bar.json",
	    "w");
	CHECK(config);
	fputs("{\"integrated\":true,\"customViews\":true,"
	    "\"location\":\"top\",\"thickness\":48}", config);
	CHECK(!fclose(config));
	CHECK(!strncmp(runtimecall("set",
	    "build/probe/status-model-rebuild/runtime"), "PASS:", 5));
}

static void
drainpixels(void)
{
	IOSurfaceRef surface;
	pid_t owner;
	uint64_t identity, hash;
	unsigned char *bytes;
	size_t x, y, width, height, stride;

	while (runtimepixels && mak4_status_receive_pixels(runtimepixels, 0,
	    &owner, &identity, &surface, NULL) == KERN_SUCCESS) {
		CHECK(owner == getpid() && identity == runtimeidentity);
		CHECK(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) ==
		    kIOReturnSuccess);
		bytes = IOSurfaceGetBaseAddress(surface);
		stride = IOSurfaceGetBytesPerRow(surface);
		width = IOSurfaceGetWidth(surface) * 4;
		height = IOSurfaceGetHeight(surface);
		runtimewidth = width / 4;
		runtimeheight = height;
		hash = UINT64_C(14695981039346656037);
		for (y = 0; y < height; y++)
			for (x = 0; x < width; x++) {
				hash ^= bytes[y * stride + x];
				hash *= UINT64_C(1099511628211);
			}
		IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL);
		CFRelease(surface);
		if (!runtimeframes)
			runtimehash = hash;
		else if (hash != runtimehash)
			runtimechanged = 1;
		runtimeframes++;
	}
}
static unsigned blocked, resized;
static int tested;

static long
number(id value, const char *name)
{
	return ((long (*)(id, SEL))objc_msgSend)(value,
	    sel_registerName(name));
}

static void
check(int value, const char *expression, int line)
{
	if (value)
		return;
	fprintf(report, "FAIL: %d %s\n", line, expression);
	fflush(report);
	exit(1);
}

static void
perform(id value, const char *name)
{
	((void (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
}

static Method
method(const char *class, const char *name, const char *encoding)
{
	Method method;

	method = class_getInstanceMethod(objc_getClass(class),
	    sel_registerName(name));
	CHECK(method && !strcmp(method_getTypeEncoding(method), encoding));
	return method;
}

static void
hash(const char *name, size_t count, const char *expected)
{
	unsigned char digest[CC_SHA256_DIGEST_LENGTH];
	char text[sizeof(digest) * 2 + 1];
	const void *code;
	size_t i;

	code = ptrauth_strip((void *)method_getImplementation(
	    method("NSWindow", name, "v16@0:8")),
	    ptrauth_key_function_pointer);
	CC_SHA256(code, (CC_LONG)count, digest);
	for (i = 0; i < sizeof(digest); i++)
		snprintf(text + 2 * i, 3, "%02x", digest[i]);
	CHECK(!strcmp(text, expected));
	fprintf(report, "method=%s bytes=%zu sha256=%s\n", name, count, text);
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

static unsigned
statuswindows(void)
{
	CFArrayRef windows;
	CFDictionaryRef window;
	CFIndex i;
	int owner, layer;
	long candidate;
	id model, application;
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
		if (owner != getpid() || layer != 25)
			continue;
		if (statephase == 3) {
			CFNumberGetValue(CFDictionaryGetValue(window,
			    kCGWindowNumber), kCFNumberLongType, &candidate);
			application = object(
			    (id)objc_getClass("NSApplication"),
			    "sharedApplication");
			model = ((id (*)(id, SEL, long))objc_msgSend)(
			    application,
			    sel_registerName("windowWithWindowNumber:"),
			    candidate);
			if (model && model == statepopupwindow)
				continue;
			fprintf(report, "retiredCandidate=%ld class=%s "
			    "modelNumber=%ld hostNumber=%ld\n", candidate,
			    model ? object_getClassName(model) : "none",
			    number(statewindow, "windowNumber"),
			    number(statehost, "windowNumber"));
		}
		count++;
	}
	CFRelease(windows);
	return count;
}

static void
gatewake(id self, SEL selector)
{
	if (self == pauseditem)
		++blocked;
	else
		((void (*)(id, SEL))wake)(self, selector);
}

static void
gatemetrics(id self, SEL selector, id value)
{
	if (self == pauseditem)
		++blocked;
	else
		((void (*)(id, SEL, id))metrics)(self, selector, value);
}

static void
gatereplicas(id self, SEL selector)
{
	if (self == pauseditem)
		++blocked;
	else
		((void (*)(id, SEL))replicas)(self, selector);
}

static void
gateawake(id self, SEL selector)
{
	if (self == pausedwindow || (statephase != 2 && self == statehost)) {
		++blocked;
		if (self == statewindow)
			((void (*)(id, SEL))awake)(self, selector);
	} else {
		((void (*)(id, SEL))awake)(self, selector);
	}
}

static unsigned long
pixels(id view)
{
	void *pool;
	CGRect bounds;
	id bitmap;
	unsigned char *bytes;
	unsigned long length, i, count = 0;
	unsigned long stride, pixelbytes;

	pool = objc_autoreleasePoolPush();
	bounds = ((CGRect (*)(id, SEL))objc_msgSend)(view,
	    sel_registerName("bounds"));
	bitmap = ((id (*)(id, SEL, CGRect))objc_msgSend)(view,
	    sel_registerName("bitmapImageRepForCachingDisplayInRect:"),
	    bounds);
	CHECK(bitmap);
	((void (*)(id, SEL, CGRect, id))objc_msgSend)(view,
	    sel_registerName("cacheDisplayInRect:toBitmapImageRep:"),
	    bounds, bitmap);
	bytes = ((unsigned char *(*)(id, SEL))objc_msgSend)(bitmap,
	    sel_registerName("bitmapData"));
	length = number(bitmap, "bytesPerRow") * number(bitmap, "pixelsHigh");
	stride = number(bitmap, "bytesPerRow");
	pixelbytes = number(bitmap, "pixelsWide") *
	    number(bitmap, "bitsPerPixel") / 8;
	CHECK(stride && pixelbytes <= stride);
	pixelhash = UINT64_C(14695981039346656037);
	for (i = 0; bytes && i < length; i++) {
		count += bytes[i] != 0;
		if (i % stride < pixelbytes) {
			pixelhash ^= bytes[i];
			pixelhash *= UINT64_C(1099511628211);
		}
	}
	objc_autoreleasePoolPop(pool);
	return count;
}

static void
experiment(id item)
{
	id window, view, registration, center, observer;
	Ivar windowfield, cgsfield;
	void *pool;
	CGRect frame, moved;
	long original, restored;
	unsigned i;
	unsigned long before, after;

	CHECK(mak4_status_contract());
	hash("_termWindowIfOwner", 0x10c,
	    "013562d2e3c61db3f58413a03c52f60b3"
	    "d71bd5057fe93a78fb00ed74a192b22");
	hash("_commonAwake", 0x6f8,
	    "9224ec5d8248fc3513fd2a2a42ca0ae4"
	    "673605b072b88f90bbd67385ccbf51c0");
	windowfield = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	    "_fWindow");
	cgsfield = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	    "_cgsItem");
	window = object(object_getIvar(item, windowfield), "retain");
	view = object(object(item, "view"), "retain");
	CHECK(window && view);
	original = number(window, "windowNumber");
	CHECK(original > 0 && listed(original));
	frame = ((CGRect (*)(id, SEL))objc_msgSend)(window,
	    sel_registerName("frame"));
	before = pixels(view);
	CHECK(before);
	center = object((id)objc_getClass("NSNotificationCenter"),
	    "defaultCenter");
	observer = ((id (*)(id, SEL, id, id, id, void (^)(id)))objc_msgSend)(
	    center,
	    sel_registerName("addObserverForName:object:queue:usingBlock:"),
	    (id)CFSTR("NSWindowDidResizeNotification"), window, nil,
	    ^(id note){ (void)note; ++resized; });
	wake = method_setImplementation(method("NSStatusItem",
	    "_wakeStatusItem", "v16@0:8"), (IMP)gatewake);
	metrics = method_setImplementation(method("NSStatusItem",
	    "_updateItemForMetrics:", "v24@0:8@16"), (IMP)gatemetrics);
	replicas = method_setImplementation(method("NSStatusItem",
	    "_updateReplicants", "v16@0:8"), (IMP)gatereplicas);
	awake = method_setImplementation(method("NSWindow", "_commonAwake",
	    "v16@0:8"), (IMP)gateawake);
	pauseditem = item;
	pausedwindow = window;
	pool = objc_autoreleasePoolPush();
	registration = object_getIvar(item, cgsfield);
	((void (*)(id, SEL, signed char))objc_msgSend)(registration,
	    sel_registerName("setInstalled:"), 0);
	perform(item, "_removeAllReplicants");
	((void (*)(id, SEL, id))objc_msgSend)(window,
	    sel_registerName("setStatusBarView:"), nil);
	object_setIvarWithStrongDefault(item, windowfield, nil);
	object_setIvarWithStrongDefault(item, cgsfield, nil);
	perform(window, "close");
	perform(window, "_termWindowIfOwner");
	objc_autoreleasePoolPop(pool);
	for (i = 0; i < 20 && listed(original); i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
	fprintf(report, "suspended=%ld listed=%d viewWindow=%p\n",
	    number(window, "windowNumber"), listed(original),
	    (void *)object(view, "window"));
	CHECK(number(window, "windowNumber") == -1 && !listed(original));
	CHECK(!statuswindows());
	CHECK(!object(view, "window"));
	for (i = 0; i < 8; i++) {
		perform(item, "_wakeStatusItem");
		perform(item, "_updateReplicants");
		perform(window, "_commonAwake");
		((void (*)(id, SEL, id))objc_msgSend)(item,
		    sel_registerName("_updateItemForMetrics:"), nil);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
		CHECK(pixels(view));
		CHECK(number(window, "windowNumber") == -1 &&
		    !listed(original));
		CHECK(!statuswindows());
	}
	CHECK(!object_getIvar(item, windowfield));
	CHECK(!object_getIvar(item, cgsfield) && !listed(original));
	object_setIvarWithStrongDefault(item, windowfield, window);
	((void (*)(id, SEL))awake)(window, sel_registerName("_commonAwake"));
	((void (*)(id, SEL, id))objc_msgSend)(window,
	    sel_registerName("setStatusBarView:"), view);
	pauseditem = pausedwindow = nil;
	perform(item, "_wakeStatusItem");
	restored = number(window, "windowNumber");
	CHECK(restored > 0 && restored != original && listed(restored));
	CHECK(object_getIvar(item, cgsfield));
	CHECK(object(item, "view") == view &&
	    object(view, "window") == window);
	after = pixels(view);
	CHECK(after);
	moved = frame;
	moved.size.width += 1;
	((void (*)(id, SEL, CGRect, signed char))objc_msgSend)(window,
	    sel_registerName("setFrame:display:"), moved, 0);
	((void (*)(id, SEL, CGRect, signed char))objc_msgSend)(window,
	    sel_registerName("setFrame:display:"), frame, 0);
	CHECK(resized);
	((void (*)(id, SEL, id))objc_msgSend)(center,
	    sel_registerName("removeObserver:"), observer);
	method_setImplementation(method("NSStatusItem", "_wakeStatusItem",
	    "v16@0:8"), wake);
	method_setImplementation(method("NSStatusItem",
	    "_updateItemForMetrics:",
	    "v24@0:8@16"), metrics);
	method_setImplementation(method("NSStatusItem", "_updateReplicants",
	    "v16@0:8"), replicas);
	method_setImplementation(method("NSWindow", "_commonAwake", "v16@0:8"),
	    awake);
	fprintf(report, "restored=%ld blocked=%u resized=%u "
	    "beforePixels=%lu afterPixels=%lu\n", restored, blocked, resized,
	    before, after);
	perform(view, "release");
	perform(window, "release");
	fputs("PASS: SwiftUI backing removed and the same model restored.\n",
	    report);
	fflush(report);
}

static void
staterestore(void)
{
	Ivar windowfield;

	statephase = 2;
	if (statetimer) {
		CFRunLoopTimerInvalidate(statetimer);
		CFRelease(statetimer);
		statetimer = NULL;
	}
	windowfield = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	    "_fWindow");
	if (lifecyclemode) {
		if (runtimecall)
			CHECK(!strncmp(runtimecall("restore", ""),
			    "PASS:", 5));
		else
			CHECK(lifecycleunhook());
		CHECK(object(stateview, "superview") == stateparent);
	} else {
		object_setIvarWithStrongDefault(stateitem, windowfield,
		    statewindow);
		mak4_status_model_awake(statewindow);
	}
	((void (*)(id, SEL))awake)(statehost,
	    sel_registerName("_commonAwake"));
	if (!lifecyclemode) {
		((void (*)(id, SEL, id))objc_msgSend)(stateparent,
		    sel_registerName("addSubview:"), stateview);
		((void (*)(id, SEL, id))objc_msgSend)(
		    (id)objc_getClass("NSLayoutConstraint"),
		    sel_registerName("activateConstraints:"),
		    stateconstraints);
	}
	pauseditem = pausedwindow = nil;
	if (!lifecyclemode)
		perform(stateitem, "_wakeStatusItem");
	((void (*)(id, SEL))frontpanel)(statehost,
	    sel_registerName("orderFrontRegardless"));
}

static id
mouse(unsigned long type, CGPoint point, double time)
{
	return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
	    double, long, id, long, long, float))objc_msgSend)(
	    (id)objc_getClass("NSEvent"),
	    sel_registerName("mouseEventWithType:location:modifierFlags:"
	        "timestamp:windowNumber:context:eventNumber:"
	        "clickCount:pressure:"),
	    type, point, 0, time, 0, nil, 0, 1, 1.0f);
}

static void
clickmodel(void)
{
	CGRect bounds;
	CGPoint point;
	id application, down, up, event;
	unsigned before = popups;
	double time;

	if (axmode) {
		char identity[32];
		CFDictionaryRef metadata;
		CFStringRef label;
		unsigned attempt;

		CHECK(runtimecall);
		metadata = NULL;
		for (attempt = 0; attempt < 100; attempt++) {
			metadata = runtimeaccessibility(stateview, 0);
			if (metadata && ((signed char (*)(id, SEL))objc_msgSend)(
			    (id)CFDictionaryGetValue(metadata, CFSTR("axEnabled")),
			    sel_registerName("boolValue")))
				break;
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .02, 0);
		}
		CHECK(metadata && ((signed char (*)(id, SEL))objc_msgSend)(
		    (id)CFDictionaryGetValue(metadata, CFSTR("axEnabled")),
		    sel_registerName("boolValue")));
		label = CFDictionaryGetValue(metadata, CFSTR("axLabel"));
		CHECK(label && CFStringHasPrefix(label, CFSTR("M4 ")));
		snprintf(identity, sizeof(identity), "%llu",
		    (unsigned long long)runtimeidentity);
		inputstart = CFAbsoluteTimeGetCurrent();
		fprintf(report, "accessibilityResult=%s",
		    runtimecall("remote-ax", identity));
		fflush(report);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .05, 0);
		CHECK(popups == before + 1 && !statuswindows());
		return;
	}
	application = object((id)objc_getClass("NSApplication"),
	    "sharedApplication");
	bounds = ((CGRect (*)(id, SEL))objc_msgSend)(stateview,
	    sel_registerName("bounds"));
	point = CGPointMake(CGRectGetMidX(bounds), CGRectGetMidY(bounds));
	point = ((CGPoint (*)(id, SEL, CGPoint, id))objc_msgSend)(stateview,
	    sel_registerName("convertPoint:toView:"), point, nil);
	time = ((double (*)(id, SEL))objc_msgSend)(
	    object((id)objc_getClass("NSProcessInfo"), "processInfo"),
	    sel_registerName("systemUptime"));
	down = mouse(1, point, time);
	up = mouse(2, point, time + .001);
	CHECK(down && up);
	inputstart = CFAbsoluteTimeGetCurrent();
	((void (*)(id, SEL, id, signed char))objc_msgSend)(application,
	    sel_registerName("postEvent:atStart:"), up, 1);
	if (runtimecall) {
		char input[256];
		snprintf(input, sizeof(input), "%llu 1 %.9f %.9f %.9f 0",
		    (unsigned long long)runtimeidentity, point.x, point.y,
		    time);
		CHECK(!strncmp(runtimecall("remote-input", input),
		    "PASS:", 5));
	} else {
		((void (*)(id, SEL, id))objc_msgSend)(stateview,
		    sel_registerName("mouseDown:"), down);
	}
	event = ((id (*)(id, SEL, unsigned long, id, id, signed char))
	    objc_msgSend)(application,
	    sel_registerName("nextEventMatchingMask:untilDate:"
	        "inMode:dequeue:"),
	    1UL << 2, object((id)objc_getClass("NSDate"), "distantPast"),
	    (id)kCFRunLoopDefaultMode, 1);
	if (event) {
		if (runtimecall) {
			char input[256];
			snprintf(input, sizeof(input),
			    "%llu 2 %.9f %.9f %.9f 0",
			    (unsigned long long)runtimeidentity, point.x,
			    point.y, time);
			CHECK(!strncmp(runtimecall("remote-input", input),
			    "PASS:", 5));
		} else {
			((void (*)(id, SEL, id))objc_msgSend)(stateview,
			    sel_registerName("mouseUp:"), event);
		}
	}
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .05, 0);
	CHECK(popups == before + 1 && !statuswindows());
}

static CGSize
fits(id self, SEL selector)
{
	CGSize size;

	size = ((CGSize (*)(id, SEL))fitting)(self, selector);
	fitcalls++;
	if (runtimecall) {
		drainpixels();
		if (!runtimechanged)
			return size;
	}
	if (self == stateview && statephase == 1 &&
	    size.width > initialsize.width + 10) {
		CHECK(object(stateview, "window") ==
		    (statemode == 2 ? statewindow : nil));
		CHECK(!statuswindows());
		CHECK(pixels(stateview) && pixelhash != initialhash);
		CHECK(!statuswindows());
		CHECK(number(statewindow, "windowNumber") == -1 &&
		    number(statehost, "windowNumber") == -1);
		CHECK(!object_getIvar(stateitem, class_getInstanceVariable(
		    objc_getClass("NSStatusItem"), "_fWindow")));
		CHECK(!object_getIvar(stateitem, class_getInstanceVariable(
		    objc_getClass("NSStatusItem"), "_cgsItem")));
		fprintf(report, "stateWidth=%.3f initialWidth=%.3f "
		    "stateUpdateMs=%.3f windowContext=%s\n",
		    size.width, initialsize.width,
		    1000 * (CFAbsoluteTimeGetCurrent() - statestart),
		    statemode == 2 ? "unbacked-model" : "none");
		fflush(report);
		if (popupmode) {
			statephase = 3;
			CFRunLoopTimerInvalidate(statetimer);
			CFRelease(statetimer);
			statetimer = NULL;
			if (inputmode)
				clickmodel();
		} else {
			staterestore();
		}
	}
	return size;
}

static void
statepoll(CFRunLoopTimerRef timer, void *context)
{
	(void)timer;
	(void)context;
	if (statephase == 1)
		fits(stateview, sel_registerName("fittingSize"));
}

static id
hosting(id view)
{
	Class class;
	CFArrayRef children;
	CFIndex i;
	id found;

	for (class = object_getClass(view); class;
	    class = class_getSuperclass(class))
		if (strstr(class_getName(class), "NSHostingView"))
			return view;
	children = (CFArrayRef)object(view, "subviews");
	for (i = 0; children && i < CFArrayGetCount(children); i++) {
		found = hosting((id)CFArrayGetValueAtIndex(children, i));
		if (found)
			return found;
	}
	return nil;
}

static void
scalelayout(unsigned scale)
{
	char layout[512];
	unsigned i, previous = runtimeframes;

	snprintf(layout, sizeof(layout),
	    "[{\"window\":%llu,\"visible\":true,"
	    "\"frame\":\"{{750,500},{80,48}}\","
	    "\"cell\":\"{80,48}\",\"scale\":%u}]",
	    (unsigned long long)runtimeidentity, scale);
	CHECK(!strncmp(runtimecall("remote-layout", layout), "PASS:", 5));
	for (i = 0; i < 100; i++) {
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		drainpixels();
		if (runtimeframes > previous && runtimewidth == 80 * scale &&
		    runtimeheight == 48 * scale)
			break;
	}
	CHECK(i < 100 && !statuswindows());
	CHECK(number(statewindow, "windowNumber") == -1);
	CHECK(!object_getIvar(stateitem, class_getInstanceVariable(
	    objc_getClass("NSStatusItem"), "_cgsItem")));
	fprintf(report, "retiredScale=%u pixels=%zux%zu identity=%llu\n",
	    scale, runtimewidth, runtimeheight,
	    (unsigned long long)runtimeidentity);
}

static void
shown(id self, SEL selector, CGRect rect, id view, unsigned long edge)
{
	((void (*)(id, SEL, CGRect, id, unsigned long))showpopup)(self,
	    selector, rect, view, edge);
	if (statephase == 3) {
		CHECK(!statepopupwindow);
		statepopupwindow = object(object(object(self,
		    "contentViewController"), "view"), "window");
		CHECK(statepopupwindow);
		statepopover = self;
		object(statepopupwindow, "retain");
		CHECK(((signed char (*)(id, SEL))objc_msgSend)(self,
		    sel_registerName("isShown")));
		if (runtimecall) {
			id parent = object(statepopupwindow, "parentWindow");
			CHECK(parent && number(parent, "windowNumber") <= 0);
		} else {
			CHECK(object(statepopupwindow, "parentWindow") ==
			    statewindow);
		}
		CHECK(!statuswindows());
		CHECK(number(statewindow, "windowNumber") == -1);
		CHECK(number(statehost, "windowNumber") == -1);
		CHECK(!object_getIvar(stateitem, class_getInstanceVariable(
		    objc_getClass("NSStatusItem"), "_fWindow")));
		CHECK(!object_getIvar(stateitem, class_getInstanceVariable(
		    objc_getClass("NSStatusItem"), "_cgsItem")));
		popups++;
		fprintf(report, "retiredPopups=%u\n", popups);
		if (inputmode)
			fprintf(report, "inputToPopupMs=%.3f\n",
			    1000 * (CFAbsoluteTimeGetCurrent() - inputstart));
		fflush(report);
	}
}

static void
moved(id self, SEL selector, CGPoint point)
{
	if (self == statehost && statephase == 3) {
		CHECK(popups && !statuswindows());
		perform(statepopupwindow, "release");
		statepopupwindow = nil;
		if (runtimecall) {
			char layout[512];
			CGRect anchor, popup;
			id parent;
			unsigned i;

			snprintf(layout, sizeof(layout),
			    "[{\"window\":%llu,\"visible\":true,"
			    "\"frame\":\"{{750,500},{80,48}}\","
			    "\"cell\":\"{80,48}\",\"scale\":1}]",
			    (unsigned long long)runtimeidentity);
			runtimecall("remote-layout", layout);
			for (i = 0; i < 20; i++) {
				anchor = ((CGRect (*)(id, SEL))objc_msgSend)(
				    statewindow, sel_registerName("frame"));
				if (anchor.origin.x == 750 &&
				    anchor.origin.y == 500)
					break;
				CFRunLoopRunInMode(kCFRunLoopDefaultMode,
				    .01, 0);
			}
			CHECK(i < 20 && !statuswindows());
			scalelayout(2);
			scalelayout(1);
			clickmodel();
			CHECK(popups == 2 && statepopupwindow);
			parent = object(statepopupwindow, "parentWindow");
			anchor = ((CGRect (*)(id, SEL))objc_msgSend)(parent,
			    sel_registerName("frame"));
			popup = ((CGRect (*)(id, SEL))objc_msgSend)(
			    statepopupwindow, sel_registerName("frame"));
			CHECK(anchor.origin.x >= 750 &&
			    CGRectGetMaxX(anchor) <= 830);
			CHECK(anchor.origin.y >= 500 &&
			    CGRectGetMaxY(anchor) <= 548);
			CHECK(CGRectGetMaxX(popup) >= CGRectGetMinX(anchor) &&
			    CGRectGetMinX(popup) <= CGRectGetMaxX(anchor));
			CHECK(fabs(CGRectGetMaxY(popup) -
			    CGRectGetMinY(anchor)) < 40 ||
			    fabs(CGRectGetMinY(popup) -
			    CGRectGetMaxY(anchor)) < 40);
			CHECK(!statuswindows());
			fputs("retiredMovement=-250,-300 popupAnchored=1\n",
			    report);
			((void (*)(id, SEL, id))objc_msgSend)(statepopover,
			    sel_registerName("performClose:"), nil);
			for (i = 0; i < 100; i++) {
				if (!((signed char (*)(id, SEL))objc_msgSend)(
				    statepopupwindow,
				    sel_registerName("isVisible")))
					break;
				CFRunLoopRunInMode(kCFRunLoopDefaultMode,
				    .01, 0);
			}
			CHECK(i < 100);
			perform(statepopupwindow, "release");
			statepopupwindow = nil;
		}
		staterestore();
	}
	((void (*)(id, SEL, CGPoint))movepanel)(self, selector, point);
}

static void
fronted(id self, SEL selector)
{
	CFArrayRef windows;
	CFIndex i;
	id candidate, item;
	Ivar windowfield, cgsfield;
	void *pool;

	if (statehost || statephase ||
	    object_getClass(self) != objc_getClass("NSPanel") ||
	    !(stateview = hosting(object(self, "contentView")))) {
		((void (*)(id, SEL))frontpanel)(self, selector);
		return;
	}
	CHECK(mak4_status_contract());
	hash("_termWindowIfOwner", 0x10c,
	    "013562d2e3c61db3f58413a03c52f60b3"
	    "d71bd5057fe93a78fb00ed74a192b22");
	hash("_commonAwake", 0x6f8,
	    "9224ec5d8248fc3513fd2a2a42ca0ae4"
	    "673605b072b88f90bbd67385ccbf51c0");
	windows = (CFArrayRef)object(object((id)objc_getClass("NSApplication"),
	    "sharedApplication"), "windows");
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		candidate = (id)CFArrayGetValueAtIndex(windows, i);
		if (!class_getInstanceMethod(object_getClass(candidate),
		    sel_registerName("statusItem")))
			continue;
		item = object(candidate, "statusItem");
		if (object(item, "view") == stateview) {
			stateitem = object(item, "retain");
			statewindow = object(candidate, "retain");
			break;
		}
	}
	CHECK(stateitem && statewindow);
	statehost = object(self, "retain");
	stateview = object(stateview, "retain");
	stateparent = object(object(stateview, "superview"), "retain");
	stateconstraints = object(object(stateparent, "constraints"), "copy");
	fittingmethod = class_getInstanceMethod(object_getClass(stateview),
	    sel_registerName("fittingSize"));
	CHECK(fittingmethod);
	fitting = method_getImplementation(fittingmethod);
	initialsize = ((CGSize (*)(id, SEL))fitting)(stateview,
	    sel_registerName("fittingSize"));
	if (runtimepath)
		runtimeinit();
	if (lifecyclemode) {
		windows = (CFArrayRef)object(stateview, "constraints");
		for (i = 0; i < CFArrayGetCount(windows); i++) {
			candidate = (id)CFArrayGetValueAtIndex(windows, i);
			fprintf(report, "viewConstraint=%s constant=%.3f "
			    "self=%d "
			    "second=%p\n", object_getClassName(candidate),
			    ((double (*)(id, SEL))objc_msgSend)(candidate,
			        sel_registerName("constant")),
			    object(candidate, "firstItem") == stateview,
			    (void *)object(candidate, "secondItem"));
		}
	}
	objc_autoreleasePoolPop(fixturepool);
	fixturepool = NULL;
	if (lifecyclemode) {
		pool = objc_autoreleasePoolPush();
		if (!runtimecall)
			CHECK(lifecyclehook(NULL, 1));
		CHECK(lifecycleretire(stateitem));
		objc_autoreleasePoolPop(pool);
	} else {
		CHECK(mak4_status_model_hold(statewindow));
		wake = method_setImplementation(method("NSStatusItem",
		    "_wakeStatusItem", "v16@0:8"), (IMP)gatewake);
		metrics = method_setImplementation(method("NSStatusItem",
		    "_updateItemForMetrics:", "v24@0:8@16"), (IMP)gatemetrics);
		replicas = method_setImplementation(method("NSStatusItem",
		    "_updateReplicants", "v16@0:8"), (IMP)gatereplicas);
	}
	awake = method_setImplementation(method("NSWindow", "_commonAwake",
	    "v16@0:8"), (IMP)gateawake);
	pauseditem = stateitem;
	pausedwindow = statewindow;
	windowfield = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	    "_fWindow");
	cgsfield = class_getInstanceVariable(objc_getClass("NSStatusItem"),
	    "_cgsItem");
	pool = objc_autoreleasePoolPush();
	if (!lifecyclemode) {
		((void (*)(id, SEL, signed char))objc_msgSend)(
		    object_getIvar(stateitem, cgsfield),
		    sel_registerName("setInstalled:"), 0);
		perform(stateitem, "_removeAllReplicants");
		perform(stateview, "removeFromSuperview");
		object_setIvarWithStrongDefault(stateitem, windowfield, nil);
		object_setIvarWithStrongDefault(stateitem, cgsfield, nil);
		perform(statewindow, "close");
		perform(statewindow, "_termWindowIfOwner");
	}
	perform(statehost, "_termWindowIfOwner");
	objc_autoreleasePoolPop(pool);
	for (i = 0; i < 20 && statuswindows(); i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
	CHECK(!statuswindows());
	if (!lifecyclemode)
		CHECK(!object(stateview, "window"));
	if (statemode == 2 && !lifecyclemode)
		CHECK(mak4_status_model_attach(statewindow, stateview));
	if (runtimecall) {
		char layout[512];
		int64_t identity = 0;
		CFDictionaryRef record = runtimestate(stateitem);
		CHECK(record && CFNumberGetValue(CFDictionaryGetValue(record,
		    CFSTR("identity")), kCFNumberSInt64Type, &identity));
		runtimeidentity = identity;
		runtimecall("refresh", "");
		snprintf(layout, sizeof(layout), "%d 1000 800 48 1", getpid());
		runtimecall("remote-status-layout", layout);
		snprintf(layout, sizeof(layout),
		    "[{\"window\":%lld,\"visible\":true,"
		    "\"frame\":\"{{1000,800},{80,48}}\","
		    "\"cell\":\"{80,48}\",\"scale\":1}]", (long long)identity);
		runtimecall("remote-layout", layout);
		for (i = 0; i < 100 && !runtimeframes; i++) {
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
			drainpixels();
		}
		CHECK(runtimeframes && !runtimechanged);
	}
	CHECK(pixels(stateview));
	initialhash = pixelhash;
	statephase = 1;
	statestart = CFAbsoluteTimeGetCurrent();
	statetimer = CFRunLoopTimerCreate(NULL, statestart + .005,
	    .005, 0, 0, statepoll, NULL);
	CHECK(statetimer);
	CFRunLoopAddTimer(CFRunLoopGetMain(), statetimer,
	    kCFRunLoopCommonModes);
	fputs("SwiftUI state mutation starts without native windows.\n",
	    report);
	if (getenv("MAK4_SWIFT_STATUS_LATE_AX")) {
		CHECK(!statuswindows());
		fputs("lateAXReady=1\n", report);
	}
	fflush(report);
}

static void
removed(id self, SEL selector, id item)
{
	id view;
	Class class;

	if (statemode) {
		if (item != stateitem) {
			((void (*)(id, SEL, id))removeitem)(self, selector,
			    item);
			return;
		}
		fprintf(report, "statePhase=%d polls=%u finalWidth=%.3f "
		    "initialWidth=%.3f\n", statephase, fitcalls,
		    ((CGSize (*)(id, SEL))fitting)(stateview,
		        sel_registerName("fittingSize")).width,
		    initialsize.width);
		CHECK(statephase == 2);
		if (runtimecall) {
			CHECK(runtimechanged);
			fprintf(report, "runtimeFrames=%u changed=1\n",
			    runtimeframes);
		}
		if (lifecyclemode)
			CHECK(((CGSize (*)(id, SEL))fitting)(stateview,
			    sel_registerName("fittingSize")).width >
			    initialsize.width + 10);
		fprintf(report, "PASS: SwiftUI %s without source backing "
		    "and native restoration.\n",
		    inputmode ? "input and popup" :
		    popupmode ? "popup" : "state updates");
		fflush(report);
		if (!lifecyclemode) {
			method_setImplementation(method("NSStatusItem",
			    "_wakeStatusItem", "v16@0:8"), wake);
			method_setImplementation(method("NSStatusItem",
			    "_updateItemForMetrics:", "v24@0:8@16"), metrics);
			method_setImplementation(method("NSStatusItem",
			    "_updateReplicants", "v16@0:8"), replicas);
		}
		method_setImplementation(method("NSWindow", "_commonAwake",
		    "v16@0:8"), awake);
		method_setImplementation(method("NSPanel",
		    "orderFrontRegardless", "v16@0:8"), frontpanel);
		if (popupmode) {
			CHECK(popups == (runtimecall ? 2U : 1U));
			method_setImplementation(method("NSPopover",
			    "showRelativeToRect:ofView:preferredEdge:",
			    "v64@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48Q56"),
			    showpopup);
			method_setImplementation(method("NSPanel",
			    "setFrameOrigin:", "v32@0:8{CGPoint=dd}16"),
			    movepanel);
		}
		mak4_status_model_forget(statewindow);
		mak4_status_model_unhook();
		if (runtimeunhook)
			runtimeunhook();
		((void (*)(id, SEL, id))removeitem)(self, selector, item);
		perform(stateconstraints, "release");
		perform(stateparent, "release");
		perform(stateview, "release");
		perform(statehost, "release");
		perform(statewindow, "release");
		perform(stateitem, "release");
		if (runtimepixels)
			mach_port_mod_refs(mach_task_self(), runtimepixels,
			    MACH_PORT_RIGHT_RECEIVE, -1);
		return;
	}

	view = object(item, "view");
	for (class = object_getClass(view); class && !tested;
	    class = class_getSuperclass(class)) {
		if (!strstr(class_getName(class), "NSHostingView"))
			continue;
		tested = 1;
		if (fixturepool) {
			objc_autoreleasePoolPop(fixturepool);
			fixturepool = NULL;
		}
		experiment(item);
	}
	((void (*)(id, SEL, id))removeitem)(self, selector, item);
}

static void
launched(id self, SEL selector)
{
	((void (*)(id, SEL))finishlaunch)(self, selector);
	/* The synchronous fixture does not drain app event pools. */
	fixturepool = objc_autoreleasePoolPush();
}

static void
closed(id self, SEL selector)
{
	((void (*)(id, SEL))closepanel)(self, selector);
	/* The fixture has finished using its retained rehosting panel. */
	CHECK(mak4_status_contract());
	hash("_termWindowIfOwner", 0x10c,
	    "013562d2e3c61db3f58413a03c52f60b3"
	    "d71bd5057fe93a78fb00ed74a192b22");
	perform(self, "_termWindowIfOwner");
}

__attribute__((constructor)) static void
start(void)
{
	Method method;

	if (!(report = fopen(MAK4_SWIFT_STATUS_OUTPUT, "w")))
		return;
	method = class_getInstanceMethod(objc_getClass("NSStatusBar"),
	    sel_registerName("removeStatusItem:"));
	if (!method || strcmp(method_getTypeEncoding(method), "v24@0:8@16"))
		return;
	removeitem = method_setImplementation(method, (IMP)removed);
	method = class_getInstanceMethod(objc_getClass("NSApplication"),
	    sel_registerName("finishLaunching"));
	if (!method || strcmp(method_getTypeEncoding(method), "v16@0:8"))
		return;
	finishlaunch = method_setImplementation(method, (IMP)launched);
	method = class_getInstanceMethod(objc_getClass("NSPanel"),
	    sel_registerName("close"));
	if (!method || strcmp(method_getTypeEncoding(method), "v16@0:8"))
		return;
	closepanel = method_getImplementation(method);
	class_replaceMethod(objc_getClass("NSPanel"),
	    sel_registerName("close"), (IMP)closed, "v16@0:8");
	statemode = getenv("MAK4_SWIFT_STATUS_STATE") &&
	    *getenv("MAK4_SWIFT_STATUS_STATE");
	if (statemode &&
	    !strcmp(getenv("MAK4_SWIFT_STATUS_STATE"), "attached"))
		statemode = 2;
	popupmode = getenv("MAK4_SWIFT_STATUS_POPUP") &&
	    *getenv("MAK4_SWIFT_STATUS_POPUP");
	inputmode = getenv("MAK4_SWIFT_STATUS_INPUT") &&
	    *getenv("MAK4_SWIFT_STATUS_INPUT");
	axmode = getenv("MAK4_SWIFT_STATUS_AX") &&
	    *getenv("MAK4_SWIFT_STATUS_AX");
	lifecyclemode = getenv("MAK4_SWIFT_STATUS_LIFECYCLE") &&
	    *getenv("MAK4_SWIFT_STATUS_LIFECYCLE");
	runtimepath = getenv("MAK4_SWIFT_STATUS_RUNTIME");
	if (runtimepath && !*runtimepath)
		runtimepath = NULL;
	if (runtimepath)
		lifecyclemode = 1;
	if (lifecyclemode) {
		inputmode = 1;
		lifecyclehook = dlsym(RTLD_DEFAULT,
		    "mak4_status_lifecycle_hook");
		lifecycleretire = dlsym(RTLD_DEFAULT,
		    "mak4_status_lifecycle_retire");
		lifecycleunhook = dlsym(RTLD_DEFAULT,
		    "mak4_status_lifecycle_unhook");
		CHECK(lifecyclehook && lifecycleretire && lifecycleunhook);
	}
	if (inputmode)
		popupmode = 1;
	if (popupmode)
		statemode = 2;
	if (statemode) {
		method = class_getInstanceMethod(objc_getClass("NSPanel"),
		    sel_registerName("orderFrontRegardless"));
		CHECK(method);
		frontpanel = method_getImplementation(method);
		class_replaceMethod(objc_getClass("NSPanel"),
		    sel_registerName("orderFrontRegardless"), (IMP)fronted,
		    method_getTypeEncoding(method));
	}
	if (popupmode) {
		method = class_getInstanceMethod(objc_getClass("NSPopover"),
		    sel_registerName("showRelativeToRect:ofView:"
		        "preferredEdge:"));
		CHECK(method);
		showpopup = method_setImplementation(method, (IMP)shown);
		method = class_getInstanceMethod(objc_getClass("NSPanel"),
		    sel_registerName("setFrameOrigin:"));
		CHECK(method);
		movepanel = method_getImplementation(method);
		class_replaceMethod(objc_getClass("NSPanel"),
		    sel_registerName("setFrameOrigin:"), (IMP)moved,
		    method_getTypeEncoding(method));
	}
}
#endif
