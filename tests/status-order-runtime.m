#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <IOSurface/IOSurfaceRef.h>
#include <mach/mach.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../src/menubar/status-pixels.h"
#include "../src/panel/tray-layout.h"

typedef const char *(*Call)(const char *, const char *);
static NSDictionary *group;
static uint64_t ids[3], identities[3];

@interface OrderHostedView : NSView
@end
@implementation OrderHostedView
- (BOOL)mak4OwnTrayView { return YES; }
- (BOOL)mak4WindowlessTrayView { return NO; }
@end

static void
check(int condition, const char *message)
{
	if (!condition)
		@throw [NSException exceptionWithName:@"test" reason:@(message)
		    userInfo:nil];
}

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *context)
{
	NSDictionary *packet;
	NSData *bytes;

	(void)port;
	(void)context;
	if (message != 4 || !data)
		return NULL;
	packet = [NSJSONSerialization JSONObjectWithData:(__bridge NSData *)data
	    options:0 error:nil];
	if ([packet[@"kind"] isEqual:@"tray"]) {
		bytes = [packet[@"message"] dataUsingEncoding:NSUTF8StringEncoding];
		group = [NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil];
	}
	return NULL;
}

/* The fixture owns its defaults domain; an interrupted run can leave saved
 * visibility or positions that would change the order under test. */
static void
forget(void)
{
	NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;

	for (NSString *key in defaults.dictionaryRepresentation)
		if ([key hasPrefix:@"NSStatusItem "])
			[defaults removeObjectForKey:key];
}

static void
pump(BOOL (^ready)(void))
{
	NSDate *end = [NSDate dateWithTimeIntervalSinceNow:3];

	while (!ready() && end.timeIntervalSinceNow > 0)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, true);
	check(ready(), "tray state did not reach its expected boundary");
}

static BOOL
ordered(NSString *expected)
{
	NSMutableString *order = [NSMutableString new];
	double width;

	if ([group[@"surfaces"] count] != expected.length)
		return NO;
	for (NSDictionary *entry in mak4_tray_layout(@[group], 48, &width)) {
		uint64_t identity = [entry[entry[@"raster"] ? @"window" :
		    @"sequence"] unsignedLongLongValue];

		[order appendString:identity == identities[0] ? @"A" :
		    identity == identities[2] ? @"C" :
		    identity == ids[1] && ![entry[@"raster"] boolValue] ? @"B" : @"?"];
	}
	return [order isEqual:expected];
}

static void
verify(Call call, NSString *expected)
{
	NSArray *layout;
	NSMutableString *order = [NSMutableString new];
	double width;
	unsigned rasters = 0, hosted = 0;

	check(!strncmp(call("verify", ""), "PASS:", 5), "runtime verification failed");
	pump(^BOOL { return ordered(expected); });
	if ([group[@"surfaces"] count] != expected.length)
		fprintf(stderr, "expected=%s count=%lu group=%s\n",
		    expected.UTF8String, (unsigned long)[group[@"surfaces"] count],
		    group.description.UTF8String);
	check([group[@"surfaces"] count] == expected.length, "metadata count changed");
	layout = mak4_tray_layout(@[group], 48, &width);
	for (NSDictionary *entry in layout) {
		uint64_t identity = [entry[entry[@"raster"] ? @"window" :
		    @"sequence"] unsignedLongLongValue];

		if (identity == identities[0])
			[order appendString:@"A"];
		else if (identity == identities[2])
			[order appendString:@"C"];
		else {
			check(!entry[@"raster"] && identity == ids[1], "unknown item identity");
			[order appendString:@"B"];
		}
		if ([entry[@"raster"] boolValue])
			++rasters;
		else
			++hosted;
	}
	if (![order isEqual:expected])
		fprintf(stderr, "expected=%s got=%s\n", expected.UTF8String,
		    order.UTF8String);
	check([order isEqual:expected], "renderer conversion changed tray order");
	check(rasters == 2 && hosted == (expected.length == 3), "renderer kinds changed");
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSString *suffix, *directory, *portname;
		NSStatusItem *first, *hosted, *last;
		NSView *view;
		CFMessagePortRef port;
		CFRunLoopSourceRef source;
		CFMessagePortContext context = {0};
		mach_port_t pixels = MACH_PORT_NULL;
		void *library;
		Call call;
		NSDictionary *(*state)(NSStatusItem *);
		NSDictionary *configuration, *arguments;
		NSUserDefaults *defaults;
		NSMutableDictionary *saved;
		NSString *namespace, *firstkey, *lastkey;
		unsigned cycle;
		int result = 1;

		if (argc != 2) {
			fputs("usage: status-order-runtime-test STATUS.dylib\n", stderr);
			return 2;
		}
		suffix = [NSString stringWithFormat:@"order-fixture-%d", getpid()];
		setenv("MAK4_PANEL_CHANNEL", suffix.UTF8String, 1);
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
		portname = [@"org.mak4.panel.host." stringByAppendingString:suffix];
		port = CFMessagePortCreateLocal(NULL, (__bridge CFStringRef)portname,
		    receive, &context, NULL);
		if (!port)
			return 2;
		source = CFMessagePortCreateRunLoopSource(NULL, port, 0);
		CFRunLoopAddSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
		if (mak4_status_pixels_listen([@"org.mak4.panel.status-pixels."
		    stringByAppendingString:suffix].UTF8String, &pixels) != KERN_SUCCESS)
			return 2;
		forget();
		first = [NSStatusBar.systemStatusBar statusItemWithLength:24];
		first.button.title = @"A";
		ids[0] = first.button.window.windowNumber;
		hosted = [NSStatusBar.systemStatusBar statusItemWithLength:24];
		view = [[OrderHostedView alloc] initWithFrame:NSMakeRect(0, 0, 24, 22)];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
		hosted.view = view;
#pragma clang diagnostic pop
		ids[1] = view.window.windowNumber;
		last = [NSStatusBar.systemStatusBar statusItemWithLength:24];
		last.button.title = @"C";
		ids[2] = last.button.window.windowNumber;
		library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		call = library ? dlsym(library, "mak4_menubar_status_call") : NULL;
		state = library ? dlsym(library, "mak4_status_lifecycle_state") : NULL;
		if (!call || !state)
			return 2;
		directory = [NSTemporaryDirectory() stringByAppendingPathComponent:
		    NSUUID.UUID.UUIDString];
		[NSFileManager.defaultManager createDirectoryAtPath:directory
		    withIntermediateDirectories:YES attributes:nil error:nil];
		configuration = @{@"location":@"top", @"thickness":@48,
		    @"integrated":@YES, @"customViews":@YES};
		[[NSJSONSerialization dataWithJSONObject:configuration options:0 error:nil]
		    writeToFile:[directory stringByAppendingPathComponent:@"bar.json"]
		    atomically:YES];
		defaults = NSUserDefaults.standardUserDefaults;
		arguments = [[defaults volatileDomainForName:NSArgumentDomain] copy];
		namespace = NSUUID.UUID.UUIDString;
		firstkey = [@"NSStatusItem Preferred Position " stringByAppendingString:
		    [namespace stringByAppendingString:@"-A"]];
		lastkey = [@"NSStatusItem Preferred Position " stringByAppendingString:
		    [namespace stringByAppendingString:@"-C"]];
		@try {
			check(ids[0] && ids[0] < ids[1] && ids[1] < ids[2],
			    "native item order is unavailable");
			for (cycle = 0; cycle < 3; cycle++) {
				check(!strncmp(call("set", directory.UTF8String), "PASS:", 5),
				    "runtime setup failed");
				call("remote-status-layout", [NSString stringWithFormat:
				    @"%d 1000 -20000 48 1", getpid()].UTF8String);
				identities[0] = [state(first)[@"identity"] unsignedLongLongValue];
				identities[1] = ids[1];
				identities[2] = [state(last)[@"identity"] unsignedLongLongValue];
				check(identities[0] > UINT32_MAX && identities[2] > UINT32_MAX,
				    "buttons did not become windowless");
				verify(call, @"ABC");
				hosted.visible = NO;
				verify(call, @"AC");
				hosted.visible = YES;
				verify(call, @"ABC");
				saved = [arguments mutableCopy] ?: [NSMutableDictionary new];
				saved[firstkey] = @100;
				saved[lastkey] = @50;
				[defaults setVolatileDomain:saved forName:NSArgumentDomain];
				first.autosaveName = [namespace stringByAppendingString:@"-A"];
				last.autosaveName = [namespace stringByAppendingString:@"-C"];
				verify(call, @"CAB");
				first.autosaveName = nil;
				last.autosaveName = nil;
				[defaults setVolatileDomain:arguments ?: @{} forName:NSArgumentDomain];
				verify(call, @"ABC");
				check(!strncmp(call("restore", ""), "PASS:", 5),
				    "native restoration failed");
				pump(^BOOL {
					return first.button.window && view.window && last.button.window;
				});
				check(first.button.window && view.window && last.button.window,
				    "native views did not return to windows");
			}
			puts("PASS: existing mixed status items retain order across three "
			    "renderer conversions; saved positions, hide/show and restoration");
			result = 0;
		} @catch (NSException *exception) {
			fprintf(stderr, "FAIL: %s\n", exception.reason.UTF8String);
		} @finally {
			first.autosaveName = nil;
			last.autosaveName = nil;
			[defaults setVolatileDomain:arguments ?: @{} forName:NSArgumentDomain];
			call("restore", "");
			[NSStatusBar.systemStatusBar removeStatusItem:first];
			[NSStatusBar.systemStatusBar removeStatusItem:hosted];
			[NSStatusBar.systemStatusBar removeStatusItem:last];
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, false);
			forget();
			dlclose(library);
			[NSFileManager.defaultManager removeItemAtPath:directory error:nil];
			CFRunLoopRemoveSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
			CFRelease(source);
			CFMessagePortInvalidate(port);
			CFRelease(port);
			mak4_status_pixels_close(pixels);
		}
		return result;
	}
}
