#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

#include "status-ax-target.h"

static int
responds(id value, const char *name)
{
	return ((signed char (*)(id, SEL, SEL))objc_msgSend)(value,
	    sel_registerName("respondsToSelector:"), sel_registerName(name));
}

static id
object(id value, const char *name)
{
	return ((id (*)(id, SEL))objc_msgSend)(value, sel_registerName(name));
}

int
mak4_status_ax_enabled(void *value)
{
	id item = value;

	if (!item)
		return 0;
	if (((signed char (*)(id, SEL, Class))objc_msgSend)(item,
	    sel_registerName("isKindOfClass:"), objc_getClass("NSView")))
		return !responds(item, "isEnabled") ||
		    ((signed char (*)(id, SEL))objc_msgSend)(item,
		        sel_registerName("isEnabled"));
	if (responds(item, "isEnabled") &&
	    !((signed char (*)(id, SEL))objc_msgSend)(item,
	        sel_registerName("isEnabled")))
		return 0;
	return !responds(item, "isAccessibilityEnabled") ||
	    ((signed char (*)(id, SEL))objc_msgSend)(item,
	        sel_registerName("isAccessibilityEnabled"));
}

static int
actionable_role(id role)
{
	static CFStringRef const roles[] = {
		CFSTR("AXButton"),
		CFSTR("AXCheckBox"),
		CFSTR("AXMenuButton"),
		CFSTR("AXPopUpButton"),
		CFSTR("AXRadioButton"),
		CFSTR("AXSwitch"),
		CFSTR("AXLink"),
		CFSTR("AXSlider"),
		CFSTR("AXIncrementor"),
	};
	size_t i;

	if (!role)
		return 0;
	for (i = 0; i < sizeof(roles) / sizeof(*roles); i++)
		if (((signed char (*)(id, SEL, id))objc_msgSend)(role,
		    sel_registerName("isEqualToString:"), (id)roles[i]))
			return 1;
	return 0;
}

static int
overrides_ax_action(Class class)
{
	static const char *const selectors[] = {
		"accessibilityPerformPress",
		"accessibilityPerformShowMenu",
		"accessibilityPerformIncrement",
		"accessibilityPerformDecrement",
		"accessibilityPerformConfirm",
	};
	Class base = objc_getClass("NSView");
	SEL sel;
	size_t i;

	for (i = 0; i < sizeof(selectors) / sizeof(*selectors); i++) {
		sel = sel_registerName(selectors[i]);
		if (class_getMethodImplementation(class, sel) !=
		    class_getMethodImplementation(base, sel))
			return 1;
	}
	return 0;
}

static int
actionable(id value)
{
	id role;
	Class class = object_getClass(value);

	if (responds(value, "action"))
		return object(value, "action") != nil;
	if (!responds(value, "accessibilityPerformPress") &&
	    !responds(value, "accessibilityPerformShowMenu") &&
	    !responds(value, "accessibilityPerformIncrement") &&
	    !responds(value, "accessibilityPerformConfirm"))
		return 0;
	if (responds(value, "accessibilityRole")) {
		role = object(value, "accessibilityRole");
		if (actionable_role(role))
			return 1;
	}
	return ((signed char (*)(id, SEL, Class))objc_msgSend)(value,
	    sel_registerName("isKindOfClass:"), objc_getClass("NSView")) &&
	    overrides_ax_action(class);
}

struct Walk {
	id seen[256], targets[256];
	unsigned visited, count;
};

static int
find(id value, unsigned depth, struct Walk *walk)
{
	CFArrayRef children;
	CFIndex i;
	unsigned j;

	if (!value || walk->visited == 256 || depth > 16)
		return 0;
	for (j = 0; j < walk->visited; j++)
		if (walk->seen[j] == value)
			return 0;
	walk->seen[walk->visited++] = value;
	if (actionable(value)) {
		walk->targets[walk->count++] = value;
		return 1;
	}
	if (!responds(value, "accessibilityChildren"))
		return 1;
	children = (CFArrayRef)object(value, "accessibilityChildren");
	for (i = 0; children && i < CFArrayGetCount(children); i++)
		if (!find((id)CFArrayGetValueAtIndex(children, i), depth + 1,
		    walk))
			return 0;
	return 1;
}

int
mak4_status_ax_targets(void *root, void *targets, unsigned capacity)
{
	struct Walk walk;

	walk.visited = walk.count = 0;
	if (!targets || !find(root, 0, &walk) || walk.count > capacity)
		return -1;
	memcpy(targets, walk.targets, walk.count * sizeof(*walk.targets));
	return (int)walk.count;
}

void *
mak4_status_ax_target(void *root)
{
	struct Walk walk;

	walk.visited = walk.count = 0;
	return find(root, 0, &walk) && walk.count == 1 ?
	    walk.targets[0] : nil;
}
