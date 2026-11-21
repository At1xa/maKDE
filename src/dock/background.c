#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../inject/calls.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "background-layers.h"
#include "frame-gate.h"
#include "frame-render.h"
#include "lifecycle.h"
#include "menubar-fade.h"
#include "minimize-target.h"
#include "port.h"
#include "server-handoff.h"

struct bg_state {
	id dock;
	id floor;
	id layer;
	id glass_root;
	CGImageRef image;
	CGRect frame;
	int orientation;
	double scale;
	int exact;
	CGDirectDisplayID display;
};

enum {
	HOOK_FRAME = 0,
	HOOK_ORIENTATION,
	HOOK_APPEARANCE,
	HOOK_MATERIAL,
	HOOK_SCALE,
	HOOK_DISPLAY,
	HOOK_FORCE,
	HOOK_COUNT
};

struct dock_hook {
	const char *selector;
	const char *encoding;
	IMP replacement;
	struct mak4_hook hook;
};

static void on_set_floor_frame(id self, SEL cmd, CGRect rect);
static void on_set_floor_orientation(id self, SEL cmd, long orientation);
static void on_appearance_did_change(id self, SEL cmd, id arg);
static void on_material_style_changed(id self, SEL cmd);
static void on_floor_scale_changed(id self, SEL cmd);
static void on_floor_display_reconfigured(id self, SEL cmd);
static void on_force_floor_layout(id self, SEL cmd);

static struct dock_hook hooks[HOOK_COUNT] = {
	{ "setFloorFrame:",
	  "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16",
	  (IMP)on_set_floor_frame, { NULL, NULL, NULL } },
	{ "setFloorOrientation:", "v24@0:8q16",
	  (IMP)on_set_floor_orientation, { NULL, NULL, NULL } },
	{ "appearanceDidChange:", "v24@0:8@16",
	  (IMP)on_appearance_did_change, { NULL, NULL, NULL } },
	{ "materialStyleChanged", "v16@0:8",
	  (IMP)on_material_style_changed, { NULL, NULL, NULL } },
	{ "floorScaleFactorChanged", "v16@0:8",
	  (IMP)on_floor_scale_changed, { NULL, NULL, NULL } },
	{ "floorDisplayReconfigured", "v16@0:8",
	  (IMP)on_floor_display_reconfigured, { NULL, NULL, NULL } },
	{ "forceFloorLayout", "v16@0:8",
	  (IMP)on_force_floor_layout, { NULL, NULL, NULL } },
};

static struct mak4_frame_assets *assets;
static struct bg_state state = {
	nil, nil, nil, nil, NULL, {{0, 0}, {0, 0}}, -1, 0.0, 1, 0
};
static char *asset_path;
static char last_error[256];
static dispatch_source_t settle_timer;
static int display_changed = 1;
static int display_registered;
static int unload_pending;

static void
set_error(char *err, size_t cap, const char *msg)
{
	if (err && cap)
		snprintf(err, cap, "%s",
		    msg && *msg ? msg : "Unknown failure");
}

static void
display_reconfigured(CGDirectDisplayID id, CGDisplayChangeSummaryFlags flags,
    void *ctx)
{
	(void)id;
	(void)flags;
	(void)ctx;
	__atomic_store_n(&display_changed, 1, __ATOMIC_RELEASE);
}

static int
cfstring_eq(id obj, const char *lit)
{
	char buf[256];

	if (!obj || CFGetTypeID((CFTypeRef)obj) != CFStringGetTypeID())
		return 0;
	return CFStringGetCString((CFStringRef)obj, buf, sizeof(buf),
	    kCFStringEncodingUTF8) && strcmp(buf, lit) == 0;
}

static int
read_swift_obj(id obj, const char *name, id *out)
{
	Ivar iv;
	const char *enc;
	id val = nil;

	if (!obj)
		return -1;
	iv = class_getInstanceVariable(object_getClass(obj), name);
	if (!iv)
		return -1;
	enc = ivar_getTypeEncoding(iv);
	if (!enc || (enc[0] != '@' && enc[0] != '\0'))
		return -1;
	if (enc[0] == '@')
		val = object_getIvar(obj, iv);
	else
		memcpy(&val, (const char *)obj + ivar_getOffset(iv),
		    sizeof(val));
	*out = val;
	return 0;
}

static int
read_swift_i64(id obj, const char *name, int64_t *out)
{
	Ivar iv;
	const char *enc;

	if (!obj)
		return -1;
	iv = class_getInstanceVariable(object_getClass(obj), name);
	if (!iv)
		return -1;
	enc = ivar_getTypeEncoding(iv);
	if (!enc || (enc[0] != '\0' && strcmp(enc, "q") != 0))
		return -1;
	memcpy(out, (const char *)obj + ivar_getOffset(iv), sizeof(*out));
	return 0;
}

static const char *
side_of(int orientation)
{
	if (orientation == 0)
		return "south";
	return orientation == 1 ? "west" : "east";
}

static id
find_finder_root_floor(char *err, size_t err_cap)
{
	Class tx_cls, tile_cls, floor_cls;
	id tx, rows, key_type, key_id, finder = nil, layer = nil, floor = nil;
	unsigned long i, count;
	Ivar layer_iv;

	tx_cls = objc_getClass("DOCKInstallTransaction");
	tile_cls = objc_getClass("DOCKDesktopTile");
	floor_cls = objc_getClass("_TtC8DockCore16ModernFloorLayer");
	if (!tx_cls || !tile_cls || !floor_cls ||
	    !dock_method(tx_cls, "dockContents", "@16@0:8") ||
	    !dock_method(tx_cls, "tileForIdentifer:", "@20@0:8i16")) {
		set_error(err, err_cap, "Unsupported Dock transaction API");
		return nil;
	}
	tx = MSG(id, tx_cls, "new");
	if (!tx) {
		set_error(err, err_cap, "Cannot create Dock transaction");
		return nil;
	}
	rows = MSG(id, tx, "dockContents");
	key_type = STR("type");
	key_id = STR("id");
	count = mak4_count(rows);
	for (i = 0; i < count; i++) {
		id row = mak4_at(rows, i);
		id rtype = MSG1(id, row, "objectForKey:", id, key_type);
		id num;

		if (!cfstring_eq(rtype, "finder"))
			continue;
		num = MSG1(id, row, "objectForKey:", id, key_id);
		if (!num)
			continue;
		finder = MSG1(id, tx, "tileForIdentifer:", int,
		    MSG(int, num, "intValue"));
		break;
	}
	MSG(void, tx, "release");
	if (!finder ||
	    !MSG1(BOOL, finder, "isKindOfClass:", id, (id)tile_cls) ||
	    !cfstring_eq(MSG(id, finder, "bundleIdentifier"),
	    "com.apple.finder")) {
		set_error(err, err_cap, "Finder identity mismatch");
		return nil;
	}
	layer_iv = class_getInstanceVariable(object_getClass(finder),
	    "_layer");
	if (!layer_iv) {
		set_error(err, err_cap, "Missing Dock tile _layer field");
		return nil;
	}
	layer = object_getIvar(finder, layer_iv);
	if (!layer)
		return nil;
	while (MSG(id, layer, "superlayer"))
		layer = MSG(id, layer, "superlayer");
	rows = MSG(id, layer, "sublayers");
	count = mak4_count(rows);
	for (i = 0; i < count; i++) {
		id child = mak4_at(rows, i);

		if (MSG1(BOOL, child, "isKindOfClass:", id, (id)floor_cls)) {
			floor = child;
			break;
		}
	}
	return floor;
}

static int
find_floor(id dock_bar, int required, id *out_floor, char *err, size_t err_cap)
{
	Class floor_cls;
	id bar_floor = nil, finder_floor = nil;
	char finder_err[256];

	*out_floor = nil;
	floor_cls = objc_getClass("_TtC8DockCore16ModernFloorLayer");
	if (!floor_cls) {
		set_error(err, err_cap,
		    "Missing DockCore.ModernFloorLayer class");
		return -1;
	}
	if (read_swift_obj(dock_bar, "floorLayer", &bar_floor) != 0) {
		set_error(err, err_cap, "Missing DockBar floorLayer field");
		return -1;
	}
	if (bar_floor &&
	    !MSG1(BOOL, bar_floor, "isKindOfClass:", id, (id)floor_cls)) {
		set_error(err, err_cap,
		    "DockBar floorLayer is not ModernFloorLayer");
		return -1;
	}
	finder_err[0] = '\0';
	finder_floor = find_finder_root_floor(finder_err, sizeof(finder_err));
	if (finder_err[0]) {
		set_error(err, err_cap, finder_err);
		return -1;
	}
	if (finder_floor && bar_floor && finder_floor != bar_floor) {
		set_error(err, err_cap,
		    "Could not match DockBar floorLayer to Dock root tree");
		return -1;
	}
	if (!bar_floor)
		bar_floor = finder_floor;
	if (required && !bar_floor) {
		set_error(err, err_cap,
		    "Could not identify the live Dock floor");
		return -1;
	}
	*out_floor = bar_floor;
	return 0;
}

static int
inspect_floor(id floor, int *out_ori, id *out_root, CGRect *out_frame,
    char *err, size_t err_cap)
{
	Class layer_cls;
	int64_t ori = -1;
	id gc = nil, hit = nil, sep = nil, rsep = nil, root = nil, parent;
	CGRect frame;

	layer_cls = objc_getClass("CALayer");
	if (!floor || !layer_cls) {
		set_error(err, err_cap, "Missing Dock floor layer");
		return -1;
	}
	if (read_swift_i64(floor, "orientation", &ori) != 0 ||
	    ori < 0 || ori > 2) {
		set_error(err, err_cap, "Unsupported Dock orientation");
		return -1;
	}
	if (read_swift_obj(floor, "glassController", &gc) != 0 || !gc ||
	    read_swift_obj(gc, "rootLayer", &root) != 0 || !root ||
	    !MSG1(BOOL, root, "isKindOfClass:", id, (id)layer_cls)) {
		set_error(err, err_cap,
		    "Missing ModernFloorLayer glass rootLayer");
		return -1;
	}
	if (read_swift_obj(floor, "hitTestLayer", &hit) != 0 ||
	    read_swift_obj(floor, "separatorLayer", &sep) != 0 ||
	    read_swift_obj(floor, "recentSeparatorLayer", &rsep) != 0) {
		set_error(err, err_cap,
		    "Unsupported ModernFloorLayer child fields");
		return -1;
	}
	if (root == hit || root == sep || root == rsep) {
		set_error(err, err_cap,
		    "Unexpected Dock glass rootLayer alias");
		return -1;
	}
	parent = MSG(id, root, "superlayer");
	if (parent != floor && !(parent == nil && root == state.glass_root)) {
		set_error(err, err_cap,
		    "Unexpected Dock glass rootLayer parent");
		return -1;
	}
	frame = MSG(CGRect, floor, "bounds");
	if (!isfinite(frame.origin.x) || !isfinite(frame.origin.y) ||
	    !isfinite(frame.size.width) || !isfinite(frame.size.height) ||
	    frame.size.width <= 0.0 || frame.size.height <= 0.0) {
		set_error(err, err_cap, "Invalid Dock floor bounds");
		return -1;
	}
	if (ori == 0)
		frame.origin.y -= 5.0;
	else if (ori == 1)
		frame.origin.x -= 5.0;
	else
		frame.origin.x += 5.0;
	*out_ori = (int)ori;
	*out_root = root;
	*out_frame = frame;
	return 0;
}

static int
paint_frame(char *err, size_t err_cap)
{
	const char *side = side_of(state.orientation);
	double w = state.frame.size.width;
	double h = state.frame.size.height;
	double xp = 0.0, yp = 0.0;
	CGImageRef image;

	image = mak4_frame_assets_render(assets, side, w, h, state.scale,
	    &xp, &yp, err, err_cap);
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
	set_error(last_error, sizeof(last_error), msg);
	if (state.layer)
		MSG(void, state.layer, "removeFromSuperlayer");
	mak4_background_restore();
}

static int
settle_now(char *err, size_t err_cap)
{
	int rc;

	if (!assets || !state.layer || state.exact)
		return 0;
	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	rc = paint_frame(err, err_cap);
	MSG(void, CLS("CATransaction"), "commit");
	return rc;
}

static void
settle_work(void *ctx)
{
	char err[256];

	(void)ctx;
	err[0] = '\0';
	if (settle_now(err, sizeof(err)) != 0)
		fail_runtime(err);
}

static void
settle_timer_cb(void *ctx)
{
	(void)ctx;
	dispatch_group_enter(mak4_calls());
	if (mak4_try(settle_work, NULL) != 0)
		fail_runtime("Dock background settle threw an exception");
	dispatch_group_leave(mak4_calls());
}

static void
settle_later(void)
{
	if (!settle_timer) {
		settle_timer = dispatch_source_create(
		    DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
		    dispatch_get_main_queue());
		dispatch_source_set_event_handler_f(settle_timer,
		    settle_timer_cb);
		dispatch_resume(settle_timer);
	}
	dispatch_source_set_timer(settle_timer,
	    dispatch_time(DISPATCH_TIME_NOW, 150 * NSEC_PER_MSEC),
	    DISPATCH_TIME_FOREVER, 10 * NSEC_PER_MSEC);
}

static int
read_display_scale(double *out_scale, CGDirectDisplayID *out_disp,
    char *err, size_t err_cap)
{
	CGDirectDisplayID cur = CGMainDisplayID();
	CGDisplayModeRef mode;
	double pw, w;

	if (!__atomic_exchange_n(&display_changed, 0, __ATOMIC_ACQ_REL) &&
	    cur == state.display && state.scale > 0.0) {
		*out_scale = state.scale;
		*out_disp = cur;
		return 0;
	}
	mode = CGDisplayCopyDisplayMode(cur);
	if (!mode) {
		set_error(err, err_cap, "Cannot read display mode");
		return -1;
	}
	pw = (double)CGDisplayModeGetPixelWidth(mode);
	w = (double)CGDisplayModeGetWidth(mode);
	CGDisplayModeRelease(mode);
	if (w <= 0.0 || pw <= 0.0) {
		set_error(err, err_cap, "Invalid display mode dimensions");
		return -1;
	}
	*out_scale = pw / w;
	*out_disp = cur;
	return 0;
}

static int
update_background(char *err, size_t err_cap)
{
	int ori = -1, moved, restyled, rc = 0;
	id root = nil;
	CGRect frame;
	double scale = 0.0;
	CGDirectDisplayID disp = 0;

	if (inspect_floor(state.floor, &ori, &root, &frame, err, err_cap) != 0)
		return -1;
	if (read_display_scale(&scale, &disp, err, err_cap) != 0)
		return -1;
	state.display = disp;
	moved = !CGRectEqualToRect(frame, state.frame);
	restyled = ori != state.orientation || scale != state.scale;
	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	if (moved || restyled) {
		MSG1(void, state.layer, "setFrame:", CGRect, frame);
		state.frame = frame;
		state.orientation = ori;
		state.scale = scale;
	}
	if (restyled || !state.image)
		rc = paint_frame(err, err_cap);
	else if (moved) {
		state.exact = 0;
		settle_later();
	}
	if (rc == 0) {
		mak4_assign(&state.glass_root, root);
		mak4_background_detach(0, root);
		if (MSG(id, state.layer, "superlayer") != state.floor ||
		    mak4_at(MSG(id, state.floor, "sublayers"), 0) !=
		    state.layer) {
			MSG(void, state.layer, "removeFromSuperlayer");
			MSG2(void, state.floor, "insertSublayer:atIndex:",
			    id, state.layer, unsigned int, 0U);
		}
	}
	MSG(void, CLS("CATransaction"), "commit");
	return rc;
}

static void
attach_floor(id floor)
{
	state.floor = MSG(id, floor, "retain");
	state.layer = MSG(id, MSG(id, CLS("CALayer"), "layer"), "retain");
	MSG1(void, state.layer, "setName:", id,
	    STR("oxygen-panel-background"));
	MSG2(void, state.floor, "insertSublayer:atIndex:",
	    id, state.layer, unsigned int, 0U);
}

struct hook_sync_ctx {
	id dock_bar;
	int rc;
	char err[256];
};

static void
hook_sync_work(void *raw)
{
	struct hook_sync_ctx *ctx = raw;
	id floor = nil;

	ctx->err[0] = '\0';
	if (!state.floor) {
		if (find_floor(ctx->dock_bar, 0, &floor, ctx->err,
		    sizeof(ctx->err)) != 0) {
			ctx->rc = -1;
			return;
		}
		if (!floor)
			return;
		attach_floor(floor);
	}
	ctx->rc = update_background(ctx->err, sizeof(ctx->err));
}

static void
after_dock_event(id self, int mark_display)
{
	struct hook_sync_ctx ctx;

	if (mark_display)
		__atomic_store_n(&display_changed, 1, __ATOMIC_RELEASE);
	if (!assets || !state.dock || self != state.dock)
		return;
	ctx.dock_bar = self;
	ctx.rc = 0;
	ctx.err[0] = '\0';
	if (mak4_try(hook_sync_work, &ctx) != 0)
		fail_runtime("Dock background update threw an exception");
	else if (ctx.rc != 0)
		fail_runtime(ctx.err);
}

static void
on_set_floor_frame(id self, SEL cmd, CGRect rect)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, CGRect))hooks[HOOK_FRAME].hook.original)(self,
	    cmd, rect);
	after_dock_event(self, 0);
	dispatch_group_leave(mak4_calls());
}

static void
on_set_floor_orientation(id self, SEL cmd, long orientation)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, long))hooks[HOOK_ORIENTATION].hook.original)(self,
	    cmd, orientation);
	after_dock_event(self, 0);
	dispatch_group_leave(mak4_calls());
}

static void
on_appearance_did_change(id self, SEL cmd, id arg)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL, id))hooks[HOOK_APPEARANCE].hook.original)(self,
	    cmd, arg);
	after_dock_event(self, 0);
	dispatch_group_leave(mak4_calls());
}

static void
dock_void_hook(size_t idx, id self, SEL cmd, int mark_display)
{
	dispatch_group_enter(mak4_calls());
	((void (*)(id, SEL))hooks[idx].hook.original)(self, cmd);
	after_dock_event(self, mark_display);
	dispatch_group_leave(mak4_calls());
}

static void
on_material_style_changed(id self, SEL cmd)
{
	dock_void_hook(HOOK_MATERIAL, self, cmd, 0);
}

static void
on_floor_scale_changed(id self, SEL cmd)
{
	dock_void_hook(HOOK_SCALE, self, cmd, 0);
}

static void
on_floor_display_reconfigured(id self, SEL cmd)
{
	dock_void_hook(HOOK_DISPLAY, self, cmd, 1);
}

static void
on_force_floor_layout(id self, SEL cmd)
{
	dock_void_hook(HOOK_FORCE, self, cmd, 0);
}

static int
hooks_active(void)
{
	size_t i;

	for (i = 0; i < HOOK_COUNT; i++) {
		if (!hooks[i].hook.method ||
		    method_getImplementation(hooks[i].hook.method) !=
		    hooks[i].hook.replacement)
			return 0;
	}
	return 1;
}

static int
hooks_any_active(void)
{
	size_t i;

	for (i = 0; i < HOOK_COUNT; i++) {
		if (hooks[i].hook.method)
			return 1;
	}
	return 0;
}

static int
install_hooks(id dock_bar, char *err, size_t err_cap)
{
	Class cls;
	Method methods[HOOK_COUNT];
	size_t i;

	cls = object_getClass(dock_bar);
	if (!dock_method(cls, "floorFrame",
	    "{CGRect={CGPoint=dd}{CGSize=dd}}16@0:8")) {
		set_error(err, err_cap, "Missing DockBar floorFrame method");
		return -1;
	}
	for (i = 0; i < HOOK_COUNT; i++) {
		methods[i] = dock_method(cls, hooks[i].selector,
		    hooks[i].encoding);
		if (!methods[i]) {
			snprintf(err, err_cap, "Missing DockBar %s method",
			    hooks[i].selector);
			return -1;
		}
	}
	for (i = 0; i < HOOK_COUNT; i++)
		mak4_hook_install(&hooks[i].hook, methods[i],
		    hooks[i].replacement);
	return 0;
}

static int
remove_hooks(char *err, size_t err_cap)
{
	size_t i;
	int rc = 0;

	for (i = 0; i < HOOK_COUNT; i++) {
		if (!mak4_hook_remove(&hooks[i].hook)) {
			set_error(err, err_cap,
			    "Another plug-in replaced a Dock layout hook; "
			    "refusing to overwrite it");
			rc = -1;
		}
	}
	return rc;
}

static int
restore_all(char *err, size_t err_cap)
{
	int rc = 0;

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
	rc = remove_hooks(err, err_cap);
	if (state.layer) {
		MSG(void, state.layer, "removeFromSuperlayer");
		MSG(void, state.layer, "release");
		state.layer = nil;
	}
	mak4_background_restore();
	mak4_assign(&state.glass_root, nil);
	if (state.floor) {
		MSG(void, state.floor, "release");
		state.floor = nil;
	}
	if (state.dock) {
		MSG(void, state.dock, "release");
		state.dock = nil;
	}
	if (state.image) {
		CGImageRelease(state.image);
		state.image = NULL;
	}
	state.frame = CGRectNull;
	state.orientation = -1;
	state.scale = 0.0;
	state.exact = 1;
	state.display = 0;
	mak4_frame_assets_close(assets);
	assets = NULL;
	free(asset_path);
	asset_path = NULL;
	last_error[0] = '\0';
	MSG(void, CLS("CATransaction"), "flush");
	return rc;
}

static int
verify_state(char *err, size_t err_cap)
{
	id live_floor = nil, root = nil, sublayers;
	int ori = -1;
	CGRect expected, root_frame;

	if (!assets || !state.dock || !state.floor || !state.layer ||
	    !state.image) {
		set_error(err, err_cap,
		    "No active Oxygen background in this Dock process");
		return -1;
	}
	if (last_error[0]) {
		set_error(err, err_cap, last_error);
		return -1;
	}
	if (settle_now(err, err_cap) != 0)
		return -1;
	if (find_floor(state.dock, 1, &live_floor, err, err_cap) != 0)
		return -1;
	if (live_floor != state.floor) {
		set_error(err, err_cap,
		    "Dock recreated its floor; apply again");
		return -1;
	}
	if (MSG(id, state.layer, "superlayer") != state.floor) {
		set_error(err, err_cap, "Oxygen layer was detached");
		return -1;
	}
	sublayers = MSG(id, state.floor, "sublayers");
	if (mak4_count(sublayers) == 0 ||
	    mak4_at(sublayers, 0) != state.layer) {
		set_error(err, err_cap,
		    "Oxygen layer is not at index 0 of ModernFloorLayer");
		return -1;
	}
	if (MSG(BOOL, state.layer, "isHidden")) {
		set_error(err, err_cap, "Oxygen layer is hidden");
		return -1;
	}
	if (MSG(id, state.layer, "contents") != (id)state.image) {
		set_error(err, err_cap, "Background image was replaced");
		return -1;
	}
	if (inspect_floor(state.floor, &ori, &root, &expected,
	    err, err_cap) != 0)
		return -1;
	if (ori != state.orientation ||
	    !CGRectEqualToRect(MSG(CGRect, state.layer, "frame"), expected)) {
		set_error(err, err_cap,
		    "Background no longer follows Dock geometry");
		return -1;
	}
	root_frame = MSG(CGRect, root, "frame");
	if (!CGRectEqualToRect(root_frame, expected)) {
		set_error(err, err_cap,
		    "Native glass rootLayer frame diverged from floor");
		return -1;
	}
	if (MSG(id, root, "superlayer") != nil ||
	    !mak4_background_detached()) {
		set_error(err, err_cap,
		    "Stock glass rootLayer returned to the layer tree");
		return -1;
	}
	if (!hooks_active()) {
		set_error(err, err_cap, "Layout hooks no longer active");
		return -1;
	}
	return 0;
}

static int
cmd_set(const char *dir, struct mak4_port_buf *out)
{
	struct mak4_frame_assets *prepared;
	id dock_bar, floor = nil;
	char err[256];

	err[0] = '\0';
	if (assets && asset_path && strcmp(asset_path, dir) == 0 &&
	    hooks_active()) {
		int ok = !state.floor;

		if (state.floor && update_background(err, sizeof(err)) == 0 &&
		    verify_state(err, sizeof(err)) == 0)
			ok = 1;
		if (ok) {
			mak4_port_buf_printf(out,
			    "PASS: Oxygen Dock background already applied.\n");
			return 0;
		}
	}
	prepared = mak4_frame_assets_open(dir, err, sizeof(err));
	if (!prepared) {
		mak4_port_buf_printf(out, "ERROR: %s\n", err);
		return 1;
	}
	dock_bar = dock_bar_retain();
	if (!dock_bar) {
		mak4_frame_assets_close(prepared);
		mak4_port_buf_printf(out,
		    "ERROR: Cannot locate the live DockBar\n");
		return 1;
	}
	restore_all(NULL, 0);
	assets = prepared;
	asset_path = strdup(dir);
	state.dock = dock_bar;
	if (!asset_path) {
		restore_all(NULL, 0);
		mak4_port_buf_printf(out, "ERROR: Out of memory\n");
		return 1;
	}
	if (CGDisplayRegisterReconfigurationCallback(display_reconfigured,
	    NULL) != kCGErrorSuccess) {
		restore_all(NULL, 0);
		mak4_port_buf_printf(out,
		    "ERROR: Cannot watch display changes\n");
		return 1;
	}
	display_registered = 1;
	if (install_hooks(state.dock, err, sizeof(err)) != 0 ||
	    find_floor(state.dock, 0, &floor, err, sizeof(err)) != 0) {
		restore_all(NULL, 0);
		mak4_port_buf_printf(out, "ERROR: %s\n", err);
		return 1;
	}
	if (floor) {
		attach_floor(floor);
		if (update_background(err, sizeof(err)) != 0) {
			restore_all(NULL, 0);
			mak4_port_buf_printf(out, "ERROR: %s\n", err);
			return 1;
		}
		MSG(void, CLS("CATransaction"), "flush");
		if (verify_state(err, sizeof(err)) != 0) {
			restore_all(NULL, 0);
			mak4_port_buf_printf(out, "ERROR: %s\n", err);
			return 1;
		}
	}
	return 0;
}

static int
cmd_test_layout(struct mak4_port_buf *out)
{
	char err[256];
	CGRect old_floor, old_frame, grown;
	double old_len, grown_len;
	int orientation;

	err[0] = '\0';
	if (verify_state(err, sizeof(err)) != 0) {
		mak4_port_buf_printf(out, "ERROR: %s\n", err);
		return 1;
	}
	old_floor = MSG(CGRect, state.dock, "floorFrame");
	old_frame = state.frame;
	orientation = state.orientation;
	grown = old_floor;
	if (orientation == 0)
		grown.size.width += 64.0;
	else
		grown.size.height += 64.0;

	MSG(void, CLS("CATransaction"), "begin");
	MSG1(void, CLS("CATransaction"), "setDisableActions:", BOOL, YES);
	MSG1(void, state.dock, "setFloorFrame:", CGRect, grown);
	MSG(void, state.dock, "forceFloorLayout");
	if (verify_state(err, sizeof(err)) != 0) {
		MSG1(void, state.dock, "setFloorFrame:", CGRect, old_floor);
		MSG(void, state.dock, "forceFloorLayout");
		MSG(void, CLS("CATransaction"), "commit");
		mak4_port_buf_printf(out, "ERROR: %s\n", err);
		return 1;
	}
	old_len = orientation == 0 ?
	    old_frame.size.width : old_frame.size.height;
	grown_len = orientation == 0 ?
	    state.frame.size.width : state.frame.size.height;
	if (grown_len == old_len) {
		MSG1(void, state.dock, "setFloorFrame:", CGRect, old_floor);
		MSG(void, state.dock, "forceFloorLayout");
		MSG(void, CLS("CATransaction"), "commit");
		mak4_port_buf_printf(out,
		    "ERROR: Dock did not resize its floor during test\n");
		return 1;
	}
	MSG1(void, state.dock, "setFloorFrame:", CGRect, old_floor);
	MSG(void, state.dock, "forceFloorLayout");
	MSG(void, CLS("CATransaction"), "commit");

	if (verify_state(err, sizeof(err)) != 0) {
		mak4_port_buf_printf(out, "ERROR: %s\n", err);
		return 1;
	}
	if (!CGRectEqualToRect(state.frame, old_frame)) {
		mak4_port_buf_printf(out, "ERROR: Geometry restore failed\n");
		return 1;
	}
	mak4_port_buf_printf(out,
	    "PASS: live resize hook followed %g -> %gpt and restored "
	    "original dimensions.\n", old_len, grown_len);
	return 0;
}

struct dispatch_ctx {
	int argc;
	const char *const *argv;
	struct mak4_port_buf *out;
	int rc;
};

static int
dispatch_cmd(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	const char *cmd;
	char err[256];

	if (argc != 2 &&
	    !(argc == 1 && strcmp(argv[0], "server-status") == 0)) {
		mak4_port_buf_printf(out, "ERROR: usage: COMMAND ASSET_DIR\n");
		return 1;
	}
	unload_pending = 0;
	cmd = argv[0];
	if (strcmp(cmd, "toggle") == 0)
		cmd = assets ? "restore" : "set";

	if (strcmp(cmd, "frames-retire") == 0) {
		const char *ferr = NULL;

		if (dock_frames_retire(&ferr)) {
			mak4_port_buf_printf(out, "ERROR: %s\n",
			    ferr ? ferr : "Dock retirement failed");
			return 1;
		}
		mak4_port_buf_printf(out,
		    "PASS: Dock production retired.\n");
		return 0;
	}
	if (strcmp(cmd, "frames-restore") == 0) {
		dock_frames_restore();
		if (dock_frames_retired() || mak4_minimize_active()) {
			mak4_port_buf_printf(out,
			    "ERROR: Cannot restore Dock retirement hooks\n");
			return 1;
		}
		mak4_port_buf_printf(out,
		    "PASS: Dock production restored.\n");
		return 0;
	}
	if (strcmp(cmd, "frames-status") == 0) {
		mak4_port_buf_printf(out,
		    "%s: Dock production %s, held=%lu, minimized=%lu, "
		    "tiles=%lu, regions=%lu, rectangles=%lu; %s.\n",
		    dock_frames_retired() ? "PASS" : "ERROR",
		    dock_frames_retired() ? "retired" : "active",
		    dock_frames_held(), dock_frames_refused(),
		    dock_frames_tiles(), dock_frames_regions(),
		    dock_frames_rectangles(), mak4_minimize_status());
		return 0;
	}
	if (strcmp(cmd, "server-handoff") == 0) {
		char line[256];
		int rc = mak4_dock_server_handoff(argv[1], line, sizeof(line));

		mak4_port_buf_printf(out, "%s", line);
		return rc ? 1 : 0;
	}
	if (strcmp(cmd, "server-status") == 0) {
		char line[256];

		mak4_dock_server_status(line, sizeof(line));
		mak4_port_buf_printf(out, "%s", line);
		return 0;
	}
	if (strcmp(cmd, "fade-on") == 0) {
		if (!mak4_menubar_fade_install()) {
			mak4_port_buf_printf(out, "ERROR: %s\n",
			    mak4_menubar_fade_error());
			return 1;
		}
		mak4_port_buf_printf(out,
		    "PASS: panel follows the Dock's menu-bar fade.\n");
		return 0;
	}
	if (strcmp(cmd, "fade-off") == 0) {
		mak4_menubar_fade_restore();
		mak4_port_buf_printf(out,
		    "PASS: panel fade released.\n");
		return 0;
	}
	if (strcmp(cmd, "fade-status") == 0) {
		struct mak4_menubar_fade_stats s;

		mak4_menubar_fade_stats(&s);
		mak4_port_buf_printf(out,
		    "%s, fades=%lu, clears=%lu, applied=%lu, "
		    "alpha=%g, minAlpha=%g, windows=%zu.\n",
		    s.active ? "PASS: panel follows the Dock's menu-bar fade" :
		    "ERROR: panel fade not installed",
		    s.fades, s.clears, s.applied, s.last_alpha, s.min_alpha,
		    s.windows);
		return 0;
	}
	if (strcmp(cmd, "set") == 0) {
		if (cmd_set(argv[1], out) != 0)
			return 1;
	} else if (strcmp(cmd, "restore") == 0) {
		if (!assets) {
			mak4_port_buf_printf(out,
			    "PASS: Dock background was not themed.\n");
			return 0;
		}
		err[0] = '\0';
		if (restore_all(err, sizeof(err)) != 0) {
			mak4_port_buf_printf(out, "ERROR: %s\n", err);
			return 1;
		}
		mak4_port_buf_printf(out,
		    "PASS: original Dock background restored; "
		    "layout hooks removed.\n");
		return 0;
	} else if (strcmp(cmd, "test-layout") == 0) {
		if (cmd_test_layout(out) != 0)
			return 1;
	} else if (strcmp(cmd, "verify") == 0) {
		if (!assets) {
			mak4_port_buf_printf(out,
			    "ERROR: No active Oxygen background in this "
			    "Dock process\n");
			return 1;
		}
		err[0] = '\0';
		if (state.layer && verify_state(err, sizeof(err)) != 0) {
			mak4_port_buf_printf(out, "ERROR: %s\n", err);
			return 1;
		}
	} else {
		mak4_port_buf_printf(out, "ERROR: Unknown command\n");
		return 1;
	}

	if (!state.floor &&
	    (strcmp(cmd, "set") == 0 || strcmp(cmd, "verify") == 0))
		mak4_port_buf_printf(out,
		    "PASS: Oxygen Dock background armed; the hidden Dock "
		    "applies it when first shown.\n");
	else
		mak4_port_buf_printf(out,
		    "PASS: Oxygen %s frame %gx%gpt @%gx; original glass "
		    "detached; layout hooks active.\n",
		    side_of(state.orientation), state.frame.size.width,
		    state.frame.size.height, state.scale);
	return 0;
}

static void
dispatch_work(void *raw)
{
	struct dispatch_ctx *ctx = raw;

	ctx->rc = dispatch_cmd(ctx->argc, ctx->argv, ctx->out);
}

static int
runtime_handle(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	struct dispatch_ctx ctx;

	ctx.argc = argc;
	ctx.argv = argv;
	ctx.out = out;
	ctx.rc = 1;
	if (mak4_try(dispatch_work, &ctx) != 0) {
		mak4_port_buf_printf(out,
		    "ERROR: Dock command threw an Objective-C exception\n");
		return 1;
	}
	return ctx.rc;
}

static int
ready_to_unload(void)
{
	return !assets && !hooks_any_active() && !settle_timer &&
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
release_work(void *ctx)
{
	(void)ctx;
	dock_frames_restore();
	mak4_menubar_fade_restore();
	if (assets || hooks_any_active() || state.dock || state.floor ||
	    state.layer)
		restore_all(NULL, 0);
}

static void
runtime_release(void)
{
	mak4_try(release_work, NULL);
	unload_pending = 1;
	mak4_dock_server_on_return(retry_unload);
	retry_unload();
}
