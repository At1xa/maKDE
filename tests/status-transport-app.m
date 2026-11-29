#define TEST_APPKIT
#define TEST_MACH
#include "helpers.h"
#undef CHECK
#include <dlfcn.h>
#include <objc/runtime.h>
#include <poll.h>
#include <sandbox.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>

#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-transport.h"
#include "../src/menubar/status-offer.h"

enum {
	READY, BIND, CHECK, DISABLE, CHECK_DISABLED, RIGHT, CHECK_RIGHT,
	ACCESSIBLE, CHECK_AX, MENU, CHECK_MENU, DISCONNECTED, RESTORE, FINISH
};
enum { NATIVE = 1, WINDOWLESS = 2, NO_SOURCE = 4, RESTORED = 8 };

struct instruction { unsigned kind; mach_port_t port; };
struct reply { unsigned kind, flags, presses[2]; long long window; };
typedef const char *(*Call)(const char *, const char *);
extern char **environ;

static pid_t child, ctrlchild;
static int inputfd, outputfd, checking, placed, clicked, withdrawing;
static Call runtime;
static NSStatusItem *items[2];
static NSButton *buttons[2];
static NSSet *windows;
static NSString *directory, *ctrldir;
static const char *selfpath, *dylibpath;
static Ivar windowfield;
static __weak NSWindow *retiredwindow;
static NSInteger retirednumber;
static double checktime;
static struct mak4_status_host *host;
static dispatch_queue_t commands;
static mach_port_t pixels;
static dispatch_source_t pixelsource;
static char service[128], ownername[256];
static uint64_t identities[2];
static unsigned seen;

static void cleanup(void) {
	if (directory) test_rmtree(directory.UTF8String);
	if (ctrldir) test_rmtree(ctrldir.UTF8String);
}

static void require(int value, const char *message) {
	if (value) return;
	fprintf(stderr, "status-transport-app: %s\n", message);
	if (child > 0 && waitpid(child, NULL, WNOHANG) == 0) {
		kill(child, SIGKILL);
		while (waitpid(child, NULL, 0) < 0 && errno == EINTR) ;
	}
	if (ctrlchild > 0 && waitpid(ctrlchild, NULL, WNOHANG) == 0) {
		kill(ctrlchild, SIGKILL);
		while (waitpid(ctrlchild, NULL, 0) < 0 && errno == EINTR) ;
	}
	exit(1);
}

static void transfer(int fd, void *bytes, size_t size, int writing) {
	struct pollfd event = {fd, writing ? POLLOUT : POLLIN, 0};
	while (size) {
		int ready; ssize_t count;
		do { ready = poll(&event, 1, 10000); } while (ready < 0 && errno == EINTR);
		require(ready > 0, "fixture pipe deadline");
		count = writing ? write(fd, bytes, size) : read(fd, bytes, size);
		if (count < 0 && errno == EINTR) continue;
		require(count > 0, "fixture pipe delivery");
		bytes = (char *)bytes + count; size -= count;
	}
}

@interface TransportAction : NSObject <NSMenuDelegate>
@property unsigned first, second, opened, closed;
@property(nonatomic, strong) NSEvent *activationEvent;
- (void)press:(NSButton *)button;
@end
@implementation TransportAction
- (void)menuWillOpen:(NSMenu *)menu {
	++_opened;
	[NSRunLoop.mainRunLoop addTimer:[NSTimer timerWithTimeInterval:.05 repeats:NO block:^(NSTimer *timer) {
		(void)timer; [menu cancelTrackingWithoutAnimation];
	}] forMode:NSRunLoopCommonModes];
}
- (void)menuDidClose:(NSMenu *)menu { (void)menu; ++_closed; }
- (void)press:(NSButton *)button {
	NSEventType t = NSApp.currentEvent ? NSApp.currentEvent.type : 0;
	require(t == NSEventTypeLeftMouseDown || t == NSEventTypeLeftMouseUp || t == NSEventTypeRightMouseUp,
	    "status action has activation event context");
	self.activationEvent = NSApp.currentEvent;
	if (button == buttons[0]) ++_first;
	else if (button == buttons[1]) ++_second;
	else require(0, "action sender identity");
}
@end

static TransportAction *action;
static void reply(unsigned kind, unsigned flags) {
	struct reply response = {kind, flags, {action.first, action.second}, (long long)retirednumber};
	transfer(outputfd, &response, sizeof(response), 1);
}
static void checkretirement(void) {
	require(!retiredwindow && !object_getIvar(items[0], windowfield) && !buttons[0].window,
	    "pre-existing native window destroyed");
}
static unsigned windowless_flags(int idx) { return !object_getIvar(items[idx], windowfield) && !buttons[idx].window ? WINDOWLESS : 0; }

static void tick(void) {
	struct instruction instruction;
	ssize_t count; unsigned flags, expected, i;
	expected = checking == CHECK_RIGHT ? 2 : checking == CHECK_AX || checking == CHECK_MENU ? 3 : 1;
	if (checking && action.first == expected && action.second == expected &&
	    (checking != CHECK_MENU || (action.opened == 1 && action.closed == 1)) &&
	    (checking != CHECK_DISABLED || NSProcessInfo.processInfo.systemUptime - checktime >= .1)) {
		unsigned kind = checking;
		checkretirement();
		if (kind == CHECK_AX) require(NSApp.currentEvent != action.activationEvent, "accessibility activation restored prior event");
		checking = 0; flags = windowless_flags(1);
		if ([[NSSet setWithArray:NSApp.windows] isSubsetOfSet:windows]) flags |= NO_SOURCE;
		reply(kind, flags);
	}
	count = read(inputfd, &instruction, sizeof(instruction));
	if (count < 0 && (errno == EAGAIN || errno == EINTR)) return;
	require(count == sizeof(instruction), "complete owner instruction");
	switch (instruction.kind) {
	case BIND:
		require(!strncmp(runtime("remote-capability", [NSString stringWithFormat:@"%u", instruction.port].UTF8String), "PASS:", 5) &&
		    !strncmp(runtime("set", directory.UTF8String), "PASS:", 5), "runtime capability handshake and config");
		{
			NSMutableSet *baseline = [NSMutableSet setWithArray:NSApp.windows];
			if (retiredwindow) [baseline removeObject:retiredwindow];
			windows = [baseline copy];
		}
		items[1] = [NSStatusBar.systemStatusBar statusItemWithLength:80];
		buttons[1] = items[1].button; buttons[1].title = buttons[1].accessibilityLabel = @"Direct";
		buttons[1].target = action; buttons[1].action = @selector(press:);
		require(strstr(runtime("remote-layout", "[]"), "control capability") != NULL, "legacy layout rejected");
		reply(BIND, windowless_flags(1));
		break;
	case CHECK: case CHECK_DISABLED: case CHECK_RIGHT: case CHECK_AX: case CHECK_MENU:
		checking = instruction.kind; checktime = NSProcessInfo.processInfo.systemUptime; break;
	case DISABLE: buttons[0].enabled = buttons[1].enabled = NO; reply(DISABLE, 0); break;
	case RIGHT: for (i = 0; i < 2; i++) { buttons[i].enabled = YES; [buttons[i] sendActionOn:NSEventMaskRightMouseUp]; } reply(RIGHT, 0); break;
	case ACCESSIBLE: for (i = 0; i < 2; i++) [buttons[i] sendActionOn:NSEventMaskLeftMouseUp]; reply(ACCESSIBLE, 0); break;
	case MENU:
		items[1].menu = [NSMenu new];
		[items[1].menu addItemWithTitle:@"Fixture action" action:NULL keyEquivalent:@""];
		items[1].menu.delegate = action; reply(MENU, 0); break;
	case DISCONNECTED:
		require(strstr(runtime("remote-layout", "[]"), "control capability") != NULL, "dead capability cannot reactivate legacy layout");
		reply(DISCONNECTED, !buttons[0].window && !buttons[1].window ? WINDOWLESS : 0); break;
	case RESTORE:
		require(!strncmp(runtime("restore", ""), "PASS:", 5), "runtime restoration");
		flags = items[0].button == buttons[0] && buttons[0].window && object_getIvar(items[0], windowfield) == buttons[0].window &&
		    items[1].button == buttons[1] && buttons[1].window && object_getIvar(items[1], windowfield) == buttons[1].window ? RESTORED : 0;
		reply(RESTORE, flags); break;
	case FINISH:
		[NSStatusBar.systemStatusBar removeStatusItem:items[0]];
		[NSStatusBar.systemStatusBar removeStatusItem:items[1]];
		cleanup(); reply(FINISH, 0); exit(0);
	default: require(0, "owner instruction kind");
	}
}

static int runowner(int argc, char **argv) {
	NSStatusItem *warm; NSBitmapImageRep *bitmap; NSDistributedNotificationCenter *center;
	id observer; void *library; IOSurfaceRef prepared; NSWindow *native; int flags, result; const char *config;

	require(argc == 5, "owner arguments");
	inputfd = atoi(argv[2]); outputfd = atoi(argv[3]);
	config = getenv("MAK4_TEST_STATUS_CONFIG"); require(config != NULL, "fixture configuration path");
	directory = @(config); atexit(cleanup); test_app_init(1);
	(void)NSWorkspace.sharedWorkspace.runningApplications;
	center = NSDistributedNotificationCenter.defaultCenter;
	observer = [center addObserverForName:@"org.mak4.fixture.warm" object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; }];
	[center removeObserver:observer];
	warm = [NSStatusBar.systemStatusBar statusItemWithLength:80]; warm.button.title = @"Direct";
	bitmap = [warm.button bitmapImageRepForCachingDisplayInRect:warm.button.bounds];
	[warm.button cacheDisplayInRect:warm.button.bounds toBitmapImageRep:bitmap];
	[NSStatusBar.systemStatusBar removeStatusItem:warm];
	prepared = mak4_status_pixels_create(1, 1); require(prepared != NULL, "pre-sandbox graphics services"); CFRelease(prepared);
	test_mkdir_p(directory.UTF8String);
	test_write_bar_json(directory, @{@"location":@"top", @"thickness":@48, @"integrated":@YES, @"customViews":@YES});
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	result = sandbox_init("(version 1)(allow default)(deny mach-lookup)(deny mach-register)", 0, NULL);
#pragma clang diagnostic pop
	require(!result && !mak4_status_pixels_available(service), "owner sandbox");
	library = dlopen(argv[4], RTLD_NOW | RTLD_LOCAL); require(library != NULL, "runtime load after sandbox");
	runtime = (Call)dlsym(library, "mak4_menubar_status_call");
	require(runtime != NULL && !strncmp(runtime("set", directory.UTF8String), "PASS:", 5), "unbound configuration");
	@autoreleasepool {
		action = [TransportAction new];
		items[0] = [NSStatusBar.systemStatusBar statusItemWithLength:80];
		buttons[0] = items[0].button; buttons[0].title = buttons[0].accessibilityLabel = @"Fallback";
		buttons[0].target = action; buttons[0].action = @selector(press:);
		windowfield = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
		require(windowfield != NULL, "admitted status window field");
		native = object_getIvar(items[0], windowfield); require(native && buttons[0].window, "unbound native window");
		retiredwindow = native; retirednumber = native.windowNumber; native = nil;
	}
	flags = fcntl(inputfd, F_GETFL);
	require(flags >= 0 && !fcntl(inputfd, F_SETFL, flags | O_NONBLOCK), "owner instruction polling");
	reply(READY, NATIVE);
	[NSRunLoop.mainRunLoop addTimer:[NSTimer timerWithTimeInterval:0.005 repeats:YES block:^(NSTimer *timer) {
		(void)timer; @autoreleasepool { tick(); }
	}] forMode:NSRunLoopCommonModes];
	[NSApp run];
	return 0;
}

static struct reply instruct(unsigned kind, mach_port_t port) {
	struct instruction instruction = {kind, port}; struct reply response;
	transfer(outputfd, &instruction, sizeof(instruction), 1);
	transfer(inputfd, &response, sizeof(response), 0);
	require(response.kind == kind, "owner reply order");
	return response;
}
static void sendinput(NSEventType down, NSEventType up) {
	for (unsigned i = 0; i < 2; i++) {
		NSString *m1 = [NSString stringWithFormat:@"%llu %lu 10 24 1 0", identities[i], (unsigned long)down];
		NSString *m2 = [NSString stringWithFormat:@"%llu %lu 10 24 1.1 0", identities[i], (unsigned long)up];
		require(mak4_status_host_command(host, ownername, "remote-input", m1.UTF8String) == 1 &&
		    mak4_status_host_command(host, ownername, "remote-input", m2.UTF8String) == 1, "input");
	}
}
static void sendax(void) {
	for (unsigned i = 0; i < 2; i++)
		require(mak4_status_host_command(host, ownername, "remote-ax", @(identities[i]).stringValue.UTF8String) == 1, "accessibility delivery");
}
static struct reply run_step(unsigned prep, unsigned check_kind, void (^main_work)(void)) {
	if (prep) instruct(prep, MACH_PORT_NULL);
	if (main_work) dispatch_sync(dispatch_get_main_queue(), main_work);
	return instruct(check_kind, MACH_PORT_NULL);
}

static int runcontrollerowner(int readyfd) {
	NSStatusItem *item;
	char ready = 1;

	test_app_init(1);
	item = [NSStatusBar.systemStatusBar statusItemWithLength:60];
	item.button.title = @"Ctrl";
	item.visible = YES;
	require(write(readyfd, &ready, 1) == 1 && close(readyfd) == 0, "controller owner ready");
	[NSApp run];
	return 0;
}

static NSString *runmenubarstatus(NSString *statusbin, NSString *root, NSDictionary *env,
    NSString *verb, pid_t target) {
	NSTask *task = [NSTask new];
	NSPipe *pipe = [NSPipe pipe];
	NSData *out;

	task.executableURL = [NSURL fileURLWithPath:statusbin];
	task.arguments = @[root, verb, @"--pid", @(target).stringValue];
	task.environment = env;
	task.standardInput = NSFileHandle.fileHandleWithNullDevice;
	task.standardOutput = pipe;
	task.standardError = pipe;
	require([task launchAndReturnError:nil], "launch menubar-status");
	out = [pipe.fileHandleForReading readDataToEndOfFile];
	[task waitUntilExit];
	NSString *text = [[NSString alloc] initWithData:out encoding:NSUTF8StringEncoding] ?: @"";
	if (task.terminationStatus != 0)
		fprintf(stderr, "menubar-status %s failed (%d): %s\n", verb.UTF8String,
		    task.terminationStatus, text.UTF8String);
	require(task.terminationStatus == 0, "menubar-status controller command");
	return text;
}

static void checkcontroller(void) {
	NSString *buildDir = [[@(dylibpath) stringByStandardizingPath] stringByDeletingLastPathComponent];
	NSString *root = [buildDir stringByDeletingLastPathComponent];
	NSString *statusbin = [buildDir stringByAppendingPathComponent:@"menubar-status"];
	NSString *ctrltmp, *ctrlcfg, *ctrlchannel, *ctrlservice, *ctrlpixservice, *out;
	NSMutableDictionary *env;
	int readyPipe[2];
	char readyByte = 0;
	char readyArg[24];
	char *args[4];
	posix_spawn_file_actions_t actions;
	char *const *childEnv;
	NSMutableArray *envList = [NSMutableArray new];
	__block unsigned ctrlbindings = 0;
	__block mach_port_t ctrlpixels = MACH_PORT_NULL;
	__block struct mak4_status_host *ctrlhost = NULL;

	if (!root.length) root = NSFileManager.defaultManager.currentDirectoryPath;
	require([NSFileManager.defaultManager isExecutableFileAtPath:statusbin], "menubar-status executable present");
	ctrldir = test_mkdtemp_ns();
	ctrltmp = [ctrldir stringByAppendingPathComponent:@"tmp"];
	test_mkdir_p(ctrltmp.UTF8String);
	ctrlcfg = [ctrldir stringByAppendingPathComponent:@"cfg.json"];
	test_write_textf(ctrldir.UTF8String, "cfg.json",
	    "{\"location\":\"top\",\"thickness\":48,\"integrated\":true,\"customViews\":true,\"panelAssets\":false}");
	ctrlchannel = [NSString stringWithFormat:@"ctrl-audit-%d", getpid()];
	ctrlservice = [@"org.mak4.panel.status-control." stringByAppendingString:ctrlchannel];
	ctrlpixservice = [@"org.mak4.panel.status-pixels." stringByAppendingString:ctrlchannel];
	env = [NSProcessInfo.processInfo.environment mutableCopy];
	env[@"TMPDIR"] = [ctrltmp stringByAppendingString:@"/"];
	env[@"MAK4_PANEL_CHANNEL"] = ctrlchannel;
	env[@"MAK4_MENU_CONFIG"] = ctrlcfg;
	for (NSString *k in env)
		[envList addObject:[NSString stringWithFormat:@"%@=%@", k, env[k]]];
	char **envp = calloc(envList.count + 1, sizeof(*envp));
	require(envp != NULL, "controller environment");
	for (NSUInteger i = 0; i < envList.count; i++) envp[i] = (char *)[envList[i] UTF8String];
	childEnv = envp;

	require(!pipe(readyPipe), "controller owner pipe");
	snprintf(readyArg, sizeof(readyArg), "%d", readyPipe[1]);
	args[0] = (char *)selfpath; args[1] = "--controller-owner"; args[2] = readyArg; args[3] = NULL;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_addclose(&actions, readyPipe[0]);
	require(!posix_spawn(&ctrlchild, selfpath, &actions, NULL, args, childEnv), "spawn controller owner");
	posix_spawn_file_actions_destroy(&actions);
	free(envp);
	close(readyPipe[1]);
	transfer(readyPipe[0], &readyByte, 1, 0);
	close(readyPipe[0]);

	dispatch_sync(dispatch_get_main_queue(), ^{
		require(mak4_status_pixels_listen(ctrlpixservice.UTF8String, &ctrlpixels) == KERN_SUCCESS,
		    "controller pixel service");
		ctrlhost = mak4_status_host_start(ctrlservice.UTF8String, ctrlpixels,
		    ^(pid_t pid, const char *name) {
			(void)name;
			if (pid == ctrlchild) ++ctrlbindings;
		}, ^(pid_t pid, const char *verb, const char *argument) {
			(void)pid; (void)verb; (void)argument;
		});
		require(ctrlhost != NULL, "controller host #1");
	});

	out = runmenubarstatus(statusbin, root, env, @"on", ctrlchild);
	dispatch_sync(dispatch_get_main_queue(), ^{});
	require([out containsString:@"PASS:"] && [out containsString:@"directTransport=1,"] && ctrlbindings == 1,
	    "initial menubar-status on binds controller once");

	out = runmenubarstatus(statusbin, root, env, @"on", ctrlchild);
	dispatch_sync(dispatch_get_main_queue(), ^{});
	require([out containsString:@"PASS:"] && [out containsString:@"directTransport=1,"] && ctrlbindings == 1,
	    "repeat menubar-status on skips re-offering live capability");

	__block mach_port_t oldhost = MACH_PORT_NULL;
	dispatch_sync(dispatch_get_main_queue(), ^{
		require(bootstrap_look_up(bootstrap_port, ctrlservice.UTF8String, &oldhost) == KERN_SUCCESS,
		    "retain old controller host");
		mak4_status_host_stop(ctrlhost);
		ctrlhost = NULL;
	});
	{
		NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:2.0];
		mach_port_type_t type = 0;
		while (deadline.timeIntervalSinceNow > 0) {
			if (mach_port_type(mach_task_self(), oldhost, &type) == KERN_SUCCESS &&
			    (type & MACH_PORT_TYPE_DEAD_NAME))
				break;
			usleep(5000);
		}
		require((type & MACH_PORT_TYPE_DEAD_NAME) != 0, "old controller host port died");
		mach_port_deallocate(mach_task_self(), oldhost);
	}
	dispatch_sync(dispatch_get_main_queue(), ^{
		ctrlhost = mak4_status_host_start(ctrlservice.UTF8String, ctrlpixels,
		    ^(pid_t pid, const char *name) {
			(void)name;
			if (pid == ctrlchild) ++ctrlbindings;
		}, ^(pid_t pid, const char *verb, const char *argument) {
			(void)pid; (void)verb; (void)argument;
		});
		require(ctrlhost != NULL, "controller host #2");
	});

	out = runmenubarstatus(statusbin, root, env, @"on", ctrlchild);
	dispatch_sync(dispatch_get_main_queue(), ^{});
	require([out containsString:@"PASS:"] && [out containsString:@"directTransport=1,"] && ctrlbindings == 2,
	    "menubar-status on re-offers capability after host restart");

	out = runmenubarstatus(statusbin, root, env, @"on", ctrlchild);
	dispatch_sync(dispatch_get_main_queue(), ^{});
	require([out containsString:@"PASS:"] && [out containsString:@"directTransport=1,"] && ctrlbindings == 2,
	    "repeat menubar-status on after restart skips re-offering live capability");

	out = runmenubarstatus(statusbin, root, env, @"off", ctrlchild);
	require([out containsString:@"PASS:"], "menubar-status off restores controller owner");

	dispatch_sync(dispatch_get_main_queue(), ^{
		mak4_status_host_stop(ctrlhost);
		ctrlhost = NULL;
		mak4_status_pixels_close(ctrlpixels);
		ctrlpixels = MACH_PORT_NULL;
	});
	kill(ctrlchild, SIGKILL);
	while (waitpid(ctrlchild, NULL, 0) < 0 && errno == EINTR) ;
	ctrlchild = 0;
	test_rmtree(ctrldir.UTF8String);
	ctrldir = nil;
}

static void checkactions(void) {
	dispatch_async(commands, ^{
		struct reply response; __block mach_port_t retiredhost; mach_port_type_t type;
		dispatch_semaphore_t retired = dispatch_semaphore_create(0);
		response = instruct(CHECK, MACH_PORT_NULL);
		require(response.presses[0] == 1 && response.presses[1] == 1 && response.flags == (WINDOWLESS | NO_SOURCE) &&
		    !test_server_has_window(retirednumber), "AppKit actions, windowless rendering and WindowServer retirement");
		response = run_step(DISABLE, CHECK_DISABLED, ^{ sendinput(NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp); });
		require(response.presses[0] == 1 && response.presses[1] == 1, "disabled controls rejected pointer actions");
		response = run_step(0, CHECK_DISABLED, ^{ sendax(); });
		require(response.presses[0] == 1 && response.presses[1] == 1, "disabled controls rejected AX actions");
		response = run_step(RIGHT, CHECK_DISABLED, ^{ sendinput(NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp); });
		require(response.presses[0] == 1 && response.presses[1] == 1, "right-click mask rejected left clicks");
		response = run_step(0, CHECK_RIGHT, ^{ sendinput(NSEventTypeRightMouseDown, NSEventTypeRightMouseUp); });
		require(response.presses[0] == 2 && response.presses[1] == 2, "right-click action masks");
		response = run_step(ACCESSIBLE, CHECK_AX, ^{ sendax(); });
		require(response.presses[0] == 3 && response.presses[1] == 3 && response.flags == (WINDOWLESS | NO_SOURCE) &&
		    !test_server_has_window(retirednumber), "accessibility action without source windows");
		response = run_step(MENU, CHECK_MENU, ^{
			require(mak4_status_host_command(host, ownername, "remote-ax", @(identities[1]).stringValue.UTF8String) == 1, "menu accessibility delivery");
		});
		require(response.presses[0] == 3 && response.presses[1] == 3 && (response.flags & WINDOWLESS), "menu opens and cancels without invoking button action");
		dispatch_sync(dispatch_get_main_queue(), ^{
			withdrawing = 1; dispatch_source_cancel(pixelsource); pixelsource = nil;
			require(bootstrap_look_up(bootstrap_port, service, &retiredhost) == KERN_SUCCESS, "retain old host");
			mak4_status_host_stop(host); host = NULL;
			dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ dispatch_semaphore_signal(retired); });
		});
		require(!dispatch_semaphore_wait(retired, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)) &&
		    mach_port_type(mach_task_self(), retiredhost, &type) == KERN_SUCCESS &&
		    (type & MACH_PORT_TYPE_DEAD_NAME) && pixels == MACH_PORT_NULL, "host control receiver retired");
		mach_port_deallocate(mach_task_self(), retiredhost);
		require(instruct(DISCONNECTED, MACH_PORT_NULL).flags == WINDOWLESS, "disconnection preserves windowless items");
		require(instruct(RESTORE, MACH_PORT_NULL).flags == RESTORED, "native buttons restored");
		instruct(FINISH, MACH_PORT_NULL);
		require(test_wait_pid(child) == 0, "owner clean exit");
		child = 0;
		checkcontroller();
		dispatch_async(dispatch_get_main_queue(), ^{
			mak4_status_host_stop(host);
			puts("PASS: AppKit fallback, pixels, action masks, AX/menu, native restoration in a sandbox, and controller dedup/re-offer"); exit(0);
		});
	});
}

static void parentmetadata(pid_t pid, const char *verb, const char *argument) {
	@autoreleasepool {
		NSArray *surfaces; NSMutableArray *layout; int reported; double width;
		require(pid == child, "authenticated app metadata");
		if (withdrawing) return;
		if (!strcmp(verb, "status")) {
			require(sscanf(argument, "%d %lf", &reported, &width) == 2 && reported == pid, "owner width payload");
			if (width >= 0) {
				NSString *geometry = [NSString stringWithFormat:@"%d 0 0 48 1 0 0", pid];
				require(mak4_status_host_command_pid(host, pid, "remote-status-layout", geometry.UTF8String) == 1, "initial layout before metadata");
			}
			return;
		}
		if (strcmp(verb, "tray") || placed) return;
		surfaces = [NSJSONSerialization JSONObjectWithData:[@(argument) dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil][@"surfaces"];
		if (surfaces.count != 2) return;
		layout = [NSMutableArray new];
		for (NSDictionary *item in surfaces) {
			unsigned i;
			require([item[@"raster"] boolValue] && !item[@"context"] &&
			    ([item[@"axLabel"] isEqual:@"Fallback"] || [item[@"axLabel"] isEqual:@"Direct"]), "windowless raster metadata/label");
			i = [item[@"axLabel"] isEqual:@"Direct"];
			identities[i] = [item[@"window"] unsignedLongLongValue];
			[layout addObject:@{@"window": item[@"window"], @"frame": NSStringFromRect(NSMakeRect(1000 + i * 80, 800, 80, 48)),
			    @"cell": NSStringFromSize(NSMakeSize(80, 48)), @"scale": @1, @"visible": @YES}];
		}
		require(identities[0] && identities[1] > UINT32_MAX && identities[0] != identities[1], "distinct identities");
		placed = 1;
		require(mak4_status_host_command(host, ownername, "remote-layout", test_json_str(layout).UTF8String) == 1, "direct cell layout");
	}
}

static void checkpaint(IOSurfaceRef surface) {
	const unsigned char *buf; size_t x, y, stride; int painted = 0;
	require(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) == kIOReturnSuccess, "read rendered frame");
	buf = IOSurfaceGetBaseAddress(surface); stride = IOSurfaceGetBytesPerRow(surface);
	for (y = 0; y < 48 && !painted; y++)
		for (x = 0; x < 80 && !painted; x++)
			if (buf[y * stride + x * 4 + 3]) painted = 1;
	require(IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL) == kIOReturnSuccess && painted, "AppKit rendered nonempty pixels");
}

static void parentpixels(void) {
	@autoreleasepool {
		pid_t pid; uint64_t identity; IOSurfaceRef surface; mach_port_t control;
		kern_return_t result = mak4_status_receive_pixels(pixels, 0, &pid, &identity, &surface, &control);
		if (result == MACH_RCV_TIMED_OUT) return;
		require(result == KERN_SUCCESS && pid == child && mak4_status_host_accepts(host, pid, control), "authenticated AppKit frame");
		mach_port_deallocate(mach_task_self(), control);
		require(IOSurfaceGetWidth(surface) == 80 && IOSurfaceGetHeight(surface) == 48, "rendered cell size");
		checkpaint(surface); CFRelease(surface);
		for (unsigned i = 0; i < 2; i++) if (identity == identities[i]) seen |= 1 << i;
		if (seen != 3 || clicked) return;
		clicked = 1; sendinput(NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp); checkactions();
	}
}

int main(int argc, char **argv) {
	@autoreleasepool {
		int tochild[2], fromchild[2]; char readarg[24], writearg[24], channel[64];
		char *args[6]; struct reply response; posix_spawn_file_actions_t actions;
		require(argc == 2 || (argc == 5 && !strcmp(argv[1], "--owner")) ||
		    (argc == 3 && !strcmp(argv[1], "--controller-owner")), "usage: status-transport-app DYLIB");
		if (argc == 3)
			return runcontrollerowner(atoi(argv[2]));
		if (argc == 5) {
			snprintf(service, sizeof(service), "org.mak4.panel.status-control.%s", getenv("MAK4_PANEL_CHANNEL"));
			return runowner(argc, argv);
		}
		selfpath = argv[0];
		dylibpath = argv[1];
		snprintf(channel, sizeof(channel), "transport-app-%d", getpid());
		require(!setenv("MAK4_PANEL_CHANNEL", channel, 1), "channel");
		directory = test_mkdtemp_ns();
		require(!setenv("MAK4_TEST_STATUS_CONFIG", directory.UTF8String, 1), "configuration environment");
		atexit(cleanup);
		snprintf(service, sizeof(service), "org.mak4.panel.status-control.%s", channel);
		pixels = test_mach_alloc_recv(0);
		host = mak4_status_host_start(service, pixels, ^(pid_t pid, const char *name) {
			require(pid == child, "authenticated app owner"); snprintf(ownername, sizeof(ownername), "%s", name);
		}, ^(pid_t pid, const char *verb, const char *argument) { parentmetadata(pid, verb, argument); });
		require(host != NULL && !pipe(tochild) && !pipe(fromchild), "app host endpoint");
		snprintf(readarg, sizeof(readarg), "%d", tochild[0]); snprintf(writearg, sizeof(writearg), "%d", fromchild[1]);
		args[0] = argv[0]; args[1] = "--owner"; args[2] = readarg; args[3] = writearg; args[4] = argv[1]; args[5] = NULL;
		posix_spawn_file_actions_init(&actions);
		posix_spawn_file_actions_addclose(&actions, tochild[1]); posix_spawn_file_actions_addclose(&actions, fromchild[0]);
		require(!posix_spawn(&child, argv[0], &actions, NULL, args, environ), "spawn AppKit owner");
		posix_spawn_file_actions_destroy(&actions);
		close(tochild[0]); close(fromchild[1]); inputfd = fromchild[0]; outputfd = tochild[1];
		transfer(inputfd, &response, sizeof(response), 0);
		require(response.kind == READY && response.flags == NATIVE && response.window > 0, "native fallback before binding");
		retirednumber = (NSInteger)response.window;
		commands = dispatch_queue_create("org.mak4.fixture.commands", NULL);
		pixelsource = dispatch_source_create(DISPATCH_SOURCE_TYPE_MACH_RECV, pixels, 0, dispatch_get_main_queue());
		dispatch_source_set_event_handler(pixelsource, ^{ parentpixels(); });
		dispatch_source_set_cancel_handler(pixelsource, ^{ mak4_status_pixels_close(pixels); pixels = MACH_PORT_NULL; });
		dispatch_resume(pixelsource);
		dispatch_async(commands, ^{
			kern_return_t r = mak4_status_offer(child, service, ^int(mach_port_t port, task_t task, int *owned) {
				(void)owned; (void)task; return instruct(BIND, port).flags == WINDOWLESS;
			});
			require(r == KERN_SUCCESS, "AppKit offer");
		});
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ require(0, "fixture deadline"); });
		dispatch_main();
	}
}
