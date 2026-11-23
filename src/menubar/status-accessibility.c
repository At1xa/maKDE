#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>

#include "../objc.h"
#include "mb-objc.h"
#include "status-accessibility.h"
#include "status-ax-target.h"

#define LEFTDOWN 1
#define TARGETS 256

extern id NSApp, NSAccessibilityButtonRole;

static int press(id target);
static int event_context(id view, long window, void (^set_event)(id), BOOL (^perform)(void));
static id array(id *objects, unsigned long n) { return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, objects, unsigned long, n); }

static id controls(id view) {
	const void *key = sel_registerName("mak4StatusAccessibilityControls");
	id state = mb_assoc(view, key);
	if (!state) {
		state = mb_dict();
		mak4_put(state, "targets", mb_weakmap());
		mak4_put(state, "next", mb_u64(1));
		mb_setassoc(view, key, state);
	}
	return state;
}

static id label(id view, id target) {
	id text = MSG(id, target, "accessibilityLabel");
	if (!mak4_length(text) && mak4_kind(target, "NSButton")) text = MSG(id, target, "title");
	if (!mak4_length(text) && mak4_kind(target, "NSView")) text = MSG(id, target, "toolTip");
	if (mak4_length(text)) return text;
	text = MSG(id, view, "accessibilityLabel");
	return text ? text : STR("");
}

static int finite(CGRect r) {
	return isfinite(r.origin.x) && isfinite(r.origin.y) && isfinite(r.size.width) && isfinite(r.size.height);
}

static id
descriptor(id view, id target, id identity, CGRect frame, int enabled)
{
	id result = mb_dict(), role = MSG(id, target, "accessibilityRole"), values[4];
	id value = mb_responds(target, "accessibilityValue") ? MSG(id, target, "accessibilityValue") : 0;
	CGSize size = MSG(CGRect, view, "bounds").size;

	if (!mak4_kind(value, "NSString") && !mak4_kind(value, "NSNumber"))
		value = MSG(id, CLS("NSNull"), "null");
	mak4_put(result, "id", identity);
	mak4_put(result, "label", label(view, target));
	mak4_put(result, "role", mak4_kind(role, "NSString") ? role : NSAccessibilityButtonRole);
	mak4_put(result, "value", value);
	mak4_put(result, "enabled", mak4_boolean(enabled && mak4_status_ax_enabled(target)));
	values[0] = mak4_number(CGRectGetMinX(frame));
	values[1] = mak4_number(CGRectGetMinY(frame));
	values[2] = mak4_number(frame.size.width);
	values[3] = mak4_number(frame.size.height);
	mak4_put(result, "frame", array(values, 4));
	values[0] = mak4_number(size.width);
	values[1] = mak4_number(size.height);
	mak4_put(result, "size", array(values, 2));
	return result;
}

static id
descriptors(id view, id *targets, int count)
{
	id state = controls(view), map = mak4_get(state, "targets"), result = mb_arr();
	id old, identity, keys = MSG(id, MSG(id, map, "keyEnumerator"), "allObjects");
	CGRect frame, root = CGRectZero, bounds = MSG(CGRect, view, "bounds");
	int measured = 0, enabled = mak4_status_ax_enabled(view), i, kept;
	unsigned long long next;
	unsigned long k, n = mak4_count(keys);

	for (k = 0; k < n; k++) {
		old = mak4_at(keys, k);
		for (kept = 0, i = 0; !kept && i < count; i++)
			kept = targets[i] == old;
		if (!kept)
			MSG1(void, map, "removeObjectForKey:", id, old);
	}
	for (i = 0; i < count; i++) {
		if (!(identity = MSG1(id, map, "objectForKey:", id, targets[i]))) {
			next = MSG(unsigned long long, mak4_get(state, "next"), "unsignedLongLongValue");
			if (next == ULLONG_MAX)
				return MSG(id, CLS("NSArray"), "array");
			identity = MSG(id, mb_u64(next), "stringValue");
			mak4_put(state, "next", mb_u64(next + 1));
			MSG2(void, map, "setObject:forKey:", id, identity, id, targets[i]);
		}
		if (mak4_kind(targets[i], "NSView")) {
			frame = MSG2(CGRect, targets[i], "convertRect:toView:", CGRect,
			    MSG(CGRect, targets[i], "bounds"), id, view);
			if (MSG(BOOL, view, "isFlipped"))
				frame.origin.y = bounds.size.height - CGRectGetMaxY(frame);
		} else {
			if (!measured) {
				root = MSG1(CGRect, MSG(id, view, "window"), "convertRectToScreen:",
				    CGRect, MSG2(CGRect, view, "convertRect:toView:", CGRect, bounds, id, 0));
				measured = 1;
			}
			frame = MSG(CGRect, targets[i], "accessibilityFrame");
			frame.origin.x -= CGRectGetMinX(root);
			frame.origin.y -= CGRectGetMinY(root);
		}
		if (finite(frame))
			MSG1(void, result, "addObject:", id, descriptor(view, targets[i], identity, frame, enabled));
	}
	return result;
}

struct Metadata { id view, result; int menu; };

static void
metadata(void *context)
{
	struct Metadata *m = context;
	id targets[TARGETS], target, children, text, role;
	int count = mak4_status_ax_targets(m->view, targets, TARGETS), enabled;

	target = count == 1 ? targets[0] : 0;
	role = target ? MSG(id, target, "accessibilityRole") : 0;
	children = !m->menu && (count > 1 || MSG1(BOOL, role, "isEqual:", id, STR("AXSlider")) ||
	    MSG1(BOOL, role, "isEqual:", id, STR("AXIncrementor"))) ?
	    descriptors(m->view, targets, count) : MSG(id, CLS("NSArray"), "array");
	text = MSG(id, m->view, "accessibilityLabel");
	if (!mak4_length(text) && target) text = MSG(id, target, "accessibilityLabel");
	if (!mak4_length(text) && mak4_kind(m->view, "NSButton")) text = MSG(id, m->view, "title");
	if (!mak4_length(text)) text = MSG(id, m->view, "toolTip");
	if (!mak4_length(text)) text = MSG(id, MSG(id, CLS("NSProcessInfo"), "processInfo"), "processName");
	enabled = mak4_status_ax_enabled(m->view) && (m->menu || mak4_count(children) ||
	    (target && mak4_status_ax_enabled(target)));
	m->result = mb_dict();
	mak4_put(m->result, "axLabel", text ? text : STR(""));
	mak4_put(m->result, "axControls", children);
	mak4_put(m->result, "axEnabled", mak4_boolean(enabled));
}

id
mak4_status_accessibility(id view, int menu)
{
	struct Metadata m = {view, 0, menu};

	if (mak4_try(metadata, &m)) {
		m.result = mb_dict();
		mak4_put(m.result, "axLabel", STR(""));
		mak4_put(m.result, "axEnabled", mak4_boolean(0));
	}
	return m.result;
}

static BOOL perform(id target, const char *name) {
	return mb_responds(target, name) && ((BOOL (*)(id, SEL))objc_msgSend)(target, sel_registerName(name));
}

static int adjust(id target, id action) {
	int inc = MSG1(BOOL, action, "isEqual:", id, STR("increment"));
	if (!inc && !MSG1(BOOL, action, "isEqual:", id, STR("decrement"))) return 0;
	return mak4_status_ax_enabled(target) &&
	    perform(target, inc ? "accessibilityPerformIncrement" : "accessibilityPerformDecrement");
}

struct Control {
	id view, identity, action;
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

	if (!mak4_length(c->identity) || !mak4_status_ax_enabled(c->view))
		return;
	count = mak4_status_ax_targets(c->view, targets, TARGETS);
	map = mak4_get(controls(c->view), "targets");
	for (i = 0; i < count; i++) {
		target = targets[i];
		if (MSG1(BOOL, MSG1(id, map, "objectForKey:", id, target), "isEqual:", id, c->identity)) {
			c->result = event_context(c->view, c->window, c->set_event, ^BOOL {
				return c->action ? adjust(target, c->action) : press(target);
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
	return !mak4_try(control, &c) && c.result;
}

struct Press { id view; int menu, result; BOOL (^present)(void); };

static void pressview(void *context) {
	struct Press *p = context;
	if (mak4_status_ax_enabled(p->view)) p->result = press(mak4_status_ax_target(p->view));
}
int mak4_status_accessibility_press(id view) {
	struct Press p = {view, 0, 0, 0};
	return !mak4_try(pressview, &p) && p.result;
}

static int press(id target) {
	SEL action;
	if (!mak4_status_ax_enabled(target)) return 0;
	if (mak4_kind(target, "NSButton")) {
		action = MSG(SEL, target, "action");
		return action && MSG2(BOOL, target, "sendAction:to:", SEL, action, id, MSG(id, target, "target"));
	}
	if (mak4_kind(target, "NSActionCell")) {
		id ctrl = MSG(id, target, "controlView");
		if (ctrl && (action = MSG(SEL, target, "action")))
			return MSG2(BOOL, ctrl, "sendAction:to:", SEL, action, id, MSG(id, target, "target"));
	}
	return perform(target, "accessibilityPerformPress") || perform(target, "accessibilityPerformShowMenu");
}

static void activate(void *context) {
	struct Press *p = context;
	if (mak4_status_ax_enabled(p->view))
		p->result = (p->menu && p->present && p->present()) || mak4_status_accessibility_press(p->view);
}
int mak4_status_accessibility_activate(id view, int menu, BOOL (^present)(void)) {
	struct Press p = {view, menu, 0, present};
	return !mak4_try(activate, &p) && p.result;
}

struct Restore { void (^set_event)(id); id previous; };
static void restore(struct Restore *r) { r->set_event(r->previous); if (r->previous) CFRelease(r->previous); }

static int
event_context(id view, long window, void (^set_event)(id), BOOL (^fn)(void))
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
	    sel_registerName("mouseEventWithType:location:modifierFlags:timestamp:"
	    "windowNumber:context:eventNumber:clickCount:pressure:"),
	    LEFTDOWN, CGPointMake(CGRectGetMidX(bounds), CGRectGetMidY(bounds)),
	    0, mak4_uptime(), window, 0, 0, 1, 1);
	set_event(event);
	return fn();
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
	parts = MSG1(id, STR(request), "componentsSeparatedByString:", id, STR(" "));
	n = mak4_count(parts);
	if (!n || n > 3 || !mak4_length(mak4_at(parts, 0)) ||
	    (n >= 2 && !mak4_length(mak4_at(parts, 1))))
		return 0;
	if (n == 3 && !MSG1(BOOL, mak4_at(parts, 2), "isEqual:", id, STR("increment")) &&
	    !MSG1(BOOL, mak4_at(parts, 2), "isEqual:", id, STR("decrement")))
		return 0;
	return parts;
}

int
mak4_status_accessibility_request_context(id view, int menu, id request,
    long window, void (^set_event)(ARG(NSEvent)), BOOL (^present)(void))
{
	if (request && mak4_count(request) == 3) {
		struct Control c = {view, mak4_at(request, 1), mak4_at(request, 2), window, set_event, 0};
		return !menu && !mak4_try(control, &c) && c.result;
	}
	if (request && mak4_count(request) == 2)
		return !menu && mak4_status_accessibility_control_context(view, mak4_at(request, 1),
		    window, set_event);
	return mak4_status_accessibility_activate_context(view, menu, window, set_event, present);
}
