#define TEST_APPKIT
#include "helpers.h"
#include <Block.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../src/dock/frame.h"
#include "../src/image.h"
#include "../src/objc-class.h"
#include "../src/panel/badge-text.h"
#include "../src/panel/dock-items.h"
#include "../src/panel/icon-highlight.h"
#include "../src/panel/task-geometry.h"
/* task-badge.h and task-image.h require task-geometry.h. */
#include "../src/panel/task-applet.h"
#include "../src/panel/task-badge.h"
#include "../src/panel/task-image.h"
#include "check.h"

enum {
	DOCK_ACTION_OPEN = 0,
	DOCK_ACTION_REVEAL = 1,
	EV_LEFT_DOWN = 1,
	EV_LEFT_UP = 2,
	MOD_COMMAND = 1UL << 20,
	STYLE_BORDERLESS = 0,
	BACKING_BUFFERED = 2
};

extern id NSApp, NSGenericException;
extern id NSWorkspaceDidLaunchApplicationNotification;
extern id NSWorkspaceDidTerminateApplicationNotification;

struct fixture_data {
	id fixture;
	unsigned long last_action;
	id last_target;
};

static Class fixture_cls;
static ptrdiff_t fixture_off;

static struct fixture_data *
fixture_state(id self)
{
	return (struct fixture_data *)((char *)self + fixture_off);
}

static void
fixture_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, mak4_dock_items_class() };
	struct fixture_data *s = fixture_state(self);

	mak4_assign(&s->fixture, nil);
	mak4_assign(&s->last_target, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
fixture_snapshot(id self, SEL cmd)
{
	(void)cmd;
	return fixture_state(self)->fixture;
}

static void
fixture_perform(id self, SEL cmd, unsigned long action, id identity,
                void (^completion)(id))
{
	struct fixture_data *s = fixture_state(self);
	id copy = identity ? MSG(id, identity, "copy") : nil;

	(void)cmd;
	s->last_action = action;
	mak4_assign(&s->last_target, copy);
	if (copy)
		CFRelease(copy);
	if (completion)
		completion(nil);
}

static Class
ensure_fixture_class(void)
{
	Class base, type;

	if (fixture_cls)
		return fixture_cls;
	base = mak4_dock_items_class();
	type = mak4_class_allocate(base, "AppletFixtureModel_", &fixture_cls);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct fixture_data),
	                     "{AppletFixtureModel=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)fixture_dealloc, NULL) ||
	    !mak4_class_method(type, "snapshot", (IMP)fixture_snapshot,
	                       "@@:") ||
	    !mak4_class_method(type, "performAction:item:completion:",
	                       (IMP)fixture_perform, "v@:Q@@?")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	fixture_off = ivar_getOffset(class_getInstanceVariable(type, "data"));
	fixture_cls = type;
	return type;
}

static id
make_item(const char *ident, int run, int act)
{
	id d = MSG(id, CLS("NSMutableDictionary"), "dictionary");
	id s = STR(ident);

	mak4_put(d, "id", s);
	mak4_put(d, "url", s);
	mak4_put(d, "label", s);
	mak4_put(d, "role", STR("application"));
	mak4_put(d, "running", mak4_boolean(run));
	mak4_put(d, "active", mak4_boolean(act));
	return d;
}

static id
arr1(id a)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, &a,
	            unsigned long, 1);
}

static id
arr2(id a, id b)
{
	id vals[2];

	vals[0] = a;
	vals[1] = b;
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, vals,
	            unsigned long, 2);
}

static void
mouse_click(id button, unsigned long flags)
{
	CGRect bounds = MSG(CGRect, button, "bounds");
	CGPoint pt =
		MSG2(CGPoint, button, "convertPoint:toView:", CGPoint,
		     CGPointMake(CGRectGetMidX(bounds), CGRectGetMidY(bounds)),
		     id, nil);
	double now = mak4_uptime();
	long wnum = MSG(long, MSG(id, button, "window"), "windowNumber");
	id down, up;

	down = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	                long, id, long, long, float))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName("mouseEventWithType:location:modifierFlags:"
		                 "timestamp:windowNumber:context:eventNumber:"
		                 "clickCount:"
		                 "pressure:"),
		EV_LEFT_DOWN, pt, flags, now, wnum, nil, 1, 1, 1.0f);
	up = ((id (*)(id, SEL, unsigned long, CGPoint, unsigned long, double,
	              long, id, long, long, float))objc_msgSend)(
		CLS("NSEvent"),
		sel_registerName("mouseEventWithType:location:modifierFlags:"
		                 "timestamp:windowNumber:context:eventNumber:"
		                 "clickCount:"
		                 "pressure:"),
		EV_LEFT_UP, pt, flags, now + 0.01, wnum, nil, 2, 1, 0.0f);
	MSG2(void, NSApp, "postEvent:atStart:", id, up, BOOL, YES);
	MSG1(void, button, "mouseDown:", id, down);
}

static void
pump(void)
{
	if (!test_drain_main_queue(2))
		mak4_raise(NSGenericException,
		           "Task fixture main queue did not drain");
}

static id
badge_label_text(id label)
{
	struct mak4_badge_text cache = { 0 };
	CFStringRef text = mak4_badge_text(&cache, (CFStringRef)label, NULL);
	id result =
		text ? MSG(id, MSG(id, (id)text, "copy"), "autorelease") : nil;

	mak4_badge_text_clear(&cache);
	return result;
}

static int
eq_str(id obj, const char *s)
{
	return obj && MSG1(BOOL, obj, "isEqual:", id, STR(s));
}

struct run_ctx {
	const char *dir;
	int status;
};

static void
run_body(void *ctx)
{
	struct run_ctx *rc = ctx;
	id directory = STR(rc->dir);
	struct mak4_task_art *theme, *shared_theme;
	const char *p1, *p2, *p3, *p4;
	int geometry = 1, visible = 1, retained = 1;
	int rounded_ok = 1, badges_ok = 1;
	unsigned states[4] = { MAK4_TASK_NORMAL, MAK4_TASK_FOCUS,
	                       MAK4_TASK_MINIMIZED, MAK4_TASK_ATTENTION };
	double hs[2] = { 24.0, 48.0 }, ss[2] = { 1.0, 2.0 };
	int top, width, scale, height, i;
	size_t si, hi, sci, ci, bi;
	CGImageRef img, a, b, cold, hot, frame, replaced;
	struct mak4_task_insets margins;
	struct mak4_task_icon icon, thin, badge_icon;
	struct mak4_task_rect badge_box;
	struct mak4_task_badge_geometry placed;
	static const int cases[][2] = { { 15, 15 }, { 18, 16 }, { 31, 22 },
	                                { 47, 32 }, { 63, 48 }, { 70, 70 } };
	static const char *const inputs[] = { "7", "10000", "-2",
	                                      "\xe2\x80\xa2" };
	static const char *const expects[] = { "7", "9,999+", "\xe2\x80\x94",
	                                       "\xe2\x80\xa2" };
	static const int heights[] = { 24, 32, 44, 48, 56, 64, 96, 128, 256 };
	struct mak4_badge_colors colors;
	id colors_path;
	uint8_t px[8] = { 128, 128, 128, 255, 64, 0, 0, 128 }, same[8];
	double d;
	Class fix_cls, ta_cls;
	id actions, view, first, second, window, btns, first_btn, second_btn;
	id finder, grouped, changed_group, other_space, menu, options;
	id (^context_fn)(void);
	long reveal;
	id opened = nil;
	id *opened_ptr = &opened;
	id shared, disp_a, disp_b, nc;

	test_app_init(0);
	theme = mak4_task_art_open(rc->dir);
	shared_theme = mak4_task_art_open(rc->dir);
	check_that(theme == shared_theme,
	           "Displays share one artwork entry for an asset directory");
	mak4_task_art_close(shared_theme);

	p1 = mak4_task_art_prefix(theme, 1, MAK4_TASK_FOCUS, 0);
	p2 = mak4_task_art_prefix(theme, 0, MAK4_TASK_FOCUS, 0);
	p3 = mak4_task_art_prefix(theme, 1, MAK4_TASK_FOCUS, 1);
	p4 = mak4_task_art_prefix(theme, 1, MAK4_TASK_LAUNCHER, 1);
	check_that(p1 && !strcmp(p1, "north-focus") && p2 &&
	                   !strcmp(p2, "focus"),
	           "Directional task frames use KDE's fallback order");
	check_that(p3 && !strcmp(p3, "north-hover") && p4 && !p4[0],
	           "Hover prefixes fall back to the theme's supplied artwork");
	check_that(mak4_task_art_image(theme, 1, MAK4_TASK_LAUNCHER, 0, 28, 24,
	                               2) == NULL,
	           "Idle launcher has no invented frame");

	for (top = 0; top < 2; top++)
		for (si = 0; si < 4; si++)
			for (hi = 0; hi < 2; hi++)
				for (sci = 0; sci < 2; sci++) {
					double h = hs[hi], sc = ss[sci];
					size_t pw = 0, ph = 0, pi;
					unsigned char *pixels;
					int alpha = 0;

					img = mak4_task_art_image(
						theme, top, states[si], 0,
						h + 4, h, sc);
					pixels = mak4_image_pixels(img, &pw,
					                           &ph);
					geometry &= (CGImageGetWidth(img) ==
					                     (size_t)((h + 4) *
					                              sc) &&
					             CGImageGetHeight(img) ==
					                     (size_t)(h * sc));
					for (pi = 3; pi < pw * ph * 4; pi += 4)
						alpha |= (pixels[pi] != 0);
					visible &= alpha;
					free(pixels);
					CGImageRelease(img);
				}
	check_that(geometry && visible,
	           "All task states render at 24/48 points and 1x/2x");

	a = mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 28, 24, 2);
	b = mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 28, 24, 2);
	check_that(a == b && mak4_task_art_cached(theme) <= 32,
	           "Repeated frame requests reuse a bounded immutable cache");
	CGImageRelease(a);
	CGImageRelease(b);

	mak4_task_art_clear(theme);
	cold = mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 28, 24, 2);
	hot = mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 29, 24, 2);
	for (width = 30; width < 62; width++) {
		CGImageRelease(mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS,
		                                   0, width, 24, 2));
		frame = mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 29,
		                            24, 2);
		retained &= (frame == hot);
		CGImageRelease(frame);
	}
	check_that(retained,
	           "Frequently used task frame survives cache pressure");
	replaced =
		mak4_task_art_image(theme, 1, MAK4_TASK_FOCUS, 0, 28, 24, 2);
	check_that(replaced != cold && mak4_task_art_cached(theme) == 32,
	           "Cache evicts an unused frame while retaining its 32-frame "
	           "bound");
	CGImageRelease(replaced);
	CGImageRelease(cold);
	CGImageRelease(hot);

	margins = mak4_task_art_margins(theme, 1);
	icon = mak4_task_icon(
		28, 24, 28,
		(struct mak4_task_insets){ margins.left, margins.top,
		                           margins.right, margins.bottom },
		1);
	check_that(fabs((icon.x + icon.size / 2) - 14) < 1e-9 &&
	                   icon.size > 0 && icon.y >= 0 &&
	                   icon.y + icon.size <= 24,
	           "KDE task margins keep icons centered inside the applet");
	for (ci = 0; ci < TEST_LEN(cases); ci++)
		rounded_ok &= (mak4_task_rounded_icon_size(cases[ci][0]) ==
		               cases[ci][1]);
	check_that(rounded_ok,
	           "Painted icon sizes follow Kirigami roundedIconSize");
	thin = mak4_task_icon(
		24, 22, 24, (struct mak4_task_insets){ 2, 3.01361, 2, 1 }, 2);
	check_that(thin.size == 16 && thin.x == 4 &&
	                   fabs(thin.y - (3.01361 +
	                                  (22 - 3.01361 - 1 - 16) / 2)) < 1e-9,
	           "Kirigami centres the rounded icon inside Task.qml's icon "
	           "box");
	check_that(
		mak4_task_icon(28, 24, 24,
		               (struct mak4_task_insets){ 4, 0, 4, 0 }, 2)
				.size == 16,
		"Task.qml standalone state subtracts horizontal frame margins "
		"before rounding");

	badge_box = mak4_task_icon_box(
		48, 48, 48, (struct mak4_task_insets){ 4, 4, 4, 4 });
	badge_icon = mak4_task_icon(
		48, 48, 48, (struct mak4_task_insets){ 4, 4, 4, 4 }, 1);
	placed = mak4_task_badge_geometry(
		badge_box, mak4_task_badge_height(badge_icon),
		mak4_task_badge_width(mak4_task_badge_height(badge_icon), 5));
	check_that(badge_icon.size == 32 &&
	                   mak4_task_badge_height(badge_icon) == 14 &&
	                   placed.badge.x + placed.badge.width ==
	                           badge_box.x + badge_box.width &&
	                   placed.badge.y == badge_box.y + 2 &&
	                   placed.mask.x == placed.badge.x - 2 &&
	                   placed.mask.y == badge_box.y &&
	                   placed.mask.width == placed.badge.width + 4 &&
	                   placed.mask.height == 18,
	           "Badge geometry follows TaskBadgeOverlay.qml "
	           "(right edge, offset, grown mask)");
	check_that(mak4_task_badge_width(14, 5) == 14 &&
	                   mak4_task_badge_width(14, 30) == 34 &&
	                   !mak4_task_badge_visible(
				   (struct mak4_task_rect){ 0, 0, 20, 15 }),
	           "Badge width follows Badge.qml implicitWidth; "
	           "tiny icon boxes show no badge");
	for (bi = 0; bi < TEST_LEN(inputs); bi++)
		badges_ok &=
			eq_str(badge_label_text(STR(inputs[bi])), expects[bi]);
	check_that(badges_ok && !badge_label_text(STR("")) &&
	                   !badge_label_text(nil),
	           "Badge text uses Badge.qml number rules and keeps macOS "
	           "text labels");

	colors_path = MSG1(
		id, MSG(id, directory, "stringByDeletingLastPathComponent"),
		"stringByAppendingPathComponent:", id, STR("tray/colors"));
	colors = mak4_badge_colors(
		MSG(const char *, colors_path, "fileSystemRepresentation"));
	check_that(colors.background[0] == 0 &&
	                   fabs(colors.highlight[2] - 233 / 255.0) < 1e-9 &&
	                   fabs(colors.text[0] - 230 / 255.0) < 1e-9,
	           "Badge colours come from the Plasma theme");

	memcpy(same, px, 8);
	mak4_icon_highlight(same, 2, 0);
	check_that(!memcmp(same, px, 8),
	           "Zero highlight amount is the shader identity");
	mak4_icon_highlight(px, 2, 0.7);
	d = 2 * fmax(0.25, 0.7 * 128 / 255.0) + 0.5;
	check_that(
		px[0] == (uint8_t)lround(pow(128 / 255.0, 1 / 1.9) * 255) &&
			px[3] == 255 && px[7] == 128 &&
			px[4] == (uint8_t)lround(pow(64 / 255.0, 1 / d) * 255),
		"Hover highlight matches Kirigami icon.frag per-pixel gamma");

	fix_cls = ensure_fixture_class();
	ta_cls = mak4_task_applet_class();
	actions = MSG(id, (id)fix_cls, "new");
	view = MSG2(id, MSG(id, (id)ta_cls, "alloc"),
	            "initWithAssets:model:", id, directory, id, actions);
	first = make_item("file:///Applications/First.app", 1, 1);
	second = make_item("file:///Applications/Second.app", 0, 0);
	MSG1(void, view, "setItems:", id, arr2(first, second));
	MSG1(void, view, "setFrame:", CGRect, CGRectMake(0, 0, 56, 24));
	window = MSG4(id, MSG(id, CLS("NSWindow"), "alloc"),
	              "initWithContentRect:styleMask:backing:defer:", CGRect,
	              MSG(CGRect, view, "frame"), unsigned long,
	              STYLE_BORDERLESS, unsigned long, BACKING_BUFFERED, BOOL,
	              YES);
	MSG1(void, window, "setReleasedWhenClosed:", BOOL, NO);
	MSG1(void, window, "setContentView:", id, view);
	MSG(void, view, "layoutSubtreeIfNeeded");
	btns = MSG(id, view, "taskButtons");
	check_that(mak4_count(btns) == 2 && !MSG(BOOL, window, "isVisible") &&
	                   !MSG(BOOL, window, "isKeyWindow"),
	           "Applet builds offscreen without taking focus");
	first_btn = mak4_at(btns, 0);
	second_btn = mak4_at(btns, 1);
	CFRetain(first_btn);

	finder = MSG(id, first, "mutableCopy");
	mak4_put(finder, "bundleIdentifier", STR("com.apple.finder"));
	MSG1(void, view, "setItems:", id, arr2(finder, second));
	CFRelease(finder);
	for (hi = 0; hi < TEST_LEN(heights); hi++) {
		for (scale = 1; scale <= 2; scale++) {
			CGRect finder_rect, app_rect, b0_frame, b1_frame;
			double slot;

			height = heights[hi];
			MSG1(void, view, "setRenderingScale:", CGFloat,
			     (CGFloat)scale);
			MSG1(void, view, "setFrame:", CGRect,
			     CGRectMake(0, 0, 600, height));
			MSG(void, view, "layoutSubtreeIfNeeded");
			btns = MSG(id, view, "taskButtons");
			finder_rect =
				MSG(CGRect,
				    MSG1(id, mak4_at(btns, 0),
				         "valueForKey:", id, STR("iconRect")),
				    "rectValue");
			app_rect =
				MSG(CGRect,
				    MSG1(id, mak4_at(btns, 1),
				         "valueForKey:", id, STR("iconRect")),
				    "rectValue");
			b0_frame = MSG(CGRect, mak4_at(btns, 0), "frame");
			b1_frame = MSG(CGRect, mak4_at(btns, 1), "frame");
			slot = b0_frame.size.width;
			check_that(
				CGSizeEqualToSize(finder_rect.size,
				                  app_rect.size) &&
					CGRectGetMinY(finder_rect) ==
						CGRectGetMinY(app_rect),
				"Finder and application icons share size and "
				"vertical geometry at every panel size and "
				"scale");
			check_that(slot >= mak4_task_launcher_width(
						   height,
						   MSG(CGFloat, view,
						       "launcherInset")) &&
			                   slot < b1_frame.size.width,
			           "The launcher slot is the Kickoff width, "
			           "not a task width");
			check_that(CGRectGetMinX(b1_frame) ==
			                   slot + MAK4_TASK_APPLET_SPACING,
			           "The launcher keeps its Kickoff slot width "
			           "before the first task");
			check_that(CGRectGetMinX(finder_rect) >= 0 &&
			                   CGRectGetMaxX(finder_rect) <= slot,
			           "The Finder icon stays inside its launcher "
			           "slot");
		}
	}

	MSG1(void, view, "setItems:", id, arr2(first, second));
	MSG1(void, view, "setFrame:", CGRect, CGRectMake(0, 0, 56, 24));
	MSG(void, view, "layoutSubtreeIfNeeded");
	grouped = MSG(id, second, "mutableCopy");
	mak4_put(grouped, "pids", arr2(mak4_integer(41), mak4_integer(42)));
	MSG1(void, view, "setActivePID:", id, mak4_integer(42));
	MSG1(void, view, "setItems:", id, arr2(first, grouped));
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(!MSG(BOOL, first_btn, "isAccessibilitySelected") &&
	                   MSG(BOOL, second_btn, "isAccessibilitySelected"),
	           "Space front selects a grouped task before Workspace "
	           "activation");
	changed_group = MSG(id, grouped, "mutableCopy");
	mak4_put(changed_group, "badge", STR("2"));
	MSG1(void, view, "setItems:", id, arr2(first, changed_group));
	check_that(MSG(BOOL, second_btn, "isAccessibilitySelected"),
	           "Workspace model updates preserve the Space front");
	CFRelease(grouped);
	CFRelease(changed_group);

	other_space =
		MSG2(id, MSG(id, (id)ta_cls, "alloc"),
		     "initWithAssets:model:", id, directory, id, actions);
	MSG1(void, other_space, "setItems:", id, MSG(id, view, "items"));
	MSG1(void, other_space, "setActivePID:", id, mak4_integer(0));
	check_that(
		!MSG(BOOL, mak4_at(MSG(id, other_space, "taskButtons"), 1),
		     "isAccessibilitySelected") &&
			MSG(BOOL, second_btn, "isAccessibilitySelected"),
		"Panels sharing a model retain independent Space selections");
	CFRelease(other_space);
	MSG1(void, view, "setActivePID:", id, mak4_integer(0));
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(!MSG(BOOL, first_btn, "isAccessibilitySelected") &&
	                   !MSG(BOOL, second_btn, "isAccessibilitySelected"),
	           "An empty Space front clears task selection");
	MSG1(void, view, "setActivePID:", id, nil);
	MSG1(void, view, "setItems:", id, arr2(first, second));
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(MSG(BOOL, first_btn, "isAccessibilitySelected") &&
	                   !MSG(BOOL, second_btn, "isAccessibilitySelected"),
	           "Standalone tasks follow Workspace when the override is "
	           "cleared");

	mak4_assign(&fixture_state(actions)->fixture, MSG(id, view, "items"));
	MSG(void, actions, "refresh");
	context_fn = (id(^)(void))MSG1(id, second_btn, "valueForKey:", id,
	                               STR("contextMenu"));
	menu = context_fn ? context_fn() : nil;
	options = menu ? MSG(id,
	                     MSG1(id, menu, "itemWithTitle:", id,
	                          STR("Options")),
	                     "submenu") :
	                 nil;
	reveal = options ? MSG1(long, options, "indexOfItemWithTitle:", id,
	                        STR("Show in Finder")) :
	                   -1;
	check_that(options && reveal >= 0 &&
	                   MSG1(id, options, "itemWithTitle:", id,
	                        STR("Keep in Panel")) &&
	                   MSG1(id, options, "itemWithTitle:", id,
	                        STR("Open at Login")) &&
	                   eq_str(MSG(id,
	                              MSG(id, MSG(id, menu, "itemArray"),
	                                  "lastObject"),
	                              "title"),
	                          "Open") &&
	                   !MSG1(id, menu, "itemWithTitle:", id, STR("Quit")),
	           "A task that is not running offers the Dock's options and "
	           "Open");
	MSG1(void, options, "performActionForItemAtIndex:", long, reveal);
	check_that(fixture_state(actions)->last_action == DOCK_ACTION_REVEAL &&
	                   MSG1(BOOL, fixture_state(actions)->last_target,
	                        "isEqual:", id, mak4_get(second, "id")),
	           "Context reveal dispatches through the exact task model "
	           "identity");
	mak4_assign(&fixture_state(actions)->fixture, arr1(first));
	MSG(void, actions, "refresh");
	mak4_assign(&fixture_state(actions)->last_target, nil);
	MSG1(void, menu, "performActionForItemAtIndex:", long,
	     MSG(long, menu, "numberOfItems") - 1);
	check_that(!fixture_state(actions)->last_target && !context_fn(),
	           "Stale context menus cannot act on a removed target");

	mak4_assign(&fixture_state(actions)->fixture, MSG(id, view, "items"));
	MSG(void, actions, "refresh");
	check_that(MSG1(BOOL, MSG(id, first_btn, "accessibilityLabel"),
	                "isEqual:", id, mak4_get(first, "label")) &&
	                   MSG(BOOL, first_btn, "isAccessibilitySelected"),
	           "Task buttons expose native accessibility labels and "
	           "selection");
	MSG1(void, view, "setActivateItem:", void (^)(id), ^(id ident) {
	  *opened_ptr = ident;
	});
	MSG1(void, second_btn, "performClick:", id, nil);
	check_that(opened && MSG1(BOOL, opened, "isEqual:", id,
	                          mak4_get(second, "id")),
	           "Control activation routes the item's stable identity");
	opened = nil;
	check_that(
		MSG(BOOL, first_btn, "accessibilityPerformPress") && opened &&
			MSG1(BOOL, opened, "isEqual:", id,
			     mak4_get(first, "id")),
		"Accessibility press reaches the same native activation path");
	mouse_click(second_btn, MOD_COMMAND);
	check_that(fixture_state(actions)->last_action == DOCK_ACTION_REVEAL &&
	                   MSG1(BOOL, fixture_state(actions)->last_target,
	                        "isEqual:", id, mak4_get(second, "id")),
	           "Command-click reveals the exact task through the model");
	mak4_assign(&fixture_state(actions)->last_target, nil);
	opened = nil;
	MSG(BOOL, second_btn, "accessibilityPerformPress");
	check_that(
		!fixture_state(actions)->last_target && opened &&
			MSG1(BOOL, opened, "isEqual:", id,
			     mak4_get(second, "id")),
		"AX press after Command-click performs ordinary activation");
	mak4_assign(&fixture_state(actions)->last_target, nil);
	opened = nil;
	MSG1(void, second_btn, "performClick:", id, nil);
	check_that(!fixture_state(actions)->last_target && opened &&
	                   MSG1(BOOL, opened, "isEqual:", id,
	                        mak4_get(second, "id")),
	           "Programmatic click cannot reuse mouse modifiers");
	mak4_assign(&fixture_state(actions)->last_target, nil);
	opened = nil;
	mouse_click(second_btn, 0);
	check_that(!fixture_state(actions)->last_target && opened &&
	                   MSG1(BOOL, opened, "isEqual:", id,
	                        mak4_get(second, "id")),
	           "Unmodified mouse click keeps the primary activation path");

	MSG1(void, view, "setItems:", id, arr2(second, first));
	MSG(void, view, "layoutSubtreeIfNeeded");
	btns = MSG(id, view, "taskButtons");
	check_that(
		mak4_at(btns, 0) == second_btn &&
			mak4_at(btns, 1) == first_btn &&
			MSG1(BOOL, MSG(id, view, "accessibilityChildren"),
			     "isEqual:", id, btns),
		"Reordering preserves button and AX identity while updating "
		"traversal order");
	check_that(CGRectGetMinX(MSG(CGRect, first_btn, "frame")) >
	                   CGRectGetMinX(MSG(CGRect, second_btn, "frame")),
	           "Reordered task geometry matches the model");
	opened = nil;
	MSG1(void, first_btn, "performClick:", id, nil);
	check_that(opened && MSG1(BOOL, opened, "isEqual:", id,
	                          mak4_get(first, "id")),
	           "Reordering cannot redirect an existing button to another "
	           "app");

	MSG1(void, view, "setFrame:", CGRect, CGRectMake(0, 0, 104, 48));
	MSG(void, view, "layoutSubtreeIfNeeded");
	MSG1(void, view, "setItems:", id, arr1(second));
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(
		mak4_count(MSG(id, view, "taskButtons")) == 1 &&
			MSG(id, first_btn, "superview") == nil,
		"Terminated/removed tasks release their view and icon slot");
	opened = nil;
	check_that(
		!MSG(BOOL, first_btn, "accessibilityPerformPress") && !opened,
		"Retained removed AX buttons cannot activate a stale target");
	CFRelease(first_btn);
	MSG1(void, view, "setFrame:", CGRect, CGRectMake(0, 0, 52, 48));
	MSG(void, view, "layoutSubtreeIfNeeded");
	check_that(
		MSG(CGSize, view, "intrinsicContentSize").width == 52 &&
			MSG(CGRect, second_btn, "frame").size.height == 48,
		"Thick panels resolve task geometry from their actual height");

	shared = MSG(id, (id)fix_cls, "new");
	mak4_assign(&fixture_state(shared)->fixture, arr1(first));
	disp_a = MSG2(id, MSG(id, (id)ta_cls, "alloc"),
	              "initWithAssets:model:", id, directory, id, shared);
	disp_b = MSG2(id, MSG(id, (id)ta_cls, "alloc"),
	              "initWithAssets:model:", id, directory, id, shared);
	MSG(void, disp_a, "start");
	MSG(void, disp_b, "start");
	check_that(MSG1(BOOL, MSG(id, disp_a, "items"), "isEqual:", id,
	                arr1(first)) &&
	                   MSG1(BOOL, MSG(id, disp_b, "items"), "isEqual:", id,
	                        arr1(first)),
	           "Both displays receive the initial task snapshot");
	mak4_assign(&fixture_state(shared)->fixture, arr1(second));
	nc = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	         "notificationCenter");
	for (i = 0; i < 4; i++)
		MSG2(void, nc, "postNotificationName:object:", id,
		     NSWorkspaceDidLaunchApplicationNotification, id, nil);
	pump();
	check_that(MSG1(BOOL, MSG(id, disp_a, "items"), "isEqual:", id,
	                arr1(second)) &&
	                   MSG1(BOOL, MSG(id, disp_b, "items"), "isEqual:", id,
	                        arr1(second)),
	           "Workspace event bursts publish the changed tasks to "
	           "both displays");
	MSG(void, disp_a, "stop");
	mak4_assign(&fixture_state(shared)->fixture, arr2(first, second));
	MSG2(void, nc, "postNotificationName:object:", id,
	     NSWorkspaceDidLaunchApplicationNotification, id, nil);
	pump();
	check_that(mak4_count(MSG(id, disp_a, "items")) == 1 &&
	                   mak4_count(MSG(id, disp_b, "items")) == 2,
	           "Stopping one display preserves collection for another");
	MSG(void, disp_b, "stop");
	mak4_assign(&fixture_state(shared)->fixture,
	            MSG(id, CLS("NSArray"), "array"));
	MSG2(void, nc, "postNotificationName:object:", id,
	     NSWorkspaceDidTerminateApplicationNotification, id, nil);
	pump();
	check_that(MSG1(BOOL, MSG(id, disp_a, "items"), "isEqual:", id,
	                arr1(second)) &&
	                   MSG1(BOOL, MSG(id, disp_b, "items"), "isEqual:", id,
	                        arr2(first, second)),
	           "Stopped displays receive no later task publications");
	CFRelease(disp_a);
	CFRelease(disp_b);
	CFRelease(shared);
	MSG(void, window, "close");
	CFRelease(window);
	CFRelease(view);
	CFRelease(actions);
	mak4_task_art_close(theme);
	rc->status = check_finish("Task applet");
}

static void
on_uncaught(id exc, void *ctx)
{
	struct run_ctx *rc = ctx;
	id reason = exc ? MSG(id, exc, "reason") : nil;

	fprintf(stderr, "%s\n",
	        reason ? MSG(const char *, reason, "UTF8String") :
	                 "exception");
	rc->status = 1;
}

int
main(int argc, char **argv)
{
	void *pool;
	struct run_ctx ctx;

	if (argc != 2)
		return 2;
	pool = objc_autoreleasePoolPush();
	ctx.dir = argv[1];
	ctx.status = 1;
	mak4_try_catch(run_body, &ctx, on_uncaught);
	objc_autoreleasePoolPop(pool);
	return ctx.status;
}
