#define TEST_APPKIT
#define CHECK(e) do { if (!(e)) @throw [NSException exceptionWithName:@"test" reason:@#e userInfo:nil]; } while (0)
#include "helpers.h"
#include <dlfcn.h>
#include <IOSurface/IOSurfaceRef.h>
#include <mach/mach.h>
#include <stdint.h>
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

static CFDataRef
receive(CFMessagePortRef port, SInt32 message, CFDataRef data, void *context)
{
	NSDictionary *packet;
	NSData *bytes;

	(void)port; (void)context;
	if (message != 4 || !data) return NULL;
	packet = [NSJSONSerialization JSONObjectWithData:(__bridge NSData *)data options:0 error:nil];
	if ([packet[@"kind"] isEqual:@"tray"]) {
		bytes = [packet[@"message"] dataUsingEncoding:NSUTF8StringEncoding];
		group = [NSJSONSerialization JSONObjectWithData:bytes options:0 error:nil];
	}
	return NULL;
}

static void
forget(void)
{
	NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;

	for (NSString *key in defaults.dictionaryRepresentation)
		if ([key hasPrefix:@"NSStatusItem "])
			[defaults removeObjectForKey:key];
}

static void
verify_mixed_layout(void)
{
	NSDictionary *hosted = @{@"window": @8, @"length": @24, @"sequence": @1};
	NSDictionary *raster = @{@"window": @(UINT64_MAX), @"length": @22,
	    @"sequence": @2, @"raster": @YES};
	NSMutableArray *groups = [@[@{@"pid": @17, @"surfaces": @[raster, NSNull.null, hosted]}] mutableCopy];
	double width;
	NSArray *layout = mak4_tray_layout(groups, 48, &width);

	CHECK(layout.count == 2 && width == 64);
	CHECK([layout[0][@"key"] isEqual:@"tray/17/8"] && !layout[0][@"raster"]);
	CHECK([layout[1][@"key"] isEqual:@"tray/17/18446744073709551615"]);
	CHECK(!hosted[@"pid"] && !raster[@"x"]);
	mak4_tray_add_keyboard(groups, 1);
	mak4_tray_add_keyboard(groups, 1);
	CHECK(groups.count == 2);
	layout = mak4_tray_layout(groups, 48, &width);
	CHECK(layout.count == 3 && [layout[0][@"applet"] isEqual:@"keyboard"]);
}

static BOOL
ordered(NSString *expected)
{
	NSArray *layout;
	double width;
	NSUInteger i;

	if ([group[@"surfaces"] count] != expected.length)
		return NO;
	layout = mak4_tray_layout(@[group], 48, &width);
	if (layout.count != expected.length)
		return NO;
	for (i = 0; i < expected.length; i++) {
		NSDictionary *entry = layout[i];
		unsigned slot = [expected characterAtIndex:i] - 'A';
		uint64_t identity = [entry[@"window"] unsignedLongLongValue];
		NSString *key = [NSString stringWithFormat:@"tray/%d/%llu", getpid(), identity];

		if (![entry[@"raster"] boolValue] || identity != identities[slot] ||
		    ![entry[@"key"] isEqual:key])
			return NO;
	}
	return YES;
}

static void
verify(Call call, NSString *expected)
{
	CHECK(!strncmp(call("verify", ""), "PASS:", 5));
	if (!test_pump_runloop_until(^BOOL { return ordered(expected); }, 3)) {
		fprintf(stderr, "expected=%s group=%s\n", expected.UTF8String,
		    group.description.UTF8String);
		CHECK(0);
	}
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSString *suffix, *portname, *ns, *firstkey, *lastkey;
		char dir[PATH_MAX] = "";
		NSStatusItem *first, *hosted, *last;
		NSView *view;
		CFMessagePortRef port;
		CFRunLoopSourceRef source;
		CFMessagePortContext context = {0};
		mach_port_t pixels = MACH_PORT_NULL;
		void *library;
		Call call;
		NSDictionary *(*state)(NSStatusItem *);
		NSDictionary *arguments;
		NSUserDefaults *defaults;
		NSMutableDictionary *saved;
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
		port = CFMessagePortCreateLocal(NULL, (__bridge CFStringRef)portname, receive, &context, NULL);
		if (!port) return 2;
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
		test_status_set_view(hosted, view);
		ids[1] = view.window.windowNumber;
		last = [NSStatusBar.systemStatusBar statusItemWithLength:24];
		last.button.title = @"C";
		ids[2] = last.button.window.windowNumber;
		library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		call = library ? dlsym(library, "mak4_menubar_status_call") : NULL;
		state = library ? dlsym(library, "mak4_status_lifecycle_state") : NULL;
		if (!call || !state) return 2;
		test_mkdtemp(dir, sizeof(dir), "mak4-order");
		test_write_bar_json(@(dir), @{
			@"location": @"top", @"thickness": @48,
			@"integrated": @YES, @"customViews": @YES
		});
		defaults = NSUserDefaults.standardUserDefaults;
		arguments = [[defaults volatileDomainForName:NSArgumentDomain] copy];
		ns = NSUUID.UUID.UUIDString;
		firstkey = [@"NSStatusItem Preferred Position " stringByAppendingString:
		    [ns stringByAppendingString:@"-A"]];
		lastkey = [@"NSStatusItem Preferred Position " stringByAppendingString:
		    [ns stringByAppendingString:@"-C"]];
		@try {
			verify_mixed_layout();
			CHECK(ids[0] && ids[0] < ids[1] && ids[1] < ids[2]);
			for (cycle = 0; cycle < 3; cycle++) {
				CHECK(!strncmp(call("set", dir), "PASS:", 5));
				call("remote-status-layout", [NSString stringWithFormat:
				    @"%d 1000 -20000 48 1", getpid()].UTF8String);
				identities[0] = [state(first)[@"identity"] unsignedLongLongValue];
				identities[1] = [state(hosted)[@"identity"] unsignedLongLongValue];
				identities[2] = [state(last)[@"identity"] unsignedLongLongValue];
				CHECK(identities[0] > UINT32_MAX && identities[1] > UINT32_MAX &&
				    identities[2] > UINT32_MAX);
				verify(call, @"ABC");
				hosted.visible = NO;
				verify(call, @"AC");
				hosted.visible = YES;
				verify(call, @"ABC");
				saved = [arguments mutableCopy] ?: [NSMutableDictionary new];
				saved[firstkey] = @100;
				saved[lastkey] = @50;
				[defaults setVolatileDomain:saved forName:NSArgumentDomain];
				first.autosaveName = [ns stringByAppendingString:@"-A"];
				last.autosaveName = [ns stringByAppendingString:@"-C"];
				verify(call, @"CAB");
				first.autosaveName = nil;
				last.autosaveName = nil;
				[defaults setVolatileDomain:arguments ?: @{} forName:NSArgumentDomain];
				verify(call, @"ABC");
				CHECK(!strncmp(call("restore", ""), "PASS:", 5));
				CHECK(test_pump_runloop_until(^BOOL {
					return first.button.window && view.window && last.button.window;
				}, 3));
				CHECK(first.button.window && view.window && last.button.window);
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
			if (dir[0]) test_rmtree(dir);
			CFRunLoopRemoveSource(CFRunLoopGetMain(), source, kCFRunLoopCommonModes);
			CFRelease(source);
			CFMessagePortInvalidate(port);
			CFRelease(port);
			mak4_status_pixels_close(pixels);
		}
		return result;
	}
}
