#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../src/menubar/status-pixels.h"

typedef const char *(*Call)(const char *, const char *);

@interface NSStatusItem (CreatedFixture)
- (NSScreen *)screen;
- (NSRect)_approximatedWindowFrame;
- (instancetype)_initWithStatusBar:(NSStatusBar *)bar
    length:(double)length priority:(NSInteger)priority
    systemInsertOrder:(NSInteger)order
          activeItem:(NSStatusItem *)activeItem;
@end

@interface CreatedSubclass : NSStatusItem
@end
@implementation CreatedSubclass
@end

static NSStatusItem *
createitem(int subclass)
{
	if (subclass)
		return [[CreatedSubclass alloc]
		    _initWithStatusBar:NSStatusBar.systemStatusBar
		    length:80 priority:1000 systemInsertOrder:0 activeItem:nil];
	return [NSStatusBar.systemStatusBar statusItemWithLength:80];
}

static void
require(int value, NSString *reason)
{
	if (!value)
		@throw [NSException exceptionWithName:@"StatusCreated"
		                               reason:reason
		                             userInfo:nil];
}

static void
pump(int (^ready)(void))
{
	NSDate *deadline = [NSDate dateWithTimeIntervalSinceNow:3];

	while (!ready() && deadline.timeIntervalSinceNow > 0)
		[NSRunLoop.mainRunLoop
		    runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
	require(ready(), @"timed out waiting for status publication");
}

static NSString *
encode(id value)
{
	return [[NSString alloc]
	    initWithData:[NSJSONSerialization dataWithJSONObject:value
	                                                 options:0
	                                                   error:nil]
	        encoding:NSUTF8StringEncoding];
}

@interface CreatedAction : NSObject
@property unsigned presses;
- (void)press:(id)sender;
@end
@implementation CreatedAction
- (void)press:(id)sender
{
	(void)sender;
	++_presses;
}
@end

int
main(int argc, char **argv)
{
	@autoreleasepool {
		Call call = NULL;
		void *library;
		NSString *directory, *notification, *service, *layout,
		    *message;
		NSStatusItem *item = nil;
		NSStatusItem *unbound = nil;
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

		if ((argc != 2 && (argc != 3 ||
		    strcmp(argv[2], "subclass"))) ||
		    !getenv("MAK4_PANEL_CHANNEL"))
			return 2;
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		           NSApplicationActivationPolicyProhibited];
		directory = [NSTemporaryDirectory()
		    stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
		[NSFileManager.defaultManager createDirectoryAtPath:directory
		                        withIntermediateDirectories:YES
		                                         attributes:nil
		                                              error:nil];
		@try {
			library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
			require(library != NULL, @"runtime load failed");
			call =
			    (Call)dlsym(library, "mak4_menubar_status_call");
			require(call != NULL, @"runtime entry missing");
			[encode(@{
				@"location" : @"top",
				@"thickness" : @48,
				@"integrated" : @YES,
				@"customViews" : @YES
			}) writeToFile:
			        [directory stringByAppendingPathComponent:
			            @"bar.json"]
			    atomically:YES encoding:NSUTF8StringEncoding
			    error:nil];
			require(!strncmp(call("set", directory.UTF8String),
			    "PASS:", 5),
			    @"unbound runtime start failed");
			unbound = [NSStatusBar.systemStatusBar
			    statusItemWithLength:80];
			field = class_getInstanceVariable(NSStatusItem.class,
			    "_fWindow");
			require(object_getIvar(unbound, field) &&
			    unbound.button.window,
			    @"absent host retired the native constructor");
			[NSStatusBar.systemStatusBar removeStatusItem:unbound];
			unbound = nil;
			require(!strncmp(call("restore", ""), "PASS:", 5),
			    @"unbound runtime restoration failed");
			require(strstr(call("verify", ""), "observers=0,") != NULL,
			    @"restored runtime still reports observers");
			for (cycle = 0; cycle < 3; cycle++) {
				require(!strncmp(call("set", directory.UTF8String),
				    "PASS:", 5), @"repeated unbound setup failed");
				require(!strncmp(call("restore", ""), "PASS:", 5),
				    @"repeated unbound restore failed");
				require(strstr(call("verify", ""),
				    "observers=0,") != NULL,
				    @"observer count accumulated across setup");
			}
			service =
			    [NSString stringWithFormat:
			                  @"org.mak4.panel.status-pixels.%s",
			                  getenv("MAK4_PANEL_CHANNEL")];
			require(mak4_status_pixels_listen(service.UTF8String,
			                                  &receiver) ==
			            KERN_SUCCESS,
			        @"pixel receiver unavailable");
			notification =
			    [NSString stringWithFormat:
			                  @"org.mak4.panel.tray-surfaces.%s",
			                  getenv("MAK4_PANEL_CHANNEL")];
			observer = [NSDistributedNotificationCenter
			                .defaultCenter
			    addObserverForName:notification
			                object:nil
			                 queue:NSOperationQueue.mainQueue
			            usingBlock:^(NSNotification *note) {
				      NSDictionary *data = [NSJSONSerialization
				          JSONObjectWithData:
				              [note.object
				                  dataUsingEncoding:
				                      NSUTF8StringEncoding]
				                     options:0
				                       error:nil];
				      if ([data[@"pid"] intValue] == getpid())
					      metadata = data[@"surfaces"];
			            }];
			require(!strncmp(call("set", directory.UTF8String),
			                 "PASS:", 5),
			        @"runtime start failed");
			windows = [NSSet setWithArray:NSApp.windows];
			item = createitem(argc == 3);
			sceneIdentifier = class_getInstanceVariable(
			    object_getClass(item), "_sceneIdentifier");
			item.visible = YES;
			button = item.button;
			button.title = @"Created";
			button.target = action;
			button.action = @selector(press:);
			field = class_getInstanceVariable(NSStatusItem.class,
			                                  "_fWindow");
			require(!object_getIvar(item, field) && !button.window,
			        @"new item created a native status window");
			require(!sceneIdentifier ||
			    !object_getIvar(item, sceneIdentifier),
			    @"new item requested a native status scene");
			message = [NSString
			    stringWithFormat:@"%d 0 0 48 1", getpid()];
			call("remote-status-layout", message.UTF8String);
			pump(^int {
			  return metadata.count == 1;
			});
			expected =
			    [metadata[0][@"window"] unsignedLongLongValue];
			require(expected > UINT32_MAX,
			        @"item identity depends on a window ID");
			layout = encode(@[ @{
				@"window" : @(expected),
				@"frame" : NSStringFromRect(
				    NSMakeRect(1000, 800, 80, 48)),
				@"visible" : @YES,
				@"scale" : @1
			} ]);
			call("remote-layout", layout.UTF8String);
			require(NSEqualRects([item _approximatedWindowFrame],
			    NSMakeRect(1000, 800, 80, 48)),
			    @"native frame reader ignored the published slot");
			screen = [item screen];
			require(screen && NSIntersectsRect(screen.frame,
			    NSMakeRect(1000, 800, 80, 48)),
			    @"native screen differs from slot");
			pump(^int {
			  return surface || mak4_status_receive_pixels(
				                receiver, 0, &owner, &identity,
				                &surface, NULL) ==
			         KERN_SUCCESS;
			});
			require(
			    identity == expected && owner == getpid() &&
			        IOSurfaceGetWidth(surface) == 80,
			    @"created item did not publish its slot pixels");
			CFRelease(surface);
			surface = NULL;
			message = [NSString
			    stringWithFormat:@"%llu 1 10 24 1 0", expected];
			call("remote-input", message.UTF8String);
			message = [NSString
			    stringWithFormat:@"%llu 2 10 24 1.1 0", expected];
			call("remote-input", message.UTF8String);
			require(action.presses == 1,
			        @"created item's action did not fire once");
			require([[NSSet setWithArray:NSApp.windows]
			            isEqual:windows],
			        @"created item allocated a source window");
			require(!strncmp(call("restore", ""), "PASS:", 5),
			        @"native restoration failed");
			require(strstr(call("verify", ""), "observers=0,") != NULL,
			    @"item observers survived native restoration");
			require(item.button == button && button.window &&
			            object_getIvar(item, field) ==
			                button.window,
			        @"restoration did not preserve the original "
			        @"button");
			require(!sceneIdentifier ||
			    object_getIvar(item, sceneIdentifier),
			    @"restoration did not request a native status scene");
			puts("PASS: post-start item has no native window; "
			     "pixels and actions use an opaque identity; "
			     "native button restores");
			result = 0;
		} @catch (NSException *exception) {
			fprintf(stderr, "FAIL: %s\n",
			        exception.reason.UTF8String);
		} @finally {
			if (call)
				call("restore", "");
			if (item)
				[NSStatusBar.systemStatusBar
				    removeStatusItem:item];
			if (unbound)
				[NSStatusBar.systemStatusBar
				    removeStatusItem:unbound];
			if (surface)
				CFRelease(surface);
			if (observer)
				[NSDistributedNotificationCenter.defaultCenter
				    removeObserver:observer];
			if (MACH_PORT_VALID(receiver))
				mak4_status_pixels_close(receiver);
			[NSFileManager.defaultManager
			    removeItemAtPath:directory
			               error:nil];
		}
		return result;
	}
}
