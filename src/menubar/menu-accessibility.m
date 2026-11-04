#import <AppKit/AppKit.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>

#include "menu-accessibility.h"
#include "weak-ivar.h"

struct Item {
	NSInteger index;
	const struct Mak4MenuAXCalls *calls;
};

static Class itemclass;
static ptrdiff_t viewoffset, itemoffset;
static unsigned long live, generation;
static __weak NSAccessibilityElement *queued;

static struct Item *
item(__unsafe_unretained id element)
{
	return (struct Item *)((char *)(__bridge void *)element + itemoffset);
}

static NSView *
owner(__unsafe_unretained id element)
{
	return (__bridge NSView *)mak4_weak_ivar_load((__bridge void *)element,
	    viewoffset);
}

static BOOL
accessible(__unsafe_unretained id element, SEL selector)
{
	(void)element;
	(void)selector;
	return YES;
}

static id
role(__unsafe_unretained id element, SEL selector)
{
	(void)element;
	(void)selector;
	return NSAccessibilityMenuBarItemRole;
}

static id
parent(__unsafe_unretained id element, SEL selector)
{
	(void)selector;
	return owner(element);
}

static id
label(__unsafe_unretained id element, SEL selector)
{
	struct Item *s;
	NSView *view;

	(void)selector;
	s = item(element);
	view = owner(element);
	return view && s->index >= 0 ? s->calls->label(view, s->index) : nil;
}

static BOOL
enabled(__unsafe_unretained id element, SEL selector)
{
	struct Item *s;
	NSView *view;

	(void)selector;
	s = item(element);
	view = owner(element);
	return view && s->index >= 0 && s->calls->enabled(view, s->index);
}

static BOOL
selected(__unsafe_unretained id element, SEL selector)
{
	struct Item *s;
	NSView *view;

	(void)selector;
	s = item(element);
	view = owner(element);
	return view && s->index >= 0 && s->calls->selected(view, s->index);
}

static NSRect
frame(__unsafe_unretained id element, SEL selector)
{
	struct Mak4MenuAXGeometry geometry;
	struct Item *s;
	NSView *view;

	(void)selector;
	s = item(element);
	view = owner(element);
	if (!view || s->index < 0 ||
	    !s->calls->geometry(view, s->index, &geometry))
		return NSZeroRect;
	if (geometry.remote) {
		if (NSIsEmptyRect(geometry.slot))
			return NSZeroRect;
		return NSOffsetRect(geometry.rect, geometry.slot.origin.x,
		    geometry.slot.origin.y);
	}
	if (!view.window)
		return NSZeroRect;
	return [view.window convertRectToScreen:
	    [view convertRect:geometry.rect toView:nil]];
}

void
mak4_menu_defer(dispatch_block_t block)
{
	/* AppKit's nested menu loop must continue to service dismissal work. */
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, block);
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

static BOOL
press(__unsafe_unretained NSAccessibilityElement *element, SEL selector)
{
	struct Item *s;
	NSView *view;
	unsigned long token;
	__weak NSAccessibilityElement *weak;

	(void)selector;
	s = item(element);
	view = owner(element);
	if (!view || s->index < 0 || !s->calls->enabled(view, s->index) ||
	    !s->calls->active(view))
		return NO;
	token = ++generation;
	queued = element;
	weak = element;
	mak4_menu_defer(^{
		NSAccessibilityElement *current;
		NSView *target;
		struct Item *entry;

		if (token != generation)
			return;
		queued = nil;
		current = weak;
		if (!current)
			return;
		entry = item(current);
		target = owner(current);
		if (target && entry->index >= 0 &&
		    entry->calls->enabled(target, entry->index) &&
		    entry->calls->active(target))
			entry->calls->open(target, entry->index);
	});
	return YES;
}

static BOOL
cancel(__unsafe_unretained id element, SEL selector)
{
	struct Item *s;
	NSView *view;

	(void)selector;
	if (queued == element) {
		generation++;
		queued = nil;
		return YES;
	}
	s = item(element);
	view = owner(element);
	return view && s->index >= 0 && s->calls->cancel(view, s->index);
}

static void
destroy(__unsafe_unretained id element, SEL selector)
{
	struct objc_super super = {element, NSAccessibilityElement.class};

	mak4_weak_ivar_store((__bridge void *)element, viewoffset, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	live--;
}

static int
add(Class type, const char *name, IMP implementation)
{
	SEL selector;
	Method method;

	selector = sel_registerName(name);
	method = class_getInstanceMethod(NSAccessibilityElement.class, selector);
	return method && class_addMethod(type, selector, implementation,
	    method_getTypeEncoding(method));
}

static Class
createclass(void)
{
	Class type;
	char name[96];
	unsigned int suffix = 0;
	uint8_t alignment;
	const uint8_t weak[] = {0x01, 0};

	do {
		snprintf(name, sizeof(name), "MAK4MenuAX_%p_%u",
		    (void *)&itemclass, suffix++);
	} while (objc_lookUpClass(name));
	type = objc_allocateClassPair(NSAccessibilityElement.class, name, 0);
	if (!type)
		return Nil;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	if (!class_addIvar(type, "view", sizeof(id), alignment, @encode(id)) ||
	    !class_addIvar(type, "item", sizeof(struct Item), alignment,
	    @encode(struct Item)) ||
	    !add(type, "isAccessibilityElement", (IMP)accessible) ||
	    !add(type, "accessibilityRole", (IMP)role) ||
	    !add(type, "accessibilityParent", (IMP)parent) ||
	    !add(type, "accessibilityLabel", (IMP)label) ||
	    !add(type, "accessibilityTitle", (IMP)label) ||
	    !add(type, "isAccessibilityEnabled", (IMP)enabled) ||
	    !add(type, "isAccessibilitySelected", (IMP)selected) ||
	    !add(type, "accessibilityFrame", (IMP)frame) ||
	    !add(type, "accessibilityPerformPress", (IMP)press) ||
	    !add(type, "accessibilityPerformCancel", (IMP)cancel) ||
	    !add(type, "dealloc", (IMP)destroy)) {
		objc_disposeClassPair(type);
		return Nil;
	}
	class_setWeakIvarLayout(type, weak);
	objc_registerClassPair(type);
	viewoffset = ivar_getOffset(class_getInstanceVariable(type, "view"));
	itemoffset = ivar_getOffset(class_getInstanceVariable(type, "item"));
	return type;
}

NSAccessibilityElement *
mak4_menu_ax_create(NSView *view, NSInteger index,
    const struct Mak4MenuAXCalls *calls)
{
	NSAccessibilityElement *element;

	if (!itemclass && !(itemclass = createclass()))
		return nil;
	element = [itemclass alloc];
	if (!element)
		return nil;
	live++;
	element = [element init];
	if (element) {
		item(element)->calls = calls;
		mak4_menu_ax_bind(element, view, index);
	}
	return element;
}

void
mak4_menu_ax_bind(NSAccessibilityElement *element, NSView *view, NSInteger index)
{
	mak4_weak_ivar_store((__bridge void *)element, viewoffset,
	    (__bridge void *)view);
	item(element)->index = index;
	if ((!view || index < 0) && queued == element) {
		generation++;
		queued = nil;
	}
}

NSArray *
mak4_menu_ax_update(NSView *view, NSArray *elements,
    const struct Mak4MenuAXModel *before, const struct Mak4MenuAXModel *after,
    const struct Mak4MenuAXCalls *calls)
{
	NSMapTable *known;
	NSMutableArray *updated;
	NSAccessibilityElement *element;
	id identity;
	NSUInteger i;

	known = [NSMapTable mapTableWithKeyOptions:NSPointerFunctionsStrongMemory |
	    NSPointerFunctionsObjectPointerPersonality
	    valueOptions:NSPointerFunctionsStrongMemory];
	for (i = 0; i < elements.count && i < before->count; i++)
		[known setObject:elements[i]
		    forKey:before->identity(before->context, i)];
	updated = [NSMutableArray arrayWithCapacity:after->count];
	for (i = 0; i < after->count; i++) {
		identity = after->identity(after->context, i);
		element = [known objectForKey:identity];
		if (!element)
			element = mak4_menu_ax_create(view, (NSInteger)i, calls);
		if (!element)
			return nil;
		[updated addObject:element];
	}
	/* Bind only after preparation succeeds. Removed items cannot keep a
	 * queued press; retained identities follow their new index. */
	for (i = 0; i < updated.count; i++) {
		mak4_menu_ax_bind(updated[i], view, (NSInteger)i);
		[known removeObjectForKey:after->identity(after->context, i)];
	}
	for (element in known.objectEnumerator)
		mak4_menu_ax_bind(element, view, -1);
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
	generation++;
	queued = nil;
	viewoffset = itemoffset = 0;
	return 1;
}
