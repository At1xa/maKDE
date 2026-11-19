#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <libproc.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach/mach.h>
#include <mach/vm_purgable.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <ptrauth.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
struct _malloc_zone_t;
extern size_t malloc_zone_pressure_relief(struct _malloc_zone_t *, size_t);
#include "../inject/calls.h"
#include "../menubar/arm64-match.h"
#include "../menubar/image-uuid.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "dock-objc.h"
#include "import-page.h"
#include "minimize-target.h"
#include "retire.h"
#define SMASK 0x098003feu
#define NBH 35
#define NQH 27
#define EVOO "v32@0:8@16@24"
#define EVOQO "v40@0:8@16q24@32"
#define EVPTR "v24@0:8^{_SLSTransaction=}16"
#define EUI "v28@0:8@16I24"
#define EOP "v32@0:8@16" EPSN "24"
#define FL_SW (ivar_getTypeEncoding(fl_iv)[0] == 0)
#define TOK(t) ((t) && (!RESP((t), "valid") || MSG(U8, (t), "valid")))
#define ORIG(i, fn) ((fn)imp_s[i].orig)
#define IVP(iv) ((char *)dock + ivar_getOffset(iv))
#define CACHE(r) memcpy(IVP(br_iv), &(CGRect[1]){ r }[0], sizeof(CGRect))
#define SIV(iv, v) memcpy(IVP(iv), &(id[1]){ v }[0], sizeof(id))
#define EVQ(b, body)                                                 \
        MV1(b, "accessingLockedEventQueue:", void (^)(id), ^(id q) { \
          body;                                                      \
        })
#define BS(s, e, f) { s, e, (IMP)(f) }
#define SWD(o) ((struct swd *)((char *)(o) + sw_off))
#define BSKIP (LOAD(bmuted) && self == dock)
#define SWID()                                          \
        ((dock && MID(dock, "window")) ?                \
                 MSG(U32, MID(dock, "window"), "wid") : \
                 0u)
#define ISSTR(x) ((x) && CFGetTypeID(x) == CFStringGetTypeID())
#define RV(c, v) \
        if (c)   \
        return (v)
#define CT(c)  \
        if (c) \
        continue
#define RB(msg)                       \
        do {                          \
                Z(err, *err = (msg)); \
                goto rb;              \
        } while (0)
#define BAR_SHOWN(v)                                \
        (MV1(dock, "setFBarWindowShown:", U8, (v)), \
         MV1(dock, "setFBarWindowNeedsToBeShown:", U8, (v)))
typedef uintptr_t UP;
typedef int (*reg_f)(U32, U32, void *);
typedef int (*mon_f)(U32, U32);
typedef int (*rct_f)(U32, CGRect, int, int);
typedef int (*bc_f)(U32, const void *, U32);
typedef void (*wv_sd_f)(id, SEL, U32, double, double, U32);
typedef struct {
	id layer;
	const void *witness;
} FloorEx;
typedef struct {
	unsigned long location, length;
} BarRng;
typedef id (*FloorInit)(int64_t, __attribute__((swift_context)) id)
	__attribute__((swiftcall));
struct fctx {
	U8 updated;
	U32 flags;
};
struct ahook {
	IMP orig;
	Method method;
	Class meta;
};
struct imps {
	void *orig, *saved, **slot;
};
struct swd {
	Psn psn;
	id label, bid, url;
};
static id dock, nreg, sw_tiles, *wv_slot, *dh_slot;
static void *ereg;
static Class fl_cls, win_cls, sep_cls, sw_cls, dh_cls, lbl_cls;
static FloorInit fl_init;
static const void *fl_wit;
static Ivar fl_iv, br_iv, bo_iv, bw_iv, swp_iv;
static ptrdiff_t sw_off;
static U32 (*conn)(void), mcid, nmask, wv_did, wv_ori;
static int (*ord_w)(U32, U32, int, U32), (*getm)(U32, U32 *),
	(*ordin)(U32, U32, U8 *), (*newereg)(void **), (*relreg)(void *),
	(*setwprop)(U32, U32, CFStringRef, CFTypeRef);
static void (*getdock)(U32, CGRect *, int *, int *), (*trust)(U32, int);
static U8 (*asnparts)(CFTypeRef, unsigned *, unsigned *);
static CFArrayRef (*runapps)(int, CFIndex, const void **, const void **);
static CFDictionaryRef (*appinfo)(int, CFTypeRef, CFTypeRef);
static const void **apptype, **fgtype;
static CFStringRef *dnamek, *bpathk;
static int cmask, act, bmuted, shown0, nrsn, nori, bar_ori, ret, wv_has,
	dh_invalidated, dh_stubbed, lbl_ok, mta_ok, imp_stuck;
static const void *mta_lr[4];
static unsigned mta_n;
static double wv_cur, wv_max;
static dispatch_source_t compact_timer;
static pthread_mutex_t mlk = PTHREAD_MUTEX_INITIALIZER,
		       flk = PTHREAD_MUTEX_INITIALIZER;
static unsigned long tiles, regs, rects, nheld, sw_live;
static CGRect nrect, lrect;
static struct mkd_hook fh[2], wv_h, q_hooks[NQH], bar_s[NBH], sw_h[4];
static struct ahook hook_s[9];
static Method bar_ms[NBH], sw_ms[4];
static struct imps imp_s[4];
static id
bar_iv(Ivar iv)
{
	id v = nil;
	memcpy(&v, IVP(iv), 8);
	return v;
}
static void
rel_ereg(void)
{
	void *er;
	LK(mlk);
	er = ereg;
	ereg = 0;
	UL(mlk);
	Z(er && relreg, relreg(er));
}
static id
fl_get(void)
{
	FloorEx e;
	return FL_SW ? (memcpy(&e, IVP(fl_iv), 16), e.layer) : bar_iv(fl_iv);
}
static void
fl_set(id l)
{
	FloorEx e;
	if (!FL_SW) {
		SIV(fl_iv, l);
		return;
	}
	memcpy(&e, IVP(fl_iv), 16);
	e.layer = l;
	Z(fl_wit, e.witness = fl_wit);
	memcpy(IVP(fl_iv), &e, 16);
}
static id
refusealloc(id s UN, SEL c UN, void *z UN)
{
	ENT;
	__atomic_add_fetch(&tiles, 1, __ATOMIC_RELAXED);
	LV;
	return nil;
}
#define DH(nm, rt, args, sk, tb, n, fn, call, def)           \
        static rt nm args                                    \
        {                                                    \
                IMP o;                                       \
                rt r = def;                                  \
                ENT;                                         \
                if (!(sk) && (o = dock_hook_orig(tb, n, s))) \
                        r = ((fn)o)call;                     \
                return LV, r;                                \
        }
#define DHV(nm, args, sk, tb, n, fn, call)                   \
        static void nm args                                  \
        {                                                    \
                IMP o;                                       \
                ENT;                                         \
                if (!(sk) && (o = dock_hook_orig(tb, n, s))) \
                        ((fn)o) call;                        \
                LV;                                          \
        }
DH(bar_i, UP, (id self, SEL s, UP a, UP b, UP c), BSKIP, bar_s, NBH,
   UP (*)(id, SEL, UP, UP, UP), (self, s, a, b, c), 0)
DHV(bar_rect, (id self, SEL s, CGRect r), BSKIP, bar_s, NBH,
    void (*)(id, SEL, CGRect), (self, s, r))
DHV(bar_dd, (id self, SEL s, double a, double b), BSKIP, bar_s, NBH,
    void (*)(id, SEL, double, double), (self, s, a, b))
DH(bar_grect, CGRect, (id self, SEL s), BSKIP, bar_s, NBH, CGRect (*)(id, SEL),
   (self, s), CGRectZero)
DH(bar_qq, U64, (id self, SEL s, U64 a), BSKIP, bar_s, NBH,
   U64 (*)(id, SEL, U64), (self, s, a), a)
DH(q_i, UP, (id self, SEL s, UP a, UP b, UP c, UP d), LOAD(act), q_hooks, NQH,
   UP (*)(id, SEL, UP, UP, UP, UP), (self, s, a, b, c, d), 0)
DHV(q_ls, (id self, SEL s, int n, double t, id data, id asn), LOAD(act),
    q_hooks, NQH, void (*)(id, SEL, int, double, id, id),
    (self, s, n, t, data, asn))
DHV(q_attn, (id self, SEL s, double dur, id q), LOAD(act), q_hooks, NQH,
    void (*)(id, SEL, double, id), (self, s, dur, q))
DH(q_mouse, U8, (id self, SEL s, id h, CGPoint pt, U8 allow), LOAD(act),
   q_hooks, NQH, U8 (*)(id, SEL, id, CGPoint, U8), (self, s, h, pt, allow), 0)
static id
q_dh_init(id self, SEL s)
{
	IMP o;
	Class sup;
	id r;
	ENT;
	r = LOAD(act) ? (dh_stubbed = 1,
	                 (sup = class_getSuperclass(object_getClass(self))) ?
	                         MSUPER(id, self, sup, s) :
	                         nil) :
	    (o = dock_hook_orig(q_hooks, NQH, s)) ?
	                ((id (*)(id, SEL))o)(self, s) :
	                self;
	return LV, r;
}
static int
mcap(U32 mask, void *reg, int hr, void **eo)
{
	id prev = nil;
	int sup, keep;
	Z(hr, MT((id)reg)), LK(mlk), sup = LOAD(act);
	keep = !sup || !cmask || ((mask & SMASK) && (!hr || reg));
	if (keep)
		Z(hr, (prev = nreg, nreg = (id)reg)), nmask = mask, cmask = 1;
	else if (hr)
		prev = (id)reg;
	Z(sup, __atomic_add_fetch(&regs, 1, __ATOMIC_RELAXED));
	Z(eo && (*eo = sup ? ereg : 0), CFRetain(*eo));
	return UL(mlk), MR(prev), sup;
}
static const struct dock_method_hook bspecs[NBH] = {
	BS("makeDirty", EV, bar_i),
	DOCK_FLOOR_HOOKS(bar_rect, bar_i, bar_i, bar_i, bar_i, bar_i),
	BS("floorFrame", ERECT "16@0:8", bar_grect),
	BS("setFloorGlobalSeparatorPosition:recentPosition:", "v32@0:8d16d24",
	   bar_dd),
	BS("addFloorRecentSeparator", EV, bar_i),
	BS("removeFloorRecentSeparator", EV, bar_i),
	BS("insertFloorIntoSuperlayer:atIndex:", "v32@0:8@16q24", bar_i),
	BS("trashTile", EO, bar_i),
	BS("desktopTile", EO, bar_i),
	BS("separatorTile", EO, bar_i),
	BS("continuityTile", EO, bar_i),
	BS("dummyTile", EO, bar_i),
	BS("addTile:forReason:", EVOO, bar_i),
	BS("insertTile:atIndex:forReason:", EVOQO, bar_i),
	BS("replaceTileAtIndex:withTile:forReason:", "v40@0:8q16@24@32",
	   bar_i),
	BS("moveTileIdenticalTo:toIndex:forReason:", EVOQO, bar_i),
	BS("removeTileAtIndex:forReason:", "v32@0:8q16@24", bar_i),
	BS("removeTilesAtIndexes:forReason:", EVOO, bar_i),
	BS("removeTilesIdenticalTo:forReason:", EVOO, bar_i),
	BS("addRecentSeparatorAtIndexIfNecessary:", "Q24@0:8Q16", bar_qq),
	BS("updateDigTrackingRects", EV, bar_i),
	BS("updateDigTrackingRectsDeferred", EV, bar_i),
	BS("showAllWindowsWithTransaction:", EVPTR, bar_i),
	BS("showAllWindowsIfNecessaryWithTransaction:", EVPTR, bar_i),
	BS("handleDockEventShowContinuityTile:", "v24@0:8^{?=BI}16", bar_i)
};
static const char qsp[] =
	"0DOCKFileTile\0_initalizeDockExtra:\0" EVO "\0"
	"0DOCKWindowTile\0_drawWithParentTile:\0" EVO "\0"
	"2Tile\0_setWantsAttention:eventQueue:\0v32@0:8d16@24\0"
	"3DockBarMouseEventHandler\0_mouseEnterHelper:location:"
	"allowSwitchingBetweenDisplays:\0B44@0:8@16{CGPoint=dd}24B40\0"
	"4_TtC8DockCore20DockHelperConnection\0init\0" EO
	"\0000\0_handleLaunchNotification:data:\0v28@0:8i16@20"
	"\0000\0appDidBecomeUnresponsive:psn:\0" EOP
	"\0000\0appDidStopBeingUnresponsive:psn:\0" EOP
	"\0000\0accentColorDidChange:\0" EVO "\0000\0startAutoShow\0" EV
	"\0000\0startAutoShowAndShowAllWindows\0" EV
	"\0000\0startAutoHide\0" EV "\0000\0startFishing\0" EV
	"\0000DockBarMouseEventHandler\0handleMouseEvent:type:\0" EUI
	"\0000DockBarScrollWheelEventHandler\0handleScrollWheelEvent:type:"
	"\0" EUI
	"\0000DockBarGestureEventHandler\0handleGestureEvent:type:\0" EUI
	"\0000DockNotificationCenterBadgeConnection\0_handleDockBadgeSet:"
	"\0" EVO "\0000ASContinuityController\0bestAppSuggestionChanged:\0" EVO
	"\0000DockExtraManager\0listDidChange:\0" EVO "\0000DockExtraManager"
	"\0dockExtraForEnvironment:url:context:delegate:\0"
	"@48@0:8@16@24@32@40\0000DOCKLabelLayer\0attach:\0" EVO "\0";
static const char qls[] =
	"ApplicationHidden\0ApplicationShown\0"
	"ApplicationWantsAttentionChanged\0ApplicationProgressChanged\0"
	"TerminatedByTALChanged\0NotificationsTerminated\0";
static const char bgetters[] =
	"window\0windowCopy\0tileDragWindow\0display\0space\0"
	"backgroundEventsController\0labelLayer\0writeTimer\0tiles\0"
	"tilesToDelete\0freeTiles\0miniWindowTiles\0recentSeparatorTile\0";
static const char tsetters[] =
	"setTrashTile:\0setDesktopTile:\0setSeparatorTile:\0"
	"setContinuityTile:\0setDummyTile:\0setRecentSeparatorTile:\0"
	"setMenuTile:\0setRollTile:\0setCurrentDraggedTile:\0"
	"setCurrentSprungTile:\0setCurrentOverTile:\0setPressScaleTile:\0"
	"setExternalFishTile:\0setAppsDockletTile:\0";
static int
mreg(U32 cid, U32 m, void *reg)
{
	void *er = 0;
	int r;
	ENT;
	r = cid == mcid && mcap(m, reg, 1, &er) ?
	            ORIG(0, reg_f)(cid, m & ~SMASK, er) :
	            ORIG(0, reg_f)(cid, m, reg);
	Z(er, CFRelease(er));
	LV;
	return r;
}
static int
monly(U32 cid, U32 m)
{
	int r;
	ENT;
	r = ORIG(1, mon_f)(cid,
	                   cid == mcid && mcap(m, 0, 0, 0) ? (m & ~SMASK) : m);
	LV;
	return r;
}
static int
pubrect(U32 cid, CGRect r, int rsn, int ori)
{
	int rc = 0;
	if (ENT, LOAD(act) && cid == mcid) {
		__atomic_add_fetch(&rects, 1, __ATOMIC_RELAXED);
		LK(mlk);
		nrect = r;
		nrsn = rsn;
		nori = ori;
		UL(mlk);
		CACHE(CGRectZero);
	} else
		rc = ORIG(2, rct_f)(cid, r, rsn, ori);
	LV;
	return rc;
}
static int
bcast(U32 code, const void *d, U32 sz)
{
	int r;
	return ENT,
	       r = LOAD(act) && code == 0x4b1 ? 0 : ORIG(3, bc_f)(code, d, sz),
	       LV, r;
}
static const struct {
	const char *n;
	void *r;
} ispecs[4] = { { "CGSSetBackgroundEventMaskAndShape", (void *)mreg },
                { "CGSSetBackgroundEventMask", (void *)monly },
                { "SLSSetDockRectWithOrientation", (void *)pubrect },
                { "CGSPostBroadcastNotification", (void *)bcast } };
static FloorInit
res_fl_init(Class cls, const U32 *lo, const U32 *hi)
{
	Method m = mkd_method(cls,
	                       "initWithEnvironment:spaces:"
	                       "processUIModeManager:minimizedWindowList:",
	                       "@48@0:8@16@24@32@40", 0);
	const U32 *th, *bd, *p, *tgt;
	const void *str;
	FloorEx e;
	unsigned i, j;
	RV(!m || !lo || (memcpy(&e, IVP(fl_iv), 16), !(fl_wit = e.witness)),
	   0);
	str = ptrauth_strip((void *)fl_wit, ptrauth_key_asda);
	th = ptrauth_strip((void *)MIMP(m), ptrauth_key_asia);
	RV(!th || th < lo || th >= hi, 0);
	for (i = 0; i < 64 && th + i < hi; i++) {
		if (th[i] == 0xd65f03c0u || th[i] == 0xd65f0fffu)
			break;
		CT(!(bd = mkd_arm64_bl(&th[i])) || bd < lo || bd + 7 > hi);
		for (j = 0; j < 1024 && bd + j + 7 <= hi; j++) {
			ptrdiff_t go;
			p = bd + j;
			CT((p[0] & 0xfc000000u) != 0x94000000u ||
			   (p[1] & 0x9f00001fu) != 0x90000008u ||
			   (p[2] & 0xffc003ffu) != 0xf9400108u ||
			   (p[3] & 0xfffffc1fu) != 0x8b080009u ||
			   (p[4] & 0x9f00001fu) != 0x90000008u ||
			   (p[5] & 0xffc003ffu) != 0x91000108u ||
			   p[6] != 0xa9002120u);
			memcpy(&go, (const void *)mkd_arm64_adrp_ldr64(&p[1]),
			       sizeof(go));
			RV(go == ivar_getOffset(fl_iv) &&
			           (const void *)mkd_arm64_adrp_add(&p[4]) ==
			                   str &&
			           (tgt = mkd_arm64_bl(&p[0])) >= lo &&
			           tgt < hi,
			   (FloorInit)ptrauth_sign_unauthenticated(
				   (void *)tgt, ptrauth_key_asia, 0));
		}
	}
	return 0;
}
static void
wv_setdock(id self, SEL s, U32 did, double cur, double max, U32 ori)
{
	wv_sd_f o = (wv_sd_f)wv_h.original;
	int sup;
	ENT;
	LK(mlk);
	wv_did = did;
	wv_ori = ori;
	wv_cur = cur;
	wv_max = max;
	wv_has = 1;
	UL(mlk);
	sup = LOAD(act);
	Z(o, o(self, s, did, sup ? 0.0 : cur, sup ? 0.0 : max, ori));
	LV;
}
static void
wv_apply(int zero)
{
	wv_sd_f o = (wv_sd_f)wv_h.original;
	U32 did = 0, ori = 0;
	double cur = 0, mx = 0, wc = 0;
	int has = 0;
	if (!o || !wv_slot || !*wv_slot)
		return;
	Z(zero, (did = MSG(U32, MID(dock, "display"), "identifier"),
	         ori = (U32)bar_ori,
	         wc = (bar_ori == 2 || bar_ori == 0) ? lrect.size.height :
	                                               lrect.size.width));
	LK(mlk);
	zero ? (Z(!wv_has, (wv_did = did, wv_ori = ori, wv_cur = wv_max = wc,
	                    wv_has = 1)),
	        has = 1) :
	       (did = wv_did, ori = wv_ori, cur = wv_cur, mx = wv_max,
	        has = wv_has);
	UL(mlk);
	Z(has, o(*wv_slot,
	         SR("setDockInfoWithDisplayID:currentInset:"
	            "maximumInset:orientation:"),
	         did, cur, mx, ori));
}
static void
dh_reset(int restore)
{
	id fresh, old;
	if (restore && dh_slot && (dh_invalidated || dh_stubbed) && dh_cls &&
	    (fresh = MID(MID((id)dh_cls, "alloc"), "init"))) {
		old = __atomic_exchange_n(dh_slot, fresh, __ATOMIC_ACQ_REL);
		Z(old, MR(old));
	}
	dh_cls = Nil;
	dh_slot = 0;
	dh_invalidated = dh_stubbed = 0;
}
static void
dock_compact_mem(void)
{
	static void (*ca_blk)(void), (*ca_col)(int);
	static int ca_res;
	int st = 0;
	if (!ca_res) {
		ca_blk = dlsym(RTLD_DEFAULT, "CABackingStoreCollectBlocking");
		Z(!ca_blk, ca_blk = dlsym(RTLD_DEFAULT,
		                          "_CABackingStoreCollectBlocking"));
		ca_col = dlsym(RTLD_DEFAULT, "CARenderCollect");
		ca_res = 1;
	}
	ca_blk ? ca_blk() : Z(ca_col, ca_col(1));
	vm_purgable_control(mach_task_self(), 0, VM_PURGABLE_PURGE_ALL, &st);
	malloc_zone_pressure_relief(NULL, 0);
}
static void
dock_compact_cancel_cb(void *ctx UN)
{
	LV;
}
static void
dock_compact_cancel(void)
{
	if (compact_timer) {
		dispatch_source_cancel(compact_timer);
		dispatch_release(compact_timer);
		compact_timer = 0;
	}
}
static void
dock_compact_cb(void *ctx UN)
{
	Z(LOAD(act), dock_compact_mem());
	dock_compact_cancel();
}
id
dock_bar_retain(void)
{
	Class tc = GC("DOCKInstallTransaction"), bc = GC("DockBar"),
	      hc = GC("DockAnimationThread");
	id sn, rows, num, t, b = nil;
	unsigned long n, i;
	RV(!mkd_method(tc, "dockContents", EO, 0) ||
	           !mkd_method(tc, "tileForIdentifer:", "@20@0:8i16", 0) ||
	           !mkd_method(bc, "animationThread", EO, 0) ||
	           !mkd_method(hc, "delegate", EO, 0),
	   nil);
	for (sn = MID(tc, "new"), rows = MID(sn, "dockContents"), i = 0,
	    n = mkd_count(rows);
	     i < n && !b; i++) {
		CT(!(num = mkd_get(mkd_at(rows, i), "id")));
		t = MSG1(id, sn, "tileForIdentifer:", int,
		         MSG(int, num, "intValue"));
		Z(mkd_method(object_getClass(t), "dock", EO, 0) &&
		                  object_getClass((b = MID(t, "dock"))) ==
		                          bc &&
		                  MID(MID(b, "animationThread"), "delegate") ==
		                          b ?
		          (MT(b), 0) :
		          1,
		  b = nil);
	}
	MR(sn);
	return b;
}
#define SWG(nm, rt, ex)                 \
        static rt nm(id s UN, SEL c UN) \
        {                               \
                return (ex);            \
        }
SWG(sw_psn, Psn *, &SWD(s)->psn)
SWG(sw_lbl, id, SWD(s)->label)
SWG(sw_bid, id, SWD(s)->bid)
SWG(sw_prg, float, -1.0f)
SWG(sw_sti, int64_t, 0)
SWG(sw_exp, U8, 1)
static id
sw_alloc(Class c, const char *s, id a)
{
	id o = a ? MID((id)c, "alloc") : nil;
	SEL sel;

	if (!o)
		return nil;
	sel = sel_registerName(s);
	if (mkd_responds_sel(o, sel))
		return MSG1_SEL(id, o, sel, id, a);
	MR(o);
	return nil;
}
static id
sw_img(id self, SEL c UN, U8 *ug, id *fl)
{
	struct swd *d = SWD(self);
	Class ic = GC("ISIcon"), dc = GC("ISImageDescriptor");
	id icon, desc, img = nil;
	CGImageRef cg = 0;
	Z(ug, *ug = 0), Z(fl, *fl = nil);
	RV(!ic || !dc ||
	           (!(icon = sw_alloc(ic, "initWithURL:", d->url)) &&
	            !(icon = sw_alloc(ic,
	                              "initWithBundleIdentifier:", d->bid))),
	   nil);
	desc = MID((id)dc, "alloc"),
	desc = RESP(desc, "initWithSize:scale:") ?
	               MSG2(id, desc, "initWithSize:scale:", CGSize,
	                    CGSizeMake(128, 128), double, 2) :
	               (MR(desc), nil);
	Z(desc && RESP(icon, "prepareImageForDescriptor:"),
	  img = MSG1(id, icon, "prepareImageForDescriptor:", id, desc));
	Z(img && RESP(img, "CGImage") &&
	          (cg = MSG(CGImageRef, img, "CGImage")),
	  cg = (CGImageRef)CFAutorelease(CGImageRetain(cg)));
	return MR(desc), MR(icon), (id)cg;
}
static void
sw_dealloc(id self, SEL c)
{
	struct swd *d = SWD(self);
	MR(d->label), MR(d->bid), mkd_rel(d->url);
	d->label = d->bid = d->url = nil;
	MSUPER(void, self, GC("NSObject"), c);
	__atomic_sub_fetch(&sw_live, 1, __ATOMIC_ACQ_REL);
}
static void
dispose_sw_cls_locked(void)
{
	if (sw_cls && !__atomic_load_n(&sw_live, __ATOMIC_ACQUIRE)) {
		objc_disposeClassPair(sw_cls);
		sw_cls = Nil;
		sw_off = 0;
	}
}
static id
sw_str(CFDictionaryRef info, const void *k)
{
	CFTypeRef v = info && k ? CFDictionaryGetValue(info, k) : 0;
	return ISSTR(v) ? (id)CFRetain(v) : nil;
}
static const U32 *
find_objc_stub(const U32 *slo, const U32 *shi, SEL want)
{
	const U32 *p;
	if (!slo || !want)
		return 0;
	for (p = slo; p + 6 <= shi; p += 8) {
		SEL *slot;
		CT((p[0] & 0x9f00001fu) != 0x90000001u ||
		   (p[1] & 0xffc003ffu) != 0xf9400021u);
		slot = (SEL *)mkd_arm64_adrp_ldr64(p);
		RV(slot && *slot && sel_isEqual(*slot, want), p);
	}
	return 0;
}
static void
res_mta_lrs(const U32 *tlo, const U32 *thi)
{
	static const U32 *cached_tlo, *cached_thi;
	static unsigned cached_n;
	static const void *cached_lr[4];
	unsigned long ssz = 0;
	const uint8_t *st;
	const U32 *slo, *shi, *ts, *ms, *p;
	unsigned n = 0, j;
	if (tlo && tlo == cached_tlo && thi == cached_thi) {
		memcpy(mta_lr, cached_lr, sizeof(mta_lr));
		STORE(mta_n, cached_n);
		return;
	}
	st = getsectiondata((const void *)_dyld_get_image_header(0), "__TEXT",
	                    "__objc_stubs", &ssz);
	STORE(mta_n, 0);
	if (!tlo || !st || ssz < 32)
		return;
	slo = (const U32 *)st, shi = (const U32 *)(st + (ssz & ~3UL));
	ts = find_objc_stub(slo, shi, SR("tiles"));
	ms = find_objc_stub(slo, shi, SR("fMinimizeToApp"));
	if (!ts || !ms)
		return;
	for (p = tlo; p < thi; p++) {
		CT(mkd_arm64_bl(p) != ts);
		for (j = 1; j <= 160 && p + j < thi; j++)
			if (mkd_arm64_bl(p + j) == ms) {
				if (n >= 4)
					return;
				mta_lr[n++] = (const void *)(p + 1);
				break;
			}
	}
	memcpy(cached_lr, mta_lr, sizeof(cached_lr));
	cached_n = n;
	cached_tlo = tlo;
	cached_thi = thi;
	STORE(mta_n, n);
}
static int
is_mta_lr(const void *lr)
{
	unsigned i, n = LOAD(mta_n);
	for (i = 0; i < n; i++)
		RV(mta_lr[i] == lr, 1);
	return 0;
}
static id
mta_tiles(void)
{
	CFArrayRef apps;
	CFIndex i, n;
	id arr = nil, t;
	Psn psn;
	RV(!runapps || !asnparts || !apptype || !fgtype, nil);
	RV(!(apps = runapps(-2, 1, apptype, fgtype)), nil);
	n = CFArrayGetCount(apps);
	LK(mlk);
	if (LOAD(act) && sw_cls && n > 0 &&
	    (arr = MSG1(id, CLS("NSMutableArray"), "arrayWithCapacity:",
	                unsigned long, (unsigned long)n)))
		for (i = 0; i < n; i++) {
			CFTypeRef a = CFArrayGetValueAtIndex(apps, i);
			CT(!a || !asnparts(a, &psn.high, &psn.low) ||
			   !(t = class_createInstance(sw_cls, 0)));
			__atomic_add_fetch(&sw_live, 1, __ATOMIC_ACQ_REL);
			SWD(t)->psn = psn;
			MV1(arr, "addObject:", id, t), MR(t);
		}
	UL(mlk);
	return CFRelease(apps), arr;
}
static id
bar_tiles(id self, SEL s)
{
	IMP o = sw_h[0].original;
	const void *lr = ptrauth_strip(__builtin_return_address(0),
	                               ptrauth_key_return_address);
	id arr = nil;
	ENT;
	if (self == dock && LOAD(act)) {
		if (pthread_main_np() && sw_tiles)
			return LV, sw_tiles;
		if (mta_ok && is_mta_lr(lr) && mkd_minimize_active() &&
		    MSG(U8, dock, "fMinimizeToApp") && (arr = mta_tiles()))
			return LV, arr;
	}
	arr = o ? ((id (*)(id, SEL))o)(self, s) : nil;
	return LV, arr;
}
struct sw_call_ctx {
	IMP o;
	id self;
	SEL s;
	uintptr_t a, b;
};
static void
sw_call_work(void *raw)
{
	struct sw_call_ctx *c = raw;
	((void (*)(id, SEL, uintptr_t, uintptr_t))c->o)(c->self, c->s, c->a,
	                                                c->b);
}
static void
sw_wrap(id self, SEL s, uintptr_t a, uintptr_t b)
{
	id prev = sw_tiles, procs, arr, t;
	void *pool = 0;
	IMP o = dock_hook_orig(sw_h + 1, 3, s);
	struct sw_call_ctx sc = { o, self, s, a, b };
	unsigned long i, n;
	ENT;
	if (!LOAD(act) || !pthread_main_np() || prev || !self || !swp_iv ||
	    !sw_cls)
		goto call;
	pool = objc_autoreleasePoolPush();
	if (!(n = mkd_count((procs = object_getIvar(self, swp_iv)))) ||
	    !(arr = MSG1(id, CLS("NSMutableArray"),
	                 "arrayWithCapacity:", unsigned long, n)))
		goto call;
	for (i = 0; i < n; i++) {
		CFTypeRef asn = (CFTypeRef)mkd_at(procs, i), p;
		CFDictionaryRef info;
		Psn psn;
		struct swd *d;
		if (!asn || !asnparts(asn, &psn.high, &psn.low) ||
		    !(t = class_createInstance(sw_cls, 0)))
			continue;
		__atomic_add_fetch(&sw_live, 1, __ATOMIC_ACQ_REL);
		d = SWD(t), d->psn = psn;
		if ((info = appinfo ? appinfo(-2, asn, 0) : 0)) {
			d->label = sw_str(info, dnamek ? *dnamek : 0);
			Z(!d->label,
			  d->label = sw_str(info, kCFBundleNameKey));
			d->bid = sw_str(info, kCFBundleIdentifierKey);
			p = bpathk && *bpathk ?
			            CFDictionaryGetValue(info, *bpathk) :
			            0;
			Z(ISSTR(p), d->url = (id)CFURLCreateWithFileSystemPath(
					    0, (CFStringRef)p, 0, 1));
			CFRelease(info);
		}
		MV1(arr, "addObject:", id, t), MR(t);
	}
	sw_tiles = mkd_count(arr) ? arr : nil;
call:
	Z(o, mkd_try(sw_call_work, &sc));
	Z(pool, (sw_tiles = prev, objc_autoreleasePoolPop(pool))), LV;
}
static const struct dock_method_hook sw_specs[4] = {
	BS("tiles", EO, bar_tiles), BS("show:", EVB, sw_wrap),
	BS("bezelIconList:handleKeyboardEvent:", EVOO, sw_wrap),
	BS("_performAction", EV, sw_wrap)
};
static int
arr_has(id a, id x)
{
	unsigned long i, n = mkd_count(a);
	for (i = 0; x && i < n; i++)
		RV(mkd_at(a, i) == x, 1);
	return 0;
}
static void
rest_prefs(CFStringRef key, int mode, id rsn)
{
	CFPropertyListRef list =
		CFPreferencesCopyAppValue(key, CFSTR("com.apple.dock"));
	CFIndex lim, i;
	int64_t mx;
	int sep = 0;
	if (!list || CFGetTypeID(list) != CFArrayGetTypeID())
		return Z(list, CFRelease(list));
	lim = CFArrayGetCount((CFArrayRef)list);
	Z(mode == 1 && (mx = MSG(int64_t, dock, "showRecentCount")) > 0 &&
	          mx < lim,
	  lim = (CFIndex)mx);
	for (i = 0; i < lim; i++) {
		CFTypeRef it = CFArrayGetValueAtIndex((CFArrayRef)list, i);
		id t, sp;
		CT(!it || CFGetTypeID(it) != CFDictionaryGetTypeID());
		if (mode == 2) {
			id ot = MSG4(id, dock,
			             "createOtherTileFromPlist:isStatic:"
			             "differentLocalization:anyStaticsEver:",
			             id, (id)it, U8, 0, U8, 0, U8, 0);
			Z(ot && TOK(ot),
			  MV2(dock, "addTile:forReason:", id, ot, id, rsn));
			continue;
		}
		t = MSG6(id, dock,
		         "createAppTileFromPlist:isStatic:"
		         "differentLocalization:anyStaticsEver:"
		         "regionCodeChanged:systemHiddenChanged:",
		         id, (id)it, U8, 0, U8, 0, U8, 0, U8, 0, U8, 0);
		CT(!TOK(t));
		if (mode == 1 && !sep) {
			sp = MID(dock, "recentSeparatorTile");
			Z(!sp && (sp = MSG1(id,
			                    MSG1(id, (id)sep_cls,
			                         "allocWithZone:", void *, 0),
			                    "initWithDock:", id, dock)),
			  (MV1(dock, "setRecentSeparatorTile:", id, sp),
			   MR(sp)));
			Z(MID(dock, "recentSeparatorTile") &&
			          TOK(MID(dock, "recentSeparatorTile")),
			  MV2(dock, "addTile:forReason:", id,
			      MID(dock, "recentSeparatorTile"), id, rsn));
			MV(dock, "addFloorRecentSeparator");
			sep = 1;
		}
		Z(mode == 1 && RESP(t, "setIsRecent:"),
		  MV1(t, "setIsRecent:", U8, 1));
		MV2(dock, "addTile:forReason:", id, t, id, rsn);
	}
	CFRelease(list);
}
static int
publish(CGRect r, int rsn, int ori)
{
	struct {
		float x, y, w, h;
		int rsn, ori;
	} d = {
		r.origin.x, r.origin.y, r.size.width, r.size.height, rsn, ori
	};
	ORIG(3, bc_f)(0x4b1, &d, sizeof(d));
	return ORIG(2, rct_f)(mcid, r, rsn, ori);
}
#define LC_RET()                                                     \
        (LOAD(act) && !bar_iv(bw_iv) && !fl_get() &&                 \
         !MID(dock, "windowCopy") && !MID(dock, "tileDragWindow") && \
         !mkd_count(dock ? MID(dock, "tiles") : nil))
static void
lc_restore(void)
{
	CGRect r;
	int rsn, ori, bori, show_win;
	U32 wid, did, rmask;
	CFArrayRef apps;
	id rr = STR("mkd-restore"), d, w, f, ly, sp, mini, cur, sep, rreg, bg,
	   lbl;
	unsigned long n, i, si;
	CFIndex ai, an;
	Class tx;
	if (!act)
		return;
	dock_compact_cancel();
	LK(mlk);
	r = nrect;
	rsn = nrsn;
	ori = nori;
	bori = bar_ori;
	UL(mlk);
	mkd_hook_remove(&wv_h);
	mkd_hook_table_remove(q_hooks, NQH);
	for (i = 0; i < 9; i++)
		method_setImplementation(hook_s[i].method, hook_s[i].orig);
	STORE(mta_n, 0);
	mta_ok = 0;
	sw_tiles = nil;
	mkd_hook_table_remove(sw_h, 4);
	mkd_hook_table_remove(bar_s + 1, NBH - 1);
	tx = dock_tx(Nil, 0);
	d = MID(dock, "display");
	did = MSG(U32, d, "identifier");
	Z(lbl_ok && lbl_cls && !MID(dock, "labelLayer") && d &&
	          (lbl = MSG2(
			   id,
			   MSG1(id, (id)lbl_cls, "allocWithZone:", void *, 0),
			   "initWithOrientation:display:", int64_t,
			   (int64_t)bori, id, d)),
	  (MV1(dock, "setLabelLayer:", id, lbl), MR(lbl)));
	lbl_cls = Nil;
	lbl_ok = 0;
	if ((w = MSG5(id, MSG1(id, (id)win_cls, "allocWithZone:", void *, 0),
	              "initWithFrame:connection:display:tags:level:", CGRect,
	              MSG(CGRect, d, "screenBoundsIncludingMenuBar"), U32,
	              mcid, U32, did, U64, 0x20000000000ULL, int, 0x14))) {
		SIV(bw_iv, w);
		ly = MID(w, "layer");
		wid = MSG(U32, w, "wid");
		Z(RESP(ly, "setAllowsGroupBlending:"),
		  MV1(ly, "setAllowsGroupBlending:", U8, 0));
		Z(wid && trust, trust(wid, 1));
		Z(wid && setwprop,
		  setwprop(mcid, wid, CFSTR("kCGSWindowTitle"),
		           CFSTR("Dock")));
		Z((sp = MID(dock, "space")) && wid,
		  (MV2(sp, "addWindow:usingConnection:", U32, wid, U32, mcid),
		   MV(sp, "show")));
		f = FL_SW ? (fl_init ? fl_init((int64_t)bori,
		                               MSG1(id, (id)fl_cls,
		                                    "allocWithZone:", void *,
		                                    0)) :
		                       nil) :
		            MID((id)fl_cls, "new");
		Z(f,
		  (fl_set(f),
		   MV2(dock, "insertFloorIntoSuperlayer:atIndex:", id, ly,
		       int64_t, 0),
		   MV(dock, "activateFloor"),
		   MV1(dock, "setFloorOrientation:", int64_t, (int64_t)bori)));
	}
	Z(MID(dock, "desktopTile") && TOK(MID(dock, "desktopTile")),
	  MV2(dock, "addTile:forReason:", id, MID(dock, "desktopTile"), id,
	      rr));
	rest_prefs(CFSTR("persistent-apps"), 0, rr);
	Z(MSG(U8, dock, "showRecents"),
	  rest_prefs(CFSTR("recent-apps"), 1, rr));
	Z(MID(dock, "separatorTile") && TOK(MID(dock, "separatorTile")),
	  MV2(dock, "addTile:forReason:", id, MID(dock, "separatorTile"), id,
	      rr));
	rest_prefs(CFSTR("persistent-others"), 2, rr);
	mini = MID(dock, "miniWindowTiles");
	cur = MID(dock, "tiles");
	for (i = 0, n = mkd_count(mini); i < n; i++)
		Z(!arr_has(cur, mkd_at(mini, i)),
		  MV2(dock, "addTile:forReason:", id, mkd_at(mini, i), id,
		      rr));
	Z(MID(dock, "trashTile") && TOK(MID(dock, "trashTile")),
	  MV2(dock, "addTile:forReason:", id, MID(dock, "trashTile"), id, rr));
	if ((apps = runapps(-2, 1, apptype, fgtype))) {
		cur = MID(dock, "tiles");
		n = mkd_count(cur);
		sep = MID(dock, "separatorTile");
		for (si = 0; si < n && mkd_at(cur, si) != sep; si++)
			;
		for (ai = 0, an = CFArrayGetCount(apps); ai < an; ai++) {
			CFTypeRef a = CFArrayGetValueAtIndex(apps, ai);
			Psn p, *c;
			int has = 0;
			unsigned long cn = mkd_count(cur);
			for (asnparts(a, &p.high, &p.low), i = 0;
			     !has && i < cn; i++) {
				id t = mkd_at(cur, i);
				has = RESP(t, "psn") &&
				      (c = MSG(Psn *, t, "psn")) &&
				      c->high == p.high && c->low == p.low;
			}
			Z(!has, si = (unsigned long)MSG5(
					unsigned long long, dock,
					"addProcessForASN:separatorIndex:"
					"updateDirect:atLaunch:isLocked:",
					CFTypeRef, a, unsigned long long, si,
					U8, 0, U8, 1, U8, 0));
		}
		CFRelease(apps);
	}
	for (i = 0, n = mkd_count(mini); i < n; i++) {
		id t = mkd_at(mini, i);
		Z(RESP(t, "render"), MV(t, "render"));
	}
	mkd_hook_remove(&bar_s[0]);
	STORE(bmuted, 0);
	Z(tx, dock_tx(tx, 1));
	CACHE(r);
	LK(mlk);
	for (i = 0; i < 4; i++) {
		if (!imp_s[i].slot)
			continue;
		if (import_page_write(imp_s[i].slot, imp_s[i].saved))
			STORE(imp_stuck, 1);
		else
			imp_s[i].slot = 0;
	}
	rmask = nmask;
	rreg = nreg;
	nreg = nil;
	cmask = 0;
	STORE(act, 0);
	dispose_sw_cls_locked();
	UL(mlk);
	rel_ereg();
	Z(rmask || rreg, ORIG(0, reg_f)(mcid, rmask, rreg));
	MR(rreg);
	Z(rmask && (bg = MID(dock, "backgroundEventsController")) &&
	          RESP(bg, "setMaskWithCachedShape:"),
	  MV1(bg, "setMaskWithCachedShape:", U32, rmask));
	show_win = shown0 ||
	           !CFPreferencesGetAppBooleanValue(
			   CFSTR("autohide"), CFSTR("com.apple.dock"), NULL);
	Z(show_win && (wid = SWID()), ord_w(mcid, wid, 1, 0));
	BAR_SHOWN((U8)show_win);
	MV(dock, "updateDigTrackingRects");
	publish(r, rsn, ori);
	wv_apply(0);
	wv_slot = 0;
	wv_has = 0;
	dh_reset(1);
}
static int
retire_bind_contracts(Class cls, const U32 *tlo, const U32 *thi,
                      const char **err)
{
	static const char hsp[] =
		"DOCKFileTile\0initWithDock:psn:url:bookmark:\0@48@0:8@16" EPSN
		"24@32@40\0DOCKProcessTile\0"
		"initWithDock:psn:url:bookmark:name:\0@56@0:8@16" EPSN
		"24@32@40@48\0DOCKFolderTile\0"
		"initWithDock:plist:GUID:isStatic:differentLocalization:"
		"anyStaticsEver:regionCodeChanged:systemHiddenChanged:\0"
		"@56@0:8@16@24I32B36B40B44B48B52\0DOCKURLTile\0"
		"initWithDock:url:label:GUID:\0@44@0:8@16@24@32I40\0"
		"DOCKSpacerTile\0initWithDock:\0@24@0:8@16\0"
		"DOCKSmartFolderTile\0initWithDock:plist:\0@32@0:8@16@24\0"
		"DOCKScreenSharingTile\0initWithDock:plist:\0@32@0:8@16@24\0"
		"DockWindowCopy\0initWithDock:\0@24@0:8@16\0TileDragWindow\0"
		"initWithFrame:tile:display:press:\0@80@0:8" ERECT
		"16@48@56{DOCKTilePress=dd}64\0";
	static const char syms[] =
		"CGSMainConnectionID\0CGSOrderWindow\0"
		"CGSGetBackgroundEventMask\0CGSWindowIsOrderedIn\0"
		"CGSNewEmptyRegion\0CGSReleaseRegion\0"
		"_LSCopyMatchingApplicationsWithItems\0"
		"_LSASNExtractHighAndLowParts\0_kLSApplicationTypeKey\0"
		"_kLSApplicationForegroundTypeKey\0"
		"_LSCopyApplicationInformation\0_kLSDisplayNameKey\0"
		"_kLSBundlePathKey\0SLSWindowSetTrustedForObscuring\0"
		"CGSSetWindowProperty\0SLSGetDockRectWithOrientation\0";
	static const struct mkd_ivar_desc ivs[3] = {
		{ 0, "fLastBarRect", "{CGRect=", 8, &br_iv, 0 },
		{ 0, "barOrientation", "q", 0, &bo_iv, 0 },
		{ 0, "window", "@", 1, &bw_iv, 0 }
	};
	static const char rq[] =
		"0setWindowCopy:\0" EVO "\0000setTileDragWindow:\0" EVO
		"\0000setWriteTimer:\0" EVO
		"\0000fTileGUIDS\0^{__CFSet=}16@0:8"
		"\0000setFBarWindowShown:\0" EVB
		"\0000setFBarWindowNeedsToBeShown:\0" EVB
		"\0000showRecents\0B16@0:8\0000showRecentCount\0q16@0:8\0000"
		"createAppTileFromPlist:isStatic:differentLocalization:"
		"anyStaticsEver:regionCodeChanged:systemHiddenChanged:\0"
		"@44@0:8@16B24B28B32B36B40\0000createOtherTileFromPlist:"
		"isStatic:differentLocalization:anyStaticsEver:\0"
		"@36@0:8@16B24B28B32\0000addProcessForASN:separatorIndex:"
		"updateDirect:atLaunch:isLocked:\0Q44@0:8@16Q24B32B36B40\0001"
		"wid\0I16@0:8\0001layer\0" EO
		"\0001initWithFrame:connection:display:tags:level:\0@68@0:"
		"8" ERECT
		"16I48I52Q56i64\0002screenBoundsIncludingMenuBar\0" ERECT
		"16@0:8\0002identifier\0I16@0:8\0003"
		"addWindow:usingConnection:\0v24@0:8I16I20\0003show\0" EV
		"\0004initWithDock:\0@24@0:8@16\0005"
		"setMaskWithCachedShape:\0v20@0:8I16\0";
	void *spts[16] = { &conn,    &ord_w,  &getm,     &ordin,
	                   &newereg, &relreg, &runapps,  &asnparts,
	                   &apptype, &fgtype, &appinfo,  &dnamek,
	                   &bpathk,  &trust,  &setwprop, &getdock };
	Class cal = GC("CALayer"), ac = GC("ASAppSwitcher"), tg[6];
	const char *e, *miss, *p, *s, *en;
	id fl;
	unsigned i;

	for (p = hsp, i = 0; i < 9; i++, p = en + strlen(en) + 1) {
		Class hc = GC(p);
		s = p + strlen(p) + 1;
		en = s + strlen(s) + 1;
		if (!mkd_method(hc, s, en, 0))
			F(s);
		hook_s[i].meta = object_getClass((id)hc);
		hook_s[i].method =
			class_getClassMethod(hc, SR("allocWithZone:"));
		if (!hook_s[i].method ||
		    strcmp(method_getTypeEncoding(hook_s[i].method),
		           "@24@0:8^{_NSZone=}16"))
			F("Dock allocator unavailable");
		hook_s[i].orig = MIMP(hook_s[i].method);
	}
	fl_iv = GIV(cls, "floorLayer");
	e = fl_iv ? ivar_getTypeEncoding(fl_iv) : 0;
	win_cls = GC("WALayerKitWindow");
	sep_cls = GC("DOCKSeparatorTile");
	if (!e || (e[0] != '@' && e[0]) || !mkd_bind_ivars(&cls, ivs, 3) ||
	    !win_cls || !sep_cls || !(fl = fl_get()) ||
	    (cal && !ISK(fl, cal)) || !ISK(bar_iv(bw_iv), win_cls) || !SWID())
		F("Dock window contract unavailable");
	fl_cls = object_getClass(fl);
	fl_init = 0;
	fl_wit = 0;
	if (FL_SW && !(fl_init = res_fl_init(cls, tlo, thi)))
		F("ModernFloorLayer init unavailable");
	for (i = 0; i < 4; i++) {
		if (!(imp_s[i].orig = dlsym(RTLD_DEFAULT, ispecs[i].n)) ||
		    !(imp_s[i].slot = import_page_find_slot(imp_s[i].orig)))
			F("Dock import unavailable");
		imp_s[i].saved = *imp_s[i].slot;
	}
	for (p = syms, i = 0; i < 16; i++, p += strlen(p) + 1) {
		void *sym = dlsym(RTLD_DEFAULT, p);
		if (!sym && i < 10)
			F("Dock restore symbol unavailable");
		memcpy(spts[i], &sym, sizeof(sym));
	}
	tg[0] = cls;
	tg[1] = win_cls;
	tg[2] = object_getClass(MID(dock, "display"));
	tg[3] = object_getClass(MID(dock, "space"));
	tg[4] = sep_cls;
	tg[5] = GC("BackgroundEventsController");
	if ((miss = dock_methods(cls, bspecs, NBH, bar_ms)))
		F(miss);
	for (i = 0; i < 2; i++)
		for (p = i ? tsetters : bgetters; *p; p += strlen(p) + 1)
			if (!mkd_method(cls, p, i ? EVO : EO, 0))
				F("DockBar method unavailable");
	if (!dock_chk_methods(tg, rq))
		F("DockBar method unavailable");
	swp_iv = ac ? GIV(ac, "_processes") : 0;
	e = swp_iv ? ivar_getTypeEncoding(swp_iv) : 0;
	if (!(sw_ms[0] =
	              mkd_method(cls, sw_specs[0].sel, sw_specs[0].enc, 0)) ||
	    !ac || !e || e[0] != '@' ||
	    dock_methods(ac, sw_specs + 1, 3, sw_ms + 1))
		F("Dock switcher contract unavailable");
	return 0;
}

static int
retire_create_switcher_class(const char **err)
{
	static const char swms[] =
		"psn\0^" EPSN "16@0:8\0label\0" EO "\0bundleIdentifier\0" EO
		"\0progress\0f16@0:8\0screenTimeRestriction\0q16@0:8\0"
		"supportsExpose\0B16@0:8\0getImage:glassCompositingFilter:\0"
		"@32@0:8^B16^@24\0dealloc\0" EV "\0";
	IMP ims[8] = {
		(IMP)sw_psn, (IMP)sw_lbl, (IMP)sw_bid, (IMP)sw_prg,
		(IMP)sw_sti, (IMP)sw_exp, (IMP)sw_img, (IMP)sw_dealloc
	};
	Class base = GC("NSObject"), tc = GC("Tile"), sc = Nil, pv;
	Ivar liv, dv;
	size_t end, pad;
	char penc[16];
	const char *p, *en;
	unsigned i;

	if ((pv = GC("MKDSwitcherTile"))) {
		if (pv == sw_cls &&
		    __atomic_load_n(&sw_live, __ATOMIC_ACQUIRE))
			return 0;
		objc_disposeClassPair(pv);
		if (pv == sw_cls) {
			sw_cls = Nil;
			sw_off = 0;
		}
	}
	liv = tc ? GIV(tc, "_layer") : 0;
	end = liv ? (size_t)ivar_getOffset(liv) + 8 : 0;
	pad = end > 0x68 ? end - 8 : 0x60;
	snprintf(penc, sizeof(penc), "[%zuc]", pad);
	sw_cls = Nil;
	if (!base ||
	    !(sc = objc_allocateClassPair(base, "MKDSwitcherTile", 0)) ||
	    !class_addIvar(sc, "_pad", pad, 3, penc) ||
	    !class_addIvar(sc, "_data", sizeof(struct swd), 3, "{?=II@@@}"))
		goto sw_bad;
	for (p = swms, i = 0; i < 8; i++, p = en + strlen(en) + 1) {
		en = p + strlen(p) + 1;
		if (!mkd_class_method(sc, p, ims[i], en))
			goto sw_bad;
	}
	objc_registerClassPair(sc);
	if (!(dv = GIV(sc, "_data")) ||
	    (size_t)(sw_off = ivar_getOffset(dv)) < pad + 8) {
sw_bad:
		if (sc)
			objc_disposeClassPair(sc);
		sw_off = 0;
		F("Dock switcher contract unavailable");
	}
	sw_cls = sc;
	return 0;
}

static void
retire_hook_optional_subsystems(Class cls, const U32 *tlo, const U32 *thi)
{
	IMP qims[5] = { (IMP)q_i, (IMP)q_ls, (IMP)q_attn, (IMP)q_mouse,
	                (IMP)q_dh_init };
	Class wvc;
	Method wvm;
	const char *p, *s, *en;
	char lsn[96];
	unsigned i;

	wv_slot = 0;
	wv_has = 0;
	mta_ok = mkd_method(cls, "fMinimizeToApp", "B16@0:8", 0) != 0;
	if (mta_ok)
		res_mta_lrs(tlo, thi);
	wvc = GC("_TtC8DockCore8WVExpose");
	wvm = wvc ? mkd_method(wvc,
	                       "setDockInfoWithDisplayID:currentInset:"
	                       "maximumInset:orientation:",
	                       "v40@0:8I16d20d28I36", 0) :
	            0;
	if (wvm) {
		static const U32 *wv_tlo, *wv_thi;
		static id *wv_cached;
		const U32 *up;
		id *sl = 0, *u;
		mkd_hook_install(&wv_h, wvm, (IMP)wv_setdock);
		if (tlo && tlo == wv_tlo && thi == wv_thi) {
			sl = wv_cached;
		} else {
			for (up = tlo;
			     tlo && thi - tlo >= 14 && up <= thi - 14; up++) {
				if ((up[0] & 0x9f00001fu) != 0x90000008u ||
				    (up[1] & 0xffc003ffu) != 0x91000108u ||
				    up[2] != 0xf9400113u ||
				    up[8] != 0xaa0003e2u ||
				    up[9] != 0xaa1303e0u ||
				    up[10] != 0x4ea81d00u ||
				    up[11] != 0x4ea91d21u ||
				    up[12] != 0xaa1403e3u ||
				    (up[13] & 0xfc000000u) != 0x94000000u)
					continue;
				if (!(u = (id *)mkd_arm64_adrp_add(up)) ||
				    sl) {
					sl = 0;
					break;
				}
				sl = u;
			}
			wv_tlo = tlo;
			wv_thi = thi;
			wv_cached = sl;
		}
		if (sl && *sl && object_getClass(*sl) == wvc)
			wv_slot = sl;
	}
	lbl_cls = GC("DOCKLabelLayer");
	lbl_ok =
		mkd_method(cls, "setLabelLayer:", EVO, 0) && lbl_cls &&
		mkd_method(lbl_cls,
		           "initWithOrientation:display:", "@32@0:8q16@24", 0);
	dh_cls = GC("_TtC8DockCore20DockHelperConnection");
	dh_slot = 0;
	dh_invalidated = dh_stubbed = 0;
	if (dh_cls && tlo && (wvm = mkd_method(dh_cls, "helper", EO, 0))) {
		const U32 *th =
			ptrauth_strip((void *)MIMP(wvm), ptrauth_key_asia);
		id *sl;
		if (th && th >= tlo + 6 && th < thi && th[-4] == 0xca1e07d0u &&
		    th[-3] == 0xb6f00050u && th[-2] == 0xd4388e20u &&
		    (sl = (id *)mkd_arm64_adrp_ldr64(th - 6)) &&
		    (!*sl || object_getClass(*sl) == dh_cls))
			dh_slot = sl;
	}
	for (p = qsp, i = 0; *p; i++, p = en + strlen(en) + 1) {
		s = p + strlen(p) + 1;
		en = s + strlen(s) + 1;
		mkd_hook_admit(&q_hooks[i], p[1] ? p + 1 : "DockBar", s, en, 0,
		               0, qims[(unsigned char)*p - '0']);
	}
	for (p = qls; *p; i++, p += strlen(p) + 1) {
		snprintf(lsn, sizeof(lsn),
		         "handle%sNotification:time:data:asn:", p);
		mkd_hook_admit(&q_hooks[i], "DockBar", lsn,
		               "v44@0:8i16d20@28@36", 0, 0, (IMP)q_ls);
	}
}

static void
retire_terminate_dock_helpers(void)
{
	char path[PROC_PIDPATHINFO_MAXSIZE];
	struct proc_bsdinfo bi;
	pid_t self = getpid(), *pids;
	uid_t uid = geteuid();
	int nb, np, k, ln;

	if (dh_slot) {
		id old = __atomic_load_n(dh_slot, __ATOMIC_ACQUIRE);
		if (old && object_getClass(old) == dh_cls) {
			id co = nil;
			old = __atomic_exchange_n(dh_slot, nil,
			                          __ATOMIC_ACQ_REL);
			if (old) {
				if (!rd_iv(old, "connection", &co, sizeof(co),
				           0) &&
				    co && RESP(co, "invalidate"))
					MV(co, "invalidate");
				dh_invalidated = 1;
				MR(old);
			}
		}
	}
	nb = proc_listallpids(0, 0);
	np = nb + 64;
	if (nb <= 0 || !(pids = malloc((size_t)np * sizeof(*pids))))
		return;
	nb = proc_listallpids(pids, np * (int)sizeof(*pids));
	if (nb > np)
		nb = np;
	for (k = 0; k < nb; k++) {
		if (pids[k] <= 1 || pids[k] == self ||
		    proc_pidinfo(pids[k], PROC_PIDTBSDINFO, 0, &bi,
		                 (int)sizeof(bi)) != (int)sizeof(bi) ||
		    bi.pbi_uid != uid || strcmp(bi.pbi_comm, "DockHelper"))
			continue;
		ln = proc_pidpath(pids[k], path, (uint32_t)sizeof(path));
		if (ln >= 11 && !memcmp(path + ln - 11, "/DockHelper", 11))
			kill(pids[k], SIGTERM);
	}
	free(pids);
}

static int
lc_retire(const char **err)
{
	Class cls = object_getClass(dock), ic = GC("NSIndexSet"), tx, szc;
	const char *p;
	id fl, tmr, cur, mini, snap, lbl, w;
	const U32 *tlo = 0, *thi = 0;
	size_t tcnt = 0;
	unsigned long n;
	const U32 *txt = 0;
	unsigned i, imp_n = 0;
	U32 mask, wid;
	void *er = 0, *pool;
	U8 sh = 1;
	int mlkd = 0;
	CFTypeRef guids;

	if (act)
		return 0;
	if (mkd_main_image_text(NULL, &txt, &tcnt) && tcnt >= 7) {
		tlo = txt;
		thi = txt + tcnt;
	}
	if (retire_bind_contracts(cls, tlo, thi, err) ||
	    retire_create_switcher_class(err))
		return -1;
	retire_hook_optional_subsystems(cls, tlo, thi);

	mcid = conn();
	if (newereg(&er) || !er)
		RB("cannot allocate empty Dock region");
	LK(mlk);
	ereg = er;
	UL(mlk);
	if ((wid = SWID()))
		ordin(mcid, wid, &sh);
	shown0 = wid ? sh : 0;
	bar_ori = (int)*(int64_t *)IVP(bo_iv);
	memcpy(&lrect, IVP(br_iv), sizeof(CGRect));
	nrect = lrect;
	nori = bar_ori;
	nrsn = !EQ(nrect, CGRectZero) && shown0;
	if (getdock) {
		CGRect sr = { { INFINITY, INFINITY }, { 0, 0 } };
		int srs = INT_MIN, sor = INT_MIN;
		getdock(mcid, &sr, &srs, &sor);
		if (isfinite(sr.origin.x + sr.origin.y + sr.size.width +
		             sr.size.height) &&
		    sr.size.width >= 0 && sr.size.height >= 0 &&
		    srs != INT_MIN && sor != INT_MIN) {
			nrect = sr;
			nrsn = srs;
			nori = sor;
		}
	}
	for (i = 0; i < 4; i++, imp_n++)
		if (import_page_redirect(imp_s[i].slot, ispecs[i].r, 0))
			RB("cannot write Dock import page");
	if (getm(mcid, &mask))
		RB("cannot read Dock edge mask");
	MV1(MID(dock, "backgroundEventsController"),
	    "setMaskWithCachedShape:", U32, mask);
	LK(mlk);
	mlkd = 1;
	if (!cmask || ORIG(0, reg_f)(mcid, nmask & ~SMASK, ereg))
		RB("cannot clear Dock edge region");
	if (publish(CGRectZero, 0, nori)) {
		ORIG(0, reg_f)(mcid, nmask, nreg);
		publish(nrect, nrsn, nori);
		RB("cannot clear Dock geometry");
	}
	__atomic_store_n(&tiles, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&regs, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&rects, 0, __ATOMIC_RELAXED);
	UL(mlk);
	mlkd = 0;

	pool = objc_autoreleasePoolPush();
	tmr = MID(dock, "writeTimer");
	cur = MID(dock, "tiles");
	mini = MID(dock, "miniWindowTiles");
	snap = cur ? MID(cur, "copy") : nil;
	if (tmr) {
		dispatch_source_cancel((dispatch_source_t)tmr);
		MV1(dock, "setWriteTimer:", id, nil);
	}
	STORE(bmuted, 1);
	mkd_hook_install(&bar_s[0], bar_ms[0], bspecs[0].rep);
	for (i = 0, n = mkd_count(snap); i < n; i++) {
		id t = mkd_at(snap, i);
		if (!arr_has(mini, t) && RESP(t, "willBeRemovedFromDock"))
			MV(t, "willBeRemovedFromDock");
		if (RESP(t, "removeLayer"))
			MV(t, "removeLayer");
	}
	if (n && ic &&
	    class_respondsToSelector(object_getClass((id)ic),
	                             SR("indexSetWithIndexesInRange:")))
		MV2(dock, "removeTilesAtIndexes:forReason:", id,
		    MSG1(id, (id)ic, "indexSetWithIndexesInRange:", BarRng,
		         ((BarRng){ 0, n })),
		    id, STR("mkd-retire"));
	MR(snap);
	MV(MID(dock, "tilesToDelete"), "removeAllObjects");
	MV(MID(dock, "freeTiles"), "removeAllObjects");
	guids = MSG(CFTypeRef, dock, "fTileGUIDS");
	if (guids && CFGetTypeID(guids) == CFSetGetTypeID())
		CFSetRemoveAllValues((CFMutableSetRef)guids);
	if ((lbl = MID(dock, "labelLayer"))) {
		if (RESP(lbl, "detach"))
			MV(lbl, "detach");
		if (lbl_ok) {
			if (RESP(lbl, "removeFromSuperlayer"))
				MV(lbl, "removeFromSuperlayer");
			MV1(dock, "setLabelLayer:", id, nil);
		}
	}
	for (p = tsetters; *p; p += strlen(p) + 1)
		MSG1_SEL(void, dock, sel_registerName(p), id, nil);
	dock_hooks_set(bar_s + 1, bar_ms + 1, bspecs + 1, NBH - 1, 1);
	sw_tiles = nil;
	dock_hooks_set(sw_h, sw_ms, sw_specs, 4, 1);
	for (i = 0; i < 9; i++) {
		SEL sl = SR("allocWithZone:");
		if (!class_addMethod(hook_s[i].meta, sl, (IMP)refusealloc,
		                     method_getTypeEncoding(hook_s[i].method)))
			method_setImplementation(hook_s[i].method,
			                         (IMP)refusealloc);
		hook_s[i].method = class_getInstanceMethod(hook_s[i].meta, sl);
	}
	STORE(act, 1);
	tx = dock_tx(Nil, 0);
	retire_terminate_dock_helpers();
	if ((fl = fl_get())) {
		MV(fl, "removeFromSuperlayer");
		fl_set(nil);
		MR(fl);
	}
	MV1(dock, "setWindowCopy:", id, nil);
	MV1(dock, "setTileDragWindow:", id, nil);
	if ((w = bar_iv(bw_iv))) {
		ord_w(mcid, MSG(U32, w, "wid"), 0, 0);
		SIV(bw_iv, nil);
		MR(w);
	}
	BAR_SHOWN(0);
	wv_apply(1);
	CACHE(CGRectZero);
	if (tx)
		dock_tx(tx, 1);
	if ((szc = GC("ECSizedIconImageCache")) &&
	    mkd_method(object_getClass((id)szc), "removeAllCacheItems", EV, 0))
		MV((id)szc, "removeAllCacheItems");
	objc_autoreleasePoolPop(pool);
	dock_compact_mem();
	dock_compact_cancel();
	if ((compact_timer =
	             dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                                    dispatch_get_main_queue()))) {
		ENT;
		dispatch_source_set_timer(compact_timer,
		                          dispatch_time(0, 1500000000LL),
		                          DISPATCH_TIME_FOREVER, 50000000ULL);
		dispatch_source_set_event_handler_f(compact_timer,
		                                    dock_compact_cb);
		dispatch_source_set_cancel_handler_f(compact_timer,
		                                     dock_compact_cancel_cb);
		dispatch_resume(compact_timer);
	}
	return 0;
rb:
	STORE(mta_n, 0);
	mta_ok = 0;
	if (mlkd)
		UL(mlk);
	mkd_hook_table_remove(q_hooks, NQH);
	dh_reset(0);
	lbl_cls = Nil;
	lbl_ok = 0;
	mkd_hook_remove(&wv_h);
	wv_slot = 0;
	wv_has = 0;
	for (i = 0; i < imp_n; i++) {
		if (import_page_write(imp_s[i].slot, imp_s[i].saved))
			STORE(imp_stuck, 1);
		else
			imp_s[i].slot = 0;
	}
	LK(mlk);
	MR(nreg);
	nreg = nil;
	cmask = 0;
	dispose_sw_cls_locked();
	UL(mlk);
	rel_ereg();
	return -1;
}
static U8
service(id b, SEL s, struct fctx *c, U8 *sh, void *tx)
{
	struct fctx loc = { 0, 0 }, *ctx = c ? c : &loc;
	__block int empty = 1;
	U8 ag, r;
	if (ENT, LOAD(ret) && b == dock) {
		MV1(b, "setNeedUpdate:", U8, 0), *ctx = (struct fctx){ 0, 6 };
		Z(sh, *sh = 0);
		EVQ(b, MV1(q, "performWithContext:", struct fctx *, ctx));
		MV(b, "garbageCollectTilesToDelete");
		Z(mkd_minimize_service(), ctx->updated = 1);
		EVQ(b, MV(q, "performPostUpdateBlocks");
		    empty = MSG(U8, q, "isEmpty") != 0);
		Z((ag = (U8)(mkd_minimize_pending() || !empty)),
		  MV1(b, "setNeedUpdate:", U8, 1));
		r = ag;
	} else
		r = ((U8 (*)(id, SEL, void *, U8 *, void *))fh[1].original)(
			b, s, c, sh, tx);
	LV;
	return r;
}
static U8
update(id b, SEL s, double t, void *c)
{
	__block int em = 1;
	U8 r = 0;
	ENT;
	LK(flk);
	if (LOAD(ret) && b == dock && !mkd_minimize_pending() &&
	    (EVQ(b, em = MSG(U8, q, "isEmpty") != 0), em)) {
		nheld++;
		MV1(b, "setNeedUpdate:", U8, 0);
	} else
		r = ((U8 (*)(id, SEL, double, void *))fh[0].original)(b, s, t,
		                                                      c);
	UL(flk);
	LV;
	return r;
}
int
dock_frames_retire(const char **err)
{
	static const char r[] =
		"0animationThread\0" EO "\0000accessingLockedEventQueue:\0"
		"v24@0:8@?16\0000garbageCollectTilesToDelete\0" EV
		"\0000setNeedUpdate:\0" EVB "\0001isEmpty\0B16@0:8"
		"\0001performWithContext:\0v24@0:8^{?=BI}16"
		"\0001performPostUpdateBlocks\0" EV "\0002wakeup\0" EV "\0";
	static const struct mkd_hook_desc fd[2] = {
		{ "DockBar", "animationThreadUpdateAtTime:withContext:",
		  "B32@0:8d16^{?=BI}24", 0, 0, (IMP)update },
		{ "DockBar", "updateWithContext:showDockWindow:transaction:",
		  "B40@0:8^{?=BI}16^B24^{_SLSTransaction=}32", 0, 0,
		  (IMP)service }
	};
	Class cls[3] = { GC("DockBar"), GC("DockEventQueue"),
	                 GC("DockAnimationThread") };
	RV(ret, 0);
	if (!dock_chk_methods(cls, r))
		F("Dock animation methods unavailable");
	if (!(dock = dock_bar_retain()))
		F("Cannot locate the live DockBar");
	RV(mkd_minimize_start(dock, err), (MR(dock), dock = nil, -1));
	LK(flk);
	if (!mkd_hook_table_install(fh, fd, 2))
		Z(err, *err = "Dock animation methods unavailable");
	else if (!lc_retire(err)) {
		if (LC_RET()) {
			nheld = 0;
			STORE(ret, 1);
			UL(flk);
			return 0;
		}
		lc_restore();
		Z(err, *err = "Dock window stayed ordered in");
	}
	mkd_hook_table_remove(fh, 2);
	MR(dock);
	dock = nil;
	UL(flk);
	mkd_minimize_stop();
	return -1;
}
void
dock_frames_restore(void)
{
	id th;
	if (!ret)
		return;
	LK(flk);
	STORE(ret, 0);
	th = MT(MID(dock, "animationThread"));
	mkd_minimize_stop();
	lc_restore();
	MV1(dock, "setNeedUpdate:", U8, 1);
	mkd_hook_table_remove(fh, 2);
	MR(dock);
	dock = nil;
	UL(flk);
	MV(th, "wakeup");
	MR(th);
}
int
dock_frames_retired(void)
{
	return LOAD(ret) && LC_RET();
}
int
dock_frames_ready_to_unload(void)
{
	int ready;
	LK(mlk);
	if (!LOAD(ret) && !LOAD(act))
		dispose_sw_cls_locked();
	ready = !LOAD(ret) && !LOAD(act) && !LOAD(imp_stuck) && !sw_cls &&
	        !__atomic_load_n(&sw_live, __ATOMIC_ACQUIRE) && !compact_timer;
	UL(mlk);
	return ready;
}
unsigned long
dock_frames_held(void)
{
	unsigned long c;
	LK(flk);
	c = nheld;
	UL(flk);
	return c;
}
#define CTR(fn, v)                                              \
        unsigned long fn(void)                                  \
        {                                                       \
                return __atomic_load_n(&(v), __ATOMIC_RELAXED); \
        }
CTR(dock_frames_tiles, tiles)
CTR(dock_frames_regions, regs)
CTR(dock_frames_rectangles, rects)
