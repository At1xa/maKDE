#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>

#include "../objc.h"
#include "menu-accessibility.h"
#include "menu-model.h"
#include "menu-view.h"
#include "menu-session.h"
#include "popup-hold.h"

/* NSEventTypeApplicationDefined and its mask. */
#define APPDEFINED 15
#define APPDEFINEDMASK (1ULL << APPDEFINED)

extern id NSApp;

struct Mak4MenuSession mak4_menu_session = {
	.index = -1, .pending = -1, .closedIndex = -1, .closedAt = -1
};
static const short wakesubtype = 0x4d35;

static void
assign(id *field, id value)
{
	if (value)
		CFRetain(value);
	if (*field)
		CFRelease(*field);
	*field = value;
}

#define SET(field, value) assign((id *)&(field), (value))

static int
valid(id view, long index)
{
	return view && mak4_menu_view_data(view)->attached && index >= 0 &&
	    mak4_menu_model_entry(mak4_menu_view_data(view)->entries,
	    (unsigned long)index);
}

static double
uptime(void)
{
	return MSG(double, MSG(id, CLS("NSProcessInfo"), "processInfo"),
	    "systemUptime");
}

void
mak4_menu_session_cancel(int withdraw)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	id event;

	if (withdraw) {
		SET(s->pendingView, 0);
		s->pending = -1;
	}
	if (!s->menu)
		return;
	s->calls->cancel(s->menu);
	if (!s->woken) {
		s->woken = 1;
		event = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
		    double, long, id, short, long, long))objc_msgSend)(
		    CLS("NSEvent"), sel_registerName("otherEventWithType:location:"
		    "modifierFlags:timestamp:windowNumber:context:subtype:data1:"
		    "data2:"), APPDEFINED, CGPointZero, 0, 0, 0, 0, wakesubtype,
		    (long)s, 0);
		MSG2(void, NSApp, "postEvent:atStart:", id, event, BOOL, NO);
	}
}

static void
dropwake(void)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	id others, event;
	unsigned long i;

	if (!s->woken)
		return;
	s->woken = 0;
	others = MSG(id, CLS("NSMutableArray"), "array");
	while ((event = MSG4(id, NSApp,
	    "nextEventMatchingMask:untilDate:inMode:dequeue:", unsigned long long,
	    APPDEFINEDMASK, id, 0, id, (id)kCFRunLoopDefaultMode, BOOL, YES)))
		if (MSG(short, event, "subtype") != wakesubtype ||
		    MSG(long, event, "data1") != (long)s)
			MSG1(void, others, "addObject:", id, event);
	for (i = MSG(unsigned long, others, "count"); i > 0; i--)
		MSG2(void, NSApp, "postEvent:atStart:", id,
		    MSG1(id, others, "objectAtIndex:", unsigned long, i - 1),
		    BOOL, YES);
}

void
mak4_menu_session_present(id popup, id source, id menu)
{
	struct Mak4MenuSession *s = &mak4_menu_session;

	SET(s->popup, popup);
	SET(s->sourceMenu, source);
	SET(s->menu, menu);
}

void
mak4_menu_session_presentation_end(void)
{
	struct Mak4MenuSession *s = &mak4_menu_session;

	SET(s->menu, 0);
	SET(s->sourceMenu, 0);
	SET(s->tracker, 0);
	SET(s->popup, 0);
}

void
mak4_menu_session_track(id tracker)
{
	SET(mak4_menu_session.tracker, tracker);
}

/* Runs while an exception unwinds too (-fexceptions), as @finally did. */
static void
dismiss(id *closing)
{
	if (!*closing)
		return;
	MSG1(void, *closing, "orderOut:", id, 0);
	MSG(void, *closing, "close");
	CFRelease(*closing);
}

static void
finish(id view, long index, int completed)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	id closing __attribute__((cleanup(dismiss))) = 0;
	int switching;

	objc_storeWeak((id *)&s->closedView, view);
	s->closedIndex = index;
	s->closedAt = uptime();
	dropwake();
	mak4_menu_session_presentation_end();
	closing = s->closing;
	s->closing = 0;
	SET(s->view, 0);
	s->index = -1;
	if (!completed) {
		SET(s->pendingView, 0);
		s->pending = -1;
	}
	switching = valid(s->pendingView, s->pending);
	if (!switching) {
		mak4_popup_hold_end(1);
		s->calls->publish();
	}
	MSG1(void, view, "setHovered:", long, MSG1(long, view,
	    "indexAtScreenPoint:", CGPoint, MSG(CGPoint, CLS("NSEvent"),
	    "mouseLocation")));
	MSG1(void, view, "setNeedsDisplay:", BOOL, YES);
}

/* Releases while an exception unwinds too. */
static void
releasing(id *object)
{
	if (*object)
		CFRelease(*object);
}

struct Opened {
	id view;
	long index;
	int completed;
};

static void
finished(struct Opened *o)
{
	finish(o->view, o->index, o->completed);
	CFRelease(o->view);
}

static void
track(id view, long index, const struct Mak4MenuSessionCalls *calls)
{
	struct Opened o __attribute__((cleanup(finished))) =
	    {(id)CFRetain(view), index, 0};

	calls->publish();
	calls->track(view, index);
	o.completed = 1;
}

void
mak4_menu_session_open(id view, long index,
    const struct Mak4MenuSessionCalls *calls)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	id next, current __attribute__((cleanup(releasing))) = 0;

	if (!valid(view, index))
		return;
	if (s->view) {
		if (s->view == view && s->index == index)
			return;
		SET(s->pendingView, view);
		s->pending = index;
		mak4_popup_hold_begin(objc_getClass("NSPopupMenuWindow"));
		mak4_menu_session_cancel(0);
		return;
	}
	s->calls = calls;
	current = (id)CFRetain(view);
	while (valid(current, index)) {
		SET(s->view, current);
		s->index = index;
		SET(s->pendingView, 0);
		s->pending = -1;
		s->openedAt = uptime();
		track(current, index, calls);
		/* Taken over: the pending view's reference moves to current. */
		next = s->pendingView;
		s->pendingView = 0;
		index = s->pending;
		s->pending = -1;
		CFRelease(current);
		current = next;
	}
	/* A detached queued target cannot retain a half-finished switch. */
	SET(s->pendingView, 0);
	s->pending = -1;
	mak4_popup_hold_end(1);
}

int
mak4_menu_session_selected(id view, long index)
{
	return view && mak4_menu_session.view == view &&
	    mak4_menu_session.index == index;
}

int
mak4_menu_session_closed(id view, long index, double timestamp)
{
	struct Mak4MenuSession *s = &mak4_menu_session;

	id closed;
	int same;

	if (s->view || !view)
		return 0;
	closed = objc_loadWeakRetained((id *)&s->closedView);
	same = closed == view;
	if (closed)
		CFRelease(closed);
	return same && s->closedIndex == index && timestamp <= s->closedAt;
}

void
mak4_menu_session_press(id view, long index, double timestamp,
    const struct Mak4MenuSessionCalls *calls)
{
	if (mak4_menu_session_selected(view, index))
		mak4_menu_session_cancel(1);
	else if (!mak4_menu_session_closed(view, index, timestamp))
		mak4_menu_session_open(view, index, calls);
}

void
mak4_menu_session_dispose(id view, id panel)
{
	struct Mak4MenuSession *s = &mak4_menu_session;

	if (s->view && s->view == view) {
		if (panel)
			SET(s->closing, panel);
		mak4_menu_session_cancel(0);
	} else if (panel) {
		MSG1(void, panel, "orderOut:", id, 0);
		MSG(void, panel, "close");
	}
}
