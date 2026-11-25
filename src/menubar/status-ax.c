#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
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
#define PF(t, s) (mkd_responds((t), s) && MB((t), s))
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
mkd_status_input_parse(const char *tx, struct mkd_status_input *out)
{
	struct mkd_status_input in = { .clicks = 1 };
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
	if (!mkd_length(label) && secondary && secondary != view)
		label = MID(secondary, "accessibilityLabel");
	if (!mkd_length(label) && mkd_kind(view, "NSButton"))
		label = MID(view, "title");
	if (!mkd_length(label) && mkd_kind(view, "NSView"))
		label = MID(view, "toolTip");
	return mkd_length(label) ? label : nil;
}

static int
control_enabled(id it)
{
	if (!it)
		return 0;
	if (mkd_responds(it, "isEnabled") && !MB(it, "isEnabled"))
		return 0;
	return mkd_kind(it, "NSView") ||
	       !mkd_responds(it, "isAccessibilityEnabled") ||
	       MB(it, "isAccessibilityEnabled");
}

static struct {
	Class nsview;
	SEL actions[5];
	IMP base_imps[5];
} ax_ctrl_c;
static dispatch_once_t ax_ctrl_once;

static void
ax_ctrl_init(void *ctx)
{
	static const char *const names[5] = {
		"accessibilityPerformPress",
		"accessibilityPerformShowMenu",
		"accessibilityPerformIncrement",
		"accessibilityPerformDecrement",
		"accessibilityPerformConfirm",
	};
	size_t i;
	(void)ctx;
	ax_ctrl_c.nsview = objc_getClass("NSView");
	for (i = 0; i < 5; i++) {
		ax_ctrl_c.actions[i] = sel_registerName(names[i]);
		ax_ctrl_c.base_imps[i] =
			ax_ctrl_c.nsview ?
				class_getMethodImplementation(
					ax_ctrl_c.nsview,
					ax_ctrl_c.actions[i]) :
				NULL;
	}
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
	Class cls;
	size_t i;
	id role;

	if (mkd_responds(view, "action")) {
		if (MSG(SEL, view, "action") != NULL)
			return 1;
		if (mkd_responds(view, "gestureRecognizers")) {
			id grs = MID(view, "gestureRecognizers");
			unsigned long gi, gn = mkd_count(grs);

			for (gi = 0; gi < gn; gi++)
				if (MB(mkd_at(grs, gi), "isEnabled"))
					return 1;
		}
		return 0;
	}
	dispatch_once_f(&ax_ctrl_once, NULL, ax_ctrl_init);
	for (i = 0; i < 5; i++)
		if (mkd_responds_sel(view, ax_ctrl_c.actions[i]))
			break;
	if (i == 5)
		return 0;
	if (mkd_responds(view, "accessibilityRole") &&
	    (role = MID(view, "accessibilityRole")))
		for (i = 0; i < sizeof(roles) / sizeof(*roles); i++)
			if (MSG1(BOOL, role, "isEqualToString:", id,
			         (id)roles[i]))
				return 1;
	if (!ax_ctrl_c.nsview ||
	    !MSG1(BOOL, view, "isKindOfClass:", Class, ax_ctrl_c.nsview))
		return 0;
	cls = object_getClass(view);
	for (i = 0; i < 5; i++)
		if (class_getMethodImplementation(cls, ax_ctrl_c.actions[i]) !=
		    ax_ctrl_c.base_imps[i])
			return 1;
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
	if (!mkd_responds(view, "accessibilityChildren"))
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
	const void *key = MKD_SEL("mkdStatusAccessibilityControls");
	id state = mkd_assoc(view, key);

	if (!state) {
		state = mkd_dict();
		mkd_put(state, "targets", mkd_weakmap());
		mkd_put(state, "next", mkd_u64(1));
		mkd_setassoc(view, key, state);
	}
	return state;
}

static void
remove_missing_targets(id map, const struct ax_walk *walk)
{
	id keys = mkd_map_keys(map);
	unsigned long i, count = mkd_count(keys);
	unsigned j;

	for (i = 0; i < count; i++) {
		id target = mkd_at(keys, i);

		for (j = 0; j < walk->count; j++)
			if (walk->targets[j] == target)
				break;
		if (j == walk->count)
			mkd_del(map, target);
	}
}

static id
control_identity(id state, id map, id target)
{
	id identity = MSG1(id, map, "objectForKey:", id, target);
	uint64_t next;

	if (identity)
		return identity;
	next = mkd_u64v(mkd_get(state, "next"));
	if (next == UINT64_MAX)
		return nil;
	identity = MID(mkd_u64(next), "stringValue");
	mkd_put(state, "next", mkd_u64(next + 1));
	mkd_set(map, target, identity);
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
	id map = mkd_get(state, "targets"), result = mkd_arr();
	CGRect bounds = mkd_bounds(view), screen = CGRectZero;
	id dimensions[] = { mkd_number(bounds.size.width),
	                    mkd_number(bounds.size.height) };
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
		if (mkd_kind(target, "NSView")) {
			frame = MSG2(CGRect, target,
			             "convertRect:toView:", CGRect,
			             mkd_bounds(target), id, view);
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
		value = mkd_responds(target, "accessibilityValue") ?
		                MID(target, "accessibilityValue") :
		                nil;
		if (!mkd_kind(value, "NSString") &&
		    !mkd_kind(value, "NSNumber"))
			value = MC("NSNull", "null");
		label = target == view ? root->label :
		                         MID(target, "accessibilityLabel");
		label = control_label(target, label, nil);
		if (!label)
			label = root->label ? root->label : STR("");
		item = mkd_dict();
		mkd_put(item, "id", identity);
		mkd_put(item, "label", label);
		mkd_put(item, "role",
		         (mkd_kind(role, "NSString") ?
		                  role :
		                  NSAccessibilityButtonRole));
		mkd_put(item, "value", value);
		mkd_put(item, "enabled",
		         mkd_boolean(
				 root->enabled &&
				 (target == view || control_enabled(target))));
		coords[0] = mkd_number(CGRectGetMinX(frame));
		coords[1] = mkd_number(CGRectGetMinY(frame));
		coords[2] = mkd_number(frame.size.width);
		coords[3] = mkd_number(frame.size.height);
		mkd_put(item, "frame",
		         MSG2(id, CLS("NSArray"), "arrayWithObjects:count:",
		              id *, coords, unsigned long, 4));
		mkd_put(item, "size", size);
		mkd_add(result, item);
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
	if (!menu && (walk.count > 1 || mkd_eqs(role, "AXSlider") ||
	              mkd_eqs(role, "AXIncrementor")))
		controls = describe_controls(&root, &walk, role);
	else
		controls = MC("NSArray", "array");
	enabled = root.enabled &&
	          (menu || mkd_count(controls) ||
	           (target && (target == view || control_enabled(target))));
	label = control_label(view, root.label, target);
	if (!label)
		label = MID(MC("NSProcessInfo", "processInfo"), "processName");
	result = mkd_dict();
	mkd_put(result, "axLabel", (label ? label : STR("")));
	mkd_put(result, "axControls", controls);
	mkd_put(result, "axEnabled", mkd_boolean(enabled));
	return result;
}

id
mkd_status_accessibility(id view, int menu)
{
	__block id result = nil;

	if (mkd_try_block(
		    ^{
		      result = describe_view(view, menu);
		    },
		    NULL)) {
		result = mkd_dict();
		mkd_put(result, "axLabel", STR(""));
		mkd_put(result, "axEnabled", mkd_boolean(0));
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
	if (mkd_kind(t, "NSButton"))
		return (a = MSG(SEL, t, "action")) &&
		       MSG2(BOOL, t, "sendAction:to:", SEL, a, id,
		            MID(t, "target"));
	if (mkd_kind(t, "NSActionCell") && (c = MID(t, "controlView")) &&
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
	mkd_rel(r->prev);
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
	r.set_ev = sev, r.prev = pv ? (id)CFRetain(pv) : 0, b = mkd_bounds(v);
	ev = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	              long, id, long, long, float))objc_msgSend)(
		CLS("NSEvent"),
		MKD_SEL("mouseEventWithType:location:modifierFlags:timestamp:"
		        "windowNumber:context:eventNumber:clickCount:"
		        "pressure:"),
		1UL, CGPointMake(CGRectGetMidX(b), CGRectGetMidY(b)), 0UL,
		mkd_uptime(), win, 0, 0L, 1L, 1.0f);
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
	if (mkd_eqs(action, "increment"))
		return PF(target, "accessibilityPerformIncrement");
	if (mkd_eqs(action, "decrement"))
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

	if (!mkd_length(identity) || !collect_targets(view, 0, &walk))
		return nil;
	map = mkd_get(control_state(view), "targets");
	for (i = 0; i < walk.count; i++) {
		id target = walk.targets[i];

		if (mkd_eq(MSG1(id, map, "objectForKey:", id, target),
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

	if (mkd_try_block(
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

	if (mkd_try_block(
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
mkd_status_accessibility_request(const char *req)
{
	id ps;
	unsigned long n;
	if (!req)
		return 0;
	ps = MSG1(id, STR(req), "componentsSeparatedByString:", id, STR(" "));
	n = mkd_count(ps);
	if (!n || n > 3 || !mkd_length(mkd_at(ps, 0)) ||
	    (n >= 2 && !mkd_length(mkd_at(ps, 1))) ||
	    (n == 3 && !mkd_eqs(mkd_at(ps, 2), "increment") &&
	     !mkd_eqs(mkd_at(ps, 2), "decrement")))
		return 0;
	return ps;
}

int
mkd_status_accessibility_request_context(id view, int menu, id request,
                                          long window,
                                          void (^set_event)(ARG(NSEvent)),
                                          BOOL (^present)(void))
{
	unsigned long count = request ? mkd_count(request) : 0;

	if (count == 2 || count == 3)
		return !menu &&
		       run_control(view, mkd_at(request, 1),
		                   count == 3 ? mkd_at(request, 2) : nil,
		                   window, set_event);
	return with_mouse_event(view, window, set_event, ^BOOL {
	  return press_view(view, menu, present);
	});
}

int
mkd_status_navigate(id view, unsigned long type, unsigned key,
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
		MKD_SEL("mkdStatusFocusedControlIdentity");
	id controls, focus;
	unsigned long count, index, step, i;
	int backwards;

	if (type != KEY_DOWN || (key != TAB && key != LEFT && key != RIGHT &&
	                         key != SPACE && key != RETURN))
		return 0;
	controls = mkd_get(mkd_status_accessibility(view, 0), "axControls");
	count = mkd_count(controls);
	if (count <= 1)
		return 0;
	focus = mkd_assoc(view, focus_key);
	for (index = 0; index < count; index++)
		if (mkd_eq(mkd_get(mkd_at(controls, index), "id"), focus))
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
		control = mkd_at(controls, index);
		if (mkd_flag(mkd_get(control, "enabled"))) {
			mkd_setassoc(view, focus_key,
			              mkd_get(control, "id"));
			return 1;
		}
	}
	mkd_setassoc(view, focus_key, nil);
	return 0;
}
