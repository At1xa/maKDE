#import <AppKit/AppKit.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "menu-accessibility.h"
#include "../objc.h"
#include "menu-model.h"
#include "menu-view.h"

ptrdiff_t mak4_menu_view_offset;
static Class viewclass;
static unsigned long live;
static char menukey;

static const struct Mak4MenuEntry *
entry(NSView *view, NSInteger index)
{
	return index >= 0 ? mak4_menu_model_entry(
	    mak4_menu_view_data(view)->entries, (NSUInteger)index) : NULL;
}

static void
detach(__unsafe_unretained NSView *view, SEL selector)
{
	struct Mak4MenuView *s;
	NSTrackingArea *area;
	NSAccessibilityElement *element;

	(void)selector;
	s = mak4_menu_view_data(view);
	if (s->attached) {
		[NSApp removeObserver:view forKeyPath:@"mainMenu" context:&menukey];
		s->attached = NO;
		s->calls->observer(-1);
	}
	for (area in view.trackingAreas)
		if (area.owner == view)
			[view removeTrackingArea:area];
	for (element in s->elements)
		mak4_menu_ax_bind(element, nil, -1);
	s->elements = nil;
	s->entries = nil;
	s->hovered = -1;
}

static void
destroy(__unsafe_unretained NSView *view, SEL selector)
{
	struct objc_super super = {view, NSView.class};

	detach(view, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static void
observe(NSView *view NS_VALID_UNTIL_END_OF_SCOPE, SEL selector,
    NSString *key, id object, NSDictionary *change, void *context)
{
	struct objc_super super = {view, NSView.class};

	if (context == &menukey) {
		mak4_menu_view_data(view)->calls->changed();
		return;
	}
	((void (*)(struct objc_super *, SEL, id, id, id, void *))
	    objc_msgSendSuper)(&super, selector, key, object, change, context);
}

static id
identity(const void *context, NSUInteger index)
{
	return mak4_menu_model_entry((__bridge NSObject *)context, index)->item;
}

static void
adopt(NSView *view NS_VALID_UNTIL_END_OF_SCOPE, SEL selector, NSObject *model)
{
	struct Mak4MenuView *s;
	NSObject *previous;
	NSArray *elements;
	NSUInteger count, i;
	int same, changed;
	struct Mak4MenuAXModel before, after;

	(void)selector;
	s = mak4_menu_view_data(view);
	if (!s->attached)
		return;
	if (s->entries == model) {
		view.needsDisplay = YES;
		return;
	}
	previous = s->entries;
	count = mak4_menu_model_count(model);
	same = previous && mak4_menu_model_count(previous) == count;
	for (i = 0; same && i < count; i++)
		same = mak4_menu_model_entry(previous, i)->item ==
		    mak4_menu_model_entry(model, i)->item;
	changed = !same;
	for (i = 0; !changed && i < count; i++)
		changed = ![mak4_menu_model_entry(previous, i)->title
		    isEqual:mak4_menu_model_entry(model, i)->title];
	elements = s->elements;
	if (!same) {
		before = (struct Mak4MenuAXModel){(__bridge void *)previous,
		    mak4_menu_model_count(previous), identity};
		after = (struct Mak4MenuAXModel){(__bridge void *)model, count, identity};
		elements = mak4_menu_ax_update(view, elements, &before, &after, s->ax);
		if (!elements)
			[NSException raise:NSMallocException
			    format:@"Cannot create menu accessibility items"];
	}
	s->entries = model;
	if (!same)
		s->elements = [elements copy];
	if (s->hovered >= (NSInteger)count)
		s->hovered = -1;
	[view updateTrackingAreas];
	view.needsDisplay = YES;
	if (changed)
		NSAccessibilityPostNotification(view,
		    NSAccessibilityLayoutChangedNotification);
}

static id
children(NSView *view, SEL selector)
{
	struct Mak4MenuView *s;

	(void)selector;
	s = mak4_menu_view_data(view);
	return s->calls && s->calls->active(view) ? s->elements ?: @[] : @[];
}

static NSInteger
indexat(NSView *view, SEL selector, NSPoint point)
{
	NSObject *model;
	NSUInteger i;

	(void)selector;
	model = mak4_menu_view_data(view)->entries;
	for (i = 0; i < mak4_menu_model_count(model); i++)
		if (NSPointInRect(point, mak4_menu_model_entry(model, i)->rect))
			return (NSInteger)i;
	return -1;
}

static NSInteger
screenindex(NSView *view, SEL selector, NSPoint point)
{
	struct Mak4MenuView *s;
	NSRect frame;

	(void)selector;
	s = mak4_menu_view_data(view);
	if (!s->attached)
		return -1;
	if (s->remote) {
		frame = s->calls->slot(view);
		return NSIsEmptyRect(frame) ? -1 : indexat(view, NULL,
		    NSMakePoint(point.x - frame.origin.x, point.y - frame.origin.y));
	}
	if (!view.window)
		return -1;
	return indexat(view, NULL, [view convertPoint:
	    [view.window convertPointFromScreen:point] fromView:nil]);
}

static id
axhit(NSView *view, SEL selector, NSPoint point)
{
	NSArray *elements;
	NSInteger index;

	(void)selector;
	elements = mak4_menu_view_data(view)->elements;
	index = screenindex(view, NULL, point);
	return index >= 0 && (NSUInteger)index < elements.count ?
	    elements[(NSUInteger)index] : view;
}

static BOOL
no(__unsafe_unretained id view, SEL selector)
{
	(void)view;
	(void)selector;
	return NO;
}

static BOOL
firstmouse(__unsafe_unretained id view, SEL selector, NSEvent *event)
{
	(void)view;
	(void)selector;
	(void)event;
	return YES;
}

static void
sethover(NSView *view, SEL selector, NSInteger hovered)
{
	struct Mak4MenuView *s;
	const struct Mak4MenuEntry *item;

	(void)selector;
	s = mak4_menu_view_data(view);
	if (s->hovered == hovered)
		return;
	if ((item = entry(view, s->hovered)))
		[view setNeedsDisplayInRect:item->rect];
	s->hovered = hovered;
	if ((item = entry(view, s->hovered)))
		[view setNeedsDisplayInRect:item->rect];
}

static NSInteger
hover(NSView *view, SEL selector)
{
	(void)selector;
	return mak4_menu_view_data(view)->hovered;
}

static void
tracking(NSView *view NS_VALID_UNTIL_END_OF_SCOPE, SEL selector)
{
	struct Mak4MenuView *s;
	NSTrackingArea *area;
	NSUInteger i;
	struct objc_super super = {view, NSView.class};

	s = mak4_menu_view_data(view);
	for (area in view.trackingAreas)
		if (area.owner == view)
			[view removeTrackingArea:area];
	if (s->attached)
		for (i = 0; i < mak4_menu_model_count(s->entries); i++)
			[view addTrackingArea:[[NSTrackingArea alloc]
			    initWithRect:mak4_menu_model_entry(s->entries, i)->rect
			    options:NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways
			    owner:view userInfo:@{@"index":@(i)}]];
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	if (view.window.visible && view.window.onActiveSpace)
		sethover(view, NULL, screenindex(view, NULL, NSEvent.mouseLocation));
}

static void
draw(NSView *view NS_VALID_UNTIL_END_OF_SCOPE, SEL selector, NSRect dirty)
{
	struct Mak4MenuView *s;
	NSObject *model NS_VALID_UNTIL_END_OF_SCOPE;
	const struct Mak4MenuEntry *item;
	CGContextRef context;
	NSUInteger i;
	int highlighted;

	(void)selector;
	s = mak4_menu_view_data(view);
	model = s->entries;
	context = NSGraphicsContext.currentContext.CGContext;
	CGContextSaveGState(context);
	CGContextSetTextMatrix(context, CGAffineTransformIdentity);
	for (i = 0; i < mak4_menu_model_count(model); i++) {
		item = mak4_menu_model_entry(model, i);
		if (!NSIntersectsRect(item->rect, dirty))
			continue;
		highlighted = item->item.enabled &&
		    (s->calls->selected(view, (NSInteger)i) || s->hovered == (NSInteger)i);
		CGContextSetAlpha(context, item->item.enabled ? 1 : 0.45);
		CGContextSetTextPosition(context, item->rect.origin.x + 6,
		    round((view.bounds.size.height - item->ascent - item->descent) / 2 +
		    item->descent));
		CTLineDraw(highlighted ? item->highlightedLine : item->line, context);
	}
	CGContextSetAlpha(context, 1);
	s->calls->drawclock(context, view.bounds, dirty);
	CGContextRestoreGState(context);
}

static void
entered(NSView *view, SEL selector, NSEvent *event)
{
	(void)selector;
	sethover(view, NULL, [event.trackingArea.userInfo[@"index"] integerValue]);
}

static void
exited(NSView *view, SEL selector, NSEvent *event)
{
	(void)selector;
	if (mak4_menu_view_data(view)->hovered ==
	    [event.trackingArea.userInfo[@"index"] integerValue])
		sethover(view, NULL, -1);
}

static void
mousedown(NSView *view NS_VALID_UNTIL_END_OF_SCOPE, SEL selector, NSEvent *event)
{
	NSInteger index;

	(void)selector;
	index = indexat(view, NULL,
	    [view convertPoint:event.locationInWindow fromView:nil]);
	if (index >= 0)
		mak4_menu_view_data(view)->calls->press(view, index, event.timestamp);
}

static void
moved(NSView *view, SEL selector, NSEvent *event)
{
	(void)selector;
	if (mak4_menu_view_data(view)->remote)
		sethover(view, NULL, indexat(view, NULL, event.locationInWindow));
}

static void
openindex(NSView *view NS_VALID_UNTIL_END_OF_SCOPE, SEL selector, NSInteger index)
{
	(void)selector;
	if (mak4_menu_view_data(view)->attached && entry(view, index))
		mak4_menu_view_data(view)->calls->open(view, index);
}

static int
add(Class type, const char *name, IMP implementation, const char *types)
{
	SEL selector;
	Method method;

	selector = sel_registerName(name);
	if (!types) {
		method = class_getInstanceMethod(NSView.class, selector);
		if (!method)
			return 0;
		types = method_getTypeEncoding(method);
	}
	return class_addMethod(type, selector, implementation, types);
}

static Class
createclass(void)
{
	Class type;
	char name[96];
	unsigned suffix = 0;
	uint8_t alignment;

	do {
		snprintf(name, sizeof(name), "MAK4MenuView_%p_%u",
		    (void *)&viewclass, suffix++);
	} while (objc_lookUpClass(name));
	type = objc_allocateClassPair(NSView.class, name, 0);
	if (!type)
		return Nil;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	if (!class_addIvar(type, "data", sizeof(struct Mak4MenuView), alignment,
	    @encode(struct Mak4MenuView)) ||
	    !add(type, "dealloc", (IMP)destroy, NULL) ||
	    !add(type, "observeValueForKeyPath:ofObject:change:context:",
	    (IMP)observe, NULL) ||
	    !add(type, "detach", (IMP)detach, "v16@0:8") ||
	    !add(type, "adopt:", (IMP)adopt, "v24@0:8@16") ||
	    !add(type, "hovered", (IMP)hover, "q16@0:8") ||
	    !add(type, "setHovered:", (IMP)sethover, "v24@0:8q16") ||
	    !add(type, "indexAt:", (IMP)indexat, "q32@0:8{CGPoint=dd}16") ||
	    !add(type, "indexAtScreenPoint:", (IMP)screenindex,
	    "q32@0:8{CGPoint=dd}16") ||
	    !add(type, "invoke:", (IMP)openindex, "v24@0:8Q16") ||
	    !add(type, "openIndex:", (IMP)openindex, "v24@0:8q16") ||
	    !add(type, "accessibilityChildren", (IMP)children, NULL) ||
	    !add(type, "accessibilityHitTest:", (IMP)axhit, NULL) ||
	    !add(type, "isFlipped", (IMP)no, NULL) ||
	    !add(type, "isOpaque", (IMP)no, NULL) ||
	    !add(type, "acceptsFirstMouse:", (IMP)firstmouse, NULL) ||
	    !add(type, "updateTrackingAreas", (IMP)tracking, NULL) ||
	    !add(type, "drawRect:", (IMP)draw, NULL) ||
	    !add(type, "mouseEntered:", (IMP)entered, NULL) ||
	    !add(type, "mouseExited:", (IMP)exited, NULL) ||
	    !add(type, "mouseMoved:", (IMP)moved, NULL) ||
	    !add(type, "mouseDown:", (IMP)mousedown, NULL)) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	mak4_menu_view_offset =
	    ivar_getOffset(class_getInstanceVariable(type, "data"));
	return type;
}

NSView *
mak4_menu_view_create(NSRect frame, const struct Mak4MenuViewCalls *calls,
    const struct Mak4MenuAXCalls *ax)
{
	NSView *view;
	struct Mak4MenuView *s;

	if (!viewclass && !(viewclass = createclass()))
		return nil;
	view = [viewclass alloc];
	if (!view)
		return nil;
	live++;
	view = [view initWithFrame:frame];
	if (!view)
		return nil;
	s = mak4_menu_view_data(view);
	s->calls = calls;
	s->ax = ax;
	s->hovered = -1;
	view.accessibilityRole = NSAccessibilityGroupRole;
	view.accessibilityLabel = @"mak4 application menus";
	[NSApp addObserver:view forKeyPath:@"mainMenu" options:0 context:&menukey];
	s->attached = YES;
	calls->observer(1);
	return view;
}

int
mak4_menu_view_managed(NSView *view)
{
	return viewclass && [view isKindOfClass:viewclass];
}

int
mak4_menu_view_clear(void)
{
	if (live)
		return 0;
	if (viewclass)
		objc_disposeClassPair(viewclass);
	viewclass = Nil;
	mak4_menu_view_offset = 0;
	return 1;
}
