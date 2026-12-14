#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include "helpers.h"

#include "../src/menubar/panel-geometry.h"
#include "../src/menubar/surface.h"
#include "../src/objc-hook.h"
#include "../src/objc.h"
#include "../src/panel/dock-items.h"
#include "../src/panel/preview.h"

enum {
	STYLE_BORDERLESS = 0,
	BACKING_BUFFERED = 2,
	IMG_TYPE_PNG = 4
};

extern id NSGenericException, NSAccessibilityStaticTextRole;
extern id NSWorkspaceDidLaunchApplicationNotification;
extern id NSTemporaryDirectory(void);
extern id objc_storeWeak(id *location, id obj);
extern void objc_destroyWeak(id *location);

struct preview_fixture_data {
	id fixture;
};

static Class fixture_cls;
static ptrdiff_t fixture_off;

static struct preview_fixture_data *
fixture_state(id self)
{
	return (struct preview_fixture_data *)((char *)self + fixture_off);
}

static void
fixture_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, mak4_dock_items_class() };

	mak4_assign(&fixture_state(self)->fixture, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
fixture_snapshot(id self, SEL cmd)
{
	(void)cmd;
	return fixture_state(self)->fixture;
}

static Class
ensure_fixture_class(void)
{
	Class type;

	if (fixture_cls)
		return fixture_cls;
	type = mak4_class_allocate(mak4_dock_items_class(), "PreviewFixture_",
	                           &fixture_cls);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct preview_fixture_data),
	                     "{PreviewFixture=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)fixture_dealloc, NULL) ||
	    !mak4_class_method(type, "snapshot", (IMP)fixture_snapshot,
	                       "@@:")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	fixture_off = ivar_getOffset(class_getInstanceVariable(type, "data"));
	fixture_cls = type;
	return type;
}

static id
make_item(const char *url)
{
	id d = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	id u = STR(url);

	mak4_put(d, "id", u);
	mak4_put(d, "url", u);
	mak4_put(d, "role", STR("application"));
	mak4_put(d, "label", STR("Fixture app"));
	mak4_put(d, "active", mak4_boolean(1));
	mak4_put(d, "running", mak4_boolean(1));
	return d;
}

static id
arr1(id a)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, &a,
	            unsigned long, 1);
}

static void
mark_done(void *ctx)
{
	*(int *)ctx = 1;
}

static void
dispatch_second(void *ctx)
{
	dispatch_async_f(dispatch_get_main_queue(), ctx, mark_done);
}

static int
check_done(void *ctx)
{
	return *(int *)ctx;
}

static void
drain_main(void)
{
	int done = 0;

	dispatch_async_f(dispatch_get_main_queue(), &done, dispatch_second);
	if (!test_pump_runloop_until(check_done, &done, 3))
		mak4_raise(NSGenericException,
		           "panel preview did not publish its expected items");
}

static id
capture(id view)
{
	CGRect bounds = MSG(CGRect, view, "bounds");
	id bitmap =
		MSG1(id, view,
		     "bitmapImageRepForCachingDisplayInRect:", CGRect, bounds);

	MSG2(void, view, "cacheDisplayInRect:toBitmapImageRep:", CGRect,
	     bounds, id, bitmap);
	return MSG2(id, bitmap,
	            "representationUsingType:properties:", unsigned long,
	            IMG_TYPE_PNG, id,
	            MSG(id, CLS("NSDictionary"), "dictionary"));
}

static void
resize_layout(id window, id view, CGFloat w, CGFloat h)
{
	MSG1(void, window, "setContentSize:", CGSize, CGSizeMake(w, h));
	MSG(void, view, "layoutSubtreeIfNeeded");
}

struct set_cfg_ctx {
	id view;
	id cfg;
};

static void
set_cfg_body(void *ctx)
{
	struct set_cfg_ctx *c = ctx;

	MSG1(void, c->view, "setSurfaceConfiguration:", id, c->cfg);
}

struct items_wait_ctx {
	id view;
	id model;
};

static int
items_equal_fixture(void *ctx)
{
	struct items_wait_ctx *c = ctx;
	id items = MSG(id, MSG(id, c->view, "taskApplet"), "items");

	return items && MSG1(BOOL, items, "isEqual:", id,
	                     fixture_state(c->model)->fixture);
}

static CGImageRef
as_cgimage(id obj)
{
	if (!obj || CFGetTypeID((CFTypeRef)obj) != CGImageGetTypeID())
		return NULL;
	return (CGImageRef)obj;
}

static id
make_finder_item(void)
{
	id d = make_item("file:///System/Library/CoreServices/Finder.app");

	mak4_put(d, "label", STR("Finder"));
	mak4_put(d, "bundleIdentifier", STR("com.apple.finder"));
	mak4_put(d, "active", mak4_boolean(0));
	return d;
}

static void
display_view_tree(id view)
{
	id subs = MSG(id, view, "subviews");
	unsigned long i, n = mak4_count(subs);
	id layer = MSG(id, view, "layer");

	MSG(void, view, "displayIfNeeded");
	if (layer)
		MSG(void, layer, "displayIfNeeded");
	for (i = 0; i < n; i++)
		display_view_tree(mak4_at(subs, i));
}

static void
check_preview_exact_icons(id root)
{
	static const CGFloat hs[3] = { 24.0, 48.0, 80.0 };
	static const CGFloat scs[2] = { 1.0, 2.0 };
	void *pool = objc_autoreleasePoolPush();
	Class fix_cls = ensure_fixture_class();
	Class pv_cls = mak4_panel_preview_class();
	id items_arr[2], model, view, window, ta;
	size_t si, hi, bi;
	int all_exact = 1, finder_over_128 = 0, app_over_128 = 0;

	model = MSG(id, (id)fix_cls, "new");
	items_arr[0] = make_finder_item();
	items_arr[1] = make_item("file:///System/Applications/TextEdit.app");
	mak4_assign(&fixture_state(model)->fixture,
	            MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
	                 items_arr, unsigned long, 2));
	MSG(void, model, "refresh");

	view = MSG2(id, MSG(id, (id)pv_cls, "alloc"),
	            "initWithRoot:model:", id, root, id, model);
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectMake(0, 0, 800, 24), unsigned long,
	              STYLE_BORDERLESS, unsigned long, BACKING_BUFFERED, BOOL,
	              YES);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, window, "setContentView:", id, view);
	ta = MSG(id, view, "taskApplet");

	for (si = 0; si < 2; si++) {
		CGFloat sc = scs[si];

		MSG1(void, view, "setRenderingScale:", CGFloat, sc);
		for (hi = 0; hi < 3; hi++) {
			id btns;

			resize_layout(window, view, 800, hs[hi]);
			display_view_tree(view);
			MSG(void, CLS("CATransaction"), "flush");
			btns = MSG(id, ta, "taskButtons");
			if (mak4_count(btns) != 2) {
				all_exact = 0;
				continue;
			}
			for (bi = 0; bi < 2; bi++) {
				id b = mak4_at(btns, bi);
				CGRect ir = MSG(CGRect,
				                MSG1(id, b, "valueForKey:", id,
				                     STR("iconRect")),
				                "rectValue");
				id subl = MSG(id, MSG(id, b, "layer"),
				              "sublayers");
				id il = mak4_count(subl) >= 2 ?
				                mak4_at(subl, 1) :
				                nil;
				id contents =
					il ? MSG(id, il, "contents") : nil;
				CGImageRef cg = as_cgimage(contents);
				size_t exp_w =
					(size_t)lround(ir.size.width * sc);
				size_t exp_h =
					(size_t)lround(ir.size.height * sc);

				if (!cg || CGImageGetWidth(cg) != exp_w ||
				    CGImageGetHeight(cg) != exp_h)
					all_exact = 0;
				if (hs[hi] == 80.0 && sc == 2.0 && cg &&
				    CGImageGetWidth(cg) > 128) {
					if (bi == 0)
						finder_over_128 = 1;
					else
						app_over_128 = 1;
				}
			}
		}
	}
	check_that(all_exact,
	           "Panel preview loads Finder start-here-kde directory and "
	           "app icons at exact iconRect * scale pixels across "
	           "24/48/80 pt and 1x/2x");
	check_that(finder_over_128 && app_over_128,
	           "Panel preview 80 pt @ 2x Finder and app icons exceed "
	           "128 px after resize");

	MSG1(void, window, "setContentView:", id, nil);
	CFRelease(view);
	MSG(void, window, "close");
	CFRelease(window);
	CFRelease(model);
	objc_autoreleasePoolPop(pool);
}

struct run_ctx {
	const char *root;
	int status;
};

static void
run_body(void *ctx)
{
	struct run_ctx *rc = ctx;
	id weak = nil, held;
	void *inner;
	Class fix_cls, pv_cls;
	id model, root, files, view, window, theme_root, uuid_str;
	id panel, tasks, cfg, children, c1, pixels, transparent, thick;
	id stopped, ta, first_btn, nc;
	int gaps[8] = { 8, 7, 4, 1, 0, 2, 6, 8 };
	CGRect displays[2];
	CGSize required, floating_req;
	CGRect orig_clock, shifted, clock_r, task_icon, int_tasks;
	CGPoint origin;
	size_t i;
	struct set_cfg_ctx sc;
	struct items_wait_ctx iw;
	int rejected;

	test_app_init(0);
	inner = objc_autoreleasePoolPush();
	fix_cls = ensure_fixture_class();
	pv_cls = mak4_panel_preview_class();
	model = MSG(id, (id)fix_cls, "new");
	root = STR(rc->root);
	files = MSG(id, CLS("NSFileManager"), "defaultManager");

	mak4_assign(
		&fixture_state(model)->fixture,
		arr1(make_item("file:///Applications/PreviewFixture.app")));
	MSG(void, model, "refresh");
	view = MSG2(id, MSG(id, (id)pv_cls, "alloc"),
	            "initWithRoot:model:", id, root, id, model);
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectMake(0, 0, 800, 24), unsigned long,
	              STYLE_BORDERLESS, unsigned long, BACKING_BUFFERED, BOOL,
	              YES);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, window, "setContentView:", id, view);
	MSG(void, view, "layoutSubtreeIfNeeded");
	ta = MSG(id, view, "taskApplet");
	check_that(MSG(BOOL, view, "contentFits") &&
	                   mak4_count(MSG(id, ta, "taskButtons")) == 1 &&
	                   !MSG(BOOL, window, "isVisible"),
	           "Shared preview adopts a preloaded model without "
	           "displaying a window");

	uuid_str = MSG(id, MSG(id, CLS("NSUUID"), "UUID"), "UUIDString");
	theme_root = MSG1(id, NSTemporaryDirectory(),
	                  "stringByAppendingPathComponent:", id,
	                  MSG1(id, STR("mak4 alternate theme "),
	                       "stringByAppendingString:", id, uuid_str));
	MSG4(BOOL, files,
	     "createDirectoryAtPath:withIntermediateDirectories:attributes:"
	     "error:",
	     id, theme_root, BOOL, YES, id, nil, id *, NULL);
	panel = MSG1(id, theme_root, "stringByAppendingPathComponent:", id,
	             STR("panel"));
	tasks = MSG1(id, theme_root, "stringByAppendingPathComponent:", id,
	             STR("tasks"));
	check_that(
		MSG3(BOOL, files, "copyItemAtPath:toPath:error:", id,
		     MSG1(id, root, "stringByAppendingPathComponent:", id,
		          STR("build/assets/panel")),
		     id, panel, id *, NULL) &&
			MSG3(BOOL, files, "copyItemAtPath:toPath:error:", id,
			     MSG1(id, root, "stringByAppendingPathComponent:",
			          id, STR("build/assets/tasks")),
			     id, tasks, id *, NULL),
		"Prepared an external theme bundle whose path contains "
		"spaces");
	cfg = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(cfg, "panelAssets", panel);
	mak4_put(cfg, "taskAssets", tasks);
	MSG1(void, view, "setSurfaceConfiguration:", id, cfg);
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(MSG1(BOOL, MSG(id, ta, "assetsDirectory"), "isEqual:", id,
	                tasks) &&
	                   MSG(unsigned long, capture(view), "length") > 0,
	           "Custom panel and task assets render from outside the "
	           "installation");
	cfg = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(cfg, "panelAssets",
	         MSG1(id, theme_root, "stringByAppendingPathComponent:", id,
	              STR("missing")));
	sc.view = view;
	sc.cfg = cfg;
	rejected = mak4_try(set_cfg_body, &sc);
	check_that(
		rejected,
		"A missing selected theme reports failure instead of silently "
		"drawing fallback");
	MSG1(void, view, "setSurfaceConfiguration:", id,
	     MSG(id, CLS("NSDictionary"), "dictionary"));
	MSG(void, view, "layoutSubtreeIfNeeded");
	MSG2(BOOL, files, "removeItemAtPath:error:", id, theme_root, id *,
	     NULL);

	required = MSG(CGSize, view, "intrinsicContentSize");
	check_that(required.width > MSG(CGRect, ta, "frame").size.width &&
	                   required.width < 800 && required.height == 24,
	           "Intrinsic width includes real task/clock metrics and "
	           "theme insets");
	children = MSG(id, view, "accessibilityChildren");
	c1 = mak4_count(children) >= 2 ? mak4_at(children, 1) : nil;
	check_that(
		mak4_count(children) == 2 &&
			MSG1(BOOL, MSG(id, c1, "accessibilityRole"),
			     "isEqual:", id, NSAccessibilityStaticTextRole) &&
			mak4_length(MSG(id, c1, "accessibilityValue")) > 0,
		"Clock exposes readable static text without a press action");
	orig_clock = MSG(CGRect, c1, "accessibilityFrame");
	origin = MSG(CGRect, window, "frame").origin;
	MSG1(void, window, "setFrameOrigin:", CGPoint,
	     CGPointMake(origin.x + 30, origin.y + 40));
	shifted = MSG(CGRect, c1, "accessibilityFrame");
	check_that(
		CGRectGetMinX(shifted) == CGRectGetMinX(orig_clock) + 30 &&
			CGRectGetMinY(shifted) ==
				CGRectGetMinY(orig_clock) + 40,
		"Clock accessibility frame follows window movement without a "
		"layout pass");
	clock_r = MSG1(CGRect, window, "convertRectFromScreen:", CGRect,
	               MSG(CGRect, c1, "accessibilityFrame"));
	check_that(
		CGRectGetMaxX(MSG(CGRect, ta, "frame")) + 4 <=
				CGRectGetMinX(clock_r) &&
			CGRectGetMaxX(clock_r) <= 800,
		"Interactive clock and tasks occupy disjoint allocator slots");
	MSG1(void, view, "setRenderingScale:", CGFloat, 2.0);
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(MSG(CGFloat, ta, "renderingScale") == 2.0,
	           "Forced offscreen resolution reaches both panel and task "
	           "artwork");
	first_btn = mak4_at(MSG(id, ta, "taskButtons"), 0);
	check_that(MSG1(BOOL, first_btn, "acceptsFirstMouse:", id, nil),
	           "Nonactivating task buttons accept the first mouse click");
	pixels = capture(view);
	check_that(MSG(unsigned long, pixels, "length") > 0 &&
	                   MSG1(BOOL, pixels, "isEqual:", id, capture(view)),
	           "Shared view renders stable cached panel pixels");

	resize_layout(window, view, required.width, 24);
	check_that(MSG(BOOL, view, "contentFits") &&
	                   MSG(CGSize, view, "intrinsicContentSize").width ==
	                           required.width,
	           "Offscreen export's intrinsic width fits the interactive "
	           "composition exactly");
	resize_layout(window, view, 20, 24);
	check_that(
		!MSG(BOOL, view, "contentFits") && !MSG(id, ta, "superview") &&
			mak4_count(MSG(id, view, "accessibilityChildren")) ==
				0,
		"Overflow hides non-fitting controls from drawing and AX "
		"without overlap");
	resize_layout(window, view, 800, 48);
	check_that(MSG(BOOL, view, "contentFits") &&
	                   MSG(id, ta, "superview") != nil &&
	                   MSG(CGRect, ta, "frame").size.height > 24 &&
	                   MSG(unsigned long, capture(view), "length") > 0,
	           "Thick layout restores controls and shared stacked clock "
	           "rendering");
	resize_layout(window, view, 800, 44);
	first_btn = MSG(id, MSG(id, ta, "taskButtons"), "firstObject");
	task_icon =
		MSG(CGRect,
		    MSG1(id, first_btn, "valueForKey:", id, STR("iconRect")),
		    "rectValue");
	check_that(
		MSG(CGRect, view, "tasksFrame").size.height == 44 &&
			CGRectGetMinY(MSG(CGRect, view, "tasksFrame")) == 0 &&
			task_icon.size.width == 40,
		"CanFillArea gives a 44 pt panel full-height task hitboxes, "
		"edge glows and 40 pt native canvases for 32 pt icons");

	cfg = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(cfg, "floating", mak4_boolean(1));
	MSG1(void, view, "setSurfaceConfiguration:", id, cfg);
	resize_layout(window, view, 800, 72);
	first_btn = MSG(id, MSG(id, ta, "taskButtons"), "firstObject");
	task_icon =
		MSG(CGRect,
		    MSG1(id, first_btn, "valueForKey:", id, STR("iconRect")),
		    "rectValue");
	check_that(MSG(CGRect, view, "tasksFrame").size.height == 56 &&
	                   CGRectGetMinY(MSG(CGRect, view, "tasksFrame")) ==
	                           8 &&
	                   task_icon.size.width == 56,
	           "Floating 56 pt body keeps 8 pt gaps and fits 56 pt "
	           "native canvases");

	floating_req = MSG(CGSize, view, "intrinsicContentSize");
	for (i = 0; i < TEST_LEN(gaps); i++) {
		int gap = gaps[i];
		CGRect cf;
		struct mak4_panel_config pcfg;
		struct mak4_panel_geometry pgeom;

		cfg = MSG(id, CLS("NSMutableDictionary"), "dictionary");
		mak4_put(cfg, "floating", mak4_boolean(1));
		mak4_put(cfg, "floatingness", mak4_number(gap / 8.0));
		MSG1(void, view, "setSurfaceConfiguration:", id, cfg);
		resize_layout(window, view, 800, 56 + 2 * gap);
		children = MSG(id, view, "accessibilityChildren");
		cf = MSG1(CGRect, window, "convertRectFromScreen:", CGRect,
		          MSG(CGRect, mak4_at(children, 1),
		              "accessibilityFrame"));
		pcfg = mak4_surface_config(
			MSG(id, view, "surfaceConfiguration"));
		pcfg.thickness = 56;
		pgeom = mak4_panel_layout(
			pcfg, (struct mak4_panel_rect){ 0, 0, 800, 900 }, 0,
			(struct mak4_panel_insets){ 6, 6, 6, 6 }, 0);
		check_that(
			CGRectGetMinY(cf) == pgeom.content.bottom &&
				cf.size.height == 56 - 12 &&
				MSG(CGRect, view, "tasksFrame").size.height ==
					56,
			"Clock drawing and accessibility follow animated "
			"padding "
			"at constant content height in both directions");
	}

	resize_layout(window, view, floating_req.width - 8, 72);
	first_btn = MSG(id, MSG(id, ta, "taskButtons"), "firstObject");
	task_icon =
		MSG(CGRect,
		    MSG1(id, first_btn, "valueForKey:", id, STR("iconRect")),
		    "rectValue");
	check_that(
		MSG(BOOL, view, "contentFits") &&
			MSG(id, ta, "superview") != nil &&
			task_icon.size.width ==
				floor(MSG(CGRect, first_btn, "frame")
				              .size.width),
		"Task Manager uses its upstream flexible width before hiding "
		"controls, constraining the native canvas to the button");

	cfg = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(cfg, "floating", mak4_boolean(0));
	MSG1(void, view, "setSurfaceConfiguration:", id, cfg);
	resize_layout(window, view, 800, 48);
	MSG1(void, view, "setDrawsChrome:", BOOL, NO);
	MSG1(void, view, "setDrawsBackground:", BOOL, NO);
	MSG1(void, view, "setMenuEnd:", CGFloat, 180.0);
	MSG1(void, view, "setStatusStart:", CGFloat, 650.0);
	MSG(void, view, "layoutSubtreeIfNeeded");
	int_tasks = MSG(CGRect, view, "tasksFrame");
	transparent = capture(view);
	MSG1(void, view, "setDrawsBackground:", BOOL, YES);
	MSG(void, view, "layoutSubtreeIfNeeded");
	thick = capture(view);
	check_that(
		MSG(BOOL, view, "contentFits") &&
			CGRectEqualToRect(int_tasks,
			                  MSG(CGRect, view, "tasksFrame")) &&
			CGRectGetMinX(MSG(CGRect, view, "tasksFrame")) < 184 &&
			MSG(CGFloat, view, "menuStart") >=
				CGRectGetMaxX(
					MSG(CGRect, view, "tasksFrame")) +
					4 &&
			MSG(CGFloat, view, "menuStart") + 180 <= 650,
		"Thick host background preserves measured menu/task/status "
		"allocation");
	check_that(mak4_count(MSG(id, view, "accessibilityChildren")) == 1 &&
	                   !MSG(BOOL, view, "drawsChrome") &&
	                   MSG(BOOL, view, "drawsBackground"),
	           "Thick host exposes tasks without adding a duplicate "
	           "native-slot clock");
	check_that(MSG(unsigned long, thick, "length") > 0 &&
	                   !MSG1(BOOL, thick, "isEqual:", id, transparent) &&
	                   MSG1(BOOL, thick, "isEqual:", id, capture(view)),
	           "Thick integrated host draws stable panel pixels "
	           "independently "
	           "of its clock");
	MSG1(void, view, "setDrawsBackground:", BOOL, NO);
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(MSG1(BOOL, transparent, "isEqual:", id, capture(view)),
	           "Disabling host background clears cached artwork exactly");

	displays[0] = CGRectMake(0, 0, 1440, 900);
	displays[1] = CGRectMake(-1920, -180, 1920, 1080);
	cfg = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	mak4_put(cfg, "thickness", mak4_integer(48));
	for (i = 0; i < 2; i++) {
		CGRect scr = displays[i];
		struct mak4_surface surface = mak4_surface_layout(
			cfg, scr, (struct mak4_panel_insets){ 0 });

		check_that(
			CGRectGetMaxY(surface.window) == CGRectGetMaxY(scr) &&
				surface.window.size.height == 48 &&
				CGRectGetMinX(surface.window) ==
					CGRectGetMinX(scr) &&
				surface.window.size.width == scr.size.width &&
				surface.borders == MAK4_PANEL_BOTTOM,
			"Thick attached placement uses the display top and "
			"only "
			"the desktop-facing border");
		{
			id ncfg = MSG(id, CLS("NSMutableDictionary"),
			              "dictionary");
			struct mak4_surface nsurf;

			mak4_put(ncfg, "thickness", mak4_integer(48));
			mak4_put(ncfg, "floating", mak4_boolean(0));
			nsurf = mak4_surface_layout(
				ncfg, scr, (struct mak4_panel_insets){ 0 });
			check_that(
				nsurf.geometry.window.h == 48 &&
					nsurf.geometry.frame.w ==
						(int)lround(scr.size.width) &&
					nsurf.geometry.frame.x == 0,
				"Non-floating layout omits horizontal insets");
			mak4_put(ncfg, "location", STR("bottom"));
			nsurf = mak4_surface_layout(
				ncfg, scr, (struct mak4_panel_insets){ 0 });
			check_that(CGRectGetMinY(nsurf.window) ==
			                           CGRectGetMinY(scr) &&
			                   nsurf.borders == 1u,
			           "Attached bottom placement sits on the "
			           "bottom display edge with top border");
		}
		if (i == 0) {
			id bcfg = MSG(id, CLS("NSMutableDictionary"),
			              "dictionary");
			mak4_put(bcfg, "location", STR("bottom"));
			mak4_put(bcfg, "floating", mak4_boolean(0));
			MSG1(void, view, "setSurfaceConfiguration:", id, bcfg);
			MSG1(void, view, "setDrawsBackground:", BOOL, YES);
			MSG(void, view, "layoutSubtreeIfNeeded");
			check_that(
				MSG(unsigned long, capture(view), "length") >
					0,
				"Bottom preview draws panel pixels cleanly");
			MSG1(void, view, "setDrawsBackground:", BOOL, NO);
		}
	}

	MSG1(void, view, "setMenuEnd:", CGFloat, 0.0);
	MSG1(void, view, "setStatusStart:", CGFloat, 0.0);
	MSG1(void, view, "setDrawsChrome:", BOOL, YES);
	MSG(void, view, "layoutSubtreeIfNeeded");
	MSG(void, view, "start");
	MSG(void, view, "start");
	check_that(mak4_count(MSG(id, ta, "taskButtons")) == 1,
	           "Repeated preview start keeps one visible task");

	mak4_assign(&fixture_state(model)->fixture,
	            arr1(make_item("file:///Applications/OtherFixture.app")));
	nc = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	         "notificationCenter");
	MSG2(void, nc, "postNotificationName:object:", id,
	     NSWorkspaceDidLaunchApplicationNotification, id, nil);
	iw.view = view;
	iw.model = model;
	if (!test_pump_runloop_until(items_equal_fixture, &iw, 3))
		mak4_raise(NSGenericException,
		           "panel preview did not publish its expected items");
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(MSG1(BOOL, MSG(id, ta, "items"), "isEqual:", id,
	                fixture_state(model)->fixture) &&
	                   mak4_count(MSG(id, ta, "taskButtons")) == 1,
	           "Running preview publishes the exact application snapshot");

	MSG(void, view, "stop");
	MSG(void, view, "stop");
	stopped = MSG(id, MSG(id, ta, "items"), "copy");
	mak4_assign(
		&fixture_state(model)->fixture,
		arr1(make_item("file:///Applications/StoppedFixture.app")));
	MSG2(void, nc, "postNotificationName:object:", id,
	     NSWorkspaceDidLaunchApplicationNotification, id, nil);
	drain_main();
	check_that(MSG1(BOOL, MSG(id, ta, "items"), "isEqual:", id, stopped),
	           "Stopped preview rejects later application snapshots");
	CFRelease(stopped);

	objc_storeWeak(&weak, view);
	MSG1(void, window, "setContentView:", id, nil);
	CFRelease(view);
	view = nil;
	MSG(void, window, "close");
	CFRelease(window);
	CFRelease(model);
	objc_autoreleasePoolPop(inner);

	held = objc_loadWeakRetained(&weak);
	check_that(held == nil,
	           "Stopped preview releases its view and clock observers "
	           "without retention");
	if (held)
		CFRelease(held);
	objc_destroyWeak(&weak);
	check_preview_exact_icons(STR(rc->root));
	rc->status = check_finish("Panel content view");
}

static void
on_uncaught(id exc, void *ctx)
{
	struct run_ctx *rc = ctx;
	id reason = exc ? MSG(id, exc, "reason") : nil;

	fprintf(stderr, "%s\n",
	        reason ? MSG(const char *, reason, "UTF8String") :
	                 "exception");
	rc->status = 1;
}

int
main(int argc, char **argv)
{
	void *pool;
	struct run_ctx ctx;

	if (argc != 2)
		return 2;
	pool = objc_autoreleasePoolPush();
	ctx.root = argv[1];
	ctx.status = 1;
	mak4_try_catch(run_body, &ctx, on_uncaught);
	objc_autoreleasePoolPop(pool);
	return ctx.status;
}
