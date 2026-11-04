#import <AppKit/AppKit.h>
#include <CoreText/CoreText.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/menubar/menu-accessibility.h"
#include "../src/menubar/menu-model.h"
#include "../src/menubar/menu-view.h"
#include "../src/menubar/menu-session.h"
#include "../src/menubar/popup-hold.h"

#define CHECK(e) do { \
	if (!(e)) { \
		fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
		exit(1); \
	} \
} while (0)

static unsigned tracks, cancels, publications;
static int mode;
static NSWindow *panel;
static const struct Mak4MenuSessionCalls calls;

static void changed(void) {}
static void observer(int delta) { (void)delta; }
static void draw(CGContextRef c, NSRect b, NSRect d)
{
	(void)c; (void)b; (void)d;
}
static int active(NSView *v) { (void)v; return 1; }
static NSRect slot(NSView *v) { return v.frame; }
static void openitem(NSView *v, NSInteger i)
{
	mak4_menu_session_open(v, i, &calls);
}
static void press(NSView *v, NSInteger i, double t)
{
	mak4_menu_session_press(v, i, t, &calls);
}
static const struct Mak4MenuViewCalls viewcalls = {
	changed, observer, draw, mak4_menu_session_selected, active, slot,
	press, openitem
};
static id source(NSMenuItem *item, int first)
{
	(void)first;
	return item.title;
}
static void
publish(void)
{
	publications++;
	if (mode == 6 && mak4_menu_session.view)
		[NSException raise:@"SessionTest" format:@"preparation failed"];
}
static void cancel(NSMenu *menu) { CHECK(menu); cancels++; }

static void
track(NSView *view, NSInteger index)
{
	tracks++;
	CHECK(mak4_menu_session_selected(view, index));
	mak4_menu_session.menu = [NSMenu new];
	if (mode == 1 && index == 0) {
		openitem(view, 1);
		CHECK(mak4_menu_session.pending == 1);
	} else if (mode == 2) {
		openitem(view, 1);
		press(view, index, 0);
		CHECK(!mak4_menu_session.pendingView);
	} else if (mode == 3) {
		openitem(view, 1);
		[NSException raise:@"SessionTest" format:@"tracking failed"];
	} else if (mode == 4) {
		mak4_menu_session_dispose(view, panel);
		CHECK(mak4_menu_session.closing == panel);
	} else if (mode == 5) {
		openitem(view, 1);
		[view detach];
	}
}
static const struct Mak4MenuSessionCalls calls = {track, publish, cancel};

static void
run(void)
{
	NSView *view;
	NSObject *model;
	NSMenuItem *a, *b;
	NSEvent *event;
	unsigned before;
	int caught = 0;

	view = mak4_menu_view_create(NSMakeRect(0, 0, 200, 30),
	    &viewcalls, NULL);
	CHECK(view);
	a = [[NSMenuItem alloc] initWithTitle:@"First" action:NULL keyEquivalent:@""];
	b = [[NSMenuItem alloc] initWithTitle:@"Second" action:NULL keyEquivalent:@""];
	model = mak4_menu_model_create(@[a, b], source,
	    [NSFont menuBarFontOfSize:16], NSColor.grayColor,
	    NSColor.whiteColor, 0, 30);
	[view adopt:model];
	mode = 1;
	openitem(view, 0);
	CHECK(tracks == 2 && cancels == 1 && publications == 3);
	CHECK(!mak4_menu_session.view && !mak4_menu_session.menu);
	CHECK(!mak4_menu_session.woken);
	before = tracks;
	press(view, 1, mak4_menu_session.closedAt);
	CHECK(tracks == before);
	mode = 2;
	event = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
	    location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:0
	    context:nil subtype:123 data1:456 data2:0];
	[NSApp postEvent:event atStart:YES];
	openitem(view, 0);
	CHECK(tracks == before + 1);
	event = [NSApp nextEventMatchingMask:NSEventMaskApplicationDefined
	    untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES];
	CHECK(event && event.subtype == 123 && event.data1 == 456);
	mode = 3;
	@try {
		openitem(view, 0);
	} @catch (NSException *exception) {
		CHECK([exception.name isEqual:@"SessionTest"]);
		caught = 1;
	}
	CHECK(caught && !mak4_menu_session.view && !mak4_menu_session.menu);
	CHECK(!mak4_menu_session.pendingView && !mak4_menu_session.woken);
	mode = 6;
	caught = 0;
	before = tracks;
	@try {
		openitem(view, 0);
	} @catch (NSException *exception) {
		CHECK([exception.name isEqual:@"SessionTest"]);
		caught = 1;
	}
	CHECK(caught && tracks == before && !mak4_menu_session.view);
	mode = 4;
	panel = [[NSWindow alloc] initWithContentRect:view.frame
	    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered
	    defer:NO];
	panel.releasedWhenClosed = NO;
	[panel orderFront:nil];
	openitem(view, 0);
	CHECK(!panel.visible && !mak4_menu_session.closing);
	panel = nil;
	mode = 5;
	before = tracks;
	openitem(view, 0);
	CHECK(tracks == before + 1 && !mak4_menu_session.pendingView);
	CHECK(!mak4_menu_session.view && !mak4_menu_session.menu);
}

int
main(void)
{
	@autoreleasepool {
		[NSApplication sharedApplication];
		run();
	}
	CHECK(!mak4_menu_session.closedView);
	CHECK(mak4_menu_view_clear());
	CHECK(mak4_menu_model_clear());
	CHECK(mak4_popup_hold_remove());
	puts("menu-session: switching, cancellation and exception cleanup passed");
	return 0;
}
