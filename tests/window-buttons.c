#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>

#include "helpers.h"
#include "../src/objc.h"

extern id NSDeviceRGBColorSpace;

enum {
	STYLE_ALL = (1UL << 0) | (1UL << 1) | (1UL << 2) | (1UL << 3),
	BACKING_BUFFERED = 2UL
};

static int
dyld_mapped(const char *path)
{
	uint32_t i, n = _dyld_image_count();

	for (i = 0; i < n; i++)
		if (!strcmp(_dyld_get_image_name(i), path))
			return 1;
	return 0;
}

static int
is_unmapped(void *ctx)
{
	return !dyld_mapped((const char *)ctx);
}

static double
unmap_timeout_s(void)
{
	const char *v = getenv("MKD_UNLOAD_DELAY_MS");
	char *end = NULL;
	long ms = 1000;
	double delay_s;

	if (v && *v) {
		ms = strtol(v, &end, 10);
		if (end == v || *end)
			ms = 1000;
		else if (ms < 1)
			ms = 1;
		else if (ms > 1000)
			ms = 1000;
	}
	delay_s = (double)ms / 1000.0;
	return delay_s < 0.25 ? 1.0 : delay_s * 2.0;
}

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

static double
mean_luma(id data)
{
	const unsigned char *p = MSG(const unsigned char *, data, "bytes");
	unsigned long n = MSG(unsigned long, data, "length"), i, opaque = 0;
	double sum = 0.0;

	for (i = 0; i + 3 < n; i += 4) {
		if (p[i + 3] < 200)
			continue;
		sum += 0.2126 * p[i] + 0.7152 * p[i + 1] + 0.0722 * p[i + 2];
		opaque++;
	}
	return opaque ? sum / (double)opaque : 0.0;
}

static void
check_appearance_polarity(id win)
{
	id btn, lyr, lt_app, dk_app, lt_c, dk_c, lt_px, dk_px;

	lt_app = MSG1(id, CLS("NSAppearance"), "appearanceNamed:", id,
	              STR("NSAppearanceNameAqua"));
	dk_app = MSG1(id, CLS("NSAppearance"), "appearanceNamed:", id,
	              STR("NSAppearanceNameDarkAqua"));
	CHECK(lt_app && dk_app);
	btn = MSG1(id, win, "standardWindowButton:", unsigned long, 0UL);
	lyr = MSG(id, btn, "layer");
	MSG1(void, win, "setAppearance:", id, lt_app);
	MSG(void, btn, "layoutSubtreeIfNeeded");
	MSG(void, btn, "updateLayer");
	lt_c = MSG(id, lyr, "contents");
	lt_px = pixels(lyr);
	MSG1(void, win, "setAppearance:", id, dk_app);
	MSG(void, btn, "layoutSubtreeIfNeeded");
	MSG(void, btn, "updateLayer");
	dk_c = MSG(id, lyr, "contents");
	dk_px = pixels(lyr);
	CHECK(lt_c && dk_c && lt_c != dk_c);
	CHECK(!MSG1(BOOL, lt_px, "isEqual:", id, dk_px));
	CHECK(mean_luma(lt_px) > mean_luma(dk_px) + 30.0);
	MSG1(void, win, "setAppearance:", id, nil);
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
		CHECK(mkd_count(MSG(id, b, "trackingAreas")) == tracking[i] &&
		      mkd_count(MSG(id, b, "subviews")) == subviews[i] &&
		      MSG1(BOOL, p, "isEqual:", id, before[i]));
	}
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	char lib_path[PATH_MAX];
	id window, late, button, layer, styled;
	Method method, vp_layout = NULL, ab_layout = NULL;
	IMP original, vp_original = NULL, ab_original = NULL;
	void *library;
	const char *(*call)(const char *, const char *);
	SEL selector = sel_registerName("updateLayerWithFrame:inView:");
	id before[3];
	unsigned long tracking[3], subviews[3], mask;
	SEL actions[3];
	id targets[3];
	CGRect frames[3];
	double timeout_s;
	unsigned cycle, i;

	CHECK(argc == 3 && realpath(argv[1], lib_path));
	timeout_s = unmap_timeout_s();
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
	if (objc_getClass("NSThemeWidgetAppearanceBasedVisualProvider")) {
		ab_layout = class_getInstanceMethod(
			objc_getClass(
				"NSThemeWidgetAppearanceBasedVisualProvider"),
			sel_registerName("layout"));
		CHECK(ab_layout);
		ab_original = method_getImplementation(ab_layout);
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
		tracking[i] = mkd_count(MSG(id, button, "trackingAreas"));
		subviews[i] = mkd_count(MSG(id, button, "subviews"));
		actions[i] = MSG(SEL, button, "action");
		targets[i] = MSG(id, button, "target");
		frames[i] = MSG(CGRect, button, "frame");
	}
	library = dlopen(lib_path, RTLD_NOW | RTLD_LOCAL);
	CHECK(library);
	call = (const char *(*)(const char *, const char *))dlsym(
		library, "mkd_buttons_call");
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
			CHECK(mkd_count(MSG(id, button, "subviews")) == 0 &&
			      !MSG1(BOOL, pixels(layer), "isEqual:", id,
			            before[i]) &&
			      MSG(SEL, button, "action") == actions[i] &&
			      MSG(id, button, "target") == targets[i] &&
			      CGRectEqualToRect(MSG(CGRect, button, "frame"),
			                        frames[i]) &&
			      !MSG(BOOL, button, "isHidden") &&
			      mkd_count(MSG(id, button, "trackingAreas")) ==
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
			CHECK(mkd_count(MSG(id, button, "subviews")) == 0 &&
			      MSG(id, MSG(id, button, "layer"), "contents") ==
			              MSG(id, MSG(id, wb, "layer"),
			                  "contents"));
		}
		if (cycle == 0)
			check_appearance_polarity(late);
		CHECK(!strncmp(call("restore", ""), "PASS:", 5) &&
		      method_getImplementation(method) == original &&
		      (!vp_layout ||
		       method_getImplementation(vp_layout) == vp_original) &&
		      (!ab_layout ||
		       method_getImplementation(ab_layout) == ab_original));
		check_restored(window, before, tracking, subviews);
		check_restored(late, before, tracking, subviews);
		MSG(void, late, "close");
	}
	CHECK(dlclose(library) == 0);
	CHECK(test_pump_runloop_until(is_unmapped, lib_path, timeout_s));
	for (cycle = 0; cycle < 4; cycle++) {
		library = dlopen(lib_path, RTLD_NOW | RTLD_LOCAL);
		CHECK(library);
		call = (const char *(*)(const char *, const char *))dlsym(
			library, "mkd_buttons_call");
		CHECK(call);
		CHECK(!strncmp(call("set", argv[2]), "PASS:", 5));
		for (i = 0; i < 3; i++) {
			button = MSG1(id, window,
			              "standardWindowButton:", unsigned long,
			              i);
			MSG(void, button, "layoutSubtreeIfNeeded");
			MSG(void, button, "updateLayer");
			CHECK(MSG(id, MSG(id, button, "layer"), "contents") &&
			      mkd_count(MSG(id, button, "subviews")) == 0 &&
			      mkd_count(MSG(id, button, "trackingAreas")) ==
			              tracking[i] + 1);
		}
		CHECK(!strncmp(call("restore", ""), "PASS:", 5) &&
		      dlclose(library) == 0);
		CHECK(test_pump_runloop_until(is_unmapped, lib_path,
		                              timeout_s));
	}
	MSG(void, window, "close");
	puts("PASS: eight update cycles and four image reloads preserve "
	     "native actions, frames, pixels and tracking areas; both render "
	     "paths replace button contents");
	objc_autoreleasePoolPop(pool);
	return 0;
}
