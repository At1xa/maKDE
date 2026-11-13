/* Oxygen window buttons in a live AppKit app: the close / minimize / zoom "traffic
 * lights" show KDE Oxygen's (or Aurorae's) buttons (assets/buttons, see export.cpp).
 * Loaded by the native app controller (controller.mm); nothing on disk changes.
 *
 * On macOS 26/27, standard window buttons (_NSThemeWidget / _NSThemeWidgetCell)
 * render through NSThemeWidgetAquaduckVisualProvider, which attaches a SwiftUI
 * hosting subview (_NSCoreHostingView<ThemeWidgetView>) during layout. The hooks
 * retire that native subview via removeSubviews and draw the replacement image
 * onto the button's backing layer instead, scaled to the button's native bounds.
 * On older AppKit without NSThemeWidgetAquaduckVisualProvider, the runtime falls
 * back to _NSThemeWidgetCell updateLayerWithFrame:inView:. AppKit lights all
 * three buttons up together on hover; Oxygen highlights only the button under
 * the pointer, so each button also gets a tracking area that redraws it on
 * enter/exit. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../dock/image.h"
#include "../dock/port.h"
#include "../objc.h"
#include "contract.h"
#include "metrics.h"

#define BTN_KINDS 4
#define BTN_STATES 5
#define BTN_SLOTS (BTN_KINDS * BTN_STATES * 2 * 2)
#define BTN_FULLSCREEN_MASK (1UL << 14)

static int btn_enabled;
static char *btn_assets;
static CGImageRef btn_images[BTN_SLOTS];
static bool btn_attempted[BTN_SLOTS];
static const char *const btn_kinds[BTN_KINDS] = {
	"close", "minimize", "maximize", "restore"
};
static const char *const btn_states[BTN_STATES] = {
	"active", "inactive", "hover", "pressed", "disabled"
};
static bool btn_use_vp;
static struct mak4_buttons_vp_contract btn_vp;
static IMP btn_real_vp_layout;
static IMP btn_real_vp_layout_anim;
static IMP btn_real_vp_update_layer;
static IMP btn_real_vp_update_subviews;
static IMP btn_real_vp_update_subviews_anim;
static Method btn_update_method;
static IMP btn_real_update;
static Class btn_tracker;
static const char hover_key = 0, tracked_key = 0, drawn_key = 0, kind_key = 0;
static bool btn_installed;

static void
clear_images(void)
{
	int i;
	for (i = 0; i < BTN_SLOTS; ++i) {
		if (btn_images[i])
			CGImageRelease(btn_images[i]);
		btn_images[i] = NULL;
		btn_attempted[i] = false;
	}
}

static CGImageRef
load_button_image(unsigned kind, unsigned state, bool dark, bool retina)
{
	unsigned index = ((kind * BTN_STATES + state) * 2 + (dark ? 1 : 0)) * 2 +
	    (retina ? 1 : 0);
	char path[1024];

	if (btn_attempted[index])
		return btn_images[index];
	btn_attempted[index] = true;
	if (!btn_assets)
		return NULL;
	snprintf(path, sizeof(path), "%s/%s_%s%s@%dx.png",
	    btn_assets, btn_kinds[kind], btn_states[state],
	    dark ? "_dark" : "", retina ? 2 : 1);
	btn_images[index] = mak4_image_load(path);
	return btn_images[index];
}

static void
redraw_button(id button, bool layout_now)
{
	id layer;
	MSG1(void, button, "setNeedsLayout:", bool, true);
	MSG1(void, button, "setNeedsDisplay:", bool, true);
	layer = MSG(id, button, "layer");
	if (layer)
		MSG(void, layer, "setNeedsDisplay");
	if (layout_now)
		MSG(void, button, "layoutSubtreeIfNeeded");
}

/* Tracking-area owner: remembers which button the pointer is in. */
static void
btn_entered(id self, SEL cmd, id event)
{
	id area = MSG(id, event, "trackingArea");
	id info = MSG(id, area, "userInfo");
	id val = MSG1(id, info, "objectForKey:", id, STR("button"));
	id button = MSG(id, val, "nonretainedObjectValue");
	(void)self;
	(void)cmd;
	if (!button)
		return;
	objc_setAssociatedObject(button, &hover_key,
	    MSG1(id, CLS("NSNumber"), "numberWithBool:", bool, true),
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	redraw_button(button, btn_use_vp);
}

static void
btn_exited(id self, SEL cmd, id event)
{
	id area = MSG(id, event, "trackingArea");
	id info = MSG(id, area, "userInfo");
	id val = MSG1(id, info, "objectForKey:", id, STR("button"));
	id button = MSG(id, val, "nonretainedObjectValue");
	(void)self;
	(void)cmd;
	if (!button)
		return;
	objc_setAssociatedObject(button, &hover_key, nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	redraw_button(button, btn_use_vp);
}

static void
track_button(id button)
{
	static id owner;
	unsigned long options = 0x01 | 0x80 | 0x200;
	id val, info, area;

	if (objc_getAssociatedObject(button, &tracked_key))
		return;
	if (!owner)
		owner = MSG(id, MSG(id, (id)btn_tracker, "alloc"), "init");
	val = MSG1(id, CLS("NSValue"), "valueWithNonretainedObject:", id, button);
	info = MSG2(id, CLS("NSDictionary"), "dictionaryWithObject:forKey:", id, val, id, STR("button"));
	area = MSG4(id, MSG(id, CLS("NSTrackingArea"), "alloc"),
	    "initWithRect:options:owner:userInfo:",
	    CGRect, CGRectZero, unsigned long, options, id, owner, id, info);
	MSG1(void, button, "addTrackingArea:", id, area);
	objc_setAssociatedObject(button, &tracked_key, area,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	MSG(void, area, "release");
}

static bool
render_button(id cell, id view, id vp)
{
	static SEL s_window, s_std, s_enabled, s_highlighted, s_key, s_main;
	static SEL s_style, s_scale, s_eff, s_best, s_eq, s_layer, s_wants_layer;
	static SEL s_bounds, s_uint, s_contents, s_contents_scale;
	static SEL s_set_contents, s_set_scale, s_set_gravity, s_set_masks;
	static SEL s_has_subviews, s_remove_subviews;
	static SEL s_retain, s_arr, s_num;
	static id kind_values[3], drawn_values[BTN_SLOTS], names, dark_name, center_str;
	static bool init_done;
	id window, cached_kind, best, layer, drawn;
	int kind = -1;
	unsigned img_kind, state, index;
	bool hovered, dark, enabled;
	double scale, cscale;
	CGRect bounds;
	CGImageRef img;

	if (!__atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) || !view || !cell)
		return false;
	if (!init_done) {
		unsigned i;
		id list[2];
		s_window = sel_registerName("window");
		s_std = sel_registerName("standardWindowButton:");
		s_enabled = sel_registerName("isEnabled");
		s_highlighted = sel_registerName("isHighlighted");
		s_key = sel_registerName("isKeyWindow");
		s_main = sel_registerName("isMainWindow");
		s_style = sel_registerName("styleMask");
		s_scale = sel_registerName("backingScaleFactor");
		s_eff = sel_registerName("effectiveAppearance");
		s_best = sel_registerName("bestMatchFromAppearancesWithNames:");
		s_eq = sel_registerName("isEqualToString:");
		s_layer = sel_registerName("layer");
		s_wants_layer = sel_registerName("setWantsLayer:");
		s_bounds = sel_registerName("bounds");
		s_uint = sel_registerName("unsignedIntValue");
		s_contents = sel_registerName("contents");
		s_contents_scale = sel_registerName("contentsScale");
		s_set_contents = sel_registerName("setContents:");
		s_set_scale = sel_registerName("setContentsScale:");
		s_set_gravity = sel_registerName("setContentsGravity:");
		s_set_masks = sel_registerName("setMasksToBounds:");
		s_has_subviews = sel_registerName("hasSubviews");
		s_remove_subviews = sel_registerName("removeSubviews");
		s_retain = sel_registerName("retain");
		s_arr = sel_registerName("arrayWithObjects:count:");
		s_num = sel_registerName("numberWithUnsignedInt:");
		for (i = 0; i < 3; ++i)
			kind_values[i] = ((id (*)(id, SEL))objc_msgSend)(
			    ((id (*)(id, SEL, unsigned))objc_msgSend)(CLS("NSNumber"), s_num, i),
			    s_retain);
		for (i = 0; i < BTN_SLOTS; ++i)
			drawn_values[i] = ((id (*)(id, SEL))objc_msgSend)(
			    ((id (*)(id, SEL, unsigned))objc_msgSend)(CLS("NSNumber"), s_num, i),
			    s_retain);
		list[0] = STR("NSAppearanceNameAqua");
		list[1] = STR("NSAppearanceNameDarkAqua");
		names = ((id (*)(id, SEL))objc_msgSend)(
		    ((id (*)(id, SEL, id *, unsigned long))objc_msgSend)(CLS("NSArray"), s_arr, list, 2UL),
		    s_retain);
		dark_name = ((id (*)(id, SEL))objc_msgSend)(STR("NSAppearanceNameDarkAqua"), s_retain);
		center_str = ((id (*)(id, SEL))objc_msgSend)(STR("center"), s_retain);
		init_done = true;
	}
	window = ((id (*)(id, SEL))objc_msgSend)(view, s_window);
	cached_kind = objc_getAssociatedObject(view, &kind_key);
	if (window && cached_kind) {
		kind = (int)((unsigned (*)(id, SEL))objc_msgSend)(cached_kind, s_uint);
	} else if (window) {
		if (view == ((id (*)(id, SEL, long))objc_msgSend)(window, s_std, 0L)) kind = 0;
		else if (view == ((id (*)(id, SEL, long))objc_msgSend)(window, s_std, 1L)) kind = 1;
		else if (view == ((id (*)(id, SEL, long))objc_msgSend)(window, s_std, 2L)) kind = 2;
	}
	if (kind < 0)
		return false;
	if (!cached_kind)
		objc_setAssociatedObject(view, &kind_key, kind_values[kind],
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	track_button(view);
	hovered = objc_getAssociatedObject(view, &hover_key) != nil;
	enabled = ((bool (*)(id, SEL))objc_msgSend)(view, s_enabled) &&
	    ((bool (*)(id, SEL))objc_msgSend)(cell, s_enabled);
	if (!enabled)
		state = 4;
	else if (hovered && ((bool (*)(id, SEL))objc_msgSend)(cell, s_highlighted))
		state = 3;
	else if (hovered)
		state = 2;
	else if (((bool (*)(id, SEL))objc_msgSend)(window, s_key) ||
	         ((bool (*)(id, SEL))objc_msgSend)(window, s_main))
		state = 0;
	else
		state = 1;
	scale = ((double (*)(id, SEL))objc_msgSend)(window, s_scale);
	best = ((id (*)(id, SEL, id))objc_msgSend)(
	    ((id (*)(id, SEL))objc_msgSend)(view, s_eff), s_best, names);
	dark = state == 1 || !((bool (*)(id, SEL, id))objc_msgSend)(best, s_eq, dark_name);
	img_kind = (unsigned)kind;
	if (kind == 2 &&
	    ((((unsigned long (*)(id, SEL))objc_msgSend)(window, s_style)) & BTN_FULLSCREEN_MASK))
		img_kind = 3;
	img = load_button_image(img_kind, state, dark, scale > 1.0);
	if (!img && img_kind == 3) {
		img_kind = 2;
		img = load_button_image(img_kind, state, dark, scale > 1.0);
	}
	if (!img)
		return false;
	if (vp && ((bool (*)(id, SEL))objc_msgSend)(vp, s_has_subviews))
		((void (*)(id, SEL))objc_msgSend)(vp, s_remove_subviews);
	layer = ((id (*)(id, SEL))objc_msgSend)(view, s_layer);
	if (!layer) {
		((void (*)(id, SEL, bool))objc_msgSend)(view, s_wants_layer, true);
		layer = ((id (*)(id, SEL))objc_msgSend)(view, s_layer);
		if (!layer)
			return true;
	}
	bounds = ((CGRect (*)(id, SEL))objc_msgSend)(view, s_bounds);
	cscale = mak4_button_contents_scale((double)CGImageGetWidth(img),
	    bounds.size.width, bounds.size.height, scale);
	index = ((img_kind * BTN_STATES + state) * 2 + (dark ? 1 : 0)) * 2 +
	    (scale > 1.0 ? 1 : 0);
	drawn = objc_getAssociatedObject(view, &drawn_key);
	if (drawn && ((unsigned (*)(id, SEL))objc_msgSend)(drawn, s_uint) == index &&
	    ((id (*)(id, SEL))objc_msgSend)(layer, s_contents) == (id)img &&
	    fabs(((double (*)(id, SEL))objc_msgSend)(layer, s_contents_scale) - cscale) < 1e-6)
		return true;
	objc_setAssociatedObject(view, &drawn_key, drawn_values[index],
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	((void (*)(id, SEL, id))objc_msgSend)(layer, s_set_contents, (id)img);
	((void (*)(id, SEL, double))objc_msgSend)(layer, s_set_scale, cscale);
	((void (*)(id, SEL, id))objc_msgSend)(layer, s_set_gravity, center_str);
	((void (*)(id, SEL, bool))objc_msgSend)(layer, s_set_masks, false);
	return true;
}

static bool
vp_render(id vp)
{
	static SEL s_button_cell, s_control_view;
	id cell, view;

	if (!__atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) || !vp)
		return false;
	if (!s_button_cell) {
		s_button_cell = sel_registerName("buttonCell");
		s_control_view = sel_registerName("controlView");
	}
	cell = ((id (*)(id, SEL))objc_msgSend)(vp, s_button_cell);
	view = cell ? ((id (*)(id, SEL))objc_msgSend)(cell, s_control_view) : nil;
	if (!view)
		return false;
	return render_button(cell, view, vp);
}

static void
vp_layout(id self, SEL cmd)
{
	if (vp_render(self))
		return;
	((void (*)(id, SEL))btn_real_vp_layout)(self, cmd);
}

static void
vp_layout_anim(id self, SEL cmd)
{
	if (vp_render(self))
		return;
	((void (*)(id, SEL))btn_real_vp_layout_anim)(self, cmd);
}

static void
vp_update_layer(id self, SEL cmd)
{
	if (vp_render(self))
		return;
	((void (*)(id, SEL))btn_real_vp_update_layer)(self, cmd);
}

static void
vp_update_subviews(id self, SEL cmd, bool include_title)
{
	if (vp_render(self))
		return;
	((void (*)(id, SEL, bool))btn_real_vp_update_subviews)(self, cmd, include_title);
}

static void
vp_update_subviews_anim(id self, SEL cmd)
{
	if (vp_render(self))
		return;
	((void (*)(id, SEL))btn_real_vp_update_subviews_anim)(self, cmd);
}

static void
btn_update(id self, SEL cmd, CGRect frame, id view)
{
	if (render_button(self, view, nil))
		return;
	((void (*)(id, SEL, CGRect, id))btn_real_update)(self, cmd, frame, view);
}

static void
redraw_all(void)
{
	id windows = MSG(id, MSG(id, CLS("NSApplication"), "sharedApplication"), "windows");
	unsigned long i, n = MSG(unsigned long, windows, "count");
	bool is_on = __atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) != 0;

	for (i = 0; i < n; ++i) {
		id w = MSG1(id, windows, "objectAtIndex:", unsigned long, i);
		long b;
		for (b = 0; b < 3; ++b) {
			id button = MSG1(id, w, "standardWindowButton:", long, b);
			if (!button)
				continue;
			if (!is_on) {
				id area = objc_getAssociatedObject(button, &tracked_key);
				id layer;
				if (area)
					MSG1(void, button, "removeTrackingArea:", id, area);
				objc_setAssociatedObject(button, &tracked_key, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
				objc_setAssociatedObject(button, &hover_key, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
				objc_setAssociatedObject(button, &drawn_key, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
				objc_setAssociatedObject(button, &kind_key, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
				layer = MSG(id, button, "layer");
				if (layer) {
					double scale = MSG(double, w, "backingScaleFactor");
					MSG1(void, layer, "setContents:", id, nil);
					MSG1(void, layer, "setContentsScale:", double, scale > 0.0 ? scale : 1.0);
					MSG1(void, layer, "setContentsGravity:", id, STR("resize"));
				}
			}
			redraw_button(button, true);
		}
	}
}

static bool
retire_previous(Method method)
{
	unsigned attempt;

	if (!method)
		return true;
	for (attempt = 0; attempt < 16; ++attempt) {
		IMP previous = method_getImplementation(method);
		Dl_info info;
		const char *base;
		void *old;
		const char *(*retire)(const char *, const char *);

		memset(&info, 0, sizeof(info));
		if (!dladdr((void *)previous, &info) || !info.dli_fname)
			break;
		base = strrchr(info.dli_fname, '/');
		base = base ? base + 1 : info.dli_fname;
		if (strncmp(base, "window-buttons", 14) != 0 && strncmp(base, "buttons-", 8) != 0)
			break;
		old = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
		if (!old)
			return false;
		retire = (const char *(*)(const char *, const char *))dlsym(old, "mak4_buttons_call");
		if (retire)
			retire("release", "");
		dlclose(old);
		if (method_getImplementation(method) == previous)
			return false;
	}
	return true;
}

static bool
hooks_installed(void)
{
	if (!btn_installed)
		return false;
	if (btn_update_method &&
	    method_getImplementation(btn_update_method) != (IMP)btn_update)
		return false;
	if (btn_use_vp)
		return method_getImplementation(btn_vp.layout) == (IMP)vp_layout &&
		    method_getImplementation(btn_vp.layout_anim) == (IMP)vp_layout_anim &&
		    method_getImplementation(btn_vp.update_layer) == (IMP)vp_update_layer &&
		    method_getImplementation(btn_vp.update_subviews) == (IMP)vp_update_subviews &&
		    method_getImplementation(btn_vp.update_subviews_anim) == (IMP)vp_update_subviews_anim;
	return btn_update_method &&
	    method_getImplementation(btn_update_method) == (IMP)btn_update;
}

static bool
any_hook_installed(void)
{
	if (btn_use_vp)
		return (btn_update_method &&
		    method_getImplementation(btn_update_method) == (IMP)btn_update) ||
		    (btn_vp.layout && method_getImplementation(btn_vp.layout) == (IMP)vp_layout) ||
		    (btn_vp.layout_anim && method_getImplementation(btn_vp.layout_anim) == (IMP)vp_layout_anim) ||
		    (btn_vp.update_layer && method_getImplementation(btn_vp.update_layer) == (IMP)vp_update_layer) ||
		    (btn_vp.update_subviews && method_getImplementation(btn_vp.update_subviews) == (IMP)vp_update_subviews) ||
		    (btn_vp.update_subviews_anim && method_getImplementation(btn_vp.update_subviews_anim) == (IMP)vp_update_subviews_anim);
	return btn_update_method &&
	    method_getImplementation(btn_update_method) == (IMP)btn_update;
}

static bool
btn_install(void)
{
	char name[64];

	btn_update_method = mak4_buttons_update_method();
	btn_use_vp = mak4_buttons_vp_contract(&btn_vp) != 0;
	if (!btn_use_vp && !btn_update_method)
		return false;
	snprintf(name, sizeof(name), "MAK4ButtonTracker_%lx", (unsigned long)(uintptr_t)&btn_install);
	if (!btn_tracker) {
		btn_tracker = objc_lookUpClass(name);
		if (!btn_tracker) {
			btn_tracker = objc_allocateClassPair(objc_getClass("NSObject"),
			    name, 0);
			if (!btn_tracker)
				return false;
			objc_registerClassPair(btn_tracker);
		}
	}
	/* Registered classes survive dlclose; rebind a retired image's callbacks. */
	class_replaceMethod(btn_tracker, sel_registerName("mouseEntered:"),
	    (IMP)btn_entered, "v@:@");
	class_replaceMethod(btn_tracker, sel_registerName("mouseExited:"),
	    (IMP)btn_exited, "v@:@");
	if (!retire_previous(btn_update_method))
		return false;
	if (btn_use_vp) {
		if (!retire_previous(btn_vp.layout))
			return false;
		btn_real_vp_layout = method_setImplementation(btn_vp.layout, (IMP)vp_layout);
		btn_real_vp_layout_anim = method_setImplementation(btn_vp.layout_anim, (IMP)vp_layout_anim);
		btn_real_vp_update_layer = method_setImplementation(btn_vp.update_layer, (IMP)vp_update_layer);
		btn_real_vp_update_subviews = method_setImplementation(btn_vp.update_subviews, (IMP)vp_update_subviews);
		btn_real_vp_update_subviews_anim = method_setImplementation(btn_vp.update_subviews_anim, (IMP)vp_update_subviews_anim);
	}
	if (btn_update_method)
		btn_real_update = method_setImplementation(btn_update_method, (IMP)btn_update);
	return true;
}

static void
btn_uninstall(void)
{
	if (!btn_installed)
		return;
	if (btn_use_vp) {
		if (method_getImplementation(btn_vp.layout) == (IMP)vp_layout)
			method_setImplementation(btn_vp.layout, btn_real_vp_layout);
		if (method_getImplementation(btn_vp.layout_anim) == (IMP)vp_layout_anim)
			method_setImplementation(btn_vp.layout_anim, btn_real_vp_layout_anim);
		if (method_getImplementation(btn_vp.update_layer) == (IMP)vp_update_layer)
			method_setImplementation(btn_vp.update_layer, btn_real_vp_update_layer);
		if (method_getImplementation(btn_vp.update_subviews) == (IMP)vp_update_subviews)
			method_setImplementation(btn_vp.update_subviews, btn_real_vp_update_subviews);
		if (method_getImplementation(btn_vp.update_subviews_anim) == (IMP)vp_update_subviews_anim)
			method_setImplementation(btn_vp.update_subviews_anim, btn_real_vp_update_subviews_anim);
	}
	if (btn_update_method &&
	    method_getImplementation(btn_update_method) == (IMP)btn_update) {
		method_setImplementation(btn_update_method, btn_real_update);
	}
	btn_installed = false;
}

static int
ready_to_unload(void)
{
	if (__atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) || any_hook_installed())
		return 0;
	if (btn_tracker) {
		IMP ignore = method_getImplementation(
		    class_getInstanceMethod(objc_getClass("NSObject"), sel_registerName("self")));
		if (!ignore)
			return 0;
		class_replaceMethod(btn_tracker, sel_registerName("mouseEntered:"), ignore, "v@:@");
		class_replaceMethod(btn_tracker, sel_registerName("mouseExited:"), ignore, "v@:@");
	}
	return 1;
}

static void
unload_image(void)
{
	if (any_hook_installed())
		return;
	mak4_port_unload(NULL, ready_to_unload);
}

static int
runtime_handle(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	if (argc < 1) {
		mak4_port_buf_printf(out, "ERROR: usage: set ASSETDIR | restore | verify\n");
		return 1;
	}
	if (strcmp(argv[0], "set") == 0) {
		if (argc != 2) {
			mak4_port_buf_printf(out, "ERROR: set needs the button image directory\n");
			return 1;
		}
		if (__atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) && btn_assets &&
		    strcmp(btn_assets, argv[1]) == 0 && hooks_installed()) {
			mak4_port_buf_printf(out, "PASS: window buttons are Oxygen's (already applied).\n");
			return 0;
		}
		clear_images();
		free(btn_assets);
		btn_assets = strdup(argv[1]);
		if (!load_button_image(0, 0, false, true)) {
			mak4_port_buf_printf(out, "ERROR: No Oxygen button images in %s\n", btn_assets ? btn_assets : "");
			return 1;
		}
		if (!btn_installed)
			btn_installed = btn_install();
		if (!btn_installed) {
			mak4_port_buf_printf(out, "ERROR: Unsupported AppKit button layer-update signature\n");
			return 1;
		}
		__atomic_store_n(&btn_enabled, 1, __ATOMIC_RELAXED);
		redraw_all();
		mak4_port_buf_printf(out, "PASS: window buttons are Oxygen's.\n");
		return 0;
	}
	if (strcmp(argv[0], "restore") == 0) {
		__atomic_store_n(&btn_enabled, 0, __ATOMIC_RELAXED);
		btn_uninstall();
		redraw_all();
		clear_images();
		unload_image();
		mak4_port_buf_printf(out, "PASS: window buttons are macOS's again.\n");
		return 0;
	}
	if (strcmp(argv[0], "verify") == 0) {
		if (!__atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) || !hooks_installed()) {
			mak4_port_buf_printf(out, "ERROR: Window buttons are macOS's\n");
			return 1;
		}
		mak4_port_buf_printf(out, "PASS: window buttons are Oxygen's (%s).\n", btn_assets ? btn_assets : "");
		return 0;
	}
	mak4_port_buf_printf(out, "ERROR: Unknown command: %s\n", argv[0]);
	return 1;
}

static void
runtime_release(void)
{
	__atomic_store_n(&btn_enabled, 0, __ATOMIC_RELAXED);
	btn_uninstall();
	redraw_all();
	clear_images();
	unload_image();
}

struct btn_call_ctx {
	const char *command;
	const char *arg;
	char *reply;
	size_t reply_size;
};

static void
perform_call(void *context)
{
	struct btn_call_ctx *c = (struct btn_call_ctx *)context;
	struct mak4_port_buf out = { NULL, 0, 0 };
	void *pool = objc_autoreleasePoolPush();

	if (!mak4_port_rearm()) {
		mak4_port_buf_printf(&out, "ERROR: runtime unloading\n");
	} else if (strcmp(c->command, "release") == 0) {
		runtime_release();
		mak4_port_buf_printf(&out, "PASS: released window buttons.\n");
	} else {
		const char *argv[2];
		int argc = 1;
		argv[0] = c->command;
		if (c->arg && *c->arg)
			argv[argc++] = c->arg;
		runtime_handle(argc, argv, &out);
	}
	objc_autoreleasePoolPop(pool);
	snprintf(c->reply, c->reply_size, "%s", out.data ? out.data : "");
	free(out.data);
}

__attribute__((visibility("default"))) const char *
mak4_buttons_call(const char *command, const char *arg)
{
	static char replies[16][512];
	static unsigned next_slot;
	unsigned slot = __atomic_fetch_add(&next_slot, 1, __ATOMIC_RELAXED) % 16;
	struct btn_call_ctx ctx;

	ctx.command = command;
	ctx.arg = arg;
	ctx.reply = replies[slot];
	ctx.reply_size = sizeof(replies[slot]);
	if (pthread_main_np())
		perform_call(&ctx);
	else
		dispatch_sync_f(dispatch_get_main_queue(), &ctx, perform_call);
	return replies[slot];
}
