#define TEST_APPKIT
#define TEST_MACH
#include "helpers.h"
#undef CHECK
#include <dlfcn.h>
#include <mach/notify.h>
#include <math.h>
#include <objc/runtime.h>
#include <poll.h>
#include <sandbox.h>
#include <servers/bootstrap.h>
#include <signal.h>
#include <spawn.h>

#include "../src/menubar/status-pixels.h"
#include "../src/menubar/status-transport.h"
#include "../src/menubar/owner-ctl.h"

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
	long long window;
};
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
static struct mkd_status_host *host;
static dispatch_queue_t commands;
static dispatch_group_t phases;
static mach_port_t pixels;
static dispatch_source_t pixelsource, inputsource;
static dispatch_semaphore_t pingsem, pixelclosed;
static unsigned pingseq;
static double pingtarget;
static char service[128], ownername[256];
static uint64_t identities[2];
static unsigned seen;
static unsigned char inbuf[sizeof(struct instruction)];
static size_t inlen;

static void maybe_finish_check(void);

static void
cleanup(void)
{
	if (directory)
		test_rmtree(directory.UTF8String);
	if (ctrldir)
		test_rmtree(ctrldir.UTF8String);
}

static void
require(int value, const char *message)
{
	static int failing;
	pid_t p;

	if (value)
		return;
	if (__atomic_exchange_n(&failing, 1, __ATOMIC_ACQ_REL))
		_exit(1);
	fprintf(stderr, "status-transport-app: %s\n", message);
	p = __atomic_load_n(&child, __ATOMIC_ACQUIRE);
	if (p > 0 && waitpid(p, NULL, WNOHANG) == 0) {
		kill(p, SIGKILL);
		while (waitpid(p, NULL, 0) < 0 && errno == EINTR)
			;
	}
	p = __atomic_load_n(&ctrlchild, __ATOMIC_ACQUIRE);
	if (p > 0 && waitpid(p, NULL, WNOHANG) == 0) {
		kill(p, SIGKILL);
		while (waitpid(p, NULL, 0) < 0 && errno == EINTR)
			;
	}
	exit(1);
}

static void
transfer(int fd, void *bytes, size_t size, int writing)
{
	struct pollfd event = { fd, writing ? POLLOUT : POLLIN, 0 };

	while (size) {
		int ready;
		ssize_t count;

		do {
			ready = poll(&event, 1, 10000);
		} while (ready < 0 && errno == EINTR);
		require(ready > 0, "fixture pipe deadline");
		count = writing ? write(fd, bytes, size) :
		    read(fd, bytes, size);
		if (count < 0 && errno == EINTR)
			continue;
		require(count > 0, "fixture pipe delivery");
		bytes = (char *)bytes + count;
		size -= (size_t)count;
	}
}

static mach_port_t
arm_dead_name(mach_port_t port)
{
	mach_port_t notify = MACH_PORT_NULL, prev = MACH_PORT_NULL;
	kern_return_t kr;

	kr = mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE,
	    &notify);
	require(kr == KERN_SUCCESS, "allocate dead-name notify port");
	kr = mach_port_request_notification(mach_task_self(), port,
	    MACH_NOTIFY_DEAD_NAME, 0, notify, MACH_MSG_TYPE_MAKE_SEND_ONCE,
	    &prev);
	if (MACH_PORT_VALID(prev))
		mach_port_deallocate(mach_task_self(), prev);
	if (kr != KERN_SUCCESS) {
		mach_port_type_t type = 0;

		mach_port_mod_refs(mach_task_self(), notify,
		    MACH_PORT_RIGHT_RECEIVE, -1);
		require(mach_port_type(mach_task_self(), port, &type) ==
		    KERN_SUCCESS && (type & MACH_PORT_TYPE_DEAD_NAME),
		    "arm dead-name notification");
		return MACH_PORT_NULL;
	}
	return notify;
}

static void
wait_dead_name(mach_port_t port, mach_port_t notify, unsigned timeout_ms)
{
	mach_port_type_t type = 0;

	if (MACH_PORT_VALID(notify)) {
		union {
			mach_dead_name_notification_t note;
			unsigned char buf[sizeof(mach_dead_name_notification_t)
			    + MAX_TRAILER_SIZE];
		} msg;
		kern_return_t kr;

		memset(&msg, 0, sizeof(msg));
		kr = mach_msg(&msg.note.not_header,
		    MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof(msg), notify,
		    timeout_ms, MACH_PORT_NULL);
		mach_port_mod_refs(mach_task_self(), notify,
		    MACH_PORT_RIGHT_RECEIVE, -1);
		require(kr == KERN_SUCCESS &&
		    msg.note.not_header.msgh_id == MACH_NOTIFY_DEAD_NAME &&
		    msg.note.not_port == port,
		    "receive dead-name notification");
		mach_port_deallocate(mach_task_self(), msg.note.not_port);
	}
	require(mach_port_type(mach_task_self(), port, &type) ==
	    KERN_SUCCESS && (type & MACH_PORT_TYPE_DEAD_NAME) != 0,
	    "port became dead name");
}

@interface TransportMockMenu : NSMenu
@end
@implementation TransportMockMenu
- (BOOL)popUpMenuPositioningItem:(NSMenuItem *)item
                      atLocation:(NSPoint)location
                          inView:(NSView *)view
{
	(void)item;
	(void)view;
	require(isfinite(location.x) && isfinite(location.y),
	    "offscreen menu presentation received non-finite location");
	if ([self.delegate respondsToSelector:@selector(menuWillOpen:)])
		[self.delegate menuWillOpen:self];
	if ([self.delegate respondsToSelector:@selector(menuDidClose:)])
		[self.delegate menuDidClose:self];
	return YES;
}
@end

@interface TransportAction : NSObject <NSMenuDelegate>
@property unsigned first, second, opened, closed;
@property(nonatomic, strong) NSEvent *activationEvent;
- (void)press:(NSButton *)button;
@end
@implementation TransportAction
- (void)menuWillOpen:(NSMenu *)menu
{
	(void)menu;
	++_opened;
}
- (void)menuDidClose:(NSMenu *)menu
{
	(void)menu;
	++_closed;
	dispatch_async(dispatch_get_main_queue(), ^{
		maybe_finish_check();
	});
}
- (void)press:(NSButton *)button
{
	NSEventType t = NSApp.currentEvent ? NSApp.currentEvent.type : 0;

	require(t == NSEventTypeLeftMouseDown ||
	    t == NSEventTypeLeftMouseUp || t == NSEventTypeRightMouseUp,
	    "status action has activation event context");
	self.activationEvent = NSApp.currentEvent;
	if (button == buttons[0])
		++_first;
	else if (button == buttons[1])
		++_second;
	else
		require(0, "action sender identity");
	dispatch_async(dispatch_get_main_queue(), ^{
		maybe_finish_check();
	});
}
@end

static TransportAction *action;

static void
reply(unsigned kind, unsigned flags)
{
	struct reply response = {
		kind, flags, { action.first, action.second },
		(long long)retirednumber
	};

	transfer(outputfd, &response, sizeof(response), 1);
}

static void
checkretirement(void)
{
	require(!retiredwindow && !object_getIvar(items[0], windowfield) &&
	    !buttons[0].window, "pre-existing native window destroyed");
}

static unsigned
windowless_flags(int idx)
{
	return !object_getIvar(items[idx], windowfield) &&
	    !buttons[idx].window ? WINDOWLESS : 0;
}

static void
maybe_finish_check(void)
{
	unsigned expected, kind, flags;

	if (!checking)
		return;
	expected = checking == CHECK_RIGHT ? 2 :
	    checking == CHECK_AX || checking == CHECK_MENU ? 3 : 1;
	if (checking == CHECK_DISABLED)
		require(action.first == expected && action.second == expected,
		    "disabled or masked control dropped input");
	if (action.first != expected || action.second != expected)
		return;
	if (checking == CHECK_MENU &&
	    (action.opened != 1 || action.closed != 1))
		return;
	kind = checking;
	checkretirement();
	if (kind == CHECK_AX)
		require(NSApp.currentEvent != action.activationEvent,
		    "accessibility activation restored prior event");
	checking = 0;
	flags = windowless_flags(1);
	if ([[NSSet setWithArray:NSApp.windows] isSubsetOfSet:windows])
		flags |= NO_SOURCE;
	reply(kind, flags);
}

static void
handle_instruction(struct instruction instruction)
{
	unsigned flags, i;

	switch (instruction.kind) {
	case BIND:
		require(!strncmp(runtime("remote-capability",
		    [NSString stringWithFormat:@"%u",
		    instruction.port].UTF8String), "PASS:", 5) &&
		    !strncmp(runtime("set", directory.UTF8String),
		    "PASS:", 5), "runtime capability handshake and config");
		{
			NSMutableSet *baseline =
			    [NSMutableSet setWithArray:NSApp.windows];

			if (retiredwindow)
				[baseline removeObject:retiredwindow];
			windows = [baseline copy];
		}
		items[1] =
		    [NSStatusBar.systemStatusBar statusItemWithLength:80];
		buttons[1] = items[1].button;
		buttons[1].title = buttons[1].accessibilityLabel = @"Direct";
		buttons[1].target = action;
		buttons[1].action = @selector(press:);
		require(strstr(runtime("remote-layout", "[]"),
		    "control capability") != NULL, "legacy layout rejected");
		reply(BIND, windowless_flags(1));
		break;
	case CHECK:
	case CHECK_DISABLED:
	case CHECK_RIGHT:
	case CHECK_AX:
	case CHECK_MENU:
		checking = instruction.kind;
		maybe_finish_check();
		break;
	case DISABLE:
		buttons[0].enabled = buttons[1].enabled = NO;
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
		items[1].menu = [TransportMockMenu new];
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
		flags = items[0].button == buttons[0] && buttons[0].window &&
		    object_getIvar(items[0], windowfield) ==
		    buttons[0].window &&
		    items[1].button == buttons[1] && buttons[1].window &&
		    object_getIvar(items[1], windowfield) ==
		    buttons[1].window ? RESTORED : 0;
		reply(RESTORE, flags);
		break;
	case FINISH:
		[NSStatusBar.systemStatusBar removeStatusItem:items[0]];
		[NSStatusBar.systemStatusBar removeStatusItem:items[1]];
		cleanup();
		reply(FINISH, 0);
		exit(0);
	default:
		require(0, "owner instruction kind");
	}
}

static void
handle_input(void)
{
	for (;;) {
		struct instruction ins;
		ssize_t n = read(inputfd, inbuf + inlen,
		    sizeof(inbuf) - inlen);

		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && errno == EAGAIN)
			return;
		require(n > 0, "complete owner instruction");
		inlen += (size_t)n;
		if (inlen < sizeof(ins))
			continue;
		memcpy(&ins, inbuf, sizeof(ins));
		inlen = 0;
		handle_instruction(ins);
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
	inputfd = atoi(argv[2]);
	outputfd = atoi(argv[3]);
	config = getenv("MKD_TEST_STATUS_CONFIG");
	require(config != NULL, "fixture configuration path");
	directory = @(config);
	atexit(cleanup);
	test_app_init(1);
	(void)NSWorkspace.sharedWorkspace.runningApplications;
	center = NSDistributedNotificationCenter.defaultCenter;
	observer = [center addObserverForName:@"org.makde.fixture.warm"
	    object:nil queue:nil usingBlock:^(NSNotification *n) { (void)n; }];
	[center removeObserver:observer];
	warm = [NSStatusBar.systemStatusBar statusItemWithLength:80];
	warm.button.title = @"Direct";
	bitmap = [warm.button
	    bitmapImageRepForCachingDisplayInRect:warm.button.bounds];
	[warm.button cacheDisplayInRect:warm.button.bounds
	    toBitmapImageRep:bitmap];
	[NSStatusBar.systemStatusBar removeStatusItem:warm];
	prepared = mkd_status_pixels_create(1, 1);
	require(prepared != NULL, "pre-sandbox graphics services");
	CFRelease(prepared);
	test_mkdir_p(directory.UTF8String);
	test_write_bar_json(directory, @{
		@"location": @"top", @"thickness": @48,
		@"integrated": @YES, @"customViews": @YES
	});
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	result = sandbox_init(
	    "(version 1)(allow default)(deny mach-lookup)(deny mach-register)",
	    0, NULL);
#pragma clang diagnostic pop
	require(!result && !mkd_status_pixels_available(service),
	    "owner sandbox");
	library = dlopen(argv[4], RTLD_NOW | RTLD_LOCAL);
	require(library != NULL, "runtime load after sandbox");
	runtime = (Call)dlsym(library, "mkd_menubar_status_call");
	require(runtime != NULL &&
	    !strncmp(runtime("set", directory.UTF8String), "PASS:", 5),
	    "unbound configuration");
	@autoreleasepool {
		action = [TransportAction new];
		items[0] =
		    [NSStatusBar.systemStatusBar statusItemWithLength:80];
		buttons[0] = items[0].button;
		buttons[0].title = buttons[0].accessibilityLabel = @"Fallback";
		buttons[0].target = action;
		buttons[0].action = @selector(press:);
		windowfield =
		    class_getInstanceVariable(NSStatusItem.class, "_fWindow");
		require(windowfield != NULL, "admitted status window field");
		native = object_getIvar(items[0], windowfield);
		require(native && buttons[0].window, "unbound native window");
		retiredwindow = native;
		retirednumber = native.windowNumber;
		native = nil;
	}
	flags = fcntl(inputfd, F_GETFL);
	require(flags >= 0 && !fcntl(inputfd, F_SETFL, flags | O_NONBLOCK),
	    "owner instruction nonblocking");
	inputsource = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ,
	    (uintptr_t)inputfd, 0, dispatch_get_main_queue());
	require(inputsource != nil, "owner input dispatch source");
	dispatch_source_set_event_handler(inputsource, ^{
		@autoreleasepool {
			handle_input();
		}
	});
	dispatch_resume(inputsource);
	reply(READY, NATIVE);
	[NSApp run];
	return 0;
}

static struct reply
instruct(unsigned kind, mach_port_t port)
{
	struct instruction instruction = { kind, port };
	struct reply response;

	transfer(outputfd, &instruction, sizeof(instruction), 1);
	transfer(inputfd, &response, sizeof(response), 0);
	require(response.kind == kind, "owner reply order");
	return response;
}

static void
sendinput(NSEventType down, NSEventType up)
{
	unsigned i;

	for (i = 0; i < 2; i++) {
		NSString *m1 = [NSString stringWithFormat:
		    @"%llu %lu 10 24 1 0", identities[i], (unsigned long)down];
		NSString *m2 = [NSString stringWithFormat:
		    @"%llu %lu 10 24 1.1 0", identities[i], (unsigned long)up];

		require(mkd_status_host_command(host, ownername,
		    "remote-input", m1.UTF8String) == 1 &&
		    mkd_status_host_command(host, ownername,
		    "remote-input", m2.UTF8String) == 1, "input");
	}
}

static void
sendax(void)
{
	unsigned i;

	for (i = 0; i < 2; i++)
		require(mkd_status_host_command(host, ownername, "remote-ax",
		    @(identities[i]).stringValue.UTF8String) == 1,
		    "accessibility delivery");
}

/* FIFO ping barrier on the owner control port: proves all preceding
 * remote-input/remote-ax commands were processed before returning. */
static void
ping_owner(void)
{
	unsigned seq = ++pingseq;
	double target = 48.0 + (double)seq;

	dispatch_sync(dispatch_get_main_queue(), ^{
		NSString *geom = [NSString stringWithFormat:
		    @"%d 0 0 %.0f 1 0 0", child, target];

		pingtarget = target;
		require(mkd_status_host_command_pid(host, child,
		    "remote-status-layout", geom.UTF8String) == 1,
		    "FIFO ping barrier send");
	});
	require(!dispatch_semaphore_wait(pingsem,
	    dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)),
	    "FIFO ping barrier reply");
}

static struct reply
run_step(unsigned prep, unsigned check_kind, void (^main_work)(void))
{
	if (prep)
		instruct(prep, MACH_PORT_NULL);
	if (main_work)
		dispatch_sync(dispatch_get_main_queue(), main_work);
	if (check_kind == CHECK_DISABLED)
		ping_owner();
	return instruct(check_kind, MACH_PORT_NULL);
}

static int
runcontrollerowner(int readyfd)
{
	NSStatusItem *item;
	char ready = 1;

	test_app_init(1);
	item = [NSStatusBar.systemStatusBar statusItemWithLength:60];
	item.button.title = @"Ctrl";
	item.visible = YES;
	require(write(readyfd, &ready, 1) == 1 && close(readyfd) == 0,
	    "controller owner ready");
	[NSApp run];
	return 0;
}

static NSString *
runmenubarstatus(NSString *statusbin, NSString *root, NSDictionary *env,
    NSString *verb, pid_t target)
{
	NSTask *task = [NSTask new];
	NSPipe *pipe = [NSPipe pipe];
	NSData *out;
	NSString *text;

	task.executableURL = [NSURL fileURLWithPath:statusbin];
	task.arguments = @[ root, verb, @"--pid", @(target).stringValue ];
	task.environment = env;
	task.standardInput = NSFileHandle.fileHandleWithNullDevice;
	task.standardOutput = pipe;
	task.standardError = pipe;
	require([task launchAndReturnError:nil], "launch menubar-status");
	out = [pipe.fileHandleForReading readDataToEndOfFile];
	[task waitUntilExit];
	text = [[NSString alloc] initWithData:out
	    encoding:NSUTF8StringEncoding] ?: @"";
	if (task.terminationStatus != 0)
		fprintf(stderr, "menubar-status %s failed (%d): %s\n",
		    verb.UTF8String, task.terminationStatus, text.UTF8String);
	require(task.terminationStatus == 0,
	    "menubar-status controller command");
	return text;
}

static void
checkcontroller(void)
{
	NSString *buildDir = [[@(dylibpath) stringByStandardizingPath]
	    stringByDeletingLastPathComponent];
	NSString *root = [buildDir stringByDeletingLastPathComponent];
	NSString *statusbin =
	    [buildDir stringByAppendingPathComponent:@"menubar-status"];
	NSString *ctrltmp, *ctrlcfg, *ctrlchannel, *ctrlservice;
	NSString *ctrlpixservice, *out;
	NSMutableDictionary *env;
	int readyPipe[2];
	char readyByte = 0;
	char readyArg[24];
	char *args[4];
	posix_spawn_file_actions_t actions;
	char *const *childEnv;
	char **envp;
	NSMutableArray *envList = [NSMutableArray new];
	NSUInteger i;
	pid_t localctrl = 0;
	__block unsigned ctrlbindings = 0;
	__block mach_port_t ctrlpixels = MACH_PORT_NULL;
	__block struct mkd_status_host *ctrlhost = NULL;
	__block mach_port_t oldhost = MACH_PORT_NULL;
	__block mach_port_t deadnotify = MACH_PORT_NULL;

	if (!root.length)
		root = NSFileManager.defaultManager.currentDirectoryPath;
	require([NSFileManager.defaultManager
	    isExecutableFileAtPath:statusbin],
	    "menubar-status executable present");
	ctrltmp = [ctrldir stringByAppendingPathComponent:@"tmp"];
	test_mkdir_p(ctrltmp.UTF8String);
	ctrlcfg = [ctrldir stringByAppendingPathComponent:@"cfg.json"];
	test_write_textf(ctrldir.UTF8String, "cfg.json",
	    "{\"location\":\"top\",\"thickness\":48,\"integrated\":true,"
	    "\"customViews\":true,\"panelAssets\":false}");
	ctrlchannel = [NSString stringWithFormat:@"ctrl-audit-%d", getpid()];
	ctrlservice = [@"org.makde.panel.status-control."
	    stringByAppendingString:ctrlchannel];
	ctrlpixservice = [@"org.makde.panel.status-pixels."
	    stringByAppendingString:ctrlchannel];
	env = [NSProcessInfo.processInfo.environment mutableCopy];
	env[@"TMPDIR"] = [ctrltmp stringByAppendingString:@"/"];
	env[@"MKD_PANEL_CHANNEL"] = ctrlchannel;
	env[@"MKD_MENU_CONFIG"] = ctrlcfg;
	env[@"MKD_UNLOAD_DELAY_MS"] = @"15";
	for (NSString *k in env)
		[envList addObject:[NSString stringWithFormat:@"%@=%@",
		    k, env[k]]];
	envp = calloc(envList.count + 1, sizeof(*envp));
	require(envp != NULL, "controller environment");
	for (i = 0; i < envList.count; i++)
		envp[i] = (char *)[envList[i] UTF8String];
	childEnv = envp;

	require(!pipe(readyPipe), "controller owner pipe");
	snprintf(readyArg, sizeof(readyArg), "%d", readyPipe[1]);
	args[0] = (char *)selfpath;
	args[1] = "--controller-owner";
	args[2] = readyArg;
	args[3] = NULL;
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_addclose(&actions, readyPipe[0]);
	require(!posix_spawn(&localctrl, selfpath, &actions, NULL, args,
	    childEnv), "spawn controller owner");
	__atomic_store_n(&ctrlchild, localctrl, __ATOMIC_RELEASE);
	posix_spawn_file_actions_destroy(&actions);
	free(envp);
	close(readyPipe[1]);
	transfer(readyPipe[0], &readyByte, 1, 0);
	close(readyPipe[0]);

	dispatch_sync(dispatch_get_main_queue(), ^{
		require(mkd_status_pixels_listen(
		    ctrlpixservice.UTF8String, &ctrlpixels) == KERN_SUCCESS,
		    "controller pixel service");
		ctrlhost = mkd_status_host_start(ctrlservice.UTF8String,
		    ctrlpixels, ^(pid_t pid, const char *name) {
			(void)name;
			if (pid == localctrl)
				++ctrlbindings;
		}, ^(pid_t pid, const char *verb, const char *argument) {
			(void)pid;
			(void)verb;
			(void)argument;
		});
		require(ctrlhost != NULL, "controller host #1");
	});

	out = runmenubarstatus(statusbin, root, env, @"on", localctrl);
	dispatch_sync(dispatch_get_main_queue(), ^{});
	require([out containsString:@"PASS:"] &&
	    [out containsString:@"directTransport=1,"] && ctrlbindings == 1,
	    "initial menubar-status on binds controller once");

	out = runmenubarstatus(statusbin, root, env, @"on", localctrl);
	dispatch_sync(dispatch_get_main_queue(), ^{});
	require([out containsString:@"PASS:"] &&
	    [out containsString:@"directTransport=1,"] && ctrlbindings == 1,
	    "repeat menubar-status on skips re-offering live capability");

	dispatch_sync(dispatch_get_main_queue(), ^{
		require(bootstrap_look_up(bootstrap_port,
		    ctrlservice.UTF8String, &oldhost) == KERN_SUCCESS,
		    "retain old controller host");
		deadnotify = arm_dead_name(oldhost);
		mkd_status_host_stop(ctrlhost);
		ctrlhost = NULL;
	});
	wait_dead_name(oldhost, deadnotify, 2000);
	mach_port_deallocate(mach_task_self(), oldhost);

	dispatch_sync(dispatch_get_main_queue(), ^{
		ctrlhost = mkd_status_host_start(ctrlservice.UTF8String,
		    ctrlpixels, ^(pid_t pid, const char *name) {
			(void)name;
			if (pid == localctrl)
				++ctrlbindings;
		}, ^(pid_t pid, const char *verb, const char *argument) {
			(void)pid;
			(void)verb;
			(void)argument;
		});
		require(ctrlhost != NULL, "controller host #2");
	});

	out = runmenubarstatus(statusbin, root, env, @"on", localctrl);
	dispatch_sync(dispatch_get_main_queue(), ^{});
	require([out containsString:@"PASS:"] &&
	    [out containsString:@"directTransport=1,"] && ctrlbindings == 2,
	    "menubar-status on re-offers capability after host restart");

	out = runmenubarstatus(statusbin, root, env, @"on", localctrl);
	dispatch_sync(dispatch_get_main_queue(), ^{});
	require([out containsString:@"PASS:"] &&
	    [out containsString:@"directTransport=1,"] && ctrlbindings == 2,
	    "repeat menubar-status on after restart skips re-offering");

	out = runmenubarstatus(statusbin, root, env, @"off", localctrl);
	require([out containsString:@"PASS:"],
	    "menubar-status off restores controller owner");

	dispatch_sync(dispatch_get_main_queue(), ^{
		mkd_status_host_stop(ctrlhost);
		ctrlhost = NULL;
		mkd_status_pixels_close(ctrlpixels);
		ctrlpixels = MACH_PORT_NULL;
	});
	kill(localctrl, SIGKILL);
	while (waitpid(localctrl, NULL, 0) < 0 && errno == EINTR)
		;
	__atomic_store_n(&ctrlchild, 0, __ATOMIC_RELEASE);
}

static void
checkactions(void)
{
	dispatch_async(commands, ^{
		struct reply response;
		__block mach_port_t retiredhost = MACH_PORT_NULL;
		__block mach_port_t deadnotify = MACH_PORT_NULL;

		response = instruct(CHECK, MACH_PORT_NULL);
		require(response.presses[0] == 1 && response.presses[1] == 1 &&
		    response.flags == (WINDOWLESS | NO_SOURCE) &&
		    !test_server_has_window(retirednumber),
		    "AppKit actions, windowless rendering and WS retirement");
		response = run_step(DISABLE, CHECK_DISABLED, ^{
			sendinput(NSEventTypeLeftMouseDown,
			    NSEventTypeLeftMouseUp);
		});
		require(response.presses[0] == 1 && response.presses[1] == 1,
		    "disabled controls rejected pointer actions");
		response = run_step(0, CHECK_DISABLED, ^{ sendax(); });
		require(response.presses[0] == 1 && response.presses[1] == 1,
		    "disabled controls rejected AX actions");
		response = run_step(RIGHT, CHECK_DISABLED, ^{
			sendinput(NSEventTypeLeftMouseDown,
			    NSEventTypeLeftMouseUp);
		});
		require(response.presses[0] == 1 && response.presses[1] == 1,
		    "right-click mask rejected left clicks");
		response = run_step(0, CHECK_RIGHT, ^{
			sendinput(NSEventTypeRightMouseDown,
			    NSEventTypeRightMouseUp);
		});
		require(response.presses[0] == 2 && response.presses[1] == 2,
		    "right-click action masks");
		response = run_step(ACCESSIBLE, CHECK_AX, ^{ sendax(); });
		require(response.presses[0] == 3 && response.presses[1] == 3 &&
		    response.flags == (WINDOWLESS | NO_SOURCE) &&
		    !test_server_has_window(retirednumber),
		    "accessibility action without source windows");
		response = run_step(MENU, CHECK_MENU, ^{
			require(mkd_status_host_command(host, ownername,
			    "remote-ax",
			    @(identities[1]).stringValue.UTF8String) == 1,
			    "menu accessibility delivery");
		});
		require(response.presses[0] == 3 && response.presses[1] == 3 &&
		    response.flags == (WINDOWLESS | NO_SOURCE),
		    "menu opens and closes offscreen without invoking button");
		dispatch_sync(dispatch_get_main_queue(), ^{
			withdrawing = 1;
			dispatch_source_cancel(pixelsource);
			pixelsource = nil;
			require(bootstrap_look_up(bootstrap_port, service,
			    &retiredhost) == KERN_SUCCESS, "retain old host");
			deadnotify = arm_dead_name(retiredhost);
			mkd_status_host_stop(host);
			host = NULL;
		});
		wait_dead_name(retiredhost, deadnotify, 1000);
		require(!dispatch_semaphore_wait(pixelclosed,
		    dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC)),
		    "pixel source closed");
		dispatch_sync(dispatch_get_main_queue(), ^{
			require(pixels == MACH_PORT_NULL,
			    "host pixel receiver retired");
		});
		mach_port_deallocate(mach_task_self(), retiredhost);
		require(instruct(DISCONNECTED, MACH_PORT_NULL).flags ==
		    WINDOWLESS, "disconnection preserves windowless items");
		require(instruct(RESTORE, MACH_PORT_NULL).flags == RESTORED,
		    "native buttons restored");
		instruct(FINISH, MACH_PORT_NULL);
		require(test_wait_pid(child) == 0, "owner clean exit");
		__atomic_store_n(&child, 0, __ATOMIC_RELEASE);
		dispatch_group_leave(phases);
	});
}

static void
parentmetadata(pid_t pid, const char *verb, const char *argument)
{
	@autoreleasepool {
		NSArray *surfaces;
		NSMutableArray *layout;
		int reported;
		double width;

		require(pid == child, "authenticated app metadata");
		if (withdrawing)
			return;
		if (!strcmp(verb, "status")) {
			require(sscanf(argument, "%d %lf",
			    &reported, &width) == 2 && reported == pid,
			    "owner width payload");
			if (width >= 0) {
				NSString *geometry = [NSString
				    stringWithFormat:@"%d 0 0 48 1 0 0", pid];

				require(mkd_status_host_command_pid(host, pid,
				    "remote-status-layout",
				    geometry.UTF8String) == 1,
				    "initial layout before metadata");
			}
			return;
		}
		if (strcmp(verb, "tray"))
			return;
		surfaces = [NSJSONSerialization JSONObjectWithData:
		    [@(argument) dataUsingEncoding:NSUTF8StringEncoding]
		    options:0 error:nil][@"surfaces"];
		if (placed) {
			if (pingtarget > 0 && surfaces.count == 2 &&
			    fabs([surfaces[0][@"height"] doubleValue] -
			    pingtarget) < 0.5) {
				pingtarget = 0;
				dispatch_semaphore_signal(pingsem);
			}
			return;
		}
		if (surfaces.count != 2)
			return;
		layout = [NSMutableArray new];
		for (NSDictionary *item in surfaces) {
			unsigned i;

			require([item[@"raster"] boolValue] &&
			    !item[@"context"] &&
			    ([item[@"axLabel"] isEqual:@"Fallback"] ||
			    [item[@"axLabel"] isEqual:@"Direct"]),
			    "windowless raster metadata/label");
			i = [item[@"axLabel"] isEqual:@"Direct"];
			identities[i] = [item[@"window"]
			    unsignedLongLongValue];
			[layout addObject:@{
				@"window": item[@"window"],
				@"frame": NSStringFromRect(
				    NSMakeRect(1000 + i * 80, 800, 80, 48)),
				@"cell": NSStringFromSize(NSMakeSize(80, 48)),
				@"scale": @1, @"visible": @YES
			}];
		}
		require(identities[0] && identities[1] > UINT32_MAX &&
		    identities[0] != identities[1], "distinct identities");
		placed = 1;
		require(mkd_status_host_command(host, ownername,
		    "remote-layout", test_json_str(layout).UTF8String) == 1,
		    "direct cell layout");
	}
}

static void
checkpaint(IOSurfaceRef surface)
{
	const unsigned char *buf;
	size_t x, y, stride;
	int painted = 0;

	require(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL) ==
	    kIOReturnSuccess, "read rendered frame");
	buf = IOSurfaceGetBaseAddress(surface);
	stride = IOSurfaceGetBytesPerRow(surface);
	for (y = 0; y < 48 && !painted; y++)
		for (x = 0; x < 80 && !painted; x++)
			if (buf[y * stride + x * 4 + 3])
				painted = 1;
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
		kern_return_t result = mkd_status_receive_pixels(
		    pixels, 0, &pid, &identity, &surface, &control);
		unsigned i;

		if (result == MACH_RCV_TIMED_OUT)
			return;
		require(result == KERN_SUCCESS && pid == child &&
		    mkd_status_host_accepts(host, pid, control),
		    "authenticated AppKit frame");
		mach_port_deallocate(mach_task_self(), control);
		require(IOSurfaceGetWidth(surface) == 80 &&
		    IOSurfaceGetHeight(surface) == 48, "rendered cell size");
		checkpaint(surface);
		CFRelease(surface);
		for (i = 0; i < 2; i++)
			if (identity == identities[i])
				seen |= 1u << i;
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
		pid_t spawned = 0;
		dispatch_queue_t ctrlqueue;
		posix_spawn_file_actions_t actions;

		require(argc == 2 ||
		    (argc == 5 && !strcmp(argv[1], "--owner")) ||
		    (argc == 3 && !strcmp(argv[1], "--controller-owner")),
		    "usage: status-transport-app DYLIB");
		if (argc == 3)
			return runcontrollerowner(atoi(argv[2]));
		if (argc == 5) {
			snprintf(service, sizeof(service),
			    "org.makde.panel.status-control.%s",
			    getenv("MKD_PANEL_CHANNEL"));
			return runowner(argc, argv);
		}
		selfpath = argv[0];
		dylibpath = argv[1];
		snprintf(channel, sizeof(channel), "transport-app-%d",
		    getpid());
		require(!setenv("MKD_PANEL_CHANNEL", channel, 1), "channel");
		directory = test_mkdtemp_ns();
		ctrldir = test_mkdtemp_ns();
		require(!setenv("MKD_TEST_STATUS_CONFIG", directory.UTF8String,
		    1), "configuration environment");
		if (!getenv("MKD_ROOT_SOCKET")) {
			NSString *nosock = [directory
			    stringByAppendingPathComponent:@"no-broker.sock"];
			require(!setenv("MKD_ROOT_SOCKET", nosock.UTF8String,
			    1), "broker isolation environment");
		}
		atexit(cleanup);
		pingsem = dispatch_semaphore_create(0);
		pixelclosed = dispatch_semaphore_create(0);
		snprintf(service, sizeof(service),
		    "org.makde.panel.status-control.%s", channel);
		pixels = test_mach_alloc_recv(0);
		host = mkd_status_host_start(service, pixels,
		    ^(pid_t pid, const char *name) {
			require(pid == child, "authenticated app owner");
			snprintf(ownername, sizeof(ownername), "%s", name);
		}, ^(pid_t pid, const char *verb, const char *argument) {
			parentmetadata(pid, verb, argument);
		});
		require(host != NULL && !pipe(tochild) && !pipe(fromchild),
		    "app host endpoint");
		snprintf(readarg, sizeof(readarg), "%d", tochild[0]);
		snprintf(writearg, sizeof(writearg), "%d", fromchild[1]);
		args[0] = argv[0];
		args[1] = "--owner";
		args[2] = readarg;
		args[3] = writearg;
		args[4] = argv[1];
		args[5] = NULL;
		posix_spawn_file_actions_init(&actions);
		posix_spawn_file_actions_addclose(&actions, tochild[1]);
		posix_spawn_file_actions_addclose(&actions, fromchild[0]);
		require(!posix_spawn(&spawned, argv[0], &actions, NULL, args,
		    environ), "spawn AppKit owner");
		__atomic_store_n(&child, spawned, __ATOMIC_RELEASE);
		posix_spawn_file_actions_destroy(&actions);
		close(tochild[0]);
		close(fromchild[1]);
		inputfd = fromchild[0];
		outputfd = tochild[1];
		require(!fcntl(inputfd, F_SETFD, FD_CLOEXEC) &&
		    !fcntl(outputfd, F_SETFD, FD_CLOEXEC),
		    "owner pipe cloexec");
		phases = dispatch_group_create();
		commands = dispatch_queue_create("org.makde.fixture.commands",
		    NULL);
		ctrlqueue = dispatch_queue_create(
		    "org.makde.fixture.controller", NULL);
		dispatch_group_enter(phases);
		dispatch_group_async(phases, ctrlqueue, ^{
			@autoreleasepool {
				checkcontroller();
			}
		});
		dispatch_async(commands, ^{
			@autoreleasepool {
				struct reply response;
				kern_return_t r;

				transfer(inputfd, &response, sizeof(response),
				    0);
				require(response.kind == READY &&
				    response.flags == NATIVE &&
				    response.window > 0,
				    "native fallback before binding");
				retirednumber = (NSInteger)response.window;
				dispatch_sync(dispatch_get_main_queue(), ^{
					pixelsource = dispatch_source_create(
					    DISPATCH_SOURCE_TYPE_MACH_RECV,
					    pixels, 0,
					    dispatch_get_main_queue());
					dispatch_source_set_event_handler(
					    pixelsource, ^{
						parentpixels();
					});
					dispatch_source_set_cancel_handler(
					    pixelsource, ^{
						mkd_status_pixels_close(
						    pixels);
						pixels = MACH_PORT_NULL;
						dispatch_semaphore_signal(
						    pixelclosed);
					});
					dispatch_resume(pixelsource);
				});
				r = mkd_status_offer(child, service,
				    ^int(mach_port_t port, task_t task,
				    int *owned) {
					(void)owned;
					(void)task;
					return instruct(BIND, port).flags ==
					    WINDOWLESS;
				});
				require(r == KERN_SUCCESS, "AppKit offer");
			}
		});
		dispatch_group_notify(phases, dispatch_get_main_queue(), ^{
			mkd_status_host_stop(host);
			puts("PASS: AppKit fallback, pixels, action masks, "
			    "AX/menu, native restoration in a sandbox, and "
			    "controller dedup/re-offer");
			exit(0);
		});
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW,
		    30 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			require(0, "fixture deadline");
		});
		dispatch_main();
	}
}
