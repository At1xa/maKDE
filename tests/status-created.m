#define TEST_APPKIT
#define REQUIRE(e, msg) do { if (!(e)) @throw [NSException exceptionWithName:@"StatusCreated" reason:@(msg) userInfo:nil]; } while (0)
#include "helpers.h"
#include <dlfcn.h>
#include <objc/runtime.h>
#include <stdint.h>
#include "../src/menubar/status-pixels.h"

typedef const char *(*Call)(const char *, const char *);

@interface NSStatusItem (CreatedFixture)
- (NSScreen *)screen;
- (NSRect)_approximatedWindowFrame;
- (instancetype)_initWithStatusBar:(NSStatusBar *)bar length:(double)length
    priority:(NSInteger)priority systemInsertOrder:(NSInteger)order activeItem:(NSStatusItem *)activeItem;
@end

@interface CreatedSubclass : NSStatusItem
@end
@implementation CreatedSubclass
@end

@interface CreatedAction : NSObject
@property unsigned presses;
- (void)press:(id)sender;
@end
@implementation CreatedAction
- (void)press:(id)sender { (void)sender; ++_presses; }
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		Call call = NULL;
		void *library;
		char dir[PATH_MAX] = "";
		NSString *notification, *service, *layout, *message;
		NSStatusItem *item = nil, *unbound = nil;
		NSStatusBarButton *button;
		NSScreen *screen;
		CreatedAction *action = [CreatedAction new];
		NSSet *windows;
		Ivar field, sceneIdentifier;
		id observer = nil;
		mach_port_t receiver = MACH_PORT_NULL;
		__block NSArray *metadata = nil;
		__block IOSurfaceRef surface = NULL;
		__block uint64_t identity = 0;
		__block pid_t owner = 0;
		uint64_t expected;
		unsigned cycle;
		int result = 1;

		if ((argc != 2 && (argc != 3 || strcmp(argv[2], "subclass"))) ||
		    !getenv("MAK4_PANEL_CHANNEL"))
			return 2;
		test_app_init(0);
		test_mkdtemp(dir, sizeof(dir), "mak4-created");
		@try {
			library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
			REQUIRE(library != NULL, "runtime load failed");
			call = (Call)dlsym(library, "mak4_menubar_status_call");
			REQUIRE(call != NULL, "runtime entry missing");
			test_write_bar_json(@(dir), @{
				@"location": @"top", @"thickness": @48,
				@"integrated": @YES, @"customViews": @YES
			});
			REQUIRE(!strncmp(call("set", dir), "PASS:", 5), "unbound runtime start failed");
			unbound = [NSStatusBar.systemStatusBar statusItemWithLength:80];
			field = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
			REQUIRE(object_getIvar(unbound, field) && unbound.button.window,
			    "absent host retired the native constructor");
			[NSStatusBar.systemStatusBar removeStatusItem:unbound];
			unbound = nil;
			REQUIRE(!strncmp(call("restore", ""), "PASS:", 5), "unbound runtime restoration failed");
			REQUIRE(strstr(call("verify", ""), "observers=0,") != NULL,
			    "restored runtime still reports observers");
			for (cycle = 0; cycle < 3; cycle++) {
				REQUIRE(!strncmp(call("set", dir), "PASS:", 5), "repeated unbound setup failed");
				REQUIRE(!strncmp(call("restore", ""), "PASS:", 5), "repeated unbound restore failed");
				REQUIRE(strstr(call("verify", ""), "observers=0,") != NULL,
				    "observer count accumulated across setup");
			}
			service = [NSString stringWithFormat:@"org.mak4.panel.status-pixels.%s",
			    getenv("MAK4_PANEL_CHANNEL")];
			REQUIRE(mak4_status_pixels_listen(service.UTF8String, &receiver) == KERN_SUCCESS,
			    "pixel receiver unavailable");
			notification = [NSString stringWithFormat:@"org.mak4.panel.tray-surfaces.%s",
			    getenv("MAK4_PANEL_CHANNEL")];
			observer = [NSDistributedNotificationCenter.defaultCenter
			    addObserverForName:notification object:nil queue:NSOperationQueue.mainQueue
			    usingBlock:^(NSNotification *note) {
				NSDictionary *data = [NSJSONSerialization JSONObjectWithData:
				    [note.object dataUsingEncoding:NSUTF8StringEncoding] options:0 error:nil];
				if ([data[@"pid"] intValue] == getpid())
					metadata = data[@"surfaces"];
			}];
			REQUIRE(!strncmp(call("set", dir), "PASS:", 5), "runtime start failed");
			windows = [NSSet setWithArray:NSApp.windows];
			item = argc == 3
			    ? [[CreatedSubclass alloc] _initWithStatusBar:NSStatusBar.systemStatusBar
			          length:80 priority:1000 systemInsertOrder:0 activeItem:nil]
			    : [NSStatusBar.systemStatusBar statusItemWithLength:80];
			sceneIdentifier = class_getInstanceVariable(object_getClass(item), "_sceneIdentifier");
			item.visible = YES;
			button = item.button;
			button.title = @"Created";
			button.target = action;
			button.action = @selector(press:);
			field = class_getInstanceVariable(NSStatusItem.class, "_fWindow");
			REQUIRE(!object_getIvar(item, field) && !button.window,
			    "new item created a native status window");
			REQUIRE(!sceneIdentifier || !object_getIvar(item, sceneIdentifier),
			    "new item requested a native status scene");
			message = [NSString stringWithFormat:@"%d 0 0 48 1", getpid()];
			call("remote-status-layout", message.UTF8String);
			REQUIRE(test_pump_runloop_until(^BOOL{ return metadata.count == 1; }, 3),
			    "timed out waiting for status publication");
			expected = [metadata[0][@"window"] unsignedLongLongValue];
			REQUIRE(expected > UINT32_MAX, "item identity depends on a window ID");
			layout = test_json_str(@[@{
				@"window": @(expected),
				@"frame": NSStringFromRect(NSMakeRect(1000, 800, 80, 48)),
				@"visible": @YES, @"scale": @1
			}]);
			call("remote-layout", layout.UTF8String);
			REQUIRE(NSEqualRects([item _approximatedWindowFrame], NSMakeRect(1000, 800, 80, 48)),
			    "native frame reader ignored the published slot");
			screen = [item screen];
			REQUIRE(screen && NSIntersectsRect(screen.frame, NSMakeRect(1000, 800, 80, 48)),
			    "native screen differs from slot");
			REQUIRE(test_pump_runloop_until(^BOOL{
				return surface || mak4_status_receive_pixels(receiver, 0,
				    &owner, &identity, &surface, NULL) == KERN_SUCCESS;
			}, 3), "timed out waiting for status publication");
			REQUIRE(identity == expected && owner == getpid() && IOSurfaceGetWidth(surface) == 80,
			    "created item did not publish its slot pixels");
			CFRelease(surface);
			surface = NULL;
			call("remote-input", [NSString stringWithFormat:@"%llu 1 10 24 1 0", expected].UTF8String);
			call("remote-input", [NSString stringWithFormat:@"%llu 2 10 24 1.1 0", expected].UTF8String);
			REQUIRE(action.presses == 1, "created item's action did not fire once");
			REQUIRE([[NSSet setWithArray:NSApp.windows] isEqual:windows],
			    "created item allocated a source window");
			REQUIRE(!strncmp(call("restore", ""), "PASS:", 5), "native restoration failed");
			REQUIRE(strstr(call("verify", ""), "observers=0,") != NULL,
			    "item observers survived native restoration");
			REQUIRE(item.button == button && button.window && object_getIvar(item, field) == button.window,
			    "restoration did not preserve the original button");
			REQUIRE(!sceneIdentifier || object_getIvar(item, sceneIdentifier),
			    "restoration did not request a native status scene");
			puts("PASS: post-start item has no native window; "
			     "pixels and actions use an opaque identity; "
			     "native button restores");
			result = 0;
		} @catch (NSException *exception) {
			fprintf(stderr, "FAIL: %s\n", exception.reason.UTF8String);
		} @finally {
			if (call) call("restore", "");
			if (item) [NSStatusBar.systemStatusBar removeStatusItem:item];
			if (unbound) [NSStatusBar.systemStatusBar removeStatusItem:unbound];
			if (surface) CFRelease(surface);
			if (observer) [NSDistributedNotificationCenter.defaultCenter removeObserver:observer];
			if (MACH_PORT_VALID(receiver)) mak4_status_pixels_close(receiver);
			if (dir[0]) test_rmtree(dir);
		}
		return result;
	}
}
