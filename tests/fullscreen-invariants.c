#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <QuartzCore/QuartzCore.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "helpers.h"

#include "../src/objc.h"
#include "../src/menubar/panel-geometry.h"
#include "../src/menubar/spaces.h"
#include "../src/menubar/surface.h"
#include "../src/menubar/panel-background.h"
#include "../src/panel/docking.h"
#include "../src/panel/host-state.h"
#include "../src/panel/panel-host.h"
#include "../src/panel/space-fronts.h"
#include "../src/panel/space-state.h"

extern double CACurrentMediaTime(void);
extern id NSRunLoopCommonModes;

static CGPoint stub_mouse_pt;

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
	return 0UL;
}

static AXError
stub_ax_copy(AXUIElementRef el, CFStringRef attr, CFTypeRef *out)
{
	(void)el, (void)attr, (void)out;
	return kAXErrorFailure;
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
	void *field = mak4_panel_host_field(host, name);

	CHECK(field != NULL);
	return field;
}

static id
make_topology(uint64_t current_parent)
{
	id cur = mak4_dict();
	id disp = mak4_dict();
	id arr;

	mak4_put(cur, "id64", mak4_u64(current_parent));
	mak4_put(disp, "Display Identifier", STR("Main"));
	mak4_put(disp, "Current Space", cur);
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
		                             "MAK4OffscreenHostPanel", 0);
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
	MV1(clip, "setWantsLayer:", BOOL, YES);
	MV1(comp, "setIdentifier:", id, STR("mak4.panel-body"));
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
	struct mak4_docking dock = { 0 };
	struct mak4_space_target targets[2];
	struct mak4_panel_motion settled = { 1.0, 1.0, 0.0 };
	struct mak4_panel_motion animating = { 0.5, 1.0, 100.0 };
	double out[2] = { -1.0, -1.0 };
	char key0[48];

	check_section("mak4_host_poses fullscreen invariant");
	memset(targets, 0, sizeof(targets));
	targets[0].display = 1;
	targets[0].parent = 1001;
	targets[0].space = 1001;
	targets[0].fullscreen = 0;
	targets[1].display = 1;
	targets[1].parent = 2001;
	targets[1].space = 2002;
	targets[1].fullscreen = 1;

	mak4_host_poses(&dock, targets, 2, settled, 100.0, 1, out);
	check_that(out[0] == 1.0 && out[1] == 0.0,
	           "floating=1 settled emits 1.0 for desktop and 0.0 for "
	           "fullscreen");

	mak4_docking_adopt(&dock, "");
	mak4_host_poses(&dock, targets, 2, animating, 100.05, 1, out);
	check_that(out[1] == 0.0,
	           "floating=1 animating with desktop=\"\" emits 0.0 for "
	           "fullscreen");

	mak4_space_key(&targets[0], key0);
	mak4_docking_adopt(&dock, key0);
	mak4_host_poses(&dock, targets, 2, animating, 100.05, 1, out);
	check_that(fabs(out[0] - mak4_panel_motion_value(animating, 100.05)) <
	                           1e-9 &&
	                   out[1] == 0.0,
	           "active desktop animates while fullscreen stays strictly "
	           "0.0");

	mak4_docking_clear(&dock);
}

static void
test_target_selection(void)
{
	id topology = make_topology(12), display = mak4_at(topology, 0);
	id spaces = mak4_arr(), wall = mak4_dict();
	struct mak4_space_target bounded[2] = { 0 }, *targets;
	size_t i, total, count;
	BOOL deferred = NO;

	mak4_put(display, "Spaces", spaces);
	mak4_put(wall, "type", mak4_integer(6));
	mak4_put(wall, "id64", mak4_u64(1012));
	for (i = 1; i <= 17; i++) {
		id space = mak4_dict();

		mak4_put(space, "id64", mak4_u64(i));
		if (i == 12) {
			mak4_put(space, "type", mak4_integer(4));
			mak4_put(space, "WallSpace", wall);
		}
		mak4_add(spaces, space);
	}
	bounded[1].space = UINT64_MAX;
	total = mak4_space_targets(topology, bounded, 1);
	CHECK(total >= 17 && total % 17 == 0);
	CHECK(bounded[0].space == 1 && bounded[1].space == UINT64_MAX);
	targets = mak4_space_copy_targets(topology, &count, NO, &deferred);
	CHECK(targets && !deferred && count == total);
	for (i = 0; i < count; i++)
		CHECK(targets[i].parent == i % 17 + 1);
	free(targets);

	targets = mak4_space_copy_targets(topology, &count, YES, &deferred);
	CHECK(targets && deferred && count == total / 17);
	for (i = 0; i < count; i++) {
		CHECK(targets[i].fullscreen && targets[i].space == 1012);
		CHECK(targets[i].parent == 12 &&
		      mak4_space_current(&targets[i], topology));
	}
	free(targets);
	mak4_del(display, STR("Current Space"));
	targets = mak4_space_copy_targets(topology, &count, YES, &deferred);
	CHECK(targets && !deferred && count == total);
	free(targets);
	MV(spaces, "removeAllObjects");
	CHECK(!mak4_space_copy_targets(topology, &count, YES, &deferred));
	CHECK(!count && !deferred);
}

static void
test_space_fronts(void)
{
	struct mak4_space_state state = { 0 }, seeded = { 0 };
	struct mak4_space_target target = { .display = 9,
	                                    .parent = 7,
	                                    .space = 7 };

	mak4_space_set_front(&state, "9:7", 101);
	mak4_space_seed_fronts(&state, nil, &target, 1);
	CHECK(mak4_space_front(&state, "9:7") == 101);
	mak4_space_set_front(&seeded, "9:7", 102);
	mak4_space_set_front(&seeded, "9:8", 103);
	CHECK(mak4_space_merge_fronts(&state, &seeded));
	CHECK(!mak4_space_merge_fronts(&state, &seeded));
	CHECK(mak4_space_select_owner(&state, "9:7", 104) == 101);
	CHECK(mak4_space_select_owner(&state, "9:8", 104) == 103);
	mak4_space_forget_pid(&state, 101);
	CHECK(!mak4_space_owner(&state, "9:7") &&
	      !mak4_space_front(&state, "9:7"));
	CHECK(mak4_space_select_owner(&state, "9:7", 104) == 104);
	CHECK(mak4_space_owner(&state, "9:8") == 103);
	mak4_space_clear(&state);
	mak4_space_clear(&seeded);
}

static void
test_space_targets_equal_invariant(void)
{
	struct mak4_space_target a, b;

	check_section("mak4_space_targets_equal fullscreen & parent checks");
	memset(&a, 0, sizeof(a));
	a.display = 1;
	a.parent = 1001;
	a.space = 1001;
	a.fullscreen = 0;
	b = a;
	check_that(mak4_space_targets_equal(&a, 1, &b, 1) == 1,
	           "identical targets compare equal");

	b.fullscreen = 1;
	check_that(mak4_space_targets_equal(&a, 1, &b, 1) == 0,
	           "flipping fullscreen with same (display, space) returns 0");

	b = a;
	b.parent = 1002;
	check_that(mak4_space_targets_equal(&a, 1, &b, 1) == 0,
	           "changing parent with same (display, space) returns 0");
}

static void
test_space_reveal_default_error_reset(void)
{
	struct mak4_space_state st = { 0 };
	double r1, r2, r3;

	check_section("mak4_space_reveal_default error reset on failed ref=1");
	r1 = mak4_space_reveal_default(&st, "1:0", 0, 0, 1.0);
	check_that(r1 == 1.0,
	           "initial call with unreadable space uses fallback 1.0");
	r2 = mak4_space_reveal_default(&st, "1:0", 0, 1, 0.0);
	check_that(r2 == 0.0,
	           "failed ref=1 resets reveal to def=0.0 instead of keeping "
	           "1.0");
	r3 = mak4_space_reveal_default(&st, "1:0", 0, 0, 0.25);
	check_that(r3 == 0.25,
	           "failed ref=1 cleared rev_ok so next ref=0 uses new def");
	mak4_space_clear(&st);
}

static void
test_panel_host_invariants(const char *root)
{
	id screen = MID(CLS("NSScreen"), "mainScreen");
	id cfg, host, bg, wins, scrs, w_desk, w_fs, link, cur, err = nil;
	struct mak4_space_target *targets;
	struct mak4_panel_motion *anim;
	double *reveals, fs_thick;
	CGRect sf, pf, base_desk, base_fs, wf;
	uint32_t display;
	BOOL *docked_ptr, *running_ptr;
	id *link_ptr, *topo_ptr, *wins_ptr, *scrs_ptr, *cur_ptr;
	struct mak4_space_target **tg_ptr;
	size_t *tcnt_ptr, *rcnt_ptr, pi;
	double **rev_ptr;
	const double poisons[3] = { 0.5, 0.0, NAN };

	check_section("MAK4PanelHost adoptDesktop & layoutPanels invariants");
	if (!screen) {
		id list = mak4_screens();
		screen = mak4_count(list) ? mak4_at(list, 0) : nil;
	}
	REQUIRE(screen != nil, "No NSScreen available for host test");
	sf = mak4_frame(screen);
	display = mak4_screen_display(screen);

	cfg = mak4_dict();
	mak4_put(cfg, "thickness", mak4_integer(28));
	mak4_put(cfg, "location", STR("top"));
	mak4_put(cfg, "floating", mak4_boolean(1));
	mak4_put(cfg, "integrated", mak4_boolean(1));
	mak4_put(cfg, "opacityMode", STR("translucent"));
	mak4_put(cfg, "blurStrength", mak4_integer(0));
	mak4_put(cfg, "clock", mak4_boolean(0));

	host = MSG3(id, MID((id)mak4_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:menubarOnly:", id, STR(root),
	            id, cfg, BOOL, YES);
	REQUIRE(host != nil, "Failed to allocate MAK4PanelHost");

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
	bg = *(id *)host_field(host, "background");
	REQUIRE(bg != nil, "Host background missing");

	/* 1. adoptDesktop:"" must force docked=YES, floatingness=0.0, paused
	 * link */
	*docked_ptr = NO;
	*anim = (struct mak4_panel_motion){ 1.0, 0.0, CACurrentMediaTime() };
	mak4_panel_bg_set_docked(NO);
	mak4_panel_bg_set_floatingness(1.0);
	link = MSG2(id, screen, "displayLinkWithTarget:selector:", id, host,
	            SEL, sel_registerName("floatingFrame:"));
	mak4_assign(link_ptr, link);
	MV2(*link_ptr, "addToRunLoop:forMode:", id,
	    MID(CLS("NSRunLoop"), "mainRunLoop"), id, NSRunLoopCommonModes);
	MV1(*link_ptr, "setPaused:", BOOL, NO);

	MV1(host, "adoptDesktop:", id, STR(""));
	check_that(*docked_ptr == YES && mak4_panel_bg_floatingness() == 0.0 &&
	                   anim->from == 0.0 && anim->target == 0.0 &&
	                   anim->started == 0.0 &&
	                   MSG(BOOL, *link_ptr, "isPaused") == YES,
	           "adoptDesktop:\"\" forces docked=YES, floatingness=0.0, "
	           "settled motion, and paused display link");

	/* Calling adoptDesktop:"" a second time still enforces the invariant
	 */
	*docked_ptr = NO;
	mak4_panel_bg_set_floatingness(1.0);
	MV1(host, "adoptDesktop:", id, STR(""));
	check_that(*docked_ptr == YES && mak4_panel_bg_floatingness() == 0.0,
	           "repeat adoptDesktop:\"\" still forces docked=YES and "
	           "floatingness=0.0");
	MV(*link_ptr, "invalidate");
	mak4_assign(link_ptr, nil);

	/* 2. Build 2-target layout: [0]=desktop, [1]=fullscreen */
	targets = calloc(2, sizeof(*targets));
	REQUIRE(targets != NULL, "OOM");
	targets[0] = (struct mak4_space_target){ screen, sf,   display,
	                                         1001,   1001, 0 };
	targets[1] = (struct mak4_space_target){ screen, sf,   display,
	                                         2001,   2002, 1 };
	w_desk = make_panel_window(
		mak4_panel_bg_surface(cfg, screen, NO).window);
	w_fs = make_panel_window(
		mak4_panel_bg_surface(cfg, screen, YES).window);
	wins = *wins_ptr;
	MV(wins, "removeAllObjects");
	MV1(wins, "addObject:", id, w_desk);
	MV1(wins, "addObject:", id, w_fs);
	scrs = mak4_arr();
	mak4_add(scrs, screen);
	mak4_add(scrs, screen);
	mak4_assign(scrs_ptr, scrs);
	free(*tg_ptr);
	*tg_ptr = targets;
	*tcnt_ptr = 2;
	*running_ptr = YES;

	REQUIRE(MSG6(BOOL, bg,
	             "updateWithConfig:targets:count:hosts:"
	             "updateAppearance:error:",
	             id, cfg, const struct mak4_space_target *, targets,
	             size_t, 2, id, wins, BOOL, NO, id *, &err),
	        "background updateWithConfig succeeded");

	/* 2a. Out-of-range panel_reveal_count == 0 on active fullscreen space
	 */
	mak4_assign(topo_ptr, make_topology(2001));
	free(*rev_ptr);
	*rev_ptr = NULL;
	*rcnt_ptr = 0;
	MV(host, "layoutPanels");
	check_that(MSG(BOOL, w_fs, "isVisible") == NO,
	           "layoutPanels with panel_reveal_count==0 keeps fullscreen "
	           "hidden");

	/* Verify fullscreen frame has zero horizontal floating inset */
	pf = MSG1(CGRect, bg, "panelFrameAtIndex:", size_t, 1);
	check_that(fabs(pf.origin.x) < 1e-6 &&
	                   fabs(pf.size.width - sf.size.width) < 1e-6,
	           "fullscreen panelFrame spans full display width under "
	           "floating=true");

	/* 2b. Fullscreen previously ordered front with reveal==0.0 must hide
	 */
	reveals = calloc(2, sizeof(*reveals));
	REQUIRE(reveals != NULL, "OOM");
	reveals[0] = 1.0;
	reveals[1] = 0.0;
	*rev_ptr = reveals;
	*rcnt_ptr = 2;
	MV(w_fs, "orderFrontRegardless");
	REQUIRE(MSG(BOOL, w_fs, "isVisible") == YES,
	        "precondition: w_fs ordered in");
	MV(host, "layoutPanels");
	check_that(MSG(BOOL, w_fs, "isVisible") == NO,
	           "layoutPanels orders out fullscreen window when reveal==0");

	/* 2c. Fullscreen with reveal==1.0 while OFF-SPACE must hide */
	mak4_assign(topo_ptr, make_topology(1001));
	reveals[1] = 1.0;
	MV(w_fs, "orderFrontRegardless");
	MV(host, "layoutPanels");
	check_that(MSG(BOOL, w_fs, "isVisible") == NO && reveals[1] == 0.0,
	           "layoutPanels hides off-space fullscreen even if reveal==1 "
	           "and zeroes its reveal");

	/* 2d. Fullscreen with NaN reveal on-space must hide */
	mak4_assign(topo_ptr, make_topology(2001));
	reveals[1] = NAN;
	MV(w_fs, "orderFrontRegardless");
	MV(host, "layoutPanels");
	check_that(MSG(BOOL, w_fs, "isVisible") == NO,
	           "layoutPanels hides fullscreen window when reveal is NaN");

	/* 2e. Desktop partial/zero/NaN reveal poison keeps desktop pinned
	 * at baseFrame and visible */
	mak4_assign(topo_ptr, make_topology(1001));
	base_desk = MSG1(CGRect, bg, "baseFrameAtIndex:", size_t, 0);
	for (pi = 0; pi < 3; pi++) {
		reveals[0] = poisons[pi];
		MV(host, "layoutPanels");
		wf = mak4_frame(w_desk);
		check_that(CGRectEqualToRect(wf, base_desk) &&
		                   MSG(BOOL, w_desk, "isVisible") == YES &&
		                   reveals[0] == 1.0,
		           "desktop reveal poison leaves w_desk at baseFrame "
		           "and visible");
	}

	/* 2f. Fullscreen partial (0.5) reveal shifts w_fs, survives bg
	 * updateWithConfig, and re-parks + hides on desktop switch via
	 * revealSpace:0 */
	mak4_assign(topo_ptr, make_topology(2001));
	base_fs = MSG1(CGRect, bg, "baseFrameAtIndex:", size_t, 1);
	fs_thick = mak4_panel_bg_surface(cfg, screen, YES).thickness;
	reveals[1] = 0.5;
	MV(host, "layoutPanels");
	wf = mak4_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == YES &&
	                   fabs((wf.origin.y - base_fs.origin.y) -
	                        round(0.5 * fs_thick)) < 1e-6,
	           "fullscreen partial reveal shifts w_fs origin.y by "
	           "+round(0.5 * thickness) and shows w_fs");

	REQUIRE(MSG6(BOOL, bg,
	             "updateWithConfig:targets:count:hosts:"
	             "updateAppearance:error:",
	             id, cfg, const struct mak4_space_target *, targets,
	             size_t, 2, id, wins, BOOL, NO, id *, &err),
	        "background updateWithConfig succeeded during fullscreen "
	        "reveal");
	wf = mak4_frame(w_fs);
	check_that(fabs((wf.origin.y - base_fs.origin.y) -
	                round(0.5 * fs_thick)) < 1e-6,
	           "bg updateWithConfig preserves visible fullscreen "
	           "origin.y");

	mak4_assign(topo_ptr, make_topology(1001));
	cur = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           0UL);
	mak4_assign(cur_ptr, cur);
	reveals[0] = 0.5;
	MV1(host, "revealSpace:", uint64_t, 0ULL);
	wf = mak4_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == NO && reveals[1] == 0.0 &&
	                   fabs((wf.origin.y - base_fs.origin.y) - fs_thick) <
	                           1e-6 &&
	                   CGRectEqualToRect(mak4_frame(w_desk), base_desk) &&
	                   reveals[0] == 1.0,
	           "revealSpace:0 on desktop hides off-space w_fs, re-parks "
	           "at base+thickness, and keeps w_desk at baseFrame");

	/* 2g. Stale current_panels pointing at fullscreen while topology is
	 * already desktop still hides and re-parks w_fs on revealSpace:0 */
	mak4_assign(topo_ptr, make_topology(2001));
	cur = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           1UL);
	mak4_assign(cur_ptr, cur);
	reveals[1] = 0.5;
	MV(host, "layoutPanels");
	REQUIRE(MSG(BOOL, w_fs, "isVisible") == YES,
	        "precondition: w_fs visible at partial reveal");
	mak4_assign(topo_ptr, make_topology(1001));
	reveals[0] = 0.0;
	MV1(host, "revealSpace:", uint64_t, 0ULL);
	wf = mak4_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == NO && reveals[1] == 0.0 &&
	                   fabs((wf.origin.y - base_fs.origin.y) - fs_thick) <
	                           1e-6 &&
	                   CGRectEqualToRect(mak4_frame(w_desk), base_desk) &&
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
	MV(bg, "clear");
	mak4_assign(cur_ptr, nil);
	CFRelease(host);
}

static void
test_bottom_fullscreen_invariants(const char *root)
{
	id screen = MID(CLS("NSScreen"), "mainScreen");
	id cfg, host, bg, wins, scrs, cur, err = nil, w_desk, w_fs;
	struct mak4_space_target *targets;
	struct mak4_panel_motion *bot_anim;
	double *reveals;
	CGRect sf, pf, wf;
	uint32_t display;
	Method ml_m, pb_m;
	IMP ml_orig = NULL, pb_orig = NULL;
	AXError (*ax_orig)(AXUIElementRef, CFStringRef, CFTypeRef *);
	BOOL *running_ptr;
	id *topo_ptr, *wins_ptr, *scrs_ptr, *cur_ptr;
	struct mak4_space_target **tg_ptr;
	size_t *tcnt_ptr, *rcnt_ptr;
	double **rev_ptr;

	check_section("MAK4PanelHost bottom fullscreen reveal invariants");
	if (!screen) {
		id list = mak4_screens();
		screen = mak4_count(list) ? mak4_at(list, 0) : nil;
	}
	REQUIRE(screen != nil, "No NSScreen available for bottom test");
	sf = mak4_frame(screen);
	display = mak4_screen_display(screen);

	cfg = mak4_dict();
	mak4_put(cfg, "thickness", mak4_integer(48));
	mak4_put(cfg, "location", STR("bottom"));
	mak4_put(cfg, "floating", mak4_boolean(1));
	mak4_put(cfg, "integrated", mak4_boolean(1));
	mak4_put(cfg, "opacityMode", STR("translucent"));
	mak4_put(cfg, "blurStrength", mak4_integer(0));
	mak4_put(cfg, "clock", mak4_boolean(0));
	mak4_put(cfg, "fullscreenReveal", mak4_boolean(1));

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
	ax_orig = mak4_panel_host_ax_copy,
	mak4_panel_host_ax_copy = stub_ax_copy;

	host = MSG3(id, MID((id)mak4_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:menubarOnly:", id, STR(root),
	            id, cfg, BOOL, YES);
	REQUIRE(host != nil, "Failed to allocate bottom MAK4PanelHost");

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
	bg = *(id *)host_field(host, "background");
	REQUIRE(bg != nil, "Bottom host background missing");

	targets = calloc(2, sizeof(*targets));
	REQUIRE(targets != NULL, "OOM");
	targets[0] = (struct mak4_space_target){ screen, sf,   display,
	                                         1001,   1001, 0 };
	targets[1] = (struct mak4_space_target){ screen, sf,   display,
	                                         2001,   2002, 1 };
	w_desk = make_panel_window(
		mak4_panel_bg_surface(cfg, screen, NO).window);
	w_fs = make_panel_window(
		mak4_panel_bg_surface(cfg, screen, YES).window);
	wins = *wins_ptr;
	MV(wins, "removeAllObjects");
	MV1(wins, "addObject:", id, w_desk);
	MV1(wins, "addObject:", id, w_fs);
	scrs = mak4_arr();
	mak4_add(scrs, screen);
	mak4_add(scrs, screen);
	mak4_assign(scrs_ptr, scrs);
	free(*tg_ptr);
	*tg_ptr = targets;
	*tcnt_ptr = 2;
	*running_ptr = YES;

	REQUIRE(MSG6(BOOL, bg,
	             "updateWithConfig:targets:count:hosts:"
	             "updateAppearance:error:",
	             id, cfg, const struct mak4_space_target *, targets,
	             size_t, 2, id, wins, BOOL, NO, id *, &err),
	        "bottom background updateWithConfig succeeded");

	mak4_assign(topo_ptr, make_topology(2001));
	cur = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           1UL);
	mak4_assign(cur_ptr, cur);
	reveals = calloc(2, sizeof(*reveals));
	REQUIRE(reveals != NULL, "OOM");
	*rev_ptr = reveals;
	*rcnt_ptr = 2;

	/* Frame 0 of bottom slide-in: reveal > 0 keeps fullscreen visible */
	*bot_anim =
		(struct mak4_panel_motion){ 0.0, 1.0, CACurrentMediaTime() };
	MV1(host, "bottomRevealFrame:", id, nil);
	check_that(MSG(BOOL, w_fs, "isVisible") == YES && reveals[1] > 0.0,
	           "bottomRevealFrame frame 0 shows fullscreen panel and sets "
	           "reveal > 0");

	/* Active bottom reveal survives non-move measure + layoutPanels */
	*bot_anim = (struct mak4_panel_motion){ 1.0, 1.0, 0.0 };
	MV1(host, "bottomRevealFrame:", id, nil);
	MV(host, "measure");
	pf = MSG1(CGRect, bg, "panelFrameAtIndex:", size_t, 1);
	wf = mak4_frame(w_fs);
	check_that(MSG(BOOL, w_fs, "isVisible") == YES && reveals[1] == 1.0 &&
	                   fabs(pf.origin.x) < 1e-6 &&
	                   fabs(pf.size.width - sf.size.width) < 1e-6 &&
	                   fabs(wf.origin.y - sf.origin.y) < 1.0,
	           "measure preserves active bottom fullscreen reveal with "
	           "pose=0 full-width docked frame");

	/* Target == 0 hides fullscreen cleanly and keeps it out on layout */
	*bot_anim = (struct mak4_panel_motion){ 0.0, 0.0, 0.0 };
	MV1(host, "bottomRevealFrame:", id, nil);
	MV(host, "layoutPanels");
	check_that(MSG(BOOL, w_fs, "isVisible") == NO && reveals[1] == 0.0,
	           "bottomRevealFrame target=0 hides fullscreen cleanly");

	/* fullscreenReveal=0 clears active bottom reveal immediately on
	 * measure */
	*running_ptr = NO;
	MV(wins, "removeAllObjects");
	MV(bg, "clear");
	mak4_assign(cur_ptr, nil);
	CFRelease(host);

	mak4_put(cfg, "fullscreenReveal", mak4_boolean(0));
	host = MSG3(id, MID((id)mak4_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:menubarOnly:", id, STR(root),
	            id, cfg, BOOL, YES);
	REQUIRE(host != nil, "Failed to allocate bottom MAK4PanelHost 2");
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
	bg = *(id *)host_field(host, "background");
	REQUIRE(bg != nil, "Bottom host 2 background missing");

	targets = calloc(2, sizeof(*targets));
	REQUIRE(targets != NULL, "OOM");
	targets[0] = (struct mak4_space_target){ screen, sf,   display,
	                                         1001,   1001, 0 };
	targets[1] = (struct mak4_space_target){ screen, sf,   display,
	                                         2001,   2002, 1 };
	wins = *wins_ptr;
	MV(wins, "removeAllObjects");
	MV1(wins, "addObject:", id, w_desk);
	MV1(wins, "addObject:", id, w_fs);
	scrs = mak4_arr();
	mak4_add(scrs, screen);
	mak4_add(scrs, screen);
	mak4_assign(scrs_ptr, scrs);
	free(*tg_ptr);
	*tg_ptr = targets;
	*tcnt_ptr = 2;
	*running_ptr = YES;
	REQUIRE(MSG6(BOOL, bg,
	             "updateWithConfig:targets:count:hosts:"
	             "updateAppearance:error:",
	             id, cfg, const struct mak4_space_target *, targets,
	             size_t, 2, id, wins, BOOL, NO, id *, &err),
	        "bottom background 2 updateWithConfig succeeded");
	mak4_assign(topo_ptr, make_topology(2001));
	cur = MSG1(id, CLS("NSIndexSet"), "indexSetWithIndex:", unsigned long,
	           1UL);
	mak4_assign(cur_ptr, cur);
	reveals = calloc(2, sizeof(*reveals));
	REQUIRE(reveals != NULL, "OOM");
	*rev_ptr = reveals;
	*rcnt_ptr = 2;
	*bot_anim = (struct mak4_panel_motion){ 1.0, 1.0, 0.0 };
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
	MV(bg, "clear");
	mak4_assign(cur_ptr, nil);
	CFRelease(host);
	mak4_panel_host_ax_copy = ax_orig;
	if (ml_m && ml_orig)
		method_setImplementation(ml_m, ml_orig);
	if (pb_m && pb_orig)
		method_setImplementation(pb_m, pb_orig);
}

static void
test_coverage_pass(void)
{
	struct mak4_coverage_pass pass = { 0 };
	const struct mak4_coverage_result *result;
	CGRect top = CGRectMake(0, 876, 1440, 24);
	CGRect shifted = CGRectOffset(top, 0, -1);
	id list = mak4_arr(), replacement = mak4_arr();
	size_t capacity = sizeof(pass.results) / sizeof(*pass.results), i;

	mak4_host_record_coverage(&pass, 1, top, list, 0);
	result = mak4_host_find_coverage(&pass, 1, top, list);
	CHECK(result && !result->covered);
	CHECK(!mak4_host_find_coverage(&pass, 2, top, list));
	CHECK(!mak4_host_find_coverage(&pass, 1, shifted, list));
	CHECK(!mak4_host_find_coverage(&pass, 1, top, replacement));
	for (i = 2; i <= capacity + 1; i++)
		mak4_host_record_coverage(&pass, i, top, list, 1);
	CHECK(pass.count == capacity);
	result = mak4_host_find_coverage(&pass, capacity, top, list);
	CHECK(result && result->covered);
	CHECK(!mak4_host_find_coverage(&pass, capacity + 1, top, list));
	pass.count = 0;
	CHECK(!mak4_host_find_coverage(&pass, 1, top, list));
}

static void
test_host_owners(void)
{
	struct mak4_host_state state = { 0 };
	struct mak4_status_layout layout = { UINT64_MAX, 30, 1, 0 };
	struct mak4_host_status_entry *entry;
	char msg[160];
	double end;
	int i;

	for (i = 1; i <= 32; i++) {
		mak4_host_status_register(&state, i);
		CHECK(mak4_host_menu_end_set(&state, i, i + 0.5));
	}
	CHECK(state.status_count == 32 && state.menu_count == 32);
	entry = &state.statuses[0];
	CHECK(!mak4_host_status_message(entry, layout, msg, 4));
	CHECK(mak4_host_status_message(entry, layout, msg, sizeof(msg)));
	CHECK(!strcmp(msg, "1 0.00 0.00 30.00 1 18446744073709551615 0"));
	/* Until delivery succeeds, the same layout must be retried. */
	CHECK(mak4_host_status_message(entry, layout, msg, sizeof(msg)));
	mak4_host_status_mark_sent(&state, 0, 1, layout);
	CHECK(!mak4_host_status_message(entry, layout, msg, sizeof(msg)));
	layout.visible = 0;
	CHECK(mak4_host_status_message(entry, layout, msg, sizeof(msg)));
	layout.visible = 1;
	layout.overview = 1;
	CHECK(mak4_host_status_message(entry, layout, msg, sizeof(msg)));
	layout.overview = 0;
	layout.thickness++;
	CHECK(mak4_host_status_message(entry, layout, msg, sizeof(msg)));
	layout.thickness--;
	layout.parent--;
	CHECK(mak4_host_status_message(entry, layout, msg, sizeof(msg)));
	layout.parent++;
	mak4_host_status_invalidate(&state, 1);
	CHECK(mak4_host_status_message(entry, layout, msg, sizeof(msg)));
	mak4_host_status_mark_sent(&state, 0, 1, layout);
	mak4_host_status_register(&state, 1);
	CHECK(state.status_count == 32 && !entry->valid);
	mak4_host_status_remove(&state, 1);
	mak4_host_status_mark_sent(&state, 0, 1, layout);
	CHECK(entry->pid == 2 && !entry->valid);
	CHECK(!mak4_host_menu_end_set(&state, 1, 1.5));
	CHECK(mak4_host_menu_end_erase(&state, 1));
	CHECK(!mak4_host_menu_end_erase(&state, 1));
	CHECK(mak4_host_menu_end_get(&state, 32, &end) && end == 32.5);
	mak4_host_state_clear(&state);
	CHECK(!state.menu_count && !state.status_count);
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	const char *root = argc > 1 ? argv[1] : ".";
	id app = MID(CLS("NSApplication"), "sharedApplication");
	int rc;

	MSG1(BOOL, app, "setActivationPolicy:", long, 2L);
	test_host_owners();
	test_coverage_pass();
	test_host_poses_invariant();
	test_target_selection();
	test_space_fronts();
	test_space_targets_equal_invariant();
	test_space_reveal_default_error_reset();
	test_panel_host_invariants(root);
	test_bottom_fullscreen_invariants(root);
	rc = check_finish("fullscreen-invariants");
	objc_autoreleasePoolPop(pool);
	return rc;
}
