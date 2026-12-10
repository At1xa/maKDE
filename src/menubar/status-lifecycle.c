#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "status-lifecycle.h"
#include "status-model.h"

#define S(x) sel_registerName(x)
#define C(x) objc_getClass(x)
#define K(o, c) mak4_kind((o), (c))
#define A(p, v) mak4_assign((p), (v))
#define IV(o, f) object_getIvar((o), (f))
#define SIV(o, f, v) object_setIvarWithStrongDefault((o), (f), (v))
#define STR_TR(v, b) \
        MV1((v), "setTranslatesAutoresizingMaskIntoConstraints:", BOOL, (b))
#define CST(s, a) MV1(CLS("NSLayoutConstraint"), (s), id, (a))
#define SBV(w, v) MV1((w), "setStatusBarView:", id, (v))
#define RWC(w, b) MV1((w), "setReleasedWhenClosed:", BOOL, (b))
#define NF() ((void)(active && changed ? (changed(), 0) : 0))
#define C0(h, o, s) ((void (*)(id, SEL))hooks[h].original)((o), (s))
#define C1(h, T, o, s, a) \
        ((void (*)(id, SEL, T))hooks[h].original)((o), (s), (a))
#define TR(i) (active ? lhas((i), F_TRK, F_RST) : NULL)
#define FB(i) lhas((i), F_FB, 0)
#define ISFB(i) (lhas((i), F_FB, F_REM) != NULL)
#define INERT(i) (lhas((i), F_INR, 0) != NULL)
#define AT(e)                                     \
        MV1(MC("NSProcessInfo", "processInfo"),   \
            (e) ? "enableAutomaticTermination:" : \
                  "disableAutomaticTermination:", \
            id, STR("mak4 status window"))

enum {
	H_WIN,
	H_INIT,
	H_WAKE,
	H_SWAKE,
	H_LWAKE,
	H_SREQ,
	H_SCON,
	H_VCON,
	H_REP,
	H_ADJ,
	H_VIS,
	H_VIEW,
	H_NAME,
	H_SNAME,
	H_UNIN,
	H_SAVE,
	H_CELL,
	H_FRAME,
	H_SCR,
	H_CNT
};
enum {
	F_TRK = 1,
	F_INR = 2,
	F_DET = 4,
	F_FB = 8,
	F_RST = 16,
	F_DSP = 32,
	F_REM = 64,
	F_OWN = 128,
	F_CTX = 256,
	F_FRM = 512,
	F_HTR = 1024,
	F_TR = 2048,
	F_REL = 4096,
	F_TALL = F_TRK | F_RST | F_DSP | F_REM | F_OWN | F_CTX | F_FRM |
		F_HTR | F_TR
};
struct lc {
	struct lc *next;
	id item, pub, root, view, model, retired, restore, csts, dw, dv;
	CGRect frame, slot;
	uint64_t identity, sequence;
	unsigned flags;
};
typedef id (*init_fn)(id, SEL, id, double, long, long, id);
extern id NSApp;
static struct mak4_hook hooks[H_CNT], regh;
static Ivar win_iv, view_iv, sc_inv, sc_id, r_cgs, r_win, r_rep;
static ptrdiff_t r_wo, r_po;
static CFMutableSetRef r_ret;
static struct lc *head;
static id stopping, cells;
static void (*changed)(void);
static int active, sizing, cviews, constr;
static char lerr[192];

const char *
mak4_status_lifecycle_error(void)
{
	return lerr;
}
int
mak4_status_requires_window(id v)
{
	return mak4_status_view_requires_window(v);
}
static int
rej(const char *r)
{
	return snprintf(lerr, sizeof(lerr), "%s", r), 0;
}
static void
unflag(int **p)
{
	**p = 0;
}
static void
unstop(id *p)
{
	stopping = *p;
}
static void
uncon(int *p)
{
	constr = *p;
}

static void
lfree(struct lc *n)
{
	id *p[9] = { &n->pub,     &n->root, &n->view, &n->model, &n->retired,
	             &n->restore, &n->csts, &n->dw,   &n->dv };
	int i;
	objc_destroyWeak(&n->item);
	for (i = 0; i < 9; i++)
		mak4_rel(*p[i]);
	free(n);
}

static struct lc *
lfind(id t, int cr)
{
	struct lc **p = &head, *n;
	id c;
	while ((n = *p)) {
		if (!(c = objc_loadWeakRetained(&n->item))) {
			*p = n->next, lfree(n);
			continue;
		}
		CFRelease(c);
		if (c == t)
			return n;
		p = &n->next;
	}
	if (!cr || !t)
		return NULL;
	if (!(n = calloc(1, sizeof(*n))))
		abort();
	return objc_initWeak(&n->item, t), n->next = head, head = n;
}

static struct lc *
lhas(id it, unsigned req, unsigned den)
{
	struct lc *n = it ? lfind(it, 0) : NULL;
	return n && (n->flags & req) == req && !(n->flags & den) ? n : NULL;
}

static void
lprune(void)
{
	struct lc **p = &head, *n;
	id c;
	while ((n = *p)) {
		c = objc_loadWeakRetained(&n->item);
		if (!c || !n->flags)
			mak4_rel(c), *p = n->next, lfree(n);
		else
			CFRelease(c), p = &n->next;
	}
}

static void
lclr(struct lc *n, unsigned extra)
{
	id *p[6] = { &n->pub,     &n->root,    &n->view,
	             &n->retired, &n->restore, &n->csts };
	int i;
	if (!n)
		return;
	if (n->flags & F_FB)
		n->flags &= ~(F_TRK | F_RST | F_DSP | F_OWN | F_FRM | F_HTR |
		              F_TR | extra);
	else
		n->flags &= ~(F_TALL | extra), A(&n->model, 0);
	for (i = 0; i < 6; i++)
		A(p[i], 0);
}

static void
pset(struct lc *n, id *sl, const char *k, id v)
{
	if (sl)
		A(sl, v);
	if (!n->pub)
		return;
	if (v)
		mak4_set(n->pub, STR(k), v);
	else
		MV1(n->pub, "removeObjectForKey:", id, STR(k));
}

static void
dcell(id v)
{
	id c;
	if (cells && K(v, "NSButton") && (c = MID(v, "cell")))
		mak4_del(cells, c);
}

static void
stopnat(id it)
{
	id pv __attribute__((cleanup(unstop))) = stopping;
	int sc = K(it, "NSSceneStatusItem");
	if (!sc && !K(it, "NSLocalStatusItem"))
		return;
	stopping = it, MV(it, "_uninstall");
	if (sc && sc_id && sc_inv)
		SIV(it, sc_id, nil),
			*((BOOL *)((char *)it + ivar_getOffset(sc_inv))) = NO;
}

uint64_t
mak4_status_order_key(void *it, uint64_t w, uint64_t fb)
{
	static uint64_t last;
	const void *k = S("mak4StatusOrderSequence");
	CFNumberRef s;
	uint64_t sq = w ? w : fb;
	if (!it)
		return sq;
	if ((s = (CFNumberRef)mak4_assoc(it, k))) {
		CFNumberGetValue(s, kCFNumberSInt64Type, &sq);
		return sq > last ? (last = sq) : sq;
	}
	if (!sq)
		return 0;
	if (!w && sq <= last)
		sq = last + 1;
	if (sq > last)
		last = sq;
	if (!(s = CFNumberCreate(NULL, kCFNumberSInt64Type, &sq)))
		abort();
	return mak4_setassoc(it, k, (id)s), CFRelease(s), sq;
}

static uint64_t
nextid(void)
{
	const void *k = S("mak4StatusLifecycleNextIdentity");
	uint64_t v = mak4_u64v(mak4_assoc(NSApp, k));
	if (v < UINT64_C(0x100000000))
		v = UINT64_C(0x100000000);
	if (v == INT64_MAX)
		abort();
	return mak4_setassoc(NSApp, k, mak4_u64(v + 1)), v;
}

static struct lc *
track(id it)
{
	struct lc *n;
	id w;
	long num;
	if ((n = TR(it)))
		return n;
	n = lfind(it, 1), n->identity = nextid();
	w = IV(it, win_iv), num = w ? ML(w, "windowNumber") : 0;
	n->sequence = mak4_status_order_key(it, num > 0 ? (uint64_t)num : 0,
	                                    n->identity);
	n->flags = (n->flags & ~(F_REM | F_RST | F_DSP | F_OWN | F_CTX |
	                         F_FRM | F_HTR | F_TR)) |
	           F_TRK;
	A(&n->pub, mak4_dict()),
		pset(n, NULL, "identity", mak4_u64(n->identity));
	return n;
}

static id
scsts(id v)
{
	id sv = mak4_arr(), cs = MID(v, "constraints"), c;
	unsigned long i, n = mak4_count(cs);
	for (i = 0; i < n; i++)
		if (MB((c = mak4_at(cs, i)), "isActive") &&
		    MID(c, "firstItem") == v && !MID(c, "secondItem"))
			mak4_add(sv, c);
	return sv;
}

static void
rlayout(id v, struct lc *n, id cs, const CGRect *f)
{
	if (n && (n->flags & F_HTR))
		STR_TR(v, (n->flags & F_TR) != 0);
	if (f)
		mak4_setframe(v, *f);
	CST("activateConstraints:", cs);
}

static void
dispback(id it)
{
	struct lc *n = TR(it);
	id w = n ? n->retired : 0;
	if (!w || (n->flags & F_DSP))
		return;
	n->flags |= F_DSP, CFRetain(w);
	if (mak4_try_block(
		    ^{
		      if ((n->model ? mak4_status_model_dispose(it, w) :
		                      mak4_status_dispose_backings(it, w)) &&
		          (!(n->flags & F_CTX) ||
		           mak4_status_model_attach(w, n->root)))
			      pset(n, &n->retired, "retiredWindow", 0);
		    },
		    NULL)) {
		if (n->flags & F_CTX)
			mak4_status_model_detach(w);
		fprintf(stderr, "Status backing disposal failed\n");
	}
	CFRelease(w), n->flags &= ~F_DSP;
}

static void
syncitem(id it)
{
	struct lc *n = TR(it);
	int u = 0, *g __attribute__((cleanup(unflag))) = &u, ctx;
	id cnt, btn, rt;
	CGRect f;
	CGFloat w, th;
	if (!n || sizing || (n->flags & F_REM))
		return;
	g = &sizing, sizing = 1;
	cnt = MID(it, "view"), btn = cnt ? 0 : MID(it, "button");
	if (!cnt && !(cnt = btn))
		return;
	if (n->view != cnt) {
		ctx = mak4_status_requires_window(cnt);
		if (n->view)
			rlayout(n->view, n, n->csts, NULL),
				A(&n->csts, scsts(ctx ? 0 : cnt)),
				CST("deactivateConstraints:", n->csts);
		dcell(n->view), MV(n->root, "removeFromSuperview");
		A(&n->view, cnt), n->frame = mak4_frame(cnt),
				  n->flags |= F_FRM;
		if (btn)
			n->flags &= ~(F_HTR | F_TR);
		else
			n->flags = (n->flags & ~F_TR) | F_HTR |
			           (MB(cnt, "translatesAutoresizingMaskIntoCon"
			                    "straints") ?
			                    F_TR :
			                    0);
		if (!ctx)
			STR_TR(cnt, YES);
		if (btn)
			rt = MSG1(id, MC("NSView", "alloc"),
			          "initWithFrame:", CGRect,
			          CGRectMake(0, 0, 22, 22)),
			MV1(rt, "addSubview:", id, btn),
			mak4_set(cells, MID(btn, "cell"), it),
			pset(n, &n->root, "root", rt), CFRelease(rt);
		else
			pset(n, &n->root, "root", cnt);
	}
	rt = n->root;
	if (btn) {
		STR_TR(btn, YES);
		if (MID(btn, "superview") != rt)
			MV1(rt, "addSubview:", id, btn);
	}
	if (!((th = MSG(CGFloat, MID(it, "statusBar"), "thickness")) > 0))
		th = 22;
	w = MSG(CGFloat, it, "length");
	w = w == -2.0 ?
	            th :
	    w == -1.0 ?
	            (btn ? MSG(CGSize, MID(btn, "cell"), "cellSize").width :
	                   mak4_frame(cnt).size.width) :
	            w;
	f = CGRectMake(0, 0, w > 0 ? w : 1,
	               btn ? th : mak4_frame(cnt).size.height);
	if (!CGSizeEqualToSize(mak4_frame(rt).size, f.size))
		MV1(rt, "setFrameSize:", CGSize, f.size);
	if (btn && !CGRectEqualToRect(mak4_frame(btn), f))
		mak4_setframe(btn, f);
}

static int restoreitems(id);
static void
r_one(id it)
{
	restoreitems(MSG1(id, CLS("NSArray"), "arrayWithObject:", id, it)),
		NF();
}

static id
h_win(id s, SEL c, id it)
{
	return mak4_mainthread() && constr && active ?
	               (MV(s, "release"), (id)0) :
	               ((id (*)(id, SEL, id))hooks[H_WIN].original)(s, c, it);
}

static int
inh_init(Class cls)
{
	Class b = C("NSStatusItem");
	Method *ms;
	const char *nm;
	unsigned n, i;
	int ok;
	for (; cls && cls != b; cls = class_getSuperclass(cls)) {
		if (cls == C("NSStatusItemReplicant"))
			return 0;
		if (cls == C("NSSceneStatusItem") ||
		    cls == C("NSLocalStatusItem"))
			continue;
		ms = class_copyMethodList(cls, &n);
		for (ok = 1, i = 0; i < n; i++)
			nm = sel_getName(method_getName(ms[i])),
			ok &= strncmp(nm, "init", 4) &&
			      strncmp(nm, "_init", 5);
		free(ms);
		if (!ok)
			return 0;
	}
	return cls == b;
}

static id
h_init(id s, SEL c, id bar, double l, long p, long o, id act)
{
	id it;
	int tk;
	if (!mak4_mainthread())
		return ((init_fn)hooks[H_INIT].original)(s, c, bar, l, p, o,
		                                         act);
	tk = active && !act && inh_init(object_getClass(s));
	{
		int pv __attribute__((cleanup(uncon))) = constr;
		constr = tk;
		it = ((init_fn)hooks[H_INIT].original)(s, c, bar, l, p, o,
		                                       act);
	}
	if (tk && it && !IV(it, win_iv))
		track(it);
	return it;
}

#define SCRET(i)                                                       \
        ((mak4_mainthread() && (i) == stopping) || TR(i) || ISFB(i) || \
         INERT(i))
#define WKH(f, h)                                 \
        static void f(id a, SEL s)                \
        {                                         \
                if (TR(a) || ISFB(a) || INERT(a)) \
                        NF();                     \
                else                              \
                        C0(h, a, s);              \
        }
#define NFH(f, h, T)                    \
        static void f(id a, SEL s, T v) \
        {                               \
                C1(h, T, a, s, v);      \
                NF();                   \
        }
WKH(h_wake, H_WAKE)
WKH(h_swake, H_SWAKE)
WKH(h_lwake, H_LWAKE)
NFH(h_vis, H_VIS, BOOL)
NFH(h_name, H_NAME, id)
NFH(h_sname, H_SNAME, id)

static void
h_sreq(id a, SEL s)
{
	if (!SCRET(a))
		C0(H_SREQ, a, s);
}
static void
h_save(id a, SEL s)
{
	if (!TR(a) && !ISFB(a))
		C0(H_SAVE, a, s);
}
static BOOL
h_scon(id s, SEL c, id sc)
{
	int h = c == method_getName(hooks[H_SCON].method) ? H_SCON : H_VCON;
	return !SCRET(s) &&
	       ((BOOL (*)(id, SEL, id))hooks[h].original)(s, c, sc);
}
static void
h_rep(id s, SEL c)
{
	if (TR(s) || ISFB(s))
		return;
	if (INERT(s))
		MV(s, "_removeAllReplicants");
	else
		C0(H_REP, s, c);
}
static void
h_adj(id s, SEL c)
{
	if (TR(s)) {
		syncitem(s);
		if (!sizing)
			NF();
	} else if (ISFB(s)) {
		NF();
	} else {
		C0(H_ADJ, s, c);
	}
}

static void
h_setv(id s, SEL c, id v)
{
	struct lc *n;
	id md;
	C1(H_VIEW, id, s, c, v);
	if (!(n = TR(s)))
		return;
	if (v && !cviews) {
		syncitem(s), r_one(s);
		return;
	}
	if (v && mak4_status_requires_window(v) && !n->model) {
		if (!(md = mak4_status_model_create(s))) {
			syncitem(s), r_one(s);
			return;
		}
		A(&n->model, md), n->flags |= F_OWN;
	}
	syncitem(s);
	if ((n = TR(s)) && n->model) {
		n->flags = mak4_status_requires_window(v) ?
		                   (n->flags | F_CTX) :
		                   (n->flags & ~F_CTX);
		mak4_status_model_detach(n->model);
		if (n->flags & F_CTX) {
			if (!mak4_status_model_attach(n->model, n->root)) {
				r_one(s);
				return;
			}
			if (n->slot.size.width > 0 && n->slot.size.height > 0)
				mak4_status_model_place(
					n->model, n->slot.origin.x,
					n->slot.origin.y, n->slot.size.width,
					n->slot.size.height);
		}
	}
	NF();
}

static void
h_unin(id s, SEL c)
{
	struct lc *n;
	if (mak4_mainthread() && s == stopping) {
		C0(H_UNIN, s, c);
		return;
	}
	if ((n = TR(s)))
		mak4_status_model_detach(n->model), A(&n->model, 0),
			pset(n, &n->retired, "retiredWindow", 0),
			n->flags |= F_REM, NF();
	else if ((n = FB(s)))
		mak4_status_model_detach(n->model),
			mak4_status_model_forget(n->model), n->flags |= F_REM,
			NF();
	C0(H_UNIN, s, c);
	if ((n = lfind(s, 0))) {
		n->flags &= ~F_INR;
		if (n->flags & F_DET)
			n->flags &= ~F_DET, A(&n->dw, 0), A(&n->dv, 0), AT(1);
	}
}

static id
h_cell(id s, SEL c)
{
	id i = active && cells ? MSG1(id, cells, "objectForKey:", id, s) : 0;
	return i ? i : ((id (*)(id, SEL))hooks[H_CELL].original)(s, c);
}
static CGRect
h_frame(id s, SEL c)
{
	struct lc *n = TR(s);
	return (n || (n = FB(s))) ?
	               n->slot :
	               ((CGRect (*)(id, SEL))hooks[H_FRAME].original)(s, c);
}
static id
h_scr(id s, SEL c)
{
	struct lc *n = TR(s);
	return (n || (n = FB(s))) ?
	               mak4_screen_for_rect(n->slot) :
	               ((id (*)(id, SEL))hooks[H_SCR].original)(s, c);
}

static int
resf(void)
{
	Class cs[2] = { C("NSStatusItem"), C("NSSceneStatusItem") };
	struct mak4_ivar_desc sc[2] = {
		{ 1, "_invalid", "B", 0, &sc_inv, NULL },
		{ 1, "_sceneIdentifier", "@\"NSString\"", 0, &sc_id, NULL },
	};
	if (!mak4_status_contract())
		return rej("native item fields or window accessor contract");
	win_iv = class_getInstanceVariable(cs[0], "_fWindow");
	view_iv = class_getInstanceVariable(cs[0], "_fView");
	return mak4_bind_ivars(cs, sc, 2) ?
	               1 :
	               rej("native scene fields contract");
}

int
mak4_status_lifecycle_hook(void (*cb)(void), int custom)
{
	static const struct {
		const char *c, *s, *e;
		IMP f;
	} tab[H_CNT] = {
		{ "NSStatusBarWindow", "initForStatusItem:", "@24@0:8@16",
		  (IMP)h_win },
		{ "NSStatusItem",
		  "_initWithStatusBar:length:priority:systemInsertOrder:"
		  "activeItem:",
		  "@56@0:8@16d24q32q40@48", (IMP)h_init },
		{ "NSStatusItem", "_wakeStatusItem", "v16@0:8", (IMP)h_wake },
		{ "NSSceneStatusItem", "_wakeStatusItem", "v16@0:8",
		  (IMP)h_swake },
		{ "NSLocalStatusItem", "_wakeStatusItem", "v16@0:8",
		  (IMP)h_lwake },
		{ "NSSceneStatusItem", "_requestScene", "v16@0:8",
		  (IMP)h_sreq },
		{ "NSSceneStatusItem", "_connectScene:", "B24@0:8@16",
		  (IMP)h_scon },
		{ "NSSceneStatusItem",
		  "_connectVariantViewScene:", "B24@0:8@16", (IMP)h_scon },
		{ "NSStatusItem", "_updateReplicants", "v16@0:8", (IMP)h_rep },
		{ "NSStatusItem", "_adjustLength", "v16@0:8", (IMP)h_adj },
		{ "NSStatusItem", "setVisible:", "v20@0:8B16", (IMP)h_vis },
		{ "NSStatusItem", "setView:", "v24@0:8@16", (IMP)h_setv },
		{ "NSStatusItem", "setAutosaveName:", "v24@0:8@16",
		  (IMP)h_name },
		{ "NSSceneStatusItem", "setAutosaveName:", "v24@0:8@16",
		  (IMP)h_sname },
		{ "NSStatusItem", "_uninstall", "v16@0:8", (IMP)h_unin },
		{ "NSStatusItem", "_autosavePosition", "v16@0:8",
		  (IMP)h_save },
		{ "NSStatusBarButtonCell", "_statusItem", "@16@0:8",
		  (IMP)h_cell },
		{ "NSStatusItem", "_approximatedWindowFrame",
		  "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8", (IMP)h_frame },
		{ "NSStatusItem", "screen", "@16@0:8", (IMP)h_scr },
	};
	Method ms[H_CNT], m;
	Class cls;
	SEL s;
	int i;
	lerr[0] = 0;
	if (!resf())
		return 0;
	for (i = 0; i < H_CNT; ++i) {
		cls = C(tab[i].c), s = S(tab[i].s);
		m = cls ? class_getInstanceMethod(cls, s) : NULL;
		if (!m || strcmp(method_getTypeEncoding(m), tab[i].e))
			return snprintf(lerr, sizeof(lerr),
			                "%s %s encoding %s",
			                cls ? class_getName(cls) : tab[i].c,
			                tab[i].s,
			                m ? method_getTypeEncoding(m) :
			                    "missing"),
			       0;
		if (i != H_WAKE &&
		    class_getInstanceMethod(class_getSuperclass(cls), s) == m)
			return snprintf(lerr, sizeof(lerr),
			                "%s %s unexpectedly inherited",
			                class_getName(cls), tab[i].s),
			       0;
		ms[i] = m;
	}
	if (!cells)
		cells = MID(MC("NSMapTable", "weakToWeakObjectsMapTable"),
		            "retain");
	for (i = 0; i < H_CNT; ++i)
		mak4_hook_install(&hooks[i], ms[i], tab[i].f);
	return changed = cb, cviews = custom, active = 1;
}

id
mak4_status_lifecycle_items(void)
{
	id out = mak4_arr(), c;
	struct lc **p = &head, *n;
	while ((n = *p)) {
		if (!(c = objc_loadWeakRetained(&n->item))) {
			*p = n->next, lfree(n);
			continue;
		}
		if ((n->flags & F_TRK) && !(n->flags & F_REM))
			mak4_add(out, c);
		CFRelease(c), p = &n->next;
	}
	return out;
}

void
mak4_status_lifecycle_place(id it, CGRect f)
{
	struct lc *n = TR(it);
	if ((!n && !(n = FB(it))) || !isfinite(f.origin.x) ||
	    !isfinite(f.origin.y) || !isfinite(f.size.width) ||
	    !isfinite(f.size.height) || f.size.width <= 0 ||
	    f.size.height <= 0)
		return;
	n->slot = f;
	mak4_status_model_place(n->model, f.origin.x, f.origin.y, f.size.width,
	                        f.size.height);
}

int
mak4_status_lifecycle_retire(id it)
{
	id w, cnt, cs;
	int cust, ctx;
	struct lc *n;
	if (!active)
		return 0;
	if (!mak4_mainthread())
		return rej("retirement outside main thread");
	if (TR(it))
		return rej("item already retired");
	w = IV(it, win_iv), cnt = MID(it, "view"), cust = cnt != 0;
	if (cnt && !cviews)
		return rej("custom view retirement disabled");
	if (!cnt)
		cnt = MID(it, "button");
	if (!w || !cnt)
		return rej("missing native window or content");
	ctx = mak4_status_requires_window(cnt);
	if ((cust || ctx) && !mak4_status_model_hold(w))
		return rej("native window model hold contract");
	cs = scsts(ctx ? 0 : cnt), mak4_ar((id)CFRetain(w));
	if (mak4_try_block(
		    ^{
		      struct lc *r;
		      stopnat(it), CST("deactivateConstraints:", cs),
			      SBV(w, 0);
		      r = track(it), A(&r->csts, cs);
		      r->flags |= (cust ? F_OWN : 0) | (ctx ? F_CTX : 0);
		      if (cust || ctx)
			      A(&r->model, w);
		      syncitem(it), MV(it, "_removeAllReplicants");
		      SIV(it, win_iv, 0), MV(w, "close");
		    },
		    NULL)) {
		if ((n = lfind(it, 0)))
			n->flags |= F_RST;
		SIV(it, win_iv, w);
		if (cust || ctx)
			mak4_status_model_awake(w);
		MV(cnt, "removeFromSuperview"), SBV(w, cnt);
		rlayout(cnt, n, cs, NULL), MV(it, "_wakeStatusItem");
		dcell(cnt);
		if (n)
			lclr(n, 0), lprune();
		if (cust || ctx)
			mak4_status_model_forget(w);
		fprintf(stderr, "Status retirement failed\n");
		return rej("exception retiring native item");
	}
	pset(TR(it), &TR(it)->retired, "retiredWindow", w), dispback(it);
	if (ctx && !mak4_status_model_context(w))
		return r_one(it), rej("windowless model context attachment");
	return lerr[0] = 0, NF(), 1;
}

int
mak4_status_lifecycle_inert(id it)
{
	struct lc *n;
	id w, v;
	BOOL sh, rel;
	__block int done = 0;
	if (!active || !it)
		return 0;
	n = lfind(it, 1), n->flags |= F_INR, MV(it, "_removeAllReplicants");
	w = IV(it, win_iv);
	if (!w || (n->flags & F_DET) ||
	    !(v = MID(it, "view") ? MID(it, "view") : MID(it, "button")) ||
	    !mak4_responds(w, "setStatusBarView:"))
		return 1;
	sh = MB(w, "isVisible"), rel = MB(w, "isReleasedWhenClosed");
	mak4_ar((id)CFRetain(w));
	if (mak4_try_block(
		    ^{
		      struct lc *rc;
		      stopnat(it), RWC(w, NO), SIV(it, win_iv, 0), SBV(w, 0);
		      MV(w, "close");
		      if (mak4_status_window_term(it, w) != 1)
			      return;
		      AT(0), rc = lfind(it, 1), A(&rc->dw, w), A(&rc->dv, v);
		      rc->flags |= F_DET, done = 1;
		    },
		    NULL))
		fprintf(stderr, "Status inert window failed\n");
	if (done)
		return 1;
	SIV(it, win_iv, w), RWC(w, rel), SBV(w, v);
	if (sh)
		MV1(w, "orderFront:", id, 0);
	return 1;
}

int
mak4_status_lifecycle_active(id it)
{
	struct lc *n = it ? lfind(it, 0) : NULL;
	int was = n && (n->flags & F_INR);
	id w, v;
	CGRect f;
	__block id fr = 0;
	if (was)
		n->flags &= ~F_INR;
	if (!n || !(n->flags & F_DET)) {
		if (was && IV(it, win_iv))
			MV(it, "_wakeStatusItem");
		return 1;
	}
	w = mak4_ar((id)CFRetain(n->dw)), v = mak4_ar((id)CFRetain(n->dv));
	f = mak4_frame(v);
	if (mak4_try_block(
		    ^{
		      if (!(fr = mak4_ar(MSG1(id,
		                              MC("NSStatusBarWindow", "alloc"),
		                              "initForStatusItem:", id, it))))
			      return;
		      MV1(fr, "setTitle:", id, MID(w, "title"));
		      SIV(it, win_iv, fr), SBV(fr, v);
		      if (MSG(CGFloat, it, "length") == -1.0)
			      mak4_setframe(v, f);
		      MV(it, "_adjustLength"), MV(it, "_wakeStatusItem");
		    },
		    NULL))
		fprintf(stderr, "Status inert window failed\n");
	if (fr && MID(fr, "statusItem") == it && ML(fr, "windowNumber") > 0)
		return n->flags &= ~F_DET, A(&n->dw, 0), A(&n->dv, 0), AT(1),
		       1;
	n->flags |= F_INR;
	if (!fr)
		return 0;
	if (mak4_try_block(
		    ^{
		      stopnat(it), MV(it, "_removeAllReplicants"), SBV(fr, 0);
		      RWC(fr, NO), MV(fr, "close");
		    },
		    NULL))
		fprintf(stderr, "Status inert window failed\n");
	return SIV(it, win_iv, 0), 0;
}

id
mak4_status_lifecycle_state(id it)
{
	struct lc *n;
	dispback(it), syncitem(it);
	return (n = TR(it)) ? n->pub : 0;
}

int
mak4_status_lifecycle_info(id it, id *rt, id *vw, uint64_t *io, uint64_t *so)
{
	struct lc *n;
	dispback(it), syncitem(it);
	if (!(n = TR(it)) || !n->root)
		return 0;
	if (rt)
		*rt = n->root;
	if (vw)
		*vw = n->view;
	if (io)
		*io = n->identity;
	if (so)
		*so = n->sequence;
	return 1;
}

static void
rwork(void *ctx)
{
	id ls = ctx, it, w, v;
	unsigned long j, cnt = mak4_count(ls);
	struct lc *n;
	CGRect f;
	for (j = 0; j < cnt; j++) {
		it = mak4_at(ls, j), n = lfind(it, 0);
		w = n->model ?
		            n->model :
		            mak4_ar(MSG1(id, MC("NSStatusBarWindow", "alloc"),
		                         "initForStatusItem:", id, it));
		if (!w)
			mak4_raise(STR("Mak4StatusRestore"),
			           "Cannot allocate native status window");
		A(&n->restore, w);
	}
	for (j = 0; j < cnt; j++) {
		it = mak4_at(ls, j), n = lfind(it, 0), f = n->frame;
		n->flags |= F_RST, w = n->restore;
		v = n->view ? n->view : IV(it, view_iv);
		SIV(it, win_iv, w);
		if (n->model)
			mak4_status_model_awake(w);
		MV(v, "removeFromSuperview");
		if (n->flags & F_FRM) {
			if (!(n->flags & F_OWN))
				f.size.width = mak4_frame(v).size.width;
			mak4_setframe(v, f);
		}
		SBV(w, v);
		rlayout(v, n, n->csts,
		        MSG(CGFloat, it, "length") == -1.0 &&
		                        (n->flags & F_FRM) ?
		                &f :
		                NULL);
	}
	for (j = 0; j < cnt; j++)
		it = mak4_at(ls, j), C0(H_ADJ, it, S("_adjustLength")),
		MV(it, "_wakeStatusItem");
}

static int
restoreitems(id ls)
{
	unsigned long i, cnt = mak4_count(ls);
	id it, w, v;
	struct lc *n;
	if (mak4_try(rwork, ls)) {
		for (i = 0; i < cnt; i++) {
			it = mak4_at(ls, i);
			if (!(n = lfind(it, 0)) || !(w = n->restore))
				continue;
			stopnat(it), v = n->view ? n->view : IV(it, view_iv);
			MV(it, "_removeAllReplicants"), SBV(w, 0);
			CST("deactivateConstraints:", n->csts);
			if (!(n->flags & F_CTX))
				STR_TR(v, YES);
			MV(v, "removeFromSuperview");
			if (n->model)
				mak4_status_model_pause(w);
			MV(w, "close"), SIV(it, win_iv, 0), n->flags &= ~F_RST;
			pset(n, &n->retired, "retiredWindow", w), dispback(it);
			A(&n->restore, 0), syncitem(it);
		}
		return fprintf(stderr, "Status restoration failed\n"), 0;
	}
	for (i = 0; i < cnt; i++) {
		if (!(n = lfind(mak4_at(ls, i), 0)))
			continue;
		mak4_status_model_forget(n->model), dcell(n->view);
		lclr(n, 0);
	}
	return lprune(), 1;
}

int
mak4_status_lifecycle_unhook(void)
{
	id det = mak4_arr(), c;
	struct lc *n;
	unsigned long k, nd;
	int ok = 1, hfb = 0, i;
	if (!restoreitems(mak4_status_lifecycle_items()))
		return 0;
	for (n = head; n; n = n->next)
		if ((n->flags & F_DET) &&
		    (c = objc_loadWeakRetained(&n->item)))
			mak4_add(det, c), CFRelease(c);
	for (k = 0, nd = mak4_count(det); k < nd; k++)
		ok &= mak4_status_lifecycle_active(mak4_at(det, k));
	if (!ok)
		return 0;
	for (n = head; n; n = n->next)
		hfb |= (n->flags & F_FB) != 0, lclr(n, F_INR);
	if (!hfb)
		mak4_status_model_unhook();
	active = 0, changed = NULL;
	if (cells)
		MV(cells, "removeAllObjects");
	for (i = H_CNT - 1; i >= 0; --i)
		mak4_hook_remove(&hooks[i]);
	return lprune(), 1;
}

void
mak4_status_lifecycle_clear(void)
{
	struct lc *n;
	A(&cells, 0);
	for (n = head; n; n = n->next)
		lclr(n, F_INR);
	lprune();
	if (!regh.method && r_ret)
		CFRelease(r_ret), r_ret = NULL;
}

int
mak4_status_lifecycle_retire_fallback(id it, id w, id rt, int ctx,
                                      uint64_t *io)
{
	struct lc *n;
	BOOL sv;
	__block int done = 0;
	if (!mak4_mainthread() || !resf() || !K(it, "NSStatusItem") ||
	    !K(w, "NSStatusBarWindow"))
		return 0;
	if ((n = FB(it)))
		return io ? (*io = n->identity, 1) : 1;
	if (!mak4_status_model_hold(w))
		return 0;
	sv = MB(w, "isReleasedWhenClosed"), mak4_ar((id)CFRetain(w));
	if (mak4_try_block(
		    ^{
		      RWC(w, NO), stopnat(it), MV(it, "_removeAllReplicants");
		      SIV(it, win_iv, 0), MV1(w, "orderOut:", id, 0);
		      MV(w, "close");
		      if (mak4_status_model_dispose(it, w) &&
		          (!ctx || mak4_status_model_attach(w, rt)))
			      done = 1;
		    },
		    NULL) ||
	    !done || ML(w, "windowNumber") != -1 ||
	    (ctx && !mak4_status_model_context(w)))
		return mak4_status_model_detach(w), SIV(it, win_iv, w),
		       mak4_status_model_awake(w), RWC(w, sv),
		       mak4_status_model_forget(w), 0;
	n = lfind(it, 1), A(&n->model, w), n->identity = nextid();
	n->flags = (n->flags & ~(F_REM | F_REL | F_CTX)) | F_FB |
	           (sv ? F_REL : 0) | (ctx ? F_CTX : 0);
	return io ? (*io = n->identity, 1) : 1;
}

int
mak4_status_lifecycle_restore_fallback(id it, id w, int rem)
{
	struct lc *n = FB(it);
	int gone = !it || rem || (n && (n->flags & F_REM));
	int had = n != NULL, rel = n && (n->flags & F_REL);
	id win = w ? w : (n ? mak4_ar((id)CFRetain(n->model)) : 0);
	if (n)
		n->flags &= ~(F_FB | F_REM | F_REL | F_CTX), A(&n->model, 0),
			lprune();
	if (!win)
		return 0;
	mak4_status_model_detach(win);
	if (gone || !resf())
		return mak4_status_model_forget(win), 0;
	SIV(it, win_iv, win), mak4_status_model_awake(win);
	if (had)
		RWC(win, rel);
	return mak4_status_model_forget(win), 1;
}

void
mak4_status_lifecycle_wake_fallback(id it)
{
	if (!it)
		return;
	if (hooks[H_ADJ].method && hooks[H_ADJ].original)
		C0(H_ADJ, it, S("_adjustLength"));
	else
		MV(it, "_adjustLength");
	MV(it, "_wakeStatusItem");
}

int
mak4_status_lifecycle_fallback_removed(id it)
{
	return lhas(it, F_FB | F_REM, 0) != NULL;
}

static uint32_t
u32at(id o, ptrdiff_t off)
{
	uint32_t v;
	return memcpy(&v, (const char *)o + off, 4), v;
}

static void
r_setinst(id s, SEL c, BOOL v)
{
	if (v && r_ret &&
	    (CFSetContainsValue(r_ret,
	                        (const void *)(uintptr_t)u32at(s, r_wo)) ||
	     CFSetContainsValue(r_ret,
	                        (const void *)(uintptr_t)u32at(s, r_po))))
		v = NO;
	((void (*)(id, SEL, BOOL))regh.original)(s, c, v);
}

int
mak4_status_registration_hook(void)
{
	Class cs[2] = { C("NSCGSStatusItem"), C("NSLocalStatusItem") };
	struct mak4_ivar_desc iv[5] = {
		{ 0, "_windowID", "I", 0, NULL, &r_wo },
		{ 0, "_parentWindowID", "I", 0, NULL, &r_po },
		{ 1, "_cgsItem", "@\"NSCGSStatusItem\"", 0, &r_cgs, NULL },
		{ 1, "_fWindow", "@\"NSStatusBarWindow\"", 0, &r_win, NULL },
		{ 1, "_replicants", "@\"NSSet\"", 0, &r_rep, NULL },
	};
	if (!mak4_bind_ivars(cs, iv, 5))
		return 0;
	if (!r_ret)
		r_ret = CFSetCreateMutable(NULL, 0, NULL);
	if (regh.method)
		return 1;
	return mak4_hook_admit(&regh, "NSCGSStatusItem",
	                       "setInstalled:", "v20@0:8B16", 0, 0,
	                       (IMP)r_setinst);
}

void
mak4_status_registration_unhook(void)
{
	mak4_hook_remove(&regh);
}

static void
r_inst(id it, BOOL v)
{
	id rs = MID(IV(it, r_rep), "allObjects"), cgs, r;
	unsigned long i, n = mak4_count(rs);
	for (i = 0; i <= n; i++)
		if (K((r = i ? mak4_at(rs, i - 1) : it),
		      "NSLocalStatusItem") &&
		    (cgs = IV(r, r_cgs)))
			((void (*)(id, SEL, BOOL))regh.original)(
				cgs, S("setInstalled:"), v);
}

void
mak4_status_registration_closed(id w, id it)
{
	const void *k = S("mak4MenubarStatusClosedItems");
	id cl = mak4_assoc(w, k);
	if (!cl)
		cl = mak4_weakset(), mak4_setassoc(w, k, cl);
	if (it)
		mak4_add(cl, it);
}

static long
r_wn(id it)
{
	id w;
	return regh.method && r_ret && K(it, "NSLocalStatusItem") &&
	                       (w = IV(it, r_win)) ?
	               ML(w, "windowNumber") :
	               0;
}

int
mak4_status_registration_retire(id it)
{
	long w = r_wn(it);
	if (w <= 0)
		return 0;
	return CFSetAddValue(r_ret, (const void *)(uintptr_t)w),
	       r_inst(it, NO), 1;
}

void
mak4_status_registration_restore(id it)
{
	long w = r_wn(it);
	if (w > 0 && CFSetContainsValue(r_ret, (const void *)(uintptr_t)w))
		CFSetRemoveValue(r_ret, (const void *)(uintptr_t)w),
			r_inst(it, MB(it, "isVisible"));
}
