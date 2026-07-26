#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>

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

@interface StatusWindow : NSWindow
@property(nonatomic) BOOL active;
@end

@implementation StatusWindow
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
		[window orderFront:nil];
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
		[window orderOut:nil];
		CHECK(!slot.isAccessibilityElement && ![slot accessibilityPerformPress]);
		window.contentView = nil;
	}
	puts("PASS: tray accessibility visibility, disabled actions, exceptions "
	    "and transport failure followed by recovery");
	return 0;
}
