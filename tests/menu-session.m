#import <AppKit/AppKit.h>
#include <CoreText/CoreText.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../src/objc.h"
#include "../src/menubar/menu-accessibility.h"
#include "../src/objc.h"
#include "../src/menubar/menu-model.h"
#include "../src/menubar/menu-view.h"
#include "../src/menubar/menu-session.h"
#include "../src/menubar/popup-hold.h"
#include "../src/menubar/native-events.h"
#include "../src/menubar/menu-input.h"
#include "../src/menubar/menu-sources.h"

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

@interface SessionPanel : NSWindow
@property(nonatomic) BOOL presented;
@end
@implementation SessionPanel
- (BOOL)isVisible { return self.presented; }
- (void)close { self.presented = NO; [super close]; }
@end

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

@interface InputTracker : NSObject {
@public
	NSMenu *_rootMenu;
}
@end
@implementation InputTracker
- (id)_firstContextualImpl { return nil; }
@end

@interface InputContext : NSObject
@property NSMenu *menu;
@end
@implementation InputContext
- (id)_firstContextualImpl { return self; }
@end

@interface InputMenu : NSMenu
@property NSMenuItem *selected;
@property NSMenu *attached;
@end
@implementation InputMenu
- (NSMenuItem *)highlightedItem { return self.selected; }
- (NSMenu *)attachedMenu { return self.attached; }
@end

static NSArray *inputviews;
static struct mak4_menu_source inputsource;
static struct mak4_menu_sources inputsources = { .v = &inputsource, .n = 1 };

static void
readinput(struct Mak4MenuInput *state)
{
	state->integrated = 1;
	state->height = 30;
	state->sources = &inputsources;
	state->views = inputviews;
	state->model = mak4_menu_view_data(inputviews.firstObject)->entries;
}

static NSUserInterfaceLayoutDirection
rtl(id app, SEL selector)
{
	(void)app; (void)selector;
	return NSUserInterfaceLayoutDirectionRightToLeft;
}

static NSEvent *
arrow(unsigned short code)
{
	return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
	    modifierFlags:0 timestamp:0 windowNumber:0 context:nil characters:@""
	    charactersIgnoringModifiers:@"" isARepeat:NO keyCode:code];
}

static void
input(NSView *view)
{
	const struct Mak4NativeEventCalls *events = &mak4_menu_input_events;
	struct Mak4MenuSession *s = &mak4_menu_session;
	const struct Mak4MenuEntry *second;
	InputTracker *tracker, *foreign;
	InputContext *context;
	InputMenu *menu;
	NSWindow *window;
	NSEvent *event, *same;
	NSMenuItem *selected;
	double x;
	Method direction;
	IMP original;

	menu = [InputMenu new];
	mak4_menu_session_present(nil, nil, menu);
	tracker = [InputTracker new];
	tracker->_rootMenu = menu;
	foreign = [InputTracker new];
	foreign->_rootMenu = [NSMenu new];
	events->begin(foreign);
	CHECK(!s->tracker);
	events->begin(tracker);
	CHECK(s->tracker == tracker);
	tracker->_rootMenu = nil;
	CHECK(!events->key(foreign, arrow(124)));
	CHECK(events->key(tracker, arrow(124)) && s->pending == 1);
	mak4_menu_session_cancel(1);
	mak4_menu_session_track(nil);
	context = [InputContext new];
	context.menu = menu;
	events->begin(context);
	CHECK(s->tracker == context);
	CHECK(events->key(context, arrow(123)) && s->pending == 2);
	mak4_menu_session_cancel(1);
	direction = class_getInstanceMethod(NSApp.class,
	    @selector(userInterfaceLayoutDirection));
	original = method_setImplementation(direction, (IMP)rtl);
	@try {
		CHECK(events->key(context, arrow(124)) && s->pending == 2);
	} @finally {
		method_setImplementation(direction, original);
	}
	mak4_menu_session_cancel(1);
	second = mak4_menu_model_entry(mak4_menu_view_data(view)->entries, 1);
	second->item.enabled = NO;
	CHECK(events->key(context, arrow(124)) && s->pending == 2);
	mak4_menu_session_cancel(1);
	second->item.enabled = YES;
	selected = [NSMenuItem new];
	menu.selected = selected;
	selected.view = [NSView new];
	CHECK(!events->key(context, arrow(124)));
	selected.view = nil;
	selected.submenu = [NSMenu new];
	CHECK(!events->key(context, arrow(124)));
	selected.submenu = nil;
	menu.attached = [NSMenu new];
	CHECK(!events->key(context, arrow(123)));
	menu.attached = nil;
	CHECK(!events->key(context, arrow(126)));
	mak4_menu_input_configure(readinput);
	inputviews = @[view];
	inputsource.id = 1;
	mak4_menu_view_data(view)->source = 1;
	inputsource.slot = CGRectMake(-10000, -10000, 1000, 30);
	x = NSMinX(second->rect) + 1;
	window = [[NSWindow alloc] initWithContentRect:NSMakeRect(-10000, -10000, 100, 30)
	    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
	window.releasedWhenClosed = NO;
	event = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
	    location:NSMakePoint(x, 1) modifierFlags:0 timestamp:s->openedAt - 1
	    windowNumber:window.windowNumber context:nil eventNumber:1 clickCount:1 pressure:1];
	CHECK(events->down(context, event) && !s->pendingView);
	event = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
	    location:NSMakePoint(x, 1) modifierFlags:0 timestamp:s->openedAt + 1
	    windowNumber:window.windowNumber context:nil eventNumber:1 clickCount:1 pressure:1];
	CHECK(events->mouse(context, event) && !s->pendingView);
	CHECK(events->down(context, event) && s->pending == 1);
	same = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown
	    location:NSMakePoint(1, 1) modifierFlags:0 timestamp:s->openedAt + 1
	    windowNumber:window.windowNumber context:nil eventNumber:1 clickCount:1 pressure:1];
	CHECK(events->down(context, same) && !s->pendingView);
	second->item.enabled = NO;
	CHECK(!events->mouse(context, event));
	CHECK(!events->down(context, event));
	second->item.enabled = YES;
	CHECK(!events->cancel([NSMenu new]));
	CHECK(events->cancel(menu));
	[window close];
	inputviews = nil;
	mak4_menu_input_configure(NULL);
}

static void
track(NSView *view, NSInteger index)
{
	tracks++;
	CHECK(mak4_menu_session_selected(view, index));
	mak4_menu_session_present(nil, nil, [NSMenu new]);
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
	} else if (mode == 7) {
		input(view);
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
	NSMenuItem *a, *b, *c;
	NSEvent *event;
	unsigned before;
	int caught = 0;

	view = mak4_menu_view_create(NSMakeRect(0, 0, 200, 30),
	    &viewcalls, NULL);
	CHECK(view);
	a = [[NSMenuItem alloc] initWithTitle:@"First" action:NULL keyEquivalent:@""];
	b = [[NSMenuItem alloc] initWithTitle:@"Second" action:NULL keyEquivalent:@""];
	c = [[NSMenuItem alloc] initWithTitle:@"Third" action:NULL keyEquivalent:@""];
	model = mak4_menu_model_create(@[a, b, c], source,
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
	panel = [[SessionPanel alloc] initWithContentRect:view.frame
	    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered
	    defer:YES];
	panel.releasedWhenClosed = NO;
	[(SessionPanel *)panel setPresented:YES];
	openitem(view, 0);
	CHECK(!panel.visible && !mak4_menu_session.closing);
	panel = nil;
	mode = 7;
	openitem(view, 0);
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
