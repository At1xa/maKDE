#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/status-accessibility.h"
#include "../src/panel/tray-accessibility.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); \
    exit(1); \
} } while (0)

@interface StatusFixture : NSView
@property(nonatomic) BOOL failing;
@property(nonatomic) unsigned presses;
@end

@implementation StatusFixture
- (void)record:(id)sender
{
	(void)sender;
	++self.presses;
}
- (NSString *)accessibilityLabel
{
	if (self.failing)
		[NSException raise:@"FixtureFailure" format:@"label unavailable"];
	return @"Fixture status";
}
- (BOOL)accessibilityPerformPress
{
	if (self.failing)
		[NSException raise:@"FixtureFailure" format:@"action unavailable"];
	++self.presses;
	return YES;
}
@end

@interface StatusGroup : NSView
@property(nonatomic, copy) NSArray *controls;
@end
@implementation StatusGroup
- (NSArray *)accessibilityChildren { return self.controls; }
@end

@interface VirtualControl : NSAccessibilityElement
@property(nonatomic) unsigned presses;
@end
@implementation VirtualControl
- (NSString *)accessibilityRole { return NSAccessibilityButtonRole; }
- (NSString *)accessibilityLabel { return @"Virtual"; }
- (BOOL)isAccessibilityEnabled { return YES; }
- (NSRect)accessibilityFrame { return NSMakeRect(40, 0, 40, 22); }
- (BOOL)accessibilityPerformPress { ++self.presses; return YES; }
@end

@interface StatusWindow : NSWindow
@property(nonatomic) BOOL active;
@property(nonatomic) BOOL presented;
@end

static void
multiple_controls(void)
{
	StatusGroup *owner;
	StatusFixture *receiver;
	NSButton *first, *second, *replacement;
	VirtualControl *virtual;
	MAK4TrayAccessibleView *slot;
	StatusWindow *window;
	NSDictionary *metadata;
	NSArray *children;
	id firstproxy, secondproxy;
	NSString *identity;
	NSRect before;
	__block unsigned events = 0;
	__block BOOL available = YES;

	owner = [[StatusGroup alloc] initWithFrame:NSMakeRect(0, 0, 80, 22)];
	receiver = [StatusFixture new];
	first = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 40, 22)];
	second = [[NSButton alloc] initWithFrame:NSMakeRect(40, 0, 40, 22)];
	first.title = @"First";
	second.title = @"Second";
	for (NSButton *button in @[first, second]) {
		button.target = receiver;
		button.action = @selector(record:);
		[owner addSubview:button];
	}
	owner.controls = @[first, second];
	metadata = mak4_status_accessibility(owner, 0);
	CHECK([metadata[@"axControls"] count] == 2);
	CHECK([metadata[@"axEnabled"] boolValue]);
	CHECK(!mak4_status_accessibility_press(owner));
	identity = metadata[@"axControls"][0][@"id"];
	slot = [[MAK4TrayAccessibleView alloc]
	    initWithFrame:NSMakeRect(0, 0, 100, 48)];
	slot.trayControlRequest = ^BOOL(NSString *control) {
		id request = mak4_status_accessibility_request(
		    [@"1 " stringByAppendingString:control].UTF8String);

		return available && mak4_status_accessibility_request_context(
		    owner, 0, request, -1, ^(NSEvent *event) {
			(void)event;
			++events;
		}, nil);
	};
	window = [[StatusWindow alloc] initWithContentRect:
	    NSMakeRect(100, 100, 100, 48) styleMask:NSWindowStyleMaskBorderless
	    backing:NSBackingStoreBuffered defer:YES];
	window.releasedWhenClosed = NO;
	window.active = YES;
	window.contentView = slot;
	window.presented = YES;
	mak4_tray_accessibility_metadata(slot, metadata);
	children = slot.accessibilityChildren;
	CHECK(children.count == 2);
	firstproxy = children[0];
	secondproxy = children[1];
	CHECK([slot.accessibilityRole isEqual:NSAccessibilityGroupRole]);
	CHECK(![slot accessibilityPerformPress]);
	CHECK([[firstproxy accessibilityLabel] isEqual:@"First"]);
	CHECK([[secondproxy accessibilityLabel] isEqual:@"Second"]);
	CHECK(NSMaxX([firstproxy accessibilityFrame]) <=
	    NSMinX([secondproxy accessibilityFrame]));
	before = [firstproxy accessibilityFrame];
	[window setFrameOrigin:NSMakePoint(350, 250)];
	CHECK(NSMinX([firstproxy accessibilityFrame]) - NSMinX(before) == 250);
	CHECK(NSMinY([firstproxy accessibilityFrame]) - NSMinY(before) == 150);
	CHECK([firstproxy accessibilityPerformPress] && receiver.presses == 1);
	CHECK(events == 2);
	CHECK([secondproxy accessibilityPerformPress] && receiver.presses == 2);
	available = NO;
	CHECK(![firstproxy accessibilityPerformPress] && receiver.presses == 2);
	available = YES;
	second.enabled = NO;
	[second setButtonType:NSButtonTypeSwitch];
	second.state = NSControlStateValueOn;
	mak4_tray_accessibility_metadata(slot,
	    mak4_status_accessibility(owner, 0));
	CHECK(slot.accessibilityChildren[0] == firstproxy);
	CHECK([[secondproxy accessibilityRole] isEqual:second.accessibilityRole]);
	CHECK([([secondproxy accessibilityValue] ?: NSNull.null)
	    isEqual:second.accessibilityValue ?: NSNull.null]);
	CHECK(![secondproxy accessibilityPerformPress] && receiver.presses == 2);
	slot.hidden = YES;
	CHECK(!slot.accessibilityChildren.count);
	CHECK(!mak4_status_accessibility_request(""));
	CHECK(!mak4_status_accessibility_request("1 "));
	CHECK(!mak4_status_accessibility_request("1 2 3"));
	CHECK([(NSArray *)mak4_status_accessibility_request("1 2") count] == 2);
	CHECK(![firstproxy accessibilityPerformPress]);
	slot.hidden = NO;
	owner.controls = @[second];
	mak4_tray_accessibility_metadata(slot,
	    mak4_status_accessibility(owner, 0));
	CHECK(![firstproxy accessibilityPerformPress]);
	CHECK(!mak4_status_accessibility_control_context(owner, identity, -1,
	    ^(NSEvent *event) { (void)event; }));
	replacement = [[NSButton alloc] initWithFrame:first.frame];
	replacement.title = @"First";
	replacement.target = receiver;
	replacement.action = @selector(record:);
	[owner addSubview:replacement];
	owner.controls = @[replacement, second];
	metadata = mak4_status_accessibility(owner, 0);
	CHECK(![metadata[@"axControls"][0][@"id"] isEqual:identity]);
	mak4_tray_accessibility_metadata(slot, metadata);
	CHECK(![firstproxy accessibilityPerformPress]);
	CHECK([slot.accessibilityChildren[0] accessibilityPerformPress]);
	virtual = [VirtualControl new];
	owner.controls = @[replacement, virtual];
	mak4_tray_accessibility_metadata(slot,
	    mak4_status_accessibility(owner, 0));
	CHECK([slot.accessibilityChildren[1] accessibilityPerformPress]);
	CHECK(virtual.presses == 1);
	mak4_tray_accessibility_metadata(slot, @{@"axControls": @[@{}]});
	CHECK(!slot.accessibilityChildren.count);
	[window close];
}

@implementation StatusWindow
- (BOOL)isVisible
{
	return self.presented;
}
- (BOOL)isOnActiveSpace
{
	return self.active;
}
@end

int
main(void)
{
	@autoreleasepool {
		StatusFixture *owner;
		MAK4TrayAccessibleView *slot;
		StatusWindow *window;
		NSButton *button;
		__block BOOL available = NO;
		__block unsigned sent = 0;

		[NSApplication sharedApplication];
		owner = [StatusFixture new];
		CHECK([mak4_status_accessibility(owner, 0)[@"axLabel"]
		    isEqual:@"Fixture status"]);
		owner.failing = YES;
		CHECK(![mak4_status_accessibility(owner, 0)[@"axEnabled"] boolValue]);
		CHECK(!mak4_status_accessibility_press(owner));
		owner.failing = NO;
		CHECK(mak4_status_accessibility_press(owner) && owner.presses == 1);
		button = [NSButton new];
		button.title = @"Owner title";
		button.enabled = NO;
		CHECK(![mak4_status_accessibility(button, 1)[@"axEnabled"] boolValue]);
		CHECK(!mak4_status_accessibility_press(button));
		button.enabled = YES;
		CHECK([mak4_status_accessibility(button, 1)[@"axEnabled"] boolValue]);
		button.action = NULL;
		CHECK(![mak4_status_accessibility(button, 0)[@"axEnabled"] boolValue]);
		CHECK(!mak4_status_accessibility_press(nil));
		CHECK(!mak4_status_accessibility_activate(button, 1, ^BOOL {
			[NSException raise:@"FixtureFailure" format:@"menu failed"];
			return NO;
		}));
		CHECK(mak4_status_accessibility_activate(button, 1, ^BOOL {
			return YES;
		}));

		slot = [[MAK4TrayAccessibleView alloc]
		    initWithFrame:NSMakeRect(0, 0, 30, 48)];
		slot.accessibilityEnabled = YES;
		slot.accessibilityLabel = @"Fixture status";
		slot.trayPress = ^BOOL { ++sent; return available; };
		CHECK(!slot.isAccessibilityElement && ![slot accessibilityPerformPress]);
		window = [[StatusWindow alloc] initWithContentRect:NSMakeRect(100, 100, 30, 48)
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered
		    defer:YES];
		window.contentView = slot;
		window.active = YES;
		window.presented = YES;
		CHECK(slot.isAccessibilityElement);
		CHECK([slot.accessibilityRole isEqual:NSAccessibilityButtonRole]);
		CHECK(![slot accessibilityPerformPress] && sent == 1);
		available = YES;
		CHECK([slot accessibilityPerformPress] && sent == 2);
		slot.accessibilityEnabled = NO;
		CHECK(![slot accessibilityPerformPress] && sent == 2);
		slot.accessibilityEnabled = YES;
		slot.hidden = YES;
		CHECK(!slot.isAccessibilityElement && ![slot accessibilityPerformPress]);
		slot.hidden = NO;
		CHECK([slot accessibilityPerformPress] && sent == 3);
		window.active = NO;
		CHECK(!slot.isAccessibilityElement && ![slot accessibilityPerformPress]);
		window.active = YES;
		CHECK(slot.isAccessibilityElement);
		slot.trayPress = nil;
		CHECK(!slot.isAccessibilityElement && ![slot accessibilityPerformPress]);
		slot.trayPress = ^BOOL { ++sent; return YES; };
		CHECK([slot accessibilityPerformPress] && sent == 4);
		window.presented = NO;
		CHECK(!slot.isAccessibilityElement && ![slot accessibilityPerformPress]);
		window.contentView = nil;
		multiple_controls();
	}
	puts("PASS: tray accessibility visibility, disabled actions, exceptions "
	    "and transport recovery; multiple controls, values and stale identities");
	return 0;
}
