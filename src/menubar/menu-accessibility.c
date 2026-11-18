#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "../inject/calls.h"
#include "../objc.h"
#include "../objc-class.h"
#include "menu-accessibility.h"
#include "weak-ivar.h"

struct Item {
	long index;
	const struct Mak4MenuAXCalls *calls;
};

extern id NSAccessibilityMenuBarItemRole;

static Class itemclass;
static ptrdiff_t viewoffset, itemoffset;
static unsigned long live, generation;
static id queued; /* weak */

static int
isqueued(id element)
{
	id current = objc_loadWeakRetained(&queued);

	if (current)
		CFRelease(current);
	return current == element;
}

static struct Item *
item(id element)
{
	return (struct Item *)((char *)element + itemoffset);
}

static id
owner(id element)
{
	return (id)mak4_weak_ivar_load(element, viewoffset);
}

static BOOL
accessible(id element, SEL selector)
{
	(void)element;
	(void)selector;
	return YES;
}

static id
role(id element, SEL selector)
{
	(void)element;
	(void)selector;
	return NSAccessibilityMenuBarItemRole;
}

static id
parent(id element, SEL selector)
{
	(void)selector;
	return owner(element);
}

static id
label(id element, SEL selector)
{
	struct Item *s = item(element);
	id view = owner(element);

	(void)selector;
	return view && s->index >= 0 ? s->calls->label(view, s->index) : 0;
}

static BOOL
enabled(id element, SEL selector)
{
	struct Item *s = item(element);
	id view = owner(element);

	(void)selector;
	return view && s->index >= 0 && s->calls->enabled(view, s->index);
}

static BOOL
selected(id element, SEL selector)
{
	struct Item *s = item(element);
	id view = owner(element);

	(void)selector;
	return view && s->index >= 0 && s->calls->selected(view, s->index);
}

static CGRect
frame(id element, SEL selector)
{
	struct Mak4MenuAXGeometry geometry;
	struct Item *s = item(element);
	id view = owner(element), window;

	(void)selector;
	if (!view || s->index < 0 ||
	    !s->calls->geometry(view, s->index, &geometry))
		return CGRectZero;
	if (geometry.remote) {
		if (geometry.slot.size.width <= 0 || geometry.slot.size.height <= 0)
			return CGRectZero;
		return CGRectOffset(geometry.rect, geometry.slot.origin.x,
		    geometry.slot.origin.y);
	}
	if (!(window = MSG(id, view, "window")))
		return CGRectZero;
	return MSG1(CGRect, window, "convertRectToScreen:", CGRect,
	    MSG2(CGRect, view, "convertRect:toView:", CGRect, geometry.rect,
	    id, 0));
}

void
mak4_menu_defer(dispatch_block_t block)
{
	/* AppKit's nested menu loop must continue to service dismissal work. */
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, block);
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

static void
opened(unsigned long token)
{
	id current, target;
	struct Item *entry;

	if (token != generation)
		return;
	/* Every change of the queued element moves the generation on. */
	current = objc_loadWeakRetained(&queued);
	objc_storeWeak(&queued, 0);
	if (!current)
		return;
	entry = item(current);
	target = owner(current);
	if (target && entry->index >= 0 &&
	    entry->calls->enabled(target, entry->index) &&
	    entry->calls->active(target))
		entry->calls->open(target, entry->index);
	CFRelease(current);
}

static BOOL
press(id element, SEL selector)
{
	struct Item *s = item(element);
	id view = owner(element);
	unsigned long token;

	(void)selector;
	if (!view || s->index < 0 || !s->calls->enabled(view, s->index) ||
	    !s->calls->active(view))
		return NO;
	token = ++generation;
	objc_storeWeak(&queued, element);
	dispatch_group_enter(mak4_calls());
	mak4_menu_defer(^{
		opened(token);
		dispatch_group_leave(mak4_calls());
	});
	return YES;
}

static void
unqueue(void)
{
	generation++;
	objc_storeWeak(&queued, 0);
}

static BOOL
cancel(id element, SEL selector)
{
	struct Item *s;
	id view;

	(void)selector;
	if (isqueued(element)) {
		unqueue();
		return YES;
	}
	s = item(element);
	view = owner(element);
	return view && s->index >= 0 && s->calls->cancel(view, s->index);
}

static void
destroy(id element, SEL selector)
{
	struct objc_super super = {element,
	    objc_getClass("NSAccessibilityElement")};

	mak4_weak_ivar_store(element, viewoffset, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static Class
createclass(void)
{
	Class type;
	const uint8_t weak[] = {0x01, 0};

	type = mak4_class_allocate(objc_getClass("NSAccessibilityElement"), "MAK4MenuAX_", &itemclass);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "view", sizeof(id), "@") ||
	    !mak4_class_ivar(type, "item", sizeof(struct Item),
	    "{Item=q^v}") ||
	    !mak4_class_method(type, "isAccessibilityElement", (IMP)accessible, NULL) ||
	    !mak4_class_method(type, "accessibilityRole", (IMP)role, NULL) ||
	    !mak4_class_method(type, "accessibilityParent", (IMP)parent, NULL) ||
	    !mak4_class_method(type, "accessibilityLabel", (IMP)label, NULL) ||
	    !mak4_class_method(type, "accessibilityTitle", (IMP)label, NULL) ||
	    !mak4_class_method(type, "isAccessibilityEnabled", (IMP)enabled, NULL) ||
	    !mak4_class_method(type, "isAccessibilitySelected", (IMP)selected, NULL) ||
	    !mak4_class_method(type, "accessibilityFrame", (IMP)frame, NULL) ||
	    !mak4_class_method(type, "accessibilityPerformPress", (IMP)press, NULL) ||
	    !mak4_class_method(type, "accessibilityPerformCancel", (IMP)cancel, NULL) ||
	    !mak4_class_method(type, "dealloc", (IMP)destroy, NULL)) {
		objc_disposeClassPair(type);
		return Nil;
	}
	class_setWeakIvarLayout(type, weak);
	objc_registerClassPair(type);
	viewoffset = ivar_getOffset(class_getInstanceVariable(type, "view"));
	itemoffset = ivar_getOffset(class_getInstanceVariable(type, "item"));
	return type;
}

/* Autoreleased, as ARC callers expect from a plain function. */
id
mak4_menu_ax_create(id view, long index, const struct Mak4MenuAXCalls *calls)
{
	id element;

	if (!itemclass && !(itemclass = createclass()))
		return 0;
	element = MSG(id, (id)itemclass, "alloc");
	if (!element)
		return 0;
	live++;
	element = MSG(id, element, "init");
	if (!element)
		return 0;
	item(element)->calls = calls;
	mak4_menu_ax_bind(element, view, index);
	return MSG(id, element, "autorelease");
}

void
mak4_menu_ax_bind(id element, id view, long index)
{
	mak4_weak_ivar_store(element, viewoffset, view);
	item(element)->index = index;
	if ((!view || index < 0) && isqueued(element))
		unqueue();
}

/* An autoreleased array, or 0 when an element cannot be created. */
id
mak4_menu_ax_update(id view, id elements, const struct Mak4MenuAXModel *before,
    const struct Mak4MenuAXModel *after, const struct Mak4MenuAXCalls *calls)
{
	CFMutableDictionaryRef known;
	id updated, element, *rest;
	unsigned long i, n;

	/* Identity keys: pointer equality, retained. */
	known = CFDictionaryCreateMutable(NULL, 0,
	    &(CFDictionaryKeyCallBacks){0, kCFTypeDictionaryKeyCallBacks.retain,
	    kCFTypeDictionaryKeyCallBacks.release, NULL, NULL, NULL},
	    &kCFTypeDictionaryValueCallBacks);
	n = elements ? MSG(unsigned long, elements, "count") : 0;
	for (i = 0; i < n && i < before->count; i++)
		CFDictionarySetValue(known, before->identity(before->context, i),
		    mak4_at(elements, i));
	updated = MSG1(id, CLS("NSMutableArray"), "arrayWithCapacity:",
	    unsigned long, after->count);
	for (i = 0; i < after->count; i++) {
		element = (id)CFDictionaryGetValue(known,
		    after->identity(after->context, i));
		if (!element)
			element = mak4_menu_ax_create(view, (long)i, calls);
		if (!element) {
			CFRelease(known);
			return 0;
		}
		MSG1(void, updated, "addObject:", id, element);
	}
	/* Bind only after preparation succeeds. Removed items cannot keep a
	 * queued press; retained identities follow their new index. */
	for (i = 0; i < after->count; i++) {
		mak4_menu_ax_bind(mak4_at(updated, i), view, (long)i);
		CFDictionaryRemoveValue(known, after->identity(after->context, i));
	}
	n = (unsigned long)CFDictionaryGetCount(known);
	if (n && (rest = calloc(n, sizeof(*rest)))) {
		CFDictionaryGetKeysAndValues(known, NULL, (const void **)rest);
		for (i = 0; i < n; i++)
			mak4_menu_ax_bind(rest[i], view, -1);
		free(rest);
	}
	CFRelease(known);
	return updated;
}

int
mak4_menu_ax_clear(void)
{
	if (live)
		return 0;
	if (itemclass)
		objc_disposeClassPair(itemclass);
	itemclass = Nil;
	unqueue();
	viewoffset = itemoffset = 0;
	return 1;
}
