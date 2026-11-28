#include <ApplicationServices/ApplicationServices.h>
#include <dlfcn.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/menubar/status-contract.h"
#include "../src/menubar/status-model.h"
#include "../src/menubar/status-pixels.h"
#include "probe-helpers.h"

#ifndef MAK4_SWIFT_STATUS_OUTPUT
#error "Define MAK4_SWIFT_STATUS_OUTPUT under build/probe"
#endif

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

static void stop(int sig) { interrupted = sig; if (child > 0) kill(child, SIGTERM); }

int
main(int argc, char **argv)
{
	struct sigaction action = {0};
	id previous, workspace;
	char line[1024];
	FILE *file;
	int status, passed = 0, axunavailable = 0;
	int late = getenv("MAK4_SWIFT_STATUS_LATE_AX") != NULL;
	int ax = getenv("MAK4_SWIFT_STATUS_AX") && *getenv("MAK4_SWIFT_STATUS_AX");
	pid_t waited;
	AXUIElementRef accessible = NULL;
	CFTypeRef children = NULL;

	if (argc != 4) {
		fputs("usage: status-swiftui-dispose-probe DYLIB FIXTURE JSON\n", stderr);
		return 2;
	}
	workspace = msg_cls("NSWorkspace", "sharedWorkspace");
	previous = msg_id(msg_id(workspace, "frontmostApplication"), "retain");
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
		waited = child > 0 ? waitpid(child, &status, ax ? WNOHANG : 0) : -1;
		if (!waited && !accessible && ax)
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .02, 0);
		if (!waited && accessible) {
			AXError error = AXUIElementCopyAttributeValue(accessible, kAXChildrenAttribute, &children);
			if (children) { CFRelease(children); children = NULL; }
			if (error == kAXErrorAPIDisabled && !axunavailable) {
				fputs("AX requester is not trusted.\n", stderr);
				axunavailable = 1;
			}
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .02, 0);
		}
	} while (!waited || (waited < 0 && errno == EINTR));
	if (accessible)
		CFRelease(accessible);
	((signed char (*)(id, SEL, unsigned long))objc_msgSend)(previous, sel_registerName("activateWithOptions:"), 0);
	msg_void(previous, "release");
	if ((file = fopen(MAK4_SWIFT_STATUS_OUTPUT, "r"))) {
		while (fgets(line, sizeof(line), file)) {
			fputs(line, stdout);
			if (!strncmp(line, "PASS:", 5))
				passed = 1;
		}
		fclose(file);
	}
	return interrupted ? 128 + interrupted :
	    waited > 0 && WIFEXITED(status) && !WEXITSTATUS(status) && passed ? 0 : 1;
}
#else
extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);
static void check(int value, const char *expression, int line);
#define CHECK(e) check(!!(e), #e, __LINE__)

static FILE *report;
static id pauseditem, pausedwindow, stateview, stateparent, statehost, stateitem, statewindow;
static id stateconstraints, statepopupwindow, statepopover;
static IMP wake, metrics, replicas, awake, removeitem, finishlaunch, closepanel, frontpanel, fitting, showpopup, movepanel;
static void *fixturepool;
static Method fittingmethod;
static CGSize initialsize;
static int statemode, statephase, popupmode, inputmode, axmode, lifecyclemode, runtimechanged, tested;
static unsigned fitcalls, popups, runtimeframes, blocked, resized;
static CFRunLoopTimerRef statetimer;
static uint64_t pixelhash, initialhash, runtimeidentity, runtimehash;
static CFAbsoluteTime statestart, inputstart;
static int (*lifecyclehook)(void (*)(void), int), (*lifecycleretire)(void *), (*lifecycleunhook)(void);
static const char *(*runtimecall)(const char *, const char *), *runtimepath;
static void (*runtimeunhook)(void);
static CFDictionaryRef (*runtimestate)(void *), (*runtimeaccessibility)(void *, int);
static mach_port_t runtimepixels;
static size_t runtimewidth, runtimeheight;

static void
check(int value, const char *expression, int line)
{
	if (value)
		return;
	fprintf(report, "FAIL: %d %s\n", line, expression);
	fflush(report);
	exit(1);
}

static Method
method(const char *cls, const char *name, const char *enc)
{
	Method m = class_getInstanceMethod(objc_getClass(cls), sel_registerName(name));
	CHECK(m && !strcmp(method_getTypeEncoding(m), enc));
	return m;
}

static void
hash(const char *name, size_t count, const char *expected)
{
	char text[CC_SHA256_DIGEST_LENGTH * 2 + 1];

	CHECK(probe_method_sha256("NSWindow", name, "v16@0:8", count, text));
	CHECK(!strcmp(text, expected));
	fprintf(report, "method=%s bytes=%zu sha256=%s\n", name, count, text);
}

static int listed(long num) { int r = probe_window_info(num, NULL); CHECK(r >= 0); return r; }

static void
runtimeinit(void)
{
	void *library = dlopen(runtimepath, RTLD_NOW | RTLD_LOCAL);
	FILE *config;
	char service[256];

	CHECK(library);
	runtimecall = dlsym(library, "mak4_menubar_status_call");
	runtimestate = dlsym(library, "mak4_status_lifecycle_state");
	runtimeaccessibility = dlsym(library, "mak4_status_accessibility");
	lifecycleretire = dlsym(library, "mak4_status_lifecycle_retire");
	lifecycleunhook = dlsym(library, "mak4_status_lifecycle_unhook");
	runtimeunhook = dlsym(library, "mak4_status_model_unhook");
	CHECK(runtimecall && runtimestate && lifecycleretire && lifecycleunhook && runtimeunhook && runtimeaccessibility);
	snprintf(service, sizeof(service), "org.mak4.panel.status-pixels.%s", getenv("MAK4_PANEL_CHANNEL"));
	CHECK(mak4_status_pixels_listen(service, &runtimepixels) == KERN_SUCCESS);
	config = fopen("build/probe/status-model-rebuild/runtime/bar.json", "w");
	CHECK(config);
	fputs("{\"integrated\":true,\"customViews\":true,\"location\":\"top\",\"thickness\":48}", config);
	CHECK(!fclose(config));
	CHECK(!strncmp(runtimecall("set", "build/probe/status-model-rebuild/runtime"), "PASS:", 5));
}

static void
drainpixels(void)
{
	IOSurfaceRef surface;
	pid_t owner;
	uint64_t identity, h;
	unsigned char *bytes;
	size_t x, y, width, height, stride;

	while (runtimepixels && mak4_status_receive_pixels(runtimepixels, 0, &owner, &identity, &surface, NULL) == KERN_SUCCESS) {
		CHECK(owner == getpid() && identity == runtimeidentity);
		CHECK(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == kIOReturnSuccess);
		bytes = IOSurfaceGetBaseAddress(surface);
		stride = IOSurfaceGetBytesPerRow(surface);
		width = IOSurfaceGetWidth(surface) * 4;
		height = IOSurfaceGetHeight(surface);
		runtimewidth = width / 4;
		runtimeheight = height;
		h = UINT64_C(14695981039346656037);
		for (y = 0; y < height; y++)
			for (x = 0; x < width; x++) {
				h ^= bytes[y * stride + x];
				h *= UINT64_C(1099511628211);
			}
		IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL);
		CFRelease(surface);
		if (!runtimeframes)
			runtimehash = h;
		else if (h != runtimehash)
			runtimechanged = 1;
		runtimeframes++;
	}
}

static unsigned
statuswindows(void)
{
	CFArrayRef windows = CGWindowListCopyWindowInfo(kCGWindowListOptionAll, kCGNullWindowID);
	CFIndex i;
	int owner, layer;
	long cand;
	id model, app;
	unsigned count = 0;

	CHECK(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		CFDictionaryRef w = CFArrayGetValueAtIndex(windows, i);
		CHECK(CFNumberGetValue(CFDictionaryGetValue(w, kCGWindowOwnerPID), kCFNumberIntType, &owner));
		CHECK(CFNumberGetValue(CFDictionaryGetValue(w, kCGWindowLayer), kCFNumberIntType, &layer));
		if (owner != getpid() || layer != 25)
			continue;
		if (statephase == 3) {
			CFNumberGetValue(CFDictionaryGetValue(w, kCGWindowNumber), kCFNumberLongType, &cand);
			app = msg_cls("NSApplication", "sharedApplication");
			model = ((id (*)(id, SEL, long))objc_msgSend)(app, sel_registerName("windowWithWindowNumber:"), cand);
			if (model && model == statepopupwindow)
				continue;
			fprintf(report, "retiredCandidate=%ld class=%s modelNumber=%ld hostNumber=%ld\n", cand,
			    model ? object_getClassName(model) : "none",
			    msg_long(statewindow, "windowNumber"), msg_long(statehost, "windowNumber"));
		}
		count++;
	}
	CFRelease(windows);
	return count;
}

static void gatewake(id s, SEL sel) { if (s == pauseditem) ++blocked; else ((void (*)(id, SEL))wake)(s, sel); }
static void gatemetrics(id s, SEL sel, id v) { if (s == pauseditem) ++blocked; else ((void (*)(id, SEL, id))metrics)(s, sel, v); }
static void gatereplicas(id s, SEL sel) { if (s == pauseditem) ++blocked; else ((void (*)(id, SEL))replicas)(s, sel); }
static void
gateawake(id s, SEL sel)
{
	if (s == pausedwindow || (statephase != 2 && s == statehost)) {
		++blocked;
		if (s == statewindow)
			((void (*)(id, SEL))awake)(s, sel);
	} else {
		((void (*)(id, SEL))awake)(s, sel);
	}
}

static unsigned long
pixels(id view)
{
	void *pool = objc_autoreleasePoolPush();
	CGRect b = msg_rect(view, "bounds");
	id bitmap = msg_id_rect(view, "bitmapImageRepForCachingDisplayInRect:", b);
	unsigned char *bytes;
	unsigned long length, i, count = 0, stride, pixelbytes;

	CHECK(bitmap);
	((void (*)(id, SEL, CGRect, id))objc_msgSend)(view, sel_registerName("cacheDisplayInRect:toBitmapImageRep:"), b, bitmap);
	bytes = ((unsigned char *(*)(id, SEL))objc_msgSend)(bitmap, sel_registerName("bitmapData"));
	stride = msg_long(bitmap, "bytesPerRow");
	length = stride * msg_long(bitmap, "pixelsHigh");
	pixelbytes = msg_long(bitmap, "pixelsWide") * msg_long(bitmap, "bitsPerPixel") / 8;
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
	Ivar windowfield = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_fWindow");
	Ivar cgsfield = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_cgsItem");
	id window, view, center, observer;
	void *pool;
	CGRect frame, moved;
	long original, restored;
	unsigned i;
	unsigned long before, after;

	CHECK(mak4_status_contract());
	hash("_termWindowIfOwner", 0x10c, "013562d2e3c61db3f58413a03c52f60b3d71bd5057fe93a78fb00ed74a192b22");
	hash("_commonAwake", 0x6f8, "9224ec5d8248fc3513fd2a2a42ca0ae4673605b072b88f90bbd67385ccbf51c0");
	window = msg_id(object_getIvar(item, windowfield), "retain");
	view = msg_id(msg_id(item, "view"), "retain");
	CHECK(window && view);
	original = msg_long(window, "windowNumber");
	CHECK(original > 0 && listed(original));
	frame = msg_rect(window, "frame");
	before = pixels(view);
	CHECK(before);
	center = msg_cls("NSNotificationCenter", "defaultCenter");
	observer = ((id (*)(id, SEL, id, id, id, void (^)(id)))objc_msgSend)(center,
	    sel_registerName("addObserverForName:object:queue:usingBlock:"),
	    (id)CFSTR("NSWindowDidResizeNotification"), window, nil, ^(id note){ (void)note; ++resized; });
	wake = method_setImplementation(method("NSStatusItem", "_wakeStatusItem", "v16@0:8"), (IMP)gatewake);
	metrics = method_setImplementation(method("NSStatusItem", "_updateItemForMetrics:", "v24@0:8@16"), (IMP)gatemetrics);
	replicas = method_setImplementation(method("NSStatusItem", "_updateReplicants", "v16@0:8"), (IMP)gatereplicas);
	awake = method_setImplementation(method("NSWindow", "_commonAwake", "v16@0:8"), (IMP)gateawake);
	pauseditem = item;
	pausedwindow = window;
	pool = objc_autoreleasePoolPush();
	msg_void_bool(object_getIvar(item, cgsfield), "setInstalled:", 0);
	msg_void(item, "_removeAllReplicants");
	msg_void1(window, "setStatusBarView:", nil);
	object_setIvarWithStrongDefault(item, windowfield, nil);
	object_setIvarWithStrongDefault(item, cgsfield, nil);
	msg_void(window, "close");
	msg_void(window, "_termWindowIfOwner");
	objc_autoreleasePoolPop(pool);
	for (i = 0; i < 20 && listed(original); i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
	fprintf(report, "suspended=%ld listed=%d viewWindow=%p\n",
	    msg_long(window, "windowNumber"), listed(original), (void *)msg_id(view, "window"));
	CHECK(msg_long(window, "windowNumber") == -1 && !listed(original) && !statuswindows() && !msg_id(view, "window"));
	for (i = 0; i < 8; i++) {
		msg_void(item, "_wakeStatusItem");
		msg_void(item, "_updateReplicants");
		msg_void(window, "_commonAwake");
		msg_void1(item, "_updateItemForMetrics:", nil);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, 0);
		CHECK(pixels(view) && msg_long(window, "windowNumber") == -1 && !listed(original) && !statuswindows());
	}
	CHECK(!object_getIvar(item, windowfield) && !object_getIvar(item, cgsfield) && !listed(original));
	object_setIvarWithStrongDefault(item, windowfield, window);
	((void (*)(id, SEL))awake)(window, sel_registerName("_commonAwake"));
	msg_void1(window, "setStatusBarView:", view);
	pauseditem = pausedwindow = nil;
	msg_void(item, "_wakeStatusItem");
	restored = msg_long(window, "windowNumber");
	CHECK(restored > 0 && restored != original && listed(restored));
	CHECK(object_getIvar(item, cgsfield) && msg_id(item, "view") == view && msg_id(view, "window") == window);
	after = pixels(view);
	CHECK(after);
	moved = frame;
	moved.size.width += 1;
	msg_void_rect_bool(window, "setFrame:display:", moved, 0);
	msg_void_rect_bool(window, "setFrame:display:", frame, 0);
	CHECK(resized);
	msg_void1(center, "removeObserver:", observer);
	method_setImplementation(method("NSStatusItem", "_wakeStatusItem", "v16@0:8"), wake);
	method_setImplementation(method("NSStatusItem", "_updateItemForMetrics:", "v24@0:8@16"), metrics);
	method_setImplementation(method("NSStatusItem", "_updateReplicants", "v16@0:8"), replicas);
	method_setImplementation(method("NSWindow", "_commonAwake", "v16@0:8"), awake);
	fprintf(report, "restored=%ld blocked=%u resized=%u beforePixels=%lu afterPixels=%lu\n",
	    restored, blocked, resized, before, after);
	msg_void(view, "release");
	msg_void(window, "release");
	fputs("PASS: SwiftUI backing removed and the same model restored.\n", report);
	fflush(report);
}

static void
staterestore(void)
{
	Ivar windowfield = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_fWindow");

	statephase = 2;
	if (statetimer) {
		CFRunLoopTimerInvalidate(statetimer);
		CFRelease(statetimer);
		statetimer = NULL;
	}
	if (lifecyclemode) {
		CHECK(runtimecall ? !strncmp(runtimecall("restore", ""), "PASS:", 5) : lifecycleunhook());
		CHECK(msg_id(stateview, "superview") == stateparent);
	} else {
		object_setIvarWithStrongDefault(stateitem, windowfield, statewindow);
		mak4_status_model_awake(statewindow);
	}
	((void (*)(id, SEL))awake)(statehost, sel_registerName("_commonAwake"));
	if (!lifecyclemode) {
		msg_void1(stateparent, "addSubview:", stateview);
		msg_void1((id)objc_getClass("NSLayoutConstraint"), "activateConstraints:", stateconstraints);
	}
	pauseditem = pausedwindow = nil;
	if (!lifecyclemode)
		msg_void(stateitem, "_wakeStatusItem");
	((void (*)(id, SEL))frontpanel)(statehost, sel_registerName("orderFrontRegardless"));
}

static id
mouse(unsigned long type, CGPoint point, double time)
{
	return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double, long, id, long, long, float))objc_msgSend)(
	    (id)objc_getClass("NSEvent"),
	    sel_registerName("mouseEventWithType:location:modifierFlags:timestamp:windowNumber:context:eventNumber:clickCount:pressure:"),
	    type, point, 0, time, 0, nil, 0, 1, 1.0f);
}

static void
clickmodel(void)
{
	CGRect b;
	CGPoint point;
	id app, down, up, event;
	unsigned before = popups;
	double time;

	if (axmode) {
		char identity[32];
		CFDictionaryRef metadata = NULL;
		CFStringRef label;
		unsigned attempt;

		CHECK(runtimecall);
		for (attempt = 0; attempt < 100; attempt++) {
			metadata = runtimeaccessibility(stateview, 0);
			if (metadata && ((signed char (*)(id, SEL))objc_msgSend)(
			    (id)CFDictionaryGetValue(metadata, CFSTR("axEnabled")), sel_registerName("boolValue")))
				break;
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, .02, 0);
		}
		CHECK(metadata && ((signed char (*)(id, SEL))objc_msgSend)(
		    (id)CFDictionaryGetValue(metadata, CFSTR("axEnabled")), sel_registerName("boolValue")));
		label = CFDictionaryGetValue(metadata, CFSTR("axLabel"));
		CHECK(label && CFStringHasPrefix(label, CFSTR("M4 ")));
		snprintf(identity, sizeof(identity), "%llu", (unsigned long long)runtimeidentity);
		inputstart = CFAbsoluteTimeGetCurrent();
		fprintf(report, "accessibilityResult=%s", runtimecall("remote-ax", identity));
		fflush(report);
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .05, 0);
		CHECK(popups == before + 1 && !statuswindows());
		return;
	}
	app = msg_cls("NSApplication", "sharedApplication");
	b = msg_rect(stateview, "bounds");
	point = ((CGPoint (*)(id, SEL, CGPoint, id))objc_msgSend)(stateview, sel_registerName("convertPoint:toView:"),
	    CGPointMake(CGRectGetMidX(b), CGRectGetMidY(b)), nil);
	time = ((double (*)(id, SEL))objc_msgSend)(msg_cls("NSProcessInfo", "processInfo"), sel_registerName("systemUptime"));
	down = mouse(1, point, time);
	up = mouse(2, point, time + .001);
	CHECK(down && up);
	inputstart = CFAbsoluteTimeGetCurrent();
	((void (*)(id, SEL, id, signed char))objc_msgSend)(app, sel_registerName("postEvent:atStart:"), up, 1);
	if (runtimecall) {
		char input[256];
		snprintf(input, sizeof(input), "%llu 1 %.9f %.9f %.9f 0", (unsigned long long)runtimeidentity, point.x, point.y, time);
		CHECK(!strncmp(runtimecall("remote-input", input), "PASS:", 5));
	} else {
		msg_void1(stateview, "mouseDown:", down);
	}
	event = ((id (*)(id, SEL, unsigned long, id, id, signed char))objc_msgSend)(app,
	    sel_registerName("nextEventMatchingMask:untilDate:inMode:dequeue:"),
	    1UL << 2, msg_cls("NSDate", "distantPast"), (id)kCFRunLoopDefaultMode, 1);
	if (event) {
		if (runtimecall) {
			char input[256];
			snprintf(input, sizeof(input), "%llu 2 %.9f %.9f %.9f 0", (unsigned long long)runtimeidentity, point.x, point.y, time);
			CHECK(!strncmp(runtimecall("remote-input", input), "PASS:", 5));
		} else {
			msg_void1(stateview, "mouseUp:", event);
		}
	}
	CFRunLoopRunInMode(kCFRunLoopDefaultMode, .05, 0);
	CHECK(popups == before + 1 && !statuswindows());
}

static CGSize
fits(id self, SEL selector)
{
	CGSize size = ((CGSize (*)(id, SEL))fitting)(self, selector);

	fitcalls++;
	if (runtimecall) {
		drainpixels();
		if (!runtimechanged)
			return size;
	}
	if (self == stateview && statephase == 1 && size.width > initialsize.width + 10) {
		CHECK(msg_id(stateview, "window") == (statemode == 2 ? statewindow : nil));
		CHECK(!statuswindows() && pixels(stateview) && pixelhash != initialhash && !statuswindows());
		CHECK(msg_long(statewindow, "windowNumber") == -1 && msg_long(statehost, "windowNumber") == -1);
		CHECK(!object_getIvar(stateitem, class_getInstanceVariable(objc_getClass("NSStatusItem"), "_fWindow")));
		CHECK(!object_getIvar(stateitem, class_getInstanceVariable(objc_getClass("NSStatusItem"), "_cgsItem")));
		fprintf(report, "stateWidth=%.3f initialWidth=%.3f stateUpdateMs=%.3f windowContext=%s\n",
		    size.width, initialsize.width, 1000 * (CFAbsoluteTimeGetCurrent() - statestart),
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

static void statepoll(CFRunLoopTimerRef t, void *c) { (void)t; (void)c; if (statephase == 1) fits(stateview, sel_registerName("fittingSize")); }

static id
hosting(id view)
{
	Class cls;
	CFArrayRef children;
	CFIndex i;
	id found;

	for (cls = object_getClass(view); cls; cls = class_getSuperclass(cls))
		if (strstr(class_getName(cls), "NSHostingView"))
			return view;
	children = (CFArrayRef)msg_id(view, "subviews");
	for (i = 0; children && i < CFArrayGetCount(children); i++)
		if ((found = hosting((id)CFArrayGetValueAtIndex(children, i))))
			return found;
	return nil;
}

static void
scalelayout(unsigned scale)
{
	char layout[512];
	unsigned i, previous = runtimeframes;

	snprintf(layout, sizeof(layout),
	    "[{\"window\":%llu,\"visible\":true,\"frame\":\"{{750,500},{80,48}}\",\"cell\":\"{80,48}\",\"scale\":%u}]",
	    (unsigned long long)runtimeidentity, scale);
	CHECK(!strncmp(runtimecall("remote-layout", layout), "PASS:", 5));
	for (i = 0; i < 100; i++) {
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		drainpixels();
		if (runtimeframes > previous && runtimewidth == 80 * scale && runtimeheight == 48 * scale)
			break;
	}
	CHECK(i < 100 && !statuswindows() && msg_long(statewindow, "windowNumber") == -1);
	CHECK(!object_getIvar(stateitem, class_getInstanceVariable(objc_getClass("NSStatusItem"), "_cgsItem")));
	fprintf(report, "retiredScale=%u pixels=%zux%zu identity=%llu\n",
	    scale, runtimewidth, runtimeheight, (unsigned long long)runtimeidentity);
}

static void
shown(id self, SEL selector, CGRect rect, id view, unsigned long edge)
{
	((void (*)(id, SEL, CGRect, id, unsigned long))showpopup)(self, selector, rect, view, edge);
	if (statephase == 3) {
		CHECK(!statepopupwindow);
		statepopupwindow = msg_id(msg_id(msg_id(self, "contentViewController"), "view"), "window");
		CHECK(statepopupwindow);
		statepopover = self;
		msg_id(statepopupwindow, "retain");
		CHECK(((signed char (*)(id, SEL))objc_msgSend)(self, sel_registerName("isShown")));
		if (runtimecall) {
			id parent = msg_id(statepopupwindow, "parentWindow");
			CHECK(parent && msg_long(parent, "windowNumber") <= 0);
		} else {
			CHECK(msg_id(statepopupwindow, "parentWindow") == statewindow);
		}
		CHECK(!statuswindows() && msg_long(statewindow, "windowNumber") == -1 && msg_long(statehost, "windowNumber") == -1);
		CHECK(!object_getIvar(stateitem, class_getInstanceVariable(objc_getClass("NSStatusItem"), "_fWindow")));
		CHECK(!object_getIvar(stateitem, class_getInstanceVariable(objc_getClass("NSStatusItem"), "_cgsItem")));
		popups++;
		fprintf(report, "retiredPopups=%u\n", popups);
		if (inputmode)
			fprintf(report, "inputToPopupMs=%.3f\n", 1000 * (CFAbsoluteTimeGetCurrent() - inputstart));
		fflush(report);
	}
}

static void
moved(id self, SEL selector, CGPoint point)
{
	if (self == statehost && statephase == 3) {
		CHECK(popups && !statuswindows());
		msg_void(statepopupwindow, "release");
		statepopupwindow = nil;
		if (runtimecall) {
			char layout[512];
			CGRect anchor, popup;
			id parent;
			unsigned i;

			snprintf(layout, sizeof(layout),
			    "[{\"window\":%llu,\"visible\":true,\"frame\":\"{{750,500},{80,48}}\",\"cell\":\"{80,48}\",\"scale\":1}]",
			    (unsigned long long)runtimeidentity);
			runtimecall("remote-layout", layout);
			for (i = 0; i < 20; i++) {
				anchor = msg_rect(statewindow, "frame");
				if (anchor.origin.x == 750 && anchor.origin.y == 500)
					break;
				CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
			}
			CHECK(i < 20 && !statuswindows());
			scalelayout(2);
			scalelayout(1);
			clickmodel();
			CHECK(popups == 2 && statepopupwindow);
			parent = msg_id(statepopupwindow, "parentWindow");
			anchor = msg_rect(parent, "frame");
			popup = msg_rect(statepopupwindow, "frame");
			CHECK(anchor.origin.x >= 750 && CGRectGetMaxX(anchor) <= 830);
			CHECK(anchor.origin.y >= 500 && CGRectGetMaxY(anchor) <= 548);
			CHECK(CGRectGetMaxX(popup) >= CGRectGetMinX(anchor) && CGRectGetMinX(popup) <= CGRectGetMaxX(anchor));
			CHECK(fabs(CGRectGetMaxY(popup) - CGRectGetMinY(anchor)) < 40 ||
			    fabs(CGRectGetMinY(popup) - CGRectGetMaxY(anchor)) < 40);
			CHECK(!statuswindows());
			fputs("retiredMovement=-250,-300 popupAnchored=1\n", report);
			msg_void1(statepopover, "performClose:", nil);
			for (i = 0; i < 100; i++) {
				if (!((signed char (*)(id, SEL))objc_msgSend)(statepopupwindow, sel_registerName("isVisible")))
					break;
				CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
			}
			CHECK(i < 100);
			msg_void(statepopupwindow, "release");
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

	if (statehost || statephase || object_getClass(self) != objc_getClass("NSPanel") ||
	    !(stateview = hosting(msg_id(self, "contentView")))) {
		((void (*)(id, SEL))frontpanel)(self, selector);
		return;
	}
	CHECK(mak4_status_contract());
	hash("_termWindowIfOwner", 0x10c, "013562d2e3c61db3f58413a03c52f60b3d71bd5057fe93a78fb00ed74a192b22");
	hash("_commonAwake", 0x6f8, "9224ec5d8248fc3513fd2a2a42ca0ae4673605b072b88f90bbd67385ccbf51c0");
	windows = (CFArrayRef)msg_id(msg_cls("NSApplication", "sharedApplication"), "windows");
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		candidate = (id)CFArrayGetValueAtIndex(windows, i);
		if (!class_getInstanceMethod(object_getClass(candidate), sel_registerName("statusItem")))
			continue;
		item = msg_id(candidate, "statusItem");
		if (msg_id(item, "view") == stateview) {
			stateitem = msg_id(item, "retain");
			statewindow = msg_id(candidate, "retain");
			break;
		}
	}
	CHECK(stateitem && statewindow);
	statehost = msg_id(self, "retain");
	stateview = msg_id(stateview, "retain");
	stateparent = msg_id(msg_id(stateview, "superview"), "retain");
	stateconstraints = msg_id(msg_id(stateparent, "constraints"), "copy");
	fittingmethod = class_getInstanceMethod(object_getClass(stateview), sel_registerName("fittingSize"));
	CHECK(fittingmethod);
	fitting = method_getImplementation(fittingmethod);
	initialsize = ((CGSize (*)(id, SEL))fitting)(stateview, sel_registerName("fittingSize"));
	if (runtimepath)
		runtimeinit();
	if (lifecyclemode) {
		windows = (CFArrayRef)msg_id(stateview, "constraints");
		for (i = 0; i < CFArrayGetCount(windows); i++) {
			candidate = (id)CFArrayGetValueAtIndex(windows, i);
			fprintf(report, "viewConstraint=%s constant=%.3f self=%d second=%p\n",
			    object_getClassName(candidate),
			    ((double (*)(id, SEL))objc_msgSend)(candidate, sel_registerName("constant")),
			    msg_id(candidate, "firstItem") == stateview, (void *)msg_id(candidate, "secondItem"));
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
		wake = method_setImplementation(method("NSStatusItem", "_wakeStatusItem", "v16@0:8"), (IMP)gatewake);
		metrics = method_setImplementation(method("NSStatusItem", "_updateItemForMetrics:", "v24@0:8@16"), (IMP)gatemetrics);
		replicas = method_setImplementation(method("NSStatusItem", "_updateReplicants", "v16@0:8"), (IMP)gatereplicas);
	}
	awake = method_setImplementation(method("NSWindow", "_commonAwake", "v16@0:8"), (IMP)gateawake);
	pauseditem = stateitem;
	pausedwindow = statewindow;
	windowfield = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_fWindow");
	cgsfield = class_getInstanceVariable(objc_getClass("NSStatusItem"), "_cgsItem");
	pool = objc_autoreleasePoolPush();
	if (!lifecyclemode) {
		msg_void_bool(object_getIvar(stateitem, cgsfield), "setInstalled:", 0);
		msg_void(stateitem, "_removeAllReplicants");
		msg_void(stateview, "removeFromSuperview");
		object_setIvarWithStrongDefault(stateitem, windowfield, nil);
		object_setIvarWithStrongDefault(stateitem, cgsfield, nil);
		msg_void(statewindow, "close");
		msg_void(statewindow, "_termWindowIfOwner");
	}
	msg_void(statehost, "_termWindowIfOwner");
	objc_autoreleasePoolPop(pool);
	for (i = 0; i < 20 && statuswindows(); i++)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
	CHECK(!statuswindows());
	if (!lifecyclemode)
		CHECK(!msg_id(stateview, "window"));
	if (statemode == 2 && !lifecyclemode)
		CHECK(mak4_status_model_attach(statewindow, stateview));
	if (runtimecall) {
		char layout[512];
		int64_t identity = 0;
		CFDictionaryRef record = runtimestate(stateitem);
		CHECK(record && CFNumberGetValue(CFDictionaryGetValue(record, CFSTR("identity")), kCFNumberSInt64Type, &identity));
		runtimeidentity = identity;
		runtimecall("refresh", "");
		snprintf(layout, sizeof(layout), "%d 1000 800 48 1", getpid());
		runtimecall("remote-status-layout", layout);
		snprintf(layout, sizeof(layout),
		    "[{\"window\":%lld,\"visible\":true,\"frame\":\"{{1000,800},{80,48}}\",\"cell\":\"{80,48}\",\"scale\":1}]",
		    (long long)identity);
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
	statetimer = CFRunLoopTimerCreate(NULL, statestart + .005, .005, 0, 0, statepoll, NULL);
	CHECK(statetimer);
	CFRunLoopAddTimer(CFRunLoopGetMain(), statetimer, kCFRunLoopCommonModes);
	fputs("SwiftUI state mutation starts without native windows.\n", report);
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
	Class cls;

	if (statemode) {
		if (item != stateitem) {
			((void (*)(id, SEL, id))removeitem)(self, selector, item);
			return;
		}
		fprintf(report, "statePhase=%d polls=%u finalWidth=%.3f initialWidth=%.3f\n",
		    statephase, fitcalls,
		    ((CGSize (*)(id, SEL))fitting)(stateview, sel_registerName("fittingSize")).width,
		    initialsize.width);
		CHECK(statephase == 2);
		if (runtimecall) {
			CHECK(runtimechanged);
			fprintf(report, "runtimeFrames=%u changed=1\n", runtimeframes);
		}
		if (lifecyclemode)
			CHECK(((CGSize (*)(id, SEL))fitting)(stateview, sel_registerName("fittingSize")).width > initialsize.width + 10);
		fprintf(report, "PASS: SwiftUI %s without source backing and native restoration.\n",
		    inputmode ? "input and popup" : popupmode ? "popup" : "state updates");
		fflush(report);
		if (!lifecyclemode) {
			method_setImplementation(method("NSStatusItem", "_wakeStatusItem", "v16@0:8"), wake);
			method_setImplementation(method("NSStatusItem", "_updateItemForMetrics:", "v24@0:8@16"), metrics);
			method_setImplementation(method("NSStatusItem", "_updateReplicants", "v16@0:8"), replicas);
		}
		method_setImplementation(method("NSWindow", "_commonAwake", "v16@0:8"), awake);
		method_setImplementation(method("NSPanel", "orderFrontRegardless", "v16@0:8"), frontpanel);
		if (popupmode) {
			CHECK(popups == (runtimecall ? 2U : 1U));
			method_setImplementation(method("NSPopover", "showRelativeToRect:ofView:preferredEdge:",
			    "v64@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48Q56"), showpopup);
			method_setImplementation(method("NSPanel", "setFrameOrigin:", "v32@0:8{CGPoint=dd}16"), movepanel);
		}
		mak4_status_model_forget(statewindow);
		mak4_status_model_unhook();
		if (runtimeunhook)
			runtimeunhook();
		((void (*)(id, SEL, id))removeitem)(self, selector, item);
		msg_void(stateconstraints, "release");
		msg_void(stateparent, "release");
		msg_void(stateview, "release");
		msg_void(statehost, "release");
		msg_void(statewindow, "release");
		msg_void(stateitem, "release");
		if (runtimepixels)
			mach_port_mod_refs(mach_task_self(), runtimepixels, MACH_PORT_RIGHT_RECEIVE, -1);
		return;
	}
	view = msg_id(item, "view");
	for (cls = object_getClass(view); cls && !tested; cls = class_getSuperclass(cls)) {
		if (!strstr(class_getName(cls), "NSHostingView"))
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

static void launched(id s, SEL sel) { ((void (*)(id, SEL))finishlaunch)(s, sel); fixturepool = objc_autoreleasePoolPush(); }

static void
closed(id self, SEL selector)
{
	((void (*)(id, SEL))closepanel)(self, selector);
	CHECK(mak4_status_contract());
	hash("_termWindowIfOwner", 0x10c, "013562d2e3c61db3f58413a03c52f60b3d71bd5057fe93a78fb00ed74a192b22");
	msg_void(self, "_termWindowIfOwner");
}

static int envon(const char *k) { const char *v = getenv(k); return v && *v; }

__attribute__((constructor)) static void
start(void)
{
	Method m;

	if (!(report = fopen(MAK4_SWIFT_STATUS_OUTPUT, "w")))
		return;
	m = class_getInstanceMethod(objc_getClass("NSStatusBar"), sel_registerName("removeStatusItem:"));
	if (!m || strcmp(method_getTypeEncoding(m), "v24@0:8@16"))
		return;
	removeitem = method_setImplementation(m, (IMP)removed);
	m = class_getInstanceMethod(objc_getClass("NSApplication"), sel_registerName("finishLaunching"));
	if (!m || strcmp(method_getTypeEncoding(m), "v16@0:8"))
		return;
	finishlaunch = method_setImplementation(m, (IMP)launched);
	m = class_getInstanceMethod(objc_getClass("NSPanel"), sel_registerName("close"));
	if (!m || strcmp(method_getTypeEncoding(m), "v16@0:8"))
		return;
	closepanel = method_getImplementation(m);
	class_replaceMethod(objc_getClass("NSPanel"), sel_registerName("close"), (IMP)closed, "v16@0:8");
	statemode = envon("MAK4_SWIFT_STATUS_STATE");
	if (statemode && !strcmp(getenv("MAK4_SWIFT_STATUS_STATE"), "attached"))
		statemode = 2;
	popupmode = envon("MAK4_SWIFT_STATUS_POPUP");
	inputmode = envon("MAK4_SWIFT_STATUS_INPUT");
	axmode = envon("MAK4_SWIFT_STATUS_AX");
	lifecyclemode = envon("MAK4_SWIFT_STATUS_LIFECYCLE");
	runtimepath = getenv("MAK4_SWIFT_STATUS_RUNTIME");
	if (runtimepath && !*runtimepath)
		runtimepath = NULL;
	if (runtimepath)
		lifecyclemode = 1;
	if (lifecyclemode) {
		inputmode = 1;
		lifecyclehook = dlsym(RTLD_DEFAULT, "mak4_status_lifecycle_hook");
		lifecycleretire = dlsym(RTLD_DEFAULT, "mak4_status_lifecycle_retire");
		lifecycleunhook = dlsym(RTLD_DEFAULT, "mak4_status_lifecycle_unhook");
		CHECK(lifecyclehook && lifecycleretire && lifecycleunhook);
	}
	if (inputmode)
		popupmode = 1;
	if (popupmode)
		statemode = 2;
	if (statemode) {
		m = class_getInstanceMethod(objc_getClass("NSPanel"), sel_registerName("orderFrontRegardless"));
		CHECK(m);
		frontpanel = method_getImplementation(m);
		class_replaceMethod(objc_getClass("NSPanel"), sel_registerName("orderFrontRegardless"),
		    (IMP)fronted, method_getTypeEncoding(m));
	}
	if (popupmode) {
		m = class_getInstanceMethod(objc_getClass("NSPopover"), sel_registerName("showRelativeToRect:ofView:preferredEdge:"));
		CHECK(m);
		showpopup = method_setImplementation(m, (IMP)shown);
		m = class_getInstanceMethod(objc_getClass("NSPanel"), sel_registerName("setFrameOrigin:"));
		CHECK(m);
		movepanel = method_getImplementation(m);
		class_replaceMethod(objc_getClass("NSPanel"), sel_registerName("setFrameOrigin:"),
		    (IMP)moved, method_getTypeEncoding(m));
	}
}
#endif
