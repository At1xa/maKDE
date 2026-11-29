#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "background-layers.h"
#include "floor-producer.h"
#include "frame-gate.h"
#include "frame.h"
#include "lifecycle.h"
#include "menubar-fade.h"
#include "minimize-target.h"
#include "port.h"
#include "server-handoff.h"

#define EV "v16@0:8"
#define MID(o, s) MSG(id, (o), (s))
#define MV(o, s) MSG(void, (o), (s))
#define MV1(o, s, T, a) MSG1(void, (o), (s), T, (a))
#define MV2(o, s, T1, a, T2, b) MSG2(void, (o), (s), T1, (a), T2, (b))
#define E(...) fail_err(__VA_ARGS__)
#define R(rc, ...) reply(out, rc, __VA_ARGS__)
#define CMD(s) (!strcmp(cmd, s))
#define TX_BEG()                                                            \
        do {                                                                \
                MV(CLS("CATransaction"), "begin");                          \
                MV1(CLS("CATransaction"), "setDisableActions:", BOOL, YES); \
        } while (0)
#define TX_END() MV(CLS("CATransaction"), "commit")

struct hook_spec {
	const char *sel, *enc;
	IMP rep;
};

static struct {
	id dock, floor, layer, glass_root;
	void *disposed_gc;
	CGImageRef image;
	CGRect frame;
	int orientation, exact, disposed;
	double scale;
	CGDirectDisplayID display;
} state = { nil, nil, nil, nil, NULL, NULL, { { 0, 0 }, { 0, 0 } },
            -1,  1,   0,   0.0, 0 };

static const char *const sides[3] = { "south", "west", "east" };
static struct mak4_frame_assets *assets;
static char *asset_path, last_error[256];
static dispatch_source_t settle_timer;
static int disp_chg = 1, disp_reg, unload_pend;
static const struct hook_spec hspecs[];
static struct mak4_hook hooks[11];

static int
fail_err(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(last_error, sizeof(last_error), fmt, ap);
	va_end(ap);
	if (!last_error[0])
		snprintf(last_error, sizeof(last_error), "Unknown failure");
	return -1;
}

static int
reply(struct mak4_port_buf *out, int rc, const char *fmt, ...)
{
	char *s = NULL;
	va_list ap;

	va_start(ap, fmt);
	if (vasprintf(&s, fmt, ap) > 0 && s)
		mak4_port_buf_append(out, s, strlen(s));
	va_end(ap);
	free(s);
	return rc;
}

static int
reply_res(struct mak4_port_buf *out, int fail, const char *ok, const char *err)
{
	return fail ? R(1, "ERROR: %s\n", err) : R(0, "PASS: %s\n", ok);
}

static void
disp_cb(CGDirectDisplayID id, CGDisplayChangeSummaryFlags f, void *c)
{
	(void)id;
	(void)f;
	(void)c;
	__atomic_store_n(&disp_chg, 1, __ATOMIC_RELEASE);
}

static int
cf_eq(id o, const char *s)
{
	char b[256];

	return o && CFGetTypeID((CFTypeRef)o) == CFStringGetTypeID() &&
	       CFStringGetCString((CFStringRef)o, b, sizeof(b),
	                          kCFStringEncodingUTF8) &&
	       !strcmp(b, s);
}

static int
rd_iv(id o, const char *n, void *out, size_t sz, int is_obj)
{
	Ivar iv = o ? class_getInstanceVariable(object_getClass(o), n) : NULL;
	const char *enc = iv ? ivar_getTypeEncoding(iv) : NULL;

	if (!enc || (is_obj ? (enc[0] != '@' && enc[0] != '\0') :
	                      (enc[0] != '\0' && strcmp(enc, "q"))))
		return -1;
	if (is_obj && enc[0] == '@')
		*(id *)out = object_getIvar(o, iv);
	else
		memcpy(out, (const char *)o + ivar_getOffset(iv), sz);
	return 0;
}

static int
find_floor(id bar, int req, id *out)
{
	Class tc = objc_getClass("DOCKInstallTransaction"),
	      uc = objc_getClass("DOCKDesktopTile"),
	      fc = objc_getClass("_TtC8DockCore16ModernFloorLayer");
	id bf = nil, ff = nil, t, rows, fnd = nil, l;
	Ivar liv;
	unsigned long i, n;

	*out = nil;
	if (!fc)
		return E("Missing ModernFloorLayer class");
	if (rd_iv(bar, "floorLayer", &bf, sizeof(bf), 1))
		return E("Missing DockBar floorLayer field");
	if (bf && !MSG1(BOOL, bf, "isKindOfClass:", id, (id)fc))
		return E("Invalid DockBar floorLayer type");
	if (!tc || !uc || !dock_method(tc, "dockContents", "@16@0:8") ||
	    !dock_method(tc, "tileForIdentifer:", "@20@0:8i16"))
		return E("Unsupported Dock transaction API");
	if (!(t = MID(tc, "new")))
		return E("Cannot create Dock transaction");
	rows = MID(t, "dockContents");
	for (i = 0, n = mak4_count(rows); i < n; i++) {
		id r = mak4_at(rows, i), num;

		if (cf_eq(mak4_get(r, "type"), "finder")) {
			if ((num = mak4_get(r, "id")))
				fnd = MSG1(id, t, "tileForIdentifer:", int,
				           MSG(int, num, "intValue"));
			break;
		}
	}
	MV(t, "release");
	if (!fnd || !MSG1(BOOL, fnd, "isKindOfClass:", id, (id)uc) ||
	    !cf_eq(MID(fnd, "bundleIdentifier"), "com.apple.finder"))
		return E("Finder identity mismatch");
	if (!(liv = class_getInstanceVariable(object_getClass(fnd), "_layer")))
		return E("Missing Dock tile _layer field");
	if ((l = object_getIvar(fnd, liv))) {
		while (MID(l, "superlayer"))
			l = MID(l, "superlayer");
		rows = MID(l, "sublayers");
		for (i = 0, n = mak4_count(rows); i < n && !ff; i++)
			if (MSG1(BOOL, mak4_at(rows, i), "isKindOfClass:", id,
			         (id)fc))
				ff = mak4_at(rows, i);
	}
	if (ff && bf && ff != bf)
		return E("DockBar floorLayer root mismatch");
	*out = bf ? bf : ff;
	return (req && !*out) ? E("Missing live Dock floor") : 0;
}

static CGRect
expected_hit_frame(CGRect b, int ori)
{
	if (!ori) {
		b.origin.y -= 10.0;
		b.size.height += 5.0;
	} else {
		b.origin.x += ori == 1 ? -10.0 : 5.0;
		b.size.width += 5.0;
	}
	return b;
}

static int
inspect_floor(id fl, int *ori_o, id *gc_o, id *rt_o, id *hit_o, CGRect *fr_o)
{
	static const char *const sibs[3] = { "hitTestLayer", "separatorLayer",
	                                     "recentSeparatorLayer" };
	Class lc = objc_getClass("CALayer");
	int64_t o = -1;
	id gc = nil, rt = nil, hit = nil, sib = nil, par;
	CGRect f;
	size_t i;

	if (!fl || !lc)
		return E("Missing Dock floor layer");
	if (rd_iv(fl, "orientation", &o, sizeof(o), 0) || o < 0 || o > 2)
		return E("Unsupported Dock orientation");
	if (rd_iv(fl, "glassController", &gc, sizeof(gc), 1) || !gc ||
	    rd_iv(gc, "rootLayer", &rt, sizeof(rt), 1) || !rt ||
	    !MSG1(BOOL, rt, "isKindOfClass:", id, (id)lc))
		return E("Missing floor glass rootLayer");
	for (i = 0; i < 3; i++) {
		if (rd_iv(fl, sibs[i], &sib, sizeof(sib), 1))
			return E("Unsupported floor child fields");
		if (rt == sib)
			return E("Unexpected glass rootLayer alias");
		if (!i)
			hit = sib;
	}
	if (!hit || !MSG1(BOOL, hit, "isKindOfClass:", id, (id)lc))
		return E("Missing floor hitTestLayer");
	par = MID(rt, "superlayer");
	if (par != fl && !(par == nil && rt == state.glass_root))
		return E("Unexpected glass rootLayer parent");
	f = MSG(CGRect, fl, "bounds");
	if (!isfinite(f.origin.x) || !isfinite(f.origin.y) ||
	    !isfinite(f.size.width) || !isfinite(f.size.height) ||
	    f.size.width <= 0 || f.size.height <= 0)
		return E("Invalid Dock floor bounds");
	if (!o)
		f.origin.y -= 5.0;
	else
		f.origin.x += o == 1 ? -5.0 : 5.0;
	*ori_o = (int)o;
	*gc_o = gc;
	*rt_o = rt;
	*hit_o = hit;
	*fr_o = f;
	return 0;
}

static int
paint(void)
{
	double w = state.frame.size.width, h = state.frame.size.height, xp = 0,
	       yp = 0;
	CGImageRef img = mak4_frame_assets_render(
		assets, sides[state.orientation], w, h, state.scale, &xp, &yp,
		last_error, sizeof(last_error));

	if (!img)
		return -1;
	MV1(state.layer, "setContentsScale:", double, state.scale);
	MV1(state.layer, "setContents:", id, (id)img);
	MV1(state.layer, "setContentsCenter:", CGRect,
	    CGRectMake(xp / w, yp / h, 1.0 - 2.0 * xp / w,
	               1.0 - 2.0 * yp / h));
	if (state.image)
		CGImageRelease(state.image);
	state.image = img;
	state.exact = 1;
	return 0;
}

static int
unhook_restore(int chk)
{
	int rc = 0, was = state.disposed;
	id d = state.dock;
	char ge[128];
	size_t i;

	for (i = 0; i < 11; i++)
		if (!mak4_hook_remove(&hooks[i]) && chk)
			rc = E("Another plug-in replaced a Dock hook");
	if (mak4_floor_producer_restore_gate(ge, sizeof(ge)) && chk)
		rc = E("%s", ge);
	if (state.layer)
		MV(state.layer, "removeFromSuperlayer");
	state.disposed = 0;
	state.disposed_gc = NULL;
	TX_BEG();
	mak4_background_restore();
	if (was && d && !mak4_floor_producer_gated())
		MV(d, "activateFloor");
	TX_END();
	return rc;
}

static void
fail_rt(const char *msg)
{
	if (msg && msg != last_error)
		snprintf(last_error, sizeof(last_error), "%s",
		         *msg ? msg : "Unknown failure");
	unhook_restore(0);
}

static int
settle_now(void)
{
	int rc;

	if (!assets || !state.layer || state.exact)
		return 0;
	TX_BEG();
	rc = paint();
	TX_END();
	return rc;
}

static void
settle_work(void *c)
{
	(void)c;
	if (settle_now())
		fail_rt(NULL);
}

static void
settle_cb(void *c)
{
	(void)c;
	dispatch_group_enter(mak4_calls());
	if (mak4_try(settle_work, NULL))
		fail_rt("Dock background settle exception");
	dispatch_group_leave(mak4_calls());
}

static int
check_retired(id gc, id rt)
{
	if (!mak4_floor_producer_gated())
		return E("Floor producer gate inactive");
	return mak4_floor_controller_disposed(gc, rt, NULL, last_error,
	                                      sizeof(last_error)) ?
	               -1 :
	               0;
}

static int
update_bg(void)
{
	int ori = -1, mv, rst, rc = 0;
	id gc = nil, rt = nil, hit = nil, subs;
	CGRect fr;
	double sc = state.scale;
	CGDirectDisplayID disp = CGMainDisplayID();

	if (inspect_floor(state.floor, &ori, &gc, &rt, &hit, &fr))
		return -1;
	(void)hit;
	if (__atomic_exchange_n(&disp_chg, 0, __ATOMIC_ACQ_REL) ||
	    disp != state.display || sc <= 0.0) {
		CGDisplayModeRef m = CGDisplayCopyDisplayMode(disp);
		double pw, w;

		if (!m)
			return E("Cannot read display mode");
		pw = (double)CGDisplayModeGetPixelWidth(m);
		w = (double)CGDisplayModeGetWidth(m);
		CGDisplayModeRelease(m);
		if (w <= 0 || pw <= 0)
			return E("Invalid display mode dimensions");
		sc = pw / w;
	}
	state.display = disp;
	mv = !CGRectEqualToRect(fr, state.frame);
	rst = ori != state.orientation || sc != state.scale;
	TX_BEG();
	if (mv || rst) {
		MV1(state.layer, "setFrame:", CGRect, fr);
		state.frame = fr;
		state.orientation = ori;
		state.scale = sc;
	}
	if (rst || !state.image) {
		rc = paint();
	} else if (mv) {
		state.exact = 0;
		if (!settle_timer) {
			settle_timer = dispatch_source_create(
				DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
				dispatch_get_main_queue());
			dispatch_source_set_event_handler_f(settle_timer,
			                                    settle_cb);
			dispatch_resume(settle_timer);
		}
		dispatch_source_set_timer(
			settle_timer,
			dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC),
			DISPATCH_TIME_FOREVER, 10 * NSEC_PER_MSEC);
	}
	if (!rc) {
		if (!state.disposed || state.disposed_gc != (void *)gc ||
		    state.glass_root != rt) {
			if (!(rc = mak4_floor_controller_dispose(
				      gc, rt, NULL, last_error,
				      sizeof(last_error)))) {
				mak4_assign(&state.glass_root, rt);
				state.disposed_gc = (void *)gc;
				state.disposed = 1;
				mak4_background_detach(0, rt);
			}
		} else {
			rc = check_retired(gc, rt);
		}
		subs = MID(state.floor, "sublayers");
		if (!rc && (MID(state.layer, "superlayer") != state.floor ||
		            mak4_at(subs, 0) != state.layer)) {
			MV(state.layer, "removeFromSuperlayer");
			MV2(state.floor, "insertSublayer:atIndex:", id,
			    state.layer, unsigned int, 0U);
		}
	}
	TX_END();
	return rc;
}

struct sync_ctx {
	id bar;
	int rc;
};

static void
sync_work(void *raw)
{
	struct sync_ctx *c = raw;
	id fl = nil;
	CGRect b;

	if (!state.floor) {
		if (find_floor(c->bar, 0, &fl)) {
			c->rc = -1;
			return;
		}
		b = fl ? MSG(CGRect, fl, "bounds") : CGRectZero;
		if (!fl || b.size.width <= 0 || b.size.height <= 0)
			return;
		state.floor = MID(fl, "retain");
		state.layer = MID(MID(CLS("CALayer"), "layer"), "retain");
		MV1(state.layer, "setName:", id, STR("mak4-panel-background"));
	}
	c->rc = update_bg();
}

static void
after_ev(id s, int mark)
{
	struct sync_ctx c = { s, 0 };

	if (mark)
		__atomic_store_n(&disp_chg, 1, __ATOMIC_RELEASE);
	if (!assets || !state.dock || s != state.dock || last_error[0])
		return;
	if (mak4_try(sync_work, &c))
		fail_rt("Dock background update exception");
	else if (c.rc)
		fail_rt(NULL);
}

static IMP
orig_of(SEL sel)
{
	size_t i;

	for (i = 0; i < 11; i++)
		if (hooks[i].method && method_getName(hooks[i].method) == sel)
			return hooks[i].original;
	return NULL;
}

#define HOOK_CALL(nm, d, p, fn, a)                  \
        static void nm p                            \
        {                                           \
                IMP orig;                           \
                dispatch_group_enter(mak4_calls()); \
                if ((orig = orig_of(c)))            \
                        ((fn)orig) a;               \
                after_ev(s, d);                     \
                dispatch_group_leave(mak4_calls()); \
        }

HOOK_CALL(on_void, 0, (id s, SEL c), void (*)(id, SEL), (s, c))
HOOK_CALL(on_disp, 1, (id s, SEL c), void (*)(id, SEL), (s, c))
HOOK_CALL(on_rect, 0, (id s, SEL c, CGRect r), void (*)(id, SEL, CGRect),
          (s, c, r))
HOOK_CALL(on_long, 0, (id s, SEL c, long v), void (*)(id, SEL, long),
          (s, c, v))
HOOK_CALL(on_obj, 0, (id s, SEL c, id a), void (*)(id, SEL, id), (s, c, a))
HOOK_CALL(on_ob, 0, (id s, SEL c, id a, BOOL g), void (*)(id, SEL, id, BOOL),
          (s, c, a, g))

static const struct hook_spec hspecs[11] = {
	{ "setFloorFrame:", "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16",
	  (IMP)on_rect },
	{ "setFloorOrientation:", "v24@0:8q16", (IMP)on_long },
	{ "appearanceDidChange:", "v24@0:8@16", (IMP)on_obj },
	{ "materialStyleChanged", EV, (IMP)on_void },
	{ "borderStyleChanged", EV, (IMP)on_void },
	{ "floorScaleFactorChanged", EV, (IMP)on_void },
	{ "floorDisplayReconfigured", EV, (IMP)on_disp },
	{ "forceFloorLayout", EV, (IMP)on_void },
	{ "activateFloor", EV, (IMP)on_void },
	{ "maximumHDRHeadroomChanged", EV, (IMP)on_void },
	{ "iconAppearanceDidChange:glassOnlyNeedsToChange:", "v28@0:8@16B24",
	  (IMP)on_ob }
};

static int
hooks_active(int all)
{
	size_t i;

	for (i = 0; i < 11; i++) {
		int on = hooks[i].method &&
		         method_getImplementation(hooks[i].method) ==
		                 hooks[i].replacement;

		if (all ? !on : hooks[i].method != NULL)
			return !all;
	}
	return all;
}

static int
restore_all(void)
{
	int rc;

	if (settle_timer) {
		dispatch_source_cancel(settle_timer);
		dispatch_release(settle_timer);
		settle_timer = NULL;
	}
	if (disp_reg) {
		CGDisplayRemoveReconfigurationCallback(disp_cb, NULL);
		disp_reg = 0;
	}
	__atomic_store_n(&disp_chg, 1, __ATOMIC_RELEASE);
	rc = unhook_restore(1);
	mak4_assign(&state.layer, nil);
	mak4_assign(&state.glass_root, nil);
	mak4_assign(&state.floor, nil);
	mak4_assign(&state.dock, nil);
	if (state.image) {
		CGImageRelease(state.image);
		state.image = NULL;
	}
	state.frame = CGRectNull;
	state.orientation = -1;
	state.scale = 0;
	state.exact = 1;
	state.display = 0;
	mak4_frame_assets_close(assets);
	assets = NULL;
	free(asset_path);
	asset_path = NULL;
	if (!rc)
		last_error[0] = '\0';
	MV(CLS("CATransaction"), "flush");
	return rc;
}

static int
verify_state(void)
{
	id lf = nil, gc = nil, rt = nil, hit = nil, subs;
	int ori = -1;
	CGRect exp, hexp;

	if (!assets || !state.dock || !state.floor || !state.layer ||
	    !state.image)
		return E("No active panel background");
	if (last_error[0] || settle_now() || find_floor(state.dock, 1, &lf))
		return -1;
	if (lf != state.floor)
		return E("Dock recreated its floor");
	if (MID(state.layer, "superlayer") != state.floor)
		return E("Panel background layer detached");
	subs = MID(state.floor, "sublayers");
	if (!mak4_count(subs) || mak4_at(subs, 0) != state.layer)
		return E("Panel layer not at index 0");
	if (MSG(BOOL, state.layer, "isHidden"))
		return E("Panel background layer is hidden");
	if (MID(state.layer, "contents") != (id)state.image)
		return E("Background image was replaced");
	if (inspect_floor(state.floor, &ori, &gc, &rt, &hit, &exp))
		return -1;
	if (ori != state.orientation ||
	    !CGRectEqualToRect(MSG(CGRect, state.layer, "frame"), exp))
		return E("Background geometry diverged");
	hexp = expected_hit_frame(MSG(CGRect, state.floor, "bounds"), ori);
	if (MID(hit, "superlayer") != state.floor ||
	    !CGRectEqualToRect(MSG(CGRect, hit, "frame"), hexp))
		return E("hitTestLayer geometry diverged");
	if (!state.disposed || state.disposed_gc != (void *)gc)
		return E("Native floor was not disposed");
	if (MID(rt, "superlayer") != nil || !mak4_background_detached())
		return E("Stock glass rootLayer returned");
	if (check_retired(gc, rt))
		return -1;
	return hooks_active(1) ? 0 : E("Layout hooks inactive");
}

static int
cmd_set(const char *dir, struct mak4_port_buf *out)
{
	struct mak4_frame_assets *prep;
	id bar, fl = nil;
	Class cls;
	Method ms[11];
	char oerr[256] = "";
	size_t i;
	CGRect b;

	if (assets && asset_path && !strcmp(asset_path, dir) &&
	    mak4_floor_producer_gated() && hooks_active(1) &&
	    (!state.floor || (!update_bg() && !verify_state())))
		return R(0, "PASS: Dock panel background already applied.\n");
	if (!(prep = mak4_frame_assets_open(dir, oerr, sizeof(oerr))))
		return R(1, "ERROR: %s\n", oerr);
	if (!(bar = dock_bar_retain())) {
		mak4_frame_assets_close(prep);
		return R(1, "ERROR: Cannot locate the live DockBar\n");
	}
	restore_all();
	last_error[0] = '\0';
	assets = prep;
	asset_path = strdup(dir);
	state.dock = bar;
	cls = object_getClass(bar);
	if (!asset_path) {
		E("Out of memory");
	} else if (CGDisplayRegisterReconfigurationCallback(disp_cb, NULL)) {
		E("Cannot watch display changes");
	} else if (!dock_method(cls, "floorFrame",
	                        "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8")) {
		E("Missing DockBar floorFrame");
	} else {
		disp_reg = 1;
		for (i = 0; i < 11; i++)
			if (!(ms[i] = dock_method(cls, hspecs[i].sel,
			                          hspecs[i].enc))) {
				E("Missing DockBar %s", hspecs[i].sel);
				goto fail;
			}
		if (mak4_floor_producer_gate_dock(last_error,
		                                  sizeof(last_error)))
			goto fail;
		for (i = 0; i < 11; i++)
			mak4_hook_install(&hooks[i], ms[i], hspecs[i].rep);
		if (!find_floor(state.dock, 0, &fl)) {
			b = fl ? MSG(CGRect, fl, "bounds") : CGRectZero;
			if (!fl || b.size.width <= 0 || b.size.height <= 0)
				return 0;
			state.floor = MID(fl, "retain");
			state.layer =
				MID(MID(CLS("CALayer"), "layer"), "retain");
			MV1(state.layer, "setName:", id,
			    STR("mak4-panel-background"));
			if (!update_bg() && (MV(CLS("CATransaction"), "flush"),
			                     !verify_state()))
				return 0;
		}
	}
fail:
	R(1, "ERROR: %s\n", last_error);
	restore_all();
	return 1;
}

static int
cmd_test_layout(struct mak4_port_buf *out)
{
	CGRect ofl, ofr, ohit, gr, tmp;
	id gc = nil, rt = nil, hit = nil;
	double olen, glen;
	int ori, ok;

	if (verify_state() ||
	    inspect_floor(state.floor, &ori, &gc, &rt, &hit, &tmp))
		return R(1, "ERROR: %s\n", last_error);
	ofl = MSG(CGRect, state.dock, "floorFrame");
	ohit = MSG(CGRect, hit, "frame");
	ofr = state.frame;
	ori = state.orientation;
	gr = ofl;
	if (!ori)
		gr.size.width += 64.0;
	else
		gr.size.height += 64.0;
	TX_BEG();
	MV1(state.dock, "setFloorFrame:", CGRect, gr);
	MV(state.dock, "forceFloorLayout");
	ok = !verify_state();
	olen = !ori ? ofr.size.width : ofr.size.height;
	glen = !ori ? state.frame.size.width : state.frame.size.height;
	if (ok && glen == olen)
		ok = !E("Dock did not resize floor");
	if (ok && CGRectEqualToRect(MSG(CGRect, hit, "frame"), ohit))
		ok = !E("hitTestLayer did not resize");
	MV1(state.dock, "setFloorFrame:", CGRect, ofl);
	MV(state.dock, "forceFloorLayout");
	TX_END();
	if (!ok || verify_state() ||
	    (!CGRectEqualToRect(state.frame, ofr) &&
	     E("Geometry restore failed")) ||
	    (!CGRectEqualToRect(MSG(CGRect, hit, "frame"), ohit) &&
	     E("hitTestLayer restore failed")))
		return R(1, "ERROR: %s\n", last_error);
	return R(0,
	         "PASS: live resize hook followed %g -> %gpt with zero "
	         "native floor production and restored original "
	         "dimensions.\n",
	         olen, glen);
}

static int
dispatch_cmd(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	const char *cmd, *fe = NULL;
	char ln[256];
	int rc;
	struct mak4_menubar_fade_stats s;

	if (argc != 2 && !(argc == 1 && !strcmp(argv[0], "server-status")))
		return R(1, "ERROR: usage: COMMAND ASSET_DIR\n");
	unload_pend = 0;
	cmd = !strcmp(argv[0], "toggle") ? (assets ? "restore" : "set") :
	                                   argv[0];
	if (CMD("frames-retire"))
		return reply_res(out, dock_frames_retire(&fe),
		                 "Dock production retired.",
		                 fe ? fe : "Dock retirement failed");
	if (CMD("frames-restore"))
		return dock_frames_restore(),
		       reply_res(out,
		                 dock_frames_retired() ||
		                         mak4_minimize_active(),
		                 "Dock production restored.",
		                 "Cannot restore Dock hooks");
	if (CMD("frames-status"))
		return R(0,
		         "%s: Dock production %s, held=%lu, minimized=%lu, "
		         "tiles=%lu, regions=%lu, rectangles=%lu; %s.\n",
		         dock_frames_retired() ? "PASS" : "ERROR",
		         dock_frames_retired() ? "retired" : "active",
		         dock_frames_held(), dock_frames_refused(),
		         dock_frames_tiles(), dock_frames_regions(),
		         dock_frames_rectangles(), mak4_minimize_status());
	if (CMD("server-handoff") || CMD("server-status")) {
		rc = cmd[7] == 'h' ? mak4_dock_server_handoff(argv[1], ln,
		                                              sizeof(ln)) :
		                     0;
		if (cmd[7] == 's')
			mak4_dock_server_status(ln, sizeof(ln));
		return R(rc ? 1 : 0, "%s", ln);
	}
	if (CMD("fade-on"))
		return reply_res(out, !mak4_menubar_fade_install(),
		                 "panel follows the Dock's menu-bar fade.",
		                 mak4_menubar_fade_error());
	if (CMD("fade-off"))
		return mak4_menubar_fade_restore(),
		       reply_res(out, 0, "panel fade released.", NULL);
	if (CMD("fade-status")) {
		mak4_menubar_fade_stats(&s);
		return R(0,
		         "%s, fades=%lu, clears=%lu, applied=%lu, alpha=%g, "
		         "minAlpha=%g, windows=%zu.\n",
		         s.active ? "PASS: panel follows menu-bar fade" :
		                    "ERROR: panel fade not installed",
		         s.fades, s.clears, s.applied, s.last_alpha,
		         s.min_alpha, s.windows);
	}
	if (CMD("set")) {
		if (cmd_set(argv[1], out))
			return 1;
	} else if (CMD("restore")) {
		return assets ? reply_res(out, restore_all(),
		                          "original Dock background restored; "
		                          "layout hooks removed.",
		                          last_error) :
		                reply_res(out, 0,
		                          "Dock background was not themed.",
		                          NULL);
	} else if (CMD("test-layout")) {
		return cmd_test_layout(out);
	} else if (CMD("verify")) {
		if (!assets)
			return R(1, "ERROR: No active panel background\n");
		if (state.layer ?
		            verify_state() :
		            (!mak4_floor_producer_gated() ?
		                     E("Floor producer gate inactive") :
		             !hooks_active(1) ? E("Layout hooks inactive") :
		                                0))
			return R(1, "ERROR: %s\n", last_error);
	} else {
		return R(1, "ERROR: Unknown command\n");
	}
	if (!state.floor && (CMD("set") || CMD("verify")))
		return R(0, "PASS: Dock panel background armed.\n");
	return R(0,
	         "PASS: Dock %s frame %gx%gpt @%gx; native floor production "
	         "retired; layout hooks active.\n",
	         sides[state.orientation], state.frame.size.width,
	         state.frame.size.height, state.scale);
}

struct dispatch_ctx {
	int argc;
	const char *const *argv;
	struct mak4_port_buf *out;
	int rc;
};

static void
dispatch_work(void *r)
{
	struct dispatch_ctx *c = r;

	c->rc = dispatch_cmd(c->argc, c->argv, c->out);
}

static int
runtime_handle(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	struct dispatch_ctx c = { argc, argv, out, 1 };

	return mak4_try(dispatch_work, &c) ?
	               R(1, "ERROR: Dock command threw an exception\n") :
	               c.rc;
}

static int
ready_to_unload(void)
{
	return !assets && !hooks_active(0) && !mak4_floor_producer_gated() &&
	       !state.disposed && !state.disposed_gc && !settle_timer &&
	       !disp_reg && !state.dock && !state.floor && !state.layer &&
	       !state.glass_root && !state.image &&
	       !mak4_menubar_fade_active() && !dock_frames_retired() &&
	       !mak4_minimize_active() && !mak4_dock_server_away();
}

static void
retry_unload(void)
{
	if (unload_pend && ready_to_unload()) {
		unload_pend = 0;
		mak4_dock_server_release();
		mak4_port_unload(mak4_calls(), ready_to_unload);
	}
}

static void
release_work(void *c)
{
	(void)c;
	dock_frames_restore();
	mak4_menubar_fade_restore();
	if (assets || hooks_active(0) || mak4_floor_producer_gated() ||
	    state.dock || state.floor || state.layer || state.disposed)
		restore_all();
}

static void
runtime_release(void)
{
	mak4_try(release_work, NULL);
	unload_pend = 1;
	mak4_dock_server_on_return(retry_unload);
	retry_unload();
}
