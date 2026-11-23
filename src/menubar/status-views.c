/* AppKit answers for converted status items, which have no window. */
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "../objc.h"
#include "../objc-class.h"
#include "../objc-hook.h"
#include "mb-objc.h"
#include "status-views.h"
#include "status-model.h"

#define BORDERLESS 0
#define BUFFERED 2

enum { HOOK_NEEDS_DISPLAY, HOOK_NEEDS_DISPLAY_IN_RECT, HOOK_LOCK_FOCUS, HOOK_UNLOCK_FOCUS, HOOK_POPOVER, HOOK_COUNT };

static struct StatusViewCalls calls;
static struct mak4_hook hooks[HOOK_COUNT];
static CGContextRef scratch;
static int rendering;
static id anchors;
static Class anchorclass;
static unsigned long anchorslive;

static int empty(CGRect r) { return r.size.width <= 0 || r.size.height <= 0; }

static id itemroot(id view, CGRect *slot) {
	id window;
	if (!calls.root || !view) return 0;
	window = MSG(id, view, "window");
	return window && !mak4_status_model_context(window) ? 0 : calls.root(view, slot);
}
static void mark(id view) { id r; if ((r = itemroot(view, NULL))) calls.mark(r); }
static void needsdisplay(id self, SEL selector, BOOL value) {
	((void (*)(id, SEL, BOOL))hooks[HOOK_NEEDS_DISPLAY].original)(self, selector, value);
	if (value) mark(self);
}
static void needsdisplayinrect(id self, SEL selector, CGRect rect) {
	((void (*)(id, SEL, CGRect))hooks[HOOK_NEEDS_DISPLAY_IN_RECT].original)(self, selector, rect);
	mark(self);
}
static int scratchfocus(id self) {
	id window;
	if (rendering) return 0;
	window = MSG(id, self, "window");
	return !window || MSG(long, window, "windowNumber") == -1 || itemroot(self, NULL);
}

static void
lockfocus(id self, SEL selector)
{
	CGColorSpaceRef space;
	id graphics = CLS("NSGraphicsContext");

	if (!scratchfocus(self)) {
		((void (*)(id, SEL))hooks[HOOK_LOCK_FOCUS].original)(self, selector);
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
		((void (*)(id, SEL))hooks[HOOK_UNLOCK_FOCUS].original)(self, selector);
		return;
	}
	if (scratch)
		CGContextRestoreGState(scratch);
	MSG(void, CLS("NSGraphicsContext"), "restoreGraphicsState");
}

static BOOL yes(id self, SEL selector) { (void)self; (void)selector; return YES; }
static BOOL no(id self, SEL selector) { (void)self; (void)selector; return NO; }

static void
anchorgone(id self, SEL selector)
{
	struct objc_super super = {self, objc_getClass("NSWindow")};
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, selector);
	anchorslive--;
}

static Class
createanchor(void)
{
	Class type = mak4_class_allocate(objc_getClass("NSWindow"), "MAK4StatusAnchor_", &anchorclass);

	if (!type)
		return Nil;
	if (!mak4_class_method(type, "isVisible", (IMP)yes, NULL) ||
	    !mak4_class_method(type, "canBecomeKeyWindow", (IMP)no, NULL) ||
	    !mak4_class_method(type, "dealloc", (IMP)anchorgone, NULL)) {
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
	if (!(anchor = MSG4(id, anchor, "initWithContentRect:styleMask:backing:defer:",
	    CGRect, slot, unsigned long, BORDERLESS, unsigned long, BUFFERED, BOOL, YES)))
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
		if (empty(slot) || !(anchor = anchorfor(root, slot)))
			return;
		rect = MSG2(CGRect, view, "convertRect:toView:", CGRect, rect, id, root);
		view = MSG(id, anchor, "contentView");
	}
	((void (*)(id, SEL, CGRect, id, unsigned long))hooks[HOOK_POPOVER].original)(
	    self, selector, rect, view, edge);
}

void
mak4_status_views_hook(const struct StatusViewCalls *c)
{
	const struct { const char *cls, *sel, *enc; IMP imp; } table[HOOK_COUNT] = {
		{"NSView", "setNeedsDisplay:", "v20@0:8B16", (IMP)needsdisplay},
		{"NSView", "setNeedsDisplayInRect:", "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16", (IMP)needsdisplayinrect},
		{"NSView", "lockFocus", "v16@0:8", (IMP)lockfocus},
		{"NSView", "unlockFocus", "v16@0:8", (IMP)unlockfocus},
		{"NSPopover", "showRelativeToRect:ofView:preferredEdge:", "v64@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48Q56", (IMP)showpopover},
	};
	int i;

	calls = *c;
	if (!anchors)
		anchors = MSG(id, mb_weakmap(), "retain");
	for (i = 0; i < HOOK_COUNT; i++)
		mb_hook_admit(&hooks[i], table[i].cls, table[i].sel, table[i].enc, 0, 0, table[i].imp);
}

int mak4_status_views_hooked(void) {
	for (int i = 0; i < HOOK_COUNT; i++) if (!hooks[i].method) return 0;
	return 1;
}

void mak4_status_views_unhook(void) {
	for (int i = 0; i < HOOK_COUNT; i++) mak4_hook_remove(&hooks[i]);
	if (anchors) MSG(void, anchors, "removeAllObjects");
}

void mak4_status_views_rendering(int value) { rendering = value; }

void mak4_status_views_slot(id root, CGRect slot) {
	id anchor = anchors ? MSG1(id, anchors, "objectForKey:", id, root) : 0;
	if (anchor && !empty(slot) && !CGRectEqualToRect(MSG(CGRect, anchor, "frame"), slot))
		MSG2(void, anchor, "setFrame:display:", CGRect, slot, BOOL, NO);
}

int mak4_status_views_clear(void) {
	if (anchorslive) return 0;
	if (anchorclass) objc_disposeClassPair(anchorclass);
	anchorclass = Nil;
	if (anchors) MSG(void, anchors, "release");
	anchors = 0;
	if (scratch) CGContextRelease(scratch);
	scratch = NULL;
	return 1;
}
