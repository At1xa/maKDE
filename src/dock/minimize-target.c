#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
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
#define CLRT(t) (mkd_setassoc(t, &kt, nil), mkd_setassoc(t, &kd, nil))
#define PCLOSE(p)                           \
        do {                                \
                CFMessagePortInvalidate(p); \
                CFRelease(p);               \
                (p) = 0;                    \
        } while (0)
#define M_T struct MkdMinimizeTarget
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
struct TgtCache {
	Psn psn;
	CGRect b;
	M_T tgt;
	uint64_t ts;
};
struct ActTile {
	id tile;
	id prop;
	int64_t dir;
};
static struct TgtCache tcache[4];
static unsigned tcache_idx;
static struct ActTile atiles[8];
static unsigned at_ovf;
static uint64_t lfrm_raw[2];
static struct {
	unsigned long qrs, rtd, mta, trt, miss, clrd, frms;
	U32 lwin;
	CGRect licon;
} st;
static CFStringRef thost;
static CFMessagePortRef tport;
static id dbar, live, snap;
static Class tcls, rcls;
static Ivar riv;
static ptrdiff_t gbo, bo, no, fo, to, io, xo;
static char kt, kd, ka, ks, ko;
static unsigned sup_cnt;

static void
sup_set(id t, int on)
{
	int had = mkd_assoc(t, &ks) != nil;
	if (on && !had) {
		mkd_setassoc(t, &ks, MC("NSNull", "null"));
		sup_cnt++;
	} else if (!on && had) {
		mkd_setassoc(t, &ks, nil);
		if (sup_cnt)
			sup_cnt--;
	}
}
static int act;
static unsigned pend;
static int (*wbounds)(U32, U32, CGRect *), (*wowner)(U32, Psn *),
	(*worder)(U32, U32, int, U32), (*txlock)(CFTypeRef, U32, CGRect),
	(*txcommit)(CFTypeRef, int);
static CFTypeRef (*txnew)(U32);
static U32 (*conn)(void);
static struct mkd_hook hs[11];
static void
atile_put(id s, id prop, int64_t dir)
{
	unsigned i, fr = 8;
	for (i = 0; i < 8; i++) {
		if (atiles[i].tile == s) {
			id old = atiles[i].prop;
			if (!prop)
				STORE(atiles[i].tile, (id)0);
			atiles[i].prop = prop;
			atiles[i].dir = dir;
			if (old)
				CFRelease(old);
			return;
		}
		if (!atiles[i].tile && fr == 8)
			fr = i;
	}
	if (LOAD(at_ovf) && mkd_assoc(s, &kt)) {
		CLRT(s);
		__atomic_sub_fetch(&at_ovf, 1, __ATOMIC_ACQ_REL);
	}
	if (!prop)
		return;
	if (fr < 8) {
		atiles[fr].prop = prop;
		atiles[fr].dir = dir;
		STORE(atiles[fr].tile, s);
		return;
	}
	__atomic_add_fetch(&at_ovf, 1, __ATOMIC_ACQ_REL);
	mkd_setassoc(s, &kt, prop);
	mkd_setassoc(s, &kd,
	             MSG1(id, CLS("NSNumber"),
	                  "numberWithLongLong:", long long, dir));
	CFRelease(prop);
}
static void
live_set(id t, int add)
{
	id s;
	int present;
	if (!live)
		return;
	present = mkd_assoc(t, &ka) != nil;
	if (add ? !present : present) {
		mkd_setassoc(t, &ka, add ? MC("NSNull", "null") : nil);
		if (add) {
			MV1(live, "addObject:", id, t);
			__atomic_add_fetch(&pend, 1, __ATOMIC_RELEASE);
		} else {
			if (LOAD(pend))
				__atomic_sub_fetch(&pend, 1, __ATOMIC_RELEASE);
			MV1(live, "removeObject:", id, t);
		}
		s = MT(MID(live, "allObjects"));
		MR(snap);
		snap = s;
	}
	if (!add) {
		if (sup_cnt)
			sup_set(t, 0);
		mkd_setassoc(t, &ko, nil);
		atile_put(t, nil, 0);
	}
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
	LK(lk);
	for (i = 0; i < 64; i++) {
		struct inf *e = &infs[i];
		if (e->wid && (now - e->t > 5 || (!op && e->wid == wid))) {
			memset(e, 0, sizeof(*e));
			continue;
		}
		if (op < 0 && e->wid == wid && e->op == -op &&
		    pthread_equal(e->th, self)) {
			if (psn)
				*psn = e->psn;
			memset(e, 0, sizeof(*e));
			ok = 1;
			break;
		}
		if (op > 0) {
			if (e->wid == wid) {
				slot = i;
				break;
			}
			if (!e->wid && slot == 64)
				slot = i;
			if (e->t < infs[old].t)
				old = i;
		}
	}
	if (op > 0)
		infs[slot == 64 ? old : slot] =
			(struct inf){ wid, *psn, op, self, now };
	UL(lk);
	return ok;
}
static int64_t
tgt_dir(CGRect ic, CGRect sc)
{
	double cx = CGRectGetMidX(ic), cy = CGRectGetMidY(ic),
	       td = cy - CGRectGetMinY(sc), bd = CGRectGetMaxY(sc) - cy,
	       ld = cx - CGRectGetMinX(sc), rd = CGRectGetMaxX(sc) - cx,
	       vm = td < bd ? td : bd, hm = ld < rd ? ld : rd;
	return vm > 128 && hm < vm ? (ld <= rd ? 4 : 3) :
	                             (cy < CGRectGetMidY(sc) ? 1 : 2);
}
static CFMessagePortRef
port_op(CFMessagePortRef drop)
{
	CFStringRef h;
	CFMessagePortRef mp;
	LK(lk);
	if (tport && (drop == tport || !CFMessagePortIsValid(tport)))
		PCLOSE(tport);
	if (drop) {
		UL(lk);
		return 0;
	}
	if (tport) {
		mp = (CFMessagePortRef)CFRetain(tport);
		UL(lk);
		return mp;
	}
	h = thost ? CFRetain(thost) : 0;
	UL(lk);
	if (!h)
		return 0;
	mp = CFMessagePortCreateRemote(0, h);
	CFRelease(h);
	if (!mp)
		return 0;
	LK(lk);
	if (!thost) {
		PCLOSE(mp);
	} else if (tport && CFMessagePortIsValid(tport)) {
		CFRelease(mp);
		mp = (CFMessagePortRef)CFRetain(tport);
	} else {
		if (tport)
			PCLOSE(tport);
		tport = (CFMessagePortRef)CFRetain(mp);
	}
	UL(lk);
	return mp;
}
static int
query_tgt(Psn psn, CGRect b, M_T *out)
{
	struct MkdMinimizeQuery q = { { psn.high, psn.low }, b };
	const M_T *cs;
	CFMessagePortRef mp;
	CFDataRef req, rep = 0;
	CFIndex len;
	size_t i, n;
	uint64_t now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
	double best = -1, a;
	int ok = 0, t;
	LK(lk);
	for (i = 0; i < 4; i++) {
		if (tcache[i].ts && now - tcache[i].ts < 250000000ULL &&
		    !memcmp(&tcache[i].psn, &psn, sizeof(psn)) &&
		    EQ(tcache[i].b, b)) {
			*out = tcache[i].tgt;
			UL(lk);
			return 1;
		}
	}
	UL(lk);
	if (!(req = CFDataCreate(0, (const UInt8 *)&q, sizeof(q))))
		return 0;
	for (mp = port_op(0), t = 0; t < 2 && mp; t++) {
		SInt32 r = CFMessagePortSendRequest(
			mp, 8, req, 0.02, 0.05,
			CFSTR("org.makde.minimize.reply"), &rep);
		int inv = r == kCFMessagePortIsInvalid ||
		          !CFMessagePortIsValid(mp);
		if (inv || r == kCFMessagePortTransportError)
			port_op(mp);
		if (!r)
			break;
		if (rep) {
			CFRelease(rep);
			rep = 0;
		}
		if (t || !inv)
			break;
		CFRelease(mp);
		mp = port_op(0);
	}
	CFRelease(req);
	if (mp)
		CFRelease(mp);
	LK(lk);
	st.qrs++;
	UL(lk);
	if (!rep)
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
			if (a > best) {
				best = a;
				*out = cs[i];
				ok = 1;
			}
		}
	if (ok) {
		now = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
		LK(lk);
		tcache[tcache_idx++ & 3] =
			(struct TgtCache){ psn, b, *out, now };
		UL(lk);
	}
	CFRelease(rep);
	return ok;
}
static int
res_anim(id s, int op, CGRect *dst, U8 *dir)
{
	U32 wid = MSG(U32, s, "wid");
	Psn p;
	M_T t;
	CGRect b;
	int hit = op > 0 ? inf_op(wid, &p, -op) :
	                   (inf_op(wid, &p, op ? -1 : -2) ||
	                    inf_op(wid, &p, op ? -2 : -1) ||
	                    (wowner && !wowner(wid, &p)));
	if (!hit) {
		if (op <= 0 && !VR(*dst))
			*dst = CGRectZero;
		return 0;
	}
	b = MSG(CGRect, s, "frame");
	if (!VR(b) && wbounds(conn(), wid, &b))
		b = CGRectZero;
	if (query_tgt(p, b, &t)) {
		*dst = t.icon;
		if (dir)
			*dir = (U8)tgt_dir(t.icon, t.screen);
		LK(lk);
		st.licon = t.icon;
		st.lwin = wid;
		st.rtd++;
		st.mta++;
		UL(lk);
		return 1;
	}
	LK(lk);
	st.miss++;
	st.lwin = wid;
	UL(lk);
	if (!VR(*dst))
		*dst = CGRectZero;
	return -1;
}
static void
ign_gf(id s UN, SEL c UN, FRect r UN)
{
}
static void
l_rm(id s, SEL c, U32 w, Psn p)
{
	ENT;
	CALL(5, void (*)(id, SEL, U32, Psn), s, c, w, p);
	if (LOAD(act))
		inf_op(w, &p, 2);
	LV;
}
static void
wa_f(id s, SEL c, CGRect r)
{
	int rc = 0;
	ENT;
	if (LOAD(act) && !EQ(r, MSG(CGRect, s, "frame")))
		rc = res_anim(s, 1, &r, 0);
	if (rc < 0)
		MV2(s, "order:otherWindow:", int, 0, U32, 0);
	else
		CALL(6, void (*)(id, SEL, CGRect), s, c, r);
	LV;
}
static void
unlock_bounds(U32 wid)
{
	CFTypeRef tx;
	if (!wid || !conn || !txnew || !txlock || !txcommit)
		return;
	if (!(tx = txnew(conn())))
		return;
	txlock(tx, wid, CGRectNull);
	txcommit(tx, 1);
	CFRelease(tx);
}
static void
wa_ff(id s, SEL c, CGRect to, CGRect fr)
{
	ENT;
	if (LOAD(act) && res_anim(s, 2, &fr, 0) < 0) {
		unlock_bounds(MSG(U32, s, "wid"));
		fr = to;
	}
	CALL(7, void (*)(id, SEL, CGRect, CGRect), s, c, to, fr);
	LV;
}
static void
wa_g(id s, SEL c, CGRect r, U8 d, U8 g)
{
	ENT;
	if (LOAD(act) && res_anim(s, -(g != 0), &r, &d) < 0) {
		if (g)
			MV2(s, "order:otherWindow:", int, 0, U32, 0);
	} else {
		CALL(8, void (*)(id, SEL, CGRect, U8, U8), s, c, r, d, !!g);
	}
	LV;
}
static void
wa_s(id s, SEL c, CGRect r, U8 sk)
{
	ENT;
	if (LOAD(act) && res_anim(s, -(sk != 0), &r, 0) < 0) {
		if (sk)
			MV2(s, "order:otherWindow:", int, 0, U32, 0);
	} else {
		CALL(9, void (*)(id, SEL, CGRect, U8), s, c, r, !!sk);
	}
	LV;
}
static void
on_end(id s, SEL c)
{
	ENT;
	if (LOAD(act)) {
		LK(lk);
		if (LOAD(act))
			live_set(s, 0);
		UL(lk);
	}
	CALL(2, void (*)(id, SEL), s, c);
	LV;
}
static void
set_anim(id s, SEL c, U8 anim)
{
	int sup = 0;
	ENT;
	if (LOAD(act)) {
		LK(lk);
		sup = LOAD(act) && mkd_assoc(s, &ks) != nil &&
		      !mkd_assoc(s, &ko);
		UL(lk);
	}
	if (sup)
		anim = 0;
	CALL(10, void (*)(id, SEL, U8), s, c, !!anim);
	LV;
}
static id
l_add(id s, SEL c, U32 w, Psn p)
{
	id r;
	ENT;
	r = CALL(4, id (*)(id, SEL, U32, Psn), s, c, w, p);
	if (LOAD(act))
		inf_op(w, &p, 1);
	LV;
	return r;
}
static void
upd_f(id s, SEL c)
{
	id tg = nil, nat;
	int64_t sv, dir = 0;
	uint64_t f0, f1;
	void *da;
	unsigned i;
	int sup = 0, ord = 0;
	ENT;
	if (!LOAD(act)) {
		CALL(1, void (*)(id, SEL), s, c);
		LV;
		return;
	}
	LK(lk);
	if (!LOAD(act)) {
		UL(lk);
		CALL(1, void (*)(id, SEL), s, c);
		LV;
		return;
	}
	sup = sup_cnt && mkd_assoc(s, &ks) != nil;
	ord = sup && mkd_assoc(s, &ko) != nil;
	if (ord)
		mkd_setassoc(s, &ko, nil);
	if (!sup) {
		for (i = 0; i < 8; i++) {
			if (atiles[i].tile == s) {
				tg = atiles[i].prop;
				dir = atiles[i].dir;
				break;
			}
		}
		if (!tg && at_ovf && (tg = mkd_assoc(s, &kt)))
			dir = MSG(long long, mkd_assoc(s, &kd),
			          "longLongValue");
		if (tg)
			CFRetain(tg);
	}
	UL(lk);
	if (sup) {
		if (ord && worder)
			worder(conn(), MSG(U32, s, "wid"), 1, 0);
		LV;
		return;
	}
	if (tg) {
		int ran = MSG(U8, s, "animateWindow") &&
		          MSG(U8, s, "minimizingOrMaximizing");
		nat = MT(object_getIvar(s, riv));
		da = (char *)s + xo + 8;
		memcpy(&sv, da, 8);
		memcpy(da, &dir, 8);
		object_setIvar(s, riv, tg);
		CALL(1, void (*)(id, SEL), s, c);
		object_setIvar(s, riv, nat);
		memcpy(da, &sv, 8);
		MR(nat);
		CFRelease(tg);
		if (ran) {
			memcpy(&f0, (char *)s + io, 8);
			memcpy(&f1, (char *)s + io + 8, 8);
			__atomic_store_n(lfrm_raw, f0, __ATOMIC_RELAXED);
			__atomic_store_n(lfrm_raw + 1, f1, __ATOMIC_RELAXED);
			__atomic_add_fetch(&st.frms, 1, __ATOMIC_RELAXED);
		}
	} else
		CALL(1, void (*)(id, SEL), s, c);
	LV;
}
static void
on_beg(id s, SEL c, double dur, U8 min, U8 anim)
{
	M_T tgt;
	FRect f;
	id prop = nil;
	CGRect b, ic;
	U32 win;
	Psn psn;
	U8 orig_anim = anim;
	int ok = 0;
	ENT;
	if (!LOAD(act)) {
		CALL(0, void (*)(id, SEL, double, U8, U8), s, c, dur, !!min,
		     !!orig_anim);
		LV;
		return;
	}
	win = MSG(U32, s, "wid");
	psn = MSG(Psn, s, "owner");
	inf_op(win, 0, 0);
	memcpy(&b, (char *)s + bo, sizeof(b));
	if (!VR(b) && wbounds(conn(), win, &b))
		b = CGRectZero;
	if (anim && query_tgt(psn, b, &tgt) && (prop = MID((id)rcls, "new"))) {
		ic = tgt.icon;
		f = (FRect){ CGRectGetMinX(ic), CGRectGetMinY(ic),
		             CGRectGetMaxX(ic), CGRectGetMaxY(ic) };
		memcpy((char *)prop + no, &f, 16);
		memcpy((char *)prop + fo, &f, 16);
		memcpy((char *)prop + to, &f, 16);
		ok = 1;
	}
	LK(lk);
	if (!LOAD(act) || !live) {
		UL(lk);
		if (prop)
			CFRelease(prop);
		CALL(0, void (*)(id, SEL, double, U8, U8), s, c, dur, !!min,
		     !!orig_anim);
		LV;
		return;
	}
	if (!anim) {
		atile_put(s, nil, 0);
	} else if (!ok) {
		st.miss++;
		st.lwin = win;
		atile_put(s, nil, 0);
	} else {
		atile_put(s, prop, tgt_dir(ic, tgt.screen));
		st.licon = ic;
		st.lwin = win;
		st.rtd++;
		st.trt++;
	}
	anim = (U8)(ok && anim);
	sup_set(s, !anim);
	mkd_setassoc(s, &ko, (!anim && !min) ? MC("NSNull", "null") : nil);
	live_set(s, 1);
	UL(lk);
	if (!anim && min)
		CALL(10, void (*)(id, SEL, U8), s, SR("setAnimateWindow:"), 0);
	CALL(0, void (*)(id, SEL, double, U8, U8), s, c, dur, !!min, !!anim);
	if (!anim && min && worder)
		worder(conn(), win, 0, 0);
	LV;
}
const char *
mkd_minimize_status(void)
{
	static char txt[320];
	uint64_t f0 = __atomic_load_n(&lfrm_raw[0], __ATOMIC_RELAXED);
	uint64_t f1 = __atomic_load_n(&lfrm_raw[1], __ATOMIC_RELAXED);
	FRect lf;
	memcpy(&lf, &f0, 8);
	memcpy((char *)&lf + 8, &f1, 8);
	LK(lk);
	snprintf(txt, sizeof(txt),
	         "minimize mode=on-demand queries=%lu routed=%lu mta=%lu "
	         "tile=%lu missing=%lu cleared=%lu last=%u icon=%g,%g %gx%g "
	         "hook=%d mta_hook=%d frames=%lu rendered=%g,%g,%g,%g "
	         "pending=%u",
	         st.qrs, st.rtd, st.mta, st.trt, st.miss, st.clrd, st.lwin,
	         st.licon.origin.x, st.licon.origin.y, st.licon.size.width,
	         st.licon.size.height, dock_hook_active(&hs[0]),
	         dock_hook_active(&hs[8]),
	         __atomic_load_n(&st.frms, __ATOMIC_RELAXED), lf.left, lf.top,
	         lf.right, lf.bottom, mkd_minimize_pending());
	UL(lk);
	return txt;
}
int
mkd_minimize_start_for(id bar, CFStringRef host, const char **err)
{
	static const char hsp[] =
		"1beginMinMax:minimizing:animate:\0v32@0:8d16B24B28\0"
		"1updateTransition\0" EV "\0001endMinMax\0" EV "\0"
		"0setGlobalFrame:\0v32@0:8{FloatRect=ffff}16\0"
		"5addWithWid:for:\0@28@0:8I16" EPSN "20\0"
		"5removeWithWid:for:\0v28@0:8I16" EPSN "20\0"
		"3setSystemFrame:\0v48@0:8" ERECT "16\0"
		"3setSystemFrame:from:\0v80@0:8" ERECT "16" ERECT "48\0"
		"3genieTo:direction:genie:\0v56@0:8" ERECT "16C48B52\0"
		"3suckTo:suck:\0v52@0:8" ERECT "16B48\0"
		"1setAnimateWindow:\0" EVB "\0";
	static const char mreq[] =
		"1updateTransing\0" EV "\0001wid\0I16@0:8\0"
		"1owner\0" EPSN "16@0:8\0001animateWindow\0B16@0:8\0"
		"1minimizingOrMaximizing\0B16@0:8\0"
		"3wid\0I16@0:8\0003frame\0" ERECT "16@0:8\0"
		"3order:otherWindow:\0v24@0:8i16I20\0";
	static const char breq[] = "4tiles\0" EO "\0004miniWindowTiles\0" EO
				   "\0004setNeedUpdate:\0" EVB "\0";
	static const struct mkd_ivar_desc ivs[8] = {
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
	IMP ims[11] = { (IMP)on_beg, (IMP)upd_f, (IMP)on_end,  (IMP)ign_gf,
	                (IMP)l_add,  (IMP)l_rm,  (IMP)wa_f,    (IMP)wa_ff,
	                (IMP)wa_g,   (IMP)wa_s,  (IMP)set_anim };
	Class c[6] = { tcls = GC("Tile"),
	               GC("DOCKWindowTile"),
	               rcls = GC("DockFloatRectAnimatedProperty"),
	               GC("WAWindow"),
	               bar ? object_getClass(bar) : Nil,
	               GC("_TtC8DockCore19MinimizedWindowList") };
	Method ms[11];
	const char *p = hsp, *e;
	size_t i, j;
	CGRect z = CGRectZero;
	if (act)
		return 0;
	if (!host)
		F("Missing minimize target host name");
	conn = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	wbounds = dlsym(RTLD_DEFAULT, "CGSGetScreenRectForWindow");
	wowner = dlsym(RTLD_DEFAULT, "CPSGetWindowOwner");
	worder = dlsym(RTLD_DEFAULT, "CGSOrderWindow");
	txnew = dlsym(RTLD_DEFAULT, "SLSTransactionCreate");
	txlock = dlsym(RTLD_DEFAULT, "SLSTransactionSetWindowLockedBounds");
	txcommit = dlsym(RTLD_DEFAULT, "SLSTransactionCommit");
	if (!c[0] || !c[1] || !c[2] || !c[3] || !conn || !wbounds ||
	    !mkd_bind_ivars(c, ivs, 8) || !dock_chk_methods(c, mreq) ||
	    (bar && !dock_chk_methods(c, breq)))
		F("Dock minimize target contract unavailable");
	for (i = 0; i < 11; i++, p = e + strlen(e) + 1) {
		e = p + strlen(p) + 1;
		if (!(ms[i] = mkd_method(c[(unsigned char)*p - '0'], p + 1, e,
		                         0)))
			F("Dock minimize method unavailable");
	}
	if (!(live = MC("NSMutableSet", "new")))
		F("Cannot create panel transition registry");
	LK(lk);
	thost = CFStringCreateCopy(0, host);
	dbar = bar ? MT(bar) : nil;
	memset(infs, 0, sizeof(infs));
	memset(tcache, 0, sizeof(tcache));
	tcache_idx = 0;
	memset(atiles, 0, sizeof(atiles));
	STORE(at_ovf, 0);
	lfrm_raw[0] = lfrm_raw[1] = 0;
	memset(&st, 0, sizeof(st));
	for (i = 0; i < 11; i++)
		mkd_hook_install(&hs[i], ms[i], ims[i]);
	STORE(act, 1);
	UL(lk);
	if (dbar) {
		id ls[2] = { MID(dbar, "tiles"),
		             MID(dbar, "miniWindowTiles") };
		for (j = 0; j < 2; j++)
			for (i = 0; i < mkd_count(ls[j]); i++) {
				id t = mkd_at(ls[j], i);
				if (ISK(t, tcls)) {
					memcpy((char *)t + gbo, &z, sizeof(z));
					LK(lk);
					st.clrd++;
					UL(lk);
				}
			}
	}
	return 0;
}
int
mkd_minimize_start(id bar, const char **err)
{
	return mkd_minimize_start_for(bar, CFSTR("org.makde.panel.host"), err);
}
int
mkd_minimize_active(void)
{
	return LOAD(act) || dock_hooks_state(hs, 11, 0);
}
unsigned
mkd_minimize_pending(void)
{
	return LOAD(pend);
}
unsigned
mkd_minimize_service(void)
{
	id s, t;
	unsigned long i, n;
	ENT;
	LK(lk);
	s = MT(snap);
	UL(lk);
	for (i = 0, n = mkd_count(s); i < n; i++) {
		t = mkd_at(s, i);
		MV(t, "updateTransing");
		if (!MSG(U8, t, "minimizingOrMaximizing")) {
			LK(lk);
			live_set(t, 0);
			UL(lk);
			continue;
		}
		MV(t, "updateTransition");
	}
	MR(s);
	LV;
	return (unsigned)n;
}
int
mkd_minimize_stop(void)
{
	id ts, upd, t;
	unsigned long i, n;
	int unhooked;
	if (!LOAD(act) && !dock_hooks_state(hs, 11, 0))
		return 0;
	LK(lk);
	STORE(act, 0);
	unhooked = mkd_hook_table_remove(hs, 11);
	ts = live ? MID(live, "allObjects") : nil;
	for (i = 0; i < 8; i++)
		if (atiles[i].tile)
			atile_put(atiles[i].tile, nil, 0);
	STORE(at_ovf, 0);
	memset(tcache, 0, sizeof(tcache));
	tcache_idx = 0;
	lfrm_raw[0] = lfrm_raw[1] = 0;
	for (i = 0, n = mkd_count(ts); i < n; i++) {
		t = mkd_at(ts, i);
		mkd_setassoc(t, &ka, nil);
		mkd_setassoc(t, &ks, nil);
		mkd_setassoc(t, &ko, nil);
		CLRT(t);
	}
	sup_cnt = 0;
	MR(live);
	MR(snap);
	live = snap = nil;
	STORE(pend, 0);
	memset(infs, 0, sizeof(infs));
	if (thost) {
		CFRelease(thost);
		thost = 0;
	}
	if (tport)
		PCLOSE(tport);
	upd = dbar;
	dbar = nil;
	UL(lk);
	if (upd) {
		MV1(upd, "setNeedUpdate:", U8, 1);
		MR(upd);
	}
	return unhooked ? 0 : -1;
}
