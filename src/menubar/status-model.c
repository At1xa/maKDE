#include <dlfcn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CGGeometry.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <pthread.h>
#include <string.h>

#include "../objc.h"
#include "../objc-hook.h"
#include "mb-objc.h"
#include "status-contract.h"
#include "status-model.h"
#include "status-model-layout.h"
#include "status-model-notify.h"

static struct mak4_hook awakehook, visibilityhook;
static int termination;
static const void *contextkey, *rootkey, *containerkey, *framekey, *scalekey, *appearancekey;
static const void *pausekey(void) { return sel_registerName("mak4StatusModelPaused"); }

static void automatictermination(int disable) {
	MSG1(void, MSG(id, CLS("NSProcessInfo"), "processInfo"),
	    disable ? "disableAutomaticTermination:" : "enableAutomaticTermination:",
	    id, (id)CFSTR("mak4 custom status models"));
}

void
mak4_status_model_detach(void *window)
{
	id root, container;
	CFDataRef saved;
	CGRect frame;

	if (!contextkey)
		return;
	root = mb_assoc(window, rootkey);
	container = mb_assoc(window, containerkey);
	mb_setassoc(window, contextkey, nil);
	if (root) MSG(void, root, "removeFromSuperview");
	if (container) MSG(void, container, "removeFromSuperview");
	mb_setassoc(window, rootkey, nil);
	mb_setassoc(window, containerkey, nil);
	if ((saved = (CFDataRef)mb_assoc(window, framekey))) {
		CFDataGetBytes(saved, CFRangeMake(0, sizeof(frame)), (UInt8 *)&frame);
		mb_setassoc(window, framekey, nil);
		MSG2(void, (id)window, "setFrame:display:", CGRect, frame, BOOL, NO);
	}
}

static double
screen_scale_for(CGRect slot)
{
	id screens = MSG(id, CLS("NSScreen"), "screens"), screen, best = nil;
	unsigned long i;
	CGRect inter;
	double area, largest = 0;

	for (i = 0; i < mak4_count(screens); i++) {
		screen = mak4_at(screens, i);
		inter = CGRectIntersection(slot, MSG(CGRect, screen, "frame"));
		if (!CGRectIsNull(inter) && (area = inter.size.width * inter.size.height) > largest) {
			largest = area;
			best = screen;
		}
	}
	return best ? MSG(double, best, "backingScaleFactor") : 0;
}

void
mak4_status_model_place(void *window, double x, double y, double width, double height)
{
	id root, container, prevscale, prevapp, curapp;
	CGRect frame, target = CGRectMake(x, y, width, height);
	double scale;

	if (!mak4_status_model_context(window))
		return;
	root = mb_assoc(window, rootkey);
	container = mb_assoc(window, containerkey);
	if (!CGRectEqualToRect(MSG(CGRect, (id)window, "frame"), target))
		MSG2(void, (id)window, "setFrame:display:", CGRect, target, BOOL, NO);
	frame = MSG(CGRect, root, "frame");
	frame.origin.x = (width - frame.size.width) / 2;
	frame.origin.y = (height - frame.size.height) / 2;
	if (!CGRectEqualToRect(frame, MSG(CGRect, container, "frame")))
		MSG1(void, container, "setFrame:", CGRect, frame);
	if (scalekey && (scale = screen_scale_for(target)) > 0) {
		prevscale = mb_assoc(window, scalekey);
		if (!prevscale || mak4_double(prevscale) != scale) {
			mb_setassoc(window, scalekey, mak4_number(scale));
			if (prevscale)
				mak4_status_model_notify(root, "viewDidChangeBackingProperties");
		}
	}
	if (appearancekey && (curapp = MSG(id, (id)window, "effectiveAppearance"))) {
		prevapp = mb_assoc(window, appearancekey);
		if (prevapp != curapp) {
			mb_setassoc(window, appearancekey, curapp);
			if (prevapp)
				mak4_status_model_notify(root, "viewDidChangeEffectiveAppearance");
		}
	}
}

int
mak4_status_model_input(void *value, double *x, double *y)
{
	id window = MSG(id, (id)value, "window");
	CGPoint point;

	if (!mak4_status_model_context(window))
		return 1;
	if (mb_assoc(window, contextkey) != (id)kCFBooleanTrue)
		return 0;
	point = MSG2(CGPoint, (id)value, "convertPoint:toView:", CGPoint, CGPointMake(*x, *y), id, nil);
	*x = point.x;
	*y = point.y;
	return 1;
}

void
mak4_status_model_show(void *value, int shown)
{
	id window = MSG(id, (id)value, "window"), flag;

	if (!mak4_status_model_context(window))
		return;
	shown = shown && MSG(BOOL, MSG(id, window, "statusItem"), "isVisible");
	flag = (id)(shown ? kCFBooleanTrue : kCFBooleanFalse);
	if (mb_assoc(window, contextkey) != flag)
		mb_setassoc(window, contextkey, flag);
}

void *
mak4_status_model_hit(void *value, double x, double y)
{
	id view = value, hit;
	CGPoint point = CGPointMake(x, y);

	if (mak4_status_model_context(MSG(id, view, "window")))
		point = MSG2(CGPoint, view, "convertPoint:toView:", CGPoint, point, id, MSG(id, view, "superview"));
	hit = MSG1(id, view, "hitTest:", CGPoint, point);
	return hit ? hit : view;
}

void
mak4_status_model_align(void *value, double x, double y)
{
	id window = MSG(id, (id)value, "window"), container;
	CGRect frame, next;

	if (!mak4_status_model_context(window))
		return;
	container = mb_assoc(window, containerkey);
	frame = MSG(CGRect, container, "frame");
	next = frame;
	next.origin = CGPointMake(x, y);
	if (!CGRectEqualToRect(frame, next))
		MSG1(void, container, "setFrame:", CGRect, next);
}

static BOOL visible(id self, SEL selector) {
	id value = mb_assoc(self, contextkey);
	return value ? value == (id)kCFBooleanTrue : ((BOOL (*)(id, SEL))visibilityhook.original)(self, selector);
}

int mak4_status_model_context(void *window) { return contextkey && mb_assoc(window, contextkey) != nil; }

int
mak4_status_model_attach(void *window, void *view)
{
	id content, container, constraints[4];
	const char *anchors[] = {"widthAnchor", "heightAnchor", "centerXAnchor", "centerYAnchor"};
	CFArrayRef active;
	CFDataRef saved;
	CGRect frame, native;
	size_t i;

	if (!window || !view || !pthread_main_np() ||
	    mb_assoc(window, pausekey()) != (id)kCFBooleanTrue ||
	    MSG(long, (id)window, "windowNumber") != -1)
		return 0;
	if (!visibilityhook.method) {
		if (!mb_hook_admit(&visibilityhook, "NSWindow", "isVisible", "B16@0:8", 0, 0, (IMP)visible))
			return 0;
		contextkey = sel_registerName("mak4StatusModelContext");
		rootkey = sel_registerName("mak4StatusModelRoot");
		containerkey = sel_registerName("mak4StatusModelContainer");
		framekey = sel_registerName("mak4StatusModelFrame");
		scalekey = sel_registerName("mak4StatusModelScale");
		appearancekey = sel_registerName("mak4StatusModelAppearance");
	}
	if (!(content = MSG(id, (id)window, "contentView")) || !mak4_status_model_layout_hook())
		return 0;
	if (mb_assoc(window, rootkey) == view)
		return MSG(id, (id)view, "window") == window;
	mak4_status_model_detach(window);
	frame = MSG(CGRect, (id)view, "frame");
	frame.origin = CGPointZero;
	if (!(container = MSG1(id, MSG(id, CLS("NSView"), "alloc"), "initWithFrame:", CGRect, frame)))
		return 0;
	MSG(id, container, "autorelease");
	native = MSG(CGRect, (id)window, "frame");
	if (!(saved = CFDataCreate(NULL, (const UInt8 *)&native, sizeof(native))))
		return 0;
	mb_setassoc(window, framekey, (id)saved);
	CFRelease(saved);
	mb_setassoc(window, containerkey, container);
	mb_setassoc(window, rootkey, view);
	mb_setassoc(window, contextkey, (id)kCFBooleanTrue);
	MSG1(void, content, "addSubview:", id, container);
	MSG1(void, container, "addSubview:", id, (id)view);
	MSG1(void, (id)view, "setTranslatesAutoresizingMaskIntoConstraints:", BOOL, NO);
	for (i = 0; i < 4; i++)
		constraints[i] = MSG1(id, MSG(id, (id)view, anchors[i]), "constraintEqualToAnchor:",
		    id, MSG(id, container, anchors[i]));
	if (!(active = CFArrayCreate(NULL, (const void **)constraints, 4, &kCFTypeArrayCallBacks))) {
		mak4_status_model_detach(window);
		return 0;
	}
	CFAutorelease(active);
	MSG1(void, CLS("NSLayoutConstraint"), "activateConstraints:", id, (id)active);
	if (MSG(id, (id)view, "window") != window || MSG(long, (id)window, "windowNumber") != -1) {
		mak4_status_model_detach(window);
		return 0;
	}
	return 1;
}

static void awaken(id self, SEL selector) {
	if (mb_assoc(self, pausekey()) != (id)kCFBooleanTrue)
		((void (*)(id, SEL))awakehook.original)(self, selector);
}

int
mak4_status_model_hold(void *value)
{
	Dl_info image;
	const char *path;
	id window = value;
	Method method, base;
	IMP imp;
	const void *code;
	Class class;

	if (!window || !pthread_main_np() || !mak4_status_contract())
		return 0;
	for (class = object_getClass(window); class && class != objc_getClass("NSStatusBarWindow");
	    class = class_getSuperclass(class))
		;
	if (!class || !(method = mak4_method(object_getClass(window), "_commonAwake", "v16@0:8", 0)))
		return 0;
	imp = method_getImplementation(method);
	if (!awakehook.method) {
		code = ptrauth_strip((void *)imp, ptrauth_key_function_pointer);
		path = class_getImageName(objc_getClass("NSWindow"));
		if (!path || !dladdr(code, &image) || image.dli_saddr != code ||
		    !image.dli_sname || strcmp(image.dli_fname, path) ||
		    strcmp(image.dli_sname, "-[NSWindow _commonAwake]") ||
		    !(base = mak4_method(objc_getClass("NSWindow"), "_commonAwake", "v16@0:8", 0)) ||
		    method_getImplementation(base) != imp)
			return 0;
		mak4_hook_install(&awakehook, base, (IMP)awaken);
	} else if (imp != (IMP)awaken)
		return 0;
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

	if (!item || !pthread_main_np() || !mak4_status_contract() ||
	    !(window = MSG(id, CLS("NSStatusBarWindow"), "alloc")))
		return NULL;
	if (!mak4_status_model_hold(window)) {
		MSG(void, window, "release");
		return NULL;
	}
	if (!(window = MSG1(id, window, "initForStatusItem:", id, (id)item)))
		return NULL;
	MSG(id, window, "autorelease");
	if (MSG(long, window, "windowNumber") != -1) {
		mak4_status_model_dispose(item, window);
		if (MSG(long, window, "windowNumber") != -1) {
			mak4_status_model_forget(window);
			return NULL;
		}
	}
	return window;
}

int
mak4_status_model_dispose(void *value, void *retired)
{
	id item = value, window;
	CFArrayRef windows;
	CFIndex i;
	int result = 1;

	if (!item || !retired || !pthread_main_np() || !mak4_status_contract() ||
	    object_getIvar(item, class_getInstanceVariable(objc_getClass("NSStatusItem"), "_fWindow")) ||
	    !mak4_status_window_term(item, retired))
		return 0;
	windows = CFArrayCreateCopy(NULL, (CFArrayRef)MSG(id, MSG(id, CLS("NSApplication"), "sharedApplication"), "windows"));
	if (!windows)
		return 0;
	CFAutorelease(windows);
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		window = (id)CFArrayGetValueAtIndex(windows, i);
		if (window != retired && mb_getter(window, "statusItem") == item &&
		    (!mak4_status_model_hold(window) || !mak4_status_window_term(item, window)))
			result = 0;
	}
	return result;
}

void
mak4_status_model_awake(void *window)
{
	if (!window || !mb_assoc(window, pausekey()))
		return;
	mak4_status_model_detach(window);
	mb_setassoc(window, pausekey(), (id)kCFBooleanFalse);
	((void (*)(id, SEL))awakehook.original)(window, sel_registerName("_commonAwake"));
}

void mak4_status_model_pause(void *window) { mb_setassoc(window, pausekey(), (id)kCFBooleanTrue); }
void mak4_status_model_forget(void *window) { mak4_status_model_detach(window); mb_setassoc(window, pausekey(), nil); }

void
mak4_status_model_unhook(void)
{
	mak4_status_model_layout_unhook();
	mak4_hook_remove(&visibilityhook);
	mak4_hook_remove(&awakehook);
	if (termination) {
		automatictermination(0);
		termination = 0;
	}
}

static int
view_overrides_window_hooks(Class class)
{
	static const char *const stdnames[] = {
		"NSView", "NSControl", "NSButton", "NSStatusBarButton", "NSImageView", "NSTextField"
	};
	static const char *const selectors[] = {
		"viewDidMoveToWindow", "viewWillMoveToWindow:",
		"viewDidChangeBackingProperties", "viewDidChangeEffectiveAppearance"
	};
	Class std[6], base = objc_getClass("NSView");
	const char *name = class ? class_getName(class) : NULL;
	const char *image = class ? class_getImageName(class) : NULL;
	const char *appkit = base ? class_getImageName(base) : NULL;
	size_t i, k;

	if (!class || (name && image && appkit && !strcmp(image, appkit) && strstr(name, "_NSCoreHostingView")))
		return 0;
	for (k = 0; k < 6; k++) {
		std[k] = objc_getClass(stdnames[k]);
		if (class == std[k])
			return 0;
	}
	for (i = 0; i < 4; i++) {
		SEL sel = sel_registerName(selectors[i]);
		IMP imp = class_getMethodImplementation(class, sel);
		int known = !imp;

		for (k = 0; k < 6 && !known; k++)
			known = (imp == class_getMethodImplementation(std[k], sel));
		if (!known)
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

	if (!view || mb_flag(view, "mak4WindowlessTrayView") > 0)
		return 0;
	class = object_getClass(view);
	if (view_overrides_window_hooks(class))
		return 1;
	for (; class; class = class_getSuperclass(class))
		if (strstr(class_getName(class), "NSHostingView"))
			return 1;
	children = (CFArrayRef)MSG(id, view, "subviews");
	for (i = 0; children && i < CFArrayGetCount(children); i++)
		if (mak4_status_view_requires_window((void *)CFArrayGetValueAtIndex(children, i)))
			return 1;
	return 0;
}
