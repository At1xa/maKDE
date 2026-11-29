#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>

#include "../objc.h"
#include "mb-objc.h"
#include "menu-accessibility.h"
#include "menu-input.h"
#include "menu-model.h"
#include "menu-session.h"
#include "menu-sources.h"
#include "menu-view.h"
#include "native-events.h"
#include "panel-geometry.h"
#include "popup-menu.h"

#define RIGHTTOLEFT 1

extern id NSApp;

static void (*readstate)(struct Mak4MenuInput *state);

void
mak4_menu_input_configure(void (*read)(struct Mak4MenuInput *state))
{
	readstate = read;
}

static int
owns(id tracking)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	Ivar root;
	id impl;
	if (!s->view || !s->menu)
		return 0;
	if (tracking && tracking == s->tracker)
		return 1;
	root = tracking ? class_getInstanceVariable(object_getClass(tracking),
	                                            "_rootMenu") :
	                  NULL;
	if (root && ivar_getTypeEncoding(root)[0] == '@' &&
	    object_getIvar(tracking, root) == s->menu)
		return 1;
	if (!mb_responds(tracking, "_firstContextualImpl"))
		return 0;
	impl = ((id (*)(id, SEL))objc_msgSend)(
		tracking, sel_registerName("_firstContextualImpl"));
	return mb_responds(impl, "menu") && MSG(id, impl, "menu") == s->menu;
}

static void
begin(id tracking)
{
	if (owns(tracking))
		mak4_menu_session_track(tracking);
}

static int
cancel(id menu)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	if (menu != s->menu && !mak4_popup_menu_owns(s->popup, menu))
		return 0;
	mak4_menu_session_cancel(0);
	return 1;
}

static CGPoint
mouselocation(void)
{
	return MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
}

static CGPoint
screenpoint(id event)
{
	id window = MSG(id, event, "window");
	return window ? MSG1(CGPoint, window, "convertPointToScreen:", CGPoint,
	                     MSG(CGPoint, event, "locationInWindow")) :
	                mouselocation();
}

static const struct Mak4MenuEntry *
entry(id view, long index)
{
	return view && index >= 0 ? mak4_menu_model_entry(
					    mak4_menu_view_data(view)->entries,
					    (unsigned long)index) :
	                            NULL;
}

static int
enabled(const struct Mak4MenuEntry *item)
{
	return item && MSG(BOOL, item->item, "isEnabled");
}
static long
screenindex(id view, CGPoint point)
{
	return MSG1(long, view, "indexAtScreenPoint:", CGPoint, point);
}
static void
sethover(id view, long index)
{
	MSG1(void, view, "setHovered:", long, index);
}

static long
title(const struct Mak4MenuInput *state, CGPoint point, id *view)
{
	const struct mak4_menu_source *source =
		mak4_menu_sources_at(state->sources, point, &point);
	const struct Mak4MenuEntry *item;
	id candidate;
	unsigned long i;

	if (!source)
		return -1;
	for (i = 0; i < mak4_count(state->views); i++) {
		candidate = mak4_at(state->views, i);
		if (mak4_menu_view_data(candidate)->source == source->id) {
			*view = candidate;
			break;
		}
	}
	if (!*view || point.y < 0 || point.y >= state->height)
		return -1;
	for (i = 0; i < mak4_menu_model_count(state->model); i++) {
		item = mak4_menu_model_entry(state->model, i);
		if (point.x >= CGRectGetMinX(item->rect) &&
		    point.x < CGRectGetMaxX(item->rect))
			return (long)i;
	}
	return -1;
}

static id
panelat(const struct Mak4MenuInput *state, CGPoint point, unsigned long *i)
{
	for (; *i < mak4_count(state->panels); ++*i) {
		id panel = mak4_at(state->panels, *i);
		if (MSG(BOOL, panel, "isVisible") &&
		    MSG(BOOL, panel, "isOnActiveSpace") &&
		    CGRectContainsPoint(MSG(CGRect, panel, "frame"), point))
			return panel;
	}
	return 0;
}

static int
down(id tracking, id event)
{
	struct Mak4MenuInput state = { 0 };
	CGPoint point;
	id view = 0, panel;
	long index = -1;
	unsigned long i = 0;

	if (!owns(tracking))
		return 0;
	if (MSG(double, event, "timestamp") < mak4_menu_session.openedAt)
		return 1;
	readstate(&state);
	point = screenpoint(event);
	if (state.integrated)
		index = title(&state, point, &view);
	else if ((panel = panelat(&state, point, &i))) {
		view = MSG(id, panel, "contentView");
		index = screenindex(view, point);
	}
	if (enabled(entry(view, index))) {
		mak4_menu_view_data(view)->calls->press(
			view, index, MSG(double, event, "timestamp"));
		return 1;
	}
	if (state.integrated) {
		id screens = MSG(id, CLS("NSScreen"), "screens");
		for (i = 0; i < mak4_count(screens); i++) {
			CGRect frame =
				MSG(CGRect, mak4_at(screens, i), "frame");
			if (CGRectContainsPoint(frame, point) &&
			    point.y >= CGRectGetMaxY(frame) - state.height -
			                       2 * MAK4_PANEL_FLOATING_GAP -
			                       1) {
				mak4_menu_session_cancel(1);
				return 1;
			}
		}
	}
	return 0;
}

static int
mouse(id tracking, id event)
{
	struct Mak4MenuInput state = { 0 };
	CGPoint point;
	CGEventRef cg;
	id view = 0, panel;
	long index;
	unsigned long i = 0;

	if (!owns(tracking))
		return 0;
	readstate(&state);
	if (MSG(id, event, "window"))
		point = screenpoint(event);
	else if ((cg = MSG(CGEventRef, event, "CGEvent"))) {
		CGPoint global = CGEventGetLocation(cg);
		id first = MSG(id, MSG(id, CLS("NSScreen"), "screens"),
		               "firstObject");
		point = CGPointMake(
			global.x,
			CGRectGetMaxY(MSG(CGRect, first, "frame")) - global.y);
	} else
		point = mouselocation();
	if (state.integrated) {
		index = title(&state, point, &view);
		return enabled(entry(view, index));
	}
	if ((panel = panelat(&state, point, &i))) {
		view = MSG(id, panel, "contentView");
		index = screenindex(view, point);
		if (!enabled(entry(view, index))) {
			sethover(view, -1);
			return 0;
		}
		sethover(view, index);
		return 1;
	}
	for (i = 0; i < mak4_count(state.panels); i++)
		sethover(MSG(id, mak4_at(state.panels, i), "contentView"), -1);
	return 0;
}

static int
key(id tracking, id event)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	unsigned short code = MSG(unsigned short, event, "keyCode");
	id selected, model;
	long total, step, next, tried;
	int right = code == 124;

	if (!owns(tracking) || (code != 123 && code != 124))
		return 0;
	selected = MSG(id, s->menu, "highlightedItem");
	if ((selected && MSG(id, selected, "view")) ||
	    (right && selected && MSG(id, selected, "submenu")) ||
	    (!right && MSG(id, s->menu, "attachedMenu")))
		return 0;
	model = mak4_menu_view_data(s->view)->entries;
	if (!(total = (long)mak4_menu_model_count(model)))
		return 0;
	step = MSG(long, NSApp, "userInterfaceLayoutDirection") ==
	                       RIGHTTOLEFT ?
	               (right ? -1 : 1) :
	               (right ? 1 : -1);
	next = s->index;
	for (tried = 0; tried < total; tried++) {
		next = (next + step + total) % total;
		if (enabled(mak4_menu_model_entry(model,
		                                  (unsigned long)next))) {
			if (next != s->index)
				MSG1(void, s->view, "openIndex:", long, next);
			return 1;
		}
	}
	return 0;
}

const struct Mak4NativeEventCalls mak4_menu_input_events = { mouse, key, begin,
                                                             cancel, down };
