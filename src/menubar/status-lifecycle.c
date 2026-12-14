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

#define NF() ((void)(active && changed ? (changed(), 0) : 0))
#define C0(h, o, s) ((void (*)(id, SEL))hooks[h].original)((o), (s))
#define C1(h, T, o, s, a) \
        ((void (*)(id, SEL, T))hooks[h].original)((o), (s), (a))
#define HK(c, s, e, o, f) { (c), (s), (e), 0, (o), (IMP)(f) }
#define TR(i) (active ? lhas((i), F_TRK, F_RST) : NULL)
#define TRFB(i) (TR(i) ? TR(i) : lhas(i, F_FB, 0))
#define ISFB(i) (lhas((i), F_FB, F_REM) != NULL)
#define INERT(i) (lhas((i), F_INR, 0) != NULL)
#define RONE(i)                                                               \
        (restoreitems(MSG1(id, CLS("NSArray"), "arrayWithObject:", id, (i))), \
         NF())
#define LSYNC(i) (dispback(i), syncitem(i), TR(i))
#define RKEY(w) ((const void *)(uintptr_t)(w))
#define SI "NSStatusItem"
#define SC "NSSceneStatusItem"
#define LC "NSLocalStatusItem"
#define SBW "NSStatusBarWindow"
#define V16 "v16@0:8"
#define V24 "v24@0:8@16"
#define B24 "B24@0:8@16"
#define H_WIN 0
#define H_INIT 1
#define H_WAKE 2
#define H_SWAKE 3
#define H_LWAKE 4
#define H_SREQ 5
#define H_SCON 6
#define H_VCON 7
#define H_REP 8
#define H_ADJ 9
#define H_VIS 10
#define H_VIEW 11
#define H_NAME 12
#define H_SNAME 13
#define H_UNIN 14
#define H_SAVE 15
#define H_CELL 16
#define H_FRAME 17
#define H_SCR 18
#define H_CNT 19
#define F_TRK 1u
#define F_INR 2u
#define F_DET 4u
#define F_FB 8u
#define F_RST 16u
#define F_DSP 32u
#define F_REM 64u
#define F_OWN 128u
#define F_CTX 256u
#define F_FRM 512u
#define F_HTR 1024u
#define F_TR 2048u
#define F_REL 4096u
#define F_TALL \
        (F_TRK | F_RST | F_DSP | F_REM | F_OWN | F_CTX | F_FRM | F_HTR | F_TR)

struct lc {
	struct lc *next;
	id raw_item, item, pub, root, view, retired, restore, csts, model, dw,
		dv;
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
	snprintf(lerr, sizeof(lerr), "%s", r);
	return 0;
}
struct icln {
	int *p, v;
};
static void
unint(struct icln *s)
{
	*s->p = s->v;
}
static void
unstop(id *p)
{
	stopping = *p;
}
static int
ltry(const char *msg, void (^fn)(void))
{
	int t = mak4_try_block(fn, NULL);
	if (t && msg)
		fprintf(stderr, "Status %s failed\n", msg);
	return t;
}
static void
lc_free_node(struct lc *n)
{
	objc_destroyWeak(&n->item);
	mak4_rel(n->pub);
	mak4_rel(n->root);
	mak4_rel(n->view);
	mak4_rel(n->retired);
	mak4_rel(n->restore);
	mak4_rel(n->csts);
	mak4_rel(n->model);
	mak4_rel(n->dw);
	mak4_rel(n->dv);
	free(n);
}

static struct lc *
lwalk(id match, int cr, unsigned req, unsigned den, int prune, id out)
{
	struct lc **p = &head, *n;
	id c;
	if (match && !prune && !out) {
		while ((n = *p)) {
			if (n->raw_item != match) {
				p = &n->next;
				continue;
			}
			c = objc_loadWeakRetained(&n->item);
			if (!c) {
				*p = n->next;
				lc_free_node(n);
				continue;
			}
			CFRelease(c);
			return n;
		}
	} else {
		while ((n = *p)) {
			c = objc_loadWeakRetained(&n->item);
			if (!c || (prune && !n->flags)) {
				mak4_rel(c);
				*p = n->next;
				lc_free_node(n);
				continue;
			}
			if (match && c == match) {
				CFRelease(c);
				return n;
			}
			if (out && (n->flags & req) == req &&
			    !(n->flags & den))
				mak4_add(out, c);
			CFRelease(c);
			p = &n->next;
		}
	}
	if (!cr || !match)
		return NULL;
	if (!(n = calloc(1, sizeof(*n))))
		abort();
	n->raw_item = match;
	objc_initWeak(&n->item, match);
	n->next = head;
	return head = n;
}
#define lfind(t, cr) lwalk((t), (cr), 0, 0, 0, 0)
#define lprune() ((void)lwalk(0, 0, 0, 0, 1, 0))
static struct lc *
lhas(id it, unsigned req, unsigned den)
{
	struct lc *n = it ? lfind(it, 0) : NULL;
	return n && (n->flags & req) == req && !(n->flags & den) ? n : NULL;
}
static void
lclr(struct lc *n, unsigned extra)
{
	if (!n)
		return;
	n->flags &=
		~((n->flags & F_FB ? (F_TALL & ~(F_REM | F_CTX)) :
		                     (mak4_assign((&n->model), 0), F_TALL)) |
		  extra);
	mak4_assign(&n->pub, 0);
	mak4_assign(&n->root, 0);
	mak4_assign(&n->view, 0);
	mak4_assign(&n->retired, 0);
	mak4_assign(&n->restore, 0);
	mak4_assign(&n->csts, 0);
}
#define CLR_DET(n)                                         \
        ((n)->flags &= ~F_DET, mak4_assign((&(n)->dw), 0), \
         mak4_assign((&(n)->dv), 0),                       \
         MV1(MC("NSProcessInfo", "processInfo"),           \
             "enableAutomaticTermination:", id, STR("mak4 status window")))
static void
pset(struct lc *n, id *sl, const char *k, id v)
{
	if (sl)
		mak4_assign(sl, v);
	if (n->pub)
		v ? mak4_set(n->pub, STR(k), v) :
		    MV1(n->pub, "removeObjectForKey:", id, STR(k));
}
static void
dcell(id v)
{
	id c;
	if (cells && mak4_kind(v, "NSButton") && (c = MID(v, "cell")))
		mak4_del(cells, c);
}
static void
stopnat(id it)
{
	id pv __attribute__((cleanup(unstop))) = stopping;
	int sc = mak4_kind(it, SC);
	if (!sc && !mak4_kind(it, LC))
		return;
	stopping = it;
	MV(it, "_uninstall");
	if (sc && sc_id && sc_inv) {
		object_setIvarWithStrongDefault(it, sc_id, nil);
		*((BOOL *)((char *)it + ivar_getOffset(sc_inv))) = NO;
	}
}
static void
detach_win(id it, id w, int clear_bv, int order_out)
{
	stopnat(it);
	MV(it, "_removeAllReplicants");
	if (clear_bv)
		MV1(w, "setStatusBarView:", id, 0);
	object_setIvarWithStrongDefault(it, win_iv, 0);
	if (order_out)
		MV1(w, "orderOut:", id, 0);
	MV(w, "close");
}
uint64_t
mak4_status_order_key(void *it, uint64_t w, uint64_t fb)
{
	static uint64_t last;
	const void *k = sel_registerName("mak4StatusOrderSequence");
	CFNumberRef s;
	uint64_t sq = w ? w : fb;
	if (!it)
		return sq;
	if ((s = (CFNumberRef)mak4_assoc(it, k)))
		return CFNumberGetValue(s, kCFNumberSInt64Type, &sq),
		       sq > last ? (last = sq) : sq;
	if (!sq)
		return 0;
	if (!w && sq <= last)
		sq = last + 1;
	if (sq > last)
		last = sq;
	if (!(s = CFNumberCreate(NULL, kCFNumberSInt64Type, &sq)))
		abort();
	mak4_setassoc(it, k, (id)s);
	CFRelease(s);
	return sq;
}
static uint64_t
nextid(void)
{
	const void *k = sel_registerName("mak4StatusLifecycleNextIdentity");
	uint64_t v = mak4_u64v(mak4_assoc(NSApp, k));
	if (v < UINT64_C(0x100000000))
		v = UINT64_C(0x100000000);
	if (v == INT64_MAX)
		abort();
	mak4_setassoc(NSApp, k, mak4_u64(v + 1));
	return v;
}
static struct lc *
track(id it)
{
	struct lc *n;
	id w;
	long num;
	if ((n = TR(it)))
		return n;
	n = lfind(it, 1);
	n->identity = nextid();
	w = object_getIvar(it, win_iv), num = w ? ML(w, "windowNumber") : 0;
	n->sequence = mak4_status_order_key(it, num > 0 ? (uint64_t)num : 0,
	                                    n->identity);
	n->flags = (n->flags & ~F_TALL) | F_TRK;
	mak4_assign((&n->pub), mak4_dict());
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
		MV1(v, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
		    ((n->flags & F_TR) != 0));
	if (f)
		mak4_setframe(v, *f);
	MV1(CLS("NSLayoutConstraint"), "activateConstraints:", id, cs);
}
static void
dispback(id it)
{
	struct lc *n = TR(it);
	id w = n ? n->retired : 0;
	if (!w || (n->flags & F_DSP))
		return;
	n->flags |= F_DSP;
	CFRetain(w);
	if (ltry("backing disposal",
	         ^{
		   if ((n->model ? mak4_status_model_dispose(it, w) :
		                   mak4_status_dispose_backings(it, w)) &&
		       (!(n->flags & F_CTX) ||
		        mak4_status_model_attach(w, n->root)))
			   pset(n, &n->retired, "retiredWindow", 0);
		 }) &&
	    (n->flags & F_CTX))
		mak4_status_model_detach(w);
	CFRelease(w);
	n->flags &= ~F_DSP;
}
static id
item_cnt(id it, id *btn_out)
{
	id v = MID(it, "view"), b = v ? 0 : MID(it, "button");
	if (btn_out)
		*btn_out = b;
	return v ? v : b;
}
static void
syncitem(id it)
{
	struct lc *n = TR(it);
	int u = 0, ctx;
	struct icln g __attribute__((cleanup(unint))) = { &u, 0 };
	id cnt, btn, rt;
	CGRect f;
	CGFloat w, th;
	if (!n || sizing || (n->flags & F_REM) || !(cnt = item_cnt(it, &btn)))
		return;
	g.p = &sizing;
	sizing = 1;
	if (n->view != cnt) {
		ctx = mak4_status_requires_window(cnt);
		if (n->view) {
			rlayout(n->view, n, n->csts, NULL);
			mak4_assign((&n->csts), scsts(ctx ? 0 : cnt));
			MV1(CLS("NSLayoutConstraint"),
			    "deactivateConstraints:", id, n->csts);
		}
		dcell(n->view);
		MV(n->root, "removeFromSuperview");
		mak4_assign((&n->view), cnt);
		n->frame = mak4_frame(cnt);
		n->flags = (n->flags & ~(F_HTR | F_TR)) | F_FRM |
		           (btn ? 0 :
		                  F_HTR | (MB(cnt, "translatesAutoresizingMask"
		                                   "IntoConstraints") ?
		                                   F_TR :
		                                   0));
		if (!ctx)
			MV1(cnt,
			    "setTranslatesAutoresizingMaskIntoConstraints:",
			    BOOL, YES);
		if (btn) {
			rt = MSG1(id, MC("NSView", "alloc"),
			          "initWithFrame:", CGRect,
			          CGRectMake(0, 0, 22, 22));
			MV1(rt, "addSubview:", id, btn);
			mak4_set(cells, MID(btn, "cell"), it);
			pset(n, &n->root, "root", rt);
			CFRelease(rt);
		} else
			pset(n, &n->root, "root", cnt);
	}
	rt = n->root;
	if (btn && (MV1(btn, "setTranslatesAutoresizingMaskIntoConstraints:",
	                BOOL, YES),
	            MID(btn, "superview") != rt))
		MV1(rt, "addSubview:", id, btn);
	th = MSG(CGFloat, MID(it, "statusBar"), "thickness");
	th = th > 0 ? th : 22, w = MSG(CGFloat, it, "length");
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
	if (btn)
		mak4_set_frame_if(btn, f);
}
static int restoreitems(id);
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
	Class b = objc_getClass(SI);
	Method *ms;
	const char *nm;
	unsigned n, i;
	int ok;
	for (; cls && cls != b; cls = class_getSuperclass(cls)) {
		if (cls == objc_getClass("NSStatusItemReplicant"))
			return 0;
		if (cls == objc_getClass(SC) || cls == objc_getClass(LC))
			continue;
		ms = class_copyMethodList(cls, &n);
		for (ok = 1, i = 0; i < n; i++) {
			nm = sel_getName(method_getName(ms[i]));
			ok &= strncmp(nm, "init", 4) &&
			      strncmp(nm, "_init", 5);
		}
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
		struct icln pv
			__attribute__((cleanup(unint))) = { &constr, constr };
		constr = tk;
		it = ((init_fn)hooks[H_INIT].original)(s, c, bar, l, p, o,
		                                       act);
	}
	if (tk && it && !object_getIvar(it, win_iv))
		track(it);
	return it;
}
#define SCRET(i)                                                       \
        ((mak4_mainthread() && (i) == stopping) || TR(i) || ISFB(i) || \
         INERT(i))
#define WKH(f, h)                                                    \
        static void f(id a, SEL s)                                   \
        {                                                            \
                (TR(a) || ISFB(a) || INERT(a)) ? NF() : C0(h, a, s); \
        }
#define NFH(f, h, T)                     \
        static void f(id a, SEL s, T v)  \
        {                                \
                C1(h, T, a, s, v), NF(); \
        }
#define C0H(f, h, c)                 \
        static void f(id a, SEL s)   \
        {                            \
                if (c)               \
                        C0(h, a, s); \
        }
WKH(h_wake, H_WAKE)
WKH(h_swake, H_SWAKE)
WKH(h_lwake, H_LWAKE)
NFH(h_vis, H_VIS, BOOL)
NFH(h_name, H_NAME, id)
NFH(h_sname, H_SNAME, id)
C0H(h_sreq, H_SREQ, !SCRET(a))
C0H(h_save, H_SAVE, !TR(a) && !ISFB(a))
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
	if (!TR(s) && !ISFB(s))
		INERT(s) ? MV(s, "_removeAllReplicants") : C0(H_REP, s, c);
}
static void
h_adj(id s, SEL c)
{
	if (TR(s)) {
		syncitem(s);
		(sizing ? (void)0 : NF());
	} else
		ISFB(s) ? NF() : C0(H_ADJ, s, c);
}
static void
h_setv(id s, SEL c, id v)
{
	struct lc *n;
	id md;
	C1(H_VIEW, id, s, c, v);
	if (!(n = TR(s)))
		return;
	if (v && (!cviews || (mak4_status_requires_window(v) && !n->model &&
	                      !(md = mak4_status_model_create(s))))) {
		syncitem(s);
		return RONE(s);
	}
	if (v && mak4_status_requires_window(v) && !n->model) {
		mak4_assign((&n->model), md);
		n->flags |= F_OWN;
	}
	syncitem(s);
	if ((n = TR(s)) && n->model) {
		n->flags = (n->flags & ~F_CTX) |
		           (mak4_status_requires_window(v) ? F_CTX : 0);
		mak4_status_model_detach(n->model);
		if (n->flags & F_CTX) {
			if (!mak4_status_model_attach(n->model, n->root))
				return RONE(s);
			if (!mak4_empty_rect(n->slot))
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
	if (mak4_mainthread() && s == stopping)
		return C0(H_UNIN, s, c);
	if ((n = TR(s))) {
		mak4_status_model_detach(n->model);
		mak4_assign((&n->model), 0);
		pset(n, &n->retired, "retiredWindow", 0);
		n->flags |= F_REM;
		NF();
	} else if ((n = lhas(s, F_FB, 0))) {
		mak4_status_model_detach(n->model);
		mak4_status_model_forget(n->model);
		n->flags |= F_REM;
		NF();
	}
	C0(H_UNIN, s, c);
	if ((n = lfind(s, 0))) {
		n->flags &= ~F_INR;
		if (n->flags & F_DET)
			CLR_DET(n);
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
	struct lc *n = TRFB(s);
	return n ? n->slot :
	           ((CGRect (*)(id, SEL))hooks[H_FRAME].original)(s, c);
}
static id
h_scr(id s, SEL c)
{
	struct lc *n = TRFB(s);
	return n ? mak4_screen_for_rect(n->slot) :
	           ((id (*)(id, SEL))hooks[H_SCR].original)(s, c);
}
static int
resf(void)
{
	Class cs[2] = { objc_getClass(SI), objc_getClass(SC) };
	struct mak4_ivar_desc iv[4] = {
		{ 0, "_fWindow", NULL, 0, &win_iv, NULL },
		{ 0, "_fView", NULL, 0, &view_iv, NULL },
		{ 1, "_invalid", "B", 0, &sc_inv, NULL },
		{ 1, "_sceneIdentifier", "@\"NSString\"", 0, &sc_id, NULL },
	};
	if (!mak4_status_contract())
		return rej("native item fields or window accessor contract");
	return mak4_bind_ivars(cs, iv, 4) ?
	               1 :
	               rej("native scene fields contract");
}
int
mak4_status_lifecycle_hook(void (*cb)(void), int custom)
{
	static const struct mak4_hook_desc tab[H_CNT] = {
		HK(SBW, "initForStatusItem:", "@24@0:8@16", 1, h_win),
		HK(SI,
		   "_initWithStatusBar:length:priority:systemInsertOrder:"
		   "activeItem:",
		   "@56@0:8@16d24q32q40@48", 1, h_init),
		HK(SI, "_wakeStatusItem", V16, 0, h_wake),
		HK(SC, "_wakeStatusItem", V16, 1, h_swake),
		HK(LC, "_wakeStatusItem", V16, 1, h_lwake),
		HK(SC, "_requestScene", V16, 1, h_sreq),
		HK(SC, "_connectScene:", B24, 1, h_scon),
		HK(SC, "_connectVariantViewScene:", B24, 1, h_scon),
		HK(SI, "_updateReplicants", V16, 1, h_rep),
		HK(SI, "_adjustLength", V16, 1, h_adj),
		HK(SI, "setVisible:", "v20@0:8B16", 1, h_vis),
		HK(SI, "setView:", V24, 1, h_setv),
		HK(SI, "setAutosaveName:", V24, 1, h_name),
		HK(SC, "setAutosaveName:", V24, 1, h_sname),
		HK(SI, "_uninstall", V16, 1, h_unin),
		HK(SI, "_autosavePosition", V16, 1, h_save),
		HK("NSStatusBarButtonCell", "_statusItem", "@16@0:8", 1,
		   h_cell),
		HK(SI, "_approximatedWindowFrame",
		   "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8", 1, h_frame),
		HK(SI, "screen", "@16@0:8", 1, h_scr),
	};
	lerr[0] = 0;
	if (!resf())
		return 0;
	if (!mak4_hook_table_install(hooks, tab, H_CNT))
		return rej("native status item hooks contract");
	if (!cells)
		cells = MID(MC("NSMapTable", "weakToWeakObjectsMapTable"),
		            "retain");
	changed = cb;
	cviews = custom;
	return active = 1;
}
id
mak4_status_lifecycle_items(void)
{
	id out = mak4_arr();
	lwalk(0, 0, F_TRK, F_REM, 0, out);
	return out;
}
void
mak4_status_lifecycle_place(id it, CGRect f)
{
	struct lc *n = TRFB(it);
	if (n && isfinite(f.origin.x) && isfinite(f.origin.y) &&
	    isfinite(f.size.width) && isfinite(f.size.height) &&
	    !mak4_empty_rect(f)) {
		n->slot = f;
		mak4_status_model_place(n->model, f.origin.x, f.origin.y,
		                        f.size.width, f.size.height);
	}
}
static void
rb_model(id it, id w, int mod, int det)
{
	if (det)
		mak4_status_model_detach(w);
	object_setIvarWithStrongDefault(it, win_iv, w);
	if (mod)
		mak4_status_model_awake(w);
}
int
mak4_status_lifecycle_retire(id it)
{
	id w, cnt, btn, cs;
	int cust, ctx;
	struct lc *n;
	if (!active)
		return 0;
	if (!mak4_mainthread())
		return rej("retirement outside main thread");
	if (TR(it))
		return rej("item already retired");
	w = object_getIvar(it, win_iv);
	cnt = item_cnt(it, &btn);
	cust = cnt && !btn;
	if (cust && !cviews)
		return rej("custom view retirement disabled");
	if (!w || !cnt)
		return rej("missing native window or content");
	if (((ctx = mak4_status_requires_window(cnt)) || cust) &&
	    !mak4_status_model_hold(w))
		return rej("native window model hold contract");
	cs = scsts(ctx ? 0 : cnt);
	mak4_ar((id)CFRetain(w));
	if (ltry("retirement", ^{
	      struct lc *r;
	      stopnat(it),
		      MV1(CLS("NSLayoutConstraint"),
		          "deactivateConstraints:", id, cs),
		      MV1(w, "setStatusBarView:", id, 0);
	      r = track(it), mak4_assign((&r->csts), cs);
	      r->flags |= (cust ? F_OWN : 0) | (ctx ? F_CTX : 0);
	      if (cust || ctx)
		      mak4_assign((&r->model), w);
	      syncitem(it), MV(it, "_removeAllReplicants");
	      object_setIvarWithStrongDefault(it, win_iv, 0), MV(w, "close");
	    })) {
		if ((n = lfind(it, 0)))
			n->flags |= F_RST;
		rb_model(it, w, cust || ctx, 0);
		MV(cnt, "removeFromSuperview");
		MV1(w, "setStatusBarView:", id, cnt);
		rlayout(cnt, n, cs, NULL);
		MV(it, "_wakeStatusItem");
		dcell(cnt);
		if (n) {
			lclr(n, 0);
			lprune();
		}
		if (cust || ctx)
			mak4_status_model_forget(w);
		return rej("exception retiring native item");
	}
	pset(TR(it), &TR(it)->retired, "retiredWindow", w);
	dispback(it);
	if (ctx && !mak4_status_model_context(w)) {
		RONE(it);
		return rej("windowless model context attachment");
	}
	lerr[0] = 0;
	NF();
	return 1;
}
static int
inert_set(id it, int on)
{
	struct lc *n = it ? lfind(it, on && active) : NULL;
	id w, v;
	BOOL sh, rel;
	CGRect f;
	__block id fr = 0;
	__block int done = 0;
	if (on) {
		if (!active || !n)
			return 0;
		n->flags |= F_INR;
		MV(it, "_removeAllReplicants");
		w = object_getIvar(it, win_iv);
		if (!w || (n->flags & F_DET) || !(v = item_cnt(it, NULL)) ||
		    !mak4_responds(w, "setStatusBarView:"))
			return 1;
		sh = MB(w, "isVisible");
		rel = MB(w, "isReleasedWhenClosed");
		mak4_ar((id)CFRetain(w));
		ltry("inert window", ^{
		  struct lc *rc;
		  MV1(w, "setReleasedWhenClosed:", BOOL, NO),
			  detach_win(it, w, 1, 0);
		  if (mak4_status_window_term(it, w) != 1)
			  return;
		  MV1(MC("NSProcessInfo", "processInfo"),
		      "disableAutomaticTermination:", id,
		      STR("mak4 status window")),
			  rc = lfind(it, 1), mak4_assign((&rc->dw), w),
			  mak4_assign((&rc->dv), v);
		  rc->flags |= F_DET, done = 1;
		});
		if (!done) {
			object_setIvarWithStrongDefault(it, win_iv, w);
			MV1(w, "setReleasedWhenClosed:", BOOL, rel);
			MV1(w, "setStatusBarView:", id, v);
			if (sh)
				MV1(w, "orderFront:", id, 0);
		}
		return 1;
	}
	done = n && (n->flags & F_INR);
	if (done)
		n->flags &= ~F_INR;
	if (!n || !(n->flags & F_DET))
		return (done && object_getIvar(it, win_iv)) ?
		               (MV(it, "_wakeStatusItem"), 1) :
		               1;
	w = mak4_ar((id)CFRetain(n->dw));
	v = mak4_ar((id)CFRetain(n->dv));
	f = mak4_frame(v);
	ltry("inert window", ^{
	  if (!(fr = mak4_ar(MSG1(id, MC(SBW, "alloc"),
		                  "initForStatusItem:", id, it))))
		  return;
	  MV1(fr, "setTitle:", id, MID(w, "title"));
	  object_setIvarWithStrongDefault(it, win_iv, fr),
		  MV1(fr, "setStatusBarView:", id, v);
	  if (MSG(CGFloat, it, "length") == -1.0)
		  mak4_setframe(v, f);
	  MV(it, "_adjustLength"), MV(it, "_wakeStatusItem");
	});
	if (fr && MID(fr, "statusItem") == it && ML(fr, "windowNumber") > 0) {
		CLR_DET(n);
		return 1;
	}
	n->flags |= F_INR;
	if (fr)
		ltry("inert window",
		     ^{
		       MV1(fr, "setReleasedWhenClosed:", BOOL, NO),
			       detach_win(it, fr, 1, 0);
		     }),
			object_setIvarWithStrongDefault(it, win_iv, 0);
	return 0;
}
int
mak4_status_lifecycle_inert(id it)
{
	return inert_set(it, 1);
}
int
mak4_status_lifecycle_active(id it)
{
	return inert_set(it, 0);
}
id
mak4_status_lifecycle_state(id it)
{
	struct lc *n = LSYNC(it);
	return n ? n->pub : 0;
}
int
mak4_status_lifecycle_info(id it, id *rt, id *vw, uint64_t *io, uint64_t *so)
{
	struct lc *n = LSYNC(it);
	if (!n || !n->root)
		return 0;
	rt ? (*rt = n->root) : 0, vw ? (*vw = n->view) : 0;
	io ? (*io = n->identity) : 0, so ? (*so = n->sequence) : 0;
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
		it = mak4_at(ls, j);
		n = lfind(it, 0);
		if (!(w = n->model ?
		                  n->model :
		                  mak4_ar(MSG1(id, MC(SBW, "alloc"),
		                               "initForStatusItem:", id, it))))
			mak4_raise(STR("Mak4StatusRestore"),
			           "Cannot allocate native status window");
		mak4_assign((&n->restore), w);
	}
	for (j = 0; j < cnt; j++) {
		it = mak4_at(ls, j);
		n = lfind(it, 0);
		f = n->frame;
		n->flags |= F_RST;
		w = n->restore;
		v = n->view ? n->view : object_getIvar(it, view_iv);
		rb_model(it, w, n->model != 0, 0);
		MV(v, "removeFromSuperview");
		if (n->flags & F_FRM) {
			if (!(n->flags & F_OWN))
				f.size.width = mak4_frame(v).size.width;
			mak4_setframe(v, f);
		}
		MV1(w, "setStatusBarView:", id, v);
		rlayout(v, n, n->csts,
		        MSG(CGFloat, it, "length") == -1.0 &&
		                        (n->flags & F_FRM) ?
		                &f :
		                NULL);
	}
	for (j = 0; j < cnt; j++)
		mak4_status_lifecycle_wake_fallback(mak4_at(ls, j));
}
static int
restoreitems(id ls)
{
	unsigned long i, cnt = mak4_count(ls);
	id it, w, v;
	struct lc *n;
	if (!mak4_try(rwork, ls)) {
		for (i = 0; i < cnt; i++)
			if ((n = lfind(mak4_at(ls, i), 0))) {
				mak4_status_model_forget(n->model);
				dcell(n->view);
				lclr(n, 0);
			}
		lprune();
		return 1;
	}
	for (i = 0; i < cnt; i++) {
		it = mak4_at(ls, i);
		if (!(n = lfind(it, 0)) || !(w = n->restore))
			continue;
		v = n->view ? n->view : object_getIvar(it, view_iv);
		stopnat(it);
		MV(it, "_removeAllReplicants");
		MV1(w, "setStatusBarView:", id, 0);
		MV1(CLS("NSLayoutConstraint"), "deactivateConstraints:", id,
		    n->csts);
		if (!(n->flags & F_CTX))
			MV1(v, "setTranslatesAutoresizingMaskIntoConstraints:",
			    BOOL, YES);
		MV(v, "removeFromSuperview");
		if (n->model)
			mak4_status_model_pause(w);
		MV(w, "close");
		object_setIvarWithStrongDefault(it, win_iv, 0);
		n->flags &= ~F_RST;
		pset(n, &n->retired, "retiredWindow", w);
		dispback(it);
		mak4_assign((&n->restore), 0);
		syncitem(it);
	}
	fprintf(stderr, "Status restoration failed\n");
	return 0;
}
static int
clr_all_inert(void)
{
	struct lc *n;
	int hfb = 0;
	for (n = head; n; n = n->next) {
		hfb |= (n->flags & F_FB) != 0;
		lclr(n, F_INR);
	}
	lprune();
	return hfb;
}
int
mak4_status_lifecycle_unhook(void)
{
	id det = mak4_arr();
	unsigned long k, nd;
	int ok = 1;
	if (!restoreitems(mak4_status_lifecycle_items()))
		return 0;
	lwalk(0, 0, F_DET, 0, 0, det);
	for (k = 0, nd = mak4_count(det); k < nd; k++)
		ok &= mak4_status_lifecycle_active(mak4_at(det, k));
	if (!ok)
		return 0;
	if (!clr_all_inert())
		mak4_status_model_unhook();
	active = 0;
	changed = NULL;
	if (cells)
		MV(cells, "removeAllObjects");
	mak4_hook_table_remove(hooks, H_CNT);
	return 1;
}
void
mak4_status_lifecycle_clear(void)
{
	mak4_assign((&cells), 0);
	clr_all_inert();
	if (!regh.method && r_ret) {
		CFRelease(r_ret);
		r_ret = NULL;
	}
}
int
mak4_status_lifecycle_retire_fallback(id it, id w, id rt, int ctx,
                                      uint64_t *io)
{
	struct lc *n;
	BOOL sv;
	__block int done = 0;
	if (!mak4_mainthread() || !resf() || !mak4_kind(it, SI) ||
	    !mak4_kind(w, SBW))
		return 0;
	if ((n = lhas(it, F_FB, 0)))
		return io ? (*io = n->identity, 1) : 1;
	if (!mak4_status_model_hold(w))
		return 0;
	sv = MB(w, "isReleasedWhenClosed");
	mak4_ar((id)CFRetain(w));
	if (ltry(NULL,
	         ^{
		   MV1(w, "setReleasedWhenClosed:", BOOL, NO),
			   detach_win(it, w, 0, 1);
		   if (mak4_status_model_dispose(it, w) &&
		       (!ctx || mak4_status_model_attach(w, rt)))
			   done = 1;
		 }) ||
	    !done || ML(w, "windowNumber") != -1 ||
	    (ctx && !mak4_status_model_context(w))) {
		rb_model(it, w, 1, 1);
		MV1(w, "setReleasedWhenClosed:", BOOL, sv);
		mak4_status_model_forget(w);
		return 0;
	}
	n = lfind(it, 1);
	mak4_assign((&n->model), w);
	n->identity = nextid();
	n->flags = (n->flags & ~(F_REM | F_REL | F_CTX)) | F_FB |
	           (sv ? F_REL : 0) | (ctx ? F_CTX : 0);
	return io ? (*io = n->identity, 1) : 1;
}
int
mak4_status_lifecycle_restore_fallback(id it, id w, int rem)
{
	struct lc *n = lhas(it, F_FB, 0);
	int gone = !it || rem || (n && (n->flags & F_REM));
	int had = n != NULL, rel = n && (n->flags & F_REL);
	id win = w ? w : (n ? mak4_ar((id)CFRetain(n->model)) : 0);
	if (n) {
		n->flags &= ~(F_FB | F_REM | F_REL | F_CTX);
		mak4_assign((&n->model), 0);
		lprune();
	}
	if (!win)
		return 0;
	mak4_status_model_detach(win);
	if (gone || !resf()) {
		mak4_status_model_forget(win);
		return 0;
	}
	rb_model(it, win, 1, 0);
	if (had)
		MV1(win, "setReleasedWhenClosed:", BOOL, rel);
	mak4_status_model_forget(win);
	return 1;
}
void
mak4_status_lifecycle_wake_fallback(id it)
{
	if (!it)
		return;
	(hooks[H_ADJ].method && hooks[H_ADJ].original) ?
		C0(H_ADJ, it, sel_registerName("_adjustLength")) :
		MV(it, "_adjustLength");
	MV(it, "_wakeStatusItem");
}
int
mak4_status_lifecycle_fallback_removed(id it)
{
	return lhas(it, F_FB | F_REM, 0) != NULL;
}
static void
r_setinst(id s, SEL c, BOOL v)
{
	uint32_t w, p;
	if (v && r_ret) {
		memcpy(&w, (const char *)s + r_wo, 4);
		memcpy(&p, (const char *)s + r_po, 4);
		if (CFSetContainsValue(r_ret, RKEY(w)) ||
		    CFSetContainsValue(r_ret, RKEY(p)))
			v = NO;
	}
	((void (*)(id, SEL, BOOL))regh.original)(s, c, v);
}
int
mak4_status_registration_hook(void)
{
	Class cs[2] = { objc_getClass("NSCGSStatusItem"), objc_getClass(LC) };
	struct mak4_ivar_desc iv[5] = {
		{ 0, "_windowID", "I", 0, NULL, &r_wo },
		{ 0, "_parentWindowID", "I", 0, NULL, &r_po },
		{ 1, "_cgsItem", "@\"NSCGSStatusItem\"", 0, &r_cgs, NULL },
		{ 1, "_fWindow", "@\"" SBW "\"", 0, &r_win, NULL },
		{ 1, "_replicants", "@\"NSSet\"", 0, &r_rep, NULL },
	};
	if (!mak4_bind_ivars(cs, iv, 5))
		return 0;
	if (!r_ret)
		r_ret = CFSetCreateMutable(NULL, 0, NULL);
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
	id rs = MID(object_getIvar(it, r_rep), "allObjects"), cgs, r;
	unsigned long i, n = mak4_count(rs);
	for (i = 0; i <= n; i++)
		if (mak4_kind(((r = i ? mak4_at(rs, (i - 1)) : it)), LC) &&
		    (cgs = object_getIvar(r, r_cgs)))
			((void (*)(id, SEL, BOOL))regh.original)(
				cgs, sel_registerName("setInstalled:"), v);
}
void
mak4_status_registration_closed(id w, id it)
{
	const void *k = sel_registerName("mak4MenubarStatusClosedItems");
	id cl = mak4_assoc(w, k);
	if (!cl) {
		cl = mak4_weakset();
		mak4_setassoc(w, k, cl);
	}
	if (it)
		mak4_add(cl, it);
}
static long
r_wn(id it)
{
	id w;
	return regh.method && r_ret && mak4_kind(it, LC) &&
	                       (w = object_getIvar(it, r_win)) ?
	               ML(w, "windowNumber") :
	               0;
}
int
mak4_status_registration_retire(id it)
{
	long w = r_wn(it);
	return w > 0 ? (CFSetAddValue(r_ret, RKEY(w)), r_inst(it, NO), 1) : 0;
}
void
mak4_status_registration_restore(id it)
{
	long w = r_wn(it);
	if (w > 0 && CFSetContainsValue(r_ret, RKEY(w))) {
		CFSetRemoveValue(r_ret, RKEY(w));
		r_inst(it, MB(it, "isVisible"));
	}
}
