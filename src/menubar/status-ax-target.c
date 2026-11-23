#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <string.h>

#include "../objc.h"
#include "mb-objc.h"
#include "status-ax-target.h"

int
mak4_status_ax_enabled(void *value)
{
	id item = value;

	if (!item)
		return 0;
	if (mak4_kind(item, "NSView"))
		return !mb_responds(item, "isEnabled") || MSG(BOOL, item, "isEnabled");
	if (mb_responds(item, "isEnabled") && !MSG(BOOL, item, "isEnabled"))
		return 0;
	return !mb_responds(item, "isAccessibilityEnabled") ||
	    MSG(BOOL, item, "isAccessibilityEnabled");
}

static int
actionable_role(id role)
{
	static CFStringRef const roles[] = {
		CFSTR("AXButton"), CFSTR("AXCheckBox"), CFSTR("AXMenuButton"),
		CFSTR("AXPopUpButton"), CFSTR("AXRadioButton"), CFSTR("AXSwitch"),
		CFSTR("AXLink"), CFSTR("AXSlider"), CFSTR("AXIncrementor"),
	};
	size_t i;

	if (!role)
		return 0;
	for (i = 0; i < sizeof(roles) / sizeof(*roles); i++)
		if (MSG1(BOOL, role, "isEqualToString:", id, (id)roles[i]))
			return 1;
	return 0;
}

static int
overrides_ax_action(Class class)
{
	static const char *const selectors[] = {
		"accessibilityPerformPress", "accessibilityPerformShowMenu",
		"accessibilityPerformIncrement", "accessibilityPerformDecrement",
		"accessibilityPerformConfirm",
	};
	Class base = objc_getClass("NSView");
	SEL sel;
	size_t i;

	for (i = 0; i < sizeof(selectors) / sizeof(*selectors); i++) {
		sel = sel_registerName(selectors[i]);
		if (class_getMethodImplementation(class, sel) != class_getMethodImplementation(base, sel))
			return 1;
	}
	return 0;
}

static int
actionable(id value)
{
	Class class = object_getClass(value);

	if (mb_responds(value, "action"))
		return MSG(id, value, "action") != nil;
	if (!mb_responds(value, "accessibilityPerformPress") &&
	    !mb_responds(value, "accessibilityPerformShowMenu") &&
	    !mb_responds(value, "accessibilityPerformIncrement") &&
	    !mb_responds(value, "accessibilityPerformDecrement") &&
	    !mb_responds(value, "accessibilityPerformConfirm"))
		return 0;
	if (mb_responds(value, "accessibilityRole") && actionable_role(MSG(id, value, "accessibilityRole")))
		return 1;
	return mak4_kind(value, "NSView") && overrides_ax_action(class);
}

struct Walk { id seen[256], targets[256]; unsigned visited, count; };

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
	if (!mb_responds(value, "accessibilityChildren"))
		return 1;
	children = (CFArrayRef)MSG(id, value, "accessibilityChildren");
	for (i = 0; children && i < CFArrayGetCount(children); i++)
		if (!find((id)CFArrayGetValueAtIndex(children, i), depth + 1, walk))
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
	return find(root, 0, &walk) && walk.count == 1 ? walk.targets[0] : nil;
}
