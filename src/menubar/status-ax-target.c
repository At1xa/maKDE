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
actionable(id value)
{
	id role;
	Class class = object_getClass(value);
	SEL press = sel_registerName("accessibilityPerformPress");

	if (responds(value, "action"))
		return object(value, "action") != nil;
	if (!responds(value, "accessibilityPerformPress"))
		return 0;
	if (responds(value, "accessibilityRole")) {
		role = object(value, "accessibilityRole");
		if (((signed char (*)(id, SEL, id))objc_msgSend)(role,
		    sel_registerName("isEqualToString:"),
		    (id)CFSTR("AXButton")))
			return 1;
	}
	return ((signed char (*)(id, SEL, Class))objc_msgSend)(value,
	    sel_registerName("isKindOfClass:"), objc_getClass("NSView")) &&
	    class_getMethodImplementation(class, press) !=
	    class_getMethodImplementation(objc_getClass("NSView"), press);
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
