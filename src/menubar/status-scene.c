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
void *
mak4_status_scene_windows(void)
{
	id scenes, windows, window, view, target, key;
	CGSize size;
	unsigned long i, n;

	scenes = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	windows = MSG(id, NSApp, "windows");
	n = MSG(unsigned long, windows, "count");
	for (i = 0; i < n; i++) {
		window = MSG1(id, windows, "objectAtIndex:", unsigned long, i);
		if (!mak4_status_scene_window(window) ||
		    !MSG(BOOL, window, "isVisible") ||
		    MSG(long, window, "windowNumber") <= 0)
			continue;
		view = MSG(id, window, "contentView");
		target = mak4_status_scene_item(view);
		key = attribute(target, "accessibilityIdentifier");
		if (!MSG1(BOOL, key, "isKindOfClass:", id, CLS("NSString")) ||
		    !MSG(unsigned long, key, "length") ||
		    MSG1(id, scenes, "objectForKey:", id, key))
			continue;
		if (!mak4_status_scene_builtin(MSG(const char *, key, "UTF8String"))) {
			if (!MSG(id, view, "layer") || MSG(BOOL, view, "isHidden"))
				continue;
			size = MSG(CGRect, view, "bounds").size;
			if (!isfinite(size.width) || !isfinite(size.height) ||
			    size.width <= 0 || size.height <= 0)
				continue;
		}
		MSG2(void, scenes, "setObject:forKey:", id, window, id, key);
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
