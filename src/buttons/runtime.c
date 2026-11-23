/* Custom window buttons replace both AppKit visual providers and the legacy
 * cell renderer. The provider methods retire native hosted subviews before
 * drawing into the button layer. Tracking keeps hover local to one button. */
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

#include "../image.h"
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
static bool btn_attempted[BTN_SLOTS], btn_use_vp, btn_installed;
static const char *const btn_kinds[BTN_KINDS] = { "close", "minimize", "maximize", "restore" };
static const char *const btn_states[BTN_STATES] = { "active", "inactive", "hover", "pressed", "disabled" };

enum { VP_LAYOUT, VP_LAYOUT_ANIM, VP_LAYER, VP_SUBVIEWS, VP_ANIM, VP_METHODS };
static struct button_provider {
	const char *name;
	Class cls;
	Method methods[VP_METHODS];
	IMP original[VP_METHODS];
} providers[] = {
	{ .name = "NSThemeWidgetAquaduckVisualProvider" },
	{ .name = "NSThemeWidgetAppearanceBasedVisualProvider" }
};
#define PROVIDERS (sizeof(providers) / sizeof(providers[0]))

static Method btn_update_method;
static IMP btn_real_update;
static Class btn_tracker;
static const char hover_key, tracked_key, drawn_key, kind_key;

static IMP
provider_original(id self, unsigned method)
{
	for (size_t i = 0; i < PROVIDERS; i++)
		if (providers[i].cls && MSG1(BOOL, self, "isKindOfClass:", Class, providers[i].cls))
			return providers[i].original[method];
	abort();
}

static void
clear_images(void)
{
	for (int i = 0; i < BTN_SLOTS; ++i) {
		if (btn_images[i])
			CGImageRelease(btn_images[i]);
		btn_images[i] = NULL;
		btn_attempted[i] = false;
	}
}

static unsigned
slot_index(unsigned kind, unsigned state, bool dark, bool retina)
{
	return ((kind * BTN_STATES + state) * 2 + (dark ? 1 : 0)) * 2 + (retina ? 1 : 0);
}

static CGImageRef
load_button_image(unsigned kind, unsigned state, bool dark, bool retina)
{
	unsigned index = slot_index(kind, state, dark, retina);
	char path[1024];
	if (btn_attempted[index])
		return btn_images[index];
	btn_attempted[index] = true;
	if (!btn_assets)
		return NULL;
	snprintf(path, sizeof(path), "%s/%s_%s%s@%dx.png",
	    btn_assets, btn_kinds[kind], btn_states[state], dark ? "_dark" : "", retina ? 2 : 1);
	return (btn_images[index] = mak4_image_load(path));
}

static void
redraw_button(id button, bool layout_now)
{
	id layer = MSG(id, button, "layer");
	MSG1(void, button, "setNeedsLayout:", bool, true);
	MSG1(void, button, "setNeedsDisplay:", bool, true);
	if (layer)
		MSG(void, layer, "setNeedsDisplay");
	if (layout_now)
		MSG(void, button, "layoutSubtreeIfNeeded");
}

static void
btn_hover_event(id self, SEL cmd, id event)
{
	static SEL s_enter;
	id area = MSG(id, event, "trackingArea");
	id button = MSG(id, MSG1(id, MSG(id, area, "userInfo"), "objectForKey:", id, STR("button")),
	    "nonretainedObjectValue");
	(void)self;
	if (!s_enter)
		s_enter = sel_registerName("mouseEntered:");
	if (!button)
		return;
	objc_setAssociatedObject(button, &hover_key,
	    sel_isEqual(cmd, s_enter) ? MSG1(id, CLS("NSNumber"), "numberWithBool:", bool, true) : nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	redraw_button(button, btn_use_vp);
}

static void
track_button(id button)
{
	static id owner;
	id val, info, area;
	if (objc_getAssociatedObject(button, &tracked_key))
		return;
	if (!owner)
		owner = MSG(id, MSG(id, (id)btn_tracker, "alloc"), "init");
	val = MSG1(id, CLS("NSValue"), "valueWithNonretainedObject:", id, button);
	info = MSG2(id, CLS("NSDictionary"), "dictionaryWithObject:forKey:", id, val, id, STR("button"));
	area = MSG4(id, MSG(id, CLS("NSTrackingArea"), "alloc"), "initWithRect:options:owner:userInfo:",
	    CGRect, CGRectZero, unsigned long, 0x01 | 0x80 | 0x200UL, id, owner, id, info);
	MSG1(void, button, "addTrackingArea:", id, area);
	objc_setAssociatedObject(button, &tracked_key, area, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	MSG(void, area, "release");
}

enum {
	S_WIN, S_STD, S_EN, S_HI, S_KEY, S_MAIN, S_STYLE, S_SCALE, S_EFF, S_BEST,
	S_EQ, S_LAYER, S_WLAYER, S_BOUNDS, S_UINT, S_CONT, S_CSCALE, S_SCONT,
	S_SSCALE, S_SGRAV, S_SMASKS, S_HASSUB, S_REMSUB, S_RET, S_ARR, S_NUM, S_COUNT
};
static const char *const sel_names[S_COUNT] = {
	"window", "standardWindowButton:", "isEnabled", "isHighlighted", "isKeyWindow",
	"isMainWindow", "styleMask", "backingScaleFactor", "effectiveAppearance",
	"bestMatchFromAppearancesWithNames:", "isEqualToString:", "layer", "setWantsLayer:",
	"bounds", "unsignedIntValue", "contents", "contentsScale", "setContents:",
	"setContentsScale:", "setContentsGravity:", "setMasksToBounds:", "hasSubviews",
	"removeSubviews", "retain", "arrayWithObjects:count:", "numberWithUnsignedInt:"
};
static SEL bs[S_COUNT];
#define B0(R, o, k) ((R (*)(id, SEL))objc_msgSend)(o, bs[k])
#define B1(R, o, k, T1, a1) ((R (*)(id, SEL, T1))objc_msgSend)(o, bs[k], a1)
#define B2(R, o, k, T1, a1, T2, a2) ((R (*)(id, SEL, T1, T2))objc_msgSend)(o, bs[k], a1, a2)

static bool
render_button(id cell, id view, id vp)
{
	static id kind_values[3], drawn_values[BTN_SLOTS], names, dark_name, center_str;
	static bool init_done;
	id window, cached_kind, best, layer, drawn;
	int kind = -1;
	unsigned img_kind, state, index;
	bool hovered, dark;
	double scale, cscale;
	CGRect bounds;
	CGImageRef img;

	if (!__atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) || !view || !cell)
		return false;
	if (!init_done) {
		id list[2];
		for (unsigned i = 0; i < S_COUNT; i++)
			bs[i] = sel_registerName(sel_names[i]);
		for (unsigned i = 0; i < 3; i++)
			kind_values[i] = B0(id, B1(id, CLS("NSNumber"), S_NUM, unsigned, i), S_RET);
		for (unsigned i = 0; i < BTN_SLOTS; i++)
			drawn_values[i] = B0(id, B1(id, CLS("NSNumber"), S_NUM, unsigned, i), S_RET);
		list[0] = STR("NSAppearanceNameAqua");
		list[1] = STR("NSAppearanceNameDarkAqua");
		names = B0(id, B2(id, CLS("NSArray"), S_ARR, id *, list, unsigned long, 2UL), S_RET);
		dark_name = B0(id, STR("NSAppearanceNameDarkAqua"), S_RET);
		center_str = B0(id, STR("center"), S_RET);
		init_done = true;
	}
	window = B0(id, view, S_WIN);
	cached_kind = objc_getAssociatedObject(view, &kind_key);
	if (window && cached_kind)
		kind = (int)B0(unsigned, cached_kind, S_UINT);
	else if (window)
		for (long k = 0; k < 3; k++)
			if (view == B1(id, window, S_STD, long, k)) {
				kind = (int)k;
				break;
			}
	if (kind < 0)
		return false;
	if (!cached_kind)
		objc_setAssociatedObject(view, &kind_key, kind_values[kind], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	track_button(view);
	hovered = objc_getAssociatedObject(view, &hover_key) != nil;
	if (!B0(bool, view, S_EN) || !B0(bool, cell, S_EN))
		state = 4;
	else if (hovered && B0(bool, cell, S_HI))
		state = 3;
	else if (hovered)
		state = 2;
	else
		state = (B0(bool, window, S_KEY) || B0(bool, window, S_MAIN)) ? 0 : 1;
	scale = B0(double, window, S_SCALE);
	best = B1(id, B0(id, view, S_EFF), S_BEST, id, names);
	dark = state == 1 || !B1(bool, best, S_EQ, id, dark_name);
	img_kind = (unsigned)kind;
	if (kind == 2 && (B0(unsigned long, window, S_STYLE) & BTN_FULLSCREEN_MASK))
		img_kind = 3;
	img = load_button_image(img_kind, state, dark, scale > 1.0);
	if (!img)
		return false;
	if (vp && B0(bool, vp, S_HASSUB))
		B0(void, vp, S_REMSUB);
	layer = B0(id, view, S_LAYER);
	if (!layer) {
		B1(void, view, S_WLAYER, bool, true);
		if (!(layer = B0(id, view, S_LAYER)))
			return true;
	}
	bounds = B0(CGRect, view, S_BOUNDS);
	cscale = mak4_button_contents_scale((double)CGImageGetWidth(img), bounds.size.width, bounds.size.height, scale);
	index = slot_index(img_kind, state, dark, scale > 1.0);
	drawn = objc_getAssociatedObject(view, &drawn_key);
	if (drawn && B0(unsigned, drawn, S_UINT) == index &&
	    B0(id, layer, S_CONT) == (id)img && fabs(B0(double, layer, S_CSCALE) - cscale) < 1e-6)
		return true;
	objc_setAssociatedObject(view, &drawn_key, drawn_values[index], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	B1(void, layer, S_SCONT, id, (id)img);
	B1(void, layer, S_SSCALE, double, cscale);
	B1(void, layer, S_SGRAV, id, center_str);
	B1(void, layer, S_SMASKS, bool, false);
	return true;
}

static bool
vp_render(id vp)
{
	static SEL s_cell, s_view;
	id cell, view;
	if (!__atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) || !vp)
		return false;
	if (!s_cell) {
		s_cell = sel_registerName("buttonCell");
		s_view = sel_registerName("controlView");
	}
	cell = ((id (*)(id, SEL))objc_msgSend)(vp, s_cell);
	view = cell ? ((id (*)(id, SEL))objc_msgSend)(cell, s_view) : nil;
	return view ? render_button(cell, view, vp) : false;
}

#define VP_HOOK(fn, slot) \
	static void fn(id self, SEL cmd) { \
		if (!vp_render(self)) ((void (*)(id, SEL))provider_original(self, slot))(self, cmd); \
	}
VP_HOOK(vp_layout, VP_LAYOUT)
VP_HOOK(vp_layout_anim, VP_LAYOUT_ANIM)
VP_HOOK(vp_update_layer, VP_LAYER)
VP_HOOK(vp_update_subviews_anim, VP_ANIM)

static void
vp_update_subviews(id self, SEL cmd, bool include_title)
{
	if (!vp_render(self))
		((void (*)(id, SEL, bool))provider_original(self, VP_SUBVIEWS))(self, cmd, include_title);
}

static void
btn_update(id self, SEL cmd, CGRect frame, id view)
{
	if (!render_button(self, view, nil))
		((void (*)(id, SEL, CGRect, id))btn_real_update)(self, cmd, frame, view);
}

static void
redraw_all(void)
{
	id windows = MSG(id, MSG(id, CLS("NSApplication"), "sharedApplication"), "windows");
	unsigned long n = MSG(unsigned long, windows, "count");
	bool is_on = __atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) != 0;
	static const void *const clear_keys[] = { &tracked_key, &hover_key, &drawn_key, &kind_key };

	for (unsigned long i = 0; i < n; ++i) {
		id w = MSG1(id, windows, "objectAtIndex:", unsigned long, i);
		for (long b = 0; b < 3; ++b) {
			id button = MSG1(id, w, "standardWindowButton:", long, b);
			if (!button)
				continue;
			if (!is_on) {
				id area = objc_getAssociatedObject(button, &tracked_key), layer;
				if (area)
					MSG1(void, button, "removeTrackingArea:", id, area);
				for (size_t k = 0; k < sizeof(clear_keys) / sizeof(clear_keys[0]); k++)
					objc_setAssociatedObject(button, clear_keys[k], nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
				if ((layer = MSG(id, button, "layer"))) {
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
	if (!method)
		return true;
	for (unsigned attempt = 0; attempt < 16; ++attempt) {
		IMP previous = method_getImplementation(method);
		Dl_info info = { 0 };
		const char *base, *(*retire)(const char *, const char *);
		void *old;
		if (!dladdr((void *)previous, &info) || !info.dli_fname)
			break;
		base = strrchr(info.dli_fname, '/');
		base = base ? base + 1 : info.dli_fname;
		if (strncmp(base, "window-buttons", 14) && strncmp(base, "buttons-", 8))
			break;
		if (!(old = dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD)))
			return false;
		if ((retire = (const char *(*)(const char *, const char *))dlsym(old, "mak4_buttons_call")))
			retire("release", "");
		dlclose(old);
		if (method_getImplementation(method) == previous)
			return false;
	}
	return true;
}

static IMP provider_hooks[VP_METHODS] = {
	(IMP)vp_layout, (IMP)vp_layout_anim, (IMP)vp_update_layer,
	(IMP)vp_update_subviews, (IMP)vp_update_subviews_anim
};

static bool
hooks_state(bool all)
{
	if (all && !btn_installed)
		return false;
	if (btn_update_method) {
		bool match = method_getImplementation(btn_update_method) == (IMP)btn_update;
		if (all != match)
			return match;
	}
	for (size_t i = 0; i < PROVIDERS; i++)
		for (unsigned j = 0; providers[i].cls && j < VP_METHODS; j++) {
			bool match = method_getImplementation(providers[i].methods[j]) == provider_hooks[j];
			if (all != match)
				return match;
		}
	return all;
}

static bool
btn_install(void)
{
	char name[64];
	struct mak4_buttons_vp_contract vp;

	btn_update_method = mak4_buttons_update_method();
	btn_use_vp = false;
	for (size_t i = 0; i < PROVIDERS; i++) {
		providers[i].cls = NULL;
		if (!mak4_buttons_vp_named_contract(providers[i].name, &vp))
			continue;
		providers[i].cls = objc_getClass(providers[i].name);
		providers[i].methods[VP_LAYOUT] = vp.layout;
		providers[i].methods[VP_LAYOUT_ANIM] = vp.layout_anim;
		providers[i].methods[VP_LAYER] = vp.update_layer;
		providers[i].methods[VP_SUBVIEWS] = vp.update_subviews;
		providers[i].methods[VP_ANIM] = vp.update_subviews_anim;
		btn_use_vp = true;
	}
	if (!btn_use_vp && !btn_update_method)
		return false;
	snprintf(name, sizeof(name), "MAK4ButtonTracker_%lx", (unsigned long)(uintptr_t)&btn_install);
	if (!btn_tracker && !(btn_tracker = objc_lookUpClass(name))) {
		if (!(btn_tracker = objc_allocateClassPair(objc_getClass("NSObject"), name, 0)))
			return false;
		objc_registerClassPair(btn_tracker);
	}
	/* Registered classes survive dlclose; rebind a retired image's callbacks. */
	class_replaceMethod(btn_tracker, sel_registerName("mouseEntered:"), (IMP)btn_hover_event, "v@:@");
	class_replaceMethod(btn_tracker, sel_registerName("mouseExited:"), (IMP)btn_hover_event, "v@:@");
	if (!retire_previous(btn_update_method))
		return false;
	for (size_t i = 0; i < PROVIDERS; i++)
		if (providers[i].cls && !retire_previous(providers[i].methods[VP_LAYOUT]))
			return false;
	for (size_t i = 0; i < PROVIDERS; i++)
		for (unsigned j = 0; providers[i].cls && j < VP_METHODS; j++)
			providers[i].original[j] = method_setImplementation(providers[i].methods[j], provider_hooks[j]);
	if (btn_update_method)
		btn_real_update = method_setImplementation(btn_update_method, (IMP)btn_update);
	return true;
}

static void unload_image(void);

static void
runtime_release(void)
{
	__atomic_store_n(&btn_enabled, 0, __ATOMIC_RELAXED);
	if (btn_installed) {
		for (size_t i = 0; i < PROVIDERS; i++)
			for (unsigned j = 0; providers[i].cls && j < VP_METHODS; j++)
				if (method_getImplementation(providers[i].methods[j]) == provider_hooks[j])
					method_setImplementation(providers[i].methods[j], providers[i].original[j]);
		if (btn_update_method && method_getImplementation(btn_update_method) == (IMP)btn_update)
			method_setImplementation(btn_update_method, btn_real_update);
		btn_installed = false;
	}
	redraw_all();
	clear_images();
	unload_image();
}

static int
ready_to_unload(void)
{
	if (__atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) || hooks_state(false))
		return 0;
	if (btn_tracker) {
		IMP ignore = method_getImplementation(class_getInstanceMethod(objc_getClass("NSObject"), sel_registerName("self")));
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
	if (!hooks_state(false))
		mak4_port_unload(NULL, ready_to_unload);
}

static int
runtime_handle(int argc, const char *const *argv, struct mak4_port_buf *out)
{
	if (argc < 1)
		return mak4_port_buf_printf(out, "ERROR: usage: set ASSETDIR | restore | verify\n"), 1;
	if (!strcmp(argv[0], "set")) {
		if (argc != 2)
			return mak4_port_buf_printf(out, "ERROR: set needs the button image directory\n"), 1;
		if (__atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) && btn_assets &&
		    !strcmp(btn_assets, argv[1]) && hooks_state(true))
			return mak4_port_buf_printf(out, "PASS: window buttons are styled (already applied).\n"), 0;
		clear_images();
		free(btn_assets);
		btn_assets = strdup(argv[1]);
		if (!load_button_image(0, 0, false, true))
			return mak4_port_buf_printf(out, "ERROR: No button images in %s\n", btn_assets ? btn_assets : ""), 1;
		if (!btn_installed && !(btn_installed = btn_install()))
			return mak4_port_buf_printf(out, "ERROR: Unsupported AppKit button layer-update signature\n"), 1;
		__atomic_store_n(&btn_enabled, 1, __ATOMIC_RELAXED);
		redraw_all();
		return mak4_port_buf_printf(out, "PASS: window buttons are styled.\n"), 0;
	}
	if (!strcmp(argv[0], "restore")) {
		runtime_release();
		return mak4_port_buf_printf(out, "PASS: window buttons are macOS's again.\n"), 0;
	}
	if (!strcmp(argv[0], "verify")) {
		if (!__atomic_load_n(&btn_enabled, __ATOMIC_RELAXED) || !hooks_state(true))
			return mak4_port_buf_printf(out, "ERROR: Window buttons are macOS's\n"), 1;
		return mak4_port_buf_printf(out, "PASS: window buttons are styled (%s).\n", btn_assets ? btn_assets : ""), 0;
	}
	return mak4_port_buf_printf(out, "ERROR: Unknown command: %s\n", argv[0]), 1;
}

struct btn_call_ctx { const char *command, *arg; char *reply; size_t reply_size; };

static void
perform_call(void *context)
{
	struct btn_call_ctx *c = context;
	struct mak4_port_buf out = { NULL, 0, 0 };
	void *pool = objc_autoreleasePoolPush();

	if (!mak4_port_rearm()) {
		mak4_port_buf_printf(&out, "ERROR: runtime unloading\n");
	} else if (!strcmp(c->command, "release")) {
		runtime_release();
		mak4_port_buf_printf(&out, "PASS: released window buttons.\n");
	} else {
		const char *argv[2] = { c->command, c->arg };
		runtime_handle(c->arg && *c->arg ? 2 : 1, argv, &out);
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
	struct btn_call_ctx ctx = { command, arg, replies[slot], sizeof(replies[slot]) };
	if (pthread_main_np())
		perform_call(&ctx);
	else
		dispatch_sync_f(dispatch_get_main_queue(), &ctx, perform_call);
	return replies[slot];
}
