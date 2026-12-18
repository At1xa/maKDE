#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurfaceRef.h>
#include <ImageIO/ImageIO.h>
#include <QuartzCore/CATransform3D.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "helpers.h"

#include "../src/dock/frame.h"
#include "../src/image.h"
#include "../src/menubar/panel-geometry.h"
#include "../src/menubar/status-pixels.h"
#include "../src/menubar/surface.h"
#include "../src/objc-hook.h"
#include "../src/objc.h"
#include "../src/panel/dock-items.h"
#include "../src/panel/fade-sources.h"
#include "../src/panel/global-menu-widget.h"
#include "../src/panel/icon-highlight.h"
#include "../src/panel/icon-task-manager.h"
#include "../src/panel/preview.h"
#include "../src/panel/tray-highlight.h"
#include "../src/panel/tray-item-view.h"

enum {
	STYLE_BORDERLESS = 0,
	BACKING_BUFFERED = 2,
	EVENT_MOUSE_ENTERED = 8,
	EVENT_MOUSE_EXITED = 9
};

__attribute__((weak)) int
test_panel_background(const char *root)
{
	(void)root;
	return 0;
}

__attribute__((weak)) int
test_fullscreen_invariants(const char *root)
{
	(void)root;
	return 0;
}

__attribute__((weak)) int
test_tray_applets(const char *root)
{
	(void)root;
	return 0;
}

__attribute__((weak)) int
test_server_settings(void)
{
	return 0;
}

__attribute__((weak)) int
test_dock_menu(void)
{
	return 0;
}

extern id NSGenericException, NSAccessibilityStaticTextRole;
extern id NSWorkspaceDidLaunchApplicationNotification;
extern id objc_storeWeak(id *location, id obj);
extern void objc_destroyWeak(id *location);

struct gpu_fix_data {
	id fixture;
};

static Class gpu_fix_cls;
static ptrdiff_t gpu_fix_off;

static struct gpu_fix_data *
gpu_fix_state(id self)
{
	return (struct gpu_fix_data *)((char *)self + gpu_fix_off);
}

static void
gpu_fix_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, mkd_dock_items_class() };

	mkd_assign(&gpu_fix_state(self)->fixture, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
gpu_fix_snapshot(id self, SEL cmd)
{
	(void)cmd;
	return gpu_fix_state(self)->fixture;
}

static Class
ensure_gpu_fixture(void)
{
	Class type;

	if (gpu_fix_cls)
		return gpu_fix_cls;
	type = mkd_class_allocate(mkd_dock_items_class(), "GPUDockFixture_",
	                           &gpu_fix_cls);
	if (!type ||
	    !mkd_class_ivar(type, "data", sizeof(struct gpu_fix_data),
	                     "{GPUDockFixture=}") ||
	    !mkd_class_method(type, "dealloc", (IMP)gpu_fix_dealloc, NULL) ||
	    !mkd_class_method(type, "snapshot", (IMP)gpu_fix_snapshot, "@@:"))
		return Nil;
	objc_registerClassPair(type);
	gpu_fix_off = ivar_getOffset(class_getInstanceVariable(type, "data"));
	gpu_fix_cls = type;
	return type;
}

static id
null_menu_bar_font(id self, SEL cmd, CGFloat size)
{
	(void)self;
	(void)cmd;
	(void)size;
	return nil;
}

static id
arr_of(id *objs, unsigned long n)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, objs,
	            unsigned long, n);
}

static id
offscreen_window(id view)
{
	id win = MSG4(id, MID(CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              MSG(CGRect, view, "frame"), unsigned long,
	              STYLE_BORDERLESS, unsigned long, BACKING_BUFFERED, BOOL,
	              YES);

	MV1(win, "setReleasedWhenClosed:", BOOL, NO);
	MV1(win, "setContentView:", id, view);
	return win;
}

static void
display_subtree(id view)
{
	id subs = MID(view, "subviews");
	unsigned long i, n = mkd_count(subs);
	id layer = MID(view, "layer");

	MV(view, "displayIfNeeded");
	if (layer)
		MV(layer, "displayIfNeeded");
	for (i = 0; i < n; i++)
		display_subtree(mkd_at(subs, i));
}

static void
flush_view(id view)
{
	id win = MID(view, "window");

	if (win)
		MV(win, "layoutIfNeeded");
	MV(view, "layoutSubtreeIfNeeded");
	display_subtree(view);
	MV(CLS("CATransaction"), "flush");
}

static int
has_own_draw_rect(Class cls)
{
	unsigned int count = 0, i;
	Method *methods;
	int found = 0;
	Class sup;
	SEL draw_sel = sel_registerName("drawRect:");

	if (!cls)
		return 1;
	methods = class_copyMethodList(cls, &count);
	for (i = 0; i < count; i++) {
		if (sel_isEqual(method_getName(methods[i]), draw_sel))
			found = 1;
	}
	free(methods);
	sup = class_getSuperclass(cls);
	if (!found && sup) {
		IMP own = class_getMethodImplementation(cls, draw_sel);
		IMP parent = class_getMethodImplementation(sup, draw_sel);

		if (own != parent)
			found = 1;
	}
	return found;
}

static unsigned char *
render_layer_pixels(id layer, size_t pw, size_t ph, CGFloat scale,
                    size_t *non_zero_alpha)
{
	CGContextRef ctx = mkd_frame_context(pw, ph);
	unsigned char *copy = NULL;
	const unsigned char *src;
	size_t bytes = pw * ph * 4;
	size_t alpha_count = 0, i;

	if (!ctx)
		return NULL;
	if (MSG(BOOL, layer, "isGeometryFlipped")) {
		CGContextTranslateCTM(ctx, 0.0, (CGFloat)ph);
		CGContextScaleCTM(ctx, scale, -scale);
	} else {
		CGContextScaleCTM(ctx, scale, scale);
	}
	MV1(layer, "renderInContext:", CGContextRef, ctx);
	src = CGBitmapContextGetData(ctx);
	if (src && (copy = malloc(bytes))) {
		memcpy(copy, src, bytes);
		for (i = 3; i < bytes; i += 4)
			alpha_count += (copy[i] != 0);
	}
	CGContextRelease(ctx);
	if (non_zero_alpha)
		*non_zero_alpha = alpha_count;
	return copy;
}

static id
split_red_blue_icon(void)
{
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef ctx = CGBitmapContextCreate(
		NULL, 16, 16, 8, 64, cs,
		kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
	CGImageRef cg;
	id img;

	CGColorSpaceRelease(cs);
	CGContextSetRGBFillColor(ctx, 180.0 / 255.0, 32.0 / 255.0,
	                         32.0 / 255.0, 1.0);
	CGContextFillRect(ctx, CGRectMake(0, 8, 16, 8));
	CGContextSetRGBFillColor(ctx, 32.0 / 255.0, 32.0 / 255.0,
	                         180.0 / 255.0, 1.0);
	CGContextFillRect(ctx, CGRectMake(0, 0, 16, 8));
	cg = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	img = MSG2(id, MID(CLS("NSImage"), "alloc"),
	           "initWithCGImage:size:", CGImageRef, cg, CGSize,
	           CGSizeMake(16, 16));
	CGImageRelease(cg);
	return MID(img, "autorelease");
}

static void
pixel_at(const unsigned char *buf, size_t stride, size_t x, size_t y,
         unsigned char out[4])
{
	memcpy(out, buf + y * stride + x * 4, 4);
}

static id
find_subview_of_class(id root, Class cls)
{
	id subs = MID(root, "subviews");
	unsigned long i, n = mkd_count(subs);
	id sub, nested;

	for (i = 0; i < n; i++) {
		sub = mkd_at(subs, i);
		if (MSG1(BOOL, sub, "isKindOfClass:", id, (id)cls))
			return sub;
		nested = find_subview_of_class(sub, cls);
		if (nested)
			return nested;
	}
	return nil;
}

static CGImageRef
as_cgimage(id obj)
{
	if (!obj || CFGetTypeID((CFTypeRef)obj) != CGImageGetTypeID())
		return NULL;
	return (CGImageRef)obj;
}

/* Dock's icon path for a file at pt points and scale sc: ISImageDescriptor
 * size and scale, prepareImagesForImageDescriptors:, the ISImage CGImage
 * drawn with copy compositing into {0, 0, pt, pt} of a pt * sc pixel
 * square under a sc CTM (sub_10003dfc8 and block 0x10000da48). */
static CGImageRef
dock_icon(const char *path, double pt, double sc)
{
	id u = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, STR(path));
	id icon = MSG1(id, MID(CLS("ISIcon"), "alloc"), "initWithURL:", id, u);
	id desc = MID(MID(CLS("ISImageDescriptor"), "alloc"), "init"), img;
	size_t px = (size_t)(pt * sc);
	CGImageRef cg, out = NULL;
	CGContextRef ctx;

	MV1(desc, "setSize:", CGSize, CGSizeMake(pt, pt));
	MV1(desc, "setScale:", CGFloat, sc);
	MV1(icon, "prepareImagesForImageDescriptors:", id,
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, desc));
	img = MSG1(id, icon, "imageForImageDescriptor:", id, desc);
	cg = img ? MSG(CGImageRef, img, "CGImage") : NULL;
	if (cg && (ctx = mkd_image_rgba_ctx(NULL, px, px))) {
		CGContextSetBlendMode(ctx, kCGBlendModeCopy);
		CGContextScaleCTM(ctx, sc, sc);
		CGContextDrawImage(ctx, CGRectMake(0, 0, pt, pt), cg);
		out = CGBitmapContextCreateImage(ctx);
		CGContextRelease(ctx);
	}
	CFRelease(desc);
	CFRelease(icon);
	return out;
}

/* TextEdit task contents equal dock_icon at the same size and scale. */
static int
same_as_dock(CGImageRef cg, double pt, double sc)
{
	CGImageRef ref =
		dock_icon("/System/Applications/TextEdit.app", pt, sc);
	int same = mkd_image_equal(cg, ref);

	if (!same)
		fprintf(stderr, "    TextEdit differs at %g pt @%gx\n", pt,
		        sc);
	if (ref)
		CGImageRelease(ref);
	return same;
}

static int
same_as_highlighted_dock(CGImageRef image, double pt, double scale)
{
	CGImageRef plain =
		dock_icon("/System/Applications/TextEdit.app", pt, scale);
	size_t w, h, width, height;
	unsigned char *expected = mkd_image_pixels(plain, &w, &h);
	unsigned char *actual = mkd_image_pixels(image, &width, &height);
	int same = expected && actual && w == width && h == height;

	if (same) {
		mkd_icon_highlight(expected, w * h);
		same = !memcmp(expected, actual, w * h * 4);
	}
	if (plain)
		CGImageRelease(plain);
	free(expected);
	free(actual);
	return same;
}

static id
task_item(const char *identity, BOOL running, BOOL active, const char *badge,
          const char *bundle_id)
{
	id d = MID(CLS("NSMutableDictionary"), "dictionary");
	id ident = STR(identity);

	mkd_put(d, "id", ident);
	mkd_put(d, "url", ident);
	mkd_put(d, "label", ident);
	mkd_put(d, "role", STR("application"));
	mkd_put(d, "running", mkd_boolean(running));
	mkd_put(d, "active", mkd_boolean(active));
	if (badge)
		mkd_put(d, "badge", STR(badge));
	if (bundle_id)
		mkd_put(d, "bundleIdentifier", STR(bundle_id));
	return d;
}

struct pv_raw {
	unsigned char *bytes;
	size_t len;
};

static struct pv_raw
pv_capture(id view)
{
	CGRect bounds = MSG(CGRect, view, "bounds");
	id bitmap =
		MSG1(id, view,
		     "bitmapImageRepForCachingDisplayInRect:", CGRect, bounds);
	struct pv_raw out = { NULL, 0 };
	unsigned char *src;
	long bpr, ph;

	if (!bitmap)
		return out;
	MSG2(void, view, "cacheDisplayInRect:toBitmapImageRep:", CGRect,
	     bounds, id, bitmap);
	src = MSG(unsigned char *, bitmap, "bitmapData");
	bpr = MSG(long, bitmap, "bytesPerRow");
	ph = MSG(long, bitmap, "pixelsHigh");
	if (src && bpr > 0 && ph > 0) {
		out.len = (size_t)bpr * (size_t)ph;
		out.bytes = malloc(out.len);
		if (out.bytes)
			memcpy(out.bytes, src, out.len);
		else
			out.len = 0;
	}
	return out;
}

static int
pv_raw_eq(struct pv_raw a, struct pv_raw b)
{
	return a.bytes != NULL && b.bytes != NULL && a.len == b.len &&
	       memcmp(a.bytes, b.bytes, a.len) == 0;
}

static void
pv_raw_free(struct pv_raw *r)
{
	free(r->bytes);
	r->bytes = NULL;
	r->len = 0;
}

static void
pv_resize_layout(id window, id view, CGFloat w, CGFloat h)
{
	MSG1(void, window, "setContentSize:", CGSize, CGSizeMake(w, h));
	MSG(void, view, "layoutSubtreeIfNeeded");
}

struct pv_set_cfg_ctx {
	id view;
	id cfg;
};

static void
pv_set_cfg_body(void *ctx)
{
	struct pv_set_cfg_ctx *c = ctx;

	MSG1(void, c->view, "setSurfaceConfiguration:", id, c->cfg);
}

struct pv_items_wait_ctx {
	id view;
	id model;
};

static int
pv_items_equal(void *ctx)
{
	struct pv_items_wait_ctx *c = ctx;
	id items = MSG(id, MSG(id, c->view, "iconTaskManager"), "items");

	return items && MSG1(BOOL, items, "isEqual:", id,
	                     gpu_fix_state(c->model)->fixture);
}

static void
pv_mark_done(void *ctx)
{
	*(int *)ctx = 1;
	test_runloop_signal();
}

static void
pv_dispatch_second(void *ctx)
{
	dispatch_async_f(dispatch_get_main_queue(), ctx, pv_mark_done);
}

static int
pv_check_done(void *ctx)
{
	return *(int *)ctx;
}

static void
pv_drain_main(void)
{
	int done = 0;

	dispatch_async_f(dispatch_get_main_queue(), &done, pv_dispatch_second);
	CHECK(test_drain_runloop_until(pv_check_done, &done, 2.0));
}

static id
pv_make_item(const char *url)
{
	id d = MID(CLS("NSMutableDictionary"), "dictionary");
	id u = STR(url);

	mkd_put(d, "id", u);
	mkd_put(d, "url", u);
	mkd_put(d, "role", STR("application"));
	mkd_put(d, "label", STR("Fixture app"));
	mkd_put(d, "active", mkd_boolean(1));
	mkd_put(d, "running", mkd_boolean(1));
	return d;
}

static void
test_panel_preview_layout_ax_lifetime(const char *root_cstr)
{
	id weak = nil, held;
	void *inner;
	Class fix_cls = ensure_gpu_fixture();
	Class pv_cls = mkd_panel_preview_class();
	id model, root, view, window, cfg, children, c1;
	id stopped, ta, first_btn, nc;
	id one_arr, panel_s, tasks_s;
	struct pv_raw pixels, pixels2, transparent, thick, probe_px;
	char tmp_base[PATH_MAX], theme_root[PATH_MAX];
	char src_panel[PATH_MAX], src_tasks[PATH_MAX];
	char dst_panel[PATH_MAX], dst_tasks[PATH_MAX];
	char missing_panel[PATH_MAX];
	CGSize required, floating_req;
	CGRect orig_clock, shifted, clock_r, task_icon, int_tasks;
	CGPoint origin;
	struct pv_set_cfg_ctx sc;
	struct pv_items_wait_ctx iw;
	int step, rejected, sweep_ok = 1;

	check_section("MKDPanelPreview layout, AX, overflow, and lifetime");
	inner = objc_autoreleasePoolPush();
	root = STR(root_cstr);
	model = MSG(id, (id)fix_cls, "new");
	one_arr = pv_make_item("file:///Applications/PreviewFixture.app");
	mkd_assign(&gpu_fix_state(model)->fixture, arr_of(&one_arr, 1));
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
	ta = MSG(id, view, "iconTaskManager");
	check_that(MSG(BOOL, view, "contentFits") &&
	                   mkd_count(MSG(id, ta, "taskButtons")) == 1 &&
	                   !MSG(BOOL, window, "isVisible"),
	           "Shared preview adopts a preloaded model without "
	           "displaying a window");

	/* Symlink theme assets into a path containing spaces (zero dir copy).
	 */
	test_mkdtemp(tmp_base, sizeof(tmp_base), "mkd-pv-theme");
	CHECK(snprintf(theme_root, sizeof(theme_root), "%s/alternate theme",
	               tmp_base) < (int)sizeof(theme_root));
	test_mkdir_p(theme_root);
	CHECK(snprintf(src_panel, sizeof(src_panel), "%s/build/assets/panel",
	               root_cstr) < (int)sizeof(src_panel));
	CHECK(snprintf(src_tasks, sizeof(src_tasks), "%s/build/assets/tasks",
	               root_cstr) < (int)sizeof(src_tasks));
	CHECK(snprintf(dst_panel, sizeof(dst_panel), "%s/panel", theme_root) <
	      (int)sizeof(dst_panel));
	CHECK(snprintf(dst_tasks, sizeof(dst_tasks), "%s/tasks", theme_root) <
	      (int)sizeof(dst_tasks));
	CHECK(snprintf(missing_panel, sizeof(missing_panel), "%s/missing",
	               theme_root) < (int)sizeof(missing_panel));
	CHECK(symlink(src_panel, dst_panel) == 0 &&
	      symlink(src_tasks, dst_tasks) == 0);
	panel_s = STR(dst_panel);
	tasks_s = STR(dst_tasks);
	cfg = MID(CLS("NSMutableDictionary"), "dictionary");
	mkd_put(cfg, "panelAssets", panel_s);
	mkd_put(cfg, "taskAssets", tasks_s);
	MSG1(void, view, "setSurfaceConfiguration:", id, cfg);
	MSG(void, view, "layoutSubtreeIfNeeded");
	probe_px = pv_capture(view);
	check_that(MSG1(BOOL, MSG(id, ta, "assetsDirectory"), "isEqual:", id,
	                tasks_s) &&
	                   probe_px.len > 0,
	           "Custom symlinked theme path with spaces renders outside "
	           "installation");
	pv_raw_free(&probe_px);

	cfg = MID(CLS("NSMutableDictionary"), "dictionary");
	mkd_put(cfg, "panelAssets", STR(missing_panel));
	sc.view = view;
	sc.cfg = cfg;
	rejected = mkd_try(pv_set_cfg_body, &sc);
	check_that(rejected,
	           "Missing selected theme reports failure instead of "
	           "silently drawing fallback");
	MSG1(void, view, "setSurfaceConfiguration:", id,
	     MSG(id, CLS("NSDictionary"), "dictionary"));
	MSG(void, view, "layoutSubtreeIfNeeded");
	test_rmtree(tmp_base);

	required = MSG(CGSize, view, "intrinsicContentSize");
	check_that(required.width > MSG(CGRect, ta, "frame").size.width &&
	                   required.width < 800 && required.height == 24,
	           "Intrinsic width includes real task/clock metrics and "
	           "theme insets");
	children = MSG(id, view, "accessibilityChildren");
	c1 = mkd_count(children) >= 2 ? mkd_at(children, 1) : nil;
	check_that(mkd_count(children) == 2 &&
	                   MSG1(BOOL, MSG(id, c1, "accessibilityRole"),
	                        "isEqual:", id,
	                        NSAccessibilityStaticTextRole) &&
	                   mkd_length(MSG(id, c1, "accessibilityValue")) > 0,
	           "Clock exposes readable static text without a press "
	           "action");
	orig_clock = MSG(CGRect, c1, "accessibilityFrame");
	origin = MSG(CGRect, window, "frame").origin;
	MSG1(void, window, "setFrameOrigin:", CGPoint,
	     CGPointMake(origin.x + 30, origin.y + 40));
	shifted = MSG(CGRect, c1, "accessibilityFrame");
	check_that(CGRectGetMinX(shifted) == CGRectGetMinX(orig_clock) + 30 &&
	                   CGRectGetMinY(shifted) ==
	                           CGRectGetMinY(orig_clock) + 40,
	           "Clock accessibility frame follows window movement without "
	           "a layout pass");
	clock_r = MSG1(CGRect, window, "convertRectFromScreen:", CGRect,
	               MSG(CGRect, c1, "accessibilityFrame"));
	check_that(CGRectGetMaxX(MSG(CGRect, ta, "frame")) + 4 <=
	                           CGRectGetMinX(clock_r) &&
	                   CGRectGetMaxX(clock_r) <= 800,
	           "Interactive clock and tasks occupy disjoint allocator "
	           "slots");

	MSG1(void, view, "setRenderingScale:", CGFloat, 2.0);
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(MSG(CGFloat, ta, "renderingScale") == 2.0,
	           "Forced offscreen resolution reaches both panel and task "
	           "artwork");
	first_btn = mkd_at(MSG(id, ta, "taskButtons"), 0);
	check_that(MSG1(BOOL, first_btn, "acceptsFirstMouse:", id, nil),
	           "Nonactivating task buttons accept the first mouse click");
	pixels = pv_capture(view);
	pixels2 = pv_capture(view);
	check_that(pixels.len > 0 && pv_raw_eq(pixels, pixels2),
	           "Shared view renders stable cached panel pixels");
	pv_raw_free(&pixels);
	pv_raw_free(&pixels2);

	pv_resize_layout(window, view, required.width, 24);
	check_that(MSG(BOOL, view, "contentFits") &&
	                   MSG(CGSize, view, "intrinsicContentSize").width ==
	                           required.width,
	           "Intrinsic width fits the interactive composition exactly");
	pv_resize_layout(window, view, 20, 24);
	check_that(
		!MSG(BOOL, view, "contentFits") && !MSG(id, ta, "superview") &&
			mkd_count(MSG(id, view, "accessibilityChildren")) == 0,
		"Overflow hides non-fitting controls from drawing and AX "
		"without overlap");
	pv_resize_layout(window, view, 800, 48);
	check_that(MSG(BOOL, view, "contentFits") &&
	                   MSG(id, ta, "superview") != nil &&
	                   MSG(CGRect, ta, "frame").size.height > 24,
	           "Thick layout restores controls and stacked clock");
	pv_resize_layout(window, view, 800, 44);
	first_btn = MSG(id, MSG(id, ta, "taskButtons"), "firstObject");
	task_icon =
		MSG(CGRect,
		    MSG1(id, first_btn, "valueForKey:", id, STR("iconRect")),
		    "rectValue");
	check_that(MSG(CGRect, view, "tasksFrame").size.height == 44 &&
	                   CGRectGetMinY(MSG(CGRect, view, "tasksFrame")) ==
	                           0 &&
	                   task_icon.size.width == 40,
	           "CanFillArea gives 44 pt panel full-height task hitboxes "
	           "and 40 pt native canvases");

	cfg = MID(CLS("NSMutableDictionary"), "dictionary");
	mkd_put(cfg, "floating", mkd_boolean(1));
	MSG1(void, view, "setSurfaceConfiguration:", id, cfg);
	pv_resize_layout(window, view, 800, 72);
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

	/* Monotonic sweep floatingness 0.0 -> 0.25 -> 0.5 -> 0.75 -> 1.0
	 * against mkd_panel_layout(). */
	floating_req = MSG(CGSize, view, "intrinsicContentSize");
	for (step = 0; step < 5; step++) {
		static const double flts[5] = { 0.0, 0.25, 0.5, 0.75, 1.0 };
		double flt = flts[step];
		int gap = (int)lround(flt * 8.0);
		CGRect cf;
		struct mkd_panel_config pcfg;
		struct mkd_panel_geometry pgeom;

		cfg = MID(CLS("NSMutableDictionary"), "dictionary");
		mkd_put(cfg, "floating", mkd_boolean(1));
		mkd_put(cfg, "floatingness", mkd_number(flt));
		MSG1(void, view, "setSurfaceConfiguration:", id, cfg);
		pv_resize_layout(window, view, 800, 56 + 2 * gap);
		children = MSG(id, view, "accessibilityChildren");
		cf = MSG1(CGRect, window, "convertRectFromScreen:", CGRect,
		          MSG(CGRect, mkd_at(children, 1),
		              "accessibilityFrame"));
		pcfg = mkd_surface_config(
			MSG(id, view, "surfaceConfiguration"));
		pcfg.thickness = 56;
		pgeom = mkd_panel_layout(
			pcfg, (struct mkd_panel_rect){ 0, 0, 800, 900 }, 0,
			(struct mkd_panel_insets){ 6, 6, 6, 6 }, 0);
		sweep_ok &=
			(CGRectGetMinY(cf) == pgeom.content.bottom &&
			 cf.size.height == 56 - 12 &&
			 MSG(CGRect, view, "tasksFrame").size.height == 56);
	}
	check_that(sweep_ok,
	           "Clock drawing and AX follow monotonic floatingness sweep "
	           "against mkd_panel_layout()");

	pv_resize_layout(window, view, floating_req.width - 8, 72);
	first_btn = MSG(id, MSG(id, ta, "taskButtons"), "firstObject");
	task_icon =
		MSG(CGRect,
		    MSG1(id, first_btn, "valueForKey:", id, STR("iconRect")),
		    "rectValue");
	check_that(MSG(BOOL, view, "contentFits") &&
	                   MSG(id, ta, "superview") != nil &&
	                   task_icon.size.width ==
	                           floor(MSG(CGRect, first_btn, "frame")
	                                         .size.width),
	           "Task Manager uses flexible width before hiding controls");

	cfg = MID(CLS("NSMutableDictionary"), "dictionary");
	mkd_put(cfg, "floating", mkd_boolean(0));
	MSG1(void, view, "setSurfaceConfiguration:", id, cfg);
	pv_resize_layout(window, view, 800, 48);
	MSG1(void, view, "setDrawsChrome:", BOOL, NO);
	MSG1(void, view, "setDrawsBackground:", BOOL, NO);
	MSG1(void, view, "setMenuEnd:", CGFloat, 180.0);
	MSG1(void, view, "setStatusStart:", CGFloat, 650.0);
	MSG(void, view, "layoutSubtreeIfNeeded");
	int_tasks = MSG(CGRect, view, "tasksFrame");
	transparent = pv_capture(view);
	MSG1(void, view, "setDrawsBackground:", BOOL, YES);
	MSG(void, view, "layoutSubtreeIfNeeded");
	thick = pv_capture(view);
	check_that(
		MSG(BOOL, view, "contentFits") &&
			CGRectEqualToRect(int_tasks,
			                  MSG(CGRect, view, "tasksFrame")) &&
			CGRectGetMinX(MSG(CGRect, view, "tasksFrame")) < 184 &&
			MSG(CGFloat, view, "menuStart") >=
				CGRectGetMaxX(
					MSG(CGRect, view, "tasksFrame")) +
					4 &&
			MSG(CGFloat, view, "menuStart") + 180 <= 650 &&
			mkd_count(MSG(id, view, "accessibilityChildren")) ==
				1 &&
			!MSG(BOOL, view, "drawsChrome") &&
			MSG(BOOL, view, "drawsBackground"),
		"Thick host background preserves measured menu/task/status "
		"allocation without duplicate clock");
	probe_px = pv_capture(view);
	check_that(thick.len > 0 && !pv_raw_eq(thick, transparent) &&
	                   pv_raw_eq(thick, probe_px),
	           "Thick integrated host draws stable panel pixels");
	pv_raw_free(&probe_px);
	MSG1(void, view, "setDrawsBackground:", BOOL, NO);
	MSG(void, view, "layoutSubtreeIfNeeded");
	probe_px = pv_capture(view);
	check_that(pv_raw_eq(transparent, probe_px),
	           "Disabling host background clears cached artwork exactly");
	pv_raw_free(&probe_px);
	pv_raw_free(&thick);
	pv_raw_free(&transparent);

	/* Bottom preview draws cleanly. */
	cfg = MID(CLS("NSMutableDictionary"), "dictionary");
	mkd_put(cfg, "location", STR("bottom"));
	mkd_put(cfg, "floating", mkd_boolean(0));
	MSG1(void, view, "setSurfaceConfiguration:", id, cfg);
	MSG1(void, view, "setDrawsBackground:", BOOL, YES);
	MSG(void, view, "layoutSubtreeIfNeeded");
	probe_px = pv_capture(view);
	check_that(probe_px.len > 0,
	           "Bottom preview draws panel pixels cleanly");
	pv_raw_free(&probe_px);
	MSG1(void, view, "setDrawsBackground:", BOOL, NO);

	/* Live start/stop snapshot delivery & weak-ref zero-retention proof.
	 */
	MSG1(void, view, "setMenuEnd:", CGFloat, 0.0);
	MSG1(void, view, "setStatusStart:", CGFloat, 0.0);
	MSG1(void, view, "setDrawsChrome:", BOOL, YES);
	MSG(void, view, "layoutSubtreeIfNeeded");
	MSG(void, view, "start");
	MSG(void, view, "start");
	check_that(mkd_count(MSG(id, ta, "taskButtons")) == 1,
	           "Repeated preview start keeps one visible task");

	one_arr = pv_make_item("file:///Applications/OtherFixture.app");
	mkd_assign(&gpu_fix_state(model)->fixture, arr_of(&one_arr, 1));
	nc = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	         "notificationCenter");
	MSG2(void, nc, "postNotificationName:object:", id,
	     NSWorkspaceDidLaunchApplicationNotification, id, nil);
	iw.view = view;
	iw.model = model;
	CHECK(test_pump_runloop_until(pv_items_equal, &iw, 2.0));
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(MSG1(BOOL, MSG(id, ta, "items"), "isEqual:", id,
	                gpu_fix_state(model)->fixture) &&
	                   mkd_count(MSG(id, ta, "taskButtons")) == 1,
	           "Running preview publishes exact application snapshot");

	MSG(void, view, "stop");
	MSG(void, view, "stop");
	stopped = MSG(id, MSG(id, ta, "items"), "copy");
	one_arr = pv_make_item("file:///Applications/StoppedFixture.app");
	mkd_assign(&gpu_fix_state(model)->fixture, arr_of(&one_arr, 1));
	MSG2(void, nc, "postNotificationName:object:", id,
	     NSWorkspaceDidLaunchApplicationNotification, id, nil);
	pv_drain_main();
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
	           "Stopped preview releases view and clock observers without "
	           "retention");
	if (held)
		CFRelease(held);
	objc_destroyWeak(&weak);
}

static int
xform_is_scale(id layer, double s, double ex, double ey)
{
	CATransform3D t = MSG(CATransform3D, layer, "transform");

	return fabs(t.m11 - s) < 1e-4 && fabs(t.m22 - s) < 1e-4 &&
	       fabs(t.m41 - ex) < 1e-3 && fabs(t.m42 - ey) < 1e-3;
}

struct gpu_ctx {
	int argc;
	char **argv;
	int rc;
};

static void
test_fade_sources(void)
{
	id window = MSG4(
		id, MID(CLS("NSWindow"), "alloc"),
		"initWithContentRect:styleMask:backing:defer:", CGRect,
		CGRectMake(-1000, -1000, 32, 32), unsigned long,
		STYLE_BORDERLESS, unsigned long, BACKING_BUFFERED, BOOL, NO);
	long number = MSG(long, window, "windowNumber");
	id sources = mkd_fade_sources_create(), groups = mkd_dict();
	id owner = mkd_integer(getpid()), other = mkd_integer(getpid() + 1);
	id items = mkd_arr(), item = mkd_dict();
	char expected[64];

	MV1(window, "setReleasedWhenClosed:", BOOL, NO);
	CHECK(number > 0 && sources);
	snprintf(expected, sizeof(expected), "%ld 27\n", number);
	mkd_put(item, "window", mkd_integer(number));
	mkd_put(item, "context", mkd_integer(1));
	mkd_add(items, item);
	mkd_add(items, item);
	mkd_set(groups, owner, items);
	check_that(
		mkd_fade_sources_update(sources, groups) &&
			mkd_eq_cstr(mkd_fade_sources_windows(sources, 27),
			         expected) &&
			mkd_eqs(mkd_fade_sources_windows(sources, 0), ""),
		"duplicate declarations publish one owned offscreen window");
	mkd_fade_sources_set_pending(sources, 0);
	CHECK(!mkd_fade_sources_update(sources, groups));
	mkd_set(groups, other, items);
	check_that(
		mkd_fade_sources_update(sources, groups) &&
			mkd_eqs(mkd_fade_sources_windows(sources, 27), ""),
		"conflicting owners withdraw the window");
	mkd_fade_sources_set_pending(sources, 0);
	mkd_del(groups, owner);
	CHECK(!mkd_fade_sources_update(sources, groups));
	mkd_del(groups, other);
	mkd_set(groups, owner, items);
	CHECK(mkd_fade_sources_update(sources, groups));
	mkd_fade_sources_set_pending(sources, 0);
	mkd_put(item, "raster", mkd_boolean(1));
	mkd_add(items, MC("NSNull", "null"));
	check_that(
		mkd_fade_sources_update(sources, groups) &&
			mkd_eqs(mkd_fade_sources_windows(sources, 27), ""),
		"raster and malformed entries cannot claim a fade window");
	MV(window, "close");
	CFRelease(window);
}

static void test_global_menu_coalescing_fsm(void);

static void
run_gpu_tests(void *arg)
{
	struct gpu_ctx *ctx = arg;
	id root, task_assets, model, applet, applet_win, btn, enter_ev;
	id badge_layer, menu_view, menu_win, t0, t1, titles, file_layer;
	id edit_layer, normal_menu_contents, preview, preview_win, clock_view;
	id fcfg, bg_sub, remote, remote_win, tcfg;
	id items_arr[2], titles_arr[2];
	Class task_btn_cls, task_app_cls, ax_cls, clock_cls, pv_cls, rv_cls;
	CGRect abounds, bbounds, bframe, icon_rect, bframe_l, cbounds;
	size_t applet_alpha = 0, aw, ah, bw, bh, btn_alpha = 0, app_alpha2 = 0;
	size_t x_mid, y_top, y_bot, hover_alpha = 0, badge_w, badge_h;
	size_t badge_alpha = 0, menu_alpha = 0, menu_open_alpha = 0;
	size_t clock_w, clock_h, clock_alpha = 0, attached_alpha = 0;
	size_t floating_alpha = 0, remote_alpha = 0;
	unsigned char *applet_px, *normal_px, *applet_px2, *hover_px;
	unsigned char *badge_px, *menu_px, *menu_open_px, *clock_px;
	unsigned char *attached_px, *floating_px, *remote_px;
	unsigned char top_px[4] = { 0 }, bot_px[4] = { 0 };
	unsigned char app_top_px[4] = { 0 }, app_bot_px[4] = { 0 };
	unsigned char hover_top_px[4] = { 0 };
	IOSurfaceRef surf;

	if (ctx->argc != 2) {
		ctx->rc = 2;
		return;
	}
	test_app_init(0);
	test_fade_sources();

	root = STR(ctx->argv[1]);
	task_assets = MSG1(id, root, "stringByAppendingPathComponent:", id,
	                   STR("build/assets/tasks"));
	task_app_cls = mkd_icon_task_manager_class();
	task_btn_cls = mkd_icon_task_button_class();
	ax_cls = mkd_global_menu_widget_class();
	pv_cls = mkd_panel_preview_class();
	clock_cls = mkd_panel_clock_view_class();
	rv_cls = mkd_tray_item_view_class();

	check_section("GPU layer contracts (no -drawRect: overrides)");
	check_that(task_btn_cls != Nil && !has_own_draw_rect(task_btn_cls),
	           "MKDIconTaskButton has no -drawRect: override");
	check_that(!has_own_draw_rect(task_app_cls),
	           "MKDIconTaskManager has no -drawRect: override");
	check_that(!has_own_draw_rect(ax_cls),
	           "MKDGlobalMenuWidget has no -drawRect: override");
	check_that(clock_cls != Nil && !has_own_draw_rect(clock_cls),
	           "MKDPanelClockView has no -drawRect: override");
	check_that(!has_own_draw_rect(pv_cls),
	           "MKDPanelPreview has no -drawRect: override");
	check_that(!has_own_draw_rect(rv_cls),
	           "MKDTrayItemView has no -drawRect: override");

	check_section("MKDIconTaskButton and MKDIconTaskManager GPU layers");
	model = MID(MID((id)ensure_gpu_fixture(), "alloc"), "init");
	items_arr[0] = task_item("file:///System/Library/CoreServices/"
	                         "Finder.app",
	                         YES, NO, NULL, "com.apple.finder");
	items_arr[1] = task_item("file:///Applications/AppOne.app", YES, YES,
	                         "3", NULL);
	mkd_assign(&gpu_fix_state(model)->fixture, arr_of(items_arr, 2));
	MV(model, "refresh");

	applet = MSG2(id, MID((id)task_app_cls, "alloc"),
	              "initWithAssets:model:", id, task_assets, id, model);
	MV1(applet, "setRenderingScale:", CGFloat, 2.0);
	MV1(applet, "setFrame:", CGRect, CGRectMake(0, 0, 240, 48));
	MV1(applet, "setItems:", id, MID(model, "items"));
	applet_win = offscreen_window(applet);
	flush_view(applet);

	check_that(MSG(BOOL, applet, "wantsLayer") &&
	                   MSG(BOOL, applet, "wantsUpdateLayer"),
	           "MKDIconTaskManager opts into layer-backed updateLayer");
	check_that(mkd_count(MID(applet, "taskButtons")) == 2,
	           "MKDIconTaskManager creates task button subviews");

	btn = mkd_at(MID(applet, "taskButtons"), 1);
	check_that(MSG(BOOL, btn, "wantsLayer") &&
	                   MSG(BOOL, btn, "wantsUpdateLayer"),
	           "MKDIconTaskButton opts into layer-backed updateLayer");
	check_that(mkd_count(MID(MID(btn, "layer"), "sublayers")) >= 3,
	           "MKDIconTaskButton builds frame, icon, and badge "
	           "sublayers");

	abounds = MSG(CGRect, applet, "bounds");
	aw = (size_t)lround(CGRectGetWidth(abounds) * 2);
	ah = (size_t)lround(CGRectGetHeight(abounds) * 2);
	applet_px = render_layer_pixels(MID(applet, "layer"), aw, ah, 2.0,
	                                &applet_alpha);
	check_that(applet_px != NULL && applet_alpha > 0,
	           "MKDIconTaskManager CALayer tree renders non-empty pixels "
	           "via renderInContext:");
	free(applet_px);

	MV2(btn, "setValue:forKey:", id, split_red_blue_icon(), id,
	    STR("iconImage"));
	MV2(btn, "setValue:forKey:", id, nil, id, STR("badgeText"));
	flush_view(applet);

	icon_rect =
		MSG(CGRect, MSG1(id, btn, "valueForKey:", id, STR("iconRect")),
		    "rectValue");
	bbounds = MSG(CGRect, btn, "bounds");
	bframe = MSG(CGRect, btn, "frame");
	bw = (size_t)lround(CGRectGetWidth(bbounds) * 2);
	bh = (size_t)lround(CGRectGetHeight(bbounds) * 2);
	normal_px = render_layer_pixels(MID(btn, "layer"), bw, bh, 2.0,
	                                &btn_alpha);
	applet_px2 = render_layer_pixels(MID(applet, "layer"), aw, ah, 2.0,
	                                 &app_alpha2);
	x_mid = (size_t)lround(CGRectGetMidX(icon_rect) * 2);
	y_top = (size_t)lround((CGRectGetMinY(icon_rect) +
	                        CGRectGetHeight(icon_rect) * 0.25) *
	                       2);
	y_bot = (size_t)lround((CGRectGetMinY(icon_rect) +
	                        CGRectGetHeight(icon_rect) * 0.75) *
	                       2);
	if (normal_px && x_mid < bw && y_top < bh && y_bot < bh) {
		pixel_at(normal_px, bw * 4, x_mid, y_top, top_px);
		pixel_at(normal_px, bw * 4, x_mid, y_bot, bot_px);
	}
	if (applet_px2) {
		size_t ax_mid = (size_t)lround(
			(CGRectGetMinX(bframe) + CGRectGetMidX(icon_rect)) *
			2);
		size_t ay_top = (size_t)lround(
			(CGRectGetHeight(abounds) - CGRectGetMaxY(bframe) +
			 CGRectGetMinY(icon_rect) +
			 CGRectGetHeight(icon_rect) * 0.25) *
			2);
		size_t ay_bot = (size_t)lround(
			(CGRectGetHeight(abounds) - CGRectGetMaxY(bframe) +
			 CGRectGetMinY(icon_rect) +
			 CGRectGetHeight(icon_rect) * 0.75) *
			2);

		if (ax_mid < aw && ay_top < ah && ay_bot < ah) {
			pixel_at(applet_px2, aw * 4, ax_mid, ay_top,
			         app_top_px);
			pixel_at(applet_px2, aw * 4, ax_mid, ay_bot,
			         app_bot_px);
		}
		free(applet_px2);
	}
	check_that(btn_alpha > 0 && top_px[0] > top_px[2] + 60 &&
	                   bot_px[2] > bot_px[0] + 60 &&
	                   app_top_px[0] > app_top_px[2] + 60 &&
	                   app_bot_px[2] > app_bot_px[0] + 60,
	           "MKDIconTaskButton icon layer renders right-side-up (red "
	           "top, blue bottom)");

	enter_ev = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
	                    double, long, id, long, long,
	                    void *))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName("enterExitEventWithType:location:"
		                 "modifierFlags:timestamp:windowNumber:"
		                 "context:eventNumber:trackingNumber:"
		                 "userData:"),
		EVENT_MOUSE_ENTERED, CGPointZero, 0, 0.0,
		MSG(long, applet_win, "windowNumber"), nil, 1, 0, NULL);
	MV1(btn, "mouseEntered:", id, enter_ev);
	flush_view(applet);
	hover_px = render_layer_pixels(MID(btn, "layer"), bw, bh, 2.0,
	                               &hover_alpha);
	if (hover_px && x_mid < bw && y_top < bh)
		pixel_at(hover_px, bw * 4, x_mid, y_top, hover_top_px);
	check_that(hover_alpha > 0 && normal_px != NULL && hover_px != NULL &&
	                   hover_top_px[0] > top_px[0] &&
	                   memcmp(normal_px, hover_px, bw * bh * 4) != 0,
	           "MKDIconTaskButton hover swaps highlighted GPU layers "
	           "cleanly");
	free(normal_px);
	free(hover_px);

	MV2(btn, "setValue:forKey:", id, STR("7"), id, STR("badgeText"));
	flush_view(applet);
	{
		id subl = MID(MID(btn, "layer"), "sublayers");

		badge_layer = mkd_count(subl) >= 3 ? mkd_at(subl, 2) : nil;
	}
	bframe_l =
		badge_layer ? MSG(CGRect, badge_layer, "frame") : CGRectZero;
	badge_w = badge_layer ?
	                  (size_t)lround(fmax(1.0, CGRectGetWidth(bframe_l)) *
	                                 2) :
	                  1;
	badge_h = badge_layer ?
	                  (size_t)lround(fmax(1.0, CGRectGetHeight(bframe_l)) *
	                                 2) :
	                  1;
	badge_px = badge_layer ?
	                   render_layer_pixels(badge_layer, badge_w, badge_h,
	                                       2.0, &badge_alpha) :
	                   NULL;
	check_that(badge_layer != nil && !MSG(BOOL, badge_layer, "isHidden") &&
	                   MID(badge_layer, "contents") != nil &&
	                   badge_px != NULL && badge_alpha > 0,
	           "MKDIconTaskButton badge layer becomes visible with GPU "
	           "texture contents");
	free(badge_px);
	MV(applet_win, "close");
	CFRelease(applet_win);
	CFRelease(applet);

	check_section("Exact-size task icon GPU layers");
	{
		static const CGFloat hs[] = { 24, 48, 80 };
		static const CGFloat sizes[] = { 16, 32, 75 };
		static const CGFloat native[] = { 20, 40, 80 };
		static const CGFloat scs[2] = { 1.0, 2.0 };
		id ex_items[3], ex_model, ex_app, ex_win, fdir;
		size_t hi, si, bi;
		int saw_over_128 = 0, all_exact = 1, hover_exact = 1;
		int dock_same = 1, lanczos = 1;
		int optical = 1;

		fdir = MSG1(id, root, "stringByAppendingPathComponent:", id,
		            STR("build/assets/icons/places/start-here-kde"));
		ex_model = MID(MID((id)ensure_gpu_fixture(), "alloc"), "init");
		ex_items[0] = task_item("file:///System/Library/CoreServices/"
		                        "Finder.app",
		                        YES, NO, NULL, "com.apple.finder");
		ex_items[1] = task_item("file:///System/Applications/"
		                        "TextEdit.app",
		                        YES, YES, NULL, "com.apple.TextEdit");
		ex_items[2] =
			task_item("https://example.org/", NO, NO, NULL, NULL);
		mkd_assign(&gpu_fix_state(ex_model)->fixture,
		            arr_of(ex_items, 3));
		MV(ex_model, "refresh");

		ex_app = MSG2(id, MID((id)task_app_cls, "alloc"),
		              "initWithAssets:model:", id, task_assets, id,
		              ex_model);
		MV1(ex_app, "setFinderIconDirectory:", id, fdir);
		MV1(ex_app, "setFrame:", CGRect, CGRectMake(0, 0, 480, 24));
		MV1(ex_app, "setItems:", id, MID(ex_model, "items"));
		ex_win = offscreen_window(ex_app);

		for (si = 0; si < 2; si++) {
			CGFloat sc = scs[si];

			MV1(ex_app, "setRenderingScale:", CGFloat, sc);
			for (hi = 0; hi < TEST_LEN(hs); hi++) {
				id btns;

				MV1(ex_win, "setContentSize:", CGSize,
				    CGSizeMake(480, hs[hi]));
				MV1(ex_app, "setFrame:", CGRect,
				    CGRectMake(0, 0, 480, hs[hi]));
				flush_view(ex_app);
				btns = MID(ex_app, "taskButtons");
				if (mkd_count(btns) != 3) {
					all_exact = 0;
					continue;
				}
				for (bi = 0; bi < 3; bi++) {
					id b = mkd_at(btns, bi);
					CGRect ir = MSG(
						CGRect,
						MSG1(id, b, "valueForKey:", id,
						     STR("iconRect")),
						"rectValue");
					id subl = MID(MID(b, "layer"),
					              "sublayers");
					id il = mkd_count(subl) >= 2 ?
					                mkd_at(subl, 1) :
					                nil;
					id contents =
						il ? MID(il, "contents") : nil;
					CGImageRef cg = as_cgimage(contents);
					size_t exp_w = (size_t)lround(
						ir.size.width * sc);
					size_t exp_h = (size_t)lround(
						ir.size.height * sc);
					size_t alpha = 0;
					unsigned char *px;

					if (!cg ||
					    CGImageGetWidth(cg) != exp_w ||
					    CGImageGetHeight(cg) != exp_h)
						all_exact = 0;
					if (hs[hi] == 80.0 && sc == 2.0 &&
					    cg && CGImageGetWidth(cg) > 128)
						saw_over_128++;
					px = il ? render_layer_pixels(
							  il, exp_w, exp_h, sc,
							  &alpha) :
					          NULL;
					if (!px || alpha == 0)
						all_exact = 0;
					if (px && hs[hi] == 48 && bi < 2) {
						size_t j, top = exp_h,
							  bottom = 0;
						for (j = 0; j < exp_w * exp_h;
						     j++) {
							if (px[4 * j + 3] <
							    128)
								continue;
							top = fmin(top,
							           j / exp_w);
							bottom = fmax(
								bottom,
								j / exp_w);
						}
						if (bi == 0) {
							double d =
								(double)bottom;
							double s =
								(d + 1 - top) /
								sc;
							optical &=
								fabs(s - 32) <=
								1;
						} else {
							double d =
								(double)bottom;
							double s =
								(d + 1 - top) /
								sc;
							optical &= (s >= 29 &&
							            s <= 33);
						}
					}
					free(px);
					if (!il ||
					    !mkd_eq(MID(il, "minification"
					                     "Filter"),
					             STR("lanczos")))
						lanczos = 0;
					if (ir.size.width !=
					            (bi ? native[hi] :
					                  sizes[hi]) ||
					    ir.size.height != ir.size.width)
						all_exact = 0;
					if (bi == 1)
						dock_same &= same_as_dock(
							cg, ir.size.width, sc);
				}
				if (sc == 2.0 &&
				    (hs[hi] == 24.0 || hs[hi] == 80.0)) {
					id b = mkd_at(btns, 1);
					CGRect ir = MSG(
						CGRect,
						MSG1(id, b, "valueForKey:", id,
						     STR("iconRect")),
						"rectValue");
					size_t exp_w = (size_t)lround(
						ir.size.width * sc);
					size_t exp_h = (size_t)lround(
						ir.size.height * sc);
					id ev = ((id (*)(
						id, SEL, unsigned long,
						CGPoint, unsigned long, double,
						long, id, long, long,
						void *))objc_msgSend)(
						CLS("NSEvent"),
						sel_registerName(
							"enterExitEventWithTyp"
							"e:location:modifierFl"
							"ags:timestamp:windowN"
							"umber:context:eventNu"
							"mber:trackingNumber:u"
							"serData:"),
						EVENT_MOUSE_ENTERED,
						CGPointZero, 0, 0.0,
						MSG(long, ex_win,
						    "windowNumber"),
						nil, 2, 0, NULL);
					id il, contents;
					CGImageRef cg;

					MV1(b, "mouseEntered:", id, ev);
					flush_view(ex_app);
					il = mkd_at(MID(MID(b, "layer"),
					                "sublayers"),
					            1);
					contents = MID(il, "contents");
					cg = as_cgimage(contents);
					check_that(
						same_as_highlighted_dock(
							cg, ir.size.width, sc),
						"Hover matches the "
						"highlighted Dock raster byte "
						"for byte");
					if (!cg ||
					    CGImageGetWidth(cg) != exp_w ||
					    CGImageGetHeight(cg) != exp_h)
						hover_exact = 0;
					MV1(b, "mouseExited:", id, ev);
				}
			}
		}
		check_that(all_exact,
		           "Finder dir, app bundle, and webloc task icons "
		           "decode at exact iconRect * scale pixels across "
		           "24/48/80 pt and 1x/2x");
		check_that(saw_over_128 == 3,
		           "Large 80 pt @ 2x task icons exceed 128 px with no "
		           "hardcoded 128 px cap");
		check_that(hover_exact,
		           "Hovered task icons render at exact iconRect * "
		           "scale pixels across heights");
		check_that(optical, "Native and Oxygen artwork fill the 32 pt "
		                    "KDE icon slot at 48 pt");
		check_that(dock_same,
		           "App task icon pixels equal the Dock's ISIcon "
		           "render at iconRect size and scale (no crop, no "
		           "rescale) across 24/48/80 pt and 1x/2x");
		check_that(lanczos,
		           "Task icon layers use Lanczos minification like "
		           "DOCKTileLayer");
		{
			id fb = mkd_at(MID(ex_app, "taskButtons"), 0);
			id fl = mkd_at(MID(MID(fb, "layer"), "sublayers"), 1);
			CGRect fir = MSG(CGRect,
			                 MSG1(id, fb, "valueForKey:", id,
			                      STR("iconRect")),
			                 "rectValue");
			CGRect fb_b = MSG(CGRect, fb, "bounds");
			size_t fw = (size_t)lround(fir.size.width * 2.0);
			size_t fh = (size_t)lround(fir.size.height * 2.0);
			size_t fbw = (size_t)lround(fb_b.size.width * 2.0);
			size_t fbh = (size_t)lround(fb_b.size.height * 2.0);
			size_t fx = (size_t)lround(CGRectGetMidX(fir) * 2.0);
			size_t fy_t =
				(size_t)lround((CGRectGetMinY(fir) +
				                CGRectGetHeight(fir) * 0.25) *
				               2.0);
			size_t fy_b =
				(size_t)lround((CGRectGetMinY(fir) +
				                CGRectGetHeight(fir) * 0.75) *
				               2.0);
			size_t a_dir = 0, a_app = 0, a_ovr = 0;
			unsigned char *p_dir, *p_app, *p_ovr;
			unsigned char ot[4] = { 0 }, ob[4] = { 0 };
			CGImageRef cg_ovr;

			p_dir = render_layer_pixels(MID(fb, "layer"), fbw, fbh,
			                            2.0, &a_dir);
			MV1(ex_app, "setFinderIconDirectory:", id, nil);
			flush_view(ex_app);
			p_app = render_layer_pixels(MID(fb, "layer"), fbw, fbh,
			                            2.0, &a_app);
			MV1(ex_app, "setFinderIcon:", id,
			    split_red_blue_icon());
			flush_view(ex_app);
			cg_ovr = as_cgimage(MID(fl, "contents"));
			p_ovr = render_layer_pixels(MID(fb, "layer"), fbw, fbh,
			                            2.0, &a_ovr);
			if (p_ovr && fx < fbw && fy_t < fbh && fy_b < fbh) {
				pixel_at(p_ovr, fbw * 4, fx, fy_t, ot);
				pixel_at(p_ovr, fbw * 4, fx, fy_b, ob);
			}
			check_that(
				p_dir && p_app && a_dir > 0 && a_app > 0 &&
					memcmp(p_dir, p_app, fbw * fbh * 4) !=
						0,
				"setFinderIconDirectory: renders "
				"places/start-here-kde instead of Finder.app");
			check_that(cg_ovr && CGImageGetWidth(cg_ovr) == fw &&
			                   CGImageGetHeight(cg_ovr) == fh &&
			                   p_ovr && a_ovr > 0 &&
			                   ot[0] > ot[2] + 60 &&
			                   ob[2] > ob[0] + 60,
			           "setFinderIcon: remains supported at exact "
			           "pixel square size");
			free(p_dir);
			free(p_app);
			free(p_ovr);
		}
		MV(ex_win, "close");
		CFRelease(ex_win);
		CFRelease(ex_app);
		CFRelease(ex_model);
	}

	check_section("MKDGlobalMenuWidget GPU layers");
	menu_view = MSG1(id, MID((id)ax_cls, "alloc"),
	                 "initWithFrame:", CGRect, CGRectMake(0, 0, 300, 32));
	MV1(menu_view, "setForeground:", id,
	    MSG4(id, CLS("NSColor"), "colorWithSRGBRed:green:blue:alpha:",
	         CGFloat, 1.0, CGFloat, 1.0, CGFloat, 1.0, CGFloat, 1.0));
	MV1(menu_view, "setHighlightedText:", id,
	    MSG4(id, CLS("NSColor"), "colorWithSRGBRed:green:blue:alpha:",
	         CGFloat, 0.1, CGFloat, 0.5, CGFloat, 1.0, CGFloat, 1.0));
	menu_win = offscreen_window(menu_view);
	t0 = MID(CLS("NSMutableDictionary"), "dictionary");
	mkd_put(t0, "x", mkd_integer(0));
	mkd_put(t0, "width", mkd_integer(60));
	mkd_put(t0, "title", STR("File"));
	mkd_put(t0, "bold", mkd_boolean(1));
	mkd_put(t0, "enabled", mkd_boolean(1));
	t1 = MID(CLS("NSMutableDictionary"), "dictionary");
	mkd_put(t1, "x", mkd_integer(60));
	mkd_put(t1, "width", mkd_integer(60));
	mkd_put(t1, "title", STR("File"));
	mkd_put(t1, "enabled", mkd_boolean(0));
	titles_arr[0] = t0;
	titles_arr[1] = t1;
	titles = arr_of(titles_arr, 2);
	MSG5(void, menu_view, "showOwnerTitles:port:window:open:offset:", id,
	     titles, id, STR("test.port"), long, 1, long, -1, CGFloat, 0.0);
	check_that(mkd_count(MID(MID(menu_view, "layer"), "sublayers")) == 2,
	           "MKDGlobalMenuWidget populates menu CALayers "
	           "synchronously");
	flush_view(menu_view);

	check_that(MSG(BOOL, menu_view, "wantsLayer") &&
	                   MSG(BOOL, menu_view, "wantsUpdateLayer"),
	           "MKDGlobalMenuWidget opts into layer-backed updateLayer");
	{
		id subl = MID(MID(menu_view, "layer"), "sublayers");

		file_layer = mkd_count(subl) >= 1 ? mkd_at(subl, 0) : nil;
		edit_layer = mkd_count(subl) >= 2 ? mkd_at(subl, 1) : nil;
	}
	normal_menu_contents = file_layer ? MID(file_layer, "contents") : nil;
	check_that(normal_menu_contents && edit_layer &&
	                   MID(edit_layer, "contents") == normal_menu_contents,
	           "application and sibling titles share the configured font");
	if (normal_menu_contents)
		CFRetain(normal_menu_contents);
	check_that(file_layer && edit_layer &&
	                   MSG(float, file_layer, "opacity") == 1.0f &&
	                   fabsf(MSG(float, edit_layer, "opacity") - 0.45f) <
	                           0.01f &&
	                   normal_menu_contents != nil,
	           "MKDGlobalMenuWidget sets disabled item opacity and builds "
	           "normal glyph layer");

	menu_px = render_layer_pixels(MID(menu_view, "layer"), 600, 64, 2.0,
	                              &menu_alpha);
	check_that(menu_px != NULL && menu_alpha > 0,
	           "MKDGlobalMenuWidget CALayer renders non-empty text "
	           "pixels");

	MSG5(void, menu_view, "showOwnerTitles:port:window:open:offset:", id,
	     titles, id, STR("test.port"), long, 1, long, 0, CGFloat, 0.0);
	flush_view(menu_view);
	menu_open_px = render_layer_pixels(MID(menu_view, "layer"), 600, 64,
	                                   2.0, &menu_open_alpha);
	check_that(MID(file_layer, "contents") != nil &&
	                   MID(file_layer, "contents") !=
	                           normal_menu_contents &&
	                   menu_open_px != NULL && menu_px != NULL &&
	                   memcmp(menu_px, menu_open_px, 600 * 64 * 4) != 0,
	           "MKDGlobalMenuWidget swaps highlighted glyph texture when "
	           "menu item opens");
	if (normal_menu_contents)
		CFRelease(normal_menu_contents);
	free(menu_px);
	free(menu_open_px);
	{
		Method mb_font = class_getClassMethod(
			objc_getClass("NSFont"),
			sel_registerName("menuBarFontOfSize:"));
		IMP orig_font =
			mb_font ? method_getImplementation(mb_font) : NULL;
		id custom_font = MSG1(id, CLS("NSFont"),
		                      "boldSystemFontOfSize:", CGFloat, 13.0);
		size_t null_font_alpha = 0, custom_font_alpha = 0;
		unsigned char *null_font_px = NULL, *custom_font_px = NULL;

		if (mb_font && orig_font) {
			method_setImplementation(mb_font,
			                         (IMP)null_menu_bar_font);
			MV1(menu_view, "setFont:", id, custom_font);
			MV1(menu_view, "setFont:", id, nil);
			flush_view(menu_view);
			null_font_px = render_layer_pixels(
				MID(menu_view, "layer"), 600, 64, 2.0,
				&null_font_alpha);
			MV1(menu_view, "setFont:", id, custom_font);
			flush_view(menu_view);
			custom_font_px = render_layer_pixels(
				MID(menu_view, "layer"), 600, 64, 2.0,
				&custom_font_alpha);
			MV1(menu_view, "setFont:", id, nil);
			flush_view(menu_view);
			method_setImplementation(mb_font, orig_font);
		}
		check_that(mb_font != NULL && custom_font != nil &&
		                   null_font_px != NULL &&
		                   null_font_alpha > 0 &&
		                   custom_font_px != NULL &&
		                   custom_font_alpha > 0,
		           "MKDGlobalMenuWidget renders cleanly across NULL "
		           "and non-NULL fonts in the title LRU cache");
		free(null_font_px);
		free(custom_font_px);
	}
	MV(menu_win, "close");
	CFRelease(menu_win);
	CFRelease(menu_view);

	check_section("MKDPanelPreview and MKDPanelClockView GPU layers");
	preview = MSG2(id, MID((id)pv_cls, "alloc"), "initWithRoot:model:", id,
	               root, id, model);
	MV1(preview, "setRenderingScale:", CGFloat, 2.0);
	MV1(preview, "setFrame:", CGRect, CGRectMake(0, 0, 800, 48));
	preview_win = offscreen_window(preview);
	flush_view(preview);

	clock_view = find_subview_of_class(preview, clock_cls);
	check_that(clock_view != nil && MSG(BOOL, clock_view, "wantsLayer") &&
	                   MSG(BOOL, clock_view, "wantsUpdateLayer"),
	           "MKDPanelClockView exists and opts into layer-backed "
	           "updateLayer");
	check_that(MID(MID(clock_view, "layer"), "contents") != nil,
	           "MKDPanelClockView populates CALayer contents");
	cbounds = MSG(CGRect, clock_view, "bounds");
	clock_w = (size_t)lround(fmax(1.0, CGRectGetWidth(cbounds)) * 2);
	clock_h = (size_t)lround(fmax(1.0, CGRectGetHeight(cbounds)) * 2);
	clock_px = render_layer_pixels(MID(clock_view, "layer"), clock_w,
	                               clock_h, 2.0, &clock_alpha);
	check_that(clock_px != NULL && clock_alpha > 0,
	           "MKDPanelClockView CALayer renders non-empty clock "
	           "pixels");
	free(clock_px);

	check_that(MSG(BOOL, preview, "wantsLayer") &&
	                   MSG(BOOL, preview, "wantsUpdateLayer") &&
	                   MID(MID(preview, "layer"), "contents") != nil,
	           "Attached MKDPanelPreview populates root layer "
	           "background texture");
	attached_px = render_layer_pixels(MID(preview, "layer"), 1600, 96, 2.0,
	                                  &attached_alpha);
	check_that(attached_px != NULL && attached_alpha > 0,
	           "Attached MKDPanelPreview CALayer renders non-empty "
	           "pixels");
	free(attached_px);

	fcfg = MID(CLS("NSMutableDictionary"), "dictionary");
	mkd_put(fcfg, "floating", mkd_boolean(1));
	mkd_put(fcfg, "floatingness", mkd_number(1.0));
	MV1(preview, "setSurfaceConfiguration:", id, fcfg);
	flush_view(preview);
	bg_sub = MID(MID(MID(preview, "layer"), "sublayers"), "firstObject");
	floating_px = render_layer_pixels(MID(preview, "layer"), 1600, 96, 2.0,
	                                  &floating_alpha);
	check_that(MID(MID(preview, "layer"), "contents") == nil &&
	                   bg_sub != nil && !MSG(BOOL, bg_sub, "isHidden") &&
	                   MID(bg_sub, "contents") != nil &&
	                   floating_px != NULL && floating_alpha > 0,
	           "Floating MKDPanelPreview uses inset background sublayer "
	           "with GPU texture");
	free(floating_px);

	MV1(preview, "setDrawsBackground:", BOOL, NO);
	flush_view(preview);
	check_that(MID(MID(preview, "layer"), "contents") == nil &&
	                   (bg_sub == nil || MSG(BOOL, bg_sub, "isHidden")) &&
	                   MID(MID(clock_view, "layer"), "contents") != nil,
	           "MKDPanelPreview clears background layer when "
	           "drawsBackground=NO while keeping clock");
	MV(preview_win, "close");
	CFRelease(preview_win);
	CFRelease(preview);
	CFRelease(model);

	check_section("MKDTrayItemView GPU layers");
	surf = mkd_status_pixels_create(44, 48);
	check_that(surf != NULL, "IOSurface allocation succeeds");
	if (surf) {
		IOSurfaceLock(surf, 0, NULL);
		memset(IOSurfaceGetBaseAddress(surf), 0xff,
		       IOSurfaceGetHeight(surf) *
		               IOSurfaceGetBytesPerRow(surf));
		IOSurfaceUnlock(surf, 0, NULL);
	}
	remote = MSG1(id, MID((id)rv_cls, "alloc"), "initWithFrame:", CGRect,
	              CGRectMake(0, 0, 22, 24));
	tcfg = MID(CLS("NSMutableDictionary"), "dictionary");
	mkd_put(tcfg, "raster", mkd_boolean(1));
	mkd_put(tcfg, "scale", mkd_integer(2));
	mkd_put(tcfg, "pid", mkd_integer(1));
	mkd_put(tcfg, "window", mkd_integer(1));
	MV2(remote, "configureTrayItem:pixels:", id, tcfg, id, (id)surf);
	if (surf)
		CFRelease(surf);
	remote_win = offscreen_window(remote);
	flush_view(remote);
	remote_px = render_layer_pixels(MID(remote, "layer"), 44, 48, 2.0,
	                                &remote_alpha);
	check_that(MSG(BOOL, remote, "wantsLayer") &&
	                   MSG(BOOL, remote, "wantsUpdateLayer") &&
	                   MSG(CGFloat, MID(remote, "layer"),
	                       "contentsScale") == 2.0 &&
	                   MSG(BOOL, MID(remote, "layer"), "masksToBounds") &&
	                   MID(MID(remote, "layer"), "contents") != nil &&
	                   remote_px != NULL && remote_alpha > 0,
	           "MKDTrayItemView renders IOSurface contents cleanly "
	           "at 2x scale with clipping through CALayer");
	free(remote_px);
	MV(remote_win, "close");
	CFRelease(remote_win);
	CFRelease(remote);

	check_section("System Tray CurrentItemHighLight GPU layers");
	{
		id tab_assets =
			MSG1(id, root, "stringByAppendingPathComponent:", id,
			     STR("build/assets/tabbar"));
		id hl_host = MC("CALayer", "layer"), hl_layer;
		struct mkd_tray_highlight *hl;
		unsigned char *top_px_hl, *bot_px_hl;
		size_t hl_top_alpha = 0, hl_bot_alpha = 0;
		size_t t_top = 0, t_bot = 0, b_top = 0, b_bot = 0, r, c;
		CGPoint pos;
		CGRect bnd;

		MV1(hl_host, "setBounds:", CGRect, CGRectMake(0, 0, 120, 48));
		MV1(hl_host, "setPosition:", CGPoint, CGPointMake(60, 24));
		hl = mkd_tray_highlight_new(hl_host);
		hl_layer = mkd_tray_highlight_layer(hl);
		check_that(hl != NULL && hl_layer != nil &&
		                   MSG(CGFloat, hl_layer, "zPosition") == -1.0,
		           "CurrentItemHighLight inserts layer at "
		           "zPosition -1");

		mkd_tray_highlight_set_theme(hl, mkd_fsrep(tab_assets), 1,
		                             2.0);
		mkd_tray_highlight_update(hl, CGRectMake(10, 0, 30, 48), 1, 0);
		top_px_hl = render_layer_pixels(hl_layer, 60, 96, 2.0,
		                                &hl_top_alpha);
		if (top_px_hl) {
			for (r = 0; r < 4; r++)
				for (c = 0; c < 60; c++) {
					t_top += top_px_hl[(r * 60 + c) * 4 +
					                   3];
					t_bot += top_px_hl[((95 - r) * 60 +
					                    c) * 4 +
					                   3];
				}
		}
		check_that(!strcmp(mkd_tray_highlight_prefix(hl),
		                   "north-active-tab") &&
		                   MSG(float, hl_layer, "opacity") == 1.0f &&
		                   hl_top_alpha > 0 && t_bot > t_top,
		           "Top panel tray highlight renders north-active-tab "
		           "with accent on bottom edge");
		free(top_px_hl);

		mkd_tray_highlight_update(hl, CGRectMake(50, 0, 30, 48), 1, 1);
		pos = MSG(CGPoint, hl_layer, "position");
		bnd = MRECT(hl_layer, "bounds");
		check_that(fabs(pos.x - 65.0) < 1e-4 &&
		                   fabs(bnd.size.width - 30.0) < 1e-4 &&
		                   MSG(float, hl_layer, "opacity") == 1.0f,
		           "System Tray highlight slides to newly activated "
		           "item");

		mkd_tray_highlight_update(hl, CGRectZero, 0, 1);
		check_that(MSG(float, hl_layer, "opacity") == 0.0f,
		           "System Tray highlight fades opacity to 0 on "
		           "dismiss");

		mkd_tray_highlight_set_theme(hl, mkd_fsrep(tab_assets), 0,
		                             2.0);
		mkd_tray_highlight_update(hl, CGRectMake(10, 0, 30, 48), 1, 0);
		bot_px_hl = render_layer_pixels(hl_layer, 60, 96, 2.0,
		                                &hl_bot_alpha);
		if (bot_px_hl) {
			for (r = 0; r < 4; r++)
				for (c = 0; c < 60; c++) {
					b_top += bot_px_hl[(r * 60 + c) * 4 +
					                   3];
					b_bot += bot_px_hl[((95 - r) * 60 +
					                    c) * 4 +
					                   3];
				}
		}
		check_that(!strcmp(mkd_tray_highlight_prefix(hl),
		                   "south-active-tab") &&
		                   hl_bot_alpha > 0 && b_top > b_bot,
		           "Bottom panel tray highlight renders south-active-"
		           "tab vertically flipped");
		free(bot_px_hl);
		mkd_tray_highlight_free(hl);
	}

	check_section("MKDTrayItemView press_state FSM (0ms deterministic)");
	{
		typedef id (*mouse_ev_fn)(id, SEL, unsigned long, CGPoint,
		                          unsigned long, double, long, id,
		                          long, long, float);
		typedef id (*enter_ev_fn)(id, SEL, unsigned long, CGPoint,
		                          unsigned long, double, long, id,
		                          long, long, void *);
		id rv2 = MSG1(id, MID((id)rv_cls, "alloc"),
		              "initWithFrame:", CGRect,
		              CGRectMake(0, 0, 30, 48));
		id rv2_win, rv2_layer, down_ev, out_ev, up_ev, exit_ev;
		SEL ms = MKD_SEL("mouseEventWithType:location:modifierFlags:"
		                 "timestamp:windowNumber:context:eventNumber:"
		                 "clickCount:pressure:");
		SEL es = MKD_SEL("enterExitEventWithType:location:"
		                 "modifierFlags:timestamp:windowNumber:"
		                 "context:eventNumber:trackingNumber:"
		                 "userData:");
		CGPoint ap;
		double exp_x, exp_y;
		int fsm_ok = 1;

		MV1(rv2, "setStatusCommand:", BOOL(^)(const char *, id),
		    ^BOOL(const char *cmd, id val) {
		      (void)cmd;
		      (void)val;
		      return YES;
		    });
		{
			id cfg2 =
				MID(CLS("NSMutableDictionary"), "dictionary");
			mkd_put(cfg2, "raster", mkd_boolean(1));
			mkd_put(cfg2, "scale", mkd_integer(2));
			mkd_put(cfg2, "pid", mkd_integer(1));
			mkd_put(cfg2, "window", mkd_integer(1));
			mkd_put(cfg2, "port", STR("test-port"));
			MV2(rv2, "configureTrayItem:pixels:", id, cfg2, id,
			    nil);
		}
		rv2_win = offscreen_window(rv2);
		flush_view(rv2);
		rv2_layer = MID(rv2, "layer");
		ap = MSG(CGPoint, rv2_layer, "anchorPoint");
		exp_x = (1.0 - 0.9) * (0.5 - ap.x) * 30.0;
		exp_y = (1.0 - 0.9) * (0.5 - ap.y) * 48.0;

		down_ev = ((mouse_ev_fn)objc_msgSend)(
			CLS("NSEvent"), ms, 1UL, CGPointMake(15.0, 24.0), 0UL,
			10.0, MSG(long, rv2_win, "windowNumber"), nil, 1L, 1L,
			1.0f);
		out_ev = ((mouse_ev_fn)objc_msgSend)(
			CLS("NSEvent"), ms, 1UL, CGPointMake(99.0, 99.0), 0UL,
			10.0, MSG(long, rv2_win, "windowNumber"), nil, 1L, 1L,
			1.0f);
		up_ev = ((mouse_ev_fn)objc_msgSend)(
			CLS("NSEvent"), ms, 2UL, CGPointMake(15.0, 24.0), 0UL,
			10.01, MSG(long, rv2_win, "windowNumber"), nil, 1L, 1L,
			0.0f);
		exit_ev = ((enter_ev_fn)objc_msgSend)(
			CLS("NSEvent"), es, EVENT_MOUSE_EXITED, CGPointZero,
			0UL, 10.02, MSG(long, rv2_win, "windowNumber"), nil,
			1L, 0L, NULL);

		/* Null / non-view step_press_timer guards. */
		mkd_tray_item_step_press_timer(nil, 0);
		mkd_tray_item_step_press_timer(rv2_win, 1);

		/* State 0 (idle): timer/up/exit/out-of-bounds stay 1.0. */
		mkd_tray_item_step_press_timer(rv2, 0);
		mkd_tray_item_step_press_timer(rv2, 1);
		MV1(rv2, "mouseUp:", id, up_ev);
		MV1(rv2, "mouseExited:", id, exit_ev);
		MV1(rv2, "mouseDown:", id, out_ev);
		fsm_ok &= xform_is_scale(rv2_layer, 1.0, 0.0, 0.0);

		/* 0 -> 1 (mouseDown) -> 0 via timer(held=0). */
		MV1(rv2, "mouseDown:", id, down_ev);
		fsm_ok &= xform_is_scale(rv2_layer, 0.9, exp_x, exp_y);
		mkd_tray_item_step_press_timer(rv2, 0);
		fsm_ok &= xform_is_scale(rv2_layer, 1.0, 0.0, 0.0);

		/* 0 -> 1 -> (early mouseUp: release_pending=1) -> 0 via
		 * timer(held=1) and timer(held=0). */
		MV1(rv2, "mouseDown:", id, down_ev);
		MV1(rv2, "mouseUp:", id, up_ev);
		fsm_ok &= xform_is_scale(rv2_layer, 0.9, exp_x, exp_y);
		mkd_tray_item_step_press_timer(rv2, 1);
		fsm_ok &= xform_is_scale(rv2_layer, 1.0, 0.0, 0.0);

		MV1(rv2, "mouseDown:", id, down_ev);
		MV1(rv2, "mouseUp:", id, up_ev);
		fsm_ok &= xform_is_scale(rv2_layer, 0.9, exp_x, exp_y);
		mkd_tray_item_step_press_timer(rv2, 0);
		fsm_ok &= xform_is_scale(rv2_layer, 1.0, 0.0, 0.0);

		/* 0 -> 1 -> (early mouseExited: release_pending=1) -> 0 via
		 * timer(held=1). */
		MV1(rv2, "mouseDown:", id, down_ev);
		MV1(rv2, "mouseExited:", id, exit_ev);
		fsm_ok &= xform_is_scale(rv2_layer, 0.9, exp_x, exp_y);
		mkd_tray_item_step_press_timer(rv2, 1);
		fsm_ok &= xform_is_scale(rv2_layer, 1.0, 0.0, 0.0);

		/* 0 -> 1 -> 2 via timer(held=1): extra timers are no-ops,
		 * mouseUp grows back immediately to 1.0. */
		MV1(rv2, "mouseDown:", id, down_ev);
		mkd_tray_item_step_press_timer(rv2, 1);
		fsm_ok &= xform_is_scale(rv2_layer, 0.9, exp_x, exp_y);
		mkd_tray_item_step_press_timer(rv2, 0);
		mkd_tray_item_step_press_timer(rv2, 1);
		fsm_ok &= xform_is_scale(rv2_layer, 0.9, exp_x, exp_y);
		MV1(rv2, "mouseUp:", id, up_ev);
		fsm_ok &= xform_is_scale(rv2_layer, 1.0, 0.0, 0.0);

		/* 0 -> 1 -> 2 -> 0 immediately via mouseExited. */
		MV1(rv2, "mouseDown:", id, down_ev);
		mkd_tray_item_step_press_timer(rv2, 1);
		fsm_ok &= xform_is_scale(rv2_layer, 0.9, exp_x, exp_y);
		MV1(rv2, "mouseExited:", id, exit_ev);
		fsm_ok &= xform_is_scale(rv2_layer, 1.0, 0.0, 0.0);

		/* Re-press while release_pending=1 clears release_pending. */
		MV1(rv2, "mouseDown:", id, down_ev);
		MV1(rv2, "mouseUp:", id, up_ev);
		MV1(rv2, "mouseDown:", id, down_ev);
		mkd_tray_item_step_press_timer(rv2, 1);
		fsm_ok &= xform_is_scale(rv2_layer, 0.9, exp_x, exp_y);
		MV1(rv2, "mouseUp:", id, up_ev);
		fsm_ok &= xform_is_scale(rv2_layer, 1.0, 0.0, 0.0);

		check_that(fsm_ok,
		           "MKDTrayItemView press_state FSM exhausts states "
		           "0/1/2, release_pending, mouseExited, and re-press "
		           "in 0ms");
		MV(rv2_win, "close");
		CFRelease(rv2_win);
		CFRelease(rv2);
	}

	test_panel_preview_layout_ax_lifetime(ctx->argv[1]);
	test_global_menu_coalescing_fsm();

	ctx->rc = check_finish("Panel GPU layers");
	if (test_panel_background(ctx->argv[1]) != 0)
		ctx->rc = 1;
	if (test_fullscreen_invariants(ctx->argv[1]) != 0)
		ctx->rc = 1;
	if (test_tray_applets(ctx->argv[1]) != 0)
		ctx->rc = 1;
	if (test_server_settings() != 0)
		ctx->rc = 1;
	if (test_dock_menu() != 0)
		ctx->rc = 1;
}

static void
catch_gpu_tests(id exc, void *arg)
{
	struct gpu_ctx *ctx = arg;
	id name = exc ? MID(exc, "name") : nil;
	id reason = exc ? MID(exc, "reason") : nil;
	const char *ns = name ? MSG(const char *, name, "UTF8String") : NULL;
	const char *rs =
		reason ? MSG(const char *, reason, "UTF8String") : NULL;

	fprintf(stderr, "Uncaught exception in panel-gpu-test (%s): %s\n",
	        ns ? ns : "NSException", rs ? rs : "unknown");
	ctx->rc = 1;
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	struct gpu_ctx ctx = { argc, argv, 0 };

	mkd_try_catch(run_gpu_tests, &ctx, catch_gpu_tests);
	objc_autoreleasePoolPop(pool);
	return ctx.rc;
}

struct gm_send_rec {
	unsigned count;
	int send_ok;
	int last_pid, last_src;
	long last_idx;
	uint64_t last_serial, last_gen;
};

static int
gm_test_send_cb(id port, const char *verb, const char *arg, void *ctx)
{
	struct gm_send_rec *r = ctx;
	double x, y, w, h;
	unsigned int c;
	unsigned long long ser = 0, gen = 0;

	(void)port;
	CHECK(verb && !strcmp(verb, "remote-open"));
	CHECK(sscanf(arg, "%d %ld %lf %lf %lf %lf %u %d %llu %llu",
	             &r->last_pid, &r->last_idx, &x, &y, &w, &h, &c,
	             &r->last_src, &ser, &gen) == 10);
	r->last_serial = ser;
	r->last_gen = gen;
	r->count++;
	return r->send_ok;
}

struct mkd_panel_popup;
extern void mkd_panel_popup_handle_state(struct mkd_panel_popup *p, id obj,
                                         pid_t verified_pid);

static void
test_global_menu_coalescing_fsm(void)
{
	static const char *const names[4] = { "File", "Edit", "View", "Go" };
	Class cls = mkd_global_menu_widget_class();
	id view, win, items[4], titles;
	struct gm_send_rec rec;
	long open_i = -1, inf_i = -1, pend_i = -1, conf_i = -1;
	int active, ok = 1;
	unsigned i, prev_cnt;

	check_section("MKDGlobalMenuWidget coalescing FSM (0ms)");
	memset(&rec, 0, sizeof(rec));
	rec.send_ok = 1;
	view = MSG1(id, MID((id)cls, "alloc"), "initWithFrame:", CGRect,
	            CGRectMake(0, 0, 320, 32));
	win = offscreen_window(view);
	for (i = 0; i < 4; i++) {
		id d = MID(CLS("NSMutableDictionary"), "dictionary");

		mkd_put(d, "x", mkd_integer((long)(i * 60)));
		mkd_put(d, "width", mkd_integer(60));
		mkd_put(d, "title", STR(names[i]));
		mkd_put(d, "enabled", mkd_boolean(1));
		items[i] = d;
	}
	titles = arr_of(items, 4);
	MV1(view, "setOwner:", pid_t, 4242);
	MSG5(void, view, "showOwnerTitles:port:window:open:offset:", id,
	     titles, id, STR("test.port"), long, 0, long, -1, CGFloat, 0.0);
	mkd_global_menu_set_send_hook_for_test(gm_test_send_cb, &rec);

	/* T7: click A, hover B, sweep C->D->B while B in flight. */
	mkd_global_menu_open_for_test(view, 0, 0);
	ok &= (rec.count == 1 && rec.last_idx == 0 && rec.last_src == 0);
	{
		id ack = MID(CLS("NSMutableDictionary"), "dictionary");

		mkd_put(ack, "pid", mkd_integer(4242));
		mkd_put(ack, "kind", STR("menu-ack"));
		mkd_put(ack, "id", mkd_u64(rec.last_serial));
		mkd_put(ack, "gen", mkd_u64(rec.last_gen));
		mkd_put(ack, "ok", mkd_integer(1));
		mkd_panel_popup_handle_state(NULL, ack, 4242);
	}
	active = mkd_global_menu_state_for_test(view, &open_i, &inf_i, &pend_i,
	                                        &conf_i);
	ok &= (active && open_i == 0 && inf_i == -1 && pend_i == -1 &&
	       conf_i == 0);

	mkd_global_menu_open_for_test(view, 1, 2);
	ok &= (rec.count == 2 && rec.last_idx == 1);
	mkd_global_menu_open_for_test(view, 2, 2);
	mkd_global_menu_open_for_test(view, 3, 2);
	mkd_global_menu_open_for_test(view, 1, 2);
	active = mkd_global_menu_state_for_test(view, &open_i, &inf_i, &pend_i,
	                                        &conf_i);
	ok &= (rec.count == 2 && active && open_i == 1 && inf_i == 1 &&
	       pend_i == 1 && conf_i == 0);
	mkd_global_menu_ack(4242, rec.last_serial, rec.last_gen, 1);
	active = mkd_global_menu_state_for_test(view, &open_i, &inf_i, &pend_i,
	                                        &conf_i);
	ok &= (rec.count == 2 && active && open_i == 1 && inf_i == -1 &&
	       pend_i == -1 && conf_i == 1);

	/* Coalesce B->C->D->A->D: only C and final D are sent. */
	mkd_global_menu_open_for_test(view, 2, 2);
	mkd_global_menu_open_for_test(view, 3, 2);
	mkd_global_menu_open_for_test(view, 0, 2);
	mkd_global_menu_open_for_test(view, 3, 2);
	ok &= (rec.count == 3 && rec.last_idx == 2);
	mkd_global_menu_ack(4242, rec.last_serial, rec.last_gen, 1);
	ok &= (rec.count == 4 && rec.last_idx == 3);
	mkd_global_menu_ack(4242, rec.last_serial, rec.last_gen, 1);
	active = mkd_global_menu_state_for_test(view, &open_i, &inf_i, &pend_i,
	                                        &conf_i);
	ok &= (active && open_i == 3 && inf_i == -1 && pend_i == -1 &&
	       conf_i == 3);
	check_that(ok, "T7: coalescing sweep A->B->C->D->B skips "
	               "intermediates");

	/* T8: 24 rapid alternating switches with stale/wrong-PID acks. */
	ok = 1;
	for (i = 0; i < 24; i++) {
		long tgt = (i & 1u) ? 1 : 2;
		uint64_t ser, gen;

		prev_cnt = rec.count;
		mkd_global_menu_open_for_test(view, tgt, 2);
		ser = rec.last_serial;
		gen = rec.last_gen;
		ok &= (rec.count == prev_cnt + 1 && rec.last_idx == tgt);
		mkd_global_menu_ack(4242, ser - 1, gen, 1);
		mkd_global_menu_ack(4242, ser, gen - 1, 1);
		mkd_global_menu_ack(9999, ser, gen, 1);
		active = mkd_global_menu_state_for_test(view, &open_i, &inf_i,
		                                        &pend_i, &conf_i);
		ok &= (active && inf_i == tgt);
		mkd_global_menu_ack(4242, ser, gen, 1);
		active = mkd_global_menu_state_for_test(view, &open_i, &inf_i,
		                                        &pend_i, &conf_i);
		ok &= (active && inf_i == -1 && open_i == tgt &&
		       conf_i == tgt);
	}
	check_that(ok, "T8: 24 alternating switches ignore stale serial/gen "
	               "and wrong-PID acks");

	/* T9: sweeping back to already-open item sends 0 redundant cmds. */
	ok = 1;
	prev_cnt = rec.count;
	mkd_global_menu_open_for_test(view, 1, 2);
	ok &= (rec.count == prev_cnt);
	mkd_global_menu_open_for_test(view, 2, 2);
	ok &= (rec.count == prev_cnt + 1);
	mkd_global_menu_open_for_test(view, 3, 2);
	mkd_global_menu_open_for_test(view, 2, 2);
	mkd_global_menu_ack(4242, rec.last_serial, rec.last_gen, 1);
	ok &= (rec.count == prev_cnt + 1);
	check_that(ok, "T9: sweep back to already-open item sends 0 "
	               "redundant switches");

	/* T10: transient send failure keeps hover_owner alive & reverts. */
	ok = 1;
	rec.send_ok = 0;
	mkd_global_menu_open_for_test(view, 3, 2);
	active = mkd_global_menu_state_for_test(view, &open_i, &inf_i, &pend_i,
	                                        &conf_i);
	ok &= (active && inf_i == -1 && open_i == 2 && conf_i == 2);
	rec.send_ok = 1;
	mkd_global_menu_open_for_test(view, 3, 2);
	active = mkd_global_menu_state_for_test(view, &open_i, &inf_i, &pend_i,
	                                        &conf_i);
	ok &= (active && inf_i == 3 && open_i == 3);
	mkd_global_menu_ack(4242, rec.last_serial, rec.last_gen, 1);
	active = mkd_global_menu_state_for_test(view, &open_i, &inf_i, &pend_i,
	                                        &conf_i);
	ok &= (active && inf_i == -1 && conf_i == 3);
	check_that(ok, "T10: transient send failure keeps hover_owner alive "
	               "and reverts highlight");

	/* T11: watchdog recovery flushes pending item after lost ack. */
	ok = 1;
	prev_cnt = rec.count;
	mkd_global_menu_open_for_test(view, 0, 2);
	mkd_global_menu_open_for_test(view, 1, 2);
	ok &= (rec.count == prev_cnt + 1 && rec.last_idx == 0);
	mkd_global_menu_watchdog_for_test();
	active = mkd_global_menu_state_for_test(view, &open_i, &inf_i, &pend_i,
	                                        &conf_i);
	ok &= (rec.count == prev_cnt + 2 && rec.last_idx == 1 && active &&
	       inf_i == 1 && pend_i == -1 && open_i == 1);
	mkd_global_menu_ack(4242, rec.last_serial, rec.last_gen, 1);
	active = mkd_global_menu_state_for_test(view, &open_i, &inf_i, &pend_i,
	                                        &conf_i);
	ok &= (active && inf_i == -1 && conf_i == 1);
	check_that(ok, "T11: watchdog flushes pending item when ack is lost");

	mkd_global_menu_anchor_disarm(4242);
	mkd_global_menu_set_send_hook_for_test(NULL, NULL);
	MV(win, "close");
	CFRelease(win);
	CFRelease(view);
}
