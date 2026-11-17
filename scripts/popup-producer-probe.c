#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "../src/objc.h"

#include "../src/menubar/panel-material.h"
static id menu;
static unsigned installed, failed;
static Class owned_root;
static void reset(id self, SEL cmd) {
 if (!mak4_panel_material_owned(self)) {
 struct objc_super super={self, class_getSuperclass(owned_root)};
 ((void (*)(struct objc_super *,SEL))objc_msgSendSuper)(&super,cmd);
 }
}
static id
rootinit(id self, SEL cmd, CGRect frame)
{
	struct objc_super super = {self,
	    class_getSuperclass(objc_getClass("NSRootMenuWindowBackgroundView"))};
	id view = ((id (*)(struct objc_super *, SEL, CGRect))objc_msgSendSuper)(
	    &super, cmd, frame);
	if (!view)
		return nil;
	if (!mak4_panel_material_install(view)) {
		failed++;
		return view;
	}
	installed++;
 object_setClass(view, owned_root);
	MSG1(void, view, "setState:", long, 1);
	MSG1(void, view, "_setSemanticContext:", long, 6);
	MSG1(void, view, "setBlendingMode:", long, 0);
	MSG1(void, view, "_setUsesMaterialPreferredAppearance:", BOOL, YES);
	MSG1(void, view, "_setMaterialCornerRadius:", double, 12);
	MSG1(void, view, "_setUseContinuousCorners:", BOOL, YES);
	MSG1(void, view, "setClipsToBounds:", BOOL, YES);
	MSG1(void, view, "setWantsLayer:", BOOL, YES);
	mak4_panel_material_configure(view, 15, 100, NULL, CGSizeZero, 1);
	return view;
}


static void
views(id view, unsigned depth)
{
	Ivar field = class_getInstanceVariable(
	    objc_getClass("NSVisualEffectView"), "_impl");
	id list, child, own;
	unsigned long i, count;

	if (!view || depth > 16)
		return;
	printf("%*s%s", depth * 2, "", object_getClassName(view));
	if (MSG1(BOOL, view, "isKindOfClass:", Class,
	    objc_getClass("NSVisualEffectView"))) {
		own = object_getIvar(view, field);
		printf(" material=%ld impl=%s", MSG(long, view, "material"),
		    own ? object_getClassName(own) : "nil");
	}
	putchar('\n');
	list = MSG(id, view, "subviews");
	count = MSG(unsigned long, list, "count");
	for (i = 0; i < count; i++) {
		child = MSG1(id, list, "objectAtIndex:", unsigned long, i);
		views(child, depth + 1);
	}
}

static void
inspect(CFRunLoopTimerRef timer, void *context)
{
	id list, window;
	unsigned long i, count;

	(void)timer;
	(void)context;
	list = MSG(id, MSG(id, CLS("NSApplication"), "sharedApplication"),
	    "windows");
	count = MSG(unsigned long, list, "count");
	for (i = 0; i < count; i++) {
		window = MSG1(id, list, "objectAtIndex:", unsigned long, i);
		printf("window %s visible=%d level=%ld\n", object_getClassName(window),
		    MSG(BOOL, window, "isVisible"), MSG(long, window, "level"));
		views(MSG(id, window, "contentView"), 0);
	}
	MSG(void, menu, "cancelTrackingWithoutAnimation");
}

int
main(void)
{
	void *pool;
	id app;
	CFRunLoopTimerRef timer;
	CFRunLoopTimerContext context = {0};

	pool = objc_autoreleasePoolPush();
	app = MSG(id, CLS("NSApplication"), "sharedApplication");
	MSG1(void, app, "setActivationPolicy:", long, 2);
	owned_root=objc_allocateClassPair(objc_getClass("NSRootMenuWindowBackgroundView"), "MAK4OwnedMenuRootProbe",0);
 class_addMethod(owned_root,sel_registerName("_resetImplIfNeeded"),(IMP)reset,"v16:8");
 objc_registerClassPair(owned_root);
 Method root = class_getInstanceMethod(objc_getClass("NSRootMenuWindowBackgroundView"),
	    sel_registerName("initWithFrame:"));
	IMP before = method_setImplementation(root, (IMP)rootinit);
	menu = MSG(id, CLS("NSMenu"), "new");
	MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	    STR("Material probe"), SEL, NULL, id, STR(""));
	timer = CFRunLoopTimerCreate(NULL, CFAbsoluteTimeGetCurrent() + .05,
	    0, 0, 0, inspect, &context);
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer, kCFRunLoopCommonModes);
	CFRunLoopAddTimer(CFRunLoopGetMain(), timer,
	    CFSTR("NSEventTrackingRunLoopMode"));
	BOOL popped=((BOOL (*)(id, SEL, id, unsigned long, CGPoint, id, unsigned long, id))objc_msgSend)(MSG(id, menu, "_cocoaImpl"), sel_registerName("_popUpMenuPositioningItem:atCocoaIndex:atLocation:inView:withPrivateFlags:appearance:"), nil, 0UL, CGPointMake(150, 150), nil, 8UL, nil);printf("popped=%d\n",popped);
	printf("owned roots=%u failed=%u\n", installed, failed);
	method_setImplementation(root, before);
	CFRunLoopTimerInvalidate(timer);
	CFRelease(timer);
	MSG(void, menu, "release");
	objc_autoreleasePoolPop(pool);
	return 0;
}
