#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef const char *(*Call)(const char *, const char *);
static NSDictionary *publication;
static unsigned actions, sent, delivered;
static id sender;

#define CHECK(e) do { if (!(e)) @throw [NSException \
    exceptionWithName:@"test" reason:@#e userInfo:nil]; } while (0)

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

	(void)port;
	(void)context;
	if (message == 4) {
		envelope = [NSJSONSerialization JSONObjectWithData:
		    (__bridge NSData *)data options:0 error:nil];
		if ([envelope[@"kind"] isEqual:@"menu"])
			publication = [NSJSONSerialization JSONObjectWithData:
			    [envelope[@"message"] dataUsingEncoding:NSUTF8StringEncoding]
			    options:0 error:nil];
	}
	return NULL;
}

static void
until(BOOL (^ready)(void))
{
	CFAbsoluteTime deadline = CFAbsoluteTimeGetCurrent() + 2;

	while (!ready() && CFAbsoluteTimeGetCurrent() < deadline)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .001, true);
	CHECK(ready());
}

static void
drain(void)
{
	__block BOOL done = NO;

	dispatch_async(dispatch_get_main_queue(), ^{ done = YES; });
	until(^BOOL { return done; });
}

static NSString *
encode(id value)
{
	NSData *data = [NSJSONSerialization dataWithJSONObject:value
	    options:0 error:nil];

	CHECK(data);
	return [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
}

static Call
variant(NSString *source, NSString *directory, const char *tag)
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
	path = [directory stringByAppendingPathComponent:
	    [NSString stringWithFormat:@"%s.dylib", tag]];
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
set(Call call, NSString *directory, NSString *stem)
{
	NSString *port = [NSString stringWithFormat:@"org.mak4.menu.%@.%d",
	    stem, getpid()];
	const char *reply;

	CHECK(call);
	reply = call("set", directory.UTF8String);
	if (strncmp(reply, "PASS:", 5))
		fprintf(stderr, "%s set: %s", stem.UTF8String, reply);
	CHECK(!strncmp(reply, "PASS:", 5));
	[NSNotificationCenter.defaultCenter
	    postNotificationName:NSApplicationDidBecomeActiveNotification object:NSApp];
	until(^BOOL { return [[[publication[@"surfaces"] firstObject]
	    objectForKey:@"port"] isEqual:port]; });
	CHECK(strstr(call("verify", ""), "nativeTitlesRetired=1"));
	CHECK(strstr(call("verify", ""), "nativeTitleWindows=0"));
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSString *channel, *directory = nil;
		NSMenu *menu;
		NSMenuItem *action, *disabled;
		MenuAction *target;
		NSSet *windows;
		NSDictionary *surface;
		NSArray *titles;
		NSNumber *identity;
		NSString *command;
		CFMessagePortRef host = NULL;
		CFRunLoopSourceRef source = NULL;
		Call first = NULL, second = NULL, third = NULL;
		id will, did, published;
		int result = 1;

		if (argc != 2)
			return 2;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		channel = [NSString stringWithFormat:@"menu-owner-%d", getpid()];
		setenv("MAK4_PANEL_CHANNEL", channel.UTF8String, 1);
		menu = [NSMenu new];
		menu.autoenablesItems = NO;
		target = [MenuAction new];
		[menu addItemWithTitle:@"Application" action:nil keyEquivalent:@""];
		action = [menu addItemWithTitle:@"Action" action:@selector(invoke:)
		    keyEquivalent:@""];
		action.target = target;
		disabled = [menu addItemWithTitle:@"Disabled" action:@selector(invoke:)
		    keyEquivalent:@""];
		disabled.target = target;
		disabled.enabled = NO;
		NSApp.mainMenu = menu;
		windows = [NSSet setWithArray:NSApp.windows];
		will = [NSNotificationCenter.defaultCenter
		    addObserverForName:NSMenuWillSendActionNotification object:nil
		    queue:nil usingBlock:^(NSNotification *note) {
			(void)note;
			sent++;
		    }];
		did = [NSNotificationCenter.defaultCenter
		    addObserverForName:NSMenuDidSendActionNotification object:nil
		    queue:nil usingBlock:^(NSNotification *note) {
			(void)note;
			delivered++;
		    }];
		published = [NSDistributedNotificationCenter.defaultCenter
		    addObserverForName:[@"org.mak4.panel.menu-surfaces." stringByAppendingString:channel]
		    object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) {
			publication = [NSJSONSerialization JSONObjectWithData:
			    [note.object dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
		    }];
		@try {
			host = CFMessagePortCreateLocal(NULL, (__bridge CFStringRef)
			    [@"org.mak4.panel.host." stringByAppendingString:channel],
			    receive, NULL, NULL);
			CHECK(host);
			source = CFMessagePortCreateRunLoopSource(NULL, host, 0);
			CHECK(source);
			CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopDefaultMode);
			directory = [NSTemporaryDirectory()
			    stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
			CHECK([NSFileManager.defaultManager createDirectoryAtPath:directory
			    withIntermediateDirectories:YES attributes:nil error:nil]);
			CHECK([@"{\"integrated\":true,\"thickness\":48,\"clock\":false}"
			    writeToFile:[directory stringByAppendingPathComponent:@"bar.json"]
			    atomically:YES encoding:NSUTF8StringEncoding error:nil]);
			first = (Call)dlsym(dlopen(argv[1], RTLD_NOW | RTLD_LOCAL),
			    "mak4_menubar_bar_call");
			set(first, directory, @"menubar-bar");
			CHECK([publication[@"pid"] intValue] == getpid());
			surface = [publication[@"surfaces"] firstObject];
			titles = surface[@"titles"];
			CHECK(titles.count == 3);
			CHECK([titles[1][@"title"] isEqual:@"Action"]);
			CHECK([titles[2][@"title"] isEqual:@"Disabled"]);
			CHECK([titles[1][@"enabled"] boolValue]);
			CHECK(![titles[2][@"enabled"] boolValue]);
			CHECK([surface[@"height"] doubleValue] == 48);
			CHECK([surface[@"open"] intValue] == -1);
			CHECK([surface[@"window"] unsignedIntValue] > 0);
			identity = surface[@"window"];
			CHECK([[NSSet setWithArray:NSApp.windows] isSubsetOfSet:windows]);
			CHECK(!strncmp(first("remote-layout", encode(@[@{@"window":identity,
			    @"frame":@"{{0, 852}, {300, 48}}", @"popup":@852}]).UTF8String),
			    "PASS:", 5));
			command = [NSString stringWithFormat:@"%@ 1 %.6f", identity,
			    NSProcessInfo.processInfo.systemUptime];
			CHECK(!strcmp(first("remote-open", command.UTF8String),
			    "PASS: menu opening.\n"));
			until(^BOOL { return actions == 1; });
			CHECK(sender == action && sent == 1 && delivered == 1);
			command = [NSString stringWithFormat:@"%@ 2 %.6f", identity,
			    NSProcessInfo.processInfo.systemUptime];
			first("remote-open", command.UTF8String);
			drain();
			CHECK(actions == 1);
			CHECK(!strcmp(first("remote-open", "0 1 0"),
			    "ERROR: no such menu source.\n"));
			action.title = @"Changed";
			until(^BOOL { return [[publication[@"surfaces"] firstObject]
			    [@"titles"][1][@"title"] isEqual:@"Changed"]; });
			CHECK([[[publication[@"surfaces"] firstObject] objectForKey:@"window"]
			    isEqual:identity]);
			publication = nil;
			second = variant(@(argv[1]), directory, "_vB");
			set(second, directory, @"_vB");
			CHECK(!strcmp(first("remote-open", command.UTF8String),
			    "ERROR: no such menu source.\n"));
			publication = nil;
			third = variant(@(argv[1]), directory, "_vC");
			set(third, directory, @"_vC");
			CHECK(!strcmp(second("remote-open", command.UTF8String),
			    "ERROR: no such menu source.\n"));
			third("restore", "");
			CHECK(!strcmp(third("remote-open", command.UTF8String),
			    "ERROR: no such menu source.\n"));
			until(^BOOL { return [publication[@"end"] intValue] == -1 &&
			    [publication[@"surfaces"] count] == 0; });
			CHECK(NSApp.mainMenu == menu && actions == 1);
			CHECK([[NSSet setWithArray:NSApp.windows] isSubsetOfSet:windows]);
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
			if (directory) [NSFileManager.defaultManager removeItemAtPath:directory error:nil];
		}
		return result;
	}
}
