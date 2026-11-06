#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "hosted-panel.h"
#include "weak-ivar.h"

/* NSEventType values and masks. */
enum {
	LEFTDOWN = 1, LEFTUP = 2, RIGHTDOWN = 3, RIGHTUP = 4, MOVED = 5,
	LEFTDRAGGED = 6, RIGHTDRAGGED = 7, ENTERED = 8, EXITED = 9,
	PRESSURE = 34
};
#define MASK(type) (1ULL << (type))
/* NSEventModifierFlagCommand. */
#define COMMAND (1UL << 20)
/* NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel,
 * NSBackingStoreBuffered. */
#define PANELSTYLE (1UL << 7)
#define BUFFERED 2

extern id NSApp;

struct State {
	struct Mak4HostedPanelCalls calls;
	double lastpointer;
	CGRect composed;
	BOOL hosted;
	id *monitored; /* weak, for the press monitor's block */
};

static Class panelclass;
static Ivar contentivar, monitorivar;
static ptrdiff_t stateoffset;
/* Includes superclass teardown: child releases may reenter retirement. */
static unsigned long live;

static struct State *
state(id panel)
{
	return (struct State *)((char *)panel + stateoffset);
}

static Class
nspanel(void)
{
	return objc_getClass("NSPanel");
}

static id
content(id panel, SEL selector)
{
	(void)selector;
	return (id)mak4_weak_ivar_load(panel, ivar_getOffset(contentivar));
}

static void
setcontent(id panel, SEL selector, id view)
{
	(void)selector;
	mak4_weak_ivar_store(panel, ivar_getOffset(contentivar), view);
}

static id
monitor(id panel, SEL selector)
{
	(void)selector;
	return object_getIvar(panel, monitorivar);
}

static void
stopmonitor(id panel)
{
	struct State *s = state(panel);
	id token;

	token = object_getIvar(panel, monitorivar);
	if (token)
		MSG1(void, CLS("NSEvent"), "removeMonitor:", id, token);
	object_setIvarWithStrongDefault(panel, monitorivar, 0);
	if (s->monitored) {
		objc_storeWeak(s->monitored, 0);
		free(s->monitored);
		s->monitored = NULL;
	}
}

static void
occlusion(id panel, SEL selector, BOOL visible)
{
	struct objc_super super = {panel, nspanel()};

	((void (*)(struct objc_super *, SEL, BOOL))objc_msgSendSuper)(
	    &super, selector, state(panel)->hosted ? YES : visible);
}

static CGRect
constrain(id panel, SEL selector, CGRect frame, id screen)
{
	(void)panel;
	(void)selector;
	(void)screen;
	return frame;
}

static CGRect
toscreen(id panel, SEL selector, CGRect rect)
{
	struct objc_super super = {panel, nspanel()};
	CGRect composed = state(panel)->composed;

	if (composed.size.width > 0 && composed.size.height > 0)
		return CGRectOffset(rect, CGRectGetMinX(composed),
		    CGRectGetMinY(composed));
	return ((CGRect (*)(struct objc_super *, SEL, CGRect))
	    objc_msgSendSuper)(&super, selector, rect);
}

static id
retarget(id panel, SEL selector, id event)
{
	id view, root;
	CGPoint point, local;
	CGRect bounds;
	unsigned long type, flags;

	(void)selector;
	view = content(panel, NULL);
	type = MSG(unsigned long, event, "type");
	switch (type) {
	case LEFTDOWN:
	case LEFTUP:
	case LEFTDRAGGED:
	case RIGHTDOWN:
	case RIGHTUP:
	case RIGHTDRAGGED:
		flags = MSG(unsigned long, event, "modifierFlags");
		if (!view || MSG(id, view, "window") != panel || (flags & COMMAND))
			break;
		point = MSG(CGPoint, event, "locationInWindow");
		root = MSG(id, panel, "contentView");
		if (!CGRectContainsPoint(MSG2(CGRect, root, "convertRect:toView:",
		    CGRect, MSG(CGRect, root, "bounds"), id, 0), point))
			break;
		bounds = MSG(CGRect, view, "bounds");
		local = MSG2(CGPoint, view, "convertPoint:fromView:", CGPoint,
		    point, id, 0);
		/* AppKit 14.5 NSStatusBarWindow retargeting: nearest content
		 * point, excluding the bottom and right outer pixels. */
		local.x = CGRectGetMaxX(bounds) - 1 < local.x ?
		    CGRectGetMaxX(bounds) - 1 : local.x;
		local.x = CGRectGetMinX(bounds) < local.x ? local.x :
		    CGRectGetMinX(bounds);
		local.y = CGRectGetMaxY(bounds) < local.y ? CGRectGetMaxY(bounds) :
		    local.y;
		local.y = CGRectGetMinY(bounds) + 1 < local.y ? local.y :
		    CGRectGetMinY(bounds) + 1;
		point = MSG2(CGPoint, view, "convertPoint:toView:", CGPoint, local,
		    id, 0);
		return ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long,
		    double, long, id, long, long, float))objc_msgSend)(
		    CLS("NSEvent"), sel_registerName("mouseEventWithType:"
		    "location:modifierFlags:timestamp:windowNumber:context:"
		    "eventNumber:clickCount:pressure:"), type, point, flags,
		    MSG(double, event, "timestamp"),
		    MSG(long, panel, "windowNumber"), 0,
		    MSG(long, event, "eventNumber"),
		    MSG(long, event, "clickCount"), MSG(float, event, "pressure"));
	default:
		break;
	}
	return event;
}

static void
watch(id panel, int right)
{
	struct State *s = state(panel);
	unsigned long long mask;
	id *weak, token;
	SEL add;
	Method method;

	mask = right ? MASK(RIGHTUP) | MASK(RIGHTDRAGGED) :
	    MASK(LEFTUP) | MASK(LEFTDRAGGED);
	mask |= MASK(PRESSURE);
	/* Placement 1 precedes the owner's nextEventMatchingMask loop. */
	add = sel_registerName(
	    "addLocalMonitorForEventsMatchingMask:placement:handler:");
	method = class_getClassMethod(objc_getClass("NSEvent"), add);
	if (!method || strcmp(method_getTypeEncoding(method),
	    "@40@0:8Q16q24@?32") || !(weak = calloc(1, sizeof(*weak))))
		return;
	objc_storeWeak(weak, panel);
	s->monitored = weak;
	token = ((id (*)(id, SEL, unsigned long long, long, id (^)(id)))
	    objc_msgSend)(CLS("NSEvent"), add, mask, 1, ^id(id next) {
		id current = objc_loadWeakRetained(weak), result = next;

		if (current && MSG(id, next, "window") == current) {
			if (MSG(unsigned long, next, "type") ==
			    (right ? RIGHTUP : LEFTUP))
				stopmonitor(current);
			result = retarget(current, NULL, next);
		}
		if (current)
			CFRelease(current);
		return result;
	});
	object_setIvarWithStrongDefault(panel, monitorivar, token);
}

static void
sendevent(id panel, SEL selector, id event)
{
	struct State *s = state(panel);
	struct objc_super super = {panel, nspanel()};
	unsigned long type = MSG(unsigned long, event, "type");
	id original;

	if (type == MOVED || type == ENTERED || type == EXITED) {
		s->lastpointer = MSG(double, event, "timestamp");
		if (s->calls.pointer)
			s->calls.pointer(panel, event);
	}
	if ((type == LEFTDOWN || type == LEFTUP) && s->calls.press)
		s->calls.press(panel, event, s->lastpointer);
	original = event;
	event = retarget(panel, NULL, event);
	if (event != original)
		mak4_hosted_current_event(event);
	type = MSG(unsigned long, event, "type");
	if (!object_getIvar(panel, monitorivar) && content(panel, NULL) &&
	    (type == LEFTDOWN || type == RIGHTDOWN))
		watch(panel, type == RIGHTDOWN);
	((void (*)(struct objc_super *, SEL, id))objc_msgSendSuper)(
	    &super, selector, event);
}

static void
closepanel(id panel, SEL selector)
{
	struct objc_super super = {panel, nspanel()};

	stopmonitor(panel);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(
	    &super, selector);
}

static void
destroy(id panel, SEL selector)
{
	struct objc_super super = {panel, nspanel()};

	stopmonitor(panel);
	setcontent(panel, NULL, 0);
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
	method = class_getInstanceMethod(nspanel(), selector);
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
	type = objc_allocateClassPair(nspanel(), name, 0);
	if (!type)
		return Nil;
	for (alignment = 0; ((size_t)1 << alignment) < sizeof(void *); alignment++)
		;
	if (!class_addIvar(type, "_itemContent", sizeof(id), alignment, "@") ||
	    !class_addIvar(type, "_pressMonitor", sizeof(id), alignment, "@") ||
	    !class_addIvar(type, "state", sizeof(struct State), alignment,
	    "{State=}") ||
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

/* Autoreleased. */
id
mak4_hosted_panel_create(CGRect frame, const struct Mak4HostedPanelCalls *calls)
{
	id panel;

	if (!panelclass && !(panelclass = createclass()))
		return 0;
	panel = MSG(id, (id)panelclass, "alloc");
	if (!panel)
		return 0;
	live++;
	panel = MSG4(id, panel, "initWithContentRect:styleMask:backing:defer:",
	    CGRect, frame, unsigned long, PANELSTYLE, unsigned long, BUFFERED,
	    BOOL, NO);
	if (!panel)
		return 0;
	if (calls)
		state(panel)->calls = *calls;
	return MSG(id, panel, "autorelease");
}

void
mak4_hosted_panel_content(id panel, id view)
{
	setcontent(panel, NULL, view);
}

void
mak4_hosted_panel_frame(id panel, CGRect frame)
{
	if (panelclass && panel && MSG1(BOOL, panel, "isKindOfClass:", Class,
	    panelclass))
		state(panel)->composed = frame;
}

void
mak4_hosted_panel_input(id panel, int hosted)
{
	state(panel)->hosted = hosted != 0;
}

void
mak4_hosted_current_event(id event)
{
	SEL setter;
	Method method;

	setter = sel_registerName("_setCurrentEvent:");
	method = class_getInstanceMethod(objc_getClass("NSApplication"), setter);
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
