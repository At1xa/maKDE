/* Applet popups take the panel's look over KWin's blur. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../objc.h"
#include "popup-material.h"

#define STATUSLEVEL 25

static CGColorRef fill;
static float opacity;
static CFMutableArrayRef tokens;
static id native; /* weak layer -> [fill|kCFNull, opacity], and window -> layer */

static int material(id c) {
	static Class backdrop, chameleon;
	if (!backdrop) { backdrop = objc_getClass("CABackdropLayer"); chameleon = objc_getClass("CAChameleonLayer"); }
	return backdrop && chameleon && mak4_count(c) == 3 &&
	    MSG1(BOOL, mak4_at(c, 0), "isKindOfClass:", Class, backdrop) &&
	    MSG(CGColorRef, mak4_at(c, 1), "backgroundColor") &&
	    !mak4_count(MSG(id, mak4_at(c, 1), "sublayers")) &&
	    MSG1(BOOL, mak4_at(c, 2), "isKindOfClass:", Class, chameleon);
}

static void set(id layer, CGColorRef color, float alpha) {
	CGColorRef own = MSG(CGColorRef, layer, "backgroundColor");
	float was = MSG(float, layer, "opacity");
	if (was == alpha && (!color || CGColorEqualToColor(own, color))) return;
	if (!MSG1(id, native, "objectForKey:", id, layer)) {
		CFNumberRef number = CFNumberCreate(NULL, kCFNumberFloatType, &was);
		CFTypeRef values[2] = {own ? (CFTypeRef)own : kCFNull, number};
		CFArrayRef saved = CFArrayCreate(NULL, values, 2, &kCFTypeArrayCallBacks);
		MSG2(void, native, "setObject:forKey:", id, (id)saved, id, layer);
		CFRelease(saved); CFRelease(number);
	}
	if (color) MSG1(void, layer, "setBackgroundColor:", CGColorRef, color);
	MSG1(void, layer, "setOpacity:", float, alpha);
}

static void transaction(int begin) {
	id ca = CLS("CATransaction");
	if (begin) { MSG(void, ca, "begin"); MSG1(void, ca, "setDisableActions:", BOOL, YES); }
	else MSG(void, ca, "commit");
}

static void apply(id window, id layer, id children) {
	transaction(1);
	set(mak4_at(children, 1), fill, opacity);
	set(mak4_at(children, 2), NULL, 0);
	transaction(0);
	MSG2(void, native, "setObject:forKey:", id, layer, id, window);
}

static void theme(id window) {
	static Class bar;
	id root, queue, layer, children;
	if (!bar) bar = objc_getClass("NSStatusBarWindow");
	if (!fill || !window || !MSG(BOOL, window, "isVisible") || MSG(long, window, "level") < STATUSLEVEL ||
	    (bar && MSG1(BOOL, window, "isKindOfClass:", Class, bar)) ||
	    !(root = MSG(id, MSG(id, window, "contentView"), "layer"))) return;
	if ((layer = MSG1(id, native, "objectForKey:", id, window)) && material(children = MSG(id, layer, "sublayers"))) {
		apply(window, layer, children); return;
	}
	queue = MSG1(id, CLS("NSMutableArray"), "arrayWithObject:", id, root);
	for (unsigned long i = 0; i < mak4_count(queue); i++) {
		layer = mak4_at(queue, i);
		children = MSG(id, layer, "sublayers");
		if (material(children)) { apply(window, layer, children); return; }
		if (children) MSG1(void, queue, "addObjectsFromArray:", id, children);
	}
}

void mak4_popup_material_install(double r, double g, double b, double alpha) {
	static const char *const names[] = {
		"NSWindowDidChangeOcclusionStateNotification",
		"NSWindowDidBecomeKeyNotification", "NSWindowDidUpdateNotification"
	};
	id center = MSG(id, CLS("NSNotificationCenter"), "defaultCenter"), windows;
	mak4_popup_material_remove();
	fill = CGColorCreateSRGB(r, g, b, 1);
	opacity = (float)alpha;
	native = MSG(id, MSG(id, CLS("NSMapTable"), "weakToStrongObjectsMapTable"), "retain");
	tokens = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	for (unsigned long i = 0; i < sizeof(names) / sizeof(*names); i++) {
		CFStringRef name = CFStringCreateWithCString(NULL, names[i], kCFStringEncodingUTF8);
		CFArrayAppendValue(tokens, MSG4(id, center, "addObserverForName:object:queue:usingBlock:",
		    id, (id)name, id, 0, id, 0, void (^)(id), ^(id note) { theme(MSG(id, note, "object")); }));
		CFRelease(name);
	}
	windows = MSG(id, MSG(id, CLS("NSApplication"), "sharedApplication"), "windows");
	for (unsigned long i = 0, n = mak4_count(windows); i < n; i++) theme(mak4_at(windows, i));
}

void mak4_popup_material_remove(void) {
	if (tokens) {
		id center = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
		for (CFIndex i = 0, n = CFArrayGetCount(tokens); i < n; i++)
			MSG1(void, center, "removeObserver:", id, (id)CFArrayGetValueAtIndex(tokens, i));
		CFRelease(tokens); tokens = NULL;
	}
	if (native) {
		id keys = MSG(id, MSG(id, native, "keyEnumerator"), "allObjects");
		transaction(1);
		for (unsigned long i = 0, n = mak4_count(keys); i < n; i++) {
			id layer = mak4_at(keys, i);
			CFArrayRef values = (CFArrayRef)MSG1(id, native, "objectForKey:", id, layer);
			CFTypeRef color;
			float alpha;
			if (!values || CFGetTypeID(values) != CFArrayGetTypeID()) continue;
			color = CFArrayGetValueAtIndex(values, 0);
			CFNumberGetValue(CFArrayGetValueAtIndex(values, 1), kCFNumberFloatType, &alpha);
			MSG1(void, layer, "setBackgroundColor:", CGColorRef, color == kCFNull ? NULL : (CGColorRef)color);
			MSG1(void, layer, "setOpacity:", float, alpha);
		}
		transaction(0);
		MSG(void, native, "release"); native = 0;
	}
	if (fill) CGColorRelease(fill);
	fill = NULL;
}
