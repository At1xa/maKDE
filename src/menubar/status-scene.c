#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stdint.h>
#include <string.h>

#include "../objc.h"
#include "../objc-hook.h"
#include "arm64-match.h"
#include "mb-objc.h"
#include "status-scene.h"

extern id NSApp;

static const char extras[] = "com.apple.menuextra.";
static char scene_state_key, agent_state_key;
static id retired_scenes, agent_windows;
static int agent_retired, internal_order_out;
static struct mak4_hook order_window_hook, order_front_hook, agent_init_hook;
static dispatch_source_t agent_restore_timer;
static int agent_restoring, agent_restore_ticks;
static id (*agent_local_nc)(void);
static CFStringRef agent_notif_name;
static mach_port_t (*agent_main_port)(void);
static kern_return_t (*agent_reg_agent)(mach_port_t, int, void **, mach_msg_type_number_t *);

static id state_get(id w, const void *k) { return w ? mb_assoc(w, k) : nil; }
static Class display_item_window_class(void) { return objc_getClass("MenuBarCore.DisplayItemAppKitWindow"); }
static int is_display_item_window(id window) { Class t = display_item_window_class(); return t && window && MSG1(BOOL, window, "isKindOfClass:", Class, t); }
int mak4_status_scene_builtin(const char *idstr) { return idstr && !strncmp(idstr, extras, sizeof(extras) - 1); }

const char *mak4_status_scene_applet(const char *identifier) {
	static const struct { const char *extra, *applet; } items[] = {
		{"battery", "battery"}, {"bluetooth", "bluetooth"}, {"controlcenter", "controlcenter"},
		{"keyboard", "keyboard"}, {"now-playing", "nowplaying"}, {"sound", "sound"}, {"wifi", "wifi"}
	};
	const char *name;
	if (!mak4_status_scene_builtin(identifier)) return NULL;
	name = identifier + sizeof(extras) - 1;
	for (size_t i = 0; i < sizeof(items) / sizeof(*items); i++)
		if (!strcmp(items[i].extra, name)) return items[i].applet;
	return NULL;
}

int mak4_status_scene_window(void *window) {
	Class type = objc_getClass("AppKit.NSHostedViewSceneWindow"), appkit = objc_getClass("NSWindow");
	const char *image = type ? class_getImageName(type) : NULL, *appkitimage = appkit ? class_getImageName(appkit) : NULL;
	return image && appkitimage && !strcmp(image, appkitimage) && MSG1(BOOL, (id)window, "isKindOfClass:", Class, type);
}

static id item(id view, unsigned depth) {
	id children, child;
	if (!view) return nil;
	if (MSG1(BOOL, mb_getter(view, "accessibilityRole"), "isEqual:", id, STR("AXMenuBarItem")) &&
	    mak4_method(object_getClass(view), "accessibilityPerformPress", "B16@0:8", 0))
		return view;
	if (!depth || !mak4_kind(children = mb_getter(view, "accessibilityChildren"), "NSArray")) return nil;
	for (unsigned long i = 0, n = mak4_count(children); i < n; i++)
		if ((child = item(mak4_at(children, i), depth - 1))) return child;
	return nil;
}

void *mak4_status_scene_item(void *view) { return item(view, 3); }

static unsigned long count_display_item_windows(void) {
	id windows = NSApp && display_item_window_class() ? MSG(id, NSApp, "windows") : 0;
	unsigned long count = 0;
	for (unsigned long i = 0, n = mak4_count(windows); i < n; i++)
		count += is_display_item_window(mak4_at(windows, i));
	return count;
}

static id ensure_agent_state(id window, int wanted, int released) {
	id state = state_get(window, &agent_state_key);
	if (state) return state;
	state = mb_dict();
	mak4_put(state, "wanted", mak4_boolean(wanted));
	mak4_put(state, "released", mak4_boolean(released));
	mak4_put(state, "termed", mak4_boolean(0));
	mb_setassoc(window, &agent_state_key, state);
	if (!agent_windows) agent_windows = (id)CFRetain(mb_weakset());
	MSG1(void, agent_windows, "addObject:", id, window);
	return state;
}

static void retire_agent_window(id window) {
	id state;
	if (!is_display_item_window(window)) return;
	if (!(state = state_get(window, &agent_state_key))) {
		state = ensure_agent_state(window, MSG(BOOL, window, "isVisible"), MSG(BOOL, window, "isReleasedWhenClosed"));
		MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	}
	if (MSG(long, window, "windowNumber") > 0) {
		++internal_order_out; MSG1(void, window, "orderOut:", id, nil); --internal_order_out;
		if (mak4_method(object_getClass(window), "_termWindowIfOwner", "v16@0:8", 0)) {
			MSG(void, window, "_termWindowIfOwner");
			mak4_put(state, "termed", mak4_boolean(1));
		}
	}
}

static int track_retired_order(id self, int show) {
	id state = state_get(self, &scene_state_key);
	if (state) { if (show || !internal_order_out) mak4_put(state, "wanted", mak4_boolean(show)); return show; }
	if (agent_retired && is_display_item_window(self)) {
		if (!(state = state_get(self, &agent_state_key)))
			ensure_agent_state(self, show, MSG(BOOL, self, "isReleasedWhenClosed"));
		else if (show || !internal_order_out)
			mak4_put(state, "wanted", mak4_boolean(show));
		return show;
	}
	return 0;
}

static void hook_order_window(id self, SEL selector, long place, long other) {
	if (!track_retired_order(self, place != 0) && order_window_hook.original)
		((void (*)(id, SEL, long, long))order_window_hook.original)(self, selector, place, other);
}
static void hook_order_front_regardless(id self, SEL selector) {
	if (!track_retired_order(self, 1) && order_front_hook.original)
		((void (*)(id, SEL))order_front_hook.original)(self, selector);
}
static id hook_agent_window_init(id self, SEL selector, CGRect frame, unsigned long style, unsigned long backing, BOOL defer) {
	id win = agent_init_hook.original ? ((id (*)(id, SEL, CGRect, unsigned long, unsigned long, BOOL))agent_init_hook.original)(
	    self, selector, frame, style, backing, defer) : nil;
	if (agent_retired && win) retire_agent_window(win);
	return win;
}
static void ensure_window_hooks(void) {
	mb_hook_admit(&order_window_hook, "NSWindow", "orderWindow:relativeTo:", "v32@0:8q16q24", 0, 0, (IMP)hook_order_window);
	mb_hook_admit(&order_front_hook, "NSWindow", "orderFrontRegardless", "v16@0:8", 0, 0, (IMP)hook_order_front_regardless);
}
static void update_window_hooks(void) {
	if (agent_retired || (retired_scenes && mak4_count(retired_scenes))) return;
	mak4_hook_remove(&order_window_hook); mak4_hook_remove(&order_front_hook);
	if (retired_scenes) { CFRelease(retired_scenes); retired_scenes = nil; }
}

int mak4_status_scene_retired(void *window) { return state_get((id)window, &scene_state_key) != nil; }

void mak4_status_scene_retire_window(void *window) {
	id w = (id)window, state;
	if (!w || !mak4_status_scene_window(w) || state_get(w, &scene_state_key)) return;
	ensure_window_hooks();
	state = mb_dict();
	mak4_put(state, "wanted", mak4_boolean(MSG(BOOL, w, "isVisible")));
	mb_setassoc(w, &scene_state_key, state);
	if (!retired_scenes) retired_scenes = (id)CFRetain(mb_weakset());
	MSG1(void, retired_scenes, "addObject:", id, w);
	++internal_order_out; MSG1(void, w, "orderOut:", id, nil); --internal_order_out;
}

void mak4_status_scene_restore_window(void *window) {
	id w = (id)window, state = state_get(w, &scene_state_key);
	int wanted;
	if (!state) return;
	wanted = mak4_flag(mak4_get(state, "wanted"));
	mb_setassoc(w, &scene_state_key, nil);
	if (retired_scenes) MSG1(void, retired_scenes, "removeObject:", id, w);
	if (wanted) MSG(void, w, "orderFrontRegardless");
	update_window_hooks();
}

void *
mak4_status_scene_representative(void *replicas)
{
	id array = (id)replicas, fallback = nil, w;
	unsigned long i, n;

	if (!mak4_kind(array, "NSArray"))
		return nil;
	for (i = 0, n = mak4_count(array); i < n; i++) {
		w = mak4_at(array, i);
		if (MSG(BOOL, w, "isVisible") && MSG(long, w, "windowNumber") > 0)
			return w;
		if (!fallback && MSG(long, w, "windowNumber") > 0)
			fallback = w;
	}
	return fallback ? fallback : (n ? mak4_at(array, 0) : nil);
}

typedef void __attribute__((swiftcall)) (*metrics_changed_fn)(void *sws, void *sws_wt, void *bars,
    void *wc_type, void *wt, void * __attribute__((swift_context)) wc);

static int
locate_agent_metrics(void **wc_out, void **sws_out, void **sws_wt_out,
    void ***orig_wt_out, metrics_changed_fn *orig_fn_out, void **empty_arr_out)
{
	Class wc_cls = objc_getClass("_TtC11MenuBarCore19WorkspaceController");
	Class sws_cls = objc_getClass("_TtC11MenuBarCore18SystemWindowServer");
	id app = NSApp ? NSApp : (objc_getClass("NSApplication") ? MSG(id, CLS("NSApplication"), "sharedApplication") : nil);
	id del = app ? MSG(id, app, "delegate") : nil;
	ptrdiff_t wc_off, env_off, wdic_off, md_off;
	void *wc, *sws = NULL, *sws_wt = NULL, *p, *empty_arr, **orig_wt;
	metrics_changed_fn orig_fn;

	if (!wc_cls || !sws_cls || !del ||
	    !mb_ivar(object_getClass(del), "workspaceController", NULL, &wc_off) ||
	    !mb_ivar(wc_cls, "environment", NULL, &env_off) ||
	    !mb_ivar(wc_cls, "windowDisplayItemControllers", NULL, &wdic_off) ||
	    !mb_ivar(sws_cls, "metricsDelegate", NULL, &md_off) ||
	    wc_off < 0 || env_off < 0 || wdic_off <= env_off || md_off < 0)
		return 0;
	wc = *(void **)((char *)del + wc_off);
	if (!wc || ((uintptr_t)wc & 7) || malloc_size(wc) < (size_t)wdic_off)
		return 0;
	for (ptrdiff_t off = (env_off + 7) & ~(ptrdiff_t)7; off + (ptrdiff_t)sizeof(void *) * 2 <= wdic_off; off += 8) {
		p = *(void **)((char *)wc + off);
		if (p && !((uintptr_t)p & 7) && malloc_size(p) >= 64 &&
		    malloc_size(p) >= (size_t)md_off + sizeof(void *) * 2 &&
		    ptrauth_strip(*(void **)p, ptrauth_key_process_independent_data) == (void *)sws_cls) {
			sws = p;
			sws_wt = *(void **)((char *)wc + off + 8);
			break;
		}
	}
	if (!sws || !(empty_arr = dlsym(RTLD_DEFAULT, "_swiftEmptyArrayStorage")))
		return 0;
	orig_wt = *(void **)((char *)sws + md_off + 8);
	if (!orig_wt || ((uintptr_t)orig_wt & 7) || !orig_wt[1])
		return 0;
	orig_fn = (metrics_changed_fn)ptrauth_auth_function(orig_wt[1],
	    ptrauth_key_function_pointer, ptrauth_blend_discriminator(&orig_wt[1], 0xdc98));
	if (!orig_fn)
		return 0;
	*wc_out = wc; *sws_out = sws; *sws_wt_out = sws_wt;
	*orig_wt_out = orig_wt; *orig_fn_out = orig_fn; *empty_arr_out = empty_arr;
	return 1;
}

static int
resolve_sky_agent_fns(void)
{
	static const char sky_path[] = "/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight";
	void *sky, *act;
	id (*local_nc)(void);
	CFStringRef *notif_sym, notif_name;
	const uint32_t *ins;
	mach_port_t (*main_port)(void) = NULL;
	kern_return_t (*reg_agent)(mach_port_t, int, void **, mach_msg_type_number_t *) = NULL;

	if (agent_local_nc && agent_notif_name && agent_main_port && agent_reg_agent)
		return 1;
	if (!(sky = dlopen(sky_path, RTLD_NOLOAD)) && !(sky = dlopen(sky_path, RTLD_NOW)))
		return 0;
	local_nc = (id (*)(void))dlsym(sky, "SLSCoordinatedLocalNotificationCenter");
	notif_sym = (CFStringRef *)dlsym(sky, "kSLSCoordinatedMenuBarAgentUpdateNotificationName");
	notif_name = notif_sym && *notif_sym ? *notif_sym : CFSTR("kSLSCoordinatedMenuBarAgentUpdateNotificationName");
	act = dlsym(sky, "$s8SkyLight22SLSMenuBarAgentManagerC8activate_012providesMenuD6ImagesyAC8Delegate_p_SbtF");
	if (!local_nc || !notif_name || !act)
		return 0;
	ins = (const uint32_t *)ptrauth_strip(act, ptrauth_key_function_pointer);
	for (size_t i = 0; i + 4 < 40; i++)
		if ((ins[i] & 0xfc000000u) == 0x94000000u &&
		    (ins[i + 1] & 0xfffffc1fu) == 0x12000001u &&
		    (ins[i + 4] & 0xfc000000u) == 0x94000000u) {
			main_port = (mach_port_t (*)(void))ptrauth_sign_unauthenticated(
			    (void *)mak4_arm64_branch_target(&ins[i]), ptrauth_key_function_pointer, 0);
			reg_agent = (kern_return_t (*)(mach_port_t, int, void **, mach_msg_type_number_t *))
			    ptrauth_sign_unauthenticated((void *)mak4_arm64_branch_target(&ins[i + 4]),
			    ptrauth_key_function_pointer, 0);
			break;
		}
	if (!main_port || !reg_agent)
		return 0;
	agent_local_nc = local_nc;
	agent_notif_name = notif_name;
	agent_main_port = main_port;
	agent_reg_agent = reg_agent;
	return 1;
}

static void cancel_agent_restore_timer(void) {
	if (agent_restore_timer) { dispatch_source_cancel(agent_restore_timer); dispatch_release(agent_restore_timer); agent_restore_timer = NULL; }
	agent_restoring = agent_restore_ticks = 0;
}

static void trigger_agent_rebuild(void) {
	mach_port_t port;
	void *raw = NULL, *pool;
	mach_msg_type_number_t len = 0;
	id data, nc, info;
	if (!agent_main_port || !agent_reg_agent || !agent_local_nc || !agent_notif_name ||
	    !MACH_PORT_VALID(port = agent_main_port()))
		return;
	if (agent_reg_agent(port, 1, &raw, &len) != KERN_SUCCESS || !raw || !len) {
		if (raw && len) vm_deallocate(mach_task_self(), (vm_address_t)raw, len);
		return;
	}
	pool = objc_autoreleasePoolPush();
	data = MSG2(id, CLS("NSData"), "dataWithBytes:length:", const void *, raw, unsigned long, len);
	vm_deallocate(mach_task_self(), (vm_address_t)raw, len);
	if (data && (nc = agent_local_nc()) &&
	    (info = MSG2(id, CLS("NSDictionary"), "dictionaryWithObject:forKey:", id, data, id, STR("update"))))
		MSG3(void, nc, "postNotificationName:object:userInfo:", id, (id)agent_notif_name, id, nil, id, info);
	objc_autoreleasePoolPop(pool);
}

static void agent_restore_tick(void *ctx) {
	(void)ctx;
	if (!agent_restoring) { cancel_agent_restore_timer(); return; }
	if (count_display_item_windows() > 0 && ++agent_restore_ticks < 20) return;
	cancel_agent_restore_timer();
	trigger_agent_rebuild();
}

void mak4_status_agent_retire(void) {
	id windows;
	cancel_agent_restore_timer();
	if (!display_item_window_class()) return;
	ensure_window_hooks();
	mb_hook_admit(&agent_init_hook, "MenuBarCore.DisplayItemAppKitWindow",
	    "initWithContentRect:styleMask:backing:defer:",
	    "@68@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16Q48Q56B64", 0, 0, (IMP)hook_agent_window_init);
	agent_retired = 1;
	windows = MSG(id, NSApp, "windows");
	for (unsigned long i = 0, n = mak4_count(windows); i < n; i++) retire_agent_window(mak4_at(windows, i));
}

void mak4_status_agent_restore(void) {
	id all, w, state;
	int had_windows = (agent_windows != nil) || agent_retired, was_restoring = agent_restoring;
	void *wc, *sws, *sws_wt, *empty_arr, **orig_wt;
	metrics_changed_fn orig_fn;
	dispatch_source_t t;
	agent_retired = 0; cancel_agent_restore_timer(); mak4_hook_remove(&agent_init_hook);
	if (agent_windows) {
		all = MSG(id, agent_windows, "allObjects");
		for (unsigned long i = 0, n = mak4_count(all); i < n; i++) {
			w = mak4_at(all, i);
			state = state_get(w, &agent_state_key);
			int released = mak4_flag(mak4_get(state, "released"));
			mb_setassoc(w, &agent_state_key, nil);
			MSG1(void, w, "setReleasedWhenClosed:", BOOL, released ? YES : NO);
		}
		CFRelease(agent_windows); agent_windows = nil;
	}
	update_window_hooks();
	if (!display_item_window_class() || (!had_windows && !was_restoring && count_display_item_windows() > 0)) return;
	if (had_windows && locate_agent_metrics(&wc, &sws, &sws_wt, &orig_wt, &orig_fn, &empty_arr))
		orig_fn(sws, sws_wt, empty_arr, (void *)object_getClass((id)wc), orig_wt, wc);
	if (resolve_sky_agent_fns() && (t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue()))) {
		agent_restore_timer = t; agent_restoring = 1; agent_restore_ticks = 0;
		dispatch_source_set_timer(t, dispatch_time(DISPATCH_TIME_NOW, 25 * NSEC_PER_MSEC),
		    25 * NSEC_PER_MSEC, 5 * NSEC_PER_MSEC);
		dispatch_source_set_event_handler_f(t, agent_restore_tick);
		dispatch_resume(t);
	}
}

int mak4_status_agent_ready(void) {
	return !agent_retired && !agent_restoring && !agent_windows && !agent_init_hook.method &&
	    !retired_scenes && !order_window_hook.method && !order_front_hook.method;
}

void *
mak4_status_scene_windows(int *unresolved)
{
	id scenes = mb_dict(), windows = MSG(id, NSApp, "windows"), window, view, target, key, group;
	CGSize size;

	if (unresolved)
		*unresolved = 0;
	for (unsigned long i = 0, n = mak4_count(windows); i < n; i++) {
		window = mak4_at(windows, i);
		if (!mak4_status_scene_window(window))
			continue;
		view = MSG(id, window, "contentView");
		target = mak4_status_scene_item(view);
		key = mb_getter(target, "accessibilityIdentifier");
		if (!mak4_kind(key, "NSString") || !mak4_length(key)) {
			if (view && unresolved)
				*unresolved = 1;
			continue;
		}
		if (!mak4_status_scene_builtin(mb_utf8(key)) && !mak4_status_scene_retired(window)) {
			if (!MSG(id, view, "layer") || MSG(BOOL, view, "isHidden"))
				continue;
			size = MSG(CGRect, view, "bounds").size;
			if (!isfinite(size.width) || !isfinite(size.height) || size.width <= 0 || size.height <= 0)
				continue;
		}
		if (!(group = MSG1(id, scenes, "objectForKey:", id, key))) {
			group = mb_arr();
			MSG2(void, scenes, "setObject:forKey:", id, group, id, key);
		}
		MSG1(void, group, "addObject:", id, window);
	}
	return scenes;
}

int
mak4_status_scene_press(void *view, int secondary)
{
	id target = mak4_status_scene_item(view);
	const char *action = secondary ? "accessibilityPerformShowMenu" : "accessibilityPerformPress";

	return mak4_method(object_getClass(target), action, "B16@0:8", 0) && MSG(BOOL, target, action);
}
