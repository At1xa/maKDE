/*
 * AppKit answers for views of converted status items, which have no window.
 * They keep their own classes (KVO's NSKVONotifying_ setters key on them), so
 * NSView and NSPopover methods answer instead, only for those views:
 * - needing display marks the item for a render, the root or a subview;
 * - lockFocus draws into one scratch pixel: AppKit throws without a window,
 *   and owners draw item backgrounds through it (Control Center 0x10034f048).
 *   Any windowless view does, not only a converted one: restoring a hosted
 *   item resizes its window while the item's subviews are still detached,
 *   and Control Center's frame-change handler focuses one of them;
 * - a popover shows from an anchor at the item's slot: a deferred NSWindow,
 *   never ordered in, so WindowServer has no window for it.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "../objc.h"
#include "status-views.h"
#include "status-model.h"

/* NSWindowStyleMaskBorderless, NSBackingStoreBuffered. */
#define BORDERLESS 0
#define BUFFERED 2

enum {
	HOOK_NEEDS_DISPLAY,
	HOOK_NEEDS_DISPLAY_IN_RECT,
	HOOK_LOCK_FOCUS,
	HOOK_UNLOCK_FOCUS,
	HOOK_POPOVER,
	HOOK_COUNT
};

struct Hook {
	Class class;
	const char *selector;
	IMP replacement;
	const char *encoding;
	Method method;
	IMP original;
};

static struct StatusViewCalls calls;
static struct Hook hooks[HOOK_COUNT];
static CGContextRef scratch;
static int rendering;
static id anchors; /* an owned NSMapTable: weak item root -> anchor window */
static Class anchorclass;
static unsigned long anchorslive;

static int
empty(CGRect r)
{
	return r.size.width <= 0 || r.size.height <= 0;
}

static id
itemroot(id view, CGRect *slot)
{
	id window;

	if (!calls.root || !view)
		return 0;
	window = MSG(id, view, "window");
	if (window && !mak4_status_model_context(window))
		return 0;
	return calls.root(view, slot);
}

static void
mark(id view)
{
	id root;

	if ((root = itemroot(view, NULL)))
		calls.mark(root);
}

static void
needsdisplay(id self, SEL selector, BOOL value)
{
	((void (*)(id, SEL, BOOL))hooks[HOOK_NEEDS_DISPLAY].original)(self,
	    selector, value);
	if (value)
		mark(self);
}

static void
needsdisplayinrect(id self, SEL selector, CGRect rect)
{
	((void (*)(id, SEL, CGRect))hooks[HOOK_NEEDS_DISPLAY_IN_RECT].original)(
	    self, selector, rect);
	mark(self);
}

static int
scratchfocus(id self)
{
	id window;

	if (rendering)
		return 0;
	window = MSG(id, self, "window");
	return !window || MSG(long, window, "windowNumber") == -1 ||
	    itemroot(self, NULL);
}

static void
lockfocus(id self, SEL selector)
{
	CGColorSpaceRef space;
	id graphics = CLS("NSGraphicsContext");

	if (!scratchfocus(self)) {
		((void (*)(id, SEL))hooks[HOOK_LOCK_FOCUS].original)(self,
		    selector);
		return;
	}
	if (!scratch) {
		space = CGColorSpaceCreateDeviceRGB();
		scratch = CGBitmapContextCreate(NULL, 1, 1, 8, 4, space,
		    kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
		CGColorSpaceRelease(space);
	}
	MSG(void, graphics, "saveGraphicsState");
	if (scratch) {
		CGContextSaveGState(scratch);
		MSG1(void, graphics, "setCurrentContext:", id, MSG2(id, graphics,
		    "graphicsContextWithCGContext:flipped:", CGContextRef, scratch,
		    BOOL, MSG(BOOL, self, "isFlipped")));
	}
}

static void
unlockfocus(id self, SEL selector)
{
	if (!scratchfocus(self)) {
		((void (*)(id, SEL))hooks[HOOK_UNLOCK_FOCUS].original)(self,
		    selector);
		return;
	}
	if (scratch)
		CGContextRestoreGState(scratch);
	MSG(void, CLS("NSGraphicsContext"), "restoreGraphicsState");
}

static BOOL
yes(id self, SEL selector)
{
	(void)self;
	(void)selector;
	return YES;
}

static BOOL
no(id self, SEL selector)
{
	(void)self;
	(void)selector;
	return NO;
}

static void
anchorgone(id self, SEL selector)
{
	struct objc_super super = {self, objc_getClass("NSWindow")};

	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	anchorslive--;
}

static int
add(Class type, Class base, const char *name, IMP implementation)
{
	SEL selector = sel_registerName(name);
	Method method = class_getInstanceMethod(base, selector);

	return method && class_addMethod(type, selector, implementation,
	    method_getTypeEncoding(method));
}

/* A deferred window never ordered in: it answers as visible but never key. */
static Class
createanchor(void)
{
	Class type, window = objc_getClass("NSWindow");
	char name[96];
	unsigned int suffix = 0;

	do {
		snprintf(name, sizeof(name), "MAK4StatusAnchor_%p_%u",
		    (void *)&anchorclass, suffix++);
	} while (objc_lookUpClass(name));
	if (!(type = objc_allocateClassPair(window, name, 0)))
		return Nil;
	if (!add(type, window, "isVisible", (IMP)yes) ||
	    !add(type, window, "canBecomeKeyWindow", (IMP)no) ||
	    !add(type, window, "dealloc", (IMP)anchorgone)) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	return type;
}

static id
anchorfor(id root, CGRect slot)
{
	id anchor = MSG1(id, anchors, "objectForKey:", id, root);

	if (anchor || (!anchorclass && !(anchorclass = createanchor())))
		return anchor;
	anchor = MSG(id, (id)anchorclass, "alloc");
	anchorslive++;
	anchor = MSG4(id, anchor, "initWithContentRect:styleMask:backing:defer:",
	    CGRect, slot, unsigned long, BORDERLESS, unsigned long, BUFFERED,
	    BOOL, YES);
	if (!anchor)
		return 0;
	MSG1(void, anchor, "setReleasedWhenClosed:", BOOL, NO);
	MSG2(void, anchors, "setObject:forKey:", id, anchor, id, root);
	CFRelease(anchor);
	return anchor;
}

static void
showpopover(id self, SEL selector, CGRect rect, id view, unsigned long edge)
{
	id anchor, root;
	CGRect slot;

	if ((root = itemroot(view, &slot))) {
		/* Without a shown slot there is nothing to anchor to. */
		if (empty(slot) || !(anchor = anchorfor(root, slot)))
			return;
		rect = MSG2(CGRect, view, "convertRect:toView:", CGRect, rect, id,
		    root);
		view = MSG(id, anchor, "contentView");
	}
	((void (*)(id, SEL, CGRect, id, unsigned long))
	    hooks[HOOK_POPOVER].original)(self, selector, rect, view, edge);
}

void
mak4_status_views_hook(const struct StatusViewCalls *c)
{
	const struct Hook table[HOOK_COUNT] = {
		{Nil, "setNeedsDisplay:", (IMP)needsdisplay, "v20@0:8B16", NULL,
		    NULL},
		{Nil, "setNeedsDisplayInRect:", (IMP)needsdisplayinrect,
		    "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16", NULL, NULL},
		{Nil, "lockFocus", (IMP)lockfocus, "v16@0:8", NULL, NULL},
		{Nil, "unlockFocus", (IMP)unlockfocus, "v16@0:8", NULL, NULL},
		{Nil, "showRelativeToRect:ofView:preferredEdge:",
		    (IMP)showpopover,
		    "v64@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48Q56", NULL, NULL}
	};
	Method method;
	int i;

	calls = *c;
	if (!anchors)
		anchors = MSG(id, MSG(id, CLS("NSMapTable"),
		    "weakToStrongObjectsMapTable"), "retain");
	for (i = 0; i < HOOK_COUNT; i++) {
		if (hooks[i].method)
			continue;
		hooks[i] = table[i];
		hooks[i].class = objc_getClass(i == HOOK_POPOVER ? "NSPopover" :
		    "NSView");
		method = class_getInstanceMethod(hooks[i].class,
		    sel_registerName(hooks[i].selector));
		if (!method || strcmp(method_getTypeEncoding(method),
		    hooks[i].encoding)) {
			hooks[i].method = NULL;
			continue;
		}
		hooks[i].method = method;
		hooks[i].original = method_getImplementation(method);
		method_setImplementation(method, hooks[i].replacement);
	}
}

int
mak4_status_views_hooked(void)
{
	int i;

	for (i = 0; i < HOOK_COUNT; i++)
		if (!hooks[i].method)
			return 0;
	return 1;
}

void
mak4_status_views_unhook(void)
{
	int i;

	for (i = 0; i < HOOK_COUNT; i++) {
		/* A wrapper installed later keeps its chain through ours. */
		if (!hooks[i].method || method_getImplementation(hooks[i].method)
		    != hooks[i].replacement)
			continue;
		method_setImplementation(hooks[i].method, hooks[i].original);
		hooks[i].method = NULL;
	}
	if (anchors)
		MSG(void, anchors, "removeAllObjects");
}

void
mak4_status_views_rendering(int value)
{
	rendering = value;
}

void
mak4_status_views_slot(id root, CGRect slot)
{
	id anchor;

	anchor = anchors ? MSG1(id, anchors, "objectForKey:", id, root) : 0;
	if (anchor && !empty(slot) &&
	    !CGRectEqualToRect(MSG(CGRect, anchor, "frame"), slot))
		MSG2(void, anchor, "setFrame:display:", CGRect, slot, BOOL, NO);
}

int
mak4_status_views_clear(void)
{
	if (anchorslive)
		return 0;
	if (anchorclass)
		objc_disposeClassPair(anchorclass);
	anchorclass = Nil;
	if (anchors)
		MSG(void, anchors, "release");
	anchors = 0;
	if (scratch)
		CGContextRelease(scratch);
	scratch = NULL;
	return 1;
}
