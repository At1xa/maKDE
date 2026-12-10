#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "dock-objc.h"
#include "floor.h"
#include "frame.h"
#include "menubar-fade.h"
#include "minimize-target.h"
#include "port.h"
#include "retire.h"
#include "server-handoff.h"
#define E(...) (snprintf(last_error, 256, __VA_ARGS__), -1)
#define R(rc, ...) mak4_port_reply(out, rc, __VA_ARGS__)
#define RRES(f, ok, er) \
        ((f) ? R(1, "ERROR: %s\n", er) : R(0, "PASS: %s\n", ok))
#define CMD(s) (!strcmp(cmd, s))
#define CHK_RET(g, r)                                                       \
        (!mak4_floor_producer_gated() ? E("Floor producer gate inactive") : \
         mak4_floor_controller_disposed(g, r, 0, last_error, 256) ? -1 :    \
                                                                    0)
static struct {
	id dock, floor, layer, glass_root;
	void *disposed_gc;
	CGImageRef image;
	CGRect frame;
	int orientation, exact, disposed;
	double scale;
	CGDirectDisplayID display;
} state = { nil, nil, nil, nil, 0, 0, { { 0, 0 }, { 0, 0 } }, -1, 1, 0, 0, 0 };
static const char *const sides[3] = { "south", "west", "east" };
static struct mak4_frame_assets *assets;
static char *asset_path, last_error[256];
static dispatch_source_t settle_timer;
static int disp_chg = 1, disp_reg, unload_pend;
static const struct dock_method_hook hspecs[];
static struct mak4_hook hooks[11];
static void
disp_cb(CGDirectDisplayID i UN, CGDisplayChangeSummaryFlags f UN, void *c UN)
{
	STORE(disp_chg, 1);
}
static int
rd_iv(id o, const char *n, void *out, size_t sz, int is_obj)
{
	Ivar iv = o ? GIV(object_getClass(o), n) : 0;
	const char *e = iv ? ivar_getTypeEncoding(iv) : 0;
	if (!e || (is_obj ? (e[0] != '@' && e[0]) : (e[0] && strcmp(e, "q"))))
		return -1;
	if (is_obj && e[0] == '@')
		*(id *)out = object_getIvar(o, iv);
	else
		memcpy(out, (const char *)o + ivar_getOffset(iv), sz);
	return 0;
}
static int
find_floor(id bar, int req, id *out)
{
	Class fc = GC("_TtC8DockCore16ModernFloorLayer");
	id bf = nil;
	if (*out = nil,
	    !fc || rd_iv(bar, "floorLayer", &bf, 8, 1) || (bf && !ISK(bf, fc)))
		return E("Invalid DockBar floorLayer");
	return *out = bf, req && !bf ? E("Missing live Dock floor") : 0;
}
static CGRect
expected_hit_frame(CGRect b, int ori)
{
	if (!ori)
		b.origin.y -= 10, b.size.height += 5;
	else
		b.origin.x += ori == 1 ? -10 : 5, b.size.width += 5;
	return b;
}
static int
inspect_floor(id fl, int *ori_o, id *gc_o, id *rt_o, id *hit_o, CGRect *fr_o)
{
	static const char *const sibs[3] = { "hitTestLayer", "separatorLayer",
	                                     "recentSeparatorLayer" };
	Class lc = GC("CALayer");
	int64_t o = -1;
	id gc = nil, rt = nil, hit = nil, sib = nil, par;
	CGRect f;
	int i;
	if (!fl || !lc || rd_iv(fl, "orientation", &o, 8, 0) || o < 0 ||
	    o > 2 || rd_iv(fl, "glassController", &gc, 8, 1) || !gc ||
	    rd_iv(gc, "rootLayer", &rt, 8, 1) || !rt || !ISK(rt, lc))
		return E("Missing floor layer or glass rootLayer");
	for (i = 0; i < 3; i++) {
		if (rd_iv(fl, sibs[i], &sib, 8, 1) || rt == sib)
			return E("Unsupported floor child fields");
		Z(!i, hit = sib);
	}
	par = MID(rt, "superlayer"), f = MSG(CGRect, fl, "bounds");
	if (!hit || !ISK(hit, lc) ||
	    (par != fl && !(par == nil && rt == state.glass_root)) ||
	    !isfinite(f.origin.x) || !isfinite(f.origin.y) ||
	    !isfinite(f.size.width) || !isfinite(f.size.height) ||
	    f.size.width <= 0 || f.size.height <= 0)
		return E("Invalid floor hitTestLayer or bounds");
	if (!o)
		f.origin.y -= 5;
	else
		f.origin.x += o == 1 ? -5 : 5;
	return *ori_o = (int)o, *gc_o = gc, *rt_o = rt, *hit_o = hit,
	       *fr_o = f, 0;
}
static int
paint(void)
{
	double w = state.frame.size.width, h = state.frame.size.height;
	double xp = 0, yp = 0;
	CGImageRef img = mak4_frame_assets_render(
		assets, sides[state.orientation], w, h, state.scale, &xp, &yp,
		last_error, 256);
	if (!img)
		return -1;
	MV1(state.layer, "setContentsScale:", double, state.scale);
	MV1(state.layer, "setContents:", id, (id)img);
	MV1(state.layer, "setContentsCenter:", CGRect,
	    CGRectMake(xp / w, yp / h, 1 - 2 * xp / w, 1 - 2 * yp / h));
	Z(state.image, CGImageRelease(state.image));
	return state.image = img, state.exact = 1, 0;
}
static int
unhook_restore(int chk)
{
	int rc = 0, was = state.disposed;
	id d = state.dock;
	Class tx;
	char ge[128];
	Z(!dock_hooks_set(hooks, 0, 0, 11, 0) && chk,
	  rc = E("Another plug-in replaced a Dock hook"));
	Z(mak4_floor_producer_restore_gate(ge, 128) && chk, rc = E("%s", ge));
	Z(state.layer, MV(state.layer, "removeFromSuperlayer"));
	state.disposed = 0, state.disposed_gc = 0;
	tx = dock_tx(Nil, 0), mak4_background_restore();
	Z(was && d && !mak4_floor_producer_gated(), MV(d, "activateFloor"));
	return Z(tx, dock_tx(tx, 0)), rc;
}
static int
settle_now(void)
{
	Class tx;
	int rc;
	if (!assets || !state.layer || state.exact)
		return 0;
	return tx = dock_tx(Nil, 0), rc = paint(), Z(tx, dock_tx(tx, 0)), rc;
}
static void
settle_work(void *c UN)
{
	Z(settle_now(), unhook_restore(0));
}
static void
settle_cb(void *c UN)
{
	Z((ENT, mak4_try(settle_work, 0)),
	  ((void)E("Dock background settle exception"), unhook_restore(0))),
		LV;
}
static int
update_bg(void)
{
	int ori = -1, mv, rst, rc = 0;
	id gc = nil, rt = nil, hit = nil, subs;
	Class tx;
	CGRect fr;
	double sc = state.scale;
	CGDirectDisplayID disp = CGMainDisplayID();
	if (inspect_floor(state.floor, &ori, &gc, &rt, &hit, &fr))
		return -1;
	if (__atomic_exchange_n(&disp_chg, 0, __ATOMIC_ACQ_REL) ||
	    disp != state.display || sc <= 0) {
		CGDisplayModeRef m = CGDisplayCopyDisplayMode(disp);
		double pw, w;
		if (!m)
			return E("Cannot read display mode");
		pw = (double)CGDisplayModeGetPixelWidth(m);
		w = (double)CGDisplayModeGetWidth(m), CGDisplayModeRelease(m);
		if (w <= 0 || pw <= 0)
			return E("Invalid display mode dimensions");
		sc = pw / w;
	}
	state.display = disp, mv = !EQ(fr, state.frame);
	rst = ori != state.orientation || sc != state.scale;
	tx = dock_tx(Nil, 0);
	Z(mv || rst,
	  (MV1(state.layer, "setFrame:", CGRect, fr), state.frame = fr,
	   state.orientation = ori, state.scale = sc));
	if (rst || !state.image)
		rc = paint();
	else if (mv) {
		state.exact = 0;
		if (!settle_timer) {
			settle_timer = dispatch_source_create(
				DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
				dispatch_get_main_queue());
			dispatch_source_set_event_handler_f(settle_timer,
			                                    settle_cb);
			dispatch_resume(settle_timer);
		}
		dispatch_source_set_timer(settle_timer,
		                          dispatch_time(0, 150000000),
		                          DISPATCH_TIME_FOREVER, 10000000);
	}
	if (!rc) {
		if (!state.disposed || state.disposed_gc != (void *)gc ||
		    state.glass_root != rt) {
			if (!(rc = mak4_floor_controller_dispose(
				      gc, rt, 0, last_error, 256)))
				mak4_assign(&state.glass_root, rt),
					state.disposed_gc = (void *)gc,
					state.disposed = 1,
					mak4_background_detach(0, rt);
		} else
			rc = CHK_RET(gc, rt);
		subs = MID(state.floor, "sublayers");
		Z(!rc && (MID(state.layer, "superlayer") != state.floor ||
		          mak4_at(subs, 0) != state.layer),
		  (MV(state.layer, "removeFromSuperlayer"),
		   MV2(state.floor, "insertSublayer:atIndex:", id, state.layer,
		       unsigned, 0U)));
	}
	return Z(tx, dock_tx(tx, 0)), rc;
}
static int
attach_floor(id bar, int *ready)
{
	id fl = nil;
	CGRect b;
	if (*ready = 1, state.floor)
		return 0;
	if (find_floor(bar, 0, &fl))
		return -1;
	b = fl ? MSG(CGRect, fl, "bounds") : CGRectZero;
	if (!fl || b.size.width <= 0 || b.size.height <= 0)
		return *ready = 0, 0;
	state.floor = MT(fl), state.layer = MT(MID(CLS("CALayer"), "layer"));
	return MV1(state.layer, "setName:", id, STR("mak4-panel-background")),
	       0;
}
struct sync_ctx {
	id bar;
	int rc;
};
static void
sync_work(void *raw)
{
	struct sync_ctx *c = raw;
	int r;
	c->rc = attach_floor(c->bar, &r) ? -1 : (r ? update_bg() : 0);
}
static void
after_ev(id s, int mark)
{
	struct sync_ctx c = { s, 0 };
	Z(mark, STORE(disp_chg, 1));
	if (!assets || !state.dock || s != state.dock || last_error[0])
		return;
	if (mak4_try(sync_work, &c))
		E("Dock background update exception"), unhook_restore(0);
	else
		Z(c.rc, unhook_restore(0));
}
#define BGH(nm, args, fn, mk, ...)                      \
        static void nm args                             \
        {                                               \
                IMP o;                                  \
                ENT;                                    \
                if ((o = dock_hook_orig(hooks, 11, c))) \
                        ((fn)o)(__VA_ARGS__);           \
                after_ev(s, mk), LV;                    \
        }
BGH(on_i, (id s, SEL c, uintptr_t a, uintptr_t b),
    void (*)(id, SEL, uintptr_t, uintptr_t), 0, s, c, a, b)
BGH(on_disp, (id s, SEL c), void (*)(id, SEL), 1, s, c)
BGH(on_rect, (id s, SEL c, CGRect r), void (*)(id, SEL, CGRect), 0, s, c, r)
static const struct dock_method_hook hspecs[11] = { DOCK_FLOOR_HOOKS(
	on_rect, on_i, on_i, on_i, on_disp, on_i) };
static int
hooks_active(int all)
{
	size_t i;
	for (i = 0; i < 11; i++)
		if (all ? !dock_hook_active(&hooks[i]) : hooks[i].method != 0)
			return !all;
	return all;
}
static int
restore_all(void)
{
	int rc;
	Z(settle_timer, (dispatch_source_cancel(settle_timer),
	                 dispatch_release(settle_timer), settle_timer = 0));
	Z(disp_reg,
	  (CGDisplayRemoveReconfigurationCallback(disp_cb, 0), disp_reg = 0));
	STORE(disp_chg, 1), rc = unhook_restore(1);
	mak4_assign(&state.layer, nil), mak4_assign(&state.glass_root, nil);
	mak4_assign(&state.floor, nil), mak4_assign(&state.dock, nil);
	Z(state.image, (CGImageRelease(state.image), state.image = 0));
	state.frame = CGRectNull, state.orientation = -1, state.scale = 0;
	state.exact = 1, state.display = 0;
	mak4_frame_assets_close(assets), assets = 0, free(asset_path);
	asset_path = 0, Z(!rc, last_error[0] = 0);
	return MV(CLS("CATransaction"), "flush"), rc;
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
	if (last_error[0] || settle_now() || find_floor(state.dock, 1, &lf) ||
	    inspect_floor(state.floor, &ori, &gc, &rt, &hit, &exp))
		return -1;
	subs = MID(state.floor, "sublayers");
	hexp = expected_hit_frame(MSG(CGRect, state.floor, "bounds"), ori);
	if (lf != state.floor ||
	    MID(state.layer, "superlayer") != state.floor ||
	    !mak4_count(subs) || mak4_at(subs, 0) != state.layer ||
	    MSG(BOOL, state.layer, "isHidden") ||
	    MID(state.layer, "contents") != (id)state.image ||
	    ori != state.orientation ||
	    !EQ(MSG(CGRect, state.layer, "frame"), exp) ||
	    MID(hit, "superlayer") != state.floor ||
	    !EQ(MSG(CGRect, hit, "frame"), hexp) || !state.disposed ||
	    state.disposed_gc != (void *)gc || MID(rt, "superlayer") != nil ||
	    !mak4_background_detached())
		return E("Dock background state diverged");
	return CHK_RET(gc, rt) ? -1 :
	       hooks_active(1) ? 0 :
	                         E("Layout hooks inactive");
}
static int
dispatch_cmd(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	const char *cmd, *fe = 0, *miss;
	char ln[256] = "";
	int rc, ready, ori, ok;
	struct mak4_menubar_fade_stats s;
	if (argc != 2 && !(argc == 1 && !strcmp(argv[0], "server-status")))
		return R(1, "ERROR: usage: COMMAND ASSET_DIR\n");
	unload_pend = 0;
	cmd = !strcmp(argv[0], "toggle") ? (assets ? "restore" : "set") :
	                                   argv[0];
	if (CMD("frames-retire"))
		return RRES(dock_frames_retire(&fe),
		            "Dock production retired.",
		            fe ? fe : "Dock retirement failed");
	if (CMD("frames-restore"))
		return dock_frames_restore(),
		       RRES(dock_frames_retired() || mak4_minimize_active(),
		            "Dock production restored.",
		            "Cannot restore Dock hooks");
	if (CMD("frames-status"))
		return R(0,
		         "%s: Dock production %s, held=%lu, tiles=%lu, "
		         "regions=%lu, rectangles=%lu; %s.\n",
		         dock_frames_retired() ? "PASS" : "ERROR",
		         dock_frames_retired() ? "retired" : "active",
		         dock_frames_held(), dock_frames_tiles(),
		         dock_frames_regions(), dock_frames_rectangles(),
		         mak4_minimize_status());
	if (CMD("server-handoff") || CMD("server-status"))
		return rc = cmd[7] == 'h' ?
		                    mak4_dock_server_handoff(argv[1], ln,
		                                             256) :
		                    (mak4_dock_server_status(ln, 256), 0),
		       R(rc ? 1 : 0, "%s", ln);
	if (CMD("fade-on"))
		return RRES(!mak4_menubar_fade_install(),
		            "panel follows the Dock's menu-bar fade.",
		            mak4_menubar_fade_error());
	if (CMD("fade-off"))
		return mak4_menubar_fade_restore(),
		       RRES(0, "panel fade released.", "");
	if (CMD("fade-status"))
		return mak4_menubar_fade_stats(&s),
		       R(0,
		         "%s, fades=%lu, clears=%lu, applied=%lu, alpha=%g, "
		         "minAlpha=%g, windows=%zu.\n",
		         s.active ? "PASS: panel follows menu-bar fade" :
		                    "ERROR: panel fade not installed",
		         s.fades, s.clears, s.applied, s.last_alpha,
		         s.min_alpha, s.windows);
	if (CMD("set")) {
		struct mak4_frame_assets *prep;
		id bar;
		Class cls;
		Method ms[11];
		if (assets && asset_path && !strcmp(asset_path, argv[1]) &&
		    mak4_floor_producer_gated() && hooks_active(1) &&
		    (!state.floor || (!update_bg() && !verify_state())))
			return R(0, "PASS: Dock panel background already "
			            "applied.\n");
		if (!(prep = mak4_frame_assets_open(argv[1], ln, 256)))
			return R(1, "ERROR: %s\n", ln);
		if (!(bar = dock_bar_retain()))
			return mak4_frame_assets_close(prep),
			       R(1, "ERROR: Cannot locate live DockBar\n");
		restore_all(), last_error[0] = 0, assets = prep;
		asset_path = strdup(argv[1]), state.dock = bar;
		cls = object_getClass(bar);
		if (!asset_path ||
		    CGDisplayRegisterReconfigurationCallback(disp_cb, 0) ||
		    !(disp_reg = 1) ||
		    !mak4_method(cls, "floorFrame", ERECT "16@0:8", 0) ||
		    (miss = dock_methods(cls, hspecs, 11, ms)))
			return E("Dock setup failed"),
			       R(1, "ERROR: %s\n", last_error), restore_all(),
			       1;
		if (mak4_floor_producer_gate_dock(last_error, 256))
			return R(1, "ERROR: %s\n", last_error), restore_all(),
			       1;
		dock_hooks_set(hooks, ms, hspecs, 11, 1);
		if (attach_floor(state.dock, &ready) ||
		    (ready &&
		     (update_bg() ||
		      (MV(CLS("CATransaction"), "flush"), verify_state()))))
			return R(1, "ERROR: %s\n", last_error), restore_all(),
			       1;
	} else if (CMD("restore")) {
		return assets ? RRES(restore_all(),
		                     "original Dock background restored; "
		                     "layout hooks removed.",
		                     last_error) :
		                RRES(0, "Dock background was not themed.", "");
	} else if (CMD("test-layout")) {
		CGRect ofl, ofr, ohit, gr, tmp;
		id gc = nil, rt = nil, hit = nil;
		Class tx;
		double olen, glen;
		if (verify_state() ||
		    inspect_floor(state.floor, &ori, &gc, &rt, &hit, &tmp))
			return R(1, "ERROR: %s\n", last_error);
		ofl = MSG(CGRect, state.dock, "floorFrame"), gr = ofl;
		ohit = MSG(CGRect, hit, "frame"), ofr = state.frame;
		ori = state.orientation;
		!ori ? (gr.size.width += 64) : (gr.size.height += 64);
		tx = dock_tx(Nil, 0);
		MV1(state.dock, "setFloorFrame:", CGRect, gr);
		MV(state.dock, "forceFloorLayout"), ok = !verify_state();
		olen = !ori ? ofr.size.width : ofr.size.height;
		glen = !ori ? state.frame.size.width : state.frame.size.height;
		Z(ok && (glen == olen || EQ(MSG(CGRect, hit, "frame"), ohit)),
		  ok = !E("Dock did not resize floor"));
		MV1(state.dock, "setFloorFrame:", CGRect, ofl);
		MV(state.dock, "forceFloorLayout"), Z(tx, dock_tx(tx, 0));
		if (!ok || verify_state() || !EQ(state.frame, ofr) ||
		    !EQ(MSG(CGRect, hit, "frame"), ohit))
			return R(1, "ERROR: %s\n",
			         last_error[0] ? last_error :
			                         "Restore failed");
		return R(0,
		         "PASS: live resize hook followed %g -> %gpt with "
		         "zero native floor production and restored original "
		         "dimensions.\n",
		         olen, glen);
	} else if (CMD("verify")) {
		if (!assets)
			return R(1, "ERROR: No active panel background\n");
		if (state.layer ? verify_state() :
		    !mak4_floor_producer_gated() ?
		                  E("Floor producer gate inactive") :
		    !hooks_active(1) ? E("Layout hooks inactive") :
		                       0)
			return R(1, "ERROR: %s\n", last_error);
	} else
		return R(1, "ERROR: Unknown command\n");
	return !state.floor && (CMD("set") || CMD("verify")) ?
	               R(0, "PASS: Dock panel background armed.\n") :
	               R(0,
	                 "PASS: Dock %s frame %gx%gpt @%gx; native floor "
	                 "production retired; layout hooks active.\n",
	                 sides[state.orientation], state.frame.size.width,
	                 state.frame.size.height, state.scale);
}
struct dctx {
	int argc, rc;
	const char *const *argv;
	struct mak4_port_buf *out;
};
static void
dispatch_work(void *r)
{
	struct dctx *c = r;
	c->rc = dispatch_cmd(c->argc, c->argv, c->out);
}
static int
runtime_handle(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	struct dctx c = { argc, 1, argv, out };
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
	Z(unload_pend && ready_to_unload(),
	  (unload_pend = 0, mak4_dock_server_release(),
	   mak4_port_unload(mak4_calls(), ready_to_unload)));
}
static void
release_work(void *c UN)
{
	dock_frames_restore(), mak4_menubar_fade_restore();
	Z(assets || hooks_active(0) || mak4_floor_producer_gated() ||
	          state.dock || state.floor || state.layer || state.disposed,
	  restore_all());
}
static void
runtime_release(void)
{
	mak4_try(release_work, 0), unload_pend = 1;
	mak4_dock_server_on_return(retry_unload), retry_unload();
}
