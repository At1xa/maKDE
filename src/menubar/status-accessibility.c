#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../objc.h"
#include "status-accessibility.h"
#include "status-ax-target.h"

/* NSEventTypeLeftMouseDown. */
#define LEFTDOWN 1
#define TARGETS 256

extern id NSApp, NSAccessibilityButtonRole;

static int press(id target);
static int event_context(id view, long window, void (^set_event)(id),
    BOOL (^perform)(void));

static int
kind(id object, const char *name)
{
	return object && MSG1(BOOL, object, "isKindOfClass:", id, CLS(name));
}

static unsigned long
length(id string)
{
	return string ? MSG(unsigned long, string, "length") : 0;
}

static id
number(double value)
{
	return MSG1(id, CLS("NSNumber"), "numberWithDouble:", double, value);
}

static id
flag(int value)
{
	return MSG1(id, CLS("NSNumber"), "numberWithBool:", BOOL, value != 0);
}

static void
put(id dictionary, const char *key, id value)
{
	MSG2(void, dictionary, "setObject:forKey:", id, value, id, STR(key));
}

static id
get(id dictionary, const char *key)
{
	return MSG1(id, dictionary, "objectForKey:", id, STR(key));
}

static id
array(id *objects, unsigned long n)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
	    objects, unsigned long, n);
}

static id
at(id values, unsigned long index)
{
	return MSG1(id, values, "objectAtIndex:", unsigned long, index);
}

static id
controls(id view)
{
	const void *key = sel_registerName("mak4StatusAccessibilityControls");
	id state = objc_getAssociatedObject(view, key);

	if (!state) {
		state = MSG(id, CLS("NSMutableDictionary"), "dictionary");
		put(state, "targets", MSG(id, CLS("NSMapTable"),
		    "weakToStrongObjectsMapTable"));
		put(state, "next", MSG1(id, CLS("NSNumber"),
		    "numberWithUnsignedLongLong:", unsigned long long, 1));
		objc_setAssociatedObject(view, key, state,
		    OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	}
	return state;
}

static id
label(id view, id target)
{
	id text = MSG(id, target, "accessibilityLabel");

	if (!length(text) && kind(target, "NSButton"))
		text = MSG(id, target, "title");
	if (!length(text) && kind(target, "NSView"))
		text = MSG(id, target, "toolTip");
	if (length(text))
		return text;
	text = MSG(id, view, "accessibilityLabel");
	return text ? text : STR("");
}

static int
finite(CGRect r)
{
	return isfinite(r.origin.x) && isfinite(r.origin.y) &&
	    isfinite(r.size.width) && isfinite(r.size.height);
}

static id
descriptor(id view, id target, id identity, CGRect frame, int enabled)
{
	id result = MSG(id, CLS("NSMutableDictionary"), "dictionary"), role,
	    value, values[4];
	CGSize size = MSG(CGRect, view, "bounds").size;

	role = MSG(id, target, "accessibilityRole");
	value = MSG1(BOOL, target, "respondsToSelector:", SEL,
	    sel_registerName("accessibilityValue")) ?
	    MSG(id, target, "accessibilityValue") : 0;
	if (!kind(value, "NSString") && !kind(value, "NSNumber"))
		value = MSG(id, CLS("NSNull"), "null");
	put(result, "id", identity);
	put(result, "label", label(view, target));
	put(result, "role", kind(role, "NSString") ? role :
	    NSAccessibilityButtonRole);
	put(result, "value", value);
	put(result, "enabled", flag(enabled && mak4_status_ax_enabled(target)));
	values[0] = number(CGRectGetMinX(frame));
	values[1] = number(CGRectGetMinY(frame));
	values[2] = number(frame.size.width);
	values[3] = number(frame.size.height);
	put(result, "frame", array(values, 4));
	values[0] = number(size.width);
	values[1] = number(size.height);
	put(result, "size", array(values, 2));
	return result;
}

static id
descriptors(id view, id *targets, int count)
{
	id state = controls(view), map = get(state, "targets"), result, old,
	    identity, keys, window;
	CGRect frame, root = CGRectZero, bounds = MSG(CGRect, view, "bounds");
	int measured = 0, enabled = mak4_status_ax_enabled(view), i, kept;
	unsigned long long next;
	unsigned long k, n;

	result = MSG(id, CLS("NSMutableArray"), "array");
	keys = MSG(id, MSG(id, map, "keyEnumerator"), "allObjects");
	n = MSG(unsigned long, keys, "count");
	for (k = 0; k < n; k++) {
		old = MSG1(id, keys, "objectAtIndex:", unsigned long, k);
		for (kept = 0, i = 0; !kept && i < count; i++)
			kept = targets[i] == old;
		if (!kept)
			MSG1(void, map, "removeObjectForKey:", id, old);
	}
	for (i = 0; i < count; i++) {
		identity = MSG1(id, map, "objectForKey:", id, targets[i]);
		if (!identity) {
			next = MSG(unsigned long long, get(state, "next"),
			    "unsignedLongLongValue");
			if (next == ULLONG_MAX)
				return MSG(id, CLS("NSArray"), "array");
			identity = MSG(id, MSG1(id, CLS("NSNumber"),
			    "numberWithUnsignedLongLong:", unsigned long long,
			    next), "stringValue");
			put(state, "next", MSG1(id, CLS("NSNumber"),
			    "numberWithUnsignedLongLong:", unsigned long long,
			    next + 1));
			MSG2(void, map, "setObject:forKey:", id, identity, id,
			    targets[i]);
		}
		if (kind(targets[i], "NSView")) {
			frame = MSG2(CGRect, targets[i], "convertRect:toView:",
			    CGRect, MSG(CGRect, targets[i], "bounds"), id, view);
			if (MSG(BOOL, view, "isFlipped"))
				frame.origin.y = bounds.size.height -
				    CGRectGetMaxY(frame);
		} else {
			if (!measured) {
				window = MSG(id, view, "window");
				root = MSG1(CGRect, window, "convertRectToScreen:",
				    CGRect, MSG2(CGRect, view,
				    "convertRect:toView:", CGRect, bounds, id, 0));
				measured = 1;
			}
			frame = MSG(CGRect, targets[i], "accessibilityFrame");
			frame.origin.x -= CGRectGetMinX(root);
			frame.origin.y -= CGRectGetMinY(root);
		}
		if (finite(frame))
			MSG1(void, result, "addObject:", id, descriptor(view,
			    targets[i], identity, frame, enabled));
	}
	return result;
}

struct Metadata {
	id view, result;
	int menu;
};

static void
metadata(void *context)
{
	struct Metadata *m = context;
	id targets[TARGETS], target, children, text, role;
	int count, enabled;

	count = mak4_status_ax_targets(m->view, targets, TARGETS);
	target = count == 1 ? targets[0] : 0;
	role = target ? MSG(id, target, "accessibilityRole") : 0;
	children = !m->menu && (count > 1 ||
	    MSG1(BOOL, role, "isEqual:", id, STR("AXSlider")) ||
	    MSG1(BOOL, role, "isEqual:", id, STR("AXIncrementor"))) ?
	    descriptors(m->view, targets, count) :
	    MSG(id, CLS("NSArray"), "array");
	text = MSG(id, m->view, "accessibilityLabel");
	if (!length(text) && target)
		text = MSG(id, target, "accessibilityLabel");
	if (!length(text) && kind(m->view, "NSButton"))
		text = MSG(id, m->view, "title");
	if (!length(text))
		text = MSG(id, m->view, "toolTip");
	if (!length(text))
		text = MSG(id, MSG(id, CLS("NSProcessInfo"), "processInfo"),
		    "processName");
	enabled = mak4_status_ax_enabled(m->view) && (m->menu ||
	    MSG(unsigned long, children, "count") ||
	    (target && mak4_status_ax_enabled(target)));
	m->result = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	put(m->result, "axLabel", text ? text : STR(""));
	put(m->result, "axControls", children);
	put(m->result, "axEnabled", flag(enabled));
}

id
mak4_status_accessibility(id view, int menu)
{
	struct Metadata m = {view, 0, menu};

	if (mak4_try(metadata, &m)) {
		m.result = MSG(id, CLS("NSMutableDictionary"), "dictionary");
		put(m.result, "axLabel", STR(""));
		put(m.result, "axEnabled", flag(0));
	}
	return m.result;
}

static int
adjust(id target, id action)
{
	SEL selector;
	int increment;

	increment = MSG1(BOOL, action, "isEqual:", id, STR("increment"));
	if (!increment && !MSG1(BOOL, action, "isEqual:", id, STR("decrement")))
		return 0;
	selector = sel_registerName(increment ? "accessibilityPerformIncrement" :
	    "accessibilityPerformDecrement");
	return mak4_status_ax_enabled(target) &&
	    MSG1(BOOL, target, "respondsToSelector:", SEL, selector) &&
	    ((BOOL (*)(id, SEL))objc_msgSend)(target, selector);
}

struct Control {
	id view, identity;
	id action;
	long window;
	void (^set_event)(id);
	int result;
};

static void
control(void *context)
{
	struct Control *c = context;
	id targets[TARGETS], map, target;
	int count, i;

	if (!length(c->identity) || !mak4_status_ax_enabled(c->view))
		return;
	count = mak4_status_ax_targets(c->view, targets, TARGETS);
	map = get(controls(c->view), "targets");
	for (i = 0; i < count; i++) {
		target = targets[i];
		if (MSG1(BOOL, MSG1(id, map, "objectForKey:", id, target),
		    "isEqual:", id, c->identity)) {
			c->result = event_context(c->view, c->window,
			    c->set_event, ^BOOL {
				return c->action ? adjust(target, c->action) :
				    press(target);
			    });
			return;
		}
	}
}

int
mak4_status_accessibility_control_context(id view, id identity, long window,
    void (^set_event)(ARG(NSEvent)))
{
	struct Control c = {view, identity, 0, window, set_event, 0};

	if (mak4_try(control, &c))
		return 0;
	return c.result;
}

struct Press {
	id view;
	int menu, result;
	BOOL (^present)(void);
};

static void
pressview(void *context)
{
	struct Press *p = context;

	if (mak4_status_ax_enabled(p->view))
		p->result = press(mak4_status_ax_target(p->view));
}

int
mak4_status_accessibility_press(id view)
{
	struct Press p = {view, 0, 0, 0};

	if (mak4_try(pressview, &p))
		return 0;
	return p.result;
}

static int
press(id target)
{
	static const char *const fallbacks[] = {
		"accessibilityPerformPress",
		"accessibilityPerformShowMenu",
		"accessibilityPerformConfirm",
		"accessibilityPerformIncrement",
	};
	SEL action;
	size_t i;

	if (!mak4_status_ax_enabled(target))
		return 0;
	/* AppKit refuses AX press on a windowless NSButton or its NSActionCell. */
	if (kind(target, "NSButton")) {
		action = MSG(SEL, target, "action");
		return action && MSG2(BOOL, target, "sendAction:to:", SEL, action,
		    id, MSG(id, target, "target"));
	}
	if (kind(target, "NSActionCell")) {
		id ctrl = MSG(id, target, "controlView");
		action = MSG(SEL, target, "action");
		if (ctrl && action)
			return MSG2(BOOL, ctrl, "sendAction:to:", SEL, action,
			    id, MSG(id, target, "target"));
	}
	for (i = 0; i < sizeof(fallbacks) / sizeof(*fallbacks); i++) {
		action = sel_registerName(fallbacks[i]);
		if (MSG1(BOOL, target, "respondsToSelector:", SEL, action) &&
		    ((BOOL (*)(id, SEL))objc_msgSend)(target, action))
			return 1;
	}
	return 0;
}

static void
activate(void *context)
{
	struct Press *p = context;

	if (mak4_status_ax_enabled(p->view))
		p->result = (p->menu && p->present && p->present()) ||
		    mak4_status_accessibility_press(p->view);
}

int
mak4_status_accessibility_activate(id view, int menu, BOOL (^present)(void))
{
	struct Press p = {view, menu, 0, present};

	if (mak4_try(activate, &p))
		return 0;
	return p.result;
}

struct Restore {
	void (^set_event)(id);
	id previous;
};

/* Runs while an exception unwinds too (-fexceptions), as @finally did. */
static void
restore(struct Restore *r)
{
	r->set_event(r->previous);
	if (r->previous)
		CFRelease(r->previous);
}

static int
event_context(id view, long window, void (^set_event)(id),
    BOOL (^perform)(void))
{
	struct Restore r __attribute__((cleanup(restore)));
	CGRect bounds;
	id event, previous;

	if (!view || !set_event) {
		r = (struct Restore){^(id e) { (void)e; }, 0};
		return 0;
	}
	previous = MSG(id, NSApp, "currentEvent");
	r = (struct Restore){set_event, previous ? (id)CFRetain(previous) : 0};
	bounds = MSG(CGRect, view, "bounds");
	event = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	    long, id, long, long, float))objc_msgSend)(CLS("NSEvent"),
	    sel_registerName("mouseEventWithType:location:modifierFlags:"
	    "timestamp:windowNumber:context:eventNumber:clickCount:pressure:"),
	    LEFTDOWN, CGPointMake(CGRectGetMidX(bounds), CGRectGetMidY(bounds)),
	    0, MSG(double, MSG(id, CLS("NSProcessInfo"), "processInfo"),
	    "systemUptime"), window, 0, 0, 1, 1);
	set_event(event);
	return perform();
}

int
mak4_status_accessibility_activate_context(id view, int menu, long window,
    void (^set_event)(ARG(NSEvent)), BOOL (^present)(void))
{
	return event_context(view, window, set_event, ^BOOL {
		return mak4_status_accessibility_activate(view, menu, present);
	});
}

id
mak4_status_accessibility_request(const char *request)
{
	id parts;
	unsigned long n;

	if (!request)
		return 0;
	parts = MSG1(id, STR(request), "componentsSeparatedByString:", id,
	    STR(" "));
	n = MSG(unsigned long, parts, "count");
	if (!n || n > 3 || !length(MSG1(id, parts, "objectAtIndex:",
	    unsigned long, 0)) || (n >= 2 && !length(MSG1(id, parts,
	    "objectAtIndex:", unsigned long, 1))))
		return 0;
	if (n == 3 && !MSG1(BOOL, at(parts, 2), "isEqual:", id,
	    STR("increment")) && !MSG1(BOOL, at(parts, 2), "isEqual:", id,
	    STR("decrement")))
		return 0;
	return parts;
}

int
mak4_status_accessibility_request_context(id view, int menu, id request,
    long window, void (^set_event)(ARG(NSEvent)), BOOL (^present)(void))
{
	if (request && MSG(unsigned long, request, "count") == 3) {
		struct Control c = {view,
		    MSG1(id, request, "objectAtIndex:", unsigned long, 1),
		    MSG1(id, request, "objectAtIndex:", unsigned long, 2),
		    window, set_event, 0};

		return !menu && !mak4_try(control, &c) && c.result;
	}
	if (request && MSG(unsigned long, request, "count") == 2)
		return !menu && mak4_status_accessibility_control_context(view,
		    MSG1(id, request, "objectAtIndex:", unsigned long, 1),
		    window, set_event);
	return mak4_status_accessibility_activate_context(view, menu, window,
	    set_event, present);
}
