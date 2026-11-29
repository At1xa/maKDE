#define TEST_APPKIT
#define CHECK(e) do { if (!(e)) @throw [NSException exceptionWithName:@"test" reason:@#e userInfo:nil]; } while (0)
#include "helpers.h"
#include <dlfcn.h>

typedef const char *(*Call)(const char *, const char *);
static NSDictionary *publication;
static unsigned actions, sent, delivered, publications;
static id sender;

@interface MenuAction : NSObject
- (void)invoke:(id)item;
@end
@implementation MenuAction
- (void)invoke:(id)item { sender = item; actions++; }
@end

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *context)
{
	NSDictionary *envelope;

	(void)port; (void)context;
	if (message == 4) {
		envelope = [NSJSONSerialization JSONObjectWithData:
		    (__bridge NSData *)data options:0 error:nil];
		if ([envelope[@"kind"] isEqual:@"menu"]) {
			publications++;
			publication = [NSJSONSerialization JSONObjectWithData:
			    [envelope[@"message"] dataUsingEncoding:NSUTF8StringEncoding]
			    options:0 error:nil];
		}
	}
	return NULL;
}

static void
drain(void)
{
	__block BOOL done = NO;
	dispatch_async(dispatch_get_main_queue(), ^{ done = YES; });
	CHECK(test_pump_runloop_until(^BOOL { return done; }, 2));
}

static Call
variant(NSString *source, const char *dir, const char *tag)
{
	const char prefix[] = "MAK4MenuView_";
	NSMutableData *bytes = [[NSData dataWithContentsOfFile:source] mutableCopy];
	unsigned char *text = bytes.mutableBytes;
	NSUInteger i, patched = 0;
	NSString *path;
	NSTask *sign;
	void *image;

	CHECK(bytes);
	for (i = 0; i + sizeof(prefix) <= bytes.length; i++)
		if (!memcmp(text + i, prefix, sizeof(prefix) - 1)) {
			memcpy(text + i + sizeof(prefix) - 5, tag, 3);
			patched++;
		}
	CHECK(patched);
	path = [@(dir) stringByAppendingPathComponent:[NSString stringWithFormat:@"%s.dylib", tag]];
	CHECK([bytes writeToFile:path atomically:YES]);
	sign = [NSTask new];
	sign.executableURL = [NSURL fileURLWithPath:@"/usr/bin/codesign"];
	sign.arguments = @[@"--force", @"--sign", @"-", path];
	CHECK([sign launchAndReturnError:nil]);
	[sign waitUntilExit];
	CHECK(sign.terminationStatus == 0);
	image = dlopen(path.fileSystemRepresentation, RTLD_NOW | RTLD_LOCAL);
	CHECK(image);
	return (Call)dlsym(image, "mak4_menubar_bar_call");
}

static void
set(Call call, const char *dir, NSString *stem)
{
	NSString *port = [NSString stringWithFormat:@"org.mak4.menu.%@.%d", stem, getpid()];
	const char *reply;

	CHECK(call);
	reply = call("set", dir);
	if (strncmp(reply, "PASS:", 5))
		fprintf(stderr, "%s set: %s", stem.UTF8String, reply);
	CHECK(!strncmp(reply, "PASS:", 5));
	[NSNotificationCenter.defaultCenter
	    postNotificationName:NSApplicationDidBecomeActiveNotification object:NSApp];
	CHECK(test_pump_runloop_until(^BOOL {
		return [[[publication[@"surfaces"] firstObject] objectForKey:@"port"] isEqual:port];
	}, 2));
	CHECK(strstr(call("verify", ""), "nativeTitlesRetired=1") &&
	    strstr(call("verify", ""), "nativeTitleWindows=0"));
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSString *channel, *command;
		char dir[PATH_MAX] = "";
		NSMenu *menu;
		NSMenuItem *action, *disabled;
		MenuAction *target;
		NSSet *windows;
		NSDictionary *surface;
		NSArray *titles;
		NSNumber *identity;
		CFMessagePortRef host = NULL;
		CFRunLoopSourceRef source = NULL;
		Call first = NULL, second = NULL, third = NULL;
		id will, did, published;
		int result = 1;

		if (argc != 2) return 2;
		test_app_init(0);
		channel = [NSString stringWithFormat:@"menu-owner-%d", getpid()];
		setenv("MAK4_PANEL_CHANNEL", channel.UTF8String, 1);
		menu = [NSMenu new];
		menu.autoenablesItems = NO;
		target = [MenuAction new];
		[menu addItemWithTitle:@"Application" action:nil keyEquivalent:@""];
		action = [menu addItemWithTitle:@"Action" action:@selector(invoke:) keyEquivalent:@""];
		action.target = target;
		disabled = [menu addItemWithTitle:@"Disabled" action:@selector(invoke:) keyEquivalent:@""];
		disabled.target = target;
		disabled.enabled = NO;
		NSApp.mainMenu = menu;
		windows = [NSSet setWithArray:NSApp.windows];
		will = [NSNotificationCenter.defaultCenter
		    addObserverForName:NSMenuWillSendActionNotification object:nil queue:nil
		    usingBlock:^(NSNotification *n) { (void)n; sent++; }];
		did = [NSNotificationCenter.defaultCenter
		    addObserverForName:NSMenuDidSendActionNotification object:nil queue:nil
		    usingBlock:^(NSNotification *n) { (void)n; delivered++; }];
		published = [NSDistributedNotificationCenter.defaultCenter
		    addObserverForName:[@"org.mak4.panel.menu-surfaces." stringByAppendingString:channel]
		    object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) {
			publications++;
			publication = [NSJSONSerialization JSONObjectWithData:
			    [note.object dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
		}];
		@try {
			host = CFMessagePortCreateLocal(NULL, (__bridge CFStringRef)
			    [@"org.mak4.panel.host." stringByAppendingString:channel], receive, NULL, NULL);
			CHECK(host);
			source = CFMessagePortCreateRunLoopSource(NULL, host, 0);
			CHECK(source);
			CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopDefaultMode);
			test_mkdtemp(dir, sizeof(dir), "mak4-mbar");
			test_write_bar_json(@(dir), @{@"integrated": @YES, @"thickness": @48, @"clock": @NO});
			first = (Call)dlsym(dlopen(argv[1], RTLD_NOW | RTLD_LOCAL), "mak4_menubar_bar_call");
			set(first, dir, @"menubar-bar");
			CHECK([publication[@"pid"] intValue] == getpid());
			surface = [publication[@"surfaces"] firstObject];
			titles = surface[@"titles"];
			CHECK(titles.count == 3 && [titles[1][@"title"] isEqual:@"Action"] &&
			    [titles[2][@"title"] isEqual:@"Disabled"] &&
			    [titles[1][@"enabled"] boolValue] && ![titles[2][@"enabled"] boolValue] &&
			    [surface[@"height"] doubleValue] == 48 && [surface[@"open"] intValue] == -1 &&
			    [surface[@"window"] unsignedIntValue] > 0);
			identity = surface[@"window"];
			CHECK([[NSSet setWithArray:NSApp.windows] isSubsetOfSet:windows]);
			CHECK(!strncmp(first("remote-layout", test_json_str(@[@{@"window": identity,
			    @"frame": @"{{0, 852}, {300, 48}}", @"popup": @852}]).UTF8String), "PASS:", 5));
			command = [NSString stringWithFormat:@"%@ 1 %.6f", identity,
			    NSProcessInfo.processInfo.systemUptime];
			CHECK(!strcmp(first("remote-open", command.UTF8String), "PASS: menu opening.\n"));
			CHECK(test_pump_runloop_until(^BOOL { return actions == 1; }, 2));
			CHECK(sender == action && sent == 1 && delivered == 1);
			command = [NSString stringWithFormat:@"%@ 2 %.6f", identity,
			    NSProcessInfo.processInfo.systemUptime];
			first("remote-open", command.UTF8String);
			drain();
			CHECK(actions == 1 && !strcmp(first("remote-open", "0 1 0"),
			    "ERROR: no such menu source.\n"));
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
			drain();
			publications = 0;
			action.title = @"Changed";
			CHECK(test_pump_runloop_until(^BOOL {
				return [[publication[@"surfaces"] firstObject][@"titles"][1][@"title"]
				    isEqual:@"Changed"];
			}, 2));
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
			drain();
			CHECK(publications == 1);
			CHECK([[[publication[@"surfaces"] firstObject] objectForKey:@"window"] isEqual:identity]);
			publication = nil;
			second = variant(@(argv[1]), dir, "_vB");
			set(second, dir, @"_vB");
			CHECK(!strcmp(first("remote-open", command.UTF8String), "ERROR: no such menu source.\n"));
			publication = nil;
			third = variant(@(argv[1]), dir, "_vC");
			set(third, dir, @"_vC");
			CHECK(!strcmp(second("remote-open", command.UTF8String), "ERROR: no such menu source.\n"));
			third("restore", "");
			CHECK(!strcmp(third("remote-open", command.UTF8String), "ERROR: no such menu source.\n"));
			CHECK(test_pump_runloop_until(^BOOL {
				return [publication[@"end"] intValue] == -1 &&
				    [publication[@"surfaces"] count] == 0;
			}, 2));
			CHECK(NSApp.mainMenu == menu && actions == 1 &&
			    [[NSSet setWithArray:NSApp.windows] isSubsetOfSet:windows]);
			puts("PASS: windowless menu owner publishes titles, routes host actions, rejects disabled/stale sources, replaces builds and restores without preview windows");
			result = 0;
		} @catch (NSException *error) {
			fprintf(stderr, "FAIL: %s\n", error.reason.UTF8String);
		} @finally {
			if (third) third("restore", "");
			if (second) second("restore", "");
			if (first) first("restore", "");
			[NSNotificationCenter.defaultCenter removeObserver:will];
			[NSNotificationCenter.defaultCenter removeObserver:did];
			[NSDistributedNotificationCenter.defaultCenter removeObserver:published];
			if (source) {
				CFRunLoopRemoveSource(CFRunLoopGetMain(), source, kCFRunLoopDefaultMode);
				CFRelease(source);
			}
			if (host) { CFMessagePortInvalidate(host); CFRelease(host); }
			if (dir[0]) test_rmtree(dir);
		}
		return result;
	}
}
