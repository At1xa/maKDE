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
#include "../objc-class.h"
#include "mb-objc.h"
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

static const struct Mak4MenuEntry *
entry(id view, long index)
{
	return index >= 0 ? mak4_menu_model_entry(mak4_menu_view_data(view)->entries, (unsigned long)index) : NULL;
}

static void
dropareas(id view)
{
	id areas = MSG(id, view, "trackingAreas"), area;
	for (unsigned long i = 0, n = mak4_count(areas); i < n; i++)
		if (MSG(id, (area = mak4_at(areas, i)), "owner") == view)
			MSG1(void, view, "removeTrackingArea:", id, area);
}

static void
detach(id view, SEL selector)
{
	struct Mak4MenuView *s = mak4_menu_view_data(view);
	(void)selector;
	if (s->attached) {
		MSG3(void, NSApp, "removeObserver:forKeyPath:context:", id, view, id, STR("mainMenu"), void *, &menukey);
		s->attached = NO;
		s->calls->observer(-1);
	}
	dropareas(view);
	for (unsigned long i = 0, n = mak4_count(s->elements); i < n; i++)
		mak4_menu_ax_bind(mak4_at(s->elements, i), 0, -1);
	mak4_assign((id *)&s->elements, 0);
	mak4_assign((id *)&s->entries, 0);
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
	if (context == &menukey) { mak4_menu_view_data(view)->calls->changed(); return; }
	((void (*)(struct objc_super *, SEL, id, id, id, void *))objc_msgSendSuper)(
	    &super, selector, key, object, change, context);
}

static id identity(const void *context, unsigned long index) { return mak4_menu_model_entry((id)context, index)->item; }
static void redraw(id view) { MSG1(void, view, "setNeedsDisplay:", BOOL, YES); }

static void
adopt(id view, SEL selector, id model)
{
	struct Mak4MenuView *s = mak4_menu_view_data(view);
	id previous, elements;
	unsigned long count, i;
	int same, changed;
	struct Mak4MenuAXModel before, after;

	(void)selector;
	if (!s->attached) return;
	if (s->entries == model) { redraw(view); return; }
	previous = s->entries;
	count = mak4_menu_model_count(model);
	same = previous && mak4_menu_model_count(previous) == count;
	for (i = 0; same && i < count; i++)
		same = mak4_menu_model_entry(previous, i)->item == mak4_menu_model_entry(model, i)->item;
	changed = !same;
	for (i = 0; !changed && i < count; i++)
		changed = !MSG1(BOOL, mak4_menu_model_entry(previous, i)->title,
		    "isEqual:", id, mak4_menu_model_entry(model, i)->title);
	elements = s->elements;
	if (!same) {
		before = (struct Mak4MenuAXModel){previous, mak4_menu_model_count(previous), identity};
		after = (struct Mak4MenuAXModel){model, count, identity};
		if (!(elements = mak4_menu_ax_update(view, elements, &before, &after, s->ax)))
			mak4_raise(NSMallocException, "Cannot create menu accessibility items");
	}
	mak4_assign((id *)&s->entries, model);
	if (!same) {
		elements = MSG(id, elements, "copy");
		mak4_assign((id *)&s->elements, elements);
		CFRelease(elements);
	}
	if (s->hovered >= (long)count) s->hovered = -1;
	MSG(void, view, "updateTrackingAreas");
	redraw(view);
	if (changed) NSAccessibilityPostNotification(view, NSAccessibilityLayoutChangedNotification);
}

static id
children(id view, SEL selector)
{
	struct Mak4MenuView *s = mak4_menu_view_data(view);
	(void)selector;
	return s->calls && s->calls->active(view) && s->elements ? s->elements : MSG(id, CLS("NSArray"), "array");
}

static long
indexat(id view, SEL selector, CGPoint point)
{
	id model = mak4_menu_view_data(view)->entries;
	(void)selector;
	for (unsigned long i = 0; i < mak4_menu_model_count(model); i++)
		if (CGRectContainsPoint(mak4_menu_model_entry(model, i)->rect, point)) return (long)i;
	return -1;
}

static long
screenindex(id view, SEL selector, CGPoint point)
{
	struct Mak4MenuView *s = mak4_menu_view_data(view);
	CGRect frame;
	id window;

	(void)selector;
	if (!s->attached) return -1;
	if (s->remote) {
		frame = s->calls->slot(view);
		return frame.size.width <= 0 || frame.size.height <= 0 ? -1 :
		    indexat(view, NULL, CGPointMake(point.x - frame.origin.x, point.y - frame.origin.y));
	}
	if (!(window = MSG(id, view, "window"))) return -1;
	return indexat(view, NULL, MSG2(CGPoint, view, "convertPoint:fromView:",
	    CGPoint, MSG1(CGPoint, window, "convertPointFromScreen:", CGPoint, point), id, 0));
}

static id
axhit(id view, SEL selector, CGPoint point)
{
	id elements = mak4_menu_view_data(view)->elements;
	long index = screenindex(view, NULL, point);
	(void)selector;
	return index >= 0 && (unsigned long)index < mak4_count(elements) ?
	    mak4_at(elements, (unsigned long)index) : view;
}

static BOOL no(id view, SEL selector) { (void)view; (void)selector; return NO; }
static BOOL firstmouse(id view, SEL selector, id event) { (void)view; (void)selector; (void)event; return YES; }

static void
sethover(id view, SEL selector, long hovered)
{
	struct Mak4MenuView *s = mak4_menu_view_data(view);
	const struct Mak4MenuEntry *item;

	(void)selector;
	if (s->hovered == hovered) return;
	if ((item = entry(view, s->hovered))) MSG1(void, view, "setNeedsDisplayInRect:", CGRect, item->rect);
	s->hovered = hovered;
	if ((item = entry(view, s->hovered))) MSG1(void, view, "setNeedsDisplayInRect:", CGRect, item->rect);
}

static long hover(id view, SEL selector) { (void)selector; return mak4_menu_view_data(view)->hovered; }

static void
tracking(id view, SEL selector)
{
	struct Mak4MenuView *s = mak4_menu_view_data(view);
	struct objc_super super = {view, objc_getClass("NSView")};
	const void *key = (const void *)STR("index");
	id area, window;

	dropareas(view);
	if (s->attached)
		for (unsigned long i = 0; i < mak4_menu_model_count(s->entries); i++) {
			long index = (long)i;
			CFNumberRef number = CFNumberCreate(NULL, kCFNumberLongType, &index);
			CFDictionaryRef info = CFDictionaryCreate(NULL, &key, (const void **)&number, 1,
			    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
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
	if (window && MSG(BOOL, window, "isVisible") && MSG(BOOL, window, "isOnActiveSpace"))
		sethover(view, NULL, screenindex(view, NULL, MSG(CGPoint, CLS("NSEvent"), "mouseLocation")));
}

static void
draw(id view, SEL selector, CGRect dirty)
{
	struct Mak4MenuView *s = mak4_menu_view_data(view);
	/* Releases while an exception unwinds too. */
	id model __attribute__((cleanup(mak4_releasing))) = s->entries ? (id)CFRetain(s->entries) : 0;
	CGContextRef context = MSG(CGContextRef, MSG(id, CLS("NSGraphicsContext"), "currentContext"), "CGContext");
	CGRect bounds = MSG(CGRect, view, "bounds");

	(void)selector;
	CGContextSaveGState(context);
	CGContextSetTextMatrix(context, CGAffineTransformIdentity);
	for (unsigned long i = 0; i < mak4_menu_model_count(model); i++) {
		const struct Mak4MenuEntry *item = mak4_menu_model_entry(model, i);
		if (!CGRectIntersectsRect(item->rect, dirty)) continue;
		int on = MSG(BOOL, item->item, "isEnabled");
		int highlighted = on && (s->calls->selected(view, (long)i) || s->hovered == (long)i);
		CGContextSetAlpha(context, on ? 1 : 0.45);
		CGContextSetTextPosition(context, item->rect.origin.x + 6,
		    round((bounds.size.height - item->ascent - item->descent) / 2 + item->descent));
		CTLineDraw(highlighted ? item->highlightedLine : item->line, context);
	}
	CGContextSetAlpha(context, 1);
	s->calls->drawclock(context, bounds, dirty);
	CGContextRestoreGState(context);
}

static long
areaindex(id event)
{
	return MSG(long, MSG1(id, MSG(id, MSG(id, event, "trackingArea"), "userInfo"),
	    "objectForKey:", id, STR("index")), "integerValue");
}

static void entered(id view, SEL selector, id event) { (void)selector; sethover(view, NULL, areaindex(event)); }
static void exited(id view, SEL selector, id event) { (void)selector; if (mak4_menu_view_data(view)->hovered == areaindex(event)) sethover(view, NULL, -1); }

static void
mousedown(id view, SEL selector, id event)
{
	long index = indexat(view, NULL, MSG2(CGPoint, view, "convertPoint:fromView:",
	    CGPoint, MSG(CGPoint, event, "locationInWindow"), id, 0));
	(void)selector;
	if (index >= 0) mak4_menu_view_data(view)->calls->press(view, index, MSG(double, event, "timestamp"));
}

static void
moved(id view, SEL selector, id event)
{
	(void)selector;
	if (mak4_menu_view_data(view)->remote)
		sethover(view, NULL, indexat(view, NULL, MSG(CGPoint, event, "locationInWindow")));
}

static void
openindex(id view, SEL selector, long index)
{
	(void)selector;
	if (mak4_menu_view_data(view)->attached && entry(view, index))
		mak4_menu_view_data(view)->calls->open(view, index);
}

static Class
createclass(void)
{
	static const struct mb_method methods[] = {
		{"dealloc", (IMP)destroy, NULL},
		{"observeValueForKeyPath:ofObject:change:context:", (IMP)observe, NULL},
		{"detach", (IMP)detach, "v16@0:8"},
		{"adopt:", (IMP)adopt, "v24@0:8@16"},
		{"hovered", (IMP)hover, "q16@0:8"},
		{"setHovered:", (IMP)sethover, "v24@0:8q16"},
		{"indexAt:", (IMP)indexat, "q32@0:8{CGPoint=dd}16"},
		{"indexAtScreenPoint:", (IMP)screenindex, "q32@0:8{CGPoint=dd}16"},
		{"invoke:", (IMP)openindex, "v24@0:8Q16"},
		{"openIndex:", (IMP)openindex, "v24@0:8q16"},
		{"accessibilityChildren", (IMP)children, NULL},
		{"accessibilityHitTest:", (IMP)axhit, NULL},
		{"isFlipped", (IMP)no, NULL},
		{"isOpaque", (IMP)no, NULL},
		{"acceptsFirstMouse:", (IMP)firstmouse, NULL},
		{"updateTrackingAreas", (IMP)tracking, NULL},
		{"drawRect:", (IMP)draw, NULL},
		{"mouseEntered:", (IMP)entered, NULL},
		{"mouseExited:", (IMP)exited, NULL},
		{"mouseMoved:", (IMP)moved, NULL},
		{"mouseDown:", (IMP)mousedown, NULL},
	};
	Class base = objc_getClass("NSView"), type = mak4_class_allocate(base, "MAK4MenuView_", &viewclass);

	if (!type) return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct Mak4MenuView),
	    "{Mak4MenuView=@@{CGRect={CGPoint=dd}{CGSize=dd}}ICCq^v^v}") ||
	    !mb_add_methods(type, base, NULL, methods, sizeof(methods) / sizeof(*methods))) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	mak4_menu_view_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	return type;
}

/* Autoreleased, as ARC callers expect from a plain function. */
id
mak4_menu_view_create(CGRect frame, const struct Mak4MenuViewCalls *calls,
    const struct Mak4MenuAXCalls *ax)
{
	id view;
	struct Mak4MenuView *s;

	if ((!viewclass && !(viewclass = createclass())) || !(view = MSG(id, (id)viewclass, "alloc")))
		return 0;
	live++;
	if (!(view = MSG1(id, view, "initWithFrame:", CGRect, frame))) return 0;
	s = mak4_menu_view_data(view);
	s->calls = calls;
	s->ax = ax;
	s->hovered = -1;
	MSG1(void, view, "setAccessibilityRole:", id, NSAccessibilityGroupRole);
	MSG1(void, view, "setAccessibilityLabel:", id, STR("mak4 application menus"));
	MSG4(void, NSApp, "addObserver:forKeyPath:options:context:", id, view,
	    id, STR("mainMenu"), unsigned long, 0, void *, &menukey);
	s->attached = YES;
	calls->observer(1);
	return MSG(id, view, "autorelease");
}

int mak4_menu_view_managed(id view) { return viewclass && view && MSG1(BOOL, view, "isKindOfClass:", Class, viewclass); }

int
mak4_menu_view_clear(void)
{
	if (live) return 0;
	if (viewclass) objc_disposeClassPair(viewclass);
	viewclass = Nil;
	mak4_menu_view_offset = 0;
	return 1;
}
