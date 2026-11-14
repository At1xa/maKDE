#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <objc/runtime.h>
#include <poll.h>
#include <sandbox.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-transport.h"
#include "../src/menubar/status-offer.h"

enum {
	READY, BIND, CHECK, DISABLE, CHECK_DISABLED, RIGHT, CHECK_RIGHT,
	ACCESSIBLE, CHECK_AX, MENU, CHECK_MENU, DISCONNECTED, RESTORE, FINISH
};
enum { NATIVE = 1, WINDOWLESS = 2, NO_SOURCE = 4, RESTORED = 8 };

struct instruction {
	unsigned kind;
	mach_port_t port;
};

struct reply {
	unsigned kind, flags, presses[2];
};

typedef const char *(*Call)(const char *, const char *);
extern char **environ;

static pid_t child;
static int inputfd, outputfd;
static Call runtime;
static NSStatusItem *items[2];
static NSButton *buttons[2];
static NSSet *windows;
static NSString *directory;
static Ivar windowfield;
static __weak NSWindow *retiredwindow;
static NSInteger retirednumber;
static int checking;
static double checktime;

static struct mak4_status_host *host;
static dispatch_queue_t commands;
static mach_port_t pixels;
static dispatch_source_t pixelsource;
static char service[128], ownername[256];
static uint64_t identities[2];
static unsigned seen;
static int placed, clicked, withdrawing;

static void
cleanup(void)
{
	if (directory)
		[NSFileManager.defaultManager removeItemAtPath:directory
		    error:nil];
}

static void
require(int value, const char *message)
{
	if (value)
		return;
	fprintf(stderr, "status-transport-app: %s\n", message);
	if (child > 0 && waitpid(child, NULL, WNOHANG) == 0) {
		kill(child, SIGKILL);
		while (waitpid(child, NULL, 0) < 0 && errno == EINTR)
			;
	}
	exit(1);
}

static void
transfer(int fd, void *bytes, size_t size, int writing)
{
	struct pollfd event = {fd, writing ? POLLOUT : POLLIN, 0};
	ssize_t count;
	int ready;

	while (size) {
		do {
			ready = poll(&event, 1, 10000);
		} while (ready < 0 && errno == EINTR);
		require(ready > 0, "fixture pipe deadline");
		if (writing)
			count = write(fd, bytes, size);
		else
			count = read(fd, bytes, size);
		if (count < 0 && errno == EINTR)
			continue;
		require(count > 0, "fixture pipe delivery");
		bytes = (char *)bytes + count;
		size -= count;
	}
}

static NSString *
encode(id value)
{
	NSData *data;

	data = [NSJSONSerialization dataWithJSONObject:value
	    options:0 error:nil];
	require(data != nil, "JSON encoding");
	return [[NSString alloc] initWithData:data
	    encoding:NSUTF8StringEncoding];
}

@interface TransportAction : NSObject <NSMenuDelegate>
@property unsigned first, second, opened, closed;
@property(nonatomic, strong) NSEvent *activationEvent;
- (void)press:(NSButton *)button;
@end

@implementation TransportAction
- (void)menuWillOpen:(NSMenu *)menu
{
	++_opened;
	[NSRunLoop.mainRunLoop addTimer:[NSTimer timerWithTimeInterval:.05
	    repeats:NO block:^(NSTimer *timer){
		(void)timer;
		[menu cancelTrackingWithoutAnimation];
	}] forMode:NSRunLoopCommonModes];
}
- (void)menuDidClose:(NSMenu *)menu
{
	(void)menu;
	++_closed;
}
- (void)press:(NSButton *)button
{
	require(NSApp.currentEvent &&
	    (NSApp.currentEvent.type == NSEventTypeLeftMouseDown ||
	    NSApp.currentEvent.type == NSEventTypeLeftMouseUp ||
	    NSApp.currentEvent.type == NSEventTypeRightMouseUp),
	    "status action has activation event context");
	self.activationEvent = NSApp.currentEvent;
	if (button == buttons[0])
		++_first;
	else if (button == buttons[1])
		++_second;
	else
		require(0, "action sender identity");
}
@end

static TransportAction *action;

static void
reply(unsigned kind, unsigned flags)
{
	struct reply response = {kind, flags, {action.first, action.second}};

	transfer(outputfd, &response, sizeof(response), 1);
}

static void
checkretirement(void)
{
	NSArray *list;

	require(!retiredwindow && !object_getIvar(items[0], windowfield) &&
	    !buttons[0].window, "pre-existing native window destroyed");
	list = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionAll, kCGNullWindowID));
	for (NSDictionary *entry in list)
		require([entry[(id)kCGWindowNumber] integerValue] !=
		    retirednumber,
		    "old native window absent from WindowServer");
}

static void
tick(void)
{
	struct instruction instruction;
	NSString *port;
	ssize_t count;
	unsigned flags;
	unsigned expected, i;

	expected = checking == CHECK_RIGHT ? 2 :
	    checking == CHECK_AX || checking == CHECK_MENU ? 3 : 1;
	if (checking && action.first == expected &&
	    action.second == expected &&
	    (checking != CHECK_MENU || (action.opened == 1 &&
	    action.closed == 1)) &&
	    (checking != CHECK_DISABLED ||
	    NSProcessInfo.processInfo.systemUptime - checktime >= .1)) {
		unsigned kind = checking;

		checkretirement();
		if (kind == CHECK_AX)
			require(NSApp.currentEvent != action.activationEvent,
			    "accessibility activation restored prior event");
		checking = 0;
		flags = !object_getIvar(items[1], windowfield) &&
		    !buttons[1].window ? WINDOWLESS : 0;
		if ([[NSSet setWithArray:NSApp.windows] isSubsetOfSet:windows])
			flags |= NO_SOURCE;
		reply(kind, flags);
	}
	count = read(inputfd, &instruction, sizeof(instruction));
	if (count < 0 && (errno == EAGAIN || errno == EINTR))
		return;
	require(count == sizeof(instruction), "complete owner instruction");
	switch (instruction.kind) {
	case BIND:
		port = [NSString stringWithFormat:@"%u", instruction.port];
		require(!strncmp(runtime("remote-capability", port.UTF8String),
		    "PASS:", 5), "runtime capability handshake");
		require(!strncmp(runtime("set", directory.UTF8String),
		    "PASS:", 5),
		    "runtime configuration after binding");
		{
			NSMutableSet *baseline =
			    [NSMutableSet setWithArray:NSApp.windows];

			if (retiredwindow)
				[baseline removeObject:retiredwindow];
			windows = [baseline copy];
		}
		items[1] = [NSStatusBar.systemStatusBar
		    statusItemWithLength:80];
		buttons[1] = items[1].button;
		buttons[1].title = @"Direct";
		buttons[1].accessibilityLabel = @"Direct";
		buttons[1].target = action;
		buttons[1].action = @selector(press:);
		require(strstr(runtime("remote-layout", "[]"),
		    "control capability") != NULL, "legacy layout rejected");
		reply(BIND, !object_getIvar(items[1], windowfield) &&
		    !buttons[1].window ? WINDOWLESS : 0);
		break;
	case CHECK:
	case CHECK_DISABLED:
	case CHECK_RIGHT:
	case CHECK_AX:
	case CHECK_MENU:
		checking = instruction.kind;
		checktime = NSProcessInfo.processInfo.systemUptime;
		break;
	case DISABLE:
		buttons[0].enabled = NO;
		buttons[1].enabled = NO;
		reply(DISABLE, 0);
		break;
	case RIGHT:
		for (i = 0; i < 2; i++) {
			buttons[i].enabled = YES;
			[buttons[i] sendActionOn:NSEventMaskRightMouseUp];
		}
		reply(RIGHT, 0);
		break;
	case ACCESSIBLE:
		for (i = 0; i < 2; i++)
			[buttons[i] sendActionOn:NSEventMaskLeftMouseUp];
		reply(ACCESSIBLE, 0);
		break;
	case MENU:
		items[1].menu = [NSMenu new];
		[items[1].menu addItemWithTitle:@"Fixture action" action:NULL
		    keyEquivalent:@""];
		items[1].menu.delegate = action;
		reply(MENU, 0);
		break;
	case DISCONNECTED:
		require(strstr(runtime("remote-layout", "[]"),
		    "control capability") != NULL,
		    "dead capability cannot reactivate legacy layout");
		reply(DISCONNECTED, !buttons[0].window && !buttons[1].window ?
		    WINDOWLESS : 0);
		break;
	case RESTORE:
		require(!strncmp(runtime("restore", ""), "PASS:", 5),
		    "runtime restoration");
		flags = items[0].button == buttons[0] &&
		    buttons[0].window &&
		    object_getIvar(items[0], windowfield) ==
		    buttons[0].window &&
		    items[1].button == buttons[1] && buttons[1].window &&
		    object_getIvar(items[1], windowfield) ==
		    buttons[1].window ?
		    RESTORED : 0;
		reply(RESTORE, flags);
		break;
	case FINISH:
		[NSStatusBar.systemStatusBar removeStatusItem:items[0]];
		[NSStatusBar.systemStatusBar removeStatusItem:items[1]];
		[NSFileManager.defaultManager removeItemAtPath:directory
		    error:nil];
		reply(FINISH, 0);
		exit(0);
	default:
		require(0, "owner instruction kind");
	}
}

static int
runowner(int argc, char **argv)
{
	NSStatusItem *warm;
	NSBitmapImageRep *bitmap;
	NSDistributedNotificationCenter *center;
	id observer;
	void *library;
	IOSurfaceRef prepared;
	NSWindow *native;
	int flags, result;
	const char *config;

	require(argc == 5, "owner arguments");
	inputfd = atoi(argv[2]);outputfd = atoi(argv[3]);
	config = getenv("MAK4_TEST_STATUS_CONFIG");
	require(config != NULL, "fixture configuration path");
	directory = @(config);
	atexit(cleanup);
	[NSApplication sharedApplication];
	[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
	[NSApp finishLaunching];
	(void)NSWorkspace.sharedWorkspace.runningApplications;
	center = NSDistributedNotificationCenter.defaultCenter;
	observer = [center addObserverForName:@"org.mak4.fixture.warm"
	    object:nil queue:nil usingBlock:^(NSNotification *note){
		(void)note;
	}];
	[center removeObserver:observer];
	warm = [NSStatusBar.systemStatusBar statusItemWithLength:80];
	warm.button.title = @"Direct";
	bitmap = [warm.button bitmapImageRepForCachingDisplayInRect:
	    warm.button.bounds];
	[warm.button cacheDisplayInRect:warm.button.bounds
	    toBitmapImageRep:bitmap];
	[NSStatusBar.systemStatusBar removeStatusItem:warm];
	prepared = mak4_status_pixels_create(1, 1);
	require(prepared != NULL, "pre-sandbox graphics services");
	CFRelease(prepared);
	require([NSFileManager.defaultManager createDirectoryAtPath:directory
	    withIntermediateDirectories:YES attributes:nil error:nil],
	    "fixture configuration directory");
	require([encode(@{@"location":@"top", @"thickness":@48,
	    @"integrated":@YES, @"customViews":@YES})
	    writeToFile:[directory stringByAppendingPathComponent:@"bar.json"]
	    atomically:YES encoding:NSUTF8StringEncoding error:nil],
	    "fixture configuration");
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	result = sandbox_init("(version 1)(allow default)"
	    "(deny mach-lookup)(deny mach-register)", 0, NULL);
#pragma clang diagnostic pop
	require(!result, "owner sandbox");
	require(!mak4_status_pixels_available(service), "host lookup denied");
	library = dlopen(argv[4], RTLD_NOW | RTLD_LOCAL);
	require(library != NULL, "runtime load after sandbox");
	runtime = (Call)dlsym(library, "mak4_menubar_status_call");
	require(runtime != NULL, "runtime entry");
	require(!strncmp(runtime("set", directory.UTF8String), "PASS:", 5),
	    "unbound configuration");
	@autoreleasepool {
		action = [TransportAction new];
		items[0] = [NSStatusBar.systemStatusBar
		    statusItemWithLength:80];
		buttons[0] = items[0].button;
		buttons[0].title = @"Fallback";
		buttons[0].accessibilityLabel = @"Fallback";
		buttons[0].target = action;
		buttons[0].action = @selector(press:);
		windowfield = class_getInstanceVariable(NSStatusItem.class,
		    "_fWindow");
		require(windowfield != NULL, "admitted status window field");
		native = object_getIvar(items[0], windowfield);
		require(native && buttons[0].window, "unbound native window");
		retiredwindow = native;
		retirednumber = native.windowNumber;
		native = nil;
	}
	flags = fcntl(inputfd, F_GETFL);
	require(flags >= 0 && !fcntl(inputfd, F_SETFL, flags | O_NONBLOCK),
	    "owner instruction polling");
	reply(READY, NATIVE);
	[NSRunLoop.mainRunLoop addTimer:[NSTimer timerWithTimeInterval:0.005
	    repeats:YES block:^(NSTimer *timer){
		(void)timer;
		@autoreleasepool { tick(); }
	}]
	    forMode:NSRunLoopCommonModes];
	[NSApp run];
	return 0;
}

static struct reply
instruct(unsigned kind, mach_port_t port)
{
	struct instruction instruction = {kind, port};
	struct reply response;

	transfer(outputfd, &instruction, sizeof(instruction), 1);
	transfer(inputfd, &response, sizeof(response), 0);
	require(response.kind == kind, "owner reply order");
	return response;
}

static void
sendinput(NSEventType down, NSEventType up)
{
	NSString *message;
	unsigned i;

	for (i = 0; i < 2; i++) {
		message = [NSString stringWithFormat:
		    @"%llu %lu 10 24 1 0", identities[i], (unsigned long)down];
		require(mak4_status_host_command(host, ownername,
		    "remote-input", message.UTF8String) == 1, "press");
		message = [NSString stringWithFormat:
		    @"%llu %lu 10 24 1.1 0", identities[i], (unsigned long)up];
		require(mak4_status_host_command(host, ownername,
		    "remote-input", message.UTF8String) == 1, "up");
	}
}

static void
sendax(void)
{
	NSString *identity;
	unsigned i;

	for (i = 0; i < 2; i++) {
		identity = @(identities[i]).stringValue;
		require(mak4_status_host_command(host, ownername,
		    "remote-ax", identity.UTF8String) == 1,
		    "accessibility delivery");
	}
}

static void
checkactions(void)
{
	dispatch_async(commands, ^{
		struct reply response;
		int status;
		pid_t waited;
		__block mach_port_t retiredhost;
		mach_port_type_t type;
		dispatch_semaphore_t retired = dispatch_semaphore_create(0);

		response = instruct(CHECK, MACH_PORT_NULL);
		require(response.presses[0] == 1 && response.presses[1] == 1 &&
		    response.flags == (WINDOWLESS | NO_SOURCE),
		    "AppKit actions and windowless rendering");
		instruct(DISABLE, MACH_PORT_NULL);
		dispatch_sync(dispatch_get_main_queue(), ^{
			sendinput(NSEventTypeLeftMouseDown,
			    NSEventTypeLeftMouseUp);
		});
		response = instruct(CHECK_DISABLED, MACH_PORT_NULL);
		require(response.presses[0] == 1 && response.presses[1] == 1,
		    "disabled controls rejected pointer actions");
		dispatch_sync(dispatch_get_main_queue(), ^{sendax();});
		response = instruct(CHECK_DISABLED, MACH_PORT_NULL);
		require(response.presses[0] == 1 && response.presses[1] == 1,
		    "disabled controls rejected AX actions");
		instruct(RIGHT, MACH_PORT_NULL);
		dispatch_sync(dispatch_get_main_queue(), ^{
			sendinput(NSEventTypeLeftMouseDown,
			    NSEventTypeLeftMouseUp);
		});
		response = instruct(CHECK_DISABLED, MACH_PORT_NULL);
		require(response.presses[0] == 1 && response.presses[1] == 1,
		    "right-click mask rejected left clicks");
		dispatch_sync(dispatch_get_main_queue(), ^{
			sendinput(NSEventTypeRightMouseDown,
			    NSEventTypeRightMouseUp);
		});
		response = instruct(CHECK_RIGHT, MACH_PORT_NULL);
		require(response.presses[0] == 2 && response.presses[1] == 2,
		    "right-click action masks");
		instruct(ACCESSIBLE, MACH_PORT_NULL);
		dispatch_sync(dispatch_get_main_queue(), ^{sendax();});
		response = instruct(CHECK_AX, MACH_PORT_NULL);
		require(response.presses[0] == 3 && response.presses[1] == 3 &&
		    response.flags == (WINDOWLESS | NO_SOURCE),
		    "accessibility action without source windows");
		instruct(MENU, MACH_PORT_NULL);
		dispatch_sync(dispatch_get_main_queue(), ^{
			NSString *identity = @(identities[1]).stringValue;

			require(mak4_status_host_command(host, ownername,
			    "remote-ax", identity.UTF8String)
			    == 1, "menu accessibility delivery");
		});
		response = instruct(CHECK_MENU, MACH_PORT_NULL);
		require(response.presses[0] == 3 && response.presses[1] == 3 &&
		    (response.flags & WINDOWLESS),
		    "menu opens and cancels without invoking button action");
		dispatch_sync(dispatch_get_main_queue(), ^{
			withdrawing = 1;
			dispatch_source_cancel(pixelsource);
			pixelsource = nil;
			require(bootstrap_look_up(bootstrap_port, service,
			    &retiredhost) == KERN_SUCCESS, "retain old host");
			mak4_status_host_stop(host);
			host = NULL;
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW,
			    20 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
				dispatch_semaphore_signal(retired);
			});
		});
		require(!dispatch_semaphore_wait(retired,
		    dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)) &&
		    mach_port_type(mach_task_self(), retiredhost, &type) ==
		    KERN_SUCCESS && (type & MACH_PORT_TYPE_DEAD_NAME),
		    "host control receiver retired");
		require(pixels == MACH_PORT_NULL, "pixel receiver retired");
		mach_port_deallocate(mach_task_self(), retiredhost);
		response = instruct(DISCONNECTED, MACH_PORT_NULL);
		require(response.flags == WINDOWLESS,
		    "disconnection preserves windowless items");
		response = instruct(RESTORE, MACH_PORT_NULL);
		require(response.flags == RESTORED, "native buttons restored");
		instruct(FINISH, MACH_PORT_NULL);
		do {
			waited = waitpid(child, &status, 0);
		} while (waited < 0 && errno == EINTR);
		require(waited == child && WIFEXITED(status) &&
		    !WEXITSTATUS(status),
		    "owner clean exit");
		dispatch_async(dispatch_get_main_queue(), ^{
			mak4_status_host_stop(host);
			puts("PASS: AppKit fallback, pixels, action masks, "
			    "AX/menu "
			    "and native restoration in a sandbox");
			exit(0);
		});
	});
}

static void
parentmetadata(pid_t pid, const char *verb, const char *argument)
{
	@autoreleasepool {
		NSArray *surfaces;
		NSMutableArray *layout;
		NSString *geometry;
		unsigned i;
		int reported;
		double width;

		require(pid == child, "authenticated app metadata");
		if (withdrawing)
			return;
		if (!strcmp(verb, "status")) {
			require(sscanf(argument, "%d %lf", &reported,
			    &width) == 2 &&
			    reported == pid, "owner width payload");
			if (width < 0)
				return;
			geometry = [NSString stringWithFormat:
			    @"%d 0 0 48 1 0 0", pid];
			require(mak4_status_host_command_pid(host, pid,
			    "remote-status-layout", geometry.UTF8String) == 1,
			    "initial layout before metadata");
			return;
		}
		if (strcmp(verb, "tray") || placed)
			return;
		surfaces = [NSJSONSerialization JSONObjectWithData:
		    [@(argument) dataUsingEncoding:NSUTF8StringEncoding]
		    options:0 error:nil][@"surfaces"];
		if (surfaces.count != 2)
			return;
		layout = [NSMutableArray new];
		for (NSDictionary *item in surfaces) {
			require([item[@"raster"] boolValue] &&
			    !item[@"context"],
			    "windowless raster metadata");
			require([item[@"axLabel"] isEqual:@"Fallback"] ||
			    [item[@"axLabel"] isEqual:@"Direct"], "label");
			i = [item[@"axLabel"] isEqual:@"Direct"];
			identities[i] =
			    [item[@"window"] unsignedLongLongValue];
			[layout addObject:@{
				@"window":item[@"window"],
				@"frame":NSStringFromRect(NSMakeRect(
				    1000 + i * 80,
				    800, 80, 48)),
				@"cell":NSStringFromSize(NSMakeSize(80, 48)),
				@"scale":@1, @"visible":@YES
			}];
		}
		require(identities[0] && identities[1] > UINT32_MAX &&
		    identities[0] != identities[1], "distinct identities");
		placed = 1;
		require(mak4_status_host_command(host, ownername,
		    "remote-layout",
		    encode(layout).UTF8String) == 1, "direct cell layout");
	}
}

static void
checkpaint(IOSurfaceRef surface)
{
	const unsigned char *pixels;
	size_t x, y, stride;
	int painted = 0;

	require(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) ==
	    kIOReturnSuccess, "read rendered frame");
	pixels = IOSurfaceGetBaseAddress(surface);
	stride = IOSurfaceGetBytesPerRow(surface);
	for (y = 0; y < 48 && !painted; y++)
		for (x = 0; x < 80; x++)
			if (pixels[y * stride + x * 4 + 3]) {
				painted = 1;
				break;
			}
	require(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) ==
	    kIOReturnSuccess && painted, "AppKit rendered nonempty pixels");
}

static void
parentpixels(void)
{
	@autoreleasepool {
		pid_t pid;
		uint64_t identity;
		IOSurfaceRef surface;
		mach_port_t control;
		kern_return_t result;
		unsigned i;

		result = mak4_status_receive_pixels(pixels, 0, &pid,
		    &identity, &surface, &control);
		if (result == MACH_RCV_TIMED_OUT)
			return;
		require(result == KERN_SUCCESS && pid == child &&
		    mak4_status_host_accepts(host, pid, control),
		    "authenticated AppKit frame");
		mach_port_deallocate(mach_task_self(), control);
		require(IOSurfaceGetWidth(surface) == 80 &&
		    IOSurfaceGetHeight(surface) == 48, "rendered cell size");
		checkpaint(surface);
		CFRelease(surface);
		for (i = 0; i < 2; i++)
			if (identity == identities[i])
				seen |= 1 << i;
		if (seen != 3 || clicked)
			return;
		clicked = 1;
		sendinput(NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp);
		checkactions();
	}
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		int tochild[2], fromchild[2];
		char readarg[24], writearg[24], channel[64];
		char *args[6];
		struct reply response;
		posix_spawn_file_actions_t actions;

		require(argc == 2 ||
		    (argc == 5 && !strcmp(argv[1], "--owner")),
		    "usage: status-transport-app DYLIB");
		if (argc == 5) {
			snprintf(service, sizeof(service),
			    "org.mak4.panel.status-control.%s",
			    getenv("MAK4_PANEL_CHANNEL"));
			return runowner(argc, argv);
		}
		snprintf(channel, sizeof(channel), "transport-app-%d",
		    getpid());
		require(!setenv("MAK4_PANEL_CHANNEL", channel, 1), "channel");
		directory = [NSTemporaryDirectory()
		    stringByAppendingPathComponent:
		    NSUUID.UUID.UUIDString];
		require(!setenv("MAK4_TEST_STATUS_CONFIG",
		    directory.UTF8String,
		    1), "configuration environment");
		atexit(cleanup);
		snprintf(service, sizeof(service),
		    "org.mak4.panel.status-control.%s", channel);
		require(mach_port_allocate(mach_task_self(),
		    MACH_PORT_RIGHT_RECEIVE,
		    &pixels) == KERN_SUCCESS, "pixel receiver");
		host = mak4_status_host_start(service, pixels,
		    ^(pid_t pid, const char *name){
			require(pid == child, "authenticated app owner");
			snprintf(ownername, sizeof(ownername), "%s", name);
		}, ^(pid_t pid, const char *verb, const char *argument){
			parentmetadata(pid, verb, argument);
		});
		require(host != NULL, "app host endpoint");
		require(!pipe(tochild) && !pipe(fromchild), "fixture pipes");
		snprintf(readarg, sizeof(readarg), "%d", tochild[0]);
		snprintf(writearg, sizeof(writearg), "%d", fromchild[1]);
		args[0] = argv[0];args[1] = "--owner";args[2] = readarg;
		args[3] = writearg;args[4] = argv[1];args[5] = NULL;
		posix_spawn_file_actions_init(&actions);
		posix_spawn_file_actions_addclose(&actions, tochild[1]);
		posix_spawn_file_actions_addclose(&actions, fromchild[0]);
		require(!posix_spawn(&child, argv[0], &actions, NULL, args,
		    environ),
		    "spawn AppKit owner");
		posix_spawn_file_actions_destroy(&actions);
		close(tochild[0]);close(fromchild[1]);
		inputfd = fromchild[0];outputfd = tochild[1];
		transfer(inputfd, &response, sizeof(response), 0);
		require(response.kind == READY && response.flags == NATIVE,
		    "native fallback before binding");
		commands = dispatch_queue_create("org.mak4.fixture.commands",
		    NULL);
		pixelsource = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV,
		    pixels, 0, dispatch_get_main_queue());
		dispatch_source_set_event_handler(pixelsource, ^{parentpixels();});
		dispatch_source_set_cancel_handler(pixelsource, ^{
			mak4_status_pixels_close(pixels);
			pixels = MACH_PORT_NULL;
		});
		dispatch_resume(pixelsource);
		dispatch_async(commands, ^{
			kern_return_t result;

			result = mak4_status_offer(child, service,
			    ^int(mach_port_t port, task_t task, int *owned){
				struct reply response;

				(void)owned;
				(void)task;
				response = instruct(BIND, port);

				return response.flags == WINDOWLESS;
			});
			require(result == KERN_SUCCESS, "AppKit offer");
		});
		dispatch_after(
		    dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_SEC),
		    dispatch_get_main_queue(), ^{
			require(0, "fixture deadline");
		});
		dispatch_main();
	}
}
