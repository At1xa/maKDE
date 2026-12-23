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
#define LSYNC(i) (dispback(i), syncitem((i), -1), TR(i))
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
	id raw_item, item, root, view, retired, restore, csts, model, dw, dv;
	CGRect frame, slot;
	uint64_t identity, sequence;
	unsigned flags;
};
typedef id (*init_fn)(id, SEL, id, double, long, long, id);
extern id NSApp;
static struct mkd_hook hooks[H_CNT], regh, exph;
static Ivar win_iv, view_iv, sc_inv, sc_id, r_cgs, r_win, r_rep;
static ptrdiff_t r_wo, r_po;
static CFMutableSetRef r_ret;
static struct lc *head;
static id stopping, cells;
static void (*changed)(void);
static int active, sizing, cviews, constr;
static char lerr[192];

const char *
mkd_status_lifecycle_error(void)
{
	return lerr;
}
int
mkd_status_requires_window(id v)
{
	return mkd_status_view_requires_window(v);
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
	int t = mkd_try_block(fn, NULL);
	if (t && msg)
		fprintf(stderr, "Status %s failed\n", msg);
	return t;
}
static void
lc_free_node(struct lc *n)
{
	if (n->flags & F_DET)
		MV1(MC("NSProcessInfo", "processInfo"),
		    "enableAutomaticTermination:", id,
		    STR("mkd status window"));
	objc_destroyWeak(&n->item);
	mkd_rel(n->root);
	mkd_rel(n->view);
	mkd_rel(n->retired);
	mkd_rel(n->restore);
	mkd_rel(n->csts);
	mkd_rel(n->model);
	mkd_rel(n->dw);
	mkd_rel(n->dv);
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
				mkd_rel(c);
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
				mkd_add(out, c);
			CFRelease(c);
			p = &n->next;
		}
	}
	if (!cr || !match)
		return NULL;
	if (!(n = calloc(1, sizeof(*n))))
		return NULL;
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
		                     (mkd_assign((&n->model), 0), F_TALL)) |
		  extra);
	mkd_assign(&n->root, 0);
	mkd_assign(&n->view, 0);
	mkd_assign(&n->retired, 0);
	mkd_assign(&n->restore, 0);
	mkd_assign(&n->csts, 0);
}
#define CLR_DET(n)                                         \
        ((n)->flags &= ~F_DET, mkd_assign((&(n)->dw), 0), \
         mkd_assign((&(n)->dv), 0),                       \
         MV1(MC("NSProcessInfo", "processInfo"),           \
             "enableAutomaticTermination:", id, STR("mkd status window")))
static void
dcell(id v)
{
	id c;
	if (cells && mkd_kind(v, "NSButton") && (c = MID(v, "cell")))
		mkd_del(cells, c);
}
static void
stopnat(id it)
{
	id pv __attribute__((cleanup(unstop))) = stopping;
	int sc = mkd_kind(it, SC);
	if (!sc && !mkd_kind(it, LC))
		return;
	stopping = it;
	MV(it, "_uninstall");
	if (sc && sc_id && sc_inv) {
		object_setIvarWithStrongDefault(it, sc_id, nil);
		*((BOOL *)((char *)it + ivar_getOffset(sc_inv))) = NO;
	}
}
static id item_cnt(id, id *);
static void
detach_win(id it, id w, int clear_bv, int order_out)
{
	id bv = clear_bv && it ? item_cnt(it, NULL) : nil;
	void *nr = mkd_status_view_custom_responder(bv);
	stopnat(it);
	MV(it, "_removeAllReplicants");
	if (clear_bv)
		MV1(w, "setStatusBarView:", id, 0);
	mkd_status_view_restore_responder(bv, nr);
	object_setIvarWithStrongDefault(it, win_iv, 0);
	if (order_out)
		MV1(w, "orderOut:", id, 0);
	MV(w, "close");
}
uint64_t
mkd_status_order_key(void *it, uint64_t w, uint64_t fb)
{
	static uint64_t last;
	const void *k = MKD_SEL("mkdStatusOrderSequence");
	CFNumberRef s;
	uint64_t sq = w ? w : fb;
	if (!it)
		return sq;
	if ((s = (CFNumberRef)mkd_assoc(it, k)))
		return CFNumberGetValue(s, kCFNumberSInt64Type, &sq),
		       sq > last ? (last = sq) : sq;
	if (!sq)
		return 0;
	if (!w && sq <= last)
		sq = last + 1;
	if (sq > last)
		last = sq;
	if (!(s = CFNumberCreate(NULL, kCFNumberSInt64Type, &sq)))
		return sq;
	mkd_setassoc(it, k, (id)s);
	CFRelease(s);
	return sq;
}
static uint64_t
nextid(void)
{
	static _Atomic uint64_t seq = UINT64_C(0x100000000);
	return __c11_atomic_fetch_add(&seq, 1, __ATOMIC_RELAXED);
}
static struct lc *
track(id it)
{
	struct lc *n;
	id w;
	long num;
	if ((n = TR(it)))
		return n;
	if (!(n = lfind(it, 1)))
		return NULL;
	n->identity = nextid();
	w = object_getIvar(it, win_iv), num = w ? ML(w, "windowNumber") : 0;
	n->sequence = mkd_status_order_key(it, num > 0 ? (uint64_t)num : 0,
	                                    n->identity);
	n->flags = (n->flags & ~F_TALL) | F_TRK;
	return n;
}
static id
scsts(id v)
{
	id sv = mkd_arr(), cs = MID(v, "constraints"), c;
	unsigned long i, n = mkd_count(cs);
	for (i = 0; i < n; i++)
		if (MB((c = mkd_at(cs, i)), "isActive") &&
		    MID(c, "firstItem") == v && !MID(c, "secondItem"))
			mkd_add(sv, c);
	return sv;
}
static void
rlayout(id v, struct lc *n, id cs, const CGRect *f)
{
	if (n && (n->flags & F_HTR))
		MV1(v, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
		    ((n->flags & F_TR) != 0));
	if (f)
		mkd_setframe(v, *f);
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
		   if ((n->model ? mkd_status_model_dispose(it, w) :
		                   mkd_status_dispose_backings(it, w)) &&
		       (!(n->flags & F_CTX) ||
		        mkd_status_model_attach(w, n->root)))
			   mkd_assign(&n->retired, 0);
		 }) &&
	    (n->flags & F_CTX))
		mkd_status_model_detach(w);
	CFRelease(w);
	n->flags &= ~F_DSP;
}
int
mkd_status_item_has_expanded(id it)
{
	return it && mkd_responds(it, "expandedInterfaceDelegate") &&
	       MID(it, "expandedInterfaceDelegate") != nil;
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
syncitem(id it, int req)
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
		ctx = req >= 0 ? req :
		                 (mkd_status_requires_window(cnt) ||
		                  mkd_status_item_has_expanded(it));
		if (n->view) {
			rlayout(n->view, n, n->csts, NULL);
			mkd_assign((&n->csts), scsts(ctx ? 0 : cnt));
			MV1(CLS("NSLayoutConstraint"),
			    "deactivateConstraints:", id, n->csts);
		}
		dcell(n->view);
		{
			void *nr = mkd_status_view_custom_responder(n->root);
			MV(n->root, "removeFromSuperview");
			mkd_status_view_restore_responder(n->root, nr);
		}
		mkd_assign((&n->view), cnt);
		n->frame = mkd_frame(cnt);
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
			mkd_set(cells, MID(btn, "cell"), it);
			mkd_assign(&n->root, rt);
			CFRelease(rt);
		} else
			mkd_assign(&n->root, cnt);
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
	                   mkd_frame(cnt).size.width) :
	            w;
	f = CGRectMake(0, 0, w > 0 ? w : 1,
	               btn ? th : mkd_frame(cnt).size.height);
	mkd_status_model_resize(rt, f.size.width, f.size.height);
	if (!CGSizeEqualToSize(mkd_frame(rt).size, f.size))
		MV1(rt, "setFrameSize:", CGSize, f.size);
	if (btn)
		mkd_set_frame_if(btn, f);
}
static int restoreitems(id);
static id
h_win(id s, SEL c, id it)
{
	return mkd_mainthread() && constr && active ?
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
	if (!mkd_mainthread())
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
        ((mkd_mainthread() && (i) == stopping) || TR(i) || ISFB(i) || \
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
		syncitem(s, -1);
		(sizing ? (void)0 : NF());
	} else
		ISFB(s) ? NF() : C0(H_ADJ, s, c);
}
static void
sync_model_ctx(id s, struct lc *n, int req)
{
	n->flags = (n->flags & ~F_CTX) | (req ? F_CTX : 0);
	mkd_status_model_detach(n->model);
	if (!(n->flags & F_CTX))
		return;
	if (!mkd_status_model_attach(n->model, n->root)) {
		RONE(s);
		return;
	}
	if (!mkd_empty_rect(n->slot))
		mkd_status_model_place(n->model, n->slot.origin.x,
		                       n->slot.origin.y, n->slot.size.width,
		                       n->slot.size.height);
}
static void
h_setv(id s, SEL c, id v)
{
	struct lc *n;
	id md = nil;
	int req;
	C1(H_VIEW, id, s, c, v);
	if (!(n = TR(s)))
		return;
	req = (v ? mkd_status_requires_window(v) : 0) ||
	      mkd_status_item_has_expanded(s);
	if (v && (!cviews ||
	          (req && !n->model && !(md = mkd_status_model_create(s))))) {
		syncitem(s, req);
		return RONE(s);
	}
	if (v && req && !n->model) {
		mkd_assign((&n->model), md);
		n->flags |= F_OWN;
	}
	syncitem(s, v ? req : -1);
	if ((n = TR(s)) && n->model)
		sync_model_ctx(s, n, req);
	NF();
}
static void
h_setexp(id s, SEL c, id dlg)
{
	struct lc *n;
	id md = nil;
	int req;

	((void (*)(id, SEL, id))exph.original)(s, c, dlg);
	if (!(n = TR(s)))
		return;
	req = (n->view ? mkd_status_requires_window(n->view) : 0) ||
	      dlg != nil;
	if (req && !(n->flags & F_CTX)) {
		if (!n->model && !(md = mkd_status_model_create(s)))
			return RONE(s);
		if (!n->model) {
			mkd_assign((&n->model), md);
			n->flags |= F_OWN;
		}
		sync_model_ctx(s, n, 1);
	} else if (!req && (n->flags & F_CTX) && n->model) {
		sync_model_ctx(s, n, 0);
	}
}
static void
h_unin(id s, SEL c)
{
	struct lc *n;
	if (mkd_mainthread() && s == stopping)
		return C0(H_UNIN, s, c);
	if ((n = TR(s))) {
		mkd_status_model_detach(n->model);
		mkd_assign((&n->model), 0);
		mkd_assign(&n->retired, 0);
		n->flags |= F_REM;
		NF();
	} else if ((n = lhas(s, F_FB, 0))) {
		mkd_status_model_detach(n->model);
		mkd_status_model_forget(n->model);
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
	return n ? mkd_screen_for_rect(n->slot) :
	           ((id (*)(id, SEL))hooks[H_SCR].original)(s, c);
}
static int
resf(void)
{
	Class cs[2] = { objc_getClass(SI), objc_getClass(SC) };
	struct mkd_ivar_desc iv[4] = {
		{ 0, "_fWindow", NULL, 0, &win_iv, NULL },
		{ 0, "_fView", NULL, 0, &view_iv, NULL },
		{ 1, "_invalid", "B", 0, &sc_inv, NULL },
		{ 1, "_sceneIdentifier", "@\"NSString\"", 0, &sc_id, NULL },
	};
	if (!mkd_status_contract())
		return rej("native item fields or window accessor contract");
	return mkd_bind_ivars(cs, iv, 4) ?
	               1 :
	               rej("native scene fields contract");
}
int
mkd_status_lifecycle_hook(void (*cb)(void), int custom)
{
	static const struct mkd_hook_desc tab[H_CNT] = {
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
	if (!mkd_hook_table_install(hooks, tab, H_CNT))
		return rej("native status item hooks contract");
	mkd_hook_admit(&exph, SI, "setExpandedInterfaceDelegate:", V24, 0, 0,
	               (IMP)h_setexp);
	if (!cells)
		cells = MID(MC("NSMapTable", "weakToWeakObjectsMapTable"),
		            "retain");
	changed = cb;
	cviews = custom;
	return active = 1;
}
id
mkd_status_lifecycle_items(void)
{
	id out = mkd_arr();
	lwalk(0, 0, F_TRK, F_REM, 0, out);
	return out;
}
void
mkd_status_lifecycle_place(id it, CGRect f)
{
	struct lc *n = TRFB(it);
	if (n && isfinite(f.origin.x) && isfinite(f.origin.y) &&
	    isfinite(f.size.width) && isfinite(f.size.height) &&
	    !mkd_empty_rect(f)) {
		n->slot = f;
		mkd_status_model_place(n->model, f.origin.x, f.origin.y,
		                        f.size.width, f.size.height);
	}
}
static void
rb_model(id it, id w, int mod, int det)
{
	if (det)
		mkd_status_model_detach(w);
	object_setIvarWithStrongDefault(it, win_iv, w);
	if (mod)
		mkd_status_model_awake(w);
}
int
mkd_status_lifecycle_retire(id it)
{
	id w, cnt, btn, cs;
	int cust, ctx;
	struct lc *n;
	if (!active)
		return 0;
	if (!mkd_mainthread())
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
	ctx = mkd_status_requires_window(cnt) ||
	      mkd_status_item_has_expanded(it);
	if ((ctx || cust) && !mkd_status_model_hold(w))
		return rej("native window model hold contract");
	cs = scsts(ctx ? 0 : cnt);
	mkd_ar((id)CFRetain(w));
	{
		void *nr = mkd_status_view_custom_responder(cnt);
		if (ltry("retirement", ^{
		      struct lc *r;
		      stopnat(it),
			      MV1(CLS("NSLayoutConstraint"),
			          "deactivateConstraints:", id, cs),
			      MV1(w, "setStatusBarView:", id, 0);
		      if (!(r = track(it)))
			      mkd_raise(STR("MkdStatusRetire"),
				        "Cannot track status item");
		      mkd_assign((&r->csts), cs);
		      r->flags |= (cust ? F_OWN : 0) | (ctx ? F_CTX : 0);
		      if (cust || ctx)
			      mkd_assign((&r->model), w);
		      syncitem(it, ctx), MV(it, "_removeAllReplicants");
		      object_setIvarWithStrongDefault(it, win_iv, 0),
			      MV(w, "close");
		    })) {
			if ((n = lfind(it, 0)))
				n->flags |= F_RST;
			rb_model(it, w, cust || ctx, 0);
			MV(cnt, "removeFromSuperview");
			MV1(w, "setStatusBarView:", id, cnt);
			mkd_status_view_restore_responder(cnt, nr);
			rlayout(cnt, n, cs, NULL);
			MV(it, "_wakeStatusItem");
			dcell(cnt);
			if (n) {
				lclr(n, 0);
				lprune();
			}
			if (cust || ctx)
				mkd_status_model_forget(w);
			return rej("exception retiring native item");
		}
		mkd_status_view_restore_responder(cnt, nr);
	}
	if ((n = TR(it)))
		mkd_assign(&n->retired, w);
	dispback(it);
	if (ctx && !mkd_status_model_context(w)) {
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
		    !mkd_responds(w, "setStatusBarView:"))
			return 1;
		sh = MB(w, "isVisible");
		rel = MB(w, "isReleasedWhenClosed");
		mkd_ar((id)CFRetain(w));
		ltry("inert window", ^{
		  struct lc *rc;
		  MV1(w, "setReleasedWhenClosed:", BOOL, NO),
			  detach_win(it, w, 1, 0);
		  if (mkd_status_window_term(it, w) != 1)
			  return;
		  if (!(rc = lfind(it, 1)))
			  return;
		  MV1(MC("NSProcessInfo", "processInfo"),
		      "disableAutomaticTermination:", id,
		      STR("mkd status window")),
			  mkd_assign((&rc->dw), w), mkd_assign((&rc->dv), v);
		  rc->flags |= F_DET, done = 1;
		});
		if (!done) {
			void *nr = mkd_status_view_custom_responder(v);
			object_setIvarWithStrongDefault(it, win_iv, w);
			MV1(w, "setReleasedWhenClosed:", BOOL, rel);
			MV1(w, "setStatusBarView:", id, v);
			mkd_status_view_restore_responder(v, nr);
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
	w = mkd_ar((id)CFRetain(n->dw));
	v = mkd_ar((id)CFRetain(n->dv));
	f = mkd_frame(v);
	ltry("inert window", ^{
	  if (!(fr = mkd_ar(MSG1(id, MC(SBW, "alloc"),
		                  "initForStatusItem:", id, it))))
		  return;
	  void *nr = mkd_status_view_custom_responder(v);
	  MV1(fr, "setTitle:", id, MID(w, "title"));
	  object_setIvarWithStrongDefault(it, win_iv, fr),
		  MV1(fr, "setStatusBarView:", id, v);
	  mkd_status_view_restore_responder(v, nr);
	  if (MSG(CGFloat, it, "length") == -1.0)
		  mkd_setframe(v, f);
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
mkd_status_lifecycle_inert(id it)
{
	return inert_set(it, 1);
}
int
mkd_status_lifecycle_active(id it)
{
	return inert_set(it, 0);
}
id
mkd_status_lifecycle_state(id it)
{
	struct lc *n = LSYNC(it);
	id d;

	if (!n)
		return 0;
	d = mkd_dict();
	mkd_put(d, "identity", mkd_u64(n->identity));
	if (n->root)
		mkd_put(d, "root", n->root);
	if (n->retired)
		mkd_put(d, "retiredWindow", n->retired);
	return d;
}
int
mkd_status_lifecycle_info(id it, id *rt, id *vw, uint64_t *io, uint64_t *so)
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
	unsigned long j, cnt = mkd_count(ls);
	struct lc *n;
	CGRect f;
	for (j = 0; j < cnt; j++) {
		it = mkd_at(ls, j);
		n = lfind(it, 0);
		if (!(w = n->model ?
		                  n->model :
		                  mkd_ar(MSG1(id, MC(SBW, "alloc"),
		                               "initForStatusItem:", id, it))))
			mkd_raise(STR("MkdStatusRestore"),
			           "Cannot allocate native status window");
		mkd_assign((&n->restore), w);
	}
	for (j = 0; j < cnt; j++) {
		it = mkd_at(ls, j);
		n = lfind(it, 0);
		f = n->frame;
		n->flags |= F_RST;
		w = n->restore;
		v = n->view ? n->view : object_getIvar(it, view_iv);
		rb_model(it, w, n->model != 0, 0);
		{
			void *nr = mkd_status_view_custom_responder(v);
			MV(v, "removeFromSuperview");
			if (n->flags & F_FRM) {
				if (!(n->flags & F_OWN))
					f.size.width = mkd_frame(v).size.width;
				mkd_setframe(v, f);
			}
			MV1(w, "setStatusBarView:", id, v);
			mkd_status_view_restore_responder(v, nr);
		}
		rlayout(v, n, n->csts,
		        MSG(CGFloat, it, "length") == -1.0 &&
		                        (n->flags & F_FRM) ?
		                &f :
		                NULL);
	}
	for (j = 0; j < cnt; j++)
		mkd_status_lifecycle_wake_fallback(mkd_at(ls, j));
}
static int
restoreitems(id ls)
{
	unsigned long i, cnt = mkd_count(ls);
	id it, w, v;
	struct lc *n;
	if (!mkd_try(rwork, ls)) {
		for (i = 0; i < cnt; i++)
			if ((n = lfind(mkd_at(ls, i), 0))) {
				mkd_status_model_forget(n->model);
				dcell(n->view);
				lclr(n, 0);
			}
		lprune();
		return 1;
	}
	for (i = 0; i < cnt; i++) {
		it = mkd_at(ls, i);
		if (!(n = lfind(it, 0)) || !(w = n->restore))
			continue;
		v = n->view ? n->view : object_getIvar(it, view_iv);
		stopnat(it);
		MV(it, "_removeAllReplicants");
		{
			void *nr = mkd_status_view_custom_responder(v);
			MV1(w, "setStatusBarView:", id, 0);
			MV1(CLS("NSLayoutConstraint"),
			    "deactivateConstraints:", id, n->csts);
			if (!(n->flags & F_CTX))
				MV1(v,
				    "setTranslatesAutoresizingMaskIntoConstrai"
				    "nts:",
				    BOOL, YES);
			MV(v, "removeFromSuperview");
			mkd_status_view_restore_responder(v, nr);
		}
		if (n->model)
			mkd_status_model_pause(w);
		MV(w, "close");
		object_setIvarWithStrongDefault(it, win_iv, 0);
		n->flags &= ~F_RST;
		mkd_assign(&n->retired, w);
		dispback(it);
		mkd_assign((&n->restore), 0);
		syncitem(it, -1);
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
mkd_status_lifecycle_unhook(void)
{
	id det = mkd_arr();
	unsigned long k, nd;
	int ok = 1;
	if (!restoreitems(mkd_status_lifecycle_items()))
		return 0;
	lwalk(0, 0, F_DET, 0, 0, det);
	for (k = 0, nd = mkd_count(det); k < nd; k++)
		ok &= mkd_status_lifecycle_active(mkd_at(det, k));
	if (!ok)
		return 0;
	if (!clr_all_inert())
		mkd_status_model_unhook();
	active = 0;
	changed = NULL;
	if (cells)
		MV(cells, "removeAllObjects");
	mkd_hook_remove(&exph);
	mkd_hook_table_remove(hooks, H_CNT);
	return 1;
}
int
mkd_status_lifecycle_ready(void)
{
	size_t i;

	if (active || exph.method)
		return 0;
	for (i = 0; i < H_CNT; i++)
		if (hooks[i].method)
			return 0;
	return 1;
}
void
mkd_status_lifecycle_clear(void)
{
	mkd_assign((&cells), 0);
	clr_all_inert();
	if (!regh.method && r_ret) {
		CFRelease(r_ret);
		r_ret = NULL;
	}
}
int
mkd_status_lifecycle_retire_fallback(id it, id w, id rt, int ctx,
                                      uint64_t *io)
{
	struct lc *n;
	BOOL sv;
	__block int done = 0;
	if (!mkd_mainthread() || !resf() || !mkd_kind(it, SI) ||
	    !mkd_kind(w, SBW))
		return 0;
	if ((n = lhas(it, F_FB, 0)))
		return io ? (*io = n->identity, 1) : 1;
	if (!mkd_status_model_hold(w))
		return 0;
	sv = MB(w, "isReleasedWhenClosed");
	mkd_ar((id)CFRetain(w));
	if (ltry(NULL,
	         ^{
		   MV1(w, "setReleasedWhenClosed:", BOOL, NO),
			   detach_win(it, w, 0, 1);
		   if (mkd_status_model_dispose(it, w) &&
		       (!ctx || mkd_status_model_attach(w, rt)))
			   done = 1;
		 }) ||
	    !done || ML(w, "windowNumber") != -1 ||
	    (ctx && !mkd_status_model_context(w))) {
		rb_model(it, w, 1, 1);
		MV1(w, "setReleasedWhenClosed:", BOOL, sv);
		mkd_status_model_forget(w);
		return 0;
	}
	if (!(n = lfind(it, 1))) {
		rb_model(it, w, 1, 1);
		MV1(w, "setReleasedWhenClosed:", BOOL, sv);
		mkd_status_model_forget(w);
		return 0;
	}
	mkd_assign((&n->model), w);
	n->identity = nextid();
	n->flags = (n->flags & ~(F_REM | F_REL | F_CTX)) | F_FB |
	           (sv ? F_REL : 0) | (ctx ? F_CTX : 0);
	return io ? (*io = n->identity, 1) : 1;
}
int
mkd_status_lifecycle_restore_fallback(id it, id w, int rem)
{
	struct lc *n = lhas(it, F_FB, 0);
	int gone = !it || rem || (n && (n->flags & F_REM));
	int had = n != NULL, rel = n && (n->flags & F_REL);
	id win = w ? w : (n && n->model ? mkd_ar((id)CFRetain(n->model)) : 0);
	if (n) {
		n->flags &= ~(F_FB | F_REM | F_REL | F_CTX);
		mkd_assign((&n->model), 0);
		lprune();
	}
	if (!win)
		return 0;
	mkd_status_model_detach(win);
	if (gone || !resf()) {
		mkd_status_model_forget(win);
		return 0;
	}
	rb_model(it, win, 1, 0);
	if (had)
		MV1(win, "setReleasedWhenClosed:", BOOL, rel);
	mkd_status_model_forget(win);
	return 1;
}
void
mkd_status_lifecycle_wake_fallback(id it)
{
	if (!it)
		return;
	(hooks[H_ADJ].method && hooks[H_ADJ].original) ?
		C0(H_ADJ, it, MKD_SEL("_adjustLength")) :
		MV(it, "_adjustLength");
	MV(it, "_wakeStatusItem");
}
int
mkd_status_lifecycle_fallback_removed(id it)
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
mkd_status_registration_hook(void)
{
	Class cs[2] = { objc_getClass("NSCGSStatusItem"), objc_getClass(LC) };
	struct mkd_ivar_desc iv[5] = {
		{ 0, "_windowID", "I", 0, NULL, &r_wo },
		{ 0, "_parentWindowID", "I", 0, NULL, &r_po },
		{ 1, "_cgsItem", "@\"NSCGSStatusItem\"", 0, &r_cgs, NULL },
		{ 1, "_fWindow", "@\"" SBW "\"", 0, &r_win, NULL },
		{ 1, "_replicants", "@\"NSSet\"", 0, &r_rep, NULL },
	};
	if (!mkd_bind_ivars(cs, iv, 5))
		return 0;
	if (!r_ret)
		r_ret = CFSetCreateMutable(NULL, 0, NULL);
	return mkd_hook_admit(&regh, "NSCGSStatusItem",
	                       "setInstalled:", "v20@0:8B16", 0, 0,
	                       (IMP)r_setinst);
}
void
mkd_status_registration_unhook(void)
{
	mkd_hook_remove(&regh);
}
int
mkd_status_registration_ready(void)
{
	return !regh.method;
}
static void
r_inst(id it, BOOL v)
{
	id rs = MID(object_getIvar(it, r_rep), "allObjects"), cgs, r;
	unsigned long i, n = mkd_count(rs);
	for (i = 0; i <= n; i++)
		if (mkd_kind(((r = i ? mkd_at(rs, (i - 1)) : it)), LC) &&
		    (cgs = object_getIvar(r, r_cgs)))
			((void (*)(id, SEL, BOOL))regh.original)(
				cgs, MKD_SEL("setInstalled:"), v);
}
void
mkd_status_registration_closed(id w, id it)
{
	const void *k = MKD_SEL("mkdMenubarStatusClosedItems");
	id cl = mkd_assoc(w, k);
	if (!cl) {
		cl = mkd_weakset();
		mkd_setassoc(w, k, cl);
	}
	if (it)
		mkd_add(cl, it);
}
static long
r_wn(id it)
{
	id w;
	return regh.method && r_ret && mkd_kind(it, LC) &&
	                       (w = object_getIvar(it, r_win)) ?
	               ML(w, "windowNumber") :
	               0;
}
int
mkd_status_registration_retire(id it)
{
	long w = r_wn(it);
	return w > 0 ? (CFSetAddValue(r_ret, RKEY(w)), r_inst(it, NO), 1) : 0;
}
void
mkd_status_registration_restore(id it)
{
	long w = r_wn(it);
	if (w > 0 && CFSetContainsValue(r_ret, RKEY(w))) {
		CFSetRemoveValue(r_ret, RKEY(w));
		r_inst(it, MB(it, "isVisible"));
	}
}
