#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../inject/calls.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "dock-objc.h"
#include "minimize-target.h"
#define EF "{FloatRect=\"left\"f\"top\"f\"right\"f\"bottom\"f}"
#define CALL(i, fn, ...) ((fn)hs[i].original)(__VA_ARGS__)
#define VR(r)                                                        \
        (isfinite((r).origin.x) && isfinite((r).origin.y) &&         \
         isfinite(CGRectGetMaxX(r)) && isfinite(CGRectGetMaxY(r)) && \
         (r).size.width > 0 && (r).size.height > 0)
#define CLRT(t) (mak4_setassoc(t, &kt, nil), mak4_setassoc(t, &kd, nil))
#define RHIT(w, ic, s) (LK(lk), licon = (ic), lwin = (w), rtd++, (s)++, UL(lk))
#define RMISS(w) (LK(lk), miss++, lwin = (w), UL(lk))
#define M_T struct Mak4MinimizeTarget
typedef struct {
	float left, top, right, bottom;
} FRect;
static pthread_mutex_t lk = PTHREAD_MUTEX_INITIALIZER;
static struct inf {
	U32 wid;
	Psn psn;
	int op;
	pthread_t th;
	CFAbsoluteTime t;
} infs[64];
static CFStringRef thost;
static CFMessagePortRef tport;
static id dbar, live, snap;
static Class tcls, rcls;
static Ivar riv;
static ptrdiff_t gbo, bo, no, fo, to, io, xo;
static char kt, kd, ka;
static int act;
static unsigned pend;
static int (*wbounds)(U32, U32, CGRect *), (*wowner)(U32, Psn *);
static U32 (*conn)(void), lwin;
static unsigned long qrs, rtd, mta, trt, miss, clrd, frms;
static CGRect licon;
static FRect lfrm;
static struct mak4_hook hs[10];
static void
live_set(id t, int add)
{
	id s;
	if (add ? !mak4_assoc(t, &ka) : mak4_assoc(t, &ka) != nil) {
		mak4_setassoc(t, &ka, add ? MC("NSNull", "null") : nil);
		if (add)
			MV1(live, "addObject:", id, t),
				__atomic_add_fetch(&pend, 1, __ATOMIC_RELEASE);
		else
			__atomic_sub_fetch(&pend, 1, __ATOMIC_RELEASE),
				MV1(live, "removeObject:", id, t);
		s = MT(MID(live, "allObjects")), MR(snap), snap = s;
	}
	Z(!add, CLRT(t));
}
static int
inf_op(U32 wid, Psn *psn, int op)
{
	CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
	pthread_t self = pthread_self();
	size_t i, slot = 64, old = 0;
	int ok = 0;
	if (!wid)
		return 0;
	for (LK(lk), i = 0; i < 64; i++) {
		struct inf *e = &infs[i];
		if (e->wid && (now - e->t > 5 || (!op && e->wid == wid))) {
			memset(e, 0, sizeof(*e));
			continue;
		}
		if (op < 0 && e->wid == wid && e->op == -op &&
		    pthread_equal(e->th, self)) {
			Z(psn, *psn = e->psn), memset(e, 0, sizeof(*e)),
				ok = 1;
			break;
		}
		if (op > 0) {
			if (e->wid == wid) {
				slot = i;
				break;
			}
			Z(!e->wid && slot == 64, slot = i);
			Z(e->t < infs[old].t, old = i);
		}
	}
	Z(op > 0, infs[slot == 64 ? old : slot] =
	                  (struct inf){ wid, *psn, op, self, now });
	return UL(lk), ok;
}
static int64_t
tgt_dir(CGRect ic, CGRect sc)
{
	double cx = CGRectGetMidX(ic), cy = CGRectGetMidY(ic);
	double td = cy - CGRectGetMinY(sc), bd = CGRectGetMaxY(sc) - cy;
	double ld = cx - CGRectGetMinX(sc), rd = CGRectGetMaxX(sc) - cx;
	double vm = td < bd ? td : bd, hm = ld < rd ? ld : rd;
	return vm > 128 && hm < vm ? (ld <= rd ? 4 : 3) :
	                             (cy < CGRectGetMidY(sc) ? 1 : 2);
}
static CFMessagePortRef
port_get(void)
{
	CFStringRef h;
	CFMessagePortRef mp;
	LK(lk);
	if (tport && !CFMessagePortIsValid(tport))
		CFMessagePortInvalidate(tport), CFRelease(tport), tport = 0;
	if (tport)
		return mp = (CFMessagePortRef)CFRetain(tport), UL(lk), mp;
	h = thost ? CFRetain(thost) : 0, UL(lk);
	if (!h || (mp = CFMessagePortCreateRemote(0, h), CFRelease(h), !mp))
		return 0;
	LK(lk);
	if (!thost)
		CFMessagePortInvalidate(mp), CFRelease(mp), mp = 0;
	else if (!tport)
		tport = (CFMessagePortRef)CFRetain(mp);
	else if (CFMessagePortIsValid(tport))
		CFRelease(mp), mp = (CFMessagePortRef)CFRetain(tport);
	else
		CFMessagePortInvalidate(tport), CFRelease(tport),
			tport = (CFMessagePortRef)CFRetain(mp);
	return UL(lk), mp;
}
static void
port_drop(CFMessagePortRef bad)
{
	LK(lk);
	if (bad && tport == bad)
		CFMessagePortInvalidate(tport), CFRelease(tport), tport = 0;
	UL(lk);
}
static int
query_tgt(Psn psn, CGRect b, M_T *out)
{
	struct Mak4MinimizeQuery q = { { psn.high, psn.low }, b };
	const M_T *cs;
	CFMessagePortRef mp;
	CFDataRef req, rep = 0;
	CFIndex len;
	SInt32 r;
	size_t i, n;
	double best = -1, a;
	int ok = 0;
	if (!(req = CFDataCreate(0, (const UInt8 *)&q, sizeof(q))))
		return 0;
	if (!(mp = port_get()))
		return CFRelease(req), 0;
	r = CFMessagePortSendRequest(mp, 8, req, 0.02, 0.05,
	                             kCFRunLoopDefaultMode, &rep);
	if (r == kCFMessagePortSuccess) {
		if (!CFMessagePortIsValid(mp))
			port_drop(mp);
	} else if (r == kCFMessagePortIsInvalid || !CFMessagePortIsValid(mp)) {
		if (rep)
			CFRelease(rep), rep = 0;
		port_drop(mp), CFRelease(mp);
		if ((mp = port_get())) {
			r = CFMessagePortSendRequest(mp, 8, req, 0.02, 0.05,
			                             kCFRunLoopDefaultMode,
			                             &rep);
			if (r == kCFMessagePortIsInvalid ||
			    r == kCFMessagePortTransportError ||
			    !CFMessagePortIsValid(mp))
				port_drop(mp);
		}
	} else if (r == kCFMessagePortTransportError)
		port_drop(mp);
	if (r != kCFMessagePortSuccess && rep)
		CFRelease(rep), rep = 0;
	if (CFRelease(req), Z(mp, CFRelease(mp)), LK(lk), qrs++, UL(lk), !rep)
		return 0;
	len = CFDataGetLength(rep);
	if (len > 0 && !(len % (CFIndex)sizeof(*cs)) &&
	    (size_t)len <= 1024 * sizeof(*cs))
		for (cs = (const void *)CFDataGetBytePtr(rep), i = 0,
		    n = (size_t)len / sizeof(*cs);
		     i < n; i++) {
			CGRect ov;
			if (!VR(cs[i].icon) || !VR(cs[i].screen) ||
			    memcmp(cs[i].psn, &psn, sizeof(psn)))
				continue;
			ov = VR(b) ? CGRectIntersection(b, cs[i].screen) :
			             CGRectNull;
			a = CGRectIsNull(ov) ? 0 :
			                       ov.size.width * ov.size.height;
			Z(a > best, (best = a, *out = cs[i], ok = 1));
		}
	return CFRelease(rep), ok;
}
static int
res_wa(id w, U32 wid, Psn psn, CGRect *dst, U8 *dir)
{
	M_T t;
	CGRect b = MSG(CGRect, w, "frame");
	Z(!VR(b) && wbounds(conn(), wid, &b), b = CGRectZero);
	if (query_tgt(psn, b, &t))
		return *dst = t.icon,
		       Z(dir, *dir = (U8)tgt_dir(t.icon, t.screen)),
		       RHIT(wid, t.icon, mta), 1;
	return RMISS(wid), Z(!VR(*dst), *dst = CGRectZero), 0;
}
static void
res_anim(id s, int fl, CGRect *r, U8 *d)
{
	U32 wid = MSG(U32, s, "wid");
	Psn p;
	if (inf_op(wid, &p, fl ? -1 : -2) || inf_op(wid, &p, fl ? -2 : -1) ||
	    (wowner && !wowner(wid, &p)))
		res_wa(s, wid, p, r, d);
	else
		Z(!VR(*r), *r = CGRectZero);
}
#define H(nm, args, ...)     \
        static void nm args  \
        {                    \
                ENT;         \
                __VA_ARGS__; \
                LV;          \
        }
H(ign_gf, (id s UN, SEL c UN, FRect r UN), (void)0)
H(l_rm, (id s, SEL c, U32 w, Psn p),
  CALL(5, void (*)(id, SEL, U32, Psn), s, c, w, p), inf_op(w, &p, 2))
H(wa_f, (id s, SEL c, CGRect r), U32 w = MSG(U32, s, "wid"); Psn p;
  Z(!EQ(r, MSG(CGRect, s, "frame")) && inf_op(w, &p, -1),
    res_wa(s, w, p, &r, 0));
  CALL(6, void (*)(id, SEL, CGRect), s, c, r))
H(wa_ff, (id s, SEL c, CGRect to, CGRect fr), U32 w = MSG(U32, s, "wid");
  Psn p; Z(inf_op(w, &p, -2), res_wa(s, w, p, &fr, 0));
  CALL(7, void (*)(id, SEL, CGRect, CGRect), s, c, to, fr))
H(wa_g, (id s, SEL c, CGRect r, U8 d, U8 g), res_anim(s, g, &r, &d);
  CALL(8, void (*)(id, SEL, CGRect, U8, U8), s, c, r, d, !!g))
H(wa_s, (id s, SEL c, CGRect r, U8 sk), res_anim(s, sk, &r, 0);
  CALL(9, void (*)(id, SEL, CGRect, U8), s, c, r, !!sk))
H(on_end, (id s, SEL c), LK(lk), live_set(s, 0), UL(lk);
  CALL(2, void (*)(id, SEL), s, c))
static id
l_add(id s, SEL c, U32 w, Psn p)
{
	id r;
	return ENT, r = CALL(4, id (*)(id, SEL, U32, Psn), s, c, w, p),
	            inf_op(w, &p, 1), LV, r;
}
static void
upd_f(id s, SEL c)
{
	id tg, nat;
	int64_t sv, dir;
	void *da;
	if (ENT, (tg = mak4_assoc(s, &kt))) {
		MT(tg), nat = MT(object_getIvar(s, riv));
		dir = MSG(long long, mak4_assoc(s, &kd), "longLongValue");
		da = (char *)s + xo + 8, memcpy(&sv, da, 8),
		memcpy(da, &dir, 8);
		object_setIvar(s, riv, tg), CALL(1, void (*)(id, SEL), s, c);
		object_setIvar(s, riv, nat), memcpy(da, &sv, 8), MR(nat);
		MR(tg), LK(lk), memcpy(&lfrm, (char *)s + io, 16), frms++;
		UL(lk);
	} else
		CALL(1, void (*)(id, SEL), s, c);
	LV;
}
static void
on_beg(id s, SEL c, double dur, U8 min, U8 anim)
{
	M_T tgt;
	FRect f;
	id prop;
	CGRect b, ic;
	U32 win;
	Psn psn;
	int ok = 0;
	ENT, win = MSG(U32, s, "wid"), psn = MSG(Psn, s, "owner");
	Z((inf_op(win, 0, 0), wbounds(conn(), win, &b)),
	  memcpy(&b, (char *)s + bo, sizeof(b)));
	if (!query_tgt(psn, b, &tgt) || !(prop = MID((id)rcls, "new")))
		RMISS(win), CLRT(s);
	else {
		ic = tgt.icon;
		f = (FRect){ CGRectGetMinX(ic), CGRectGetMinY(ic),
		             CGRectGetMaxX(ic), CGRectGetMaxY(ic) };
		memcpy((char *)prop + no, &f, 16),
			memcpy((char *)prop + fo, &f, 16),
			memcpy((char *)prop + to, &f, 16);
		mak4_setassoc(s, &kt, prop);
		mak4_setassoc(s, &kd,
		              MSG1(id, CLS("NSNumber"), "numberWithLongLong:",
		                   long long, tgt_dir(ic, tgt.screen)));
		MR(prop), RHIT(win, ic, trt), ok = 1;
	}
	anim = (U8)(ok && anim), LK(lk), live_set(s, 1), UL(lk);
	CALL(0, void (*)(id, SEL, double, U8, U8), s, c, dur, !!min, !!anim);
	LV;
}
const char *
mak4_minimize_status(void)
{
	static char txt[320];
	LK(lk);
	snprintf(txt, sizeof(txt),
	         "minimize mode=on-demand queries=%lu routed=%lu mta=%lu "
	         "tile=%lu missing=%lu cleared=%lu last=%u icon=%g,%g %gx%g "
	         "hook=%d mta_hook=%d frames=%lu rendered=%g,%g,%g,%g "
	         "pending=%u",
	         qrs, rtd, mta, trt, miss, clrd, lwin, licon.origin.x,
	         licon.origin.y, licon.size.width, licon.size.height,
	         dock_hook_active(&hs[0]), dock_hook_active(&hs[8]), frms,
	         lfrm.left, lfrm.top, lfrm.right, lfrm.bottom,
	         mak4_minimize_pending());
	return UL(lk), txt;
}
int
mak4_minimize_start_for(id bar, CFStringRef host, const char **err)
{
	static const char hsp[] =
		"1beginMinMax:minimizing:animate:\0v32@0:8d16B24B28\0"
		"1updateTransition\0" EV "\0"
		"1endMinMax\0" EV "\0"
		"0setGlobalFrame:\0v32@0:8{FloatRect=ffff}16\0"
		"5addWithWid:for:\0@28@0:8I16" EPSN "20\0"
		"5removeWithWid:for:\0v28@0:8I16" EPSN "20\0"
		"3setSystemFrame:\0v48@0:8" ERECT "16\0"
		"3setSystemFrame:from:\0v80@0:8" ERECT "16" ERECT "48\0"
		"3genieTo:direction:genie:\0v56@0:8" ERECT "16C48B52\0"
		"3suckTo:suck:\0v52@0:8" ERECT "16B48\0";
	static const char mreq[] = "1updateTransing\0" EV "\0"
				   "1wid\0I16@0:8\0"
				   "1owner\0" EPSN "16@0:8\0"
				   "3wid\0I16@0:8\0"
				   "3frame\0" ERECT "16@0:8\0";
	static const char breq[] = "4tiles\0" EO "\0"
				   "4miniWindowTiles\0" EO "\0"
				   "4setNeedUpdate:\0" EVB "\0";
	static const struct mak4_ivar_desc ivs[8] = {
		{ 0, "_rect", "@\"DockFloatRectAnimatedProperty\"", 0, &riv,
		  0 },
		{ 0, "_globalBounds", "{CGRect=", 8, 0, &gbo },
		{ 1, "_windowRect", "{CGRect=", 8, 0, &bo },
		{ 2, "_now", EF, 0, 0, &no },
		{ 2, "_from", EF, 0, 0, &fo },
		{ 2, "_to", EF, 0, 0, &to },
		{ 1, "_imageRect", EF, 0, 0, &io },
		{ 1, "_transformer",
		  "{Transformer=\"tileBuild\"f\"direction\"q\"tinyWindow\"B}",
		  0, 0, &xo }
	};
	IMP ims[10] = { (IMP)on_beg, (IMP)upd_f, (IMP)on_end, (IMP)ign_gf,
	                (IMP)l_add,  (IMP)l_rm,  (IMP)wa_f,   (IMP)wa_ff,
	                (IMP)wa_g,   (IMP)wa_s };
	Class c[6];
	Method ms[10];
	const char *p = hsp, *e;
	size_t i, j;
	id ls[2];
	CGRect z = CGRectZero;
	if (act)
		return 0;
	if (!host)
		F("Missing minimize target host name");
	c[0] = tcls = GC("Tile"), c[1] = GC("DOCKWindowTile");
	c[2] = rcls = GC("DockFloatRectAnimatedProperty");
	c[3] = GC("WAWindow"), c[4] = bar ? object_getClass(bar) : Nil;
	c[5] = GC("_TtC8DockCore19MinimizedWindowList");
	conn = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	wbounds = dlsym(RTLD_DEFAULT, "CGSGetScreenRectForWindow");
	wowner = dlsym(RTLD_DEFAULT, "CPSGetWindowOwner");
	if (!c[0] || !c[1] || !c[2] || !c[3] || !conn || !wbounds ||
	    !mak4_bind_ivars(c, ivs, 8) || !dock_chk_methods(c, mreq) ||
	    (bar && !dock_chk_methods(c, breq)))
		F("Dock minimize target contract unavailable");
	for (i = 0; i < 10; i++, p = e + strlen(e) + 1)
		if (e = p + strlen(p) + 1,
		    !(ms[i] = mak4_method(c[(unsigned char)*p - '0'], p + 1, e,
		                          0)))
			F("Dock minimize method unavailable");
	if (!(live = MC("NSMutableSet", "new")))
		F("Cannot create panel transition registry");
	LK(lk), thost = CFStringCreateCopy(0, host);
	dbar = bar ? MT(bar) : nil, memset(infs, 0, sizeof(infs));
	qrs = rtd = mta = trt = miss = clrd = frms = 0, lwin = 0;
	licon = CGRectZero, lfrm = (FRect){ 0 };
	for (i = 0; i < 10; i++)
		mak4_hook_install(&hs[i], ms[i], ims[i]);
	if (act = 1, UL(lk), dbar) {
		ls[0] = MID(dbar, "tiles"),
		ls[1] = MID(dbar, "miniWindowTiles");
		for (j = 0; j < 2; j++)
			for (i = 0; i < mak4_count(ls[j]); i++) {
				id t = mak4_at(ls[j], i);
				Z(ISK(t, tcls),
				  (memcpy((char *)t + gbo, &z, sizeof(z)),
				   LK(lk), clrd++, UL(lk)));
			}
	}
	return 0;
}
int
mak4_minimize_start(id bar, const char **err)
{
	return mak4_minimize_start_for(bar, CFSTR("org.mak4.panel.host"), err);
}
int
mak4_minimize_active(void)
{
	return LOAD(act);
}
unsigned
mak4_minimize_pending(void)
{
	return LOAD(pend);
}
unsigned
mak4_minimize_service(void)
{
	id s, t;
	unsigned long i, n;
	ENT, LK(lk), s = MT(snap), UL(lk);
	for (i = 0, n = mak4_count(s); i < n; i++)
		t = mak4_at(s, i), MV(t, "updateTransing"),
		MV(t, "updateTransition");
	return MR(s), LV, (unsigned)n;
}
int
mak4_minimize_stop(void)
{
	id ts, upd, t;
	unsigned long i, n;
	if (!act)
		return 0;
	LK(lk), mak4_hook_table_remove(hs, 10), ts = MID(live, "allObjects");
	for (i = 0, n = mak4_count(ts); i < n; i++)
		t = mak4_at(ts, i), mak4_setassoc(t, &ka, nil), CLRT(t);
	MR(live), MR(snap), live = snap = nil, STORE(pend, 0);
	memset(infs, 0, sizeof(infs)), Z(thost, (CFRelease(thost), thost = 0));
	Z(tport,
	  (CFMessagePortInvalidate(tport), CFRelease(tport), tport = 0));
	upd = dbar, dbar = nil, act = 0, UL(lk);
	return Z(upd, (MV1(upd, "setNeedUpdate:", U8, 1), MR(upd))), 0;
}
