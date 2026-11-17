#include <ApplicationServices/ApplicationServices.h>
#include <math.h>
#include <objc/objc.h>
#include "../src/menubar/panel-material.h"
#include "../src/menubar/panel-blur.h"

#define main provider_contract_main
#include "panel-material-provider-probe.c"
#undef main

static CGImageRef step_image;

static void
complete(CFRunLoopTimerRef timer, void *info)
{
	(void)timer;
	*(int *)info = 1;
	CFRunLoopStop(CFRunLoopGetCurrent());
}

static void
pump(double seconds)
{
	int finished = 0;
	CFRunLoopTimerContext context = {0, &finished, NULL, NULL, NULL};
	CFRunLoopTimerRef timer;

	timer = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + seconds,
	    0, 0, 0, complete, &context);
	CFRunLoopAddTimer(CFRunLoopGetCurrent(), timer, kCFRunLoopCommonModes);
	while (!finished)
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, seconds, 0);
	CFRunLoopTimerInvalidate(timer);
	CFRelease(timer);
}

static void
draw_step(id self, SEL cmd, CGRect dirty)
{
	CGContextRef context;

	(void)cmd;
	(void)dirty;
	context = MSG(CGContextRef, MSG(id, CLS("NSGraphicsContext"),
	    "currentContext"), "CGContext");
	CGContextSetInterpolationQuality(context, kCGInterpolationNone);
	CGContextDrawImage(context, MSG(CGRect, self, "bounds"), step_image);
}

static id
backdrop(id layer)
{
	id children, found;
	unsigned long i, count;

	if (!strcmp(object_getClassName(layer), "CABackdropLayer"))
		return layer;
	children = MSG(id, layer, "sublayers");
	count = MSG(unsigned long, children, "count");
	for (i = 0; i < count; i++)
		if ((found = backdrop(MSG1(id, children, "objectAtIndex:",
		    unsigned long, i))))
			return found;
	return nil;
}

static id
panel(CGRect frame, long level)
{
	id window;

	window = MSG4(id, MSG(id, CLS("NSPanel"), "alloc"),
	    "initWithContentRect:styleMask:backing:defer:", CGRect, frame,
	    unsigned long, 128, unsigned long, 2, BOOL, NO);
	MSG1(void, window, "setLevel:", long, level);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, window, "setHasShadow:", BOOL, NO);
	MSG1(void, window, "setIgnoresMouseEvents:", BOOL, YES);
	return window;
}

static unsigned char *
capture(CGRect frame, size_t *width, size_t *height)
{
	CGImageRef image;
	CGColorSpaceRef colors;
	CGContextRef context;
	unsigned char *pixels;

	image = CGWindowListCreateImage(frame, kCGWindowListOptionOnScreenOnly,
	    kCGNullWindowID, kCGWindowImageBestResolution);
	if (!image)
		return NULL;
	*width = CGImageGetWidth(image);
	*height = CGImageGetHeight(image);
	pixels = calloc(*width * *height, 4);
	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(pixels, *width, *height, 8, *width * 4,
	    colors, kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(colors);
	if (!context) {
		free(pixels);
		CGImageRelease(image);
		return NULL;
	}
	CGContextDrawImage(context, CGRectMake(0, 0, *width, *height), image);
	CGContextRelease(context);
	CGImageRelease(image);
	return pixels;
}

int
main(void)
{
	void *pool;
	id lower, upper, background, native, own, base, children, child;
	id filter, filters, radius, yes, appearance;
	CGColorSpaceRef colors;
	CGContextRef context;
	CGImageRef image, mask;
	CGRect screen, lowerframe, upperframe, region;
	unsigned char pixels[600 * 300 * 4], *reference, *actual, *plain, *masked;
	unsigned char *partial_reference, *partial_actual;
	size_t x, y, i, w, h, w2, h2, count = 0, gradient = 0;
	unsigned long n;
	int difference, maximum = 0, result = 1;
	double squared = 0, blur_difference = 0, mask_squared = 0, point;
	double partial_squared = 0;
	size_t partial_count = 0;
	Method native_method;
	IMP native_original;
	Class background_class;

	CHECK(!provider_contract_main());
	pool = objc_autoreleasePoolPush();
	screen = MSG(CGRect, MSG(id, CLS("NSScreen"), "mainScreen"), "frame");
	lowerframe = CGRectMake(screen.origin.x + 30, screen.origin.y + 100, 600, 300);
	upperframe = CGRectMake(lowerframe.origin.x + 100,
	    lowerframe.origin.y + 126, 400, 48);
	region = CGRectMake(upperframe.origin.x,
	    CGRectGetMaxY(screen) - CGRectGetMaxY(upperframe), 400, 48);
	lower = panel(lowerframe, 1010);
	upper = panel(upperframe, 1011);
	for (y = 0; y < 300; y++)
		for (x = 0; x < 600; x++) {
			i = (y * 600 + x) * 4;
			pixels[i] = pixels[i + 1] = pixels[i + 2] = x < 300 ? 0 : 255;
			pixels[i + 3] = 255;
		}
	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(pixels, 600, 300, 8, 2400, colors,
	    kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(colors);
	CHECK(context);
	image = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	background_class = objc_allocateClassPair(objc_getClass("NSView"),
	    "MAK4MaterialStepView", 0);
	CHECK(background_class && class_addMethod(background_class,
	    sel_registerName("drawRect:"), (IMP)draw_step,
	    "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16"));
	objc_registerClassPair(background_class);
	background = MSG(id, MSG(id, (id)background_class, "alloc"), "init");
	MSG1(void, background, "setWantsLayer:", BOOL, YES);
	step_image = image;
	MSG1(void, lower, "setContentView:", id, background);
	MSG1(void, background, "setNeedsDisplay:", BOOL, YES);
	native = MSG1(id, MSG(id, CLS("NSVisualEffectView"), "alloc"),
	    "initWithFrame:", CGRect, CGRectMake(0, 0, 400, 48));
	MSG1(void, native, "setBlendingMode:", long, 0);
	MSG1(void, native, "setState:", long, 1);
	MSG1(void, upper, "setOpaque:", BOOL, NO);
	MSG1(void, upper, "setBackgroundColor:", id, MSG(id, CLS("NSColor"), "clearColor"));
	MSG1(void, upper, "setContentView:", id, native);
	MSG(void, lower, "orderFrontRegardless");
	pump(.2);
	plain = capture(region, &w2, &h2);
	CHECK(plain);
	CHECK(plain[(h2 / 2 * w2 + w2 / 4) * 4] < 3 &&
	    plain[(h2 / 2 * w2 + w2 * 3 / 4) * 4] > 252);
	MSG(void, upper, "orderFrontRegardless");
	pump(.4);
	base = backdrop(MSG(id, native, "layer"));
	CHECK(base);
	printf("native windowServerAware=%d enabled=%d occluded=%d\n",
	    MSG(BOOL, base, "windowServerAware"), MSG(BOOL, base, "isEnabled"),
	    MSG(BOOL, base, "disablesOccludedBackdropBlurs"));
	filter = MSG1(id, CLS("CAFilter"), "filterWithType:", id, STR("gaussianBlur"));
	radius = MSG1(id, CLS("NSNumber"), "numberWithDouble:", double,
	    mak4_panel_blur_sigma(7));
	yes = MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, YES);
	MSG2(void, filter, "setValue:forKey:", id, radius, id, STR("inputRadius"));
	MSG2(void, filter, "setValue:forKey:", id, yes, id, STR("inputNormalizeEdges"));
	filters = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, filter);
	MSG1(void, base, "setFilters:", id, filters);
	MSG1(void, base, "setScale:", double, 1);
	MSG1(void, base, "setMarginWidth:", double, 0);
	children = MSG(id, MSG(id, base, "superlayer"), "sublayers");
	for (n = 0; n < MSG(unsigned long, children, "count"); n++) {
		child = MSG1(id, children, "objectAtIndex:", unsigned long, n);
		if (child != base)
			MSG1(void, child, "setHidden:", BOOL, YES);
	}
	MSG(void, CLS("CATransaction"), "flush");
	pump(.4);
	reference = capture(region, &w, &h);
	CHECK(reference && w == w2 && h == h2);
	MSG1(void, upper, "setAlphaValue:", double, .5);
	MSG(void, CLS("CATransaction"), "flush");
	pump(.2);
	partial_reference = capture(region, &w2, &h2);
	CHECK(partial_reference && w == w2 && h == h2);
	MSG1(void, upper, "setAlphaValue:", double, 1);
	native_method = class_getInstanceMethod(objc_getClass("NSVisualEffectViewCoreUIImpl"),
	    sel_registerName("makeMaterialLayerWithParameters:appearance:"));
	CHECK(native_method);
	native_original = method_setImplementation(native_method, (IMP)material);
	native_materials = 0;
	own = MSG1(id, MSG(id, CLS("NSVisualEffectView"), "alloc"),
	    "initWithFrame:", CGRect, CGRectMake(0, 0, 400, 48));
	CHECK(mak4_panel_material_install(own));
	CHECK(mak4_panel_material_configure(own, 7, 100, NULL, CGSizeMake(400, 48), 1));
	MSG1(void, own, "setBlendingMode:", long, 0);
	MSG1(void, own, "setState:", long, 1);
	MSG1(void, upper, "setContentView:", id, own);
	MSG(void, own, "updateLayer");
	pump(.4);
	appearance = MSG1(id, CLS("NSAppearance"), "appearanceNamed:", id,
	    STR("NSAppearanceNameDarkAqua"));
	MSG1(void, own, "setAppearance:", id, appearance);
	MSG(void, own, "_resetImplIfNeeded");
	MSG(void, own, "updateLayer");
	MSG(void, CLS("CATransaction"), "flush");
	pump(.4);
	MSG1(void, upper, "setAlphaValue:", double, 0);
	pump(.1);
	MSG1(void, upper, "orderOut:", id, nil);
	pump(.1);
	MSG(void, upper, "orderFrontRegardless");
	MSG1(void, upper, "setAlphaValue:", double, 1);
	base = backdrop(MSG(id, own, "layer"));
	printf("own windowServerAware=%d enabled=%d occluded=%d\n",
	    MSG(BOOL, base, "windowServerAware"), MSG(BOOL, base, "isEnabled"),
	    MSG(BOOL, base, "disablesOccludedBackdropBlurs"));
	MSG(void, CLS("CATransaction"), "flush");
	pump(.4);
	actual = capture(region, &w2, &h2);
	CHECK(actual && w == w2 && h == h2);
	for (x = 8; x + 8 < w; x++)
		if (actual[(h / 2 * w + x) * 4] > 10 &&
		    actual[(h / 2 * w + x) * 4] < 245)
			gradient++;
	for (y = 4; y + 4 < h; y++)
		for (x = 8; x + 8 < w; x++)
			for (i = 0; i < 3; i++) {
				difference = abs(reference[(y * w + x) * 4 + i] -
				    actual[(y * w + x) * 4 + i]);
				if (difference > maximum)
					maximum = difference;
				squared += difference * difference;
				difference = abs(actual[(y * w + x) * 4 + i] -
				    plain[(y * w + x) * 4 + i]);
				blur_difference += difference * difference;
				count++;
			}
	printf("capture max=%d rms=%f versusPlain=%f gradientPixels=%zu "
	    "nativeMaterial=%u\n", maximum, sqrt(squared / count),
	    sqrt(blur_difference / count), gradient, native_materials);
	result = maximum > 3 || sqrt(squared / count) > 1 || native_materials != 0 ||
	    sqrt(blur_difference / count) < 3 || gradient < 20;
	MSG1(void, upper, "setAlphaValue:", double, .5);
	MSG(void, CLS("CATransaction"), "flush");
	pump(.2);
	partial_actual = capture(region, &w2, &h2);
	CHECK(partial_actual && w == w2 && h == h2);
	for (y = 4; y + 4 < h; y++)
		for (x = 8; x + 8 < w; x++)
			for (i = 0; i < 3; i++) {
				difference = abs(partial_reference[(y*w+x)*4+i] -
				    partial_actual[(y*w+x)*4+i]);
				partial_squared += difference * difference;
				partial_count++;
			}
	printf("partial-opacity capture rms=%f\n",
	    sqrt(partial_squared / partial_count));
	result |= sqrt(partial_squared / partial_count) > 1;
	free(partial_actual);
	free(partial_reference);
	MSG1(void, upper, "setAlphaValue:", double, 1);
	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(NULL, 400, 48, 8, 1600, colors,
	    kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(colors);
	CHECK(context);
	CGContextSetRGBFillColor(context, 1, 1, 1, 1);
	CGContextFillRect(context, CGRectMake(100, 0, 200, 48));
	mask = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	CHECK(mak4_panel_material_configure(own, 7, 100, mask,
	    CGSizeMake(400, 48), 1));
	CGImageRelease(mask);
	MSG(void, own, "_resetImplIfNeeded");
	MSG(void, own, "updateLayer");
	MSG(void, CLS("CATransaction"), "flush");
	pump(.4);
	masked = capture(region, &w2, &h2);
	CHECK(masked && w == w2 && h == h2);
	for (x = 0; x < 5; x++) {
		i = (h / 2 * w + (w - 1) * x / 4) * 4;
		printf("sample%zu plain=%u reference=%u own=%u masked=%u\n",
		    x, plain[i], reference[i], actual[i], masked[i]);
	}
	layers(MSG(id, own, "layer"), 0);
	base = MSG(id, backdrop(MSG(id, own, "layer")), "mask");
	printf("mask frame=%s center=%s\n",
	    MSG(const char *, MSG(id, MSG1(id, CLS("NSValue"), "valueWithRect:",
	    CGRect, MSG(CGRect, base, "frame")), "description"), "UTF8String"),
	    MSG(const char *, MSG(id, MSG1(id, CLS("NSValue"), "valueWithRect:",
	    CGRect, MSG(CGRect, base, "contentsCenter")), "description"), "UTF8String"));
	count = 0;
	for (y = 4; y + 4 < h; y++)
		for (x = 8; x + 8 < w; x++) {
			point = (double)x * 400 / w;
			if (fabs(point - 100) < 4 || fabs(point - 300) < 4)
				continue;
			for (i = 0; i < 3; i++) {
				difference = abs(masked[(y * w + x) * 4 + i] -
				    (point > 100 && point < 300 ?
				    reference : plain)[(y * w + x) * 4 + i]);
				mask_squared += difference * difference;
				count++;
			}
		}
	printf("mask capture rms=%f nativeMaterial=%u\n",
	    sqrt(mask_squared / count), native_materials);
	result |= sqrt(mask_squared / count) > 1 || native_materials != 0;
	free(masked);
	method_setImplementation(native_method, native_original);
	free(reference);
	free(actual);
	free(plain);
	MSG(void, upper, "close");
	MSG(void, lower, "close");
	MSG(void, upper, "release");
	MSG(void, lower, "release");
	MSG(void, native, "release");
	MSG(void, own, "release");
	MSG(void, background, "release");
	CGImageRelease(step_image);
	objc_autoreleasePoolPop(pool);
	return result;
}
