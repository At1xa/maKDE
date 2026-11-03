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
#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <string.h>

#include "status-views.h"
#include "status-model.h"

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
	SEL selector;
	IMP replacement;
	const char *encoding;
	Method method;
	IMP original;
};

@interface MAK4StatusAnchor : NSWindow
@end

static void needsdisplay(NSView *self, SEL selector, BOOL value);
static void needsdisplayinrect(NSView *self, SEL selector, NSRect rect);
static void lockfocus(NSView *self, SEL selector);
static void unlockfocus(NSView *self, SEL selector);
static void showpopover(NSPopover *self, SEL selector, NSRect rect,
    NSView *view, NSRectEdge edge);

static struct StatusViewCalls calls;
static struct Hook hooks[HOOK_COUNT];
static CGContextRef scratch;
static int rendering;
static NSMapTable *anchors; /* weak item root -> MAK4StatusAnchor */

@implementation MAK4StatusAnchor
- (BOOL)isVisible
{
	return YES;
}
- (BOOL)canBecomeKeyWindow
{
	return NO;
}
@end

static NSView *
itemroot(NSView *view, NSRect *slot)
{
	if (!calls.root || !view || (view.window &&
	    !mak4_status_model_context((__bridge void *)view.window)))
		return nil;
	return calls.root(view, slot);
}

static void
mark(NSView *view)
{
	NSView *root;

	if ((root = itemroot(view, NULL)))
		calls.mark(root);
}

static void
needsdisplay(NSView *self, SEL selector, BOOL value)
{
	((void (*)(id, SEL, BOOL))hooks[HOOK_NEEDS_DISPLAY].original)(self,
	    selector, value);
	if (value)
		mark(self);
}

static void
needsdisplayinrect(NSView *self, SEL selector, NSRect rect)
{
	((void (*)(id, SEL, NSRect))hooks[HOOK_NEEDS_DISPLAY_IN_RECT].original)(
	    self, selector, rect);
	mark(self);
}

static int
scratchfocus(NSView *self)
{
	return !rendering && (!self.window || itemroot(self, NULL));
}

static void
lockfocus(NSView *self, SEL selector)
{
	CGColorSpaceRef space;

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
	[NSGraphicsContext saveGraphicsState];
	if (scratch) {
		CGContextSaveGState(scratch);
		NSGraphicsContext.currentContext = [NSGraphicsContext
		    graphicsContextWithCGContext:scratch flipped:self.isFlipped];
	}
}

static void
unlockfocus(NSView *self, SEL selector)
{
	if (!scratchfocus(self)) {
		((void (*)(id, SEL))hooks[HOOK_UNLOCK_FOCUS].original)(self,
		    selector);
		return;
	}
	if (scratch)
		CGContextRestoreGState(scratch);
	[NSGraphicsContext restoreGraphicsState];
}

static void
showpopover(NSPopover *self, SEL selector, NSRect rect, NSView *view,
    NSRectEdge edge)
{
	MAK4StatusAnchor *anchor;
	NSView *root;
	NSRect slot;

	if ((root = itemroot(view, &slot))) {
		/* Without a shown slot there is nothing to anchor to. */
		if (NSIsEmptyRect(slot))
			return;
		if (!(anchor = [anchors objectForKey:root])) {
			anchor = [[MAK4StatusAnchor alloc] initWithContentRect:slot
			    styleMask:NSWindowStyleMaskBorderless
			    backing:NSBackingStoreBuffered defer:YES];
			anchor.releasedWhenClosed = NO;
			[anchors setObject:anchor forKey:root];
		}
		rect = [view convertRect:rect toView:root];
		view = anchor.contentView;
	}
	((void (*)(id, SEL, NSRect, NSView *, NSRectEdge))
	    hooks[HOOK_POPOVER].original)(self, selector, rect, view, edge);
}

void
mak4_status_views_hook(const struct StatusViewCalls *c)
{
	const struct Hook table[HOOK_COUNT] = {
		{Nil, @selector(setNeedsDisplay:), (IMP)needsdisplay,
		    "v20@0:8B16", NULL, NULL},
		{Nil, @selector(setNeedsDisplayInRect:), (IMP)needsdisplayinrect,
		    "v48@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16", NULL, NULL},
		{Nil, @selector(lockFocus), (IMP)lockfocus, "v16@0:8", NULL, NULL},
		{Nil, @selector(unlockFocus), (IMP)unlockfocus, "v16@0:8", NULL,
		    NULL},
		{Nil, @selector(showRelativeToRect:ofView:preferredEdge:),
		    (IMP)showpopover,
		    "v64@0:8{CGRect={CGPoint=dd}{CGSize=dd}}16@48Q56", NULL, NULL}
	};
	Method method;
	int i;

	calls = *c;
	if (!anchors)
		anchors = [NSMapTable weakToStrongObjectsMapTable];
	for (i = 0; i < HOOK_COUNT; i++) {
		if (hooks[i].method)
			continue;
		hooks[i] = table[i];
		hooks[i].class = i == HOOK_POPOVER ? NSPopover.class : NSView.class;
		method = class_getInstanceMethod(hooks[i].class, hooks[i].selector);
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
	[anchors removeAllObjects];
}

void
mak4_status_views_rendering(int value)
{
	rendering = value;
}

void
mak4_status_views_slot(NSView *root, NSRect slot)
{
	NSWindow *anchor;

	anchor = [anchors objectForKey:root];
	if (anchor && !NSIsEmptyRect(slot) && !NSEqualRects(anchor.frame, slot))
		[anchor setFrame:slot display:NO];
}
