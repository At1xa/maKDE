#include <CommonCrypto/CommonDigest.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../inject/calls.h"
#include "../inject/unload.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "asset-stamp.h"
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
#define VRECT(f)                                                  \
        (isfinite((f).origin.x) && isfinite((f).origin.y) &&      \
         isfinite((f).size.width) && isfinite((f).size.height) && \
         (f).size.width > 0 && (f).size.height > 0)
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
static struct mak4_asset_stamp asset_stamp;
static dispatch_source_t settle_timer;
static int disp_chg = 1, disp_reg, unload_pend;
static struct mak4_hook hooks[11];
static int
bg_stamp_read(const char *dir, struct mak4_asset_stamp *out)
{
	struct stat lsb, sb;
	mak4_stamp_ctx ctx;
	char mf[PATH_MAX], png[PATH_MAX], tok[256], arg[256];
	FILE *fp;
	mak4_stamp_init(&ctx, out);
	if (!dir || !*dir || lstat(dir, &lsb) < 0 || stat(dir, &sb) < 0 ||
	    !S_ISDIR(sb.st_mode) ||
	    snprintf(mf, sizeof(mf), "%s/pieces.tsv", dir) >= (int)sizeof(mf))
		return -1;
	mak4_stamp_hash_stat(&ctx, &lsb, &sb);
	if (mak4_stamp_hash_file(&ctx, "pieces.tsv", mf, 0, 0, 0) < 0 ||
	    !(fp = fopen(mf, "r")))
		return -1;
	while (fscanf(fp, "%255s", tok) == 1) {
		int fl = -1;
		double m[4];
		if (!strcmp(tok, "tile") || !strcmp(tok, "frame")) {
			if (fscanf(fp, "%255s %d", arg, &fl) != 2) {
				fclose(fp);
				return -1;
			}
		} else if (!strcmp(tok, "insets") || !strcmp(tok, "margins")) {
			if (fscanf(fp, "%255s %lf %lf %lf %lf", arg, m, m + 1,
			           m + 2, m + 3) != 5) {
				fclose(fp);
				return -1;
			}
		} else if (fscanf(fp, "%lf %lf", m, m + 1) != 2 ||
		           strchr(tok, '/') ||
		           snprintf(png, sizeof(png), "%s/%s.png", dir, tok) >=
		                   (int)sizeof(png) ||
		           mak4_stamp_hash_file(&ctx, tok, png, 0, 0, 0) < 0) {
			fclose(fp);
			return -1;
		}
	}
	fclose(fp);
	mak4_stamp_final(&ctx, out);
	return 0;
}
static void
disp_cb(CGDirectDisplayID i UN, CGDisplayChangeSummaryFlags f UN, void *c UN)
{
	STORE(disp_chg, 1);
}
static int
layer_bottom(void)
{
	id subs = MID(state.floor, "sublayers");
	return MID(state.layer, "superlayer") == state.floor &&
	       mak4_count(subs) && mak4_at(subs, 0) == state.layer;
}
static int
find_floor(id bar, int req, id *out)
{
	Class fc = GC("_TtC8DockCore16ModernFloorLayer");
	id bf = nil;
	if (*out = nil,
	    !fc || rd_iv(bar, "floorLayer", &bf, 8, 0) || (bf && !ISK(bf, fc)))
		return E("Invalid DockBar floorLayer");
	return *out = bf, req && !bf ? E("Missing live Dock floor") : 0;
}
static CGRect
expected_hit_frame(CGRect b, int ori)
{
	!ori ? (b.origin.y -= 10, b.size.height += 5) :
	       (b.origin.x += ori == 1 ? -10 : 5, b.size.width += 5);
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
	if (!fl || !lc || rd_iv(fl, "orientation", &o, 8, "q") || o < 0 ||
	    o > 2 || rd_iv(fl, "glassController", &gc, 8, 0) || !gc ||
	    rd_iv(gc, "rootLayer", &rt, 8, 0) || !rt || !ISK(rt, lc))
		return E("Missing floor layer or glass rootLayer");
	for (i = 0; i < 3; i++) {
		if (rd_iv(fl, sibs[i], &sib, 8, 0) || rt == sib)
			return E("Unsupported floor child fields");
		Z(!i, hit = sib);
	}
	par = MID(rt, "superlayer");
	f = MSG(CGRect, fl, "bounds");
	if (!hit || !ISK(hit, lc) ||
	    (par != fl && !(par == nil && rt == state.glass_root)) ||
	    !VRECT(f))
		return E("Invalid floor hitTestLayer or bounds");
	!o ? (f.origin.y -= 5) : (f.origin.x += o == 1 ? -5 : 5);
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
		last_error, 256);
	if (!img)
		return -1;
	MV1(state.layer, "setContentsScale:", double, state.scale);
	MV1(state.layer, "setContents:", id, (id)img);
	MV1(state.layer, "setContentsCenter:", CGRect,
	    CGRectMake(xp / w, yp / h, 1 - 2 * xp / w, 1 - 2 * yp / h));
	Z(state.image, CGImageRelease(state.image));
	state.image = img;
	state.exact = 1;
	return 0;
}
static int
unhook_restore(int chk)
{
	int rc = 0, was = state.disposed;
	Class tx;
	char ge[128];
	Z(!dock_hooks_set(hooks, 0, 0, 11, 0) && chk,
	  rc = E("Another plug-in replaced a Dock hook"));
	Z(mak4_floor_producer_restore_gate(ge, 128) && chk, rc = E("%s", ge));
	Z(state.layer, MV(state.layer, "removeFromSuperlayer"));
	state.disposed = 0;
	state.disposed_gc = 0;
	tx = dock_tx(Nil, 0);
	mak4_background_restore();
	Z(was && state.dock && !mak4_floor_producer_gated(),
	  MV(state.dock, "activateFloor"));
	Z(tx, dock_tx(tx, 0));
	return rc;
}
static int
settle_now(void)
{
	Class tx;
	int rc;
	if (!assets || !state.layer || state.exact)
		return 0;
	tx = dock_tx(Nil, 0);
	rc = paint();
	Z(tx, dock_tx(tx, 0));
	return rc;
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
	  ((void)E("Dock background settle exception"), unhook_restore(0)));
	LV;
}
static int
update_bg(void)
{
	int ori = -1, mv, rst, rc = 0;
	id gc = nil, rt = nil, hit = nil;
	Class tx;
	CGRect fr;
	double sc = state.scale;
	CGDirectDisplayID disp = CGMainDisplayID();
	if (inspect_floor(state.floor, &ori, &gc, &rt, &hit, &fr))
		return -1;
	if (__atomic_exchange_n(&disp_chg, 0, __ATOMIC_ACQ_REL) ||
	    disp != state.display || sc <= 0) {
		CGDisplayModeRef m = CGDisplayCopyDisplayMode(disp);
		double pw = m ? (double)CGDisplayModeGetPixelWidth(m) : 0,
		       w = m ? (double)CGDisplayModeGetWidth(m) : 0;
		Z(m, CGDisplayModeRelease(m));
		if (!m || w <= 0 || pw <= 0)
			return E(!m ? "Cannot read display mode" :
			              "Invalid display mode dimensions");
		sc = pw / w;
	}
	state.display = disp;
	mv = !EQ(fr, state.frame);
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
				      gc, rt, 0, last_error, 256))) {
				mak4_assign(&state.glass_root, rt);
				state.disposed_gc = (void *)gc;
				state.disposed = 1;
				mak4_background_detach(0, rt);
			}
		} else
			rc = CHK_RET(gc, rt);
		Z(!rc && !layer_bottom(),
		  (MV(state.layer, "removeFromSuperlayer"),
		   MV2(state.floor, "insertSublayer:atIndex:", id, state.layer,
		       unsigned, 0U)));
	}
	Z(tx, dock_tx(tx, 0));
	return rc;
}
static int
attach_floor(id bar, int *ready)
{
	id fl = nil;
	if (*ready = 1, state.floor)
		return 0;
	if (find_floor(bar, 0, &fl))
		return -1;
	if (!fl || !VRECT(MSG(CGRect, fl, "bounds"))) {
		*ready = 0;
		return 0;
	}
	state.floor = MT(fl);
	state.layer = MT(MID(CLS("CALayer"), "layer"));
	MV1(state.layer, "setName:", id, STR("mak4-panel-background"));
	return 0;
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
	Z(mak4_try(sync_work, &c) ? E("Dock background update exception") :
	                            c.rc,
	  unhook_restore(0));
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
	return dock_hooks_state(hooks, 11, all);
}
static int
restore_all(void)
{
	int rc;
	Z(settle_timer, (dispatch_source_cancel(settle_timer),
	                 dispatch_release(settle_timer), settle_timer = 0));
	Z(disp_reg,
	  (CGDisplayRemoveReconfigurationCallback(disp_cb, 0), disp_reg = 0));
	STORE(disp_chg, 1);
	rc = unhook_restore(1);
	mak4_assign(&state.layer, nil);
	mak4_assign(&state.glass_root, nil);
	mak4_assign(&state.floor, nil);
	mak4_assign(&state.dock, nil);
	Z(state.image, (CGImageRelease(state.image), state.image = 0));
	state.frame = CGRectNull;
	state.orientation = -1;
	state.scale = 0;
	state.exact = 1;
	state.display = 0;
	mak4_frame_assets_close(assets);
	assets = 0;
	free(asset_path);
	asset_path = 0;
	memset(&asset_stamp, 0, sizeof(asset_stamp));
	Z(!rc, last_error[0] = 0);
	MV(CLS("CATransaction"), "flush");
	return rc;
}
static int
verify_state(void)
{
	id lf = nil, gc = nil, rt = nil, hit = nil;
	int ori = -1;
	CGRect exp, hexp;
	if (!assets || !state.dock || !state.floor || !state.layer ||
	    !state.image)
		return E("No active panel background");
	if (last_error[0] || settle_now() || find_floor(state.dock, 1, &lf) ||
	    inspect_floor(state.floor, &ori, &gc, &rt, &hit, &exp))
		return -1;
	hexp = expected_hit_frame(MSG(CGRect, state.floor, "bounds"), ori);
	if (lf != state.floor || !layer_bottom() ||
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
static void
apply_floor_rect(CGRect r)
{
	MV1(state.dock, "setFloorFrame:", CGRect, r);
	MV(state.dock, "forceFloorLayout");
}
static int
dispatch_cmd(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	const char *cmd, *fe = 0;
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
	if (CMD("frames-restore")) {
		dock_frames_restore();
		return RRES(dock_frames_retired() || mak4_minimize_active(),
		            "Dock production restored.",
		            "Cannot restore Dock hooks");
	}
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
		       R(rc != 0, "%s", ln);
	if (CMD("fade-on"))
		return RRES(!mak4_menubar_fade_install(),
		            "panel follows the Dock's menu-bar fade.",
		            mak4_menubar_fade_error());
	if (CMD("fade-off")) {
		mak4_menubar_fade_restore();
		return RRES(0, "panel fade released.", "");
	}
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
		struct mak4_frame_assets *prep;
		struct mak4_asset_stamp stamp;
		char *np;
		id bar;
		Class cls;
		Method ms[11];
		int have_stamp = !bg_stamp_read(argv[1], &stamp);
		if (assets && mak4_floor_producer_gated() && hooks_active(1) &&
		    (!state.floor || (!update_bg() && !verify_state()))) {
			if (asset_path && !strcmp(asset_path, argv[1]) &&
			    have_stamp && mak4_stamp_eq(&asset_stamp, &stamp))
				return R(0, "PASS: Dock panel background "
				            "already applied.\n");
			if (!(prep = mak4_frame_assets_open(argv[1], ln, 256)))
				return R(1, "ERROR: %s\n", ln);
			if (!(np = strdup(argv[1]))) {
				mak4_frame_assets_close(prep);
				return R(1, "ERROR: Out of memory\n");
			}
			mak4_frame_assets_close(assets);
			assets = prep;
			free(asset_path);
			asset_path = np;
			asset_stamp = stamp;
			if (state.floor) {
				Class tx = dock_tx(Nil, 0);
				rc = paint();
				Z(tx, dock_tx(tx, 0));
				if (rc || (MV(CLS("CATransaction"), "flush"),
				           verify_state()))
					goto fail;
			}
		} else {
			if (!(prep = mak4_frame_assets_open(argv[1], ln, 256)))
				return R(1, "ERROR: %s\n", ln);
			if (!(bar = dock_bar_retain())) {
				mak4_frame_assets_close(prep);
				return R(1, "ERROR: Cannot locate live "
				            "DockBar\n");
			}
			restore_all();
			last_error[0] = 0;
			assets = prep;
			asset_path = strdup(argv[1]);
			asset_stamp = stamp;
			state.dock = bar;
			cls = object_getClass(bar);
			if (!asset_path ||
			    CGDisplayRegisterReconfigurationCallback(disp_cb,
			                                             0) ||
			    !(disp_reg = 1) ||
			    !mak4_method(cls, "floorFrame", ERECT "16@0:8",
			                 0) ||
			    dock_methods(cls, hspecs, 11, ms)) {
				E("Dock setup failed");
				goto fail;
			}
			if (mak4_floor_producer_gate_dock(last_error, 256))
				goto fail;
			dock_hooks_set(hooks, ms, hspecs, 11, 1);
			if (attach_floor(state.dock, &ready) ||
			    (ready && (update_bg() ||
			               (MV(CLS("CATransaction"), "flush"),
			                verify_state()))))
				goto fail;
		}
	} else if (CMD("restore"))
		return assets ? RRES(restore_all(),
		                     "original Dock background restored; "
		                     "layout hooks removed.",
		                     last_error) :
		                RRES(0, "Dock background was not themed.", "");
	else if (CMD("test-layout")) {
		CGRect ofl, ofr, ohit, gr, tmp;
		id gc = nil, rt = nil, hit = nil;
		Class tx;
		double olen, glen;
		if (verify_state() ||
		    inspect_floor(state.floor, &ori, &gc, &rt, &hit, &tmp))
			return R(1, "ERROR: %s\n", last_error);
		ofl = MSG(CGRect, state.dock, "floorFrame");
		gr = ofl;
		ohit = MSG(CGRect, hit, "frame");
		ofr = state.frame;
		ori = state.orientation;
		!ori ? (gr.size.width += 64) : (gr.size.height += 64);
		tx = dock_tx(Nil, 0);
		apply_floor_rect(gr);
		ok = !verify_state();
		olen = !ori ? ofr.size.width : ofr.size.height;
		glen = !ori ? state.frame.size.width : state.frame.size.height;
		Z(ok && (glen == olen || EQ(MSG(CGRect, hit, "frame"), ohit)),
		  ok = !E("Dock did not resize floor"));
		apply_floor_rect(ofl);
		Z(tx, dock_tx(tx, 0));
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
		if (!assets ||
		    (state.layer ? verify_state() :
		     !mak4_floor_producer_gated() ?
		                   E("Floor producer gate inactive") :
		     !hooks_active(1) ? E("Layout hooks inactive") :
		                        0))
			return R(1, "ERROR: %s\n",
			         assets ? last_error :
			                  "No active panel background");
	} else
		return R(1, "ERROR: Unknown command\n");
	return !state.floor ?
	               R(0, "PASS: Dock panel background armed.\n") :
	               R(0,
	                 "PASS: Dock %s frame %gx%gpt @%gx; native floor "
	                 "production retired; layout hooks active.\n",
	                 sides[state.orientation], state.frame.size.width,
	                 state.frame.size.height, state.scale);
fail:
	return R(1, "ERROR: %s\n", last_error), restore_all(), 1;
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
	dock_frames_restore();
	mak4_menubar_fade_restore();
	Z(assets || hooks_active(0) || mak4_floor_producer_gated() ||
	          state.dock || state.floor || state.layer || state.disposed,
	  restore_all());
}
static void
runtime_release(void)
{
	mak4_try(release_work, 0);
	unload_pend = 1;
	mak4_dock_server_on_return(retry_unload);
	retry_unload();
}
