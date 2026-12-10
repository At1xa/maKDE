#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <ptrauth.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../objc-hook.h"
#include "../objc.h"
#include "tray-accessibility.h"

extern id NSAccessibilityButtonRole, NSAccessibilityGroupRole;
extern id NSAccessibilitySliderRole, NSAccessibilityIncrementorRole;
extern id objc_storeWeak(id *location, id obj);
extern void objc_destroyWeak(id *location);

struct control_data {
	id slot;
	id descriptor;
};

struct view_data {
	BOOL (^press)(void);
	BOOL (^control_request)(id);
	id tray_controls;
	id controls;
};

struct objc_class_stub {
	uintptr_t isa;
	Class (*__ptrauth(ptrauth_key_function_pointer, 1, 0xc671)
	               initializer)(void *, uintptr_t);
};

static Class ctrl_class;
static ptrdiff_t ctrl_offset;
static Class view_class;
static ptrdiff_t view_offset;

static struct control_data *
ctrl_state(id self)
{
	return (struct control_data *)((char *)self + ctrl_offset);
}

static struct view_data *
view_state(id self)
{
	return (struct view_data *)((char *)self + view_offset);
}

static void
assign_block(void *field, void *block)
{
	void **slot = field;
	void *copy = block ? Block_copy(block) : NULL;

	if (*slot)
		Block_release(*slot);
	*slot = copy;
}

static int
shown(id v)
{
	id win;

	if (!v || MSG(BOOL, v, "isHiddenOrHasHiddenAncestor"))
		return 0;
	win = MSG(id, v, "window");
	if (!win || !MSG(BOOL, win, "isVisible") ||
	    !MSG(BOOL, win, "isOnActiveSpace"))
		return 0;
	return !CGRectIsEmpty(MSG(CGRect, v, "bounds"));
}

static int
numbers(id value, unsigned long count)
{
	unsigned long i;
	id n;

	if (!mak4_kind(value, "NSArray") || mak4_count(value) != count)
		return 0;
	for (i = 0; i < count; i++) {
		n = mak4_at(value, i);
		if (!mak4_kind(n, "NSNumber") || !isfinite(mak4_double(n)))
			return 0;
	}
	return 1;
}

id
mak4_tray_accessibility_command(long item, id control)
{
	CFStringRef s = CFStringCreateWithFormat(NULL, NULL, CFSTR("%ld %@"),
	                                         item, (CFStringRef)control);

	return s ? MSG(id, (id)s, "autorelease") : nil;
}

void
mak4_tray_accessibility_metadata(id view, id meta)
{
	id label, enabled, controls, cur, accepted, ids, c, cid;
	unsigned long i, n;

	label = mak4_get(meta, "axLabel");
	MSG1(void, view, "setAccessibilityLabel:", id,
	     mak4_kind(label, "NSString") ? label : nil);
	enabled = mak4_get(meta, "axEnabled");
	MSG1(void, view, "setAccessibilityEnabled:", BOOL,
	     mak4_kind(enabled, "NSNumber") && mak4_flag(enabled));
	controls = mak4_get(meta, "axControls");
	cur = MSG(id, view, "trayControls");
	if (cur && MSG1(BOOL, cur, "isEqual:", id, controls))
		return;
	if (!mak4_kind(controls, "NSArray") || !mak4_count(controls) ||
	    mak4_count(controls) > 256) {
		MSG1(void, view, "setTrayControls:", id,
		     MSG(id, CLS("NSArray"), "array"));
		return;
	}
	accepted = MSG(id, CLS("NSMutableArray"), "new");
	ids = MSG(id, CLS("NSMutableSet"), "new");
	n = mak4_count(controls);
	for (i = 0; i < n; i++) {
		c = mak4_at(controls, i);
		if (!mak4_kind(c, "NSDictionary") ||
		    !mak4_kind((cid = mak4_get(c, "id")), "NSString") ||
		    !mak4_length(cid) || mak4_length(cid) > 32 ||
		    MSG1(BOOL, ids, "containsObject:", id, cid) ||
		    !mak4_kind(mak4_get(c, "label"), "NSString") ||
		    !mak4_kind(mak4_get(c, "enabled"), "NSNumber") ||
		    !numbers(mak4_get(c, "frame"), 4) ||
		    !numbers(mak4_get(c, "size"), 2)) {
			MSG(void, accepted, "removeAllObjects");
			break;
		}
		MSG1(void, ids, "addObject:", id, cid);
		MSG1(void, accepted, "addObject:", id, c);
	}
	MSG1(void, view, "setTrayControls:", id, accepted);
	CFRelease(accepted);
	CFRelease(ids);
}

static void
ctrl_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self,
	                            objc_getClass("NSAccessibilityElement") };
	struct control_data *s = ctrl_state(self);

	objc_destroyWeak(&s->slot);
	mak4_assign(&s->descriptor, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
ctrl_get_slot(id self, SEL cmd)
{
	id slot = objc_loadWeakRetained(&ctrl_state(self)->slot);

	(void)cmd;
	return slot ? MSG(id, slot, "autorelease") : nil;
}

static void
ctrl_set_slot(id self, SEL cmd, id slot)
{
	(void)cmd;
	objc_storeWeak(&ctrl_state(self)->slot, slot);
}

static id
ctrl_get_descriptor(id self, SEL cmd)
{
	(void)cmd;
	return ctrl_state(self)->descriptor;
}

static void
ctrl_set_descriptor(id self, SEL cmd, id desc)
{
	struct control_data *s = ctrl_state(self);
	id copy;

	(void)cmd;
	copy = desc ? MSG(id, desc, "copy") : nil;
	mak4_assign(&s->descriptor, copy);
	if (copy)
		CFRelease(copy);
}

static id
ctrl_parent(id self, SEL cmd)
{
	return ctrl_get_slot(self, cmd);
}

static id
ctrl_label(id self, SEL cmd)
{
	(void)cmd;
	return mak4_get(ctrl_state(self)->descriptor, "label");
}

static BOOL
ctrl_enabled(id self, SEL cmd)
{
	struct control_data *s = ctrl_state(self);
	id slot __attribute__((cleanup(mak4_releasing))) =
		objc_loadWeakRetained(&s->slot);

	(void)cmd;
	return slot && MSG(BOOL, slot, "isAccessibilityEnabled") &&
	       mak4_flag(mak4_get(s->descriptor, "enabled"));
}

static id
ctrl_role(id self, SEL cmd)
{
	id role = mak4_get(ctrl_state(self)->descriptor, "role");

	(void)cmd;
	return mak4_kind(role, "NSString") ? role : NSAccessibilityButtonRole;
}

static id
ctrl_value(id self, SEL cmd)
{
	id v = mak4_get(ctrl_state(self)->descriptor, "value");

	(void)cmd;
	return mak4_kind(v, "NSString") || mak4_kind(v, "NSNumber") ? v : nil;
}

static CGRect
ctrl_frame(id self, SEL cmd)
{
	struct control_data *s = ctrl_state(self);
	id slot __attribute__((cleanup(mak4_releasing))) =
		objc_loadWeakRetained(&s->slot);
	id r, sz, win;
	CGRect bounds, f, converted;

	(void)cmd;
	if (!slot)
		return CGRectZero;
	r = mak4_get(s->descriptor, "frame");
	sz = mak4_get(s->descriptor, "size");
	bounds = MSG(CGRect, slot, "bounds");
	f = CGRectMake(
		mak4_double(mak4_at(r, 0)) +
			(bounds.size.width - mak4_double(mak4_at(sz, 0))) /
				2.0,
		mak4_double(mak4_at(r, 1)) +
			(bounds.size.height - mak4_double(mak4_at(sz, 1))) /
				2.0,
		mak4_double(mak4_at(r, 2)), mak4_double(mak4_at(r, 3)));
	f = CGRectIntersection(f, bounds);
	if (CGRectIsEmpty(f))
		return CGRectZero;
	win = MSG(id, slot, "window");
	if (!win)
		return CGRectZero;
	converted =
		MSG2(CGRect, slot, "convertRect:toView:", CGRect, f, id, nil);
	return MSG1(CGRect, win, "convertRectToScreen:", CGRect, converted);
}

static BOOL
ctrl_is_element(id self, SEL cmd)
{
	struct control_data *s = ctrl_state(self);
	id slot __attribute__((cleanup(mak4_releasing))) =
		objc_loadWeakRetained(&s->slot);
	id children;
	unsigned long idx;

	(void)cmd;
	if (!shown(slot) || !view_state(slot)->control_request)
		return NO;
	children = MSG(id, slot, "accessibilityChildren");
	if (!children)
		return NO;
	idx = MSG1(unsigned long, children, "indexOfObjectIdenticalTo:", id,
	           self);
	return idx != (unsigned long)LONG_MAX &&
	       !CGRectIsEmpty(ctrl_frame(self, NULL));
}

static BOOL
ctrl_perform_press(id self, SEL cmd)
{
	struct control_data *s = ctrl_state(self);
	id slot __attribute__((cleanup(mak4_releasing))) =
		objc_loadWeakRetained(&s->slot);
	BOOL (^req)(id);
	BOOL ok;

	(void)cmd;
	if (!slot || !ctrl_is_element(self, NULL) || !ctrl_enabled(self, NULL))
		return NO;
	req = view_state(slot)->control_request;
	if (!req)
		return NO;
	req = Block_copy(req);
	ok = req(mak4_get(s->descriptor, "id"));
	Block_release(req);
	return ok;
}

static BOOL
ctrl_selector_allowed(id self, SEL cmd, SEL sel)
{
	struct objc_super super = { self,
	                            objc_getClass("NSAccessibilityElement") };
	id role;

	if (sel == sel_registerName("accessibilityPerformIncrement") ||
	    sel == sel_registerName("accessibilityPerformDecrement")) {
		role = ctrl_role(self, NULL);
		return MSG1(BOOL, role, "isEqual:", id,
		            NSAccessibilitySliderRole) ||
		       MSG1(BOOL, role, "isEqual:", id,
		            NSAccessibilityIncrementorRole);
	}
	return ((BOOL (*)(struct objc_super *, SEL, SEL))objc_msgSendSuper)(
		&super, cmd, sel);
}

static BOOL
ctrl_adjust(id self, const char *action)
{
	struct control_data *s = ctrl_state(self);
	id slot __attribute__((cleanup(mak4_releasing))) =
		objc_loadWeakRetained(&s->slot);
	BOOL (^req)(id);
	CFStringRef arg;
	BOOL ok;

	if (!slot || !ctrl_is_element(self, NULL) ||
	    !ctrl_enabled(self, NULL) ||
	    !ctrl_selector_allowed(
		    self, sel_registerName("isAccessibilitySelectorAllowed:"),
		    sel_registerName("accessibilityPerformIncrement")))
		return NO;
	req = view_state(slot)->control_request;
	if (!req)
		return NO;
	arg = CFStringCreateWithFormat(
		NULL, NULL, CFSTR("%@ %s"),
		(CFStringRef)mak4_get(s->descriptor, "id"), action);
	if (!arg)
		return NO;
	req = Block_copy(req);
	ok = req(MSG(id, (id)arg, "autorelease"));
	Block_release(req);
	return ok;
}

static BOOL
ctrl_increment(id self, SEL cmd)
{
	(void)cmd;
	return ctrl_adjust(self, "increment");
}

static BOOL
ctrl_decrement(id self, SEL cmd)
{
	(void)cmd;
	return ctrl_adjust(self, "decrement");
}

static Class
init_ctrl_class(void)
{
	Class type;

	if (ctrl_class)
		return ctrl_class;
	if ((type = objc_lookUpClass("MAK4TrayControl"))) {
		ctrl_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		ctrl_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSAccessibilityElement"),
	                              "MAK4TrayControl", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct control_data),
	                     "{Mak4TrayControl=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)ctrl_dealloc, NULL) ||
	    !mak4_class_method(type, "slot", (IMP)ctrl_get_slot, "@@:") ||
	    !mak4_class_method(type, "setSlot:", (IMP)ctrl_set_slot, "v@:@") ||
	    !mak4_class_method(type, "descriptor", (IMP)ctrl_get_descriptor,
	                       "@@:") ||
	    !mak4_class_method(type, "setDescriptor:",
	                       (IMP)ctrl_set_descriptor, "v@:@") ||
	    !mak4_class_method(type, "accessibilityParent", (IMP)ctrl_parent,
	                       "@@:") ||
	    !mak4_class_method(type, "accessibilityLabel", (IMP)ctrl_label,
	                       "@@:") ||
	    !mak4_class_method(type, "isAccessibilityEnabled",
	                       (IMP)ctrl_enabled, "B@:") ||
	    !mak4_class_method(type, "accessibilityRole", (IMP)ctrl_role,
	                       "@@:") ||
	    !mak4_class_method(type, "accessibilityValue", (IMP)ctrl_value,
	                       "@@:") ||
	    !mak4_class_method(type, "isAccessibilityElement",
	                       (IMP)ctrl_is_element, "B@:") ||
	    !mak4_class_method(type, "accessibilityFrame", (IMP)ctrl_frame,
	                       "{CGRect={CGPoint=dd}{CGSize=dd}}@:") ||
	    !mak4_class_method(type, "accessibilityPerformPress",
	                       (IMP)ctrl_perform_press, "B@:") ||
	    !mak4_class_method(type, "isAccessibilitySelectorAllowed:",
	                       (IMP)ctrl_selector_allowed, NULL) ||
	    !mak4_class_method(type, "accessibilityPerformIncrement",
	                       (IMP)ctrl_increment, "B@:") ||
	    !mak4_class_method(type, "accessibilityPerformDecrement",
	                       (IMP)ctrl_decrement, "B@:")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	ctrl_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	ctrl_class = type;
	return type;
}

static void
view_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSView") };
	struct view_data *s = view_state(self);

	assign_block(&s->press, NULL);
	assign_block(&s->control_request, NULL);
	mak4_assign(&s->tray_controls, nil);
	mak4_assign(&s->controls, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static BOOL (^view_get_press(id self, SEL cmd))(void)
{
	(void)cmd;
	return view_state(self)->press;
}

static void
view_set_press(id self, SEL cmd, BOOL (^block)(void))
{
	(void)cmd;
	assign_block(&view_state(self)->press, block);
}

static BOOL (^view_get_request(id self, SEL cmd))(id)
{
	(void)cmd;
	return view_state(self)->control_request;
}

static void
view_set_request(id self, SEL cmd, BOOL (^block)(id))
{
	(void)cmd;
	assign_block(&view_state(self)->control_request, block);
}

static id
view_get_controls(id self, SEL cmd)
{
	(void)cmd;
	return view_state(self)->tray_controls;
}

static void
view_set_controls(id self, SEL cmd, id controls)
{
	struct view_data *s = view_state(self);
	id copy, next, d, el, old, did;
	unsigned long i, n, j, on;
	Class cls;
	int created;

	(void)cmd;
	if (s->tray_controls == controls ||
	    (s->tray_controls &&
	     MSG1(BOOL, s->tray_controls, "isEqual:", id, controls)))
		return;
	copy = controls ? MSG(id, controls, "copy") : nil;
	mak4_assign(&s->tray_controls, copy);
	if (copy)
		CFRelease(copy);
	next = MSG(id, CLS("NSMutableArray"), "new");
	cls = init_ctrl_class();
	n = mak4_count(controls);
	on = mak4_count(s->controls);
	for (i = 0; i < n; i++) {
		d = mak4_at(controls, i);
		did = mak4_get(d, "id");
		el = nil;
		for (j = 0; j < on; j++) {
			old = mak4_at(s->controls, j);
			if (MSG1(BOOL,
			         mak4_get(ctrl_state(old)->descriptor, "id"),
			         "isEqual:", id, did)) {
				el = old;
				break;
			}
		}
		created = 0;
		if (!el && cls) {
			el = MSG(id, (id)cls, "new");
			created = 1;
		}
		if (el) {
			ctrl_set_slot(el, NULL, self);
			ctrl_set_descriptor(el, NULL, d);
			MSG1(void, next, "addObject:", id, el);
			if (created)
				CFRelease(el);
		}
	}
	mak4_assign(&s->controls, next);
	CFRelease(next);
}

static id
view_children(id self, SEL cmd)
{
	struct view_data *s = view_state(self);

	(void)cmd;
	return shown(self) && s->control_request ?
	               s->controls :
	               MSG(id, CLS("NSArray"), "array");
}

static BOOL
view_is_element(id self, SEL cmd)
{
	struct view_data *s = view_state(self);

	(void)cmd;
	return (s->press || (mak4_count(s->controls) && s->control_request)) &&
	       mak4_length(MSG(id, self, "accessibilityLabel")) && shown(self);
}

static id
view_role(id self, SEL cmd)
{
	(void)cmd;
	return mak4_count(view_state(self)->controls) ?
	               NSAccessibilityGroupRole :
	               NSAccessibilityButtonRole;
}

static BOOL
view_perform_press(id self, SEL cmd)
{
	struct view_data *s = view_state(self);
	BOOL (^press)(void);
	BOOL ok;

	(void)cmd;
	if (mak4_count(s->controls) || !view_is_element(self, NULL) ||
	    !MSG(BOOL, self, "isAccessibilityEnabled") || !s->press)
		return NO;
	press = Block_copy(s->press);
	ok = press();
	Block_release(press);
	return ok;
}

static Class
init_view_class(void *stub, uintptr_t arg)
{
	Class type;

	(void)stub;
	(void)arg;
	if (view_class)
		return view_class;
	if ((type = objc_lookUpClass("MAK4TrayAccessibleView"))) {
		view_offset = ivar_getOffset(
			class_getInstanceVariable(type, "data"));
		view_class = type;
		return type;
	}
	type = objc_allocateClassPair(objc_getClass("NSView"),
	                              "MAK4TrayAccessibleView", 0);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct view_data),
	                     "{Mak4TrayAccessibleView=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)view_dealloc, NULL) ||
	    !mak4_class_method(type, "trayPress", (IMP)view_get_press,
	                       "@?@:") ||
	    !mak4_class_method(type, "setTrayPress:", (IMP)view_set_press,
	                       "v@:@?") ||
	    !mak4_class_method(type, "trayControlRequest",
	                       (IMP)view_get_request, "@?@:") ||
	    !mak4_class_method(type, "setTrayControlRequest:",
	                       (IMP)view_set_request, "v@:@?") ||
	    !mak4_class_method(type, "trayControls", (IMP)view_get_controls,
	                       "@@:") ||
	    !mak4_class_method(type, "setTrayControls:",
	                       (IMP)view_set_controls, "v@:@") ||
	    !mak4_class_method(type, "accessibilityChildren",
	                       (IMP)view_children, "@@:") ||
	    !mak4_class_method(type, "isAccessibilityElement",
	                       (IMP)view_is_element, "B@:") ||
	    !mak4_class_method(type, "accessibilityRole", (IMP)view_role,
	                       "@@:") ||
	    !mak4_class_method(type, "accessibilityPerformPress",
	                       (IMP)view_perform_press, "B@:")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	view_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	view_class = type;
	return type;
}

Class
mak4_tray_accessible_view_class(void)
{
	return init_view_class(NULL, 0);
}

const struct objc_class_stub mak4_tray_accessible_view_stub __asm(
	"_OBJC_CLASS_$_MAK4TrayAccessibleView") = { 1, init_view_class };
