#import <AppKit/AppKit.h>
#import <objc/runtime.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../src/panel/source-layout.h"
#include "../src/panel/source-layout-state.h"
#include "../src/panel/composition-cache.h"

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); \
} } while (0)

@interface ReplacingChild : NSView
@property(nonatomic, copy) void (^removed)(void);
@end
@implementation ReplacingChild
- (void)removeFromSuperview
{
	void (^callback)(void) = self.removed;

	self.removed = nil;
	[super removeFromSuperview];
	if (callback)
		callback();
}
@end

static void
child_cache(void)
{
	NSView *parent = [NSView new];
	ReplacingChild *child;
	__block NSView *replacement;
	SEL key = sel_registerName("mak4CompositionCache");

	CHECK(!mak4_panel_child(parent, @"missing", nil));
	mak4_panel_remove_children(parent, [NSSet set]);
	CHECK(!objc_getAssociatedObject(parent, key));
	child = (ReplacingChild *)mak4_panel_child(parent, @"replace",
	    ^NSView *{ return [ReplacingChild new]; });
	child.removed = ^{
		replacement = mak4_panel_child(parent, @"replace",
		    ^NSView *{ return [NSView new]; });
	};
	mak4_panel_remove_children(parent, [NSSet set]);
	CHECK(replacement && replacement.superview == parent);
	CHECK(mak4_panel_child(parent, @"replace", nil) == replacement);
	mak4_panel_remove_children(parent, [NSSet set]);
	CHECK(!parent.subviews.count);
	CHECK(mak4_panel_tray_changed(parent, @[@1], NSZeroRect, nil));
	CHECK(!mak4_panel_tray_changed(parent, @[@1], NSZeroRect, nil));
	CHECK(mak4_panel_tray_changed(parent, @[@2], NSZeroRect, nil));
	CHECK(mak4_panel_tray_changed(parent, @[@2],
	    NSMakeRect(1, 0, 0, 0), nil));
	CHECK(mak4_panel_tray_changed(parent, @[@2],
	    NSMakeRect(1, 0, 0, 0), NSColor.whiteColor));
	CHECK(!mak4_panel_tray_changed(parent, @[@2],
	    NSMakeRect(1, 0, 0, 0), NSColor.whiteColor));
}

static void
placements(void)
{
	NSNumber *identity = @(UINT64_MAX), *scale = @1.5, *spacing = @8;
	NSNumber *popup = @123.25;
	NSValue *frame = [NSValue valueWithRect:NSMakeRect(-12, 3, 40, 48)];
	NSValue *cell = [NSValue valueWithSize:NSMakeSize(40, 48)];
	NSMutableDictionary *expected;
	NSDictionary *actual;
	unsigned flags;

	for (flags = 0; flags < 8; flags++) {
		expected = [@{@"window": identity, @"frame": frame,
		    @"visible": @YES, @"scale": scale,
		    @"popupSpacing": spacing} mutableCopy];
		if (flags & 1)
			expected[@"popup"] = popup;
		if (flags & 2)
			expected[@"cell"] = cell;
		if (flags & 4)
			expected[@"drawn"] = @YES;
		actual = CFBridgingRelease(mak4_layout_placement(
		    (__bridge CFTypeRef)identity, (__bridge CFTypeRef)frame,
		    (__bridge CFTypeRef)scale, (__bridge CFTypeRef)spacing,
		    flags & 1 ? (__bridge CFTypeRef)popup : NULL,
		    flags & 2 ? (__bridge CFTypeRef)cell : NULL, 1, flags & 4));
		CHECK([actual isEqual:expected]);
		CHECK(actual[@"scale"] == scale);
		CHECK([actual[@"window"] unsignedLongLongValue] == UINT64_MAX);
	}
	frame = [NSValue valueWithRect:NSZeroRect];
	for (flags = 0; flags < 2; flags++) {
		expected = [@{@"window": identity, @"frame": frame,
		    @"visible": @NO, @"scale": scale, @"cell": cell,
		    @"drawn": @(flags != 0)} mutableCopy];
		actual = CFBridgingRelease(mak4_layout_placement(
		    (__bridge CFTypeRef)identity, (__bridge CFTypeRef)frame,
		    (__bridge CFTypeRef)scale, NULL, NULL,
		    (__bridge CFTypeRef)cell, 0, flags));
		CHECK([actual isEqual:expected]);
		CHECK(mak4_layout_has_window((__bridge CFArrayRef)@[actual],
		    (__bridge CFTypeRef)@(UINT64_MAX)));
		CHECK(!mak4_layout_has_window((__bridge CFArrayRef)@[actual],
		    (__bridge CFTypeRef)@(UINT64_MAX - 1)));
	}
	CHECK(mak4_layout_has_window((__bridge CFArrayRef)@[@{@"window": @1}],
	    (__bridge CFTypeRef)@1.0));
	CHECK(!mak4_layout_has_window((__bridge CFArrayRef)@[],
	    (__bridge CFTypeRef)@1));
}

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

		placements();
		child_cache();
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
		CHECK(![objc_getAssociatedObject(window,
		    sel_registerName("mak4CompositionCache")) valueForKey:@"children"]);
		[window orderOut:nil];
		[window close];
	}
	puts("PASS: placement field comparison, delivery recovery, owner churn, "
	    "cancellation and indexed child replacement/removal");
	return 0;
}
