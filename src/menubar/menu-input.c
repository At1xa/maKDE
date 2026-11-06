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
#include "menu-session.h"
#include "menu-sources.h"
#include "menu-view.h"
#include "native-events.h"
#include "menu-input.h"
#include "panel-geometry.h"
#include "popup-menu.h"

/* NSUserInterfaceLayoutDirectionRightToLeft. */
#define RIGHTTOLEFT 1

extern id NSApp;

static void (*readstate)(struct Mak4MenuInput *state);

void
mak4_menu_input_configure(void (*read)(struct Mak4MenuInput *state))
{
	readstate = read;
}

static BOOL
answers(id object, SEL selector)
{
	return object && MSG1(BOOL, object, "respondsToSelector:", SEL,
	    selector);
}

static int
owns(id tracking)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	Ivar root;
	SEL contextual, getter;
	id impl;

	if (!s->view || !s->menu)
		return 0;
	if (tracking && tracking == s->tracker)
		return 1;
	/* The root stays stable after the pointer leaves contextual content. */
	root = tracking ? class_getInstanceVariable(object_getClass(tracking),
	    "_rootMenu") : NULL;
	if (root && ivar_getTypeEncoding(root)[0] == '@' &&
	    object_getIvar(tracking, root) == s->menu)
		return 1;
	contextual = sel_registerName("_firstContextualImpl");
	if (!answers(tracking, contextual))
		return 0;
	impl = ((id (*)(id, SEL))objc_msgSend)(tracking, contextual);
	getter = sel_registerName("menu");
	return answers(impl, getter) &&
	    ((id (*)(id, SEL))objc_msgSend)(impl, getter) == s->menu;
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
	    MSG(CGPoint, event, "locationInWindow")) : mouselocation();
}

static const struct Mak4MenuEntry *
entry(id view, long index)
{
	return view && index >= 0 ? mak4_menu_model_entry(
	    mak4_menu_view_data(view)->entries, (unsigned long)index) : NULL;
}

static int
enabled(const struct Mak4MenuEntry *item)
{
	return item && MSG(BOOL, item->item, "isEnabled");
}

static unsigned long
count(id array)
{
	return array ? MSG(unsigned long, array, "count") : 0;
}

static id
at(id array, unsigned long i)
{
	return MSG1(id, array, "objectAtIndex:", unsigned long, i);
}

static long
title(const struct Mak4MenuInput *state, CGPoint point, id *view)
{
	const struct mak4_menu_source *source;
	const struct Mak4MenuEntry *item;
	CGPoint local;
	id candidate;
	unsigned long i;

	source = mak4_menu_sources_at(state->sources, point, &local);
	if (!source)
		return -1;
	for (i = 0; i < count(state->views); i++) {
		candidate = at(state->views, i);
		if (mak4_menu_view_data(candidate)->source == source->id) {
			*view = candidate;
			break;
		}
	}
	if (!*view || local.y < 0 || local.y >= state->height)
		return -1;
	for (i = 0; i < mak4_menu_model_count(state->model); i++) {
		item = mak4_menu_model_entry(state->model, i);
		if (local.x >= CGRectGetMinX(item->rect) &&
		    local.x < CGRectGetMaxX(item->rect))
			return (long)i;
	}
	return -1;
}

/* A visible panel on the active Space under the point, or 0. */
static id
panelat(const struct Mak4MenuInput *state, CGPoint point, unsigned long *i)
{
	id panel;

	for (; *i < count(state->panels); ++*i) {
		panel = at(state->panels, *i);
		if (MSG(BOOL, panel, "isVisible") &&
		    MSG(BOOL, panel, "isOnActiveSpace") &&
		    CGRectContainsPoint(MSG(CGRect, panel, "frame"), point))
			return panel;
	}
	return 0;
}

static long
screenindex(id view, CGPoint point)
{
	return MSG1(long, view, "indexAtScreenPoint:", CGPoint, point);
}

static int
down(id tracking, id event)
{
	struct Mak4MenuInput state = {0};
	const struct Mak4MenuEntry *item;
	CGPoint point;
	CGRect frame;
	id view = 0, panel, screens;
	long index = -1;
	unsigned long i = 0;

	if (!owns(tracking))
		return 0;
	if (MSG(double, event, "timestamp") < mak4_menu_session.openedAt)
		return 1;
	readstate(&state);
	point = screenpoint(event);
	if (state.integrated) {
		index = title(&state, point, &view);
	} else if ((panel = panelat(&state, point, &i))) {
		view = MSG(id, panel, "contentView");
		index = screenindex(view, point);
	}
	item = entry(view, index);
	if (enabled(item)) {
		mak4_menu_view_data(view)->calls->press(view, index,
		    MSG(double, event, "timestamp"));
		return 1;
	}
	/* Other panel controls act on the press after the popup closes. */
	if (state.integrated) {
		screens = MSG(id, CLS("NSScreen"), "screens");
		for (i = 0; i < count(screens); i++) {
			frame = MSG(CGRect, at(screens, i), "frame");
			if (CGRectContainsPoint(frame, point) &&
			    point.y >= CGRectGetMaxY(frame) - state.height -
			    2 * MAK4_PANEL_FLOATING_GAP - 1) {
				mak4_menu_session_cancel(1);
				return 1;
			}
		}
	}
	return 0;
}

static void
sethover(id view, long index)
{
	MSG1(void, view, "setHovered:", long, index);
}

static int
mouse(id tracking, id event)
{
	struct Mak4MenuInput state = {0};
	const struct Mak4MenuEntry *item;
	CGPoint point, global;
	CGEventRef cg;
	id view = 0, panel, first;
	long index;
	unsigned long i = 0;

	if (!owns(tracking))
		return 0;
	readstate(&state);
	if (MSG(id, event, "window")) {
		point = screenpoint(event);
	} else if ((cg = MSG(CGEventRef, event, "CGEvent"))) {
		global = CGEventGetLocation(cg);
		first = MSG(id, MSG(id, CLS("NSScreen"), "screens"),
		    "firstObject");
		point = CGPointMake(global.x,
		    CGRectGetMaxY(MSG(CGRect, first, "frame")) - global.y);
	} else {
		point = mouselocation();
	}
	/* Movement over titles never switches the root popup. */
	if (state.integrated) {
		index = title(&state, point, &view);
		return enabled(entry(view, index));
	}
	if ((panel = panelat(&state, point, &i))) {
		view = MSG(id, panel, "contentView");
		index = screenindex(view, point);
		item = entry(view, index);
		if (!enabled(item)) {
			sethover(view, -1);
			return 0;
		}
		sethover(view, index);
		return 1;
	}
	for (i = 0; i < count(state.panels); i++)
		sethover(MSG(id, at(state.panels, i), "contentView"), -1);
	return 0;
}

static int
key(id tracking, id event)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	unsigned short code;
	id selected, model;
	long total, step, next, tried;
	int right;

	code = MSG(unsigned short, event, "keyCode");
	if (!owns(tracking) || (code != 123 && code != 124))
		return 0;
	selected = MSG(id, s->menu, "highlightedItem");
	if (selected && MSG(id, selected, "view"))
		return 0;
	right = code == 124;
	if (right && selected && MSG(id, selected, "submenu"))
		return 0;
	if (!right && MSG(id, s->menu, "attachedMenu"))
		return 0;
	model = mak4_menu_view_data(s->view)->entries;
	total = (long)mak4_menu_model_count(model);
	if (!total)
		return 0;
	step = right ? 1 : -1;
	if (MSG(long, NSApp, "userInterfaceLayoutDirection") == RIGHTTOLEFT)
		step = -step;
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

const struct Mak4NativeEventCalls mak4_menu_input_events = {
	mouse, key, begin, cancel, down
};
