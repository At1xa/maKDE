#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGGeometry.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <pthread.h>
#include <string.h>

#include "status-contract.h"
#include "status-model.h"
#include "status-model-layout.h"

static Method awake;
static IMP original;
static int termination;
static Method visibility;
static IMP originalvisibility;
static const void *contextkey;
static const void *rootkey;
static const void *containerkey, *framekey;
static const void *scalekey, *appearancekey;

static id
object(id value, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
}

void
mak4_status_model_detach(void *window)
{
	id root, container;
	CFDataRef saved;
	CGRect frame;

	if (!contextkey)
		return;
	root = objc_getAssociatedObject(window, rootkey);
	container = objc_getAssociatedObject(window, containerkey);
	objc_setAssociatedObject(window, contextkey, nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	if (root)
		((void (*)(id, SEL))objc_msgSend)(root,
		    sel_registerName("removeFromSuperview"));
	if (container)
		((void (*)(id, SEL))objc_msgSend)(container,
		    sel_registerName("removeFromSuperview"));
	objc_setAssociatedObject(window, rootkey, nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	objc_setAssociatedObject(window, containerkey, nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	saved = (CFDataRef)objc_getAssociatedObject(window, framekey);
	if (saved) {
		CFDataGetBytes(saved, CFRangeMake(0, sizeof(frame)),
		    (UInt8 *)&frame);
		objc_setAssociatedObject(window, framekey, nil,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
		((void (*)(id, SEL, CGRect, signed char))objc_msgSend)(window,
		    sel_registerName("setFrame:display:"), frame, 0);
	}
}

static void
notify_subtree(id view, SEL selector)
{
	CFArrayRef children;
	CFIndex i;

	if (!view)
		return;
	if (((signed char (*)(id, SEL, SEL))objc_msgSend)(view,
	    sel_registerName("respondsToSelector:"), selector))
		((void (*)(id, SEL))objc_msgSend)(view, selector);
	children = (CFArrayRef)object(view, "subviews");
	for (i = 0; children && i < CFArrayGetCount(children); i++)
		notify_subtree((id)CFArrayGetValueAtIndex(children, i),
		    selector);
}

static double
screen_scale_for(CGRect slot)
{
	CFArrayRef screens;
	CFIndex i;
	id screen, best = nil;
	CGRect inter;
	double area, largest = 0;

	screens = (CFArrayRef)object((id)objc_getClass("NSScreen"), "screens");
	for (i = 0; screens && i < CFArrayGetCount(screens); i++) {
		screen = (id)CFArrayGetValueAtIndex(screens, i);
		inter = CGRectIntersection(slot,
		    ((CGRect (*)(id, SEL))objc_msgSend)(screen,
		    sel_registerName("frame")));
		if (CGRectIsNull(inter))
			continue;
		area = inter.size.width * inter.size.height;
		if (area > largest) {
			largest = area;
			best = screen;
		}
	}
	if (!best)
		return 0;
	return ((double (*)(id, SEL))objc_msgSend)(best,
	    sel_registerName("backingScaleFactor"));
}

void
mak4_status_model_place(void *window, double x, double y,
    double width, double height)
{
	id root, container, prevscale, prevapp, curapp;
	CGRect frame, target;
	double scale;

	if (!mak4_status_model_context(window))
		return;
	root = objc_getAssociatedObject(window, rootkey);
	container = objc_getAssociatedObject(window, containerkey);
	target = CGRectMake(x, y, width, height);
	frame = ((CGRect (*)(id, SEL))objc_msgSend)(window,
	    sel_registerName("frame"));
	if (!CGRectEqualToRect(frame, target))
		((void (*)(id, SEL, CGRect, signed char))objc_msgSend)(window,
		    sel_registerName("setFrame:display:"), target, 0);
	frame = ((CGRect (*)(id, SEL))objc_msgSend)(root,
	    sel_registerName("frame"));
	frame.origin.x = (width - frame.size.width) / 2;
	frame.origin.y = (height - frame.size.height) / 2;
	if (!CGRectEqualToRect(frame,
	    ((CGRect (*)(id, SEL))objc_msgSend)(container,
	        sel_registerName("frame"))))
		((void (*)(id, SEL, CGRect))objc_msgSend)(container,
		    sel_registerName("setFrame:"), frame);
	if (scalekey) {
		scale = screen_scale_for(target);
		prevscale = objc_getAssociatedObject(window, scalekey);
		if (scale > 0 && (!prevscale ||
		    ((double (*)(id, SEL))objc_msgSend)(prevscale,
		    sel_registerName("doubleValue")) != scale)) {
			objc_setAssociatedObject(window, scalekey,
			    ((id (*)(id, SEL, double))objc_msgSend)(
			    (id)objc_getClass("NSNumber"),
			    sel_registerName("numberWithDouble:"), scale),
			    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
			if (prevscale)
				notify_subtree(root,
				    sel_registerName(
				    "viewDidChangeBackingProperties"));
		}
	}
	if (appearancekey) {
		curapp = object(window, "effectiveAppearance");
		prevapp = objc_getAssociatedObject(window, appearancekey);
		if (curapp && prevapp != curapp) {
			objc_setAssociatedObject(window, appearancekey, curapp,
			    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
			if (prevapp)
				notify_subtree(root,
				    sel_registerName(
				    "viewDidChangeEffectiveAppearance"));
		}
	}
}

int
mak4_status_model_input(void *value, double *x, double *y)
{
	id view = value;
	CGPoint point;

	if (!mak4_status_model_context(object(view, "window")))
		return 1;
	if (objc_getAssociatedObject(object(view, "window"), contextkey) !=
	    (id)kCFBooleanTrue)
		return 0;
	point = ((CGPoint (*)(id, SEL, CGPoint, id))objc_msgSend)(view,
	    sel_registerName("convertPoint:toView:"),
	    CGPointMake(*x, *y), nil);
	*x = point.x;
	*y = point.y;
	return 1;
}

void
mak4_status_model_show(void *value, int shown)
{
	id window, item, flag;

	window = object(value, "window");
	if (!mak4_status_model_context(window))
		return;
	item = object(window, "statusItem");
	shown = shown && ((signed char (*)(id, SEL))objc_msgSend)(item,
	    sel_registerName("isVisible"));
	flag = (id)(shown ? kCFBooleanTrue : kCFBooleanFalse);
	if (objc_getAssociatedObject(window, contextkey) != flag)
		objc_setAssociatedObject(window, contextkey, flag,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

void *
mak4_status_model_hit(void *value, double x, double y)
{
	id view = value, hit;
	CGPoint point = CGPointMake(x, y);

	if (mak4_status_model_context(object(view, "window")))
		point = ((CGPoint (*)(id, SEL, CGPoint, id))objc_msgSend)(view,
		    sel_registerName("convertPoint:toView:"), point,
		    object(view, "superview"));
	hit = ((id (*)(id, SEL, CGPoint))objc_msgSend)(view,
	    sel_registerName("hitTest:"), point);
	return hit ? hit : view;
}

void
mak4_status_model_align(void *value, double x, double y)
{
	id view = value, window, container;
	CGRect frame, next;

	window = object(view, "window");
	if (!mak4_status_model_context(window))
		return;
	container = objc_getAssociatedObject(window, containerkey);
	frame = ((CGRect (*)(id, SEL))objc_msgSend)(container,
	    sel_registerName("frame"));
	next = frame;
	next.origin = CGPointMake(x, y);
	if (!CGRectEqualToRect(frame, next))
		((void (*)(id, SEL, CGRect))objc_msgSend)(container,
		    sel_registerName("setFrame:"), next);
}

static signed char
visible(id self, SEL selector)
{
	id value;

	value = objc_getAssociatedObject(self, contextkey);
	if (value)
		return value == (id)kCFBooleanTrue;
	return ((signed char (*)(id, SEL))originalvisibility)(self, selector);
}

int
mak4_status_model_context(void *window)
{
	return contextkey &&
	    objc_getAssociatedObject(window, contextkey) != nil;
}

int
mak4_status_model_attach(void *window, void *view)
{
	Method method;
	id content, container, constraints[4];
	const char *anchors[] = {"widthAnchor", "heightAnchor",
	    "centerXAnchor", "centerYAnchor"};
	CFArrayRef active;
	CFDataRef saved;
	CGRect frame, native;
	size_t i;

	if (!window || !view || !pthread_main_np() ||
	    objc_getAssociatedObject(window,
	        sel_registerName("mak4StatusModelPaused")) !=
	        (id)kCFBooleanTrue ||
	    ((long (*)(id, SEL))objc_msgSend)(window,
	        sel_registerName("windowNumber")) != -1)
		return 0;
	if (!visibility) {
		method = class_getInstanceMethod(objc_getClass("NSWindow"),
		    sel_registerName("isVisible"));
		if (!method ||
		    strcmp(method_getTypeEncoding(method), "B16@0:8"))
			return 0;
		contextkey = sel_registerName("mak4StatusModelContext");
		rootkey = sel_registerName("mak4StatusModelRoot");
		containerkey = sel_registerName("mak4StatusModelContainer");
		framekey = sel_registerName("mak4StatusModelFrame");
		scalekey = sel_registerName("mak4StatusModelScale");
		appearancekey = sel_registerName("mak4StatusModelAppearance");
		visibility = method;
		originalvisibility = method_setImplementation(method,
		    (IMP)visible);
	}
	content = ((id (*)(id, SEL))objc_msgSend)(window,
	    sel_registerName("contentView"));
	if (!content)
		return 0;
	if (!mak4_status_model_layout_hook())
		return 0;
	if (objc_getAssociatedObject(window, rootkey) == view)
		return object(view, "window") == window;
	mak4_status_model_detach(window);
	frame = ((CGRect (*)(id, SEL))objc_msgSend)(view,
	    sel_registerName("frame"));
	frame.origin = CGPointZero;
	container = ((id (*)(id, SEL, CGRect))objc_msgSend)(
	    object((id)objc_getClass("NSView"), "alloc"),
	    sel_registerName("initWithFrame:"), frame);
	if (!container)
		return 0;
	object(container, "autorelease");
	native = ((CGRect (*)(id, SEL))objc_msgSend)(window,
	    sel_registerName("frame"));
	saved = CFDataCreate(NULL, (const UInt8 *)&native, sizeof(native));
	if (!saved)
		return 0;
	objc_setAssociatedObject(window, framekey, (id)saved,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	CFRelease(saved);
	objc_setAssociatedObject(window, containerkey, container,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	objc_setAssociatedObject(window, rootkey, view,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	objc_setAssociatedObject(window, contextkey, (id)kCFBooleanTrue,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	((void (*)(id, SEL, id))objc_msgSend)(content,
	    sel_registerName("addSubview:"), container);
	((void (*)(id, SEL, id))objc_msgSend)(container,
	    sel_registerName("addSubview:"), view);
	((void (*)(id, SEL, signed char))objc_msgSend)(view,
	    sel_registerName("setTranslatesAutoresizingMaskIntoConstraints:"),
	    0);
	for (i = 0; i < sizeof(anchors) / sizeof(*anchors); i++)
		constraints[i] = ((id (*)(id, SEL, id))objc_msgSend)(
		    object(view, anchors[i]),
		    sel_registerName("constraintEqualToAnchor:"),
		    object(container, anchors[i]));
	active = CFArrayCreate(NULL, (const void **)constraints, 4,
	    &kCFTypeArrayCallBacks);
	if (!active) {
		mak4_status_model_detach(window);
		return 0;
	}
	CFAutorelease(active);
	((void (*)(id, SEL, id))objc_msgSend)(
	    (id)objc_getClass("NSLayoutConstraint"),
	    sel_registerName("activateConstraints:"), (id)active);
	if (object(view, "window") != window ||
	    ((long (*)(id, SEL))objc_msgSend)(window,
	        sel_registerName("windowNumber")) != -1) {
		mak4_status_model_detach(window);
		return 0;
	}
	return 1;
}

static void
automatictermination(int disable)
{
	id process;

	process = ((id (*)(id, SEL))objc_msgSend)(
	    (id)objc_getClass("NSProcessInfo"),
	    sel_registerName("processInfo"));
	((void (*)(id, SEL, id))objc_msgSend)(process,
	    sel_registerName(disable ? "disableAutomaticTermination:" :
	        "enableAutomaticTermination:"),
	    (id)CFSTR("mak4 custom status models"));
}

static const void *
key(void)
{
	return sel_registerName("mak4StatusModelPaused");
}

static void
awaken(id self, SEL selector)
{
	if (objc_getAssociatedObject(self, key()) != (id)kCFBooleanTrue)
		((void (*)(id, SEL))original)(self, selector);
}

int
mak4_status_model_hold(void *value)
{
	static const unsigned char expected[CC_SHA256_DIGEST_LENGTH] = {
		0x92, 0x24, 0xec, 0x5d, 0x82, 0x48, 0xfc, 0x35,
		0x13, 0xfd, 0x2a, 0x2a, 0x42, 0xca, 0x0a, 0xe4,
		0x67, 0x36, 0x05, 0xb0, 0x72, 0xb8, 0x8f, 0x90,
		0xbb, 0xd6, 0x73, 0x85, 0xcc, 0xbf, 0x51, 0xc0
	};
	unsigned char hash[sizeof(expected)];
	id window = value;
	Method method;
	IMP implementation;
	const void *code;
	Class class;

	if (!window || !pthread_main_np() || !mak4_status_contract())
		return 0;
	for (class = object_getClass(window); class &&
	    class != objc_getClass("NSStatusBarWindow");
	    class = class_getSuperclass(class))
		;
	if (!class)
		return 0;
	method = class_getInstanceMethod(object_getClass(window),
	    sel_registerName("_commonAwake"));
	if (!method || strcmp(method_getTypeEncoding(method), "v16@0:8"))
		return 0;
	implementation = method_getImplementation(method);
	if (!awake) {
		code = ptrauth_strip((void *)implementation,
		    ptrauth_key_function_pointer);
		CC_SHA256(code, 0x6f8, hash);
		if (memcmp(hash, expected, sizeof(hash)))
			return 0;
		awake = class_getInstanceMethod(objc_getClass("NSWindow"),
		    sel_registerName("_commonAwake"));
		if (!awake ||
		    method_getImplementation(awake) != implementation) {
			awake = NULL;
			return 0;
		}
		original = method_setImplementation(awake, (IMP)awaken);
	} else if (implementation != (IMP)awaken) {
		return 0;
	}
	if (!termination) {
		automatictermination(1);
		termination = 1;
	}
	mak4_status_model_pause(window);
	return 1;
}

void *
mak4_status_model_create(void *item)
{
	id window;

	if (!item || !pthread_main_np() || !mak4_status_contract())
		return NULL;
	window = object((id)objc_getClass("NSStatusBarWindow"), "alloc");
	if (!window)
		return NULL;
	if (!mak4_status_model_hold(window)) {
		object(window, "release");
		return NULL;
	}
	window = ((id (*)(id, SEL, id))objc_msgSend)(window,
	    sel_registerName("initForStatusItem:"), (id)item);
	if (!window)
		return NULL;
	object(window, "autorelease");
	if (((long (*)(id, SEL))objc_msgSend)(window,
	    sel_registerName("windowNumber")) != -1) {
		mak4_status_model_dispose(item, window);
		if (((long (*)(id, SEL))objc_msgSend)(window,
		    sel_registerName("windowNumber")) != -1) {
			mak4_status_model_forget(window);
			return NULL;
		}
	}
	return window;
}

int
mak4_status_model_dispose(void *value, void *retired)
{
	id item = value, application, window;
	CFArrayRef windows;
	CFIndex i;
	Class base = objc_getClass("NSStatusItem");
	Method method;
	SEL selector = sel_registerName("statusItem");
	int result = 1;

	if (!item || !retired || !pthread_main_np() || !mak4_status_contract())
		return 0;
	if (object_getIvar(item,
	    class_getInstanceVariable(base, "_fWindow")) ||
	    object_getIvar(item, class_getInstanceVariable(base, "_cgsItem")))
		return 0;
	if (!mak4_status_window_term(item, retired))
		return 0;
	application = ((id (*)(id, SEL))objc_msgSend)(
	    (id)objc_getClass("NSApplication"),
	    sel_registerName("sharedApplication"));
	windows = (CFArrayRef)((id (*)(id, SEL))objc_msgSend)(application,
	    sel_registerName("windows"));
	windows = CFArrayCreateCopy(NULL, windows);
	if (!windows)
		return 0;
	CFAutorelease(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = (id)CFArrayGetValueAtIndex(windows, i);
		if (window == retired)
			continue;
		method = class_getInstanceMethod(object_getClass(window),
		    selector);
		if (!method ||
		    strcmp(method_getTypeEncoding(method), "@16@0:8") ||
		    ((id (*)(id, SEL))objc_msgSend)(window, selector) != item)
			continue;
		if (!mak4_status_model_hold(window) ||
		    !mak4_status_window_term(item, window))
			result = 0;
	}
	return result;
}

void
mak4_status_model_awake(void *window)
{
	if (!window || !objc_getAssociatedObject(window, key()))
		return;
	mak4_status_model_detach(window);
	objc_setAssociatedObject(window, key(), (id)kCFBooleanFalse,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	((void (*)(id, SEL))original)(window,
	    sel_registerName("_commonAwake"));
}

void
mak4_status_model_pause(void *window)
{
	objc_setAssociatedObject(window, key(), (id)kCFBooleanTrue,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

void
mak4_status_model_forget(void *window)
{
	mak4_status_model_detach(window);
	objc_setAssociatedObject(window, key(), nil,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

void
mak4_status_model_unhook(void)
{
	mak4_status_model_layout_unhook();
	if (visibility &&
	    method_getImplementation(visibility) == (IMP)visible) {
		method_setImplementation(visibility, originalvisibility);
		visibility = NULL;
	}
	if (awake && method_getImplementation(awake) == (IMP)awaken) {
		method_setImplementation(awake, original);
		awake = NULL;
	}
	if (termination) {
		automatictermination(0);
		termination = 0;
	}
}

static int
view_overrides_window_hooks(Class class)
{
	static const char *const selectors[] = {
		"viewDidMoveToWindow",
		"viewWillMoveToWindow:",
		"viewDidChangeBackingProperties",
		"viewDidChangeEffectiveAppearance",
	};
	Class base = objc_getClass("NSView");
	Class button = objc_getClass("NSButton");
	Class control = objc_getClass("NSControl");
	Class statusbtn = objc_getClass("NSStatusBarButton");
	Class imgview = objc_getClass("NSImageView");
	Class textfield = objc_getClass("NSTextField");
	size_t i;
	SEL sel;
	IMP baseimp, imp;

	if (!class || class == base || class == control || class == button ||
	    class == statusbtn || class == imgview || class == textfield)
		return 0;
	for (i = 0; i < sizeof(selectors) / sizeof(*selectors); i++) {
		sel = sel_registerName(selectors[i]);
		baseimp = class_getMethodImplementation(base, sel);
		imp = class_getMethodImplementation(class, sel);
		if (imp && imp != baseimp &&
		    imp != class_getMethodImplementation(control, sel) &&
		    imp != class_getMethodImplementation(button, sel) &&
		    imp != class_getMethodImplementation(statusbtn, sel) &&
		    imp != class_getMethodImplementation(imgview, sel) &&
		    imp != class_getMethodImplementation(textfield, sel))
			return 1;
	}
	return 0;
}

int
mak4_status_view_requires_window(void *value)
{
	id view = value;
	Class class;
	CFArrayRef children;
	CFIndex i;
	SEL windowless = sel_registerName("mak4WindowlessTrayView");

	if (!view)
		return 0;
	if (((signed char (*)(id, SEL, SEL))objc_msgSend)(view,
	    sel_registerName("respondsToSelector:"), windowless) &&
	    ((signed char (*)(id, SEL))objc_msgSend)(view, windowless))
		return 0;
	class = object_getClass(view);
	if (view_overrides_window_hooks(class))
		return 1;
	for (; class; class = class_getSuperclass(class))
		if (strstr(class_getName(class), "NSHostingView"))
			return 1;
	children = (CFArrayRef)((id (*)(id, SEL))objc_msgSend)(view,
	    sel_registerName("subviews"));
	for (i = 0; children && i < CFArrayGetCount(children); i++)
		if (mak4_status_view_requires_window(
		    (void *)CFArrayGetValueAtIndex(children, i)))
			return 1;
	return 0;
}
