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
#include "popup-session.h"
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
#include "../util.h"

#define STRINGIFY(a) #a
#define STRINGIFY_VALUE(a) STRINGIFY(a)
#define STATUS_CLASS_NAME STRINGIFY_VALUE(MAK4_STATUS_CLASS)
#define EQ(a, b) (!strcmp((a), (b)))
#define IS(w, c) ((c) && (w) && MSG1(BOOL, (w), "isKindOfClass:", Class, (c)))
#define DRECT "{CGRect={CGPoint=dd}{CGSize=dd}}"
#define SBW "NSStatusBarWindow"
#define SIT "NSStatusItem"
#define SSI "NSSceneStatusItem"
#define LSI "NSLocalStatusItem"
#define DWIN "MenuBarCore.DisplayItemAppKitWindow"
#define FTL "setFrameTopLeftPoint:"
#define MASK(t) (1ULL << (t))
#define ALGN(p) ((p) && !((uintptr_t)(p) & 7))
#define POD(o, k, T, c) ((T *)mak4_assoc_pod((o), (k), sizeof(T), (c)))
#define RM_OBS(c, t) (MV1((c), "removeObserver:", id, (t)), --nobs)
#define HK(c, s, e, m, f) { (c), (s), (e), (m), 0, (IMP)(f) }
#define DT(e) ((struct entry *)((char *)(e) + e_off))
#define CTRL(d) ((d)->btn ? (d)->btn : (d)->root)
#define IDV(e) (DT(e)->id ? DT(e)->id : (uint64_t)ewinnum(e))
#define ECELL(d) ((d)->cell.width > 0 ? (d)->cell : (d)->pslot.size)
#define POS(x) (isfinite(x) && (x) > 0)
#define ELIVE(e) ((e) && DT(e)->rast && DT(e)->svis && mak4_has(ents, (e)))
#define SCU(w) (mak4_status_scene_window(w) && !mak4_status_scene_retired(w))
#define INVPUB() (awid = -1, mak4_assign((&psurfs), 0), schedlay())
#define RETAG()                                                          \
        (mak4_status_banner_retire_guard(1), mak4_status_agent_retire(), \
         mak4_status_banner_retire_guard(0))
#define DS(p) (*(p) ? (CFRelease(*(p)), *(p) = NULL) : NULL)
#define DP(p)                                                               \
        (MACH_PORT_VALID(*(p)) ?                                            \
                 (mach_port_deallocate(mach_task_self(), *(p)), *(p) = 0) : \
                 (*(p) = 0))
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
#define M_LR (MASK(LD) | MASK(RD))
#define M_DN (M_LR | MASK(OD))
#define M_EE (MASK(ENT) | MASK(EXT))
#define M_CLK (M_DN | MASK(LU) | MASK(RU) | MASK(OU))
#define M_KEY (MASK(KD_) | MASK(KU_) | MASK(FLG))
#define M_UP \
        (MASK(LU) | MASK(LGR) | MASK(RU) | MASK(RGR) | MASK(OU) | MASK(OGR))
#define EB_BTN 0
#define EB_RT 1
#define EB_IT 2
#define EB_WN 3
#define EB_ID 4
#define EB_CELL 5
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
	id ax_dict, ax_view;
	int ax_menu;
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
struct mod_retry {
	int tries, armed;
};
struct mod_ptmr {
	struct mak4_weak *wk;
	dispatch_source_t tmr;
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
	inst, lpend, laying, sdirty, hcust, hbtns = 1, hrest, pend, pflt = 1,
					    ploc = MAK4_PANEL_LOCATION_TOP;
static id ancs, ents, obs, sobs, prxs, cfg, rej, psurfs, ppop_msg, pobs,
	pentry, mods, bds, pops;
static struct irec *inerts;
static struct rt_rec *rts;
static struct mon_rec *mons;
static size_t ninerts, nrt, crt, nmons, cmons;
static dispatch_source_t clk_tmr, mod_sw_tmr;
static CFRunLoopObserverRef scobs;
static struct mod_ptmr ph_tmrs[4];
static struct mak4_weak *mod_sw_wk, *mod_sw_skip_wk;
static int mod_hold;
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
struct st_pop_target {
	id entry;
	id menu;
};
struct st_pop_replay {
	id entry;
	CGPoint pt;
	unsigned long btn, mods;
	double ts, captured_at;
	int pending;
};
struct st_replayed {
	id entry;
	unsigned long btn;
	double ts, at;
	int phase;
};
static struct mak4_popup_session st_sess;
static id st_cur_e, st_cur_m, st_pend_e, st_pend_m, st_closed_e, st_in_e;
static struct st_pop_replay st_replay;
static struct st_replayed st_replayed;
static unsigned long st_in_btn;
static double st_in_ts, st_in_at;
static const char rkey, pmkey, phkey, wkey, tpkey, bdkey, pankey, pkkey,
	popkey;

static void listen(void);
static void schedlay(void);
static void setact(id, int);
static int present_at(id, id, double);
#define present(e, p) present_at((e), (p), -1.0)
static int pubmsg(const char *, id, int);
static void deliv(id, struct mak4_status_input);
static int prsc(id, int);
static void close_mods(void);
static void unhost(id, int);
static void retire(void);
static void (^const retblk)(void) = ^{
  retire();
};

static void
sdirty_cb(void)
{
	sdirty = 1;
	schedlay();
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
	SEL sl = sel_registerName(s);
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
	va_start(ap, f);
	vsnprintf(b, sizeof(b), f, ap);
	va_end(ap);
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
	*p = nr;
	*cap = nc;
	return 1;
}
static id
sscr(id e)
{
	id sc = mak4_screen_for_rect(DT(e)->pslot);
	if (!sc && DT(e)->orig)
		sc = MID(DT(e)->orig, "screen");
	return sc ? sc : MC("NSScreen", "mainScreen");
}
static struct mak4_popup_anchor
entry_anchor(id e)
{
	struct entry *d = DT(e);
	CGRect sl = !mak4_empty_rect(d->pslot) ?
	                    d->pslot :
	                    (d->orig ? mak4_frame(d->orig) : CGRectZero);
	CGRect scr = mak4_frame(sscr(e));
	return mak4_popup_slot(sl, scr, d->pedge, d->psp);
}
static void
send_popup_msg(id msg, int save, int force_fb)
{
	if (!msg)
		return;
	CFRetain(msg);
	if ((pubmsg("popup", msg, 1) ||
	     ((!save || force_fb || !inst) && (mak4_remote_popup(msg), 1))) &&
	    save && ppop_msg == msg)
		mak4_assign((&ppop_msg), 0);
	CFRelease(msg);
}
#define flush_popup_state(f) send_popup_msg(ppop_msg, 1, (f))
static void
emit_popup_state(uint64_t idv, int open)
{
	id bd, msg;
	if (!inst && open)
		return;
	bd = mak4_dict();
	mak4_put(bd, "pid", mak4_integer(getpid()));
	mak4_put(bd, "kind", STR("tray"));
	mak4_put(bd, "id", mak4_u64(idv));
	mak4_put(bd, "open", mak4_integer(open ? 1 : 0));
	mak4_put(bd, "port", mak4_remote_own_port());
	if ((msg = mak4_remote_encode(bd))) {
		mak4_assign((&ppop_msg), msg);
		send_popup_msg(msg, 1, !inst);
	}
}
static void
mod_pop_close(id w, int emit)
{
	id pid = mak4_assoc(w, (&popkey));
	if (pid)
		mak4_setassoc(w, (&popkey), nil),
			emit ? emit_popup_state(mak4_u64v(pid), 0) : (void)0;
}
static void
clear_pentry(id e)
{
	if (e && mak4_ar(objc_loadWeakRetained(&pentry)) == e)
		objc_storeWeak(&pentry, 0);
}
static void
rl_run(void (^blk)(void))
{
	dispatch_group_enter(mak4_calls());
	CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
	  blk(), dispatch_group_leave(mak4_calls());
	});
	CFRunLoopWakeUp(CFRunLoopGetMain());
}
static id
tray_msg(id sfs)
{
	id bd = mak4_dict();
	mak4_put(bd, "pid", mak4_integer(getpid()));
	mak4_put(bd, "surfaces", sfs);
	return mak4_remote_encode(bd);
}
static Class
mk_cls(Class *sl, const char *sup, const char *pfx, size_t iv,
       const struct mak4_method_desc *sp, size_t n, ptrdiff_t *off)
{
	char nm[64];
	if (!*sl) {
		snprintf(nm, sizeof(nm), "%s_%p", pfx, (const void *)sl);
		*sl = mak4_define_class(sup, nm, iv, sp, n, off);
	}
	return *sl;
}
static long
ewinnum(id e)
{
	long w = mak4_winnum(DT(e)->orig);
	return w > 0 ? w : 0;
}
static uint64_t
eseq(id e)
{
	struct entry *d = DT(e);
	if (!d->seq)
		d->seq = mak4_status_order_key(
			mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item)),
			(uint64_t)ewinnum(e), d->id);
	return d->seq;
}
static void
e_dealloc(id e, SEL s)
{
	struct entry *d = DT(e);
	id *f = &d->orig;
	int i;
	mak4_status_canvas_clear(&d->cvs);
	DS(&d->px_s);
	DS(&d->rel_s);
	objc_storeWeak((id *)&d->item, 0);
	mak4_weak_release(d->wk);
	for (i = 0; i < 10; i++)
		mak4_assign((&f[i]), 0);
	mak4_assign(&d->ax_dict, 0);
	*d = (struct entry){ 0 },
	MSUPER(void, e, objc_getClass("NSObject"), s), e_live--;
}
static id
e_new(void)
{
	static const struct mak4_method_desc sp[] = {
		{ "dealloc", (IMP)e_dealloc, NULL },
	};
	id e;
	if (!mk_cls(&e_cls, "NSObject", "MAK4StatusEntry",
	            sizeof(struct entry), sp, LEN(sp), &e_off) ||
	    !(e = MID((id)e_cls, "alloc")))
		return 0;
	return e_live++,
	       (e = MID(e, "init")) ? (DT(e)->pedge = NAN, mak4_ar(e)) : 0;
}
static id
eby(int m, id o, uint64_t idv)
{
	unsigned long i, n;
	if (m != EB_ID && !o)
		return 0;
	n = mak4_count(ents);
	for (i = 0; i < n; i++) {
		id e = mak4_at(ents, i);
		struct entry *d = DT(e);
		switch (m) {
		case EB_BTN:
			if (d->btn == o && d->rast)
				return e;
			break;
		case EB_RT:
			if (d->root == o && d->rast)
				return e;
			break;
		case EB_IT: {
			id it = objc_loadWeakRetained((id *)&d->item);
			int hit = it == o;
			mak4_rel(it);
			if (hit)
				return e;
			break;
		}
		case EB_WN:
			if (d->orig == o)
				return e;
			break;
		case EB_ID:
			if (IDV(e) == idv)
				return e;
			break;
		case EB_CELL:
			if (d->btn && MID(d->btn, "cell") == o)
				return e;
			break;
		}
	}
	return 0;
}
static void
setcev(id ev)
{
	static int checked, ok;
	SEL s = MAK4_SEL("_setCurrentEvent:");

	if (!checked) {
		Method m = class_getInstanceMethod(
			objc_getClass("NSApplication"), s);
		ok = m && EQ(method_getTypeEncoding(m), "v24@0:8@16");
		checked = 1;
	}
	if (ok)
		((void (*)(id, SEL, id))objc_msgSend)(NSApp, s, ev);
}
static Ivar aiv_iv;
static int
isrep(id it)
{
	if (!aiv_iv)
		aiv_iv = class_getInstanceVariable(
			objc_getClass("NSStatusItem"), "_activeItem");
	return mak4_kind(it, "NSStatusItem") &&
	       ((aiv_iv && object_getIvar(it, aiv_iv)) ||
	        IS(it, objc_getClass("NSStatusItemReplicant")));
}
static id
logitem(id it)
{
	unsigned d;
	for (d = 0; it && isrep(it) && d < 8; ++d) {
		id p = aiv_iv ? object_getIvar(it, aiv_iv) : nil;
		if (!p)
			p = mak4_obj_getter(it, "parentItem");
		if (!mak4_kind(p, "NSStatusItem") || p == it)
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
	if (!mak4_empty_rect(sl)) {
		sl.origin.x += d->dorg.x;
		sl.size.width = mak4_bounds(d->root).size.width;
	}
	return sl;
}
static void
rt_reg(id rt, id e)
{
	size_t i;
	if (!rt || !e)
		return;
	for (i = 0; i < nrt; i++)
		if (rts[i].v == rt) {
			rts[i].e = e;
			return;
		}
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
v_ent_win(id v, id w)
{
	if (!inst || !v || !nrt)
		return 0;
	if (w && !mak4_status_model_context(w))
		return 0;
	return rowner(v);
}
static id
v_ent(id v)
{
	if (!inst || !v || !nrt)
		return 0;
	return v_ent_win(v, MID(v, "window"));
}
static void
vmark(id v)
{
	id e = v_ent(v);
	struct entry *d = e ? DT(e) : NULL;
	if (d && !d->pdr && !rndr && (!d->dirty || d->pbd)) {
		d->dirty = YES;
		schedlay();
	}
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

	if (rndr)
		return 0;
	w = MID(s, "window");
	return !w || ML(w, "windowNumber") == -1 || v_ent_win(s, w) != 0;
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
	if (sctx) {
		CGContextSaveGState(sctx);
		MV1(gc, "setCurrentContext:", id,
		    MSG2(id, gc, "graphicsContextWithCGContext:flipped:",
		         CGContextRef, sctx, BOOL, MB(s, "isFlipped")));
	}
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
#define BOOLIMP(f, v)                         \
        static BOOL f(id a, SEL s)            \
        {                                     \
                return (void)a, (void)s, (v); \
        }
BOOLIMP(v_yes, YES)
BOOLIMP(v_no, NO)
static void
v_agone(id a, SEL s)
{
	MSUPER(void, a, objc_getClass("NSWindow"), s), a_live--;
}
static id
pop_detach(id pop)
{
	id tk = pop ? mak4_assoc(pop, (&pkkey)) : nil,
	   pa = pop ? mak4_assoc(pop, (&pankey)) : nil,
	   en = pop && pops ? MSG1(id, pops, "objectForKey:", id, pop) : nil;
	uint64_t idv = en ? IDV(en) : 0;
	if (tk)
		RM_OBS(mak4_nc(), tk), mak4_setassoc(pop, (&pkkey), nil);
	if (pa)
		MV1(pop, "setAnimates:", BOOL, mak4_flag(pa)),
			mak4_setassoc(pop, (&pankey), nil);
	if (pop && pops)
		mak4_del(pops, pop);
	if (en)
		emit_popup_state(idv, 0);
	return en;
}
static CGRect
vslot(id rt, CGRect sl, id *an_out)
{
	id e = rowner(rt),
	   an = ancs ? MSG1(id, ancs, "objectForKey:", id, rt) : 0;
	struct mak4_popup_anchor anc;
	if (e && !mak4_empty_rect(sl) && isfinite(DT(e)->pedge)) {
		anc = entry_anchor(e);
		if (!anc.top) {
			if (anc.edge > CGRectGetMaxY(sl))
				sl.size.height = anc.edge - sl.origin.y;
		} else if (anc.edge < CGRectGetMinY(sl)) {
			sl.size.height += CGRectGetMinY(sl) - anc.edge;
			sl.origin.y = anc.edge;
		}
	}
	if (an && !mak4_empty_rect(sl) &&
	    !CGRectEqualToRect(mak4_frame(an), sl))
		MV2(an, "setFrame:display:", CGRect, sl, BOOL, NO);
	if (an_out)
		*an_out = an;
	return sl;
}
static void
close_pops(id skip)
{
	id ks, p;
	unsigned long i, n;
	if (!pops)
		return;
	ks = MID(MID(pops, "keyEnumerator"), "allObjects");
	for (i = 0, n = mak4_count(ks); i < n; i++)
		if ((p = mak4_at(ks, i)) != skip)
			MV1(p, "performClose:", id, nil);
}
static void
v_pop(id s, SEL c, CGRect r, id v, unsigned long edge)
{
	static const struct mak4_method_desc asp[] = {
		{ "isVisible", (IMP)v_yes, NULL },
		{ "canBecomeKeyWindow", (IMP)v_no, NULL },
		{ "dealloc", (IMP)v_agone, NULL },
	};
	id rt, an = 0, e = 0, tok, pvc, pv, pw;
	struct entry *d;
	CGRect sl, wf;
	struct mak4_popup_anchor anc;
	struct PopupMargin zm = { 0, 0, 0, 0 };
	CGPoint pt;
	int bot;
	mak4_status_compact_cancel();
	if (!(e = v_ent(v)))
		goto orig;
	d = DT(e), rt = d->root, sl = dslot(e);
	if (mak4_empty_rect(sl))
		return;
	if (mak4_popup_session_active(&st_sess))
		mak4_popup_session_cancel(&st_sess, 1);
	close_pops(s), close_mods();
	sl = vslot(rt, sl, &an);
	if (!an) {
		if (!mk_cls(&a_cls, "NSWindow", "MAK4StatusAnchor", 0, asp,
		            LEN(asp), NULL) ||
		    !(an = MID((id)a_cls, "alloc")))
			return;
		a_live++;
		if (!(an = MSG4(id, an,
		                "initWithContentRect:styleMask:backing:defer:",
		                CGRect, sl, unsigned long, 0UL, unsigned long,
		                2UL, BOOL, YES)))
			return;
		MV1(an, "setReleasedWhenClosed:", BOOL, NO),
			mak4_set(ancs, rt, an), CFRelease(an);
	}
	MV1(an, "setLevel:", long, (long)(kCGStatusWindowLevel + 2));
	if (d->rast && !mak4_assoc(s, (&pkkey))) {
		mak4_setassoc(s, (&pankey), mak4_boolean(MB(s, "animates"))),
			MV1(s, "setAnimates:", BOOL, NO);
		d->popc++, d->open = YES, setact(e, 1);
		if (!pops)
			mak4_assign((&pops), MC("NSMapTable",
			                        "weakToWeakObjectsMapTable"));
		mak4_set(pops, s, e);
		emit_popup_state(IDV(e), 1);
		if ((tok = mak4_addobs(
			     mak4_nc(), NSPopoverDidCloseNotification, s, 0,
			     ^(id n) {
			       id en = pop_detach(MID(n, "object"));
			       struct entry *ed;
			       if (!en || !mak4_has(ents, en))
				       return;
			       ed = DT(en), ed->popc -= !!ed->popc,
			       ed->open = ed->popc > 0;
			       if (inst && !ed->open)
				       ed->hov = ed->svis &&
				                 CGRectContainsPoint(
							 ed->pslot,
							 MSG(CGPoint,
							     CLS("NSEvent"),
							     "mouseLocation")),
				       setact(en, ed->hov);
			     })))
			mak4_setassoc(s, (&pkkey), tok), ++nobs;
	}
	r = MSG2(CGRect, v, "convertRect:toView:", CGRect, r, id, rt);
	r.origin.y = 0, r.size.height = sl.size.height;
	v = MID(an, "contentView");
orig:
	bot = e ? !entry_anchor(e).top : ploc == MAK4_PANEL_LOCATION_BOTTOM;
	if (bot && edge == 1)
		edge = 3;
	((void (*)(id, SEL, CGRect, id, unsigned long))sths[SH_POP].original)(
		s, c, r, v, edge);
	if (e && (pvc = MID(s, "contentViewController")) &&
	    (pv = MID(pvc, "view")) && (pw = MID(pv, "window")) && pw != an &&
	    !mak4_empty_rect((wf = mak4_frame(pw)))) {
		anc = entry_anchor(e),
		pt = mak4_popup_place(&anc, wf.size, zm);
		if (isfinite(pt.x) && isfinite(pt.y))
			MV1(pw, FTL, CGPoint, pt);
	}
}
static BOOL
v_mpop(id s, SEL c, id it, CGPoint pt, id v)
{
	id e;
	if (inst && v && !MID(v, "window") && (e = v_ent(v)) && DT(e)->svis &&
	    present(e, s))
		return YES;
	return ((BOOL (*)(id, SEL, id, CGPoint, id))sths[SH_MPOP].original)(
		s, c, it, pt, v);
}
static id
vstr(id rt, const char *nm)
{
	SEL s = sel_registerName(nm);
	id v = mak4_responds(rt, nm) ? ((id (*)(id, SEL))objc_msgSend)(rt, s) :
	                               mak4_assoc(rt, s);
	return mak4_kind(v, "NSString") ? v : 0;
}
static void
setact(id e, int act)
{
	struct entry *d = DT(e);
	int on = act != 0;
	if (d->rast &&
	    (d->btn || !flag_or(mak4_obj_getter(mak4_ar(objc_loadWeakRetained(
							(id *)&DT(e)->item)),
	                                        "view"),
	                        "mak4OwnTrayView", 0)) &&
	    d->hl != on)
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
	if (mak4_responds(d->root, "mak4PanelDraws:"))
		MV1(d->root, "mak4PanelDraws:", BOOL, dr);
	if (!dr)
		d->dirty = YES, schedlay();
}
static int
inband(CGPoint pt)
{
	id ls = mak4_screens();
	unsigned long i, n;
	double bh =
		pht > 0.0 ?
			pht :
			(st_cur_e && !mak4_empty_rect(DT(st_cur_e)->pslot) ?
			         DT(st_cur_e)->pslot.size.height :
			         (cfg ? (double)mak4_surface_config(cfg)
			                          .thickness :
			                0.0));
	int bot = st_cur_e && !mak4_empty_rect(DT(st_cur_e)->pslot) ?
	                  !entry_anchor(st_cur_e).top :
	                  ploc == MAK4_PANEL_LOCATION_BOTTOM;
	for (i = 0, n = mak4_count(ls); i < n; i++) {
		id scr = mak4_at(ls, i);
		CGRect f = mak4_frame(scr);
		if (CGRectContainsPoint(f, pt)) {
			int flt = pflt && !mak4_native_fullscreen(
						  mak4_screen_display(scr));
			double b = bh +
			           (flt ? 2 * MAK4_PANEL_FLOATING_GAP : 0) + 1;
			return bot ? pt.y <= CGRectGetMinY(f) + b :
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
	return MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
}
static void
dgl_cleanup(int *en)
{
	if (*en)
		dispatch_group_leave(mak4_calls());
}
static void
st_sess_present(const void *target, void *ctx)
{
	const struct st_pop_target *t = target;
	struct mak4_popup_anchor anc;
	if ((void)ctx, t && t->entry && t->menu && mak4_has(ents, t->entry) &&
	                       DT(t->entry)->rast)
		anc = entry_anchor(t->entry),
		mak4_popup_menu_present_anchored(t->menu, &anc);
}
static id
st_sess_menu(const void *target, void *ctx)
{
	return (void)ctx,
	       target ? ((const struct st_pop_target *)target)->menu : 0;
}
static int
st_sess_owns(id m, void *ctx)
{
	for ((void)ctx; m && st_cur_m; m = MID(m, "supermenu"))
		if (m == st_cur_m)
			return 1;
	return 0;
}
static unsigned long
input_btn(unsigned long t, long b)
{
	return t == LD || t == LU || t == LGR ? 0UL :
	       t == RD || t == RU || t == RGR ? 1UL :
	       b > 0                          ? (unsigned long)b :
	                                        0UL;
}
static unsigned long
btn_ev_type(unsigned long btn, int up)
{
	return btn == 0UL ? (up ? LU : LD) :
	       btn == 1UL ? (up ? RU : RD) :
	                    (up ? OU : OD);
}
static void
clear_st_replay(void)
{
	mak4_assign((&st_replay.entry), 0),
		memset(&st_replay, 0, sizeof(st_replay));
}
static void
clear_st_replayed(void)
{
	objc_storeWeak(&st_replayed.entry, 0);
	memset(&st_replayed, 0, sizeof(st_replayed));
}
static void
replay_unwind(int *ok)
{
	if (!*ok)
		clear_st_replay();
}
static void
capture_st_replay(id e, CGPoint pt, unsigned long btn, unsigned long mods,
                  double ts)
{
	struct entry *d;
	clear_st_replay();
	if (!e || !((d = DT(e))->scene ||
	            (d->rast && (!d->btn || MB(d->btn, "isEnabled")))))
		return;
	mak4_assign((&st_replay.entry), e);
	st_replay = (struct st_pop_replay){ st_replay.entry, pt, btn, mods, ts,
	                                    mak4_uptime(),   1 };
}
static int
st_replay_dup(id e, const struct mak4_status_input *in)
{
	double now;
	int dn, ht;
	if (!e || !in || !(MASK(in->type) & M_CLK) || !st_replayed.phase)
		return 0;
	now = mak4_uptime();
	if (st_replayed.at <= 0.0 || now - st_replayed.at > 2.0)
		return clear_st_replayed(), 0;
	if (mak4_ar(objc_loadWeakRetained(&st_replayed.entry)) != e)
		return 0;
	dn = (MASK(in->type) & M_DN) != 0;
	if (input_btn(in->type, in->button) != st_replayed.btn)
		return dn ? (clear_st_replayed(), 0) : 0;
	ht = in->time > 0.0 && st_replayed.ts > 0.0;
	if (dn)
		return st_replayed.phase == 1 &&
		                       (ht ? fabs(in->time - st_replayed.ts) <
		                                        0.005 :
		                             now - st_replayed.at < 0.25) ?
		               (st_replayed.phase = 2, 1) :
		               (clear_st_replayed(), 0);
	return (ht ? in->time >= st_replayed.ts - 0.005 &&
	                        in->time <= st_replayed.ts + 0.5 :
	             now - st_replayed.at < 0.5) ?
	               (clear_st_replayed(), 1) :
	               0;
}
static void
dispatch_st_replay(void)
{
	struct st_pop_replay r;
	unsigned long ig;
	if (!st_replay.pending)
		return;
	r = st_replay, memset(&st_replay, 0, sizeof(st_replay)), ig = gen,
	dispatch_group_enter(mak4_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
	  id e = r.entry;
	  struct entry *d;
	  double now = mak4_uptime();
	  int handled = e && mak4_ar(objc_loadWeakRetained(&st_in_e)) == e &&
		        st_in_btn == r.btn && st_in_at >= r.captured_at &&
		        (r.ts <= 0.0 || st_in_ts <= 0.0 ||
		         fabs(st_in_ts - r.ts) < 0.005);
	  if (!handled && inst && ig == gen &&
	      !mak4_popup_session_active(&st_sess) && e && mak4_has(ents, e) &&
	      (d = DT(e))->svis && r.captured_at > 0.0 &&
	      now - r.captured_at < 1.0) {
		  objc_storeWeak(&st_replayed.entry, e);
		  st_replayed.btn = r.btn, st_replayed.ts = r.ts,
		  st_replayed.at = now, st_replayed.phase = 1;
		  if (d->scene) {
			  prsc(e, r.btn == 1UL);
		  } else if (d->rast) {
			  struct mak4_status_input in = {
				  .identity = IDV(e),
				  .type = btn_ev_type(r.btn, 0),
				  .point = CGPointMake(
					  r.pt.x - d->pslot.origin.x,
					  r.pt.y - d->pslot.origin.y),
				  .time = now,
				  .clicks = 1,
				  .button = (long)r.btn,
				  .flags = r.mods,
				  .hasflags = 1,
			  };
			  deliv(e, in);
			  if (inst && ig == gen &&
			      !mak4_popup_session_active(&st_sess) &&
			      mak4_popup_session_closed_at(&st_sess) < now &&
			      mak4_has(ents, e) && (d = DT(e))->svis &&
			      !d->open)
				  in.type = btn_ev_type(r.btn, 1),
				  in.time = mak4_uptime(), deliv(e, in);
		  }
	  }
	  mak4_rel(e), dispatch_group_leave(mak4_calls());
	});
}
static int
st_sess_hit(CGPoint pt, int down, unsigned long btn, double ts, void *next_out,
            void *ctx)
{
	unsigned long i, n, mods;
	double opened;
	(void)ctx;
	if (down <= 0)
		return MAK4_POPUP_HIT_PASS;
	opened = mak4_popup_session_opened_at(&st_sess);
	if (ts > 0.0 && ts < opened && opened - ts < 2.0)
		return MAK4_POPUP_HIT_CONSUME;
	mods = MSG(unsigned long, CLS("NSEvent"), "modifierFlags");
	for (i = 0, n = mak4_count(ents); i < n; i++) {
		id oe = mak4_at(ents, i), om;
		struct entry *od = DT(oe);
		if (!od->svis || !CGRectContainsPoint(od->pslot, pt))
			continue;
		if (oe == st_cur_e)
			return clear_st_replay(), MAK4_POPUP_HIT_CANCEL;
		if ((btn == 0UL || btn == 1UL) && od->rast &&
		    (!od->btn || MB(od->btn, "isEnabled")) &&
		    (om = MID(mak4_ar(objc_loadWeakRetained(
				      (id *)&DT(oe)->item)),
		              "menu"))) {
			struct st_pop_target *nx = next_out;
			clear_st_replay(), mak4_assign((&st_pend_e), oe),
				mak4_assign((&st_pend_m), om);
			*nx = (struct st_pop_target){ oe, om };
			return MAK4_POPUP_HIT_SWITCH;
		}
		capture_st_replay(oe, pt, btn, mods, ts);
		return MAK4_POPUP_HIT_CANCEL;
	}
	clear_st_replay();
	return inband(pt) ? MAK4_POPUP_HIT_CANCEL_REPOST : MAK4_POPUP_HIT_PASS;
}
static void
st_sess_state(int open, const void *target, void *ctx)
{
	const struct st_pop_target *t = target;
	id e = t ? t->entry : 0;
	uint64_t idv = e ? IDV(e) : 0;
	struct entry *d;
	(void)ctx;
	if (open) {
		mak4_assign((&st_cur_e), e),
			mak4_assign((&st_cur_m), (t ? t->menu : 0)),
			mak4_assign((&st_pend_e), 0),
			mak4_assign((&st_pend_m), 0);
		if (e && mak4_has(ents, e))
			DT(e)->open = YES, setact(e, 1),
			emit_popup_state(idv, 1);
		return;
	}
	if (e)
		objc_storeWeak(&st_closed_e, e);
	if (e && mak4_has(ents, e))
		d = DT(e), d->open = d->popc > 0,
		d->hov = d->svis &&
		         CGRectContainsPoint(d->pslot,
		                             MSG(CGPoint, CLS("NSEvent"),
		                                 "mouseLocation")),
		setact(e, d->open || d->hov);
	mak4_assign((&st_cur_e), 0), mak4_assign((&st_cur_m), 0);
	if (!mak4_popup_session_active(&st_sess)) {
		mak4_assign((&st_pend_e), 0), mak4_assign((&st_pend_m), 0);
		if (e)
			emit_popup_state(idv, 0);
	}
}
static void
st_sess_repost(CGPoint pt, unsigned long btn, unsigned long mods, double ts,
               void *ctx)
{
	id bd, msg;
	(void)ctx;
	if (!inst)
		return;
	bd = mak4_dict();
	mak4_put(bd, "pid", mak4_integer(getpid())),
		mak4_put(bd, "kind", STR("click")),
		mak4_put(bd, "from", STR("tray")),
		mak4_put(bd, "x", mak4_number(pt.x)),
		mak4_put(bd, "y", mak4_number(pt.y)),
		mak4_put(bd, "btn", mak4_u64(btn)),
		mak4_put(bd, "mods", mak4_u64(mods)),
		mak4_put(bd, "ts", mak4_number(ts));
	if ((msg = mak4_remote_encode(bd)))
		send_popup_msg(msg, 0, 1);
}
static const struct mak4_popup_session_ops st_sess_ops = {
	st_sess_present, st_sess_menu, st_sess_hit,   NULL,
	st_sess_state,   st_sess_owns, st_sess_repost
};
static int
present_at(id e, id pop, double ts)
{
	struct entry *d = DT(e);
	id m = pop ? pop :
	             MID(mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item)),
	                 "menu");
	struct st_pop_target tgt;
	double t0;
	if (!m || !d->rast)
		return 0;
	if (mak4_popup_session_active(&st_sess)) {
		t0 = mak4_popup_session_opened_at(&st_sess);
		if (ts > 0.0 && ts < t0 && t0 - ts < 2.0)
			return 1;
		clear_st_replay();
		if (st_cur_e == e && st_cur_m == m &&
		    !mak4_popup_session_has_pending(&st_sess)) {
			mak4_popup_session_cancel(&st_sess, 1);
			return 1;
		}
		mak4_assign((&st_pend_e), e);
		mak4_assign((&st_pend_m), m);
		tgt = (struct st_pop_target){ e, m };
		mak4_popup_session_open(&st_sess, &tgt);
		return 1;
	}
	t0 = mak4_popup_session_closed_at(&st_sess);
	if (ts > 0.0 && ts <= t0 && t0 - ts < 2.0 &&
	    mak4_ar(objc_loadWeakRetained(&st_closed_e)) == e)
		return 1;
	clear_st_replay();
	close_pops(0);
	close_mods();
	mak4_status_compact_cancel();
	if (!st_sess.ops)
		mak4_popup_session_init(&st_sess, &st_sess_ops, sizeof(tgt),
		                        NULL);
	{
		id he __attribute__((cleanup(mak4_releasing))) =
			(id)CFRetain(e);
		id hm __attribute__((cleanup(mak4_releasing))) =
			(id)CFRetain(m);
		int dg __attribute__((cleanup(dgl_cleanup))) = 1;
		int ok __attribute__((cleanup(replay_unwind))) = 0;
		(void)he, (void)hm, (void)dg,
			dispatch_group_enter(mak4_calls());
		tgt = (struct st_pop_target){ e, m };
		mak4_popup_session_open(&st_sess, &tgt);
		ok = 1;
	}
	dispatch_st_replay();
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
	DT(e)->open = on || DT(e)->popc > 0;
	setact(e, DT(e)->open || DT(e)->hov);
	return NO;
}
static void
pact(id s, SEL c, id a)
{
	id e = eby(EB_BTN, s, 0);
	if (!e || !present(e, 0))
		((void (*)(id, SEL, id))class_getMethodImplementation(
			pbase(s), c))(s, c, a);
}
static Class
pcls(id s, SEL c)
{
	(void)c;
	return pbase(s);
}
static void
phl(id s, SEL c, BOOL on)
{
	on = sopen(eby(EB_BTN, s, 0), on);
	((void (*)(id, SEL, BOOL))class_getMethodImplementation(pbase(s), c))(
		s, c, on);
}
static void
pchl(id s, SEL c, BOOL on, CGRect f, id v)
{
	on = sopen(eby(EB_BTN, v, 0), on);
	((void (*)(id, SEL, BOOL, CGRect, id))class_getMethodImplementation(
		pbase(s), c))(s, c, on, f, v);
}
#define PSEND(f, mode)                                                        \
        static long f(id s, SEL c, unsigned long long m)                      \
        {                                                                     \
                id e = eby((mode), s, 0);                                     \
                long r = ((sa_fn)class_getMethodImplementation(pbase(s), c))( \
                        s, c, m);                                             \
                return e ? (DT(e)->amask = m, DT(e)->has_amask = 1, r) : r;   \
        }
PSEND(psendact, EB_BTN)
PSEND(pcsendact, EB_CELL)
static Class
mkproxy(Class t, int cell)
{
	static const struct mak4_method_desc bsp[] = {
		{ "mouseDown:", (IMP)pact, "v24@0:8@16" },
		{ "rightMouseDown:", (IMP)pact, "v24@0:8@16" },
		{ "performClick:", (IMP)pact, "v24@0:8@16" },
		{ "class", (IMP)pcls, "#16@0:8" },
		{ "highlight:", (IMP)phl, "v20@0:8B16" },
		{ "setHighlighted:", (IMP)phl, "v20@0:8B16" },
		{ "sendActionOn:", (IMP)psendact, NULL },
	};
	static const struct mak4_method_desc csp[] = {
		{ "highlight:withFrame:inView:", (IMP)pchl, NULL },
		{ "class", (IMP)pcls, "#16@0:8" },
		{ "sendActionOn:", (IMP)pcsendact, NULL },
	};
	char nm[256];
	Class p;
	if (cell &&
	    !class_getInstanceMethod(
		    t, sel_registerName("highlight:withFrame:inView:")))
		return Nil;
	snprintf(nm, sizeof(nm), "%s_%s", STATUS_CLASS_NAME, class_getName(t));
	p = mak4_define_class(class_getName(t), nm, 0, cell ? csp : bsp,
	                      cell ? LEN(csp) : LEN(bsp), NULL);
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
	Class rc = objc_getClass("NSStatusBarContentView"),
	      bc = objc_getClass("NSStatusBarButton");
	id rt = MID(w, "contentView"), wr, cd, it;
	if (!rc || !bc || !rt || object_getClass(rt) != rc ||
	    mak4_count(MID(rt, "subviews")) != 1)
		return 0;
	wr = MID(MID(rt, "subviews"), "firstObject");
	if (object_getClass(wr) != objc_getClass("NSView") ||
	    mak4_count(MID(wr, "subviews")) != 1)
		return 0;
	cd = MID(MID(wr, "subviews"), "firstObject");
	if (rep && IS(cd, bc) && mak4_has(prxs, (id)object_getClass(cd)))
		object_setClass(cd, class_getSuperclass(object_getClass(cd)));
	if (!IS(cd, bc) || object_getClass(cd) != MSG(Class, cd, "class"))
		return 0;
	it = mak4_obj_getter(cd, "_statusItem");
	if (!mak4_kind(it, "NSStatusItem"))
		it = mak4_obj_getter(w, "statusItem");
	return mak4_kind(it, "NSStatusItem") && MID(it, "button") == cd &&
	                       !MID(it, "view") ?
	               (*btn = cd, it) :
	               0;
}
static id
custitem(id w)
{
	Class rc = objc_getClass("NSStatusBarContentView");
	id rt = MID(w, "contentView"), it = mak4_obj_getter(w, "statusItem"),
	   c;
	if (!mak4_kind(it, "NSStatusItem") || !rc ||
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
static void
expopen(id e, BOOL open)
{
	struct entry *d = e ? DT(e) : NULL;
	if (d && d->ap && EQ(d->ap, "controlcenter") && d->open != open)
		d->open = open, schedlay();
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
	id e = w && mods ? MSG1(id, mods, "objectForKey:", id, w) : nil;
	if (!e)
		e = pget();
	return e && DT(e)->svis ? CGRectGetMidY(DT(e)->pslot) <
	                                  CGRectGetMidY(mak4_frame(sscr(e))) :
	                          ploc == MAK4_PANEL_LOCATION_BOTTOM;
}
static void
mod_sync_top_pad(id w, int force_restore)
{
	struct mod_top_pad *st = POD(w, &tpkey, struct mod_top_pad, 0);
	void *owner = NULL, *pc, *mod;
	double *topp, target;
	int is_bento, dirty = 0;
	if (force_restore && !st)
		return;
	if (!cc_pad.ok || !w ||
	    !(owner = cc_pad.weak_load((char *)w + cc_pad.win_owner)) ||
	    !ALGN(owner) ||
	    !is_sub(object_getClass((id)owner), cc_pad.mc_cls) ||
	    malloc_size(owner) < (size_t)cc_pad.mc_pc + sizeof(void *) ||
	    malloc_size(owner) < (size_t)cc_pad.mc_mod + sizeof(void *) ||
	    !(pc = *(void **)((char *)owner + cc_pad.mc_pc)) || !ALGN(pc) ||
	    !is_sub(object_getClass((id)pc), cc_pad.mpc_cls) ||
	    malloc_size(pc) < (size_t)cc_pad.mpc_insets + 32) {
		if (force_restore)
			mak4_setassoc(w, (&tpkey), nil);
		goto out;
	}
	mod = *(void **)((char *)owner + cc_pad.mc_mod);
	topp = (double *)((char *)pc + cc_pad.mpc_insets);
	is_bento =
		ALGN(mod) && is_sub(object_getClass((id)mod), cc_pad.bb_cls);
	if (!force_restore && inst && mod_is_bottom(w)) {
		target = popup_top_pad_target(is_bento, *topp);
		if (!st || !st->active || fabs(*topp - target) > 0.5) {
			if ((st = POD(w, &tpkey, struct mod_top_pad, 1)))
				*st = (struct mod_top_pad){ *topp,
				                            target - *topp,
				                            1 };
			*topp = target, dirty = 1;
		}
	} else if ((st && st->active) || force_restore) {
		if (st && st->active && fabs(*topp - st->orig_top) > 0.5)
			*topp = st->orig_top, dirty = 1;
		mak4_setassoc(w, (&tpkey), nil);
	}
	if (dirty)
		MV1(MID(w, "contentView"), "setNeedsLayout:", BOOL, YES);
out:
	if (owner)
		cc_pad.swift_rel(owner);
}
static void
bd_apply(id s, const CGRect *nb, const CGPoint *np, int lay)
{
	struct bd_state *st = POD(s, &bdkey, struct bd_state, 0);
	int flips = 0, y_up, do_ext = 0;
	id p, r = s, ks, w, cv, sv;
	unsigned long i, n;
	double ext;
	CGRect bnd, eb;
	CGPoint pos, ep;
	IMP bimp, pimp;
	if (!st && (!inst || (ploc != MAK4_PANEL_LOCATION_BOTTOM &&
	                      (!mods || !mak4_count(mods))))) {
		if (!lay) {
			bd_in++;
			if (nb && (bimp = mak4_addhook_next(
					   (&bdhk[BH_BND]),
					   sel_registerName("setBounds:"))))
				((void (*)(id, SEL, CGRect))bimp)(
					s, sel_registerName("setBounds:"),
					*nb);
			if (np && (pimp = mak4_addhook_next(
					   (&bdhk[BH_POS]),
					   sel_registerName("setPosition:"))))
				((void (*)(id, SEL, CGPoint))pimp)(
					s, sel_registerName("setPosition:"),
					*np);
			bd_in--;
		}
		return;
	}
	for (p = MID(s, "superlayer"); p; p = MID(p, "superlayer"))
		flips += !!MB(p, "isGeometryFlipped"), r = p;
	y_up = !(flips & 1);
	if (inst) {
		do_ext = ploc == MAK4_PANEL_LOCATION_BOTTOM;
		if (mods && mak4_count(mods))
			for (ks = MID(MID(mods, "keyEnumerator"),
			              "allObjects"),
			    i = 0, n = mak4_count(ks);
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
	if (lay && ((!st && ext == 0.0) ||
	            (st && fabs(ext - st->applied_ext) <= 0.5 &&
	             y_up == st->applied_up)))
		return;
	if (!st && !(st = POD(s, &bdkey, struct bd_state, 1)))
		return;
	if (nb)
		st->raw_bounds = *nb, st->has_bounds = 1;
	if (np)
		st->raw_pos = *np, st->has_pos = 1;
	bnd = st->has_bounds ? st->raw_bounds : mak4_bounds(s);
	pos = st->has_pos ? st->raw_pos : MSG(CGPoint, s, "position");
	if (lay)
		st->raw_bounds = bnd, st->raw_pos = pos,
		st->has_bounds = st->has_pos = 1;
	if (bds)
		mak4_add(bds, s);
	popup_backdrop_extend(bnd, pos, MSG(CGPoint, s, "anchorPoint"), ext,
	                      y_up, &eb, &ep);
	st->applied_ext = ext, st->applied_up = y_up;
	if (lay)
		mak4_tx_begin();
	bd_in++;
	if ((nb || lay) &&
	    (bimp = mak4_addhook_next((&bdhk[BH_BND]),
	                              sel_registerName("setBounds:"))))
		((void (*)(id, SEL, CGRect))bimp)(
			s, sel_registerName("setBounds:"), eb);
	if ((np || lay || (nb && st->has_pos)) &&
	    (pimp = mak4_addhook_next((&bdhk[BH_POS]),
	                              sel_registerName("setPosition:"))))
		((void (*)(id, SEL, CGPoint))pimp)(
			s, sel_registerName("setPosition:"), ep);
	bd_in--;
	if (lay)
		mak4_tx_commit();
}
static void
bd_setbounds(id s, SEL c, CGRect b)
{
	bd_in || MID(s, "modelLayer") != s ?
		((void (*)(id, SEL, CGRect))mak4_addhook_next((&bdhk[BH_BND]),
		                                              c))(s, c, b) :
		bd_apply(s, &b, NULL, 0);
}
static void
bd_setpos(id s, SEL c, CGPoint p)
{
	bd_in || MID(s, "modelLayer") != s ?
		((void (*)(id, SEL, CGPoint))mak4_addhook_next((&bdhk[BH_POS]),
		                                               c))(s, c, p) :
		bd_apply(s, NULL, &p, 0);
}
static void
bd_layout(id s, SEL c)
{
	if (!bd_in && MID(s, "modelLayer") == s)
		bd_apply(s, NULL, NULL, 1);
	((void (*)(id, SEL))mak4_addhook_next((&bdhk[BH_LAY]), c))(s, c);
}
static void
mod_clear_watch(id w)
{
	id a = w ? mak4_assoc(w, (&wkey)) : nil;
	unsigned long i, n;
	if (!a)
		return;
	for (i = 1, n = mak4_count(a); i < n; i++)
		RM_OBS(mak4_nc(), mak4_at(a, i));
	mak4_setassoc(w, (&wkey), nil);
}
static void
mod_repin(id win)
{
	if (inst && win && !mod_in && MB(win, "isVisible") &&
	    MSG1(id, mods, "objectForKey:", id, win))
		MV1(win, FTL, CGPoint,
		    CGPointMake(CGRectGetMinX(mak4_frame(win)),
		                CGRectGetMaxY(mak4_frame(win))));
}
static void
mod_watch_content(id w, int settled)
{
	id rt, ss, v, c_in = nil, c_any = nil, c, prev, a, tok, wtok = nil;
	CGRect b, f;
	CGFloat area, b_in = 0, b_any = 0;
	unsigned long i, n;
	unsigned long long tag;
	__block CGRect last;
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
	if ((prev = mak4_assoc(w, (&wkey))) && mak4_count(prev) >= 1 &&
	    mak4_u64v(mak4_at(prev, 0)) == tag)
		return;
	last = mak4_frame(c), mod_clear_watch(w),
	MV1(c, "setPostsFrameChangedNotifications:", BOOL, YES);
	tok = mak4_addobs(mak4_nc(), NSViewFrameDidChangeNotification, c, 0,
	                  ^(id note) {
			    id vw = MID(note, "object"),
			       win = vw ? MID(vw, "window") : nil;
			    CGRect frame = vw ? mak4_frame(vw) : CGRectZero;
			    if (!win || (!mak4_assoc(win, (&phkey)) &&
			                 CGRectEqualToRect(frame, last)))
				    return;
			    last = frame, mod_repin(win);
			  });
	if (!settled)
		wtok = mak4_addobs(mak4_nc(), NSWindowDidResizeNotification, w,
		                   0, ^(id note) {
				     mod_repin(MID(note, "object"));
				   });
	if (tok || wtok)
		a = mak4_arr(), mak4_add(a, mak4_u64(tag)),
		tok ? (mak4_add(a, tok), ++nobs) : 0,
		wtok ? (mak4_add(a, wtok), ++nobs) : 0,
		mak4_setassoc(w, (&wkey), a);
}
static void
mod_unhold_alpha(id w)
{
	id ah = w ? mak4_assoc(w, (&phkey)) : nil;
	double a;
	if (w)
		mak4_setassoc(w, (&rkey), nil);
	if (ah)
		a = mak4_double(ah),
		MV1(w, "setAlphaValue:", double, a > 0 ? a : 1),
		mak4_setassoc(w, (&phkey), nil);
}
static void
mod_cancel_hold_tmr(id w)
{
	int i;
	for (i = 0; i < 4; i++) {
		id cur;
		dispatch_source_t t;
		if (!ph_tmrs[i].tmr)
			continue;
		cur = mak4_weak_load(ph_tmrs[i].wk);
		if (!w || !cur || cur == w) {
			t = ph_tmrs[i].tmr;
			ph_tmrs[i].tmr = NULL, ph_tmrs[i].wk = NULL;
			dispatch_source_cancel(t), dispatch_release(t);
			if (!w && cur)
				mod_unhold_alpha(cur);
		}
		mak4_rel(cur);
	}
}
static void
mod_clear_hold(id w)
{
	mod_cancel_hold_tmr(w), mod_unhold_alpha(w);
}
static void
mod_reset(id w)
{
	mod_sync_top_pad(w, 1), mod_clear_hold(w), mod_clear_watch(w);
	mak4_setassoc(w, (&pmkey), nil), mak4_setassoc(w, (&popkey), nil);
}
static void
mod_sw_close_win(id w, int do_ord, int compact)
{
	id me;
	IMP nx;
	if (!w)
		return;
	me = mods ? MSG1(id, mods, "objectForKey:", id, w) : nil,
	mod_pop_close(w, compact);
	if (do_ord && MB(w, "isVisible"))
		modhk[MH_ORD].hooked &&
				(nx = mak4_addhook_next(
					 (&modhk[MH_ORD]),
					 sel_registerName(
						 "orderWindow:relativeTo:"))) ?
			((void (*)(id, SEL, long, long))nx)(
				w, sel_registerName("orderWindow:relativeTo:"),
				0, 0) :
			MV1(w, "orderOut:", id, nil);
	if (mods)
		mak4_del(mods, w);
	expopen(me, NO), mod_reset(w);
	if (do_ord && compact && inst)
		mak4_status_compact_memory(1);
}
static void
mod_sw_flush(id skip_win)
{
	id hw = mak4_weak_load(mod_sw_wk);
	id sw = skip_win ? (id)CFRetain(skip_win) :
	                   mak4_weak_load(mod_sw_skip_wk);
	dispatch_source_t t = mod_sw_tmr;
	mod_hold = 0;
	if (t)
		mod_sw_tmr = NULL, dispatch_source_cancel(t),
		dispatch_release(t);
	mak4_weak_release(mod_sw_wk), mod_sw_wk = NULL;
	mak4_weak_release(mod_sw_skip_wk), mod_sw_skip_wk = NULL;
	if (hw) {
		if (hw != sw)
			mod_sw_close_win(hw, 1, sw == nil);
		CFRelease(hw);
	}
	mak4_rel(sw);
}
static void
mod_sw_flush_after_commit(id skip_win)
{
	id hw = mak4_weak_load(mod_sw_wk);
	if (!hw || hw == skip_win || !mod_sw_tmr) {
		mak4_rel(hw);
		mod_sw_flush(skip_win);
		return;
	}
	mak4_rel(hw);
	mod_hold = 0;
	mak4_weak_release(mod_sw_skip_wk);
	mod_sw_skip_wk = skip_win ? mak4_weak_new(skip_win) : NULL;
	/* Wait one vsync so CARenderServer presents the newly flushed popup
	 * before SLSOrderWindow(0) removes the previous popup window. */
	dispatch_source_set_timer(
		mod_sw_tmr,
		dispatch_time(DISPATCH_TIME_NOW, 16LL * NSEC_PER_MSEC),
		DISPATCH_TIME_FOREVER, 2LL * NSEC_PER_MSEC);
}
static void
close_mods(void)
{
	id ks = mods ? MID(MID(mods, "keyEnumerator"), "allObjects") : nil, w;
	unsigned long i, n;
	mod_sw_flush(nil);
	for (i = 0, n = mak4_count(ks); i < n; i++)
		if (MB((w = mak4_at(ks, i)), "isVisible"))
			MV1(w, "orderOut:", id, nil);
}
static int
mod_sw_arm(id e)
{
	id ks, w, me, hw;
	unsigned long i, n;
	int vis_other = 0;
	dispatch_source_t t;
	if (!inst || !mods || !e)
		return 0;
	hw = mak4_weak_load(mod_sw_wk);
	if (hw && MSG1(id, mods, "objectForKey:", id, hw) == e)
		return CFRelease(hw), mod_sw_flush(nil), 0;
	mak4_rel(hw);
	for (ks = MID(MID(mods, "keyEnumerator"), "allObjects"), i = 0,
	    n = mak4_count(ks);
	     i < n && !vis_other; i++)
		w = mak4_at(ks, i),
		me = MSG1(id, mods, "objectForKey:", id, w),
		vis_other = MB(w, "isVisible") && !mak4_assoc(w, (&phkey)) &&
		            me && me != e;
	if (!vis_other)
		return 0;
	mod_hold = 1;
	if (!mod_sw_tmr &&
	    (t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                                dispatch_get_main_queue()))) {
		dispatch_group_enter(mak4_calls());
		dispatch_source_set_cancel_handler(t, ^{
		  dispatch_group_leave(mak4_calls());
		});
		dispatch_source_set_event_handler(t, ^{
		  mod_sw_flush(nil);
		});
		mod_sw_tmr = t, dispatch_resume(t);
	}
	if (mod_sw_tmr)
		dispatch_source_set_timer(mod_sw_tmr,
		                          dispatch_time(DISPATCH_TIME_NOW,
		                                        150LL * NSEC_PER_MSEC),
		                          DISPATCH_TIME_FOREVER,
		                          15LL * NSEC_PER_MSEC);
	return 1;
}
static void
mod_finish_hold(id s)
{
	mod_clear_hold(s);
	MV(s, "displayIfNeeded");
	mak4_tx_commit(), MV(CLS("CATransaction"), "flush");
	if (mod_hold)
		mod_sw_flush_after_commit(s);
}
static void
mod_arm_hold_tmr(id w)
{
	int i, slot = -1;
	struct mak4_weak *wk;
	dispatch_source_t t;
	if (!w)
		return;
	mod_cancel_hold_tmr(w);
	for (i = 0; i < 4 && slot < 0; i++)
		if (!ph_tmrs[i].tmr)
			slot = i;
	if (slot < 0 || !(wk = mak4_weak_new(w)))
		return;
	if (!(t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                                 dispatch_get_main_queue())))
		return mak4_weak_release(wk);
	dispatch_group_enter(mak4_calls());
	dispatch_source_set_cancel_handler(t, ^{
	  mak4_weak_release(wk), dispatch_group_leave(mak4_calls());
	});
	dispatch_source_set_event_handler(t, ^{
	  id lt = mak4_weak_load(wk);
	  int j;
	  for (j = 0; j < 4; j++)
		  if (ph_tmrs[j].wk == wk) {
			  dispatch_source_t s = ph_tmrs[j].tmr;
			  ph_tmrs[j].tmr = NULL, ph_tmrs[j].wk = NULL;
			  dispatch_source_cancel(s), dispatch_release(s);
			  break;
		  }
	  if (lt) {
		  if (mak4_assoc(lt, (&phkey)))
			  mak4_tx_begin(),
				  inst ? MV1(lt, FTL, CGPoint,
				             CGPointMake(
						     CGRectGetMinX(
							     mak4_frame(lt)),
						     CGRectGetMaxY(mak4_frame(
							     lt)))) :
					 (void)0,
				  mod_finish_hold(lt);
		  CFRelease(lt);
	  }
	});
	ph_tmrs[slot].wk = wk, ph_tmrs[slot].tmr = t;
	dispatch_source_set_timer(
		t, dispatch_time(DISPATCH_TIME_NOW, 50LL * NSEC_PER_MSEC),
		DISPATCH_TIME_FOREVER, 5LL * NSEC_PER_MSEC);
	dispatch_resume(t);
}
static void
mod_sched_retry(id w)
{
	struct mod_retry *r;
	id lt;
	if (!inst || !w || !mak4_assoc(w, (&phkey)) ||
	    !(r = POD(w, &rkey, struct mod_retry, 1)) || r->armed ||
	    r->tries >= 4)
		return;
	r->tries++, r->armed = 1, lt = (id)CFRetain(w),
		    dispatch_group_enter(mak4_calls());
	dispatch_async(dispatch_get_main_queue(), ^{
	  struct mod_retry *rr = POD(lt, &rkey, struct mod_retry, 0);
	  if (rr)
		  rr->armed = 0;
	  if (inst && rr && mak4_assoc(lt, (&phkey)) && MB(lt, "isVisible"))
		  MV1(lt, FTL, CGPoint,
		      CGPointMake(CGRectGetMinX(mak4_frame(lt)),
			          CGRectGetMaxY(mak4_frame(lt))));
	  CFRelease(lt), dispatch_group_leave(mak4_calls());
	});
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
static CGPoint
bmod(id w, CGPoint pt, CGSize sz, int fr, int *setp)
{
	id pr = pget(), kn, rm, rw, e, inf;
	CGRect nat, wf;
	CGSize pre_sz, psz;
	struct mak4_popup_anchor anc;
	struct PopupMargin m, cm;
	struct mod_top_pad *tp;
	struct mod_margin *mm;
	CGFloat lo, hi;
	double etop;
	int laid, settled = 1, uns, hm, resizing;
	struct entry *d;
	pre_sz = mak4_frame(w).size;
	resizing = !CGSizeEqualToSize(sz, pre_sz);
	mod_sync_top_pad(w, 0), mod_in++;
	if (setp)
		*setp = 1;
	if (fr && pr && !DT(pr)->scene)
		mak4_set(mods, w, pr);
	kn = pr && fr ? 0 : MSG1(id, mods, "objectForKey:", id, w);
	if (pr && DT(pr)->scene && DT(pr)->svis && (!kn || kn == pr))
		kn = pr, mak4_set(mods, w, kn);
	if (kn && DT(kn)->scene) {
		if (!DT(kn)->svis)
			return mod_in--, pt;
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
	if (ELIVE(e) &&
	    ((lo = CGRectGetMinY(DT(e)->pslot) - 8,
	      hi = CGRectGetMaxY(DT(e)->pslot) + 8,
	      (pt.y >= lo && pt.y <= hi) ||
	              (sz.height > 0 && pt.y - sz.height >= lo &&
	               pt.y - sz.height <= hi)) ||
	     (fr && !DT(e)->scene && CGRectIsEmpty(nat) && DT(e)->lc))) {
		objc_storeWeak(&pentry, 0), mak4_set(mods, w, e);
		inf = mak4_dict();
		mak4_put(inf, "expander",
		         mak4_boolean(
				 mak4_eqs(MID(mak4_ar(objc_loadWeakRetained(
						      (id *)&DT(e)->item)),
				              "autosaveName"),
				          "BentoBox")));
		MSG3(void, mak4_nc(),
		     "postNotificationName:object:userInfo:", id,
		     STR("org.mak4.tray.popup-window"), id, w, id, inf);
	} else if (!ELIVE((e = kn))) {
		return mod_in--, pt;
	}
place:
	d = DT(e), anc = entry_anchor(e);
	m = mak4_popup_content(w, &laid);
	tp = POD(w, &tpkey, struct mod_top_pad, 0);
	etop = tp && tp->active ? tp->extra_top : 0.0;
	wf = mak4_frame(w), psz = resizing ? sz : wf.size;
	uns = !laid || mod_unsettled(m, wf.size, etop);
	mm = POD(w, &pmkey, struct mod_margin, 0);
	hm = mm && mm->tag == (uintptr_t)e ? (cm = mm->m, 1) :
	     d->has_mod_m && CGSizeEqualToSize(psz, d->mod_msz) ?
	                                     (cm = d->mod_m, 1) :
	                                     0;
	if (resizing) {
		settled = 0;
		if (d->has_mod_m && CGSizeEqualToSize(sz, d->mod_msz))
			m = d->mod_m;
		else if (uns && hm)
			m = cm;
	} else {
		if (uns && MB(w, "isVisible") && hm)
			return mod_in--, CGPointMake(CGRectGetMinX(wf),
			                             CGRectGetMaxY(wf));
		if (!uns) {
			if ((mm = POD(w, &pmkey, struct mod_margin, 1)))
				*mm = (struct mod_margin){ m, (uintptr_t)e };
			d->mod_m = m, d->mod_msz = wf.size, d->has_mod_m = 1;
			mak4_setassoc(w, (&rkey), nil);
		} else {
			settled = 0;
			if (hm)
				m = cm;
		}
	}
	mod_watch_content(w, settled);
	if (!settled) {
		if (setp)
			*setp = 0;
		if (mak4_assoc(w, (&phkey)))
			mod_sched_retry(w);
	}
	return mod_in--, mak4_popup_place(&anc, psz, m);
}
static CGRect
mod_reframe(id s, CGRect f, int *held_out)
{
	int fr, settled = 1;
	CGPoint np;
	if (held_out)
		*held_out = 0;
	if (!inst || !mods || mod_in)
		return f;
	fr = !MSG1(id, mods, "objectForKey:", id, s);
	if (!fr || pget()) {
		np = bmod(s, CGPointMake(CGRectGetMinX(f), CGRectGetMaxY(f)),
		          f.size, fr, &settled);
		if (MSG1(id, mods, "objectForKey:", id, s))
			f.origin = CGPointMake(np.x, np.y - f.size.height);
		if (held_out && settled && mak4_assoc(s, (&phkey)) != nil)
			*held_out = 1;
	}
	return f;
}
static void
mod_set_frame(id s, SEL c, CGRect f, BOOL disp, BOOL anm, int with_anm)
{
	int held = 0,
	    resizing = !CGSizeEqualToSize(f.size, mak4_frame(s).size), tx;
	f = mod_reframe(s, f, &held);
	tx = held || (resizing && inst && mods && !mod_in &&
	              MSG1(id, mods, "objectForKey:", id, s));
	if (tx)
		mak4_tx_begin();
	mod_in++;
	if (with_anm)
		((void (*)(id, SEL, CGRect, BOOL, BOOL))mak4_addhook_next(
			(&modhk[MH_ANM]), c))(
			s, c, f, disp,
			(held || mak4_assoc(s, (&phkey))) ? NO : anm);
	else
		((void (*)(id, SEL, CGRect, BOOL))mak4_addhook_next(
			(&modhk[MH_FRM]), c))(s, c, f, disp);
	mod_in--;
	if (held)
		mod_finish_hold(s);
	else {
		if (inst && mods && !mod_in &&
		    (resizing ? MSG1(id, mods, "objectForKey:", id, s) != nil :
		                mak4_assoc(s, (&phkey)) && MB(s, "isVisible")))
			MV1(s, FTL, CGPoint,
			    CGPointMake(CGRectGetMinX(mak4_frame(s)),
			                CGRectGetMaxY(mak4_frame(s))));
		if (tx)
			mak4_tx_commit();
	}
}
static void
modfrm(id s, SEL c, CGRect f, BOOL disp)
{
	mod_set_frame(s, c, f, disp, NO, 0);
}
static void
modanm(id s, SEL c, CGRect f, BOOL disp, BOOL anm)
{
	mod_set_frame(s, c, f, disp, anm, 1);
}
static void
modorg(id s, SEL c, CGPoint o)
{
	CGRect f = mak4_frame(s);
	int held = 0;
	f.origin = o, f = mod_reframe(s, f, &held);
	if (held)
		mak4_tx_begin();
	mod_in++;
	((void (*)(id, SEL, CGPoint))mak4_addhook_next((&modhk[MH_ORG]), c))(
		s, c, f.origin);
	mod_in--;
	if (held)
		mod_finish_hold(s);
}
static void
modtl(id s, SEL c, CGPoint pt)
{
	IMP nx = mak4_addhook_next((&modhk[MH_TL]), c);
	id kn = inst && mods ? MSG1(id, mods, "objectForKey:", id, s) : nil;
	CGRect wf = mak4_frame(s);
	CGPoint cur = CGPointMake(CGRectGetMinX(wf), CGRectGetMaxY(wf));
	int fr = inst && mods && !kn, settled = 1, held = 0;
	if (inst && mods && !mod_in) {
		pt = bmod(s, pt, wf.size, fr, &settled);
		cur = CGPointMake(CGRectGetMinX(mak4_frame(s)),
		                  CGRectGetMaxY(mak4_frame(s)));
		held = settled && mak4_assoc(s, (&phkey)) != nil;
		if (kn && settled && !held && MB(s, "isVisible") &&
		    fabs(pt.x - cur.x) < 0.5 && fabs(pt.y - cur.y) < 0.5)
			return;
	}
	if (held)
		mak4_tx_begin();
	mod_in++, ((void (*)(id, SEL, CGPoint))nx)(s, c, pt), mod_in--;
	if (held)
		mod_finish_hold(s);
}
/* One press can show and retire a temporary module before the real one.
 * Keep the scene anchor until pget expires it or the next press replaces it.
 */
static void
mod_shown(id w)
{
	id e = MSG1(id, mods, "objectForKey:", id, w), pending = pget();

	if (!e && pending && DT(pending)->scene && DT(pending)->svis) {
		e = pending;
		mak4_set(mods, w, e);
	}
	if (!e)
		return;
	if (!mak4_assoc(w, (&phkey)))
		mod_repin(w);
	expopen(e, YES);
	if (!mak4_assoc(w, (&popkey))) {
		mak4_setassoc(w, (&popkey), mak4_u64(IDV(e)));
		emit_popup_state(IDV(e), 1);
	}
}
static void
modord(id s, SEL c, long place, long other)
{
	IMP nx = mak4_addhook_next((&modhk[MH_ORD]), c), fimp;
	int settled = 1, fr, reused;
	CGRect f;
	CGPoint cur, np;
	double a;
	id me, pr, hw;
	if (!inst || !mods)
		return ((void (*)(id, SEL, long, long))nx)(s, c, place, other);
	if (place == 0) {
		if (mod_hold && MB(s, "isVisible") &&
		    !mak4_assoc(s, (&phkey))) {
			hw = mak4_weak_load(mod_sw_wk);
			if (hw != s) {
				if (hw)
					mod_sw_close_win(hw, 1, 0);
				mak4_weak_release(mod_sw_wk);
				mod_sw_wk = mak4_weak_new(s);
			}
			mak4_rel(hw);
			return;
		}
		me = MSG1(id, mods, "objectForKey:", id, s);
		((void (*)(id, SEL, long, long))nx)(s, c, place, other);
		mod_pop_close(s, 1);
		mak4_del(mods, s);
		expopen(me, NO), mod_reset(s);
		return mak4_status_compact_memory(1);
	}
	mak4_status_compact_cancel();
	hw = mak4_weak_load(mod_sw_wk);
	reused = hw && hw == s;
	mak4_rel(hw);
	if (reused ||
	    ((me = MSG1(id, mods, "objectForKey:", id, s)) && (pr = pget()) &&
	     pr != me && DT(pr)->scene && DT(pr)->svis))
		reused = 1, mod_sw_flush(s), mod_sw_close_win(s, 0, 0);
	fr = !MSG1(id, mods, "objectForKey:", id, s);
	if ((!fr || pget()) && (reused || !MB(s, "isVisible"))) {
		mod_in++, mod_sync_top_pad(s, 0), MV(s, "layoutIfNeeded"),
			mod_in--;
		f = mak4_frame(s),
		cur = CGPointMake(CGRectGetMinX(f), CGRectGetMaxY(f));
		np = bmod(s, cur, f.size, fr, &settled);
		if (!CGPointEqualToPoint(np, cur) &&
		    (fimp = mak4_addhook_next((&modhk[MH_TL]),
		                              sel_registerName(FTL))))
			mod_in++,
				((void (*)(id, SEL, CGPoint))fimp)(
					s, sel_registerName(FTL), np),
				mod_in--;
		if (!reused && !settled && !mak4_assoc(s, (&phkey)))
			a = MD(s, "alphaValue"),
			mak4_setassoc(s, (&phkey),
			              mak4_number(a > 0.0 ? a : 1.0)),
			MV1(s, "setAlphaValue:", double, 0.0),
			mod_arm_hold_tmr(s), mod_sched_retry(s);
	}
	if (mod_hold && !mak4_assoc(s, (&phkey))) {
		mak4_tx_begin();
		((void (*)(id, SEL, long, long))nx)(s, c, place, other);
		MV(s, "displayIfNeeded");
		mak4_tx_commit(), MV(CLS("CATransaction"), "flush");
		mod_sw_flush_after_commit(s);
	} else {
		((void (*)(id, SEL, long, long))nx)(s, c, place, other);
	}
	if (MB(s, "isVisible"))
		mod_shown(s);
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
	if (ag_on || !(msk & M_CLK))
		return ((id (*)(id, SEL, unsigned long long, id))evh[EV_ADD]
		                .original)(s, c, msk, h);
	orig = h ? (void (^)(id))MID(h, "copy") : NULL;
	if (orig)
		wr = ^(id ev) {
		  unsigned long t = MSG(unsigned long, ev, "type"), i, n;
		  CGPoint pt;
		  if (inst && (MASK(t) & M_CLK)) {
			  pt = evpt(ev);
			  for (i = 0, n = mak4_count(ents); i < n; i++)
				  if (DT(mak4_at(ents, i))->svis &&
				      CGRectContainsPoint(
					      DT(mak4_at(ents, i))->pslot, pt))
					  return;
		  }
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
	if (inst && !mak4_popup_session_active(&st_sess) && !tim_open && !cb)
		return (void)(tim_dirty = 1);
	((void (*)(id, SEL, id))timrh.original)(s, c, cb);
}
static void
tim_needs(id s, SEL c, id menu)
{
	if (tim_dirty && timrh.original)
		tim_dirty = 0, tim_open = 1,
		((void (*)(id, SEL, id))timrh.original)(
			s, sel_registerName("recreateMenu:"), nil),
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
	return inst ? NO :
	              ((BOOL (*)(id, SEL))mak4_addhook_next((&modhk[MH_KEY]),
	                                                    c))(s, c);
}
static const struct addhook_desc mod_desc[MH_CNT] = {
	{ FTL, "v32@0:8{CGPoint=dd}16", (IMP)modtl },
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
	if (!d->svis || mak4_empty_rect(d->pslot))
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
	unsigned long i, n;
	for (i = 0, n = mak4_count(ents); i < n; i++) {
		e = mak4_at(ents, i);
		if ((it && mak4_ar(objc_loadWeakRetained(
				   (id *)&DT(e)->item)) == it) ||
		    (sc && DT(e)->scene && mak4_eq(DT(e)->scene, sc)))
			return beslot(e, o);
	}
	return 0;
}
static void
bwalk(mak4_banner_emit_fn emit, void *ctx)
{
	unsigned long i, n;
	id e, it, au, sc, ap;
	struct entry *d;
	struct mak4_banner_slot sl;
	for (i = 0, n = mak4_count(ents); i < n; i++) {
		if (!beslot((e = mak4_at(ents, i)), &sl))
			continue;
		d = DT(e),
		it = mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item)),
		au = it ? MID(it, "autosaveName") : 0;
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
	--*rem;
	ks = mak4_arr();
	ss = MID(v, "subviews");
	for (i = 0, n = mak4_count(ss); d < 6 && i < n && *rem; i++)
		mak4_add(ks, vtree(mak4_at(ss, i), d + 1, rem));
	t = mak4_dict();
	mak4_put(t, "class", STR(object_getClassName(v)));
	mak4_put(t, "frame", NSStringFromRect(mak4_frame(v)));
	mak4_put(t, "children", ks);
	mak4_put(t, "truncated", mak4_boolean(mak4_count(ks) < n));
	return t;
}
static char *
inv(void)
{
	id ws = mak4_arr(), ids = mak4_arr(), aws = MID(NSApp, "windows");
	id w, btn, it, rt, rc, idt, lg, rep, js, tx, e, v;
	Class wc = objc_getClass(SBW);
	unsigned long i, n, tot, ic;
	unsigned rem;
	int std;
	char *res;
	for (i = 0, n = mak4_count(aws); i < n; i++) {
		if (!IS((w = mak4_at(aws, i)), wc))
			continue;
		btn = 0;
		it = mak4_obj_getter(w, "statusItem");
		std = natitem(w, &btn, 0) != 0;
		rt = MID(w, "contentView");
		if ((e = eby(EB_WN, w, 0))) {
			rt = DT(e)->root;
			std = DT(e)->btn != 0;
			it = mak4_ar(
				objc_loadWeakRetained((id *)&DT(e)->item));
		}
		rem = 128;
		rc = mak4_dict();
		mak4_put(rc, "windowClass", STR(object_getClassName(w)));
		mak4_put(rc, "visible", mak4_boolean(MB(w, "isVisible")));
		mak4_put(rc, "standard", mak4_boolean(std));
		mak4_put(rc, "viewTree", vtree(rt, 0, &rem));
		if (mak4_kind(it, SIT)) {
			lg = logitem(it);
			idt = mak4_dict();
			mak4_put(idt, "window",
			         mak4_integer(ML(w, "windowNumber")));
			mak4_put(idt, "class", STR(object_getClassName(it)));
			mak4_put(idt, "replica", mak4_boolean(isrep(it)));
			mak4_put(idt, "logicalName",
			         ((lg ? MID(lg, "autosaveName") : 0) ?
			                  (lg ? MID(lg, "autosaveName") : 0) :
			                  STR("")));
			mak4_add(ids, idt);
			mak4_put(rc, "autosaveName",
			         (MID(it, "autosaveName") ?
			                  MID(it, "autosaveName") :
			                  STR("")));
			mak4_put(rc, "hasMenu",
			         mak4_boolean(MID(it, "menu") != 0));
			v = MID(it, "view");
			mak4_put(rc, "customViewClass",
			         ((v ? STR(object_getClassName(v)) : 0) ?
			                  (v ? STR(object_getClassName(v)) :
			                       0) :
			                  STR("")));
		}
		mak4_add(ws, rc);
	}
	tot = mak4_count(ws);
	ic = mak4_count(ids);
	rep = mak4_dict();
	mak4_put(rep, "windows", ws);
	mak4_put(rep, "logicalItems", ids);
	for (;;) {
		mak4_put(rep, "omittedWindows",
		         mak4_integer((long)(tot - mak4_count(ws))));
		mak4_put(rep, "omittedLogicalItems",
		         mak4_integer((long)(ic - mak4_count(ids))));
		if (!(js = mak4_json_encode(rep, 2UL)) ||
		    mak4_length(js) <= 3800)
			break;
		if (mak4_count(ws) || mak4_count(ids))
			MV(mak4_count(ws) ? ws : ids, "removeLastObject");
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
	mak4_add(*ps, ctr);
	mak4_add(*ps, tk);
	++nobs;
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
		RM_OBS(mak4_at((*ps), i), mak4_at((*ps), (i + 1)));
	mak4_assign(ps, 0);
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
reg_ent(id e, id w)
{
	id ns[3] = { NSWindowDidMoveNotification,
	             NSWindowDidResizeNotification,
	             NSWindowDidChangeScreenNotification };
	id rt = DT(e)->root;
	int i;
	MV1(rt, "setPostsFrameChangedNotifications:", BOOL, YES);
	mak4_setassoc(rt, sel_registerName("mak4WindowlessTray"),
	              mak4_boolean(1));
	rt_reg(rt, e);
	mak4_add(ents, e);
	watch(e, NSViewFrameDidChangeNotification, rt, ^{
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
		mak4_utf8(
			mak4_remote_channel("org.mak4.panel.status-pixels")));
}
static void
scwins(id rs, int ret)
{
	unsigned long i, n;
	for (i = 0, n = mak4_count(rs); i < n; i++)
		(ret ? mak4_status_scene_retire_window :
		       mak4_status_scene_restore_window)(mak4_at(rs, i));
}
static void
sc_swap(id *slot, id rs)
{
	unsigned long i, n;
	for (i = 0, n = mak4_count(*slot); i < n; i++)
		if (!mak4_has(rs, mak4_at((*slot), i)))
			mak4_status_scene_restore_window(mak4_at((*slot), i));
	mak4_assign(slot, rs);
	scwins(rs, 1);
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
	if (clk_susp ||
	    !(cc = objc_getClass("_TtC16ControlCenterApp15ClockController")) ||
	    !mak4_symbol_uuid((const void *)cc, cc_uuid) ||
	    !dladdr((const void *)cc, &di) || !di.dli_fbase)
		return;
	ins = (const uint32_t *)((const char *)di.dli_fbase + 0x20f268);
	if (ins[0] != 0x90003a68u || ins[1] != 0xf9022d00u ||
	    *(const uint32_t *)((const char *)di.dli_fbase + 0x211218) !=
	            0xf9435908u ||
	    !(clk = *(void **)((const char *)di.dli_fbase + 0x95b458)) ||
	    !ALGN(clk) || object_getClass((id)clk) != cc)
		return;
	iv = class_getInstanceVariable(cc, "timer");
	off = iv ? ivar_getOffset(iv) :
	           *(const ptrdiff_t *)((const char *)di.dli_fbase + 0x8d86b0);
	if (off <= 0 || (size_t)off + sizeof(void *) > malloc_size(clk) ||
	    !(tmr = *(dispatch_source_t *)((char *)clk + off)) || !ALGN(tmr) ||
	    !(tc = object_getClass((id)tmr)) || !(cn = class_getName(tc)) ||
	    strncmp(cn, "OS_dispatch_source", 18))
		return;
	dispatch_retain(tmr);
	dispatch_suspend(tmr);
	clk_tmr = tmr;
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
			return sc_swap(&inerts[i].wins, rs);
	r = inert_push(clk);
	mak4_assign((&r->scene), nm);
	sc_swap(&r->wins, rs);
	if (clk)
		suspclk();
}
static void
irestore(void)
{
	size_t i;
	if (clk_susp && clk_tmr) {
		dispatch_resume(clk_tmr);
		dispatch_release(clk_tmr);
		clk_tmr = NULL;
		clk_susp = 0;
		if (NSSystemClockDidChangeNotification)
			MSG3(void, mak4_nc(),
			     "postNotificationName:object:userInfo:", id,
			     NSSystemClockDidChangeNotification, id, nil, id,
			     nil);
	}
	for (i = 0; i < ninerts; i++) {
		struct irec *r = &inerts[i];
		if (r->item) {
			mak4_status_registration_restore(r->item);
			mak4_status_lifecycle_active(r->item);
		}
		if (r->wins)
			scwins(r->wins, 0);
		mak4_rel(r->scene);
		mak4_rel(r->wins);
		mak4_rel(r->win);
		mak4_rel(r->item);
	}
	free(inerts);
	inerts = NULL;
	ninerts = 0;
}
static id
init_ent(id it, id rt, id btn, Class px)
{
	id e = e_new(), cell;
	struct entry *d;
	if (!e)
		mak4_raise(STR("NSMallocException"),
		           "Cannot create status entry");
	d = DT(e);
	objc_storeWeak((id *)&d->item, it);
	mak4_assign((&d->root), rt);
	mak4_assign((&d->btn), btn);
	mak4_assign((&d->sap), MID(rt, "appearance"));
	d->sfrm = mak4_frame(rt);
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
	mak4_assign((&d->orig), w);
	eseq(e);
	CFRetain(rt);
	fr = btn || wind ? MID(rt, "superview") : rt;
	mak4_assign((&d->np), MID(rt, "superview"));
	for (an = fr; an; an = MID(an, "superview"))
		for (ls = MID(an, "constraints"), i = 0, n = mak4_count(ls);
		     i < n; i++)
			if (MID((c = mak4_at(ls, i)), "firstItem") == rt ||
			    MID(c, "secondItem") == rt)
				mak4_add(cs, c);
	mak4_assign((&d->ncs), cs);
	MV1(CLS("NSLayoutConstraint"), "deactivateConstraints:", id, cs);
	ap = btn ? MID(rt, "effectiveAppearance") : 0;
	MV(rt, "removeFromSuperview");
	if (btn) {
		MV1(rt, "setAppearance:", id, ap);
		mak4_assign((&d->bh),
		            MSG1(id, MID(rt, "heightAnchor"),
		                 "constraintEqualToConstant:", CGFloat,
		                 d->sfrm.size.height > 0 ?
		                         d->sfrm.size.height :
		                         22));
		MV1(d->bh, "setActive:", BOOL, YES);
		MV1(btn, "highlight:", BOOL, NO);
	} else if (!wind) {
		MV1(rt, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
		    YES);
	}
	d->ret = mak4_status_lifecycle_retire_fallback(it, w, rt,
	                                               btn ? 0 : wind, &d->id);
	if (!d->ret) {
		d->ret = mak4_status_registration_retire(it);
		if (!d->id && mak4_winnum(w) > 0)
			d->id = (uint64_t)mak4_winnum(w);
	}
	reg_ent(e, d->ret ? 0 : w);
	if (!d->ret)
		watch(e, NSWindowWillCloseNotification, w, ^{
		  mak4_status_registration_closed(
			  w,
			  mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item))),
			  unhost(e, 0);
		  MV1(w, "orderOut:", id, 0);
		});
	CFRelease(rt);
}
static void
host(id w)
{
	id btn = 0, it, lg, ow, wr;
	Class px;
	int is_btn, i, clk, sv = 0, rt = 0;
	size_t k;
	if (!ML(w, "windowNumber") || mak4_status_model_context(w))
		return;
	it = mak4_obj_getter(w, "statusItem");
	if (!mak4_kind(it, SIT) || mak4_obj_getter(it, "_window") != w ||
	    !mak4_status_contract())
		return;
	if (!isrep(it) && (mak4_kind(it, SSI) || mak4_kind(it, LSI)) &&
	    !mak4_has(mak4_status_native_items(), it))
		return;
	it = natitem(w, &btn, 1),
	px = it ? mkproxy(object_getClass(btn), 0) : Nil;
	if (!it && hcust)
		it = custitem(w);
	if (!px && (btn || !it))
		return;
	lg = logitem(it);
	clk = lg && mak4_eqs(MID(lg, "autosaveName"), "Clock");
	for (k = 0; lg && k < ninerts; k++) {
		sv |= inerts[k].win == w;
		rt |= inerts[k].item == lg;
		clk |= inerts[k].win &&
		       logitem(mak4_obj_getter(inerts[k].win, "statusItem")) ==
		               lg;
	}
	if (clk) {
		if (!sv) {
			struct irec *r = inert_push(1);
			mak4_assign((&r->win), w);
			if (!rt && lg &&
			    (mak4_kind(lg, SSI) ||
			     mak4_status_registration_retire(lg)) &&
			    (mak4_status_lifecycle_inert(lg) ||
			     !mak4_kind(lg, SSI)))
				mak4_assign((&r->item), lg);
		}
		return suspclk();
	}
	for (i = 0; i < VH_CNT; i++)
		if (!sths[i].method)
			return;
	if (isrep(it) ||
	    mak4_has(mak4_assoc(w, sel_registerName(
					   "mak4MenubarStatusClosedItems")),
	             it))
		return;
	ow = mak4_obj_getter(it, "view"), wr = btn ? MID(btn, "superview") : 0;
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
	Class wc = objc_getClass(SBW);
	id ws, w, nat, it;
	unsigned long i, n;
	if (!wc)
		return;
	sdirty = 1;
	MV(rej, "removeAllObjects");
	nat = mak4_status_native_items();
	for (i = 0, n = mak4_count(nat); i < n; i++)
		if (!isrep((it = mak4_at(nat, i))) &&
		    (w = mak4_obj_getter(it, "_window")) && !eby(EB_WN, w, 0))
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
	int wk = 0, att;
	size_t k;
	if (!mak4_has(ents, e))
		return;
	CFRetain(e);
	d = DT(e);
	clear_pentry(e);
	if (st_pend_e == e) {
		mak4_popup_session_clear_pending(&st_sess);
		mak4_assign((&st_pend_e), 0);
		mak4_assign((&st_pend_m), 0);
	}
	if (st_replay.entry == e)
		clear_st_replay();
	if (mak4_popup_session_active(&st_sess) && st_cur_e == e)
		mak4_popup_session_cancel(&st_sess, 1);
	if (mak4_ar(objc_loadWeakRetained(&st_closed_e)) == e)
		objc_storeWeak(&st_closed_e, 0);
	if (mak4_ar(objc_loadWeakRetained(&st_replayed.entry)) == e)
		clear_st_replayed();
	if (mak4_ar(objc_loadWeakRetained(&st_in_e)) == e)
		objc_storeWeak(&st_in_e, 0);
	rmpairs(&d->obs);
	if (d->scene) {
		scwins(d->reps, 0);
		goto done;
	}
	rt = d->root;
	btn = d->btn;
	it = mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item));
	att = btn || (it && mak4_obj_getter(it, "view") == rt);
	if (d->ret && !d->lc) {
		wk = mak4_status_lifecycle_restore_fallback(it, d->orig, rem);
		if (!wk && !rem && it)
			mak4_status_registration_restore(it);
		d->ret = NO;
	}
	if (!rt)
		goto wake;
	setpdr(e, NO);
	MV1(rt, "setAppearance:", id, d->sap);
	mak4_setassoc(rt, sel_registerName("mak4WindowlessTray"), 0);
	for (k = 0; k < nrt; k++)
		if (rts[k].v == rt) {
			rts[k] = rts[--nrt];
			break;
		}
	if (btn) {
		MV1(d->bh, "setActive:", BOOL, NO);
		mak4_assign((&d->bh), 0);
		d->hl = NO;
		d->pbtn = 0;
		object_getClass(btn) == d->px ?
			(void)object_setClass(btn, d->bcls) :
			(void)++kcls;
		if (d->cpx && (cell = MID(btn, "cell")) &&
		    object_getClass(cell) == d->cpx)
			object_setClass(cell, d->ccls);
	} else {
		MV1(rt, "setAutoresizingMask:", unsigned long, d->smsk);
	}
	if (!rem) {
		if (att && d->np && MID(rt, "superview") != d->np)
			MV1(d->np, "addSubview:", id, rt);
		if (!btn && d->sfrm.size.width >= 0)
			mak4_set_frame_if(rt, d->sfrm);
		MV1(rt, "setPostsFrameChangedNotifications:", BOOL, d->spost);
		MV1(rt, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL,
		    d->str);
		if (att && d->ncs)
			MV1(CLS("NSLayoutConstraint"),
			    "activateConstraints:", id, d->ncs);
	}
wake:
	if (wk)
		mak4_status_lifecycle_wake_fallback(it);
done:
	MV1(ents, "removeObject:", id, e), CFRelease(e);
}
static int
pubmsg(const char *v, id msg, int fb)
{
	kern_return_t r =
		pxtr ? mak4_status_owner_message(pxtr, v, mak4_utf8(msg)) : -1;
	if (r == MACH_SEND_TIMED_OUT)
		return 0;
	if (!pxtr || (fb && r != KERN_SUCCESS)) {
		if (EQ(v, "tray"))
			mak4_remote_publish("tray", msg);
		else if (EQ(v, "popup"))
			mak4_remote_popup(msg);
		else
			mak4_dnc_post(
				mak4_remote_channel("org.mak4.panel.status"),
				msg, 0);
	}
	return 1;
}
static id
pubframe(const struct Mak4StatusOrder *slot, CGFloat x, CGFloat y, CGSize sz,
         CGFloat ch, CGFloat sc)
{
	id e = slot->value;
	static const char *const ak[3][2] = {
		{ "mak4TrayApplet", "applet" },
		{ "mak4TrayAppletIcon", "icon" },
		{ "mak4TrayAppletLabel", "label" },
	};
	struct entry *d = DT(e);
	id it = mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item)),
	   s = mak4_dict(), v, av, lb;
	double pos = slot->position;
	int k;
	mak4_put(s, "window", mak4_u64(IDV(e)));
	mak4_put(s, "port", mak4_remote_own_port());
	mak4_put(s, "x", mak4_number(x - pright));
	mak4_put(s, "y", mak4_number(y - py_));
	mak4_put(s, "width", mak4_number(sz.width));
	mak4_put(s, "height", mak4_number(ch));
	mak4_put(s, "length",
	         mak4_number(d->ap || flag_or(mak4_obj_getter(it, "view"),
	                                      "mak4OwnTrayView", 0) ?
	                             22 :
	                             sz.width));
	mak4_put(s, "sequence", mak4_u64(slot->sequence));
	mak4_put(s, "raster", mak4_boolean(d->rast));
	mak4_put(s, "scale", mak4_number(sc));
	if (isfinite(pos))
		mak4_put(s, "position", mak4_number(pos));
	if (d->scene) {
		if (d->ap) {
			mak4_put(s, "applet", STR(d->ap));
			mak4_put(s, "interactive", mak4_boolean(1));
			if (EQ(d->ap, "controlcenter"))
				mak4_put(s, "icon",
				         STR((ploc ==
				              MAK4_PANEL_LOCATION_BOTTOM) !=
				                             d->open ?
				                     "arrow-up" :
				                     "arrow-down"));
		}
		v = mak4_status_scene_item(d->root);
		lb = mak4_obj_getter(v, "accessibilityLabel");
		mak4_put(s, "axLabel",
		         (mak4_kind(lb, "NSString") ? lb : d->scene));
		mak4_put(s, "axEnabled", mak4_boolean(v != nil));
		mak4_put(s, "position",
		         mak4_number(-CGRectGetMaxX(mak4_frame(d->orig))));
		return s;
	}
	v = CTRL(d);
	{
		int has_menu = it && MID(it, "menu") != 0;
		if (d->dirty || !d->ax_dict || d->ax_view != v ||
		    d->ax_menu != has_menu) {
			mak4_assign(&d->ax_dict,
			            mak4_status_accessibility(v, has_menu));
			d->ax_view = v;
			d->ax_menu = has_menu;
		}
		if (d->ax_dict)
			MV1(s, "addEntriesFromDictionary:", id, d->ax_dict);
	}
	for (k = 0; k < 3 && (av = vstr(v, ak[k][0])); k++)
		mak4_set(s, STR(ak[k][1]), av);
	return s;
}
static void
rframe(id e, CGRect f, CGFloat sc)
{
	struct entry *d = DT(e);
	IOSurfaceRef sf, pv;
	int pub = 0;
	id fg = mak4_get(cfg, "text");
	if (mak4_count(fg) == 3)
		mak4_status_render_appearance(d->root,
		                              mak4_double(mak4_at(fg, 0)),
		                              mak4_double(mak4_at(fg, 1)),
		                              mak4_double(mak4_at(fg, 2)));
	rndr = 1;
	sf = mak4_status_render_cached(&d->cvs, d->scene ? nil : d->root,
	                               CTRL(d), f.size.width, f.size.height,
	                               sc, d->hl, d->px_s);
	rndr = 0;
	++pxr;
	++d->rnd;
	if (!sf) {
		d->dirty = NO;
		++pxf;
		return;
	}
	pv = d->px_s ? (IOSurfaceRef)CFRetain(d->px_s) : NULL;
	pxlast = pxtr ? mak4_status_owner_publish(pxtr, IDV(e), sf, &d->px_s,
	                                          &pub) :
	                mak4_status_publish_pixels(
				mak4_utf8(mak4_remote_channel(
					"org.mak4.panel.status-pixels")),
				&pxhost, IDV(e), sf, &d->px_s, &pub);
	if (!pxlast) {
		d->dirty = NO;
		if (pub && (++pxp, ++d->pub, pv && pv != d->px_s)) {
			DS(&d->rel_s);
			d->rel_s = pv;
			pv = NULL;
		}
	} else if (++pxf, pxlast == MACH_SEND_TIMED_OUT) {
		mak4_status_retry_schedule(&pxret, schedlay);
	}
	CFRelease(sf);
	DS(&pv);
}
static id
rsurf(const struct Mak4StatusOrder *slot, CGFloat x, CGFloat y, CGSize sz,
      CGFloat ch, CGRect *rf, CGFloat *rsc)
{
	id e = slot->value;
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
			if (!CGSizeEqualToSize(d->rsz, f.size)) {
				d->rsz = f.size;
				d->dirty = YES;
			}
		} else if (
			mak4_status_content_place(
				d->root, sz, cell,
				flag_or(mak4_obj_getter(
						mak4_ar(objc_loadWeakRetained(
							(id *)&DT(e)->item)),
						"view"),
				        "mak4OwnTrayView", 0))) {
			d->dirty = YES;
		}
		org = mak4_status_content_origin(d->root, CTRL(d), cell, sc);
		mak4_status_model_align(d->root, org.x, org.y);
		if (!CGPointEqualToPoint(org, d->dorg)) {
			d->dorg = org;
			vslot(d->root, dslot(e), NULL);
		}
		if (d->psc != sc) {
			d->psc = sc;
			d->dirty = YES;
		}
	}
	if (d->dirty && d->pbd && !d->pdr && rf && rsc) {
		*rf = f;
		*rsc = sc;
	}
	if (d->pdr)
		d->dirty = NO;
	return pubframe(slot, x, y, sz, ch, sc);
}
static void
sync_lc(void)
{
	id sn = mak4_status_lifecycle_items(), cp = mak4_copy(ents), cd, e, ow,
	   it, rt, vw;
	uint64_t idv, sq;
	struct entry *d;
	unsigned long i, n;
	int mod = 0;
	for (i = 0, n = mak4_count(cp); i < n; i++) {
		cd = mak4_at(cp, i);
		d = DT(cd);
		if (d->lc &&
		    (!(ow = mak4_ar(
			       objc_loadWeakRetained((id *)&DT(cd)->item))) ||
		     !mak4_has(sn, ow) ||
		     !mak4_status_lifecycle_info(ow, &rt, NULL, NULL, NULL) ||
		     rt != d->root)) {
			unhost(cd, 0);
			mod = 1;
		}
	}
	CFRelease(cp);
	for (i = 0, n = mak4_count(sn); i < n; i++) {
		it = mak4_at(sn, i);
		if (!mak4_status_lifecycle_info(it, &rt, &vw, &idv, &sq) ||
		    eby(EB_IT, it, 0))
			continue;
		e = init_ent(it, rt, mak4_kind(vw, "NSButton") ? vw : 0, Nil);
		d = DT(e);
		d->lc = YES;
		d->id = idv;
		d->seq = sq;
		reg_ent(e, 0);
		mod = 1;
	}
	if (mod)
		MSG3(void, mak4_nc(),
		     "postNotificationName:object:userInfo:", id,
		     STR("org.mak4.status-items.changed"), id, 0, id, 0);
}
static double sc_poll_last;

static void
stopsw(void)
{
	rmpairs(&sobs);
	if (scobs) {
		CFRunLoopObserverInvalidate(scobs);
		CFRelease(scobs);
		scobs = NULL;
	}
	sc_poll_last = 0.0;
}
static uint64_t
scene_id(const char *s)
{
	uint64_t h = UINT64_C(14695981039346656037);
	for (; s && *s; s++)
		h = (h ^ (unsigned char)*s) * UINT64_C(1099511628211);
	return UINT64_C(0x0010000000000000) |
	       ((h ^ (h >> 52)) & UINT64_C(0x000fffffffffffff));
}
static void
sc_poll_cb(CFRunLoopObserverRef ob, CFRunLoopActivity ac, void *info)
{
	id ws, w, v, k;
	unsigned long i, n;
	double now;
	(void)ob, (void)ac, (void)info;
	if (!inst || lpend)
		return;
	now = mak4_uptime();
	if (sc_poll_last > 0.0 && now - sc_poll_last < 0.25)
		return;
	sc_poll_last = now;
	ws = MID(NSApp, "windows");
	for (i = 0, n = mak4_count(ws); i < n; i++) {
		if (!SCU((w = mak4_at(ws, i))))
			continue;
		v = MID(w, "contentView");
		k = mak4_obj_getter(mak4_status_scene_item(v),
		                    "accessibilityIdentifier");
		if (mak4_kind(k, "NSString") && mak4_length(k) &&
		    (mak4_status_scene_builtin(mak4_utf8(k)) ||
		     (v && MID(v, "layer") && !MB(v, "isHidden") &&
		      !mak4_empty_rect(mak4_bounds(v)))))
			return sdirty_cb();
	}
}
static void
syncsc(void)
{
	id ws, nms, nm, cp, e, w, rs, nc;
	const char *idv, *ap;
	struct entry *d;
	unsigned long i, n;
	size_t k;
	int un = 0, isclk;
	ws = mak4_status_scene_windows(&un);
	sdirty = 0;
	for (k = ninerts; k > 0; k--) {
		struct irec *r = &inerts[k - 1];
		if (!(nm = r->scene))
			continue;
		if ((rs = MSG1(id, ws, "objectForKey:", id, nm))) {
			iscene(nm, rs, r->clk);
			mak4_del(ws, nm);
		} else {
			scwins(r->wins, 0);
			mak4_rel(r->scene);
			mak4_rel(r->wins);
			*r = inerts[--ninerts];
		}
	}
	for (cp = mak4_copy(ents), i = 0, n = mak4_count(cp); i < n; i++) {
		e = mak4_at(cp, i);
		d = DT(e);
		if (!d->scene)
			continue;
		if (!(rs = MSG1(id, ws, "objectForKey:", id, d->scene))) {
			unhost(e, 0);
			continue;
		}
		sc_swap(&d->reps, rs);
		w = mak4_status_scene_representative(rs);
		mak4_assign((&d->orig), w);
		mak4_assign((&d->root), MID(w, "contentView"));
		if (d->rast)
			d->dirty = YES;
		mak4_del(ws, d->scene);
	}
	CFRelease(cp);
	nms = MID(ws, "allKeys");
	for (i = 0, n = mak4_count(nms); i < n; i++) {
		long wn;
		nm = mak4_at(nms, i);
		idv = mak4_utf8(nm);
		rs = MSG1(id, ws, "objectForKey:", id, nm);
		if (!(w = mak4_status_scene_representative(rs))) {
			un = 1;
			continue;
		}
		isclk = EQ(idv, "com.apple.menuextra.clock");
		if (isclk || (!(ap = mak4_status_scene_applet(idv)) &&
		              mak4_status_scene_builtin(idv))) {
			iscene(nm, rs, isclk);
			continue;
		}
		if (!(e = e_new()))
			continue;
		wn = mak4_winnum(w);
		d = DT(e);
		mak4_assign((&d->scene), nm);
		sc_swap(&d->reps, rs);
		mak4_assign((&d->orig), w);
		mak4_assign((&d->root), MID(w, "contentView"));
		d->id = wn > 0 ? (uint64_t)wn : scene_id(idv), d->ap = ap;
		if (!ap)
			d->rast = d->dirty = YES;
		mak4_add(ents, e);
	}
	stopsw();
	if (!un)
		return;
	nc = mak4_nc();
	addobs(&sobs, nc, NSWindowDidExposeNotification, 0, 0, ^(id note) {
	  if (inst && SCU(MID(note, "object")))
		  sdirty_cb();
	});
	if ((scobs = CFRunLoopObserverCreate(NULL, kCFRunLoopBeforeWaiting,
	                                     true, 0, sc_poll_cb, NULL)))
		CFRunLoopAddObserver(CFRunLoopGetMain(), scobs,
		                     kCFRunLoopCommonModes);
}
static int
layout_visible(id e, id native)
{
	struct entry *d = DT(e);
	id item, window;

	if (d->scene)
		return 1;
	item = mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item));
	if (!item ||
	    (!d->lc &&
	     (mak4_status_lifecycle_fallback_removed(item) ||
	      (d->ret && (mak4_kind(item, SSI) || mak4_kind(item, LSI)) &&
	       native && !mak4_has(native, item))))) {
		unhost(e, 1);
		return 0;
	}
	mak4_status_model_show(d->root, d->svis);
	if (!d->rast || d->btn || mak4_obj_getter(item, "view") == d->root)
		return MB(item, "isVisible");

	/* The owner replaced its custom view. Rebuild on the next pass. */
	window = d->orig ? (id)CFRetain(d->orig) : nil;
	unhost(e, 0);
	if (window) {
		host(window);
		CFRelease(window);
	}
	schedlay();
	return 0;
}

static size_t
layout_order(id snapshot, size_t count, struct Mak4StatusOrder *order)
{
	id native = mak4_status_native_items();
	size_t i, n = 0;

	for (i = 0; i < count; i++) {
		id e = mak4_at(snapshot, i);

		if (layout_visible(e, native))
			order[n++].value = e;
	}
	for (i = 0; i < n; i++) {
		id e = order[i].value;
		struct entry *d = DT(e);

		if (d->rast && d->btn)
			MV(d->root, "layoutSubtreeIfNeeded");
		order[i].position = mak4_status_preferred_position(
			mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item)));
		order[i].sequence = eseq(e);
		order[i].index = i;
	}
	mak4_status_order(order, n);
	return n;
}

static void
publish_layout(struct Mak4StatusOrder *order, size_t count)
{
	struct TrayGridMetrics grid =
		tray_grid_metrics((int)lround(pht), count);
	struct render_slot {
		CGRect frame;
		CGFloat scale;
	} *slots;
	size_t i;
	int uniform = count > 0;
	CGFloat total = 0, x, height;
	id surfaces, message;

	for (i = 0; i < count; i++) {
		id e = order[i].value;
		struct entry *d = DT(e);

		if (d->ap ||
		    flag_or(mak4_obj_getter(mak4_ar(objc_loadWeakRetained(
						    (id *)&DT(e)->item)),
		                            "view"),
		            "mak4OwnTrayView", 0)) {
			total += grid.cellWidth;
		} else {
			uniform = 0;
			total += mak4_frame(d->root).size.width;
		}
	}
	if (uniform)
		total = grid.columns * grid.cellWidth;
	flush_popup_state(0);
	if (total != awid &&
	    pubmsg("status", fmt("%d %.2f", (int)getpid(), (double)total), 1))
		awid = total;
	if (pright < 0)
		return;

	slots = count ? calloc(count, sizeof(*slots)) : NULL;
	surfaces = mak4_arr();
	height = uniform ? grid.cellHeight : pht;
	x = pright;
	for (i = 0; i < count; i++) {
		id e = order[i].value, surface;
		struct entry *d = DT(e);
		CGSize size = mak4_frame(d->root).size;
		CGFloat y = py_;

		if (d->ap ||
		    flag_or(mak4_obj_getter(mak4_ar(objc_loadWeakRetained(
						    (id *)&DT(e)->item)),
		                            "view"),
		            "mak4OwnTrayView", 0))
			size.width = grid.cellWidth;
		if (uniform) {
			x = pright - (i / grid.rows + 1) * grid.cellWidth;
			y = py_ + pht - (i % grid.rows + 1) * height;
		} else {
			x -= size.width;
		}
		if (d->ap) {
			d->dirty = NO;
			surface = pubframe(&order[i], x, y, size, height, 1);
		} else {
			surface = rsurf(&order[i], x, y, size, height,
			                slots ? &slots[i].frame : NULL,
			                slots ? &slots[i].scale : NULL);
		}
		if (surface)
			mak4_add(surfaces, surface);
	}
	/* Owners must announce the surface identities before sending pixels.
	 */
	message = tray_msg(surfaces);
	if ((!psurfs || !mak4_eq(psurfs, message)) &&
	    pubmsg("tray", message, 1))
		mak4_assign((&psurfs), message);
	for (i = 0; slots && i < count; i++)
		if (slots[i].scale > 0)
			rframe(order[i].value, slots[i].frame, slots[i].scale);
	free(slots);
}

static void
layout(void)
{
	struct Mak4StatusOrder *order;
	id snapshot;
	size_t count;

	lpend = 0;
	if (!inst)
		return;
	sync_lc();
	++nlay;
	laying = 1;
	if (sdirty)
		syncsc();
	snapshot = mak4_copy(ents);
	count = mak4_count(snapshot);
	order = count ? calloc(count, sizeof(*order)) : NULL;
	if (count && !order)
		abort();
	count = layout_order(snapshot, count, order);
	publish_layout(order, count);
	free(order);
	CFRelease(snapshot);
	laying = 0;
}
static void
schedlay(void)
{
	unsigned long sc;
	if (!mak4_mainthread()) {
		dispatch_group_enter(mak4_calls()),
			dispatch_async(dispatch_get_main_queue(), ^{
			  schedlay(), dispatch_group_leave(mak4_calls());
			});
		return;
	}
	if (lpend)
		return;
	lpend = 1;
	sc = gen;
	rl_run(^{
	  if (sc == gen)
		  layout();
	});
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
	id ks, rv = nil, l, tok, w;
	unsigned long j, n;
	clear_st_replay();
	clear_st_replayed();
	objc_storeWeak(&st_in_e, 0);
	st_in_btn = 0;
	st_in_ts = st_in_at = 0.0;
	mak4_popup_session_teardown(&st_sess);
	if (!mak4_popup_session_active(&st_sess)) {
		mak4_assign((&st_cur_e), 0);
		mak4_assign((&st_cur_m), 0);
		mak4_assign((&st_pend_e), 0);
		mak4_assign((&st_pend_m), 0);
		objc_storeWeak(&st_closed_e, 0);
	}
	mod_sw_flush(nil);
	mod_cancel_hold_tmr(nil);
	for (ks = MID(MID(mods, "keyEnumerator"), "allObjects"), j = 0,
	    n = mak4_count(ks);
	     j < n; j++) {
		w = mak4_at(ks, j);
		mod_pop_close(w, !fin);
		mod_reset(w);
	}
	objc_storeWeak(&pentry, 0);
	ptime = 0;
	mak4_assign((&mods), 0);
	if (bds) {
		struct bd_state *bs;
		rv = MID(bds, "allObjects");
		mak4_tx_begin();
		bd_in++;
		for (j = 0, n = mak4_count(rv); j < n; j++) {
			l = mak4_at(rv, j);
			if (!(bs = POD(l, &bdkey, struct bd_state, 0)))
				continue;
			if (bs->has_bounds)
				MV1(l, "setBounds:", CGRect, bs->raw_bounds);
			if (bs->has_pos)
				MV1(l, "setPosition:", CGPoint, bs->raw_pos);
			mak4_setassoc(l, (&bdkey), nil);
		}
		bd_in--;
		mak4_tx_commit();
	}
	addhooks_op(bdhk, Nil, bd_desc, BH_CNT, fin);
	if (rv) {
		mak4_tx_begin();
		for (j = 0, n = mak4_count(rv); j < n; j++) {
			l = mak4_at(rv, j);
			MV(l, "setNeedsLayout");
			MV(l, "layoutIfNeeded");
		}
		mak4_tx_commit();
	}
	mak4_assign((&bds), 0), cc_pad = (struct cc_pad_meta){ 0 };
	addhooks_op(modhk, Nil, mod_desc, MH_CNT, fin);
	mak4_status_banner_uninstall(fin);
	mak4_hook_remove(&evh[EV_ADD]);
	for (j = 0; j < nmons; j++) {
		if ((tok = mak4_weak_load(mons[j].wtok))) {
			evh[EV_REM].method ?
				((void (*)(id, SEL, id))evh[EV_REM].original)(
					CLS("NSEvent"),
					sel_registerName("removeMonitor:"),
					tok) :
				MV1(CLS("NSEvent"), "removeMonitor:", id, tok);
			MV2(CLS("NSEvent"),
			    "addGlobalMonitorForEventsMatchingMask:handler:",
			    unsigned long long, mons[j].msk, id,
			    (id)mons[j].orig);
		}
		mak4_weak_release(mons[j].wtok);
		mak4_rel((id)mons[j].orig);
	}
	nmons = 0;
	mak4_hook_remove(&evh[EV_REM]);
	mak4_hook_remove(&timrh);
	mak4_hook_remove(&timmh);
	tim_dirty = tim_open = 0;
	for (ks = MID(MID(pops, "keyEnumerator"), "allObjects"), j = 0,
	    n = mak4_count(ks);
	     j < n; j++)
		pop_detach(mak4_at(ks, j));
	mak4_assign((&pops), 0);
	mak4_hook_table_remove(sths, SH_CNT);
	if (ancs)
		MV(ancs, "removeAllObjects");
	mak4_status_registration_unhook();
	mak4_status_model_unhook();
	mst = "off";
}
static int
restore(int kc)
{
	id cp, e;
	unsigned long i, n;
	int ok = 1;
	if (!mak4_status_lifecycle_unhook())
		return 0;
	mak4_work_area_notifications_restore();
	++gen;
	pflt = 1;
	ploc = MAK4_PANEL_LOCATION_TOP;
	inst = lpend = sdirty = 0;
	stopsw();
	rmpairs(&obs);
	mak4_status_scene_set_retire(0, NULL);
	for (cp = ents ? mak4_copy(ents) : 0, i = 0, n = mak4_count(cp); i < n;
	     i++) {
		e = mak4_at(cp, i);
		if (mak4_try_block(
			    ^{
			      unhost(e, 0);
			    },
			    NULL)) {
			fprintf(stderr, "Status restoration failed\n");
			MV1(ents, "removeObject:", id, e);
			ok = 0;
		}
	}
	mak4_rel(cp);
	DP(&pxhost);
	mak4_status_retry_cancel(&pxret);
	irestore();
	mak4_status_banner_clear_slots();
	ag_on = role = 0;
	mak4_status_agent_restore();
	rmpairs(&pobs);
	if (awid >= 0)
		pubmsg("status", fmt("%d -1", (int)getpid()), 0);
	if (cfg)
		pubmsg("tray", tray_msg(MC("NSArray", "array")), 0);
	mak4_assign((&psurfs), 0);
	awid = pright = -1;
	unhookall(0);
	flush_popup_state(1);
	mak4_assign((&ppop_msg), 0);
	mak4_status_compact_memory(1);
	mak4_assign((&ents), 0);
	mak4_assign((&rej), 0);
	mak4_assign((&cfg), 0);
	hcust = 0;
	nrt = 0;
	if (!kc) {
		mak4_status_owner_stop(pxtr);
		pxtr = NULL;
		mak4_panel_cache_clear();
	}
	if (mak4_assoc(NSApp, sel_registerName("mak4MenubarStatusRetire")) ==
	    (id)retblk)
		mak4_setassoc(NSApp,
		              sel_registerName("mak4MenubarStatusRetire"), 0);
	inst = !ok;
	return ok;
}
static char *
stline(void)
{
	id rs = MC("NSMutableString", "string"), e, nm, it;
	unsigned long i, ne, nr = 0, nrt_ = 0, nrc = 0, nlc = 0;
	size_t k;
	struct entry *d;
	char *res;
	for (i = 0, ne = mak4_count(ents); i < ne; i++) {
		e = mak4_at(ents, i);
		d = DT(e);
		it = mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item));
		nrt_ += !!(d->ret || d->lc);
		nlc += !!d->lc;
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
	if (!mak4_kind(obj, "NSString"))
		return;
	ps = MSG1(id, obj, "componentsSeparatedByString:", id, STR(" "));
	n = mak4_count(ps);
	if (!inst || (n != 5 && n != 7) ||
	    MSG(int, mak4_at(ps, 0), "intValue") != getpid())
		return;
	pright = mak4_double(mak4_at(ps, 1));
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
	unsigned long fl = in->hasflags ? in->flags :
	                                  MSG(unsigned long, CLS("NSEvent"),
	                                      "modifierFlags");
	CGEventRef sc;
	id ev, ch;
	if (MASK(in->type) & M_EE)
		return ((ee_fn)objc_msgSend)(
			CLS("NSEvent"),
			sel_registerName(
				"enterExitEventWithType:location:"
				"modifierFlags:"
				"timestamp:windowNumber:context:eventNumber:"
				"trackingNumber:userData:"),
			in->type, in->point, fl, in->time, w, 0, 0L, 0L, NULL);
	if (in->type == SCR) {
		if (!(sc = CGEventCreateScrollWheelEvent(
			      NULL, kCGScrollEventUnitLine, 2, 0, 0)))
			return 0;
		CGEventSetDoubleValueField(
			sc, kCGScrollWheelEventFixedPtDeltaAxis1, in->deltaY);
		CGEventSetDoubleValueField(
			sc, kCGScrollWheelEventFixedPtDeltaAxis2, in->deltaX);
		ev = MSG1(id, CLS("NSEvent"), "eventWithCGEvent:", CGEventRef,
		          sc);
		CFRelease(sc);
		return ev;
	}
	if (MASK(in->type) & M_KEY) {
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
			CLS("NSEvent"),
			sel_registerName("keyEventWithType:location:"
			                 "modifierFlags:timestamp:"
			                 "windowNumber:context:characters:"
			                 "charactersIgnoringModifiers:"
			                 "isARepeat:keyCode:"),
			in->type, in->point, fl, in->time, w, 0, ch, ch, NO,
			(unsigned short)in->keycode);
	}
	return ((me_fn)objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName(
			"mouseEventWithType:location:modifierFlags:timestamp:"
			"windowNumber:context:eventNumber:clickCount:"
			"pressure:"),
		in->type, in->point, fl, in->time, w, 0, in->button, cl,
		(MASK(in->type) & M_DN) ? 1.f : 0.f);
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
	if (mt & M_DN)
		objc_storeWeak(&pentry, e);
	if ((pv = MID(NSApp, "currentEvent")))
		CFRetain(pv);
	setcev(ev);
	if ((mt & M_LR) && present_at(e, 0, in.time))
		goto done;
	if (d->btn && (mt & (M_LR | MASK(LU) | MASK(RU) | M_EE))) {
		id btn = d->btn;
		if (mt & M_EE) {
			set_hov(e, in.type == ENT);
		} else if (MB(btn, "isEnabled")) {
			uint8_t wh = (mt & (MASK(LD) | MASK(LU))) ? 1 : 2;
			if (!d->has_amask) {
				sa_fn fn =
					(sa_fn)class_getMethodImplementation(
						pbase(btn),
						sel_registerName(
							"sendActionOn:"));
				d->amask = (unsigned long long)fn(
					btn, sel_registerName("sendActionOn:"),
					MASK(LU));
				fn(btn, sel_registerName("sendActionOn:"),
				   d->amask);
				d->has_amask = 1;
			}
			if (mt & M_LR)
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
	} else if (idepth > 0 && !d->btn && (mt & M_UP)) {
		MV2(NSApp, "postEvent:atStart:", id, ev, BOOL, NO);
	} else {
		if (mt & M_EE)
			set_hov(e, in.type == ENT);
		if (mt & M_DN) {
			unsigned *p __attribute__((cleanup(dropin))) = &idepth;
			++idepth;
			MSG1_SEL(void, vw, sel_registerName(sel), id, ev);
		} else {
			MSG1_SEL(void, mt &M_EE ? rt : vw,
			         sel_registerName(sel), id, ev);
		}
	}
done:
	setcev(pv), mak4_rel(pv);
}
static void
aslay(id frs)
{
	id cp, e, fr, cv;
	struct entry *d;
	struct mak4_popup_layout pl;
	unsigned long i, nc, k, nf = mak4_count(frs);
	uint64_t wid;
	CGFloat sc;
	CGSize cell;
	int changed;
	if (!inst)
		return;
	for (cp = mak4_copy(ents), i = 0, nc = mak4_count(cp); i < nc; i++) {
		e = mak4_at(cp, i);
		d = DT(e);
		wid = IDV(e);
		d->svis = NO;
		changed = 0;
		for (fr = 0, k = 0; k < nf && !fr; k++)
			if (mak4_u64v(mak4_get(mak4_at(frs, k), "window")) ==
			    wid)
				fr = mak4_at(frs, k);
		if (fr) {
			sc = mak4_double(mak4_get(fr, "scale"));
			cv = mak4_get(fr, "cell");
			if (POS(sc) && sc != d->ssc) {
				d->ssc = sc;
				d->dirty = YES;
			}
			cell = mak4_kind(cv, "NSString") ?
			               NSSizeFromString(cv) :
			               CGSizeZero;
			if (POS(cell.width) && POS(cell.height) &&
			    !CGSizeEqualToSize(cell, d->cell)) {
				d->cell = cell;
				d->dirty = YES;
			}
			d->pbd = d->rast;
			d->svis = mak4_flag(mak4_get(fr, "visible"));
			mak4_popup_layout_decode(fr, &pl);
			if ((isnan(pl.edge) != isnan(d->pedge)) ||
			    (!isnan(pl.edge) &&
			     fabs(pl.edge - d->pedge) > 0.5) ||
			    fabs(pl.spacing - d->psp) > 0.5)
				changed = 1;
			d->pedge = pl.edge;
			d->psp = pl.spacing;
			if (pl.has_frame && !mak4_empty_rect(pl.frame)) {
				if (!CGRectEqualToRect(pl.frame, d->pslot))
					changed = 1;
				d->pslot = pl.frame;
				if (d->lc || d->ret)
					mak4_status_lifecycle_place(
						mak4_ar(objc_loadWeakRetained(
							(id *)&DT(e)->item)),
						pl.frame);
				if (d->rast && !d->scene)
					vslot(d->root, dslot(e), NULL);
			}
			if (changed && mods) {
				id ks = MID(MID(mods, "keyEnumerator"),
				            "allObjects"),
				   mw;
				unsigned long mi, mn;
				for (mi = 0, mn = mak4_count(ks); mi < mn;
				     mi++)
					if (MSG1(id, mods, "objectForKey:", id,
					         ((mw = mak4_at(ks, mi)))) ==
					    e)
						mod_repin(mw);
			}
			if (!d->scene)
				setpdr(e, mak4_flag(mak4_get(fr, "drawn")));
		}
		if (!d->svis) {
			d->pbtn = 0;
			d->hov = NO;
			clear_pentry(e);
			setact(e, d->open);
		}
		if (!d->scene)
			mak4_status_model_show(d->root, d->svis);
		if (d->dirty)
			schedlay();
	}
	CFRelease(cp);
	mak4_status_banner_publish_slots();
}
static void
rstpx(int unb)
{
	unsigned long i, n;
	for (i = 0, n = mak4_count(ents); i < n; i++) {
		struct entry *d = DT(mak4_at(ents, i));
		if (!d->rast)
			continue;
		DS(&d->px_s);
		DS(&d->rel_s);
		d->dirty = YES;
		if (unb)
			d->pbd = NO;
	}
}
static int
prsc(id e, int sec)
{
	int armed;
	ptime = mak4_uptime();
	objc_storeWeak(&pentry, e);
	armed = mod_sw_arm(e);
	if (mak4_status_scene_press(DT(e)->root, sec))
		return 1;
	if (armed)
		mod_sw_flush(nil);
	clear_pentry(e);
	return 0;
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
	for (cp = mak4_copy(ents), i = 0, n = mak4_count(cp); i < n; i++) {
		e = mak4_at(cp, i);
		it = mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item));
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
		objc_storeWeak(&pentry, e);
		hd = e;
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
	CFRelease(cp);
	return rep;
}
static const char *
remin(const char *arg)
{
	id e, it;
	struct entry *d;
	struct mak4_status_input in;
	const char *ok;
	if (!mak4_status_input_parse(arg, &in))
		return "ERROR: malformed remote-input.\n";
	if (!inst || !(e = eby(EB_ID, 0, in.identity)) ||
	    (!(d = DT(e))->rast && !d->scene))
		return "ERROR: no such raster item.\n";
	ok = d->scene ? "PASS: scene input delivered.\n" :
	                "PASS: input delivered.\n";
	if (st_replay_dup(e, &in))
		return ok;
	if (mak4_popup_session_active(&st_sess) && e != st_cur_e &&
	    (d->scene ||
	     !MID(mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item)),
	          "menu"))) {
		if ((MASK(in.type) & M_DN) && d->svis) {
			unsigned long fl = in.hasflags ? in.flags :
			                                 MSG(unsigned long,
			                                     CLS("NSEvent"),
			                                     "modifierFlags");
			capture_st_replay(
				e,
				CGPointMake(d->pslot.origin.x + in.point.x,
				            d->pslot.origin.y + in.point.y),
				input_btn(in.type, in.button), fl, in.time);
			mak4_popup_session_cancel(&st_sess, 1);
			return ok;
		}
		if (st_replay.pending && st_replay.entry == e &&
		    (MASK(in.type) & M_UP))
			return ok;
	}
	if (!mak4_popup_session_active(&st_sess) && (MASK(in.type) & M_DN)) {
		objc_storeWeak(&st_in_e, e);
		st_in_btn = input_btn(in.type, in.button);
		st_in_ts = in.time;
		st_in_at = mak4_uptime();
	}
	if (d->scene) {
		int drop = 0;
		if (!d->svis)
			return "ERROR: status item is not visible.\n";
		if (!d->ap && (in.type == ENT || in.type == EXT))
			set_hov(e, in.type == ENT);
		else if (in.type == LD || in.type == RD) {
			d->pbtn = in.type == LD ? 1 : 2;
			if (!d->ap)
				setact(e, 1);
			drop = CGRectContainsPoint(
				       (CGRect){ CGPointZero, ECELL(d) },
				       in.point) &&
			       !prsc(e, in.type == RD);
		} else if (in.type == LU || in.type == RU)
			drop = 2;
		if (drop) {
			d->pbtn = 0;
			if (!d->ap)
				setact(e, d->hov || d->open);
			if (drop == 1)
				return "ERROR: scene action unavailable.\n";
		}
		return "PASS: scene input delivered.\n";
	}
	if (!(it = mak4_ar(objc_loadWeakRetained((id *)&DT(e)->item))) ||
	    !MB(it, "isVisible") || !d->svis)
		return "ERROR: status item is not visible.\n";
	deliv(e, in);
	return "PASS: input delivered.\n";
}
static int
retire_prev(void)
{
	void (^lv)(void) = (void (^)(void))mak4_assoc(
		NSApp, sel_registerName("mak4MenubarStatusRetire"));
	return !lv || lv == retblk ?
	               1 :
	               (lv(), mak4_assoc(NSApp,
	                                 sel_registerName(
						 "mak4MenubarStatusRetire")) !=
	                              (id)lv);
}
static void
set_module_hooks(void)
{
	Class mt = objc_getClass("ControlCenterApp.ModuleWindow"),
	      wc = objc_getClass("NSWindow"), bd, cabd, cs[3], bb;
	Method bm = class_getInstanceMethod(wc, sel_registerName(FTL));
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
	if (!mt || !bm || !is_sub(mt, wc) ||
	    !EQ(method_getTypeEncoding(bm), "v32@0:8{CGPoint=dd}16") ||
	    !addhooks_op(modhk, mt, mod_desc, MH_CNT, 0)) {
		mst = "unavailable";
		return;
	}
	mst = "on";
	mak4_assign((&mods), MC("NSMapTable", "weakToWeakObjectsMapTable"));
	bd = objc_getClass("_TtC16ControlCenterAppP33_"
	                   "5D5BD54480E468CC0ABEE6E4DF5CEC3613BentoBackdrop");
	cabd = objc_getClass("CABackdropLayer");
	if (bd && cabd && is_sub(bd, cabd) &&
	    class_getInstanceVariable(bd, "maskLayer") &&
	    addhooks_op(bdhk, bd, bd_desc, BH_CNT, 0) && !bds)
		mak4_assign((&bds), mak4_weakset());
	cs[0] = mt;
	cs[1] = objc_getClass("_TtC16ControlCenterApp15MenuCoordinator");
	cs[2] = objc_getClass(
		"_TtC16ControlCenterApp23MenuPositionCoordinator");
	bb = objc_getClass("_TtC16ControlCenterApp8BentoBox");
	if (cc_pad.ok || !mak4_symbol_uuid((const void *)mt, cc_uuid) ||
	    !dladdr((const void *)mt, &di) || !di.dli_fbase || !bb ||
	    !mak4_bind_ivars(cs, iv, 3))
		return;
	iv_ins = class_getInstanceVariable(cs[2], "shadowInsets");
	mi = iv_ins ? ivar_getOffset(iv_ins) :
	              *(const ptrdiff_t *)((const char *)di.dli_fbase +
	                                   0x95b068);
	wl = dlsym(RTLD_DEFAULT, "swift_weakLoadStrong");
	sr = dlsym(RTLD_DEFAULT, "swift_release");
	if (wo > 0 && mp > 0 && mm > 0 && mi > 0 &&
	    (size_t)mi + 32 <= class_getInstanceSize(cs[2]) && wl && sr)
		cc_pad = (struct cc_pad_meta){ 1,  cs[1], cs[2], bb, wo,
		                               mp, mm,    mi,    wl, sr };
}
static void
on_panel_note(int kind, id n)
{
	id o = MID(n, "object"), l;
	if (kind == 0 && !pxtr)
		aplay(o);
	else if (kind == 1 && !pxtr && mak4_kind(o, "NSString") &&
	         mak4_kind(((l = mak4_remote_decode(o))), "NSDictionary") &&
	         mak4_eq(mak4_get(l, "port"), mak4_remote_own_port()) &&
	         mak4_kind(mak4_get(l, "frames"), "NSArray"))
		aslay(mak4_get(l, "frames"));
	else if (kind == 2 && inst) {
		DP(&pxhost);
		mak4_status_retry_cancel(&pxret);
		rstpx(1);
		INVPUB();
	}
}
static void
on_win_note(int kind, id w, unsigned long ig)
{
	id me, hd;
	if (!inst || ig != gen)
		return;
	if (kind == 0) {
		int is_mod = IS(w, modhk[MH_TL].type), hold = 0;
		me = mods ? MSG1(id, mods, "objectForKey:", id, w) : nil;
		if (is_mod) {
			id hw = mak4_weak_load(mod_sw_wk);
			hold = mod_hold && hw && hw != w;
			if (mod_hold && (!hw || hw == w))
				mod_sw_flush(w);
			mak4_rel(hw);
			mod_pop_close(w, !hold);
		}
		if (mods)
			mak4_del(mods, w);
		expopen(me, NO);
		if (is_mod)
			mod_reset(w);
		return;
	}
	if (mods && IS(w, modhk[MH_TL].type)) {
		if (!mod_in && MB(w, "isVisible") &&
		    !MSG1(id, mods, "objectForKey:", id, w))
			mod_shown(w);
		else if (kind == 1 && !MB(w, "isVisible"))
			expopen(MSG1(id, mods, "objectForKey:", id, w), NO);
		return;
	}
	if (mak4_status_scene_window(w))
		return sdirty_cb();
	if (!IS(w, objc_getClass(SBW)) || mak4_has(rej, w))
		return;
	if (eby(EB_WN, w, 0))
		return schedlay();
	hd = (id)CFRetain(w);
	rl_run(^{
	  unsigned long bef;
	  if (inst && ig == gen && IS(hd, objc_getClass(SBW)) &&
	      !mak4_has(rej, hd) && !eby(EB_WN, hd, 0)) {
		  bef = mak4_count(ents), host(hd);
		  if (mak4_count(ents) != bef)
			  schedlay();
		  else if (MB(hd, "isVisible"))
			  mak4_add(rej, hd);
	  }
	  CFRelease(hd);
	});
}
static const char *
set_cmd(const char *path)
{
	static const struct mak4_hook_desc evd[EV_CNT] = {
		HK("NSEvent", "addGlobalMonitorForEventsMatchingMask:handler:",
		   "@32@0:8Q16@?24", 1, addmon),
		HK("NSEvent", "removeMonitor:", "v24@0:8@16", 1, remmon),
	},
	                                   shd[SH_CNT] = {
		HK("NSView", "setNeedsDisplay:", "v20@0:8B16", 0, v_nd),
		HK("NSView", "setNeedsDisplayInRect:", "v48@0:8" DRECT "16", 0,
		   v_ndr),
		HK("NSView", "lockFocus", "v16@0:8", 0, v_lock),
		HK("NSView", "unlockFocus", "v16@0:8", 0, v_unlock),
		HK("NSPopover", "showRelativeToRect:ofView:preferredEdge:",
		   "v64@0:8" DRECT "16@48Q56", 0, v_pop),
		HK("NSMenu", "popUpMenuPositioningItem:atLocation:inView:",
		   "B48@0:8@16{CGPoint=dd}24@40", 0, v_mpop),
		HK("NSStatusItem", "popUpStatusItemMenu:", "v24@0:8@16", 0,
		   popmenu),
		HK("NSStatusItem",
		   "drawStatusBarBackgroundInRect:withHighlight:",
		   "v52@0:8" DRECT "16B48", 0, ibg),
	};
	static const char *const pchs[3] = {
		"org.mak4.panel.status-layout",
		"org.mak4.panel.source-layout",
		"org.mak4.panel.status-request",
	};
	struct mak4_panel_config pn;
	const char *err, *te;
	id fl, pd, vl, sh, q = MC("NSOperationQueue", "mainQueue"),
			   nc = mak4_nc(), ks;
	id wn[4] = { NSWindowWillCloseNotification,
	             NSWindowDidChangeOcclusionStateNotification,
	             NSWindowDidMoveNotification,
	             NSWindowDidResizeNotification };
	unsigned long ig, j, kn;
	Class tim;
	Method tm;
	int i, nhcust, nhbtns, nrest = restr(), hot;
	fl = mak4_path_join(STR(path ? path : ""), "bar.json");
	if ((err = mak4_surface_validate_owner((pd = mak4_surface_read(fl, 0)),
	                                       0)))
		return err;
	hot = inst == 1 &&
	      (!mak4_assoc(NSApp,
	                   sel_registerName("mak4MenubarStatusRetire")) ||
	       mak4_assoc(NSApp,
	                  sel_registerName("mak4MenubarStatusRetire")) ==
	               (id)retblk);
	if (!retire_prev())
		return "ERROR: previous status runtime could not restore its "
		       "items.\n";
	pn = mak4_surface_config(pd);
	vl = mak4_get(pd, "windowlessButtons");
	nhcust = mak4_flag(mak4_get(pd, "customViews")),
	nhbtns = vl ? mak4_flag(vl) : 1;
	hot = hot && hcust == nhcust && hbtns == nhbtns && hrest == nrest;
	if (!hot && !restore(1))
		return "ERROR: native status restoration failed.\n";
	if (!mak4_work_area_notifications(
		    pn.location == MAK4_PANEL_LOCATION_TOP ? pn.thickness : 0))
		return "ERROR: native notification work area unavailable.\n";
	mak4_assign((&cfg), pd);
	pflt = pn.floating != 0;
	ploc = pn.location;
	if (hot) {
		if (role != 0) {
			if (role == 2)
				RETAG();
			mak4_status_compact_memory(1);
			return NULL;
		}
		mak4_status_scene_set_retire(1, sdirty_cb);
		for (j = 0, kn = mak4_count(ents); j < kn; j++)
			DT(mak4_at(ents, j))->has_mod_m = 0;
		for (ks = MID(MID(mods, "keyEnumerator"), "allObjects"), j = 0,
		    kn = mak4_count(ks);
		     j < kn; j++) {
			mak4_setassoc(mak4_at(ks, j), (&pmkey), nil);
			mod_sync_top_pad(mak4_at(ks, j), 0);
		}
		for (ks = MID(bds, "allObjects"), j = 0, kn = mak4_count(ks);
		     j < kn; j++)
			MV(mak4_at(ks, j), "setNeedsLayout");
		mak4_assign((&psurfs), 0);
		awid = -1;
		sdirty = 1;
		rstpx(0);
		layout();
		return NULL;
	}
	mak4_assign((&ents), mak4_arr());
	if (!prxs) {
		const void *pk = sel_registerName("mak4MenubarStatusProxies");
		if (!(sh = mak4_assoc(NSApp, pk))) {
			sh = MC("NSMutableSet", "set");
			mak4_setassoc(NSApp, pk, sh);
		}
		mak4_assign((&prxs), sh);
	}
	hcust = nhcust;
	hbtns = nhbtns;
	hrest = nrest;
	pright = awid = -1;
	pspc = 0;
	role = 0;
	if (!objc_getClass("ControlCenterApp.ModuleWindow") &&
	    !objc_getClass("ControlCenterApp.SystemBannerWindow") &&
	    !objc_getClass("SystemBannerUI.SystemBannerWindow")) {
		Class swc = objc_getClass(SBW);
		id ws = NSApp ? MID(NSApp, "windows") : 0;
		int any = 0;
		for (j = 0, kn = mak4_count(ws); j < kn && !any; j++)
			any = (swc && IS(mak4_at(ws, j), swc)) ||
			      mak4_status_scene_window(mak4_at(ws, j));
		if (!any)
			role = objc_getClass(DWIN) ? 2 :
			       objc_getClass("_TtC21NotificationCenterApp13Glo"
			                     "balMargin"
			                     "s") ?
			                             1 :
			                             0;
	}
	if (role == 1)
		goto finish;
	mak4_hook_table_install(evh, evd, EV_CNT);
	if (role == 2) {
		mak4_status_banner_install(blocal, bwalk);
		ag_on = 1;
		RETAG();
		goto finish;
	}
	for (i = pxtr ? 2 : 0; i < 3; i++)
		addobs(&pobs, mak4_dnc(), mak4_remote_channel(pchs[i]), 0, q,
		       ^(id n) {
			 on_panel_note(i, n);
		       });
	if ((tim = objc_getClass("TIMPrivate"))) {
		mak4_hook_admit(&timrh, "TIMPrivate",
		                "recreateMenu:", "v24@0:8@?16", 0, 0,
		                (IMP)tim_recreate);
		tm = class_getInstanceMethod(
			tim, sel_registerName("menuNeedsUpdate:"));
		if ((te = tm ? method_getTypeEncoding(tm) : NULL) &&
		    (EQ(te, "v24@0:8@16") || EQ(te, "v24@0:8@\"NSMenu\"16")))
			mak4_hook_admit(&timmh, "TIMPrivate",
			                "menuNeedsUpdate:", te, 0, 0,
			                (IMP)tim_needs);
	}
	if (!ancs)
		ancs = (id)CFRetain(mak4_weakmap());
	mak4_hook_table_install(sths, shd, SH_CNT);
	mak4_status_registration_hook();
	set_module_hooks();
	mak4_status_banner_install(blocal, bwalk);
	inst = 1;
	mak4_status_scene_set_retire(1, sdirty_cb);
	if (hbtns && !restr())
		mak4_status_lifecycle_hook(schedlay, hcust);
	notify_sdirty(&obs, nc,
	              NSApplicationDidChangeScreenParametersNotification, 0);
	notify_sdirty(&obs, mak4_ws_nc(),
	              NSWorkspaceActiveSpaceDidChangeNotification, 0);
	mak4_assign((&rej), mak4_weakset());
	ig = gen;
	if (objc_getClass(SBW))
		for (i = 0; i < 4; i++)
			addobs(&obs, nc, wn[i], 0, 0, ^(id n) {
			  on_win_note(i, MID(n, "object"), ig);
			});
	ag_on = objc_getClass(DWIN) != Nil;
	RETAG();
	adopt();
	layout();
finish:
	inst = 1,
	mak4_setassoc(NSApp, sel_registerName("mak4MenubarStatusRetire"),
	              ((id)retblk));
	mak4_status_compact_memory(1);
	return NULL;
}
static void
close_popups(void)
{
	clear_st_replay();
	mak4_popup_session_cancel(&st_sess, 1);
	close_pops(0);
	close_mods();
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
		return flush_popup_state(0), inst ? schedlay() : (void)0,
		       "PASS: owner publication retry scheduled.\n";
	if (EQ(cm, "remote-pixels-retry") ||
	    EQ(cm, "remote-pixels-retry-all")) {
		int all = EQ(cm, "remote-pixels-retry-all");
		idv = strtoull(ag, NULL, 10);
		for (i = 0, n = mak4_count(ents); inst && i < n; i++) {
			e = mak4_at(ents, i);
			d = DT(e);
			if (!d->rast || (!all && IDV(e) != idv))
				continue;
			DS(&d->px_s);
			d->dirty = YES;
			INVPUB();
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
		mak4_status_retry_cancel(&pxret);
		pright = -1;
		rstpx(1);
		if (inst) {
			flush_popup_state(0);
			INVPUB();
		}
		return "PASS: status pixel and control capabilities bound.\n";
	}
	if (EQ(cm, "remote-status-layout")) {
		aplay(STR(ag));
		return "PASS: panel layout applied.\n";
	}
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
	if (EQ(cm, "remote-popup-close")) {
		close_popups();
		return "PASS: status popups closed.\n";
	}
	if (EQ(cm, "remote-layout"))
		return mak4_kind(((fr = mak4_remote_decode(STR(ag)))),
		                 "NSArray") ?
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
		dispatch_sync_f(dispatch_get_main_queue(), &c, answer);
	rep = mak4_command_reply(
		"status",
		c.rep ? c.rep : "ERROR: status runtime returned no reply.\n");
	free(c.own);
	return rep;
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
	if (inst || pxtr || mak4_popup_session_active(&st_sess) || nmons ||
	    obs || pobs || sobs || scobs || ninerts || clk_tmr || clk_susp ||
	    kcls || mod_hold || mod_sw_tmr || mod_sw_wk)
		return 0;
	for (i = 0; i < 4; i++)
		if (ph_tmrs[i].tmr)
			return 0;
	mak4_status_compact_cancel();
	unhookall(1);
	for (i = 0; i < SH_CNT; i++)
		if (sths[i].method || (i < EV_CNT && evh[i].method) ||
		    (i < MH_CNT && modhk[i].hooked) ||
		    (i < BH_CNT && bdhk[i].hooked))
			return 0;
	if (timrh.method || timmh.method || bds || pops ||
	    !mak4_popup_session_ready(&st_sess) || st_cur_e || st_cur_m ||
	    st_pend_e || st_pend_m || st_replay.entry || st_replay.pending ||
	    !mak4_native_events_remove() || !mak4_popup_anchor_clear() ||
	    e_live || a_live || !mak4_status_agent_ready() ||
	    !mak4_status_banner_ready() || !mak4_status_model_ready())
		return 0;
	if (prxs) {
		pool = objc_autoreleasePoolPush();
		n = (size_t)snprintf(pfx, sizeof(pfx), "%s_",
		                     STATUS_CLASS_NAME);
		all = MID(prxs, "allObjects");
		tot = mak4_count(all);
		if (tot && !(ls = malloc(tot * sizeof(*ls)))) {
			objc_autoreleasePoolPop(pool);
			return 0;
		}
		for (k = 0; k < tot; k++)
			if (!strncmp(class_getName(
					     (Class)(t = mak4_at(all, k))),
			             pfx, n)) {
				ls[cnt++] = (Class)t;
				MV1(prxs, "removeObject:", id, t);
			}
		mak4_assign((&prxs), 0);
		objc_autoreleasePoolPop(pool);
		for (i = 0; i < cnt; i++)
			objc_disposeClassPair(ls[i]);
		if (tot)
			free(ls);
	}
	if (mak4_assoc(NSApp, sel_registerName("mak4MenubarStatusRetire")) ==
	    (id)retblk)
		mak4_setassoc(NSApp,
		              sel_registerName("mak4MenubarStatusRetire"), 0);
	e_cls ? objc_disposeClassPair(e_cls) : (void)0,
		a_cls ? objc_disposeClassPair(a_cls) : (void)0;
	e_cls = a_cls = Nil;
	e_off = 0;
	mak4_assign((&ancs), 0);
	mak4_assign((&ents), 0);
	mak4_assign((&rej), 0);
	mak4_assign((&cfg), 0);
	mak4_assign((&psurfs), 0);
	mak4_assign((&ppop_msg), 0);
	DS(&sctx);
	free(rts);
	free(mons);
	rts = NULL;
	mons = NULL;
	nrt = crt = nmons = cmons = 0;
	mak4_status_lifecycle_clear();
	return 1;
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
