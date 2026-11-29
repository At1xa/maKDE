#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc.h"
#include "lifecycle.h"
#include "minimize-target.h"

#define EV "v16@0:8"
#define ERECT "{CGRect={CGPoint=dd}{CGSize=dd}}"
#define EFRECT "{FloatRect=\"left\"f\"top\"f\"right\"f\"bottom\"f}"
#define EPSN "{CPSProcessSerNum=II}"
#define MID(o, s) MSG(id, (o), (s))
#define MV(o, s) MSG(void, (o), (s))
#define MV1(o, s, T, a) MSG1(void, (o), (s), T, (a))
#define ASSOC(t, k, v) \
        objc_setAssociatedObject(t, k, v, OBJC_ASSOCIATION_RETAIN_NONATOMIC)
#define CALL(i, fn, ...) ((fn)hs[i].orig)(__VA_ARGS__)
#define LK pthread_mutex_lock(&lock)
#define UL pthread_mutex_unlock(&lock)
#define ENT dispatch_group_enter(mak4_calls())
#define LV dispatch_group_leave(mak4_calls())
#define F(m) return err_m(err, (m))

typedef struct {
	uint32_t high, low;
} Psn;
typedef struct {
	float left, top, right, bottom;
} FloatRect;
struct xform {
	float build;
	int64_t dir;
	unsigned char tiny;
};
enum {
	OP_MIN = 1,
	OP_RST = 2,
	MAX_INF = 64,
	H_BEG = 0,
	H_FRM,
	H_END,
	H_GFRM,
	H_LADD,
	H_LRM,
	H_WFRM,
	H_WRST,
	H_WGEN,
	H_WSUCK,
	HN
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct inflight {
	uint32_t wid;
	Psn psn;
	int op;
	pthread_t th;
	CFAbsoluteTime t;
} infs[MAX_INF];
static CFStringRef thost;
static id dbar, live, snap;
static Class tile_cls, rect_cls;
static Ivar rect_iv;
static ptrdiff_t gboff, boff, noff, foff, toff, ioff, xoff;
static char k_tgt, k_dir, k_act;
static int act;
static unsigned pend;
static int (*wbounds)(uint32_t, uint32_t, CGRect *),
	(*wowner)(uint32_t, Psn *);
static uint32_t (*conn)(void), lwin;
static unsigned long queries, routed, mta_rt, tile_rt, miss, cleared, frms;
static CGRect licon;
static FloatRect lframe;
static struct {
	IMP orig;
	Method m;
} hs[HN];

static int
err_m(const char **e, const char *m)
{
	if (e)
		*e = m;
	return -1;
}

static int
validrect(CGRect r)
{
	return isfinite(r.origin.x) && isfinite(r.origin.y) &&
	       isfinite(CGRectGetMaxX(r)) && isfinite(CGRectGetMaxY(r)) &&
	       r.size.width > 0 && r.size.height > 0;
}

static void
clr_tgt(id t)
{
	ASSOC(t, &k_tgt, nil);
	ASSOC(t, &k_dir, nil);
}

static void
live_set(id t, int add)
{
	id s;

	if (add ? !objc_getAssociatedObject(t, &k_act) :
	          objc_getAssociatedObject(t, &k_act) != nil) {
		ASSOC(t, &k_act, add ? MID(CLS("NSNull"), "null") : nil);
		if (add) {
			MV1(live, "addObject:", id, t);
			__atomic_add_fetch(&pend, 1, __ATOMIC_RELEASE);
		} else {
			__atomic_sub_fetch(&pend, 1, __ATOMIC_RELEASE);
			MV1(live, "removeObject:", id, t);
		}
		s = MID(MID(live, "allObjects"), "retain");
		MV(snap, "release");
		snap = s;
	}
	if (!add)
		clr_tgt(t);
}

/* op > 0: record; op < 0: take -op on self; op == 0: clear wid. */
static int
inf_op(uint32_t wid, Psn *psn, int op)
{
	CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();
	pthread_t self = pthread_self();
	size_t i, slot = MAX_INF, old = 0;
	int found = 0;

	if (!wid)
		return 0;
	LK;
	for (i = 0; i < MAX_INF; i++) {
		struct inflight *e = &infs[i];

		if (e->wid && (now - e->t > 5.0 || (!op && e->wid == wid))) {
			memset(e, 0, sizeof(*e));
			continue;
		}
		if (op < 0 && e->wid == wid && e->op == -op &&
		    pthread_equal(e->th, self)) {
			if (psn)
				*psn = e->psn;
			memset(e, 0, sizeof(*e));
			found = 1;
			break;
		}
		if (op > 0) {
			if (e->wid == wid) {
				slot = i;
				break;
			}
			if (!e->wid && slot == MAX_INF)
				slot = i;
			if (e->t < infs[old].t)
				old = i;
		}
	}
	if (op > 0)
		infs[slot == MAX_INF ? old : slot] =
			(struct inflight){ wid, *psn, op, self, now };
	UL;
	return found;
}

/* 1=top, 2=bottom, 3=right, 4=left; 128pt guard avoids corner side flips. */
static int64_t
tgt_dir(CGRect ic, CGRect sc)
{
	double cx = CGRectGetMidX(ic), cy = CGRectGetMidY(ic);
	double td = cy - CGRectGetMinY(sc), bd = CGRectGetMaxY(sc) - cy;
	double ld = cx - CGRectGetMinX(sc), rd = CGRectGetMaxX(sc) - cx;
	double vm = td < bd ? td : bd, hm = ld < rd ? ld : rd;

	if (vm > 128.0 && hm < vm)
		return ld <= rd ? 4 : 3;
	return cy < CGRectGetMidY(sc) ? 1 : 2;
}

static int
query_tgt(Psn psn, CGRect b, struct Mak4MinimizeTarget *out)
{
	struct Mak4MinimizeQuery q = { { psn.high, psn.low }, b };
	const struct Mak4MinimizeTarget *cs;
	CFStringRef host;
	CFMessagePortRef mp;
	CFDataRef req, rep = NULL;
	CFIndex len;
	size_t i, n;
	double best = -1.0, a;
	int ok = 0;

	LK;
	host = thost ? CFRetain(thost) : NULL;
	UL;
	if (!host)
		return 0;
	mp = CFMessagePortCreateRemote(NULL, host);
	CFRelease(host);
	if (!mp)
		return 0;
	if ((req = CFDataCreate(NULL, (const UInt8 *)&q, sizeof(q)))) {
		if (CFMessagePortSendRequest(mp, 8, req, 0.02, 0.05,
		                             kCFRunLoopDefaultMode, &rep))
			rep = NULL;
		CFRelease(req);
	}
	CFRelease(mp);
	LK;
	queries++;
	UL;
	if (!rep)
		return 0;
	len = CFDataGetLength(rep);
	if (len > 0 && len % (CFIndex)sizeof(*cs) == 0 &&
	    (size_t)len <= 1024 * sizeof(*cs)) {
		cs = (const void *)CFDataGetBytePtr(rep);
		for (i = 0, n = (size_t)len / sizeof(*cs); i < n; i++) {
			CGRect ov;

			if (!validrect(cs[i].icon) ||
			    !validrect(cs[i].screen) ||
			    memcmp(cs[i].psn, &psn, sizeof(psn)))
				continue;
			ov = validrect(b) ?
			             CGRectIntersection(b, cs[i].screen) :
			             CGRectNull;
			a = CGRectIsNull(ov) ? 0.0 :
			                       ov.size.width * ov.size.height;
			if (a > best) {
				best = a;
				*out = cs[i];
				ok = 1;
			}
		}
	}
	CFRelease(rep);
	return ok;
}

static void
clear_tiles(id list)
{
	unsigned long i, n = mak4_count(list);
	CGRect z = CGRectZero;

	for (i = 0; i < n; i++) {
		id t = mak4_at(list, i);

		if (!MSG1(unsigned char, t, "isKindOfClass:", Class, tile_cls))
			continue;
		memcpy((char *)t + gboff, &z, sizeof(z));
		LK;
		cleared++;
		UL;
	}
}

static int
resolve_wa(id w, uint32_t wid, Psn psn, CGRect *dst, unsigned char *dir)
{
	struct Mak4MinimizeTarget t;
	CGRect b = MSG(CGRect, w, "frame");

	if (!validrect(b) && wbounds(conn(), wid, &b))
		b = CGRectZero;
	if (query_tgt(psn, b, &t)) {
		*dst = t.icon;
		if (dir)
			*dir = (unsigned char)tgt_dir(t.icon, t.screen);
		LK;
		licon = t.icon;
		lwin = wid;
		routed++;
		mta_rt++;
		UL;
		return 1;
	}
	LK;
	miss++;
	lwin = wid;
	UL;
	if (!validrect(*dst))
		*dst = CGRectZero;
	return 0;
}

static void
resolve_anim(id self, int flag, CGRect *r, unsigned char *dir)
{
	uint32_t wid = MSG(uint32_t, self, "wid");
	Psn psn;
	int p = flag ? OP_MIN : OP_RST, a = flag ? OP_RST : OP_MIN;

	if (inf_op(wid, &psn, -p) || inf_op(wid, &psn, -a) ||
	    (wowner && !wowner(wid, &psn)))
		resolve_wa(self, wid, psn, r, dir);
	else if (!validrect(*r))
		*r = CGRectZero;
}

static void
ign_gframe(id s, SEL c, FloatRect r)
{
	ENT;
	(void)s;
	(void)c;
	(void)r;
	LV;
}

static id
list_add(id s, SEL c, uint32_t w, Psn p)
{
	id r;

	ENT;
	r = CALL(H_LADD, id (*)(id, SEL, uint32_t, Psn), s, c, w, p);
	inf_op(w, &p, OP_MIN);
	LV;
	return r;
}

static void
list_rm(id s, SEL c, uint32_t w, Psn p)
{
	ENT;
	CALL(H_LRM, void (*)(id, SEL, uint32_t, Psn), s, c, w, p);
	inf_op(w, &p, OP_RST);
	LV;
}

static void
wa_frame(id s, SEL c, CGRect r)
{
	uint32_t wid;
	Psn psn;

	ENT;
	wid = MSG(uint32_t, s, "wid");
	if (!CGRectEqualToRect(r, MSG(CGRect, s, "frame")) &&
	    inf_op(wid, &psn, -OP_MIN))
		resolve_wa(s, wid, psn, &r, NULL);
	CALL(H_WFRM, void (*)(id, SEL, CGRect), s, c, r);
	LV;
}

static void
wa_frame_from(id s, SEL c, CGRect to, CGRect from)
{
	uint32_t wid;
	Psn psn;

	ENT;
	wid = MSG(uint32_t, s, "wid");
	if (inf_op(wid, &psn, -OP_RST))
		resolve_wa(s, wid, psn, &from, NULL);
	CALL(H_WRST, void (*)(id, SEL, CGRect, CGRect), s, c, to, from);
	LV;
}

static void
wa_genie(id s, SEL c, CGRect r, unsigned char d, unsigned char g)
{
	ENT;
	resolve_anim(s, g, &r, &d);
	CALL(H_WGEN, void (*)(id, SEL, CGRect, unsigned char, unsigned char),
	     s, c, r, d, !!g);
	LV;
}

static void
wa_suck(id s, SEL c, CGRect r, unsigned char sk)
{
	ENT;
	resolve_anim(s, sk, &r, NULL);
	CALL(H_WSUCK, void (*)(id, SEL, CGRect, unsigned char), s, c, r, !!sk);
	LV;
}

static int
route(id t)
{
	struct Mak4MinimizeTarget tgt;
	FloatRect f;
	id prop;
	CGRect b, ic;
	uint32_t win = MSG(uint32_t, t, "wid");
	Psn psn = MSG(Psn, t, "owner");

	inf_op(win, NULL, 0);
	if (wbounds(conn(), win, &b))
		memcpy(&b, (char *)t + boff, sizeof(b));
	if (!query_tgt(psn, b, &tgt) || !(prop = MID((id)rect_cls, "new"))) {
		LK;
		miss++;
		lwin = win;
		UL;
		clr_tgt(t);
		return 0;
	}
	ic = tgt.icon;
	f = (FloatRect){ CGRectGetMinX(ic), CGRectGetMinY(ic),
	                 CGRectGetMaxX(ic), CGRectGetMaxY(ic) };
	memcpy((char *)prop + noff, &f, sizeof(f));
	memcpy((char *)prop + foff, &f, sizeof(f));
	memcpy((char *)prop + toff, &f, sizeof(f));
	ASSOC(t, &k_tgt, prop);
	ASSOC(t, &k_dir,
	      MSG1(id, CLS("NSNumber"), "numberWithLongLong:", long long,
	           tgt_dir(ic, tgt.screen)));
	MV(prop, "release");
	LK;
	licon = ic;
	lwin = win;
	routed++;
	tile_rt++;
	UL;
	return 1;
}

static void
update_frame(id self, SEL s)
{
	id tgt, nat;
	int64_t saved, dir;
	void *da;

	ENT;
	if ((tgt = objc_getAssociatedObject(self, &k_tgt))) {
		MV(tgt, "retain");
		nat = MID(object_getIvar(self, rect_iv), "retain");
		dir = MSG(long long, objc_getAssociatedObject(self, &k_dir),
		          "longLongValue");
		da = (char *)self + xoff + offsetof(struct xform, dir);
		memcpy(&saved, da, sizeof(saved));
		memcpy(da, &dir, sizeof(dir));
		object_setIvar(self, rect_iv, tgt);
		CALL(H_FRM, void (*)(id, SEL), self, s);
		object_setIvar(self, rect_iv, nat);
		memcpy(da, &saved, sizeof(saved));
		MV(nat, "release");
		MV(tgt, "release");
		LK;
		memcpy(&lframe, (char *)self + ioff, sizeof(lframe));
		frms++;
		UL;
	} else {
		CALL(H_FRM, void (*)(id, SEL), self, s);
	}
	LV;
}

static void
end(id self, SEL s)
{
	ENT;
	LK;
	live_set(self, 0);
	UL;
	CALL(H_END, void (*)(id, SEL), self, s);
	LV;
}

static void
begin(id self, SEL s, double dur, unsigned char min, unsigned char anim)
{
	ENT;
	anim = (unsigned char)(route(self) && anim);
	LK;
	live_set(self, 1);
	UL;
	CALL(H_BEG, void (*)(id, SEL, double, unsigned char, unsigned char),
	     self, s, dur, !!min, !!anim);
	LV;
}

static const struct {
	const char *cls, *sel, *enc;
	IMP rep;
} hspecs[HN] = {
	{ "DOCKWindowTile",
	  "beginMinMax:minimizing:animate:", "v32@0:8d16B24B28", (IMP)begin },
	{ "DOCKWindowTile", "updateTransition", EV, (IMP)update_frame },
	{ "DOCKWindowTile", "endMinMax", EV, (IMP)end },
	{ "Tile", "setGlobalFrame:", "v32@0:8{FloatRect=ffff}16",
	  (IMP)ign_gframe },
	{ "_TtC8DockCore19MinimizedWindowList",
	  "addWithWid:for:", "@28@0:8I16" EPSN "20", (IMP)list_add },
	{ "_TtC8DockCore19MinimizedWindowList",
	  "removeWithWid:for:", "v28@0:8I16" EPSN "20", (IMP)list_rm },
	{ "WAWindow", "setSystemFrame:", "v48@0:8" ERECT "16", (IMP)wa_frame },
	{ "WAWindow", "setSystemFrame:from:", "v80@0:8" ERECT "16" ERECT "48",
	  (IMP)wa_frame_from },
	{ "WAWindow", "genieTo:direction:genie:", "v56@0:8" ERECT "16C48B52",
	  (IMP)wa_genie },
	{ "WAWindow", "suckTo:suck:", "v52@0:8" ERECT "16B48", (IMP)wa_suck }
};

const char *
mak4_minimize_status(void)
{
	static char txt[320];
	int th, mh;

	LK;
	th = hs[H_BEG].m &&
	     method_getImplementation(hs[H_BEG].m) == (IMP)begin;
	mh = hs[H_WGEN].m &&
	     method_getImplementation(hs[H_WGEN].m) == (IMP)wa_genie;
	snprintf(txt, sizeof(txt),
	         "minimize mode=on-demand queries=%lu routed=%lu mta=%lu "
	         "tile=%lu missing=%lu cleared=%lu last=%u icon=%g,%g %gx%g "
	         "hook=%d mta_hook=%d frames=%lu rendered=%g,%g,%g,%g "
	         "pending=%u",
	         queries, routed, mta_rt, tile_rt, miss, cleared, lwin,
	         licon.origin.x, licon.origin.y, licon.size.width,
	         licon.size.height, th, mh, frms, lframe.left, lframe.top,
	         lframe.right, lframe.bottom, mak4_minimize_pending());
	UL;
	return txt;
}

static int
resolve(id bar, Method *ms, const char **err)
{
	static const struct {
		unsigned c;
		const char *n, *e;
		size_t pfx;
		ptrdiff_t *off;
	} ivs[7] = {
		{ 0, "_globalBounds", "{CGRect=", 8, &gboff },
		{ 1, "_windowRect", "{CGRect=", 8, &boff },
		{ 2, "_now", EFRECT, 0, &noff },
		{ 2, "_from", EFRECT, 0, &foff },
		{ 2, "_to", EFRECT, 0, &toff },
		{ 1, "_imageRect", EFRECT, 0, &ioff },
		{ 1, "_transformer",
		  "{Transformer=\"tileBuild\"f\"direction\"q\"tinyWindow\"B}",
		  0, &xoff }
	};
	static const struct {
		unsigned c;
		const char *sel, *enc;
	} mr[8] = { { 1, "updateTransing", EV },
	            { 1, "wid", "I16@0:8" },
	            { 1, "owner", EPSN "16@0:8" },
	            { 3, "wid", "I16@0:8" },
	            { 3, "frame", ERECT "16@0:8" },
	            { 4, "tiles", "@16@0:8" },
	            { 4, "miniWindowTiles", "@16@0:8" },
	            { 4, "setNeedUpdate:", "v20@0:8B16" } };
	Class c[5];
	const char *e;
	Ivar iv;
	size_t i;

	c[0] = tile_cls = objc_getClass("Tile");
	c[1] = objc_getClass("DOCKWindowTile");
	c[2] = rect_cls = objc_getClass("DockFloatRectAnimatedProperty");
	c[3] = objc_getClass("WAWindow");
	c[4] = bar ? object_getClass(bar) : Nil;
	conn = dlsym(RTLD_DEFAULT, "CGSMainConnectionID");
	wbounds = dlsym(RTLD_DEFAULT, "CGSGetScreenRectForWindow");
	wowner = dlsym(RTLD_DEFAULT, "CPSGetWindowOwner");
	iv = c[0] ? class_getInstanceVariable(c[0], "_rect") : NULL;
	e = iv ? ivar_getTypeEncoding(iv) : NULL;
	rect_iv = e && !strcmp(e, "@\"DockFloatRectAnimatedProperty\"") ? iv :
	                                                                  NULL;
	if (!c[0] || !c[1] || !c[2] || !c[3] || !conn || !wbounds || !rect_iv)
		F("Dock minimize target contract unavailable");
	for (i = 0; i < 7; i++) {
		iv = class_getInstanceVariable(c[ivs[i].c], ivs[i].n);
		e = iv ? ivar_getTypeEncoding(iv) : NULL;
		if (!e || (ivs[i].pfx ? strncmp(e, ivs[i].e, ivs[i].pfx) :
		                        strcmp(e, ivs[i].e)))
			F("Dock minimize target contract unavailable");
		*ivs[i].off = ivar_getOffset(iv);
	}
	for (i = 0; i < (bar ? 8U : 5U); i++)
		if (!dock_method(c[mr[i].c], mr[i].sel, mr[i].enc))
			F(mr[i].c == 4 ? "Dock bar tile contract unavailable" :
			                 "Dock minimize target unavailable");
	for (i = 0; i < HN; i++)
		if (!(ms[i] = dock_method(objc_getClass(hspecs[i].cls),
		                          hspecs[i].sel, hspecs[i].enc)))
			F("Dock minimize method unavailable");
	return 0;
}

int
mak4_minimize_start_for(id bar, CFStringRef host, const char **err)
{
	Method ms[HN];
	size_t i;

	if (act)
		return 0;
	if (!host)
		F("Missing minimize target host name");
	if (resolve(bar, ms, err))
		return -1;
	if (!(live = MID(CLS("NSMutableSet"), "new")))
		F("Cannot create panel transition registry");
	LK;
	thost = CFStringCreateCopy(NULL, host);
	dbar = bar ? MID(bar, "retain") : nil;
	memset(infs, 0, sizeof(infs));
	queries = routed = mta_rt = tile_rt = miss = cleared = frms = 0;
	lwin = 0;
	licon = CGRectZero;
	lframe = (FloatRect){ 0 };
	for (i = 0; i < HN; i++) {
		hs[i].m = ms[i];
		hs[i].orig = method_getImplementation(ms[i]);
		method_setImplementation(ms[i], hspecs[i].rep);
	}
	act = 1;
	UL;
	if (dbar) {
		clear_tiles(MID(dbar, "tiles"));
		clear_tiles(MID(dbar, "miniWindowTiles"));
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
	return __atomic_load_n(&act, __ATOMIC_ACQUIRE);
}

unsigned
mak4_minimize_pending(void)
{
	return __atomic_load_n(&pend, __ATOMIC_ACQUIRE);
}

unsigned
mak4_minimize_service(void)
{
	id s;
	unsigned long i, n;

	ENT;
	LK;
	s = MID(snap, "retain");
	UL;
	for (i = 0, n = mak4_count(s); i < n; i++) {
		id t = mak4_at(s, i);

		MV(t, "updateTransing");
		MV(t, "updateTransition");
	}
	MV(s, "release");
	LV;
	return (unsigned)n;
}

int
mak4_minimize_stop(void)
{
	id tiles, upd;
	unsigned long i, n;
	size_t h;

	if (!act)
		return 0;
	LK;
	for (h = 0; h < HN; h++)
		if (hs[h].m) {
			method_setImplementation(hs[h].m, hs[h].orig);
			hs[h].m = NULL;
		}
	tiles = MID(live, "allObjects");
	for (i = 0, n = mak4_count(tiles); i < n; i++) {
		id t = mak4_at(tiles, i);

		ASSOC(t, &k_act, nil);
		clr_tgt(t);
	}
	MV(live, "release");
	MV(snap, "release");
	live = snap = nil;
	__atomic_store_n(&pend, 0, __ATOMIC_RELEASE);
	memset(infs, 0, sizeof(infs));
	if (thost) {
		CFRelease(thost);
		thost = NULL;
	}
	upd = dbar;
	dbar = nil;
	act = 0;
	UL;
	if (upd) {
		MV1(upd, "setNeedUpdate:", unsigned char, 1);
		MV(upd, "release");
	}
	return 0;
}
