#include "helpers.h"
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../src/objc.h"
#include "../src/menubar/panel-geometry.h"
#include "../src/menubar/surface.h"

struct parameters {
	long long material, blending;
	double radius;
	unsigned char flags[8];
};

static unsigned native_materials, providers_destroyed, resources_destroyed;
static char resource_key;

static void
destroy_provider(id self, SEL cmd)
{
	struct objc_super super = { self, class_getSuperclass(
						  object_getClass(self)) };
	providers_destroyed++;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static void
destroy_resource(id self, SEL cmd)
{
	struct objc_super super = { self, class_getSuperclass(
						  object_getClass(self)) };
	resources_destroyed++;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static void
watch_resource(id object)
{
	Class sentinel = objc_getClass("MAK4MaterialResourceSentinel");
	id value;

	if (!sentinel) {
		sentinel = objc_allocateClassPair(
			objc_getClass("NSObject"),
			"MAK4MaterialResourceSentinel", 0);
		CHECK(sentinel &&
		      class_addMethod(sentinel, sel_registerName("dealloc"),
		                      (IMP)destroy_resource, "v16@0:8"));
		objc_registerClassPair(sentinel);
	}
	value = MSG(id, (id)sentinel, "new");
	objc_setAssociatedObject(object, &resource_key, value,
	                         OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	MSG(void, value, "release");
}

static id
native_make(id self, SEL cmd, struct parameters parameters, id appearance)
{
	(void)self;
	(void)cmd;
	(void)parameters;
	(void)appearance;
	native_materials++;
	return nil;
}

static id
only_backdrop(id view)
{
	id root = MSG(id, view, "layer"),
	   children = MSG(id, root, "sublayers"), backdrop;

	CHECK(MSG(unsigned long, children, "count") == 1);
	backdrop = MSG1(id, children, "objectAtIndex:", unsigned long, 0);
	CHECK(!strcmp(object_getClassName(backdrop), "CABackdropLayer") &&
	      !MSG(BOOL, backdrop, "isHidden") &&
	      MSG(BOOL, backdrop, "windowServerAware") &&
	      !strcmp(MSG(const char *, MSG(id, backdrop, "groupName"),
	                  "UTF8String"),
	              "NSCGSWindowBehindWindowCaptureBackdropGroup") &&
	      !strcmp(MSG(const char *, MSG(id, backdrop, "groupNamespace"),
	                  "UTF8String"),
	              "hostingNamespacedContext"));
	return backdrop;
}

int
main(void)
{
	static const char *classes[] = {
		"NSVisualEffectViewCoreUIImpl",
		"NSVisualEffectViewColorMatrixImpl",
		"NSVisualEffectViewDesignLibraryImpl"
	};
	struct mak4_contrast sat150 = { 1, 1.0, 1.0, 1.5 };
	struct mak4_contrast oxygen = { 1, 0.3, 0.5, 1.9 };
	struct mak4_contrast off = { 0, 1.0, 1.0, 1.0 };
	struct mak4_contrast ident = { 1, 1.0, 1.0, 1.0 };
	struct mak4_color_matrix cm, sm;
	void *pool = objc_autoreleasePoolPush();
	id view, stock, backdrop, list, appearance, image, owner, flt;
	Method methods[3];
	IMP originals[3];
	CGColorSpaceRef colors;
	CGContextRef context;
	CGImageRef mask;
	CGRect frame;
	unsigned i;

	CHECK(mak4_panel_contrast_is_identity(off) &&
	      mak4_panel_contrast_is_identity(ident) &&
	      !mak4_panel_contrast_is_identity(sat150) &&
	      !mak4_panel_contrast_is_identity(oxygen));
	cm = mak4_panel_contrast_matrix(0.3, 0.5, 1.9);
	CHECK(fabsf(cm.m[0] - (float)(0.5 * 0.3 * (-0.9 * 0.2126 + 1.9))) <
	              1e-6f &&
	      fabsf(cm.m[3] - 0.175f) < 1e-6f && cm.m[4] == 0.0f &&
	      fabsf(cm.m[8] - 0.175f) < 1e-6f &&
	      fabsf(cm.m[13] - 0.175f) < 1e-6f && cm.m[18] == 1.0f &&
	      cm.m[19] == 0.0f);
	sm = mak4_panel_saturation_matrix(1.5);
	cm = mak4_panel_contrast_matrix(1.0, 1.0, 1.5);
	CHECK(memcmp(&sm, &cm, sizeof(sm)) == 0);

	MSG(id, CLS("NSApplication"), "sharedApplication");
	stock = MSG(id, CLS("NSVisualEffectView"), "new");
	MSG1(void, stock, "setWantsLayer:", BOOL, YES);
	MSG(void, stock, "updateLayer");
	CHECK(!mak4_panel_material_install(stock));
	MSG(void, stock, "release");
	for (i = 0; i < 3; i++) {
		methods[i] = class_getInstanceMethod(
			objc_getClass(classes[i]),
			sel_registerName("makeMaterialLayerWithParameters:"
			                 "appearance:"));
		CHECK(methods[i]);
		originals[i] =
			method_setImplementation(methods[i], (IMP)native_make);
	}
	view = MSG(id, CLS("NSVisualEffectView"), "new");
	CHECK(mak4_panel_material_install(view) &&
	      mak4_panel_material_install(view) &&
	      mak4_panel_material_owned(view));
	owner = object_getIvar(
		view, class_getInstanceVariable(
			      objc_getClass("NSVisualEffectView"), "_impl"));
	CHECK(class_addMethod(object_getClass(owner),
	                      sel_registerName("dealloc"),
	                      (IMP)destroy_provider, "v16@0:8"));
	MSG1(void, view, "setWantsLayer:", BOOL, YES);
	CHECK(mak4_panel_material_configure(view, 5, sat150, NULL,
	                                    CGSizeMake(120, 48), 1));
	MSG(void, view, "updateLayer");
	backdrop = only_backdrop(view);
	watch_resource(backdrop);
	list = MSG(id, backdrop, "filters");
	CHECK(MSG(unsigned long, list, "count") == 2);
	flt = MSG1(id, list, "objectAtIndex:", unsigned long, 0);
	CHECK(!strcmp(MSG(const char *, MSG(id, flt, "type"), "UTF8String"),
	              "gaussianBlur") &&
	      !strcmp(MSG(const char *, MSG(id, flt, "name"), "UTF8String"),
	              "mak4.panel.kawase"));
	CHECK(mak4_panel_material_configure(view, 5, sat150, NULL,
	                                    CGSizeMake(120, 48), 1) &&
	      MSG(id, backdrop, "filters") == list);
	colors = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	context = CGBitmapContextCreate(NULL, 20, 20, 8, 80, colors,
	                                kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(colors);
	CHECK(context);
	CGContextSetRGBFillColor(context, 1, 1, 1, 1);
	CGContextFillRect(context, CGRectMake(0, 0, 10, 20));
	mask = CGBitmapContextCreateImage(context);
	CGContextRelease(context);
	image = MSG2(id, MSG(id, CLS("NSImage"), "alloc"),
	             "initWithCGImage:size:", CGImageRef, mask, CGSize,
	             CGSizeMake(20, 20));
	MSG1(void, view, "setMaskImage:", id, image);
	MSG(void, image, "release");
	for (i = 0; i < 12; i++) {
		frame = CGRectMake(0, 0, 120 + i, 48 + i);
		MSG1(void, view, "setFrame:", CGRect, frame);
		MSG1(void, view, "setBlendingMode:", long, i % 2);
		MSG1(void, view, "setState:", long, i % 2);
		appearance =
			MSG1(id, CLS("NSAppearance"), "appearanceNamed:", id,
			     STR(i % 2 ? "NSAppearanceNameDarkAqua" :
			                 "NSAppearanceNameAqua"));
		MSG1(void, view, "setAppearance:", id, appearance);
		MSG(void, view, "_resetImplIfNeeded");
		CHECK(mak4_panel_material_configure(view, 5, sat150, mask,
		                                    frame.size, 1));
		MSG(void, view, "updateLayer");
		CHECK(mak4_panel_material_owned(view) &&
		      only_backdrop(view) == backdrop &&
		      MSG(id, backdrop, "filters") == list &&
		      CGRectEqualToRect(MSG(CGRect, backdrop, "frame"),
		                        frame) &&
		      MSG(id, backdrop, "mask"));
	}
	watch_resource(MSG(id, backdrop, "mask"));
	CHECK(mak4_panel_material_configure(view, 0, oxygen, NULL,
	                                    CGSizeMake(120, 48), 1));
	list = MSG(id, backdrop, "filters");
	CHECK(MSG(unsigned long, list, "count") == 1);
	flt = MSG1(id, list, "objectAtIndex:", unsigned long, 0);
	CHECK(!strcmp(MSG(const char *, MSG(id, flt, "type"), "UTF8String"),
	              "colorMatrix"));
	CHECK(mak4_panel_material_configure(view, 5, off, NULL,
	                                    CGSizeMake(120, 48), 1));
	list = MSG(id, backdrop, "filters");
	CHECK(MSG(unsigned long, list, "count") == 1);
	flt = MSG1(id, list, "objectAtIndex:", unsigned long, 0);
	CHECK(!strcmp(MSG(const char *, MSG(id, flt, "type"), "UTF8String"),
	              "gaussianBlur") &&
	      !strcmp(MSG(const char *, MSG(id, flt, "name"), "UTF8String"),
	              "mak4.panel.kawase"));
	CHECK(!native_materials &&
	      mak4_panel_material_configure(view, 0, off, NULL,
	                                    CGSizeMake(120, 48), 1) &&
	      !MSG(unsigned long, MSG(id, backdrop, "filters"), "count"));
	MSG(void, view, "release");
	for (i = 0; i < 3; i++)
		method_setImplementation(methods[i], originals[i]);
	objc_autoreleasePoolPop(pool);
	CHECK(providers_destroyed == 1);
	for (i = 0; i < 10 && resources_destroyed < 2; i++) {
		pool = objc_autoreleasePoolPush();
		MSG(void, CLS("CATransaction"), "flush");
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, .01, 0);
		objc_autoreleasePoolPop(pool);
	}
	printf("disposed providers=%u resources=%u\n", providers_destroyed,
	       resources_destroyed);
	CHECK(resources_destroyed == 2);

	pool = objc_autoreleasePoolPush();
	view = MSG(id, CLS("NSVisualEffectView"), "new");
	CHECK(mak4_panel_material_install(view));
	CHECK(mak4_panel_material_configure(view, 5, sat150, mask,
	                                    CGSizeMake(140, 48), 1));
	CHECK(MSG(id, view, "layer") != nil);
	backdrop = only_backdrop(view);
	CHECK(CGRectEqualToRect(MSG(CGRect, backdrop, "frame"),
	                        CGRectMake(0, 0, 140, 48)));
	CHECK(mak4_panel_material_configure(view, 5, sat150, mask,
	                                    CGSizeMake(220, 56), 1));
	CHECK(CGRectEqualToRect(MSG(CGRect, backdrop, "frame"),
	                        CGRectMake(0, 0, 220, 56)));
	CHECK(CGRectEqualToRect(
		MSG(CGRect, MSG(id, backdrop, "mask"), "frame"),
		CGRectMake(0, 0, 220, 56)));
	CHECK(mak4_panel_material_configure(view, 5, sat150, NULL,
	                                    CGSizeMake(180, 48), 1));
	CHECK(!MSG(id, backdrop, "mask") &&
	      CGRectEqualToRect(MSG(CGRect, backdrop, "frame"),
	                        CGRectMake(0, 0, 180, 48)));
	CGImageRelease(mask);
	MSG(void, view, "release");
	objc_autoreleasePoolPop(pool);
	CHECK(providers_destroyed == 2);
	puts("PASS: owned material survives geometry, appearance, mask and "
	     "state changes without native production");
	return 0;
}
