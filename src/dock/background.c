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

enum {
	HOOK_FRAME,
	HOOK_ORIENTATION,
	HOOK_APPEARANCE,
	HOOK_MATERIAL,
	HOOK_BORDER,
	HOOK_SCALE,
	HOOK_DISPLAY,
	HOOK_FORCE,
	HOOK_ACTIVATE,
	HOOK_HDR,
	HOOK_ICON_APPEARANCE,
	HOOK_COUNT
};
static struct dock_hook {
	const char *selector, *encoding;
	IMP replacement;
	struct mak4_hook hook;
} hooks[HOOK_COUNT];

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

static struct mak4_frame_assets *assets;
static char *asset_path, last_error[256];
static dispatch_source_t settle_timer;
static int display_changed = 1, display_registered, unload_pending;

static int fail_err(const char *fmt, ...) {
	va_list ap;
	va_start(ap, fmt); vsnprintf(last_error, sizeof(last_error), fmt, ap); va_end(ap);
	if (!last_error[0]) snprintf(last_error, sizeof(last_error), "Unknown failure");
	return -1;
}

static int reply(struct mak4_port_buf *out, int rc, const char *fmt, ...) {
	char *s = NULL;
	va_list ap;
	va_start(ap, fmt);
	if (vasprintf(&s, fmt, ap) > 0 && s) mak4_port_buf_append(out, s, strlen(s));
	va_end(ap); free(s);
	return rc;
}

static void tx_begin(void) { MSG(void, CLS("CATransaction"), "begin"); MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES); }
static void tx_commit(void) { MSG(void, CLS("CATransaction"), "commit"); }
static void display_reconfigured(CGDirectDisplayID id, CGDisplayChangeSummaryFlags f, void *c) { (void)id; (void)f; (void)c; __atomic_store_n(&display_changed, 1, __ATOMIC_RELEASE); }
static const char *side_of(int ori) { return ori == 0 ? "south" : ori == 1 ? "west" : "east"; }

static int cfstring_eq(id obj, const char *lit) {
	char buf[256];
	return obj && CFGetTypeID((CFTypeRef)obj) == CFStringGetTypeID() &&
	    CFStringGetCString((CFStringRef)obj, buf, sizeof(buf), kCFStringEncodingUTF8) && !strcmp(buf, lit);
}

static int read_ivar(id obj, const char *name, void *out, size_t size, int is_obj) {
	Ivar iv = obj ? class_getInstanceVariable(object_getClass(obj), name) : NULL;
	const char *enc = iv ? ivar_getTypeEncoding(iv) : NULL;
	if (!enc || (is_obj ? (enc[0] != '@' && enc[0] != '\0') : (enc[0] != '\0' && strcmp(enc, "q")))) return -1;
	if (is_obj && enc[0] == '@') *(id *)out = object_getIvar(obj, iv);
	else memcpy(out, (const char *)obj + ivar_getOffset(iv), size);
	return 0;
}

static int find_floor(id dock_bar, int required, id *out_floor) {
	Class tx_cls = objc_getClass("DOCKInstallTransaction"), tile_cls = objc_getClass("DOCKDesktopTile");
	Class floor_cls = objc_getClass("_TtC8DockCore16ModernFloorLayer");
	id bar_floor = nil, finder_floor = nil, tx, rows, finder = nil, layer;
	Ivar layer_iv;

	*out_floor = nil;
	if (!floor_cls) return fail_err("Missing DockCore.ModernFloorLayer class");
	if (read_ivar(dock_bar, "floorLayer", &bar_floor, sizeof(bar_floor), 1)) return fail_err("Missing DockBar floorLayer field");
	if (bar_floor && !MSG1(BOOL, bar_floor, "isKindOfClass:", id, (id)floor_cls)) return fail_err("DockBar floorLayer is not ModernFloorLayer");
	if (!tx_cls || !tile_cls || !dock_method(tx_cls, "dockContents", "@16@0:8") || !dock_method(tx_cls, "tileForIdentifer:", "@20@0:8i16"))
		return fail_err("Unsupported Dock transaction API");
	if (!(tx = MSG(id, tx_cls, "new"))) return fail_err("Cannot create Dock transaction");
	rows = MSG(id, tx, "dockContents");
	for (unsigned long i = 0, n = mak4_count(rows); i < n; i++) {
		id row = mak4_at(rows, i), num;
		if (cfstring_eq(MSG1(id, row, "objectForKey:", id, STR("type")), "finder")) {
			if ((num = MSG1(id, row, "objectForKey:", id, STR("id"))))
				finder = MSG1(id, tx, "tileForIdentifer:", int, MSG(int, num, "intValue"));
			break;
		}
	}
	MSG(void, tx, "release");
	if (!finder || !MSG1(BOOL, finder, "isKindOfClass:", id, (id)tile_cls) ||
	    !cfstring_eq(MSG(id, finder, "bundleIdentifier"), "com.apple.finder"))
		return fail_err("Finder identity mismatch");
	if (!(layer_iv = class_getInstanceVariable(object_getClass(finder), "_layer"))) return fail_err("Missing Dock tile _layer field");
	if ((layer = object_getIvar(finder, layer_iv))) {
		while (MSG(id, layer, "superlayer")) layer = MSG(id, layer, "superlayer");
		rows = MSG(id, layer, "sublayers");
		for (unsigned long i = 0, n = mak4_count(rows); i < n && !finder_floor; i++)
			if (MSG1(BOOL, mak4_at(rows, i), "isKindOfClass:", id, (id)floor_cls)) finder_floor = mak4_at(rows, i);
	}
	if (finder_floor && bar_floor && finder_floor != bar_floor) return fail_err("Could not match DockBar floorLayer to Dock root tree");
	*out_floor = bar_floor ? bar_floor : finder_floor;
	return (required && !*out_floor) ? fail_err("Could not identify the live Dock floor") : 0;
}

static CGRect
expected_hit_frame(CGRect b, int ori)
{
	if (ori == 0) {
		b.origin.y -= 10.0;
		b.size.height += 5.0;
	} else if (ori == 1) {
		b.origin.x -= 10.0;
		b.size.width += 5.0;
	} else {
		b.origin.x += 5.0;
		b.size.width += 5.0;
	}
	return b;
}

static int
inspect_floor(id floor, int *out_ori, id *out_gc, id *out_root, id *out_hit,
              CGRect *out_frame)
{
	static const char *const siblings[3] = { "hitTestLayer",
	                                         "separatorLayer",
	                                         "recentSeparatorLayer" };
	Class layer_cls = objc_getClass("CALayer");
	int64_t ori = -1;
	id gc = nil, root = nil, hit = nil, sib = nil, parent;
	CGRect f;
	size_t i;

	if (!floor || !layer_cls)
		return fail_err("Missing Dock floor layer");
	if (read_ivar(floor, "orientation", &ori, sizeof(ori), 0) || ori < 0 ||
	    ori > 2)
		return fail_err("Unsupported Dock orientation");
	if (read_ivar(floor, "glassController", &gc, sizeof(gc), 1) || !gc ||
	    read_ivar(gc, "rootLayer", &root, sizeof(root), 1) || !root ||
	    !MSG1(BOOL, root, "isKindOfClass:", id, (id)layer_cls))
		return fail_err("Missing ModernFloorLayer glass rootLayer");
	for (i = 0; i < 3; i++) {
		if (read_ivar(floor, siblings[i], &sib, sizeof(sib), 1))
			return fail_err(
				"Unsupported ModernFloorLayer child fields");
		if (root == sib)
			return fail_err(
				"Unexpected Dock glass rootLayer alias");
		if (i == 0)
			hit = sib;
	}
	if (!hit || !MSG1(BOOL, hit, "isKindOfClass:", id, (id)layer_cls))
		return fail_err("Missing ModernFloorLayer hitTestLayer");
	parent = MSG(id, root, "superlayer");
	if (parent != floor && !(parent == nil && root == state.glass_root))
		return fail_err("Unexpected Dock glass rootLayer parent");
	f = MSG(CGRect, floor, "bounds");
	if (!isfinite(f.origin.x) || !isfinite(f.origin.y) ||
	    !isfinite(f.size.width) || !isfinite(f.size.height) ||
	    f.size.width <= 0 || f.size.height <= 0)
		return fail_err("Invalid Dock floor bounds");
	if (ori == 0)
		f.origin.y -= 5.0;
	else
		f.origin.x += ori == 1 ? -5.0 : 5.0;
	*out_ori = (int)ori;
	*out_gc = gc;
	*out_root = root;
	*out_hit = hit;
	*out_frame = f;
	return 0;
}

static int
paint_frame(void)
{
	double w = state.frame.size.width, h = state.frame.size.height, xp = 0,
	       yp = 0;
	CGImageRef image = mak4_frame_assets_render(
		assets, side_of(state.orientation), w, h, state.scale, &xp,
		&yp, last_error, sizeof(last_error));
	if (!image)
		return -1;
	MSG1(void, state.layer, "setContentsScale:", double, state.scale);
	MSG1(void, state.layer, "setContents:", id, (id)image);
	MSG1(void, state.layer, "setContentsCenter:", CGRect,
	     CGRectMake(xp / w, yp / h, 1.0 - 2.0 * xp / w,
	                1.0 - 2.0 * yp / h));
	if (state.image)
		CGImageRelease(state.image);
	state.image = image;
	state.exact = 1;
	return 0;
}

static void
fail_runtime(const char *msg)
{
	char gate_err[128];
	id dock = state.dock;
	int was_disposed = state.disposed;
	size_t i;

	if (msg && msg != last_error)
		snprintf(last_error, sizeof(last_error), "%s",
		         *msg ? msg : "Unknown failure");
	for (i = 0; i < HOOK_COUNT; i++)
		mak4_hook_remove(&hooks[i].hook);
	if (state.layer)
		MSG(void, state.layer, "removeFromSuperlayer");
	mak4_floor_producer_restore_gate(gate_err, sizeof(gate_err));
	state.disposed = 0;
	state.disposed_gc = NULL;
	tx_begin();
	mak4_background_restore();
	if (was_disposed && dock && !mak4_floor_producer_gated())
		MSG(void, dock, "activateFloor");
	tx_commit();
}
static int
settle_now(void)
{
	if (!assets || !state.layer || state.exact)
		return 0;
	tx_begin();
	int rc = paint_frame();
	tx_commit();
	return rc;
}
static void
settle_work(void *c)
{
	(void)c;
	if (settle_now())
		fail_runtime(NULL);
}
static void
settle_timer_cb(void *ctx)
{
	(void)ctx;
	dispatch_group_enter(mak4_calls());
	if (mak4_try(settle_work, NULL))
		fail_runtime("Dock background settle threw an exception");
	dispatch_group_leave(mak4_calls());
}

static int
update_background(void)
{
	int ori = -1, moved, restyled, rc = 0;
	id gc = nil, root = nil, hit = nil, sublayers;
	CGRect frame;
	double scale = state.scale;
	CGDirectDisplayID disp = CGMainDisplayID();

	if (inspect_floor(state.floor, &ori, &gc, &root, &hit, &frame))
		return -1;
	(void)hit;
	if (__atomic_exchange_n(&display_changed, 0, __ATOMIC_ACQ_REL) ||
	    disp != state.display || scale <= 0.0) {
		CGDisplayModeRef mode = CGDisplayCopyDisplayMode(disp);
		double pw, w;

		if (!mode)
			return fail_err("Cannot read display mode");
		pw = (double)CGDisplayModeGetPixelWidth(mode);
		w = (double)CGDisplayModeGetWidth(mode);
		CGDisplayModeRelease(mode);
		if (w <= 0 || pw <= 0)
			return fail_err("Invalid display mode dimensions");
		scale = pw / w;
	}
	state.display = disp;
	moved = !CGRectEqualToRect(frame, state.frame);
	restyled = ori != state.orientation || scale != state.scale;
	tx_begin();
	if (moved || restyled) {
		MSG1(void, state.layer, "setFrame:", CGRect, frame);
		state.frame = frame;
		state.orientation = ori;
		state.scale = scale;
	}
	if (restyled || !state.image)
		rc = paint_frame();
	else if (moved) {
		state.exact = 0;
		if (!settle_timer) {
			settle_timer = dispatch_source_create(
				DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
				dispatch_get_main_queue());
			dispatch_source_set_event_handler_f(settle_timer,
			                                    settle_timer_cb);
			dispatch_resume(settle_timer);
		}
		dispatch_source_set_timer(
			settle_timer,
			dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC),
			DISPATCH_TIME_FOREVER, 10 * NSEC_PER_MSEC);
	}
	if (!rc) {
		if (!state.disposed || state.disposed_gc != (void *)gc ||
		    state.glass_root != root) {
			rc = mak4_floor_controller_dispose(gc, root, NULL,
			                                   last_error,
			                                   sizeof(last_error));
			if (!rc) {
				mak4_assign(&state.glass_root, root);
				state.disposed_gc = (void *)gc;
				state.disposed = 1;
				mak4_background_detach(0, root);
			}
		} else if (!mak4_floor_producer_gated()) {
			rc = fail_err("Dock floor producer gate is no longer "
			              "active");
		} else if (mak4_floor_controller_disposed(
				   gc, root, NULL, last_error,
				   sizeof(last_error))) {
			rc = -1;
		}
		sublayers = MSG(id, state.floor, "sublayers");
		if (!rc &&
		    (MSG(id, state.layer, "superlayer") != state.floor ||
		     mak4_at(sublayers, 0) != state.layer)) {
			MSG(void, state.layer, "removeFromSuperlayer");
			MSG2(void, state.floor, "insertSublayer:atIndex:", id,
			     state.layer, unsigned int, 0U);
		}
	}
	tx_commit();
	return rc;
}

static void
attach_floor(id floor)
{
	state.floor = MSG(id, floor, "retain");
	state.layer = MSG(id, MSG(id, CLS("CALayer"), "layer"), "retain");
	MSG1(void, state.layer, "setName:", id, STR("mak4-panel-background"));
}

struct sync_ctx {
	id bar;
	int rc;
};
static void
hook_sync_work(void *raw)
{
	struct sync_ctx *ctx = raw;
	id floor = nil;
	if (!state.floor) {
		if (find_floor(ctx->bar, 0, &floor)) {
			ctx->rc = -1;
			return;
		}
		CGRect b = floor ? MSG(CGRect, floor, "bounds") : CGRectZero;
		if (!floor || b.size.width <= 0 || b.size.height <= 0)
			return;
		attach_floor(floor);
	}
	ctx->rc = update_background();
}

static void
after_dock_event(id self, int mark_display)
{
	struct sync_ctx ctx = { self, 0 };

	if (mark_display)
		__atomic_store_n(&display_changed, 1, __ATOMIC_RELEASE);
	if (!assets || !state.dock || self != state.dock || last_error[0])
		return;
	if (mak4_try(hook_sync_work, &ctx))
		fail_runtime("Dock background update threw an exception");
	else if (ctx.rc)
		fail_runtime(NULL);
}

#define HOOK_FN(name, idx, disp, params, call)      \
        static void name params                     \
        {                                           \
                dispatch_group_enter(mak4_calls()); \
                call;                               \
                after_dock_event(s, disp);          \
                dispatch_group_leave(mak4_calls()); \
        }
HOOK_FN(on_set_floor_frame, HOOK_FRAME, 0, (id s, SEL c, CGRect r),
        ((void (*)(id, SEL, CGRect))hooks[HOOK_FRAME].hook.original)(s, c, r))
HOOK_FN(on_set_floor_orientation, HOOK_ORIENTATION, 0, (id s, SEL c, long o),
        ((void (*)(id, SEL, long))hooks[HOOK_ORIENTATION].hook.original)(s, c,
                                                                         o))
HOOK_FN(on_appearance_did_change, HOOK_APPEARANCE, 0, (id s, SEL c, id a),
        ((void (*)(id, SEL, id))hooks[HOOK_APPEARANCE].hook.original)(s, c, a))
HOOK_FN(on_material_style_changed, HOOK_MATERIAL, 0, (id s, SEL c),
        ((void (*)(id, SEL))hooks[HOOK_MATERIAL].hook.original)(s, c))
HOOK_FN(on_border_style_changed, HOOK_BORDER, 0, (id s, SEL c),
        ((void (*)(id, SEL))hooks[HOOK_BORDER].hook.original)(s, c))
HOOK_FN(on_floor_scale_changed, HOOK_SCALE, 0, (id s, SEL c),
        ((void (*)(id, SEL))hooks[HOOK_SCALE].hook.original)(s, c))
HOOK_FN(on_floor_display_reconfigured, HOOK_DISPLAY, 1, (id s, SEL c),
        ((void (*)(id, SEL))hooks[HOOK_DISPLAY].hook.original)(s, c))
HOOK_FN(on_force_floor_layout, HOOK_FORCE, 0, (id s, SEL c),
        ((void (*)(id, SEL))hooks[HOOK_FORCE].hook.original)(s, c))
HOOK_FN(on_activate_floor, HOOK_ACTIVATE, 0, (id s, SEL c),
        ((void (*)(id, SEL))hooks[HOOK_ACTIVATE].hook.original)(s, c))
HOOK_FN(on_maximum_hdr_changed, HOOK_HDR, 0, (id s, SEL c),
        ((void (*)(id, SEL))hooks[HOOK_HDR].hook.original)(s, c))
HOOK_FN(on_icon_appearance_changed, HOOK_ICON_APPEARANCE, 0,
        (id s, SEL c, id a, BOOL g),
        ((void (*)(id, SEL, id, BOOL))hooks[HOOK_ICON_APPEARANCE]
                 .hook.original)(s, c, a, g))

static struct dock_hook hooks[HOOK_COUNT] = {
	{ "setFloorFrame:",
	  "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16",
	  (IMP)on_set_floor_frame,
	  { 0 } },
	{ "setFloorOrientation:",
	  "v24@0:8q16",
	  (IMP)on_set_floor_orientation,
	  { 0 } },
	{ "appearanceDidChange:",
	  "v24@0:8@16",
	  (IMP)on_appearance_did_change,
	  { 0 } },
	{ "materialStyleChanged",
	  "v16@0:8",
	  (IMP)on_material_style_changed,
	  { 0 } },
	{ "borderStyleChanged",
	  "v16@0:8",
	  (IMP)on_border_style_changed,
	  { 0 } },
	{ "floorScaleFactorChanged",
	  "v16@0:8",
	  (IMP)on_floor_scale_changed,
	  { 0 } },
	{ "floorDisplayReconfigured",
	  "v16@0:8",
	  (IMP)on_floor_display_reconfigured,
	  { 0 } },
	{ "forceFloorLayout", "v16@0:8", (IMP)on_force_floor_layout, { 0 } },
	{ "activateFloor", "v16@0:8", (IMP)on_activate_floor, { 0 } },
	{ "maximumHDRHeadroomChanged",
	  "v16@0:8",
	  (IMP)on_maximum_hdr_changed,
	  { 0 } },
	{ "iconAppearanceDidChange:glassOnlyNeedsToChange:",
	  "v28@0:8@16B24",
	  (IMP)on_icon_appearance_changed,
	  { 0 } },
};

static int
hooks_active(int all)
{
	size_t i;
	for (i = 0; i < HOOK_COUNT; i++) {
		int on = hooks[i].hook.method &&
		         method_getImplementation(hooks[i].hook.method) ==
		                 hooks[i].hook.replacement;
		if (all ? !on : hooks[i].hook.method != NULL)
			return !all;
	}
	return all;
}

static int
restore_all(void)
{
	int rc = 0, had_disposed = state.disposed;
	id dock = state.dock;
	char gate_err[128];
	size_t i;

	if (settle_timer) {
		dispatch_source_cancel(settle_timer);
		dispatch_release(settle_timer);
		settle_timer = NULL;
	}
	if (display_registered) {
		CGDisplayRemoveReconfigurationCallback(display_reconfigured,
		                                       NULL);
		display_registered = 0;
	}
	__atomic_store_n(&display_changed, 1, __ATOMIC_RELEASE);
	for (i = 0; i < HOOK_COUNT; i++)
		if (!mak4_hook_remove(&hooks[i].hook))
			rc = fail_err("Another plug-in replaced a Dock layout "
			              "hook; refusing to overwrite it");
	if (mak4_floor_producer_restore_gate(gate_err, sizeof(gate_err)))
		rc = fail_err("%s", gate_err);
	if (state.layer)
		MSG(void, state.layer, "removeFromSuperlayer");
	mak4_assign(&state.layer, nil);
	tx_begin();
	mak4_background_restore();
	if (had_disposed && dock && !mak4_floor_producer_gated())
		MSG(void, dock, "activateFloor");
	tx_commit();
	state.disposed = 0;
	state.disposed_gc = NULL;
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
	MSG(void, CLS("CATransaction"), "flush");
	return rc;
}

static int
verify_state(void)
{
	id live_floor = nil, gc = nil, root = nil, hit = nil, sublayers;
	int ori = -1;
	CGRect expected, hit_expected;

	if (!assets || !state.dock || !state.floor || !state.layer ||
	    !state.image)
		return fail_err(
		    "No active panel background in this Dock process");
	if (last_error[0] || settle_now() ||
	    find_floor(state.dock, 1, &live_floor))
		return -1;
	if (live_floor != state.floor)
		return fail_err("Dock recreated its floor; apply again");
	if (MSG(id, state.layer, "superlayer") != state.floor)
		return fail_err("Panel background layer was detached");
	sublayers = MSG(id, state.floor, "sublayers");
	if (!mak4_count(sublayers) || mak4_at(sublayers, 0) != state.layer)
		return fail_err(
		    "Panel background layer is not at index 0 of "
		    "ModernFloorLayer");
	if (MSG(BOOL, state.layer, "isHidden"))
		return fail_err("Panel background layer is hidden");
	if (MSG(id, state.layer, "contents") != (id)state.image)
		return fail_err("Background image was replaced");
	if (inspect_floor(state.floor, &ori, &gc, &root, &hit, &expected))
		return -1;
	if (ori != state.orientation ||
	    !CGRectEqualToRect(MSG(CGRect, state.layer, "frame"), expected))
		return fail_err("Background no longer follows Dock geometry");
	hit_expected =
	    expected_hit_frame(MSG(CGRect, state.floor, "bounds"), ori);
	if (MSG(id, hit, "superlayer") != state.floor ||
	    !CGRectEqualToRect(MSG(CGRect, hit, "frame"), hit_expected))
		return fail_err(
			"ModernFloorLayer hitTestLayer geometry diverged");
	if (!state.disposed || state.disposed_gc != (void *)gc)
		return fail_err("Native floor background was not disposed");
	if (!mak4_floor_producer_gated())
		return fail_err(
			"Dock floor producer gate is no longer active");
	if (MSG(id, root, "superlayer") != nil || !mak4_background_detached())
		return fail_err("Stock glass rootLayer returned to the layer "
		                "tree");
	if (mak4_floor_controller_disposed(gc, root, NULL, last_error,
	                                   sizeof(last_error)))
		return -1;
	return hooks_active(1) ? 0 : fail_err("Layout hooks no longer active");
}

static int
cmd_set(const char *dir, struct mak4_port_buf *out)
{
	struct mak4_frame_assets *prepared;
	id dock_bar, floor = nil;
	Class cls;
	Method methods[HOOK_COUNT];
	char open_err[256] = "";
	size_t i;

	if (assets && asset_path && !strcmp(asset_path, dir) &&
	    mak4_floor_producer_gated() && hooks_active(1) &&
	    (!state.floor || (!update_background() && !verify_state())))
		return reply(out, 0,
		             "PASS: Dock panel background already applied.\n");
	if (!(prepared =
	              mak4_frame_assets_open(dir, open_err, sizeof(open_err))))
		return reply(out, 1, "ERROR: %s\n", open_err);
	if (!(dock_bar = dock_bar_retain())) {
		mak4_frame_assets_close(prepared);
		return reply(out, 1,
		             "ERROR: Cannot locate the live DockBar\n");
	}
	restore_all();
	last_error[0] = '\0';
	assets = prepared;
	asset_path = strdup(dir);
	state.dock = dock_bar;
	cls = object_getClass(dock_bar);
	if (!asset_path)
		fail_err("Out of memory");
	else if (CGDisplayRegisterReconfigurationCallback(display_reconfigured,
	             NULL) != kCGErrorSuccess)
		fail_err("Cannot watch display changes");
	else if (!dock_method(cls, "floorFrame",
	             "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8"))
		fail_err("Missing DockBar floorFrame method");
	else if ((display_registered = 1)) {
		for (i = 0; i < HOOK_COUNT; i++)
			if (!(methods[i] = dock_method(cls, hooks[i].selector,
			          hooks[i].encoding))) {
				fail_err("Missing DockBar %s method",
				    hooks[i].selector);
				goto fail;
			}
		if (mak4_floor_producer_gate_dock(last_error,
		        sizeof(last_error)))
			goto fail;
		for (i = 0; i < HOOK_COUNT; i++)
			mak4_hook_install(&hooks[i].hook, methods[i],
			    hooks[i].replacement);
		if (!find_floor(state.dock, 0, &floor)) {
			CGRect b = floor ? MSG(CGRect, floor, "bounds") :
			                   CGRectZero;
			if (!floor || b.size.width <= 0 || b.size.height <= 0)
				return 0;
			attach_floor(floor);
			if (!update_background() &&
			    (MSG(void, CLS("CATransaction"), "flush"),
			        !verify_state()))
				return 0;
		}
	}
fail:
	reply(out, 1, "ERROR: %s\n", last_error);
	restore_all();
	return 1;
}

static int
cmd_test_layout(struct mak4_port_buf *out)
{
	CGRect old_floor, old_frame, old_hit, grown, tmp;
	id gc = nil, root = nil, hit = nil;
	double old_len, grown_len;
	int ori, ok;

	if (verify_state() ||
	    inspect_floor(state.floor, &ori, &gc, &root, &hit, &tmp))
		return reply(out, 1, "ERROR: %s\n", last_error);
	old_floor = MSG(CGRect, state.dock, "floorFrame");
	old_hit = MSG(CGRect, hit, "frame");
	old_frame = state.frame;
	ori = state.orientation;
	grown = old_floor;
	if (ori == 0)
		grown.size.width += 64.0;
	else
		grown.size.height += 64.0;
	tx_begin();
	MSG1(void, state.dock, "setFloorFrame:", CGRect, grown);
	MSG(void, state.dock, "forceFloorLayout");
	ok = !verify_state();
	old_len = ori == 0 ? old_frame.size.width : old_frame.size.height;
	grown_len = ori == 0 ? state.frame.size.width : state.frame.size.height;
	if (ok && grown_len == old_len)
		ok = !fail_err("Dock did not resize its floor during test");
	if (ok && CGRectEqualToRect(MSG(CGRect, hit, "frame"), old_hit))
		ok = !fail_err(
		    "ModernFloorLayer hitTestLayer did not resize");
	MSG1(void, state.dock, "setFloorFrame:", CGRect, old_floor);
	MSG(void, state.dock, "forceFloorLayout");
	tx_commit();
	if (!ok || verify_state() ||
	    (!CGRectEqualToRect(state.frame, old_frame) &&
	        fail_err("Geometry restore failed")) ||
	    (!CGRectEqualToRect(MSG(CGRect, hit, "frame"), old_hit) &&
	        fail_err("hitTestLayer restore failed")))
		return reply(out, 1, "ERROR: %s\n", last_error);
	return reply(out, 0,
	    "PASS: live resize hook followed %g -> %gpt with zero native "
	    "floor production and restored original dimensions.\n",
	    old_len, grown_len);
}

static int dispatch_cmd(int argc, const char *const *argv, struct mak4_port_buf *out) {
	const char *cmd;
	if (argc != 2 && !(argc == 1 && !strcmp(argv[0], "server-status"))) return reply(out, 1, "ERROR: usage: COMMAND ASSET_DIR\n");
	unload_pending = 0;
	cmd = !strcmp(argv[0], "toggle") ? (assets ? "restore" : "set") : argv[0];
	if (!strcmp(cmd, "frames-retire")) {
		const char *ferr = NULL;
		return dock_frames_retire(&ferr) ? reply(out, 1, "ERROR: %s\n", ferr ? ferr : "Dock retirement failed")
		                                 : reply(out, 0, "PASS: Dock production retired.\n");
	}
	if (!strcmp(cmd, "frames-restore")) {
		dock_frames_restore();
		return (dock_frames_retired() || mak4_minimize_active())
		    ? reply(out, 1, "ERROR: Cannot restore Dock retirement hooks\n") : reply(out, 0, "PASS: Dock production restored.\n");
	}
	if (!strcmp(cmd, "frames-status"))
		return reply(out, 0, "%s: Dock production %s, held=%lu, minimized=%lu, tiles=%lu, regions=%lu, rectangles=%lu; %s.\n",
		    dock_frames_retired() ? "PASS" : "ERROR", dock_frames_retired() ? "retired" : "active",
		    dock_frames_held(), dock_frames_refused(), dock_frames_tiles(), dock_frames_regions(), dock_frames_rectangles(), mak4_minimize_status());
	if (!strcmp(cmd, "server-handoff") || !strcmp(cmd, "server-status")) {
		char line[256];
		int rc = cmd[7] == 'h' ? mak4_dock_server_handoff(argv[1], line, sizeof(line)) : 0;
		if (cmd[7] == 's') mak4_dock_server_status(line, sizeof(line));
		return reply(out, rc ? 1 : 0, "%s", line);
	}
	if (!strcmp(cmd, "fade-on"))
		return mak4_menubar_fade_install() ? reply(out, 0, "PASS: panel follows the Dock's menu-bar fade.\n")
		                                   : reply(out, 1, "ERROR: %s\n", mak4_menubar_fade_error());
	if (!strcmp(cmd, "fade-off")) return mak4_menubar_fade_restore(), reply(out, 0, "PASS: panel fade released.\n");
	if (!strcmp(cmd, "fade-status")) {
		struct mak4_menubar_fade_stats s;
		mak4_menubar_fade_stats(&s);
		return reply(out, 0, "%s, fades=%lu, clears=%lu, applied=%lu, alpha=%g, minAlpha=%g, windows=%zu.\n",
		    s.active ? "PASS: panel follows the Dock's menu-bar fade" : "ERROR: panel fade not installed",
		    s.fades, s.clears, s.applied, s.last_alpha, s.min_alpha, s.windows);
	}
	if (!strcmp(cmd, "set")) { if (cmd_set(argv[1], out)) return 1; }
	else if (!strcmp(cmd, "restore")) {
		if (!assets) return reply(out, 0, "PASS: Dock background was not themed.\n");
		return restore_all() ?
		               reply(out, 1, "ERROR: %s\n", last_error) :
		               reply(out, 0,
		                     "PASS: original Dock background "
		                     "restored; layout hooks removed.\n");
	} else if (!strcmp(cmd, "test-layout"))
		return cmd_test_layout(out);
	else if (!strcmp(cmd, "verify")) {
		if (!assets || !mak4_floor_producer_gated() ||
		    !hooks_active(1) || (state.layer && verify_state())) {
			if (assets && !last_error[0])
				fail_err(!mak4_floor_producer_gated() ?
				                 "Dock floor producer gate no "
				                 "longer active" :
				                 "Layout hooks no longer "
				                 "active");
			return reply(out, 1, "ERROR: %s\n",
			             !assets ? "No active panel background in "
			                       "this Dock process" :
			                       last_error);
		}
	} else
		return reply(out, 1, "ERROR: Unknown command\n");
	if (!state.floor && (!strcmp(cmd, "set") || !strcmp(cmd, "verify")))
		return reply(
			out, 0,
			"PASS: Dock panel background armed; the hidden Dock "
			"applies it when first shown.\n");
	return reply(
		out, 0,
		"PASS: Dock %s frame %gx%gpt @%gx; native floor production "
		"retired; layout hooks active.\n",
		side_of(state.orientation), state.frame.size.width,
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
	struct dispatch_ctx ctx = { argc, argv, out, 1 };
	return mak4_try(dispatch_work, &ctx) ?
	               reply(out, 1,
	                     "ERROR: Dock command threw an Objective-C "
	                     "exception\n") :
	               ctx.rc;
}

static int
ready_to_unload(void)
{
	return !assets && !hooks_active(0) && !mak4_floor_producer_gated() &&
	       !state.disposed && !state.disposed_gc && !settle_timer &&
	       !display_registered && !state.dock && !state.floor &&
	       !state.layer && !state.glass_root && !state.image &&
	       !mak4_menubar_fade_active() && !dock_frames_retired() &&
	       !mak4_minimize_active() && !mak4_dock_server_away();
}

static void
retry_unload(void)
{
	if (unload_pending && ready_to_unload()) {
		unload_pending = 0;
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

static void runtime_release(void) {
	mak4_try(release_work, NULL); unload_pending = 1;
	mak4_dock_server_on_return(retry_unload); retry_unload();
}
