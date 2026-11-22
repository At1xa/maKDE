/*
 * Applet popups take the panel's look over KWin's blur. A popup's outermost
 * material is three sibling layers: a backdrop, one solid fill and Apple's
 * colour-adapting chameleon layer (Control Center's module window on Darwin
 * 23: a 0.157 grey fill at 40% and the chameleon at 5%). The panel draws its
 * theme background at the theme's body opacity over the same blur, so the fill
 * takes that colour and opacity and the chameleon is hidden. Materials nested
 * inside keep their own tint, so a popup's tiles stay apart from it. Popups
 * are windows at status level and above, other than the status bar's own.
 * The owner may build or reset a material after the window shows, so every
 * update of a visible popup looks again.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../objc.h"
#include "popup-material.h"

/* NSStatusWindowLevel (kCGStatusWindowLevel). */
#define STATUSLEVEL 25

static CGColorRef fill;
static float opacity;
static CFMutableArrayRef tokens;
/* An NSMapTable from each changed layer, held weakly, to its own fill
 * (or kCFNull) and opacity, and from each themed window to the layer
 * holding its material. */
static id native;

static id
child(id layers, unsigned long i)
{
	return MSG1(id, layers, "objectAtIndex:", unsigned long, i);
}

static int
material(id c)
{
	static Class backdrop, chameleon;

	if (!backdrop) {
		backdrop = objc_getClass("CABackdropLayer");
		chameleon = objc_getClass("CAChameleonLayer");
	}
	return backdrop && chameleon && c &&
	    MSG(unsigned long, c, "count") == 3 &&
	    MSG1(BOOL, child(c, 0), "isKindOfClass:", Class, backdrop) &&
	    MSG(CGColorRef, child(c, 1), "backgroundColor") &&
	    !MSG(unsigned long, MSG(id, child(c, 1), "sublayers"), "count") &&
	    MSG1(BOOL, child(c, 2), "isKindOfClass:", Class, chameleon);
}

static void
set(id layer, CGColorRef color, float alpha)
{
	CGColorRef own = MSG(CGColorRef, layer, "backgroundColor");
	float was = MSG(float, layer, "opacity");
	CFNumberRef number;
	CFTypeRef values[2];
	CFArrayRef saved;

	if (was == alpha && (!color || CGColorEqualToColor(own, color)))
		return;
	if (!MSG1(id, native, "objectForKey:", id, layer)) {
		number = CFNumberCreate(NULL, kCFNumberFloatType, &was);
		values[0] = own ? (CFTypeRef)own : kCFNull;
		values[1] = number;
		saved = CFArrayCreate(NULL, values, 2, &kCFTypeArrayCallBacks);
		MSG2(void, native, "setObject:forKey:", id, (id)saved, id, layer);
		CFRelease(saved);
		CFRelease(number);
	}
	if (color)
		MSG1(void, layer, "setBackgroundColor:", CGColorRef, color);
	MSG1(void, layer, "setOpacity:", float, alpha);
}

static void
transaction(int begin)
{
	id ca = CLS("CATransaction");

	if (begin) {
		MSG(void, ca, "begin");
		MSG1(void, ca, "setDisableActions:", BOOL, YES);
	} else
		MSG(void, ca, "commit");
}

static void
apply(id window, id layer, id children)
{
	transaction(1);
	set(child(children, 1), fill, opacity);
	set(child(children, 2), NULL, 0);
	transaction(0);
	MSG2(void, native, "setObject:forKey:", id, layer, id, window);
}

static void
theme(id window)
{
	static Class bar;
	id view, root, queue, layer, children;
	unsigned long i;

	if (!bar)
		bar = objc_getClass("NSStatusBarWindow");
	if (!fill || !window || !MSG(BOOL, window, "isVisible") ||
	    MSG(long, window, "level") < STATUSLEVEL ||
	    (bar && MSG1(BOOL, window, "isKindOfClass:", Class, bar)))
		return;
	view = MSG(id, window, "contentView");
	if (!(root = MSG(id, view, "layer")))
		return;
	if ((layer = MSG1(id, native, "objectForKey:", id, window)) &&
	    material(children = MSG(id, layer, "sublayers"))) {
		apply(window, layer, children);
		return;
	}
	queue = MSG1(id, CLS("NSMutableArray"), "arrayWithObject:", id, root);
	for (i = 0; i < MSG(unsigned long, queue, "count"); i++) {
		layer = child(queue, i);
		children = MSG(id, layer, "sublayers");
		if (material(children)) {
			apply(window, layer, children);
			return;
		}
		if (children)
			MSG1(void, queue, "addObjectsFromArray:", id, children);
	}
}

void
mak4_popup_material_install(double r, double g, double b, double alpha)
{
	static const char *const names[] = {
	    "NSWindowDidChangeOcclusionStateNotification",
	    "NSWindowDidBecomeKeyNotification", "NSWindowDidUpdateNotification"};
	id center, token, windows;
	CFStringRef name;
	unsigned long i, n;

	mak4_popup_material_remove();
	fill = CGColorCreateSRGB(r, g, b, 1);
	opacity = (float)alpha;
	native = MSG(id, MSG(id, CLS("NSMapTable"),
	    "weakToStrongObjectsMapTable"), "retain");
	tokens = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	center = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
	for (i = 0; i < sizeof(names) / sizeof(*names); i++) {
		name = CFStringCreateWithCString(NULL, names[i],
		    kCFStringEncodingUTF8);
		token = MSG4(id, center, "addObserverForName:object:queue:usingBlock:",
		    id, (id)name, id, (id)0, id, (id)0, void (^)(id),
		    ^(id note) { theme(MSG(id, note, "object")); });
		CFArrayAppendValue(tokens, token);
		CFRelease(name);
	}
	windows = MSG(id, MSG(id, CLS("NSApplication"), "sharedApplication"),
	    "windows");
	n = MSG(unsigned long, windows, "count");
	for (i = 0; i < n; i++)
		theme(child(windows, i));
}

void
mak4_popup_material_remove(void)
{
	id center, keys, layer;
	CFArrayRef values;
	CFTypeRef color;
	CFIndex i, n;
	float alpha;

	if (tokens) {
		center = MSG(id, CLS("NSNotificationCenter"), "defaultCenter");
		n = CFArrayGetCount(tokens);
		for (i = 0; i < n; i++)
			MSG1(void, center, "removeObserver:", id,
			    (id)CFArrayGetValueAtIndex(tokens, i));
		CFRelease(tokens);
		tokens = NULL;
	}
	if (native) {
		transaction(1);
		keys = MSG(id, MSG(id, native, "keyEnumerator"), "allObjects");
		n = (CFIndex)MSG(unsigned long, keys, "count");
		for (i = 0; i < n; i++) {
			layer = child(keys, (unsigned long)i);
			values = (CFArrayRef)MSG1(id, native, "objectForKey:", id,
			    layer);
			if (CFGetTypeID(values) != CFArrayGetTypeID())
				continue;
			color = CFArrayGetValueAtIndex(values, 0);
			CFNumberGetValue(CFArrayGetValueAtIndex(values, 1),
			    kCFNumberFloatType, &alpha);
			MSG1(void, layer, "setBackgroundColor:", CGColorRef,
			    color == kCFNull ? NULL : (CGColorRef)color);
			MSG1(void, layer, "setOpacity:", float, alpha);
		}
		transaction(0);
		MSG(void, native, "release");
		native = 0;
	}
	if (fill)
		CGColorRelease(fill);
	fill = NULL;
}
