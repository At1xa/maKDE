/*
 * A retired runtime leaves its owner: loaded, applied and restored, the image
 * is unmapped, and the owner's windows and icons keep working.
 * usage: runtime-unload DYLIB ENTRY|port RESTORE [ARGUMENT]
 */
#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"
#include <copyfile.h>
#include <dlfcn.h>
#include <libgen.h>
#include <mach-o/dyld.h>
#include <stdint.h>

#include "../src/objc.h"

extern id NSTemporaryDirectory(void);

typedef const char *(*Call)(const char *, const char *);

struct req_ctx {
	CFStringRef service;
	CFDataRef data;
	dispatch_semaphore_t done;
	int off;
	int menu;
	int passed;
};

static char fixture[PATH_MAX];
static int owned;

static void
cleanup(void)
{
	if (owned)
		test_rmtree(fixture);
}

static void
draw(id view)
{
	CGRect bounds = MSG(CGRect, view, "bounds");
	id bitmap;

	bitmap =
		MSG1(id, view,
		     "bitmapImageRepForCachingDisplayInRect:", CGRect, bounds);
	CHECK(bitmap);
	MSG2(void, view, "cacheDisplayInRect:toBitmapImageRep:", CGRect,
	     bounds, id, bitmap);
}

static int
mapped(const char *path)
{
	uint32_t i, count = _dyld_image_count();

	for (i = 0; i < count; i++)
		if (!strcmp(_dyld_get_image_name(i), path))
			return 1;
	return 0;
}

static void
noop_timer_cb(CFRunLoopTimerRef t, void *info)
{
	(void)t, (void)info;
}

static int
is_unmapped(void *ctx)
{
	return !mapped((const char *)ctx);
}

static Class
leftover(const char *prefix)
{
	unsigned count, i;
	Class *classes = objc_copyClassList(&count), found = Nil;
	size_t n = strlen(prefix);

	for (i = 0; i < count; i++)
		if (!strncmp(class_getName(classes[i]), prefix, n))
			found = classes[i];
	free(classes);
	return found;
}

static void
request_worker(void *arg)
{
	struct req_ctx *ctx = arg;
	CFMessagePortRef port;
	CFDataRef reply = NULL;

	port = CFMessagePortCreateRemote(NULL, ctx->service);
	if (port &&
	    CFMessagePortSendRequest(port, 0, ctx->data, 5, 5,
	                             kCFRunLoopDefaultMode,
	                             &reply) == kCFMessagePortSuccess &&
	    reply && CFDataGetLength(reply) > 0) {
		const unsigned char *bytes = CFDataGetBytePtr(reply);
		CFIndex len = CFDataGetLength(reply);

		ctx->passed =
			ctx->off ? (strnstr((const char *)bytes, "preview off",
			                    (size_t)len) != NULL) :
			ctx->menu ? (len >= 4 && !memcmp(bytes, "PASS", 4)) :
				    bytes[0] == 0;
	}
	if (reply)
		CFRelease(reply);
	if (port)
		CFRelease(port);
	dispatch_semaphore_signal(ctx->done);
}

static int
request(const char *path, const char *command, const char *argument)
{
	char copy[PATH_MAX], stem[PATH_MAX], name[PATH_MAX + 16];
	char body[PATH_MAX + 64], *dot;
	size_t length;
	int off = !strcmp(command, "verify-off"), menu;
	const char *wire = off ? "verify" : command;
	struct req_ctx ctx;

	snprintf(copy, sizeof(copy), "%s", path);
	snprintf(stem, sizeof(stem), "%s", basename(copy));
	if ((dot = strrchr(stem, '.')))
		*dot = '\0';
	menu = !strncmp(stem, "menubar-bar-", 12) ||
	       !strncmp(stem, "menubar-status-", 15);
	snprintf(name, sizeof(name),
	         menu ? "org.makde.menu.%s.%d" : "org.makde.%s", stem, getpid());
	length = strlen(wire) + 1;
	memcpy(body, wire, length);
	if (argument && (*argument || menu)) {
		memcpy(body + length, argument, strlen(argument) + 1);
		length += strlen(argument) + 1;
	}
	ctx.service =
		CFStringCreateWithCString(NULL, name, kCFStringEncodingUTF8);
	ctx.data = CFDataCreate(NULL, (const UInt8 *)body, (CFIndex)length);
	ctx.done = dispatch_semaphore_create(0);
	ctx.off = off;
	ctx.menu = menu;
	ctx.passed = 0;
	dispatch_async_f(
		dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), &ctx,
		request_worker);
	while (dispatch_semaphore_wait(ctx.done, DISPATCH_TIME_NOW))
		test_pump_runloop_until(NULL, NULL, .01);
	dispatch_release(ctx.done);
	CFRelease(ctx.data);
	CFRelease(ctx.service);
	return ctx.passed;
}

int
main(int argc, char **argv)
{
	void *pool;
	char path[PATH_MAX], source[PATH_MAX], basecopy[PATH_MAX], *base, *dot;
	const char *argument;
	void *image;
	int resident;
	id window, close_btn, statusItem = nil, bar = nil;
	Class tracker, factory;
	unsigned i, cycle;

	pool = objc_autoreleasePoolPush();
	argument = argc == 5 ? argv[4] : "";
	resident = getenv("MKD_TEST_RESIDENT") != NULL;
	CHECK((argc == 4 || argc == 5) && realpath(argv[1], source));
	test_mkdtemp(fixture, sizeof(fixture), "mkd-unload");
	owned = 1;
	CHECK(atexit(cleanup) == 0);
	snprintf(basecopy, sizeof(basecopy), "%s", source);
	base = basename(basecopy);
	if ((dot = strrchr(base, '.')))
		*dot = '\0';
	CHECK(snprintf(path, sizeof(path), "%s/%s-fixture-%d.dylib", fixture,
	               base, getpid()) < (int)sizeof(path));
	CHECK(copyfile(source, path, NULL, COPYFILE_ALL) == 0);
	test_app_init(0);
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectMake(0, 0, 200, 120), unsigned long,
	              1UL | 2UL | 4UL, unsigned long, 2UL, BOOL, YES);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	close_btn =
		MSG1(id, window, "standardWindowButton:", unsigned long, 0UL);
	if (!strcmp(argv[2], "mkd_menubar_status_call")) {
		bar = MSG(id, CLS("NSStatusBar"), "systemStatusBar");
		statusItem =
			MSG1(id, bar, "statusItemWithLength:", double, 22.0);
		CFRetain(statusItem);
		MSG1(void, MSG(id, statusItem, "button"), "setTitle:", id,
		     STR("T"));
		MSG1(void, statusItem, "setVisible:", BOOL, YES);
		test_pump_runloop_until(NULL, NULL, 0.05);
	}

	image = dlopen(path, RTLD_NOW);
	CHECK(image && mapped(path));
	if (resident)
		for (i = 0; i < 8; i++)
			CHECK(dlopen(path, RTLD_NOW | RTLD_NOLOAD));
	if (!strcmp(argv[2], "idle")) {
		CHECK(request(path, argv[3], ""));
	} else if (!strcmp(argv[2], "port")) {
		CHECK(request(path, "set", argument) &&
		      request(path, argv[3], ""));
		if (!resident) {
			CHECK(request(path, "set", argument));
			test_pump_runloop_until(NULL, NULL, 1.01);
			CHECK(mapped(path) && request(path, "verify", "") &&
			      request(path, argv[3], ""));
		}
	} else {
		Call call = (Call)dlsym(image, argv[2]);

		CHECK(call && !strncmp(call("set", argument), "PASS", 4));
		if (statusItem)
			CHECK(strstr(call("verify", ""), "hosted=1,") != NULL);
		draw(close_btn);
		CHECK(!strncmp(call(argv[3], ""), "PASS", 4));
		if (!resident) {
			CHECK(!strncmp(call("set", argument), "PASS", 4));
			test_pump_runloop_until(NULL, NULL, 1.01);
			CHECK(mapped(path) &&
			      !strncmp(call("verify", ""), "PASS", 4) &&
			      !strncmp(call(argv[3], ""), "PASS", 4));
		}
	}
	dlclose(image);
	if (resident) {
		for (cycle = 0; cycle < 2; cycle++) {
			test_pump_runloop_until(NULL, NULL, 1.2);
			CHECK(mapped(path) &&
			      (image = dlopen(path, RTLD_NOW | RTLD_NOLOAD)));
			if (!strcmp(argv[2], "idle")) {
				CHECK(request(path, "ping", "") &&
				      request(path, argv[3], ""));
			} else if (!strcmp(argv[2], "port")) {
				CHECK(request(path, "set", argument) &&
				      request(path, "verify", "") &&
				      request(path, argv[3], ""));
			} else {
				Call call = (Call)dlsym(image, argv[2]);

				CHECK(call);
				if (!cycle &&
				    !strcmp(argv[2], "mkd_menubar_bar_call"))
					CHECK(request(path, "verify-off", ""));
				if (!cycle &&
				    !strcmp(argv[2], "mkd_buttons_call"))
					CHECK(request(path, "ping", ""));
				CHECK(!strncmp(call("set", argument), "PASS",
				               4) &&
				      !strncmp(call("verify", ""), "PASS",
				               4) &&
				      request(path, "verify", "") &&
				      !strncmp(call(argv[3], ""), "PASS", 4));
			}
			CHECK(dlclose(image) == 0);
		}
		if (statusItem) {
			id btn = MSG(id, statusItem, "button");

			MSG1(void, btn, "setNeedsDisplay:", BOOL, YES);
			draw(btn);
			MSG1(void, bar, "removeStatusItem:", id, statusItem);
			CFRelease(statusItem);
		}
		MSG(void, window, "close");
		MSG(void, window, "release");
		printf("PASS: %s re-arms twice after resident retirement\n",
		       basename(source));
		objc_autoreleasePoolPop(pool);
		return 0;
	}
	test_pump_runloop_until(is_unmapped, path, 2);
	CHECK(!mapped(path));
	{
		static const char *const modes[2] = {
			"NSEventTrackingRunLoopMode", "NSModalPanelRunLoopMode"
		};
		CFRunLoopRef rl = CFRunLoopGetMain();
		CFArrayRef all = CFRunLoopCopyAllModes(rl);
		CFRunLoopTimerRef t;
		CFIndex mi, mn;

		CHECK(all);
		for (mi = 0, mn = CFArrayGetCount(all); mi < mn; mi++) {
			CFStringRef mode = CFArrayGetValueAtIndex(all, mi);
			CFRetain(mode);
			CHECK(CFStringGetLength(mode) > 0);
			CFRelease(mode);
		}
		CFRelease(all);
		t = CFRunLoopTimerCreate(NULL,
		                         CFAbsoluteTimeGetCurrent() + 60.0, 0,
		                         0, 0, noop_timer_cb, NULL);
		CHECK(t);
		CFRunLoopAddTimer(rl, t, kCFRunLoopCommonModes);
		for (mi = 0; mi < 2; mi++) {
			CFStringRef m = CFStringCreateWithCString(
				NULL, modes[mi], kCFStringEncodingUTF8);
			CHECK(m);
			CFRunLoopAddTimer(rl, t, m);
			CFRelease(m);
		}
		CFRunLoopTimerInvalidate(t);
		CFRelease(t);
	}
	if (statusItem) {
		id btn = MSG(id, statusItem, "button");

		CHECK(!leftover("MKDStatusView_"));
		MSG1(void, btn, "setNeedsDisplay:", BOOL, YES);
		draw(btn);
		MSG1(void, bar, "removeStatusItem:", id, statusItem);
		CFRelease(statusItem);
	}
	MSG1(void, close_btn, "setNeedsDisplay:", BOOL, YES);
	draw(close_btn);
	if ((tracker = leftover("MKDButtonTracker_"))) {
		id owner = MSG(id, MSG(id, (id)tracker, "alloc"), "init");

		MSG1(void, owner, "mouseEntered:", id, nil);
		MSG1(void, owner, "mouseExited:", id, nil);
		MSG(void, owner, "release");
	}
	if ((factory = objc_getClass("ISIconFactory"))) {
		id folder, icon;

		folder = MSG2(id, CLS("NSURL"),
		              "fileURLWithPath:isDirectory:", id,
		              NSTemporaryDirectory(), BOOL, YES);
		icon = MSG1(id, MSG(id, (id)factory, "alloc"),
		            "initWithURL:", id, folder);
		CHECK(icon);
		MSG(void, icon, "release");
	}
	MSG(void, window, "close");
	MSG(void, window, "release");
	printf("PASS: %s unloads after %s and its owner keeps working\n",
	       basename(source), argv[3]);
	objc_autoreleasePoolPop(pool);
	return 0;
}
