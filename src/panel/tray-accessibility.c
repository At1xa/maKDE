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

static inline struct ctrl_data *
ctrl_data(id self)
{
	return mkd_class_data(self, ctrl_off);
}

static inline struct view_data *
view_data(id self)
{
	return mkd_class_data(self, view_off);
}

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
	for (i = 0; i < n; i++) {
		if (!mkd_kind(mkd_at(v, i), "NSNumber") ||
		    !isfinite(mkd_double(mkd_at(v, i))))
			return 0;
	}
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
	acc = MC("NSMutableArray", "new");
	ids = MC("NSMutableSet", "new");
	for (i = 0; i < n; i++) {
		c = mkd_at(cs, i);
		cid = mkd_kind(c, "NSDictionary") ? mkd_get(c, "id") : 0;
		if (!mkd_kind(cid, "NSString") || !mkd_length(cid) ||
		    mkd_length(cid) > 32 || mkd_has(ids, cid) ||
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
	objc_destroyWeak(&ctrl_data(s)->slot);
	mkd_assign(&ctrl_data(s)->desc, 0);
	MSUPER(void, s, objc_getClass("NSAccessibilityElement"), c);
}

static id
c_parent(id s, SEL c)
{
	(void)c;
	return mkd_ar(objc_loadWeakRetained(&ctrl_data(s)->slot));
}

static id
c_label(id s, SEL c)
{
	(void)c;
	return mkd_get(ctrl_data(s)->desc, "label");
}

static id
c_role(id s, SEL c)
{
	id r = mkd_get(ctrl_data(s)->desc, "role");

	(void)c;
	return mkd_kind(r, "NSString") ? r : NSAccessibilityButtonRole;
}

static id
c_value(id s, SEL c)
{
	id v = mkd_get(ctrl_data(s)->desc, "value");

	(void)c;
	return mkd_kind(v, "NSString") || mkd_kind(v, "NSNumber") ? v : 0;
}

static BOOL
c_enabled(id s, SEL c)
{
	id slot __attribute__((cleanup(mkd_releasing))) =
		objc_loadWeakRetained(&ctrl_data(s)->slot);

	(void)c;
	return slot && MB(slot, "isAccessibilityEnabled") &&
	       mkd_flag(mkd_get(ctrl_data(s)->desc, "enabled"));
}

static CGRect
c_frame(id self, SEL cmd)
{
	struct ctrl_data *s = ctrl_data(self);
	id slot __attribute__((cleanup(mkd_releasing))) =
		objc_loadWeakRetained(&s->slot);
	id r, sz, w;
	CGRect b, f;

	(void)cmd;
	if (!slot)
		return CGRectZero;
	r = mkd_get(s->desc, "frame");
	sz = mkd_get(s->desc, "size");
	b = mkd_bounds(slot);
	f = CGRectIntersection(
		CGRectMake(
			mkd_double(mkd_at(r, 0)) +
				(b.size.width - mkd_double(mkd_at(sz, 0))) / 2,
			mkd_double(mkd_at(r, 1)) +
				(b.size.height - mkd_double(mkd_at(sz, 1))) /
					2,
			mkd_double(mkd_at(r, 2)), mkd_double(mkd_at(r, 3))),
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
	id slot __attribute__((cleanup(mkd_releasing))) =
		objc_loadWeakRetained(&ctrl_data(s)->slot);
	id ch;

	(void)c;
	return shown(slot) && view_data(slot)->req &&
	       (ch = MID(slot, "accessibilityChildren")) &&
	       MSG1(size_t, ch, "indexOfObjectIdenticalTo:", id, s) !=
	               (size_t)LONG_MAX &&
	       !CGRectIsEmpty(c_frame(s, 0));
}

static BOOL
role_supports_step(id role)
{
	return MSG1(BOOL, role, "isEqual:", id, NSAccessibilitySliderRole) ||
	       MSG1(BOOL, role, "isEqual:", id,
	            NSAccessibilityIncrementorRole);
}

static BOOL
c_allowed(id s, SEL c, SEL a)
{
	if (a == MKD_SEL("accessibilityPerformIncrement") ||
	    a == MKD_SEL("accessibilityPerformDecrement"))
		return role_supports_step(c_role(s, 0));
	return MSUPER1(BOOL, s, objc_getClass("NSAccessibilityElement"), c,
	               SEL, a);
}

static BOOL
c_act(id self, SEL cmd)
{
	struct ctrl_data *s = ctrl_data(self);
	id slot __attribute__((cleanup(mkd_releasing))) =
		objc_loadWeakRetained(&s->slot);
	req_blk req;
	id arg = mkd_get(s->desc, "id");
	const char *act = 0;
	CFStringRef fmt;
	BOOL ok;

	if (cmd == MKD_SEL("accessibilityPerformIncrement"))
		act = "increment";
	else if (cmd == MKD_SEL("accessibilityPerformDecrement"))
		act = "decrement";
	if (!slot || !c_is_el(self, 0) || !c_enabled(self, 0) ||
	    !(req = view_data(slot)->req))
		return NO;
	if (act) {
		if (!role_supports_step(c_role(self, 0)))
			return NO;
		fmt = CFStringCreateWithFormat(0, 0, CFSTR("%@ %s"),
		                               (void *)arg, act);
		if (!fmt)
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
	struct view_data *d = view_data(s);

	mkd_assign_block(&d->press, 0);
	mkd_assign_block(&d->req, 0);
	mkd_assign(&d->raw, 0);
	mkd_assign(&d->ctrls, 0);
	MSUPER(void, s, objc_getClass("NSView"), c);
}

static void
v_set_blk(id s, SEL c, void *v)
{
	struct view_data *d = view_data(s);

	if (c == MKD_SEL("setTrayPress:"))
		mkd_assign_block((void *)&d->press, v);
	else
		mkd_assign_block((void *)&d->req, v);
}

static press_blk
v_press_g(id s, SEL c)
{
	(void)c;
	return view_data(s)->press;
}

static req_blk
v_req_g(id s, SEL c)
{
	(void)c;
	return view_data(s)->req;
}

static id
v_ctrls_g(id s, SEL c)
{
	(void)c;
	return view_data(s)->raw;
}

static id
v_children(id s, SEL c)
{
	struct view_data *d = view_data(s);

	(void)c;
	return shown(s) && d->req ? d->ctrls : MC("NSArray", "array");
}

static BOOL
v_is_el(id s, SEL c)
{
	struct view_data *d = view_data(s);

	(void)c;
	return (d->press || (mkd_count(d->ctrls) && d->req)) &&
	       mkd_length(MID(s, "accessibilityLabel")) && shown(s);
}

static id
v_role(id s, SEL c)
{
	(void)c;
	return mkd_count(view_data(s)->ctrls) ? NSAccessibilityGroupRole :
	                                        NSAccessibilityButtonRole;
}

static void
v_ctrls_s(id self, SEL cmd, id ctrls)
{
	static const struct mkd_method_desc cm[] = {
		{ "dealloc", (IMP)c_dealloc, 0 },
		{ "accessibilityParent", (IMP)c_parent, "@@:" },
		{ "accessibilityLabel", (IMP)c_label, "@@:" },
		{ "isAccessibilityEnabled", (IMP)c_enabled, "B@:" },
		{ "accessibilityRole", (IMP)c_role, "@@:" },
		{ "accessibilityValue", (IMP)c_value, "@@:" },
		{ "isAccessibilityElement", (IMP)c_is_el, "B@:" },
		{ "accessibilityFrame", (IMP)c_frame,
		  "{CGRect={CGPoint=dd}{CGSize=dd}}@:" },
		{ "accessibilityPerformPress", (IMP)c_act, "B@:" },
		{ "isAccessibilitySelectorAllowed:", (IMP)c_allowed, 0 },
		{ "accessibilityPerformIncrement", (IMP)c_act, "B@:" },
		{ "accessibilityPerformDecrement", (IMP)c_act, "B@:" }
	};
	struct view_data *s = view_data(self);
	id next, d, el, old, did;
	size_t i, n, j, on;
	int made;

	(void)cmd;
	if (s->raw == ctrls ||
	    (s->raw && MSG1(BOOL, s->raw, "isEqual:", id, ctrls)))
		return;
	mkd_assign_copy(&s->raw, ctrls);
	if (!ctrl_cls)
		ctrl_cls = mkd_define_class(
			"NSAccessibilityElement", "MKDTrayControl",
			sizeof(struct ctrl_data), cm, sizeof(cm) / sizeof(*cm),
			&ctrl_off);
	next = MC("NSMutableArray", "new");
	n = mkd_count(ctrls);
	on = mkd_count(s->ctrls);
	for (i = 0; i < n; i++) {
		d = mkd_at(ctrls, i);
		did = mkd_get(d, "id");
		el = 0;
		for (j = 0; j < on && !el; j++) {
			old = mkd_at(s->ctrls, j);
			if (MSG1(BOOL, mkd_get(ctrl_data(old)->desc, "id"),
			         "isEqual:", id, did))
				el = old;
		}
		made = !el && ctrl_cls;
		if (made)
			el = MID((id)ctrl_cls, "new");
		if (el) {
			objc_storeWeak(&ctrl_data(el)->slot, self);
			mkd_assign_copy(&ctrl_data(el)->desc, d);
			mkd_add(next, el);
			if (made)
				CFRelease(el);
		}
	}
	mkd_assign(&s->ctrls, next);
	CFRelease(next);
}

static BOOL
v_press(id s, SEL c)
{
	struct view_data *d = view_data(s);
	press_blk p;
	BOOL ok;

	(void)c;
	if (mkd_count(d->ctrls) || !v_is_el(s, 0) ||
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
		{ "dealloc", (IMP)v_dealloc, 0 },
		{ "trayPress", (IMP)v_press_g, "@?@:" },
		{ "setTrayPress:", (IMP)v_set_blk, "v@:@?" },
		{ "trayControlRequest", (IMP)v_req_g, "@?@:" },
		{ "setTrayControlRequest:", (IMP)v_set_blk, "v@:@?" },
		{ "trayControls", (IMP)v_ctrls_g, "@@:" },
		{ "setTrayControls:", (IMP)v_ctrls_s, "v@:@" },
		{ "accessibilityChildren", (IMP)v_children, "@@:" },
		{ "isAccessibilityElement", (IMP)v_is_el, "B@:" },
		{ "accessibilityRole", (IMP)v_role, "@@:" },
		{ "accessibilityPerformPress", (IMP)v_press, "B@:" }
	};

	(void)stub;
	(void)arg;
	if (!view_cls)
		view_cls = mkd_define_class("NSView", "MKDTrayAccessibleView",
		                            sizeof(struct view_data), m,
		                            sizeof(m) / sizeof(*m), &view_off);
	return view_cls;
}

Class
mkd_tray_accessible_view_class(void)
{
	return init_view(0, 0);
}

MKD_CLASS_STUB(mkd_tray_accessible_view_stub, "MKDTrayAccessibleView",
               init_view);
