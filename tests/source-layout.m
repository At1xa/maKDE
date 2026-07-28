#import <AppKit/AppKit.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../src/panel/source-layout.h"
#include "../src/panel/composition-cache.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

static void
snapshot_values(void)
{
	MAK4SourceLayouts *layouts = [MAK4SourceLayouts new];
	NSArray *values = @[@YES, @1, @1.0, @0, @(-1),
	    @(UINT64_MAX), @(UINT64_MAX - 1), NSNull.null, @"metadata",
	    [NSValue valueWithRect:NSMakeRect(1, 2, 3, 4)],
	    [NSValue valueWithSize:NSMakeSize(3, 4)]];
	NSArray *first, *second;
	NSMutableDictionary *mutable;
	__weak NSObject *held;
	NSMutableDictionary *counts;
	NSDictionary *both;
	unsigned round;
	__block unsigned sends;
	BOOL (^sender)(NSString *, NSArray *) = ^BOOL(NSString *port,
	    NSArray *wire) {
		(void)port;
		(void)wire;
		++sends;
		return YES;
	};

	for (id a in values) for (id b in values) {
		[layouts clear];
		sends = 0;
		first = @[@{@"window": @99, @"metadata": a}];
		second = @[@{@"metadata": b, @"window": @99}];
		[layouts publish:@{@"port": first} sender:sender];
		[layouts publish:@{@"port": second} sender:sender];
		CHECK(sends == ([first isEqual:second] ? 1U : 2U));
	}
	[layouts clear];
	sends = 0;
	mutable = [@{@"window": @(UINT64_MAX), @"metadata": @1} mutableCopy];
	[layouts publish:@{@"port": @[mutable]} sender:^BOOL(NSString *port,
	    NSArray *wire) {
		(void)port;
		(void)wire;
		++sends;
		mutable[@"metadata"] = @2;
		return YES;
	}];
	[layouts publish:@{@"port": @[mutable]} sender:sender];
	CHECK(sends == 2);
	mutable[@"window"] = @(UINT64_MAX - 1);
	[layouts publish:@{@"port": @[mutable]} sender:sender];
	CHECK(sends == 3);
	[mutable removeObjectForKey:@"metadata"];
	[layouts publish:@{@"port": @[mutable]} sender:sender];
	CHECK(sends == 4);
	[layouts publish:@{@"port": @[]} sender:sender];
	[layouts publish:@{@"port": @[]} sender:sender];
	CHECK(sends == 5);
	[layouts clear];
	@autoreleasepool {
		NSObject *value = [NSObject new];
		held = value;
		[layouts publish:@{@"port": @[@{@"metadata": value}]}
		    sender:sender];
	}
	CHECK(held != nil);
	[layouts publish:@{} sender:sender];
	CHECK(held == nil);
	counts = [NSMutableDictionary new];
	both = @{@"first": @[@{@"window": @1}],
	    @"second": @[@{@"window": @2}]};
	for (round = 0; round < 2; round++) {
		[layouts publish:both sender:^BOOL(NSString *port, NSArray *wire) {
			(void)wire;
			counts[port] = @([counts[port] unsignedIntValue] + 1);
			return round || [port isEqual:@"second"];
		}];
	}
	CHECK([counts[@"first"] unsignedIntValue] == 2);
	CHECK([counts[@"second"] unsignedIntValue] == 1);
}

int
main(void)
{
	@autoreleasepool {
		MAK4SourceLayouts *layouts = [MAK4SourceLayouts new];
		NSDictionary *frames;
		NSDictionary *newer;
		__block unsigned sends = 0, creates = 0;
		__block BOOL accepted = NO, cancel = NO;
		BOOL (^sender)(NSString *, NSArray *);
		NSView *parent, *a, *b;
		NSWindow *window;
		NSRect base;
		unsigned i;

		snapshot_values();
		frames = @{@"port": @[@{@"window": @99,
		    @"frame": [NSValue valueWithRect:NSMakeRect(10, 20, 30, 48)],
		    @"cell": [NSValue valueWithSize:NSMakeSize(30, 48)],
		    @"visible": @YES}]};
		sender = ^BOOL(NSString *port, NSArray *wire) {
			++sends;
			CHECK([port isEqual:@"port"]);
			CHECK([wire.firstObject[@"frame"] isKindOfClass:NSString.class]);
			if (cancel)
				[layouts clear];
			return accepted;
		};
		[layouts publish:frames sender:sender];
		CHECK(sends == 1);
		accepted = YES;
		[layouts publish:frames sender:sender];
		CHECK(sends == 2);
		for (i = 0; i < 100; ++i)
			[layouts publish:frames sender:sender];
		CHECK(sends == 2);
		[layouts publish:@{} sender:sender];
		[layouts publish:frames sender:sender];
		CHECK(sends == 3);
		[layouts forgetPort:@"port"];
		cancel = YES;
		[layouts publish:frames sender:sender];
		cancel = NO;
		[layouts publish:frames sender:sender];
		CHECK(sends == 5);
		[layouts clear];
		newer = @{@"port": @[@{@"window": @99,
		    @"frame": [NSValue valueWithRect:NSMakeRect(11, 20, 30, 48)],
		    @"cell": [NSValue valueWithSize:NSMakeSize(30, 48)],
		    @"visible": @YES}]};
		[layouts publish:frames sender:^BOOL(NSString *port, NSArray *wire) {
			++sends;
			(void)port;
			(void)wire;
			[layouts publish:newer sender:sender];
			return YES;
		}];
		CHECK(sends == 7);
		[layouts publish:newer sender:sender];
		CHECK(sends == 7);
		[layouts publish:frames sender:sender];
		CHECK(sends == 8);
		[layouts publish:frames sender:sender];
		CHECK(sends == 8);
		parent = [NSView new];
		a = mak4_panel_child(parent, @"tray/1", ^NSView *{
			++creates;
			return [NSView new];
		});
		b = mak4_panel_child(parent, @"tray/1", ^NSView *{
			++creates;
			return [NSView new];
		});
		CHECK(a == b && creates == 1);
		[a removeFromSuperview];
		b = mak4_panel_child(parent, @"tray/1", ^NSView *{
			++creates;
			return [NSView new];
		});
		CHECK(b != a && creates == 2);
		mak4_panel_remove_children(parent, [NSSet set]);
		CHECK(!b.superview && parent.subviews.count == 0);
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		base = NSMakeRect(100, 100, 30, 56);
		window = [[NSWindow alloc] initWithContentRect:base
		    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered
		    defer:YES];
		window.releasedWhenClosed = NO;
		CHECK(mak4_panel_reveal(window, base, .5, 48));
		CHECK(window.visible && window.frame.origin.y == 124);
		CHECK(!mak4_panel_reveal(window, base, .5, 48));
		CHECK(!mak4_panel_reveal(window, base, .5, NAN));
		CHECK(window.frame.origin.y == 124);
		CHECK(mak4_panel_reveal(window, base, 0, 48));
		CHECK(!window.visible && window.frame.origin.y == 148);
		CHECK(mak4_panel_reveal(window, base, 1, 48));
		CHECK(window.visible && window.frame.origin.y == 100);
		mak4_panel_popup_set(window, 300, 8);
		CHECK(mak4_panel_popup_edge(window) == 300);
		CHECK(mak4_panel_popup_spacing(window) == 8);
		[window orderOut:nil];
		[window close];
	}
	puts("PASS: placement field comparison, delivery recovery, owner churn, "
	    "cancellation and indexed child replacement/removal");
	return 0;
}
