#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../objc.h"
#include "status-ax.h"

#define TARGETS 256
#define BND(c) ((c) == ' ' || !(c))
#define FINR(r)                                              \
        (isfinite((r).origin.x) && isfinite((r).origin.y) && \
         isfinite((r).size.width) && isfinite((r).size.height))
#define PF(t, s) (mak4_responds(((t)), ((s))) && MB((t), (s)))
extern id NSApp, NSAccessibilityButtonRole;

struct ax_walk {
	id seen[TARGETS], targets[TARGETS];
	unsigned visited, count;
};
struct ev_r {
	void (^set_ev)(id);
	id prev;
};

static int
tu64(const char **p, uint64_t lim, uint64_t *o, int sp)
{
	const char *s = *p;
	char *e;
	unsigned long long v;
	if (sp && (*s++ != ' ' || !*s))
		return 0;
	if (*s < '0' || *s > '9')
		return 0;
	errno = 0;
	v = strtoull(s, &e, 10);
	return e == s || errno || v > lim || !BND(*e) ? 0 :
	                                                (*p = e, *o = v, 1);
}

static int
tdbl(const char **p, double *o)
{
	const char *s = *p;
	char *e;
	double v;
	if (*s++ != ' ' ||
	    !((*s >= '0' && *s <= '9') || *s == '-' || *s == '+' || *s == '.'))
		return 0;
	errno = 0;
	v = strtod(s, &e);
	return e == s || errno || !isfinite(v) || !BND(*e) ?
	               0 :
	               (*p = e, *o = v, 1);
}

int
mak4_status_input_parse(const char *tx, struct mak4_status_input *out)
{
	struct mak4_status_input in = { .clicks = 1 };
	const char *s = tx;
	uint64_t n;
	double x, y;
	size_t l;
	if (!tx || !out || !tu64(&s, INT64_MAX, &in.identity, 0) ||
	    !in.identity || !tu64(&s, ULONG_MAX, &n, 1) ||
	    (in.type = (unsigned long)n) > 27 ||
	    !((0x0e401ffeu >> in.type) & 1u) || !tdbl(&s, &x) ||
	    !tdbl(&s, &y) || !tdbl(&s, &in.time) || in.time < 0 ||
	    !tdbl(&s, &in.deltaY))
		return 0;
	in.point = CGPointMake(x, y);
	if (!*s) {
		*out = in;
		return 1;
	}
	if (!tdbl(&s, &in.deltaX) || !tu64(&s, LONG_MAX, &n, 1))
		return 0;
	in.clicks = (long)n;
	if (!tu64(&s, LONG_MAX, &n, 1))
		return 0;
	in.button = (long)n;
	if (!tu64(&s, ULONG_MAX, &n, 1))
		return 0;
	in.flags = (unsigned long)n;
	in.hasflags = 1;
	if (!tu64(&s, USHRT_MAX, &n, 1) || *s++ != ' ' || !*s || *s == ' ')
		return 0;
	in.keycode = (unsigned)n;
	in.charshex = s;
	if (strcmp(s, "-") && (!(l = strspn(s, "0123456789abcdefABCDEF")) ||
	                       l > 128 || l % 2 || s[l]))
		return 0;
	*out = in;
	return 1;
}

static id
control_label(id view, id label, id secondary)
{
	if (!mak4_length(label) && secondary && secondary != view)
		label = MID(secondary, "accessibilityLabel");
	if (!mak4_length(label) && mak4_kind(view, "NSButton"))
		label = MID(view, "title");
	if (!mak4_length(label) && mak4_kind(view, "NSView"))
		label = MID(view, "toolTip");
	return mak4_length(label) ? label : nil;
}

static int
control_enabled(id it)
{
	if (!it)
		return 0;
	if (mak4_responds(it, "isEnabled") && !MB(it, "isEnabled"))
		return 0;
	return mak4_kind(it, "NSView") ||
	       !mak4_responds(it, "isAccessibilityEnabled") ||
	       MB(it, "isAccessibilityEnabled");
}

static int
is_control(id view)
{
	static CFStringRef const roles[] = {
		CFSTR("AXButton"),      CFSTR("AXCheckBox"),
		CFSTR("AXMenuButton"),  CFSTR("AXPopUpButton"),
		CFSTR("AXRadioButton"), CFSTR("AXSwitch"),
		CFSTR("AXLink"),        CFSTR("AXSlider"),
		CFSTR("AXIncrementor"),
	};
	static const char *const actions[] = {
		"accessibilityPerformPress",
		"accessibilityPerformShowMenu",
		"accessibilityPerformIncrement",
		"accessibilityPerformDecrement",
		"accessibilityPerformConfirm",
	};
	Class cls, base;
	size_t i, count = sizeof(actions) / sizeof(*actions);
	id role;

	if (mak4_responds(view, "action"))
		return MSG(SEL, view, "action") != NULL;
	for (i = 0; i < count; i++)
		if (mak4_responds(view, actions[i]))
			break;
	if (i == count)
		return 0;
	if (mak4_responds(view, "accessibilityRole") &&
	    (role = MID(view, "accessibilityRole")))
		for (i = 0; i < sizeof(roles) / sizeof(*roles); i++)
			if (MSG1(BOOL, role, "isEqualToString:", id,
			         (id)roles[i]))
				return 1;
	if (!mak4_kind(view, "NSView"))
		return 0;
	cls = object_getClass(view);
	base = objc_getClass("NSView");
	for (i = 0; i < count; i++) {
		SEL action = sel_registerName(actions[i]);

		if (class_getMethodImplementation(cls, action) !=
		    class_getMethodImplementation(base, action))
			return 1;
	}
	return 0;
}

static int
collect_targets(id view, unsigned depth, struct ax_walk *walk)
{
	CFArrayRef children;
	CFIndex i;

	if (!view || walk->visited == TARGETS || depth > 16)
		return 0;
	for (i = 0; i < walk->visited; i++)
		if (walk->seen[i] == view)
			return 0;
	walk->seen[walk->visited++] = view;
	if (is_control(view)) {
		walk->targets[walk->count++] = view;
		return 1;
	}
	if (!mak4_responds(view, "accessibilityChildren"))
		return 1;
	children = (CFArrayRef)MID(view, "accessibilityChildren");
	for (i = 0; children && i < CFArrayGetCount(children); i++) {
		id child = (id)CFArrayGetValueAtIndex(children, i);

		if (!collect_targets(child, depth + 1, walk))
			return 0;
	}
	return 1;
}

static id
control_state(id view)
{
	const void *key = sel_registerName("mak4StatusAccessibilityControls");
	id state = mak4_assoc(view, key);

	if (!state) {
		state = mak4_dict();
		mak4_put(state, "targets", mak4_weakmap());
		mak4_put(state, "next", mak4_u64(1));
		mak4_setassoc(view, key, state);
	}
	return state;
}

static void
remove_missing_targets(id map, const struct ax_walk *walk)
{
	id keys = MID(MID(map, "keyEnumerator"), "allObjects");
	unsigned long i, count = mak4_count(keys);
	unsigned j;

	for (i = 0; i < count; i++) {
		id target = mak4_at(keys, i);

		for (j = 0; j < walk->count; j++)
			if (walk->targets[j] == target)
				break;
		if (j == walk->count)
			mak4_del(map, target);
	}
}

static id
control_identity(id state, id map, id target)
{
	id identity = MSG1(id, map, "objectForKey:", id, target);
	uint64_t next;

	if (identity)
		return identity;
	next = mak4_u64v(mak4_get(state, "next"));
	if (next == UINT64_MAX)
		return nil;
	identity = MID(mak4_u64(next), "stringValue");
	mak4_put(state, "next", mak4_u64(next + 1));
	mak4_set(map, target, identity);
	return identity;
}

struct ax_root {
	id view, label;
	int enabled;
};

static id
describe_controls(const struct ax_root *root, const struct ax_walk *walk,
                  id single_role)
{
	id view = root->view, state = control_state(view);
	id map = mak4_get(state, "targets"), result = mak4_arr();
	CGRect bounds = mak4_bounds(view), screen = CGRectZero;
	id dimensions[] = { mak4_number(bounds.size.width),
	                    mak4_number(bounds.size.height) };
	id size = MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
	               dimensions, unsigned long, 2);
	int have_screen = 0;
	unsigned i;

	remove_missing_targets(map, walk);
	for (i = 0; i < walk->count; i++) {
		id target = walk->targets[i];
		id identity = control_identity(state, map, target);
		id item, role, value, label, coords[4];
		CGRect frame;

		if (!identity)
			return MC("NSArray", "array");
		if (mak4_kind(target, "NSView")) {
			frame = MSG2(CGRect, target,
			             "convertRect:toView:", CGRect,
			             mak4_bounds(target), id, view);
			if (MB(view, "isFlipped"))
				frame.origin.y = bounds.size.height -
				                 CGRectGetMaxY(frame);
		} else {
			if (!have_screen) {
				CGRect rect =
					MSG2(CGRect, view,
					     "convertRect:toView:", CGRect,
					     bounds, id, nil);

				screen = MSG1(CGRect, MID(view, "window"),
				              "convertRectToScreen:", CGRect,
				              rect);
				have_screen = 1;
			}
			frame = MRECT(target, "accessibilityFrame");
			frame.origin.x -= CGRectGetMinX(screen);
			frame.origin.y -= CGRectGetMinY(screen);
		}
		if (!FINR(frame))
			continue;
		role = walk->count == 1 ? single_role :
		                          MID(target, "accessibilityRole");
		value = mak4_responds(target, "accessibilityValue") ?
		                MID(target, "accessibilityValue") :
		                nil;
		if (!mak4_kind(value, "NSString") &&
		    !mak4_kind(value, "NSNumber"))
			value = MC("NSNull", "null");
		label = target == view ? root->label :
		                         MID(target, "accessibilityLabel");
		label = control_label(target, label, nil);
		if (!label)
			label = root->label ? root->label : STR("");
		item = mak4_dict();
		mak4_put(item, "id", identity);
		mak4_put(item, "label", label);
		mak4_put(item, "role",
		         (mak4_kind(role, "NSString") ?
		                  role :
		                  NSAccessibilityButtonRole));
		mak4_put(item, "value", value);
		mak4_put(item, "enabled",
		         mak4_boolean(
				 root->enabled &&
				 (target == view || control_enabled(target))));
		coords[0] = mak4_number(CGRectGetMinX(frame));
		coords[1] = mak4_number(CGRectGetMinY(frame));
		coords[2] = mak4_number(frame.size.width);
		coords[3] = mak4_number(frame.size.height);
		mak4_put(item, "frame",
		         MSG2(id, CLS("NSArray"), "arrayWithObjects:count:",
		              id *, coords, unsigned long, 4));
		mak4_put(item, "size", size);
		mak4_add(result, item);
	}
	return result;
}

static id
describe_view(id view, int menu)
{
	struct ax_walk walk = { 0 };
	struct ax_root root;
	id target, role, controls, label, result;
	int enabled;

	if (!collect_targets(view, 0, &walk))
		walk.count = 0;
	target = walk.count == 1 ? walk.targets[0] : nil;
	role = target && !menu ? MID(target, "accessibilityRole") : nil;
	root.view = view;
	root.label = MID(view, "accessibilityLabel");
	root.enabled = control_enabled(view);
	if (!menu && (walk.count > 1 || mak4_eqs(role, "AXSlider") ||
	              mak4_eqs(role, "AXIncrementor")))
		controls = describe_controls(&root, &walk, role);
	else
		controls = MC("NSArray", "array");
	enabled = root.enabled &&
	          (menu || mak4_count(controls) ||
	           (target && (target == view || control_enabled(target))));
	label = control_label(view, root.label, target);
	if (!label)
		label = MID(MC("NSProcessInfo", "processInfo"), "processName");
	result = mak4_dict();
	mak4_put(result, "axLabel", (label ? label : STR("")));
	mak4_put(result, "axControls", controls);
	mak4_put(result, "axEnabled", mak4_boolean(enabled));
	return result;
}

id
mak4_status_accessibility(id view, int menu)
{
	__block id result = nil;

	if (mak4_try_block(
		    ^{
		      result = describe_view(view, menu);
		    },
		    NULL)) {
		result = mak4_dict();
		mak4_put(result, "axLabel", STR(""));
		mak4_put(result, "axEnabled", mak4_boolean(0));
	}
	return result;
}

static int
press_target(id t)
{
	SEL a;
	id c;
	if (!control_enabled(t))
		return 0;
	if (mak4_kind(t, "NSButton"))
		return (a = MSG(SEL, t, "action")) &&
		       MSG2(BOOL, t, "sendAction:to:", SEL, a, id,
		            MID(t, "target"));
	if (mak4_kind(t, "NSActionCell") && (c = MID(t, "controlView")) &&
	    (a = MSG(SEL, t, "action")))
		return MSG2(BOOL, c, "sendAction:to:", SEL, a, id,
		            MID(t, "target"));
	return PF(t, "accessibilityPerformPress") ||
	       PF(t, "accessibilityPerformShowMenu");
}

static void
ev_done(struct ev_r *r)
{
	if (r->set_ev)
		r->set_ev(r->prev);
	mak4_rel(r->prev);
}

static int
with_mouse_event(id v, long win, void (^sev)(id), BOOL (^fn)(void))
{
	struct ev_r r __attribute__((cleanup(ev_done))) = { NULL, 0 };
	CGRect b;
	id ev, pv;
	if (!v || !sev)
		return 0;
	pv = MID(NSApp, "currentEvent");
	r.set_ev = sev, r.prev = pv ? (id)CFRetain(pv) : 0, b = mak4_bounds(v);
	ev = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	              long, id, long, long, float))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName(
			"mouseEventWithType:location:modifierFlags:timestamp:"
			"windowNumber:context:eventNumber:clickCount:"
			"pressure:"),
		1UL, CGPointMake(CGRectGetMidX(b), CGRectGetMidY(b)), 0UL,
		mak4_uptime(), win, 0, 0L, 1L, 1.0f);
	sev(ev);
	return fn();
}

static int
perform_action(id target, id action)
{
	if (!action)
		return press_target(target);
	if (!control_enabled(target))
		return 0;
	if (mak4_eqs(action, "increment"))
		return PF(target, "accessibilityPerformIncrement");
	if (mak4_eqs(action, "decrement"))
		return PF(target, "accessibilityPerformDecrement");
	return 0;
}

/* Resolve the identity against the live tree before dispatching an action. */
static id
find_control(id view, id identity)
{
	struct ax_walk walk = { 0 };
	id map;
	unsigned i;

	if (!mak4_length(identity) || !collect_targets(view, 0, &walk))
		return nil;
	map = mak4_get(control_state(view), "targets");
	for (i = 0; i < walk.count; i++) {
		id target = walk.targets[i];

		if (mak4_eq(MSG1(id, map, "objectForKey:", id, target),
		            identity))
			return target;
	}
	return nil;
}

static int
run_control(id view, id identity, id action, long window,
            void (^set_event)(id))
{
	__block int result = 0;

	if (mak4_try_block(
		    ^{
		      id target;

		      if (!control_enabled(view))
			      return;
		      target = find_control(view, identity);
		      if (target)
			      result = with_mouse_event(
				      view, window, set_event, ^BOOL {
					return perform_action(target, action);
				      });
		    },
		    NULL))
		return 0;
	return result;
}

static int
press_view(id view, int menu, BOOL (^present)(void))
{
	__block int result = 0;

	if (mak4_try_block(
		    ^{
		      struct ax_walk walk = { 0 };

		      if (!control_enabled(view))
			      return;
		      if (menu && present && present())
			      result = 1;
		      else if (collect_targets(view, 0, &walk) &&
		               walk.count == 1)
			      result = press_target(walk.targets[0]);
		    },
		    NULL))
		return 0;
	return result;
}

id
mak4_status_accessibility_request(const char *req)
{
	id ps;
	unsigned long n;
	if (!req)
		return 0;
	ps = MSG1(id, STR(req), "componentsSeparatedByString:", id, STR(" "));
	n = mak4_count(ps);
	if (!n || n > 3 || !mak4_length(mak4_at(ps, 0)) ||
	    (n >= 2 && !mak4_length(mak4_at(ps, 1))) ||
	    (n == 3 && !mak4_eqs(mak4_at(ps, 2), "increment") &&
	     !mak4_eqs(mak4_at(ps, 2), "decrement")))
		return 0;
	return ps;
}

int
mak4_status_accessibility_request_context(id view, int menu, id request,
                                          long window,
                                          void (^set_event)(ARG(NSEvent)),
                                          BOOL (^present)(void))
{
	unsigned long count = request ? mak4_count(request) : 0;

	if (count == 2 || count == 3)
		return !menu &&
		       run_control(view, mak4_at(request, 1),
		                   count == 3 ? mak4_at(request, 2) : nil,
		                   window, set_event);
	return with_mouse_event(view, window, set_event, ^BOOL {
	  return press_view(view, menu, present);
	});
}

int
mak4_status_navigate(id view, unsigned long type, unsigned key,
                     unsigned long flags, long window,
                     void (^set_event)(ARG(NSEvent)))
{
	enum {
		KEY_DOWN = 10,
		RETURN = 36,
		TAB = 48,
		SPACE = 49,
		LEFT = 123,
		RIGHT = 124,
		SHIFT = 1 << 17
	};
	const void *focus_key =
		sel_registerName("mak4StatusFocusedControlIdentity");
	id controls, focus;
	unsigned long count, index, step, i;
	int backwards;

	if (type != KEY_DOWN || (key != TAB && key != LEFT && key != RIGHT &&
	                         key != SPACE && key != RETURN))
		return 0;
	controls = mak4_get(mak4_status_accessibility(view, 0), "axControls");
	count = mak4_count(controls);
	if (count <= 1)
		return 0;
	focus = mak4_assoc(view, focus_key);
	for (index = 0; index < count; index++)
		if (mak4_eq(mak4_get(mak4_at(controls, index), "id"), focus))
			break;
	if (key == SPACE || key == RETURN)
		return index < count &&
		       run_control(view, focus, nil, window, set_event);

	backwards = key == LEFT || (key == TAB && (flags & SHIFT));
	step = backwards ? count - 1 : 1;
	if (index == count)
		index = backwards ? 0 : count - 1;
	for (i = 0; i < count; i++) {
		id control;

		index = (index + step) % count;
		control = mak4_at(controls, index);
		if (mak4_flag(mak4_get(control, "enabled"))) {
			mak4_setassoc(view, focus_key,
			              mak4_get(control, "id"));
			return 1;
		}
	}
	mak4_setassoc(view, focus_key, nil);
	return 0;
}
