#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef const char *(*Call)(const char *, const char *);

@interface FixtureNSHostingView : NSView
@property unsigned presses;
@property NSPoint point;
@end
@implementation FixtureNSHostingView
- (void)mouseDown:(NSEvent *)event
{
	if (self.window) {
		++_presses;
		_point = [self convertPoint:event.locationInWindow
		    fromView:nil];
	}
}
@end

static void
require(int value, const char *message)
{
	if (value)
		return;
	fprintf(stderr, "status-window-input: %s\n", message);
	exit(1);
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		NSStatusItem *item;
		FixtureNSHostingView *view;
		NSWindow *native, *source;
		NSView *parent;
		NSString *directory, *layout, *path;
		NSDictionary *config;
		NSData *data;
		Call call;
		void *library;
		NSDate *deadline;

		require(argc == 2, "runtime path");
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:
		    NSApplicationActivationPolicyProhibited];
		library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		require(library != NULL, "runtime load");
		call = (Call)dlsym(library, "mak4_menubar_status_call");
		require(call != NULL, "runtime entry");
		item = [NSStatusBar.systemStatusBar statusItemWithLength:22];
		view = [[FixtureNSHostingView alloc]
		    initWithFrame:NSMakeRect(0, 0, 22, 22)];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
		item.view = view;
#pragma clang diagnostic pop
		native = view.window;
		parent = view.superview;
		directory = [NSTemporaryDirectory()
		    stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
		[NSFileManager.defaultManager createDirectoryAtPath:directory
		    withIntermediateDirectories:YES attributes:nil error:nil];
		config = @{@"integrated":@YES, @"customViews":@YES,
		    @"location":@"top", @"thickness":@48};
		data = [NSJSONSerialization dataWithJSONObject:config
		    options:0 error:nil];
		path = [directory stringByAppendingPathComponent:@"bar.json"];
		[data writeToFile:path atomically:YES];
		require(!strncmp(call("set", directory.UTF8String),
		    "PASS:", 5),
		    "runtime configuration");
		layout = [NSString stringWithFormat:
		    @"%d 1000 800 48 1", getpid()];
		call("remote-status-layout", layout.UTF8String);
		deadline = [NSDate dateWithTimeIntervalSinceNow:3];
		while ((!view.window || view.window == native) &&
		    deadline.timeIntervalSinceNow > 0)
			[NSRunLoop.mainRunLoop runUntilDate:
			    [NSDate dateWithTimeIntervalSinceNow:.01]];
		source = view.window;
		require(source && source != native, "window-dependent source");
		require(NSHeight(view.bounds) == 22, "natural content height");
		data = [NSJSONSerialization dataWithJSONObject:@[@{
		    @"window":@(source.windowNumber), @"visible":@YES,
		    @"frame":NSStringFromRect(NSMakeRect(1000, 800, 30, 48))}]
		    options:0 error:nil];
		layout = [[NSString alloc] initWithData:data
		    encoding:NSUTF8StringEncoding];
		call("remote-layout", layout.UTF8String);
		[source sendEvent:[NSEvent
		    mouseEventWithType:NSEventTypeLeftMouseDown
		    location:NSMakePoint(15, 24) modifierFlags:0 timestamp:1
		    windowNumber:source.windowNumber context:nil eventNumber:0
		    clickCount:1 pressure:1]];
		require(view.presses == 1 &&
		    NSEqualPoints(view.point, NSMakePoint(11, 11)),
		    "native event dispatch reaches centred content");
		require(!strncmp(call("restore", ""), "PASS:", 5),
		    "restoration");
		require(view.window == native && view.superview == parent,
		    "original view and parent restored");
		[NSStatusBar.systemStatusBar removeStatusItem:item];
		[NSFileManager.defaultManager removeItemAtPath:directory
		    error:nil];
	}
	puts("PASS: window-dependent tray content receives native clicks");
	return 0;
}
