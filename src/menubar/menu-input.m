#import <AppKit/AppKit.h>
#include <CoreText/CoreText.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>

#include "menu-accessibility.h"
#include "../objc.h"
#include "menu-model.h"
#include "menu-session.h"
#include "menu-sources.h"
#include "menu-view.h"
#include "native-events.h"
#include "menu-input.h"
#include "panel-geometry.h"
#include "popup-menu.h"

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
	if (![tracking respondsToSelector:contextual])
		return 0;
	impl = ((id (*)(id, SEL))objc_msgSend)(tracking, contextual);
	getter = sel_registerName("menu");
	return [impl respondsToSelector:getter] &&
	    ((id (*)(id, SEL))objc_msgSend)(impl, getter) == s->menu;
}

static void
begin(id tracking)
{
	if (owns(tracking))
		mak4_menu_session.tracker = tracking;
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

static NSPoint
screenpoint(NSEvent *event)
{
	return event.window ?
	    [event.window convertPointToScreen:event.locationInWindow] :
	    NSEvent.mouseLocation;
}

static const struct Mak4MenuEntry *
entry(NSView *view, NSInteger index)
{
	return view && index >= 0 ? mak4_menu_model_entry(
	    mak4_menu_view_data(view)->entries, index) : NULL;
}

static NSInteger
title(const struct Mak4MenuInput *state, NSPoint point, NSView **view)
{
	const struct mak4_menu_source *source;
	const struct Mak4MenuEntry *item;
	CGPoint local;
	NSView *candidate;
	NSUInteger i;

	source = mak4_menu_sources_at(state->sources, NSPointToCGPoint(point), &local);
	if (!source)
		return -1;
	for (candidate in state->views)
		if (mak4_menu_view_data(candidate)->source == source->id) {
			*view = candidate;
			break;
		}
	if (!*view || local.y < 0 || local.y >= state->height)
		return -1;
	for (i = 0; i < mak4_menu_model_count(state->model); i++) {
		item = mak4_menu_model_entry(state->model, i);
		if (local.x >= NSMinX(item->rect) && local.x < NSMaxX(item->rect))
			return (NSInteger)i;
	}
	return -1;
}

static int
down(id tracking, NSEvent *event)
{
	struct Mak4MenuInput state = {0};
	const struct Mak4MenuEntry *item;
	NSPoint point;
	NSView *view = nil;
	NSInteger index = -1;
	NSPanel *panel;
	NSScreen *screen;

	if (!owns(tracking))
		return 0;
	if (event.timestamp < mak4_menu_session.openedAt)
		return 1;
	readstate(&state);
	point = screenpoint(event);
	if (state.integrated) {
		index = title(&state, point, &view);
	} else {
		for (panel in state.panels) {
			if (!panel.visible || !panel.onActiveSpace ||
			    !NSPointInRect(point, panel.frame))
				continue;
			view = panel.contentView;
			index = [view indexAtScreenPoint:point];
			break;
		}
	}
	item = entry(view, index);
	if (item && item->item.enabled) {
		mak4_menu_view_data(view)->calls->press(view, index, event.timestamp);
		return 1;
	}
	/* Other panel controls act on the press after the popup closes. */
	if (state.integrated)
		for (screen in NSScreen.screens)
			if (NSPointInRect(point, screen.frame) &&
			    point.y >= NSMaxY(screen.frame) - state.height -
			    2 * MAK4_PANEL_FLOATING_GAP - 1) {
				mak4_menu_session_cancel(1);
				return 1;
			}
	return 0;
}

static int
mouse(id tracking, NSEvent *event)
{
	struct Mak4MenuInput state = {0};
	const struct Mak4MenuEntry *item;
	NSPoint point;
	CGPoint global;
	NSView *view = nil;
	NSInteger index;
	NSPanel *panel;

	if (!owns(tracking))
		return 0;
	readstate(&state);
	if (event.window) {
		point = screenpoint(event);
	} else if (event.CGEvent) {
		global = CGEventGetLocation(event.CGEvent);
		point = NSMakePoint(global.x,
		    NSMaxY(NSScreen.screens.firstObject.frame) - global.y);
	} else {
		point = NSEvent.mouseLocation;
	}
	/* Movement over titles never switches the root popup. */
	if (state.integrated) {
		index = title(&state, point, &view);
		item = entry(view, index);
		return item && item->item.enabled;
	}
	for (panel in state.panels) {
		view = panel.contentView;
		if (!panel.visible || !panel.onActiveSpace ||
		    !NSPointInRect(point, panel.frame))
			continue;
		index = [view indexAtScreenPoint:point];
		item = entry(view, index);
		if (!item || !item->item.enabled) {
			view.hovered = -1;
			return 0;
		}
		view.hovered = index;
		return 1;
	}
	for (panel in state.panels)
		panel.contentView.hovered = -1;
	return 0;
}

static int
key(id tracking, NSEvent *event)
{
	struct Mak4MenuSession *s = &mak4_menu_session;
	NSMenuItem *selected;
	NSObject *model;
	NSInteger count, step, next, tried;
	int right;

	if (!owns(tracking) || (event.keyCode != 123 && event.keyCode != 124))
		return 0;
	selected = s->menu.highlightedItem;
	if (selected.view)
		return 0;
	right = event.keyCode == 124;
	if (right && selected.submenu)
		return 0;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
	if (!right && s->menu.attachedMenu)
		return 0;
#pragma clang diagnostic pop
	model = mak4_menu_view_data(s->view)->entries;
	count = mak4_menu_model_count(model);
	if (!count)
		return 0;
	step = right ? 1 : -1;
	if (NSApp.userInterfaceLayoutDirection == NSUserInterfaceLayoutDirectionRightToLeft)
		step = -step;
	next = s->index;
	for (tried = 0; tried < count; tried++) {
		next = (next + step + count) % count;
		if (mak4_menu_model_entry(model, next)->item.enabled) {
			if (next != s->index)
				[s->view openIndex:next];
			return 1;
		}
	}
	return 0;
}

const struct Mak4NativeEventCalls mak4_menu_input_events = {
	mouse, key, begin, cancel, down
};
