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
#include "popup-session.h"
#include "weak-ivar.h"
#define AXI(e) ((long *)((char *)(e) + aio))
#define AXO(e) ((id)mak4_weak_ivar_load((e), avo))
#define VE(v, i)                                                        \
        ((v) && (i) >= 0 ?                                              \
                 mak4_menu_model_entry(mak4_menu_view_data(v)->entries, \
                                       (size_t)(i)) :                   \
                 0)
#define VAL(v, i) \
        ((v) && mak4_menu_view_data(v)->attached && VE((v), (i)) != 0)
#define EN(e) ((e) && MB((e)->item, "isEnabled"))
#define UNQ() (gen++, objc_storeWeak(&qd, 0))
#define CLRP()                                                 \
        (mak4_assign((id *)&mak4_menu_session.pendingView, 0), \
         mak4_menu_session.pending = -1)
#define NXM()                                                 \
        (mak4_responds(mak4_menu_session.menu, "_nextMenu") ? \
                 MID(mak4_menu_session.menu, "_nextMenu") :   \
                 0)
#define AXB(e, v, i)                                                       \
        (mak4_weak_ivar_store((e), avo, (v)), *AXI(e) = (i),               \
         (!(v) || (i) < 0) && mak4_ar(objc_loadWeakRetained(&qd)) == (e) ? \
                 (void)UNQ() :                                             \
                 (void)0)
typedef void (*FObs)(struct objc_super *, SEL, id, id, id, void *);
extern id NSApp, NSAccessibilityGroupRole, NSAccessibilityMenuBarItemRole,
	NSAccessibilityLayoutChangedNotification, NSMallocException;
void NSAccessibilityPostNotification(id el, id n);
ptrdiff_t mak4_menu_model_offset, mak4_menu_view_offset;
struct Mak4MenuSession mak4_menu_session = {
	.index = -1, .pending = -1, .closedIndex = -1, .closedAt = -1
};
void (*mak4_menu_input_read)(struct Mak4MenuInput *s);
struct menu_target {
	id view;
	long index;
};
static struct mak4_popup_session ps;
static void (*state_cb)(int, size_t, void *);
static void *state_ctx;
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
	Class t = mak4_class_allocate(objc_getClass(sup), px, idp);
	const char *p = nm;
	size_t i;
	if (!t)
		return Nil;
	if (dz ? !mak4_class_ivar(t, "data", dz, de) :
	         !mak4_class_ivar(t, "view", sizeof(id), "@") ||
	                    !mak4_class_ivar(t, "index", sizeof(long), "q") ||
	                    (class_setWeakIvarLayout(t, wk), 0)) {
		objc_disposeClassPair(t);
		return Nil;
	}
	for (i = 0; i < n; i++, p += strlen(p) + 1)
		if (!mak4_class_method(t, p, im[i], en ? en[i] : 0)) {
			objc_disposeClassPair(t);
			return Nil;
		}
	objc_registerClassPair(t);
	return dz ? (void)(*dof = ivar_getOffset(
				   class_getInstanceVariable(t, "data"))) :
	            (void)(avo = ivar_getOffset(
				   class_getInstanceVariable(t, "view")),
	                   aio = ivar_getOffset(
				   class_getInstanceVariable(t, "index"))),
	       t;
}
static void
obj_void(id o, SEL s)
{
	Class c = object_getClass(o);
	struct Mak4MenuView *vd = mak4_menu_view_data(o);
	size_t i, n;
	if (c == mc) {
		struct Mak4MenuModel *d =
			(void *)((char *)o + mak4_menu_model_offset);
		for (i = 0; i < d->count; i++) {
			mak4_rel(d->entries[i].item);
			mak4_rel(d->entries[i].source);
			mak4_rel(d->entries[i].title);
		}
		free(d->entries);
		MSUPER(void, o, objc_getClass("NSObject"), s);
		ml--;
		return;
	}
	if (c == ic) {
		mak4_weak_ivar_store(o, avo, 0);
		MSUPER(void, o, objc_getClass("NSAccessibilityElement"), s);
		al--;
		return;
	}
	if (vd->attached) {
		MSG3(void, NSApp, "removeObserver:forKeyPath:context:", id, o,
		     id, STR("mainMenu"), void *, &mkey);
		vd->attached = NO;
		vd->calls->observer(-1);
	}
	for (i = 0, n = mak4_count(vd->elements); i < n; i++)
		AXB(mak4_at(vd->elements, i), 0, -1);
	mak4_assign((id *)&vd->elements, 0);
	mak4_assign((id *)&vd->entries, 0);
	if (s == sel_registerName("dealloc")) {
		MSUPER(void, o, objc_getClass("NSView"), s);
		vl--;
	}
}
id
mak4_menu_model_create(id items, id (*src)(OBJ(NSMenuItem), int), id fn,
                       double st, double h)
{
	const void *pl, *tx, *ln;
	id m, it, ti, at;
	struct Mak4MenuModel *s;
	struct Mak4MenuEntry *e;
	size_t i, n = mak4_count(items);
	if (!mc)
		mc = reg("NSObject", "MAK4MenuModel_", &mc, "dealloc\0",
		         (const IMP[]){ (IMP)obj_void }, 0, 1, sizeof(*s),
		         "{Mak4MenuModel=^vQ}", &mak4_menu_model_offset);
	if (!mc || !(m = MID((id)mc, "alloc")) ||
	    (ml++, !(m = MID(m, "init"))))
		return 0;
	mak4_ar(m);
	s = (void *)((char *)m + mak4_menu_model_offset);
	if (n && !(s->entries = calloc(n, sizeof(*e))))
		return 0;
	at = fn ? MSG2(id, CLS("NSDictionary"),
	               "dictionaryWithObject:forKey:", id, fn, id,
	               (id)kCTFontAttributeName) :
	          mak4_dict();
	for (i = 0; i < n; i++) {
		if (MB((it = mak4_at(items, i)), "isHidden"))
			continue;
		ti = src(it, !s->count);
		e = &s->entries[s->count++];
		pl = mak4_kind(ti, "NSAttributedString") ? MID(ti, "string") :
		                                           ti;
		e->item = (id)CFRetain(it),
		e->source = ti ? (id)CFRetain(ti) : 0,
		e->title = pl ? (id)CFStringCreateCopy(0, pl) :
		                (id)CFStringCreateWithCString(
					0, "", kCFStringEncodingUTF8);
		tx = e->title ?
		             CFAttributedStringCreate(0, (CFStringRef)e->title,
		                                      (CFDictionaryRef)at) :
		             0;
		ln = tx ? CTLineCreateWithAttributedString(tx) : 0;
		if (mak4_rel((id)tx), !ln)
			return 0;
		e->rect = CGRectMake(
			st, 0,
			ceil(CTLineGetTypographicBounds(ln, 0, 0, 0)) + 12, h);
		CFRelease(ln);
		st += e->rect.size.width;
	}
	return m;
}
static id
ax_id(id el, SEL s)
{
	const struct Mak4MenuEntry *e;
	return s == sel_registerName("accessibilityChildren") ?
	               (mak4_menu_view_data(el)->elements ?
	                        mak4_menu_view_data(el)->elements :
	                        MC("NSArray", "array")) :
	       s == sel_registerName("accessibilityRole") ?
	               NSAccessibilityMenuBarItemRole :
	       s == sel_registerName("accessibilityParent") ? AXO(el) :
	       (e = VE(AXO(el), *AXI(el)))                  ? e->title :
	                                                      0;
}
static BOOL
ax_bool(id el, SEL s)
{
	id v = AXO(el);
	long i = *AXI(el);
	size_t tok;
	if (s == sel_registerName("isAccessibilityElement") ||
	    s == sel_registerName("isAccessibilityEnabled"))
		return s == sel_registerName("isAccessibilityElement") ||
		       EN(VE(v, i));
	if (s == sel_registerName("isAccessibilitySelected"))
		return v && i >= 0 &&
		       mak4_menu_view_data(v)->calls->selected(v, i);
	if (s == sel_registerName("accessibilityPerformCancel"))
		return mak4_ar(objc_loadWeakRetained(&qd)) == el ?
		               (UNQ(), YES) :
		               v && i >= 0 &&
		                       mak4_menu_view_data(v)->calls->cancel(
					       v, i);
	if (!EN(VE(v, i)))
		return NO;
	tok = ++gen;
	objc_storeWeak(&qd, el);
	dispatch_group_enter(mak4_calls());
	mak4_menu_defer(^{
	  id c, cv;
	  if (tok == gen && (c = objc_loadWeakRetained(&qd)))
		  objc_storeWeak(&qd, 0),
			  cv = AXO(c),
			  EN(VE(cv, *AXI(c))) ?
				  mak4_menu_view_data(cv)->calls->open(
					  cv, *AXI(c)) :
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
	return (void)s,
	       !e || mak4_empty_rect(
			     (f = mak4_menu_view_data(v)->calls->slot(v))) ?
	               CGRectZero :
	               CGRectOffset(e->rect, f.origin.x, f.origin.y);
}
static void
v_obs(id v, SEL s, id k, id o, id ch, void *ctx)
{
	struct objc_super sup = { v, objc_getClass("NSView") };
	ctx == &mkey ? mak4_menu_view_data(v)->calls->changed() :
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
	struct Mak4MenuView *d = mak4_menu_view_data(v);
	id p = d->entries, els = d->elements, up, el;
	size_t n = mak4_menu_model_count(m), bc = mak4_menu_model_count(p), i,
	       j, cnt = mak4_count(els);
	int same, chg;
	if ((void)sel, !d->attached || p == m)
		return;
	for (same = p && bc == n, chg = !same, i = 0; same && i < n; i++) {
		same = mak4_menu_model_entry(p, i)->item ==
		       mak4_menu_model_entry(m, i)->item;
		chg |= !same || !mak4_eq(mak4_menu_model_entry(p, i)->title,
		                         mak4_menu_model_entry(m, i)->title);
	}
	if (same)
		goto fin;
	for (up = mak4_arr(), cnt = cnt < bc ? cnt : bc, i = 0; i < n; i++) {
		for (el = 0, j = 0; !el && j < cnt; j++)
			el = mak4_menu_model_entry(p, j)->item ==
			                     mak4_menu_model_entry(m, i)
			                             ->item ?
			             mak4_at(els, j) :
			             0;
		if (!el) {
			if (!ic)
				ic = reg("NSAccessibilityElement",
				         "MAK4MenuAX_", &ic, axn, axi, 0, 11,
				         0, 0, 0);
			if (!ic || !(el = MID((id)ic, "alloc")) ||
			    (al++, !(el = MID(el, "init"))))
				mak4_raise(NSMallocException,
				           "Cannot create menu accessibility "
				           "items");
			mak4_ar(el);
		}
		AXB(el, v, (long)i);
		mak4_add(up, el);
	}
	for (j = 0; j < cnt; j++)
		if (!mak4_has(up, (el = mak4_at(els, j))))
			AXB(el, v, -1);
	mak4_assign((id *)&d->elements, up);
fin:
	mak4_assign((id *)&d->entries, m);
	if (chg)
		NSAccessibilityPostNotification(
			v, NSAccessibilityLayoutChangedNotification);
}
static id
v_hit(id v, SEL sel, CGPoint pt)
{
	struct Mak4MenuView *d = mak4_menu_view_data(v);
	CGRect f;
	CGPoint lc;
	size_t i, n;
	if ((void)sel,
	    !d->attached || mak4_empty_rect((f = d->calls->slot(v))))
		return v;
	lc = CGPointMake(pt.x - f.origin.x, pt.y - f.origin.y);
	for (i = 0, n = mak4_menu_model_count(d->entries); i < n; i++)
		if (CGRectContainsPoint(
			    mak4_menu_model_entry(d->entries, i)->rect, lc))
			return i < mak4_count(d->elements) ?
			               mak4_at(d->elements, i) :
			               v;
	return v;
}
static void
v_open(id v, SEL s, long i)
{
	(void)s, VAL(v, i) ? mak4_menu_view_data(v)->calls->open(v, i) :
			     (void)0;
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
	d = mak4_menu_view_data(v);
	d->calls = c;
	d->attached = YES;
	MV1(v, "setAccessibilityRole:", id, NSAccessibilityGroupRole);
	MV1(v, "setAccessibilityLabel:", id, STR("mak4 application menus"));
	MSG4(void, NSApp, "addObserver:forKeyPath:options:context:", id, v, id,
	     STR("mainMenu"), size_t, 0, void *, &mkey);
	c->observer(1);
	return mak4_ar(v);
}
int
mak4_menu_model_clear(void)
{
	Class *cs[3] = { &vc, &ic, &mc };
	int i;
	if (ml || vl || al)
		return 0;
	for (i = 0; i < 3; i++)
		if (*cs[i]) {
			objc_disposeClassPair(*cs[i]);
			*cs[i] = Nil;
		}
	UNQ();
	mak4_menu_model_offset = mak4_menu_view_offset = avo = aio = 0;
	return 1;
}
static void
ps_present(const void *target, void *ctx)
{
	const struct menu_target *t = target;
	(void)ctx;
	if (mak4_menu_session.calls && mak4_menu_session.calls->publish)
		mak4_menu_session.calls->publish();
	if (mak4_menu_session.calls && mak4_menu_session.calls->track)
		mak4_menu_session.calls->track(t->view, t->index);
}
static id
ps_active_menu(const void *target, void *ctx)
{
	(void)target;
	(void)ctx;
	return mak4_menu_session.menu;
}
static int
ps_owns_menu(id m, void *ctx)
{
	(void)ctx;
	if (!m || !mak4_menu_session.menu)
		return 0;
	return m == mak4_menu_session.menu || m == NXM() ||
	       m == MID(NSApp, "mainMenu") ||
	       mak4_popup_menu_owns(mak4_menu_session.popup, m);
}
static int
ps_hit_panel(CGPoint pt, int down, unsigned long btn, double ts,
             void *next_out, void *ctx)
{
	struct Mak4MenuInput st = { 0 };
	const struct mak4_menu_source *src = 0, *v0;
	CGPoint lp = CGPointZero;
	CGRect f, r;
	double band;
	id v = 0, sc, c;
	long idx = -1;
	size_t i;
	int dn = down > 0;
	(void)btn;
	(void)next_out;
	(void)ctx;
	if (!mak4_menu_session.view || !mak4_menu_session.menu)
		return MAK4_POPUP_HIT_PASS;
	if (dn && ts < mak4_menu_session.openedAt)
		return MAK4_POPUP_HIT_CONSUME;
	if (!mak4_menu_input_read)
		return MAK4_POPUP_HIT_PASS;
	mak4_menu_input_read(&st);
	if (st.sources) {
		for (v0 = st.sources->v, i = 0; !src && i < st.sources->n; i++)
			if (!CGRectIsEmpty(v0[i].slot) &&
			    CGRectContainsPoint(v0[i].slot, pt)) {
				src = &v0[i];
				lp = CGPointMake(pt.x - src->slot.origin.x,
				                 pt.y - src->slot.origin.y);
			}
	}
	for (i = 0; src && !v && i < mak4_count(st.views); i++)
		v = mak4_menu_view_data((c = mak4_at(st.views, i)))->source ==
		                    src->id ?
		            c :
		            0;
	for (i = 0; v && lp.y >= 0 && lp.y < st.height && idx < 0 &&
	            i < mak4_menu_model_count(st.model);
	     i++)
		if (r = mak4_menu_model_entry(st.model, i)->rect,
		    lp.x >= r.origin.x && lp.x < r.origin.x + r.size.width)
			idx = (long)i;
	if (EN(VE(v, idx))) {
		if (dn)
			mak4_menu_view_data(v)->calls->press(v, idx, ts);
		return MAK4_POPUP_HIT_CONSUME;
	}
	if (!dn)
		return MAK4_POPUP_HIT_PASS;
	band = st.height + (st.floating ? 2 * MAK4_PANEL_FLOATING_GAP : 0) + 1;
	for (sc = mak4_screens(), i = 0; i < mak4_count(sc); i++)
		if (f = mak4_frame(mak4_at(sc, i)),
		    CGRectContainsPoint(f, pt) &&
		            (st.bottom ? pt.y <= CGRectGetMinY(f) + band :
		                         pt.y >= CGRectGetMaxY(f) - band)) {
			CLRP();
			return MAK4_POPUP_HIT_CANCEL_REPOST;
		}
	return MAK4_POPUP_HIT_PASS;
}
static int
ps_key_event(id ev, void *next_out, void *ctx)
{
	unsigned short cd = MSG(unsigned short, ev, "keyCode");
	id sel, m, nxm;
	long tot, stp, nx, k;
	int rt = cd == 124;
	(void)next_out;
	(void)ctx;
	if (!mak4_menu_session.view || !mak4_menu_session.menu ||
	    (cd != 123 && cd != 124) ||
	    mak4_kind(MID(MID(NSApp, "keyWindow"), "firstResponder"),
	              "NSText"))
		return MAK4_POPUP_HIT_PASS;
	nxm = NXM(), sel = MID(mak4_menu_session.menu, "highlightedItem"),
	sel = sel ? sel : MID(nxm, "highlightedItem");
	if (MID(sel, "view") || (rt && MID(sel, "submenu")) ||
	    (!rt && (MID(mak4_menu_session.menu, "attachedMenu") ||
	             MID(nxm, "attachedMenu"))) ||
	    !(tot = (long)mak4_menu_model_count(
		      (m = mak4_menu_view_data(mak4_menu_session.view)
		                   ->entries))))
		return MAK4_POPUP_HIT_PASS;
	stp = (ML(NSApp, "userInterfaceLayoutDirection") == 1) ^ rt ? 1 : -1;
	for (nx = mak4_menu_session.index, k = 0; k < tot; k++)
		if (nx = (nx + stp + tot) % tot,
		    EN(mak4_menu_model_entry(m, (size_t)nx))) {
			if (nx != mak4_menu_session.index)
				MV1(mak4_menu_session.view, "openIndex:", long,
				    nx);
			return MAK4_POPUP_HIT_CONSUME;
		}
	return MAK4_POPUP_HIT_PASS;
}
static void
ps_on_state(int open, const void *target, void *ctx)
{
	const struct menu_target *t = target;
	(void)ctx;
	if (open) {
		mak4_assign((id *)&mak4_menu_session.view, t->view);
		mak4_menu_session.index = t->index;
		CLRP();
		mak4_menu_session.openedAt = ps.opened_at;
		if (state_cb)
			state_cb(1, (size_t)t->index, state_ctx);
		return;
	}
	objc_storeWeak((id *)&mak4_menu_session.closedView, t->view);
	mak4_menu_session.closedIndex = t->index;
	mak4_menu_session.closedAt = ps.closed_at;
	mak4_menu_session_present(0, 0, 0);
	mak4_assign((id *)&mak4_menu_session.view, 0);
	mak4_menu_session.index = -1;
	if (!(ps.has_pend &&
	      VAL(mak4_menu_session.pendingView, mak4_menu_session.pending))) {
		CLRP();
		ps.has_pend = 0;
		ps.active = 0;
		mak4_popup_hold_end(1);
		if (mak4_menu_session.calls &&
		    mak4_menu_session.calls->publish)
			mak4_menu_session.calls->publish();
		if (state_cb)
			state_cb(0, (size_t)t->index, state_ctx);
	}
}
static const struct mak4_popup_session_ops menu_ps_ops = {
	ps_present,  ps_active_menu, ps_hit_panel, ps_key_event,
	ps_on_state, ps_owns_menu,   NULL
};
static void
cancel_hook(void)
{
	if (mak4_menu_session.menu && mak4_menu_session.calls &&
	    mak4_menu_session.calls->cancel &&
	    mak4_menu_session.calls->cancel != mak4_native_events_cancel)
		mak4_menu_session.calls->cancel(mak4_menu_session.menu);
}
void
mak4_menu_session_set_state(void (*cb)(int, size_t, void *), void *ctx)
{
	state_cb = cb;
	state_ctx = ctx;
}
void
mak4_menu_session_teardown(void)
{
	CLRP();
	mak4_popup_session_teardown(&ps);
	state_cb = NULL;
	state_ctx = NULL;
	mak4_menu_input_configure(NULL);
	if (!ps.active) {
		mak4_menu_session_present(0, 0, 0);
		mak4_assign((id *)&mak4_menu_session.view, 0);
		objc_storeWeak((id *)&mak4_menu_session.closedView, 0);
		mak4_menu_session.index = mak4_menu_session.closedIndex = -1;
		mak4_menu_session.closedAt = -1;
	}
}
int
mak4_menu_session_ready(void)
{
	return !mak4_menu_session.view && mak4_popup_session_ready(&ps);
}
void
mak4_menu_session_cancel(int w)
{
	int hp = ps.has_pend;
	if (w)
		CLRP();
	cancel_hook();
	mak4_popup_session_cancel(&ps, 1);
	if (!w && hp)
		ps.has_pend = 1;
}
void
mak4_menu_session_present(id p, id s, id m)
{
	mak4_assign((id *)&mak4_menu_session.popup, p);
	mak4_assign((id *)&mak4_menu_session.sourceMenu, s);
	mak4_assign((id *)&mak4_menu_session.menu, m);
	if (!m)
		mak4_assign(&ps.tracker, 0);
}
void
mak4_menu_session_open(id v, long i, const struct Mak4MenuSessionCalls *c)
{
	struct menu_target tgt = { v, i };
	if (!VAL(v, i))
		return;
	if (ps.active) {
		if (mak4_menu_session.view == v &&
		    mak4_menu_session.index == i && !ps.has_pend)
			return;
		mak4_assign((id *)&mak4_menu_session.pendingView, v);
		mak4_menu_session.pending = i;
		cancel_hook();
		mak4_popup_session_open(&ps, &tgt);
		return;
	}
	{
		id hold __attribute__((cleanup(mak4_releasing))) =
			(id)CFRetain(v);
		(void)hold;
		mak4_menu_session.calls = c;
		if (!ps.ops)
			mak4_popup_session_init(&ps, &menu_ps_ops, sizeof(tgt),
			                        NULL);
		mak4_popup_session_open(&ps, &tgt);
	}
}
int
mak4_menu_session_selected(id v, long i)
{
	return v && mak4_menu_session.view == v &&
	       mak4_menu_session.index == i;
}
int
mak4_menu_session_closed(id v, long i, double ts)
{
	return !mak4_menu_session.view && v &&
	       mak4_ar(objc_loadWeakRetained(
		       (id *)&mak4_menu_session.closedView)) == v &&
	       mak4_menu_session.closedIndex == i &&
	       ts <= mak4_menu_session.closedAt;
}
