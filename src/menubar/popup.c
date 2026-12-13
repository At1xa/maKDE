#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "popup-anchor.h"
#include "popup-hold.h"
#include "popup-menu.h"
#include "popup-place.h"

struct BotPop {
	id menu;
	CGFloat x, edge;
	int active;
};
struct State {
	id src, disp, items, kids, obs;
	struct mak4_weak *self;
	int sync, lazy, prepared;
};
struct AttrSel {
	char kind;
	const char *gname, *sname;
	SEL get, set;
};
struct AttrCache {
	Class cls;
	uint32_t mask;
};
extern id NSMallocException, NSMenuDidAddItemNotification;
extern id NSMenuDidRemoveItemNotification, NSMenuDidChangeItemNotification;
static Class delcls, dispcls, holdcls;
static ptrdiff_t soff, ooff;
static unsigned long live;
static struct mak4_hook chook, vhook, bhk[3];
static struct BotPop botpop;
static unsigned botdepth;
static Ivar biv_impl, biv_par;
static CFMutableArrayRef hwins;
static struct Mak4PopupHold hst;
static SEL s_invoke, s_menuNeedsUpdate, s_numberOfItemsInMenu, s_updateItem,
	s_menuWillOpen;
static struct AttrSel item_attrs[20] = {
	{ 'o', "title", "setTitle:", 0, 0 },
	{ 'o', "attributedTitle", "setAttributedTitle:", 0, 0 },
	{ 'o', "image", "setImage:", 0, 0 },
	{ 'i', "state", "setState:", 0, 0 },
	{ 'b', "isEnabled", "setEnabled:", 0, 0 },
	{ 'b', "isHidden", "setHidden:", 0, 0 },
	{ 'o', "keyEquivalent", "setKeyEquivalent:", 0, 0 },
	{ 'i', "keyEquivalentModifierMask", "setKeyEquivalentModifierMask:", 0,
	  0 },
	{ 'b', "isAlternate", "setAlternate:", 0, 0 },
	{ 'i', "indentationLevel", "setIndentationLevel:", 0, 0 },
	{ 'b', "allowsKeyEquivalentWhenHidden",
	  "setAllowsKeyEquivalentWhenHidden:", 0, 0 },
	{ 'b', "allowsAutomaticKeyEquivalentLocalization",
	  "setAllowsAutomaticKeyEquivalentLocalization:", 0, 0 },
	{ 'b', "allowsAutomaticKeyEquivalentMirroring",
	  "setAllowsAutomaticKeyEquivalentMirroring:", 0, 0 },
	{ 'o', "badge", "setBadge:", 0, 0 },
	{ 'o', "toolTip", "setToolTip:", 0, 0 },
	{ 'i', "tag", "setTag:", 0, 0 },
	{ 'o', "representedObject", "setRepresentedObject:", 0, 0 },
	{ 'o', "onStateImage", "setOnStateImage:", 0, 0 },
	{ 'o', "offStateImage", "setOffStateImage:", 0, 0 },
	{ 'o', "mixedStateImage", "setMixedStateImage:", 0, 0 },
};
static struct AttrSel menu_attrs[7] = {
	{ 'o', "font", "setFont:", 0, 0 },
	{ 'f', "minimumWidth", "setMinimumWidth:", 0, 0 },
	{ 'b', "showsStateColumn", "setShowsStateColumn:", 0, 0 },
	{ 'b', "allowsContextMenuPlugIns", "setAllowsContextMenuPlugIns:", 0,
	  0 },
	{ 'i', "userInterfaceLayoutDirection",
	  "setUserInterfaceLayoutDirection:", 0, 0 },
	{ 'i', "presentationStyle", "setPresentationStyle:", 0, 0 },
	{ 'i', "selectionMode", "setSelectionMode:", 0, 0 },
};
static struct AttrCache item_rc[2], menu_rc[2];
static id mkpopup(id, id);
static id mkpopup_lazy(id);
static void materialize(id);
static void syncpop(id);

#define ST(p) ((struct State *)((char *)(p) + soff))
#define S(x) sel_registerName(x)
#define C(x) objc_getClass(x)
#define MAP(p, i) MSG1(id, ST(p)->items, "objectForKey:", id, (i))
#define HOLD(o) \
        id h_ __attribute__((cleanup(mak4_releasing))) = (id)CFRetain(o)
#define SYNC(s)                                                \
        int *g_ __attribute__((cleanup(unsync))) = &(s)->sync; \
        *g_ = 1
#define IT(m, i) MSG1(id, (m), "itemAtIndex:", long, (i))
#define NI(m) ML((m), "numberOfItems")
#define CPY(T, d, r, s, g)                    \
        ((void (*)(id, SEL, T))objc_msgSend)( \
                (d), (s), ((T (*)(id, SEL))objc_msgSend)((r), (g)))
#define STGT(p, it, o)                     \
        (MV1((it), "setTarget:", id, (p)), \
         MV1((it), "setAction:", SEL,      \
             MSG(SEL, (o), "action") ? s_invoke : NULL))
#define RESP(p, s)                                                          \
        ({                                                                  \
                id d_ = MID(ST(p)->src, "delegate");                        \
                d_ &&MSG1(BOOL, d_, "respondsToSelector:", SEL, (s)) ? d_ : \
                                                                       0;   \
        })

static void
unsync(int **f)
{
	**f = 0;
}

static void
scnt(id m, long tot)
{
	long n;
	id it;
	while (NI(m) < tot)
		it = MSG3(id, MC("NSMenuItem", "alloc"),
		          "initWithTitle:action:keyEquivalent:", id, STR(""),
		          SEL, NULL, id, STR("")),
		MV1(m, "addItem:", id, it), CFRelease(it);
	while (tot >= 0 && (n = NI(m)) > tot)
		MV1(m, "removeItemAtIndex:", long, n - 1);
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
	if ((o = MAP(p, sd)) && MB(o, "isEnabled") && !MB(o, "isHidden") &&
	    (m = MID(o, "menu")) &&
	    (i = MSG1(long, m, "indexOfItem:", id, o)) >= 0)
		MV1(m, "performActionForItemAtIndex:", long, i);
}

static void
perform(id m, SEL s, long i)
{
	id it = i >= 0 && i < NI(m) ? IT(m, i) : 0,
	   p = mak4_weak_ivar_get(m, ooff);
	if (!it || !p)
		return;
	if (MAP(p, it))
		invoke(p, NULL, it);
	else
		MSUPER1(void, m, C("NSMenu"), s, long, i);
}

static void
ddisp(id m, SEL s)
{
	mak4_weak_ivar_set(m, ooff, 0);
	MSUPER(void, m, C("NSMenu"), s), live--;
}

static void
ddel(id p, SEL s)
{
	struct State *st = ST(p);
	id nc = mak4_nc();
	unsigned long i;
	for (i = 0; i < mak4_count(st->obs); i++)
		MV1(nc, "removeObserver:", id, mak4_at(st->obs, i));
	mak4_assign(&st->obs, 0), mak4_weak_release(st->self), st->self = NULL;
	if (st->disp)
		MV1(st->disp, "setDelegate:", id, 0),
			mak4_weak_ivar_set(st->disp, ooff, 0);
	mak4_assign(&st->kids, 0), mak4_assign(&st->items, 0);
	mak4_assign(&st->disp, 0), mak4_assign(&st->src, 0);
	MSUPER(void, p, C("NSObject"), s), live--;
}

static void
akid(id p, id it, id src)
{
	id ch = mkpopup_lazy(src);
	if (!ch)
		mak4_raise(NSMallocException, "Cannot create popup submenu");
	MV1(it, "setSubmenu:", id, ST(ch)->disp);
	mak4_add(ST(p)->kids, ch), CFRelease(ch);
}

static void
cattrs(id d, id src, const struct AttrSel *a, size_t na,
       struct AttrCache rc[2])
{
	Class cls = object_getClass(d);
	uint32_t mask = 0;
	size_t i;
	if (rc[0].cls == cls) {
		mask = rc[0].mask;
	} else if (rc[1].cls == cls) {
		mask = rc[1].mask;
	} else {
		for (i = 0; i < na; i++)
			if (MSG1(BOOL, d, "respondsToSelector:", SEL,
			         a[i].set))
				mask |= 1u << i;
		rc[1] = rc[0], rc[0] = (struct AttrCache){ cls, mask };
	}
	for (i = 0; i < na; i++) {
		SEL g, s;
		char k;
		if (!(mask & (1u << i)))
			continue;
		g = a[i].get, s = a[i].set, k = a[i].kind;
		if (k == 'o')
			CPY(id, d, src, s, g);
		else if (k == 'i')
			CPY(long, d, src, s, g);
		else if (k == 'f')
			CPY(CGFloat, d, src, s, g);
		else
			CPY(BOOL, d, src, s, g);
	}
}

static void
sattrs(id p, id orig, id it)
{
	struct State *st = ST(p);
	id sub, sh = MID(it, "submenu"), ms = 0;
	unsigned long i;
	cattrs(it, orig, item_attrs, 20, item_rc), STGT(p, it, orig);
	for (i = 0; i < mak4_count(st->kids); i++)
		if (ST(mak4_at(st->kids, i))->disp == sh) {
			ms = ST(mak4_at(st->kids, i))->src;
			break;
		}
	if (ms == (sub = MID(orig, "submenu")))
		return;
	if (sub)
		akid(p, it, sub);
	else
		MV1(it, "setSubmenu:", id, 0);
}

static void
syncsel(id p)
{
	struct State *st = ST(p);
	id ss, ds, sel;
	long i, n, dn;
	if (!mak4_responds(st->disp, "setSelectedItems:"))
		return;
	ss = MID(st->src, "selectedItems");
	ds = MID(st->disp, "selectedItems");
	if (!mak4_count(ss) && !mak4_count(ds))
		return;
	sel = mak4_arr(), dn = NI(st->disp);
	for (i = 0; i < (long)mak4_count(ss); i++)
		if ((n = MSG1(long, st->src, "indexOfItem:", id,
		              mak4_at(ss, (unsigned long)i))) >= 0 &&
		    n < dn)
			mak4_add(sel, IT(st->disp, n));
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
		os = MID(st->src, "itemArray"),
		sh = MID(st->disp, "itemArray");
		n = mak4_count(sh), sm = mak4_count(os) == n;
		for (i = 0; sm && i < n; i++)
			sm = MAP(p, mak4_at(sh, i)) == mak4_at(os, i);
		if (sm) {
			for (i = 0; i < n; i++)
				sattrs(p, mak4_at(os, i), mak4_at(sh, i));
			cattrs(st->disp, st->src, menu_attrs, 7, menu_rc);
			syncsel(p);
			return;
		}
		MV(st->disp, "removeAllItems");
		for (i = 0; i < mak4_count(os); i++) {
			o = mak4_at(os, i);
			if (MID(o, "submenu") && !MID(o, "view")) {
				it = MSG3(
					id, MC("NSMenuItem", "alloc"),
					"initWithTitle:action:keyEquivalent:",
					id, STR(""), SEL, NULL, id, STR(""));
				MV1(st->disp, "addItem:", id, it),
					mak4_set(st->items, it, o);
				sattrs(p, o, it);
			} else {
				it = MID(o, "copy");
				MV1(st->disp, "addItem:", id, it),
					mak4_set(st->items, it, o);
				STGT(p, it, o);
				if ((sub = MID(o, "submenu")))
					akid(p, it, sub);
			}
			CFRelease(it);
		}
		cattrs(st->disp, st->src, menu_attrs, 7, menu_rc);
		syncsel(p);
	}
}

static BOOL
responds(id p, SEL s, SEL q)
{
	struct State *st = ST(p);
	id d;
	int lz;
	if (q == s_menuNeedsUpdate || q == s_numberOfItemsInMenu ||
	    q == s_updateItem) {
		if (st->lazy)
			return q == s_menuNeedsUpdate;
		d = MID(st->src, "delegate");
		lz = mak4_responds(d, "numberOfItemsInMenu:") &&
		     mak4_responds(d, "menu:updateItem:atIndex:shouldCancel:");
		return q == s_menuNeedsUpdate ?
		               (!lz ||
		                (d && MSG1(BOOL, d, "respondsToSelector:", SEL,
		                           q))) :
		               lz;
	}
	return MSUPER1(BOOL, p, C("NSObject"), s, SEL, q);
}

static void
needsupd(id p, SEL s, id m)
{
	struct State *st = ST(p);
	id d;
	HOLD(p);
	(void)s, (void)m;
	if (st->prepared) {
		st->prepared = 0;
		return;
	}
	if (st->lazy)
		materialize(p);
	d = MID(st->src, "delegate");
	{
		SYNC(st);
		if (d && MSG1(BOOL, d, "respondsToSelector:", SEL,
		              s_menuNeedsUpdate)) {
			MV1(d, "menuNeedsUpdate:", id, st->src);
		} else if (d &&
		           MSG1(BOOL, d, "respondsToSelector:", SEL,
		                s_numberOfItemsInMenu) &&
		           MSG1(BOOL, d, "respondsToSelector:", SEL,
		                s_updateItem)) {
			long i, n = MSG1(long, d, "numberOfItemsInMenu:", id,
			                 st->src);
			scnt(st->src, n);
			for (i = 0; i < n; i++)
				if (!MSG4(BOOL, d,
				          "menu:updateItem:atIndex:"
				          "shouldCancel:",
				          id, st->src, id, IT(st->src, i),
				          long, i, BOOL, NO))
					break;
		}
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
	(void)m;
	if (st->prepared)
		return NI(st->disp);
	if (st->lazy)
		materialize(p);
	d = RESP(p, s);
	n = d ? MSG1(long, d, "numberOfItemsInMenu:", id, st->src) :
	        NI(st->src);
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
	(void)m;
	if (st->prepared)
		return YES;
	if (st->lazy)
		materialize(p);
	d = RESP(p, s);
	if (i < 0 || i >= NI(st->src))
		return NO;
	o = IT(st->src, i);
	{
		SYNC(st);
		if (d)
			r = MSG4(BOOL, d,
			         "menu:updateItem:atIndex:shouldCancel:", id,
			         st->src, id, o, long, i, BOOL, c);
	}
	return mak4_set(st->items, it, o), sattrs(p, o, it), r;
}

static void
fwdm(id p, SEL s, id m)
{
	struct State *st = ST(p);
	id d;
	(void)m;
	if (s == s_menuWillOpen) {
		if (st->lazy)
			needsupd(p, s_menuNeedsUpdate, m);
		st->prepared = 0;
	}
	d = RESP(p, s);
	if (d)
		((void (*)(id, SEL, id))objc_msgSend)(d, s, st->src);
}

static void
hlight(id p, SEL s, id m, id it)
{
	id d = RESP(p, s);
	(void)m;
	if (d)
		MV2(d, "menu:willHighlightItem:", id, ST(p)->src, id,
		    it ? MAP(p, it) : 0);
}

static BOOL
kequiv(id p, SEL s, id m, id ev, id *t, SEL *a)
{
	struct State *st = ST(p);
	id d;
	(void)m;
	if (st->lazy)
		needsupd(p, s_menuNeedsUpdate, m);
	d = RESP(p, s);
	return d ? MSG4(BOOL, d,
	                "menuHasKeyEquivalent:forEvent:target:action:", id,
	                st->src, id, ev, id *, t, SEL *, a) :
	           NO;
}

static CGRect
confine(id p, SEL s, id m, id scr)
{
	id d = RESP(p, s);
	(void)m;
	return d ? MSG2(CGRect, d, "confinementRectForMenu:onScreen:", id,
	                ST(p)->src, id, scr) :
	           CGRectZero;
}

static int
addms(Class dst, Class base, Protocol *pr, const struct mak4_method_desc *m,
      size_t n)
{
	size_t i;
	SEL s;
	Method mm;
	const char *e;
	for (i = 0; i < n; i++) {
		s = S(m[i].name), e = m[i].encoding;
		if (!e && base && (mm = class_getInstanceMethod(base, s)))
			e = method_getTypeEncoding(mm);
		if (!e && pr)
			e = protocol_getMethodDescription(pr, s, NO, YES)
			            .types;
		if (!e || !class_addMethod(dst, s, m[i].imp, e))
			return 0;
	}
	return 1;
}

static int
ensure_cls(void)
{
	static const struct mak4_method_desc dels[] = {
		{ "respondsToSelector:", (IMP)responds, NULL },
		{ "dealloc", (IMP)ddel, NULL },
		{ "invoke:", (IMP)invoke, "v24@0:8@16" },
		{ "menuNeedsUpdate:", (IMP)needsupd, NULL },
		{ "numberOfItemsInMenu:", (IMP)numitems, NULL },
		{ "menu:updateItem:atIndex:shouldCancel:", (IMP)upditem,
		  NULL },
		{ "menuWillOpen:", (IMP)fwdm, NULL },
		{ "menuDidClose:", (IMP)fwdm, NULL },
		{ "menu:willHighlightItem:", (IMP)hlight, NULL },
		{ "menuHasKeyEquivalent:forEvent:target:action:", (IMP)kequiv,
		  NULL },
		{ "confinementRectForMenu:onScreen:", (IMP)confine, NULL },
	};
	static const struct mak4_method_desc ds[] = {
		{ "performActionForItemAtIndex:", (IMP)perform, NULL },
		{ "dealloc", (IMP)ddisp, NULL },
	}, al[] = { { "allocWithZone:", (IMP)allocc, NULL } };
	Class obj = C("NSObject"), menu = C("NSMenu"), p, d;
	Protocol *pr = objc_getProtocol("NSMenuDelegate");
	const uint8_t wk[] = { 0x01, 0 };
	size_t i;
	if (delcls)
		return 1;
	if (!pr || !menu)
		return 0;
	for (i = 0; i < 20; i++)
		item_attrs[i].get = S(item_attrs[i].gname),
		item_attrs[i].set = S(item_attrs[i].sname);
	for (i = 0; i < 7; i++)
		menu_attrs[i].get = S(menu_attrs[i].gname),
		menu_attrs[i].set = S(menu_attrs[i].sname);
	s_invoke = S("invoke:");
	s_menuNeedsUpdate = S("menuNeedsUpdate:");
	s_numberOfItemsInMenu = S("numberOfItemsInMenu:");
	s_updateItem = S("menu:updateItem:atIndex:shouldCancel:");
	s_menuWillOpen = S("menuWillOpen:");
	p = mak4_class_allocate(obj, "MAK4Popup_", &delcls);
	d = mak4_class_allocate(menu, "MAK4PopupDisplay_", &dispcls);
	if (!p || !d ||
	    !mak4_class_ivar(p, "state", sizeof(struct State),
	                     "{State=@@@@@^?iii}") ||
	    !mak4_class_ivar(d, "owner", sizeof(id), "@") ||
	    !addms(p, obj, pr, dels, 11) || !addms(d, menu, NULL, ds, 2) ||
	    !addms(object_getClass((id)p), object_getClass((id)obj), NULL, al,
	           1) ||
	    !addms(object_getClass((id)d), object_getClass((id)menu), NULL, al,
	           1)) {
		if (d)
			objc_disposeClassPair(d);
		if (p)
			objc_disposeClassPair(p);
		return 0;
	}
	class_addProtocol(p, pr), class_setWeakIvarLayout(d, wk);
	objc_registerClassPair(p), objc_registerClassPair(d);
	delcls = p, dispcls = d;
	soff = ivar_getOffset(class_getInstanceVariable(p, "state"));
	ooff = ivar_getOffset(class_getInstanceVariable(d, "owner"));
	return 1;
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
				   syncpop(cur);
			   mak4_rel(cur);
			 }));
}

static id
mkpopup_base(id src, id title, int lazy)
{
	id p = MID((id)delcls, "new"), sf;
	struct State *st;
	if (!p)
		return 0;
	st = ST(p), mak4_assign(&st->src, src);
	if (!(sf = MSG1(id, MID((id)dispcls, "alloc"), "initWithTitle:", id,
	                title ? title : STR(""))))
		return CFRelease(p), (id)0;
	st->disp = sf, st->lazy = lazy, mak4_weak_ivar_set(sf, ooff, p);
	MV1(sf, "setAutoenablesItems:", BOOL, NO),
		MV1(sf, "setDelegate:", id, p);
	return p;
}

static id
mkpopup_lazy(id src)
{
	return mkpopup_base(src, MID(src, "title"), 1);
}

static void
materialize(id p)
{
	struct State *st = ST(p);
	if (!st->lazy)
		return;
	st->lazy = 0;
	mak4_assign(&st->items,
	            MC("NSMapTable", "strongToStrongObjectsMapTable"));
	st->self = mak4_weak_new(p);
	if (!st->self)
		mak4_raise(NSMallocException, "Cannot create popup weak ref");
	cattrs(st->disp, st->src, menu_attrs, 7, menu_rc);
	mak4_assign(&st->kids, mak4_arr()), mak4_assign(&st->obs, mak4_arr());
	attach_obs(p);
	MV1(st->disp, "setDelegate:", id, 0);
	MV1(st->disp, "setDelegate:", id, p);
}

static id
mkpopup(id src, id sn)
{
	id p = mkpopup_base(src, MID(sn, "title"), 0), sf, sel, its, it, o,
	   sub;
	struct State *st;
	long i, n;
	if (!p)
		return 0;
	st = ST(p), sf = st->disp;
	mak4_assign(&st->items,
	            MC("NSMapTable", "strongToStrongObjectsMapTable"));
	if (!(st->self = mak4_weak_new(p)))
		return CFRelease(p), (id)0;
	cattrs(sf, sn, menu_attrs, 7, menu_rc);
	sel = mak4_arr();
	if (mak4_responds(sf, "setSelectedItems:")) {
		its = MID(src, "selectedItems");
		for (i = 0; i < (long)mak4_count(its); i++)
			if ((n = MSG1(long, src, "indexOfItem:", id,
			              mak4_at(its, (unsigned long)i))) >= 0 &&
			    n < NI(sn))
				mak4_add(sel, IT(sn, n));
	}
	its = MID(sn, "itemArray");
	for (i = 0; i < (long)mak4_count(its); i++)
		it = mak4_at(its, (unsigned long)i),
		MV1(sn, "removeItem:", id, it), MV1(sf, "addItem:", id, it);
	if (mak4_responds(sf, "setSelectedItems:"))
		MV1(sf, "setSelectedItems:", id, sel);
	mak4_assign(&st->kids, mak4_arr()), mak4_assign(&st->obs, mak4_arr());
	n = NI(src) < NI(sf) ? NI(src) : NI(sf);
	for (i = 0; i < n; i++) {
		it = IT(sf, i), o = IT(src, i);
		mak4_set(st->items, it, o), STGT(p, it, o);
		if ((sub = MID(o, "submenu")))
			akid(p, it, sub);
	}
	return attach_obs(p), p;
}

id
mak4_popup_menu_create(id s, id sn)
{
	return s && sn && ensure_cls() ? mak4_ar(mkpopup(s, sn)) : 0;
}

id
mak4_popup_menu_display(OBJ(NSObject) p)
{
	return p ? ST(p)->disp : 0;
}

static int
menu_owns_sub(id m, id target, int depth)
{
	unsigned long i, n;
	if (!m || depth > 16)
		return 0;
	if (m == target)
		return 1;
	for (i = 0, n = (unsigned long)NI(m); i < n; i++)
		if (menu_owns_sub(MID(IT(m, (long)i), "submenu"), target,
		                  depth + 1))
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
	if (ST(p)->lazy)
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
	return dispcls = delcls = Nil, soff = ooff = 0, 1;
}

CGFloat
mak4_popup_menu_top_padding(id m)
{
	if (NI(m) && MB(IT(m, 0), "isHidden"))
		return 0;
	return mak4_responds(m, "_hasPaddingOnEdge:") &&
	                       !MSG1(BOOL, m,
	                             "_hasPaddingOnEdge:", unsigned long, 3) ?
	               0 :
	               5;
}

void
mak4_popup_menu_prepare(id m)
{
	id d;
	long i, n;
	if (!m)
		return;
	d = MID(m, "delegate");
	if (mak4_responds(d, "menuNeedsUpdate:")) {
		MV1(d, "menuNeedsUpdate:", id, m);
	} else if (mak4_responds(d, "numberOfItemsInMenu:") &&
	           mak4_responds(d, "menu:updateItem:atIndex:shouldCancel:")) {
		n = MSG1(long, d, "numberOfItemsInMenu:", id, m), scnt(m, n);
		for (i = 0; i < n; i++)
			if (!MSG4(BOOL, d,
			          "menu:updateItem:atIndex:shouldCancel:", id,
			          m, id, IT(m, i), long, i, BOOL, NO))
				break;
	}
	MV(m, "update");
}

CGPoint
mak4_popup_menu_location(id m, CGFloat x, CGFloat edge, int top)
{
	CGFloat h = top ? 0 : MSG(CGSize, m, "size").height, pad, y;
	id scs, sc = 0;
	unsigned long i, n;
	CGRect scr;
	pad = mak4_popup_menu_top_padding(m);
	y = popup_edge_top(edge, top, h, 0) - pad;
	if (!top) {
		scs = mak4_screens();
		for (i = 0, n = mak4_count(scs); i < n; i++)
			if (CGRectContainsPoint(mak4_frame(mak4_at(scs, i)),
			                        CGPointMake(x, edge))) {
				sc = mak4_at(scs, i);
				break;
			}
		if (!sc)
			sc = MC("NSScreen", "mainScreen");
		if (sc) {
			scr = mak4_frame(sc);
			if (y + pad > CGRectGetMaxY(scr))
				y = CGRectGetMaxY(scr) - pad;
		}
	}
	return CGPointMake(x, y);
}

static id
bot_screen(id w)
{
	id scs = mak4_screens(), sc;
	unsigned long i, n = mak4_count(scs);
	CGPoint pt = CGPointMake(botpop.x, botpop.edge);
	for (i = 0; i < n; i++) {
		sc = mak4_at(scs, i);
		if (CGRectContainsPoint(mak4_frame(sc), pt))
			return sc;
	}
	if (w && (sc = MID(w, "screen")))
		return sc;
	return MC("NSScreen", "mainScreen");
}

static int
bot_is_root(id w)
{
	id impl;
	if (!botpop.active || !botpop.menu || !biv_impl || !biv_par)
		return 0;
	if (object_getIvar(w, biv_par))
		return 0;
	impl = object_getIvar(w, biv_impl);
	return impl && mak4_responds(impl, "menu") &&
	       MID(impl, "menu") == botpop.menu;
}

static CGRect
bot_rect(id w, CGRect r)
{
	id sc;
	CGRect sf;
	CGFloat maxh;
	if (!bot_is_root(w))
		return r;
	sc = bot_screen(w);
	if (sc) {
		sf = mak4_frame(sc);
		maxh = CGRectGetMaxY(sf) - botpop.edge;
		if (maxh > 0 && r.size.height > maxh)
			r.size.height = maxh;
	}
	r.origin.y = botpop.edge;
	return r;
}

static CGRect
h_psafe(id s, SEL c, id scr)
{
	CGRect r = ((CGRect (*)(id, SEL, id))bhk[0].original)(s, c, scr), sf;
	CGFloat maxy;
	if (botpop.active && scr) {
		sf = mak4_frame(scr);
		if (botpop.edge > CGRectGetMinY(sf) &&
		    botpop.edge < CGRectGetMaxY(sf) &&
		    CGRectGetMinY(r) < botpop.edge) {
			maxy = CGRectGetMaxY(r);
			r.origin.y = botpop.edge;
			r.size.height =
				maxy > botpop.edge ? maxy - botpop.edge : 0;
		}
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
	Class pc;
	if (bhk[0].method)
		return 1;
	if (!(pc = C("NSPopupMenuWindow")))
		return 0;
	biv_impl = class_getInstanceVariable(pc, "_impl");
	biv_par = class_getInstanceVariable(pc, "_parentItem");
	if (!biv_impl || !biv_par)
		return 0;
	return mak4_hook_table_install(bhk, bd, 3);
}

int
mak4_popup_anchor_clear(void)
{
	if (botdepth)
		return 0;
	return mak4_hook_table_remove(bhk, 3);
}

static void
bot_pop_end(struct BotPop *prev)
{
	botpop = *prev;
	if (botdepth)
		botdepth--;
}

static void
clear_prep(id *mp)
{
	id m = *mp, p;
	if (m && dispcls && object_getClass(m) == dispcls &&
	    (p = mak4_weak_ivar_get(m, ooff)))
		ST(p)->prepared = 0;
}

int
mak4_popup_menu_present(id m, CGFloat x, CGFloat edge, int top)
{
	CGPoint loc;
	id p, pm __attribute__((cleanup(clear_prep))) = 0;
	if (!m)
		return 0;
	mak4_popup_menu_prepare(m);
	loc = mak4_popup_menu_location(m, x, edge, top);
	if (dispcls && object_getClass(m) == dispcls &&
	    (p = mak4_weak_ivar_get(m, ooff)))
		ST(p)->prepared = 1, pm = m;
	if (!top) {
		struct BotPop prev __attribute__((cleanup(bot_pop_end))) =
			botpop;
		bot_install();
		botdepth++;
		botpop = (struct BotPop){ m, x, edge, 1 };
		return MSG3(BOOL, m,
		            "popUpMenuPositioningItem:atLocation:inView:", id,
		            0, CGPoint, loc, id, 0) != 0;
	}
	return MSG3(BOOL, m, "popUpMenuPositioningItem:atLocation:inView:", id,
	            0, CGPoint, loc, id, 0) != 0;
}

void
mak4_popup_hold_end(int early)
{
	CFArrayRef pd = hwins;
	CFIndex i, n;
	if (early && hst.holding)
		hst.early++;
	hst.holding = 0, hwins = NULL;
	if (!pd)
		return;
	for (i = 0, n = CFArrayGetCount(pd); i < n; i++)
		((void (*)(id, SEL))chook.original)(
			(id)CFArrayGetValueAtIndex(pd, i), S("close"));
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
	    !CFArrayContainsValue(hwins, CFRangeMake(0, n), w))
		hst.shown++, mak4_popup_hold_end(0);
}

int
mak4_popup_hold_begin(Class pop)
{
	SEL cs = S("close");
	Method cm, vm;
	if (hst.holding)
		return holdcls == pop;
	cm = pop ? mak4_method(pop, "close", "v16@0:8", 0) : NULL;
	vm = pop ? mak4_method(pop, "_setVisible:", "v20@0:8B16", 1) : NULL;
	if ((holdcls && holdcls != pop) || !cm || !vm)
		return 0;
	mak4_hook_install(&vhook, vm, (IMP)hvis);
	if (!chook.method) {
		chook.original = method_getImplementation(cm);
		if (!class_addMethod(pop, cs, (IMP)hclose, "v16@0:8"))
			chook.original = method_setImplementation(
				class_getInstanceMethod(pop, cs), (IMP)hclose);
		chook.method = class_getInstanceMethod(pop, cs);
		chook.replacement = (IMP)hclose;
	}
	holdcls = pop,
	hwins = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	return hst.holding = 1, hst.switches++, 1;
}

int
mak4_popup_hold_remove(void)
{
	mak4_popup_hold_end(0);
	if (!(mak4_hook_remove(&chook) & mak4_hook_remove(&vhook)))
		return 0;
	return holdcls = Nil, 1;
}

struct Mak4PopupHold
mak4_popup_hold_status(void)
{
	struct Mak4PopupHold r = hst;
	return r.count = hwins ? (unsigned long)CFArrayGetCount(hwins) : 0, r;
}

CGPoint
popup_place(CGRect sl, double edge, CGRect scr, CGSize sz,
            struct PopupMargin m, double sp)
{
	int top = CGRectGetMidY(sl) >= CGRectGetMidY(scr);
	double w = sz.width - m.left - m.right,
	       x = round(CGRectGetMidX(sl) - w / 2),
	       y = popup_edge_top(edge, top, sz.height,
	                          top ? m.top : m.bottom);
	if (x + w > CGRectGetMaxX(scr) - sp)
		x = CGRectGetMaxX(scr) - sp - w;
	if (x < CGRectGetMinX(scr) + sp)
		x = CGRectGetMinX(scr) + sp;
	if (y - sz.height + m.bottom < CGRectGetMinY(scr) + sp)
		y = CGRectGetMinY(scr) + sp + sz.height - m.bottom;
	if (y - m.top > CGRectGetMaxY(scr) - sp)
		y = CGRectGetMaxY(scr) - sp + m.top;
	return CGPointMake(x - m.left, y);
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
	ss = MID(rt, "subviews"), n = mak4_count(ss), b = mak4_bounds(rt),
	*rdy = 1;
	for (i = 0; i < n; i++) {
		v = mak4_at(ss, i), f = mak4_frame(v);
		if (MB(v, "isHidden") || MD(v, "alphaValue") <= 0 ||
		    mak4_empty_rect(f) || CGRectEqualToRect(f, b))
			continue;
		if (!CGRectContainsRect(b, f)) {
			*rdy = 0;
			continue;
		}
		if ((a = f.size.width * f.size.height) > best)
			c = f, best = a;
	}
	if (mak4_empty_rect(c))
		c = b, *rdy = 0;
	fl = MB(rt, "isFlipped");
	return (struct PopupMargin){
		fl ? CGRectGetMinY(c) : b.size.height - CGRectGetMaxY(c),
		CGRectGetMinX(c),
		fl ? b.size.height - CGRectGetMaxY(c) : CGRectGetMinY(c),
		b.size.width - CGRectGetMaxX(c)
	};
}
