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
        id slot __attribute__((cleanup(mkd_releasing))) = \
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
	       MB(w, "isOnActiveSpace") && !CGRectIsEmpty(mkd_bounds(v));
}
static int
nums(id v, size_t n)
{
	size_t i;
	if (!mkd_kind(v, "NSArray") || mkd_count(v) != n)
		return 0;
	for (i = 0; i < n; i++)
		if (!mkd_kind(mkd_at(v, i), "NSNumber") ||
		    !isfinite(mkd_double(mkd_at(v, i))))
			return 0;
	return 1;
}

id
mkd_tray_accessibility_command(long it, id c)
{
	CFStringRef s =
		CFStringCreateWithFormat(0, 0, CFSTR("%ld %@"), it, (void *)c);
	return s ? mkd_ar((id)s) : 0;
}
void
mkd_tray_accessibility_metadata(id view, id meta)
{
	id l = mkd_get(meta, "axLabel"), e = mkd_get(meta, "axEnabled"),
	   cs = mkd_get(meta, "axControls"), cur, acc, ids, c, cid;
	size_t i, n;
	MV1(view, "setAccessibilityLabel:", id,
	    mkd_kind(l, "NSString") ? l : 0);
	MV1(view, "setAccessibilityEnabled:", BOOL,
	    mkd_kind(e, "NSNumber") && mkd_flag(e));
	if ((cur = MID(view, "trayControls")) &&
	    MSG1(BOOL, cur, "isEqual:", id, cs))
		return;
	if (!mkd_kind(cs, "NSArray") || !(n = mkd_count(cs)) || n > 256) {
		MV1(view, "setTrayControls:", id, MC("NSArray", "array"));
		return;
	}
	for (acc = MC("NSMutableArray", "new"),
	    ids = MC("NSMutableSet", "new"), i = 0;
	     i < n; i++) {
		c = mkd_at(cs, i);
		if (!mkd_kind(c, "NSDictionary") ||
		    !mkd_kind((((cid = mkd_get(c, "id")))), "NSString") ||
		    !mkd_length(cid) || mkd_length(cid) > 32 ||
		    mkd_has(ids, cid) ||
		    !mkd_kind(mkd_get(c, "label"), "NSString") ||
		    !mkd_kind(mkd_get(c, "enabled"), "NSNumber") ||
		    !nums(mkd_get(c, "frame"), 4) ||
		    !nums(mkd_get(c, "size"), 2)) {
			MV(acc, "removeAllObjects");
			break;
		}
		mkd_add(ids, cid);
		mkd_add(acc, c);
	}
	MV1(view, "setTrayControls:", id, acc);
	CFRelease(acc);
	CFRelease(ids);
}

static void
c_dealloc(id s, SEL c)
{
	objc_destroyWeak(&CS(s)->slot);
	mkd_assign(&CS(s)->desc, 0);
	MSUPER(void, s, objc_getClass("NSAccessibilityElement"), c);
}

static id
c_parent(id s, SEL c)
{
	(void)c;
	return mkd_ar(objc_loadWeakRetained(&CS(s)->slot));
}

static id
c_label(id s, SEL c)
{
	(void)c;
	return mkd_get(CS(s)->desc, "label");
}

static id
c_role(id s, SEL c)
{
	id r = mkd_get(CS(s)->desc, "role");
	return (void)c,
	       mkd_kind(r, "NSString") ? r : NSAccessibilityButtonRole;
}

static id
c_value(id s, SEL c)
{
	id v = mkd_get(CS(s)->desc, "value");
	return (void)c,
	       mkd_kind(v, "NSString") || mkd_kind(v, "NSNumber") ? v : 0;
}

static BOOL
c_enabled(id s, SEL c)
{
	WSLOT(CS(s)->slot);
	(void)c;
	return slot && MB(slot, "isAccessibilityEnabled") &&
	       mkd_flag(mkd_get(CS(s)->desc, "enabled"));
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
	r = mkd_get(s->desc, "frame");
	sz = mkd_get(s->desc, "size");
	b = mkd_bounds(slot);
	f = CGRectIntersection(
		CGRectMake(
			mkd_double(mkd_at(r, 0)) +
				(b.size.width - mkd_double(mkd_at(sz, 0))) /
					2,
			mkd_double(mkd_at(r, 1)) +
				(b.size.height - mkd_double(mkd_at(sz, 1))) /
					2,
			mkd_double(mkd_at(r, 2)),
			mkd_double(mkd_at(r, 3))),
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
	(void)c;
	return shown(slot) && VS(slot)->req &&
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
	id arg = mkd_get(s->desc, "id"), r;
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
		arg = mkd_ar((id)fmt);
	}
	req = Block_copy(req);
	ok = req(arg);
	Block_release(req);
	return ok;
}

static void
v_dealloc(id s, SEL c)
{
	mkd_assign_block(&VS(s)->press, 0);
	mkd_assign_block(&VS(s)->req, 0);
	mkd_assign(&VS(s)->raw, 0);
	mkd_assign(&VS(s)->ctrls, 0);
	MSUPER(void, s, objc_getClass("NSView"), c);
}

static void
v_set_blk(id s, SEL c, void *v)
{
	mkd_assign_block(c == sel_registerName("setTrayPress:") ?
	                          (void *)&VS(s)->press :
	                          (void *)&VS(s)->req,
	                  v);
}

static press_blk
v_press_g(id s, SEL c)
{
	(void)c;
	return VS(s)->press;
}

static req_blk
v_req_g(id s, SEL c)
{
	(void)c;
	return VS(s)->req;
}

static id
v_ctrls_g(id s, SEL c)
{
	(void)c;
	return VS(s)->raw;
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
	(void)c;
	return (VS(s)->press || (mkd_count(VS(s)->ctrls) && VS(s)->req)) &&
	       mkd_length(MID(s, "accessibilityLabel")) && shown(s);
}

static id
v_role(id s, SEL c)
{
	return (void)c, mkd_count(VS(s)->ctrls) ? NSAccessibilityGroupRole :
	                                           NSAccessibilityButtonRole;
}
static void
v_ctrls_s(id self, SEL cmd, id ctrls)
{
	static const struct mkd_method_desc cm[] = {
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
	mkd_assign_copy(&s->raw, ctrls);
	if (!ctrl_cls)
		ctrl_cls = mkd_define_class(
			"NSAccessibilityElement", "MKDTrayControl",
			sizeof(struct ctrl_data), cm, 12, &ctrl_off);
	next = MC("NSMutableArray", "new");
	for (i = 0, n = mkd_count(ctrls), on = mkd_count(s->ctrls); i < n;
	     i++) {
		d = mkd_at(ctrls, i);
		did = mkd_get(d, "id");
		el = 0;
		for (j = 0; j < on && !el; j++)
			if (MSG1(BOOL,
			         mkd_get(CS((old = mkd_at(s->ctrls, j)))
			                          ->desc,
			                  "id"),
			         "isEqual:", id, did))
				el = old;
		if ((made = !el && ctrl_cls))
			el = MID((id)ctrl_cls, "new");
		if (el)
			objc_storeWeak(&CS(el)->slot, self),
				mkd_assign_copy(&CS(el)->desc, d),
				mkd_add(next, el),
				made ? (CFRelease(el), 0) : 0;
	}
	mkd_assign(&s->ctrls, next);
	CFRelease(next);
}
static BOOL
v_press(id s, SEL c)
{
	struct view_data *d = VS(s);
	press_blk p;
	BOOL ok;
	if ((void)c, mkd_count(d->ctrls) || !v_is_el(s, 0) ||
	                     !MB(s, "isAccessibilityEnabled") || !d->press)
		return NO;
	p = Block_copy(d->press);
	ok = p();
	Block_release(p);
	return ok;
}
static Class
init_view(void *stub, uintptr_t arg)
{
	static const struct mkd_method_desc m[] = {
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
		view_cls = mkd_define_class(
			"NSView", "MKDTrayAccessibleView",
			sizeof(struct view_data), m, 11, &view_off);
	return view_cls;
}

Class
mkd_tray_accessible_view_class(void)
{
	return init_view(0, 0);
}
MKD_CLASS_STUB(mkd_tray_accessible_view_stub, "MKDTrayAccessibleView",
                init_view);
