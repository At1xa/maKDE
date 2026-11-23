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
#include "status-scene.h"

extern id NSApp;

static const char extras[] = "com.apple.menuextra.";

int
mak4_status_scene_builtin(const char *identifier)
{
	return identifier && !strncmp(identifier, extras, sizeof(extras) - 1);
}

const char *
mak4_status_scene_applet(const char *identifier)
{
	static const struct {
		const char *extra, *applet;
	} items[] = {
		{"battery", "battery"}, {"bluetooth", "bluetooth"},
		{"controlcenter", "controlcenter"}, {"keyboard", "keyboard"},
		{"now-playing", "nowplaying"}, {"sound", "sound"},
		{"wifi", "wifi"}
	};
	const char *name;
	size_t i;

	if (!mak4_status_scene_builtin(identifier))
		return NULL;
	name = identifier + sizeof(extras) - 1;
	for (i = 0; i < sizeof(items) / sizeof(*items); i++)
		if (!strcmp(items[i].extra, name))
			return items[i].applet;
	return NULL;
}

static Method
method(id object, const char *name, const char *encoding)
{
	Method m;

	m = class_getInstanceMethod(object_getClass(object),
	    sel_registerName(name));
	return m && !strcmp(method_getTypeEncoding(m), encoding) ? m : NULL;
}

static id
attribute(id object, const char *name)
{
	return method(object, name, "@16@0:8") ? MSG(id, object, name) : nil;
}

int
mak4_status_scene_window(void *window)
{
	Class type = objc_getClass("AppKit.NSHostedViewSceneWindow");
	Class appkit = objc_getClass("NSWindow");
	const char *image = type ? class_getImageName(type) : NULL;
	const char *appkitimage = appkit ? class_getImageName(appkit) : NULL;

	return image && appkitimage && !strcmp(image, appkitimage) &&
	    MSG1(BOOL, (id)window, "isKindOfClass:", Class, type);
}

static id
item(id view, unsigned depth)
{
	id role, children, child;
	unsigned long i, n;

	if (!view)
		return nil;
	role = attribute(view, "accessibilityRole");
	if (MSG1(BOOL, role, "isEqual:", id, STR("AXMenuBarItem")) &&
	    method(view, "accessibilityPerformPress", "B16@0:8"))
		return view;
	if (!depth)
		return nil;
	children = attribute(view, "accessibilityChildren");
	if (!MSG1(BOOL, children, "isKindOfClass:", id, CLS("NSArray")))
		return nil;
	n = MSG(unsigned long, children, "count");
	for (i = 0; i < n; i++) {
		child = MSG1(id, children, "objectAtIndex:", unsigned long, i);
		if ((child = item(child, depth - 1)))
			return child;
	}
	return nil;
}

void *
mak4_status_scene_item(void *view)
{
	return item(view, 3);
}

/*
 * AppKit gives each Space a scene window for the same menu extra. The
 * accessibility identifier names the extra across those replicas.
 */
static char scene_state_key;
static char agent_state_key;
static id retired_scenes;
static id agent_windows;
static int agent_retired;
static int internal_order_out;

static Method order_window_method;
static IMP order_window_original;
static Method order_front_method;
static IMP order_front_original;
static Method agent_init_method;
static IMP agent_init_original;

static dispatch_source_t agent_restore_timer;
static int agent_restoring;
static int agent_restore_ticks;

static id (*agent_local_nc)(void);
static CFStringRef agent_notif_name;
static mach_port_t (*agent_main_port)(void);
static kern_return_t (*agent_reg_agent)(mach_port_t, int, void **,
    mach_msg_type_number_t *);

static Class
display_item_window_class(void)
{
	return objc_getClass("MenuBarCore.DisplayItemAppKitWindow");
}

static int
is_display_item_window(id window)
{
	Class type = display_item_window_class();

	return type && window && MSG1(BOOL, window, "isKindOfClass:", Class, type);
}

static unsigned long
count_display_item_windows(void)
{
	id windows;
	unsigned long i, n, count = 0;

	if (!NSApp || !display_item_window_class())
		return 0;
	windows = MSG(id, NSApp, "windows");
	n = MSG(unsigned long, windows, "count");
	for (i = 0; i < n; i++)
		if (is_display_item_window(MSG1(id, windows, "objectAtIndex:",
		    unsigned long, i)))
			++count;
	return count;
}

static id
state_get(id window, const void *key)
{
	return window ? (id)objc_getAssociatedObject(window, key) : nil;
}

static int
state_bool(id state, const char *key)
{
	id val = state ? MSG1(id, state, "objectForKey:", id, STR(key)) : nil;

	return val ? MSG(BOOL, val, "boolValue") : 0;
}

static void
state_set_bool(id state, const char *key, int value)
{
	if (!state)
		return;
	MSG2(void, state, "setObject:forKey:", id,
	    MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, value ? YES : NO),
	    id, STR(key));
}

static Method
nswindow_method(const char *name, const char *encoding)
{
	Class cls = objc_getClass("NSWindow");
	Method m = cls ? class_getInstanceMethod(cls, sel_registerName(name)) : NULL;

	return m && !strcmp(method_getTypeEncoding(m), encoding) ? m : NULL;
}

static Method
agent_window_init_method(void)
{
	Class cls = display_item_window_class();
	Method m = cls ? class_getInstanceMethod(cls,
	    sel_registerName("initWithContentRect:styleMask:backing:defer:")) :
	    NULL;

	return m && !strcmp(method_getTypeEncoding(m),
	    "@68@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16Q48Q56B64") ? m : NULL;
}

static id
ensure_agent_state(id window, int wanted, int released)
{
	id state = state_get(window, &agent_state_key);

	if (state)
		return state;
	state = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	state_set_bool(state, "wanted", wanted);
	state_set_bool(state, "released", released);
	state_set_bool(state, "termed", 0);
	objc_setAssociatedObject(window, &agent_state_key, state,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	if (!agent_windows) {
		agent_windows = MSG(id, CLS("NSHashTable"),
		    "weakObjectsHashTable");
		CFRetain(agent_windows);
	}
	MSG1(void, agent_windows, "addObject:", id, window);
	return state;
}

static void
retire_agent_window(id window)
{
	id state;
	BOOL was_visible, was_released;

	if (!is_display_item_window(window))
		return;
	if (!(state = state_get(window, &agent_state_key))) {
		was_visible = MSG(BOOL, window, "isVisible");
		was_released = MSG(BOOL, window, "isReleasedWhenClosed");
		state = ensure_agent_state(window, was_visible, was_released);
		MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	}
	if (MSG(long, window, "windowNumber") > 0) {
		++internal_order_out;
		MSG1(void, window, "orderOut:", id, nil);
		--internal_order_out;
		if (method(window, "_termWindowIfOwner", "v16@0:8")) {
			MSG(void, window, "_termWindowIfOwner");
			state_set_bool(state, "termed", 1);
		}
	}
}

static void
hook_order_window(id self, SEL selector, long place, long other)
{
	id state;

	if ((state = state_get(self, &scene_state_key))) {
		if (place != 0 || !internal_order_out)
			state_set_bool(state, "wanted", place != 0);
		if (place != 0)
			return;
	} else if (agent_retired && is_display_item_window(self)) {
		if (!(state = state_get(self, &agent_state_key)))
			state = ensure_agent_state(self, place != 0,
			    MSG(BOOL, self, "isReleasedWhenClosed"));
		else if (place != 0 || !internal_order_out)
			state_set_bool(state, "wanted", place != 0);
		if (place != 0)
			return;
	}
	if (order_window_original)
		((void (*)(id, SEL, long, long))order_window_original)(self,
		    selector, place, other);
}

static void
hook_order_front_regardless(id self, SEL selector)
{
	id state;

	if ((state = state_get(self, &scene_state_key))) {
		state_set_bool(state, "wanted", 1);
		return;
	}
	if (agent_retired && is_display_item_window(self)) {
		if (!(state = state_get(self, &agent_state_key)))
			state = ensure_agent_state(self, 1,
			    MSG(BOOL, self, "isReleasedWhenClosed"));
		else
			state_set_bool(state, "wanted", 1);
		return;
	}
	if (order_front_original)
		((void (*)(id, SEL))order_front_original)(self, selector);
}

static id
hook_agent_window_init(id self, SEL selector, CGRect frame, unsigned long style,
    unsigned long backing, BOOL defer)
{
	id win = agent_init_original ? ((id (*)(id, SEL, CGRect, unsigned long,
	    unsigned long, BOOL))agent_init_original)(self, selector, frame,
	    style, backing, defer) : nil;

	if (agent_retired && win)
		retire_agent_window(win);
	return win;
}

static void
ensure_window_hooks(void)
{
	if (!order_window_method) {
		Method m = nswindow_method("orderWindow:relativeTo:",
		    "v32@0:8q16q24");

		if (m) {
			order_window_method = m;
			order_window_original = method_setImplementation(m,
			    (IMP)hook_order_window);
		}
	}
	if (!order_front_method) {
		Method m = nswindow_method("orderFrontRegardless", "v16@0:8");

		if (m) {
			order_front_method = m;
			order_front_original = method_setImplementation(m,
			    (IMP)hook_order_front_regardless);
		}
	}
}

static void
update_window_hooks(void)
{
	unsigned long scenes_left = retired_scenes ?
	    MSG(unsigned long, retired_scenes, "count") : 0;

	if (agent_retired || scenes_left)
		return;
	if (order_window_method &&
	    method_getImplementation(order_window_method) ==
	    (IMP)hook_order_window) {
		method_setImplementation(order_window_method,
		    order_window_original);
		order_window_method = NULL;
		order_window_original = NULL;
	}
	if (order_front_method &&
	    method_getImplementation(order_front_method) ==
	    (IMP)hook_order_front_regardless) {
		method_setImplementation(order_front_method,
		    order_front_original);
		order_front_method = NULL;
		order_front_original = NULL;
	}
	if (retired_scenes) {
		CFRelease(retired_scenes);
		retired_scenes = nil;
	}
}

int
mak4_status_scene_retired(void *window)
{
	return state_get((id)window, &scene_state_key) != nil;
}

void
mak4_status_scene_retire_window(void *window)
{
	id w = (id)window, state;
	BOOL was_visible;

	if (!w || !mak4_status_scene_window(w) ||
	    state_get(w, &scene_state_key))
		return;
	ensure_window_hooks();
	was_visible = MSG(BOOL, w, "isVisible");
	state = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	state_set_bool(state, "wanted", was_visible);
	objc_setAssociatedObject(w, &scene_state_key, state,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	if (!retired_scenes) {
		retired_scenes = MSG(id, CLS("NSHashTable"),
		    "weakObjectsHashTable");
		CFRetain(retired_scenes);
	}
	MSG1(void, retired_scenes, "addObject:", id, w);
	++internal_order_out;
	MSG1(void, w, "orderOut:", id, nil);
	--internal_order_out;
}

void
mak4_status_scene_restore_window(void *window)
{
	id w = (id)window, state;
	int wanted;

	if (!w || !(state = state_get(w, &scene_state_key)))
		return;
	wanted = state_bool(state, "wanted");
	objc_setAssociatedObject(w, &scene_state_key, nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	if (retired_scenes)
		MSG1(void, retired_scenes, "removeObject:", id, w);
	if (wanted)
		MSG(void, w, "orderFrontRegardless");
	update_window_hooks();
}

void *
mak4_status_scene_representative(void *replicas)
{
	id array = (id)replicas, fallback = nil, w;
	unsigned long i, n;

	if (!array || !MSG1(BOOL, array, "isKindOfClass:", id, CLS("NSArray")))
		return nil;
	n = MSG(unsigned long, array, "count");
	for (i = 0; i < n; i++) {
		w = MSG1(id, array, "objectAtIndex:", unsigned long, i);
		if (MSG(BOOL, w, "isVisible") &&
		    MSG(long, w, "windowNumber") > 0)
			return w;
		if (!fallback && MSG(long, w, "windowNumber") > 0)
			fallback = w;
	}
	return fallback ? fallback : (n ? MSG1(id, array, "objectAtIndex:",
	    unsigned long, 0) : nil);
}

typedef void __attribute__((swiftcall)) (*metrics_changed_fn)(void *sws,
    void *sws_wt, void *bars, void *wc_type, void *wt,
    void * __attribute__((swift_context)) wc);

static int
locate_agent_metrics(void **wc_out, void **sws_out, void **sws_wt_out,
    void ***orig_wt_out, metrics_changed_fn *orig_fn_out, void **empty_arr_out)
{
	Class wc_cls, sws_cls;
	id app, del;
	Ivar wc_ivar, env_ivar, wdic_ivar, md_ivar;
	ptrdiff_t wc_off, env_off, wdic_off, md_off, off;
	void *wc, *sws = NULL, *sws_wt = NULL, *p, *empty_arr;
	void **orig_wt;
	metrics_changed_fn orig_fn;

	wc_cls = objc_getClass("_TtC11MenuBarCore19WorkspaceController");
	sws_cls = objc_getClass("_TtC11MenuBarCore18SystemWindowServer");
	if (!wc_cls || !sws_cls)
		return 0;
	app = NSApp;
	if (!app && objc_getClass("NSApplication"))
		app = MSG(id, CLS("NSApplication"), "sharedApplication");
	del = app ? MSG(id, app, "delegate") : nil;
	if (!del)
		return 0;
	wc_ivar = class_getInstanceVariable(object_getClass(del),
	    "workspaceController");
	env_ivar = class_getInstanceVariable(wc_cls, "environment");
	wdic_ivar = class_getInstanceVariable(wc_cls,
	    "windowDisplayItemControllers");
	md_ivar = class_getInstanceVariable(sws_cls, "metricsDelegate");
	if (!wc_ivar || !env_ivar || !wdic_ivar || !md_ivar)
		return 0;
	wc_off = ivar_getOffset(wc_ivar);
	env_off = ivar_getOffset(env_ivar);
	wdic_off = ivar_getOffset(wdic_ivar);
	md_off = ivar_getOffset(md_ivar);
	if (wc_off < 0 || env_off < 0 || wdic_off <= env_off || md_off < 0)
		return 0;
	wc = *(void **)((char *)del + wc_off);
	if (!wc || ((uintptr_t)wc & 7) || malloc_size(wc) < (size_t)wdic_off)
		return 0;
	for (off = (env_off + 7) & ~(ptrdiff_t)7;
	    off + (ptrdiff_t)sizeof(void *) * 2 <= wdic_off; off += 8) {
		p = *(void **)((char *)wc + off);
		if (!p || ((uintptr_t)p & 7) || malloc_size(p) < 64)
			continue;
		if (malloc_size(p) < (size_t)md_off + sizeof(void *) * 2)
			continue;
		if (ptrauth_strip(*(void **)p,
		    ptrauth_key_process_independent_data) == (void *)sws_cls) {
			sws = p;
			sws_wt = *(void **)((char *)wc + off + 8);
			break;
		}
	}
	if (!sws)
		return 0;
	empty_arr = dlsym(RTLD_DEFAULT, "_swiftEmptyArrayStorage");
	if (!empty_arr)
		return 0;
	orig_wt = *(void **)((char *)sws + md_off + 8);
	if (!orig_wt || ((uintptr_t)orig_wt & 7) || !orig_wt[1])
		return 0;
	orig_fn = (metrics_changed_fn)ptrauth_auth_function(orig_wt[1],
	    ptrauth_key_function_pointer,
	    ptrauth_blend_discriminator(&orig_wt[1], 0xdc98));
	if (!orig_fn)
		return 0;
	*wc_out = wc;
	*sws_out = sws;
	*sws_wt_out = sws_wt;
	*orig_wt_out = orig_wt;
	*orig_fn_out = orig_fn;
	*empty_arr_out = empty_arr;
	return 1;
}

static void *
decode_bl(const uint32_t *pc)
{
	uint64_t sign = 1ULL << 25;
	int64_t off = (int64_t)(((uint64_t)(*pc & 0x03ffffffu) ^ sign) - sign);

	return (void *)(uintptr_t)(pc + off);
}

static int
resolve_sky_agent_fns(void)
{
	static const char sky_path[] =
	    "/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight";
	void *sky, *act;
	id (*local_nc)(void);
	CFStringRef *notif_sym, notif_name;
	const uint32_t *ins;
	mach_port_t (*main_port)(void) = NULL;
	kern_return_t (*reg_agent)(mach_port_t, int, void **,
	    mach_msg_type_number_t *) = NULL;
	size_t i;

	if (agent_local_nc && agent_notif_name && agent_main_port &&
	    agent_reg_agent)
		return 1;
	sky = dlopen(sky_path, RTLD_NOLOAD);
	if (!sky)
		sky = dlopen(sky_path, RTLD_NOW);
	if (!sky)
		return 0;
	local_nc = (id (*)(void))dlsym(sky,
	    "SLSCoordinatedLocalNotificationCenter");
	notif_sym = (CFStringRef *)dlsym(sky,
	    "kSLSCoordinatedMenuBarAgentUpdateNotificationName");
	notif_name = notif_sym && *notif_sym ? *notif_sym :
	    CFSTR("kSLSCoordinatedMenuBarAgentUpdateNotificationName");
	act = dlsym(sky,
	    "$s8SkyLight22SLSMenuBarAgentManagerC8activate_012providesMenuD6ImagesyAC8Delegate_p_SbtF");
	if (!local_nc || !notif_name || !act)
		return 0;
	ins = (const uint32_t *)ptrauth_strip(act,
	    ptrauth_key_function_pointer);
	for (i = 0; i + 4 < 40; i++) {
		if ((ins[i] & 0xfc000000u) == 0x94000000u &&
		    (ins[i + 1] & 0xfffffc1fu) == 0x12000001u &&
		    (ins[i + 4] & 0xfc000000u) == 0x94000000u) {
			main_port = (mach_port_t (*)(void))
			    ptrauth_sign_unauthenticated(decode_bl(&ins[i]),
			    ptrauth_key_function_pointer, 0);
			reg_agent = (kern_return_t (*)(mach_port_t, int,
			    void **, mach_msg_type_number_t *))
			    ptrauth_sign_unauthenticated(decode_bl(&ins[i + 4]),
			    ptrauth_key_function_pointer, 0);
			break;
		}
	}
	if (!main_port || !reg_agent)
		return 0;
	agent_local_nc = local_nc;
	agent_notif_name = notif_name;
	agent_main_port = main_port;
	agent_reg_agent = reg_agent;
	return 1;
}

static void
stop_agent_restore_timer(void)
{
	if (agent_restore_timer) {
		dispatch_source_cancel(agent_restore_timer);
		dispatch_release(agent_restore_timer);
		agent_restore_timer = NULL;
	}
}

static void
cancel_agent_restore_timer(void)
{
	stop_agent_restore_timer();
	agent_restoring = 0;
	agent_restore_ticks = 0;
}

static void
trigger_agent_rebuild(void)
{
	mach_port_t port;
	void *raw = NULL, *pool;
	mach_msg_type_number_t len = 0;
	kern_return_t kr;
	id data, nc, info;

	if (!agent_main_port || !agent_reg_agent || !agent_local_nc ||
	    !agent_notif_name)
		return;
	port = agent_main_port();
	if (!MACH_PORT_VALID(port))
		return;
	kr = agent_reg_agent(port, 1, &raw, &len);
	if (kr != KERN_SUCCESS || !raw || !len) {
		if (raw && len)
			vm_deallocate(mach_task_self(),
			    (vm_address_t)raw, len);
		return;
	}
	pool = objc_autoreleasePoolPush();
	data = MSG2(id, CLS("NSData"), "dataWithBytes:length:",
	    const void *, raw, unsigned long, (unsigned long)len);
	vm_deallocate(mach_task_self(), (vm_address_t)raw, len);
	if (data) {
		nc = agent_local_nc();
		info = MSG2(id, CLS("NSDictionary"),
		    "dictionaryWithObject:forKey:", id, data, id,
		    STR("update"));
		if (nc && info)
			MSG3(void, nc, "postNotificationName:object:userInfo:",
			    id, (id)agent_notif_name, id, nil, id, info);
	}
	objc_autoreleasePoolPop(pool);
}

static void
agent_restore_tick(void *ctx)
{
	(void)ctx;
	if (!agent_restoring) {
		cancel_agent_restore_timer();
		return;
	}
	++agent_restore_ticks;
	if (count_display_item_windows() > 0 && agent_restore_ticks < 20)
		return;
	stop_agent_restore_timer();
	trigger_agent_rebuild();
	cancel_agent_restore_timer();
}

static void
start_agent_restore_timer(void)
{
	dispatch_source_t t;

	t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	    dispatch_get_main_queue());
	if (!t)
		return;
	agent_restore_timer = t;
	agent_restoring = 1;
	agent_restore_ticks = 0;
	dispatch_source_set_timer(t,
	    dispatch_time(DISPATCH_TIME_NOW, 25 * NSEC_PER_MSEC),
	    25 * NSEC_PER_MSEC, 5 * NSEC_PER_MSEC);
	dispatch_source_set_event_handler_f(t, agent_restore_tick);
	dispatch_resume(t);
}

void
mak4_status_agent_retire(void)
{
	id windows;
	unsigned long i, n;

	cancel_agent_restore_timer();
	if (!display_item_window_class())
		return;
	ensure_window_hooks();
	if (!agent_init_method) {
		Method m = agent_window_init_method();

		if (m) {
			agent_init_method = m;
			agent_init_original = method_setImplementation(m,
			    (IMP)hook_agent_window_init);
		}
	}
	agent_retired = 1;
	windows = MSG(id, NSApp, "windows");
	n = MSG(unsigned long, windows, "count");
	for (i = 0; i < n; i++)
		retire_agent_window(MSG1(id, windows, "objectAtIndex:",
		    unsigned long, i));
}

void
mak4_status_agent_restore(void)
{
	id all, w, state;
	unsigned long i, n;
	int had_windows, was_restoring, released;
	void *wc, *sws, *sws_wt, *empty_arr;
	void **orig_wt;
	metrics_changed_fn orig_fn;

	had_windows = (agent_windows != nil) || agent_retired;
	was_restoring = agent_restoring;
	agent_retired = 0;
	cancel_agent_restore_timer();
	if (agent_init_method &&
	    method_getImplementation(agent_init_method) ==
	    (IMP)hook_agent_window_init) {
		method_setImplementation(agent_init_method,
		    agent_init_original);
		agent_init_method = NULL;
		agent_init_original = NULL;
	}
	if (agent_windows) {
		all = MSG(id, agent_windows, "allObjects");
		n = MSG(unsigned long, all, "count");
		for (i = 0; i < n; i++) {
			w = MSG1(id, all, "objectAtIndex:", unsigned long, i);
			state = state_get(w, &agent_state_key);
			released = state_bool(state, "released");
			objc_setAssociatedObject(w, &agent_state_key, nil,
			    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
			MSG1(void, w, "setReleasedWhenClosed:", BOOL,
			    released ? YES : NO);
		}
		CFRelease(agent_windows);
		agent_windows = nil;
	}
	update_window_hooks();
	if (!display_item_window_class())
		return;
	if (!had_windows && !was_restoring && count_display_item_windows() > 0)
		return;
	if (had_windows && locate_agent_metrics(&wc, &sws, &sws_wt, &orig_wt,
	    &orig_fn, &empty_arr))
		orig_fn(sws, sws_wt, empty_arr,
		    (void *)object_getClass((id)wc), orig_wt, wc);
	if (resolve_sky_agent_fns())
		start_agent_restore_timer();
}

int
mak4_status_agent_ready(void)
{
	return !agent_retired && !agent_restoring && !agent_windows &&
	    !agent_init_method && !retired_scenes &&
	    !order_window_method && !order_front_method;
}

void *
mak4_status_scene_windows(void)
{
	id scenes, windows, window, view, target, key, group;
	CGSize size;
	unsigned long i, n;

	scenes = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	windows = MSG(id, NSApp, "windows");
	n = MSG(unsigned long, windows, "count");
	for (i = 0; i < n; i++) {
		window = MSG1(id, windows, "objectAtIndex:", unsigned long, i);
		if (!mak4_status_scene_window(window))
			continue;
		view = MSG(id, window, "contentView");
		target = mak4_status_scene_item(view);
		key = attribute(target, "accessibilityIdentifier");
		if (!MSG1(BOOL, key, "isKindOfClass:", id, CLS("NSString")) ||
		    !MSG(unsigned long, key, "length"))
			continue;
		if (!mak4_status_scene_builtin(MSG(const char *, key,
		    "UTF8String")) && !mak4_status_scene_retired(window)) {
			if (!MSG(id, view, "layer") || MSG(BOOL, view, "isHidden"))
				continue;
			size = MSG(CGRect, view, "bounds").size;
			if (!isfinite(size.width) || !isfinite(size.height) ||
			    size.width <= 0 || size.height <= 0)
				continue;
		}
		group = MSG1(id, scenes, "objectForKey:", id, key);
		if (!group) {
			group = MSG(id, CLS("NSMutableArray"), "array");
			MSG2(void, scenes, "setObject:forKey:", id, group, id,
			    key);
		}
		MSG1(void, group, "addObject:", id, window);
	}
	return scenes;
}

int
mak4_status_scene_press(void *view, int secondary)
{
	id target = mak4_status_scene_item(view);
	const char *action = secondary ? "accessibilityPerformShowMenu" :
	    "accessibilityPerformPress";

	return method(target, action, "B16@0:8") && MSG(BOOL, target, action);
}
