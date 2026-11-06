#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <CoreText/CoreText.h>
#include <stddef.h>
#include <stdint.h>

#include "menu-accessibility.h"
#include "../objc.h"
#include "menu-model.h"
#include "menu-view.h"
#include "menu-session.h"
#include "popup-hold.h"

struct Mak4MenuSession mak4_menu_session = {
	.index = -1, .pending = -1, .closedIndex = -1, .closedAt = -1
};
static const short wakesubtype = 0x4d35;

static int
valid(NSView *view, NSInteger index)
{
	return view && mak4_menu_view_data(view)->attached && index >= 0 &&
	    mak4_menu_model_entry(mak4_menu_view_data(view)->entries, index);
}

void
mak4_menu_session_cancel(int withdraw)
{
	struct Mak4MenuSession *s = &mak4_menu_session;

	if (withdraw) {
		s->pendingView = nil;
		s->pending = -1;
	}
	if (!s->menu)
		return;
	s->calls->cancel(s->menu);
	if (!s->woken) {
		s->woken = 1;
		[NSApp postEvent:[NSEvent otherEventWithType:
		    NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0
		    timestamp:0 windowNumber:0 context:nil subtype:wakesubtype
		    data1:(NSInteger)s data2:0] atStart:NO];
	}
}

static void
dropwake(void)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	NSMutableArray *others;
	NSEvent *event;

	if (!s->woken)
		return;
	s->woken = 0;
	others = [NSMutableArray new];
	while ((event = [NSApp nextEventMatchingMask:NSEventMaskApplicationDefined
	    untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES]))
		if (event.subtype != wakesubtype || event.data1 != (NSInteger)s)
			[others addObject:event];
	for (event in others.reverseObjectEnumerator)
		[NSApp postEvent:event atStart:YES];
}

void
mak4_menu_session_presentation_end(void)
{
	struct Mak4MenuSession *s = &mak4_menu_session;

	s->menu = nil;
	s->sourceMenu = nil;
	s->tracker = nil;
	s->popup = nil;
}

static void
finish(NSView *view, NSInteger index, int completed)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	NSWindow *closing;
	int switching;

	s->closedView = view;
	s->closedIndex = index;
	s->closedAt = NSProcessInfo.processInfo.systemUptime;
	dropwake();
	mak4_menu_session_presentation_end();
	closing = s->closing;
	s->closing = nil;
	s->view = nil;
	s->index = -1;
	if (!completed) {
		s->pendingView = nil;
		s->pending = -1;
	}
	switching = valid(s->pendingView, s->pending);
	@try {
		if (!switching) {
			mak4_popup_hold_end(1);
			s->calls->publish();
		}
		view.hovered = [view indexAtScreenPoint:NSEvent.mouseLocation];
		[view setNeedsDisplay:YES];
	} @finally {
		[closing orderOut:nil];
		[closing close];
	}
}

void
mak4_menu_session_open(NSView *view NS_VALID_UNTIL_END_OF_SCOPE,
    NSInteger index, const struct Mak4MenuSessionCalls *calls)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	NSView *next;
	NSInteger nextindex;
	int completed;

	if (!valid(view, index))
		return;
	if (s->view) {
		if (s->view == view && s->index == index)
			return;
		s->pendingView = view;
		s->pending = index;
		mak4_popup_hold_begin(objc_getClass("NSPopupMenuWindow"));
		mak4_menu_session_cancel(0);
		return;
	}
	s->calls = calls;
	while (valid(view, index)) {
		s->view = view;
		s->index = index;
		s->pendingView = nil;
		s->pending = -1;
		s->openedAt = NSProcessInfo.processInfo.systemUptime;
		completed = 0;
		@try {
			calls->publish();
			calls->track(view, index);
			completed = 1;
		} @finally {
			finish(view, index, completed);
		}
		next = s->pendingView;
		nextindex = s->pending;
		s->pendingView = nil;
		s->pending = -1;
		view = next;
		index = nextindex;
	}
	/* A detached queued target cannot retain a half-finished switch. */
	s->pendingView = nil;
	s->pending = -1;
	mak4_popup_hold_end(1);
}

int
mak4_menu_session_selected(NSView *view, NSInteger index)
{
	return view && mak4_menu_session.view == view &&
	    mak4_menu_session.index == index;
}

int
mak4_menu_session_closed(NSView *view, NSInteger index, double timestamp)
{
	struct Mak4MenuSession *s = &mak4_menu_session;

	return !s->view && view && s->closedView == view &&
	    s->closedIndex == index && timestamp <= s->closedAt;
}

void
mak4_menu_session_press(NSView *view, NSInteger index, double timestamp,
    const struct Mak4MenuSessionCalls *calls)
{
	if (mak4_menu_session_selected(view, index))
		mak4_menu_session_cancel(1);
	else if (!mak4_menu_session_closed(view, index, timestamp))
		mak4_menu_session_open(view, index, calls);
}

void
mak4_menu_session_dispose(NSView *view, NSWindow *panel)
{
	struct Mak4MenuSession *s = &mak4_menu_session;

	if (s->view && s->view == view) {
		if (panel)
			s->closing = panel;
		mak4_menu_session_cancel(0);
	} else {
		[panel orderOut:nil];
		[panel close];
	}
}
