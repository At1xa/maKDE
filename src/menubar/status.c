#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../panel/tray-grid.h"
#include "command-reply.h"
#include "image-uuid.h"
#include "menu-control.h"
#include "native-events.h"
#include "panel-geometry.h"
#include "popup-anchor.h"
#include "popup-place.h"
#include "remote.h"
#include "spaces.h"
#include "status-ax.h"
#include "status-lifecycle.h"
#include "status-model.h"
#include "status-order.h"
#include "status-pixels.h"
#include "status-render.h"
#include "status-transport.h"
#include "status-windows.h"
#include "surface.h"
#include "work-area.h"

#define TXT1(a) #a
#define TXT(a) TXT1(a)
#define S(x) sel_registerName(x)
#define C(x) objc_getClass(x)
#define K(o, c) mak4_kind((o), (c))
#define A(p, v) mak4_assign((p), (v))
#define G(d, k) mak4_get((d), k)
#define P(d, k, v) mak4_put((d), k, (v))
#define B(x) mak4_boolean(x)
#define N(x) mak4_number(x)
#define I(x) mak4_integer(x)
#define U(x) mak4_u64(x)
#define EQ(a, b) (!strcmp((a), (b)))
#define IS(w, c) ((c) && (w) && MSG1(BOOL, (w), "isKindOfClass:", Class, (c)))
#define GET(o, s) mak4_obj_getter((o), (s))
#define CH(s) mak4_remote_channel(s)
#define MGET(m, k) MSG1(id, (m), "objectForKey:", id, (k))
#define MKEYS(m) MID(MID((m), "keyEnumerator"), "allObjects")
#define ALL(x) MID((x), "allObjects")
#define WM MC("NSMapTable", "weakToWeakObjectsMapTable")
#define MQ dispatch_get_main_queue()
#define RL CFRunLoopGetMain()
#define PF(v) MV1((v), "setPostsFrameChangedNotifications:", BOOL, YES)
#define DGE() dispatch_group_enter(mak4_calls())
#define DGL() dispatch_group_leave(mak4_calls())
#define DRECT "{CGRect={CGPoint=dd}{CGSize=dd}}"
#define MASK(t) (1ULL << (t))
#define EMP(r) ((r).size.width <= 0 || (r).size.height <= 0)
#define DT(e) ((struct entry *)((char *)(e) + e_off))
#define CTRL(d) ((d)->btn ? (d)->btn : (d)->root)
#define ITEM(e) mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item))
#define IDV(e) (DT(e)->id ? DT(e)->id : (uint64_t)ewinnum(e))
#define ECELL(d) ((d)->cell.width > 0 ? (d)->cell : (d)->pslot.size)
#define PBASE(o, c) class_getMethodImplementation(pbase(o), (c))
#define NEXT(h, c) mak4_addhook_next((h), (c))
#define ASSOC(o, k) mak4_assoc((o), (k))
#define SASSOC(o, k, v) mak4_setassoc((o), (k), (v))
#define NS_EV CLS("NSEvent")
#define RETAG()                                                          \
        (mak4_status_banner_retire_guard(1), mak4_status_agent_retire(), \
         mak4_status_banner_retire_guard(0))
#define WA(p)                         \
        mak4_work_area_notifications( \
                (p).location == MAK4_PANEL_LOCATION_TOP ? (p).thickness : 0)
#define OWN(e) flag_or(GET(ITEM(e), "view"), "mak4OwnTrayView", 0)
#define MLOC() MSG(CGPoint, CLS("NSEvent"), "mouseLocation")
#define DS(p) (*(p) ? (CFRelease(*(p)), *(p) = NULL) : NULL)
#define DP(p)                                                               \
        (MACH_PORT_VALID(*(p)) ?                                            \
                 (mach_port_deallocate(mach_task_self(), *(p)), *(p) = 0) : \
                 (*(p) = 0))
#define RSTR(v) (mak4_responds((v), "mak4PanelDraws:"))
#define K_RET S("mak4MenubarStatusRetire")
#define K_WL S("mak4WindowlessTray")
#define LD 1
#define LU 2
#define RD 3
#define RU 4
#define MV_ 5
#define LGR 6
#define RGR 7
#define ENT 8
#define EXT 9
#define KD_ 10
#define KU_ 11
#define FLG 12
#define APD 15
#define SCR 22
#define OD 25
#define OU 26
#define OGR 27
#define EB_BTN 0
#define EB_RT 1
#define EB_IT 2
#define EB_WN 3
#define EB_ID 4
#define SH_ND 0
#define SH_NDR 1
#define SH_LF 2
#define SH_UF 3
#define SH_POP 4
#define SH_MPOP 5
#define SH_IPOP 6
#define SH_BG 7
#define SH_CNT 8
#define VH_CNT 6
#define EV_ADD 0
#define EV_REM 1
#define EV_CNT 2
#define MH_TL 0
#define MH_ORD 1
#define MH_FRM 2
#define MH_ANM 3
#define MH_ORG 4
#define MH_KEY 5
#define MH_CNT 6
#define BH_BND 0
#define BH_POS 1
#define BH_LAY 2
#define BH_CNT 3
typedef long (*sa_fn)(id, SEL, unsigned long long);

extern id NSApp, NSWindowWillCloseNotification,
	NSViewFrameDidChangeNotification, NSWindowDidMoveNotification,
	NSWindowDidResizeNotification, NSWindowDidChangeScreenNotification,
	NSWindowDidChangeOcclusionStateNotification,
	NSWindowDidExposeNotification, NSWindowDidUpdateNotification,
	NSApplicationDidChangeScreenParametersNotification,
	NSWorkspaceActiveSpaceDidChangeNotification,
	NSPopoverDidCloseNotification, NSSystemClockDidChangeNotification;
extern size_t malloc_size(const void *);
id NSStringFromRect(CGRect);
CGRect NSRectFromString(id);
CGSize NSSizeFromString(id);
const char *mak4_menubar_status_call(const char *, const char *);

struct entry {
	id orig, root, scene, reps, np, ncs, btn, obs, bh, sap;
	void *item;
	struct mak4_weak *wk;
	const char *ap;
	uint64_t id, seq;
	Class bcls, px, ccls, cpx;
	CGRect sfrm, pslot;
	unsigned long smsk, rnd, pub;
	unsigned long long amask;
	CGFloat pedge, psp, psc, ssc;
	CGSize rsz, cell;
	CGPoint dorg;
	IOSurfaceRef px_s, rel_s;
	struct Mak4StatusCanvas cvs;
	struct PopupMargin mod_m;
	CGSize mod_msz;
	int has_mod_m;
	BOOL lc, str, spost, hov, open, svis, rast, dirty, pbd, ret, pdr, hl;
	unsigned popc;
	uint8_t pbtn, has_amask;
};
struct irec {
	id scene, wins, win, item;
	int clk;
};
struct cc_pad_meta {
	int ok;
	Class mc_cls, mpc_cls, bb_cls;
	ptrdiff_t win_owner, mc_pc, mc_mod, mpc_insets;
	void *(*weak_load)(void *);
	void (*swift_rel)(void *);
};
struct mod_top_pad {
	double orig_top, extra_top;
	int active;
};
struct bd_state {
	CGRect raw_bounds;
	CGPoint raw_pos;
	double applied_ext;
	int has_bounds, has_pos, applied_up;
};
struct mon_rec {
	struct mak4_weak *wtok;
	void (^orig)(id);
	unsigned long long msk;
};
struct rt_rec {
	id v, e;
};
struct mod_margin {
	struct PopupMargin m;
	uintptr_t tag;
};
struct addhook_desc {
	const char *sel, *enc;
	IMP imp;
};
static const uint8_t cc_uuid[16] = { 0x88, 0x52, 0x73, 0xcf, 0xc3, 0x96,
                                     0x35, 0x70, 0x83, 0x4a, 0x4a, 0x40,
                                     0x48, 0x45, 0x2f, 0xd9 };

static ptrdiff_t e_off;
static Class e_cls, a_cls;
static struct mak4_hook sths[SH_CNT], evh[EV_CNT], timrh, timmh;
static struct mak4_addhook modhk[MH_CNT], bdhk[BH_CNT];
static CGContextRef sctx;
static int mod_in, bd_in, clk_susp, tim_dirty, tim_open, ag_on, role, rndr,
	inst, lpend, laying, sdirty, hcust, hbtns = 1, pend, pflt = 1,
					    ploc = MAK4_PANEL_LOCATION_TOP;
static id ancs, ents, obs, sobs, prxs, cfg, rej, psurfs, pobs, pentry, mods,
	bds, pops;
static struct irec *inerts;
static struct rt_rec *rts;
static struct mon_rec *mons;
static size_t ninerts, nrt, crt, nmons, cmons;
static dispatch_source_t clk_tmr;
static CFRunLoopObserverRef scobs;
static double ptime;
static struct cc_pad_meta cc_pad;
static unsigned idepth;
static unsigned long e_live, a_live, gen, nlay, nobs, kcls, pxr, pxp, pxf;
static kern_return_t pxlast;
static mach_port_t pxhost;
static struct mak4_status_owner *pxtr;
static struct mak4_status_retry pxret;
static CGFloat pright = -1, py_, pht, awid = -1;
static uint64_t pspc;
static const char *mst = "off";
static CFMessagePortRef ctlp;
static struct {
	id e[16], m[16];
	int n, d, wk;
} trk;
static const short wsub = 0x4d34;
static const char pmkey, phkey, wkey, tpkey, bdkey, pankey, pkkey;

static void listen(void);
static void schedlay(void);
static void setact(id, int);
static int present(id, id);
static void unhost(id, int);
static void retire(void);
static void (^const retblk)(void) = ^{
  retire();
};

static void
sdirty_cb(void)
{
	sdirty = 1, schedlay();
}
static int
is_sub(Class a, Class b)
{
	for (; a && b; a = class_getSuperclass(a))
		if (a == b)
			return 1;
	return 0;
}
static int
flag_or(id o, const char *s, int fb)
{
	SEL sl = S(s);
	Method m = o ? class_getInstanceMethod(object_getClass(o), sl) : NULL;
	return m && EQ(method_getTypeEncoding(m), "B16@0:8") ?
	               ((BOOL (*)(id, SEL))objc_msgSend)(o, sl) :
	               fb;
}
static id fmt(const char *, ...) __attribute__((format(printf, 1, 2)));
static id
fmt(const char *f, ...)
{
	char b[512];
	va_list ap;
	va_start(ap, f), vsnprintf(b, sizeof(b), f, ap), va_end(ap);
	return STR(b);
}
static int
vec_grow(void **p, size_t *cap, size_t n, size_t esz)
{
	size_t nc;
	void *nr;
	if (n < *cap)
		return 1;
	nc = *cap ? *cap * 2 : 16;
	if (!(nr = realloc(*p, nc * esz)))
		return 0;
	return *p = nr, *cap = nc, 1;
}
static int
assoc_get_pod(id o, const void *k, void *out, size_t sz)
{
	CFDataRef d = o ? (CFDataRef)mak4_assoc(o, k) : NULL;
	if (!d || CFGetTypeID(d) != CFDataGetTypeID() ||
	    (size_t)CFDataGetLength(d) != sz)
		return memset(out, 0, sz), 0;
	return memcpy(out, CFDataGetBytePtr(d), sz), 1;
}
static void
assoc_set_pod(id o, const void *k, const void *v, size_t sz)
{
	CFDataRef d =
		v ? CFDataCreate(NULL, (const UInt8 *)v, (CFIndex)sz) : NULL;
	mak4_setassoc(o, k, (id)d);
	if (d)
		CFRelease(d);
}
static void
clear_pentry(id e)
{
	if (e && mak4_ar(objc_loadWeakRetained(&pentry)) == e)
		objc_storeWeak(&pentry, 0);
}
static long
ewinnum(id e)
{
	long w = DT(e)->orig ? ML(DT(e)->orig, "windowNumber") : 0;
	return w > 0 ? w : 0;
}
static uint64_t
eseq(id e)
{
	struct entry *d = DT(e);
	if (!d->seq)
		d->seq = mak4_status_order_key(ITEM(e), (uint64_t)ewinnum(e),
		                               d->id);
	return d->seq;
}
static void
e_dealloc(id e, SEL s)
{
	struct entry *d = DT(e);
	id *f = &d->orig;
	int i;
	mak4_status_canvas_clear(&d->cvs), DS(&d->px_s), DS(&d->rel_s);
	objc_storeWeak((id *)&d->item, 0), mak4_weak_release(d->wk);
	for (i = 0; i < 10; i++)
		A(&f[i], 0);
	*d = (struct entry){ 0 }, MSUPER(void, e, C("NSObject"), s), e_live--;
}
static id
e_new(void)
{
	static const struct mak4_method_spec sp[1] = { { (IMP)e_dealloc,
	                                                 "dealloc" } };
	char nm[64];
	id e;
	if (!e_cls) {
		snprintf(nm, sizeof(nm), "MAK4StatusEntry_%p",
		         (const void *)&e_cls);
		if (!(e_cls = mak4_define_class_spec("NSObject", nm,
		                                     sizeof(struct entry), sp,
		                                     1, &e_off)))
			return 0;
	}
	if (!(e = MID((id)e_cls, "alloc")))
		return 0;
	return e_live++,
	       (e = MID(e, "init")) ? (DT(e)->pedge = NAN, mak4_ar(e)) : 0;
}
static id
eby(int m, id o, uint64_t idv)
{
	unsigned long i, n = mak4_count(ents);
	id e;
	struct entry *d;
	if (m != EB_ID && !o)
		return 0;
	for (i = 0; i < n; i++) {
		e = mak4_at(ents, i), d = DT(e);
		if ((m == EB_BTN && d->btn == o && d->rast) ||
		    (m == EB_RT && d->root == o && d->rast) ||
		    (m == EB_IT && ITEM(e) == o) ||
		    (m == EB_WN && d->orig == o) ||
		    (m == EB_ID && IDV(e) == idv))
			return e;
	}
	return 0;
}
static void
setcev(id ev)
{
	SEL s = S("_setCurrentEvent:");
	Method m = class_getInstanceMethod(C("NSApplication"), s);
	if (m && EQ(method_getTypeEncoding(m), "v24@0:8@16"))
		((void (*)(id, SEL, id))objc_msgSend)(NSApp, s, ev);
}
static Ivar aiv_iv;
static int
isrep(id it)
{
	if (!aiv_iv)
		aiv_iv = class_getInstanceVariable(C("NSStatusItem"),
		                                   "_activeItem");
	return K(it, "NSStatusItem") &&
	       ((aiv_iv && object_getIvar(it, aiv_iv)) ||
	        IS(it, C("NSStatusItemReplicant")));
}
static id
logitem(id it)
{
	unsigned d;
	for (d = 0; it && isrep(it) && d < 8; ++d) {
		id p = aiv_iv ? object_getIvar(it, aiv_iv) : nil;
		if (!p)
			p = GET(it, "parentItem");
		if (!K(p, "NSStatusItem") || p == it)
			return 0;
		it = p;
	}
	return isrep(it) ? 0 : it;
}
static CGRect
dslot(id e)
{
	struct entry *d = DT(e);
	CGRect sl = d->pslot;
	if (!EMP(sl))
		sl.origin.x += d->dorg.x,
			sl.size.width = mak4_bounds(d->root).size.width;
	return sl;
}
static void
rt_reg(id rt, id e)
{
	size_t i;
	if (!rt || !e)
		return;
	for (i = 0; i < nrt; i++)
		if (rts[i].v == rt)
			return (void)(rts[i].e = e);
	if (vec_grow((void **)&rts, &crt, nrt, sizeof(*rts)))
		rts[nrt++] = (struct rt_rec){ rt, e };
}
static id
rowner(id v)
{
	size_t i;
	if (!inst || !nrt)
		return 0;
	for (; v; v = MID(v, "superview"))
		for (i = 0; i < nrt; i++)
			if (rts[i].v == v)
				return rts[i].e;
	return 0;
}
static id
v_ent(id v)
{
	id w;
	return !inst || !v || !nrt ||
	                       ((w = MID(v, "window")) &&
	                        !mak4_status_model_context(w)) ?
	               0 :
	               rowner(v);
}
static id
vroot(id v, CGRect *sl)
{
	id e = v_ent(v);
	if (!e)
		return 0;
	if (sl)
		*sl = dslot(e);
	return DT(e)->root;
}
static void
vmark(id v)
{
	id e = v_ent(v);
	struct entry *d = e ? DT(e) : NULL;
	if (d && !d->pdr && !d->dirty)
		d->dirty = YES, schedlay();
}

static void
v_nd(id s, SEL c, BOOL v)
{
	((void (*)(id, SEL, BOOL))sths[SH_ND].original)(s, c, v);
	if (v)
		vmark(s);
}
static void
v_ndr(id s, SEL c, CGRect r)
{
	((void (*)(id, SEL, CGRect))sths[SH_NDR].original)(s, c, r), vmark(s);
}
static int
vscr(id s)
{
	id w;
	return !rndr && (!(w = MID(s, "window")) ||
	                 ML(w, "windowNumber") == -1 || vroot(s, NULL));
}
static void
v_lock(id s, SEL c)
{
	id gc = CLS("NSGraphicsContext");
	if (!vscr(s))
		return ((void (*)(id, SEL))sths[SH_LF].original)(s, c);
	if (!sctx) {
		CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
		sctx = CGBitmapContextCreate(
			NULL, 1, 1, 8, 4, cs,
			kCGImageAlphaPremultipliedFirst |
				kCGBitmapByteOrder32Little);
		CGColorSpaceRelease(cs);
	}
	MV(gc, "saveGraphicsState");
	if (sctx)
		CGContextSaveGState(sctx),
			MV1(gc, "setCurrentContext:", id,
			    MSG2(id, gc,
			         "graphicsContextWithCGContext:flipped:",
			         CGContextRef, sctx, BOOL,
			         MB(s, "isFlipped")));
}
static void
v_unlock(id s, SEL c)
{
	if (!vscr(s))
		return ((void (*)(id, SEL))sths[SH_UF].original)(s, c);
	if (sctx)
		CGContextRestoreGState(sctx);
	MV(CLS("NSGraphicsContext"), "restoreGraphicsState");
}
static BOOL
v_yes(id a, SEL s)
{
	return (void)a, (void)s, YES;
}
static BOOL
v_no(id a, SEL s)
{
	return (void)a, (void)s, NO;
}
static void
v_agone(id a, SEL s)
{
	MSUPER(void, a, C("NSWindow"), s), a_live--;
}

static id
pop_detach(id pop)
{
	id tk = pop ? ASSOC(pop, &pkkey) : nil,
	   pa = pop ? ASSOC(pop, &pankey) : nil,
	   en = pop && pops ? MGET(pops, pop) : nil;
	if (tk)
		MV1(mak4_nc(), "removeObserver:", id, tk), --nobs,
			SASSOC(pop, &pkkey, nil);
	if (pa)
		MV1(pop, "setAnimates:", BOOL, mak4_flag(pa)),
			SASSOC(pop, &pankey, nil);
	if (pop && pops)
		MV1(pops, "removeObjectForKey:", id, pop);
	return en;
}
static CGRect
anchor_rect(id rt, CGRect sl)
{
	id e = rowner(rt);
	struct entry *d = e ? DT(e) : NULL;
	if (ploc == MAK4_PANEL_LOCATION_BOTTOM && d && !isnan(d->pedge) &&
	    d->pedge > CGRectGetMaxY(sl))
		sl.size.height = d->pedge - sl.origin.y;
	return sl;
}
static void
v_pop(id s, SEL c, CGRect r, id v, unsigned long edge)
{
	static const struct mak4_method_spec asp[3] = {
		{ (IMP)v_yes, "isVisible" },
		{ (IMP)v_no, "canBecomeKeyWindow" },
		{ (IMP)v_agone, "dealloc" },
	};
	id rt, an, e, tok;
	struct entry *d;
	CGRect sl;
	char nm[64];
	if ((rt = vroot(v, &sl))) {
		if (EMP(sl))
			return;
		sl = anchor_rect(rt, sl), e = rowner(rt), d = e ? DT(e) : NULL;
		if ((an = MGET(ancs, rt))) {
			if (!CGRectEqualToRect(mak4_frame(an), sl))
				MV2(an, "setFrame:display:", CGRect, sl, BOOL,
				    NO);
		} else {
			if (!a_cls) {
				snprintf(nm, sizeof(nm), "MAK4StatusAnchor_%p",
				         (const void *)&a_cls);
				if (!(a_cls = mak4_define_class_spec(
					      "NSWindow", nm, 0, asp, 3,
					      NULL)))
					return;
			}
			if (!(an = MID((id)a_cls, "alloc")))
				return;
			a_live++;
			if (!(an = MSG4(id, an,
			                "initWithContentRect:styleMask:"
			                "backing:defer:",
			                CGRect, sl, unsigned long, 0UL,
			                unsigned long, 2UL, BOOL, YES)))
				return;
			MV1(an, "setReleasedWhenClosed:", BOOL, NO),
				mak4_set(ancs, rt, an), CFRelease(an);
		}
		MV1(an, "setLevel:", long, (long)(kCGStatusWindowLevel + 2));
		if (e && d && d->rast && !ASSOC(s, &pkkey)) {
			SASSOC(s, &pankey, B(MB(s, "animates"))),
				MV1(s, "setAnimates:", BOOL, NO);
			d->popc++, d->open = YES, setact(e, 1);
			if (!pops)
				A(&pops, WM);
			mak4_set(pops, s, e);
			if ((tok = mak4_addobs(
				     mak4_nc(), NSPopoverDidCloseNotification,
				     s, 0, ^(id n) {
				       id en = pop_detach(MID(n, "object"));
				       struct entry *ed;
				       if (!en || !ents || !mak4_has(ents, en))
					       return;
				       ed = DT(en), ed->popc -= !!ed->popc,
				       ed->open = ed->popc > 0;
				       if (inst && !ed->open)
					       ed->hov = ed->svis &&
					                 CGRectContainsPoint(
								 ed->pslot,
								 MLOC()),
					       setact(en, ed->hov);
				     })))
				SASSOC(s, &pkkey, tok), ++nobs;
		}
		r = MSG2(CGRect, v, "convertRect:toView:", CGRect, r, id, rt);
		if (ploc == MAK4_PANEL_LOCATION_BOTTOM)
			r.origin.y = 0, r.size.height = sl.size.height;
		v = MID(an, "contentView");
	}
	if (ploc == MAK4_PANEL_LOCATION_BOTTOM && edge == 1)
		edge = 3;
	((void (*)(id, SEL, CGRect, id, unsigned long))sths[SH_POP].original)(
		s, c, r, v, edge);
}
static BOOL
v_mpop(id s, SEL c, id it, CGPoint pt, id v)
{
	id rt, e;
	CGRect sl;
	if (inst && v && !MID(v, "window") && (rt = vroot(v, &sl)) &&
	    (e = rowner(rt)) && DT(e)->svis && present(e, s))
		return YES;
	return ((BOOL (*)(id, SEL, id, CGPoint, id))sths[SH_MPOP].original)(
		s, c, it, pt, v);
}
static void
vslot(id rt, CGRect sl)
{
	id an = ancs ? MGET(ancs, rt) : 0;
	sl = anchor_rect(rt, sl);
	if (an && !EMP(sl) && !CGRectEqualToRect(mak4_frame(an), sl))
		MV2(an, "setFrame:display:", CGRect, sl, BOOL, NO);
}
static id
vstr(id rt, const char *nm)
{
	SEL s = S(nm);
	id v = mak4_responds(rt, nm) ? ((id (*)(id, SEL))objc_msgSend)(rt, s) :
	                               mak4_assoc(rt, s);
	return K(v, "NSString") ? v : 0;
}
static void
setact(id e, int act)
{
	struct entry *d = DT(e);
	int on = act != 0;
	if (d->rast && (d->btn || !OWN(e)) && d->hl != on)
		d->hl = on, d->dirty = YES, schedlay();
}
static void
set_hov(id e, int on)
{
	struct entry *d = DT(e);
	d->hov = on != 0;
	if (!d->hov)
		d->pbtn = 0;
	setact(e, d->hov || d->open || d->pbtn);
}
static void
setpdr(id e, BOOL dr)
{
	struct entry *d = DT(e);
	if (d->pdr == dr)
		return;
	d->pdr = dr;
	if (dr)
		DS(&d->px_s);
	if (RSTR(d->root))
		((void (*)(id, SEL, BOOL))objc_msgSend)(
			d->root, S("mak4PanelDraws:"), dr);
	if (!dr)
		d->dirty = YES, schedlay();
}
static void
setslot(id e, CGRect f)
{
	struct entry *d = DT(e);
	if (EMP(f))
		return;
	d->pslot = f;
	if (d->lc || d->ret)
		mak4_status_lifecycle_place(ITEM(e), f);
	if (d->rast && !d->scene)
		vslot(d->root, dslot(e));
}

static int
inband(CGPoint pt)
{
	id ls = mak4_screens();
	unsigned long i, n = mak4_count(ls);
	for (i = 0; i < n; i++) {
		id scr = mak4_at(ls, i);
		CGRect f = mak4_frame(scr);
		if (CGRectContainsPoint(f, pt)) {
			int flt = pflt && !mak4_native_fullscreen(
						  mak4_screen_display(scr));
			double b = pht +
			           (flt ? 2 * MAK4_PANEL_FLOATING_GAP : 0) + 1;
			return ploc == MAK4_PANEL_LOCATION_BOTTOM ?
			               pt.y <= CGRectGetMinY(f) + b :
			               pt.y >= CGRectGetMaxY(f) - b;
		}
	}
	return 0;
}
static CGPoint
evpt(id ev)
{
	id w = MID(ev, "window");
	CGEventRef cg;
	if (w)
		return MSG1(CGPoint, w, "convertPointToScreen:", CGPoint,
		            MSG(CGPoint, ev, "locationInWindow"));
	if ((cg = MSG(CGEventRef, ev, "CGEvent"))) {
		CGPoint g = CGEventGetLocation(cg);
		return CGPointMake(
			g.x, CGRectGetMaxY(mak4_frame(
				     MID(mak4_screens(), "firstObject"))) -
				     g.y);
	}
	return MLOC();
}
static int
tdown(id ow, id ev)
{
	return (void)ow, trk.d && trk.n && inband(evpt(ev)) ?
	                         (mak4_native_events_cancel(trk.m[0]), 1) :
	                         0;
}
static int
tpass(id a, id b)
{
	return (void)a, (void)b, 0;
}
static id
sscr(id e)
{
	id sc = mak4_screen_for_rect(DT(e)->pslot);
	if (!sc && DT(e)->orig)
		sc = MID(DT(e)->orig, "screen");
	return sc ? sc : MC("NSScreen", "mainScreen");
}
struct pctx {
	id e;
	int hk, ent;
};
static void
pdone(struct pctx *p)
{
	struct entry *d = DT(p->e);
	id pop;
	if (p->hk)
		mak4_native_events_remove();
	d->open = NO, d->hov = CGRectContainsPoint(d->pslot, MLOC()),
	setact(p->e, d->hov);
	if (trk.n)
		pop = trk.e[--trk.n], A(&trk.m[trk.n], 0), trk.e[trk.n] = 0,
		mak4_rel(pop);
	while (trk.d == 1 && trk.wk) {
		id oth = mak4_arr(), ev;
		unsigned long i;
		trk.wk = 0;
		while ((ev = MSG4(id, NSApp,
		                  "nextEventMatchingMask:untilDate:inMode:"
		                  "dequeue:",
		                  unsigned long long, MASK(APD), id, 0, id,
		                  (id)kCFRunLoopDefaultMode, BOOL, YES)))
			if (MSG(short, ev, "subtype") != wsub ||
			    ML(ev, "data1") != (long)&trk)
				mak4_add(oth, ev);
		for (i = mak4_count(oth); i > 0; i--)
			MV2(NSApp, "postEvent:atStart:", id,
			    mak4_at(oth, i - 1), BOOL, YES);
	}
	--trk.d, CFRelease(p->e);
	if (p->ent)
		DGL();
}
static int
present(id e, id pop)
{
	static const struct Mak4NativeEventCalls cs = { tpass, tpass, 0, 0,
	                                                tdown };
	struct entry *d = DT(e);
	id m = pop ? pop : MID(ITEM(e), "menu");
	CGRect bar = d->pslot, scr;
	CGFloat ed;
	int top;
	if (!m || !d->rast || trk.n >= 16)
		return 0;
	scr = mak4_frame(sscr(e)),
	top = CGRectGetMidY(bar) >= CGRectGetMidY(scr);
	ed = !isnan(d->pedge) ?
	             d->pedge :
	             (top ? CGRectGetMinY(bar) : CGRectGetMaxY(bar));
	++trk.d, trk.e[trk.n] = (id)CFRetain(e), trk.m[trk.n] = 0;
	A(&trk.m[trk.n++], m), d->open = YES, setact(e, 1);
	{
		struct pctx p
			__attribute__((cleanup(pdone))) = { (id)CFRetain(e), 0,
			                                    1 };
		DGE(), p.hk = trk.d == 1 && mak4_native_events_install(&cs);
		mak4_popup_menu_present(m, CGRectGetMinX(bar), ed, top);
	}
	return 1;
}

static Class
pbase(id o)
{
	Class t;
	for (t = object_getClass(o); t; t = class_getSuperclass(t))
		if (mak4_has(prxs, (id)t))
			return class_getSuperclass(t);
	return object_getClass(o);
}
static BOOL
sopen(id e, BOOL on)
{
	if (!e)
		return on;
	if (!on && DT(e)->popc)
		return DT(e)->open = YES, setact(e, 1), NO;
	return DT(e)->open = on, setact(e, on || DT(e)->hov), NO;
}
static void
pact(id s, SEL c, id a)
{
	id e = eby(EB_BTN, s, 0);
	if (!e || !present(e, 0))
		((void (*)(id, SEL, id))PBASE(s, c))(s, c, a);
}
static Class
pcls(id s, SEL c)
{
	return (void)c, pbase(s);
}
static void
phl(id s, SEL c, BOOL on)
{
	on = sopen(eby(EB_BTN, s, 0), on);
	((void (*)(id, SEL, BOOL))PBASE(s, c))(s, c, on);
}
static void
pchl(id s, SEL c, BOOL on, CGRect f, id v)
{
	on = sopen(eby(EB_BTN, v, 0), on);
	((void (*)(id, SEL, BOOL, CGRect, id))PBASE(s, c))(s, c, on, f, v);
}
static long
psendact(id s, SEL c, unsigned long long m)
{
	id e = eby(EB_BTN, s, 0);
	long r = ((sa_fn)PBASE(s, c))(s, c, m);
	if (e)
		DT(e)->amask = m, DT(e)->has_amask = 1;
	return r;
}
static long
pcsendact(id s, SEL c, unsigned long long m)
{
	unsigned long i, n;
	long r = ((sa_fn)PBASE(s, c))(s, c, m);
	for (i = 0, n = mak4_count(ents); i < n; i++) {
		struct entry *d = DT(mak4_at(ents, i));
		if (d->btn && MID(d->btn, "cell") == s)
			return d->amask = m, d->has_amask = 1, r;
	}
	return r;
}
static Class
mkproxy(Class t, int cell)
{
	static const struct mak4_method_spec bsp[4] = {
		{ (IMP)pact,
		  "v24@0:8@16|mouseDown: rightMouseDown: performClick:" },
		{ (IMP)pcls, "#16@0:8|class" },
		{ (IMP)phl, "v20@0:8B16|highlight: setHighlighted:" },
		{ (IMP)psendact, "sendActionOn:" },
	},
	                                     csp[3] = {
		{ (IMP)pchl, "highlight:withFrame:inView:" },
		{ (IMP)pcls, "#16@0:8|class" },
		{ (IMP)pcsendact, "sendActionOn:" },
	};
	char nm[256];
	Class p;
	if (cell &&
	    !class_getInstanceMethod(t, S("highlight:withFrame:inView:")))
		return Nil;
	snprintf(nm, sizeof(nm), "%s_%s", TXT(MAK4_STATUS_CLASS),
	         class_getName(t));
	p = mak4_define_class_spec(class_getName(t), nm, 0, cell ? csp : bsp,
	                           cell ? 3 : 4, NULL);
	return p && class_getSuperclass(p) == t ? (mak4_add(prxs, (id)p), p) :
	                                          Nil;
}
static void
ibg(id s, SEL c, CGRect r, BOOL hl)
{
	id e;
	if (inst && (e = eby(EB_IT, s, 0)))
		hl = DT(e)->open != hl ? sopen(e, hl) : NO;
	((void (*)(id, SEL, CGRect, BOOL))sths[SH_BG].original)(s, c, r, hl);
}

static id
natitem(id w, id *btn, int rep)
{
	Class rc = C("NSStatusBarContentView"), bc = C("NSStatusBarButton");
	id rt = MID(w, "contentView"), wr, cd, it;
	if (!rc || !bc || !rt || object_getClass(rt) != rc ||
	    mak4_count(MID(rt, "subviews")) != 1)
		return 0;
	wr = MID(MID(rt, "subviews"), "firstObject");
	if (object_getClass(wr) != C("NSView") ||
	    mak4_count(MID(wr, "subviews")) != 1)
		return 0;
	cd = MID(MID(wr, "subviews"), "firstObject");
	if (rep && IS(cd, bc) && mak4_has(prxs, (id)object_getClass(cd)))
		object_setClass(cd, class_getSuperclass(object_getClass(cd)));
	if (!IS(cd, bc) || object_getClass(cd) != MSG(Class, cd, "class"))
		return 0;
	it = GET(cd, "_statusItem");
	if (!K(it, "NSStatusItem"))
		it = GET(w, "statusItem");
	return K(it, "NSStatusItem") && MID(it, "button") == cd &&
	                       !MID(it, "view") ?
	               (*btn = cd, it) :
	               0;
}
static id
custitem(id w)
{
	Class rc = C("NSStatusBarContentView");
	id rt = MID(w, "contentView"), it = GET(w, "statusItem"), c;
	if (!K(it, "NSStatusItem") || !rc ||
	    (mak4_visible(it) && (!rt || object_getClass(rt) != rc)))
		return 0;
	c = MID(it, "view");
	return c && c != rt &&
	                       ((rt &&
	                         MSG1(BOOL, c, "isDescendantOf:", id, rt)) ||
	                        (!mak4_visible(it) &&
	                         (!MID(c, "window") ||
	                          MID(c, "window") == w))) ?
	               it :
	               0;
}
static int
ancd(id e, CGPoint pt, CGFloat h)
{
	struct entry *d;
	CGFloat lo, hi;
	if (!e || !(d = DT(e))->rast || !d->svis || !mak4_has(ents, e))
		return 0;
	lo = CGRectGetMinY(d->pslot) - 8, hi = CGRectGetMaxY(d->pslot) + 8;
	return (pt.y >= lo && pt.y <= hi) ||
	       (h > 0 && pt.y - h >= lo && pt.y - h <= hi);
}
static void
expopen(id e, BOOL open)
{
	struct entry *d = e ? DT(e) : NULL;
	if (d && d->ap && EQ(d->ap, "controlcenter") && d->open != open)
		d->open = open, schedlay();
}
static int
mod_unsettled(struct PopupMargin m, CGSize sz, double extra_top)
{
	double dt;
	if (extra_top > 0.5 && m.top >= extra_top - 0.5)
		dt = fmin(extra_top, m.top), m.top -= dt, sz.height -= dt;
	return m.top < -0.5 || m.bottom < -0.5 || m.left < -0.5 ||
	       m.right < -0.5 ||
	       (sz.height > 0 && (m.top > fmax(64.0, sz.height * 0.12) ||
	                          sz.height - m.top - m.bottom < 40.0)) ||
	       (sz.width > 0 && sz.width - m.left - m.right < 40.0);
}
static id
pget(void)
{
	id e = mak4_ar(objc_loadWeakRetained(&pentry));
	return e && DT(e)->scene && mak4_uptime() - ptime > 0.5 ?
	               (objc_storeWeak(&pentry, 0), (id)0) :
	               e;
}
static int
mod_is_bottom(id w)
{
	id e = w && mods ? MGET(mods, w) : nil;
	if (!e)
		e = pget();
	return e && DT(e)->svis ? CGRectGetMidY(DT(e)->pslot) <
	                                  CGRectGetMidY(mak4_frame(sscr(e))) :
	                          ploc == MAK4_PANEL_LOCATION_BOTTOM;
}
static double
mod_sync_top_pad(id w, int force_restore)
{
	struct mod_top_pad st;
	void *owner = NULL, *pc, *mod;
	double *topp, target;
	int had = assoc_get_pod(w, &tpkey, &st, sizeof(st)), is_bento;
	if (force_restore && !had)
		return 0.0;
	if (!cc_pad.ok || !w ||
	    !(owner = cc_pad.weak_load((char *)w + cc_pad.win_owner)) ||
	    ((uintptr_t)owner & 7) ||
	    !is_sub(object_getClass((id)owner), cc_pad.mc_cls) ||
	    malloc_size(owner) < (size_t)cc_pad.mc_pc + sizeof(void *) ||
	    malloc_size(owner) < (size_t)cc_pad.mc_mod + sizeof(void *) ||
	    !(pc = *(void **)((char *)owner + cc_pad.mc_pc)) ||
	    ((uintptr_t)pc & 7) ||
	    !is_sub(object_getClass((id)pc), cc_pad.mpc_cls) ||
	    malloc_size(pc) < (size_t)cc_pad.mpc_insets + 32) {
		if (owner)
			cc_pad.swift_rel(owner);
		if (force_restore)
			assoc_set_pod(w, &tpkey, NULL, 0);
		return st.active ? st.extra_top : 0.0;
	}
	mod = *(void **)((char *)owner + cc_pad.mc_mod);
	topp = (double *)((char *)pc + cc_pad.mpc_insets);
	is_bento = mod && !((uintptr_t)mod & 7) &&
	           is_sub(object_getClass((id)mod), cc_pad.bb_cls);
	if (!force_restore && inst && mod_is_bottom(w)) {
		target = popup_top_pad_target(is_bento, *topp);
		if (!st.active || fabs(*topp - target) > 0.5)
			st = (struct mod_top_pad){ *topp, target - *topp, 1 },
			*topp = target,
			assoc_set_pod(w, &tpkey, &st, sizeof(st)),
			MV1(MID(w, "contentView"), "setNeedsLayout:", BOOL,
			    YES);
	} else if (st.active) {
		if (fabs(*topp - st.orig_top) > 0.5)
			*topp = st.orig_top, MV1(MID(w, "contentView"),
			                         "setNeedsLayout:", BOOL, YES);
		st = (struct mod_top_pad){ 0 };
		assoc_set_pod(w, &tpkey, NULL, 0);
	} else if (force_restore) {
		assoc_set_pod(w, &tpkey, NULL, 0);
	}
	return cc_pad.swift_rel(owner), st.active ? st.extra_top : 0.0;
}
static void
bd_apply(id s, const CGRect *nb, const CGPoint *np, int lay)
{
	struct bd_state st;
	int had = assoc_get_pod(s, &bdkey, &st, sizeof(st)), flips = 0, y_up,
	    do_ext = 0;
	id p, r = s, ks, w, cv, sv;
	unsigned long i, n;
	double ext;
	CGRect bnd, eb;
	CGPoint pos, ep;
	IMP bimp, pimp;
	for (p = MID(s, "superlayer"); p; p = MID(p, "superlayer"))
		flips += !!MB(p, "isGeometryFlipped"), r = p;
	y_up = !(flips & 1);
	if (inst) {
		do_ext = ploc == MAK4_PANEL_LOCATION_BOTTOM;
		if (mods)
			for (ks = MKEYS(mods), i = 0, n = mak4_count(ks);
			     i < n; i++) {
				w = mak4_at(ks, i), cv = MID(w, "contentView");
				sv = cv ? MID(cv, "superview") : nil;
				if ((cv && MID(cv, "layer") == r) ||
				    (sv && MID(sv, "layer") == r)) {
					do_ext = mod_is_bottom(w);
					break;
				}
			}
	}
	ext = do_ext ? 30.0 : 0.0;
	if (lay) {
		if ((!had && ext == 0.0) ||
		    (had && fabs(ext - st.applied_ext) <= 0.5 &&
		     y_up == st.applied_up))
			return;
		if (!had)
			st.raw_bounds = mak4_bounds(s),
			st.raw_pos = MSG(CGPoint, s, "position"),
			st.has_bounds = st.has_pos = 1;
	}
	if (nb)
		st.raw_bounds = *nb, st.has_bounds = 1;
	if (np)
		st.raw_pos = *np, st.has_pos = 1;
	if (bds)
		mak4_add(bds, s);
	bnd = st.has_bounds ? st.raw_bounds : mak4_bounds(s);
	pos = st.has_pos ? st.raw_pos : MSG(CGPoint, s, "position");
	if (lay && !st.has_pos)
		st.raw_pos = pos, st.has_pos = 1;
	popup_backdrop_extend(bnd, pos, MSG(CGPoint, s, "anchorPoint"), ext,
	                      y_up, &eb, &ep);
	st.applied_ext = ext, st.applied_up = y_up;
	assoc_set_pod(s, &bdkey, &st, sizeof(st));
	if (lay)
		mak4_tx_begin();
	bd_in++;
	if ((nb || lay) && (bimp = NEXT(&bdhk[BH_BND], S("setBounds:"))))
		((void (*)(id, SEL, CGRect))bimp)(s, S("setBounds:"), eb);
	if ((np || lay || (nb && st.has_pos)) &&
	    (pimp = NEXT(&bdhk[BH_POS], S("setPosition:"))))
		((void (*)(id, SEL, CGPoint))pimp)(s, S("setPosition:"), ep);
	bd_in--;
	if (lay)
		mak4_tx_commit();
}
static void
bd_setbounds(id s, SEL c, CGRect b)
{
	if (bd_in || MID(s, "modelLayer") != s)
		((void (*)(id, SEL, CGRect))NEXT(&bdhk[BH_BND], c))(s, c, b);
	else
		bd_apply(s, &b, NULL, 0);
}
static void
bd_setpos(id s, SEL c, CGPoint p)
{
	if (bd_in || MID(s, "modelLayer") != s)
		((void (*)(id, SEL, CGPoint))NEXT(&bdhk[BH_POS], c))(s, c, p);
	else
		bd_apply(s, NULL, &p, 0);
}
static void
bd_layout(id s, SEL c)
{
	if (!bd_in && MID(s, "modelLayer") == s)
		bd_apply(s, NULL, NULL, 1);
	((void (*)(id, SEL))NEXT(&bdhk[BH_LAY], c))(s, c);
}
static void
mod_clear_watch(id w)
{
	id a = w ? mak4_assoc(w, &wkey) : nil;
	unsigned long i, n;
	if (!a)
		return;
	for (i = 1, n = mak4_count(a); i < n; i++)
		MV1(mak4_nc(), "removeObserver:", id, mak4_at(a, i)), --nobs;
	mak4_setassoc(w, &wkey, nil);
}
static void
mod_repin(id win)
{
	CGRect wf;
	if (!inst || !win || mod_in || !MB(win, "isVisible") ||
	    !MGET(mods, win))
		return;
	wf = mak4_frame(win);
	MV1(win, "setFrameTopLeftPoint:", CGPoint,
	    CGPointMake(CGRectGetMinX(wf), CGRectGetMaxY(wf)));
}
static void
mod_watch_content(id w, int settled)
{
	id rt, ss, v, c_in = nil, c_any = nil, c, prev, a, tok, wtok = nil;
	CGRect b, f;
	CGFloat area, b_in = 0, b_any = 0;
	unsigned long i, n;
	unsigned long long tag;
	__block CGSize last;
	if (!w || !inst)
		return;
	rt = MID(w, "contentView"), ss = rt ? MID(rt, "subviews") : nil;
	b = rt ? mak4_bounds(rt) : CGRectZero;
	for (i = 0, n = mak4_count(ss); i < n; i++) {
		v = mak4_at(ss, i), f = mak4_frame(v);
		if (MB(v, "isHidden") || MD(v, "alphaValue") <= 0 ||
		    mak4_empty_rect(f))
			continue;
		area = f.size.width * f.size.height;
		if (!CGRectEqualToRect(f, b) && CGRectContainsRect(b, f) &&
		    area > b_in)
			c_in = v, b_in = area;
		if (area > b_any)
			c_any = v, b_any = area;
	}
	if (!(c = c_in ? c_in : (!settled ? (c_any ? c_any : rt) : nil)))
		return;
	tag = ((unsigned long long)(uintptr_t)c) | (settled ? 0ULL : 1ULL);
	if ((prev = ASSOC(w, &wkey)) && mak4_count(prev) >= 1 &&
	    mak4_u64v(mak4_at(prev, 0)) == tag)
		return;
	last = mak4_frame(c).size, mod_clear_watch(w), PF(c);
	tok = mak4_addobs(mak4_nc(), NSViewFrameDidChangeNotification, c, 0,
	                  ^(id note) {
			    id vw = MID(note, "object"),
			       win = vw ? MID(vw, "window") : nil;
			    CGSize sz = vw ? mak4_frame(vw).size : CGSizeZero;
			    if (!win || (!ASSOC(win, &phkey) &&
			                 fabs(sz.width - last.width) < 0.5 &&
			                 fabs(sz.height - last.height) < 0.5))
				    return;
			    last = sz, mod_repin(win);
			  });
	if (!settled)
		wtok = mak4_addobs(mak4_nc(), NSWindowDidResizeNotification, w,
		                   0, ^(id note) {
				     mod_repin(MID(note, "object"));
				   });
	if (tok || wtok)
		a = mak4_arr(), mak4_add(a, U(tag)),
		tok ? (mak4_add(a, tok), ++nobs) : 0,
		wtok ? (mak4_add(a, wtok), ++nobs) : 0, SASSOC(w, &wkey, a);
}
static void
mod_clear_hold(id w, int restore_alpha)
{
	id ah = w ? ASSOC(w, &phkey) : nil;
	double a;
	if (!ah)
		return;
	if (restore_alpha)
		a = mak4_double(ah),
		MV1(w, "setAlphaValue:", double, a > 0.0 ? a : 1.0);
	SASSOC(w, &phkey, nil);
}
static void
mod_reset(id w)
{
	mod_sync_top_pad(w, 1), mod_clear_hold(w, 1), mod_clear_watch(w);
	assoc_set_pod(w, &pmkey, NULL, 0);
}
static CGPoint
bmod(id w, CGPoint pt, CGSize sz, int fr, int *setp)
{
	id pr = pget(), kn, rm, rw, e, inf;
	CGRect nat, scr, wf;
	struct PopupMargin m, cm;
	struct mod_top_pad tp;
	struct mod_margin mm;
	CGFloat ed;
	double etop;
	int laid, top, settled = 1, uns, hm;
	struct entry *d;
	if (setp)
		*setp = 1;
	if (fr && pr && !DT(pr)->scene)
		mak4_set(mods, w, pr);
	kn = pr && fr ? 0 : MGET(mods, w);
	if (pr && DT(pr)->scene && DT(pr)->svis && (!kn || kn == pr))
		kn = pr, objc_storeWeak(&pentry, 0), mak4_set(mods, w, kn);
	if (kn && DT(kn)->scene) {
		if (!DT(kn)->svis)
			return pt;
		if (MB(w, "isVisible"))
			expopen(kn, YES);
		e = kn;
		goto place;
	}
	rm = kn ? kn : pr;
	rw = rm && DT(rm)->root ? MID(DT(rm)->root, "window") : nil;
	nat = rw ? mak4_frame(rw) :
	           (rm && DT(rm)->orig ? mak4_frame(DT(rm)->orig) :
	                                 CGRectZero);
	if (rm && !CGRectIsEmpty(nat) && pt.y >= CGRectGetMinY(nat) - 8 &&
	    pt.y <= CGRectGetMaxY(nat) + 8)
		pt.x += DT(rm)->pslot.origin.x - nat.origin.x,
			pt.y += DT(rm)->pslot.origin.y - nat.origin.y;
	e = kn ? 0 : pr;
	if (ancd(e, pt, sz.height) ||
	    (fr && e && !DT(e)->scene && CGRectIsEmpty(nat) && DT(e)->lc &&
	     DT(e)->rast && DT(e)->svis && mak4_has(ents, e))) {
		objc_storeWeak(&pentry, 0), mak4_set(mods, w, e);
		inf = mak4_dict();
		P(inf, "expander",
		  B(mak4_eqs(MID(ITEM(e), "autosaveName"), "BentoBox")));
		MSG3(void, mak4_nc(),
		     "postNotificationName:object:userInfo:", id,
		     STR("org.mak4.tray.popup-window"), id, w, id, inf);
	} else if (!(e = kn) || !(d = DT(e))->rast || !d->svis ||
	           !mak4_has(ents, e)) {
		return pt;
	}
place:
	d = DT(e), scr = mak4_frame(sscr(e)), m = mak4_popup_content(w, &laid);
	etop = assoc_get_pod(w, &tpkey, &tp, sizeof(tp)) && tp.active ?
	               tp.extra_top :
	               0.0;
	top = CGRectGetMidY(d->pslot) >= CGRectGetMidY(scr);
	ed = !isnan(d->pedge) ?
	             d->pedge :
	             (top ? CGRectGetMinY(d->pslot) : CGRectGetMaxY(d->pslot));
	wf = mak4_frame(w), uns = !laid || mod_unsettled(m, sz, etop);
	hm = (assoc_get_pod(w, &pmkey, &mm, sizeof(mm)) &&
	      mm.tag == (uintptr_t)e) ?
	             (cm = mm.m, 1) :
	     d->has_mod_m && CGSizeEqualToSize(sz, d->mod_msz) ?
	             (cm = d->mod_m, 1) :
	             0;
	if (uns && MB(w, "isVisible") && hm) {
		if (CGSizeEqualToSize(sz, wf.size))
			return CGPointMake(CGRectGetMinX(wf),
			                   CGRectGetMaxY(wf));
		m = cm;
	}
	if (!uns) {
		mm = (struct mod_margin){ m, (uintptr_t)e };
		assoc_set_pod(w, &pmkey, &mm, sizeof(mm));
		d->mod_m = m, d->mod_msz = sz, d->has_mod_m = 1;
	} else {
		settled = 0;
		if (setp)
			*setp = 0;
		if (hm)
			m = cm;
	}
	top &&settled ? mod_clear_watch(w) : mod_watch_content(w, settled);
	return popup_place(d->pslot, ed, scr, sz, m, d->psp);
}
static CGPoint
mod_place_frame(id s, CGPoint tl, CGSize sz, int fr, int *setp)
{
	CGPoint np;
	mod_sync_top_pad(s, 0);
	mod_in++, np = bmod(s, tl, sz, fr, setp), mod_in--;
	return np;
}
static CGRect
mod_reframe(id s, CGRect f)
{
	int fr, settled = 1;
	CGPoint np;
	if (!inst || !mods || mod_in)
		return f;
	fr = !MGET(mods, s);
	if (!fr || pget()) {
		np = mod_place_frame(
			s, CGPointMake(CGRectGetMinX(f), CGRectGetMaxY(f)),
			f.size, fr, &settled);
		if (MGET(mods, s))
			f.origin = CGPointMake(np.x, np.y - f.size.height);
	}
	return f;
}
static void
modfrm(id s, SEL c, CGRect f, BOOL disp)
{
	IMP nx = NEXT(&modhk[MH_FRM], c);
	f = mod_reframe(s, f);
	mod_in++, ((void (*)(id, SEL, CGRect, BOOL))nx)(s, c, f, disp),
		mod_in--;
}
static void
modanm(id s, SEL c, CGRect f, BOOL disp, BOOL anm)
{
	IMP nx = NEXT(&modhk[MH_ANM], c);
	f = mod_reframe(s, f);
	mod_in++,
		((void (*)(id, SEL, CGRect, BOOL, BOOL))nx)(s, c, f, disp,
		                                            anm),
		mod_in--;
}
static void
modorg(id s, SEL c, CGPoint o)
{
	IMP nx = NEXT(&modhk[MH_ORG], c);
	CGRect f = mak4_frame(s);
	f.origin = o, f = mod_reframe(s, f);
	mod_in++, ((void (*)(id, SEL, CGPoint))nx)(s, c, f.origin), mod_in--;
}
static void
modtl(id s, SEL c, CGPoint pt)
{
	IMP nx = NEXT(&modhk[MH_TL], c);
	id kn = inst && mods ? MGET(mods, s) : nil;
	CGRect wf = mak4_frame(s);
	CGPoint cur = CGPointMake(CGRectGetMinX(wf), CGRectGetMaxY(wf));
	int fr = inst && mods && !kn, settled = 1, held = 0;
	if (inst && mods && !mod_in) {
		pt = mod_place_frame(s, pt, wf.size, fr, &settled);
		held = settled && ASSOC(s, &phkey) != nil;
		if (kn && settled && !held && MB(s, "isVisible") &&
		    fabs(pt.x - cur.x) < 0.5 && fabs(pt.y - cur.y) < 0.5)
			return;
	}
	if (held)
		mak4_tx_begin();
	mod_in++, ((void (*)(id, SEL, CGPoint))nx)(s, c, pt), mod_in--;
	if (held)
		mod_clear_hold(s, 1), mak4_tx_commit(),
			MV(CLS("CATransaction"), "flush");
}
static void
modord(id s, SEL c, long place, long other)
{
	IMP nx = NEXT(&modhk[MH_ORD], c), fimp;
	int settled = 1, fr;
	CGRect f;
	CGPoint cur, np;
	double a;
	id me;
	if (!inst || !mods)
		return ((void (*)(id, SEL, long, long))nx)(s, c, place, other);
	if (place == 0) {
		me = MGET(mods, s);
		((void (*)(id, SEL, long, long))nx)(s, c, place, other);
		expopen(me, NO), clear_pentry(me), mod_reset(s);
		return mak4_status_compact_memory(1);
	}
	fr = !MGET(mods, s);
	if ((!fr || pget()) && !MB(s, "isVisible")) {
		mod_sync_top_pad(s, 0), MV(s, "layoutIfNeeded");
		f = mak4_frame(s);
		cur = CGPointMake(CGRectGetMinX(f), CGRectGetMaxY(f));
		np = mod_place_frame(s, cur, f.size, fr, &settled);
		if (!CGPointEqualToPoint(np, cur) &&
		    (fimp = NEXT(&modhk[MH_TL], S("setFrameTopLeftPoint:"))))
			mod_in++,
				((void (*)(id, SEL, CGPoint))fimp)(
					s, S("setFrameTopLeftPoint:"), np),
				mod_in--;
		if (!settled && !ASSOC(s, &phkey))
			a = MD(s, "alphaValue"),
			SASSOC(s, &phkey, N(a > 0.0 ? a : 1.0)),
			MV1(s, "setAlphaValue:", double, 0.0);
	}
	((void (*)(id, SEL, long, long))nx)(s, c, place, other);
	if (MB(s, "isVisible"))
		expopen(MGET(mods, s), YES);
}
static void
remmon(id s, SEL c, id tok)
{
	size_t i;
	id cur;
	((void (*)(id, SEL, id))evh[EV_REM].original)(s, c, tok);
	for (i = 0; i < nmons;) {
		cur = mak4_weak_load(mons[i].wtok);
		if (!cur || cur == tok)
			mak4_rel(cur), mak4_weak_release(mons[i].wtok),
				mak4_rel((id)mons[i].orig),
				mons[i] = mons[--nmons];
		else
			mak4_rel(cur), i++;
	}
}
static id
addmon(id s, SEL c, unsigned long long msk, id h)
{
	void (^orig)(id), (^wr)(id) = NULL;
	id tok;
	struct mak4_weak *wk;
	if (ag_on && (msk == 0x2ULL || msk == 0x0200000aULL))
		return nil;
	orig = h ? (void (^)(id))MID(h, "copy") : NULL;
	if (orig)
		wr = ^(id ev) {
		  unsigned long t = MSG(unsigned long, ev, "type"), i, n;
		  CGPoint pt;
		  if (inst &&
		      (MASK(t) & (MASK(LD) | MASK(LU) | MASK(RD) | MASK(RU) |
			          MASK(OD) | MASK(OU))) &&
		      inband((pt = evpt(ev))))
			  for (i = 0, n = mak4_count(ents); i < n; i++)
				  if (DT(mak4_at(ents, i))->svis &&
				      CGRectContainsPoint(
					      DT(mak4_at(ents, i))->pslot, pt))
					  return;
		  orig(ev);
		};
	tok = ((id (*)(id, SEL, unsigned long long, id))evh[EV_ADD].original)(
		s, c, msk, (id)wr);
	if (orig && tok &&
	    vec_grow((void **)&mons, &cmons, nmons, sizeof(*mons)) &&
	    (wk = mak4_weak_new(tok)))
		mons[nmons++] = (struct mon_rec){ wk, orig, msk };
	else if (orig)
		mak4_rel((id)orig);
	return tok;
}

static void
tim_recreate(id s, SEL c, id cb)
{
	if (inst && !trk.d && !tim_open && !cb)
		return (void)(tim_dirty = 1);
	((void (*)(id, SEL, id))timrh.original)(s, c, cb);
}
static void
tim_needs(id s, SEL c, id menu)
{
	if (tim_dirty && timrh.original)
		tim_dirty = 0, tim_open = 1,
		((void (*)(id, SEL, id))timrh.original)(s, S("recreateMenu:"),
		                                        nil),
		tim_open = 0;
	((void (*)(id, SEL, id))timmh.original)(s, c, menu);
}
static void
popmenu(id s, SEL c, id m)
{
	id e;
	if (inst && m && (e = eby(EB_IT, s, 0)) && DT(e)->svis &&
	    present(e, m))
		return;
	((void (*)(id, SEL, id))sths[SH_IPOP].original)(s, c, m);
}
static BOOL
modkey(id s, SEL c)
{
	return inst ? NO : ((BOOL (*)(id, SEL))NEXT(&modhk[MH_KEY], c))(s, c);
}
static const struct addhook_desc mod_desc[MH_CNT] = {
	{ "setFrameTopLeftPoint:", "v32@0:8{CGPoint=dd}16", (IMP)modtl },
	{ "orderWindow:relativeTo:", "v32@0:8q16q24", (IMP)modord },
	{ "setFrame:display:", "v52@0:8" DRECT "16B48", (IMP)modfrm },
	{ "setFrame:display:animate:", "v56@0:8" DRECT "16B48B52",
	  (IMP)modanm },
	{ "setFrameOrigin:", "v32@0:8{CGPoint=dd}16", (IMP)modorg },
	{ "canBecomeKeyWindow", "B16@0:8", (IMP)modkey },
},
                                 bd_desc[BH_CNT] = {
	{ "setBounds:", "v48@0:8" DRECT "16", (IMP)bd_setbounds },
	{ "setPosition:", "v32@0:8{CGPoint=dd}16", (IMP)bd_setpos },
	{ "layoutSublayers", "v16@0:8", (IMP)bd_layout },
};

static int
beslot(id e, struct mak4_banner_slot *o)
{
	struct entry *d = DT(e);
	if (!d->svis || EMP(d->pslot))
		return 0;
	return *o = (struct mak4_banner_slot){ d->pslot.origin.x,
	                                       d->pslot.origin.y,
	                                       d->pslot.size.width,
	                                       d->pslot.size.height,
	                                       d->pedge,
	                                       d->psp,
	                                       1 },
	       1;
}
static int
blocal(void *w, struct mak4_banner_slot *o)
{
	id it = mak4_ivar_obj(mak4_ivar_obj(w, "controller"), "statusItem"),
	   sc = mak4_ivar_obj(it, "_sceneIdentifier"), e;
	unsigned long i, n = mak4_count(ents);
	for (i = 0; i < n; i++) {
		e = mak4_at(ents, i);
		if ((it && ITEM(e) == it) ||
		    (sc && DT(e)->scene && mak4_eq(DT(e)->scene, sc)))
			return beslot(e, o);
	}
	return 0;
}
static void
bwalk(mak4_banner_emit_fn emit, void *ctx)
{
	unsigned long i, n = mak4_count(ents);
	id e, it, au, sc, ap;
	struct entry *d;
	struct mak4_banner_slot sl;
	for (i = 0; i < n; i++) {
		if (!beslot((e = mak4_at(ents, i)), &sl))
			continue;
		d = DT(e), it = ITEM(e), au = it ? MID(it, "autosaveName") : 0;
		sc = d->scene ? d->scene :
		                mak4_ivar_obj(it, "_sceneIdentifier");
		ap = d->ap ? 0 : vstr(CTRL(d), "mak4TrayApplet");
		emit(d->ap ? d->ap : (ap ? mak4_utf8(ap) : NULL),
		     sc ? mak4_utf8(sc) : NULL,
		     au && mak4_length(au) ? mak4_utf8(au) : NULL, &sl, ctx);
	}
}
static id
vtree(id v, unsigned d, unsigned *rem)
{
	id ks, ss, t;
	unsigned long i, n;
	if (!v || !*rem)
		return MC("NSDictionary", "dictionary");
	--*rem, ks = mak4_arr(), ss = MID(v, "subviews");
	for (i = 0, n = mak4_count(ss); d < 6 && i < n && *rem; i++)
		mak4_add(ks, vtree(mak4_at(ss, i), d + 1, rem));
	t = mak4_dict(), P(t, "class", STR(object_getClassName(v)));
	P(t, "frame", NSStringFromRect(mak4_frame(v))), P(t, "children", ks);
	return P(t, "truncated", B(mak4_count(ks) < n)), t;
}
static char *
inv(void)
{
	id ws = mak4_arr(), ids = mak4_arr(), aws = MID(NSApp, "windows");
	id w, btn, it, rt, rc, idt, lg, rep, js, tx, e, v, s;
	Class wc = C("NSStatusBarWindow");
	unsigned long i, n = mak4_count(aws), tot, ic;
	unsigned rem;
	int std;
	char *res;
	for (i = 0; i < n; i++) {
		if (!IS((w = mak4_at(aws, i)), wc))
			continue;
		btn = 0, it = GET(w, "statusItem"),
		std = natitem(w, &btn, 0) != 0, rt = MID(w, "contentView");
		if ((e = eby(EB_WN, w, 0)))
			rt = DT(e)->root, std = DT(e)->btn != 0, it = ITEM(e);
		rem = 128, rc = mak4_dict();
		P(rc, "windowClass", STR(object_getClassName(w))),
			P(rc, "visible", B(MB(w, "isVisible")));
		P(rc, "standard", B(std)),
			P(rc, "viewTree", vtree(rt, 0, &rem));
		if (K(it, "NSStatusItem")) {
			lg = logitem(it), idt = mak4_dict();
			P(idt, "window", I(ML(w, "windowNumber"))),
				P(idt, "class", STR(object_getClassName(it)));
			s = lg ? MID(lg, "autosaveName") : 0;
			P(idt, "replica", B(isrep(it))),
				P(idt, "logicalName", s ? s : STR(""));
			mak4_add(ids, idt), s = MID(it, "autosaveName");
			P(rc, "autosaveName", s ? s : STR("")),
				P(rc, "hasMenu", B(MID(it, "menu") != 0));
			v = MID(it, "view");
			P(rc, "customViewClass",
			  v ? STR(object_getClassName(v)) : STR(""));
		}
		mak4_add(ws, rc);
	}
	tot = mak4_count(ws), ic = mak4_count(ids), rep = mak4_dict();
	P(rep, "windows", ws), P(rep, "logicalItems", ids);
	for (;;) {
		P(rep, "omittedWindows", I((long)(tot - mak4_count(ws))));
		P(rep, "omittedLogicalItems", I((long)(ic - mak4_count(ids))));
		if (!(js = mak4_json_encode(rep, 2UL)) ||
		    mak4_length(js) <= 3800)
			break;
		if (mak4_count(ws))
			MV(ws, "removeLastObject");
		else if (mak4_count(ids))
			MV(ids, "removeLastObject");
		else
			break;
	}
	tx = js ? mak4_ar(MSG2(id, MC("NSString", "alloc"),
	                       "initWithData:encoding:", id, js, unsigned long,
	                       4UL)) :
	          0;
	return asprintf(
		       &res,
		       "PASS: native status inventory; views unchanged.\n%s\n",
		       tx ? mak4_utf8(tx) : "{}") < 0 ?
	               NULL :
	               res;
}
static void
addobs(id *ps, id ctr, id nm, id obj, id q, void (^cb)(id))
{
	id tk = mak4_addobs(ctr, nm, obj, q, cb);
	if (!*ps)
		*ps = MC("NSMutableArray", "new");
	mak4_add(*ps, ctr), mak4_add(*ps, tk), ++nobs;
}
static void
notify_sdirty(id *ps, id ctr, id nm, id obj)
{
	addobs(ps, ctr, nm, obj, 0, ^(id n) {
	  (void)n;
	  if (inst)
		  sdirty_cb();
	});
}
static void
rmpairs(id *ps)
{
	unsigned long i, n = mak4_count(*ps);
	for (i = 0; i + 1 < n; i += 2)
		MV1(mak4_at(*ps, i), "removeObserver:", id,
		    mak4_at(*ps, i + 1)),
			--nobs;
	A(ps, 0);
}
static void
watch(id e, id nm, id obj, void (^cb)(void))
{
	struct entry *d = DT(e);
	struct mak4_weak *w;
	void (^cp)(void) = (void (^)(void))MID((id)cb, "copy");
	if (!d->wk && !(d->wk = mak4_weak_new(e)))
		abort();
	w = d->wk;
	addobs(&d->obs, mak4_nc(), nm, obj, 0, ^(id n) {
	  id s = mak4_weak_load(w);
	  (void)n;
	  if (inst && s && mak4_has(ents, s))
		  cp();
	  mak4_rel(s);
	});
	mak4_rel((id)cp);
}
static void
wframes(id e, id w)
{
	id ns[3] = { NSWindowDidMoveNotification,
	             NSWindowDidResizeNotification,
	             NSWindowDidChangeScreenNotification };
	int i;
	watch(e, NSViewFrameDidChangeNotification, DT(e)->root, ^{
	  if (!laying)
		  schedlay();
	});
	for (i = 0; w && i < 3; i++)
		watch(e, ns[i], w, ^{
		  schedlay();
		});
}
static int
restr(void)
{
	return !mak4_status_transport_available(
		pxtr, mak4_utf8(mak4_remote_own_port()),
		mak4_utf8(CH("org.mak4.panel.status-pixels")));
}
static void
scwins(id rs, int ret)
{
	unsigned long i, n = mak4_count(rs);
	for (i = 0; i < n; i++)
		(ret ? mak4_status_scene_retire_window :
		       mak4_status_scene_restore_window)(mak4_at(rs, i));
}
static void
rmiss(id old, id rs)
{
	unsigned long i, n = mak4_count(old);
	for (i = 0; i < n; i++)
		if (!mak4_has(rs, mak4_at(old, i)))
			mak4_status_scene_restore_window(mak4_at(old, i));
}
static void
suspclk(void)
{
	Class cc, tc;
	Dl_info di;
	const uint32_t *ins;
	void *clk;
	Ivar iv;
	ptrdiff_t off;
	dispatch_source_t tmr;
	const char *cn;
	if (clk_susp || !(cc = C("_TtC16ControlCenterApp15ClockController")) ||
	    !mak4_symbol_uuid((const void *)cc, cc_uuid) ||
	    !dladdr((const void *)cc, &di) || !di.dli_fbase)
		return;
	ins = (const uint32_t *)((const char *)di.dli_fbase + 0x20f268);
	if (ins[0] != 0x90003a68u || ins[1] != 0xf9022d00u ||
	    *(const uint32_t *)((const char *)di.dli_fbase + 0x211218) !=
	            0xf9435908u ||
	    !(clk = *(void **)((const char *)di.dli_fbase + 0x95b458)) ||
	    ((uintptr_t)clk & 7) || object_getClass((id)clk) != cc)
		return;
	iv = class_getInstanceVariable(cc, "timer");
	off = iv ? ivar_getOffset(iv) :
	           *(const ptrdiff_t *)((const char *)di.dli_fbase + 0x8d86b0);
	if (off <= 0 || (size_t)off + sizeof(void *) > malloc_size(clk) ||
	    !(tmr = *(dispatch_source_t *)((char *)clk + off)) ||
	    ((uintptr_t)tmr & 7) || !(tc = object_getClass((id)tmr)) ||
	    !(cn = class_getName(tc)) || strncmp(cn, "OS_dispatch_source", 18))
		return;
	dispatch_retain(tmr), dispatch_suspend(tmr), clk_tmr = tmr,
						     clk_susp = 1;
}
static struct irec *
inert_push(int clk)
{
	if (!(inerts = realloc(inerts, (ninerts + 1) * sizeof(*inerts))))
		abort();
	return inerts[ninerts] = (struct irec){ .clk = clk },
	       &inerts[ninerts++];
}
static void
iscene(id nm, id rs, int clk)
{
	size_t i;
	struct irec *r;
	for (i = 0; i < ninerts; i++)
		if (inerts[i].scene && mak4_eq(inerts[i].scene, nm))
			return rmiss(inerts[i].wins, rs),
			       A(&inerts[i].wins, rs), scwins(rs, 1);
	r = inert_push(clk), A(&r->scene, nm), A(&r->wins, rs), scwins(rs, 1);
	if (clk)
		suspclk();
}
static void
irestore(void)
{
	size_t i;
	if (clk_susp && clk_tmr) {
		dispatch_resume(clk_tmr), dispatch_release(clk_tmr);
		clk_tmr = NULL, clk_susp = 0;
		if (NSSystemClockDidChangeNotification)
			MV2(mak4_nc(), "postNotificationName:object:", id,
			    NSSystemClockDidChangeNotification, id, nil);
	}
	for (i = 0; i < ninerts; i++) {
		if (inerts[i].item)
			mak4_status_registration_restore(inerts[i].item),
				mak4_status_lifecycle_active(inerts[i].item);
		if (inerts[i].wins)
			scwins(inerts[i].wins, 0);
		mak4_rel(inerts[i].scene), mak4_rel(inerts[i].wins),
			mak4_rel(inerts[i].win), mak4_rel(inerts[i].item);
	}
	free(inerts), inerts = NULL, ninerts = 0;
}
static id
init_ent(id it, id rt, id btn, Class px)
{
	id e = e_new(), cell;
	struct entry *d;
	if (!e)
		mak4_raise(STR("NSMallocException"),
		           "Cannot create status entry");
	d = DT(e), objc_storeWeak((id *)&d->item, it), A(&d->root, rt);
	A(&d->btn, btn), A(&d->sap, MID(rt, "appearance"));
	d->sfrm = mak4_frame(rt),
	d->smsk = MSG(unsigned long, rt, "autoresizingMask");
	d->spost = MB(rt, "postsFrameChangedNotifications");
	d->str = MB(rt, "translatesAutoresizingMaskIntoConstraints");
	d->rast = d->dirty = YES;
	if (btn) {
		d->bcls = object_getClass(btn),
		d->px = px ? px : mkproxy(d->bcls, 0);
		cell = MID(btn, "cell"),
		d->ccls = cell ? object_getClass(cell) : Nil;
		d->cpx = cell ? mkproxy(d->ccls, 1) : Nil;
		if (d->px)
			object_setClass(btn, d->px);
		if (d->cpx)
			object_setClass(cell, d->cpx);
	}
	return e;
}
static void
hitem(id w, id it, id rt, id btn, Class px, int wind)
{
	id e = init_ent(it, rt, btn, px), fr, cs = mak4_arr(), ls, an, c, ap;
	struct entry *d = DT(e);
	unsigned long i, n;
	A(&d->orig, w), eseq(e), CFRetain(rt);
	fr = btn || wind ? MID(rt, "superview") : rt;
	A(&d->np, MID(rt, "superview"));
	for (an = fr; an; an = MID(an, "superview"))
		for (ls = MID(an, "constraints"), i = 0, n = mak4_count(ls);
		     i < n; i++) {
			c = mak4_at(ls, i);
			if (MID(c, "firstItem") == rt ||
			    MID(c, "secondItem") == rt)
				mak4_add(cs, c);
		}
	A(&d->ncs, cs);
	MV1(CLS("NSLayoutConstraint"), "deactivateConstraints:", id, cs);
	ap = btn ? MID(rt, "effectiveAppearance") : 0;
	MV(rt, "removeFromSuperview");
	if (btn) {
		MV1(rt, "setAppearance:", id, ap);
		A(&d->bh,
		  MSG1(id, MID(rt, "heightAnchor"),
		       "constraintEqualToConstant:", CGFloat,
		       d->sfrm.size.height > 0 ? d->sfrm.size.height : 22));
		MV1(d->bh, "setActive:", BOOL, YES),
			MV1(btn, "highlight:", BOOL, NO);
	} else if (!wind) {
		MV1(rt, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
		    YES);
	}
	PF(rt), SASSOC(rt, K_WL, B(1)), rt_reg(rt, e);
	d->ret = mak4_status_lifecycle_retire_fallback(it, w, rt,
	                                               btn ? 0 : wind, &d->id);
	if (!d->ret) {
		d->ret = mak4_status_registration_retire(it);
		if (!d->id && mak4_winnum(w) > 0)
			d->id = (uint64_t)mak4_winnum(w);
	}
	mak4_add(ents, e), wframes(e, d->ret ? 0 : w);
	if (!d->ret)
		watch(e, NSWindowWillCloseNotification, w, ^{
		  mak4_status_registration_closed(w, ITEM(e)), unhost(e, 0);
		  MV1(w, "orderOut:", id, 0);
		});
	CFRelease(rt);
}
static void
host(id w)
{
	id btn = 0, it, lg, ow, wr;
	Class px;
	int is_btn, i, clk = 0;
	size_t k;
	if (!ML(w, "windowNumber") || mak4_status_model_context(w))
		return;
	it = GET(w, "statusItem");
	if (!K(it, "NSStatusItem") || GET(it, "_window") != w ||
	    !mak4_status_contract())
		return;
	if (!isrep(it) &&
	    (K(it, "NSSceneStatusItem") || K(it, "NSLocalStatusItem")) &&
	    !mak4_has(mak4_status_native_items(), it))
		return;
	it = natitem(w, &btn, 1),
	px = it ? mkproxy(object_getClass(btn), 0) : Nil;
	if (!it && hcust)
		it = custitem(w);
	if (!px && (btn || !it))
		return;
	lg = logitem(it),
	clk = lg && mak4_eqs(MID(lg, "autosaveName"), "Clock");
	for (k = 0; !clk && lg && k < ninerts; k++)
		clk = inerts[k].win &&
		      logitem(GET(inerts[k].win, "statusItem")) == lg;
	if (clk) {
		int sv = 0, rt = 0;
		struct irec *r;
		for (k = 0; k < ninerts; k++)
			sv |= inerts[k].win == w,
				rt |= lg && inerts[k].item == lg;
		if (!sv) {
			r = inert_push(1), A(&r->win, w);
			if (!rt && lg &&
			    (K(lg, "NSSceneStatusItem") ||
			     mak4_status_registration_retire(lg)) &&
			    (mak4_status_lifecycle_inert(lg) ||
			     !K(lg, "NSSceneStatusItem")))
				A(&r->item, lg);
		}
		return suspclk();
	}
	for (i = 0; i < VH_CNT; i++)
		if (!sths[i].method)
			return;
	if (isrep(it) ||
	    mak4_has(ASSOC(w, S("mak4MenubarStatusClosedItems")), it))
		return;
	ow = GET(it, "view"), wr = btn ? MID(btn, "superview") : 0;
	is_btn = btn && px && !ow && wr && MID(wr, "superview") &&
	         mak4_count(MID(wr, "subviews")) == 1 &&
	         MID(MID(wr, "subviews"), "firstObject") == btn;
	if (!is_btn && !(ow && hcust && !btn))
		return;
	if ((!is_btn || hbtns) && !restr() && mak4_status_lifecycle_retire(it))
		return;
	if (MB(w, "isVisible") || MB(it, "isVisible"))
		hitem(w, it, is_btn ? wr : ow, is_btn ? btn : 0, px,
		      is_btn ? 0 : mak4_status_requires_window(ow));
}
static void
adopt(void)
{
	Class wc = C("NSStatusBarWindow");
	id ws, w, nat, it;
	unsigned long i, n;
	if (!wc)
		return;
	sdirty = 1, MV(rej, "removeAllObjects");
	nat = mak4_status_native_items();
	for (i = 0, n = mak4_count(nat); i < n; i++)
		if (!isrep((it = mak4_at(nat, i))) &&
		    (w = GET(it, "_window")) && !eby(EB_WN, w, 0))
			host(w);
	ws = mak4_copy(MID(NSApp, "windows"));
	for (i = 0, n = mak4_count(ws); i < n; i++)
		if (IS((w = mak4_at(ws, i)), wc) && !eby(EB_WN, w, 0))
			host(w);
	CFRelease(ws);
}
static void
unhost(id e, int rem)
{
	struct entry *d;
	id rt, btn, it, cell;
	int i, wk = 0, att;
	size_t k;
	if (!mak4_has(ents, e))
		return;
	CFRetain(e), d = DT(e), clear_pentry(e);
	for (i = 0; trk.d && i < trk.n; i++) {
		if (trk.e[i] != e)
			continue;
		MV(trk.m[i], "cancelTrackingWithoutAnimation");
		if (!trk.wk) {
			typedef id (*oe_fn)(id, SEL, unsigned long, CGPoint,
			                    unsigned long, double, long, id,
			                    short, long, long);
			id we = ((oe_fn)objc_msgSend)(
				NS_EV,
				S("otherEventWithType:location:modifierFlags:"
				  "timestamp:windowNumber:context:subtype:"
				  "data1:data2:"),
				(unsigned long)APD, CGPointZero, 0UL, 0.0, 0L,
				0, wsub, (long)&trk, 0L);
			trk.wk = 1,
			MV2(NSApp, "postEvent:atStart:", id, we, BOOL, NO);
		}
	}
	rmpairs(&d->obs);
	if (d->scene) {
		scwins(d->reps, 0);
	} else {
		rt = d->root, btn = d->btn, it = ITEM(e);
		att = btn || (it && GET(it, "view") == rt);
		if (d->ret && !d->lc) {
			wk = mak4_status_lifecycle_restore_fallback(
				it, d->orig, rem);
			if (!wk && !rem && it)
				mak4_status_registration_restore(it);
			d->ret = NO;
		}
		if (rt) {
			setpdr(e, NO), MV1(rt, "setAppearance:", id, d->sap);
			SASSOC(rt, K_WL, 0);
			for (k = 0; k < nrt; k++)
				if (rts[k].v == rt) {
					rts[k] = rts[--nrt];
					break;
				}
			if (btn) {
				MV1(d->bh, "setActive:", BOOL, NO),
					A(&d->bh, 0), d->hl = NO, d->pbtn = 0;
				if (object_getClass(btn) == d->px)
					object_setClass(btn, d->bcls);
				else
					++kcls;
				cell = MID(btn, "cell");
				if (d->cpx && cell &&
				    object_getClass(cell) == d->cpx)
					object_setClass(cell, d->ccls);
			} else {
				MV1(rt, "setAutoresizingMask:", unsigned long,
				    d->smsk);
			}
			if (!rem) {
				if (att && d->np &&
				    MID(rt, "superview") != d->np)
					MV1(d->np, "addSubview:", id, rt);
				if (!btn && d->sfrm.size.width >= 0 &&
				    !CGRectEqualToRect(mak4_frame(rt),
				                       d->sfrm))
					mak4_setframe(rt, d->sfrm);
				MV1(rt,
				    "setPostsFrameChangedNotifications:", BOOL,
				    d->spost);
				MV1(rt,
				    "setTranslatesAutoresizingMaskIntoConstrai"
				    "nts:",
				    BOOL, d->str);
				if (att && d->ncs)
					MV1(CLS("NSLayoutConstraint"),
					    "activateConstraints:", id,
					    d->ncs);
			}
		}
		if (wk)
			mak4_status_lifecycle_wake_fallback(it);
	}
	MV1(ents, "removeObject:", id, e), CFRelease(e);
}

static int
pubmsg(const char *v, id msg, int fb)
{
	kern_return_t r =
		pxtr ? mak4_status_owner_message(pxtr, v, mak4_utf8(msg)) : -1;
	if (r == MACH_SEND_TIMED_OUT)
		return 0;
	if (!pxtr || (fb && r != KERN_SUCCESS))
		EQ(v, "tray") ?
			mak4_remote_publish("tray", msg) :
			mak4_dnc_post(CH("org.mak4.panel.status"), msg, 0);
	return 1;
}
static id
pubframe(id e, CGFloat x, CGFloat y, CGSize sz, CGFloat ch, CGFloat sc)
{
	struct entry *d = DT(e);
	id it = ITEM(e), s = mak4_dict(), v, ap, ic, lb;
	double pos = mak4_status_preferred_position(it);
	P(s, "window", U(IDV(e))), P(s, "port", mak4_remote_own_port());
	P(s, "x", N(x - pright)), P(s, "y", N(y - py_));
	P(s, "width", N(sz.width)), P(s, "height", N(ch));
	P(s, "length", N(d->ap || OWN(e) ? 22 : sz.width));
	P(s, "sequence", U(eseq(e))), P(s, "raster", B(d->rast)),
		P(s, "scale", N(sc));
	if (isfinite(pos))
		P(s, "position", N(pos));
	if (d->scene) {
		if (d->ap) {
			P(s, "applet", STR(d->ap)), P(s, "interactive", B(1));
			if (EQ(d->ap, "controlcenter"))
				P(s, "icon",
				  STR((ploc == MAK4_PANEL_LOCATION_BOTTOM) !=
				                      d->open ?
				              "arrow-up" :
				              "arrow-down"));
		}
		v = mak4_status_scene_item(d->root),
		lb = GET(v, "accessibilityLabel");
		P(s, "axLabel", K(lb, "NSString") ? lb : d->scene),
			P(s, "axEnabled", B(v != nil)),
			P(s, "position",
			  N(-CGRectGetMaxX(mak4_frame(d->orig))));
		return s;
	}
	v = CTRL(d);
	MV1(s, "addEntriesFromDictionary:", id,
	    mak4_status_accessibility(v, it && MID(it, "menu")));
	if ((ap = vstr(v, "mak4TrayApplet"))) {
		P(s, "applet", ap);
		if ((ic = vstr(v, "mak4TrayAppletIcon")))
			P(s, "icon", ic);
		if ((lb = vstr(v, "mak4TrayAppletLabel")))
			P(s, "label", lb);
	}
	return s;
}
static void
rframe(id e, CGRect f, CGFloat sc)
{
	struct entry *d = DT(e);
	IOSurfaceRef sf, pv;
	int pub = 0;
	id fg = G(cfg, "text");
	if (mak4_count(fg) == 3)
		mak4_status_render_appearance(d->root,
		                              mak4_double(mak4_at(fg, 0)),
		                              mak4_double(mak4_at(fg, 1)),
		                              mak4_double(mak4_at(fg, 2)));
	rndr = 1;
	sf = mak4_status_render_cached(&d->cvs, d->scene ? nil : d->root,
	                               CTRL(d), f.size.width, f.size.height,
	                               sc, d->hl, d->px_s);
	rndr = 0, ++pxr, ++d->rnd;
	if (!sf)
		return (void)++pxf;
	pv = d->px_s ? (IOSurfaceRef)CFRetain(d->px_s) : NULL;
	pxlast = pxtr ? mak4_status_owner_publish(pxtr, IDV(e), sf, &d->px_s,
	                                          &pub) :
	                mak4_status_publish_pixels(
				mak4_utf8(CH("org.mak4.panel.status-pixels")),
				&pxhost, IDV(e), sf, &d->px_s, &pub);
	if (!pxlast) {
		d->dirty = NO;
		if (pub && (++pxp, ++d->pub, pv && pv != d->px_s))
			DS(&d->rel_s), d->rel_s = pv, pv = NULL;
	} else if (++pxf, pxlast == MACH_SEND_TIMED_OUT) {
		mak4_status_retry_schedule(&pxret, schedlay);
	}
	CFRelease(sf), DS(&pv);
}
static id
rsurf(id e, CGFloat x, CGFloat y, CGSize sz, CGFloat ch, CGRect *rf,
      CGFloat *rsc)
{
	struct entry *d = DT(e);
	CGSize cell = d->cell.width > 0 ? d->cell : CGSizeMake(sz.width, ch);
	CGRect f = { CGPointZero, cell };
	id sc_src = d->orig ? d->orig : sscr(e);
	CGFloat sc =
		d->ssc > 0 ?
			d->ssc :
			(sc_src ? MSG(CGFloat, sc_src, "backingScaleFactor") :
			          0);
	CGPoint org;
	sc = sc > 0 ? sc : 1;
	if (rsc)
		*rsc = 0;
	if (!d->scene) {
		if (d->btn) {
			if (!CGSizeEqualToSize(d->rsz, f.size))
				d->rsz = f.size, d->dirty = YES;
		} else if (mak4_status_content_place(d->root, sz, cell,
		                                     OWN(e))) {
			d->dirty = YES;
		}
		org = mak4_status_content_origin(d->root, CTRL(d), cell, sc);
		mak4_status_model_align(d->root, org.x, org.y);
		if (!CGPointEqualToPoint(org, d->dorg))
			d->dorg = org, vslot(d->root, dslot(e));
		if (d->psc != sc)
			d->psc = sc, d->dirty = YES;
	}
	if (d->dirty && d->pbd && !d->pdr && rf && rsc)
		*rf = f, *rsc = sc;
	if (d->pdr)
		d->dirty = NO;
	return pubframe(e, x, y, sz, ch, sc);
}
static void
sync_lc(void)
{
	id sn = mak4_status_lifecycle_items(), cp = mak4_copy(ents), cd, e, ow,
	   it, rt, vw;
	uint64_t idv, sq;
	struct entry *d;
	unsigned long i, nc = mak4_count(cp), ns = mak4_count(sn);
	int mod = 0;
	for (i = 0; i < nc; i++) {
		cd = mak4_at(cp, i), d = DT(cd);
		if (d->lc &&
		    (!(ow = ITEM(cd)) || !mak4_has(sn, ow) ||
		     !mak4_status_lifecycle_info(ow, &rt, NULL, NULL, NULL) ||
		     rt != d->root))
			unhost(cd, 0), mod = 1;
	}
	CFRelease(cp);
	for (i = 0; i < ns; i++) {
		it = mak4_at(sn, i);
		if (!mak4_status_lifecycle_info(it, &rt, &vw, &idv, &sq) ||
		    eby(EB_IT, it, 0))
			continue;
		e = init_ent(it, rt, K(vw, "NSButton") ? vw : 0, Nil);
		d = DT(e), d->lc = YES, d->id = idv, d->seq = sq;
		PF(rt), mak4_setassoc(rt, K_WL, B(1)), rt_reg(rt, e);
		mak4_add(ents, e), wframes(e, 0), mod = 1;
	}
	if (mod)
		MV2(mak4_nc(), "postNotificationName:object:", id,
		    STR("org.mak4.status-items.changed"), id, 0);
}
static void
stopsw(void)
{
	rmpairs(&sobs);
	if (scobs)
		CFRunLoopObserverInvalidate(scobs), CFRelease(scobs),
			scobs = NULL;
}
static void
sc_poll_cb(CFRunLoopObserverRef ob, CFRunLoopActivity ac, void *info)
{
	id ws, w, k;
	unsigned long i, n;
	(void)ob, (void)ac, (void)info;
	if (!inst || lpend)
		return;
	for (ws = MID(NSApp, "windows"), i = 0, n = mak4_count(ws); i < n;
	     i++) {
		w = mak4_at(ws, i);
		if (!mak4_status_scene_window(w) ||
		    mak4_status_scene_retired(w) || mak4_winnum(w) <= 0)
			continue;
		k = GET(mak4_status_scene_item(MID(w, "contentView")),
		        "accessibilityIdentifier");
		if (K(k, "NSString") && mak4_length(k))
			return sdirty_cb();
	}
}
static void
syncsc(void)
{
	id ws, nms, nm, cp, e, w, rs, nc, v;
	const char *idv, *ap;
	struct entry *d;
	unsigned long i, n;
	size_t k;
	int un = 0;
	ws = mak4_status_scene_windows(&un), sdirty = 0;
	for (k = ninerts; k > 0; k--) {
		if (!(nm = inerts[k - 1].scene))
			continue;
		if ((rs = MGET(ws, nm)))
			iscene(nm, rs, inerts[k - 1].clk), mak4_del(ws, nm);
		else
			scwins(inerts[k - 1].wins, 0),
				mak4_rel(inerts[k - 1].scene),
				mak4_rel(inerts[k - 1].wins),
				inerts[k - 1] = inerts[--ninerts];
	}
	cp = mak4_copy(ents);
	for (i = 0, n = mak4_count(cp); i < n; i++) {
		e = mak4_at(cp, i), d = DT(e);
		if (!d->scene)
			continue;
		if (!(rs = MGET(ws, d->scene))) {
			unhost(e, 0);
			continue;
		}
		rmiss(d->reps, rs), A(&d->reps, rs), scwins(rs, 1);
		w = mak4_status_scene_representative(rs);
		A(&d->orig, w), A(&d->root, MID(w, "contentView"));
		if (d->rast)
			d->dirty = YES;
		mak4_del(ws, d->scene);
	}
	CFRelease(cp), nms = MID(ws, "allKeys");
	for (i = 0, n = mak4_count(nms); i < n; i++) {
		long wn;
		nm = mak4_at(nms, i), idv = mak4_utf8(nm), rs = MGET(ws, nm);
		if (!(w = mak4_status_scene_representative(rs)) ||
		    (wn = mak4_winnum(w)) <= 0) {
			un = 1;
			continue;
		}
		if (EQ(idv, "com.apple.menuextra.clock") ||
		    (!(ap = mak4_status_scene_applet(idv)) &&
		     mak4_status_scene_builtin(idv))) {
			iscene(nm, rs, EQ(idv, "com.apple.menuextra.clock"));
			continue;
		}
		if (!(e = e_new()))
			continue;
		d = DT(e), A(&d->scene, nm), A(&d->reps, rs), A(&d->orig, w);
		A(&d->root, MID(w, "contentView")), d->id = (uint64_t)wn;
		d->ap = ap, scwins(rs, 1);
		if (!ap)
			d->rast = d->dirty = YES;
		mak4_add(ents, e);
	}
	stopsw();
	if (!un)
		return;
	nc = mak4_nc(), ws = MID(NSApp, "windows");
	for (i = 0, n = mak4_count(ws); i < n; i++) {
		w = mak4_at(ws, i);
		if (!mak4_status_scene_window(w) ||
		    mak4_status_scene_retired(w))
			continue;
		notify_sdirty(&sobs, nc, NSWindowDidExposeNotification, w);
		notify_sdirty(&sobs, nc, NSWindowDidUpdateNotification, w);
		if ((v = MID(w, "contentView")))
			PF(v), notify_sdirty(&sobs, nc,
			                     NSViewFrameDidChangeNotification,
			                     v);
	}
	if ((scobs = CFRunLoopObserverCreate(NULL, kCFRunLoopBeforeWaiting,
	                                     true, 0, sc_poll_cb, NULL)))
		CFRunLoopAddObserver(RL, scobs, kCFRunLoopCommonModes);
}
static void
layout(void)
{
	id cp, nat, e, it, w, *sh, sfs, sf, bd, msg;
	struct Mak4StatusOrder *ord;
	struct TrayGridMetrics gr;
	size_t n = 0, j;
	unsigned long i, nc, idx = 0;
	CGFloat tot = 0, x, y, ch;
	CGSize sz;
	struct entry *d;
	int og;
	lpend = 0;
	if (!inst)
		return;
	sync_lc(), ++nlay, laying = 1;
	if (sdirty)
		syncsc();
	nat = mak4_status_native_items(), cp = mak4_copy(ents);
	nc = mak4_count(cp);
	if (!(sh = calloc(nc + 1, sizeof(*sh))))
		abort();
	for (i = 0; i < nc; i++) {
		e = mak4_at(cp, i), d = DT(e);
		if (d->scene) {
			sh[n++] = e;
			continue;
		}
		if (!(it = ITEM(e)) ||
		    (!d->lc && (mak4_status_lifecycle_fallback_removed(it) ||
		                (d->ret &&
		                 (K(it, "NSSceneStatusItem") ||
		                  K(it, "NSLocalStatusItem")) &&
		                 nat && !mak4_has(nat, it))))) {
			unhost(e, 1);
			continue;
		}
		mak4_status_model_show(d->root, d->svis);
		if (d->rast && !d->btn && GET(it, "view") != d->root) {
			w = d->orig ? (id)CFRetain(d->orig) : 0, unhost(e, 0);
			if (w)
				host(w), CFRelease(w);
			schedlay();
			continue;
		}
		if (MB(it, "isVisible"))
			sh[n++] = e;
	}
	ord = n ? calloc(n, sizeof(*ord)) : NULL;
	for (j = 0; j < n; j++) {
		if (DT(sh[j])->rast && DT(sh[j])->btn)
			MV(DT(sh[j])->root, "layoutSubtreeIfNeeded");
		if (ord)
			ord[j] = (struct Mak4StatusOrder){
				mak4_status_preferred_position(ITEM(sh[j])),
				eseq(sh[j]), j, sh[j]
			};
	}
	if (ord)
		mak4_status_order(ord, n);
	gr = tray_grid_metrics((int)lround(pht), n);
	for (og = n > 0, j = 0; j < n; j++) {
		if (ord)
			sh[j] = ord[j].value;
		og &= OWN(sh[j]) || DT(sh[j])->ap;
		tot += OWN(sh[j]) || DT(sh[j])->ap ?
		               gr.cellWidth :
		               mak4_frame(DT(sh[j])->root).size.width;
	}
	free(ord);
	if (og)
		tot = gr.columns * gr.cellWidth;
	if (tot != awid &&
	    pubmsg("status", fmt("%d %.2f", (int)getpid(), (double)tot), 1))
		awid = tot;
	if (pright >= 0) {
		struct {
			CGRect f;
			CGFloat sc;
		} *rf = n ? calloc(n, sizeof(*rf)) : NULL;
		sfs = mak4_arr(), x = pright;
		for (j = 0; j < n; j++) {
			sz = mak4_frame(DT(sh[j])->root).size;
			if (OWN(sh[j]) || DT(sh[j])->ap)
				sz.width = gr.cellWidth;
			ch = og ? gr.cellHeight : pht;
			x = og ? pright - (idx / gr.rows + 1) * gr.cellWidth :
			         x - sz.width;
			y = og ? py_ + pht - (idx % gr.rows + 1) * ch : py_;
			++idx;
			sf = DT(sh[j])->ap ?
			             (DT(sh[j])->dirty = NO,
			              pubframe(sh[j], x, y, sz, ch, 1)) :
			             rsurf(sh[j], x, y, sz, ch,
			                   rf ? &rf[j].f : NULL,
			                   rf ? &rf[j].sc : NULL);
			if (sf)
				mak4_add(sfs, sf);
		}
		bd = mak4_dict(), P(bd, "pid", I(getpid()));
		P(bd, "surfaces", sfs), msg = mak4_remote_encode(bd);
		if ((!psurfs || !mak4_eq(psurfs, msg)) &&
		    pubmsg("tray", msg, 1))
			A(&psurfs, msg);
		for (j = 0; rf && j < n; j++)
			if (rf[j].sc > 0)
				rframe(sh[j], rf[j].f, rf[j].sc);
		free(rf);
	}
	free(sh), CFRelease(cp), laying = 0;
}
static void
schedlay(void)
{
	unsigned long sc;
	if (!mak4_mainthread()) {
		DGE(), dispatch_async(MQ, ^{
		  schedlay(), DGL();
		});
		return;
	}
	if (lpend)
		return;
	lpend = 1, sc = gen, DGE();
	CFRunLoopPerformBlock(RL, kCFRunLoopCommonModes, ^{
	  if (sc == gen)
		  layout();
	  DGL();
	});
	CFRunLoopWakeUp(RL);
}
static int
addhooks_op(struct mak4_addhook *hk, Class cls, const struct addhook_desc *d,
            size_t n, int fin)
{
	size_t i;
	if (!cls) {
		while (n--)
			mak4_addhook_rm(&hk[n], d[n].sel, d[n].imp, fin);
		return 1;
	}
	if (!mak4_addhook_set(&hk[0], cls, d[0].sel, d[0].enc, d[0].imp))
		return 0;
	for (i = 1; i < n; i++)
		mak4_addhook_set(&hk[i], cls, d[i].sel, d[i].enc, d[i].imp);
	return 1;
}
static void
unhookall(int fin)
{
	id ks, rv = nil, l, tok;
	unsigned long j, n;
	struct bd_state bs;
	if (mods)
		for (ks = MKEYS(mods), j = 0, n = mak4_count(ks); j < n; j++)
			mod_reset(mak4_at(ks, j));
	objc_storeWeak(&pentry, 0), ptime = 0, A(&mods, 0);
	if (bds) {
		rv = ALL(bds), mak4_tx_begin(), bd_in++;
		for (j = 0, n = mak4_count(rv); j < n; j++) {
			l = mak4_at(rv, j);
			if (!assoc_get_pod(l, &bdkey, &bs, sizeof(bs)))
				continue;
			if (bs.has_bounds)
				MV1(l, "setBounds:", CGRect, bs.raw_bounds);
			if (bs.has_pos)
				MV1(l, "setPosition:", CGPoint, bs.raw_pos);
			assoc_set_pod(l, &bdkey, NULL, 0);
		}
		bd_in--, mak4_tx_commit();
	}
	addhooks_op(bdhk, Nil, bd_desc, BH_CNT, fin);
	if (rv) {
		mak4_tx_begin();
		for (j = 0, n = mak4_count(rv); j < n; j++)
			l = mak4_at(rv, j), MV(l, "setNeedsLayout"),
			MV(l, "layoutIfNeeded");
		mak4_tx_commit();
	}
	A(&bds, 0), cc_pad = (struct cc_pad_meta){ 0 };
	addhooks_op(modhk, Nil, mod_desc, MH_CNT, fin);
	mak4_status_banner_uninstall(fin), mak4_hook_remove(&evh[EV_ADD]);
	for (j = 0; j < nmons; j++) {
		if ((tok = mak4_weak_load(mons[j].wtok))) {
			evh[EV_REM].method ?
				((void (*)(id, SEL, id))evh[EV_REM].original)(
					NS_EV, S("removeMonitor:"), tok) :
				MV1(NS_EV, "removeMonitor:", id, tok);
			MV2(NS_EV,
			    "addGlobalMonitorForEventsMatchingMask:handler:",
			    unsigned long long, mons[j].msk, id,
			    (id)mons[j].orig);
			mak4_rel(tok);
		}
		mak4_weak_release(mons[j].wtok), mak4_rel((id)mons[j].orig);
	}
	nmons = 0, mak4_hook_remove(&evh[EV_REM]), mak4_hook_remove(&timrh),
	mak4_hook_remove(&timmh), tim_dirty = tim_open = 0;
	if (pops) {
		for (ks = MKEYS(pops), j = 0, n = mak4_count(ks); j < n; j++)
			pop_detach(mak4_at(ks, j));
		A(&pops, 0);
	}
	mak4_hook_table_remove(sths, SH_CNT);
	if (ancs)
		MV(ancs, "removeAllObjects");
	mak4_status_registration_unhook(), mak4_status_model_unhook(),
		mst = "off";
}
static int
restore(int kc)
{
	id cp, e, emp;
	unsigned long i, n;
	int ok = 1;
	if (!mak4_status_lifecycle_unhook())
		return 0;
	mak4_work_area_notifications_restore(), ++gen,
		pflt = 1, ploc = MAK4_PANEL_LOCATION_TOP,
		inst = lpend = sdirty = 0;
	stopsw(), rmpairs(&obs), mak4_status_scene_set_retire(0, NULL);
	for (cp = ents ? mak4_copy(ents) : 0, i = 0, n = mak4_count(cp); i < n;
	     i++) {
		e = mak4_at(cp, i);
		if (mak4_try_block(
			    ^{
			      unhost(e, 0);
			    },
			    NULL))
			fprintf(stderr, "Status restoration failed\n"),
				MV1(ents, "removeObject:", id, e), ok = 0;
	}
	mak4_rel(cp), DP(&pxhost), mak4_status_retry_cancel(&pxret),
		irestore(), mak4_status_banner_clear_slots(),
		ag_on = role = 0, mak4_status_agent_restore(), rmpairs(&pobs);
	if (awid >= 0)
		pubmsg("status", fmt("%d -1", (int)getpid()), 0);
	if (cfg)
		emp = mak4_dict(), P(emp, "pid", I(getpid())),
		P(emp, "surfaces", MC("NSArray", "array")),
		pubmsg("tray", mak4_remote_encode(emp), 0);
	A(&psurfs, 0), awid = pright = -1, unhookall(0),
		       mak4_status_compact_memory(1);
	A(&ents, 0), A(&rej, 0), A(&cfg, 0), hcust = 0, nrt = 0;
	if (!kc)
		mak4_status_owner_stop(pxtr), pxtr = NULL,
					      mak4_panel_cache_clear();
	if (ASSOC(NSApp, K_RET) == (id)retblk)
		SASSOC(NSApp, K_RET, 0);
	return inst = !ok, ok;
}
static char *
stline(void)
{
	id rs = MC("NSMutableString", "string"), e, nm, it;
	unsigned long i, ne = mak4_count(ents), nr = 0, nrt_ = 0, nrc = 0,
			 nlc = 0;
	size_t k;
	struct entry *d;
	char *res;
	for (i = 0; i < ne; i++) {
		e = mak4_at(ents, i), d = DT(e), it = ITEM(e);
		nrt_ += !!(d->ret || d->lc), nlc += !!d->lc;
		if (!d->rast)
			continue;
		++nr, nm = it ? MID(it, "autosaveName") : 0;
		nm = mak4_length(nm) ? nm :
		                       fmt("%llu", (unsigned long long)IDV(e));
		MV1(rs, "appendString:", id,
		    fmt(" %s:%lu/%lu%s", mak4_utf8(nm), d->rnd, d->pub,
		        d->pdr ? "=panel" : (d->dirty ? "*" : "")));
	}
	for (k = 0; k < ninerts; k++)
		nrc += inerts[k].clk && (inerts[k].item || inerts[k].scene);
	return asprintf(&res,
	                "%s status preview %s, hosted=%lu, raster=%lu, "
	                "rasterItems=%s, retired=%lu, pixelRenders=%lu, "
	                "pixelPublishes=%lu, pixelFailures=%lu, "
	                "restricted=%d, directTransport=%d, "
	                "pixelLastResult=%d, retiredClocks=%lu, layouts=%lu, "
	                "moduleHook=%s, bannerHook=%s, bannerPlacements=%lu, "
	                "sourceContexts=0, observers=%lu, lifecycleItems=%lu, "
	                "lifecycleError=%s, skyHits=%lu.\n",
	                inst ? "PASS:" : "ERROR:", inst ? "on" : "off", ne, nr,
	                mak4_utf8(rs), nrt_, pxr, pxp, pxf, inst ? restr() : 0,
	                pxtr != NULL, (int)pxlast, nrc, nlay, mst,
	                mak4_status_banner_state(),
	                mak4_status_banner_placements(), nobs, nlc,
	                mak4_status_lifecycle_error(),
	                mak4_status_agent_sky_hits()) < 0 ?
	               NULL :
	               res;
}
static void
aplay(id obj)
{
	id ps;
	unsigned long n;
	if (!K(obj, "NSString"))
		return;
	ps = MSG1(id, obj, "componentsSeparatedByString:", id, STR(" "));
	n = mak4_count(ps);
	if (!inst || (n != 5 && n != 7) ||
	    MSG(int, mak4_at(ps, 0), "intValue") != getpid())
		return;
	pright = mak4_double(mak4_at(ps, 1)),
	py_ = mak4_double(mak4_at(ps, 2));
	pht = mak4_double(mak4_at(ps, 3));
	pspc = n == 7 ? MSG(long long, mak4_at(ps, 5), "longLongValue") : 0;
	schedlay();
}
static id
mkev(id e, const struct mak4_status_input *in)
{
	typedef id (*ee_fn)(id, SEL, unsigned long, CGPoint, unsigned long,
	                    double, long, id, long, long, void *);
	typedef id (*ke_fn)(id, SEL, unsigned long, CGPoint, unsigned long,
	                    double, long, id, id, id, BOOL, unsigned short);
	typedef id (*me_fn)(id, SEL, unsigned long, CGPoint, unsigned long,
	                    double, long, id, long, long, float);
	long w = ewinnum(e), cl = in->clicks > 0 ? in->clicks : 1;
	unsigned long fl = in->hasflags ?
	                           in->flags :
	                           MSG(unsigned long, NS_EV, "modifierFlags");
	CGEventRef sc;
	id ev, ch;
	if (in->type == ENT || in->type == EXT)
		return ((ee_fn)objc_msgSend)(
			NS_EV,
			S("enterExitEventWithType:location:modifierFlags:"
			  "timestamp:windowNumber:context:eventNumber:"
			  "trackingNumber:userData:"),
			in->type, in->point, fl, in->time, w, 0, 0L, 0L, NULL);
	if (in->type == SCR)
		return (sc = CGEventCreateScrollWheelEvent(
				NULL, kCGScrollEventUnitLine, 2, 0, 0)) ?
		               (CGEventSetDoubleValueField(
					sc,
					kCGScrollWheelEventFixedPtDeltaAxis1,
					in->deltaY),
		                CGEventSetDoubleValueField(
					sc,
					kCGScrollWheelEventFixedPtDeltaAxis2,
					in->deltaX),
		                ev = MSG1(id, NS_EV,
		                          "eventWithCGEvent:", CGEventRef, sc),
		                CFRelease(sc), ev) :
		               0;
	if (MASK(in->type) & (MASK(KD_) | MASK(KU_) | MASK(FLG))) {
		unsigned char out[65];
		size_t i, l = in->charshex ? strlen(in->charshex) : 0;
		unsigned b;
		ch = STR("");
		if (l && !EQ(in->charshex, "-") && !(l % 2) && l / 2 <= 64) {
			for (i = 0; i < l / 2 && sscanf(in->charshex + i * 2,
			                                "%2x", &b) == 1;
			     i++)
				out[i] = (unsigned char)b;
			if (i == l / 2 &&
			    (out[i] = 0,
			     (ev = MSG1(id, CLS("NSString"),
			                "stringWithUTF8String:", const char *,
			                (const char *)out))))
				ch = ev;
		}
		return ((ke_fn)objc_msgSend)(
			NS_EV,
			S("keyEventWithType:location:modifierFlags:timestamp:"
			  "windowNumber:context:characters:"
			  "charactersIgnoringModifiers:isARepeat:keyCode:"),
			in->type, in->point, fl, in->time, w, 0, ch, ch, NO,
			(unsigned short)in->keycode);
	}
	return ((me_fn)objc_msgSend)(
		NS_EV,
		S("mouseEventWithType:location:modifierFlags:timestamp:"
		  "windowNumber:context:eventNumber:clickCount:pressure:"),
		in->type, in->point, fl, in->time, w, 0, in->button, cl,
		(MASK(in->type) & (MASK(LD) | MASK(RD) | MASK(OD))) ? 1.f :
								      0.f);
}
static void
dropin(unsigned **p)
{
	--**p;
}
static void
deliv(id e, struct mak4_status_input in)
{
	static const char *const dp[28] = {
		[LD] = "mouseDown:",          [LU] = "mouseUp:",
		[LGR] = "mouseDragged:",      [MV_] = "mouseMoved:",
		[RD] = "rightMouseDown:",     [RU] = "rightMouseUp:",
		[RGR] = "rightMouseDragged:", [OD] = "otherMouseDown:",
		[OU] = "otherMouseUp:",       [OGR] = "otherMouseDragged:",
		[ENT] = "mouseEntered:",      [EXT] = "mouseExited:",
		[KD_] = "keyDown:",           [KU_] = "keyUp:",
		[FLG] = "flagsChanged:",
	};
	struct entry *d = DT(e);
	id rt = d->root, vw, ev, pv;
	double x = in.point.x - d->dorg.x, y = in.point.y - d->dorg.y;
	long w = ewinnum(e);
	unsigned long long mt = MASK(in.type);
	const char *sel =
		in.type < 28 && dp[in.type] ? dp[in.type] : "scrollWheel:";
	CGRect bnd;
	CGSize cell = ECELL(d);
	if (!isfinite(x) || !isfinite(y))
		return;
	if (!(in.flags & (1UL << 20)) && cell.width > 0 && cell.height > 0 &&
	    CGRectContainsPoint((CGRect){ CGPointZero, cell }, in.point) &&
	    (in.type <= RGR || in.type >= OD)) {
		bnd = mak4_bounds(rt);
		if (bnd.size.width > 1)
			x = fmin(fmax(x, CGRectGetMinX(bnd)),
			         CGRectGetMaxX(bnd) - 1);
		if (bnd.size.height > 1)
			y = fmin(fmax(y, CGRectGetMinY(bnd) + 1),
			         CGRectGetMaxY(bnd));
	}
	vw = mak4_status_model_hit(rt, x, y);
	if (!mak4_status_model_input(rt, &x, &y))
		return;
	in.point = CGPointMake(x, y);
	if (mak4_status_navigate(rt, in.type, in.keycode, in.flags, w,
	                         ^(id v) {
				   setcev(v);
				 }) ||
	    !(ev = mkev(e, &in)))
		return;
	if (mt & (MASK(LD) | MASK(RD) | MASK(OD)))
		objc_storeWeak(&pentry, e);
	if ((pv = MID(NSApp, "currentEvent")))
		CFRetain(pv);
	setcev(ev);
	if ((mt & (MASK(LD) | MASK(RD))) && present(e, 0)) {
		;
	} else if (d->btn && (mt & (MASK(LD) | MASK(LU) | MASK(RD) | MASK(RU) |
	                            MASK(ENT) | MASK(EXT)))) {
		id btn = d->btn;
		if (mt & (MASK(ENT) | MASK(EXT))) {
			set_hov(e, in.type == ENT);
		} else if (MB(btn, "isEnabled")) {
			uint8_t wh = (mt & (MASK(LD) | MASK(LU))) ? 1 : 2;
			if (!d->has_amask) {
				sa_fn fn =
					(sa_fn)PBASE(btn, S("sendActionOn:"));
				d->amask = (unsigned long long)fn(
					btn, S("sendActionOn:"), MASK(LU));
				fn(btn, S("sendActionOn:"), d->amask);
				d->has_amask = 1;
			}
			if (mt & (MASK(LD) | MASK(RD)))
				d->pbtn = wh;
			else if (d->pbtn == wh)
				d->pbtn = 0;
			else
				goto done;
			setact(e, d->pbtn || d->hov || d->open);
			if (d->amask & mt)
				MSG2(BOOL, btn, "sendAction:to:", SEL,
				     MSG(SEL, btn, "action"), id,
				     MID(btn, "target"));
		}
	} else if (idepth > 0 && !d->btn &&
	           (mt & (MASK(LU) | MASK(LGR) | MASK(RU) | MASK(RGR) |
	                  MASK(OU) | MASK(OGR)))) {
		MV2(NSApp, "postEvent:atStart:", id, ev, BOOL, NO);
	} else {
		if (mt & (MASK(ENT) | MASK(EXT)))
			d->hov = in.type == ENT, setact(e, d->hov || d->open);
		if (mt & (MASK(LD) | MASK(RD) | MASK(OD))) {
			unsigned *p __attribute__((cleanup(dropin))) = &idepth;
			++idepth, MV1(vw, sel, id, ev);
		} else {
			MV1(mt & (MASK(ENT) | MASK(EXT)) ? rt : vw, sel, id,
			    ev);
		}
	}
done:
	setcev(pv), mak4_rel(pv);
}
static void
aslay(id frs)
{
	id cp, e, fr, cv, pop;
	struct entry *d;
	unsigned long i, nc, k, nf = mak4_count(frs);
	uint64_t wid;
	CGFloat sc;
	CGSize cell;
	if (!inst)
		return;
	for (cp = mak4_copy(ents), i = 0, nc = mak4_count(cp); i < nc; i++) {
		e = mak4_at(cp, i), d = DT(e), wid = IDV(e), d->svis = NO;
		for (fr = 0, k = 0; k < nf && !fr; k++)
			if (mak4_u64v(G(mak4_at(frs, k), "window")) == wid)
				fr = mak4_at(frs, k);
		if (fr) {
			sc = mak4_double(G(fr, "scale")), cv = G(fr, "cell");
			if (isfinite(sc) && sc > 0 && sc != d->ssc)
				d->ssc = sc, d->dirty = YES;
			cell = K(cv, "NSString") ? NSSizeFromString(cv) :
			                           CGSizeZero;
			if (isfinite(cell.width) && isfinite(cell.height) &&
			    cell.width > 0 && cell.height > 0 &&
			    !CGSizeEqualToSize(cell, d->cell))
				d->cell = cell, d->dirty = YES;
			d->pbd = d->rast,
			d->svis = mak4_flag(G(fr, "visible"));
			setslot(e, NSRectFromString(G(fr, "frame")));
			pop = G(fr, "popup");
			d->pedge = K(pop, "NSNumber") ? mak4_double(pop) : NAN;
			d->psp = mak4_double(G(fr, "popupSpacing"));
			if (!d->scene)
				setpdr(e, mak4_flag(G(fr, "drawn")));
		}
		if (!d->svis)
			d->pbtn = 0, d->hov = NO, clear_pentry(e),
			setact(e, d->open);
		if (!d->scene)
			mak4_status_model_show(d->root, d->svis);
		if (d->dirty)
			schedlay();
	}
	CFRelease(cp), mak4_status_banner_publish_slots();
}
static void
rstpx(int unb)
{
	unsigned long i, n = mak4_count(ents);
	for (i = 0; i < n; i++) {
		struct entry *d = DT(mak4_at(ents, i));
		if (!d->rast)
			continue;
		DS(&d->px_s), DS(&d->rel_s), d->dirty = YES;
		if (unb)
			d->pbd = NO;
	}
}
static int
prsc(id e, int sec)
{
	ptime = mak4_uptime(), objc_storeWeak(&pentry, e);
	return mak4_status_scene_press(DT(e)->root, sec) ?
	               1 :
	               (clear_pentry(e), 0);
}
static const char *
remax(const char *arg)
{
	id ps = mak4_status_accessibility_request(arg), cp, e, it, hd;
	const char *rep = "ERROR: no accessible status item.\n";
	unsigned long i, n;
	if (!ps)
		return "ERROR: malformed accessibility action.\n";
	if (!inst)
		return rep;
	cp = mak4_copy(ents);
	for (i = 0, n = mak4_count(cp); i < n; i++) {
		e = mak4_at(cp, i), it = ITEM(e);
		if ((!DT(e)->rast && !DT(e)->scene) || !DT(e)->svis ||
		    !mak4_eq(fmt("%llu", (unsigned long long)IDV(e)),
		             mak4_at(ps, 0)))
			continue;
		if (DT(e)->scene) {
			if (mak4_count(ps) == 1 && prsc(e, 0))
				rep = "PASS: accessibility press delivered.\n";
			break;
		}
		if (!it || !MB(it, "isVisible"))
			continue;
		rep = "ERROR: accessibility action unavailable.\n";
		objc_storeWeak(&pentry, e), hd = e;
		if (mak4_status_accessibility_request_context(
			    CTRL(DT(e)), MID(it, "menu") != 0, ps, ewinnum(e),
			    ^(id ev) {
			      setcev(ev);
			    },
			    ^BOOL {
			      return present(hd, 0);
			    }))
			rep = "PASS: accessibility press delivered.\n";
		break;
	}
	return CFRelease(cp), rep;
}
static const char *
remin(const char *arg)
{
	id e, it;
	struct entry *d;
	struct mak4_status_input in;
	if (!mak4_status_input_parse(arg, &in))
		return "ERROR: malformed remote-input.\n";
	if (!inst || !(e = eby(EB_ID, 0, in.identity)) ||
	    (!(d = DT(e))->rast && !d->scene))
		return "ERROR: no such raster item.\n";
	if (d->scene) {
		if (!d->svis)
			return "ERROR: status item is not visible.\n";
		if (!d->ap && (in.type == ENT || in.type == EXT))
			set_hov(e, in.type == ENT);
		else if (in.type == LD || in.type == RD) {
			d->pbtn = in.type == LD ? 1 : 2;
			if (!d->ap)
				setact(e, 1);
			if (CGRectContainsPoint(
				    (CGRect){ CGPointZero, ECELL(d) },
				    in.point) &&
			    !prsc(e, in.type == RD))
				return d->pbtn = 0,
				       d->ap ? (void)0 :
				               setact(e, d->hov || d->open),
				       "ERROR: scene action unavailable.\n";
		} else if (in.type == LU || in.type == RU) {
			d->pbtn = 0;
			if (!d->ap)
				setact(e, d->hov || d->open);
		}
		return "PASS: scene input delivered.\n";
	}
	if (!(it = ITEM(e)) || !MB(it, "isVisible") || !d->svis)
		return "ERROR: status item is not visible.\n";
	return deliv(e, in), "PASS: input delivered.\n";
}
static int
retire_prev(void)
{
	void (^lv)(void) = (void (^)(void))ASSOC(NSApp, K_RET);
	return !lv || lv == retblk ? 1 : (lv(), ASSOC(NSApp, K_RET) != (id)lv);
}
static void
set_module_hooks(void)
{
	Class mt = C("ControlCenterApp.ModuleWindow"), wc = C("NSWindow"), bd,
	      cabd, cs[3], bb;
	Method bm = class_getInstanceMethod(wc, S("setFrameTopLeftPoint:"));
	Dl_info di;
	ptrdiff_t wo = 0, mp = 0, mm = 0, mi;
	struct mak4_ivar_desc iv[3] = {
		{ 0, "owner", NULL, 0, NULL, &wo },
		{ 1, "positionCoordinator", NULL, 0, NULL, &mp },
		{ 1, "module", NULL, 0, NULL, &mm },
	};
	Ivar iv_ins;
	void *wl, *sr;
	if (!hcust)
		return;
	if (!mt || !bm ||
	    !MSG1(BOOL, (id)mt, "isSubclassOfClass:", Class, wc) ||
	    !EQ(method_getTypeEncoding(bm), "v32@0:8{CGPoint=dd}16") ||
	    !addhooks_op(modhk, mt, mod_desc, MH_CNT, 0))
		return (void)(mst = "unavailable");
	mst = "on", A(&mods, WM);
	bd = C("_TtC16ControlCenterAppP33_"
	       "5D5BD54480E468CC0ABEE6E4DF5CEC3613BentoBackdrop");
	cabd = C("CABackdropLayer");
	if (bd && cabd && is_sub(bd, cabd) &&
	    class_getInstanceVariable(bd, "maskLayer") &&
	    addhooks_op(bdhk, bd, bd_desc, BH_CNT, 0) && !bds)
		A(&bds, mak4_weakset());
	cs[0] = mt, cs[1] = C("_TtC16ControlCenterApp15MenuCoordinator"),
	cs[2] = C("_TtC16ControlCenterApp23MenuPositionCoordinator"),
	bb = C("_TtC16ControlCenterApp8BentoBox");
	if (cc_pad.ok || !mak4_symbol_uuid((const void *)mt, cc_uuid) ||
	    !dladdr((const void *)mt, &di) || !di.dli_fbase || !bb ||
	    !mak4_bind_ivars(cs, iv, 3))
		return;
	iv_ins = class_getInstanceVariable(cs[2], "shadowInsets");
	mi = iv_ins ? ivar_getOffset(iv_ins) :
	              *(const ptrdiff_t *)((const char *)di.dli_fbase +
	                                   0x95b068);
	wl = dlsym(RTLD_DEFAULT, "swift_weakLoadStrong"),
	sr = dlsym(RTLD_DEFAULT, "swift_release");
	if (wo > 0 && mp > 0 && mm > 0 && mi > 0 &&
	    (size_t)mi + 32 <= class_getInstanceSize(cs[2]) && wl && sr)
		cc_pad.ok = 1, cc_pad.mc_cls = cs[1], cc_pad.mpc_cls = cs[2],
		cc_pad.bb_cls = bb, cc_pad.win_owner = wo, cc_pad.mc_pc = mp,
		cc_pad.mc_mod = mm, cc_pad.mpc_insets = mi,
		cc_pad.weak_load = (void *(*)(void *))wl,
		cc_pad.swift_rel = (void (*)(void *))sr;
}
static const char *
set_cmd(const char *path)
{
	static const struct mak4_hook_desc evd[EV_CNT] = {
		{ "NSEvent", "addGlobalMonitorForEventsMatchingMask:handler:",
		  "@32@0:8Q16@?24", 1, 0, (IMP)addmon },
		{ "NSEvent", "removeMonitor:", "v24@0:8@16", 1, 0,
		  (IMP)remmon },
	},
	                                   shd[SH_CNT] = {
		{ "NSView", "setNeedsDisplay:", "v20@0:8B16", 0, 0,
		  (IMP)v_nd },
		{ "NSView", "setNeedsDisplayInRect:", "v48@0:8" DRECT "16", 0,
		  0, (IMP)v_ndr },
		{ "NSView", "lockFocus", "v16@0:8", 0, 0, (IMP)v_lock },
		{ "NSView", "unlockFocus", "v16@0:8", 0, 0, (IMP)v_unlock },
		{ "NSPopover", "showRelativeToRect:ofView:preferredEdge:",
		  "v64@0:8" DRECT "16@48Q56", 0, 0, (IMP)v_pop },
		{ "NSMenu", "popUpMenuPositioningItem:atLocation:inView:",
		  "B48@0:8@16{CGPoint=dd}24@40", 0, 0, (IMP)v_mpop },
		{ "NSStatusItem", "popUpStatusItemMenu:", "v24@0:8@16", 0, 0,
		  (IMP)popmenu },
		{ "NSStatusItem",
		  "drawStatusBarBackgroundInRect:withHighlight:",
		  "v52@0:8" DRECT "16B48", 0, 0, (IMP)ibg },
	};
	struct mak4_panel_config pn;
	const char *err, *te;
	id fl, pd, vl, sh, q = MC("NSOperationQueue", "mainQueue"),
			   nc = mak4_nc(), ks;
	id wn[3] = { NSWindowDidChangeOcclusionStateNotification,
	             NSWindowDidMoveNotification,
	             NSWindowDidResizeNotification };
	unsigned long ig, j, kn;
	Class tim;
	Method tm;
	int i, nhcust, nhbtns, same;
	fl = MSG1(id, STR(path ? path : ""),
	          "stringByAppendingPathComponent:", id, STR("bar.json"));
	if ((err = mak4_surface_validate_owner((pd = mak4_surface_read(fl, 0)),
	                                       0)))
		return err;
	same = !mak4_assoc(NSApp, K_RET) ||
	       mak4_assoc(NSApp, K_RET) == (id)retblk;
	if (!retire_prev())
		return "ERROR: previous status runtime could not restore its "
		       "items.\n";
	pn = mak4_surface_config(pd), vl = G(pd, "windowlessButtons");
	nhcust = mak4_flag(G(pd, "customViews")),
	nhbtns = vl ? mak4_flag(vl) : 1;
	if (inst == 1 && same && hcust == nhcust && hbtns == nhbtns) {
		if (!WA(pn))
			return "ERROR: native notification work area "
			       "unavailable.\n";
		A(&cfg, pd), pflt = pn.floating != 0, ploc = pn.location;
		if (role != 0)
			return mak4_status_compact_memory(1), NULL;
		mak4_status_scene_set_retire(1, sdirty_cb);
		if (mods)
			for (ks = MKEYS(mods), j = 0, kn = mak4_count(ks);
			     j < kn; j++)
				mod_sync_top_pad(mak4_at(ks, j), 0);
		if (bds)
			for (ks = ALL(bds), j = 0, kn = mak4_count(ks); j < kn;
			     j++)
				MV(mak4_at(ks, j), "setNeedsLayout");
		return A(&psurfs, 0), awid = -1, sdirty = 1, rstpx(0),
		                      layout(), NULL;
	}
	if (!restore(1))
		return "ERROR: native status restoration failed.\n";
	if (!WA(pn))
		return "ERROR: native notification work area unavailable.\n";
	A(&cfg, pd), A(&ents, mak4_arr());
	if (!prxs) {
		const void *pk = S("mak4MenubarStatusProxies");
		if (!(sh = ASSOC(NSApp, pk)))
			sh = MC("NSMutableSet", "set"), SASSOC(NSApp, pk, sh);
		A(&prxs, sh);
	}
	hcust = nhcust, pflt = pn.floating != 0, ploc = pn.location,
	hbtns = nhbtns, pright = awid = -1, pspc = 0, role = 0;
	if (!C("ControlCenterApp.ModuleWindow") &&
	    !C("ControlCenterApp.SystemBannerWindow") &&
	    !C("SystemBannerUI.SystemBannerWindow")) {
		Class swc = C("NSStatusBarWindow");
		id ws = NSApp ? MID(NSApp, "windows") : 0;
		int any = 0;
		for (j = 0, kn = mak4_count(ws); j < kn && !any; j++)
			any = (swc && IS(mak4_at(ws, j), swc)) ||
			      mak4_status_scene_window(mak4_at(ws, j));
		if (!any)
			role = C("MenuBarCore.DisplayItemAppKitWindow") ? 2 :
			       C("_TtC21NotificationCenterApp13GlobalMargin"
			         "s") ?
			                                                  1 :
			                                                  0;
	}
	if (role == 1)
		return inst = 1, SASSOC(NSApp, K_RET, (id)retblk),
		       mak4_status_compact_memory(1), NULL;
	mak4_hook_table_install(evh, evd, EV_CNT);
	if (role == 2)
		return mak4_status_banner_install(blocal, bwalk),
		       inst = 1, ag_on = 1, SASSOC(NSApp, K_RET, (id)retblk),
		       RETAG(), mak4_status_compact_memory(1), NULL;
	if (!pxtr) {
		addobs(&pobs, mak4_dnc(), CH("org.mak4.panel.status-layout"),
		       0, q, ^(id n) {
			 if (!pxtr)
				 aplay(MID(n, "object"));
		       });
		addobs(&pobs, mak4_dnc(), CH("org.mak4.panel.source-layout"),
		       0, q, ^(id n) {
			 id o = MID(n, "object"), l;
			 if (!pxtr && K(o, "NSString") &&
			     K((l = mak4_remote_decode(o)), "NSDictionary") &&
			     mak4_eq(G(l, "port"), mak4_remote_own_port()) &&
			     K(G(l, "frames"), "NSArray"))
				 aslay(G(l, "frames"));
		       });
	}
	addobs(&pobs, mak4_dnc(), CH("org.mak4.panel.status-request"), 0, q,
	       ^(id n) {
		 (void)n;
		 if (inst)
			 DP(&pxhost), mak4_status_retry_cancel(&pxret),
				 rstpx(1), awid = -1, A(&psurfs, 0),
					   schedlay();
	       });
	if ((tim = C("TIMPrivate"))) {
		mak4_hook_admit(&timrh, "TIMPrivate",
		                "recreateMenu:", "v24@0:8@?16", 0, 0,
		                (IMP)tim_recreate);
		tm = class_getInstanceMethod(tim, S("menuNeedsUpdate:"));
		if ((te = tm ? method_getTypeEncoding(tm) : NULL) &&
		    (EQ(te, "v24@0:8@16") || EQ(te, "v24@0:8@\"NSMenu\"16")))
			mak4_hook_admit(&timmh, "TIMPrivate",
			                "menuNeedsUpdate:", te, 0, 0,
			                (IMP)tim_needs);
	}
	if (!ancs)
		ancs = (id)CFRetain(mak4_weakmap());
	mak4_hook_table_install(sths, shd, SH_CNT);
	mak4_status_registration_hook(), set_module_hooks();
	mak4_status_banner_install(blocal, bwalk), inst = 1;
	mak4_status_scene_set_retire(1, sdirty_cb);
	if (hbtns && !restr())
		mak4_status_lifecycle_hook(schedlay, hcust);
	SASSOC(NSApp, K_RET, (id)retblk);
	notify_sdirty(&obs, nc,
	              NSApplicationDidChangeScreenParametersNotification, 0);
	notify_sdirty(&obs, mak4_ws_nc(),
	              NSWorkspaceActiveSpaceDidChangeNotification, 0);
	A(&rej, mak4_weakset()), ig = gen;
	if (C("NSStatusBarWindow")) {
		addobs(&obs, nc, NSWindowWillCloseNotification, 0, 0, ^(id n) {
		  id w = MID(n, "object"), me;
		  if (!inst || ig != gen)
			  return;
		  me = MGET(mods, w), expopen(me, NO), clear_pentry(me);
		  if (IS(w, modhk[MH_TL].type))
			  mod_reset(w);
		});
		for (i = 0; i < 3; i++)
			addobs(&obs, nc, wn[i], 0, 0, ^(id n) {
			  id w = MID(n, "object"), hd;
			  if (!inst || ig != gen)
				  return;
			  if (!i && IS(w, modhk[MH_TL].type) &&
			      !MB(w, "isVisible"))
				  expopen(MGET(mods, w), NO);
			  if (mak4_status_scene_window(w))
				  return sdirty_cb();
			  if (!IS(w, C("NSStatusBarWindow")) ||
			      mak4_has(rej, w))
				  return;
			  if (eby(EB_WN, w, 0))
				  return schedlay();
			  hd = (id)CFRetain(w), DGE();
			  CFRunLoopPerformBlock(RL, kCFRunLoopCommonModes, ^{
			    unsigned long bef;
			    if (inst && ig == gen &&
				IS(hd, C("NSStatusBarWindow")) &&
				!mak4_has(rej, hd) && !eby(EB_WN, hd, 0)) {
				    bef = mak4_count(ents), host(hd);
				    if (mak4_count(ents) != bef)
					    schedlay();
				    else if (MB(hd, "isVisible"))
					    mak4_add(rej, hd);
			    }
			    CFRelease(hd), DGL();
			  });
			  CFRunLoopWakeUp(RL);
			});
	}
	ag_on = C("MenuBarCore.DisplayItemAppKitWindow") != Nil;
	RETAG(), adopt(), layout();
	return mak4_status_compact_memory(1), NULL;
}
struct cctx {
	const char *cmd, *arg, *rep;
	char *own;
};
static const char *
dispatch_cmd(const char *cm, const char *ag, char **own)
{
	unsigned long i, n;
	unsigned long long idv, sf;
	id e, fr;
	struct entry *d;
	const char *er;
	if (!mak4_unload_rearm_port(&pend, &ctlp, listen))
		return "ERROR: status runtime unloading.\n";
	if (!strncmp(cm, "remote-", 7) && !EQ(cm, "remote-capability") &&
	    pxtr && !mak4_status_owner_receiving(pxtr))
		return "ERROR: direct status session requires its control "
		       "capability.\n";
	if (EQ(cm, "remote-transport-retry"))
		return inst ? schedlay() : (void)0,
		       "PASS: owner publication retry scheduled.\n";
	if (EQ(cm, "remote-pixels-retry") ||
	    EQ(cm, "remote-pixels-retry-all")) {
		int all = EQ(cm, "remote-pixels-retry-all");
		idv = strtoull(ag, NULL, 10);
		for (i = 0, n = mak4_count(ents); inst && i < n; i++) {
			e = mak4_at(ents, i), d = DT(e);
			if (!d->rast || (!all && IDV(e) != idv))
				continue;
			DS(&d->px_s), d->dirty = YES, awid = -1, A(&psurfs, 0),
				      schedlay();
			if (!all)
				break;
		}
		return "PASS: rejected status frame scheduled for "
		       "publication.\n";
	}
	if (EQ(cm, "remote-capability")) {
		if (!mak4_status_owner_replace(
			    &pxtr, ag, mak4_utf8(mak4_remote_own_port()),
			    ^(const char *v, const char *vl) {
			      mak4_menubar_status_call(v, vl);
			    }))
			return "ERROR: status capability handshake failed.\n";
		mak4_status_retry_cancel(&pxret), rstpx(1);
		if (inst)
			awid = -1, A(&psurfs, 0), schedlay();
		return "PASS: status pixel and control capabilities bound.\n";
	}
	if (EQ(cm, "remote-status-layout"))
		return aplay(STR(ag)), "PASS: panel layout applied.\n";
	if (EQ(cm, "remote-ax"))
		return remax(ag);
	if (EQ(cm, "remote-input"))
		return remin(ag);
	if (EQ(cm, "remote-pixels-released"))
		return sscanf(ag, "%llu %llu", &idv, &sf) != 2 ?
		               "ERROR: malformed remote-pixels-released.\n" :
		       inst && (e = eby(EB_ID, 0, idv)) && (d = DT(e))->rast &&
		                       d->rel_s &&
		                       IOSurfaceGetID(d->rel_s) == sf ?
		               (mak4_status_canvas_recycle(&d->cvs, d->rel_s),
		                DS(&d->rel_s),
		                "PASS: released frame recycled.\n") :
		               "PASS: released frame not held.\n";
	if (EQ(cm, "remote-layout"))
		return K((fr = mak4_remote_decode(STR(ag))), "NSArray") ?
		               (aslay(fr), "PASS: source layout applied.\n") :
		               "ERROR: malformed source layout.\n";
	if (EQ(cm, "inspect"))
		return (*own = inv());
	if (EQ(cm, "verify"))
		return (*own = stline());
	if (EQ(cm, "restore"))
		return er = retire_prev() && restore(0) ?
		                    "PASS: status preview removed; native "
		                    "status items restored.\n" :
		                    "ERROR: native status restoration failed; "
		                    "windowless items retained.\n",
		       retire(), er;
	if (EQ(cm, "refresh"))
		return !inst ? "ERROR: status preview off.\n" :
		       role  ? (*own = stline()) :
		               (adopt(), layout(), (*own = stline()));
	if (EQ(cm, "set"))
		return (er = set_cmd(ag)) ? er : (*own = stline());
	return "ERROR: unknown status preview command.\n";
}
static void
answer(void *ctx)
{
	struct cctx *c = ctx;
	void *pool = objc_autoreleasePoolPush();
	c->rep = dispatch_cmd(c->cmd, c->arg, &c->own);
	objc_autoreleasePoolPop(pool);
}
const char *
mak4_menubar_status_call(const char *cmd, const char *arg)
{
	struct cctx c = { cmd, arg ? arg : "", NULL, NULL };
	const char *rep;
	if (mak4_mainthread())
		answer(&c);
	else
		dispatch_sync_f(MQ, &c, answer);
	rep = mak4_command_reply(
		"status",
		c.rep ? c.rep : "ERROR: status runtime returned no reply.\n");
	return free(c.own), rep;
}
static int
ready(void)
{
	size_t i, n, cnt = 0;
	char pfx[128];
	void *pool;
	id all, t;
	Class *ls;
	unsigned long tot, k;
	if (inst || pxtr || trk.d || nmons || obs || pobs || sobs || scobs ||
	    ninerts || clk_tmr || clk_susp || kcls)
		return 0;
	mak4_status_compact_cancel(), unhookall(1);
	for (i = 0; i < MH_CNT; i++)
		if (modhk[i].hooked || (i < BH_CNT && bdhk[i].hooked))
			return 0;
	for (i = 0; i < SH_CNT; i++)
		if (sths[i].method || (i < EV_CNT && evh[i].method))
			return 0;
	if (timrh.method || timmh.method || bds || pops ||
	    !mak4_native_events_remove() || !mak4_popup_anchor_clear() ||
	    e_live || a_live || !mak4_status_agent_ready() ||
	    !mak4_status_banner_ready() || !mak4_status_model_ready())
		return 0;
	if (prxs) {
		pool = objc_autoreleasePoolPush();
		n = (size_t)snprintf(pfx, sizeof(pfx), "%s_",
		                     TXT(MAK4_STATUS_CLASS));
		all = ALL(prxs), tot = mak4_count(all);
		if (tot && !(ls = malloc(tot * sizeof(*ls))))
			return objc_autoreleasePoolPop(pool), 0;
		for (k = 0; k < tot; k++)
			if (!strncmp(class_getName(
					     (Class)(t = mak4_at(all, k))),
			             pfx, n))
				ls[cnt++] = (Class)t,
				MV1(prxs, "removeObject:", id, t);
		A(&prxs, 0), objc_autoreleasePoolPop(pool);
		for (i = 0; i < cnt; i++)
			objc_disposeClassPair(ls[i]);
		if (tot)
			free(ls);
	}
	if (ASSOC(NSApp, K_RET) == (id)retblk)
		SASSOC(NSApp, K_RET, 0);
	if (e_cls)
		objc_disposeClassPair(e_cls);
	if (a_cls)
		objc_disposeClassPair(a_cls);
	e_cls = a_cls = Nil, e_off = 0, A(&ancs, 0), A(&ents, 0), A(&rej, 0),
	A(&cfg, 0), A(&psurfs, 0);
	if (sctx)
		CGContextRelease(sctx), sctx = NULL;
	free(rts), free(mons), rts = NULL, mons = NULL,
			       nrt = crt = nmons = cmons = 0;
	return mak4_status_lifecycle_clear(), 1;
}
static void
retire(void)
{
	if (!inst || restore(0))
		mak4_unload_later((const void *)&mak4_menubar_status_call,
		                  ctlp, mak4_calls(), ready, &pend);
}
__attribute__((constructor)) static void
listen(void)
{
	ctlp = mak4_menu_control_listen((const void *)&listen,
	                                mak4_menubar_status_call);
}
