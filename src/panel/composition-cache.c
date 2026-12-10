#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "composition-cache.h"
#include "retired-keys.h"

struct comp_cache {
	id children;
	CGFloat edge, spacing;
	id tray;
	id tray_color;
	CGRect tray_area;
};

static Class cache_class;
static ptrdiff_t cache_offset;

static struct comp_cache *
state(id self)
{
	return self ? (struct comp_cache *)((char *)self + cache_offset) :
	              NULL;
}

static id
get_children(id self, SEL cmd)
{
	(void)cmd;
	return state(self)->children;
}

static void
cache_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct comp_cache *s = state(self);

	mak4_assign(&s->children, nil);
	mak4_assign(&s->tray, nil);
	mak4_assign(&s->tray_color, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static Class
ensure_class(void)
{
	Class type;

	if (cache_class)
		return cache_class;
	type = mak4_class_allocate(objc_getClass("NSObject"),
	                           "MAK4CompositionCache_", &cache_class);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct comp_cache),
	                     "{Mak4CompositionCache=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)cache_dealloc, NULL) ||
	    !mak4_class_method(type, "children", (IMP)get_children, "@@:")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	cache_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	cache_class = type;
	return type;
}

static struct comp_cache *
cache(id parent, int create)
{
	SEL key = sel_registerName("mak4CompositionCache");
	id box;
	Class cls;

	if (!parent)
		return NULL;
	box = objc_getAssociatedObject(parent, key);
	if (!box && create) {
		if (!(cls = ensure_class()))
			return NULL;
		if (!(box = MSG(id, MSG(id, (id)cls, "alloc"), "init")))
			return NULL;
		state(box)->edge = NAN;
		objc_setAssociatedObject(parent, key, box,
		                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		CFRelease(box);
	}
	return state(box);
}

int
mak4_panel_tray_changed(id parent, id items, CGRect area, id color)
{
	struct comp_cache *s = cache(parent, 1);

	if (!s)
		return 1;
	if (s->tray &&
	    (s->tray == items ||
	     (items && MSG1(BOOL, s->tray, "isEqual:", id, items))) &&
	    CGRectEqualToRect(s->tray_area, area) &&
	    (s->tray_color == color ||
	     (s->tray_color && color &&
	      MSG1(BOOL, s->tray_color, "isEqual:", id, color))))
		return 0;
	mak4_assign(&s->tray, items);
	s->tray_area = area;
	mak4_assign(&s->tray_color, color);
	return 1;
}

id
mak4_panel_child(id parent, id key, id (^create)(void))
{
	struct comp_cache *s = cache(parent, 0);
	id child = (s && s->children) ?
	                   MSG1(id, s->children, "objectForKey:", id, key) :
	                   nil;
	id ident;

	if (child && MSG(id, child, "superview") == parent) {
		ident = MSG(id, child, "identifier");
		if (ident && MSG1(BOOL, ident, "isEqual:", id, key))
			return child;
	}
	if (s && s->children)
		MSG1(void, s->children, "removeObjectForKey:", id, key);
	if (create && (child = create())) {
		s = cache(parent, 1);
		if (s) {
			if (!s->children)
				s->children = MSG(
					id, CLS("NSMutableDictionary"), "new");
			MSG1(void, child, "setIdentifier:", id, key);
			MSG1(void, parent, "addSubview:", id, child);
			MSG2(void, s->children, "setObject:forKey:", id, child,
			     id, key);
		}
	}
	return child;
}

void
mak4_panel_remove_children(id parent, id wanted)
{
	struct comp_cache *s = cache(parent, 0);
	CFArrayRef retired;
	CFIndex i, n;
	id key, child;

	if (!s || !s->children)
		return;
	retired = mak4_retired_set_keys((CFDictionaryRef)s->children,
	                                (CFSetRef)wanted);
	if (!retired)
		return;
	n = CFArrayGetCount(retired);
	for (i = 0; i < n; i++) {
		key = (id)CFArrayGetValueAtIndex(retired, i);
		if (wanted && MSG1(BOOL, wanted, "containsObject:", id, key))
			continue;
		child = MSG1(id, s->children, "objectForKey:", id, key);
		if (!child)
			continue;
		CFRetain(child);
		if (MSG(id, child, "superview") == parent)
			MSG(void, child, "removeFromSuperview");
		if (MSG1(id, s->children, "objectForKey:", id, key) == child)
			MSG1(void, s->children, "removeObjectForKey:", id,
			     key);
		CFRelease(child);
	}
	CFRelease(retired);
}

void
mak4_panel_popup_set(id w, CGFloat edge, CGFloat spacing)
{
	struct comp_cache *s = cache(w, 1);

	if (s) {
		s->edge = edge;
		s->spacing = spacing;
	}
}

CGFloat
mak4_panel_popup_edge(id w)
{
	struct comp_cache *s = cache(w, 0);

	return s ? s->edge : NAN;
}

CGFloat
mak4_panel_popup_spacing(id w)
{
	struct comp_cache *s = cache(w, 0);

	return s ? s->spacing : 0;
}

int
mak4_panel_reveal(id w, CGRect base, double amount, double height)
{
	int changed = 0;

	if (!w || !isfinite(amount) || amount < 0 || amount > 1 ||
	    !isfinite(height) || height <= 0)
		return 0;
	base.origin.y += round((1 - amount) * height);
	if (!CGRectEqualToRect(MSG(CGRect, w, "frame"), base)) {
		MSG2(void, w, "setFrame:display:", CGRect, base, BOOL, NO);
		changed = 1;
	}
	if ((amount > 0) != MSG(BOOL, w, "isVisible")) {
		if (amount > 0)
			MSG(void, w, "orderFrontRegardless");
		else
			MSG1(void, w, "orderOut:", id, nil);
		changed = 1;
	}
	return changed;
}
