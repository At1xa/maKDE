/*
 * A retired runtime leaves its owner: loaded, applied and restored, the image
 * is unmapped, and the owner's windows and icons keep working.
 * usage: runtime-unload DYLIB ENTRY|port RESTORE [ARGUMENT]
 */
#define TEST_APPKIT
#include "helpers.h"
#include <dlfcn.h>
#include <libgen.h>
#include <mach-o/dyld.h>
#include <objc/message.h>
#include <objc/runtime.h>

typedef const char *(*Call)(const char *, const char *);
typedef id (*Init)(id __attribute__((ns_consumed)), SEL, id) __attribute__((ns_returns_retained));

static char fixture[PATH_MAX];
static int owned;

static void cleanup(void) { @autoreleasepool { if (owned) test_rmtree(fixture); } }

static void
draw(NSView *view)
{
	NSBitmapImageRep *bitmap = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
	CHECK(bitmap);
	[view cacheDisplayInRect:view.bounds toBitmapImageRep:bitmap];
}

static int
mapped(const char *path)
{
	for (uint32_t i = 0; i < _dyld_image_count(); i++)
		if (!strcmp(_dyld_get_image_name(i), path))
			return 1;
	return 0;
}

static Class
leftover(const char *prefix)
{
	unsigned count, i;
	Class *classes = objc_copyClassList(&count), found = Nil;
	for (i = 0; i < count; i++)
		if (!strncmp(class_getName(classes[i]), prefix, strlen(prefix)))
			found = classes[i];
	free(classes);
	return found;
}

static int
request(const char *path, const char *command, const char *argument)
{
	char stem[PATH_MAX], name[PATH_MAX + 16], body[PATH_MAX + 64], *dot;
	__block int passed = 0;
	dispatch_semaphore_t done = dispatch_semaphore_create(0);
	size_t length = strlen(command) + 1;
	int off = !strcmp(command, "verify-off"), menu;
	const char *wire = off ? "verify" : command;

	snprintf(stem, sizeof(stem), "%s", basename((char *)path));
	if ((dot = strrchr(stem, '.'))) *dot = 0;
	menu = !strncmp(stem, "menubar-bar-", 12) || !strncmp(stem, "menubar-status-", 15);
	snprintf(name, sizeof(name), menu ? "org.mak4.menu.%s.%d" : "org.mak4.%s", stem, getpid());
	length = strlen(wire) + 1;
	memcpy(body, wire, length);
	if (argument && (*argument || menu)) {
		memcpy(body + length, argument, strlen(argument) + 1);
		length += strlen(argument) + 1;
	}
	NSString *service = @(name);
	NSData *data = [NSData dataWithBytes:body length:length];
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		CFMessagePortRef port = CFMessagePortCreateRemote(NULL, (__bridge CFStringRef)service);
		CFDataRef reply = NULL;
		if (port && CFMessagePortSendRequest(port, 0, (__bridge CFDataRef)data,
		    5, 5, kCFRunLoopDefaultMode, &reply) == kCFMessagePortSuccess &&
		    reply && CFDataGetLength(reply) > 0)
			passed = off ? (strnstr((const char *)CFDataGetBytePtr(reply),
			    "preview off", (size_t)CFDataGetLength(reply)) != NULL) :
			    menu ? (CFDataGetLength(reply) >= 4 &&
			    !memcmp(CFDataGetBytePtr(reply), "PASS", 4)) :
			    CFDataGetBytePtr(reply)[0] == 0;
		if (reply) CFRelease(reply);
		if (port) CFRelease(port);
		dispatch_semaphore_signal(done);
	});
	while (dispatch_semaphore_wait(done, DISPATCH_TIME_NOW))
		test_pump_runloop_until(nil, .01);
	return passed;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		char path[PATH_MAX], source[PATH_MAX];
		const char *argument = argc == 5 ? argv[4] : "";
		void *image;
		int resident = getenv("MAK4_TEST_RESIDENT") != NULL;
		NSWindow *window;
		NSButton *close;
		NSStatusItem *statusItem = nil;
		Class tracker, factory;

		CHECK((argc == 4 || argc == 5) && realpath(argv[1], source));
		test_mkdtemp(fixture, sizeof(fixture), "mak4-unload");
		owned = 1;
		CHECK(atexit(cleanup) == 0);
		CHECK(snprintf(path, sizeof(path), "%s/%s-fixture-%d.dylib", fixture,
		    @(source).lastPathComponent.stringByDeletingPathExtension.UTF8String,
		    getpid()) < (int)sizeof(path));
		CHECK([NSFileManager.defaultManager copyItemAtPath:@(source) toPath:@(path) error:nil]);
		test_app_init(0);
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 200, 120)
		    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
		    NSWindowStyleMaskMiniaturizable backing:NSBackingStoreBuffered defer:YES];
		window.releasedWhenClosed = NO;
		close = [window standardWindowButton:NSWindowCloseButton];
		if (!strcmp(argv[2], "mak4_menubar_status_call")) {
			statusItem = [NSStatusBar.systemStatusBar statusItemWithLength:22];
			statusItem.button.title = @"T";
			statusItem.visible = YES;
			test_pump_runloop_until(nil, 0.05);
		}

		image = dlopen(path, RTLD_NOW);
		CHECK(image && mapped(path));
		if (resident)
			for (unsigned i = 0; i < 8; i++)
				CHECK(dlopen(path, RTLD_NOW | RTLD_NOLOAD));
		if (!strcmp(argv[2], "idle")) {
			CHECK(request(path, argv[3], ""));
		} else if (!strcmp(argv[2], "port")) {
			CHECK(request(path, "set", argument) && request(path, argv[3], "") &&
			    request(path, "set", argument));
			test_pump_runloop_until(nil, 1.01);
			CHECK(mapped(path) && request(path, "verify", "") && request(path, argv[3], ""));
		} else {
			Call call = (Call)dlsym(image, argv[2]);
			CHECK(call && !strncmp(call("set", argument), "PASS", 4));
			if (statusItem)
				CHECK(strstr(call("verify", ""), "hosted=1,") != NULL);
			draw(close);
			CHECK(!strncmp(call(argv[3], ""), "PASS", 4) &&
			    !strncmp(call("set", argument), "PASS", 4));
			test_pump_runloop_until(nil, 1.01);
			CHECK(mapped(path) && !strncmp(call("verify", ""), "PASS", 4) &&
			    !strncmp(call(argv[3], ""), "PASS", 4));
		}
		dlclose(image);
		if (resident) {
			for (unsigned cycle = 0; cycle < 2; cycle++) {
				test_pump_runloop_until(nil, 1.2);
				CHECK(mapped(path) && (image = dlopen(path, RTLD_NOW | RTLD_NOLOAD)));
				if (!strcmp(argv[2], "idle")) {
					CHECK(request(path, "ping", "") && request(path, argv[3], ""));
				} else if (!strcmp(argv[2], "port")) {
					CHECK(request(path, "set", argument) &&
					    request(path, "verify", "") && request(path, argv[3], ""));
				} else {
					Call call = (Call)dlsym(image, argv[2]);
					CHECK(call);
					if (!cycle && !strcmp(argv[2], "mak4_menubar_bar_call"))
						CHECK(request(path, "verify-off", ""));
					if (!cycle && !strcmp(argv[2], "mak4_buttons_call"))
						CHECK(request(path, "ping", ""));
					CHECK(!strncmp(call("set", argument), "PASS", 4) &&
					    !strncmp(call("verify", ""), "PASS", 4) &&
					    request(path, "verify", "") &&
					    !strncmp(call(argv[3], ""), "PASS", 4));
				}
				CHECK(dlclose(image) == 0);
			}
			test_pump_runloop_until(nil, 1.2);
			if (statusItem) {
				[statusItem.button setNeedsDisplay:YES];
				draw(statusItem.button);
				[NSStatusBar.systemStatusBar removeStatusItem:statusItem];
			}
			[window close];
			printf("PASS: %s re-arms twice after resident retirement\n", basename(source));
			return 0;
		}
		{
			const char *p = path;
			test_pump_runloop_until(^BOOL{ return !mapped(p); }, 2);
		}
		CHECK(!mapped(path));
		if (statusItem) {
			CHECK(!leftover("MAK4StatusView_"));
			[statusItem.button setNeedsDisplay:YES];
			draw(statusItem.button);
			[NSStatusBar.systemStatusBar removeStatusItem:statusItem];
		}
		[close setNeedsDisplay:YES];
		draw(close);
		if ((tracker = leftover("MAK4ButtonTracker_"))) {
			id owner = [[tracker alloc] init];
			((void (*)(id, SEL, id))objc_msgSend)(owner, sel_registerName("mouseEntered:"), nil);
			((void (*)(id, SEL, id))objc_msgSend)(owner, sel_registerName("mouseExited:"), nil);
		}
		if ((factory = objc_getClass("ISIconFactory"))) {
			NSURL *folder = [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
			CHECK(((Init)objc_msgSend)([factory alloc], sel_registerName("initWithURL:"), folder));
		}
		[window close];
		printf("PASS: %s unloads after %s and its owner keeps working\n", basename(source), argv[3]);
	}
	return 0;
}
