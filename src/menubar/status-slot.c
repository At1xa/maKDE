#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdio.h>

#include "../objc.h"
#include "../objc-class.h"
#include "status-slot.h"
#include "weak-ivar.h"

static Class slotclass;
/* Includes superclass teardown: child releases may reenter retirement. */
static unsigned long live;
static Ivar buttonivar, contentivar;

static BOOL
opaque(id self, SEL selector)
{
	(void)self;
	(void)selector;
	return NO;
}

static id
weak(id self, Ivar ivar)
{
	return (id)mak4_weak_ivar_load(self, ivar_getOffset(ivar));
}

static id
hit(id self, SEL selector, CGPoint point)
{
	struct objc_super super = {self, objc_getClass("NSView")};
	id button, content, view, superview = MSG(id, self, "superview");
	CGPoint local;
	int inside;

	local = MSG2(CGPoint, self, "convertPoint:fromView:", CGPoint, point,
	    id, superview);
	inside = CGRectContainsPoint(MSG(CGRect, self, "bounds"), local);
	button = weak(self, buttonivar);
	/* The native button's root can be shorter than the full panel slot. */
	if (button && !MSG(BOOL, button, "isHidden") && inside)
		return button;
	content = weak(self, contentivar);
	/* Retired native custom roots can have a zero-height frame. */
	if (!button && content &&
	    MSG(id, content, "window") == MSG(id, self, "window") &&
	    content != self && inside) {
		view = MSG1(id, content, "hitTest:", CGPoint,
		    MSG2(CGPoint, MSG(id, content, "superview"),
		    "convertPoint:fromView:", CGPoint, point, id, superview));
		if (view)
			return view;
	}
	return ((id (*)(struct objc_super *, SEL, CGPoint))
	    objc_msgSendSuper)(&super, selector, point);
}

static void
destroy(id self, SEL selector)
{
	struct objc_super super = {self, objc_getClass("NSView")};

	mak4_weak_ivar_store(self, ivar_getOffset(buttonivar), NULL);
	mak4_weak_ivar_store(self, ivar_getOffset(contentivar), NULL);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super,
	    selector);
	live--;
}

static Class
createclass(void)
{
	Class type;
	/* Both local ivars are weak: skip zero pointers, scan two. */
	const uint8_t weak[] = {0x02, 0};

	type = mak4_class_allocate(objc_getClass("NSView"), "MAK4StatusSlot_", &slotclass);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "button", sizeof(id), "@") ||
	    !mak4_class_ivar(type, "content", sizeof(id), "@") ||
	    !mak4_class_method(type, "isOpaque", (IMP)opaque, NULL) ||
	    !mak4_class_method(type, "hitTest:", (IMP)hit, NULL) ||
	    !mak4_class_method(type, "dealloc", (IMP)destroy, NULL)) {
		objc_disposeClassPair(type);
		return Nil;
	}
	class_setWeakIvarLayout(type, weak);
	objc_registerClassPair(type);
	buttonivar = class_getInstanceVariable(type, "button");
	contentivar = class_getInstanceVariable(type, "content");
	return type;
}

/* Autoreleased, as ARC callers expect from a plain function. */
id
mak4_status_slot_create(CGRect frame, id button, id content)
{
	id view;

	if (!slotclass && !(slotclass = createclass()))
		return 0;
	view = MSG(id, (id)slotclass, "alloc");
	if (!view)
		return 0;
	live++;
	view = MSG1(id, view, "initWithFrame:", CGRect, frame);
	if (!view)
		return 0;
	mak4_weak_ivar_store(view, ivar_getOffset(buttonivar), button);
	mak4_weak_ivar_store(view, ivar_getOffset(contentivar), content);
	return MSG(id, view, "autorelease");
}

int
mak4_status_slot_clear(void)
{
	if (live)
		return 0;
	if (slotclass)
		objc_disposeClassPair(slotclass);
	slotclass = Nil;
	buttonivar = contentivar = NULL;
	return 1;
}
