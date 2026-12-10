#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <stdlib.h>
#include <string.h>
#include "../inject/calls.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "menu-model.h"
#include "native-events.h"
#include "panel-geometry.h"
#include "popup-hold.h"
#include "popup-menu.h"
#include "weak-ivar.h"
#define SET(f, v) mak4_assign((id *)&(f), (v))
#define WK(p) mak4_ar(objc_loadWeakRetained(p))
#define CNT mak4_count
#define AT mak4_at
#define MMC mak4_menu_model_count
#define MME mak4_menu_model_entry
#define OC objc_getClass
#define SL sel_registerName
#define VD(v) mak4_menu_view_data(v)
#define AXI(e) ((long *)((char *)(e) + aio))
#define AXO(e) ((id)mak4_weak_ivar_load((e), avo))
#define VE(v, i) ((v) && (i) >= 0 ? MME(VD(v)->entries, (size_t)(i)) : 0)
#define VAL(v, i) ((v) && VD(v)->attached && VE((v), (i)) != 0)
#define EN(e) ((e) && MB((e)->item, "isEnabled"))
#define UNQ() (gen++, objc_storeWeak(&qd, 0))
#define IVO(t, n) ivar_getOffset(class_getInstanceVariable((t), (n)))
#define CP CGRectContainsPoint
#define SC mak4_menu_session_cancel
#define S_ mak4_menu_session
#define AXB(e, v, i)                                         \
        (mak4_weak_ivar_store((e), avo, (v)), *AXI(e) = (i), \
         (!(v) || (i) < 0) && WK(&qd) == (e) ? (void)UNQ() : (void)0)
typedef id (*FEv)(id, SEL, size_t, CGPoint, size_t, double, long, id, short,
                  long, long);
typedef void (*FObs)(struct objc_super *, SEL, id, id, id, void *);
extern id NSApp, NSAccessibilityGroupRole, NSAccessibilityMenuBarItemRole,
	NSAccessibilityLayoutChangedNotification, NSMallocException;
void NSAccessibilityPostNotification(id el, id n);
ptrdiff_t mak4_menu_model_offset, mak4_menu_view_offset;
struct Mak4MenuSession mak4_menu_session = {
	.index = -1, .pending = -1, .closedIndex = -1, .closedAt = -1
};
void (*mak4_menu_input_read)(struct Mak4MenuInput *s);
static Class mc, vc, ic;
static ptrdiff_t avo, aio;
static size_t ml, vl, al, gen;
static id qd;
static char mkey;
static Class
reg(const char *sup, const char *px, const void *idp, const char *nm,
    const IMP *im, const char *const *en, size_t n, size_t dz, const char *de,
    ptrdiff_t *dof)
{
	static const uint8_t wk[] = { 1, 0 };
	Class t = mak4_class_allocate(OC(sup), px, idp);
	const char *p = nm;
	size_t i;
	if (!t)
		return Nil;
	if (dz ? !mak4_class_ivar(t, "data", dz, de) :
	         !mak4_class_ivar(t, "view", sizeof(id), "@") ||
	                    !mak4_class_ivar(t, "index", sizeof(long), "q"))
		return objc_disposeClassPair(t), Nil;
	for (!dz ? class_setWeakIvarLayout(t, wk) : (void)0, i = 0; i < n;
	     i++, p += strlen(p) + 1)
		if (!mak4_class_method(t, p, im[i], en ? en[i] : 0))
			return objc_disposeClassPair(t), Nil;
	objc_registerClassPair(t);
	return dz ? (void)(*dof = IVO(t, "data")) :
	            (void)(avo = IVO(t, "view"), aio = IVO(t, "index")),
	       t;
}
static void
obj_void(id o, SEL s)
{
	Class c = object_getClass(o);
	size_t i, n;
	if (c == mc) {
		struct Mak4MenuModel *d =
			(void *)((char *)o + mak4_menu_model_offset);
		for (i = 0; i < d->count; i++)
			mak4_rel(d->entries[i].item),
				mak4_rel(d->entries[i].source),
				mak4_rel(d->entries[i].title);
		free(d->entries), MSUPER(void, o, OC("NSObject"), s), ml--;
	} else if (c == ic) {
		mak4_weak_ivar_store(o, avo, 0),
			MSUPER(void, o, OC("NSAccessibilityElement"), s), al--;
	} else {
		struct Mak4MenuView *d = VD(o);
		if (d->attached)
			MSG3(void, NSApp,
			     "removeObserver:forKeyPath:context:", id, o, id,
			     STR("mainMenu"), void *, &mkey),
				d->attached = NO, d->calls->observer(-1);
		for (i = 0, n = CNT(d->elements); i < n; i++)
			AXB(AT(d->elements, i), 0, -1);
		SET(d->elements, 0), SET(d->entries, 0);
		s == SL("dealloc") ? (MSUPER(void, o, OC("NSView"), s), vl--) :
				     0;
	}
}
id
mak4_menu_model_create(id items, id (*src)(OBJ(NSMenuItem), int), id fn,
                       double st, double h)
{
	const IMP im[1] = { (IMP)obj_void };
	const void *pl, *tx, *ln;
	id m, it, ti, at;
	struct Mak4MenuModel *s;
	struct Mak4MenuEntry *e;
	size_t i, n = CNT(items);
	if (!mc)
		mc = reg("NSObject", "MAK4MenuModel_", &mc, "dealloc\0", im, 0,
		         1, sizeof(*s), "{Mak4MenuModel=^vQ}",
		         &mak4_menu_model_offset);
	if (!mc || !(m = MID((id)mc, "alloc")) ||
	    (ml++, !(m = MID(m, "init"))))
		return 0;
	MID(m, "autorelease"),
		s = (void *)((char *)m + mak4_menu_model_offset);
	if (n && !(s->entries = calloc(n, sizeof(*e))))
		return 0;
	at = fn ? MSG2(id, CLS("NSDictionary"),
	               "dictionaryWithObject:forKey:", id, fn, id,
	               (id)kCTFontAttributeName) :
	          MC("NSDictionary", "dictionary");
	for (i = 0; i < n; i++) {
		if (MB((it = AT(items, i)), "isHidden"))
			continue;
		ti = src(it, !s->count), e = &s->entries[s->count++];
		pl = mak4_kind(ti, "NSAttributedString") ? MID(ti, "string") :
		                                           ti;
		pl = pl ? pl : CFSTR(""), e->item = (id)CFRetain(it);
		e->source = ti ? (id)CFRetain(ti) : 0;
		e->title = (id)CFStringCreateCopy(0, pl);
		tx = CFAttributedStringCreate(0, pl, (CFDictionaryRef)at);
		ln = tx ? CTLineCreateWithAttributedString(tx) : 0;
		if (mak4_rel((id)tx), !ln)
			return 0;
		e->rect = CGRectMake(
			st, 0,
			ceil(CTLineGetTypographicBounds(ln, 0, 0, 0)) + 12, h);
		CFRelease(ln), st += e->rect.size.width;
	}
	return m;
}
static id
ax_id(id el, SEL s)
{
	const struct Mak4MenuEntry *e;
	return s == SL("accessibilityChildren") ?
	               (VD(el)->elements ? VD(el)->elements :
	                                   MC("NSArray", "array")) :
	       s == SL("accessibilityRole") ? NSAccessibilityMenuBarItemRole :
	       s == SL("accessibilityParent") ? AXO(el) :
	       (e = VE(AXO(el), *AXI(el)))    ? e->title :
	                                        0;
}
static BOOL
ax_bool(id el, SEL s)
{
	id v = AXO(el);
	long i = *AXI(el);
	size_t tok;
	if (s == SL("isAccessibilityElement") ||
	    s == SL("isAccessibilityEnabled"))
		return s == SL("isAccessibilityElement") || EN(VE(v, i));
	if (s == SL("isAccessibilitySelected"))
		return v && i >= 0 && VD(v)->calls->selected(v, i);
	if (s == SL("accessibilityPerformCancel"))
		return WK(&qd) == el ?
		               (UNQ(), YES) :
		               v && i >= 0 && VD(v)->calls->cancel(v, i);
	if (!EN(VE(v, i)))
		return NO;
	tok = ++gen, objc_storeWeak(&qd, el),
	dispatch_group_enter(mak4_calls());
	mak4_menu_defer(^{
	  id c, cv;
	  long ci;
	  if (tok == gen && (c = objc_loadWeakRetained(&qd)))
		  objc_storeWeak(&qd, 0),
			  cv = AXO(c), ci = *AXI(c),
			  EN(VE(cv, ci)) ? VD(cv)->calls->open(cv, ci) :
					   (void)0,
			  CFRelease(c);
	  dispatch_group_leave(mak4_calls());
	});
	return YES;
}
static CGRect
ax_frame(id el, SEL s)
{
	id v = AXO(el);
	const struct Mak4MenuEntry *e = VE(v, *AXI(el));
	CGRect f;
	return (void)s, !e || mak4_empty_rect((f = VD(v)->calls->slot(v))) ?
	                        CGRectZero :
	                        CGRectOffset(e->rect, f.origin.x, f.origin.y);
}
static void
v_obs(id v, SEL s, id k, id o, id ch, void *ctx)
{
	struct objc_super sup = { v, OC("NSView") };
	ctx == &mkey ? VD(v)->calls->changed() :
		       ((FObs)objc_msgSendSuper)(&sup, s, k, o, ch, ctx);
}
static void
v_adopt(id v, SEL sel, id m)
{
	static const char axn[] =
		"isAccessibilityElement\0accessibilityRole\0"
		"accessibilityParent\0accessibilityLabel\0accessibilityTitle\0"
		"isAccessibilityEnabled\0isAccessibilitySelected\0"
		"accessibilityFrame\0accessibilityPerformPress\0"
		"accessibilityPerformCancel\0dealloc\0";
	const IMP axi[11] = { (IMP)ax_bool, (IMP)ax_id,    (IMP)ax_id,
	                      (IMP)ax_id,   (IMP)ax_id,    (IMP)ax_bool,
	                      (IMP)ax_bool, (IMP)ax_frame, (IMP)ax_bool,
	                      (IMP)ax_bool, (IMP)obj_void };
	struct Mak4MenuView *d = VD(v);
	id p = d->entries, els = d->elements, up, el;
	size_t n = MMC(m), bc = MMC(p), i, j, cnt = CNT(els);
	int same, chg;
	if ((void)sel, !d->attached || p == m)
		return;
	for (same = p && bc == n, chg = !same, i = 0; same && i < n; i++)
		same = MME(p, i)->item == MME(m, i)->item,
		chg |= !same || !mak4_eq(MME(p, i)->title, MME(m, i)->title);
	if (same)
		goto fin;
	for (up = mak4_arr(), cnt = cnt < bc ? cnt : bc, i = 0; i < n; i++) {
		for (el = 0, j = 0; !el && j < cnt; j++)
			el = MME(p, j)->item == MME(m, i)->item ? AT(els, j) :
			                                          0;
		if (!el) {
			ic = ic ? ic :
			          reg("NSAccessibilityElement", "MAK4MenuAX_",
			              &ic, axn, axi, 0, 11, 0, 0, 0);
			if (!ic || !(el = MID((id)ic, "alloc")) ||
			    (al++, !(el = MID(el, "init"))))
				mak4_raise(NSMallocException,
				           "Cannot create menu accessibility "
				           "items");
			el = MID(el, "autorelease");
		}
		AXB(el, v, (long)i), mak4_add(up, el);
	}
	for (j = 0; j < cnt; j++) {
		for (i = 0; i < n && MME(m, i)->item != MME(p, j)->item; i++)
			;
		i == n ? AXB(AT(els, j), v, -1) : (void)0;
	}
	SET(d->elements, up);
fin:
	SET(d->entries, m);
	chg ? NSAccessibilityPostNotification(
		      v, NSAccessibilityLayoutChangedNotification) :
	      (void)0;
}
static id
v_hit(id v, SEL sel, CGPoint pt)
{
	struct Mak4MenuView *d = VD(v);
	CGRect f;
	CGPoint lc;
	size_t i, n;
	if ((void)sel,
	    !d->attached || mak4_empty_rect((f = d->calls->slot(v))))
		return v;
	lc = CGPointMake(pt.x - f.origin.x, pt.y - f.origin.y);
	for (i = 0, n = MMC(d->entries); i < n; i++)
		if (CP(MME(d->entries, i)->rect, lc))
			return i < CNT(d->elements) ? AT(d->elements, i) : v;
	return v;
}
static void
v_open(id v, SEL s, long i)
{
	(void)s, VAL(v, i) ? VD(v)->calls->open(v, i) : (void)0;
}
id
mak4_menu_view_create(CGRect f, const struct Mak4MenuViewCalls *c)
{
	static const char vn[] =
		"dealloc\0observeValueForKeyPath:ofObject:change:context:\0"
		"detach\0adopt:\0openIndex:\0accessibilityChildren\0"
		"accessibilityHitTest:\0";
	static const char *const ve[7] = {
		0, 0, "v16@0:8", "v24@0:8@16", "v24@0:8q16", 0, 0
	};
	const IMP vi[7] = { (IMP)obj_void, (IMP)v_obs,  (IMP)obj_void,
	                    (IMP)v_adopt,  (IMP)v_open, (IMP)ax_id,
	                    (IMP)v_hit };
	id v;
	struct Mak4MenuView *d;
	if (!vc)
		vc = reg("NSView", "MAK4MenuView_", &vc, vn, vi, ve, 7,
		         sizeof(*d),
		         "{Mak4MenuView=@@{CGRect={CGPoint=dd}{CGSize=dd}}IC^"
		         "v}",
		         &mak4_menu_view_offset);
	if (!vc || !(v = MID((id)vc, "alloc")) ||
	    (vl++, !(v = MSG1(id, v, "initWithFrame:", CGRect, f))))
		return 0;
	d = VD(v), d->calls = c, d->attached = YES;
	MV1(v, "setAccessibilityRole:", id, NSAccessibilityGroupRole);
	MV1(v, "setAccessibilityLabel:", id, STR("mak4 application menus"));
	MSG4(void, NSApp, "addObserver:forKeyPath:options:context:", id, v, id,
	     STR("mainMenu"), size_t, 0, void *, &mkey);
	return c->observer(1), MID(v, "autorelease");
}
int
mak4_menu_model_clear(void)
{
	Class *cs[3] = { &vc, &ic, &mc };
	int i;
	if (ml || vl || al)
		return 0;
	for (i = 0; i < 3; i++)
		*cs[i] ? (objc_disposeClassPair(*cs[i]), *cs[i] = Nil) : 0;
	return UNQ(),
	       mak4_menu_model_offset = mak4_menu_view_offset = avo = aio = 0,
	       1;
}
void
mak4_menu_session_cancel(int w)
{
	static const char es[] =
		"otherEventWithType:location:modifierFlags:timestamp:"
		"windowNumber:context:subtype:data1:data2:";
	id ev;
	w ? (SET(S_.pendingView, 0), S_.pending = -1) : 0;
	if (!S_.menu || (S_.calls->cancel(S_.menu), S_.woken))
		return;
	ev = ((FEv)objc_msgSend)(CLS("NSEvent"), SL(es), 15, CGPointZero, 0, 0,
	                         0, 0, 0x4d35, (long)&S_, 0);
	S_.woken = 1, MV2(NSApp, "postEvent:atStart:", id, ev, BOOL, NO);
}
void
mak4_menu_session_present(id p, id s, id m)
{
	SET(S_.popup, p), SET(S_.sourceMenu, s), SET(S_.menu, m);
	!m ? SET(S_.tracker, 0) : (void)0;
}
void
mak4_menu_session_track(id t)
{
	SET(S_.tracker, t);
}
struct Op {
	id v;
	long i;
	int ok;
};
static void
fin(struct Op *o)
{
	static const char ns[] =
		"nextEventMatchingMask:untilDate:inMode:dequeue:";
	id oth, ev;
	size_t i;
	objc_storeWeak((id *)&S_.closedView, o->v),
		S_.closedIndex = o->i, S_.closedAt = mak4_uptime();
	if (S_.woken) {
		for (S_.woken = 0, oth = mak4_arr();
		     (ev = MSG4(id, NSApp, ns, unsigned long long,
		                (1ULL << 15), id, 0, id,
		                (id)kCFRunLoopDefaultMode, BOOL, YES));)
			if (MSG(short, ev, "subtype") != 0x4d35 ||
			    ML(ev, "data1") != (long)&S_)
				mak4_add(oth, ev);
		for (i = CNT(oth); i > 0; i--)
			MV2(NSApp, "postEvent:atStart:", id, AT(oth, i - 1),
			    BOOL, YES);
	}
	mak4_menu_session_present(0, 0, 0), SET(S_.view, 0), S_.index = -1;
	!o->ok ? (SET(S_.pendingView, 0), S_.pending = -1) : 0;
	!VAL(S_.pendingView, S_.pending) ?
		(mak4_popup_hold_end(1), S_.calls->publish()) :
		(void)0;
	CFRelease(o->v);
}
static void
trk1(id v, long i, const struct Mak4MenuSessionCalls *c)
{
	struct Op o __attribute__((cleanup(fin))) = { (id)CFRetain(v), i, 0 };
	c->publish(), c->track(v, i), o.ok = 1;
}
void
mak4_menu_session_open(id v, long i, const struct Mak4MenuSessionCalls *c)
{
	id nx, cur __attribute__((cleanup(mak4_releasing))) = 0;
	if (!VAL(v, i))
		return;
	if (S_.view)
		return S_.view != v || S_.index != i ?
		               (SET(S_.pendingView, v), S_.pending = i,
		                mak4_popup_hold_begin(OC("NSPopupMenuWindow")),
		                SC(0)) :
		               (void)0;
	for (S_.calls = c, cur = (id)CFRetain(v); VAL(cur, i);)
		SET(S_.view, cur),
			S_.index = i, SET(S_.pendingView, 0), S_.pending = -1,
			S_.openedAt = mak4_uptime(), trk1(cur, i, c),
			nx = S_.pendingView, S_.pendingView = 0,
			i = S_.pending, S_.pending = -1, CFRelease(cur),
			cur = nx;
	SET(S_.pendingView, 0), S_.pending = -1, mak4_popup_hold_end(1);
}
int
mak4_menu_session_selected(id v, long i)
{
	return v && S_.view == v && S_.index == i;
}
int
mak4_menu_session_closed(id v, long i, double ts)
{
	return !S_.view && v && WK((id *)&S_.closedView) == v &&
	       S_.closedIndex == i && ts <= S_.closedAt;
}
static int
owns(id tr)
{
	Ivar rt;
	id im;
	if (!S_.view || !S_.menu || !tr)
		return 0;
	if (tr == S_.tracker)
		return 1;
	rt = class_getInstanceVariable(object_getClass(tr), "_rootMenu");
	return (rt && ivar_getTypeEncoding(rt)[0] == '@' &&
	        object_getIvar(tr, rt) == S_.menu) ||
	       (mak4_responds(tr, "_firstContextualImpl") &&
	        mak4_responds((im = MID(tr, "_firstContextualImpl")),
	                      "menu") &&
	        MID(im, "menu") == S_.menu);
}
static void
in_beg(id tr)
{
	owns(tr) ? SET(S_.tracker, tr) : (void)0;
}
static int
in_can(id m)
{
	id nxm = (S_.menu && mak4_responds(S_.menu, "_nextMenu")) ?
	                 MID(S_.menu, "_nextMenu") :
	                 0;
	return m != S_.menu &&
	                       !(S_.menu &&
	                         (m == nxm || m == MID(NSApp, "mainMenu"))) &&
	                       !mak4_popup_menu_owns(S_.popup, m) ?
	               0 :
	               (SC(0), 1);
}
static int
pe(id tr, id ev, int dn)
{
	struct Mak4MenuInput st = { 0 };
	const struct mak4_menu_source *src = 0, *v0;
	CGPoint pt, lp, g;
	CGEventRef cg;
	CGRect f;
	double band;
	id v = 0, w, sc, c;
	long idx = -1;
	size_t i;
	if (!owns(tr))
		return 0;
	if (dn && MD(ev, "timestamp") < S_.openedAt)
		return 1;
	mak4_menu_input_read(&st);
	pt = (w = MID(ev, "window")) ?
	             MSG1(CGPoint, w, "convertPointToScreen:", CGPoint,
	                  MSG(CGPoint, ev, "locationInWindow")) :
	     !dn && (cg = MSG(CGEventRef, ev, "CGEvent")) ?
	             (g = CGEventGetLocation(cg),
	              CGPointMake(g.x,
	                          CGRectGetMaxY(mak4_frame(MID(
					  mak4_screens(), "firstObject"))) -
	                                  g.y)) :
	             MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
	for (v0 = st.sources->v, i = 0; !src && i < st.sources->n; i++)
		if (!CGRectIsEmpty(v0[i].slot) && CP(v0[i].slot, pt))
			src = &v0[i],
			lp = CGPointMake(pt.x - src->slot.origin.x,
			                 pt.y - src->slot.origin.y);
	for (i = 0; src && !v && i < CNT(st.views); i++)
		v = VD((c = AT(st.views, i)))->source == src->id ? c : 0;
	for (i = 0; v && lp.y >= 0 && lp.y < st.height && idx < 0 &&
	            i < MMC(st.model);
	     i++)
		if (lp.x >= CGRectGetMinX(MME(st.model, i)->rect) &&
		    lp.x < CGRectGetMaxX(MME(st.model, i)->rect))
			idx = (long)i;
	if (EN(VE(v, idx)))
		return dn ? (VD(v)->calls->press(v, idx, MD(ev, "timestamp")),
		             1) :
		            1;
	band = st.height + (st.floating ? 2 * MAK4_PANEL_FLOATING_GAP : 0) + 1;
	for (sc = dn ? mak4_screens() : 0, i = 0; i < CNT(sc); i++)
		if (f = mak4_frame(AT(sc, i)),
		    CP(f, pt) && (st.bottom ? pt.y <= CGRectGetMinY(f) + band :
		                              pt.y >= CGRectGetMaxY(f) - band))
			return SC(1), 1;
	return 0;
}
static int
in_dn(id tr, id ev)
{
	return pe(tr, ev, 1);
}
static int
in_mv(id tr, id ev)
{
	return pe(tr, ev, 0);
}
static int
in_key(id tr, id ev)
{
	unsigned short cd = MSG(unsigned short, ev, "keyCode");
	id sel, m, kw, fr, nxm;
	long tot, stp, nx, k;
	int rt = cd == 124;
	if (!owns(tr) || (cd != 123 && cd != 124))
		return 0;
	kw = MID(NSApp, "keyWindow"), fr = kw ? MID(kw, "firstResponder") : 0;
	if (fr && mak4_kind(fr, "NSText"))
		return 0;
	sel = MID(S_.menu, "highlightedItem");
	nxm = (S_.menu && mak4_responds(S_.menu, "_nextMenu")) ?
	              MID(S_.menu, "_nextMenu") :
	              0;
	if (!sel && nxm)
		sel = MID(nxm, "highlightedItem");
	if ((sel && MID(sel, "view")) || (rt && sel && MID(sel, "submenu")) ||
	    (!rt && (MID(S_.menu, "attachedMenu") ||
	             (nxm && MID(nxm, "attachedMenu")))) ||
	    !(tot = (long)MMC((m = VD(S_.view)->entries))))
		return 0;
	stp = (ML(NSApp, "userInterfaceLayoutDirection") == 1) ^ rt ? 1 : -1;
	for (nx = S_.index, k = 0; k < tot; k++)
		if (nx = (nx + stp + tot) % tot, EN(MME(m, (size_t)nx)))
			return nx != S_.index ?
			               (MV1(S_.view, "openIndex:", long, nx),
			                1) :
			               1;
	return 0;
}
const struct Mak4NativeEventCalls mak4_menu_input_events = { in_mv, in_key,
                                                             in_beg, in_can,
                                                             in_dn };
