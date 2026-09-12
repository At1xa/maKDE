#import <AppKit/AppKit.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/hosted-panel.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

static int duringdestroy;
@interface RetireContent : NSObject
@end
@implementation RetireContent
- (void)dealloc {
	duringdestroy = mak4_hosted_panel_clear() ? 2 : 1;
}
@end

static NSEvent *
mouse(NSPanel *panel, NSEventModifierFlags flags)
{
	return [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
	    location:NSMakePoint(20, 1) modifierFlags:flags timestamp:1
	    windowNumber:panel.windowNumber context:nil eventNumber:7
	    clickCount:2 pressure:0.5];
}

static NSEvent *
retarget(NSPanel *panel, NSEvent *event)
{
	return ((id (*)(id, SEL, id))objc_msgSend)(panel,
	    sel_registerName("retargetItemEvent:"), event);
}

static void
geometry(NSPanel *panel)
{
	NSRect frame, rect, native;
	NSView *view;
	NSEvent *event, *changed;

	frame = NSMakeRect(-10000, -10000, 60, 48);
	CHECK(NSEqualRects([panel constrainFrameRect:frame toScreen:nil], frame));
	rect = NSMakeRect(2, 3, 12, 8);
	native = [panel convertRectToScreen:rect];
	mak4_hosted_panel_frame(panel, NSMakeRect(100, 200, 60, 48));
	CHECK(NSEqualRects([panel convertRectToScreen:rect],
	    NSMakeRect(102, 203, 12, 8)));
	mak4_hosted_panel_frame(panel, NSZeroRect);
	CHECK(NSEqualRects([panel convertRectToScreen:rect], native));
	view = [[NSView alloc] initWithFrame:NSMakeRect(10, 13, 30, 22)];
	[panel.contentView addSubview:view];
	mak4_hosted_panel_content(panel, view);
	event = mouse(panel, 0);
	changed = retarget(panel, event);
	CHECK(changed != event);
	CHECK(NSEqualPoints(changed.locationInWindow, NSMakePoint(20, 14)));
	CHECK(changed.type == event.type && changed.timestamp == event.timestamp);
	CHECK(changed.eventNumber == 7 && changed.clickCount == 2);
	CHECK(changed.pressure == event.pressure);
	event = mouse(panel, NSEventModifierFlagCommand);
	CHECK(retarget(panel, event) == event);
	[view removeFromSuperview];
	CHECK(retarget(panel, event) == event);
	mak4_hosted_panel_content(panel, nil);
}

static void
weakcontent(NSPanel *panel)
{
	__weak NSView *released;

	@autoreleasepool {
		NSView *view = [NSView new];

		released = view;
		mak4_hosted_panel_content(panel, view);
	}
	CHECK(!released && ![panel valueForKey:@"itemContent"]);
}

static void
monitor(NSPanel *panel)
{
	NSView *view;

	view = [[NSView alloc] initWithFrame:NSMakeRect(10, 13, 30, 22)];
	[panel.contentView addSubview:view];
	mak4_hosted_panel_content(panel, view);
	[panel sendEvent:mouse(panel, 0)];
	CHECK([panel valueForKey:@"pressMonitor"]);
	[panel close];
	CHECK(![panel valueForKey:@"pressMonitor"]);
}

int
main(void)
{
	NSPanel *panel;
	NSString *name;
	__weak NSPanel *released;

	@autoreleasepool {
		[NSApplication sharedApplication];
		[NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
		panel = mak4_hosted_panel_create(NSMakeRect(-10000, -10000, 60, 48),
		    NULL);
		CHECK(panel);
		panel.releasedWhenClosed = NO;
		released = panel;
		name = NSStringFromClass(object_getClass(panel));
		CHECK(!mak4_hosted_panel_clear());
		geometry(panel);
		weakcontent(panel);
		monitor(panel);
		panel = nil;
	}
	CHECK(!released && mak4_hosted_panel_clear());
	CHECK(!objc_lookUpClass(name.UTF8String));
	CHECK(mak4_hosted_panel_clear());
	@autoreleasepool {
		panel = mak4_hosted_panel_create(NSZeroRect, NULL);
		CHECK(panel);
		panel.releasedWhenClosed = NO;
		[panel close];
		objc_setAssociatedObject(panel, &duringdestroy, [RetireContent new],
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		panel = nil;
	}
	CHECK(duringdestroy == 1);
	CHECK(mak4_hosted_panel_clear());
	puts("PASS: unconstrained frames, composed coordinates, native event "
	    "retargeting, weak content, monitor cleanup and class retirement");
	return 0;
}
