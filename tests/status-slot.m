#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/status-slot.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

static int duringdestroy;
@interface RetireChild : NSObject
@end
@implementation RetireChild
- (void)dealloc {
	duringdestroy = mak4_status_slot_clear() ? 2 : 1;
}
@end

static NSView *
hit(NSView *slot, NSPoint point)
{
	return [slot hitTest:[slot.superview convertPoint:point fromView:slot]];
}

static NSWindow *
host(NSView *slot)
{
	NSWindow *window;

	window = [[NSWindow alloc] initWithContentRect:slot.frame
	    styleMask:NSWindowStyleMaskBorderless
	    backing:NSBackingStoreBuffered defer:NO];
	window.releasedWhenClosed = NO;
	window.contentView = slot;
	return window;
}

static void
button(void)
{
	NSView *slot;
	NSButton *button;
	NSWindow *window;

	button = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 30, 24)];
	slot = mak4_status_slot_create(NSMakeRect(0, 0, 30, 48), button, nil);
	CHECK(slot && !slot.opaque);
	[slot addSubview:button];
	window = host(slot);
	CHECK(hit(slot, NSMakePoint(10, 40)) == button);
	CHECK(hit(slot, NSMakePoint(10, 8)) == button);
	CHECK(hit(slot, NSMakePoint(31, 40)) == nil);
	button.enabled = NO;
	CHECK(hit(slot, NSMakePoint(10, 40)) == button);
	button.hidden = YES;
	CHECK(hit(slot, NSMakePoint(10, 40)) != button);
	CHECK(!mak4_status_slot_clear());
	[window close];
}

static void
custom(void)
{
	NSView *slot, *root, *content;
	NSWindow *window, *other;

	root = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 30, 0)];
	content = [[NSView alloc] initWithFrame:NSMakeRect(0, 13, 30, 22)];
	[root addSubview:content];
	slot = mak4_status_slot_create(NSMakeRect(0, 0, 30, 48), nil, content);
	[slot addSubview:root];
	window = host(slot);
	CHECK(hit(slot, NSMakePoint(10, 20)) == content);
	CHECK(hit(slot, NSMakePoint(10, 40)) != content);
	[content removeFromSuperview];
	other = host(content);
	CHECK(hit(slot, NSMakePoint(10, 20)) != content);
	[other close];
	[window close];
}

static void
weak(void)
{
	NSView *slot;
	__weak NSView *released;

	@autoreleasepool {
		NSButton *button;

		button = [NSButton new];
		released = button;
		slot = mak4_status_slot_create(NSZeroRect, button, nil);
	}
	CHECK(!released && slot);
	CHECK(![slot hitTest:NSZeroPoint]);
	@autoreleasepool {
		NSView *content;

		content = [NSView new];
		released = content;
		slot = mak4_status_slot_create(NSZeroRect, nil, content);
	}
	CHECK(!released && slot);
	CHECK(![slot hitTest:NSZeroPoint]);
}

int
main(void)
{
	NSString *name;
	NSView *slot;

	@autoreleasepool {
		[NSApplication sharedApplication];
		button();
		custom();
		weak();
		slot = mak4_status_slot_create(NSZeroRect, nil, nil);
		name = NSStringFromClass(object_getClass(slot));
		CHECK(!mak4_status_slot_clear());
		slot = nil;
	}
	CHECK(mak4_status_slot_clear());
	CHECK(!objc_lookUpClass(name.UTF8String));
	@autoreleasepool {
		slot = mak4_status_slot_create(NSZeroRect, nil, nil);
		CHECK(slot && !slot.opaque);
		slot = nil;
	}
	CHECK(mak4_status_slot_clear());
	@autoreleasepool {
		slot = mak4_status_slot_create(NSZeroRect, nil, nil);
		objc_setAssociatedObject(slot, &duringdestroy, [RetireChild new],
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		slot = nil;
	}
	CHECK(duringdestroy == 1 && mak4_status_slot_clear());
	puts("PASS: full-slot button input, custom roots, weak targets, "
	    "class retirement and recreation");
	return 0;
}
