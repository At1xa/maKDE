#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"
#include "../src/menubar/image-uuid.h"
#include "../src/menubar/panel-material.h"
#include "popup-producer.h"

static CGColorRef fill;
static Class root_class, native_root;
static Method initializer;
static IMP original;
static id roots;
static unsigned presenting;

static void
reset(id self, SEL command)
{
	struct objc_super super = {self, native_root};

	if (!mak4_panel_material_owned(self))
		((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(
		    &super, command);
}

static id
rootinit(id self, SEL command, CGRect frame)
{
	struct objc_super super = {self, class_getSuperclass(native_root)};
	id view;

	if (!presenting)
		return ((id (*)(id, SEL, CGRect))original)(self, command, frame);
	view = ((id (*)(struct objc_super *, SEL, CGRect))objc_msgSendSuper)(
	    &super, command, frame);
	if (!view)
		return nil;
	if (!mak4_panel_material_install(view))
		return view;
	object_setClass(view, root_class);
	MSG1(void, roots, "addObject:", id, view);
	MSG1(void, view, "setState:", long, 1);
	MSG1(void, view, "_setSemanticContext:", long, 6);
	MSG1(void, view, "setBlendingMode:", long, 0);
	MSG1(void, view, "_setUsesMaterialPreferredAppearance:", BOOL, YES);
	MSG1(void, view, "_setMaterialCornerRadius:", double, 12);
	MSG1(void, view, "_setUseContinuousCorners:", BOOL, YES);
	MSG1(void, view, "setClipsToBounds:", BOOL, YES);
	MSG1(void, view, "setWantsLayer:", BOOL, YES);
	mak4_panel_material_configure(view, 15, 100, NULL, CGSizeZero, 1);
	mak4_panel_material_fill(view, fill);
	return view;
}

static int
admit(void)
{
	static const uint8_t appkit[] = {
		0x84, 0xd3, 0x42, 0x9a, 0x07, 0x5d, 0x36, 0x6d,
		0x95, 0xd1, 0x36, 0xb2, 0xd4, 0x4e, 0x8b, 0x5d
	};
	Method present, cocoa;
	char name[96];

	if (original)
		return 1;
	native_root = objc_getClass("NSRootMenuWindowBackgroundView");
	initializer = class_getInstanceMethod(native_root,
	    sel_registerName("initWithFrame:"));
	present = class_getInstanceMethod(objc_getClass("NSCocoaMenuImpl"),
	    sel_registerName("_popUpMenuPositioningItem:atCocoaIndex:"
	    "atLocation:inView:withPrivateFlags:appearance:"));
	cocoa = class_getInstanceMethod(objc_getClass("NSMenu"),
	    sel_registerName("_cocoaImpl"));
	if (!initializer || !present || !cocoa ||
	    strcmp(method_getTypeEncoding(initializer),
	    "@48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16") ||
	    strcmp(method_getTypeEncoding(present),
	    "B72@0:8@16Q24{CGPoint=dd}32@48Q56@64") ||
	    strcmp(method_getTypeEncoding(cocoa), "@16@0:8") ||
	    !mak4_symbol_uuid((void *)method_getImplementation(initializer),
	    appkit))
		return 0;
	snprintf(name, sizeof(name), "MAK4PopupMaterial_%lx",
	    (unsigned long)(uintptr_t)admit);
	root_class = objc_lookUpClass(name);
	if (!root_class) {
		root_class = objc_allocateClassPair(native_root, name, 0);
		if (!root_class)
			return 0;
		objc_registerClassPair(root_class);
	}
	class_replaceMethod(root_class,
	    sel_registerName("_resetImplIfNeeded"), (IMP)reset, "v16@0:8");
	roots = MSG(id, MSG(id, CLS("NSHashTable"), "weakObjectsHashTable"),
	    "retain");
	original = method_setImplementation(initializer, (IMP)rootinit);
	return 1;
}

void
mak4_popup_material_install(double r, double g, double b, double alpha)
{
	CGColorRef color = CGColorCreateSRGB(r, g, b, alpha);
	id list, view;
	unsigned long i, count;

	if (fill)
		CGColorRelease(fill);
	fill = color;
	list = MSG(id, roots, "allObjects");
	count = MSG(unsigned long, list, "count");
	for (i = 0; i < count; i++) {
		view = MSG1(id, list, "objectAtIndex:", unsigned long, i);
		mak4_panel_material_fill(view, fill);
	}
}

static void
finished(unsigned **active)
{
	--**active;
}

int
mak4_popup_material_present(id menu, id item, CGPoint point, id view)
{
	unsigned *active __attribute__((cleanup(finished))) = &presenting;
	id implementation;

	++presenting;
	if (!admit())
		return MSG3(BOOL, menu,
		    "popUpMenuPositioningItem:atLocation:inView:", id, item,
		    CGPoint, point, id, view);
	if (!fill)
		mak4_popup_material_install(.157, .157, .157, .7);
	implementation = MSG(id, menu, "_cocoaImpl");
	return ((BOOL (*)(id, SEL, id, unsigned long, CGPoint, id,
	    unsigned long, id))objc_msgSend)(implementation,
	    sel_registerName("_popUpMenuPositioningItem:atCocoaIndex:"
	    "atLocation:inView:withPrivateFlags:appearance:"), item, 0UL,
	    point, view, 8UL, nil);
}

void
mak4_popup_material_remove(void)
{
	id list = MSG(id, roots, "allObjects"), view;
	unsigned long i, count = MSG(unsigned long, list, "count");

	if (original && method_getImplementation(initializer) ==
	    (IMP)rootinit)
		method_setImplementation(initializer, original);
	for (i = 0; i < count; i++) {
		view = MSG1(id, list, "objectAtIndex:", unsigned long, i);
		object_setClass(view, native_root);
		mak4_panel_material_remove(view);
		MSG(void, view, "_resetImplIfNeeded");
		MSG1(void, view, "setNeedsDisplay:", BOOL, YES);
	}
	MSG(void, roots, "release");
	roots = nil;
	original = NULL;
	if (fill)
		CGColorRelease(fill);
	fill = NULL;
}
