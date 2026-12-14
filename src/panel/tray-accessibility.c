#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "tray-accessibility.h"

extern id NSAccessibilityButtonRole, NSAccessibilityGroupRole,
	NSAccessibilitySliderRole, NSAccessibilityIncrementorRole,
	objc_storeWeak(id *, id);
extern void objc_destroyWeak(id *);
typedef BOOL (^press_blk)(void);
typedef BOOL (^req_blk)(id);
struct ctrl_data {
	id slot, desc;
};
struct view_data {
	press_blk press;
	req_blk req;
	id raw, ctrls;
};
static Class ctrl_cls, view_cls;
static ptrdiff_t ctrl_off, view_off;
#define CS(s) ((struct ctrl_data *)((char *)(s) + ctrl_off))
#define VS(s) ((struct view_data *)((char *)(s) + view_off))
#define WSLOT(x)                                           \
        id slot __attribute__((cleanup(mak4_releasing))) = \
                objc_loadWeakRetained(&(x))
#define A_INC "accessibilityPerformIncrement"
#define A_DEC "accessibilityPerformDecrement"
#define M(s, f, e) { s, (IMP)(f), e }

static int
shown(id v)
{
	id w;
	return v && !MB(v, "isHiddenOrHasHiddenAncestor") &&
	       (w = MID(v, "window")) && MB(w, "isVisible") &&
	       MB(w, "isOnActiveSpace") && !CGRectIsEmpty(mak4_bounds(v));
}
static int
nums(id v, size_t n)
{
	size_t i;
	if (!mak4_kind(v, "NSArray") || mak4_count(v) != n)
		return 0;
	for (i = 0; i < n; i++)
		if (!mak4_kind(mak4_at(v, i), "NSNumber") ||
		    !isfinite(mak4_double(mak4_at(v, i))))
			return 0;
	return 1;
}

id
mak4_tray_accessibility_command(long it, id c)
{
	CFStringRef s =
		CFStringCreateWithFormat(0, 0, CFSTR("%ld %@"), it, (void *)c);
	return s ? mak4_ar((id)s) : 0;
}
void
mak4_tray_accessibility_metadata(id view, id meta)
{
	id l = mak4_get(meta, "axLabel"), e = mak4_get(meta, "axEnabled"),
	   cs = mak4_get(meta, "axControls"), cur, acc, ids, c, cid;
	size_t i, n;
	MV1(view, "setAccessibilityLabel:", id,
	    mak4_kind(l, "NSString") ? l : 0);
	MV1(view, "setAccessibilityEnabled:", BOOL,
	    mak4_kind(e, "NSNumber") && mak4_flag(e));
	if ((cur = MID(view, "trayControls")) &&
	    MSG1(BOOL, cur, "isEqual:", id, cs))
		return;
	if (!mak4_kind(cs, "NSArray") || !(n = mak4_count(cs)) || n > 256) {
		MV1(view, "setTrayControls:", id, MC("NSArray", "array"));
		return;
	}
	for (acc = MC("NSMutableArray", "new"),
	    ids = MC("NSMutableSet", "new"), i = 0;
	     i < n; i++) {
		c = mak4_at(cs, i);
		if (!mak4_kind(c, "NSDictionary") ||
		    !mak4_kind((((cid = mak4_get(c, "id")))), "NSString") ||
		    !mak4_length(cid) || mak4_length(cid) > 32 ||
		    mak4_has(ids, cid) ||
		    !mak4_kind(mak4_get(c, "label"), "NSString") ||
		    !mak4_kind(mak4_get(c, "enabled"), "NSNumber") ||
		    !nums(mak4_get(c, "frame"), 4) ||
		    !nums(mak4_get(c, "size"), 2)) {
			MV(acc, "removeAllObjects");
			break;
		}
		mak4_add(ids, cid), mak4_add(acc, c);
	}
	MV1(view, "setTrayControls:", id, acc), CFRelease(acc), CFRelease(ids);
}

static void
c_dealloc(id s, SEL c)
{
	objc_destroyWeak(&CS(s)->slot), mak4_assign(&CS(s)->desc, 0),
		MSUPER(void, s, objc_getClass("NSAccessibilityElement"), c);
}

static id
c_parent(id s, SEL c)
{
	return (void)c, mak4_ar(objc_loadWeakRetained(&CS(s)->slot));
}

static id
c_label(id s, SEL c)
{
	return (void)c, mak4_get(CS(s)->desc, "label");
}

static id
c_role(id s, SEL c)
{
	id r = mak4_get(CS(s)->desc, "role");
	return (void)c,
	       mak4_kind(r, "NSString") ? r : NSAccessibilityButtonRole;
}

static id
c_value(id s, SEL c)
{
	id v = mak4_get(CS(s)->desc, "value");
	return (void)c,
	       mak4_kind(v, "NSString") || mak4_kind(v, "NSNumber") ? v : 0;
}

static BOOL
c_enabled(id s, SEL c)
{
	WSLOT(CS(s)->slot);
	return (void)c, slot && MB(slot, "isAccessibilityEnabled") &&
	                        mak4_flag(mak4_get(CS(s)->desc, "enabled"));
}
static CGRect
c_frame(id self, SEL cmd)
{
	struct ctrl_data *s = CS(self);
	WSLOT(s->slot);
	id r, sz, w;
	CGRect b, f;
	if ((void)cmd, !slot)
		return CGRectZero;
	r = mak4_get(s->desc, "frame"), sz = mak4_get(s->desc, "size"),
	b = mak4_bounds(slot);
	f = CGRectIntersection(
		CGRectMake(
			mak4_double(mak4_at(r, 0)) +
				(b.size.width - mak4_double(mak4_at(sz, 0))) /
					2,
			mak4_double(mak4_at(r, 1)) +
				(b.size.height - mak4_double(mak4_at(sz, 1))) /
					2,
			mak4_double(mak4_at(r, 2)),
			mak4_double(mak4_at(r, 3))),
		b);
	if (CGRectIsEmpty(f) || !(w = MID(slot, "window")))
		return CGRectZero;
	return MSG1(
		CGRect, w, "convertRectToScreen:", CGRect,
		MSG2(CGRect, slot, "convertRect:toView:", CGRect, f, id, 0));
}

static BOOL
c_is_el(id s, SEL c)
{
	WSLOT(CS(s)->slot);
	id ch;
	return (void)c,
	       shown(slot) && VS(slot)->req &&
	               (ch = MID(slot, "accessibilityChildren")) &&
	               MSG1(size_t, ch, "indexOfObjectIdenticalTo:", id, s) !=
	                       (size_t)LONG_MAX &&
	               !CGRectIsEmpty(c_frame(s, 0));
}

static BOOL
c_allowed(id s, SEL c, SEL a)
{
	id r;
	return a == sel_registerName(A_INC) || a == sel_registerName(A_DEC) ?
	               (r = c_role(s, 0),
	                MSG1(BOOL, r, "isEqual:", id,
	                     NSAccessibilitySliderRole) ||
	                        MSG1(BOOL, r, "isEqual:", id,
	                             NSAccessibilityIncrementorRole)) :
	               MSUPER1(BOOL, s,
	                       objc_getClass("NSAccessibilityElement"), c, SEL,
	                       a);
}
static BOOL
c_act(id self, SEL cmd)
{
	struct ctrl_data *s = CS(self);
	WSLOT(s->slot);
	req_blk req;
	id arg = mak4_get(s->desc, "id"), r;
	const char *act = cmd == sel_registerName(A_INC) ? "increment" :
	                  cmd == sel_registerName(A_DEC) ? "decrement" :
	                                                   0;
	CFStringRef fmt;
	BOOL ok;
	if (!slot || !c_is_el(self, 0) || !c_enabled(self, 0) ||
	    !(req = VS(slot)->req))
		return NO;
	if (act) {
		r = c_role(self, 0);
		if ((!MSG1(BOOL, r, "isEqual:", id,
		           NSAccessibilitySliderRole) &&
		     !MSG1(BOOL, r, "isEqual:", id,
		           NSAccessibilityIncrementorRole)) ||
		    !(fmt = CFStringCreateWithFormat(0, 0, CFSTR("%@ %s"),
		                                     (void *)arg, act)))
			return NO;
		arg = mak4_ar((id)fmt);
	}
	return req = Block_copy(req), ok = req(arg), Block_release(req), ok;
}

static void
v_dealloc(id s, SEL c)
{
	mak4_assign_block(&VS(s)->press, 0), mak4_assign_block(&VS(s)->req, 0),
		mak4_assign(&VS(s)->raw, 0), mak4_assign(&VS(s)->ctrls, 0),
		MSUPER(void, s, objc_getClass("NSView"), c);
}

static void
v_set_blk(id s, SEL c, void *v)
{
	mak4_assign_block(c == sel_registerName("setTrayPress:") ?
	                          (void *)&VS(s)->press :
	                          (void *)&VS(s)->req,
	                  v);
}

static press_blk
v_press_g(id s, SEL c)
{
	return (void)c, VS(s)->press;
}

static req_blk
v_req_g(id s, SEL c)
{
	return (void)c, VS(s)->req;
}

static id
v_ctrls_g(id s, SEL c)
{
	return (void)c, VS(s)->raw;
}

static id
v_children(id s, SEL c)
{
	return (void)c,
	       shown(s) && VS(s)->req ? VS(s)->ctrls : MC("NSArray", "array");
}

static BOOL
v_is_el(id s, SEL c)
{
	return (void)c,
	       (VS(s)->press || (mak4_count(VS(s)->ctrls) && VS(s)->req)) &&
	               mak4_length(MID(s, "accessibilityLabel")) && shown(s);
}

static id
v_role(id s, SEL c)
{
	return (void)c, mak4_count(VS(s)->ctrls) ? NSAccessibilityGroupRole :
	                                           NSAccessibilityButtonRole;
}
static void
v_ctrls_s(id self, SEL cmd, id ctrls)
{
	static const struct mak4_method_desc cm[] = {
		M("dealloc", c_dealloc, 0),
		M("accessibilityParent", c_parent, "@@:"),
		M("accessibilityLabel", c_label, "@@:"),
		M("isAccessibilityEnabled", c_enabled, "B@:"),
		M("accessibilityRole", c_role, "@@:"),
		M("accessibilityValue", c_value, "@@:"),
		M("isAccessibilityElement", c_is_el, "B@:"),
		M("accessibilityFrame", c_frame,
		  "{CGRect={CGPoint=dd}{CGSize=dd}}@:"),
		M("accessibilityPerformPress", c_act, "B@:"),
		M("isAccessibilitySelectorAllowed:", c_allowed, 0),
		M(A_INC, c_act, "B@:"),
		M(A_DEC, c_act, "B@:")
	};
	struct view_data *s = VS(self);
	id next, d, el, old, did;
	size_t i, n, j, on;
	int made;
	if ((void)cmd,
	    s->raw == ctrls ||
	            (s->raw && MSG1(BOOL, s->raw, "isEqual:", id, ctrls)))
		return;
	mak4_assign_copy(&s->raw, ctrls);
	if (!ctrl_cls)
		ctrl_cls = mak4_define_class(
			"NSAccessibilityElement", "MAK4TrayControl",
			sizeof(struct ctrl_data), cm, 12, &ctrl_off);
	next = MC("NSMutableArray", "new");
	for (i = 0, n = mak4_count(ctrls), on = mak4_count(s->ctrls); i < n;
	     i++) {
		d = mak4_at(ctrls, i), did = mak4_get(d, "id"), el = 0;
		for (j = 0; j < on && !el; j++)
			if (MSG1(BOOL,
			         mak4_get(CS((old = mak4_at(s->ctrls, j)))
			                          ->desc,
			                  "id"),
			         "isEqual:", id, did))
				el = old;
		if ((made = !el && ctrl_cls))
			el = MID((id)ctrl_cls, "new");
		if (el)
			objc_storeWeak(&CS(el)->slot, self),
				mak4_assign_copy(&CS(el)->desc, d),
				mak4_add(next, el),
				made ? (CFRelease(el), 0) : 0;
	}
	mak4_assign(&s->ctrls, next), CFRelease(next);
}
static BOOL
v_press(id s, SEL c)
{
	struct view_data *d = VS(s);
	press_blk p;
	BOOL ok;
	if ((void)c, mak4_count(d->ctrls) || !v_is_el(s, 0) ||
	                     !MB(s, "isAccessibilityEnabled") || !d->press)
		return NO;
	return p = Block_copy(d->press), ok = p(), Block_release(p), ok;
}
static Class
init_view(void *stub, uintptr_t arg)
{
	static const struct mak4_method_desc m[] = {
		M("dealloc", v_dealloc, 0),
		M("trayPress", v_press_g, "@?@:"),
		M("setTrayPress:", v_set_blk, "v@:@?"),
		M("trayControlRequest", v_req_g, "@?@:"),
		M("setTrayControlRequest:", v_set_blk, "v@:@?"),
		M("trayControls", v_ctrls_g, "@@:"),
		M("setTrayControls:", v_ctrls_s, "v@:@"),
		M("accessibilityChildren", v_children, "@@:"),
		M("isAccessibilityElement", v_is_el, "B@:"),
		M("accessibilityRole", v_role, "@@:"),
		M("accessibilityPerformPress", v_press, "B@:")
	};
	(void)stub, (void)arg;
	if (!view_cls)
		view_cls = mak4_define_class(
			"NSView", "MAK4TrayAccessibleView",
			sizeof(struct view_data), m, 11, &view_off);
	return view_cls;
}

Class
mak4_tray_accessible_view_class(void)
{
	return init_view(0, 0);
}
MAK4_CLASS_STUB(mak4_tray_accessible_view_stub, "MAK4TrayAccessibleView",
                init_view);
