#import <AppKit/AppKit.h>
#include <dlfcn.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/menubar/status-pixels.h"
#include "../src/panel/tray-accessibility.h"

typedef const char *(*Call)(const char *, const char *);

@interface ControlHost : NSWindow
@end
@implementation ControlHost
- (BOOL)isVisible { return YES; }
- (BOOL)isOnActiveSpace { return YES; }
@end

#define CHECK(e) do { if (!(e)) { \
	fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
	exit(1); \
} } while (0)

@interface ControlGroup : NSView
@property(nonatomic, copy) NSArray *controls;
@property(nonatomic) unsigned first, second;
@end
@implementation ControlGroup
- (NSArray *)accessibilityChildren { return self.controls; }
- (void)press:(NSButton *)sender
{
	CHECK(NSApp.currentEvent.type == NSEventTypeLeftMouseDown);
	if (sender.tag)
		++_second;
	else
		++_first;
}
@end

@interface AdjustableControl : NSAccessibilityElement
@property(nonatomic) NSInteger value;
@property(nonatomic) BOOL disabled;
@end
@implementation AdjustableControl
- (NSString *)accessibilityRole { return NSAccessibilitySliderRole; }
- (NSString *)accessibilityLabel { return @"Level"; }
- (id)accessibilityValue { return @(self.value); }
- (NSRect)accessibilityFrame { return NSMakeRect(0, 0, 80, 22); }
- (BOOL)isAccessibilityEnabled { return !self.disabled; }
- (BOOL)accessibilityPerformIncrement
{
	CHECK(NSApp.currentEvent.type == NSEventTypeLeftMouseDown);
	++self.value;
	return YES;
}
- (BOOL)accessibilityPerformDecrement
{
	CHECK(NSApp.currentEvent.type == NSEventTypeLeftMouseDown);
	--self.value;
	return YES;
}
@end

static NSString *

json(id value)
{
	NSData *data = [NSJSONSerialization dataWithJSONObject:value
	    options:0 error:nil];

	CHECK(data);
	return [[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
}

static unsigned
sources(void)
{
	NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionAll, kCGNullWindowID));
	unsigned count = 0;

	for (NSDictionary *window in windows)
		if ([window[(id)kCGWindowOwnerPID] intValue] == getpid() &&
		    [window[(id)kCGWindowLayer] intValue] == 25)
			++count;
	return count;
}

int
main(int argc, char **argv)
{
	@autoreleasepool {
		void *library;
		Call call;
		NSDictionary *(*state)(NSStatusItem *);
		NSDictionary *(*metadata)(NSView *, int);
		ControlGroup *group;
		NSStatusItem *item;
		NSButton *first, *second;
		AdjustableControl *adjustable;
		id proxy;
		NSWindow *native, *host;
		NSView *parent;
		MAK4TrayAccessibleView *slot;
		NSDictionary *record, *description;
		NSString *directory, *channel, *service, *identity, *stale;
		NSEvent *previous;
		mach_port_t receiver = MACH_PORT_NULL;
		NSArray *children;

		CHECK(argc == 2);
		channel = [NSString stringWithFormat:@"controls-%d", getpid()];
		setenv("MAK4_PANEL_CHANNEL", channel.UTF8String, 1);
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		service = [@"org.mak4.panel.status-pixels."
		    stringByAppendingString:channel];
		CHECK(mak4_status_pixels_listen(service.UTF8String,
		    &receiver) == KERN_SUCCESS);
		library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		CHECK(library);
		call = dlsym(library, "mak4_menubar_status_call");
		state = dlsym(library, "mak4_status_lifecycle_state");
		metadata = dlsym(library, "mak4_status_accessibility");
		CHECK(call && state && metadata);
		directory = [NSTemporaryDirectory()
		    stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
		CHECK([NSFileManager.defaultManager createDirectoryAtPath:directory
		    withIntermediateDirectories:YES attributes:nil error:nil]);
		CHECK([[json(@{@"location": @"top", @"thickness": @48,
		    @"integrated": @YES, @"customViews": @YES})
		    dataUsingEncoding:NSUTF8StringEncoding]
		    writeToFile:[directory stringByAppendingPathComponent:@"bar.json"]
		    atomically:YES]);
		group = [[ControlGroup alloc] initWithFrame:NSMakeRect(0, 0, 80, 22)];
		first = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 40, 22)];
		second = [[NSButton alloc] initWithFrame:NSMakeRect(40, 0, 40, 22)];
		first.title = @"First";
		second.title = @"Second";
		first.tag = 0;
		second.tag = 1;
		group.controls = @[first, second];
		for (NSButton *button in group.controls) {
			button.target = group;
			button.action = @selector(press:);
			[group addSubview:button];
		}
		item = [NSStatusBar.systemStatusBar statusItemWithLength:80];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
		item.view = group;
#pragma clang diagnostic pop
		native = group.window;
		parent = group.superview;
		CHECK(native && parent);
		@autoreleasepool {
			CHECK(!strncmp(call("set", directory.UTF8String), "PASS:", 5));
		}
		record = state(item);
		CHECK(record && native.windowNumber == -1 && !group.window);
		identity = [record[@"identity"] stringValue];
		CHECK(!strncmp(call("remote-status-layout",
		    [NSString stringWithFormat:@"%d 1000 800 48 1", getpid()]
		    .UTF8String), "PASS:", 5));
		CHECK(!strncmp(call("remote-layout", json(@[@{
		    @"window": record[@"identity"], @"visible": @YES,
		    @"frame": NSStringFromRect(NSMakeRect(200, 500, 100, 48)),
		    @"cell": NSStringFromSize(NSMakeSize(100, 48)), @"scale": @1
		}]).UTF8String), "PASS:", 5));
		description = metadata(group, 0);
		CHECK([description[@"axControls"] count] == 2 && !sources());
		slot = [[MAK4TrayAccessibleView alloc]
		    initWithFrame:NSMakeRect(0, 0, 100, 48)];
		slot.trayControlRequest = ^BOOL(NSString *control) {
			const char *response = call("remote-ax",
			    [NSString stringWithFormat:@"%@ %@", identity, control]
			    .UTF8String);

			if (strncmp(response, "PASS:", 5))
				fprintf(stderr, "%s", response);
			return !strncmp(response, "PASS:", 5);
		};
		host = [[ControlHost alloc] initWithContentRect:NSMakeRect(0, 0, 100, 48)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered
		    defer:YES];
		host.releasedWhenClosed = NO;
		host.contentView = slot;
		mak4_tray_accessibility_metadata(slot, description);
		children = slot.accessibilityChildren;
		CHECK(children.count == 2);
		previous = NSApp.currentEvent;
		CHECK([children[0] accessibilityPerformPress] && group.first == 1);
		CHECK([children[1] accessibilityPerformPress] && group.second == 1);
		CHECK(NSApp.currentEvent == previous && !sources());
		CHECK(host.windowNumber == -1);
		second.enabled = NO;
		CHECK(![children[1] accessibilityPerformPress] && group.second == 1);
		stale = description[@"axControls"][0][@"id"];
		group.controls = @[second];
		CHECK(strncmp(call("remote-ax",
		    [NSString stringWithFormat:@"%@ %@", identity, stale].UTF8String),
		    "PASS:", 5));
		CHECK(group.first == 1 && !sources());
		CHECK(![children[0] isAccessibilitySelectorAllowed:
		    @selector(accessibilityPerformIncrement)]);
		adjustable = [AdjustableControl new];
		group.controls = @[adjustable];
		description = metadata(group, 0);
		CHECK([description[@"axControls"] count] == 1);
		mak4_tray_accessibility_metadata(slot, description);
		proxy = slot.accessibilityChildren[0];
		CHECK([[proxy accessibilityRole] isEqual:NSAccessibilitySliderRole]);
		CHECK([proxy isAccessibilitySelectorAllowed:
		    @selector(accessibilityPerformIncrement)]);
		CHECK([proxy accessibilityPerformIncrement] && adjustable.value == 1);
		CHECK([proxy accessibilityPerformDecrement] && adjustable.value == 0);
		CHECK(NSApp.currentEvent == previous && !sources());
		adjustable.disabled = YES;
		CHECK(![proxy accessibilityPerformIncrement] && adjustable.value == 0);
		adjustable.disabled = NO;
		group.controls = @[];
		CHECK(![proxy accessibilityPerformDecrement] && adjustable.value == 0);
		CHECK(NSApp.currentEvent == previous && !sources());
		CHECK(!strncmp(call("restore", ""), "PASS:", 5));

		CHECK(group.window == native && group.superview == parent);
		[NSStatusBar.systemStatusBar removeStatusItem:item];
		[host close];
		CHECK(mak4_status_pixels_close(receiver) == KERN_SUCCESS);
		CHECK([NSFileManager.defaultManager removeItemAtPath:directory error:nil]);
		puts("PASS: runtime multi-control actions, disabled/stale rejection, "
		    "zero status backings and original model restoration");
	}
	return 0;
}
