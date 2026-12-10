#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "mb-objc.h"
#include "menu-accessibility.h"
#include "weak-ivar.h"

struct Item { long index; const struct Mak4MenuAXCalls *calls; };

extern id NSAccessibilityMenuBarItemRole;

static Class itemclass;
static ptrdiff_t viewoffset, itemoffset;
static unsigned long live, generation;
static id queued; /* weak */

static struct Item *item(id el) { return (struct Item *)((char *)el + itemoffset); }
static id owner(id el) { return (id)mak4_weak_ivar_load(el, viewoffset); }

static BOOL accessible(id el, SEL s) { (void)el; (void)s; return YES; }
static id role(id el, SEL s) { (void)el; (void)s; return NSAccessibilityMenuBarItemRole; }
static id parent(id el, SEL s) { (void)s; return owner(el); }
static id label(id el, SEL sel) { struct Item *s = item(el); id v = owner(el); (void)sel; return v && s->index >= 0 ? s->calls->label(v, s->index) : 0; }
static BOOL enabled(id el, SEL sel) { struct Item *s = item(el); id v = owner(el); (void)sel; return v && s->index >= 0 && s->calls->enabled(v, s->index); }
static BOOL selected(id el, SEL sel) { struct Item *s = item(el); id v = owner(el); (void)sel; return v && s->index >= 0 && s->calls->selected(v, s->index); }

static CGRect frame(id el, SEL sel) {
	struct Mak4MenuAXGeometry g;
	struct Item *s = item(el);
	id view = owner(el), window;
	(void)sel;
	if (!view || s->index < 0 || !s->calls->geometry(view, s->index, &g)) return CGRectZero;
	if (g.remote)
		return g.slot.size.width <= 0 || g.slot.size.height <= 0 ? CGRectZero : CGRectOffset(g.rect, g.slot.origin.x, g.slot.origin.y);
	if (!(window = MSG(id, view, "window"))) return CGRectZero;
	return MSG1(CGRect, window, "convertRectToScreen:", CGRect, MSG2(CGRect, view, "convertRect:toView:", CGRect, g.rect, id, 0));
}

void mak4_menu_defer(dispatch_block_t block) {
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, block);
	CFRunLoopWakeUp(CFRunLoopGetMain());
}

static void opened(unsigned long token) {
	id current, target;
	struct Item *entry;
	if (token != generation) return;
	current = objc_loadWeakRetained(&queued);
	objc_storeWeak(&queued, 0);
	if (!current) return;
	entry = item(current); target = owner(current);
	if (target && entry->index >= 0 && entry->calls->enabled(target, entry->index) && entry->calls->active(target))
		entry->calls->open(target, entry->index);
	CFRelease(current);
}

static BOOL press(id el, SEL sel) {
	struct Item *s = item(el);
	id view = owner(el);
	unsigned long token;
	(void)sel;
	if (!view || s->index < 0 || !s->calls->enabled(view, s->index) || !s->calls->active(view)) return NO;
	token = ++generation;
	objc_storeWeak(&queued, el);
	dispatch_group_enter(mak4_calls());
	mak4_menu_defer(^{ opened(token); dispatch_group_leave(mak4_calls()); });
	return YES;
}

static void unqueue(void) { generation++; objc_storeWeak(&queued, 0); }

static BOOL cancel(id el, SEL sel) {
	struct Item *s;
	id view;
	(void)sel;
	if (mb_weak(&queued) == el) { unqueue(); return YES; }
	s = item(el); view = owner(el);
	return view && s->index >= 0 && s->calls->cancel(view, s->index);
}

static void destroy(id el, SEL sel) {
	struct objc_super super = {el, objc_getClass("NSAccessibilityElement")};
	mak4_weak_ivar_store(el, viewoffset, NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, sel);
	live--;
}

static Class createclass(void) {
	static const struct mb_method methods[] = {
		{"isAccessibilityElement", (IMP)accessible, NULL}, {"accessibilityRole", (IMP)role, NULL},
		{"accessibilityParent", (IMP)parent, NULL}, {"accessibilityLabel", (IMP)label, NULL},
		{"accessibilityTitle", (IMP)label, NULL}, {"isAccessibilityEnabled", (IMP)enabled, NULL},
		{"isAccessibilitySelected", (IMP)selected, NULL}, {"accessibilityFrame", (IMP)frame, NULL},
		{"accessibilityPerformPress", (IMP)press, NULL}, {"accessibilityPerformCancel", (IMP)cancel, NULL},
		{"dealloc", (IMP)destroy, NULL},
	};
	const uint8_t weak[] = {0x01, 0};
	Class base = objc_getClass("NSAccessibilityElement"), type = mak4_class_allocate(base, "MAK4MenuAX_", &itemclass);
	if (!type) return Nil;
	if (!mak4_class_ivar(type, "view", sizeof(id), "@") ||
	    !mak4_class_ivar(type, "item", sizeof(struct Item), "{Item=q^v}") ||
	    !mb_add_methods(type, base, NULL, methods, sizeof(methods) / sizeof(*methods))) {
		objc_disposeClassPair(type); return Nil;
	}
	class_setWeakIvarLayout(type, weak);
	objc_registerClassPair(type);
	viewoffset = ivar_getOffset(class_getInstanceVariable(type, "view"));
	itemoffset = ivar_getOffset(class_getInstanceVariable(type, "item"));
	return type;
}

id mak4_menu_ax_create(id view, long index, const struct Mak4MenuAXCalls *calls) {
	id el;
	if ((!itemclass && !(itemclass = createclass())) || !(el = MSG(id, (id)itemclass, "alloc"))) return 0;
	live++;
	if (!(el = MSG(id, el, "init"))) return 0;
	item(el)->calls = calls;
	mak4_menu_ax_bind(el, view, index);
	return MSG(id, el, "autorelease");
}

void mak4_menu_ax_bind(id el, id view, long index) {
	mak4_weak_ivar_store(el, viewoffset, view);
	item(el)->index = index;
	if ((!view || index < 0) && mb_weak(&queued) == el) unqueue();
}

id mak4_menu_ax_update(id view, id elements, const struct Mak4MenuAXModel *before,
    const struct Mak4MenuAXModel *after, const struct Mak4MenuAXCalls *calls) {
	CFDictionaryKeyCallBacks keycb = {0, kCFTypeDictionaryKeyCallBacks.retain, kCFTypeDictionaryKeyCallBacks.release, NULL, NULL, NULL};
	CFMutableDictionaryRef known = CFDictionaryCreateMutable(NULL, 0, &keycb, &kCFTypeDictionaryValueCallBacks);
	id updated = MSG1(id, CLS("NSMutableArray"), "arrayWithCapacity:", unsigned long, after->count), *rest;
	unsigned long i, n = mak4_count(elements);

	for (i = 0; i < n && i < before->count; i++)
		CFDictionarySetValue(known, before->identity(before->context, i), mak4_at(elements, i));
	for (i = 0; i < after->count; i++) {
		id el = (id)CFDictionaryGetValue(known, after->identity(after->context, i));
		if (!el && !(el = mak4_menu_ax_create(view, (long)i, calls))) { CFRelease(known); return 0; }
		MSG1(void, updated, "addObject:", id, el);
	}
	for (i = 0; i < after->count; i++) {
		mak4_menu_ax_bind(mak4_at(updated, i), view, (long)i);
		CFDictionaryRemoveValue(known, after->identity(after->context, i));
	}
	if ((n = (unsigned long)CFDictionaryGetCount(known)) && (rest = calloc(n, sizeof(*rest)))) {
		CFDictionaryGetKeysAndValues(known, NULL, (const void **)rest);
		for (i = 0; i < n; i++) mak4_menu_ax_bind(rest[i], view, -1);
		free(rest);
	}
	CFRelease(known);
	return updated;
}

int mak4_menu_ax_clear(void) {
	if (live) return 0;
	if (itemclass) objc_disposeClassPair(itemclass);
	itemclass = Nil; unqueue(); viewoffset = itemoffset = 0;
	return 1;
}
