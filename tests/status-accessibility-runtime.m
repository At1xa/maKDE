#define TEST_APPKIT
#include "helpers.h"
#include <IOSurface/IOSurfaceRef.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <objc/runtime.h>
#include "../src/menubar/status-pixels.h"
#include "../src/panel/tray-accessibility.h"

typedef const char *(*Call)(const char *, const char *);

@interface ControlHost : NSWindow
@end
@implementation ControlHost
- (BOOL)isVisible { return YES; }
- (BOOL)isOnActiveSpace { return YES; }
@end

@interface ControlGroup : NSView
@property(nonatomic, copy) NSArray *controls;
@property(nonatomic) unsigned first, second;
@property(nonatomic) unsigned labelReads;
@end
@implementation ControlGroup
- (NSString *)accessibilityLabel { ++_labelReads; return @"Controls"; }
- (NSArray *)accessibilityChildren { return self.controls; }
- (void)press:(NSButton *)sender {
	CHECK(NSApp.currentEvent.type == NSEventTypeLeftMouseDown);
	if (sender.tag) ++_second; else ++_first;
}
@end

@interface CountingButton : NSButton
@property(nonatomic) unsigned labelReads, enabledReads;
@end
@implementation CountingButton
- (NSString *)accessibilityLabel { ++_labelReads; return nil; }
- (BOOL)isEnabled { ++_enabledReads; return [super isEnabled]; }
@end

static void
check_button(NSDictionary *(*metadata)(NSView *, int), ControlGroup *group)
{
	CountingButton *button = [CountingButton new];
	NSDictionary *description;

	button.target = group;
	button.action = @selector(press:);
	button.title = @"Start";
	button.labelReads = button.enabledReads = 0;
	description = metadata(button, 0);
	CHECK([description[@"axLabel"] isEqual:@"Start"] && [description[@"axEnabled"] boolValue]);
	CHECK(button.labelReads == 1 && button.enabledReads == 1);
	button.title = @"Stop";
	button.enabled = NO;
	description = metadata(button, 0);
	CHECK([description[@"axLabel"] isEqual:@"Stop"] && ![description[@"axEnabled"] boolValue]);
}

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
- (BOOL)accessibilityPerformIncrement {
	CHECK(NSApp.currentEvent.type == NSEventTypeLeftMouseDown);
	++self.value; return YES;
}
- (BOOL)accessibilityPerformDecrement {
	CHECK(NSApp.currentEvent.type == NSEventTypeLeftMouseDown);
	--self.value; return YES;
}
@end

static unsigned
sources(void)
{
	NSArray *windows = CFBridgingRelease(CGWindowListCopyWindowInfo(
	    kCGWindowListOptionAll, kCGNullWindowID));
	unsigned count = 0;

	for (NSDictionary *w in windows)
		if ([w[(id)kCGWindowOwnerPID] intValue] == getpid() && [w[(id)kCGWindowLayer] intValue] == 25)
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
		char dir[PATH_MAX];
		NSString *channel, *service, *identity, *stale;
		NSEvent *previous;
		mach_port_t receiver = MACH_PORT_NULL;
		NSArray *children;

		CHECK(argc == 2);
		channel = [NSString stringWithFormat:@"controls-%d", getpid()];
		setenv("MAK4_PANEL_CHANNEL", channel.UTF8String, 1);
		test_app_init(0);
		service = [@"org.mak4.panel.status-pixels." stringByAppendingString:channel];
		CHECK(mak4_status_pixels_listen(service.UTF8String, &receiver) == KERN_SUCCESS);
		library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		CHECK(library);
		call = dlsym(library, "mak4_menubar_status_call");
		state = dlsym(library, "mak4_status_lifecycle_state");
		metadata = dlsym(library, "mak4_status_accessibility");
		CHECK(call && state && metadata);
		test_mkdtemp(dir, sizeof(dir), "mak4-ctrl-ax");
		test_write_bar_json(@(dir), @{
			@"location": @"top", @"thickness": @48,
			@"integrated": @YES, @"customViews": @YES
		});
		group = [[ControlGroup alloc] initWithFrame:NSMakeRect(0, 0, 80, 22)];
		check_button(metadata, group);
		first = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 40, 22)];
		second = [[NSButton alloc] initWithFrame:NSMakeRect(40, 0, 40, 22)];
		first.title = @"First"; second.title = @"Second";
		first.tag = 0; second.tag = 1;
		group.controls = @[first, second];
		for (NSButton *button in group.controls) {
			button.target = group; button.action = @selector(press:);
			[group addSubview:button];
		}
		item = [NSStatusBar.systemStatusBar statusItemWithLength:80];
		test_status_set_view(item, group);
		native = group.window; parent = group.superview;
		CHECK(native && parent);
		@autoreleasepool { CHECK(!strncmp(call("set", dir), "PASS:", 5)); }
		record = state(item);
		CHECK(record && native.windowNumber == -1 && !group.window);
		identity = [record[@"identity"] stringValue];
		CHECK(!strncmp(call("remote-status-layout",
		    [NSString stringWithFormat:@"%d 1000 800 48 1", getpid()].UTF8String), "PASS:", 5));
		CHECK(!strncmp(call("remote-layout", test_json_str(@[@{
		    @"window": record[@"identity"], @"visible": @YES,
		    @"frame": NSStringFromRect(NSMakeRect(200, 500, 100, 48)),
		    @"cell": NSStringFromSize(NSMakeSize(100, 48)), @"scale": @1
		}]).UTF8String), "PASS:", 5));
		group.labelReads = 0;
		description = metadata(group, 0);
		CHECK(group.labelReads == 1 && [description[@"axLabel"] isEqual:@"Controls"]);
		CHECK([description[@"axControls"] count] == 2 && !sources());
		slot = [[MAK4TrayAccessibleView alloc] initWithFrame:NSMakeRect(0, 0, 100, 48)];
		slot.trayControlRequest = ^BOOL(NSString *control) {
			const char *response = call("remote-ax",
			    [NSString stringWithFormat:@"%@ %@", identity, control].UTF8String);
			if (strncmp(response, "PASS:", 5)) fprintf(stderr, "%s", response);
			return !strncmp(response, "PASS:", 5);
		};
		host = [[ControlHost alloc] initWithContentRect:NSMakeRect(0, 0, 100, 48)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES];
		host.releasedWhenClosed = NO;
		host.contentView = slot;
		mak4_tray_accessibility_metadata(slot, description);
		children = slot.accessibilityChildren;
		CHECK(children.count == 2);
		previous = NSApp.currentEvent;
		CHECK([children[0] accessibilityPerformPress] && group.first == 1);
		CHECK([children[1] accessibilityPerformPress] && group.second == 1);
		CHECK(NSApp.currentEvent == previous && !sources() && host.windowNumber == -1);
		second.enabled = NO;
		CHECK(![children[1] accessibilityPerformPress] && group.second == 1);
		stale = description[@"axControls"][0][@"id"];
		group.controls = @[second];
		CHECK(strncmp(call("remote-ax",
		    [NSString stringWithFormat:@"%@ %@", identity, stale].UTF8String), "PASS:", 5));
		CHECK(group.first == 1 && !sources() &&
		    ![children[0] isAccessibilitySelectorAllowed:@selector(accessibilityPerformIncrement)]);
		adjustable = [AdjustableControl new];
		group.controls = @[adjustable];
		description = metadata(group, 0);
		CHECK([description[@"axControls"] count] == 1);
		mak4_tray_accessibility_metadata(slot, description);
		proxy = slot.accessibilityChildren[0];
		CHECK([[proxy accessibilityRole] isEqual:NSAccessibilitySliderRole] &&
		    [proxy isAccessibilitySelectorAllowed:@selector(accessibilityPerformIncrement)] &&
		    [proxy accessibilityPerformIncrement] && adjustable.value == 1 &&
		    [proxy accessibilityPerformDecrement] && adjustable.value == 0 &&
		    NSApp.currentEvent == previous && !sources());
		adjustable.disabled = YES;
		CHECK(![proxy accessibilityPerformIncrement] && adjustable.value == 0);
		adjustable.disabled = NO;
		group.controls = @[];
		CHECK(![proxy accessibilityPerformDecrement] && adjustable.value == 0 &&
		    NSApp.currentEvent == previous && !sources() &&
		    !strncmp(call("restore", ""), "PASS:", 5));
		CHECK(group.window == native && group.superview == parent);
		[NSStatusBar.systemStatusBar removeStatusItem:item];
		[host close];
		CHECK(mak4_status_pixels_close(receiver) == KERN_SUCCESS);
		test_rmtree(dir);
		puts("PASS: runtime multi-control actions, disabled/stale rejection, "
		    "zero status backings and original model restoration");
	}
	return 0;
}
