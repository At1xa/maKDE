#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <ctype.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../objc-hook.h"
#include "../objc.h"
#include "popup-anchor.h"
#include "popup-hold.h"
#include "popup-menu.h"
#include "popup-place.h"
#include "../util.h"
struct BotPop {
	id menu;
	struct mak4_popup_anchor anc;
	CGFloat x;
	int active, anchored;
};
struct State {
	id src, disp, items, kids, obs;
	struct mak4_weak *self;
	int sync, lazy, prepared;
};
struct AttrSel {
	char kind;
	SEL get, set;
};
struct AttrCache {
	Class cls;
	uint32_t mask;
};
extern id NSMallocException, NSMenuDidAddItemNotification,
	NSMenuDidRemoveItemNotification, NSMenuDidChangeItemNotification;
static Class delcls, dispcls, holdcls;
static ptrdiff_t soff, ooff;
static unsigned long live;
static struct mak4_hook chook, vhook, bhk[3];
static struct BotPop botpop;
static unsigned botdepth;
static Ivar biv_impl, biv_par;
static CFMutableArrayRef hwins;
static struct Mak4PopupHold hst;
static SEL psel[6];
static struct AttrSel attrs[27];
static struct AttrCache item_rc[2], menu_rc[2];
static id mkpopup_base(id, id, int);
static void materialize(id), syncpop(id);
#define S_INV psel[0]
#define S_UPD psel[1]
#define S_NUM psel[2]
#define S_ITM psel[3]
#define S_OPN psel[4]
#define S_CLS psel[5]
#define ST(p) ((struct State *)((char *)(p) + soff))
#define HOLD(o) \
        id h_ __attribute__((cleanup(mak4_releasing))) = (id)CFRetain(o)
#define SYNC(s)                                                \
        int *g_ __attribute__((cleanup(unsync))) = &(s)->sync; \
        *g_ = 1
#define GET(T, o, s) ((T (*)(id, SEL))objc_msgSend)((o), (s))
#define SET(T, o, s, v) ((void (*)(id, SEL, T))objc_msgSend)((o), (s), (v))
#define STGT(p, it, o)                     \
        (MV1((it), "setTarget:", id, (p)), \
         MV1((it), "setAction:", SEL,      \
             MSG(SEL, (o), "action") ? S_INV : NULL))
#define RESP(p, s)                        \
        (d = MID(ST(p)->src, "delegate"), \
         d && MSG1(BOOL, d, "respondsToSelector:", SEL, (s)) ? d : 0)
static void
unsync(int **f)
{
	**f = 0;
}
static id
mkitem(void)
{
	return MSG3(id, MC("NSMenuItem", "alloc"),
	            "initWithTitle:action:keyEquivalent:", id, STR(""), SEL,
	            NULL, id, STR(""));
}
static void
scnt(id m, long tot)
{
	id it;
	while (ML(m, "numberOfItems") < tot) {
		it = mkitem();
		MV1(m, "addItem:", id, it);
		CFRelease(it);
	}
	while (tot >= 0 && ML(m, "numberOfItems") > tot)
		MV1(m, "removeItemAtIndex:", long, ML(m, "numberOfItems") - 1);
}
static id
allocc(id t, SEL s, void *z)
{
	id o = MSUPER1(id, t, class_getSuperclass(object_getClass(t)), s,
	               void *, z);
	return o ? (++live, o) : 0;
}
static void
invoke(id p, SEL s, id sd)
{
	id o, m;
	long i;
	HOLD(p);
	(void)s;
	if ((o = MSG1(id, ST(p)->items, "objectForKey:", id, sd)) &&
	    MB(o, "isEnabled") && !MB(o, "isHidden") && (m = MID(o, "menu")) &&
	    (i = MSG1(long, m, "indexOfItem:", id, o)) >= 0)
		MV1(m, "performActionForItemAtIndex:", long, i);
}
static void
perform(id m, SEL s, long i)
{
	id it = i >= 0 && i < ML(m, "numberOfItems") ?
	                MSG1(id, m, "itemAtIndex:", long, i) :
	                0,
	   p = mak4_weak_ivar_get(m, ooff);
	if (it && p)
		MSG1(id, ST(p)->items, "objectForKey:", id, it) ?
			invoke(p, NULL, it) :
			MSUPER1(void, m, objc_getClass("NSMenu"), s, long, i);
}
static void
ddisp(id m, SEL s)
{
	mak4_weak_ivar_set(m, ooff, 0);
	MSUPER(void, m, objc_getClass("NSMenu"), s);
	live--;
}
static void
ddel(id p, SEL s)
{
	struct State *st = ST(p);
	id nc = mak4_nc();
	unsigned long i;
	for (i = 0; i < mak4_count(st->obs); i++)
		MV1(nc, "removeObserver:", id, mak4_at(st->obs, i));
	mak4_assign(&st->obs, 0);
	mak4_weak_release(st->self);
	st->self = NULL;
	if (st->disp) {
		MV1(st->disp, "setDelegate:", id, 0);
		mak4_weak_ivar_set(st->disp, ooff, 0);
	}
	mak4_assign(&st->kids, 0);
	mak4_assign(&st->items, 0);
	mak4_assign(&st->disp, 0);
	mak4_assign(&st->src, 0);
	MSUPER(void, p, objc_getClass("NSObject"), s);
	live--;
}
static void
akid(id p, id it, id src)
{
	id ch = mkpopup_base(src, MID(src, "title"), 1);
	if (!ch)
		mak4_raise(NSMallocException, "Cannot create popup submenu");
	MV1(it, "setSubmenu:", id, ST(ch)->disp);
	mak4_add(ST(p)->kids, ch);
	CFRelease(ch);
}
static void
cattrs(id d, id src, const struct AttrSel *a, size_t na,
       struct AttrCache rc[2])
{
	Class cls = object_getClass(d);
	uint32_t mask = 0;
	size_t i;
	if (rc[0].cls == cls || rc[1].cls == cls)
		mask = rc[rc[0].cls != cls].mask;
	else {
		for (i = 0; i < na; i++)
			if (MSG1(BOOL, d, "respondsToSelector:", SEL,
			         a[i].set))
				mask |= 1u << i;
		rc[1] = rc[0], rc[0] = (struct AttrCache){ cls, mask };
	}
	for (i = 0; i < na; i++) {
		SEL g = a[i].get, s = a[i].set;
		char k = a[i].kind;
		if (!(mask & (1u << i)))
			continue;
		if (k == 'o') {
			id v = GET(id, src, g), c = GET(id, d, g);
			if (v != c && !mak4_eq(c, v))
				SET(id, d, s, v);
		} else if (k == 'i') {
			long v = GET(long, src, g);
			if (GET(long, d, g) != v)
				SET(long, d, s, v);
		} else if (k == 'f') {
			CGFloat v = GET(CGFloat, src, g);
			if (GET(CGFloat, d, g) != v)
				SET(CGFloat, d, s, v);
		} else if (!!GET(BOOL, d, g) != !!GET(BOOL, src, g))
			SET(BOOL, d, s, GET(BOOL, src, g));
	}
}
static void
sattrs(id p, id orig, id it)
{
	struct State *st = ST(p);
	id sub, sh = MID(it, "submenu"), ms = 0;
	unsigned long i;
	cattrs(it, orig, attrs, 20, item_rc);
	STGT(p, it, orig);
	for (i = 0; i < mak4_count(st->kids); i++)
		if (ST(mak4_at(st->kids, i))->disp == sh) {
			ms = ST(mak4_at(st->kids, i))->src;
			break;
		}
	if (ms != (sub = MID(orig, "submenu")))
		sub ? akid(p, it, sub) : MV1(it, "setSubmenu:", id, 0);
}
static void
syncsel(id p)
{
	struct State *st = ST(p);
	id ss, ds, sel;
	long i, n, dn;
	if (!mak4_responds(st->disp, "setSelectedItems:") ||
	    (ss = MID(st->src, "selectedItems"),
	     ds = MID(st->disp, "selectedItems"),
	     !mak4_count(ss) && !mak4_count(ds)))
		return;
	for (sel = mak4_arr(), dn = ML(st->disp, "numberOfItems"), i = 0;
	     i < (long)mak4_count(ss); i++)
		if ((n = MSG1(long, st->src, "indexOfItem:", id,
		              mak4_at(ss, (unsigned long)i))) >= 0 &&
		    n < dn)
			mak4_add(sel,
			         MSG1(id, st->disp, "itemAtIndex:", long, n));
	MV1(st->disp, "setSelectedItems:", id, sel);
}
static void
syncpop(id p)
{
	struct State *st = ST(p);
	id os, sh, it, o, sub;
	unsigned long i, n;
	int sm;
	if (st->sync || st->lazy)
		return;
	{
		HOLD(p);
		SYNC(st);
		os = MID(st->src, "itemArray");
		sh = MID(st->disp, "itemArray");
		n = mak4_count(sh);
		sm = mak4_count(os) == n;
		for (i = 0; sm && i < n; i++)
			sm = MSG1(id, ST(p)->items, "objectForKey:", id,
			          mak4_at(sh, i)) == mak4_at(os, i);
		if (sm)
			for (i = 0; i < n; i++)
				sattrs(p, mak4_at(os, i), mak4_at(sh, i));
		else {
			MV(st->disp, "removeAllItems");
			for (i = 0; i < mak4_count(os); i++) {
				int pl = (o = mak4_at(os, i),
				          sub = MID(o, "submenu")) &&
				         !MID(o, "view");
				it = pl ? mkitem() : MID(o, "copy"),
				MV1(st->disp, "addItem:", id, it),
				mak4_set(st->items, it, o);
				pl ? sattrs(p, o, it) :
				     (STGT(p, it, o),
				      sub ? akid(p, it, sub) : (void)0);
				CFRelease(it);
			}
		}
		cattrs(st->disp, st->src, attrs + 20, 7, menu_rc);
		syncsel(p);
	}
}
static int
run_menu_delegate(id d, id m)
{
	long i, n;
	if (!d)
		return 0;
	if (mak4_responds(d, "menuNeedsUpdate:")) {
		MV1(d, "menuNeedsUpdate:", id, m);
		return 0;
	}
	if (!mak4_responds(d, "numberOfItemsInMenu:") ||
	    !mak4_responds(d, "menu:updateItem:atIndex:shouldCancel:"))
		return 0;
	n = MSG1(long, d, "numberOfItemsInMenu:", id, m);
	scnt(m, n);
	for (i = 0; i < n; i++)
		if (!MSG4(BOOL, d, "menu:updateItem:atIndex:shouldCancel:", id,
		          m, id, MSG1(id, m, "itemAtIndex:", long, i), long, i,
		          BOOL, NO))
			break;
	return 1;
}
static BOOL
responds(id p, SEL s, SEL q)
{
	struct State *st = ST(p);
	id d;
	int lz;
	if (q != S_UPD && q != S_NUM && q != S_ITM)
		return MSUPER1(BOOL, p, objc_getClass("NSObject"), s, SEL, q);
	if (st->lazy)
		return q == S_UPD;
	d = MID(st->src, "delegate");
	lz = mak4_responds(d, "numberOfItemsInMenu:") &&
	     mak4_responds(d, "menu:updateItem:atIndex:shouldCancel:");
	return q == S_UPD ?
	               (!lz ||
	                (d && MSG1(BOOL, d, "respondsToSelector:", SEL, q))) :
	               lz;
}
static void
needsupd(id p, SEL s, id m)
{
	struct State *st = ST(p);
	HOLD(p);
	(void)s, (void)m;
	if (st->prepared) {
		st->prepared = 0;
		return;
	}
	if (st->lazy)
		materialize(p);
	{
		SYNC(st);
		run_menu_delegate(MID(st->src, "delegate"), st->src);
		MV(st->src, "update");
	}
	syncpop(p);
}
static long
numitems(id p, SEL s, id m)
{
	struct State *st = ST(p);
	id d;
	long n;
	if ((void)m, st->prepared)
		return ML(st->disp, "numberOfItems");
	if (st->lazy)
		materialize(p);
	n = RESP(p, s) ? MSG1(long, d, "numberOfItemsInMenu:", id, st->src) :
	                 ML(st->src, "numberOfItems");
	{
		SYNC(st);
		scnt(st->src, n);
	}
	return n;
}
static BOOL
upditem(id p, SEL s, id m, id it, long i, BOOL c)
{
	struct State *st = ST(p);
	id o, d;
	BOOL r = NO;
	if ((void)m, st->prepared)
		return YES;
	if (st->lazy)
		materialize(p);
	if (i < 0 || i >= ML(st->src, "numberOfItems"))
		return NO;
	o = MSG1(id, st->src, "itemAtIndex:", long, i);
	if (RESP(p, s)) {
		SYNC(st);
		r = MSG4(BOOL, d, "menu:updateItem:atIndex:shouldCancel:", id,
		         st->src, id, o, long, i, BOOL, c);
	}
	mak4_set(st->items, it, o);
	sattrs(p, o, it);
	return r;
}
static void
fwdm(id p, SEL s, id m)
{
	struct State *st = ST(p);
	id d;
	if (s == S_OPN && st->lazy)
		needsupd(p, S_UPD, m);
	if (s == S_OPN || s == S_CLS)
		st->prepared = 0;
	if (RESP(p, s))
		((void (*)(id, SEL, id))objc_msgSend)(d, s, st->src);
}
static void
hlight(id p, SEL s, id m, id it)
{
	id d;
	if ((void)m, RESP(p, s))
		MV2(d, "menu:willHighlightItem:", id, ST(p)->src, id,
		    it ? MSG1(id, ST(p)->items, "objectForKey:", id, it) : 0);
}
static BOOL
kequiv(id p, SEL s, id m, id ev, id *t, SEL *a)
{
	id d;
	if (ST(p)->lazy)
		needsupd(p, S_UPD, m);
	return RESP(p, s) ?
	               MSG4(BOOL, d,
	                    "menuHasKeyEquivalent:forEvent:target:action:", id,
	                    ST(p)->src, id, ev, id *, t, SEL *, a) :
	               NO;
}
static CGRect
confine(id p, SEL s, id m, id scr)
{
	id d;
	return (void)m,
	       RESP(p, s) ?
	               MSG2(CGRect, d, "confinementRectForMenu:onScreen:", id,
	                    ST(p)->src, id, scr) :
	               CGRectZero;
}
static int
ensure_cls(void)
{
	static const char aspec[] =
		"otitle\0oattributedTitle\0oimage\0istate\0bisEnabled\0"
		"bisHidden\0okeyEquivalent\0ikeyEquivalentModifierMask\0"
		"bisAlternate\0iindentationLevel\0"
		"ballowsKeyEquivalentWhenHidden\0"
		"ballowsAutomaticKeyEquivalentLocalization\0"
		"ballowsAutomaticKeyEquivalentMirroring\0obadge\0otoolTip\0"
		"itag\0orepresentedObject\0oonStateImage\0ooffStateImage\0"
		"omixedStateImage\0ofont\0fminimumWidth\0bshowsStateColumn\0"
		"ballowsContextMenuPlugIns\0iuserInterfaceLayoutDirection\0"
		"ipresentationStyle\0iselectionMode\0";
	static const char pnames[] =
		"invoke:\0menuNeedsUpdate:\0numberOfItemsInMenu:\0"
		"menu:updateItem:atIndex:shouldCancel:\0menuWillOpen:\0"
		"menuDidClose:\0";
	static const struct mak4_method_desc dels[] = {
		{ "respondsToSelector:", (IMP)responds, NULL },
		{ "dealloc", (IMP)ddel, NULL },
		{ "invoke:", (IMP)invoke, "v24@0:8@16" },
		{ "menuNeedsUpdate:", (IMP)needsupd, "v24@0:8@16" },
		{ "numberOfItemsInMenu:", (IMP)numitems, "q24@0:8@16" },
		{ "menu:updateItem:atIndex:shouldCancel:", (IMP)upditem,
		  "B44@0:8@16@24q32B40" },
		{ "menuWillOpen:", (IMP)fwdm, "v24@0:8@16" },
		{ "menuDidClose:", (IMP)fwdm, "v24@0:8@16" },
		{ "menu:willHighlightItem:", (IMP)hlight, "v32@0:8@16@24" },
		{ "menuHasKeyEquivalent:forEvent:target:action:", (IMP)kequiv,
		  "B48@0:8@16@24^@32^:40" },
		{ "confinementRectForMenu:onScreen:", (IMP)confine,
		  "{CGRect={CGPoint=dd}{CGSize=dd}}32@0:8@16@24" },
	};
	static unsigned seq;
	Class menu = objc_getClass("NSMenu"), p, d;
	Protocol *pr = objc_getProtocol("NSMenuDelegate");
	const uint8_t wk[] = { 0x01, 0 };
	const char *ap, *gn;
	char nm[64], sb[64];
	size_t i;
	if (delcls)
		return 1;
	if (!pr || !menu)
		return 0;
	for (ap = aspec, i = 0; i < 27; i++, ap += strlen(ap) + 1) {
		int is = (gn = ap + 1)[0] == 'i' && gn[1] == 's' &&
		         isupper((unsigned char)gn[2]);
		snprintf(sb, sizeof(sb),
		         "set%c%s:", toupper((unsigned char)gn[is ? 2 : 0]),
		         gn + (is ? 3 : 1));
		attrs[i] = (struct AttrSel){ ap[0], sel_registerName(gn),
		                             sel_registerName(sb) };
	}
	for (ap = pnames, i = 0; i < 6; i++, ap += strlen(ap) + 1)
		psel[i] = sel_registerName(ap);
	snprintf(nm, sizeof(nm), "MAK4Popup_%lx_%u",
	         (unsigned long)(uintptr_t)&delcls, seq++);
	p = mak4_define_class("NSObject", nm, sizeof(struct State), dels,
	                      sizeof(dels) / sizeof(*dels), &soff);
	d = mak4_class_allocate(menu, "MAK4PopupDisplay_", &dispcls);
	if (!p || !d || !mak4_class_ivar(d, "owner", sizeof(id), "@") ||
	    !mak4_class_method(d, "performActionForItemAtIndex:", (IMP)perform,
	                       NULL) ||
	    !mak4_class_method(d, "dealloc", (IMP)ddisp, NULL))
		goto fail;
	for (i = 0; i < 2; i++)
		if (!mak4_class_method(object_getClass((id)(i ? d : p)),
		                       "allocWithZone:", (IMP)allocc, NULL))
			goto fail;
	class_addProtocol(p, pr);
	class_setWeakIvarLayout(d, wk);
	objc_registerClassPair(d);
	delcls = p;
	dispcls = d;
	ooff = ivar_getOffset(class_getInstanceVariable(d, "owner"));
	return 1;
fail:
	return (d ? objc_disposeClassPair(d) : (void)0),
	       (p ? objc_disposeClassPair(p) : (void)0), 0;
}
static void
attach_obs(id p)
{
	id ns[3] = { NSMenuDidAddItemNotification,
	             NSMenuDidRemoveItemNotification,
	             NSMenuDidChangeItemNotification };
	struct State *st = ST(p);
	struct mak4_weak *w = st->self;
	int i;
	for (i = 0; i < 3; i++)
		mak4_add(st->obs,
		         mak4_addobs(mak4_nc(), ns[i], st->src, 0, ^(id note) {
			   id cur = mak4_weak_load(w);
			   (void)note;
			   if (cur && !ST(cur)->sync)
				   ST(cur)->prepared = 0, syncpop(cur);
			   mak4_rel(cur);
			 }));
}
static int
init_state(id p)
{
	struct State *st = ST(p);
	mak4_assign(&st->items,
	            MC("NSMapTable", "strongToStrongObjectsMapTable"));
	if (!(st->self = mak4_weak_new(p)))
		return 0;
	mak4_assign(&st->kids, mak4_arr());
	mak4_assign(&st->obs, mak4_arr());
	return 1;
}
static id
mkpopup_base(id src, id title, int lazy)
{
	id p = MID((id)delcls, "new"), sf;
	struct State *st;
	if (!p)
		return 0;
	st = ST(p);
	mak4_assign(&st->src, src);
	if (!(sf = MSG1(id, MID((id)dispcls, "alloc"), "initWithTitle:", id,
	                title ? title : STR("")))) {
		CFRelease(p);
		return (id)0;
	}
	st->disp = sf;
	st->lazy = lazy;
	mak4_weak_ivar_set(sf, ooff, p);
	MV1(sf, "setAutoenablesItems:", BOOL, NO);
	MV1(sf, "setDelegate:", id, p);
	return p;
}
static void
materialize(id p)
{
	struct State *st = ST(p);
	if (!st->lazy)
		return;
	st->lazy = 0;
	if (!init_state(p))
		mak4_raise(NSMallocException, "Cannot create popup weak ref");
	cattrs(st->disp, st->src, attrs + 20, 7, menu_rc);
	attach_obs(p);
	MV1(st->disp, "setDelegate:", id, 0);
	MV1(st->disp, "setDelegate:", id, p);
}
static id
mkpopup(id src, id sn, int defer)
{
	id p = mkpopup_base(src, MID(sn, "title"), 0), sf, its, it, o, sub;
	struct State *st;
	long i, n;
	if (!p || !init_state(p)) {
		mak4_rel(p);
		return (id)0;
	}
	st = ST(p);
	sf = st->disp;
	if (sn == src) {
		if (!defer)
			syncpop(p);
		attach_obs(p);
		return p;
	}
	cattrs(sf, sn, attrs + 20, 7, menu_rc);
	if ((its = MID(sn, "itemArray"))) {
		CFRetain(its);
		MV(sn, "removeAllItems");
		for (i = 0, n = (long)mak4_count(its); i < n; i++)
			MV1(sf, "addItem:", id,
			    mak4_at(its, (unsigned long)i));
		CFRelease(its);
	}
	syncsel(p), n = ML(src, "numberOfItems") < ML(sf, "numberOfItems") ?
	                        ML(src, "numberOfItems") :
	                        ML(sf, "numberOfItems");
	for (i = 0; i < n; i++)
		it = MSG1(id, sf, "itemAtIndex:", long, i),
		o = MSG1(id, src, "itemAtIndex:", long, i),
		mak4_set(st->items, it, o), STGT(p, it, o),
		(sub = MID(o, "submenu")) ? akid(p, it, sub) : (void)0;
	attach_obs(p);
	return p;
}
id
mak4_popup_menu_create(id s, id sn)
{
	return s && sn && ensure_cls() ? mak4_ar(mkpopup(s, sn, 0)) : 0;
}
id
mak4_popup_menu_create_deferred(id s)
{
	return s && ensure_cls() ? mak4_ar(mkpopup(s, s, 1)) : 0;
}
id
mak4_popup_menu_display(OBJ(NSObject) p)
{
	return p ? ST(p)->disp : 0;
}
static int
menu_owns_sub(id m, id target, int depth)
{
	long i, n;
	if (!m || depth > 16)
		return 0;
	if (m == target)
		return 1;
	for (i = 0, n = ML(m, "numberOfItems"); i < n; i++)
		if (menu_owns_sub(MID(MSG1(id, m, "itemAtIndex:", long, i),
		                      "submenu"),
		                  target, depth + 1))
			return 1;
	return 0;
}
int
mak4_popup_menu_owns(OBJ(NSObject) p, id src)
{
	unsigned long i;
	if (!p || !src)
		return 0;
	if (ST(p)->src == src)
		return 1;
	if (ST(p)->lazy || (!ML(ST(p)->disp, "numberOfItems") &&
	                    ML(ST(p)->src, "numberOfItems")))
		return menu_owns_sub(ST(p)->src, src, 0);
	for (i = 0; i < mak4_count(ST(p)->kids); i++)
		if (mak4_popup_menu_owns(mak4_at(ST(p)->kids, i), src))
			return 1;
	return 0;
}
int
mak4_popup_menu_clear(void)
{
	if (live || !mak4_popup_anchor_clear())
		return 0;
	if (dispcls)
		objc_disposeClassPair(dispcls);
	if (delcls)
		objc_disposeClassPair(delcls);
	memset(item_rc, 0, sizeof(item_rc));
	memset(menu_rc, 0, sizeof(menu_rc));
	dispcls = delcls = Nil;
	soff = ooff = 0;
	return 1;
}
CGFloat
mak4_popup_menu_top_padding(id m)
{
	if (ML(m, "numberOfItems") &&
	    MB(MSG1(id, m, "itemAtIndex:", long, 0), "isHidden"))
		return 0;
	return mak4_responds(m, "_hasPaddingOnEdge:") &&
	                       !MSG1(BOOL, m,
	                             "_hasPaddingOnEdge:", unsigned long, 3) ?
	               0 :
	               5;
}
static id
disp_owner(id m)
{
	return m && dispcls && object_getClass(m) == dispcls ?
	               mak4_weak_ivar_get(m, ooff) :
	               0;
}
void
mak4_popup_menu_prepare(id m)
{
	id d, p = disp_owner(m);
	int own;
	if (!m || (p && ST(p)->prepared))
		return;
	d = MID(m, "delegate");
	own = p && d == p;
	if (run_menu_delegate(d, m) && own)
		cattrs(m, ST(p)->src, attrs + 20, 7, menu_rc);
	if (!own)
		MV(m, "update");
	if (p)
		ST(p)->prepared = 1;
}
static id
screen_at(CGFloat x, CGFloat edge, id w)
{
	id scs = mak4_screens(), sc;
	unsigned long i, n = mak4_count(scs);
	CGPoint pt = CGPointMake(x, edge);
	for (i = 0; i < n; i++)
		if (CGRectContainsPoint(mak4_frame((sc = mak4_at(scs, i))),
		                        pt))
			return sc;
	return w && (sc = MID(w, "screen")) ? sc :
	                                      MC("NSScreen", "mainScreen");
}
CGPoint
mak4_popup_menu_location(id m, CGFloat x, CGFloat edge, int top)
{
	CGFloat pad = mak4_popup_menu_top_padding(m),
		y = popup_edge_top(edge, top,
		                   top ? 0 : MSG(CGSize, m, "size").height, 0,
		                   0) -
		    pad,
		my;
	id sc;
	if (!top && (sc = screen_at(x, edge, 0)) &&
	    y + pad > (my = CGRectGetMaxY(mak4_frame(sc))))
		y = my - pad;
	return CGPointMake(x, y);
}
static double
popup_avail_height(const struct mak4_popup_anchor *a)
{
	double sp = popup_spacing_clamp(a->spacing),
	       e0 = popup_edge_top(a->edge, a->top, 0.0, 0.0, sp);
	if (CGRectIsEmpty(a->screen))
		return -1.0;
	return a->top ? fmin(e0, CGRectGetMaxY(a->screen) - sp) -
	                        (CGRectGetMinY(a->screen) + sp) :
	                (CGRectGetMaxY(a->screen) - sp) -
	                        fmax(e0, CGRectGetMinY(a->screen) + sp);
}
static CGRect
bot_rect(id w, CGRect r)
{
	struct PopupMargin zm = { 0, 0, 0, 0 };
	struct mak4_popup_anchor a;
	id impl, sc;
	CGRect sf;
	CGPoint pt;
	CGFloat mh, sp, ed;
	if (!botpop.active || !botpop.menu || !biv_impl || !biv_par ||
	    object_getIvar(w, biv_par) ||
	    !(impl = object_getIvar(w, biv_impl)) ||
	    !mak4_responds(impl, "menu") || MID(impl, "menu") != botpop.menu ||
	    r.size.width <= 0 || r.size.height <= 0)
		return r;
	a = botpop.anc;
	sp = popup_spacing_clamp(a.spacing);
	ed = isfinite(a.edge) ?
	             a.edge :
	             (a.top ? CGRectGetMinY(a.slot) : CGRectGetMaxY(a.slot));
	sf = a.screen;
	if (CGRectIsEmpty(sf) && (sc = screen_at(botpop.x, ed, w)))
		sf = mak4_frame(sc);
	if (!botpop.anchored) {
		if (!CGRectIsEmpty(sf) && (mh = CGRectGetMaxY(sf) - ed) > 0 &&
		    r.size.height > mh)
			r.size.height = mh;
		r.origin.y = ed;
		return r;
	}
	a.screen = sf;
	a.edge = ed;
	a.spacing = sp;
	if ((mh = popup_avail_height(&a)) > 0 && r.size.height > mh)
		r.size.height = mh;
	pt = mak4_popup_place(&a, r.size, zm);
	r.origin = CGPointMake(pt.x, pt.y - r.size.height);
	return r;
}
static CGRect
h_psafe(id s, SEL c, id scr)
{
	CGRect r = ((CGRect (*)(id, SEL, id))bhk[0].original)(s, c, scr), sf;
	CGFloat my, sp, lim;
	if (!botpop.active || !scr || !isfinite(botpop.anc.edge))
		return r;
	sf = mak4_frame(scr);
	sp = popup_spacing_clamp(botpop.anc.spacing);
	if (!botpop.anc.top) {
		lim = botpop.anc.edge + sp;
		if (lim > CGRectGetMinY(sf) && lim < CGRectGetMaxY(sf) &&
		    CGRectGetMinY(r) < lim)
			my = CGRectGetMaxY(r), r.origin.y = lim,
			r.size.height = my > lim ? my - lim : 0;
	} else if (botpop.anchored) {
		lim = botpop.anc.edge - sp;
		if (lim > CGRectGetMinY(sf) && lim < CGRectGetMaxY(sf) &&
		    CGRectGetMaxY(r) > lim)
			r.size.height = lim > CGRectGetMinY(r) ?
			                        lim - CGRectGetMinY(r) :
			                        0;
	}
	return r;
}
static void
h_pframe(id s, SEL c, CGRect r, BOOL d, BOOL a)
{
	((void (*)(id, SEL, CGRect, BOOL, BOOL))bhk[1].original)(
		s, c, bot_rect(s, r), d, a);
}
static void
h_pupd(id s, SEL c, CGRect r, CGPoint off, BOOL a, id cb)
{
	((void (*)(id, SEL, CGRect, CGPoint, BOOL, id))bhk[2].original)(
		s, c, bot_rect(s, r), off, a, cb);
}
static int
bot_install(void)
{
	static const struct mak4_hook_desc bd[3] = {
		{ "NSPopupMenuWindow", "_safePositioningRectForScreen:",
		  "{CGRect={CGPoint=dd}{CGSize=dd}}24@0:8@16", 0, 1,
		  (IMP)h_psafe },
		{ "NSPopupMenuWindow", "setFrame:display:animate:",
		  "v56@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16B48B52", 0, 1,
		  (IMP)h_pframe },
		{ "NSPopupMenuWindow",
		  "updateWindowFrameTo:offset:animated:completion:",
		  "v76@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16{CGPoint=dd}"
		  "48B64@?68",
		  0, 1, (IMP)h_pupd },
	};
	static const struct mak4_ivar_desc bi[2] = {
		{ 0, "_impl", NULL, 0, &biv_impl, NULL },
		{ 0, "_parentItem", NULL, 0, &biv_par, NULL },
	};
	Class pc;
	return bhk[0].method || ((pc = objc_getClass("NSPopupMenuWindow")) &&
	                         mak4_bind_ivars(&pc, bi, 2) &&
	                         mak4_hook_table_install(bhk, bd, 3));
}
int
mak4_popup_anchor_clear(void)
{
	return !botdepth && mak4_hook_table_remove(bhk, 3);
}
static void
bot_pop_end(struct BotPop *prev)
{
	botpop = *prev;
	botdepth -= botdepth != 0;
}
static void
clear_prep(id *mp)
{
	id p = disp_owner(*mp);
	if (p)
		ST(p)->prepared = 0;
}
static int
pop_present_at(id m, CGPoint loc, const struct mak4_popup_anchor *a,
               int anchored)
{
	if (anchored || (a && !a->top)) {
		struct BotPop prev __attribute__((cleanup(bot_pop_end))) =
			botpop;
		bot_install(), botdepth++,
			botpop = (struct BotPop){
				m, a ? *a : (struct mak4_popup_anchor){ 0 },
				loc.x, 1, anchored
			};
		return MSG3(BOOL, m,
		            "popUpMenuPositioningItem:atLocation:inView:", id,
		            0, CGPoint, loc, id, 0) != 0;
	}
	return MSG3(BOOL, m, "popUpMenuPositioningItem:atLocation:inView:", id,
	            0, CGPoint, loc, id, 0) != 0;
}
int
mak4_popup_menu_present(id m, CGFloat x, CGFloat edge, int top)
{
	struct mak4_popup_anchor a = { CGRectZero, CGRectZero,
	                               edge,       0.0,
	                               top,        MAK4_POPUP_ALIGN_LEFT };
	CGPoint loc;
	id p, pm __attribute__((cleanup(clear_prep))) = 0;
	if (!m)
		return 0;
	if (!(p = disp_owner(m)) || !ST(p)->prepared)
		mak4_popup_menu_prepare(m);
	loc = mak4_popup_menu_location(m, x, edge, top);
	if (p) {
		ST(p)->prepared = 1;
		pm = m;
	}
	return pop_present_at(m, loc, &a, 0);
}
int
mak4_popup_menu_present_anchored(id m, const struct mak4_popup_anchor *a)
{
	struct PopupMargin zm = { 0, 0, 0, 0 };
	struct mak4_popup_anchor eff;
	CGSize sz;
	CGPoint loc;
	double mh;
	id p, pm __attribute__((cleanup(clear_prep))) = 0;
	if (!m || !a)
		return 0;
	if (!(p = disp_owner(m)) || !ST(p)->prepared)
		mak4_popup_menu_prepare(m);
	eff = *a;
	eff.spacing = popup_spacing_clamp(eff.spacing);
	if (!isfinite(eff.edge))
		eff.edge = eff.top ? CGRectGetMinY(eff.slot) :
		                     CGRectGetMaxY(eff.slot);
	sz = MSG(CGSize, m, "size");
	if ((mh = popup_avail_height(&eff)) > 0 && sz.height > mh)
		sz.height = mh;
	loc = mak4_popup_place(&eff, sz, zm);
	loc.y -= mak4_popup_menu_top_padding(m);
	if (p) {
		ST(p)->prepared = 1;
		pm = m;
	}
	return pop_present_at(m, loc, &eff, 1);
}
void
mak4_popup_hold_end(int early)
{
	CFArrayRef pd = hwins;
	CFIndex i, n;
	if (early && hst.holding)
		hst.early++;
	if (hst.holding = 0, hwins = NULL, !pd)
		return;
	for (i = 0, n = CFArrayGetCount(pd); i < n; i++)
		((void (*)(id, SEL))chook.original)(
			(id)CFArrayGetValueAtIndex(pd, i),
			sel_registerName("close"));
	CFRelease(pd);
}
static void
hclose(id w, SEL s)
{
	if (hst.holding && hwins)
		CFArrayAppendValue(hwins, w);
	else
		((void (*)(id, SEL))chook.original)(w, s);
}
static void
hvis(id w, SEL s, BOOL v)
{
	CFIndex n;
	((void (*)(id, SEL, BOOL))vhook.original)(w, s, v);
	if (v && hst.holding && hwins && (n = CFArrayGetCount(hwins)) &&
	    !CFArrayContainsValue(hwins, CFRangeMake(0, n), w)) {
		hst.shown++;
		mak4_popup_hold_end(0);
	}
}
int
mak4_popup_hold_begin(Class pop)
{
	SEL cs = sel_registerName("close");
	Method cm, vm;
	if (hst.holding)
		return holdcls == pop;
	cm = pop ? mak4_method(pop, "close", "v16@0:8", 0) : NULL,
	vm = pop ? mak4_method(pop, "_setVisible:", "v20@0:8B16", 1) : NULL;
	if ((holdcls && holdcls != pop) || !cm || !vm)
		return 0;
	if (mak4_hook_install(&vhook, vm, (IMP)hvis), !chook.method)
		chook.original =
			class_addMethod(pop, cs, (IMP)hclose, "v16@0:8") ?
				method_getImplementation(cm) :
				method_setImplementation(
					class_getInstanceMethod(pop, cs),
					(IMP)hclose),
		chook.method = class_getInstanceMethod(pop, cs),
		chook.replacement = (IMP)hclose;
	holdcls = pop;
	hwins = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	hst.holding = 1;
	hst.switches++;
	return 1;
}
int
mak4_popup_hold_remove(void)
{
	mak4_popup_hold_end(0);
	return (mak4_hook_remove(&chook) & mak4_hook_remove(&vhook)) ?
	               (holdcls = Nil, 1) :
	               0;
}
struct Mak4PopupHold
mak4_popup_hold_status(void)
{
	struct Mak4PopupHold r = hst;
	return r.count = hwins ? (unsigned long)CFArrayGetCount(hwins) : 0, r;
}
struct mak4_popup_anchor
mak4_popup_slot(CGRect slot, CGRect screen, double edge, double spacing)
{
	int top = CGRectGetMidY(slot) >= CGRectGetMidY(screen);

	if (!isfinite(edge))
		edge = top ? CGRectGetMinY(slot) : CGRectGetMaxY(slot);
	return (struct mak4_popup_anchor){ slot, screen,
	                                   edge, popup_spacing_clamp(spacing),
	                                   top,  MAK4_POPUP_ALIGN_LEFT };
}
int
mak4_popup_view_anchor(id view, double edge, double spacing,
                       struct mak4_popup_anchor *out)
{
	id win = MID(view, "window"), screen;
	CGRect slot;

	if (!win || !out)
		return 0;
	slot = MSG2(CGRect, view, "convertRect:toView:", CGRect,
	            mak4_bounds(view), id, nil);
	slot = MSG1(CGRect, win, "convertRectToScreen:", CGRect, slot);
	if (CGRectIsEmpty(slot))
		return 0;
	if (!(screen = mak4_screen_for_rect(slot)) &&
	    !(screen = MID(win, "screen")))
		return 0;
	*out = mak4_popup_slot(slot, mak4_frame(screen), edge, spacing);
	return 1;
}
CGPoint
mak4_popup_place(const struct mak4_popup_anchor *a, CGSize sz,
                 struct PopupMargin m)
{
	double w, x, y, ed, sp, mn_x, mx_x, mn_y, mx_y;
	if (!a)
		return CGPointZero;
	sp = popup_spacing_clamp(a->spacing);
	ed = isfinite(a->edge) ? a->edge :
	                         (a->top ? CGRectGetMinY(a->slot) :
	                                   CGRectGetMaxY(a->slot));
	w = fmax(0.0, sz.width - m.left - m.right);
	x = a->align == MAK4_POPUP_ALIGN_CENTER ?
	            round(CGRectGetMidX(a->slot) - w / 2.0) :
	            round(CGRectGetMinX(a->slot));
	y = popup_edge_top(ed, a->top, sz.height, a->top ? m.top : m.bottom,
	                   sp);
	if (!CGRectIsEmpty(a->screen)) {
		mn_x = CGRectGetMinX(a->screen) + sp;
		mx_x = CGRectGetMaxX(a->screen) - sp - w;
		x = mx_x < mn_x ? mn_x : fmax(mn_x, fmin(x, mx_x));
		mn_y = CGRectGetMinY(a->screen) + sp + sz.height - m.bottom;
		mx_y = CGRectGetMaxY(a->screen) - sp + m.top;
		y = mx_y < mn_y ? mx_y : fmin(mx_y, fmax(y, mn_y));
	}
	return CGPointMake(x - m.left, y);
}
CGPoint
popup_place(CGRect sl, double edge, CGRect scr, CGSize sz,
            struct PopupMargin m, double sp)
{
	struct mak4_popup_anchor a = mak4_popup_slot(sl, scr, edge, sp);
	/* Passive system banners remain centered on their source. */
	a.align = MAK4_POPUP_ALIGN_CENTER;
	return mak4_popup_place(&a, sz, m);
}
CGRect NSRectFromString(id);
void
mak4_popup_layout_decode(id d, struct mak4_popup_layout *out)
{
	id r, p, sp;
	*out = (struct mak4_popup_layout){ CGRectNull, NAN, 0.0, 0 };
	if (!d)
		return;
	r = mak4_get(d, "frame");
	p = mak4_get(d, "popup");
	sp = mak4_get(d, "popupSpacing");
	if (mak4_kind(r, "NSString")) {
		out->frame = NSRectFromString(r);
		out->has_frame = 1;
	}
	if (mak4_kind(p, "NSNumber"))
		out->edge = mak4_double(p);
	if (mak4_kind(sp, "NSNumber"))
		out->spacing = popup_spacing_clamp(mak4_double(sp));
}
struct PopupMargin
mak4_popup_content(id win, int *rdy)
{
	id rt, ss, v;
	CGRect b, c = CGRectZero, f;
	CGFloat a, best = 0;
	unsigned long i, n;
	int fl;
	if (!win)
		return *rdy = 0, (struct PopupMargin){ 0, 0, 0, 0 };
	MV(win, "layoutIfNeeded");
	rt = MID(win, "contentView");
	MV(rt, "layoutSubtreeIfNeeded");
	ss = MID(rt, "subviews");
	n = mak4_count(ss);
	b = mak4_bounds(rt);
	*rdy = 1;
	for (i = 0; i < n; i++) {
		if (v = mak4_at(ss, i), f = mak4_frame(v),
		    MB(v, "isHidden") || MD(v, "alphaValue") <= 0 ||
		            mak4_empty_rect(f) || CGRectEqualToRect(f, b))
			continue;
		if (!CGRectContainsRect(b, f))
			*rdy = 0;
		else if ((a = f.size.width * f.size.height) > best) {
			c = f;
			best = a;
		}
	}
	if (mak4_empty_rect(c)) {
		c = b;
		*rdy = 0;
	}
	fl = MB(rt, "isFlipped");
	return (struct PopupMargin){
		fl ? CGRectGetMinY(c) : b.size.height - CGRectGetMaxY(c),
		CGRectGetMinX(c),
		fl ? b.size.height - CGRectGetMaxY(c) : CGRectGetMinY(c),
		b.size.width - CGRectGetMaxX(c)
	};
}
