#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <unistd.h>

#include "../src/dock/lifecycle.h"
#include "../src/dock/minimize-target.h"
#include "../src/objc.h"

#define UN __attribute__((unused))
#define K(s) objc_getClass(s)
#define MID(o, s) MSG(id, (o), (s))
#define MV(o, s) MSG(void, (o), (s))
#define MV1(o, s, T, a) MSG1(void, (o), (s), T, (a))
#define MV2(o, s, T1, a, T2, b) MSG2(void, (o), (s), T1, (a), T2, (b))
#define NEW(c) MID((id)(c), "new")
#define EV "v16@0:8"
#define EFRECT "{FloatRect=\"left\"f\"top\"f\"right\"f\"bottom\"f}"
#define ERECT "{CGRect={CGPoint=dd}{CGSize=dd}}"
#define EPSN "{CPSProcessSerNum=II}"
#define LIST_ADD(w, h, l) \
        MSG2(id, list, "addWithWid:for:", uint32_t, w, Psn, ((Psn){ h, l }))
#define LIST_REM(w, h, l) \
        MV2(list, "removeWithWid:for:", uint32_t, w, Psn, ((Psn){ h, l }))
#define SYS(w, r) MV1(w, "setSystemFrame:", CGRect, r)
#define REST(w, t, f) MV2(w, "setSystemFrame:from:", CGRect, t, CGRect, f)
#define GENIE(w, d, g)                                                \
        MSG3(void, w, "genieTo:direction:genie:", CGRect, CGRectNull, \
             unsigned char, d, unsigned char, g)
#define SUCK(w, s) MV2(w, "suckTo:suck:", CGRect, CGRectNull, unsigned char, s)
#define BEGIN_T(m, a)                                                      \
        MSG3(void, wtile, "beginMinMax:minimizing:animate:", double, 0.25, \
             unsigned char, m, unsigned char, a)
#define SET_G(t, x0, y0, x1, y1) \
        MV1(t, "setGlobalFrame:", FloatRect, ((FloatRect){ x0, y0, x1, y1 }))

typedef struct {
	uint32_t high, low;
} Psn;
typedef struct {
	float left, top, right, bottom;
} FloatRect;
struct transformer {
	float build;
	int64_t direction;
	unsigned char tiny;
};
struct ivspec {
	const char *n;
	size_t sz;
	uint8_t al;
	const char *e;
};
struct mspec {
	const char *n;
	IMP imp;
	const char *e;
};

static Ivar icon_iv, rect_iv, now_iv, image_iv, tf_iv, gb_iv, wwin_iv;
static Ivar wa_wid_iv, wa_frame_iv, bar_tiles_iv, bar_mini_iv;
static int64_t obs_dir;
static CGRect win_rect, wa_frect, wa_rto, wa_rfrom, wa_grect, wa_srect;
static Psn tile_owner = { 1, 2 };
static int q_fails, queries, transitions, gf_calls, need_upd, waf_c, war_c;
static int wag_c, was_c;
static FloatRect observed;
static unsigned char was_min, was_anim, wa_gdir, wa_gflag, wa_sflag;
static id wa_last_win;

static pthread_mutex_t hlock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hcond = PTHREAD_COND_INITIALIZER;
static struct Mak4MinimizeTarget htargets[8];
static size_t hcount;
static int hready, hqueries, hdrop, hfilter;
static CFRunLoopRef hloop;

static void
iv_rw(int wr, id o, Ivar iv, void *buf, size_t n)
{
	if (wr)
		memcpy((char *)o + ivar_getOffset(iv), buf, n);
	else
		memcpy(buf, (char *)o + ivar_getOffset(iv), n);
}

static CFDataRef
host_cb(CFMessagePortRef p UN, SInt32 msg, CFDataRef data, void *info UN)
{
	struct Mak4MinimizeQuery q;
	struct Mak4MinimizeTarget best;
	CFDataRef rep = NULL;
	double barea = -1.0, area;
	int matched = 0;
	size_t i;

	CHECK(msg == 8);
	pthread_mutex_lock(&hlock);
	hqueries++;
	if (hdrop) {
		pthread_mutex_unlock(&hlock);
		return NULL;
	}
	if (hfilter && data && CFDataGetLength(data) == (CFIndex)sizeof(q)) {
		memcpy(&q, CFDataGetBytePtr(data), sizeof(q));
		for (i = 0; i < hcount; i++) {
			CGRect ov;

			if (memcmp(htargets[i].psn, q.psn, sizeof(q.psn)))
				continue;
			ov = CGRectIntersection(q.bounds, htargets[i].screen);
			area = CGRectIsNull(ov) ?
			               0.0 :
			               ov.size.width * ov.size.height;
			if (area > barea) {
				barea = area;
				best = htargets[i];
				matched = 1;
			}
		}
		rep = CFDataCreate(NULL,
		                   matched ? (const UInt8 *)&best :
		                             (const UInt8 *)"",
		                   matched ? (CFIndex)sizeof(best) : 0);
	} else {
		rep = CFDataCreate(NULL,
		                   hcount ? (const UInt8 *)htargets :
		                            (const UInt8 *)"",
		                   (CFIndex)(hcount * sizeof(*htargets)));
	}
	pthread_mutex_unlock(&hlock);
	return rep;
}

static void *
host_main(void *arg)
{
	CFMessagePortRef p = CFMessagePortCreateLocal(NULL, (CFStringRef)arg,
	                                              host_cb, NULL, NULL);
	CFRunLoopSourceRef src = NULL;

	CHECK(p && (src = CFMessagePortCreateRunLoopSource(NULL, p, 0)));
	pthread_mutex_lock(&hlock);
	hloop = CFRunLoopGetCurrent();
	CFRunLoopAddSource(hloop, src, kCFRunLoopDefaultMode);
	hready = 1;
	pthread_cond_signal(&hcond);
	pthread_mutex_unlock(&hlock);
	CFRunLoopRun();
	CFRelease(src);
	CFMessagePortInvalidate(p);
	CFRelease(p);
	return NULL;
}

static void
set_targets(const struct Mak4MinimizeTarget *t, size_t n, int f, int d)
{
	pthread_mutex_lock(&hlock);
	hcount = n;
	if (n)
		memcpy(htargets, t, n * sizeof(*t));
	hfilter = f;
	hdrop = d;
	pthread_mutex_unlock(&hlock);
}

static int
rect_eq(CGRect a, CGRect b)
{
	return fabs(a.origin.x - b.origin.x) < 1e-6 &&
	       fabs(a.origin.y - b.origin.y) < 1e-6 &&
	       fabs(a.size.width - b.size.width) < 1e-6 &&
	       fabs(a.size.height - b.size.height) < 1e-6;
}
static void
checkframe(FloatRect e)
{
	CHECK(observed.left == e.left && observed.top == e.top &&
	      observed.right == e.right && observed.bottom == e.bottom);
}
Method
dock_method(Class c, const char *s, const char *e)
{
	Method m = class_getInstanceMethod(c, sel_registerName(s));

	return m && !strcmp(method_getTypeEncoding(m), e) ? m : NULL;
}
uint32_t
CGSMainConnectionID(void)
{
	return 17;
}
int
CGSGetScreenRectForWindow(uint32_t cid, uint32_t wid, CGRect *r)
{
	CHECK(cid == 17 && wid == 42);
	queries++;
	return q_fails ? 1 : ((*r = win_rect), 0);
}
static void
tile_set_g(id s, SEL c UN, FloatRect r)
{
	CGRect cg =
		CGRectMake(r.left, r.top, r.right - r.left, r.bottom - r.top);
	gf_calls++;
	iv_rw(1, s, gb_iv, &cg, sizeof(cg));
}
static void
frame_cb(id s, SEL c UN)
{
	iv_rw(0, object_getIvar(s, rect_iv), now_iv, &observed,
	      sizeof(observed));
	iv_rw(1, s, image_iv, &observed, sizeof(observed));
	memcpy(&obs_dir,
	       (char *)s + ivar_getOffset(tf_iv) +
	               offsetof(struct transformer, direction),
	       sizeof(obs_dir));
}
static void
noop_cb(id s UN, SEL c UN)
{
}
static uint32_t
tile_wid(id s UN, SEL c UN)
{
	return 42;
}
static Psn
tile_own(id s UN, SEL c UN)
{
	return tile_owner;
}
static void
begin_cb(id s, SEL c, double d, unsigned char min, unsigned char anim)
{
	CHECK(c == sel_registerName("beginMinMax:minimizing:animate:") &&
	      d == 0.25);
	MV(s, "updateTransition");
	was_min = min;
	was_anim = anim;
	transitions++;
}
static id
list_add_cb(id s UN, SEL c UN, uint32_t w UN, Psn p UN)
{
	return wa_last_win;
}
static uint32_t
wa_wid_fn(id s, SEL c UN)
{
	uint32_t v;

	iv_rw(0, s, wa_wid_iv, &v, sizeof(v));
	return v;
}
static CGRect
wa_frame_fn(id s, SEL c UN)
{
	CGRect r;

	iv_rw(0, s, wa_frame_iv, &r, sizeof(r));
	return r;
}
static void
wa_sys_cb(id s, SEL c UN, CGRect r)
{
	wa_last_win = s;
	wa_frect = r;
	waf_c++;
}
static void
wa_rest_cb(id s, SEL c UN, CGRect to, CGRect from)
{
	wa_last_win = s;
	wa_rto = to;
	wa_rfrom = from;
	war_c++;
}
static void
wa_gen_cb(id s, SEL c UN, CGRect r, unsigned char d, unsigned char g)
{
	wa_last_win = s;
	wa_grect = r;
	wa_gdir = d;
	wa_gflag = g;
	wag_c++;
}
static void
wa_suck_cb(id s, SEL c UN, CGRect r, unsigned char sk)
{
	wa_last_win = s;
	wa_srect = r;
	wa_sflag = sk;
	was_c++;
}
static id
bar_t_fn(id s, SEL c)
{
	return object_getIvar(s, sel_getName(c)[0] == 't' ? bar_tiles_iv :
	                                                    bar_mini_iv);
}
static void
bar_nu_fn(id s UN, SEL c UN, unsigned char v)
{
	if (v)
		need_upd++;
}
static Class
reg_cls(Class sup, const char *n, const struct ivspec *iv, size_t ni,
        const struct mspec *ms, size_t nm)
{
	Class c = objc_allocateClassPair(sup, n, 0);
	size_t i;

	CHECK(c);
	for (i = 0; i < ni; i++)
		CHECK(class_addIvar(c, iv[i].n, iv[i].sz, iv[i].al, iv[i].e));
	for (i = 0; i < nm; i++)
		CHECK(class_addMethod(c, sel_registerName(ms[i].n), ms[i].imp,
		                      ms[i].e));
	objc_registerClassPair(c);
	return c;
}
static id
make_wa(Class cls, uint32_t w, CGRect f)
{
	id o = class_createInstance(cls, 0);

	CHECK(o);
	iv_rw(1, o, wa_wid_iv, &w, sizeof(w));
	iv_rw(1, o, wa_frame_iv, &f, sizeof(f));
	return o;
}

int
main(void)
{
	static const struct ivspec r_iv
		[3] = { { "_now", sizeof(FloatRect), 2, EFRECT },
		        { "_from", sizeof(FloatRect), 2, EFRECT },
		        { "_to", sizeof(FloatRect), 2, EFRECT } },
	    t_iv[2] = { { "_rect", sizeof(id), 3,
	                  "@\"DockFloatRectAnimatedProperty\"" },
	                { "_globalBounds", sizeof(CGRect), 3, ERECT } },
	    wt_iv[4] = { { "_windowRect", sizeof(CGRect), 3, ERECT },
	                 { "_iconRect", sizeof(FloatRect), 2, EFRECT },
	                 { "_imageRect", sizeof(FloatRect), 2, EFRECT },
	                 { "_transformer", sizeof(struct transformer), 3,
		           "{Transformer="
		           "\"tileBuild\"f\"direction\"q\"tinyWindow\"B}" } },
	    wa_iv[2] = { { "_wid", sizeof(uint32_t), 2, "I" },
	                 { "_frame", sizeof(CGRect), 3, ERECT } },
	    b_iv[2] = { { "_tiles", sizeof(id), 3, "@" },
	                { "_miniTiles", sizeof(id), 3, "@" } };
	static const struct mspec
		t_m[1] = { { "setGlobalFrame:", (IMP)tile_set_g,
		             "v32@0:8{FloatRect=ffff}16" } },
		wt_m[6] = { { "updateTransition", (IMP)frame_cb, EV },
		            { "endMinMax", (IMP)noop_cb, EV },
		            { "updateTransing", (IMP)noop_cb, EV },
		            { "beginMinMax:minimizing:animate:", (IMP)begin_cb,
		              "v32@0:8d16B24B28" },
		            { "wid", (IMP)tile_wid, "I16@0:8" },
		            { "owner", (IMP)tile_own, EPSN "16@0:8" } },
		l_m[2] = { { "addWithWid:for:", (IMP)list_add_cb,
		             "@28@0:8I16" EPSN "20" },
		           { "removeWithWid:for:", (IMP)noop_cb,
		             "v28@0:8I16" EPSN "20" } },
		wa_m[6] = { { "wid", (IMP)wa_wid_fn, "I16@0:8" },
		            { "frame", (IMP)wa_frame_fn, ERECT "16@0:8" },
		            { "setSystemFrame:", (IMP)wa_sys_cb,
		              "v48@0:8" ERECT "16" },
		            { "setSystemFrame:from:", (IMP)wa_rest_cb,
		              "v80@0:8" ERECT "16" ERECT "48" },
		            { "genieTo:direction:genie:", (IMP)wa_gen_cb,
		              "v56@0:8" ERECT "16C48B52" },
		            { "suckTo:suck:", (IMP)wa_suck_cb,
		              "v52@0:8" ERECT "16B48" } },
		b_m[3] = { { "tiles", (IMP)bar_t_fn, "@16@0:8" },
		           { "miniWindowTiles", (IMP)bar_t_fn, "@16@0:8" },
		           { "setNeedUpdate:", (IMP)bar_nu_fn,
		             "v20@0:8B16" } };
	static const struct {
		CGRect icon;
		int add;
		unsigned char dir_in, genie, exp;
	} gc[4] = { { { { 8, 10 }, { 24, 24 } }, 1, 4, 1, 1 },
	            { { { 500, 770 }, { 24, 24 } }, 0, 1, 0, 2 },
	            { { { 10, 400 }, { 24, 24 } }, 1, 2, 1, 4 },
	            { { { 1170, 400 }, { 24, 24 } }, 0, 2, 0, 3 } };
	struct Mak4MinimizeTarget ini[3] = {
		{ { 1, 2 },
		  { { 100, 20 }, { 32, 32 } },
		  { { 0, 0 }, { 1200, 800 } } },
		{ { 1, 2 },
		  { { -1100, 12 }, { 40, 32 } },
		  { { -1200, 0 }, { 1200, 800 } } },
		{ { 3, 4 },
		  { { 50, 20 }, { 32, 32 } },
		  { { -1200, 0 }, { 1200, 800 } } }
	};
	FloatRect left = { -1100, 12, -1060, 44 },
		  right = { 100, 20, 132, 52 };
	FloatRect nat = { 1, 2, 3, 4 }, crop = { 4, 4, 124, 124 }, unch;
	CGRect b = CGRectMake(100, 100, 300, 200), gb;
	struct transformer ntf = { .build = .25, .direction = 4 }, rest;
	const char *err = NULL;
	Class ns = K("NSObject"), r_c, t_c, wt_c, l_c, wa_c, b_c;
	Method bm, gm;
	id app_tile, wtile, list, wa1, wa2, bar, nrect;
	CFStringRef hname;
	pthread_t ht;
	void *pool = objc_autoreleasePoolPush();
	size_t i;

	r_c = reg_cls(ns, "DockFloatRectAnimatedProperty", r_iv, 3, NULL, 0);
	t_c = reg_cls(ns, "Tile", t_iv, 2, t_m, 1);
	wt_c = reg_cls(t_c, "DOCKWindowTile", wt_iv, 4, wt_m, 6);
	l_c = reg_cls(ns, "_TtC8DockCore19MinimizedWindowList", NULL, 0, l_m,
	              2);
	wa_c = reg_cls(ns, "WAWindow", wa_iv, 2, wa_m, 6);
	b_c = reg_cls(ns, "DockBar", b_iv, 2, b_m, 3);
	{
		struct {
			Class c;
			const char *n;
			Ivar *iv;
		} ivl[11] = { { wt_c, "_iconRect", &icon_iv },
		              { t_c, "_globalBounds", &gb_iv },
		              { t_c, "_rect", &rect_iv },
		              { wt_c, "_imageRect", &image_iv },
		              { wt_c, "_transformer", &tf_iv },
		              { wt_c, "_windowRect", &wwin_iv },
		              { r_c, "_now", &now_iv },
		              { wa_c, "_wid", &wa_wid_iv },
		              { wa_c, "_frame", &wa_frame_iv },
		              { b_c, "_tiles", &bar_tiles_iv },
		              { b_c, "_miniTiles", &bar_mini_iv } };
		for (i = 0; i < 11; i++)
			*ivl[i].iv =
				class_getInstanceVariable(ivl[i].c, ivl[i].n);
	}
	app_tile = class_createInstance(t_c, 0);
	wtile = class_createInstance(wt_c, 0);
	list = class_createInstance(l_c, 0);
	wa1 = make_wa(wa_c, 101, b);
	wa2 = make_wa(wa_c, 102, CGRectMake(-200, 100, 300, 200));
	bar = class_createInstance(b_c, 0);
	nrect = NEW(r_c);
	CHECK(app_tile && wtile && list && wa1 && wa2 && bar && nrect);

	iv_rw(1, wtile, tf_iv, &ntf, sizeof(ntf));
	iv_rw(1, nrect, now_iv, &nat, sizeof(nat));
	object_setIvar(wtile, rect_iv, nrect);
	iv_rw(1, wtile, icon_iv, &crop, sizeof(crop));
	iv_rw(1, wtile, wwin_iv, &b, sizeof(b));
	SET_G(app_tile, 10, 700, 58, 748);
	SET_G(wtile, 64, 700, 112, 748);
	CHECK(gf_calls == 2);
	object_setIvar(
		bar, bar_tiles_iv,
		MSG1(id, CLS("NSArray"), "arrayWithObject:", id, app_tile));
	object_setIvar(
		bar, bar_mini_iv,
		MSG1(id, CLS("NSArray"), "arrayWithObject:", id, wtile));

	CHECK((hname = CFStringCreateWithFormat(
		       NULL, NULL, CFSTR("org.mak4.test.minimize.host.%ld"),
		       (long)getpid())));
	set_targets(ini, 3, 0, 0);
	CHECK(!pthread_create(&ht, NULL, host_main, (void *)hname));
	pthread_mutex_lock(&hlock);
	while (!hready)
		pthread_cond_wait(&hcond, &hlock);
	pthread_mutex_unlock(&hlock);

	bm = class_getInstanceMethod(
		wt_c, sel_registerName("beginMinMax:minimizing:animate:"));
	gm = class_getInstanceMethod(
		wa_c, sel_registerName("genieTo:direction:genie:"));
	CHECK(!mak4_minimize_start_for(bar, hname, &err) && !err &&
	      mak4_minimize_active() && !hqueries);
	CHECK(method_getImplementation(bm) != (IMP)begin_cb &&
	      method_getImplementation(gm) != (IMP)wa_gen_cb);
	iv_rw(0, app_tile, gb_iv, &gb, sizeof(gb));
	CHECK(CGRectEqualToRect(gb, CGRectZero));
	iv_rw(0, wtile, gb_iv, &gb, sizeof(gb));
	CHECK(CGRectEqualToRect(gb, CGRectZero));
	SET_G(app_tile, 20, 700, 68, 748);
	iv_rw(0, app_tile, gb_iv, &gb, sizeof(gb));
	CHECK(gf_calls == 2 && CGRectEqualToRect(gb, CGRectZero));

	wa_last_win = wa1;
	LIST_ADD(101, 1, 2);
	SYS(wa1, CGRectNull);
	CHECK(waf_c == 1 && hqueries == 1 && rect_eq(wa_frect, ini[0].icon));
	SYS(wa1, b);
	CHECK(waf_c == 2 && hqueries == 1 && rect_eq(wa_frect, b));
	SYS(wa1, CGRectMake(50, 50, 80, 60));
	CHECK(waf_c == 3 && hqueries == 1 &&
	      rect_eq(wa_frect, CGRectMake(50, 50, 80, 60)));
	REST(wa1, b, CGRectMake(1, 2, 3, 4));
	CHECK(war_c == 1 && hqueries == 1 &&
	      rect_eq(wa_rfrom, CGRectMake(1, 2, 3, 4)));
	LIST_REM(101, 1, 2);
	REST(wa1, b, CGRectNull);
	CHECK(war_c == 2 && hqueries == 2 && rect_eq(wa_rfrom, ini[0].icon));

	ini[0].icon = gc[0].icon;
	set_targets(ini, 3, 1, 0);
	wa_last_win = wa2;
	LIST_ADD(102, 1, 2);
	GENIE(wa2, 4, 1);
	CHECK(wag_c == 1 && hqueries == 3 && rect_eq(wa_grect, ini[1].icon) &&
	      wa_gdir == 1 && wa_gflag == 1);
	wa_last_win = wa1;
	for (i = 0; i < 4; i++) {
		ini[0].icon = gc[i].icon;
		set_targets(ini, 1, 1, 0);
		if (gc[i].add)
			LIST_ADD(101, 1, 2);
		else
			LIST_REM(101, 1, 2);
		GENIE(wa1, gc[i].dir_in, gc[i].genie);
		CHECK(wa_gdir == gc[i].exp && wa_gflag == gc[i].genie &&
		      rect_eq(wa_grect, ini[0].icon));
	}

	ini[0].icon = CGRectMake(100, 20, 32, 32);
	set_targets(ini, 3, 1, 0);
	wa_last_win = wa1;
	LIST_ADD(101, 1, 2);
	wa_last_win = wa2;
	LIST_ADD(102, 3, 4);
	SUCK(wa1, 1);
	CHECK(rect_eq(wa_srect, ini[0].icon) && wa_sflag == 1);
	SUCK(wa2, 1);
	CHECK(rect_eq(wa_srect, ini[2].icon) && wa_sflag == 1);
	LIST_ADD(101, 9, 9);
	SYS(wa1, CGRectNull);
	CHECK(!CGRectIsNull(wa_frect) &&
	      CGRectEqualToRect(wa_frect, CGRectZero));
	ini[0].screen.origin.x = NAN;
	set_targets(ini, 1, 0, 0);
	LIST_REM(101, 1, 2);
	GENIE(wa1, 2, 0);
	CHECK(!CGRectIsNull(wa_grect) &&
	      CGRectEqualToRect(wa_grect, CGRectZero));

	ini[0].screen.origin.x = 0;
	set_targets(ini, 3, 0, 0);
	LIST_ADD(42, 1, 2);
	win_rect = CGRectMake(-200, 100, 300, 200);
	BEGIN_T(1, 1);
	CHECK(was_min && was_anim && obs_dir == 1);
	checkframe(left);
	iv_rw(0, wtile, tf_iv, &rest, sizeof(rest));
	iv_rw(0, wtile, icon_iv, &unch, sizeof(unch));
	CHECK(rest.direction == ntf.direction &&
	      object_getIvar(wtile, rect_iv) == nrect &&
	      !memcmp(&unch, &crop, sizeof(crop)) && queries == 1 &&
	      mak4_minimize_pending() == 1 && mak4_minimize_service() == 1);
	MV(wtile, "endMinMax");
	CHECK(!mak4_minimize_pending() && !mak4_minimize_service());

	q_fails = 1;
	BEGIN_T(0, 1);
	checkframe(right);
	q_fails = 0;
	set_targets(ini, 3, 0, 1);
	iv_rw(1, wtile, icon_iv, &nat, sizeof(nat));
	BEGIN_T(1, 1);
	checkframe(nat);
	CHECK(!was_anim && strstr(mak4_minimize_status(), "mode=on-demand") &&
	      strstr(mak4_minimize_status(), "cleared=2") && !need_upd);
	CHECK(!mak4_minimize_stop() && !mak4_minimize_active() &&
	      need_upd == 1 && method_getImplementation(bm) == (IMP)begin_cb &&
	      method_getImplementation(gm) == (IMP)wa_gen_cb);

	SET_G(app_tile, 10, 700, 58, 748);
	iv_rw(0, app_tile, gb_iv, &gb, sizeof(gb));
	CHECK(gf_calls == 3 && rect_eq(gb, CGRectMake(10, 700, 48, 48)));
	pthread_mutex_lock(&hlock);
	wag_c = hqueries;
	pthread_mutex_unlock(&hlock);
	BEGIN_T(0, 1);
	checkframe(nat);
	CHECK(hqueries == wag_c);

	CFRunLoopStop(hloop);
	pthread_join(ht, NULL);
	CFRelease(hname);
	{
		id rel[7] = { app_tile, wtile, list, wa1, wa2, bar, nrect };

		for (i = 0; i < 7; i++)
			MV(rel[i], "release");
	}
	objc_autoreleasePoolPop(pool);
	puts("PASS: on-demand Path A + Path B routing, native tile clear and "
	     "clean restore");
	return 0;
}
