#include <CoreFoundation/CoreFoundation.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../objc.h"
#include "status-accessibility.h"
#include "status-navigation.h"

static id
at(id list, unsigned long index)
{
	return MSG1(id, list, "objectAtIndex:", unsigned long, index);
}

static id
identity(id list, unsigned long index)
{
	return MSG1(id, at(list, index), "objectForKey:", id, STR("id"));
}

int
mak4_status_navigate(id root, unsigned long type, unsigned keycode,
    unsigned long flags, long window, void (^set_event)(ARG(NSEvent)))
{
	const void *key = sel_registerName("mak4StatusFocusedControlIdentity");
	id metadata, list, focused, selected, enabled;
	unsigned long count, i, index;
	int back, found = 0;

	if (type != 10 || (keycode != 48 && keycode != 123 && keycode != 124 &&
	    keycode != 49 && keycode != 36))
		return 0;
	metadata = mak4_status_accessibility(root, 0);
	list = MSG1(id, metadata, "objectForKey:", id, STR("axControls"));
	count = MSG(unsigned long, list, "count");
	if (count <= 1)
		return 0;
	focused = objc_getAssociatedObject(root, key);
	index = 0;
	for (i = 0; i < count; i++)
		if (MSG1(BOOL, identity(list, i), "isEqual:", id, focused)) {
			index = i;
			found = 1;
			break;
		}
	if (keycode == 49 || keycode == 36)
		return found && mak4_status_accessibility_control_context(root,
		    focused, window, set_event);
	back = keycode == 123 || (keycode == 48 && (flags & (1UL << 17)));
	index = found ? (index + (back ? count - 1 : 1)) % count :
	    back ? count - 1 : 0;
	for (i = 0; i < count; i++) {
		enabled = MSG1(id, at(list, index), "objectForKey:", id,
		    STR("enabled"));
		if (MSG(BOOL, enabled, "boolValue")) {
			selected = identity(list, index);
			objc_setAssociatedObject(root, key, selected,
			    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
			return 1;
		}
		index = (index + (back ? count - 1 : 1)) % count;
	}
	objc_setAssociatedObject(root, key, 0,
	    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	return 0;
}
