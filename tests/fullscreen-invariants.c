#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <QuartzCore/QuartzCore.h>
#include <dispatch/dispatch.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "helpers.h"

#include "../src/objc-hook.h"
#include "../src/objc.h"
#include "../src/menubar/panel-geometry.h"
#include "../src/menubar/spaces.h"
#include "../src/menubar/surface.h"
#include "../src/menubar/panel-background.h"
#include "../src/panel/composition-cache.h"
#include "../src/panel/dock-items.h"
#include "../src/panel/docking.h"
#include "../src/panel/host-state.h"
#include "../src/panel/icon-task-manager.h"
#include "../src/panel/panel-host.h"
#include "../src/panel/preview.h"
#include "../src/panel/space-fronts.h"
#include "../src/panel/space-state.h"
#include "../src/panel/tray-item-view.h"

extern double CACurrentMediaTime(void);
extern id NSRunLoopCommonModes;

static CGPoint stub_mouse_pt;
static unsigned long stub_pressed_mask;

static CGPoint
stub_mouse_location(id self, SEL cmd)
{
	(void)self, (void)cmd;
	return stub_mouse_pt;
}

static unsigned long
stub_pressed_buttons(id self, SEL cmd)
{
	(void)self, (void)cmd;
	return stub_pressed_mask;
}

static void *
ivar_ptr(id obj, const char *name)
{
	Ivar iv = class_getInstanceVariable(object_getClass(obj), name);

	CHECK(iv != NULL);
	return (char *)obj + ivar_getOffset(iv);
}

static void *
host_field(id host, const char *name)
{
	void *field = mkd_panel_host_field(host, name);

	CHECK(field != NULL);
	return field;
}

static id
make_topology(uint64_t current_parent)
{
	id cur = mkd_dict();
	id disp = mkd_dict();
	id arr;

	mkd_put(cur, "id64", mkd_u64(current_parent));
	mkd_put(disp, "Display Identifier", STR("Main"));
	mkd_put(disp, "Current Space", cur);
	arr = MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, &disp,
	           unsigned long, 1UL);
	return arr;
}

static void
offscreen_order_front(id self, SEL cmd)
{
	(void)cmd;
	*(BOOL *)ivar_ptr(self, "_mockVisible") = YES;
}

static void
offscreen_order_window(id self, SEL cmd, long place, long other)
{
	(void)cmd, (void)other;
	*(BOOL *)ivar_ptr(self, "_mockVisible") = (place != 0);
}

static void
offscreen_order_out(id self, SEL cmd, id sender)
{
	(void)cmd, (void)sender;
	*(BOOL *)ivar_ptr(self, "_mockVisible") = NO;
}

static BOOL
offscreen_is_visible(id self, SEL cmd)
{
	(void)cmd;
	return *(BOOL *)ivar_ptr(self, "_mockVisible");
}

static void
offscreen_display_if_needed(id self, SEL cmd)
{
	(void)self, (void)cmd;
}

static Class
offscreen_panel_class(void)
{
	static Class cls;

	if (!cls) {
		size_t al = offsetof(
			struct {
				char c;
				BOOL v;
			},
			v);
		uint8_t align = 0;

		while (((size_t)1 << align) < al)
			align++;
		cls = objc_allocateClassPair((Class)CLS("NSPanel"),
		                             "MKDOffscreenHostPanel", 0);
		CHECK(cls != Nil);
		CHECK(class_addIvar(cls, "_mockVisible", sizeof(BOOL), align,
		                    "c"));
		CHECK(class_addMethod(cls,
		                      sel_registerName("orderFrontRegardless"),
		                      (IMP)offscreen_order_front, "v@:"));
		CHECK(class_addMethod(
			cls, sel_registerName("orderWindow:relativeTo:"),
			(IMP)offscreen_order_window, "v@:qq"));
		CHECK(class_addMethod(cls, sel_registerName("orderOut:"),
		                      (IMP)offscreen_order_out, "v@:@"));
		CHECK(class_addMethod(cls, sel_registerName("isVisible"),
		                      (IMP)offscreen_is_visible, "c@:"));
		CHECK(class_addMethod(cls, sel_registerName("displayIfNeeded"),
		                      (IMP)offscreen_display_if_needed,
		                      "v@:"));
		objc_registerClassPair(cls);
	}
	return cls;
}

static id
make_panel_window(CGRect frame)
{
	id win =
		MSG4(id, MID((id)offscreen_panel_class(), "alloc"),
		     "initWithContentRect:styleMask:backing:defer:", CGRect,
		     frame, unsigned long, 0UL, unsigned long, 2UL, BOOL, YES);
	id clip =
		MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
		     CGRectMake(0, 0, CGRectGetWidth(frame),
		                CGRectGetHeight(frame)));
	id comp =
		MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
		     CGRectMake(0, 0, CGRectGetWidth(frame),
		                CGRectGetHeight(frame)));

	MV1(win, "setReleasedWhenClosed:", BOOL, NO);
	MV1(win, "setHidesOnDeactivate:", BOOL, NO);
	MV1(win, "setLevel:", long, MKD_PANEL_BG_LEVEL);
	MV1(clip, "setWantsLayer:", BOOL, YES);
	MV1(comp, "setIdentifier:", id, STR("makde.panel-body"));
	MV1(comp, "setWantsLayer:", BOOL, YES);
	MV1(clip, "addSubview:", id, comp);
	MV1(win, "setContentView:", id, clip);
	CFRelease(comp);
	CFRelease(clip);
	return MID(win, "autorelease");
}

static void
test_host_poses_invariant(void)
{
	struct mkd_docking dock = { 0 };
	struct mkd_space_target targets[2];
	struct mkd_panel_motion settled = { 1.0, 1.0, 0.0 };
	struct mkd_panel_motion animating = { 0.5, 1.0, 100.0 };
	double out[2] = { -1.0, -1.0 };
	char key0[48];

	check_section("mkd_host_poses fullscreen invariant");
	memset(targets, 0, sizeof(targets));
	targets[0].display = 1;
	targets[0].parent = 1001;
	targets[0].space = 1001;
	targets[0].fullscreen = 0;
	targets[1].display = 1;
	targets[1].parent = 2001;
	targets[1].space = 2002;
	targets[1].fullscreen = 1;

	mkd_host_poses(&dock, targets, 2, settled, 100.0, 1, out);
	check_that(out[0] == 1.0 && out[1] == 0.0,
	           "floating=1 settled emits 1.0 for desktop and 0.0 for "
	           "fullscreen");

	mkd_docking_adopt(&dock, "");
	mkd_host_poses(&dock, targets, 2, animating, 100.05, 1, out);
	check_that(out[1] == 0.0,
	           "floating=1 animating with desktop=\"\" emits 0.0 for "
	           "fullscreen");

	mkd_space_key(&targets[0], key0);
	mkd_docking_adopt(&dock, key0);
	mkd_host_poses(&dock, targets, 2, animating, 100.05, 1, out);
	check_that(fabs(out[0] - mkd_panel_motion_value(animating, 100.05)) <
	                           1e-9 &&
	                   out[1] == 0.0,
	           "active desktop animates while fullscreen stays strictly "
	           "0.0");

	mkd_docking_clear(&dock);
}

static void
test_target_selection(void)
{
	id topology = make_topology(12), display = mkd_at(topology, 0);
	id spaces = mkd_arr(), wall = mkd_dict();
	struct mkd_space_target bounded[2] = { 0 }, *targets;
	size_t i, total, count;
	BOOL deferred = NO;

	mkd_put(display, "Spaces", spaces);
	mkd_put(wall, "type", mkd_integer(6));
	mkd_put(wall, "id64", mkd_u64(1012));
	for (i = 1; i <= 17; i++) {
		id space = mkd_dict();

		mkd_put(space, "id64", mkd_u64(i));
		if (i == 12) {
			mkd_put(space, "type", mkd_integer(4));
			mkd_put(space, "WallSpace", wall);
		}
		mkd_add(spaces, space);
	}
	bounded[1].space = UINT64_MAX;
	total = mkd_space_targets(topology, bounded, 1);
	CHECK(total >= 17 && total % 17 == 0);
	CHECK(bounded[0].space == 1 && bounded[1].space == UINT64_MAX);
	targets = mkd_space_copy_targets(topology, &count, NO, &deferred);
	CHECK(targets && !deferred && count == total);
	for (i = 0; i < count; i++)
		CHECK(targets[i].parent == i % 17 + 1);
	free(targets);

	targets = mkd_space_copy_targets(topology, &count, YES, &deferred);
	CHECK(targets && deferred && count == total / 17);
	for (i = 0; i < count; i++) {
		CHECK(targets[i].fullscreen && targets[i].space == 1012);
		CHECK(targets[i].parent == 12 &&
		      mkd_space_current(&targets[i], topology));
	}
	free(targets);
	mkd_del(display, STR("Current Space"));
	targets = mkd_space_copy_targets(topology, &count, YES, &deferred);
	CHECK(targets && !deferred && count == total);
	free(targets);
	MV(spaces, "removeAllObjects");
	CHECK(!mkd_space_copy_targets(topology, &count, YES, &deferred));
	CHECK(!count && !deferred);
}

static void
test_space_fronts(void)
{
	struct mkd_space_state state = { 0 }, seeded = { 0 };
	struct mkd_space_target target = { .display = 9,
	                                    .parent = 7,
	                                    .space = 7 };

	mkd_space_set_front(&state, "9:7", 101);
	mkd_space_seed_fronts(&state, nil, &target, 1);
	CHECK(mkd_space_front(&state, "9:7") == 101);
	mkd_space_set_front(&seeded, "9:7", 102);
	mkd_space_set_front(&seeded, "9:8", 103);
	CHECK(mkd_space_merge_fronts(&state, &seeded));
	CHECK(!mkd_space_merge_fronts(&state, &seeded));
	CHECK(mkd_space_select_owner(&state, "9:7", 104) == 101);
	CHECK(mkd_space_select_owner(&state, "9:8", 104) == 103);
	mkd_space_forget_pid(&state, 101);
	CHECK(!mkd_space_owner(&state, "9:7") &&
	      !mkd_space_front(&state, "9:7"));
	CHECK(mkd_space_select_owner(&state, "9:7", 104) == 104);
	CHECK(mkd_space_owner(&state, "9:8") == 103);
	mkd_space_clear(&state);
	mkd_space_clear(&seeded);
}

static void
test_space_targets_equal_invariant(void)
{
	struct mkd_space_target a, b;

	check_section("mkd_space_targets_equal fullscreen & parent checks");
	memset(&a, 0, sizeof(a));
	a.display = 1;
	a.parent = 1001;
	a.space = 1001;
	a.fullscreen = 0;
	b = a;
	check_that(mkd_space_targets_equal(&a, 1, &b, 1) == 1,
	           "identical targets compare equal");

	b.fullscreen = 1;
	check_that(mkd_space_targets_equal(&a, 1, &b, 1) == 0,
	           "flipping fullscreen with same (display, space) returns 0");

	b = a;
	b.parent = 1002;
	check_that(mkd_space_targets_equal(&a, 1, &b, 1) == 0,
	           "changing parent with same (display, space) returns 0");
}

static void
test_space_reveal_default_error_reset(void)
{
	struct mkd_space_state st = { 0 };
	double r1, r2, r3;

	check_section("mkd_space_reveal_default error reset on failed ref=1");
	r1 = mkd_space_reveal_default(&st, "1:0", 0, 0, 1.0);
	check_that(r1 == 1.0,
	           "initial call with unreadable space uses fallback 1.0");
	r2 = mkd_space_reveal_default(&st, "1:0", 0, 1, 0.0);
	check_that(r2 == 0.0,
	           "failed ref=1 resets reveal to def=0.0 instead of keeping "
	           "1.0");
	r3 = mkd_space_reveal_default(&st, "1:0", 0, 0, 0.25);
	check_that(r3 == 0.25,
	           "failed ref=1 cleared rev_ok so next ref=0 uses new def");
	mkd_space_clear(&st);
}

static void
test_panel_host_invariants(const char *root)
{
	id screen = MID(CLS("NSScreen"), "mainScreen");
	id cfg, host, wins, scrs, w_desk, w_fs, link, cur, err = nil;
	struct mkd_panel_bg *bg;
	struct mkd_space_target *targets;
	struct mkd_panel_motion *anim;
	double *reveals, fs_thick;
	CGRect sf, base_desk, base_fs, wf;
	uint32_t display;
	BOOL *docked_ptr, *running_ptr;
	id *link_ptr, *topo_ptr, *wins_ptr, *scrs_ptr, *cur_ptr;
	struct mkd_space_target **tg_ptr;
	size_t *tcnt_ptr, *rcnt_ptr;
	double **rev_ptr;

	check_section("MKDPanelHost adoptDesktop & layoutPanels invariants");
	if (!screen) {
		id list = mkd_screens();
		screen = mkd_count(list) ? mkd_at(list, 0) : nil;
	}
	REQUIRE(screen != nil, "No NSScreen available for host test");
	sf = mkd_frame(screen);
	display = mkd_screen_display(screen);

	cfg = mkd_dict();
	mkd_put(cfg, "thickness", mkd_integer(28));
	mkd_put(cfg, "location", STR("top"));
	mkd_put(cfg, "floating", mkd_boolean(1));
	mkd_put(cfg, "integrated", mkd_boolean(1));
	mkd_put(cfg, "opacityMode", STR("translucent"));
	mkd_put(cfg, "blurStrength", mkd_integer(0));
	mkd_put(cfg, "clock", mkd_boolean(0));

	host = MSG2(id, MID((id)mkd_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:", id, STR(root), id, cfg);
	REQUIRE(host != nil, "Failed to allocate MKDPanelHost");

	docked_ptr = host_field(host, "docked");
	running_ptr = host_field(host, "running");
	anim = host_field(host, "floating_animation");
	link_ptr = host_field(host, "floating_display_link");
	topo_ptr = host_field(host, "space_topology");
	wins_ptr = host_field(host, "windows");
	scrs_ptr = host_field(host, "screens");
	cur_ptr = host_field(host, "current_panels");
	tg_ptr = host_field(host, "space_targets");
	tcnt_ptr = host_field(host, "space_target_count");
	rev_ptr = host_field(host, "panel_reveals");
	rcnt_ptr = host_field(host, "panel_reveal_count");
	bg = *(struct mkd_panel_bg **)host_field(host, "background");
	REQUIRE(bg != NULL, "Host background missing");

	/* 1. adoptDesktop:"" must force docked=YES, floatingness=0.0, paused
	 * link */
	*docked_ptr = NO;
	*anim = (struct mkd_panel_motion){ 1.0, 0.0, CACurrentMediaTime() };
	mkd_panel_bg_set_floatingness(1.0);
	link = MSG2(id, screen, "displayLinkWithTarget:selector:", id, host,
	            SEL, sel_registerName("floatingFrame:"));
	mkd_assign(link_ptr, link);
	MV2(*link_ptr, "addToRunLoop:forMode:", id,
	    MID(CLS("NSRunLoop"), "mainRunLoop"), id, NSRunLoopCommonModes);
	MV1(*link_ptr, "setPaused:", BOOL, NO);

	MV1(host, "adoptDesktop:", id, STR(""));
	check_that(*docked_ptr == YES && mkd_panel_bg_floatingness() == 0.0 &&
	                   anim->from == 0.0 && anim->target == 0.0 &&
	                   anim->started == 0.0 &&
	                   MSG(BOOL, *link_ptr, "isPaused") == YES,
	           "adoptDesktop:\"\" forces docked=YES, floatingness=0.0, "
	           "settled motion, and paused display link");

	/* Calling adoptDesktop:"" a second time still enforces the invariant
	 */
	*docked_ptr = NO;
	mkd_panel_bg_set_floatingness(1.0);
	MV1(host, "adoptDesktop:", id, STR(""));
	check_that(*docked_ptr == YES && mkd_panel_bg_floatingness() == 0.0,
	           "repeat adoptDesktop:\"\" still forces docked=YES and "
	           "floatingness=0.0");
	MV(*link_ptr, "invalidate");
	mkd_assign(link_ptr, nil);

	/* 2. Build 2-target layout: [0]=desktop, [1]=fullscreen */
	targets = calloc(2, sizeof(*targets));
	REQUIRE(targets != NULL, "OOM");
	targets[0] = (struct mkd_space_target){ screen, sf,   display,
	                                         1001,   1001, 0 };
	targets[1] = (struct mkd_space_target){ screen, sf,   display,
	                                         2001,   2002, 1 };
	w_desk = make_panel_window(
		mkd_panel_bg_surface(cfg, screen, NO).window);
	w_fs = make_panel_window(
		mkd_panel_bg_surface(cfg, screen, YES).window);
	wins = *wins_ptr;
	MV(wins, "removeAllObjects");
	MV1(wins, "addObject:", id, w_desk);
	MV1(wins, "addObject:", id, w_fs);
	scrs = mkd_arr();
	mkd_add(scrs, screen);
	mkd_add(scrs, screen);
	mkd_assign(scrs_ptr, scrs);
	free(*tg_ptr);
	*tg_ptr = targets;
	*tcnt_ptr = 2;
	*running_ptr = YES;

	REQUIRE(mkd_panel_bg_update(bg, cfg, targets, 2, wins, NO, &err),
	        "background updateWithConfig succeeded");

	reveals = calloc(2, sizeof(*reveals));
	REQUIRE(reveals != NULL, "OOM");
	reveals[0] = 1.0;
	reveals[1] = 0.0;
	free(*rev_ptr);
	*rev_ptr = reveals;
	*rcnt_ptr = 2;
	base_desk = mkd_panel_bg_base_frame(bg, 0);

	/* 2a. Fullscreen partial (0.5) reveal shifts w_fs, survives bg
	 * updateWithConfig, and re-parks + hides on desktop switch via
	 * revealSpace:0 (single-state reveal/vis invariants are covered
	 * exhaustively by test_cartesian_reveal_invariants). */
	mkd_assign(topo_ptr, make_topology(2001));
	base_fs = mkd_panel_bg_base_frame(bg, 1);
	fs_thick = mkd_panel_bg_surface(cfg, screen, YES).thickness;
	reveals[1] = 0.5;
	MV(host, "layoutPanels");
	wf = mkd_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == YES &&
	                   fabs((wf.origin.y - base_fs.origin.y) -
	                        round(0.5 * fs_thick)) < 1e-6,
	           "fullscreen partial reveal shifts w_fs origin.y by "
	           "+round(0.5 * thickness) and shows w_fs");

	REQUIRE(mkd_panel_bg_update(bg, cfg, targets, 2, wins, NO, &err),
	        "background updateWithConfig succeeded during fullscreen "
	        "reveal");
	wf = mkd_frame(w_fs);
	check_that(fabs((wf.origin.y - base_fs.origin.y) -
	                round(0.5 * fs_thick)) < 1e-6,
	           "bg updateWithConfig preserves visible fullscreen "
	           "origin.y");

	mkd_assign(topo_ptr, make_topology(1001));
	cur = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           0UL);
	mkd_assign(cur_ptr, cur);
	reveals[0] = 0.5;
	MV1(host, "revealSpace:", uint64_t, 0ULL);
	wf = mkd_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == NO && reveals[1] == 0.0 &&
	                   fabs((wf.origin.y - base_fs.origin.y) - fs_thick) <
	                           1e-6 &&
	                   CGRectEqualToRect(mkd_frame(w_desk), base_desk) &&
	                   reveals[0] == 1.0,
	           "revealSpace:0 on desktop hides off-space w_fs, re-parks "
	           "at base+thickness, and keeps w_desk at baseFrame");

	/* 2b. Stale current_panels pointing at fullscreen while topology is
	 * already desktop still hides and re-parks w_fs on revealSpace:0 */
	mkd_assign(topo_ptr, make_topology(2001));
	cur = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           1UL);
	mkd_assign(cur_ptr, cur);
	reveals[1] = 0.5;
	MV(host, "layoutPanels");
	REQUIRE(MSG(BOOL, w_fs, "isVisible") == YES,
	        "precondition: w_fs visible at partial reveal");
	mkd_assign(topo_ptr, make_topology(1001));
	reveals[0] = 0.0;
	MV1(host, "revealSpace:", uint64_t, 0ULL);
	wf = mkd_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == NO && reveals[1] == 0.0 &&
	                   fabs((wf.origin.y - base_fs.origin.y) - fs_thick) <
	                           1e-6 &&
	                   CGRectEqualToRect(mkd_frame(w_desk), base_desk) &&
	                   reveals[0] == 1.0,
	           "revealSpace:0 with stale fullscreen current_panels hides "
	           "and re-parks w_fs and keeps w_desk at baseFrame");

	check_that(
		MSG(long, w_desk, "windowNumber") == -1 &&
			MSG(long, w_fs, "windowNumber") == -1,
		"host invariant panels stay deferred with zero WindowServer "
		"windows");

	/* Clean up */
	*running_ptr = NO;
	MV1(w_desk, "orderOut:", id, nil);
	MV1(w_fs, "orderOut:", id, nil);
	MV(w_desk, "close");
	MV(w_fs, "close");
	MV(wins, "removeAllObjects");
	mkd_panel_bg_clear(bg);
	mkd_assign(cur_ptr, nil);
	CFRelease(host);
}

static double mock_reveal_val;
static uint64_t mock_reveal_space;
static int mock_reveal_calls;

static double
mock_reveal_reader(uint64_t space, int refresh)
{
	(void)refresh;
	mock_reveal_space = space;
	mock_reveal_calls++;
	return mock_reveal_val;
}

static void
test_top_fullscreen_reveal_fsm(const char *root)
{
	id screen = MID(CLS("NSScreen"), "mainScreen");
	id cfg, host, wins, scrs, cur, w_desk, w_fs, err = nil;
	struct mkd_panel_bg *bg;
	struct mkd_space_target *targets;
	double *reveals, fs_thick;
	CGRect sf, pf, base_fs, wf;
	uint32_t display;
	BOOL *running_ptr, *deferred_ptr;
	dispatch_source_t *settle_ptr;
	id *topo_ptr, *wins_ptr, *scrs_ptr, *cur_ptr;
	struct mkd_space_target **tg_ptr;
	size_t *tcnt_ptr, *rcnt_ptr;
	double **rev_ptr;
	int tick, hold_ok = 1;

	check_section("Top fullscreen reveal FSM & new-space isolation");
	if (!screen) {
		id list = mkd_screens();
		screen = mkd_count(list) ? mkd_at(list, 0) : nil;
	}
	REQUIRE(screen != nil, "No NSScreen available for reveal FSM test");
	sf = mkd_frame(screen);
	display = mkd_screen_display(screen);

	cfg = mkd_dict();
	mkd_put(cfg, "thickness", mkd_integer(28));
	mkd_put(cfg, "location", STR("top"));
	mkd_put(cfg, "floating", mkd_boolean(1));
	mkd_put(cfg, "integrated", mkd_boolean(1));
	mkd_put(cfg, "opacityMode", STR("translucent"));
	mkd_put(cfg, "blurStrength", mkd_integer(0));
	mkd_put(cfg, "clock", mkd_boolean(0));

	host = MSG2(id, MID((id)mkd_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:", id, STR(root), id, cfg);
	REQUIRE(host != nil, "Failed to allocate reveal FSM host");

	running_ptr = host_field(host, "running");
	deferred_ptr = host_field(host, "source_layouts_deferred");
	settle_ptr = host_field(host, "reveal_settle_source");
	topo_ptr = host_field(host, "space_topology");
	wins_ptr = host_field(host, "windows");
	scrs_ptr = host_field(host, "screens");
	cur_ptr = host_field(host, "current_panels");
	tg_ptr = host_field(host, "space_targets");
	tcnt_ptr = host_field(host, "space_target_count");
	rev_ptr = host_field(host, "panel_reveals");
	rcnt_ptr = host_field(host, "panel_reveal_count");
	bg = *(struct mkd_panel_bg **)host_field(host, "background");
	REQUIRE(bg != NULL, "Reveal FSM host background missing");

	targets = calloc(2, sizeof(*targets));
	reveals = calloc(2, sizeof(*reveals));
	REQUIRE(targets && reveals, "OOM");
	targets[0] = (struct mkd_space_target){ screen, sf,   display,
	                                        1001,   1001, 0 };
	targets[1] = (struct mkd_space_target){ screen, sf,   display,
	                                        2001,   2002, 1 };
	reveals[0] = 1.0;
	reveals[1] = 0.0;
	w_desk = make_panel_window(
		mkd_panel_bg_surface(cfg, screen, NO).window);
	w_fs = make_panel_window(
		mkd_panel_bg_surface(cfg, screen, YES).window);
	wins = *wins_ptr;
	MV(wins, "removeAllObjects");
	MV1(wins, "addObject:", id, w_desk);
	MV1(wins, "addObject:", id, w_fs);
	scrs = mkd_arr();
	mkd_add(scrs, screen);
	mkd_add(scrs, screen);
	mkd_assign(scrs_ptr, scrs);
	free(*tg_ptr);
	*tg_ptr = targets;
	*tcnt_ptr = 2;
	free(*rev_ptr);
	*rev_ptr = reveals;
	*rcnt_ptr = 2;
	*running_ptr = YES;
	REQUIRE(mkd_panel_bg_update(bg, cfg, targets, 2, wins, NO, &err),
	        "reveal FSM background update succeeded");

	base_fs = mkd_panel_bg_base_frame(bg, 1);
	fs_thick = mkd_panel_bg_surface(cfg, screen, YES).thickness;
	mkd_assign(topo_ptr, make_topology(2001));
	cur = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           1UL);
	mkd_assign(cur_ptr, cur);
	mkd_panel_host_set_reveal_reader(mock_reveal_reader);

	/* 1a. Reveal 0.0: hidden and parked away from top edge. */
	mock_reveal_val = 0.0;
	mock_reveal_space = 0;
	mock_reveal_calls = 0;
	MV1(host, "revealSpace:", uint64_t, 2002ULL);
	wf = mkd_frame(w_fs);
	pf = mkd_panel_bg_panel_frame(bg, 1);
	check_that(mock_reveal_space == 2002ULL && mock_reveal_calls == 1 &&
	                   MSG(BOOL, w_fs, "isVisible") == NO &&
	                   reveals[1] == 0.0 &&
	                   fabs((wf.origin.y - base_fs.origin.y) - fs_thick) <
	                           1e-6 &&
	                   *deferred_ptr == NO && *settle_ptr == NULL &&
	                   fabs(pf.origin.x) < 1e-6 &&
	                   fabs(pf.size.width - sf.size.width) < 1e-6,
	           "reveal 0.0 keeps fullscreen hidden, parked at "
	           "base+thickness, full width, settle disarmed");

	/* 1b. Reveal 0.25: sliding in, partial_fs defers layouts & arms
	 * settle timer. */
	mock_reveal_val = 0.25;
	MV1(host, "revealSpace:", uint64_t, 2002ULL);
	wf = mkd_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == YES && reveals[1] == 0.25 &&
	                   fabs((wf.origin.y - base_fs.origin.y) -
	                        round(0.75 * fs_thick)) < 1e-6 &&
	                   *deferred_ptr == YES && *settle_ptr != NULL,
	           "reveal 0.25 slides panel in, defers source layouts, "
	           "and arms reveal_settle timer");

	/* 1c. Reveal 1.0: visible, pinned at base_fs.y, pose=0 full width,
	 * deferred layouts flushed, settle timer cancelled. */
	mock_reveal_val = 1.0;
	MV1(host, "revealSpace:", uint64_t, 2002ULL);
	wf = mkd_frame(w_fs);
	pf = mkd_panel_bg_panel_frame(bg, 1);
	check_that(MSG(BOOL, w_fs, "isVisible") == YES && reveals[1] == 1.0 &&
	                   fabs(wf.origin.y - base_fs.origin.y) < 1e-6 &&
	                   fabs(pf.origin.x) < 1e-6 &&
	                   fabs(pf.size.width - sf.size.width) < 1e-6 &&
	                   *deferred_ptr == NO && *settle_ptr == NULL,
	           "reveal 1.0 pins panel at base_fs.y with full width, "
	           "flushes deferred layouts, and cancels settle timer");

	/* 1d. Sustained 1.0 ticks (toolbar-hold invariant). */
	for (tick = 0; tick < 8; tick++) {
		MV1(host, "revealSpace:", uint64_t, 2002ULL);
		wf = mkd_frame(w_fs);
		pf = mkd_panel_bg_panel_frame(bg, 1);
		hold_ok &= (MSG(BOOL, w_fs, "isVisible") == YES &&
		            reveals[1] == 1.0 &&
		            fabs(wf.origin.y - base_fs.origin.y) < 1e-6 &&
		            fabs(pf.origin.x) < 1e-6 &&
		            fabs(pf.size.width - sf.size.width) < 1e-6 &&
		            *deferred_ptr == NO && *settle_ptr == NULL);
	}
	check_that(hold_ok,
	           "sustained 1.0 reveal ticks keep panel visible and pinned "
	           "(toolbar-hold invariant)");

	/* 1e. Retreat 0.5 -> 0.0: partial re-arms settle, then clean hide &
	 * re-park at base_fs.y + thickness. */
	mock_reveal_val = 0.5;
	MV1(host, "revealSpace:", uint64_t, 2002ULL);
	wf = mkd_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == YES && reveals[1] == 0.5 &&
	                   fabs((wf.origin.y - base_fs.origin.y) -
	                        round(0.5 * fs_thick)) < 1e-6 &&
	                   *deferred_ptr == YES && *settle_ptr != NULL,
	           "retreat reveal 0.5 shifts panel and re-arms settle timer");

	mock_reveal_val = 0.0;
	MV1(host, "revealSpace:", uint64_t, 2002ULL);
	wf = mkd_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == NO && reveals[1] == 0.0 &&
	                   fabs((wf.origin.y - base_fs.origin.y) - fs_thick) <
	                           1e-6 &&
	                   *deferred_ptr == NO && *settle_ptr == NULL,
	           "reveal 0.0 cleanly hides and re-parks at "
	           "base_fs.y + thickness");

	/* 2. New-space / topology-change transition: revealSpace:new_space
	 * absent from space_targets never leaks visibility to stale spaces. */
	mock_reveal_val = 1.0;
	mock_reveal_calls = 0;
	mkd_assign(topo_ptr, make_topology(999999ULL));
	MV1(host, "revealSpace:", uint64_t, 999999ULL);
	check_that(mock_reveal_calls == 0 &&
	                   MSG(BOOL, w_fs, "isVisible") == NO &&
	                   reveals[1] == 0.0,
	           "revealSpace:new_space absent from space_targets does not "
	           "leak visibility to stale fullscreen space");

	/* Stale non-current fullscreen left visible is hidden when an
	 * unknown new_space reveal arrives. */
	cur = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           0UL);
	mkd_assign(cur_ptr, cur);
	reveals[1] = 1.0;
	MV(w_fs, "orderFrontRegardless");
	MV1(host, "revealSpace:", uint64_t, 999999ULL);
	wf = mkd_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == NO && reveals[1] == 0.0 &&
	                   fabs((wf.origin.y - base_fs.origin.y) - fs_thick) <
	                           1e-6,
	           "revealSpace:new_space hides and re-parks stale "
	           "non-current fullscreen space");

	mkd_panel_host_set_reveal_reader(NULL);
	*running_ptr = NO;
	MV1(w_desk, "orderOut:", id, nil);
	MV1(w_fs, "orderOut:", id, nil);
	MV(w_desk, "close");
	MV(w_fs, "close");
	MV(wins, "removeAllObjects");
	mkd_panel_bg_clear(bg);
	mkd_assign(cur_ptr, nil);
	CFRelease(host);
}

static int stalled_dl_invalidated;
static BOOL stalled_dl_paused;
static void
stalled_dl_invalidate(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	stalled_dl_invalidated++;
}
static void
stalled_dl_set_paused(id self, SEL cmd, BOOL p)
{
	(void)self;
	(void)cmd;
	stalled_dl_paused = p;
}
static BOOL
stalled_dl_is_paused(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return stalled_dl_paused;
}
static Class
stalled_dl_class(void)
{
	static Class cls;
	if (cls)
		return cls;
	cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                             "StalledDisplayLink_", 0);
	class_addMethod(cls, sel_registerName("invalidate"),
	                (IMP)stalled_dl_invalidate, "v@:");
	class_addMethod(cls, sel_registerName("setPaused:"),
	                (IMP)stalled_dl_set_paused, "v@:B");
	class_addMethod(cls, sel_registerName("isPaused"),
	                (IMP)stalled_dl_is_paused, "B@:");
	objc_registerClassPair(cls);
	return cls;
}

static double virtual_clock_now = 1000.0;

static double
virtual_clock(void)
{
	return virtual_clock_now;
}

static void
test_stalled_docking_recovery(const char *root)
{
	id screen = MID(CLS("NSScreen"), "mainScreen");
	id cfg, host, wins, scrs, w_desk, dl, err = nil;
	struct mkd_panel_bg *bg;
	struct mkd_space_target *targets;
	struct mkd_panel_motion *anim;
	double *reveals;
	CGRect sf, pf;
	uint32_t display;
	char desk_key[48];
	BOOL *running_ptr, *docked_ptr, *move_ptr, *presented_ptr, *ticked_ptr;
	id *link_ptr, *topo_ptr, *wins_ptr, *scrs_ptr, *cur_ptr;
	struct mkd_space_target **tg_ptr;
	size_t *tcnt_ptr, *rcnt_ptr;
	double **rev_ptr;

	check_section(
		"MKDPanelHost stalled display link & stale pose recovery");
	if (!screen) {
		id list = mkd_screens();
		screen = mkd_count(list) ? mkd_at(list, 0) : nil;
	}
	REQUIRE(screen != nil, "No NSScreen available for docking test");
	sf = mkd_frame(screen);
	display = mkd_screen_display(screen);
	snprintf(desk_key, sizeof(desk_key), "%u:1001", (unsigned)display);

	cfg = mkd_dict();
	mkd_put(cfg, "thickness", mkd_integer(28));
	mkd_put(cfg, "location", STR("top"));
	mkd_put(cfg, "floating", mkd_boolean(1));
	mkd_put(cfg, "integrated", mkd_boolean(1));
	mkd_put(cfg, "opacityMode", STR("translucent"));
	mkd_put(cfg, "blurStrength", mkd_integer(0));
	mkd_put(cfg, "clock", mkd_boolean(0));

	host = MSG2(id, MID((id)mkd_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:", id, STR(root), id, cfg);
	REQUIRE(host != nil, "Failed to allocate MKDPanelHost");

	running_ptr = host_field(host, "running");
	docked_ptr = host_field(host, "docked");
	move_ptr = host_field(host, "move_measure");
	presented_ptr = host_field(host, "poses_presented");
	ticked_ptr = host_field(host, "floating_link_ticked");
	anim = host_field(host, "floating_animation");
	link_ptr = host_field(host, "floating_display_link");
	topo_ptr = host_field(host, "space_topology");
	wins_ptr = host_field(host, "windows");
	scrs_ptr = host_field(host, "screens");
	cur_ptr = host_field(host, "current_panels");
	tg_ptr = host_field(host, "space_targets");
	tcnt_ptr = host_field(host, "space_target_count");
	rev_ptr = host_field(host, "panel_reveals");
	rcnt_ptr = host_field(host, "panel_reveal_count");
	bg = *(struct mkd_panel_bg **)host_field(host, "background");
	REQUIRE(bg != NULL, "Host background missing");

	targets = calloc(1, sizeof(*targets));
	reveals = calloc(1, sizeof(*reveals));
	REQUIRE(targets && reveals, "OOM");
	targets[0] = (struct mkd_space_target){ screen, sf,   display,
	                                        1001,   1001, 0 };
	reveals[0] = 1.0;
	w_desk = make_panel_window(
		mkd_panel_bg_surface(cfg, screen, NO).window);
	wins = *wins_ptr;
	MV(wins, "removeAllObjects");
	MV1(wins, "addObject:", id, w_desk);
	scrs = mkd_arr();
	mkd_add(scrs, screen);
	mkd_assign(scrs_ptr, scrs);
	mkd_assign(cur_ptr, MSG1(id, CLS("NSIndexSet"),
	                         "indexSetWithIndex:", unsigned long, 0UL));
	mkd_assign(topo_ptr, make_topology(1001));
	free(*tg_ptr);
	*tg_ptr = targets;
	*tcnt_ptr = 1;
	free(*rev_ptr);
	*rev_ptr = reveals;
	*rcnt_ptr = 1;
	*running_ptr = YES;

	REQUIRE(mkd_panel_bg_update(bg, cfg, targets, 1, wins, NO, &err),
	        "background update succeeded");
	MV1(host, "adoptDesktop:", id, STR(desk_key));
	MV(host, "layoutPanels");
	pf = mkd_panel_bg_panel_frame(bg, 0);
	REQUIRE(CGRectGetWidth(pf) < sf.size.width,
	        "precondition: panel starts floating");

	/* 1. Simulate a stalled CADisplayLink during a floating->docked
	 * animation; advance virtual clock and fire watchdog synchronously
	 * with zero wall-clock wait. */
	virtual_clock_now = 1000.0;
	mkd_panel_host_set_clock(virtual_clock);
	stalled_dl_invalidated = 0;
	stalled_dl_paused = YES;
	dl = MID(MID((id)stalled_dl_class(), "alloc"), "init");
	mkd_assign(link_ptr, dl);
	CFRelease(dl);
	*docked_ptr = YES;
	*ticked_ptr = NO;
	*anim = (struct mkd_panel_motion){ 1.0, 0.0, virtual_clock_now };
	*move_ptr = YES;
	MV(host, "measure");
	virtual_clock_now += 0.5;
	mkd_panel_host_fire_floating_watchdog(host);
	pf = mkd_panel_bg_panel_frame(bg, 0);
	check_that(stalled_dl_invalidated >= 1 &&
	                   fabs(CGRectGetWidth(pf) - sf.size.width) < 1e-6,
	           "stalled display link is invalidated and docking settles "
	           "to full docked width via virtual clock in 0ms");
	mkd_panel_host_set_clock(NULL);

	/* 2. A move_only measure with settled docked target but stale
	 * presented floating pose must not skip layoutPanels. */
	*docked_ptr = NO;
	*anim = (struct mkd_panel_motion){ 1.0, 1.0, 0.0 };
	MV(host, "layoutPanels");
	pf = mkd_panel_bg_panel_frame(bg, 0);
	REQUIRE(CGRectGetWidth(pf) < sf.size.width && *presented_ptr == YES,
	        "precondition: floating pose presented");
	*docked_ptr = YES;
	*anim = (struct mkd_panel_motion){ 0.0, 0.0, 0.0 };
	*move_ptr = YES;
	MV(host, "measure");
	pf = mkd_panel_bg_panel_frame(bg, 0);
	check_that(fabs(CGRectGetWidth(pf) - sf.size.width) < 1e-6,
	           "move_measure lays out panel when presented pose disagrees "
	           "with settled docking target");

	*running_ptr = NO;
	if (*link_ptr) {
		MV(*link_ptr, "invalidate");
		mkd_assign(link_ptr, nil);
	}
	MV1(w_desk, "orderOut:", id, nil);
	MV(w_desk, "close");
	MV(wins, "removeAllObjects");
	mkd_panel_bg_clear(bg);
	CFRelease(host);
}

static void
test_bottom_fullscreen_invariants(const char *root)
{
	id screen = MID(CLS("NSScreen"), "mainScreen");
	id cfg, host, wins, scrs, cur, err = nil, w_desk, w_fs;
	struct mkd_panel_bg *bg;
	struct mkd_space_target *targets;
	struct mkd_panel_motion *bot_anim;
	double *reveals;
	CGRect sf, pf, wf;
	uint32_t display;
	Method ml_m, pb_m;
	IMP ml_orig = NULL, pb_orig = NULL;
	BOOL *running_ptr;
	id *topo_ptr, *wins_ptr, *scrs_ptr, *cur_ptr;
	struct mkd_space_target **tg_ptr;
	size_t *tcnt_ptr, *rcnt_ptr;
	double **rev_ptr;

	check_section("MKDPanelHost bottom fullscreen reveal invariants");
	if (!screen) {
		id list = mkd_screens();
		screen = mkd_count(list) ? mkd_at(list, 0) : nil;
	}
	REQUIRE(screen != nil, "No NSScreen available for bottom test");
	sf = mkd_frame(screen);
	display = mkd_screen_display(screen);

	cfg = mkd_dict();
	mkd_put(cfg, "thickness", mkd_integer(48));
	mkd_put(cfg, "location", STR("bottom"));
	mkd_put(cfg, "floating", mkd_boolean(1));
	mkd_put(cfg, "integrated", mkd_boolean(1));
	mkd_put(cfg, "opacityMode", STR("translucent"));
	mkd_put(cfg, "blurStrength", mkd_integer(0));
	mkd_put(cfg, "clock", mkd_boolean(0));
	mkd_put(cfg, "fullscreenReveal", mkd_boolean(1));

	stub_mouse_pt = CGPointMake(sf.origin.x + 10.0, sf.origin.y + 1.0);
	ml_m = class_getClassMethod((Class)CLS("NSEvent"),
	                            sel_registerName("mouseLocation"));
	pb_m = class_getClassMethod((Class)CLS("NSEvent"),
	                            sel_registerName("pressedMouseButtons"));
	if (ml_m)
		ml_orig = method_setImplementation(ml_m,
		                                   (IMP)stub_mouse_location);
	if (pb_m)
		pb_orig = method_setImplementation(pb_m,
		                                   (IMP)stub_pressed_buttons);

	host = MSG2(id, MID((id)mkd_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:", id, STR(root), id, cfg);
	REQUIRE(host != nil, "Failed to allocate bottom MKDPanelHost");

	running_ptr = host_field(host, "running");
	bot_anim = host_field(host, "bottom_reveal_motion");
	topo_ptr = host_field(host, "space_topology");
	wins_ptr = host_field(host, "windows");
	scrs_ptr = host_field(host, "screens");
	cur_ptr = host_field(host, "current_panels");
	tg_ptr = host_field(host, "space_targets");
	tcnt_ptr = host_field(host, "space_target_count");
	rev_ptr = host_field(host, "panel_reveals");
	rcnt_ptr = host_field(host, "panel_reveal_count");
	bg = *(struct mkd_panel_bg **)host_field(host, "background");
	REQUIRE(bg != NULL, "Bottom host background missing");

	targets = calloc(2, sizeof(*targets));
	REQUIRE(targets != NULL, "OOM");
	targets[0] = (struct mkd_space_target){ screen, sf,   display,
	                                         1001,   1001, 0 };
	targets[1] = (struct mkd_space_target){ screen, sf,   display,
	                                         2001,   2002, 1 };
	w_desk = make_panel_window(
		mkd_panel_bg_surface(cfg, screen, NO).window);
	w_fs = make_panel_window(
		mkd_panel_bg_surface(cfg, screen, YES).window);
	wins = *wins_ptr;
	MV(wins, "removeAllObjects");
	MV1(wins, "addObject:", id, w_desk);
	MV1(wins, "addObject:", id, w_fs);
	scrs = mkd_arr();
	mkd_add(scrs, screen);
	mkd_add(scrs, screen);
	mkd_assign(scrs_ptr, scrs);
	free(*tg_ptr);
	*tg_ptr = targets;
	*tcnt_ptr = 2;
	*running_ptr = YES;

	REQUIRE(mkd_panel_bg_update(bg, cfg, targets, 2, wins, NO, &err),
	        "bottom background updateWithConfig succeeded");

	mkd_assign(topo_ptr, make_topology(2001));
	cur = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           1UL);
	mkd_assign(cur_ptr, cur);
	reveals = calloc(2, sizeof(*reveals));
	REQUIRE(reveals != NULL, "OOM");
	*rev_ptr = reveals;
	*rcnt_ptr = 2;

	/* Frame 0 of bottom slide-in: reveal > 0 keeps fullscreen visible */
	*bot_anim =
		(struct mkd_panel_motion){ 0.0, 1.0, CACurrentMediaTime() };
	MV1(host, "bottomRevealFrame:", id, nil);
	check_that(MSG(BOOL, w_fs, "isVisible") == YES && reveals[1] > 0.0,
	           "bottomRevealFrame frame 0 shows fullscreen panel and sets "
	           "reveal > 0");

	/* Active bottom reveal survives non-move measure + layoutPanels */
	*bot_anim = (struct mkd_panel_motion){ 1.0, 1.0, 0.0 };
	MV1(host, "bottomRevealFrame:", id, nil);
	MV(host, "measure");
	pf = mkd_panel_bg_panel_frame(bg, 1);
	wf = mkd_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == YES && reveals[1] == 1.0 &&
	                   fabs(pf.origin.x) < 1e-6 &&
	                   fabs(pf.size.width - sf.size.width) < 1e-6 &&
	                   fabs(wf.origin.y - sf.origin.y) < 1.0,
	           "measure preserves active bottom fullscreen reveal with "
	           "pose=0 full-width docked frame");

	/* Target == 0 hides fullscreen cleanly and keeps it out on layout */
	*bot_anim = (struct mkd_panel_motion){ 0.0, 0.0, 0.0 };
	MV1(host, "bottomRevealFrame:", id, nil);
	MV(host, "layoutPanels");
	check_that(MSG(BOOL, w_fs, "isVisible") == NO && reveals[1] == 0.0,
	           "bottomRevealFrame target=0 hides fullscreen cleanly");

	/* Bottom fullscreen hover/hold/hide hysteresis via
	 * host_tick_bottom_reveal with mocked NSEvent + virtual clock. */
	{
		id *bot_link_ptr = host_field(host, "bottom_reveal_link");
		double thick = 48.0;

		virtual_clock_now = 2000.0;
		mkd_panel_host_set_clock(virtual_clock);

		/* Above trigger band (minY + 3): stays hidden. */
		stub_mouse_pt =
			CGPointMake(sf.origin.x + 10.0, sf.origin.y + 3.0);
		stub_pressed_mask = 0UL;
		mkd_panel_host_tick_bottom_reveal(host);
		check_that(bot_anim->target == 0.0 &&
		                   MSG(BOOL, w_fs, "isVisible") == NO,
		           "bottom hover above minY+2 does not trigger "
		           "reveal");

		/* At trigger edge (pt.y <= minY + 2): triggers reveal. */
		stub_mouse_pt =
			CGPointMake(sf.origin.x + 10.0, sf.origin.y + 2.0);
		mkd_panel_host_tick_bottom_reveal(host);
		check_that(bot_anim->target == 1.0 &&
		                   MSG(BOOL, w_fs, "isVisible") == YES &&
		                   reveals[1] > 0.0,
		           "bottom hover at pt.y <= minY+2 triggers reveal");
		virtual_clock_now += 0.5;
		MV1(host, "bottomRevealFrame:", id, nil);
		wf = mkd_frame(w_fs);
		check_that(reveals[1] == 1.0 &&
		                   MSG(BOOL, w_fs, "isVisible") == YES &&
		                   fabs(wf.origin.y - sf.origin.y) < 1.0,
		           "bottom reveal settles visible and pinned at "
		           "bottom edge");

		/* Inside hold band (minY + 2 < pt.y <= minY + thick + 16):
		 * stays revealed with buttons == 0. */
		stub_mouse_pt = CGPointMake(sf.origin.x + 10.0,
		                            sf.origin.y + thick + 16.0);
		stub_pressed_mask = 0UL;
		mkd_panel_host_tick_bottom_reveal(host);
		check_that(bot_anim->target == 1.0 &&
		                   MSG(BOOL, w_fs, "isVisible") == YES &&
		                   reveals[1] == 1.0,
		           "bottom pointer at minY+thickness+16 holds panel "
		           "revealed");

		/* Above hold band with buttons != 0 (dragging): stays held. */
		stub_mouse_pt = CGPointMake(sf.origin.x + 10.0,
		                            sf.origin.y + thick + 17.0);
		stub_pressed_mask = 1UL;
		mkd_panel_host_tick_bottom_reveal(host);
		check_that(bot_anim->target == 1.0 &&
		                   MSG(BOOL, w_fs, "isVisible") == YES &&
		                   reveals[1] == 1.0,
		           "bottom pointer above minY+thickness+16 with "
		           "buttons!=0 stays held while dragging");

		/* Above hold band with buttons == 0: hides cleanly. */
		stub_pressed_mask = 0UL;
		mkd_panel_host_tick_bottom_reveal(host);
		check_that(bot_anim->target == 0.0,
		           "bottom pointer above minY+thickness+16 with "
		           "buttons==0 retargets hide");
		virtual_clock_now += 0.5;
		MV1(host, "bottomRevealFrame:", id, nil);
		check_that(MSG(BOOL, w_fs, "isVisible") == NO &&
		                   reveals[1] == 0.0,
		           "bottom hide settles invisible with reveal==0");

		if (*bot_link_ptr) {
			MV(*bot_link_ptr, "invalidate");
			mkd_assign(bot_link_ptr, nil);
		}
		mkd_panel_host_set_clock(NULL);
		stub_pressed_mask = 0UL;
	}

	/* fullscreenReveal=0 clears active bottom reveal immediately on
	 * measure */
	*running_ptr = NO;
	MV(wins, "removeAllObjects");
	mkd_panel_bg_clear(bg);
	mkd_assign(cur_ptr, nil);
	CFRelease(host);

	mkd_put(cfg, "fullscreenReveal", mkd_boolean(0));
	host = MSG2(id, MID((id)mkd_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:", id, STR(root), id, cfg);
	REQUIRE(host != nil, "Failed to allocate bottom MKDPanelHost 2");
	running_ptr = host_field(host, "running");
	bot_anim = host_field(host, "bottom_reveal_motion");
	topo_ptr = host_field(host, "space_topology");
	wins_ptr = host_field(host, "windows");
	scrs_ptr = host_field(host, "screens");
	cur_ptr = host_field(host, "current_panels");
	tg_ptr = host_field(host, "space_targets");
	tcnt_ptr = host_field(host, "space_target_count");
	rev_ptr = host_field(host, "panel_reveals");
	rcnt_ptr = host_field(host, "panel_reveal_count");
	bg = *(struct mkd_panel_bg **)host_field(host, "background");
	REQUIRE(bg != NULL, "Bottom host 2 background missing");

	targets = calloc(2, sizeof(*targets));
	REQUIRE(targets != NULL, "OOM");
	targets[0] = (struct mkd_space_target){ screen, sf,   display,
	                                         1001,   1001, 0 };
	targets[1] = (struct mkd_space_target){ screen, sf,   display,
	                                         2001,   2002, 1 };
	wins = *wins_ptr;
	MV(wins, "removeAllObjects");
	MV1(wins, "addObject:", id, w_desk);
	MV1(wins, "addObject:", id, w_fs);
	scrs = mkd_arr();
	mkd_add(scrs, screen);
	mkd_add(scrs, screen);
	mkd_assign(scrs_ptr, scrs);
	free(*tg_ptr);
	*tg_ptr = targets;
	*tcnt_ptr = 2;
	*running_ptr = YES;
	REQUIRE(mkd_panel_bg_update(bg, cfg, targets, 2, wins, NO, &err),
	        "bottom background 2 updateWithConfig succeeded");
	mkd_assign(topo_ptr, make_topology(2001));
	cur = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           1UL);
	mkd_assign(cur_ptr, cur);
	reveals = calloc(2, sizeof(*reveals));
	REQUIRE(reveals != NULL, "OOM");
	*rev_ptr = reveals;
	*rcnt_ptr = 2;
	*bot_anim = (struct mkd_panel_motion){ 1.0, 1.0, 0.0 };
	MV1(host, "bottomRevealFrame:", id, nil);
	MV(host, "measure");
	check_that(MSG(BOOL, w_fs, "isVisible") == NO && reveals[1] == 0.0,
	           "fullscreenReveal=0 clears active bottom reveal on first "
	           "measure");

	check_that(
		MSG(long, w_desk, "windowNumber") == -1 &&
			MSG(long, w_fs, "windowNumber") == -1,
		"host invariant panels stay deferred with zero WindowServer "
		"windows");

	*running_ptr = NO;
	MV1(w_desk, "orderOut:", id, nil);
	MV1(w_fs, "orderOut:", id, nil);
	MV(w_desk, "close");
	MV(w_fs, "close");
	MV(wins, "removeAllObjects");
	mkd_panel_bg_clear(bg);
	mkd_assign(cur_ptr, nil);
	CFRelease(host);
	if (ml_m && ml_orig)
		method_setImplementation(ml_m, ml_orig);
	if (pb_m && pb_orig)
		method_setImplementation(pb_m, pb_orig);
}

static void
test_coverage_pass(void)
{
	struct mkd_coverage_pass pass = { 0 };
	const struct mkd_coverage_result *result;
	CGRect top = CGRectMake(0, 876, 1440, 24);
	CGRect shifted = CGRectOffset(top, 0, -1);
	id list = mkd_arr(), replacement = mkd_arr();
	size_t capacity = sizeof(pass.results) / sizeof(*pass.results), i;

	mkd_host_record_coverage(&pass, 1, top, list, 0);
	result = mkd_host_find_coverage(&pass, 1, top, list);
	CHECK(result && !result->covered);
	CHECK(!mkd_host_find_coverage(&pass, 2, top, list));
	CHECK(!mkd_host_find_coverage(&pass, 1, shifted, list));
	CHECK(!mkd_host_find_coverage(&pass, 1, top, replacement));
	for (i = 2; i <= capacity + 1; i++)
		mkd_host_record_coverage(&pass, i, top, list, 1);
	CHECK(pass.count == capacity);
	result = mkd_host_find_coverage(&pass, capacity, top, list);
	CHECK(result && result->covered);
	CHECK(!mkd_host_find_coverage(&pass, capacity + 1, top, list));
	pass.count = 0;
	CHECK(!mkd_host_find_coverage(&pass, 1, top, list));
}

static void
test_host_owners(void)
{
	struct mkd_host_state state = { 0 };
	struct mkd_status_layout layout = { UINT64_MAX, 30, 1, 0 };
	struct mkd_host_status_entry *entry;
	char msg[160];
	double end;
	int i;

	for (i = 1; i <= 32; i++) {
		mkd_host_status_register(&state, i);
		CHECK(mkd_host_menu_end_set(&state, i, i + 0.5));
	}
	CHECK(state.status_count == 32 && state.menu_count == 32);
	entry = &state.statuses[0];
	CHECK(!mkd_host_status_message(entry, layout, msg, 4));
	CHECK(mkd_host_status_message(entry, layout, msg, sizeof(msg)));
	CHECK(!strcmp(msg, "1 0.00 0.00 30.00 1 18446744073709551615 0"));
	/* Until delivery succeeds, the same layout must be retried. */
	CHECK(mkd_host_status_message(entry, layout, msg, sizeof(msg)));
	mkd_host_status_mark_sent(&state, 0, 1, layout);
	CHECK(!mkd_host_status_message(entry, layout, msg, sizeof(msg)));
	layout.visible = 0;
	CHECK(mkd_host_status_message(entry, layout, msg, sizeof(msg)));
	layout.visible = 1;
	layout.overview = 1;
	CHECK(mkd_host_status_message(entry, layout, msg, sizeof(msg)));
	layout.overview = 0;
	layout.thickness++;
	CHECK(mkd_host_status_message(entry, layout, msg, sizeof(msg)));
	layout.thickness--;
	layout.parent--;
	CHECK(mkd_host_status_message(entry, layout, msg, sizeof(msg)));
	layout.parent++;
	mkd_host_status_invalidate(&state, 1);
	CHECK(mkd_host_status_message(entry, layout, msg, sizeof(msg)));
	mkd_host_status_mark_sent(&state, 0, 1, layout);
	mkd_host_status_register(&state, 1);
	CHECK(state.status_count == 32 && !entry->valid);
	mkd_host_status_remove(&state, 1);
	mkd_host_status_mark_sent(&state, 0, 1, layout);
	CHECK(entry->pid == 2 && !entry->valid);
	CHECK(!mkd_host_menu_end_set(&state, 1, 1.5));
	CHECK(mkd_host_menu_end_erase(&state, 1));
	CHECK(!mkd_host_menu_end_erase(&state, 1));
	CHECK(mkd_host_menu_end_get(&state, 32, &end) && end == 32.5);
	mkd_host_state_clear(&state);
	CHECK(!state.menu_count && !state.status_count);
}

static void
test_tray_transfer_no_ghosting(void)
{
	id a = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	            CGRectMake(0, 0, 400, 48));
	id b = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	            CGRectMake(0, 0, 400, 48));
	id k1 = STR("tray/100/1"), k2 = STR("tray/100/2");
	id v1, v2, got1, got2, want;
	int round;

	check_section("Tray child transfer across Spaces prevents ghosting");
	v1 = mkd_panel_child(a, k1, ^id {
	  return mkd_ar(MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:",
		             CGRect, CGRectMake(0, 0, 30, 48)));
	});
	v2 = mkd_panel_child(a, k2, ^id {
	  return mkd_ar(MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:",
		             CGRect, CGRectMake(30, 0, 30, 48)));
	});
	check_that(mkd_count(MID(a, "subviews")) == 2 &&
	                   mkd_count(MID(b, "subviews")) == 0,
	           "initial primary holds exactly two tray children");
	for (round = 0; round < 5; round++) {
		id src = (round & 1) ? b : a;
		id dst = (round & 1) ? a : b;
		mkd_panel_transfer_children(src, dst, "tray/");
		got1 = mkd_panel_child(dst, k1, ^id {
		  return mkd_ar(MSG1(id, MID(CLS("NSView"), "alloc"),
			             "initWithFrame:", CGRect,
			             CGRectMake(0, 0, 30, 48)));
		});
		got2 = mkd_panel_child(dst, k2, ^id {
		  return mkd_ar(MSG1(id, MID(CLS("NSView"), "alloc"),
			             "initWithFrame:", CGRect,
			             CGRectMake(30, 0, 30, 48)));
		});
		check_that(got1 == v1 && got2 == v2 &&
		                   mkd_count(MID(dst, "subviews")) == 2 &&
		                   mkd_count(MID(src, "subviews")) == 0,
		           "transfer reuses the exact tray children with zero "
		           "duplicates");
	}
	want = MC("NSMutableSet", "set");
	mkd_panel_remove_children(b, want);
	check_that(mkd_count(MID(b, "subviews")) == 0,
	           "retiring transferred tray children removes every subview");
	CFRelease(a);
	CFRelease(b);
}

static void
test_cartesian_reveal_invariants(const char *root)
{
	static const double rev_vals[7] = {
		0.0, 0.25, 0.5, 1.0, -1.0, 2.0, NAN
	};
	id screen = MID(CLS("NSScreen"), "mainScreen");
	CGRect sf;
	uint32_t display;
	int edge, ok = 1;
	size_t checked = 0;

	check_section("Cartesian {desktop,fs} x {on,off} x {reveal} x {vis} x "
	              "{top,bottom} invariants");
	if (!screen) {
		id list = mkd_screens();
		screen = mkd_count(list) ? mkd_at(list, 0) : nil;
	}
	REQUIRE(screen != nil, "No NSScreen available for Cartesian sweep");
	sf = mkd_frame(screen);
	display = mkd_screen_display(screen);

	for (edge = 0; edge < 2; edge++) {
		id cfg = mkd_dict(), host, wins, scrs, w_desk, w_fs, err = nil;
		struct mkd_panel_bg *bg;
		struct mkd_space_target *targets;
		double *reveals;
		CGRect base_desk, base_fs;
		double fs_thick;
		BOOL *running_ptr;
		id *topo_ptr, *wins_ptr, *scrs_ptr, *cur_ptr;
		struct mkd_space_target **tg_ptr;
		size_t *tcnt_ptr, *rcnt_ptr;
		double **rev_ptr;
		int k;

		mkd_put(cfg, "thickness", mkd_integer(edge ? 48 : 28));
		mkd_put(cfg, "location", STR(edge ? "bottom" : "top"));
		mkd_put(cfg, "floating", mkd_boolean(1));
		mkd_put(cfg, "integrated", mkd_boolean(1));
		mkd_put(cfg, "opacityMode", STR("translucent"));
		mkd_put(cfg, "blurStrength", mkd_integer(0));
		mkd_put(cfg, "clock", mkd_boolean(0));
		mkd_put(cfg, "fullscreenReveal", mkd_boolean(1));

		host = MSG2(id, MID((id)mkd_panel_host_class(), "alloc"),
		            "initWithRoot:configuration:", id, STR(root), id,
		            cfg);
		REQUIRE(host != nil, "Failed to allocate Cartesian host");

		running_ptr = host_field(host, "running");
		topo_ptr = host_field(host, "space_topology");
		wins_ptr = host_field(host, "windows");
		scrs_ptr = host_field(host, "screens");
		cur_ptr = host_field(host, "current_panels");
		tg_ptr = host_field(host, "space_targets");
		tcnt_ptr = host_field(host, "space_target_count");
		rev_ptr = host_field(host, "panel_reveals");
		rcnt_ptr = host_field(host, "panel_reveal_count");
		bg = *(struct mkd_panel_bg **)host_field(host, "background");

		targets = calloc(2, sizeof(*targets));
		reveals = calloc(2, sizeof(*reveals));
		REQUIRE(targets && reveals, "OOM");
		targets[0] = (struct mkd_space_target){ screen, sf,   display,
		                                        1001,   1001, 0 };
		targets[1] = (struct mkd_space_target){ screen, sf,   display,
		                                        2001,   2002, 1 };
		w_desk = make_panel_window(
			mkd_panel_bg_surface(cfg, screen, NO).window);
		w_fs = make_panel_window(
			mkd_panel_bg_surface(cfg, screen, YES).window);
		wins = *wins_ptr;
		MV(wins, "removeAllObjects");
		MV1(wins, "addObject:", id, w_desk);
		MV1(wins, "addObject:", id, w_fs);
		scrs = mkd_arr();
		mkd_add(scrs, screen);
		mkd_add(scrs, screen);
		mkd_assign(scrs_ptr, scrs);
		free(*tg_ptr);
		*tg_ptr = targets;
		*tcnt_ptr = 2;
		*running_ptr = YES;
		REQUIRE(mkd_panel_bg_update(bg, cfg, targets, 2, wins, NO,
		                            &err),
		        "Cartesian background update succeeded");

		base_desk = mkd_panel_bg_base_frame(bg, 0);
		base_fs = mkd_panel_bg_base_frame(bg, 1);
		fs_thick = mkd_panel_bg_surface(cfg, screen, YES).thickness;

		for (k = 0; k < 64; k++) {
			int is_fs = (k / 32) & 1;
			int on_sp = (k / 16) & 1;
			int ridx = (k / 2) & 7;
			int was_vis = k & 1;
			int oob = (ridx == 7);
			double rv = oob ? 0.0 : rev_vals[ridx];
			uint64_t act_p = (is_fs ^ on_sp) ? 1001ULL : 2001ULL;
			id w = is_fs ? w_fs : w_desk;
			CGRect wf, pf;

			mkd_assign(topo_ptr, make_topology(act_p));
			if (oob) {
				*rev_ptr = NULL;
				*rcnt_ptr = 0;
			} else {
				reveals[0] = rv;
				reveals[1] = rv;
				*rev_ptr = reveals;
				*rcnt_ptr = 2;
			}
			if (was_vis)
				MV(w, "orderFrontRegardless");
			else
				MV1(w, "orderOut:", id, nil);
			MV(host, "layoutPanels");
			wf = mkd_frame(w);
			if (!is_fs) {
				ok &= (MSG(BOOL, w, "isVisible") == YES);
				ok &= CGRectEqualToRect(wf, base_desk);
				if (!oob)
					ok &= (reveals[0] == 1.0);
			} else {
				int want = on_sp && !oob && isfinite(rv) &&
				           rv > 0.0;
				double cl =
					want ? fmin(fmax(rv, 0.0), 1.0) : 0.0;
				double sgn = edge ? -1.0 : 1.0;
				double dy = sgn * round((1.0 - cl) * fs_thick);

				pf = mkd_panel_bg_panel_frame(bg, 1);
				ok &= (fabs(pf.origin.x) < 1e-6);
				ok &= (fabs(pf.size.width - sf.size.width) <
				       1e-6);
				ok &= (MSG(BOOL, w, "isVisible") ==
				       (want ? YES : NO));
				if (!on_sp && !oob)
					ok &= (reveals[1] == 0.0);
				if (want)
					ok &= (fabs((wf.origin.y -
					             base_fs.origin.y) -
					            dy) < 1e-6);
			}
			checked++;
		}

		*rev_ptr = reveals;
		*rcnt_ptr = 2;
		*running_ptr = NO;
		MV1(w_desk, "orderOut:", id, nil);
		MV1(w_fs, "orderOut:", id, nil);
		MV(w_desk, "close");
		MV(w_fs, "close");
		MV(wins, "removeAllObjects");
		mkd_panel_bg_clear(bg);
		mkd_assign(cur_ptr, nil);
		CFRelease(host);
	}
	check_that(ok && checked == 128,
	           "All 128 Cartesian {desktop,fs}x{on,off}x{reveal}x{vis}x"
	           "{top,bottom} states satisfy universal invariants");
}

struct fs_dock_fix_data {
	id fixture;
};

static Class fs_dock_fix_cls;
static ptrdiff_t fs_dock_fix_off;

static struct fs_dock_fix_data *
fs_dock_fix_state(id self)
{
	return (struct fs_dock_fix_data *)((char *)self + fs_dock_fix_off);
}

static void
fs_dock_fix_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, mkd_dock_items_class() };

	mkd_assign(&fs_dock_fix_state(self)->fixture, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
fs_dock_fix_snapshot(id self, SEL cmd)
{
	(void)cmd;
	return fs_dock_fix_state(self)->fixture;
}

static Class
ensure_fs_dock_fixture(void)
{
	Class type;

	if (fs_dock_fix_cls)
		return fs_dock_fix_cls;
	type = mkd_class_allocate(mkd_dock_items_class(), "FSInvDockFixture_",
	                          &fs_dock_fix_cls);
	CHECK(type != Nil);
	CHECK(mkd_class_ivar(type, "data", sizeof(struct fs_dock_fix_data),
	                     "{FSInvDockFixture=}"));
	CHECK(mkd_class_method(type, "dealloc", (IMP)fs_dock_fix_dealloc,
	                       NULL));
	CHECK(mkd_class_method(type, "snapshot", (IMP)fs_dock_fix_snapshot,
	                       "@@:"));
	objc_registerClassPair(type);
	fs_dock_fix_off =
		ivar_getOffset(class_getInstanceVariable(type, "data"));
	fs_dock_fix_cls = type;
	return type;
}

static id
make_fs_dock_model(void)
{
	id model = MID((id)ensure_fs_dock_fixture(), "new");
	id item = mkd_dict();
	id url = STR("file:///Applications/FullscreenFixture.app");
	id arr;

	mkd_put(item, "id", url);
	mkd_put(item, "url", url);
	mkd_put(item, "role", STR("application"));
	mkd_put(item, "label", STR("Fixture app"));
	mkd_put(item, "active", mkd_boolean(1));
	mkd_put(item, "running", mkd_boolean(1));
	arr = MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, &item,
	           unsigned long, 1UL);
	mkd_assign(&fs_dock_fix_state(model)->fixture, arr);
	MV(model, "refresh");
	return MID(model, "autorelease");
}

static id
make_preview_panel_window(CGRect frame, const struct mkd_space_target *target,
                          const char *root, id cfg, id model, BOOL mirror,
                          id *comp_out, id *view_out)
{
	id win = make_panel_window(frame);
	id clip = MID(win, "contentView");
	id comp = mkd_at(MID(clip, "subviews"), 0);
	id view = MSG3(id, MID((id)mkd_panel_preview_class(), "alloc"),
	               "initWithRoot:model:mirror:", id, STR(root), id, model,
	               BOOL, mirror);
	id body_cfg = MID(cfg, "mutableCopy");

	mkd_space_bind(win, target);
	MV1(view, "setWantsLayer:", BOOL, YES);
	MV1(view, "setDrawsChrome:", BOOL, YES);
	MV1(view, "setDrawsBackground:", BOOL, NO);
	MV1(view, "setFrame:", CGRect, mkd_bounds(comp));
	mkd_put(body_cfg, "floating", mkd_boolean(0));
	MV1(view, "setSurfaceConfiguration:", id, body_cfg);
	CFRelease(body_cfg);
	MV1(comp, "addSubview:", id, view);
	MV(view, "start");
	if (comp_out)
		*comp_out = comp;
	if (view_out)
		*view_out = view;
	CFRelease(view);
	return win;
}

static unsigned long
count_tray_views(id comp)
{
	Class rv_cls = mkd_tray_item_view_class();
	id subs = comp ? MID(comp, "subviews") : nil;
	unsigned long i, n = mkd_count(subs), count = 0;

	for (i = 0; i < n; i++)
		if (object_getClass(mkd_at(subs, i)) == rv_cls)
			count++;
	return count;
}

static id
hit_test_in_window(id win, id child, CGPoint local_pt)
{
	id cv = MID(win, "contentView");
	id sup = cv ? MID(cv, "superview") : nil;
	CGPoint wpt = MSG2(CGPoint, child, "convertPoint:toView:", CGPoint,
	                   local_pt, id, nil);
	CGPoint hpt =
		sup ? MSG2(CGPoint, sup, "convertPoint:fromView:", CGPoint,
		           wpt, id, nil) :
		      wpt;

	return cv ? MSG1(id, cv, "hitTest:", CGPoint, hpt) : nil;
}

static id
make_mock_tray_surfaces(void)
{
	id r_item = mkd_dict(), a_item = mkd_dict(), list = mkd_arr();

	mkd_put(r_item, "window", mkd_integer(777));
	mkd_put(r_item, "length", mkd_integer(28));
	mkd_put(r_item, "raster", mkd_boolean(1));
	mkd_put(r_item, "interactive", mkd_boolean(1));
	mkd_put(r_item, "position", mkd_integer(100));
	mkd_add(list, r_item);

	mkd_put(a_item, "window", mkd_integer(778));
	mkd_put(a_item, "length", mkd_integer(28));
	mkd_put(a_item, "applet", STR("wifi"));
	mkd_put(a_item, "interactive", mkd_boolean(1));
	mkd_put(a_item, "position", mkd_integer(200));
	mkd_add(list, a_item);
	return list;
}

static void
test_fullscreen_tray_interactive_transfer(const char *root)
{
	static const struct {
		const char *label;
		const char *location;
		int floating;
		int bottom;
	} cases[3] = {
		{ "top attached", "top", 0, 0 },
		{ "top floating", "top", 1, 0 },
		{ "bottom", "bottom", 0, 1 },
	};
	id screen = MID(CLS("NSScreen"), "mainScreen");
	CGRect sf;
	uint32_t display;
	char desk_key[48];
	int ci;

	check_section(
		"Fullscreen reveal primary transfer for tray & task clicks");
	if (!screen) {
		id list = mkd_screens();
		screen = mkd_count(list) ? mkd_at(list, 0) : nil;
	}
	REQUIRE(screen != nil, "No NSScreen available for transfer test");
	sf = mkd_frame(screen);
	display = mkd_screen_display(screen);
	snprintf(desk_key, sizeof(desk_key), "%u:1001", (unsigned)display);

	for (ci = 0; ci < 3; ci++) {
		id cfg = mkd_dict(), host, model, wins, scrs, cur, err = nil;
		id w_desk, w_fs, comp_desk = nil, comp_fs = nil;
		id v_desk = nil, v_fs = nil;
		id t777, t778, orig_t777, orig_t778, ta, orig_ta;
		id hit_777, hit_778, hit_ta;
		struct mkd_panel_bg *bg;
		struct mkd_host_state *hs;
		struct mkd_space_target *targets;
		double *reveals, tray_right, max_x;
		CGRect cb, f777, f778, taf;
		CGPoint c777, c778, cta;
		BOOL *running_ptr, *src_def_ptr, *inp_def_ptr;
		id *topo_ptr, *wins_ptr, *scrs_ptr, *cur_ptr;
		id *model_ptr, *tray_surf_ptr, *bot_link_ptr;
		struct mkd_space_target **tg_ptr;
		size_t *tcnt_ptr, *rcnt_ptr;
		double **rev_ptr;
		struct mkd_panel_motion *bot_anim;
		Method ml_m = NULL, pb_m = NULL;
		IMP ml_orig = NULL, pb_orig = NULL;
		char msg[160];

		mkd_put(cfg, "thickness", mkd_integer(48));
		mkd_put(cfg, "location", STR(cases[ci].location));
		mkd_put(cfg, "floating", mkd_boolean(cases[ci].floating));
		mkd_put(cfg, "integrated", mkd_boolean(1));
		mkd_put(cfg, "opacityMode", STR("translucent"));
		mkd_put(cfg, "blurStrength", mkd_integer(0));
		mkd_put(cfg, "clock", mkd_boolean(0));
		if (cases[ci].bottom)
			mkd_put(cfg, "fullscreenReveal", mkd_boolean(1));

		host = MSG2(id, MID((id)mkd_panel_host_class(), "alloc"),
		            "initWithRoot:configuration:", id, STR(root), id,
		            cfg);
		REQUIRE(host != nil, "Failed to allocate transfer host");

		running_ptr = host_field(host, "running");
		src_def_ptr = host_field(host, "source_layouts_deferred");
		inp_def_ptr = host_field(host, "input_regions_deferred");
		topo_ptr = host_field(host, "space_topology");
		wins_ptr = host_field(host, "windows");
		scrs_ptr = host_field(host, "screens");
		cur_ptr = host_field(host, "current_panels");
		tg_ptr = host_field(host, "space_targets");
		tcnt_ptr = host_field(host, "space_target_count");
		rev_ptr = host_field(host, "panel_reveals");
		rcnt_ptr = host_field(host, "panel_reveal_count");
		model_ptr = host_field(host, "model");
		tray_surf_ptr = host_field(host, "tray_surfaces");
		bot_link_ptr = host_field(host, "bottom_reveal_link");
		bot_anim = host_field(host, "bottom_reveal_motion");
		hs = host_field(host, "host_state");
		bg = *(struct mkd_panel_bg **)host_field(host, "background");
		REQUIRE(bg != NULL && hs != NULL &&
		                host_field(host, "source_layouts") != NULL,
		        "Transfer host fields available");

		model = make_fs_dock_model();
		mkd_assign(model_ptr, model);
		mkd_host_status_register(hs, 4242);
		MV2(*tray_surf_ptr, "setObject:forKey:", id,
		    make_mock_tray_surfaces(), id, mkd_integer(4242));

		targets = calloc(2, sizeof(*targets));
		reveals = calloc(2, sizeof(*reveals));
		REQUIRE(targets && reveals, "OOM");
		targets[0] = (struct mkd_space_target){ screen, sf,   display,
		                                        1001,   1001, 0 };
		targets[1] = (struct mkd_space_target){ screen, sf,   display,
		                                        2001,   2002, 1 };
		reveals[0] = 1.0;
		reveals[1] = 0.0;

		w_desk = make_preview_panel_window(
			mkd_panel_bg_surface(cfg, screen, NO).window,
			&targets[0], root, cfg, model, NO, &comp_desk,
			&v_desk);
		w_fs = make_preview_panel_window(
			mkd_panel_bg_surface(cfg, screen, YES).window,
			&targets[1], root, cfg, model, YES, &comp_fs, &v_fs);

		wins = *wins_ptr;
		MV(wins, "removeAllObjects");
		MV1(wins, "addObject:", id, w_desk);
		MV1(wins, "addObject:", id, w_fs);
		scrs = mkd_arr();
		mkd_add(scrs, screen);
		mkd_add(scrs, screen);
		mkd_assign(scrs_ptr, scrs);
		free(*tg_ptr);
		*tg_ptr = targets;
		*tcnt_ptr = 2;
		free(*rev_ptr);
		*rev_ptr = reveals;
		*rcnt_ptr = 2;
		*running_ptr = YES;

		REQUIRE(mkd_panel_bg_update(bg, cfg, targets, 2, wins, NO,
		                            &err),
		        "transfer background update succeeded");

		/* 1. Start on Desktop Space A (reveal={1.0, 0.0}). */
		mkd_assign(topo_ptr, make_topology(1001));
		cur = MSG1(id, CLS("NSIndexSet"),
		           "indexSetWithIndex:", unsigned long, 0UL);
		mkd_assign(cur_ptr, cur);
		MV1(host, "adoptDesktop:", id, STR(desk_key));
		MV(host, "layoutPanels");

		orig_t777 =
			mkd_panel_child(comp_desk, STR("tray/4242/777"), NULL);
		orig_t778 =
			mkd_panel_child(comp_desk, STR("tray/4242/778"), NULL);
		orig_ta = MID(v_desk, "iconTaskManager");
		snprintf(msg, sizeof(msg),
		         "[%s] desktop starts primary with both tray views & "
		         "task manager",
		         cases[ci].label);
		check_that(!mkd_panel_preview_is_mirror(v_desk) &&
		                   mkd_panel_preview_is_mirror(v_fs) &&
		                   orig_t777 != nil && orig_t778 != nil &&
		                   count_tray_views(comp_desk) == 2 &&
		                   count_tray_views(comp_fs) == 0 &&
		                   orig_ta != nil &&
		                   MID(v_fs, "iconTaskManager") == nil,
		           msg);

		/* 2. Switch to hidden Fullscreen Space B (reveal={1.0, 0.0}).
		 */
		mkd_assign(topo_ptr, make_topology(2001));
		cur = MSG1(id, CLS("NSIndexSet"),
		           "indexSetWithIndex:", unsigned long, 1UL);
		mkd_assign(cur_ptr, cur);
		reveals[0] = 1.0;
		reveals[1] = 0.0;
		MV(host, "layoutPanels");

		snprintf(msg, sizeof(msg),
		         "[%s] hidden fullscreen Space B keeps w_fs mirror & "
		         "w_desk interactive",
		         cases[ci].label);
		check_that(MSG(BOOL, w_fs, "isVisible") == NO &&
		                   mkd_panel_preview_is_mirror(v_fs) &&
		                   !mkd_panel_preview_is_mirror(v_desk) &&
		                   count_tray_views(comp_desk) == 2 &&
		                   count_tray_views(comp_fs) == 0 &&
		                   MID(v_desk, "iconTaskManager") == orig_ta &&
		                   MID(v_fs, "iconTaskManager") == nil,
		           msg);

		/* 3. Reveal Fullscreen Space B WITHOUT calling layoutPanels or
		 * measure afterward. */
		if (!cases[ci].bottom) {
			mkd_panel_host_set_reveal_reader(mock_reveal_reader);
			mock_reveal_val = 0.25;
			MV1(host, "revealSpace:", uint64_t, 2002ULL);
			snprintf(msg, sizeof(msg),
			         "[%s] reveal 0.25 promotes w_fs immediately "
			         "and defers source layouts",
			         cases[ci].label);
			check_that(
				MSG(BOOL, w_fs, "isVisible") == YES &&
					!mkd_panel_preview_is_mirror(v_fs) &&
					mkd_panel_preview_is_mirror(v_desk) &&
					*src_def_ptr == YES,
				msg);

			mock_reveal_val = 1.0;
			MV1(host, "revealSpace:", uint64_t, 2002ULL);
			mkd_panel_host_set_reveal_reader(NULL);
		} else {
			virtual_clock_now = 3000.0;
			mkd_panel_host_set_clock(virtual_clock);
			stub_mouse_pt = CGPointMake(sf.origin.x + 10.0,
			                            sf.origin.y + 1.0);
			stub_pressed_mask = 0UL;
			ml_m = class_getClassMethod(
				(Class)CLS("NSEvent"),
				sel_registerName("mouseLocation"));
			pb_m = class_getClassMethod(
				(Class)CLS("NSEvent"),
				sel_registerName("pressedMouseButtons"));
			if (ml_m)
				ml_orig = method_setImplementation(
					ml_m, (IMP)stub_mouse_location);
			if (pb_m)
				pb_orig = method_setImplementation(
					pb_m, (IMP)stub_pressed_buttons);
			mkd_panel_host_tick_bottom_reveal(host);
			virtual_clock_now += 0.5;
			MV1(host, "bottomRevealFrame:", id, nil);
		}

		/* 4. Assert full interactivity on revealed Space B. */
		t777 = mkd_panel_child(comp_fs, STR("tray/4242/777"), NULL);
		t778 = mkd_panel_child(comp_fs, STR("tray/4242/778"), NULL);
		ta = MID(v_fs, "iconTaskManager");
		cb = mkd_bounds(comp_fs);
		f777 = t777 ? mkd_frame(t777) : CGRectZero;
		f778 = t778 ? mkd_frame(t778) : CGRectZero;
		taf = ta ? mkd_frame(ta) : CGRectZero;
		tray_right = MD(v_fs, "trayRight");
		max_x = fmax(CGRectGetMaxX(f777), CGRectGetMaxX(f778));
		c777 = t777 ? CGPointMake(CGRectGetMidX(mkd_bounds(t777)),
		                          CGRectGetMidY(mkd_bounds(t777))) :
		              CGPointZero;
		c778 = t778 ? CGPointMake(CGRectGetMidX(mkd_bounds(t778)),
		                          CGRectGetMidY(mkd_bounds(t778))) :
		              CGPointZero;
		cta = ta ? CGPointMake(CGRectGetMidX(mkd_bounds(ta)),
		                       CGRectGetMidY(mkd_bounds(ta))) :
		           CGPointZero;
		hit_777 = t777 ? hit_test_in_window(w_fs, t777, c777) : nil;
		hit_778 = t778 ? hit_test_in_window(w_fs, t778, c778) : nil;
		hit_ta = ta ? hit_test_in_window(w_fs, ta, cta) : nil;

		snprintf(msg, sizeof(msg),
		         "[%s] revealed Space B owns & hit-tests both tray "
		         "items aligned to trayRight",
		         cases[ci].label);
		check_that(MSG(BOOL, w_fs, "isVisible") == YES &&
		                   !mkd_panel_preview_is_mirror(v_fs) &&
		                   mkd_panel_preview_is_mirror(v_desk) &&
		                   t777 == orig_t777 && t778 == orig_t778 &&
		                   count_tray_views(comp_fs) == 2 &&
		                   count_tray_views(comp_desk) == 0 &&
		                   !CGRectIsEmpty(f777) &&
		                   !CGRectIsEmpty(f778) &&
		                   CGRectContainsRect(cb, f777) &&
		                   CGRectContainsRect(cb, f778) &&
		                   max_x <= tray_right + 1e-6 &&
		                   fabs(tray_right - max_x) <= 8.0 &&
		                   hit_777 == t777 && hit_778 == t778,
		           msg);

		snprintf(msg, sizeof(msg),
		         "[%s] revealed Space B owns & hit-tests "
		         "MKDIconTaskManager",
		         cases[ci].label);
		check_that(ta == orig_ta &&
		                   MID(v_desk, "iconTaskManager") == nil &&
		                   MID(ta, "superview") == v_fs &&
		                   !CGRectIsEmpty(taf) && hit_ta != nil &&
		                   (hit_ta == ta ||
		                    MSG1(BOOL, hit_ta, "isDescendantOf:", id,
		                         ta)),
		           msg);

		snprintf(msg, sizeof(msg),
		         "[%s] settled Space B flushes deferred flags and "
		         "keeps finite popup edge",
		         cases[ci].label);
		check_that(*src_def_ptr == NO && *inp_def_ptr == NO &&
		                   isfinite(mkd_panel_popup_edge(w_fs)),
		           msg);

		/* 5. Round-trip back to Desktop Space A. */
		if (cases[ci].bottom) {
			if (*bot_link_ptr) {
				MV(*bot_link_ptr, "invalidate");
				mkd_assign(bot_link_ptr, nil);
			}
			*bot_anim = (struct mkd_panel_motion){ 0.0, 0.0, 0.0 };
			mkd_panel_host_set_clock(NULL);
			if (ml_m && ml_orig)
				method_setImplementation(ml_m, ml_orig);
			if (pb_m && pb_orig)
				method_setImplementation(pb_m, pb_orig);
		}
		mkd_assign(topo_ptr, make_topology(1001));
		cur = MSG1(id, CLS("NSIndexSet"),
		           "indexSetWithIndex:", unsigned long, 0UL);
		mkd_assign(cur_ptr, cur);
		reveals[0] = 1.0;
		reveals[1] = 0.0;
		MV(host, "layoutPanels");

		t777 = mkd_panel_child(comp_desk, STR("tray/4242/777"), NULL);
		t778 = mkd_panel_child(comp_desk, STR("tray/4242/778"), NULL);
		ta = MID(v_desk, "iconTaskManager");
		c777 = t777 ? CGPointMake(CGRectGetMidX(mkd_bounds(t777)),
		                          CGRectGetMidY(mkd_bounds(t777))) :
		              CGPointZero;
		c778 = t778 ? CGPointMake(CGRectGetMidX(mkd_bounds(t778)),
		                          CGRectGetMidY(mkd_bounds(t778))) :
		              CGPointZero;
		cta = ta ? CGPointMake(CGRectGetMidX(mkd_bounds(ta)),
		                       CGRectGetMidY(mkd_bounds(ta))) :
		           CGPointZero;
		hit_777 = t777 ? hit_test_in_window(w_desk, t777, c777) : nil;
		hit_778 = t778 ? hit_test_in_window(w_desk, t778, c778) : nil;
		hit_ta = ta ? hit_test_in_window(w_desk, ta, cta) : nil;

		snprintf(msg, sizeof(msg),
		         "[%s] round-trip back to Desktop Space A restores "
		         "tray & task manager with zero duplicates",
		         cases[ci].label);
		check_that(!mkd_panel_preview_is_mirror(v_desk) &&
		                   mkd_panel_preview_is_mirror(v_fs) &&
		                   t777 == orig_t777 && t778 == orig_t778 &&
		                   count_tray_views(comp_desk) == 2 &&
		                   count_tray_views(comp_fs) == 0 &&
		                   ta == orig_ta &&
		                   MID(v_fs, "iconTaskManager") == nil &&
		                   hit_777 == t777 && hit_778 == t778 &&
		                   hit_ta != nil &&
		                   (hit_ta == ta ||
		                    MSG1(BOOL, hit_ta, "isDescendantOf:", id,
		                         ta)) &&
		                   MSG(long, w_desk, "windowNumber") == -1 &&
		                   MSG(long, w_fs, "windowNumber") == -1,
		           msg);

		*running_ptr = NO;
		MV(v_desk, "stop");
		MV(v_fs, "stop");
		MV1(w_desk, "orderOut:", id, nil);
		MV1(w_fs, "orderOut:", id, nil);
		MV(w_desk, "close");
		MV(w_fs, "close");
		MV(wins, "removeAllObjects");
		mkd_panel_bg_clear(bg);
		mkd_assign(cur_ptr, nil);
		CFRelease(host);
	}
}

static int
run_fullscreen_invariants(const char *root)
{
	test_host_owners();
	test_coverage_pass();
	test_host_poses_invariant();
	test_target_selection();
	test_space_fronts();
	test_space_targets_equal_invariant();
	test_space_reveal_default_error_reset();
	test_tray_transfer_no_ghosting();
	test_panel_host_invariants(root);
	test_top_fullscreen_reveal_fsm(root);
	test_stalled_docking_recovery(root);
	test_bottom_fullscreen_invariants(root);
	test_cartesian_reveal_invariants(root);
	test_fullscreen_tray_interactive_transfer(root);
	mkd_panel_host_set_reveal_reader(NULL);
	mkd_panel_host_set_clock(NULL);
	return check_finish("fullscreen-invariants");
}

int
test_fullscreen_invariants(const char *root)
{
	void *pool = objc_autoreleasePoolPush();
	int rc = run_fullscreen_invariants(root ? root : ".");

	objc_autoreleasePoolPop(pool);
	return rc;
}

__attribute__((weak)) int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	const char *root = argc > 1 ? argv[1] : ".";
	id app = MID(CLS("NSApplication"), "sharedApplication");
	int rc;

	MSG1(BOOL, app, "setActivationPolicy:", long, 2L);
	rc = run_fullscreen_invariants(root);
	objc_autoreleasePoolPop(pool);
	return rc;
}
