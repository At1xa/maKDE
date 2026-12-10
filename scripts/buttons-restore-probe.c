#define TEST_APPKIT
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>

#include "../tests/helpers.h"
#include "probe-helpers.h"

extern id NSDeviceRGBColorSpace;

enum {
	STYLE_ALL = (1UL << 0) | (1UL << 1) | (1UL << 2) | (1UL << 3),
	BACKING_BUFFERED = 2UL
};

static id
pixels(id layer)
{
	CGSize size = MSG(CGRect, layer, "bounds").size;
	id bitmap, context;
	CGContextRef cg;
	const void *bytes;

	bitmap = ((id (*)(id, SEL, unsigned char **, long, long, long, long,
	                  BOOL, BOOL, id, long, long))objc_msgSend)(
		MSG(id, CLS("NSBitmapImageRep"), "alloc"),
		sel_registerName(
			"initWithBitmapDataPlanes:pixelsWide:pixelsHigh:"
			"bitsPerSample:samplesPerPixel:hasAlpha:isPlanar:"
			"colorSpaceName:bytesPerRow:bitsPerPixel:"),
		NULL, 64L, 64L, 8L, 4L, YES, NO, NSDeviceRGBColorSpace, 256L,
		32L);
	bitmap = MSG(id, bitmap, "autorelease");
	context = MSG1(id, CLS("NSGraphicsContext"),
	               "graphicsContextWithBitmapImageRep:", id, bitmap);
	cg = MSG(CGContextRef, context, "CGContext");
	CGContextScaleCTM(cg, 64.0 / size.width, 64.0 / size.height);
	MSG1(void, layer, "renderInContext:", CGContextRef, cg);
	bytes = MSG(const void *, bitmap, "bitmapData");
	return MSG2(id, CLS("NSData"), "dataWithBytes:length:", const void *,
	            bytes, unsigned long, 64UL * 256UL);
}

static void
check_restored(id w, id const before[3], const unsigned long tracking[3],
               const unsigned long subviews[3])
{
	unsigned i;

	MSG(void, w, "layoutIfNeeded");
	MSG(void, w, "displayIfNeeded");
	for (i = 0; i < 3; i++) {
		id b = MSG1(id, w, "standardWindowButton:", unsigned long, i);
		id p;

		MSG(void, b, "layoutSubtreeIfNeeded");
		MSG(void, b, "updateLayer");
		p = pixels(MSG(id, b, "layer"));
		CHECK(mak4_count(MSG(id, b, "trackingAreas")) == tracking[i] &&
		      mak4_count(MSG(id, b, "subviews")) == subviews[i] &&
		      MSG1(BOOL, p, "isEqual:", id, before[i]));
	}
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	id window, late, button, layer, styled;
	Method method, vp_layout = NULL;
	IMP original, vp_original = NULL;
	void *library;
	const char *(*call)(const char *, const char *);
	SEL selector = sel_registerName("updateLayerWithFrame:inView:");
	id before[3];
	unsigned long tracking[3], subviews[3], mask;
	SEL actions[3];
	id targets[3];
	CGRect frames[3];
	unsigned cycle, i;

	CHECK(argc == 3);
	test_app_init(0);
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              CGRectMake(0, 0, 300, 200), unsigned long, STYLE_ALL,
	              unsigned long, BACKING_BUFFERED, BOOL, NO);
	window = MSG(id, window, "autorelease");
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG(void, window, "layoutIfNeeded");
	MSG(void, window, "displayIfNeeded");
	method = class_getInstanceMethod(objc_getClass("_NSThemeWidgetCell"),
	                                 selector);
	CHECK(method);
	original = method_getImplementation(method);
	if (objc_getClass("NSThemeWidgetAquaduckVisualProvider")) {
		vp_layout = class_getInstanceMethod(
			objc_getClass("NSThemeWidgetAquaduckVisualProvider"),
			sel_registerName("layout"));
		CHECK(vp_layout);
		vp_original = method_getImplementation(vp_layout);
	}
	for (i = 0; i < 3; i++) {
		button = MSG1(id, window,
		              "standardWindowButton:", unsigned long, i);
		MSG1(void, button, "setWantsLayer:", BOOL, YES);
		layer = MSG(id, button, "layer");
		CHECK(button && layer);
		MSG(void, button, "layoutSubtreeIfNeeded");
		MSG(void, button, "updateLayer");
		before[i] = pixels(layer);
		tracking[i] = mak4_count(MSG(id, button, "trackingAreas"));
		subviews[i] = mak4_count(MSG(id, button, "subviews"));
		actions[i] = MSG(SEL, button, "action");
		targets[i] = MSG(id, button, "target");
		frames[i] = MSG(CGRect, button, "frame");
	}
	library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
	CHECK(library);
	call = dlsym(library, "mak4_buttons_call");
	CHECK(call);
	mask = MSG(unsigned long, window, "styleMask");
	for (cycle = 0; cycle < 8; cycle++) {
		id b0, b1, b2;

		CHECK(!strncmp(call("set", argv[2]), "PASS:", 5));
		for (i = 0; i < 3; i++) {
			button = MSG1(id, window,
			              "standardWindowButton:", unsigned long,
			              i);
			MSG(void, button, "layoutSubtreeIfNeeded");
			MSG(void, button, "updateLayer");
			layer = MSG(id, button, "layer");
			CHECK(mak4_count(MSG(id, button, "subviews")) == 0 &&
			      !MSG1(BOOL, pixels(layer), "isEqual:", id,
			            before[i]) &&
			      MSG(SEL, button, "action") == actions[i] &&
			      MSG(id, button, "target") == targets[i] &&
			      CGRectEqualToRect(MSG(CGRect, button, "frame"),
			                        frames[i]) &&
			      !MSG(BOOL, button, "isHidden") &&
			      mak4_count(MSG(id, button, "trackingAreas")) ==
			              tracking[i] + 1);
			styled = MSG(id, layer, "contents");
			MSG1(void, layer, "setContents:", id, nil);
			((void (*)(id, SEL, CGRect, id))objc_msgSend)(
				MSG(id, button, "cell"), selector,
				MSG(CGRect, button, "bounds"), button);
			CHECK(MSG(id, layer, "contents") == styled);
		}
		b0 = MSG1(id, window, "standardWindowButton:", unsigned long,
		          0);
		b1 = MSG1(id, window, "standardWindowButton:", unsigned long,
		          1);
		b2 = MSG1(id, window, "standardWindowButton:", unsigned long,
		          2);
		CHECK(MSG(id, MSG(id, b0, "layer"), "contents") !=
		              MSG(id, MSG(id, b1, "layer"), "contents") &&
		      MSG(id, MSG(id, b1, "layer"), "contents") !=
		              MSG(id, MSG(id, b2, "layer"), "contents"));
		late = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
		            "initWithContentRect:styleMask:backing:defer:",
		            CGRect, CGRectMake(0, 0, 300, 200), unsigned long,
		            mask, unsigned long, BACKING_BUFFERED, BOOL, NO);
		late = MSG(id, late, "autorelease");
		MSG1(void, late, "setReleasedWhenClosed:", BOOL, NO);
		MSG(void, late, "layoutIfNeeded");
		for (i = 0; i < 3; i++) {
			id wb = MSG1(id, window,
			             "standardWindowButton:", unsigned long,
			             i);

			button = MSG1(id, late,
			              "standardWindowButton:", unsigned long,
			              i);
			MSG(void, button, "layoutSubtreeIfNeeded");
			MSG(void, button, "updateLayer");
			CHECK(mak4_count(MSG(id, button, "subviews")) == 0 &&
			      MSG(id, MSG(id, button, "layer"), "contents") ==
			              MSG(id, MSG(id, wb, "layer"),
			                  "contents"));
		}
		CHECK(!strncmp(call("restore", ""), "PASS:", 5) &&
		      method_getImplementation(method) == original &&
		      (!vp_layout ||
		       method_getImplementation(vp_layout) == vp_original));
		check_restored(window, before, tracking, subviews);
		check_restored(late, before, tracking, subviews);
		MSG(void, late, "close");
	}
	CHECK(dlclose(library) == 0);
	test_pump_runloop_until(NULL, NULL, 1.3);
	CHECK(!probe_dyld_mapped(argv[1]));
	for (cycle = 0; cycle < 4; cycle++) {
		library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
		CHECK(library);
		call = dlsym(library, "mak4_buttons_call");
		CHECK(call);
		CHECK(!strncmp(call("set", argv[2]), "PASS:", 5));
		for (i = 0; i < 3; i++) {
			button = MSG1(id, window,
			              "standardWindowButton:", unsigned long,
			              i);
			MSG(void, button, "layoutSubtreeIfNeeded");
			MSG(void, button, "updateLayer");
			CHECK(MSG(id, MSG(id, button, "layer"), "contents") &&
			      mak4_count(MSG(id, button, "subviews")) == 0 &&
			      mak4_count(MSG(id, button, "trackingAreas")) ==
			              tracking[i] + 1);
		}
		CHECK(!strncmp(call("restore", ""), "PASS:", 5) &&
		      dlclose(library) == 0);
		test_pump_runloop_until(NULL, NULL, 1.3);
		CHECK(!probe_dyld_mapped(argv[1]));
	}
	MSG(void, window, "close");
	puts("PASS: eight update cycles and four image reloads preserve "
	     "native actions, frames, pixels and tracking areas; both render "
	     "paths replace button contents");
	objc_autoreleasePoolPop(pool);
	return 0;
}
