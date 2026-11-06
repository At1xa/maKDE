#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "../objc.h"
#include "menu-accessibility.h"
#include "menu-model.h"
#include "menu-view.h"

/* NSTrackingMouseEnteredAndExited | NSTrackingActiveAlways. */
#define TRACKING (0x01 | 0x80)

extern id NSApp, NSAccessibilityGroupRole;
extern id NSAccessibilityLayoutChangedNotification, NSMallocException;
void NSAccessibilityPostNotification(id element, id notification);

ptrdiff_t mak4_menu_view_offset;
static Class viewclass;
static unsigned long live;
static char menukey;

static int
empty(CGRect r)
{
	return r.size.width <= 0 || r.size.height <= 0;
}

static void
assign(id *field, id value)
{
	if (value)
		CFRetain(value);
	if (*field)
		CFRelease(*field);
	*field = value;
}

static const struct Mak4MenuEntry *
entry(id view, long index)
{
	return index >= 0 ? mak4_menu_model_entry(
	    mak4_menu_view_data(view)->entries, (unsigned long)index) : NULL;
}

static int
enabled(const struct Mak4MenuEntry *item)
{
	return MSG(BOOL, item->item, "isEnabled");
}

static void
dropareas(id view)
{
	id areas = MSG(id, view, "trackingAreas"), area;
	unsigned long i, n = MSG(unsigned long, areas, "count");

	for (i = 0; i < n; i++) {
		area = MSG1(id, areas, "objectAtIndex:", unsigned long, i);
		if (MSG(id, area, "owner") == view)
			MSG1(void, view, "removeTrackingArea:", id, area);
	}
}

static void
detach(id view, SEL selector)
{
	struct Mak4MenuView *s;
	unsigned long i, n;

	(void)selector;
	s = mak4_menu_view_data(view);
	if (s->attached) {
		MSG3(void, NSApp, "removeObserver:forKeyPath:context:", id, view,
		    id, STR("mainMenu"), void *, &menukey);
		s->attached = NO;
		s->calls->observer(-1);
	}
	dropareas(view);
	n = s->elements ? MSG(unsigned long, s->elements, "count") : 0;
	for (i = 0; i < n; i++)
		mak4_menu_ax_bind(MSG1(id, s->elements, "objectAtIndex:",
		    unsigned long, i), 0, -1);
	assign((id *)&s->elements, 0);
	assign((id *)&s->entries, 0);
	s->hovered = -1;
}

static void
destroy(id view, SEL selector)
{
	struct objc_super super = {view, objc_getClass("NSView")};

	detach(view, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static void
observe(id view, SEL selector, id key, id object, id change, void *context)
{
	struct objc_super super = {view, objc_getClass("NSView")};

	if (context == &menukey) {
		mak4_menu_view_data(view)->calls->changed();
		return;
	}
	((void (*)(struct objc_super *, SEL, id, id, id, void *))
	    objc_msgSendSuper)(&super, selector, key, object, change, context);
}

static id
identity(const void *context, unsigned long index)
{
	return mak4_menu_model_entry((id)context, index)->item;
}

static void
redraw(id view)
{
	MSG1(void, view, "setNeedsDisplay:", BOOL, YES);
}

static void
adopt(id view, SEL selector, id model)
{
	struct Mak4MenuView *s;
	id previous, elements;
	unsigned long count, i;
	int same, changed;
	struct Mak4MenuAXModel before, after;

	(void)selector;
	s = mak4_menu_view_data(view);
	if (!s->attached)
		return;
	if (s->entries == model) {
		redraw(view);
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
		changed = !MSG1(BOOL, mak4_menu_model_entry(previous, i)->title,
		    "isEqual:", id, mak4_menu_model_entry(model, i)->title);
	elements = s->elements;
	if (!same) {
		before = (struct Mak4MenuAXModel){previous,
		    mak4_menu_model_count(previous), identity};
		after = (struct Mak4MenuAXModel){model, count, identity};
		elements = mak4_menu_ax_update(view, elements, &before, &after,
		    s->ax);
		if (!elements)
			MSG(void, MSG3(id, CLS("NSException"),
			    "exceptionWithName:reason:userInfo:", id,
			    NSMallocException, id,
			    STR("Cannot create menu accessibility items"),
			    id, 0), "raise");
	}
	assign((id *)&s->entries, model);
	if (!same) {
		elements = MSG(id, elements, "copy");
		assign((id *)&s->elements, elements);
		CFRelease(elements);
	}
	if (s->hovered >= (long)count)
		s->hovered = -1;
	MSG(void, view, "updateTrackingAreas");
	redraw(view);
	if (changed)
		NSAccessibilityPostNotification(view,
		    NSAccessibilityLayoutChangedNotification);
}

static id
children(id view, SEL selector)
{
	struct Mak4MenuView *s;

	(void)selector;
	s = mak4_menu_view_data(view);
	if (s->calls && s->calls->active(view) && s->elements)
		return s->elements;
	return MSG(id, CLS("NSArray"), "array");
}

static long
indexat(id view, SEL selector, CGPoint point)
{
	id model;
	unsigned long i;

	(void)selector;
	model = mak4_menu_view_data(view)->entries;
	for (i = 0; i < mak4_menu_model_count(model); i++)
		if (CGRectContainsPoint(mak4_menu_model_entry(model, i)->rect,
		    point))
			return (long)i;
	return -1;
}

static long
screenindex(id view, SEL selector, CGPoint point)
{
	struct Mak4MenuView *s;
	CGRect frame;
	id window;

	(void)selector;
	s = mak4_menu_view_data(view);
	if (!s->attached)
		return -1;
	if (s->remote) {
		frame = s->calls->slot(view);
		return empty(frame) ? -1 : indexat(view, NULL,
		    CGPointMake(point.x - frame.origin.x,
		    point.y - frame.origin.y));
	}
	if (!(window = MSG(id, view, "window")))
		return -1;
	return indexat(view, NULL, MSG2(CGPoint, view, "convertPoint:fromView:",
	    CGPoint, MSG1(CGPoint, window, "convertPointFromScreen:", CGPoint,
	    point), id, 0));
}

static id
axhit(id view, SEL selector, CGPoint point)
{
	id elements;
	long index;

	(void)selector;
	elements = mak4_menu_view_data(view)->elements;
	index = screenindex(view, NULL, point);
	return elements && index >= 0 &&
	    (unsigned long)index < MSG(unsigned long, elements, "count") ?
	    MSG1(id, elements, "objectAtIndex:", unsigned long,
	    (unsigned long)index) : view;
}

static BOOL
no(id view, SEL selector)
{
	(void)view;
	(void)selector;
	return NO;
}

static BOOL
firstmouse(id view, SEL selector, id event)
{
	(void)view;
	(void)selector;
	(void)event;
	return YES;
}

static void
sethover(id view, SEL selector, long hovered)
{
	struct Mak4MenuView *s;
	const struct Mak4MenuEntry *item;

	(void)selector;
	s = mak4_menu_view_data(view);
	if (s->hovered == hovered)
		return;
	if ((item = entry(view, s->hovered)))
		MSG1(void, view, "setNeedsDisplayInRect:", CGRect, item->rect);
	s->hovered = hovered;
	if ((item = entry(view, s->hovered)))
		MSG1(void, view, "setNeedsDisplayInRect:", CGRect, item->rect);
}

static long
hover(id view, SEL selector)
{
	(void)selector;
	return mak4_menu_view_data(view)->hovered;
}

static CGPoint
mouselocation(void)
{
	return MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
}

static void
tracking(id view, SEL selector)
{
	struct Mak4MenuView *s;
	struct objc_super super = {view, objc_getClass("NSView")};
	unsigned long i;
	long index;
	CFNumberRef number;
	CFDictionaryRef info;
	const void *key;
	id area, window;

	s = mak4_menu_view_data(view);
	dropareas(view);
	key = (const void *)STR("index");
	if (s->attached)
		for (i = 0; i < mak4_menu_model_count(s->entries); i++) {
			index = (long)i;
			number = CFNumberCreate(NULL, kCFNumberLongType, &index);
			info = CFDictionaryCreate(NULL, &key,
			    (const void **)&number, 1,
			    &kCFTypeDictionaryKeyCallBacks,
			    &kCFTypeDictionaryValueCallBacks);
			area = MSG4(id, MSG(id, CLS("NSTrackingArea"), "alloc"),
			    "initWithRect:options:owner:userInfo:", CGRect,
			    mak4_menu_model_entry(s->entries, i)->rect,
			    unsigned long, TRACKING, id, view, id, (id)info);
			MSG1(void, view, "addTrackingArea:", id, area);
			CFRelease(area);
			CFRelease(info);
			CFRelease(number);
		}
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	window = MSG(id, view, "window");
	if (window && MSG(BOOL, window, "isVisible") &&
	    MSG(BOOL, window, "isOnActiveSpace"))
		sethover(view, NULL, screenindex(view, NULL, mouselocation()));
}

/* Releases while an exception unwinds too. */
static void
releasing(id *object)
{
	if (*object)
		CFRelease(*object);
}

static void
draw(id view, SEL selector, CGRect dirty)
{
	struct Mak4MenuView *s;
	id model __attribute__((cleanup(releasing))) = 0;
	const struct Mak4MenuEntry *item;
	CGContextRef context;
	CGRect bounds;
	unsigned long i;
	int highlighted, on;

	(void)selector;
	s = mak4_menu_view_data(view);
	/* A change during drawing must not free the lines drawn. */
	model = s->entries ? (id)CFRetain(s->entries) : 0;
	bounds = MSG(CGRect, view, "bounds");
	context = MSG(CGContextRef, MSG(id, CLS("NSGraphicsContext"),
	    "currentContext"), "CGContext");
	CGContextSaveGState(context);
	CGContextSetTextMatrix(context, CGAffineTransformIdentity);
	for (i = 0; i < mak4_menu_model_count(model); i++) {
		item = mak4_menu_model_entry(model, i);
		if (!CGRectIntersectsRect(item->rect, dirty))
			continue;
		on = enabled(item);
		highlighted = on && (s->calls->selected(view, (long)i) ||
		    s->hovered == (long)i);
		CGContextSetAlpha(context, on ? 1 : 0.45);
		CGContextSetTextPosition(context, item->rect.origin.x + 6,
		    round((bounds.size.height - item->ascent - item->descent) / 2 +
		    item->descent));
		CTLineDraw(highlighted ? item->highlightedLine : item->line,
		    context);
	}
	CGContextSetAlpha(context, 1);
	s->calls->drawclock(context, bounds, dirty);
	CGContextRestoreGState(context);
}

static long
areaindex(id event)
{
	id info = MSG(id, MSG(id, event, "trackingArea"), "userInfo");

	return MSG(long, MSG1(id, info, "objectForKey:", id,
	    STR("index")), "integerValue");
}

static void
entered(id view, SEL selector, id event)
{
	(void)selector;
	sethover(view, NULL, areaindex(event));
}

static void
exited(id view, SEL selector, id event)
{
	(void)selector;
	if (mak4_menu_view_data(view)->hovered == areaindex(event))
		sethover(view, NULL, -1);
}

static void
mousedown(id view, SEL selector, id event)
{
	long index;

	(void)selector;
	index = indexat(view, NULL, MSG2(CGPoint, view, "convertPoint:fromView:",
	    CGPoint, MSG(CGPoint, event, "locationInWindow"), id, 0));
	if (index >= 0)
		mak4_menu_view_data(view)->calls->press(view, index,
		    MSG(double, event, "timestamp"));
}

static void
moved(id view, SEL selector, id event)
{
	(void)selector;
	if (mak4_menu_view_data(view)->remote)
		sethover(view, NULL, indexat(view, NULL,
		    MSG(CGPoint, event, "locationInWindow")));
}

static void
openindex(id view, SEL selector, long index)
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
		method = class_getInstanceMethod(objc_getClass("NSView"), selector);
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
	type = objc_allocateClassPair(objc_getClass("NSView"), name, 0);
	if (!type)
		return Nil;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	if (!class_addIvar(type, "data", sizeof(struct Mak4MenuView), alignment,
	    "{Mak4MenuView=@@{CGRect={CGPoint=dd}{CGSize=dd}}ICCq^v^v}") ||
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

/* Autoreleased, as ARC callers expect from a plain function. */
id
mak4_menu_view_create(CGRect frame, const struct Mak4MenuViewCalls *calls,
    const struct Mak4MenuAXCalls *ax)
{
	id view;
	struct Mak4MenuView *s;

	if (!viewclass && !(viewclass = createclass()))
		return 0;
	view = MSG(id, (id)viewclass, "alloc");
	if (!view)
		return 0;
	live++;
	view = MSG1(id, view, "initWithFrame:", CGRect, frame);
	if (!view)
		return 0;
	s = mak4_menu_view_data(view);
	s->calls = calls;
	s->ax = ax;
	s->hovered = -1;
	MSG1(void, view, "setAccessibilityRole:", id, NSAccessibilityGroupRole);
	MSG1(void, view, "setAccessibilityLabel:", id,
	    STR("mak4 application menus"));
	MSG4(void, NSApp, "addObserver:forKeyPath:options:context:", id, view,
	    id, STR("mainMenu"), unsigned long, 0, void *, &menukey);
	s->attached = YES;
	calls->observer(1);
	return MSG(id, view, "autorelease");
}

int
mak4_menu_view_managed(id view)
{
	return viewclass && view && MSG1(BOOL, view, "isKindOfClass:", Class,
	    viewclass);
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
