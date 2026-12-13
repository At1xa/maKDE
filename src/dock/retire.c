#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <libproc.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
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
#include "../objc-hook.h"
#include "../objc.h"
#include "dock-objc.h"
#include "import-page.h"
#include "minimize-target.h"
#include "retire.h"
#define SMASK 0x098003feu
#define EVOO "v32@0:8@16@24"
#define EVOQO "v40@0:8@16q24@32"
#define EVPTR "v24@0:8^{_SLSTransaction=}16"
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
#define BV(s) { s, EV, (IMP)bar_i }
#define BO(s) { s, EO, (IMP)bar_i }
#define SWD(o) ((struct swd *)((char *)(o) + sw_off))
#define BSKIP (LOAD(bmuted) && self == dock)
#define SWID()                                          \
        ((dock && MID(dock, "window")) ?                \
                 MSG(U32, MID(dock, "window"), "wid") : \
                 0u)
#define CLRM() (MR(nreg), nreg = nil, cmask = 0)
#define URSW() \
        Z(sw_cls, (objc_disposeClassPair(sw_cls), sw_cls = Nil, sw_off = 0))
#define BO_(s) dock_hook_orig(bar_s, NBH, s)
#define CFV CFDictionaryGetValue
#define CFU CFURLCreateWithFileSystemPath
#define ISSTR(x) ((x) && CFGetTypeID(x) == CFStringGetTypeID())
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
static id dock, nreg, sw_tiles;
static void *ereg;
static Class fl_cls, win_cls, sep_cls, sw_cls;
static FloorInit fl_init;
static const void *fl_wit;
static Ivar fl_iv, br_iv, bo_iv, bw_iv, swp_iv;
static ptrdiff_t sw_off;
static U32 (*conn)(void), mcid, nmask;
static int (*ord_w)(U32, U32, int, U32), (*getm)(U32, U32 *),
	(*ordin)(U32, U32, U8 *), (*newereg)(void **), (*relreg)(void *),
	(*setwprop)(U32, U32, CFStringRef, CFTypeRef);
static void (*getdock)(U32, CGRect *, int *, int *);
static void (*trust)(U32, int);
static U8 (*asnparts)(CFTypeRef, unsigned *, unsigned *);
static CFArrayRef (*runapps)(int, CFIndex, const void **, const void **);
static CFDictionaryRef (*appinfo)(int, CFTypeRef, CFTypeRef);
static const void **apptype, **fgtype;
static CFStringRef *dnamek, *bpathk;
static int cmask, act, bmuted, shown0, nrsn, nori, bar_ori, ret;
static pthread_mutex_t mlk = PTHREAD_MUTEX_INITIALIZER,
		       flk = PTHREAD_MUTEX_INITIALIZER;
static unsigned long tiles, regs, rects, nheld;
static CGRect nrect, lrect;
#define NQH 26
static struct mak4_hook upd_h, prod_h, wv_h, q_hooks[NQH];
static Class dh_cls, lbl_cls;
static id *wv_slot, *dh_slot;
static int wv_has, dh_invalidated, dh_stubbed, lbl_ok;
static U32 wv_did, wv_ori;
static double wv_cur, wv_max;
static void
add_tile(id t, id r)
{
	if (t && TOK(t))
		MV2(dock, "addTile:forReason:", id, t, id, r);
}
static id
bar_iv(Ivar iv)
{
	id v = nil;
	return memcpy(&v, IVP(iv), 8), v;
}
static void
rel_ereg(void)
{
	void *er;
	LK(mlk), er = ereg, ereg = 0, UL(mlk), Z(er && relreg, relreg(er));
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
	if (!FL_SW)
		return (void)SIV(fl_iv, l);
	memcpy(&e, IVP(fl_iv), 16), e.layer = l, Z(fl_wit, e.witness = fl_wit);
	memcpy(IVP(fl_iv), &e, 16);
}
static id
refusealloc(id s UN, SEL c UN, void *z UN)
{
	return ENT, __atomic_add_fetch(&tiles, 1, __ATOMIC_RELAXED), LV, nil;
}
#define BH(nm, rt, args, fn, call, def)     \
        static rt nm args                   \
        {                                   \
                IMP o;                      \
                rt r = def;                 \
                ENT;                        \
                if (!BSKIP && (o = BO_(s))) \
                        r = ((fn)o)call;    \
                return LV, r;               \
        }
#define BHV(nm, args, fn, call)             \
        static void nm args                 \
        {                                   \
                IMP o;                      \
                ENT;                        \
                if (!BSKIP && (o = BO_(s))) \
                        ((fn)o) call;       \
                LV;                         \
        }
static struct mak4_hook bar_s[36], sw_h[4];
#define NBH 36
BH(bar_yes, U8, (id self, SEL s), U8 (*)(id, SEL), (self, s), 1)
BH(bar_i, uintptr_t, (id self, SEL s, uintptr_t a, uintptr_t b, uintptr_t c),
   uintptr_t (*)(id, SEL, uintptr_t, uintptr_t, uintptr_t), (self, s, a, b, c),
   0)
BHV(bar_rect, (id self, SEL s, CGRect r), void (*)(id, SEL, CGRect),
    (self, s, r))
BHV(bar_dd, (id self, SEL s, double a, double b),
    void (*)(id, SEL, double, double), (self, s, a, b))
BH(bar_grect, CGRect, (id self, SEL s), CGRect (*)(id, SEL), (self, s),
   CGRectZero)
BH(bar_qq, U64, (id self, SEL s, U64 a), U64 (*)(id, SEL, U64), (self, s, a),
   a)
static int
mcap(U32 mask, void *reg, int hr, void **eo)
{
	id prev = nil;
	int sup, keep;
	Z(hr, MT((id)reg)), LK(mlk);
	sup = LOAD(act);
	keep = !sup || !cmask || ((mask & SMASK) && (!hr || reg));
	if (keep) {
		Z(hr, (prev = nreg, nreg = (id)reg));
		nmask = mask, cmask = 1;
	} else if (hr)
		prev = (id)reg;
	Z(sup, __atomic_add_fetch(&regs, 1, __ATOMIC_RELAXED));
	Z(eo && (*eo = sup ? ereg : 0), CFRetain(*eo));
	return UL(mlk), MR(prev), sup;
}
static const struct dock_method_hook bspecs[NBH] = {
	BV("makeDirty"),
	DOCK_FLOOR_HOOKS(bar_rect, bar_i, bar_i, bar_i, bar_i, bar_i),
	BS("floorFrame", ERECT "16@0:8", bar_grect),
	BS("setFloorGlobalSeparatorPosition:recentPosition:", "v32@0:8d16d24",
	   bar_dd),
	BV("addFloorRecentSeparator"),
	BV("removeFloorRecentSeparator"),
	BS("insertFloorIntoSuperlayer:atIndex:", "v32@0:8@16q24", bar_i),
	BO("trashTile"),
	BO("desktopTile"),
	BO("separatorTile"),
	BO("continuityTile"),
	BO("dummyTile"),
	BS("addTile:forReason:", EVOO, bar_i),
	BS("insertTile:atIndex:forReason:", EVOQO, bar_i),
	BS("replaceTileAtIndex:withTile:forReason:", "v40@0:8q16@24@32",
	   bar_i),
	BS("moveTileIdenticalTo:toIndex:forReason:", EVOQO, bar_i),
	BS("removeTileAtIndex:forReason:", "v32@0:8q16@24", bar_i),
	BS("removeTilesAtIndexes:forReason:", EVOO, bar_i),
	BS("removeTilesIdenticalTo:forReason:", EVOO, bar_i),
	BS("addRecentSeparatorAtIndexIfNecessary:", "Q24@0:8Q16", bar_qq),
	BV("updateDigTrackingRects"),
	BV("updateDigTrackingRectsDeferred"),
	BS("showAllWindowsWithTransaction:", EVPTR, bar_i),
	BS("showAllWindowsIfNecessaryWithTransaction:", EVPTR, bar_i),
	BS("animationThreadDisabled", "B16@0:8", bar_yes),
	BS("handleDockEventShowContinuityTile:", "v24@0:8^{?=BI}16", bar_i)
};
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
static struct ahook hook_s[9];
static Method bar_ms[NBH], sw_ms[4];
static struct imps imp_s[4];
static int
mreg(U32 cid, U32 m, void *reg)
{
	void *er = 0;
	int r;
	if (ENT, cid == mcid && mcap(m, reg, 1, &er))
		r = ORIG(0, reg_f)(cid, m & ~SMASK, er), Z(er, CFRelease(er));
	else
		r = ORIG(0, reg_f)(cid, m, reg);
	return LV, r;
}
static int
monly(U32 cid, U32 m)
{
	int r;
	return ENT,
	       r = ORIG(1, mon_f)(cid, cid == mcid && mcap(m, 0, 0, 0) ?
	                                       (m & ~SMASK) :
	                                       m),
	       LV, r;
}
static int
pubrect(U32 cid, CGRect r, int rsn, int ori)
{
	int rc = 0;
	if (ENT, LOAD(act) && cid == mcid)
		__atomic_add_fetch(&rects, 1, __ATOMIC_RELAXED), LK(mlk),
			nrect = r, nrsn = rsn, nori = ori, UL(mlk),
			CACHE(CGRectZero);
	else
		rc = ORIG(2, rct_f)(cid, r, rsn, ori);
	return LV, rc;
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
res_fl_init(Class cls)
{
	Method m = mak4_method(cls,
	                       "initWithEnvironment:spaces:"
	                       "processUIModeManager:minimizedWindowList:",
	                       "@48@0:8@16@24@32@40", 0);
	unsigned long sz = 0;
	const uint8_t *txt;
	const U32 *lo, *hi, *th, *bd, *p, *tgt;
	const void *str;
	FloorEx e;
	unsigned i, j;
	if (!m ||
	    !(txt = getsectiondata((const void *)_dyld_get_image_header(0),
	                           "__TEXT", "__text", &sz)) ||
	    sz < 28 || (memcpy(&e, IVP(fl_iv), 16), !(fl_wit = e.witness)))
		return 0;
	str = ptrauth_strip((void *)fl_wit, ptrauth_key_asda);
	lo = (const U32 *)txt, hi = (const U32 *)(txt + (sz & ~3UL));
	th = ptrauth_strip((void *)MIMP(m), ptrauth_key_asia);
	if (!th || th < lo || th >= hi)
		return 0;
	for (i = 0; i < 64 && th + i < hi; i++) {
		if (th[i] == 0xd65f03c0u || th[i] == 0xd65f0fffu)
			break;
		if (!(bd = mak4_arm64_bl(&th[i])) || bd < lo || bd + 7 > hi)
			continue;
		for (j = 0; j < 1024 && bd + j + 7 <= hi; j++) {
			ptrdiff_t go;
			p = bd + j;
			if ((p[0] & 0xfc000000u) != 0x94000000u ||
			    (p[1] & 0x9f00001fu) != 0x90000008u ||
			    (p[2] & 0xffc003ffu) != 0xf9400108u ||
			    (p[3] & 0xfffffc1fu) != 0x8b080009u ||
			    (p[4] & 0x9f00001fu) != 0x90000008u ||
			    (p[5] & 0xffc003ffu) != 0x91000108u ||
			    p[6] != 0xa9002120u)
				continue;
			memcpy(&go, (const void *)mak4_arm64_adrp_ldr64(&p[1]),
			       sizeof(go));
			if (go == ivar_getOffset(fl_iv) &&
			    (const void *)mak4_arm64_adrp_add(&p[4]) == str &&
			    (tgt = mak4_arm64_bl(&p[0])) >= lo && tgt < hi)
				return (FloorInit)ptrauth_sign_unauthenticated(
					(void *)tgt, ptrauth_key_asia, 0);
		}
	}
	return 0;
}
static id *
res_wv_slot(Class wvc)
{
	unsigned long sz = 0;
	const uint8_t *txt =
		getsectiondata((const void *)_dyld_get_image_header(0),
		               "__TEXT", "__text", &sz);
	const U32 *p, *lo, *hi;
	id *slot = 0, obj;
	if (!wvc || !txt || sz < 56)
		return 0;
	lo = (const U32 *)txt;
	hi = (const U32 *)(txt + (sz & ~3UL)) - 14;
	for (p = lo; p <= hi; p++) {
		id *s;
		if ((p[0] & 0x9f00001fu) != 0x90000008u ||
		    (p[1] & 0xffc003ffu) != 0x91000108u ||
		    p[2] != 0xf9400113u || p[8] != 0xaa0003e2u ||
		    p[9] != 0xaa1303e0u || p[10] != 0x4ea81d00u ||
		    p[11] != 0x4ea91d21u || p[12] != 0xaa1403e3u ||
		    (p[13] & 0xfc000000u) != 0x94000000u)
			continue;
		s = (id *)mak4_arm64_adrp_add(p);
		if (!s || slot)
			return 0;
		slot = s;
	}
	if (!slot)
		return 0;
	obj = *slot;
	return obj && object_getClass(obj) == wvc ? slot : 0;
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
	if (o)
		o(self, s, did, sup ? 0.0 : cur, sup ? 0.0 : max, ori);
	LV;
}
static id *
res_dh_slot(Class dhc)
{
	unsigned long sz = 0;
	const uint8_t *txt =
		getsectiondata((const void *)_dyld_get_image_header(0),
		               "__TEXT", "__text", &sz);
	const U32 *lo, *hi, *th;
	Method hm;
	id *slot, cur;
	if (!dhc || !txt || sz < 28 ||
	    !(hm = mak4_method(dhc, "helper", EO, 0)))
		return 0;
	lo = (const U32 *)txt, hi = (const U32 *)(txt + (sz & ~3UL));
	th = ptrauth_strip((void *)MIMP(hm), ptrauth_key_asia);
	if (!th || th < lo + 6 || th >= hi || th[-4] != 0xca1e07d0u ||
	    th[-3] != 0xb6f00050u || th[-2] != 0xd4388e20u ||
	    !(slot = (id *)mak4_arm64_adrp_ldr64(th - 6)))
		return 0;
	cur = *slot;
	return !cur || object_getClass(cur) == dhc ? slot : 0;
}
static uintptr_t
q_i(id self, SEL s, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
	IMP o;
	uintptr_t r = 0;
	ENT;
	if (!LOAD(act) && (o = dock_hook_orig(q_hooks, NQH, s)))
		r = ((uintptr_t (*)(id, SEL, uintptr_t, uintptr_t, uintptr_t,
		                    uintptr_t))o)(self, s, a, b, c, d);
	return LV, r;
}
static void
q_ls(id self, SEL s, int n, double t, id data, id asn)
{
	IMP o;
	ENT;
	if (!LOAD(act) && (o = dock_hook_orig(q_hooks, NQH, s)))
		((void (*)(id, SEL, int, double, id, id))o)(self, s, n, t,
		                                            data, asn);
	LV;
}
static void
q_attn(id self, SEL s, double dur, id q)
{
	IMP o;
	ENT;
	if (!LOAD(act) && (o = dock_hook_orig(q_hooks, NQH, s)))
		((void (*)(id, SEL, double, id))o)(self, s, dur, q);
	LV;
}
static U8
q_mouse(id self, SEL s, id helper, CGPoint pt, U8 allow)
{
	IMP o;
	U8 r = 0;
	ENT;
	if (!LOAD(act) && (o = dock_hook_orig(q_hooks, NQH, s)))
		r = ((U8 (*)(id, SEL, id, CGPoint, U8))o)(self, s, helper, pt,
		                                          allow);
	return LV, r;
}
static id
q_dh_init(id self, SEL s)
{
	IMP o;
	id r;
	Class sup;
	ENT;
	if (LOAD(act)) {
		dh_stubbed = 1;
		sup = class_getSuperclass(object_getClass(self));
		r = sup ? MSUPER(id, self, sup, s) : nil;
	} else {
		o = dock_hook_orig(q_hooks, NQH, s);
		r = o ? ((id (*)(id, SEL))o)(self, s) : self;
	}
	return LV, r;
}
#define QH(c, s, e, f) { (c), (s), (e), 0, 0, (IMP)(f) }
static const struct mak4_hook_desc qspecs[NQH] = {
	QH("DOCKFileTile", "_initalizeDockExtra:", EVO, q_i),
	QH("Tile", "_setWantsAttention:eventQueue:", "v32@0:8d16@24", q_attn),
	QH("DockBarMouseEventHandler",
	   "_mouseEnterHelper:location:allowSwitchingBetweenDisplays:",
	   "B44@0:8@16{CGPoint=dd}24B40", q_mouse),
	QH("_TtC8DockCore20DockHelperConnection", "init", EO, q_dh_init),
	QH("DockBar", "_handleLaunchNotification:data:", "v28@0:8i16@20", q_i),
	QH("DockBar", "handleApplicationHiddenNotification:time:data:asn:",
	   "v44@0:8i16d20@28@36", q_ls),
	QH("DockBar", "handleApplicationShownNotification:time:data:asn:",
	   "v44@0:8i16d20@28@36", q_ls),
	QH("DockBar",
	   "handleApplicationWantsAttentionChangedNotification:time:data:asn:",
	   "v44@0:8i16d20@28@36", q_ls),
	QH("DockBar",
	   "handleApplicationProgressChangedNotification:time:data:asn:",
	   "v44@0:8i16d20@28@36", q_ls),
	QH("DockBar",
	   "handleTerminatedByTALChangedNotification:time:data:asn:",
	   "v44@0:8i16d20@28@36", q_ls),
	QH("DockBar",
	   "handleNotificationsTerminatedNotification:time:data:asn:",
	   "v44@0:8i16d20@28@36", q_ls),
	QH("DockBar", "appDidBecomeUnresponsive:psn:", "v32@0:8@16" EPSN "24",
	   q_i),
	QH("DockBar",
	   "appDidStopBeingUnresponsive:psn:", "v32@0:8@16" EPSN "24", q_i),
	QH("DockBar", "accentColorDidChange:", EVO, q_i),
	QH("DockBar", "startAutoShow", EV, q_i),
	QH("DockBar", "startAutoShowAndShowAllWindows", EV, q_i),
	QH("DockBar", "startAutoHide", EV, q_i),
	QH("DockBar", "startFishing", EV, q_i),
	QH("DockBarMouseEventHandler",
	   "handleMouseEvent:type:", "v28@0:8@16I24", q_i),
	QH("DockBarScrollWheelEventHandler",
	   "handleScrollWheelEvent:type:", "v28@0:8@16I24", q_i),
	QH("DockBarGestureEventHandler",
	   "handleGestureEvent:type:", "v28@0:8@16I24", q_i),
	QH("DockNotificationCenterBadgeConnection",
	   "_handleDockBadgeSet:", EVO, q_i),
	QH("ASContinuityController", "bestAppSuggestionChanged:", EVO, q_i),
	QH("DockExtraManager", "listDidChange:", EVO, q_i),
	QH("DockExtraManager", "dockExtraForEnvironment:url:context:delegate:",
	   "@48@0:8@16@24@32@40", q_i),
	QH("DOCKLabelLayer", "attach:", EVO, q_i)
};
static void
unhook_quiesce(void)
{
	mak4_hook_table_remove(q_hooks, NQH);
}
static void
reap_dockhelper(void)
{
	static const char sfx[] = "/DockHelper";
	size_t sl = sizeof(sfx) - 1;
	uid_t me = geteuid();
	pid_t self = getpid(), *pids;
	int nb, i, n;
	if ((nb = proc_listallpids(0, 0)) <= 0)
		return;
	n = nb + 64;
	if (!(pids = malloc((size_t)n * sizeof(*pids))))
		return;
	nb = proc_listallpids(pids, n * (int)sizeof(*pids));
	Z(nb > n, nb = n);
	for (i = 0; i < nb; i++) {
		struct proc_bsdinfo bi;
		char path[PROC_PIDPATHINFO_MAXSIZE];
		int len;
		if (pids[i] <= 1 || pids[i] == self ||
		    proc_pidinfo(pids[i], PROC_PIDTBSDINFO, 0, &bi,
		                 (int)sizeof(bi)) != (int)sizeof(bi) ||
		    bi.pbi_uid != me)
			continue;
		len = proc_pidpath(pids[i], path, (uint32_t)sizeof(path));
		if (len >= (int)sl && !memcmp(path + len - sl, sfx, sl))
			kill(pids[i], SIGTERM);
	}
	free(pids);
}
id
dock_bar_retain(void)
{
	Class tc = GC("DOCKInstallTransaction"), bc = GC("DockBar"),
	      hc = GC("DockAnimationThread");
	id sn, rows, num, t, b = nil;
	unsigned long n, i;
	if (!mak4_method(tc, "dockContents", EO, 0) ||
	    !mak4_method(tc, "tileForIdentifer:", "@20@0:8i16", 0) ||
	    !mak4_method(bc, "animationThread", EO, 0) ||
	    !mak4_method(hc, "delegate", EO, 0))
		return nil;
	sn = MID(tc, "new"), rows = MID(sn, "dockContents");
	for (i = 0, n = mak4_count(rows); i < n; i++) {
		if (!(num = mak4_get(mak4_at(rows, i), "id")))
			continue;
		t = MSG1(id, sn, "tileForIdentifer:", int,
		         MSG(int, num, "intValue"));
		if (mak4_method(object_getClass(t), "dock", EO, 0) &&
		    (b = MID(t, "dock"), object_getClass(b) == bc) &&
		    MID(MID(b, "animationThread"), "delegate") == b) {
			MT(b);
			break;
		}
		b = nil;
	}
	return MR(sn), b;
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
sw_img(id self, SEL c UN, U8 *ug, id *fl)
{
	struct swd *d = SWD(self);
	Class ic = GC("ISIcon"), dc = GC("ISImageDescriptor");
	id icon = nil, desc = nil, img = nil, o;
	CGImageRef cg = 0;
	Z(ug, *ug = 0), Z(fl, *fl = nil);
	if (!ic || !dc)
		return nil;
	if (d->url && (o = MID((id)ic, "alloc")))
		icon = RESP(o, "initWithURL:") ?
		               MSG1(id, o, "initWithURL:", id, d->url) :
		               (MR(o), nil);
	if (!icon && d->bid && (o = MID((id)ic, "alloc")))
		icon = RESP(o, "initWithBundleIdentifier:") ?
		               MSG1(id, o, "initWithBundleIdentifier:", id,
		                    d->bid) :
		               (MR(o), nil);
	if (!icon)
		return nil;
	desc = MID((id)dc, "alloc");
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
	MR(d->label), MR(d->bid), mak4_rel(d->url);
	d->label = d->bid = d->url = nil;
	MSUPER(void, self, GC("NSObject"), c);
}
static id
sw_str(CFDictionaryRef info, const void *k)
{
	CFTypeRef v = info && k ? CFV(info, k) : 0;
	return ISSTR(v) ? (id)CFRetain(v) : nil;
}
static id
bar_tiles(id self, SEL s)
{
	id arr = nil;
	IMP o = sw_h[0].original;
	ENT;
	if (self == dock && LOAD(act) && pthread_main_np() && sw_tiles)
		arr = sw_tiles;
	else if (o)
		arr = ((id (*)(id, SEL))o)(self, s);
	return LV, arr;
}
static void
sw_wrap(id self, SEL s, uintptr_t a, uintptr_t b)
{
	id prev = sw_tiles, procs, arr, t;
	void *pool = 0;
	IMP o = dock_hook_orig(sw_h + 1, 3, s);
	unsigned long i, n;
	if (ENT, LOAD(act) && pthread_main_np()) {
		pool = objc_autoreleasePoolPush();
		if (!prev && self && swp_iv && sw_cls &&
		    (n = mak4_count((procs = object_getIvar(self, swp_iv)))) &&
		    (arr = MSG1(id, CLS("NSMutableArray"),
		                "arrayWithCapacity:", unsigned long, n))) {
			for (i = 0; i < n; i++) {
				CFTypeRef asn = (CFTypeRef)mak4_at(procs, i),
					  p;
				CFDictionaryRef info;
				Psn psn;
				struct swd *d;
				if (!asn ||
				    !asnparts(asn, &psn.high, &psn.low) ||
				    !(t = class_createInstance(sw_cls, 0)))
					continue;
				d = SWD(t), d->psn = psn;
				if ((info = appinfo ? appinfo(-2, asn, 0) :
				                      0)) {
					d->label = sw_str(
						info, dnamek ? *dnamek : 0);
					Z(!d->label,
					  d->label = sw_str(info,
					                    kCFBundleNameKey));
					d->bid = sw_str(
						info, kCFBundleIdentifierKey);
					p = bpathk && *bpathk ?
					            CFV(info, *bpathk) :
					            0;
					Z(ISSTR(p),
					  d->url = (id)CFU(0, (CFStringRef)p,
					                   0, 1));
					CFRelease(info);
				}
				MV1(arr, "addObject:", id, t), MR(t);
			}
			sw_tiles = mak4_count(arr) ? arr : nil;
		}
	}
	Z(o, ((void (*)(id, SEL, uintptr_t, uintptr_t))o)(self, s, a, b));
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
	unsigned long i, n = mak4_count(a);
	for (i = 0; x && i < n; i++)
		if (mak4_at(a, i) == x)
			return 1;
	return 0;
}
static void
rest_prefs(CFStringRef key, int mode, id rsn)
{
	CFPropertyListRef list =
		CFPreferencesCopyAppValue(key, CFSTR("com.apple.dock"));
	CFIndex lim, i;
	int sep = 0;
	if (!list || CFGetTypeID(list) != CFArrayGetTypeID())
		return Z(list, CFRelease(list));
	lim = CFArrayGetCount((CFArrayRef)list);
	if (mode == 1) {
		int64_t mx = MSG(int64_t, dock, "showRecentCount");
		Z(mx > 0 && mx < lim, lim = (CFIndex)mx);
	}
	for (i = 0; i < lim; i++) {
		CFTypeRef it = CFArrayGetValueAtIndex((CFArrayRef)list, i);
		id t;
		if (!it || CFGetTypeID(it) != CFDictionaryGetTypeID())
			continue;
		if (mode == 2) {
			add_tile(MSG4(id, dock,
			              "createOtherTileFromPlist:isStatic:"
			              "differentLocalization:anyStaticsEver:",
			              id, (id)it, U8, 0, U8, 0, U8, 0),
			         rsn);
			continue;
		}
		t = MSG6(id, dock,
		         "createAppTileFromPlist:isStatic:"
		         "differentLocalization:anyStaticsEver:"
		         "regionCodeChanged:systemHiddenChanged:",
		         id, (id)it, U8, 0, U8, 0, U8, 0, U8, 0, U8, 0);
		if (!TOK(t))
			continue;
		if (mode == 1 && !sep) {
			id sp = MID(dock, "recentSeparatorTile");
			if (!sp &&
			    (sp = MSG1(id,
			               MSG1(id, (id)sep_cls,
			                    "allocWithZone:", void *, 0),
			               "initWithDock:", id, dock)))
				MV1(dock, "setRecentSeparatorTile:", id, sp),
					MR(sp);
			add_tile(MID(dock, "recentSeparatorTile"), rsn);
			MV(dock, "addFloorRecentSeparator"), sep = 1;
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
static int
lc_retired(void)
{
	id cur = dock ? MID(dock, "tiles") : nil;
	return LOAD(act) && !bar_iv(bw_iv) && !fl_get() &&
	       !MID(dock, "windowCopy") && !MID(dock, "tileDragWindow") &&
	       !mak4_count(cur);
}
static void
lc_restore(void)
{
	CGRect r, fr;
	int rsn, ori, bori, show_win;
	Boolean ah;
	U32 wid, did, rmask;
	CFArrayRef apps;
	id rr = STR("mak4-restore"), d, w, f, ly, sp, mini, cur, sep, rreg, bg;
	unsigned long n, i, si;
	CFIndex ai, an;
	Class tx;
	wv_sd_f wvo;
	U32 wvd, wvo_ori;
	double wvc, wvm;
	int wvh;
	if (!act)
		return;
	LK(mlk), r = nrect, rsn = nrsn, ori = nori, bori = bar_ori;
	wvd = wv_did, wvo_ori = wv_ori, wvc = wv_cur, wvm = wv_max,
	wvh = wv_has;
	UL(mlk);
	wvo = (wv_sd_f)wv_h.original;
	mak4_hook_remove(&wv_h);
	unhook_quiesce();
	for (i = 0; i < 9; i++)
		method_setImplementation(hook_s[i].method, hook_s[i].orig);
	sw_tiles = nil, dock_hooks_set(sw_h, 0, 0, 4, 0);
	dock_hooks_set(bar_s + 1, 0, 0, NBH - 1, 0), tx = dock_tx(Nil, 0);
	d = MID(dock, "display"), did = MSG(U32, d, "identifier");
	if (lbl_ok && lbl_cls && !MID(dock, "labelLayer") && d) {
		id lbl = MSG2(
			id, MSG1(id, (id)lbl_cls, "allocWithZone:", void *, 0),
			"initWithOrientation:display:", int64_t, (int64_t)bori,
			id, d);
		Z(lbl, (MV1(dock, "setLabelLayer:", id, lbl), MR(lbl)));
	}
	lbl_cls = Nil, lbl_ok = 0;
	fr = MSG(CGRect, d, "screenBoundsIncludingMenuBar");
	w = MSG5(id, MSG1(id, (id)win_cls, "allocWithZone:", void *, 0),
	         "initWithFrame:connection:display:tags:level:", CGRect, fr,
	         U32, mcid, U32, did, U64, 0x20000000000ULL, int, 0x14);
	if (w) {
		SIV(bw_iv, w), ly = MID(w, "layer");
		Z(RESP(ly, "setAllowsGroupBlending:"),
		  MV1(ly, "setAllowsGroupBlending:", U8, 0));
		wid = MSG(U32, w, "wid"), Z(wid && trust, trust(wid, 1));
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
	add_tile(MID(dock, "desktopTile"), rr);
	rest_prefs(CFSTR("persistent-apps"), 0, rr);
	Z(MSG(U8, dock, "showRecents"),
	  rest_prefs(CFSTR("recent-apps"), 1, rr));
	add_tile(MID(dock, "separatorTile"), rr);
	rest_prefs(CFSTR("persistent-others"), 2, rr);
	mini = MID(dock, "miniWindowTiles"), cur = MID(dock, "tiles");
	for (i = 0, n = mak4_count(mini); i < n; i++)
		Z(!arr_has(cur, mak4_at(mini, i)),
		  MV2(dock, "addTile:forReason:", id, mak4_at(mini, i), id,
		      rr));
	add_tile(MID(dock, "trashTile"), rr);
	if ((apps = runapps(-2, 1, apptype, fgtype))) {
		cur = MID(dock, "tiles"), n = mak4_count(cur);
		sep = MID(dock, "separatorTile");
		for (si = 0; si < n && mak4_at(cur, si) != sep; si++)
			;
		for (ai = 0, an = CFArrayGetCount(apps); ai < an; ai++) {
			CFTypeRef a = CFArrayGetValueAtIndex(apps, ai);
			Psn p, *c;
			int has = 0;
			for (asnparts(a, &p.high, &p.low), i = 0;
			     !has && i < mak4_count(cur); i++) {
				id t = mak4_at(cur, i);
				has = RESP(t, "psn") &&
				      (c = MSG(Psn *, t, "psn")) &&
				      c->high == p.high && c->low == p.low;
			}
			if (!has)
				si = (unsigned long)MSG5(
					unsigned long long, dock,
					"addProcessForASN:separatorIndex:"
					"updateDirect:atLaunch:isLocked:",
					CFTypeRef, a, unsigned long long, si,
					U8, 0, U8, 1, U8, 0);
		}
		CFRelease(apps);
	}
	mak4_hook_remove(&bar_s[0]), STORE(bmuted, 0), Z(tx, dock_tx(tx, 1));
	URSW(), CACHE(r), LK(mlk);
	for (i = 0; i < 4; i++)
		import_page_write(imp_s[i].slot, imp_s[i].saved);
	rmask = nmask, rreg = nreg, nreg = nil, cmask = 0;
	STORE(act, 0), UL(mlk), rel_ereg();
	if (rmask || rreg)
		ORIG(0, reg_f)(mcid, rmask, rreg);
	MR(rreg);
	if (rmask && (bg = MID(dock, "backgroundEventsController")) &&
	    RESP(bg, "setMaskWithCachedShape:"))
		MV1(bg, "setMaskWithCachedShape:", U32, rmask);
	ah = CFPreferencesGetAppBooleanValue(CFSTR("autohide"),
	                                     CFSTR("com.apple.dock"), NULL);
	show_win = shown0 || !ah;
	wid = SWID();
	Z(show_win && wid, ord_w(mcid, wid, 1, 0));
	MV1(dock, "setFBarWindowShown:", U8, (U8)show_win);
	MV1(dock, "setFBarWindowNeedsToBeShown:", U8, (U8)show_win);
	MV(dock, "updateDigTrackingRects");
	publish(r, rsn, ori);
	if (wvo && wv_slot && *wv_slot && wvh)
		wvo(*wv_slot,
		    SR("setDockInfoWithDisplayID:currentInset:"
		       "maximumInset:orientation:"),
		    wvd, wvc, wvm, wvo_ori);
	wv_slot = 0, wv_has = 0;
	if (dh_slot && (dh_invalidated || dh_stubbed) && dh_cls) {
		id fresh = MID(MID((id)dh_cls, "alloc"), "init");
		if (fresh) {
			id old = *dh_slot;
			*dh_slot = fresh;
			Z(old, MR(old));
		}
	}
	dh_cls = Nil, dh_slot = 0;
	dh_invalidated = dh_stubbed = 0;
}
static int
lc_retire(const char **err)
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
	static const struct mak4_ivar_desc ivs[3] = {
		{ 0, "fLastBarRect", "{CGRect=", 8, &br_iv, 0 },
		{ 0, "barOrientation", "q", 0, &bo_iv, 0 },
		{ 0, "window", "@", 1, &bw_iv, 0 }
	};
	static const char rq[] =
		"0setWindowCopy:\0" EVO "\0000setTileDragWindow:\0" EVO
		"\0000setWriteTimer:\0" EVO
		"\0000fTileGUIDS\0^{__CFSet=}16@0:8\0"
		"0setFBarWindowShown:\0" EVB
		"\0000setFBarWindowNeedsToBeShown:\0" EVB
		"\0000showRecents\0B16@0:8\0000showRecentCount\0q16@0:8\0"
		"0createAppTileFromPlist:isStatic:differentLocalization:"
		"anyStaticsEver:regionCodeChanged:systemHiddenChanged:\0"
		"@44@0:8@16B24B28B32B36B40\0"
		"0createOtherTileFromPlist:isStatic:differentLocalization:"
		"anyStaticsEver:\0@36@0:8@16B24B28B32\0"
		"0addProcessForASN:separatorIndex:updateDirect:atLaunch:"
		"isLocked:\0Q44@0:8@16Q24B32B36B40\0"
		"1wid\0I16@0:8\0001layer\0" EO "\0"
		"1initWithFrame:connection:display:tags:level:\0@68@0:8" ERECT
		"16I48I52Q56i64\0002screenBoundsIncludingMenuBar\0" ERECT
		"16@0:8\0002identifier\0I16@0:8\0"
		"3addWindow:usingConnection:\0v24@0:8I16I20\0003show\0" EV
		"\0004initWithDock:\0@24@0:8@16\0"
		"5setMaskWithCachedShape:\0v20@0:8I16\0";
	static const char swms[] =
		"psn\0^" EPSN "16@0:8\0label\0" EO "\0bundleIdentifier\0" EO
		"\0progress\0f16@0:8\0screenTimeRestriction\0q16@0:8\0"
		"supportsExpose\0B16@0:8\0getImage:glassCompositingFilter:\0"
		"@32@0:8^B16^@24\0dealloc\0" EV "\0";
	void *spts[16] = { &conn,    &ord_w,  &getm,     &ordin,
	                   &newereg, &relreg, &runapps,  &asnparts,
	                   &apptype, &fgtype, &appinfo,  &dnamek,
	                   &bpathk,  &trust,  &setwprop, &getdock };
	IMP ims[8] = {
		(IMP)sw_psn, (IMP)sw_lbl, (IMP)sw_bid, (IMP)sw_prg,
		(IMP)sw_sti, (IMP)sw_exp, (IMP)sw_img, (IMP)sw_dealloc
	};
	Class cls = object_getClass(dock), cal = GC("CALayer"),
	      ac = GC("ASAppSwitcher"), tg[6], base = GC("NSObject"),
	      tc = GC("Tile"), sc = Nil, pv, ic = GC("NSIndexSet"), tx;
	const char *e, *miss, *p, *s, *en;
	id fl, tmr, cur, mini, snap, lbl, w;
	Ivar liv, dv;
	size_t end, pad;
	char penc[16];
	unsigned i, imp_n = 0;
	unsigned long n;
	U32 mask, wid;
	void *er = 0, *pool;
	U8 sh = 1;
	CFTypeRef guids;
	Class wvc;
	Method wvm;
	if (act)
		return 0;
	for (p = hsp, i = 0; i < 9; i++, p = en + strlen(en) + 1) {
		Class hc = GC(p);
		s = p + strlen(p) + 1, en = s + strlen(s) + 1;
		if (!mak4_method(hc, s, en, 0))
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
	fl_iv = GIV(cls, "floorLayer"),
	e = fl_iv ? ivar_getTypeEncoding(fl_iv) : 0;
	win_cls = GC("WALayerKitWindow"), sep_cls = GC("DOCKSeparatorTile");
	if (!e || (e[0] != '@' && e[0]) || !mak4_bind_ivars(&cls, ivs, 3) ||
	    !win_cls || !sep_cls || !(fl = fl_get()) ||
	    (cal && !ISK(fl, cal)) || !ISK(bar_iv(bw_iv), win_cls) || !SWID())
		F("Dock window contract unavailable");
	fl_cls = object_getClass(fl), fl_init = 0, fl_wit = 0;
	if (FL_SW && !(fl_init = res_fl_init(cls)))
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
	tg[0] = cls, tg[1] = win_cls,
	tg[2] = object_getClass(MID(dock, "display"));
	tg[3] = object_getClass(MID(dock, "space")), tg[4] = sep_cls;
	tg[5] = GC("BackgroundEventsController");
	if ((miss = dock_methods(cls, bspecs, NBH, bar_ms)))
		F(miss);
	for (p = bgetters; *p; p += strlen(p) + 1)
		if (!mak4_method(cls, p, EO, 0))
			F("DockBar method unavailable");
	for (p = tsetters; *p; p += strlen(p) + 1)
		if (!mak4_method(cls, p, EVO, 0))
			F("DockBar method unavailable");
	if (!dock_chk_methods(tg, rq))
		F("DockBar method unavailable");
	swp_iv = ac ? GIV(ac, "_processes") : 0;
	e = swp_iv ? ivar_getTypeEncoding(swp_iv) : 0;
	if (!(sw_ms[0] =
	              mak4_method(cls, sw_specs[0].sel, sw_specs[0].enc, 0)) ||
	    !ac || !e || e[0] != '@' ||
	    dock_methods(ac, sw_specs + 1, 3, sw_ms + 1))
		F("Dock switcher contract unavailable");
	Z((pv = GC("MAK4SwitcherTile")), objc_disposeClassPair(pv));
	liv = tc ? GIV(tc, "_layer") : 0,
	end = liv ? (size_t)ivar_getOffset(liv) + 8 : 0;
	pad = end > 0x68 ? end - 8 : 0x60, snprintf(penc, 16, "[%zuc]", pad);
	if (sw_cls = Nil,
	    !base ||
	            !(sc = objc_allocateClassPair(base, "MAK4SwitcherTile",
	                                          0)) ||
	            !class_addIvar(sc, "_pad", pad, 3, penc) ||
	            !class_addIvar(sc, "_data", sizeof(struct swd), 3,
	                           "{?=II@@@}")) {
		Z(sc, objc_disposeClassPair(sc));
		F("Dock switcher contract unavailable");
	}
	for (p = swms, i = 0; i < 8; i++, p = en + strlen(en) + 1)
		if (en = p + strlen(p) + 1,
		    !mak4_class_method(sc, p, ims[i], en)) {
			objc_disposeClassPair(sc);
			F("Dock switcher contract unavailable");
		}
	objc_registerClassPair(sc), dv = GIV(sc, "_data");
	sw_off = dv ? ivar_getOffset(dv) : 0;
	if (!dv || (size_t)sw_off < pad + 8) {
		objc_disposeClassPair(sc);
		F("Dock switcher contract unavailable");
	}
	sw_cls = sc;
	wv_slot = 0, wv_has = 0;
	wvc = GC("_TtC8DockCore8WVExpose");
	wvm = wvc ? mak4_method(wvc,
	                        "setDockInfoWithDisplayID:currentInset:"
	                        "maximumInset:orientation:",
	                        "v40@0:8I16d20d28I36", 0) :
	            0;
	if (wvm) {
		mak4_hook_install(&wv_h, wvm, (IMP)wv_setdock);
		wv_slot = res_wv_slot(wvc);
	}
	lbl_cls = GC("DOCKLabelLayer");
	lbl_ok = mak4_method(cls, "setLabelLayer:", EVO, 0) && lbl_cls &&
	         mak4_method(lbl_cls,
	                     "initWithOrientation:display:", "@32@0:8q16@24",
	                     0);
	dh_cls = GC("_TtC8DockCore20DockHelperConnection");
	dh_slot = res_dh_slot(dh_cls);
	dh_invalidated = dh_stubbed = 0;
	for (i = 0; i < NQH; i++)
		mak4_hook_admit(&q_hooks[i], qspecs[i].cls, qspecs[i].name,
		                qspecs[i].encoding, 0, 0, qspecs[i].imp);
	if (mcid = conn(), newereg(&er) || !er) {
		Z(err, *err = "cannot allocate empty Dock region");
		goto rb;
	}
	LK(mlk), ereg = er, UL(mlk), Z((wid = SWID()), ordin(mcid, wid, &sh));
	shown0 = wid ? sh : 0, bar_ori = (int)*(int64_t *)IVP(bo_iv);
	memcpy(&lrect, IVP(br_iv), sizeof(CGRect));
	nrect = lrect, nori = bar_ori;
	nrsn = !EQ(nrect, CGRectZero) && shown0 ? 1 : 0;
	if (getdock) {
		CGRect sr = { { INFINITY, INFINITY }, { 0, 0 } };
		int srs = INT_MIN, sor = INT_MIN;
		getdock(mcid, &sr, &srs, &sor);
		if (isfinite(sr.origin.x) && isfinite(sr.origin.y) &&
		    isfinite(sr.size.width) && isfinite(sr.size.height) &&
		    sr.size.width >= 0 && sr.size.height >= 0 &&
		    srs != INT_MIN && sor != INT_MIN)
			nrect = sr, nrsn = srs, nori = sor;
	}
	for (i = 0; i < 4; i++, imp_n++)
		if (import_page_redirect(imp_s[i].slot, ispecs[i].r, 0)) {
			Z(err, *err = "cannot write Dock import page");
			goto rb;
		}
	if (getm(mcid, &mask)) {
		if (err)
			*err = "cannot read Dock edge mask";
		goto rb;
	}
	MV1(MID(dock, "backgroundEventsController"),
	    "setMaskWithCachedShape:", U32, mask),
		LK(mlk);
	if (!cmask || ORIG(0, reg_f)(mcid, nmask & ~SMASK, ereg)) {
		if (err)
			*err = "cannot clear Dock edge region";
		goto rbu;
	}
	if (publish(CGRectZero, 0, nori)) {
		ORIG(0, reg_f)(mcid, nmask, nreg), publish(nrect, nrsn, nori);
		if (err)
			*err = "cannot clear Dock geometry";
		goto rbu;
	}
	__atomic_store_n(&tiles, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&regs, 0, __ATOMIC_RELAXED);
	__atomic_store_n(&rects, 0, __ATOMIC_RELAXED), UL(mlk);
	pool = objc_autoreleasePoolPush();
	tmr = MID(dock, "writeTimer"), cur = MID(dock, "tiles");
	mini = MID(dock, "miniWindowTiles"),
	snap = cur ? MID(cur, "copy") : nil;
	Z(tmr, (dispatch_source_cancel((dispatch_source_t)tmr),
	        MV1(dock, "setWriteTimer:", id, nil)));
	STORE(bmuted, 1),
		mak4_hook_install(&bar_s[0], bar_ms[0], bspecs[0].rep);
	for (i = 0, n = mak4_count(snap); i < n; i++) {
		id t = mak4_at(snap, i);
		Z(!arr_has(mini, t) && RESP(t, "willBeRemovedFromDock"),
		  MV(t, "willBeRemovedFromDock"));
		Z(RESP(t, "removeLayer"), MV(t, "removeLayer"));
	}
	Z(n && ic &&
	          class_respondsToSelector(object_getClass((id)ic),
	                                   SR("indexSetWithIndexesInRange:")),
	  MV2(dock, "removeTilesAtIndexes:forReason:", id,
	      MSG1(id, (id)ic, "indexSetWithIndexesInRange:", BarRng,
	           ((BarRng){ 0, n })),
	      id, STR("mak4-retire")));
	MR(snap), MV(MID(dock, "tilesToDelete"), "removeAllObjects");
	MV(MID(dock, "freeTiles"), "removeAllObjects");
	guids = MSG(CFTypeRef, dock, "fTileGUIDS");
	Z(guids && CFGetTypeID(guids) == CFSetGetTypeID(),
	  CFSetRemoveAllValues((CFMutableSetRef)guids));
	if ((lbl = MID(dock, "labelLayer"))) {
		Z(RESP(lbl, "detach"), MV(lbl, "detach"));
		if (lbl_ok) {
			Z(RESP(lbl, "removeFromSuperlayer"),
			  MV(lbl, "removeFromSuperlayer"));
			MV1(dock, "setLabelLayer:", id, nil);
		}
	}
	for (p = tsetters; *p; p += strlen(p) + 1)
		MV1(dock, p, id, nil);
	dock_hooks_set(bar_s + 1, bar_ms + 1, bspecs + 1, NBH - 1, 1);
	sw_tiles = nil, dock_hooks_set(sw_h, sw_ms, sw_specs, 4, 1);
	for (i = 0; i < 9; i++) {
		SEL sl = SR("allocWithZone:");
		Z(!class_addMethod(hook_s[i].meta, sl, (IMP)refusealloc,
		                   method_getTypeEncoding(hook_s[i].method)),
		  method_setImplementation(hook_s[i].method,
		                           (IMP)refusealloc));
		hook_s[i].method = class_getInstanceMethod(hook_s[i].meta, sl);
	}
	STORE(act, 1), tx = dock_tx(Nil, 0);
	if (dh_slot && *dh_slot && object_getClass(*dh_slot) == dh_cls) {
		id old = *dh_slot, conn_obj = nil;
		if (!rd_iv(old, "connection", &conn_obj, sizeof(conn_obj),
		           0) &&
		    conn_obj && RESP(conn_obj, "invalidate"))
			MV(conn_obj, "invalidate");
		*dh_slot = nil;
		dh_invalidated = 1;
		MR(old);
	}
	reap_dockhelper();
	Z((fl = fl_get()),
	  (MV(fl, "removeFromSuperlayer"), fl_set(nil), MR(fl)));
	MV1(dock, "setWindowCopy:", id, nil),
		MV1(dock, "setTileDragWindow:", id, nil);
	Z((w = bar_iv(bw_iv)),
	  (ord_w(mcid, MSG(U32, w, "wid"), 0, 0), SIV(bw_iv, nil), MR(w)));
	MV1(dock, "setFBarWindowShown:", U8, 0);
	MV1(dock, "setFBarWindowNeedsToBeShown:", U8, 0);
	if (wv_h.original && wv_slot && *wv_slot) {
		U32 wd = MSG(U32, MID(dock, "display"), "identifier");
		U32 wo = (U32)bar_ori;
		double wc = (bar_ori == 2 || bar_ori == 0) ?
		                    lrect.size.height :
		                    lrect.size.width;
		LK(mlk);
		if (!wv_has) {
			wv_did = wd;
			wv_ori = wo;
			wv_cur = wc;
			wv_max = wc;
			wv_has = 1;
		}
		UL(mlk);
		((wv_sd_f)wv_h.original)(
			*wv_slot,
			SR("setDockInfoWithDisplayID:currentInset:"
			   "maximumInset:orientation:"),
			wd, 0.0, 0.0, wo);
	}
	CACHE(CGRectZero), Z(tx, dock_tx(tx, 1));
	objc_autoreleasePoolPop(pool);
	malloc_zone_pressure_relief(NULL, 0);
	return 0;
rbu:
	UL(mlk);
rb:
	unhook_quiesce();
	dh_cls = Nil, dh_slot = 0, lbl_cls = Nil, lbl_ok = 0;
	dh_invalidated = dh_stubbed = 0;
	mak4_hook_remove(&wv_h), wv_slot = 0, wv_has = 0;
	for (i = 0; i < imp_n; i++)
		import_page_write(imp_s[i].slot, imp_s[i].saved);
	return LK(mlk), CLRM(), UL(mlk), rel_ereg(), URSW(), -1;
}
static int
ev_empty(id b)
{
	__block int e = 1;
	return EVQ(b, e = MSG(U8, q, "isEmpty") != 0), e;
}
static U8
service(id b, SEL s, struct fctx *c, U8 *sh, void *tx)
{
	struct fctx loc = { 0, 0 }, *ctx = c ? c : &loc;
	U8 ag, r;
	if (ENT, LOAD(ret) && b == dock) {
		MV1(b, "setNeedUpdate:", U8, 0), *ctx = (struct fctx){ 0, 6 };
		Z(sh, *sh = 0);
		EVQ(b, MV1(q, "performWithContext:", struct fctx *, ctx));
		MV(b, "garbageCollectTilesToDelete");
		Z(mak4_minimize_service(), ctx->updated = 1);
		EVQ(b, MV(q, "performPostUpdateBlocks"));
		Z((ag = (U8)(mak4_minimize_pending() || !ev_empty(b))),
		  MV1(b, "setNeedUpdate:", U8, 1));
		r = ag;
	} else
		r = ((U8 (*)(id, SEL, void *, U8 *, void *))prod_h.original)(
			b, s, c, sh, tx);
	return LV, r;
}
static U8
update(id b, SEL s, double t, void *c)
{
	U8 r = 0;
	ENT, LK(flk);
	if (LOAD(ret) && b == dock && !mak4_minimize_pending() && ev_empty(b))
		nheld++, MV1(b, "setNeedUpdate:", U8, 0);
	else
		r = ((U8 (*)(id, SEL, double, void *))upd_h.original)(b, s, t,
		                                                      c);
	return UL(flk), LV, r;
}
int
dock_frames_retire(const char **err)
{
	static const char r[] = "0animationThread\0" EO "\0"
				"0accessingLockedEventQueue:\0v24@0:8@?16\0"
				"0garbageCollectTilesToDelete\0" EV "\0"
				"0setNeedUpdate:\0" EVB "\0"
				"1isEmpty\0B16@0:8\0"
				"1performWithContext:\0v24@0:8^{?=BI}16\0"
				"1performPostUpdateBlocks\0" EV "\0"
				"2wakeup\0" EV "\0";
	Class cls[3] = { GC("DockBar"), GC("DockEventQueue"),
	                 GC("DockAnimationThread") };
	Method upd, prod;
	if (ret)
		return 0;
	upd = mak4_method(cls[0], "animationThreadUpdateAtTime:withContext:",
	                  "B32@0:8d16^{?=BI}24", 0);
	prod = mak4_method(cls[0],
	                   "updateWithContext:showDockWindow:transaction:",
	                   "B40@0:8^{?=BI}16^B24^{_SLSTransaction=}32", 0);
	if (!upd || !prod || !dock_chk_methods(cls, r))
		F("Dock animation methods unavailable");
	if (!(dock = dock_bar_retain()))
		F("Cannot locate the live DockBar");
	if (mak4_minimize_start(dock, err))
		return MR(dock), dock = nil, -1;
	LK(flk), mak4_hook_install(&upd_h, upd, (IMP)update);
	mak4_hook_install(&prod_h, prod, (IMP)service);
	if (lc_retire(err))
		goto fail;
	if (!lc_retired()) {
		lc_restore();
		if (err)
			*err = "Dock window stayed ordered in";
		goto fail;
	}
	nheld = 0, STORE(ret, 1);
	return UL(flk), 0;
fail:
	mak4_hook_remove(&prod_h), mak4_hook_remove(&upd_h);
	return MR(dock), dock = nil, UL(flk), mak4_minimize_stop(), -1;
}
void
dock_frames_restore(void)
{
	id th;
	if (!ret)
		return;
	LK(flk), th = MT(MID(dock, "animationThread"));
	mak4_minimize_stop(), lc_restore(), STORE(ret, 0);
	MV1(dock, "setNeedUpdate:", U8, 1);
	mak4_hook_remove(&prod_h), mak4_hook_remove(&upd_h);
	MR(dock), dock = nil, UL(flk), MV(th, "wakeup"), MR(th);
}
int
dock_frames_retired(void)
{
	return LOAD(ret) && lc_retired();
}
unsigned long
dock_frames_held(void)
{
	unsigned long c;
	return LK(flk), c = nheld, UL(flk), c;
}
#define CTR(fn, v)                                              \
        unsigned long fn(void)                                  \
        {                                                       \
                return __atomic_load_n(&(v), __ATOMIC_RELAXED); \
        }
CTR(dock_frames_tiles, tiles)
CTR(dock_frames_regions, regs)
CTR(dock_frames_rectangles, rects)
