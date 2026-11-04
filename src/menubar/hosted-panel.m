#import <AppKit/AppKit.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

#include "hosted-panel.h"
#include "weak-ivar.h"

struct State {
	struct Mak4HostedPanelCalls calls;
	double lastpointer;
	NSRect composed;
	BOOL hosted;
};

static Class panelclass;
static Ivar contentivar, monitorivar;
static ptrdiff_t stateoffset;
/* Includes superclass teardown: child releases may reenter retirement. */
static unsigned long live;

static struct State *
state(__unsafe_unretained id panel)
{
	return (struct State *)((char *)(__bridge void *)panel + stateoffset);
}

static id
content(__unsafe_unretained id panel, SEL selector)
{
	(void)selector;
	return (__bridge id)mak4_weak_ivar_load((__bridge void *)panel,
	    ivar_getOffset(contentivar));
}

static void
setcontent(__unsafe_unretained id panel, SEL selector, id view)
{
	(void)selector;
	mak4_weak_ivar_store((__bridge void *)panel, ivar_getOffset(contentivar),
	    (__bridge void *)view);
}

static id
monitor(__unsafe_unretained id panel, SEL selector)
{
	(void)selector;
	return object_getIvar(panel, monitorivar);
}

static void
stopmonitor(__unsafe_unretained id panel)
{
	id token;

	token = object_getIvar(panel, monitorivar);
	if (token)
		[NSEvent removeMonitor:token];
	object_setIvarWithStrongDefault(panel, monitorivar, nil);
}

static void
occlusion(__unsafe_unretained id panel, SEL selector, BOOL visible)
{
	struct objc_super super = {panel, NSPanel.class};

	((void (*)(struct objc_super *, SEL, BOOL))objc_msgSendSuper)(
	    &super, selector, state(panel)->hosted ? YES : visible);
}

static NSRect
constrain(__unsafe_unretained id panel, SEL selector, NSRect frame,
    NSScreen *screen)
{
	(void)panel;
	(void)selector;
	(void)screen;
	return frame;
}

static NSRect
toscreen(__unsafe_unretained id panel, SEL selector, NSRect rect)
{
	NSRect composed;
	struct objc_super super = {panel, NSPanel.class};

	composed = state(panel)->composed;
	if (!NSIsEmptyRect(composed))
		return NSOffsetRect(rect, NSMinX(composed), NSMinY(composed));
	return ((NSRect (*)(struct objc_super *, SEL, NSRect))
	    objc_msgSendSuper)(&super, selector, rect);
}

static NSEvent *
retarget(__unsafe_unretained NSPanel *panel, SEL selector, NSEvent *event)
{
	NSView *view;
	NSPoint point, local;
	NSRect bounds;

	(void)selector;
	view = content(panel, NULL);
	switch (event.type) {
	case NSEventTypeLeftMouseDown:
	case NSEventTypeLeftMouseUp:
	case NSEventTypeLeftMouseDragged:
	case NSEventTypeRightMouseDown:
	case NSEventTypeRightMouseUp:
	case NSEventTypeRightMouseDragged:
		if (!view || view.window != panel ||
		    (event.modifierFlags & NSEventModifierFlagCommand))
			break;
		point = event.locationInWindow;
		if (!NSPointInRect(point, [panel.contentView
		    convertRect:panel.contentView.bounds toView:nil]))
			break;
		bounds = view.bounds;
		local = [view convertPoint:point fromView:nil];
		/* AppKit 14.5 NSStatusBarWindow retargeting: nearest content
		 * point, excluding the bottom and right outer pixels. */
		local.x = NSMaxX(bounds) - 1 < local.x ?
		    NSMaxX(bounds) - 1 : local.x;
		local.x = NSMinX(bounds) < local.x ? local.x : NSMinX(bounds);
		local.y = NSMaxY(bounds) < local.y ? NSMaxY(bounds) : local.y;
		local.y = NSMinY(bounds) + 1 < local.y ? local.y :
		    NSMinY(bounds) + 1;
		point = [view convertPoint:local toView:nil];
		return [NSEvent mouseEventWithType:event.type location:point
		    modifierFlags:event.modifierFlags timestamp:event.timestamp
		    windowNumber:panel.windowNumber context:nil
		    eventNumber:event.eventNumber clickCount:event.clickCount
		    pressure:event.pressure];
	default:
		break;
	}
	return event;
}

static void
sendevent(__unsafe_unretained NSPanel *panel, SEL selector, NSEvent *event)
{
	struct State *s;
	struct objc_super super = {panel, NSPanel.class};
	NSEvent *original;
	NSEventMask mask;
	BOOL right;
	SEL add;
	Method method;
	id token;
	__weak NSPanel *weak;
	NSEvent *(^handler)(NSEvent *);

	s = state(panel);
	if (event.type == NSEventTypeMouseMoved ||
	    event.type == NSEventTypeMouseEntered ||
	    event.type == NSEventTypeMouseExited) {
		s->lastpointer = event.timestamp;
		if (s->calls.pointer)
			s->calls.pointer(panel, event);
	}
	if ((event.type == NSEventTypeLeftMouseDown ||
	    event.type == NSEventTypeLeftMouseUp) && s->calls.press)
		s->calls.press(panel, event, s->lastpointer);
	original = event;
	event = retarget(panel, NULL, event);
	if (event != original)
		mak4_hosted_current_event(event);
	if (!object_getIvar(panel, monitorivar) &&
	    content(panel, NULL) &&
	    (event.type == NSEventTypeLeftMouseDown ||
	    event.type == NSEventTypeRightMouseDown)) {
		right = event.type == NSEventTypeRightMouseDown;
		mask = right ? NSEventMaskRightMouseUp | NSEventMaskRightMouseDragged :
		    NSEventMaskLeftMouseUp | NSEventMaskLeftMouseDragged;
		mask |= NSEventMaskPressure;
		weak = panel;
		handler = ^NSEvent *(NSEvent *next) {
			NSPanel *current = weak;

			if (!current || next.window != current)
				return next;
			if (next.type == (right ? NSEventTypeRightMouseUp :
			    NSEventTypeLeftMouseUp))
				stopmonitor(current);
			return retarget(current, NULL, next);
		};
		/* Placement 1 precedes the owner's nextEventMatchingMask loop. */
		add = sel_registerName(
		    "addLocalMonitorForEventsMatchingMask:placement:handler:");
		method = class_getClassMethod(NSEvent.class, add);
		if (method && !strcmp(method_getTypeEncoding(method),
		    "@40@0:8Q16q24@?32")) {
			token = ((id (*)(id, SEL, NSEventMask, NSInteger, id))
			    objc_msgSend)(NSEvent.class, add, mask, 1, handler);
			object_setIvarWithStrongDefault(panel, monitorivar, token);
		}
	}
	((void (*)(struct objc_super *, SEL, id))objc_msgSendSuper)(
	    &super, selector, event);
}

static void
closepanel(__unsafe_unretained id panel, SEL selector)
{
	struct objc_super super = {panel, NSPanel.class};

	stopmonitor(panel);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(
	    &super, selector);
}

static void
destroy(__unsafe_unretained id panel, SEL selector)
{
	struct objc_super super = {panel, NSPanel.class};

	stopmonitor(panel);
	setcontent(panel, NULL, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(
	    &super, selector);
	live--;
}

static int
add(Class type, const char *name, IMP implementation)
{
	SEL selector;
	Method method;

	selector = sel_registerName(name);
	method = class_getInstanceMethod(NSPanel.class, selector);
	return method && class_addMethod(type, selector, implementation,
	    method_getTypeEncoding(method));
}

static Class
createclass(void)
{
	Class type;
	char name[96];
	unsigned int suffix = 0;
	uint8_t alignment;
	const uint8_t weak[] = {0x01, 0}, strong[] = {0x11, 0};

	do {
		snprintf(name, sizeof(name), "MAK4HostedPanel_%p_%u",
		    (void *)&panelclass, suffix++);
	} while (objc_lookUpClass(name));
	type = objc_allocateClassPair(NSPanel.class, name, 0);
	if (!type)
		return Nil;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	if (!class_addIvar(type, "_itemContent", sizeof(id), alignment, @encode(id)) ||
	    !class_addIvar(type, "_pressMonitor", sizeof(id), alignment, @encode(id)) ||
	    !class_addIvar(type, "state", sizeof(struct State), alignment,
	    @encode(struct State)) ||
	    !add(type, "_setOcclusionStateIsVisible:", (IMP)occlusion) ||
	    !add(type, "constrainFrameRect:toScreen:", (IMP)constrain) ||
	    !add(type, "convertRectToScreen:", (IMP)toscreen) ||
	    !add(type, "sendEvent:", (IMP)sendevent) ||
	    !add(type, "close", (IMP)closepanel) ||
	    !add(type, "dealloc", (IMP)destroy) ||
	    !class_addMethod(type, sel_registerName("itemContent"),
	    (IMP)content, "@16@0:8") ||
	    !class_addMethod(type, sel_registerName("setItemContent:"),
	    (IMP)setcontent, "v24@0:8@16") ||
	    !class_addMethod(type, sel_registerName("pressMonitor"),
	    (IMP)monitor, "@16@0:8") ||
	    !class_addMethod(type, sel_registerName("retargetItemEvent:"),
	    (IMP)retarget, "@24@0:8@16")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	class_setWeakIvarLayout(type, weak);
	class_setIvarLayout(type, strong);
	objc_registerClassPair(type);
	contentivar = class_getInstanceVariable(type, "_itemContent");
	monitorivar = class_getInstanceVariable(type, "_pressMonitor");
	stateoffset = ivar_getOffset(class_getInstanceVariable(type, "state"));
	return type;
}

NSPanel *
mak4_hosted_panel_create(NSRect frame, const struct Mak4HostedPanelCalls *calls)
{
	NSPanel *panel;

	if (!panelclass && !(panelclass = createclass()))
		return nil;
	panel = [panelclass alloc];
	if (!panel)
		return nil;
	live++;
	panel = [panel initWithContentRect:frame
	    styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
	    backing:NSBackingStoreBuffered defer:NO];
	if (panel && calls)
		state(panel)->calls = *calls;
	return panel;
}

void
mak4_hosted_panel_content(NSPanel *panel, NSView *view)
{
	setcontent(panel, NULL, view);
}

void
mak4_hosted_panel_frame(NSWindow *panel, NSRect frame)
{
	if (panelclass && [panel isKindOfClass:panelclass])
		state(panel)->composed = frame;
}

void
mak4_hosted_panel_input(NSPanel *panel, int hosted)
{
	state(panel)->hosted = hosted != 0;
}

void
mak4_hosted_current_event(NSEvent *event)
{
	SEL setter;
	Method method;

	setter = sel_registerName("_setCurrentEvent:");
	method = class_getInstanceMethod(NSApplication.class, setter);
	if (method && !strcmp(method_getTypeEncoding(method), "v24@0:8@16"))
		((void (*)(id, SEL, id))objc_msgSend)(NSApp, setter, event);
}

int
mak4_hosted_panel_clear(void)
{
	if (live)
		return 0;
	if (panelclass)
		objc_disposeClassPair(panelclass);
	panelclass = Nil;
	contentivar = monitorivar = NULL;
	stateoffset = 0;
	return 1;
}
