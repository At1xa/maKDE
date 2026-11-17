#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"
#include "../scripts/popup-producer.h"
#include "../src/menubar/panel-material.h"

#define CHECK(e) do { if (!(e)) { \
	fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #e); \
	failed = 1; \
} } while (0)

static id menu, root;
static unsigned native_materials, seen, glass_windows;
static int failed;
static CGColorRef color;

struct parameters {
	long long material, blending;
	double radius;
	unsigned char flags[8];
};

static id
material(id self, SEL cmd, struct parameters p, id appearance)
{
	(void)self; (void)cmd; (void)p; (void)appearance;
	native_materials++;
	return nil;
}

static void
findroot(id view)
{
	id list;
	unsigned long i, count;

	if (MSG1(BOOL, view, "isKindOfClass:", Class,
	    objc_getClass("NSRootMenuWindowBackgroundView"))) {
		if (root)
			CFRelease(root);
		root = (id)CFRetain(view);
		seen++;
		CHECK(mak4_panel_material_owned(view));
		MSG(void, view, "updateLayer");
		list = MSG(id, MSG(id, view, "layer"), "sublayers");
		CHECK(MSG(unsigned long, list, "count") == 2);
		if (MSG(unsigned long, list, "count") == 2) {
			id tint = MSG1(id, list, "objectAtIndex:", unsigned long, 1);
			CHECK(CGColorEqualToColor(color,
			    MSG(CGColorRef, tint, "backgroundColor")));
		}
	}
	list = MSG(id, view, "subviews");
	count = MSG(unsigned long, list, "count");
	for (i = 0; i < count; i++)
		findroot(MSG1(id, list, "objectAtIndex:", unsigned long, i));
}

static void
inspect(CFRunLoopTimerRef timer, void *context)
{
	id windows, window;
	unsigned long i, count;

	(void)timer; (void)context;
	windows = MSG(id, MSG(id, CLS("NSApplication"), "sharedApplication"),
	    "windows");
	count = MSG(unsigned long, windows, "count");
	for (i = 0; i < count; i++) {
		window = MSG1(id, windows, "objectAtIndex:", unsigned long, i);
		if (!MSG(BOOL, window, "isVisible"))
			continue;
		if (strstr(object_getClassName(window), "GlassEffectWindow"))
			glass_windows++;
		findroot(MSG(id, window, "contentView"));
	}
	MSG(void, menu, "cancelTrackingWithoutAnimation");
}

int
main(void)
{
	void *pool;
	id app;
	Class bases[2];
	Method methods[2];
	IMP originals[2];
	CFRunLoopTimerRef timer;
	CFRunLoopTimerContext context = {0};
	unsigned i, cycle;

	pool = objc_autoreleasePoolPush();
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(void, app, "setActivationPolicy:", long, 2);
	bases[0] = objc_getClass("NSVisualEffectViewCoreUIImpl");
	bases[1] = objc_getClass("NSVisualEffectViewColorMatrixImpl");
	for (i = 0; i < 2; i++) {
		methods[i] = class_getInstanceMethod(bases[i], sel_registerName(
		    "makeMaterialLayerWithParameters:appearance:"));
		CHECK(methods[i]);
		originals[i] = method_setImplementation(methods[i], (IMP)material);
	}
	color = CGColorCreateSRGB(.25, .5, .75, .7);
	for (cycle = 0; cycle < 4; cycle++) {
		menu = MSG(id, CLS("NSMenu"), "new");
		MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
		    STR("Material probe"), SEL, NULL, id, STR(""));
		mak4_popup_material_install(.25, .5, .75, .7);
		timer = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + .05,
		    0, 0, 0, inspect, &context);
		CFRunLoopAddTimer(CFRunLoopGetMain(), timer,
		    CFSTR("NSEventTrackingRunLoopMode"));
		CFRunLoopAddTimer(CFRunLoopGetMain(), timer, kCFRunLoopCommonModes);
		mak4_popup_material_present(menu, nil, CGPointMake(150, 150), nil);
		CFRunLoopTimerInvalidate(timer);
		CFRelease(timer);
		CHECK(seen > cycle && !glass_windows && !native_materials);
		mak4_popup_material_remove();
		CHECK(!mak4_panel_material_owned(root));
		CHECK(object_getClass(root) ==
		    objc_getClass("NSRootMenuWindowBackgroundView"));
		CFRelease(root);
		root = nil;
		MSG(void, menu, "release");
	}
	for (i = 0; i < 2; i++)
		method_setImplementation(methods[i], originals[i]);
	CGColorRelease(color);
	objc_autoreleasePoolPop(pool);
	printf("roots=%u glassWindows=%u nativeBuilders=%u\n", seen,
	    glass_windows, native_materials);
	return failed;
}
