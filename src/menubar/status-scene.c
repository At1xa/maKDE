#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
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
		agent_windows = MSG(id, CLS("NSHashTable"), "weakObjectsHashTable");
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
	if ((state = state_get(window, &agent_state_key))) {
		if (MSG(long, window, "windowNumber") > 0) {
			++internal_order_out;
			MSG1(void, window, "orderOut:", id, nil);
			--internal_order_out;
			if (method(window, "_termWindowIfOwner", "v16@0:8")) {
				MSG(void, window, "_termWindowIfOwner");
				state_set_bool(state, "termed", 1);
			}
		}
		return;
	}
	was_visible = MSG(BOOL, window, "isVisible");
	was_released = MSG(BOOL, window, "isReleasedWhenClosed");
	state = ensure_agent_state(window, was_visible, was_released);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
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

void
mak4_status_agent_retire(void)
{
	id windows;
	unsigned long i, n;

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
	int wanted, released, termed;

	agent_retired = 0;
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
			wanted = state_bool(state, "wanted");
			released = state_bool(state, "released");
			termed = state_bool(state, "termed");
			objc_setAssociatedObject(w, &agent_state_key, nil,
			    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
			if (termed && MSG(long, w, "windowNumber") <= 0 &&
			    method(w, "_commonAwake", "v16@0:8"))
				MSG(void, w, "_commonAwake");
			if (wanted)
				MSG(void, w, "orderFrontRegardless");
			MSG1(void, w, "setReleasedWhenClosed:", BOOL,
			    released ? YES : NO);
		}
		CFRelease(agent_windows);
		agent_windows = nil;
	}
	update_window_hooks();
}

int
mak4_status_agent_ready(void)
{
	return !agent_retired && !agent_windows && !agent_init_method &&
	    !retired_scenes && !order_window_method && !order_front_method;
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
