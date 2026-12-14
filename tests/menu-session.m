#define TEST_APPKIT
#include "helpers.h"
#include <CoreText/CoreText.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>

#include "../src/objc.h"
#include "../src/menubar/menu-model.h"
#include "../src/menubar/native-events.h"
#include "../src/menubar/popup-hold.h"
#include "../src/menubar/popup-session.h"

static unsigned tracks, cancels, publications, reposts;
static CGPoint repost_pt;
static unsigned long repost_btn;
static double repost_ts;
static void on_repost(CGPoint pt, unsigned long btn, unsigned long mods,
                      double ts, void *ctx) {
	(void)mods; (void)ctx;
	reposts++; repost_pt = pt; repost_btn = btn; repost_ts = ts;
}
static int mode;
static const struct MkdMenuSessionCalls calls;

static void changed(void) {}
static void observer(int delta) { (void)delta; }
static NSRect slot(NSView *v) { return v.frame; }
static void openitem(NSView *v, NSInteger i) { mkd_menu_session_open(v, i, &calls); }
static void press(NSView *v, NSInteger i, double t) { mkd_menu_session_press(v, i, t, &calls); }
static int axcancel(NSView *v, NSInteger i) {
	if (!mkd_menu_session_selected(v, i) || !mkd_menu_session.menu)
		return 0;
	mkd_menu_session_cancel(1);
	return 1;
}
static const struct MkdMenuViewCalls viewcalls = {
	changed, observer, mkd_menu_session_selected, slot, press, openitem, axcancel
};
static id source(NSMenuItem *item, int first) { (void)first; return item.title; }
static void publish(void) {
	publications++;
	if (mode == 6 && mkd_menu_session.view) [NSException raise:@"SessionTest" format:@"preparation failed"];
}
static void cancel(NSMenu *menu) { CHECK(menu); cancels++; }

@interface InputTracker : NSObject { @public NSMenu *_rootMenu; }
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
static struct mkd_menu_source inputsource;
static struct mkd_menu_sources inputsources = { .v = &inputsource, .n = 1 };

static void readinput(struct MkdMenuInput *state) {
	state->height = 30;
	state->sources = &inputsources; state->views = inputviews;
	state->model = mkd_menu_view_data(inputviews.firstObject)->entries;
}

static NSUserInterfaceLayoutDirection rtl(id app, SEL selector) {
	(void)app; (void)selector;
	return NSUserInterfaceLayoutDirectionRightToLeft;
}

static NSEvent *arrow(unsigned short code) {
	return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0
	    timestamp:0 windowNumber:0 context:nil characters:@"" charactersIgnoringModifiers:@"" isARepeat:NO keyCode:code];
}

static NSEvent *clickdown(double x, double t, NSWindow *w) {
	return [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:NSMakePoint(x, 1) modifierFlags:0
	    timestamp:t windowNumber:w.windowNumber context:nil eventNumber:1 clickCount:1 pressure:1];
}

static void input(NSView *view) {
	const struct MkdNativeEventCalls *events = mkd_popup_session_events();
	struct MkdMenuSession *s = &mkd_menu_session;
	InputMenu *menu = [InputMenu new];
	InputTracker *tracker = [InputTracker new], *foreign = [InputTracker new];
	InputContext *context = [InputContext new];
	Method direction = class_getInstanceMethod(NSApp.class, @selector(userInterfaceLayoutDirection));
	IMP original;
	const struct MkdMenuEntry *second = mkd_menu_model_entry(mkd_menu_view_data(view)->entries, 1);
	NSMenuItem *selected = [NSMenuItem new];
	double x = NSMinX(second->rect) + 1;
	NSWindow *window;
	NSEvent *event;

	mkd_menu_session_present(nil, nil, menu);
	tracker->_rootMenu = menu; foreign->_rootMenu = [NSMenu new];
	events->begin(foreign);
	CHECK(!events->key(foreign, arrow(124)));
	events->begin(tracker);
	tracker->_rootMenu = nil;
	CHECK(!events->key(foreign, arrow(124)));
	CHECK(events->key(tracker, arrow(124)) && s->pending == 1);
	mkd_menu_session_cancel(1);
	context.menu = menu;
	events->begin(context);
	CHECK(!events->key(tracker, arrow(124)));
	CHECK(events->key(context, arrow(123)) && s->pending == 2);
	mkd_menu_session_cancel(1);
	original = method_setImplementation(direction, (IMP)rtl);
	@try { CHECK(events->key(context, arrow(124)) && s->pending == 2); }
	@finally { method_setImplementation(direction, original); }
	mkd_menu_session_cancel(1);
	second->item.enabled = NO;
	CHECK(events->key(context, arrow(124)) && s->pending == 2);
	mkd_menu_session_cancel(1);
	second->item.enabled = YES;
	menu.selected = selected;
	selected.view = [NSView new]; CHECK(!events->key(context, arrow(124)));
	selected.view = nil; selected.submenu = [NSMenu new]; CHECK(!events->key(context, arrow(124)));
	selected.submenu = nil; menu.attached = [NSMenu new]; CHECK(!events->key(context, arrow(123)));
	menu.attached = nil; CHECK(!events->key(context, arrow(126)));
	mkd_menu_input_configure(readinput);
	inputviews = @[view]; inputsource.id = 1;
	mkd_menu_view_data(view)->source = 1;
	inputsource.slot = CGRectMake(-10000, -10000, 1000, 30);
	window = [[NSWindow alloc] initWithContentRect:NSMakeRect(-10000, -10000, 100, 30)
	    styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
	window.releasedWhenClosed = NO;
	event = clickdown(x, s->openedAt - 1, window);
	CHECK(events->down(context, event) && !s->pendingView);
	event = clickdown(x, s->openedAt + 1, window);
	CHECK(events->mouse(context, event) && !s->pendingView);
	CHECK(events->down(context, event) && s->pending == 1);
	CHECK(events->down(context, clickdown(1, s->openedAt + 1, window)) && !s->pendingView);
	second->item.enabled = NO;
	CHECK(!events->mouse(context, event) && !events->down(context, event));
	second->item.enabled = YES;
	CHECK(!events->cancel([NSMenu new]) && events->cancel(menu));
	if (NSScreen.mainScreen) {
		CGRect scr = NSScreen.mainScreen.frame;
		CGPoint fpt = CGPointMake(CGRectGetMinX(scr) + 42, CGRectGetMaxY(scr) - 10);
		NSEvent *fev = [NSEvent mouseEventWithType:NSEventTypeRightMouseDown location:fpt
		    modifierFlags:0 timestamp:s->openedAt + 2 windowNumber:0 context:nil
		    eventNumber:2 clickCount:1 pressure:1];
		CHECK(events->down(context, fev) && !s->pendingView);
	}
	[window close];
	inputviews = nil;
	mkd_menu_input_configure(NULL);
}

static void track(NSView *view, NSInteger index) {
	tracks++;
	CHECK(mkd_menu_session_selected(view, index));
	mkd_menu_session_present(nil, nil, [NSMenu new]);
	if (mode == 1 && index == 0) { openitem(view, 1); CHECK(mkd_menu_session.pending == 1); }
	else if (mode == 2) { openitem(view, 1); press(view, index, 0); CHECK(!mkd_menu_session.pendingView); }
	else if (mode == 3) { openitem(view, 1); [NSException raise:@"SessionTest" format:@"tracking failed"]; }
	else if (mode == 4) { mkd_menu_session_dispose(view); }
	else if (mode == 7) input(view);
	else if (mode == 5) { openitem(view, 1); [view detach]; }
}
static const struct MkdMenuSessionCalls calls = {track, publish, cancel};

static int open_throws(NSView *view) {
	int caught = 0;
	@try { openitem(view, 0); }
	@catch (NSException *exception) { CHECK([exception.name isEqual:@"SessionTest"]); caught = 1; }
	return caught;
}

static void run(void) {
	NSView *view = mkd_menu_view_create(NSMakeRect(0, 0, 200, 30), &viewcalls);
	NSMenuItem *a = [[NSMenuItem alloc] initWithTitle:@"First" action:NULL keyEquivalent:@""];
	NSMenuItem *b = [[NSMenuItem alloc] initWithTitle:@"Second" action:NULL keyEquivalent:@""];
	NSMenuItem *c = [[NSMenuItem alloc] initWithTitle:@"Third" action:NULL keyEquivalent:@""];
	NSObject *model = mkd_menu_model_create(@[a, b, c], source, [NSFont menuBarFontOfSize:16],
	    0, 30);
	unsigned before;
	NSEvent *event;

	CHECK(view);
	[view adopt:model];
	mode = 1; openitem(view, 0);
	CHECK(tracks == 2 && cancels == 1 && publications == 3);
	CHECK(!mkd_menu_session.view && !mkd_menu_session.menu && !mkd_menu_session.woken);
	before = tracks;
	press(view, 1, mkd_menu_session.closedAt);
	CHECK(tracks == before);
	mode = 2;
	event = [NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0
	    timestamp:0 windowNumber:0 context:nil subtype:123 data1:456 data2:0];
	[NSApp postEvent:event atStart:YES];
	openitem(view, 0);
	CHECK(tracks == before + 1);
	event = [NSApp nextEventMatchingMask:NSEventMaskApplicationDefined untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES];
	CHECK(event && event.subtype == 123 && event.data1 == 456);
	mode = 3;
	CHECK(open_throws(view) && !mkd_menu_session.view && !mkd_menu_session.menu &&
	    !mkd_menu_session.pendingView && !mkd_menu_session.woken);
	mode = 6; before = tracks;
	CHECK(open_throws(view) && tracks == before && !mkd_menu_session.view);
	mode = 4; before = cancels;
	openitem(view, 0);
	CHECK(cancels == before + 1 && !mkd_menu_session.view);
	mode = 7;
	reposts = 0;
	mkd_popup_session_set_repost(on_repost, NULL);
	openitem(view, 0);
	mkd_popup_session_set_repost(NULL, NULL);
	if (NSScreen.mainScreen) {
		CGRect scr = NSScreen.mainScreen.frame;
		CHECK(reposts == 1 && repost_btn == 1UL && repost_ts > 0.0 &&
		    fabs(repost_pt.x - (CGRectGetMinX(scr) + 42)) < 1.0 &&
		    fabs(repost_pt.y - (CGRectGetMaxY(scr) - 10)) < 1.0);
	}
	mode = 5; before = tracks; openitem(view, 0);
	CHECK(tracks == before + 1 && !mkd_menu_session.pendingView && !mkd_menu_session.view && !mkd_menu_session.menu &&
	    mkd_menu_session_ready());
}

int main(void) {
	@autoreleasepool { [NSApplication sharedApplication]; run(); }
	CHECK(!mkd_menu_session.closedView);
	CHECK(mkd_menu_model_clear() && mkd_popup_hold_remove());
	puts("menu-session: switching, cancellation and exception cleanup passed");
	return 0;
}
