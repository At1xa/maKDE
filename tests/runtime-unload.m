/*
 * A retired runtime leaves its owner: loaded, applied and restored, the image
 * is unmapped, and the owner's windows and icons keep working.
 * usage: runtime-unload DYLIB ENTRY|port RESTORE [ARGUMENT]
 *   ENTRY  an exported call (command, argument); port: the runtime's control
 *          port (port.hpp), org.mak4.<file stem>; idle: that port, sending
 *          only RESTORE to a runtime that was never applied
 */
#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <libgen.h>
#include <mach-o/dyld.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

typedef const char *(*Call)(const char *, const char *);
typedef id (*Init)(id __attribute__((ns_consumed)), SEL, id)
    __attribute__((ns_returns_retained));

static char fixture[] = "/private/tmp/mak4-unload.XXXXXX";
static int owned;

static void
cleanup(void)
{
	@autoreleasepool {
		if (owned)
			[NSFileManager.defaultManager removeItemAtPath:@(fixture) error:nil];
	}
}

static void
draw(NSView *view)
{
	NSBitmapImageRep *bitmap;

	bitmap = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
	CHECK(bitmap);
	[view cacheDisplayInRect:view.bounds toBitmapImageRep:bitmap];
}

static int
mapped(const char *path)
{
	uint32_t i;

	for (i = 0; i < _dyld_image_count(); i++)
		if (!strcmp(_dyld_get_image_name(i), path))
			return 1;
	return 0;
}

static void
drain(double seconds)
{
	NSDate *until = [NSDate dateWithTimeIntervalSinceNow:seconds];

	while (until.timeIntervalSinceNow > 0)
		[NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode
		    beforeDate:[NSDate dateWithTimeIntervalSinceNow:.01]];
}

/* The classes the runtime left registered, by name prefix. */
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

/*
 * A command through the runtime's port: "command\0argument". The port is
 * served on this main run loop, so the request runs on a second thread.
 */
static int
request(const char *path, const char *command, const char *argument)
{
	char stem[PATH_MAX], name[PATH_MAX + 16], body[PATH_MAX + 64];
	__block int passed = 0;
	dispatch_semaphore_t done = dispatch_semaphore_create(0);
	size_t length;
	char *dot;
	int menu;
	int off = !strcmp(command, "verify-off");
	const char *wire = off ? "verify" : command;

	snprintf(stem, sizeof(stem), "%s", basename((char *)path));
	if ((dot = strrchr(stem, '.')))
		*dot = 0;
	menu = !strncmp(stem, "menubar-bar-", 12) ||
	    !strncmp(stem, "menubar-status-", 15);
	if (menu)
		snprintf(name, sizeof(name), "org.mak4.menu.%s.%d", stem, getpid());
	else
		snprintf(name, sizeof(name), "org.mak4.%s", stem);
	length = strlen(wire) + 1;
	memcpy(body, wire, length);
	if (argument && (*argument || menu)) {
		memcpy(body + length, argument, strlen(argument) + 1);
		length += strlen(argument) + 1;
	}
	NSString *service = @(name);
	NSData *data = [NSData dataWithBytes:body length:length];
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		CFMessagePortRef port = CFMessagePortCreateRemote(NULL,
		    (__bridge CFStringRef)service);
		CFDataRef reply = NULL;

		if (port && CFMessagePortSendRequest(port, 0,
		    (__bridge CFDataRef)data, 5, 5, kCFRunLoopDefaultMode,
		    &reply) == kCFMessagePortSuccess && reply &&
		    CFDataGetLength(reply) > 0)
			passed = off ? (strnstr((const char *)CFDataGetBytePtr(reply),
			    "preview off", (size_t)CFDataGetLength(reply)) != NULL) :
			    menu ? (CFDataGetLength(reply) >= 4 &&
			    !memcmp(CFDataGetBytePtr(reply), "PASS", 4)) :
			    CFDataGetBytePtr(reply)[0] == 0;
		if (reply)
			CFRelease(reply);
		if (port)
			CFRelease(port);
		dispatch_semaphore_signal(done);
	});
	while (dispatch_semaphore_wait(done, DISPATCH_TIME_NOW))
		drain(.01);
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
		NSURL *folder;
		Class tracker, factory;
		id owner, icon;
		NSDate *deadline;

		CHECK((argc == 4 || argc == 5) && realpath(argv[1], source));
		CHECK(mkdtemp(fixture));
		owned = 1;
		CHECK(atexit(cleanup) == 0);
		CHECK(snprintf(path, sizeof(path), "%s/%s-fixture-%d.dylib",
		    fixture, @(source).lastPathComponent.stringByDeletingPathExtension.UTF8String,
		    getpid()) < (int)sizeof(path));
		CHECK([NSFileManager.defaultManager copyItemAtPath:@(source)
		    toPath:@(path) error:nil]);
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 200, 120)
		    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
		    NSWindowStyleMaskMiniaturizable
		    backing:NSBackingStoreBuffered defer:YES];
		window.releasedWhenClosed = NO;
		close = [window standardWindowButton:NSWindowCloseButton];

		image = dlopen(path, RTLD_NOW);
		CHECK(image && mapped(path));
		/* Keep the image mapped independently of retirement's references. */
		if (resident) {
			unsigned i;

			for (i = 0; i < 8; i++)
				CHECK(dlopen(path, RTLD_NOW | RTLD_NOLOAD));
		}
		if (!strcmp(argv[2], "idle")) {
			CHECK(request(path, argv[3], ""));
		} else if (!strcmp(argv[2], "port")) {
			CHECK(request(path, "set", argument));
			/* Enabled again within the grace second, the image stays. */
			CHECK(request(path, argv[3], ""));
			CHECK(request(path, "set", argument));
			drain(1.01);
			CHECK(mapped(path) && request(path, "verify", argument));
			CHECK(request(path, argv[3], ""));
		} else {
			Call call = (Call)dlsym(image, argv[2]);

			CHECK(call);
			CHECK(!strncmp(call("set", argument), "PASS", 4));
			draw(close);
			CHECK(!strncmp(call(argv[3], ""), "PASS", 4));
			CHECK(!strncmp(call("set", argument), "PASS", 4));
			drain(1.01);
			CHECK(mapped(path) && !strncmp(call("verify", ""), "PASS", 4));
			CHECK(!strncmp(call(argv[3], ""), "PASS", 4));
		}
		dlclose(image);
		if (resident) {
			Call call;
			unsigned cycle;

			for (cycle = 0; cycle < 2; cycle++) {
				drain(1.2);
				CHECK(mapped(path));
				image = dlopen(path, RTLD_NOW | RTLD_NOLOAD);
				CHECK(image);
				if (!strcmp(argv[2], "idle")) {
					CHECK(request(path, "ping", ""));
					CHECK(request(path, argv[3], ""));
				} else if (!strcmp(argv[2], "port")) {
					CHECK(request(path, "set", argument));
					CHECK(request(path, "verify", ""));
					CHECK(request(path, argv[3], ""));
				} else {
					call = (Call)dlsym(image, argv[2]);
					CHECK(call);
					if (!cycle && !strcmp(argv[2], "mak4_menubar_bar_call"))
						CHECK(request(path, "verify-off", ""));
					if (!cycle && !strcmp(argv[2], "mak4_buttons_call"))
						CHECK(request(path, "ping", ""));
					CHECK(!strncmp(call("set", argument), "PASS", 4));
					CHECK(!strncmp(call("verify", ""), "PASS", 4));
					CHECK(request(path, "verify", ""));
					CHECK(!strncmp(call(argv[3], ""), "PASS", 4));
				}
				CHECK(dlclose(image) == 0);
			}
			drain(1.2);
			[window close];
			printf("PASS: %s re-arms twice after resident retirement\n",
			    basename(source));
			return 0;
		}
		/* Pump until retirement completes, including the grace second. */
		deadline = [NSDate dateWithTimeIntervalSinceNow:2];
		while (mapped(path) && deadline.timeIntervalSinceNow > 0)
			drain(.01);
		CHECK(!mapped(path));

		/* AppKit's own drawing again, and a stale tracking event is ignored. */
		[close setNeedsDisplay:YES];
		draw(close);
		tracker = leftover("MAK4ButtonTracker_");
		if (tracker) {
			owner = [[tracker alloc] init];
			((void (*)(id, SEL, id))objc_msgSend)(owner,
			    sel_registerName("mouseEntered:"), nil);
			((void (*)(id, SEL, id))objc_msgSend)(owner,
			    sel_registerName("mouseExited:"), nil);
		}
		/* IconServices answers without the folder hook. */
		factory = objc_getClass("ISIconFactory");
		folder = [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
		if (factory) {
			icon = ((Init)objc_msgSend)([factory alloc],
			    sel_registerName("initWithURL:"), folder);
			CHECK(icon);
		}
		[window close];
		printf("PASS: %s unloads after %s and its owner keeps working\n",
		    basename(source), argv[3]);
	}
	return 0;
}
