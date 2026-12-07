#define TEST_APPKIT
#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>
#include <CoreGraphics/CoreGraphics.h>
#include <math.h>
#include <notify.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../src/menubar/panel-background.h"
#include "../src/menubar/panel-geometry.h"
#include "../src/menubar/remote.h"
#include "../src/menubar/reveal-state.h"
#include "../src/menubar/spaces.h"
#include "../src/menubar/surface.h"
#include "../src/menubar/window-coverage.h"
#include "../src/objc-class.h"
#include "../src/panel/composition-cache.h"
#include "../src/panel/dock-items.h"
#include "../src/panel/docking.h"
#include "../src/panel/host-state.h"
#include "../src/panel/panel-host.h"
#include "../src/panel/preview.h"
#include "../src/panel/remote-view.h"
#include "../src/panel/status-discovery.h"
#include "../src/panel/status-record.h"
#include "../src/panel/window-events.h"
#include "check.h"

#define MID(o, s) MSG(id, (o), (s))
#define MV(o, s) MSG(void, (o), (s))
#define MV1(o, s, T, a) MSG1(void, (o), (s), T, (a))
#define MV2(o, s, T1, a, T2, b) MSG2(void, (o), (s), T1, (a), T2, (b))

enum {
	STYLE_BORDERLESS = 0,
	BACKING_BUFFERED = 2,
	UTF8_ENCODING = 4
};

extern double CACurrentMediaTime(void);
extern id NSGenericException;
extern id NSWorkspaceDidWakeNotification;
extern id NSWorkspaceScreensDidWakeNotification;
extern id NSWorkspaceSessionDidBecomeActiveNotification;
extern id objc_initWeak(id *location, id val);
extern void objc_destroyWeak(id *location);

static id
arr_of(id *objs, unsigned long n)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, objs,
	            unsigned long, n);
}

static id
marr_of(id *objs, unsigned long n)
{
	return MSG2(id, CLS("NSMutableArray"), "arrayWithObjects:count:", id *,
	            objs, unsigned long, n);
}

static id
dict_new_mut(void)
{
	return MID(CLS("NSMutableDictionary"), "dictionary");
}

static id
dict_obj(id d, id k)
{
	return (d && k) ? MSG1(id, d, "objectForKey:", id, k) : nil;
}

static void
dict_set(id d, id k, id v)
{
	if (d && k && v)
		MV2(d, "setObject:forKey:", id, v, id, k);
}

static id
kvc_get(id o, const char *k)
{
	return MSG1(id, o, "valueForKey:", id, STR(k));
}

static void
kvc_set(id o, const char *k, id v)
{
	MV2(o, "setValue:forKey:", id, v, id, STR(k));
}

static id
num_ul(unsigned long v)
{
	return MSG1(id, CLS("NSNumber"),
	            "numberWithUnsignedLong:", unsigned long, v);
}

/* --- VisiblePanelFixture --- */
static Class visible_panel_cls;

static BOOL
vp_is_visible(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return YES;
}

static Class
ensure_visible_panel(void)
{
	Class type;

	if (visible_panel_cls)
		return visible_panel_cls;
	type = mak4_class_allocate(objc_getClass("NSPanel"),
	                           "VisiblePanelFixture_", &visible_panel_cls);
	if (!type ||
	    !mak4_class_method(type, "isVisible", (IMP)vp_is_visible, "B@:"))
		return Nil;
	objc_registerClassPair(type);
	visible_panel_cls = type;
	return type;
}

/* --- SourceCaptureHost --- */
struct cap_data {
	id sent_layouts;
};

static Class cap_cls;
static ptrdiff_t cap_off;

static struct cap_data *
cap_state(id self)
{
	return (struct cap_data *)((char *)self + cap_off);
}

static void
cap_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, mak4_panel_host_class() };

	mak4_assign(&cap_state(self)->sent_layouts, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static BOOL
cap_send_cmd(id self, SEL cmd, id port, const char *verb, id argument)
{
	struct cap_data *d = cap_state(self);
	id decoded;

	(void)cmd;
	if (!d->sent_layouts)
		mak4_assign(&d->sent_layouts, dict_new_mut());
	if (mak4_length(port) && verb && !strcmp(verb, "remote-layout") &&
	    (decoded = mak4_remote_decode(argument)) &&
	    mak4_kind(decoded, "NSArray"))
		dict_set(d->sent_layouts, port, decoded);
	return YES;
}

static Class
ensure_cap_host(void)
{
	Class type;

	if (cap_cls)
		return cap_cls;
	type = mak4_class_allocate(mak4_panel_host_class(),
	                           "SourceCaptureHost_", &cap_cls);
	if (!type ||
	    !mak4_class_ivar(type, "data", sizeof(struct cap_data),
	                     "{CapHost=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)cap_dealloc, NULL) ||
	    !mak4_class_method(type, "sendStatusCommand:command:argument:",
	                       (IMP)cap_send_cmd, "B@:@*@"))
		return Nil;
	objc_registerClassPair(type);
	cap_off = ivar_getOffset(class_getInstanceVariable(type, "data"));
	cap_cls = type;
	return type;
}

/* --- RecentMenuFixture --- */
struct recent_data {
	id fake_apps;
	id fake_app_menus;
	id fake_windows;
	id fake_recents;
};

static Class recent_cls;
static ptrdiff_t recent_off;

static struct recent_data *
recent_state(id self)
{
	return (struct recent_data *)((char *)self + recent_off);
}

static void
recent_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, mak4_dock_items_class() };
	struct recent_data *d = recent_state(self);

	mak4_assign(&d->fake_apps, nil);
	mak4_assign(&d->fake_app_menus, nil);
	mak4_assign(&d->fake_windows, nil);
	mak4_assign(&d->fake_recents, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
recent_apps(id self, SEL cmd)
{
	id a = recent_state(self)->fake_apps;

	(void)cmd;
	return a ? a : MID(CLS("NSArray"), "array");
}

static id
recent_menus(id self, SEL cmd, pid_t pid)
{
	(void)cmd;
	return dict_obj(recent_state(self)->fake_app_menus, mak4_integer(pid));
}

static id
recent_wins(id self, SEL cmd, pid_t pid, BOOL active)
{
	id w = dict_obj(recent_state(self)->fake_windows, mak4_integer(pid));

	(void)cmd;
	(void)active;
	return w ? w : MID(CLS("NSArray"), "array");
}

static BOOL
recent_unresponsive(id self, SEL cmd, pid_t pid)
{
	(void)self;
	(void)cmd;
	(void)pid;
	return NO;
}

static id
recent_docs(id self, SEL cmd, id bundle)
{
	id r = dict_obj(recent_state(self)->fake_recents, bundle);

	(void)cmd;
	return r ? r : MID(CLS("NSArray"), "array");
}

static CFArrayRef
recent_spaces(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return NULL;
}

static Class
ensure_recent_menu(void)
{
	Class type;

	if (recent_cls)
		return recent_cls;
	type = mak4_class_allocate(mak4_dock_items_class(),
	                           "RecentMenuFixture_", &recent_cls);
	if (!type ||
	    !mak4_class_ivar(type, "data", sizeof(struct recent_data),
	                     "{RecentMenu=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)recent_dealloc, NULL) ||
	    !mak4_class_method(type, "runningApplications", (IMP)recent_apps,
	                       "@@:") ||
	    !mak4_class_method(type, "appMenuEntriesForPID:",
	                       (IMP)recent_menus, "@@:i") ||
	    !mak4_class_method(type, "fallbackWindowsForPID:active:",
	                       (IMP)recent_wins, "@@:iB") ||
	    !mak4_class_method(type, "isPIDUnresponsive:",
	                       (IMP)recent_unresponsive, "B@:i") ||
	    !mak4_class_method(type, "recentDocumentsForBundle:",
	                       (IMP)recent_docs, "@@:@") ||
	    !mak4_class_method(type, "copyManagedDisplaySpaces",
	                       (IMP)recent_spaces, "^{__CFArray=}@:"))
		return Nil;
	objc_registerClassPair(type);
	recent_off = ivar_getOffset(class_getInstanceVariable(type, "data"));
	recent_cls = type;
	return type;
}

/* --- UpdateScheduleFixture --- */
static Class sched_cls;

static void
noop_void(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
}

static void
noop_pid(id self, SEL cmd, pid_t pid)
{
	(void)self;
	(void)cmd;
	(void)pid;
}

static Class
ensure_sched_fixture(void)
{
	Class type;

	if (sched_cls)
		return sched_cls;
	type = mak4_class_allocate(mak4_panel_host_class(),
	                           "UpdateScheduleFixture_", &sched_cls);
	if (!type ||
	    !mak4_class_method(type, "buildWindows", (IMP)noop_void, "v@:") ||
	    !mak4_class_method(type, "layoutPanels", (IMP)noop_void, "v@:") ||
	    !mak4_class_method(type, "postStatusLayout", (IMP)noop_void,
	                       "v@:") ||
	    !mak4_class_method(type, "updateFallback:", (IMP)noop_pid, "v@:i"))
		return Nil;
	objc_registerClassPair(type);
	sched_cls = type;
	return type;
}

/* --- SourceLayoutFixture --- */
struct sl_data {
	unsigned layout_posts;
};

static Class sl_cls;
static ptrdiff_t sl_off;

static struct sl_data *
sl_state(id self)
{
	return (struct sl_data *)((char *)self + sl_off);
}

static void
sl_post_layouts(id self, SEL cmd)
{
	struct objc_super super = { self, mak4_panel_host_class() };

	sl_state(self)->layout_posts++;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static Class
ensure_sl_fixture(void)
{
	Class type;

	if (sl_cls)
		return sl_cls;
	type = mak4_class_allocate(mak4_panel_host_class(),
	                           "SourceLayoutFixture_", &sl_cls);
	if (!type ||
	    !mak4_class_ivar(type, "data", sizeof(struct sl_data),
	                     "{SourceLayoutFix=}") ||
	    !mak4_class_method(type, "postSourceLayouts", (IMP)sl_post_layouts,
	                       "v@:"))
		return Nil;
	objc_registerClassPair(type);
	sl_off = ivar_getOffset(class_getInstanceVariable(type, "data"));
	sl_cls = type;
	return type;
}

/* --- StatusStartupFixture --- */
struct ss_data {
	unsigned completions;
};

static Class ss_cls;
static ptrdiff_t ss_off;

static struct ss_data *
ss_state(id self)
{
	return (struct ss_data *)((char *)self + ss_off);
}

static void
ss_status_items_changed(id self, SEL cmd)
{
	(void)cmd;
	ss_state(self)->completions++;
}

static Class
ensure_ss_fixture(void)
{
	Class type;

	if (ss_cls)
		return ss_cls;
	type = mak4_class_allocate(mak4_panel_host_class(),
	                           "StatusStartupFixture_", &ss_cls);
	if (!type ||
	    !mak4_class_ivar(type, "data", sizeof(struct ss_data),
	                     "{StatusStartupFix=}") ||
	    !mak4_class_method(type, "statusItemsChanged",
	                       (IMP)ss_status_items_changed, "v@:"))
		return Nil;
	objc_registerClassPair(type);
	ss_off = ivar_getOffset(class_getInstanceVariable(type, "data"));
	ss_cls = type;
	return type;
}

static id
empty_screens(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return MID(CLS("NSArray"), "array");
}

/* --- MeasureBuildFixture --- */
struct mb_data {
	unsigned builds;
};

static Class mb_cls;
static ptrdiff_t mb_off;

static struct mb_data *
mb_state(id self)
{
	return (struct mb_data *)((char *)self + mb_off);
}

static void
mb_build_windows(id self, SEL cmd)
{
	(void)cmd;
	mb_state(self)->builds++;
}

static Class
ensure_mb_fixture(void)
{
	Class type;

	if (mb_cls)
		return mb_cls;
	type = mak4_class_allocate(mak4_panel_host_class(),
	                           "MeasureBuildFixture_", &mb_cls);
	if (!type ||
	    !mak4_class_ivar(type, "data", sizeof(struct mb_data),
	                     "{MeasureBuildFix=}") ||
	    !mak4_class_method(type, "buildWindows", (IMP)mb_build_windows,
	                       "v@:") ||
	    !mak4_class_method(type, "layoutPanels", (IMP)noop_void, "v@:") ||
	    !mak4_class_method(type, "postStatusLayout", (IMP)noop_void,
	                       "v@:") ||
	    !mak4_class_method(type, "updateFallback:", (IMP)noop_pid, "v@:i"))
		return Nil;
	objc_registerClassPair(type);
	mb_off = ivar_getOffset(class_getInstanceVariable(type, "data"));
	mb_cls = type;
	return type;
}

/* --- FakeDisplayLink --- */
struct fake_dl_data {
	int invalidated;
};

static Class fake_dl_cls;
static ptrdiff_t fake_dl_off;

static struct fake_dl_data *
fake_dl_state(id self)
{
	return (struct fake_dl_data *)((char *)self + fake_dl_off);
}

static void
fake_dl_invalidate(id self, SEL cmd)
{
	(void)cmd;
	fake_dl_state(self)->invalidated++;
}

static Class
ensure_fake_dl(void)
{
	Class type;

	if (fake_dl_cls)
		return fake_dl_cls;
	type = mak4_class_allocate(objc_getClass("NSObject"),
	                           "FakeDisplayLink_", &fake_dl_cls);
	if (!type ||
	    !mak4_class_ivar(type, "data", sizeof(struct fake_dl_data),
	                     "{FakeDL=}") ||
	    !mak4_class_method(type, "invalidate", (IMP)fake_dl_invalidate,
	                       "v@:"))
		return Nil;
	objc_registerClassPair(type);
	fake_dl_off = ivar_getOffset(class_getInstanceVariable(type, "data"));
	fake_dl_cls = type;
	return type;
}

static id
cov_win(CGRect cg, int pid, int num)
{
	id d = dict_new_mut();
	CFDictionaryRef b = CGRectCreateDictionaryRepresentation(cg);

	dict_set(d, (id)kCGWindowLayer, mak4_integer(0));
	dict_set(d, (id)kCGWindowAlpha, mak4_integer(1));
	dict_set(d, (id)kCGWindowBounds, (id)b);
	CFRelease(b);
	if (pid >= 0)
		dict_set(d, (id)kCGWindowOwnerPID, mak4_integer(pid));
	if (num > 0)
		dict_set(d, (id)kCGWindowNumber, mak4_integer(num));
	return d;
}

static id
make_bg_panel(id bg, CGRect region, const struct mak4_space_target *t,
              id *opaque_out)
{
	id p = MSG4(id, MID(CLS("NSPanel"), "alloc"),
	            "initWithContentRect:styleMask:backing:defer:", CGRect,
	            CGRectMake(0, 0, 64, 24), unsigned long, STYLE_BORDERLESS,
	            unsigned long, BACKING_BUFFERED, BOOL, YES);
	id cv = MID(p, "contentView");
	id art = MSG1(id, MID(CLS("NSView"), "alloc"),
	              "initWithFrame:", CGRect, MSG(CGRect, cv, "bounds"));
	id ov = MSG1(id, MID(CLS("NSView"), "alloc"), "initWithFrame:", CGRect,
	             MSG(CGRect, art, "bounds"));
	id layers = MID(CLS("NSMutableArray"), "array");
	unsigned li;

	MV1(p, "setReleasedWhenClosed:", BOOL, NO);
	MV1(art, "setIdentifier:", id, STR("mak4.panel-artwork"));
	MV1(ov, "setWantsLayer:", BOOL, YES);
	for (li = 0; li < MAK4_PANEL_BG_SHADOW_LAYERS + 2; li++)
		MV1(layers, "addObject:", id, MID(CLS("CALayer"), "layer"));
	MV1(MID(ov, "layer"), "setSublayers:", id, layers);
	MV1(art, "addSubview:", id, ov);
	MV1(cv, "addSubview:", id, art);
	MV1(MID(bg, "windows"), "addObject:", id, p);
	MV1(MID(bg, "regions"), "addObject:", id,
	    MSG1(id, CLS("NSValue"), "valueWithRect:", CGRect, region));
	MV1(bg, "addTarget:", const struct mak4_space_target *, t);
	if (opaque_out)
		*opaque_out = mak4_at(layers, MAK4_PANEL_BG_SHADOW_LAYERS + 1);
	CFRelease(ov);
	CFRelease(art);
	return MID(p, "autorelease");
}

static id
make_cfg_int_float(int opacity_adaptive)
{
	id d = dict_new_mut();

	mak4_put(d, "integrated", mak4_boolean(1));
	mak4_put(d, "floating", mak4_boolean(1));
	if (opacity_adaptive)
		mak4_put(d, "opacityMode", STR("adaptive"));
	return d;
}

static int
docking_state(id root)
{
	id host = MSG2(id, MID((id)mak4_panel_host_class(), "alloc"),
	               "initWithRoot:configuration:", id, root, id,
	               make_cfg_int_float(0));
	struct mak4_panel_motion motion;
	id empty_arr = MID(CLS("NSArray"), "array");

	MV1(host, "adoptDesktop:", id, STR("desktop-a"));
	MV1(host, "setTouching:", BOOL, YES);
	check_that(mak4_flag(kvc_get(host, "docked")),
	           "A touching window docks its desktop");
	MV1(host, "adoptDesktop:", id, STR(""));
	MV1(host, "updateTouching:", id, empty_arr);
	MV1(host, "setTouching:", BOOL, NO);
	MV1(host, "adoptDesktop:", id, STR("desktop-a"));
	check_that(mak4_flag(kvc_get(host, "docked")) &&
	                   mak4_panel_bg_floatingness() == 0,
	           "Returning from fullscreen restores the docked pose "
	           "immediately");
	MV1(host, "adoptDesktop:", id, STR("desktop-b"));
	check_that(!mak4_flag(kvc_get(host, "docked")) &&
	                   mak4_panel_bg_floatingness() == 1,
	           "A different desktop keeps its independent floating pose");
	MV1(host, "adoptDesktop:", id, STR("desktop-a"));
	check_that(mak4_flag(kvc_get(host, "docked")) &&
	                   mak4_panel_bg_floatingness() == 0,
	           "Switching desktops preserves the saved docked pose");
	MV1(host, "setTouching:", BOOL, NO);
	check_that(!mak4_flag(kvc_get(host, "docked")),
	           "Coverage changes apply without waiting for a timer");
	MV1(host, "setTouching:", BOOL, YES);
	MV1(host, "adoptDesktop:", id, STR(""));
	MV1(host, "setTouching:", BOOL, NO);
	check_that(!mak4_flag(kvc_get(host, "docked")),
	           "Fullscreen has no desktop coverage state");
	MV1(host, "adoptDesktop:", id, STR("desktop-a"));
	check_that(mak4_flag(kvc_get(host, "docked")) &&
	                   mak4_panel_bg_floatingness() == 0,
	           "Fullscreen coverage cannot overwrite the saved desktop "
	           "pose");
	kvc_set(host, "appearanceSwitch", mak4_boolean(1));
	MV1(host, "setTouching:", BOOL, NO);
	MV2(kvc_get(host, "floatingAnimation"), "getValue:size:", void *,
	    &motion, unsigned long, sizeof(motion));
	check_that(motion.from == 1 && motion.target == 1 &&
	                   !mak4_panel_motion_active(motion,
	                                             CACurrentMediaTime()),
	           "Destination coverage settles the floating pose before "
	           "its first layout");

	{
		struct mak4_docking d = { 0 };

		mak4_docking_adopt(&d, "desktop-a");
		check_that(mak4_docking_set(&d, "desktop-c", 1) == 1 &&
		                   mak4_docking_saved(&d, "desktop-c") == 1 &&
		                   !d.docked,
		           "mak4_docking_set updates an inactive Space "
		           "without altering current desktop");
		check_that(mak4_docking_set(&d, "desktop-c", 1) == 0 &&
		                   mak4_docking_set(&d, "", 1) == 0 &&
		                   mak4_docking_set(&d, NULL, 1) == 0,
		           "mak4_docking_set returns 0 when unchanged or "
		           "given empty key");
		check_that(mak4_docking_set(&d, "desktop-a", 1) == 1 &&
		                   d.docked == 1,
		           "mak4_docking_set updates state->docked when key "
		           "matches current desktop");
		mak4_docking_clear(&d);
	}

	{
		id screen =
			MID(MID(CLS("NSScreen"), "screens"), "firstObject");
		CGRect sf = screen ? MSG(CGRect, screen, "frame") : CGRectZero;
		CGRect region = CGRectMake(0, CGRectGetMaxY(sf) - 49, 400, 48);
		CGRect cg = CGRectMake(0, 0, 400, 48);
		id w_no = cov_win(cg, -1, 0);
		id w_self = cov_win(cg, getpid(), 0);
		id w_one = cov_win(cg, 1, 0);

		check_that(MSG3(BOOL, host, "covers:region:space:", id,
		                arr_of(&w_no, 1), CGRect, region, uint64_t, 0),
		           "Synthetic window dicts without owner PID are "
		           "preserved for unit tests");
		check_that(!MSG3(BOOL, host, "covers:region:space:", id,
		                 arr_of(&w_self, 1), CGRect, region, uint64_t,
		                 0) &&
		                   !MSG3(BOOL, host, "covers:region:space:",
		                         id, arr_of(&w_one, 1), CGRect, region,
		                         uint64_t, 0),
		           "Own-process and non-regular owner windows never "
		           "trigger coverage");
		if (screen) {
			Class hc = mak4_panel_host_class();
			id multi = MSG2(
				id, MID((id)ensure_sched_fixture(), "alloc"),
				"initWithRoot:configuration:", id, root, id,
				make_cfg_int_float(1));
			uint32_t disp = mak4_screen_display(screen);
			struct mak4_space_target *targets =
				calloc(2, sizeof(*targets));
			id bg = kvc_get(multi, "_background");
			id s101 = dict_new_mut(), s102 = dict_new_mut();
			id sp_objs[2], disp_d = dict_new_mut(), topo;
			Ivar st_iv =
				class_getInstanceVariable(hc, "_spaceTargets");
			Ivar cnt_iv = class_getInstanceVariable(
				hc, "_spaceTargetCount");
			Ivar dock_iv =
				class_getInstanceVariable(hc, "_docking");
			size_t two = 2, si;
			id panels = MID(CLS("NSMutableArray"), "array");
			id opaque_layers = MID(CLS("NSMutableArray"), "array");
			double *poses;
			struct mak4_docking dock_snap = { 0 };
			char key101[48], key102[48];
			CGRect cov_reg = mak4_panel_bg_coverage_region(
				make_cfg_int_float(0), screen, NO);
			id cs = dict_new_mut(), sp102 = mak4_integer(102);
			id cw, cfg_cov = make_cfg_int_float(0);

			mak4_put(s101, "id64", mak4_integer(101));
			mak4_put(s101, "type", mak4_integer(0));
			mak4_put(s102, "id64", mak4_integer(102));
			mak4_put(s102, "type", mak4_integer(0));
			sp_objs[0] = s101;
			sp_objs[1] = s102;
			mak4_put(disp_d, "Display Identifier", STR("Main"));
			mak4_put(disp_d, "Current Space", s101);
			mak4_put(disp_d, "Spaces", arr_of(sp_objs, 2));
			topo = arr_of(&disp_d, 1);

			targets[0] =
				(struct mak4_space_target){ screen, sf,  disp,
				                            101,    101, 0 };
			targets[1] =
				(struct mak4_space_target){ screen, sf,  disp,
				                            102,    102, 0 };
			mak4_space_key(&targets[0], key101);
			mak4_space_key(&targets[1], key102);
			memcpy((char *)multi + ivar_getOffset(st_iv), &targets,
			       sizeof(targets));
			memcpy((char *)multi + ivar_getOffset(cnt_iv), &two,
			       sizeof(two));
			kvc_set(multi, "_spaceTopology", topo);
			for (si = 0; si < 2; si++) {
				id op = nil;

				MV1(panels, "addObject:", id,
				    make_bg_panel(bg, cov_reg, &targets[si],
				                  &op));
				MV1(opaque_layers, "addObject:", id, op);
			}
			kvc_set(multi, "_windows", panels);
			MV1(multi, "adoptDesktop:", id,
			    MID(multi, "currentDesktop"));
			dict_set(cs, mak4_integer(9001), arr_of(&sp102, 1));
			kvc_set(multi, "_coverageSpaces", cs);
			cw = cov_win(CGRectMake(0, 0, 400, 55), -1, 9001);
			MV1(multi, "updateTouching:", id, arr_of(&cw, 1));
			memcpy(&dock_snap,
			       (char *)multi + ivar_getOffset(dock_iv),
			       sizeof(dock_snap));
			poses = MSG1(double *, multi, "copyPosesAt:", double,
			             CACurrentMediaTime());
			check_that(
				mak4_docking_saved(&dock_snap, key102) == 1 &&
					mak4_docking_saved(&dock_snap,
					                   key101) == 0 &&
					!mak4_flag(kvc_get(multi, "docked")) &&
					poses && poses[0] == 1.0 &&
					poses[1] == 0.0,
				"All-Spaces coverage seeds inactive Space "
				"docking and poses without disturbing "
				"active Space");
			free(poses);

			mak4_put(cfg_cov, "panelCovered", mak4_boolean(1));
			kvc_set(multi, "_configuration", cfg_cov);
			kvc_set(multi, "running", mak4_boolean(1));
			MV1(mak4_at(opaque_layers, 0), "setOpacity:", float,
			    0.5f);
			MV1(mak4_at(opaque_layers, 1), "setOpacity:", float,
			    0.5f);
			MV(multi, "measure");
			check_that(MSG(float, mak4_at(opaque_layers, 0),
			               "opacity") == 0.5f &&
			                   MSG(float,
			                       mak4_at(opaque_layers, 1),
			                       "opacity") == 0.5f,
			           "Pure Space switch measure never reapplies "
			           "background opacity");
			MV1(mak4_at(opaque_layers, 0), "setOpacity:", float,
			    0.0f);
			MV1(mak4_at(opaque_layers, 1), "setOpacity:", float,
			    0.0f);
			MV(multi, "scheduleMeasure");
			MV(multi, "measure");
			check_that(MSG(float, mak4_at(opaque_layers, 0),
			               "opacity") == 1.0f &&
			                   MSG(float,
			                       mak4_at(opaque_layers, 1),
			                       "opacity") == 1.0f &&
			                   MSG1(id, mak4_at(opaque_layers, 0),
			                        "animationForKey:", id,
			                        STR("panelOpacity")) != nil &&
			                   MSG1(id, mak4_at(opaque_layers, 1),
			                        "animationForKey:", id,
			                        STR("panelOpacity")) == nil,
			           "Coverage update animates current Space "
			           "opacity and settles inactive Spaces "
			           "immediately");
			MV1(mak4_at(opaque_layers, 0), "setOpacity:", float,
			    0.0f);
			MV1(mak4_at(opaque_layers, 1), "setOpacity:", float,
			    0.0f);
			kvc_set(multi, "appearanceSwitch", mak4_boolean(1));
			MV(multi, "scheduleMeasure");
			MV(multi, "measure");
			check_that(MSG(float, mak4_at(opaque_layers, 0),
			               "opacity") == 1.0f &&
			                   MSG(float,
			                       mak4_at(opaque_layers, 1),
			                       "opacity") == 1.0f &&
			                   !MSG1(id, mak4_at(opaque_layers, 0),
			                         "animationForKey:", id,
			                         STR("panelOpacity")) &&
			                   !MSG1(id, mak4_at(opaque_layers, 1),
			                         "animationForKey:", id,
			                         STR("panelOpacity")),
			           "Appearance switch settles all Spaces "
			           "without animation");
			MV(multi, "stop");
			CFRelease(multi);
		}
	}
	CFRelease(host);
	return check_finish("Panel docking state");
}

static long
menu_item_visibility(id item)
{
	SEL sel = sel_registerName("preferredImageVisibility");

	return MSG1(BOOL, item, "respondsToSelector:", SEL, sel) ?
	               ((long (*)(id, SEL))objc_msgSend)(item, sel) :
	               1;
}

static id
make_remote_menu_panel(id screen, uint32_t disp, uint64_t parent,
                       uint64_t space, BOOL fullscreen, CGFloat popup_edge,
                       id port, long source_win)
{
	id p = MSG4(id, MID((id)ensure_visible_panel(), "alloc"),
	            "initWithContentRect:styleMask:backing:defer:", CGRect,
	            CGRectMake(0, 0, 400, 48), unsigned long, STYLE_BORDERLESS,
	            unsigned long, BACKING_BUFFERED, BOOL, YES);
	id comp = MSG1(id, MID(CLS("NSView"), "alloc"),
	               "initWithFrame:", CGRect, CGRectMake(0, 0, 400, 48));
	id rm = MID(MID((id)mak4_remote_surface_view_class(), "alloc"),
	            "init");

	MV1(p, "setReleasedWhenClosed:", BOOL, NO);
	MV1(comp, "setIdentifier:", id, STR("mak4.panel-body"));
	MV1(rm, "setIdentifier:", id, STR("remote-menu"));
	MV1(rm, "setPort:", id, port);
	MV1(rm, "setSourceWindow:", long, source_win);
	MV1(rm, "setFrame:", CGRect, CGRectMake(40, 0, 200, 48));
	MV1(comp, "addSubview:", id, rm);
	MV1(MID(p, "contentView"), "addSubview:", id, comp);
	mak4_panel_popup_set(p, popup_edge, 0);
	if (space) {
		id binding = dict_new_mut();

		mak4_put(binding, "screen", screen);
		mak4_put(binding, "display",
		         MSG1(id, CLS("NSNumber"),
		              "numberWithUnsignedInt:", unsigned int, disp));
		mak4_put(binding, "parent",
		         MSG1(id, CLS("NSNumber"),
		              "numberWithUnsignedLongLong:",
		              unsigned long long, parent));
		mak4_put(binding, "space",
		         MSG1(id, CLS("NSNumber"),
		              "numberWithUnsignedLongLong:",
		              unsigned long long, space));
		mak4_put(binding, "fullscreen",
		         mak4_integer(fullscreen ? 1 : 0));
		objc_setAssociatedObject(
			p, sel_registerName("mak4OwnedMenuSpace"), binding,
			OBJC_ASSOCIATION_RETAIN_NONATOMIC);
	}
	CFRelease(rm);
	CFRelease(comp);
	return MID(p, "autorelease");
}

static id
make_white_tiff(void)
{
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef ctx = CGBitmapContextCreate(
		NULL, 8, 8, 8, 32, cs,
		kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
	CGImageRef cg;
	id img, tiff;

	CGColorSpaceRelease(cs);
	CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
	CGContextFillRect(ctx, CGRectMake(0, 0, 8, 8));
	cg = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	img = MSG2(id, MID(CLS("NSImage"), "alloc"),
	           "initWithCGImage:size:", CGImageRef, cg, CGSize,
	           CGSizeMake(8, 8));
	CGImageRelease(cg);
	tiff = MID(img, "TIFFRepresentation");
	CFRelease(img);
	return tiff;
}

static void
panel_fixes_checks(id root)
{
	id screen = MID(MID(CLS("NSScreen"), "screens"), "firstObject");

	check_section("Fullscreen popup gating/reveal, recent icons, "
	              "GPU animation, resilience");
	if (screen) {
		uint32_t disp = mak4_screen_display(screen);
		id cap = MSG3(id, MID((id)ensure_cap_host(), "alloc"),
		              "initWithRoot:configuration:menubarOnly:", id,
		              root, id, make_cfg_int_float(0), BOOL, YES);
		id desk = make_remote_menu_panel(screen, disp, 4, 4, NO, 840,
		                                 STR("menu-port"), 11);
		id fs = make_remote_menu_panel(screen, disp, 246, 247, YES,
		                               852, STR("menu-port"), 22);
		id global = make_remote_menu_panel(screen, disp, 0, 0, NO, 860,
		                                   STR("menu-port"), 33);
		id ms = dict_new_mut(), mentry = dict_new_mut();
		id wins2[2] = { desk, fs };
		id wins3[3] = { desk, fs, global };
		id frames;

		MV1(cap, "setCoordinatesStatus:", BOOL, NO);
		kvc_set(cap, "_running", mak4_boolean(1));
		mak4_put(mentry, "port", STR("menu-port"));
		mak4_put(mentry, "window", mak4_integer(22));
		dict_set(ms, mak4_integer(100), arr_of(&mentry, 1));
		kvc_set(cap, "_menuSurfaces", ms);
		kvc_set(cap, "_windows", marr_of(wins2, 2));
		kvc_set(cap, "_currentPanels",
		        MSG1(id, CLS("NSIndexSet"),
		             "indexSetWithIndex:", unsigned long, 1));
		MV(cap, "postSourceLayouts");
		frames = dict_obj(cap_state(cap)->sent_layouts,
		                  STR("menu-port"));
		check_that(mak4_count(frames) == 1 &&
		                   MSG(long,
		                       mak4_get(mak4_at(frames, 0), "window"),
		                       "integerValue") == 22 &&
		                   mak4_double(mak4_get(mak4_at(frames, 0),
		                                        "popup")) == 852.0,
		           "Off-Space desktop panel never emits remote-menu "
		           "slot when fullscreen Space is active");

		kvc_set(cap, "_windows", marr_of(wins3, 3));
		MV(cap, "postSourceLayouts");
		frames = dict_obj(cap_state(cap)->sent_layouts,
		                  STR("menu-port"));
		check_that(mak4_count(frames) == 2 &&
		                   MSG(long,
		                       mak4_get(mak4_at(frames, 0), "window"),
		                       "integerValue") == 22 &&
		                   MSG(long,
		                       mak4_get(mak4_at(frames, 1), "window"),
		                       "integerValue") == 33,
		           "Non-space-scoped panel emits while off-Space "
		           "desktop panel stays gated");
		MV2(cap, "closeWindows:finishMenu:", id, arr_of(wins3, 3),
		    BOOL, NO);
		kvc_set(cap, "_windows", MID(CLS("NSMutableArray"), "array"));
		MV(cap, "stop");
		CFRelease(cap);
	}

	if (screen) {
		Class hc = mak4_panel_host_class();
		id cfg = make_cfg_int_float(0);
		id host;
		uint32_t disp = mak4_screen_display(screen);
		CGRect sf = MSG(CGRect, screen, "frame");
		struct mak4_space_target *targets =
			calloc(1, sizeof(*targets));
		double *reveals = calloc(1, sizeof(*reveals));
		Ivar st_iv = class_getInstanceVariable(hc, "_spaceTargets");
		Ivar cnt_iv =
			class_getInstanceVariable(hc, "_spaceTargetCount");
		Ivar rev_iv = class_getInstanceVariable(hc, "_panelReveals");
		Ivar rev_cnt_iv =
			class_getInstanceVariable(hc, "_panelRevealCount");
		Ivar mot_iv =
			class_getInstanceVariable(hc, "_floatingAnimation");
		size_t one = 1;
		id win = MSG4(id, MID(CLS("NSPanel"), "alloc"),
		              "initWithContentRect:styleMask:backing:defer:",
		              CGRect, CGRectMake(0, 0, CGRectGetWidth(sf), 64),
		              unsigned long, STYLE_BORDERLESS, unsigned long,
		              BACKING_BUFFERED, BOOL, YES);
		id comp = MSG1(id, MID(CLS("NSView"), "alloc"),
		               "initWithFrame:", CGRect,
		               CGRectMake(0, 0, CGRectGetWidth(sf), 48));
		id pv = MSG2(id, MID((id)mak4_panel_preview_class(), "alloc"),
		             "initWithRoot:model:", id, root, id, nil);
		double expected_popup;
		struct mak4_panel_motion motion = { 0 };
		char desk_key[48];
		int step;

		mak4_put(cfg, "thickness", mak4_integer(48));
		mak4_put(cfg, "location", STR("top"));
		host = MSG3(id, MID((id)hc, "alloc"),
		            "initWithRoot:configuration:menubarOnly:", id,
		            root, id, cfg, BOOL, YES);
		MV1(win, "setReleasedWhenClosed:", BOOL, NO);
		MV1(comp, "setIdentifier:", id, STR("mak4.panel-body"));
		MV1(pv, "setFrame:", CGRect, MSG(CGRect, comp, "bounds"));
		MV1(pv, "setDrawsChrome:", BOOL, YES);
		MV1(pv, "setDrawsBackground:", BOOL, NO);
		MV1(comp, "addSubview:", id, pv);
		MV1(MID(win, "contentView"), "addSubview:", id, comp);
		targets[0] = (struct mak4_space_target){ screen, sf,  disp,
		                                         246,    247, 1 };
		reveals[0] = 0.5;
		memcpy((char *)host + ivar_getOffset(st_iv), &targets,
		       sizeof(targets));
		memcpy((char *)host + ivar_getOffset(cnt_iv), &one,
		       sizeof(one));
		memcpy((char *)host + ivar_getOffset(rev_iv), &reveals,
		       sizeof(reveals));
		memcpy((char *)host + ivar_getOffset(rev_cnt_iv), &one,
		       sizeof(one));
		kvc_set(host, "_screens", arr_of(&screen, 1));
		kvc_set(host, "_windows", marr_of(&win, 1));
		MV1(host, "setCoordinatesStatus:", BOOL, NO);
		kvc_set(host, "_running", mak4_boolean(1));
		MV(host, "layoutPanels");
		expected_popup = CGRectGetMaxY(sf) - 48.0 +
		                 mak4_reveal_travel(0.5, 48.0, 0, 0, 0);
		check_that(fabs(mak4_panel_popup_edge(win) - expected_popup) <
		                   1e-6,
		           "Fullscreen partial reveal shifts popup edge by "
		           "mak4_reveal_travel");

		targets[0].fullscreen = 0;
		targets[0].space = 4;
		targets[0].parent = 4;
		reveals[0] = 1.0;
		snprintf(desk_key, sizeof(desk_key), "%u:4", disp);
		MV1(host, "adoptDesktop:", id, STR(desk_key));
		MV1(host, "setTouching:", BOOL, NO);
		kvc_set(host, "_presentationKey", nil);
		MV(host, "layoutPanels");
		{
			id pk_host = MSG3(
				id, MID((id)hc, "alloc"),
				"initWithRoot:configuration:menubarOnly:", id,
				root, id, cfg, BOOL, YES);
			id pk_win = MSG4(
				id, MID(CLS("NSPanel"), "alloc"),
				"initWithContentRect:styleMask:backing:defer:",
				CGRect,
				CGRectMake(0, 0, CGRectGetWidth(sf), 64),
				unsigned long, STYLE_BORDERLESS, unsigned long,
				BACKING_BUFFERED, BOOL, YES);
			id pk_comp =
				MSG1(id, MID(CLS("NSView"), "alloc"),
				     "initWithFrame:", CGRect,
				     CGRectMake(0, 0, CGRectGetWidth(sf), 48));
			id pk_pv = MSG2(
				id,
				MID((id)mak4_panel_preview_class(), "alloc"),
				"initWithRoot:model:", id, root, id, nil);
			struct mak4_space_target *pk_t =
				calloc(1, sizeof(*pk_t));
			double *pk_rev = calloc(1, sizeof(*pk_rev));
			double now = CACurrentMediaTime();
			id bg = kvc_get(pk_host, "_background");
			id k_float, k_dock;
			CGRect pf_float, pf_dock;
			struct mak4_panel_motion pk_mot = { 0 };

			MV1(pk_win, "setReleasedWhenClosed:", BOOL, NO);
			MV1(pk_comp, "setIdentifier:", id,
			    STR("mak4.panel-body"));
			MV1(pk_pv, "setFrame:", CGRect,
			    MSG(CGRect, pk_comp, "bounds"));
			MV1(pk_pv, "setDrawsChrome:", BOOL, YES);
			MV1(pk_pv, "setDrawsBackground:", BOOL, NO);
			MV1(pk_comp, "addSubview:", id, pk_pv);
			MV1(MID(pk_win, "contentView"), "addSubview:", id,
			    pk_comp);
			pk_t[0] = (struct mak4_space_target){ screen, sf, disp,
			                                      4,      4,  0 };
			pk_rev[0] = 1.0;
			memcpy((char *)pk_host + ivar_getOffset(st_iv), &pk_t,
			       sizeof(pk_t));
			memcpy((char *)pk_host + ivar_getOffset(cnt_iv), &one,
			       sizeof(one));
			memcpy((char *)pk_host + ivar_getOffset(rev_iv),
			       &pk_rev, sizeof(pk_rev));
			memcpy((char *)pk_host + ivar_getOffset(rev_cnt_iv),
			       &one, sizeof(one));
			kvc_set(pk_host, "_screens", arr_of(&screen, 1));
			kvc_set(pk_host, "_windows", marr_of(&pk_win, 1));
			MV1(pk_host, "setCoordinatesStatus:", BOOL, NO);
			kvc_set(pk_host, "_running", mak4_boolean(1));
			MV1(pk_host, "adoptDesktop:", id, STR(desk_key));
			MV1(pk_host, "setTouching:", BOOL, NO);
			MV(pk_host, "layoutPanels");

			pk_mot = (struct mak4_panel_motion){ 2e-5, 0.0, now };
			memcpy((char *)pk_host + ivar_getOffset(mot_iv),
			       &pk_mot, sizeof(pk_mot));
			kvc_set(pk_host, "_presentationKey", nil);
			MV1(pk_host, "layoutAnimatingPanelsAt:", double, now);
			k_float = kvc_get(pk_host, "_presentationKey");
			if (k_float)
				CFRetain(k_float);
			pf_float = MSG1(CGRect, bg,
			                "panelFrameAtIndex:", size_t, 0);

			pk_mot = (struct mak4_panel_motion){ 0.0, 0.0, 0.0 };
			memcpy((char *)pk_host + ivar_getOffset(mot_iv),
			       &pk_mot, sizeof(pk_mot));
			MV(pk_host, "layoutPanels");
			k_dock = kvc_get(pk_host, "_presentationKey");
			pf_dock = MSG1(CGRect, bg,
			               "panelFrameAtIndex:", size_t, 0);
			check_that(
				k_float && k_dock &&
					!MSG1(BOOL, k_float, "isEqual:", id,
					      k_dock) &&
					MSG1(BOOL, k_float, "isEqual:", id,
					     STR("0.000020:1,")) &&
					MSG1(BOOL, k_dock, "isEqual:", id,
					     STR("0.000000:0,")) &&
					CGRectGetWidth(pf_float) <
						CGRectGetWidth(pf_dock) &&
					fabs(CGRectGetWidth(pf_dock) -
					     sf.size.width) < 1e-6,
				"presentation_key distinguishes 2e-5 "
				"floating endpoint from 0.0 docked endpoint");
			if (k_float)
				CFRelease(k_float);
			MV2(pk_host, "closeWindows:finishMenu:", id,
			    arr_of(&pk_win, 1), BOOL, NO);
			kvc_set(pk_host, "_windows",
			        MID(CLS("NSMutableArray"), "array"));
			MV(pk_host, "stop");
			CFRelease(pk_pv);
			CFRelease(pk_comp);
			CFRelease(pk_win);
			CFRelease(pk_host);
		}
		{
			id bad_host = MSG3(
				id, MID((id)hc, "alloc"),
				"initWithRoot:configuration:menubarOnly:", id,
				root, id, cfg, BOOL, YES);
			id bad_win = MSG4(
				id, MID(CLS("NSPanel"), "alloc"),
				"initWithContentRect:styleMask:backing:defer:",
				CGRect, CGRectMake(-20000, -20000, 40, 20),
				unsigned long, STYLE_BORDERLESS, unsigned long,
				BACKING_BUFFERED, BOOL, NO);
			struct mak4_space_target *bad_t =
				calloc(1, sizeof(*bad_t));

			MV1(bad_win, "setReleasedWhenClosed:", BOOL, NO);
			bad_t[0] = (struct mak4_space_target){ nil, sf, disp,
			                                       4,   4,  0 };
			memcpy((char *)bad_host + ivar_getOffset(st_iv),
			       &bad_t, sizeof(bad_t));
			memcpy((char *)bad_host + ivar_getOffset(cnt_iv), &one,
			       sizeof(one));
			kvc_set(bad_host, "_windows", marr_of(&bad_win, 1));
			kvc_set(bad_host, "_screens", arr_of(&screen, 1));
			MV1(bad_host, "setCoordinatesStatus:", BOOL, NO);
			kvc_set(bad_host, "_running", mak4_boolean(1));
			MV(bad_host, "layoutPanels");
			check_that(kvc_get(bad_host, "_presentationKey") ==
			                   nil,
			           "Failed layout background update leaves "
			           "presentation_key unset");
			MV2(bad_host, "closeWindows:finishMenu:", id,
			    arr_of(&bad_win, 1), BOOL, NO);
			kvc_set(bad_host, "_windows",
			        MID(CLS("NSMutableArray"), "array"));
			MV(bad_host, "stop");
			CFRelease(bad_win);
			CFRelease(bad_host);
		}
		kvc_set(host, "_animationFrames", num_ul(0));
		kvc_set(host, "_animationMax", mak4_number(0.0));
		MV1(host, "setTouching:", BOOL, YES);
		for (step = 1; step <= 14; step++) {
			memcpy(&motion, (char *)host + ivar_getOffset(mot_iv),
			       sizeof(motion));
			motion.started = CACurrentMediaTime() - (step * 0.015);
			memcpy((char *)host + ivar_getOffset(mot_iv), &motion,
			       sizeof(motion));
			MV(host, "animatePanel");
		}
		check_that(
			MSG(unsigned long, kvc_get(host, "_animationFrames"),
			    "unsignedLongValue") >= 12 &&
				!mak4_flag(kvc_get(
					host, "_sourceLayoutsDeferred")) &&
				!mak4_flag(kvc_get(host,
				                   "_inputRegionsDeferred")),
			"Continuous GPU animation steps smoothly (>9 "
			"frames) and flushes deferred state on settle");
		check_that(mak4_double(kvc_get(host, "_animationMax")) *
		                           1000.0 <
		                   20.0,
		           "Continuous GPU animation frame cost stays low");

		MV2(host, "closeWindows:finishMenu:", id, arr_of(&win, 1),
		    BOOL, NO);
		{
			Method scr_m = class_getClassMethod(
				objc_getClass("NSScreen"),
				sel_registerName("screens"));
			IMP orig_screens =
				scr_m ? method_getImplementation(scr_m) : NULL;
			id retry_win = MSG4(
				id, MID(CLS("NSPanel"), "alloc"),
				"initWithContentRect:styleMask:backing:defer:",
				CGRect, CGRectMake(-20000, -20000, 40, 20),
				unsigned long, STYLE_BORDERLESS, unsigned long,
				BACKING_BUFFERED, BOOL, NO);

			MV1(retry_win, "setReleasedWhenClosed:", BOOL, NO);
			kvc_set(host, "_windows", marr_of(&retry_win, 1));
			if (scr_m)
				method_setImplementation(scr_m,
				                         (IMP)empty_screens);
			MV(host, "buildWindows");
			if (scr_m)
				method_setImplementation(scr_m, orig_screens);
			check_that(mak4_flag(kvc_get(host,
			                             "_topologyRetryPending")),
			           "buildWindows schedules topology retry "
			           "even when _windows is non-empty");
			MV2(host, "closeWindows:finishMenu:", id,
			    arr_of(&retry_win, 1), BOOL, NO);
			kvc_set(host, "_windows",
			        MID(CLS("NSMutableArray"), "array"));
			CFRelease(retry_win);
		}
		{
			id mhost = MSG3(
				id, MID((id)ensure_mb_fixture(), "alloc"),
				"initWithRoot:configuration:menubarOnly:", id,
				root, id, cfg, BOOL, YES);
			id s10 = dict_new_mut(), disp_d = dict_new_mut(),
			   mtopo;
			size_t cur_n;
			struct mak4_space_target *mt;

			mak4_put(s10, "id64", mak4_integer(10));
			mak4_put(s10, "type", mak4_integer(0));
			mak4_put(disp_d, "Display Identifier", STR("Main"));
			mak4_put(disp_d, "Current Space", s10);
			mak4_put(disp_d, "Spaces", arr_of(&s10, 1));
			mtopo = arr_of(&disp_d, 1);
			cur_n = mak4_space_targets(mtopo, NULL, 0);
			mt = cur_n ? calloc(cur_n, sizeof(*mt)) : NULL;
			if (mt) {
				mak4_space_targets(mtopo, mt, cur_n);
				memcpy((char *)mhost + ivar_getOffset(st_iv),
				       &mt, sizeof(mt));
				memcpy((char *)mhost + ivar_getOffset(cnt_iv),
				       &cur_n, sizeof(cur_n));
				kvc_set(mhost, "_spaceTopology", mtopo);
				MV1(mhost, "setCoordinatesStatus:", BOOL, NO);
				kvc_set(mhost, "_running", mak4_boolean(1));
				MV(mhost, "measure");
				mt[0].frame.size.width += 100.0;
				MV(mhost, "measure");
				check_that(mb_state(mhost)->builds == 1,
				           "measure rebuilds windows when "
				           "a target frame changes");
			}
			MV(mhost, "stop");
			CFRelease(mhost);
		}
		kvc_set(host, "_observers",
		        MID(CLS("NSMutableArray"), "array"));
		MSG3(void, host, "observe:name:block:", id,
		     MID(CLS("NSNotificationCenter"), "defaultCenter"), id,
		     STR("mak4.test.throw"), void (^)(id, id), ^(id o, id n) {
		       (void)o;
		       (void)n;
		       mak4_raise(NSGenericException,
			          "synthetic test exception");
		     });
		MV2(MID(CLS("NSNotificationCenter"), "defaultCenter"),
		    "postNotificationName:object:", id, STR("mak4.test.throw"),
		    id, nil);
		test_pump_app_for(.02);
		check_that(YES, "Empty topology and observer exceptions are "
		                "handled safely without exit");
		MV(host, "stop");
		CFRelease(pv);
		CFRelease(comp);
		CFRelease(win);
		CFRelease(host);
	}

	{
		char tmp_dir[PATH_MAX], non_img[PATH_MAX],
			recent_doc[PATH_MAX];
		id model = MID(MID((id)ensure_recent_menu(), "alloc"), "init");
		struct recent_data *rd = recent_state(model);
		id tiff = make_white_tiff();
		id app = dict_new_mut(), recents = dict_new_mut();
		id rec_url, wins = dict_new_mut(), win0 = dict_new_mut();
		id menus = dict_new_mut(), m[4], menu;
		id r_it, w_it, f_it, s_it, fb_it, ms_it;

		test_mkdtemp(tmp_dir, sizeof(tmp_dir), "panel-host");
		snprintf(non_img, sizeof(non_img), "%s/doc-fallback.txt",
		         tmp_dir);
		snprintf(recent_doc, sizeof(recent_doc), "%s/recent-doc.txt",
		         tmp_dir);
		test_write_text(non_img, "plain text");
		test_write_text(recent_doc, "recent text");

		mak4_put(app, "pid", mak4_integer(4321));
		mak4_put(app, "label", STR("IconApp"));
		mak4_put(app, "bundleIdentifier", STR("com.example.iconapp"));
		mak4_put(app, "url", STR("file:///Applications/IconApp.app"));
		mak4_put(app, "active", mak4_boolean(1));
		mak4_put(app, "hidden", mak4_boolean(0));
		mak4_assign(&rd->fake_apps, arr_of(&app, 1));

		rec_url = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id,
		               STR(recent_doc));
		mak4_put(recents, "com.example.iconapp", arr_of(&rec_url, 1));
		mak4_assign(&rd->fake_recents, recents);

		mak4_put(win0, "wid", mak4_integer(10));
		mak4_put(win0, "title", STR("OpenDocWin"));
		mak4_put(win0, "active", mak4_boolean(1));
		mak4_put(win0, "minimized", mak4_boolean(0));
		dict_set(wins, mak4_integer(4321), arr_of(&win0, 1));
		mak4_assign(&rd->fake_windows, wins);

		m[0] = dict_new_mut();
		mak4_put(m[0], "name", STR("FlatIcon"));
		mak4_put(m[0], "command", mak4_integer(2));
		mak4_put(m[0], "tag", mak4_integer(1));
		mak4_put(m[0], "flat-icon", tiff);

		m[1] = dict_new_mut();
		mak4_put(m[1], "name", STR("SysIcon"));
		mak4_put(m[1], "command", mak4_integer(2));
		mak4_put(m[1], "tag", mak4_integer(2));
		mak4_put(m[1], "system-icon", mak4_integer(0x6777696e));

		m[2] = dict_new_mut();
		mak4_put(m[2], "name", STR("FallbackPath"));
		mak4_put(m[2], "command", mak4_integer(2));
		mak4_put(m[2], "tag", mak4_integer(3));
		mak4_put(m[2], "icon-path", STR(non_img));

		m[3] = dict_new_mut();
		mak4_put(m[3], "name", STR("MissingPath"));
		mak4_put(m[3], "command", mak4_integer(2));
		mak4_put(m[3], "tag", mak4_integer(4));
		mak4_put(m[3], "icon-path",
		         STR("/nonexistent/mak4-missing-icon.png"));

		dict_set(menus, mak4_integer(4321), arr_of(m, 4));
		mak4_assign(&rd->fake_app_menus, menus);

		MV(model, "refresh");
		menu = MSG1(id, model, "contextMenuForItem:", id,
		            STR("file:///Applications/IconApp.app"));
		r_it = MSG1(id, menu, "itemWithTitle:", id,
		            STR("recent-doc.txt"));
		w_it = MSG1(id, menu, "itemWithTitle:", id, STR("OpenDocWin"));
		f_it = MSG1(id, menu, "itemWithTitle:", id, STR("FlatIcon"));
		s_it = MSG1(id, menu, "itemWithTitle:", id, STR("SysIcon"));
		fb_it = MSG1(id, menu, "itemWithTitle:", id,
		             STR("FallbackPath"));
		ms_it = MSG1(id, menu, "itemWithTitle:", id,
		             STR("MissingPath"));
		check_that(MID(r_it, "image") != nil &&
		                   CGSizeEqualToSize(MSG(CGSize,
		                                         MID(r_it, "image"),
		                                         "size"),
		                                     CGSizeMake(16, 16)) &&
		                   menu_item_visibility(r_it) == 1,
		           "Recent document item receives 16x16 icon with "
		           "preferredImageVisibility == 1");
		check_that(MID(w_it, "image") != nil &&
		                   menu_item_visibility(w_it) == 1 &&
		                   MID(f_it, "image") != nil &&
		                   menu_item_visibility(f_it) == 1 &&
		                   MID(s_it, "image") != nil &&
		                   menu_item_visibility(s_it) == 1,
		           "Open window, flat-icon and system-icon menu "
		           "items set preferredImageVisibility == 1");
		check_that(MID(fb_it, "image") != nil &&
		                   CGSizeEqualToSize(MSG(CGSize,
		                                         MID(fb_it, "image"),
		                                         "size"),
		                                     CGSizeMake(16, 16)) &&
		                   menu_item_visibility(fb_it) == 1 &&
		                   MID(ms_it, "image") == nil,
		           "icon-path falls back to workspace iconForFile "
		           "when path exists and stays nil when missing");
		CFRelease(model);
		test_rmtree(tmp_dir);
	}
}

static int
update_schedule(id root)
{
	static const struct {
		uint32_t ev;
		unsigned long snaps;
		unsigned long notices;
		int dirty;
		const char *msg;
	} evs[] = {
		{ 0x330, 4, 0, 0,
		  "Space-departure notification 0x330 is ignored" },
		{ 0x32b, 4, 0, 0,
		  "Window event 0x32b refreshes frames without invalidating "
		  "coverage" },
		{ 0x324, 5, 1, 1,
		  "Window event 0x324 schedules and completes coverage "
		  "update" },
		{ 0x326, 6, 2, 1,
		  "Window event 0x326 triggers a coverage update" },
	};
	id cfg = dict_new_mut();
	id host;
	size_t i;

	mak4_put(cfg, "panelCovered", mak4_boolean(0));
	host = MSG2(id, MID((id)ensure_sched_fixture(), "alloc"),
	            "initWithRoot:configuration:", id, root, id, cfg);
	MV1(host, "setCoordinatesStatus:", BOOL, NO);
	kvc_set(host, "running", mak4_boolean(1));
	MV(host, "scheduleMeasure");
	MV1(host, "scheduleFrameRefreshWithCoverage:", BOOL, NO);
	test_pump_app_for(.04);
	check_that(MSG(unsigned long, kvc_get(host, "snapshots"),
	               "unsignedLongValue") == 1,
	           "Measure before frame refresh consumes coverage only once");
	MV(host, "scheduleFrameRefresh");
	MV(host, "scheduleMeasure");
	test_pump_app_for(.04);
	check_that(MSG(unsigned long, kvc_get(host, "snapshots"),
	               "unsignedLongValue") == 2,
	           "Frame refresh before measure consumes coverage only once");
	MV(host, "scheduleMeasure");
	MV(host, "measure");
	MV1(host, "scheduleFrameRefreshWithCoverage:", BOOL, NO);
	test_pump_app_for(.04);
	check_that(MSG(unsigned long, kvc_get(host, "snapshots"),
	               "unsignedLongValue") == 3,
	           "A synchronous Space measurement survives the later frame "
	           "refresh");
	MV1(host, "scheduleFrameRefreshWithCoverage:", BOOL, NO);
	MV(host, "scheduleFrameRefresh");
	test_pump_app_for(.04);
	check_that(MSG(unsigned long, kvc_get(host, "snapshots"),
	               "unsignedLongValue") == 4,
	           "A new window invalidates coverage even with a refresh "
	           "already queued");

	MV(host, "handleApplicationActivated");
	test_pump_app_for(.04);
	check_that(MSG(unsigned long, kvc_get(host, "snapshots"),
	               "unsignedLongValue") == 4 &&
	                   !MSG(BOOL, host, "coverageDirty"),
	           "Application activation refreshes front menus without "
	           "marking coverage dirty");
	for (i = 0; i < TEST_LEN(evs); i++) {
		MV1(host, "handleWindowEvent:", uint32_t, evs[i].ev);
		if (evs[i].dirty)
			check_that(MSG(BOOL, host, "coverageDirty"),
			           evs[i].msg);
		test_pump_app_for(.04);
		check_that(MSG(unsigned long, kvc_get(host, "snapshots"),
		               "unsignedLongValue") == evs[i].snaps &&
		                   MSG(unsigned long,
		                       kvc_get(host, "coverageNotices"),
		                       "unsignedLongValue") ==
		                           evs[i].notices &&
		                   !MSG(BOOL, host, "coverageDirty"),
		           evs[i].msg);
	}
	MV(host, "handleActiveSpaceDidChange");
	check_that(!MSG(BOOL, host, "coverageDirty"),
	           "Active Space change does not mark coverage dirty");
	test_pump_app_for(.04);
	check_that(MSG(unsigned long, kvc_get(host, "snapshots"),
	               "unsignedLongValue") == 6,
	           "Active Space change causes zero post-switch coverage "
	           "snapshots");

	{
		id p = MSG4(id, MID(CLS("NSPanel"), "alloc"),
		            "initWithContentRect:styleMask:backing:defer:",
		            CGRect, CGRectMake(-20000, -20000, 40, 20),
		            unsigned long, STYLE_BORDERLESS, unsigned long,
		            BACKING_BUFFERED, BOOL, NO);
		id unoccluded = kvc_get(host, "_unoccludedWindows");

		MV1(p, "setReleasedWhenClosed:", BOOL, NO);
		MV1(kvc_get(host, "_windows"), "addObject:", id, p);
		MV1(host, "updateOcclusionForWindow:", id, p);
		check_that(mak4_count(unoccluded) == 0,
		           "Hidden panel stays out of unoccluded set");
		MV2(host, "closeWindows:finishMenu:", id, arr_of(&p, 1), BOOL,
		    NO);
		MV(kvc_get(host, "_windows"), "removeAllObjects");
		check_that(mak4_count(unoccluded) == 0,
		           "Closing windows cleans up occlusion state");
		CFRelease(p);
	}
	kvc_set(host, "running", mak4_boolean(0));
	CFRelease(host);

	{
		id anim = MSG3(id, MID((id)ensure_sl_fixture(), "alloc"),
		               "initWithRoot:configuration:menubarOnly:", id,
		               root, id, make_cfg_int_float(0), BOOL, YES);
		Ivar mot_iv = class_getInstanceVariable(
			mak4_panel_host_class(), "_floatingAnimation");
		struct mak4_panel_motion motion = { 0 };

		MV1(anim, "setCoordinatesStatus:", BOOL, NO);
		kvc_set(anim, "running", mak4_boolean(1));
		MV1(anim, "adoptDesktop:", id, STR("desktop-a"));
		MV1(anim, "setTouching:", BOOL, YES);
		check_that(mot_iv != NULL, "Floating motion ivar exists");
		MV(anim, "layoutPanels");
		check_that(sl_state(anim)->layout_posts == 0 &&
		                   mak4_flag(kvc_get(
					   anim, "_sourceLayoutsDeferred")),
		           "Active floating animation defers "
		           "postSourceLayouts during layoutPanels");
		MV(anim, "animatePanel");
		check_that(sl_state(anim)->layout_posts == 0 &&
		                   mak4_flag(kvc_get(
					   anim, "_sourceLayoutsDeferred")),
		           "Mid-animation frames do not fire "
		           "postSourceLayouts");
		memcpy(&motion, (char *)anim + ivar_getOffset(mot_iv),
		       sizeof(motion));
		motion.started -= 1.0;
		memcpy((char *)anim + ivar_getOffset(mot_iv), &motion,
		       sizeof(motion));
		MV(anim, "animatePanel");
		check_that(sl_state(anim)->layout_posts == 1 &&
		                   !mak4_flag(kvc_get(
					   anim, "_sourceLayoutsDeferred")),
		           "Settled final frame flushes deferred "
		           "postSourceLayouts once");
		kvc_set(anim, "_sourceLayoutsDeferred", mak4_boolean(1));
		MV(anim, "animatePanel");
		check_that(sl_state(anim)->layout_posts == 2 &&
		                   !mak4_flag(kvc_get(
					   anim, "_sourceLayoutsDeferred")),
		           "Settled frame with unchanged rounded gap flushes "
		           "deferred postSourceLayouts");
		MV(anim, "animatePanel");
		check_that(sl_state(anim)->layout_posts == 2,
		           "Repeated animatePanel after settle does not "
		           "repost source layouts");
		MV(anim, "layoutPanels");
		check_that(sl_state(anim)->layout_posts == 3,
		           "Discrete layoutPanels after settle posts source "
		           "layouts immediately");
		MV(anim, "stop");
		CFRelease(anim);
	}
	{
		id wake_host =
			MSG3(id, MID((id)ensure_sched_fixture(), "alloc"),
			     "initWithRoot:configuration:menubarOnly:", id,
			     root, id, make_cfg_int_float(0), BOOL, YES);
		id wnc = MID(MID(CLS("NSWorkspace"), "sharedWorkspace"),
		             "notificationCenter");
		id names[3];
		size_t ni;
		id dl_after;

		names[0] = NSWorkspaceDidWakeNotification;
		names[1] = NSWorkspaceScreensDidWakeNotification;
		names[2] = NSWorkspaceSessionDidBecomeActiveNotification;
		MV1(wake_host, "setCoordinatesStatus:", BOOL, NO);
		kvc_set(wake_host, "running", mak4_boolean(1));
		MV(wake_host, "observeWake");
		for (ni = 0; ni < 3; ni++) {
			id dl = MID(MID((id)ensure_fake_dl(), "alloc"),
			            "init");

			kvc_set(wake_host, "_floatingDisplayLink", dl);
			MV2(wnc, "postNotificationName:object:", id, names[ni],
			    id, nil);
			test_pump_app_for(.04);
			check_that(fake_dl_state(dl)->invalidated == 1 &&
			                   kvc_get(wake_host,
			                           "_floatingDisplayLink") ==
			                           nil &&
			                   MSG(unsigned long,
			                       kvc_get(wake_host, "snapshots"),
			                       "unsignedLongValue") == ni + 1,
			           "Wake and session notifications invalidate "
			           "floating_display_link and refresh");
			CFRelease(dl);
		}
		MV(wake_host, "stop");
		dl_after = MID(MID((id)ensure_fake_dl(), "alloc"), "init");
		kvc_set(wake_host, "_floatingDisplayLink", dl_after);
		kvc_set(wake_host, "running", mak4_boolean(1));
		MV2(wnc, "postNotificationName:object:", id, names[0], id,
		    nil);
		test_pump_app_for(.04);
		check_that(fake_dl_state(dl_after)->invalidated == 0 &&
		                   kvc_get(wake_host,
		                           "_floatingDisplayLink") == dl_after,
		           "stop removes wake workspace observers cleanly");
		kvc_set(wake_host, "_floatingDisplayLink", nil);
		kvc_set(wake_host, "running", mak4_boolean(0));
		CFRelease(dl_after);
		CFRelease(wake_host);
	}
	panel_fixes_checks(root);
	return check_finish("Panel update scheduling");
}

struct gone_ctx {
	id tray;
	id menus;
	pid_t pid;
};

static int
owner_gone_pred(void *ctx)
{
	struct gone_ctx *c = ctx;
	id k = mak4_integer(c->pid);

	return !dict_obj(c->tray, k) && !dict_obj(c->menus, k);
}

static int
owner_watch(id root)
{
	id released = nil;
	struct mak4_window_events *events;
	id loaded;

	{
		void *pool = objc_autoreleasePoolPush();
		id host = MSG2(id, MID((id)mak4_panel_host_class(), "alloc"),
		               "initWithRoot:configuration:", id, root, id,
		               MID(CLS("NSDictionary"), "dictionary"));
		id watches, token, rebinds;
		int same;
		unsigned i;
		char msg[32];

		objc_initWeak(&released, host);
		MV1(host, "watchOwner:", pid_t, getpid());
		watches = kvc_get(host, "ownerExits");
		token = dict_obj(watches, mak4_integer(getpid()));
		same = token && MSG(void *, token, "pointerValue") != NULL;
		for (i = 0; i < 1000; i++) {
			MV1(host, "watchOwner:", pid_t, getpid());
			same &= (dict_obj(watches, mak4_integer(getpid())) ==
			         token);
		}
		check_that(same && mak4_count(watches) == 1,
		           "Host announcements retain one watcher and one "
		           "token for an unchanged process");
		rebinds = kvc_get(host, "statusRebinds");
		dict_set(rebinds, mak4_integer(getpid()), mak4_integer(123));
		snprintf(msg, sizeof(msg), "%d -1", getpid());
		MV1(host, "statusChanged:", id, STR(msg));
		check_that(mak4_count(rebinds) == 0 &&
		                   mak4_count(watches) == 0,
		           "Retired status owners release rebind state and "
		           "their exit watcher");
		snprintf(msg, sizeof(msg), "%d 0", getpid());
		MV1(host, "statusChanged:", id, STR(msg));
		check_that(mak4_count(watches) == 1,
		           "A retired owner can announce a new item and "
		           "receive a fresh watcher");
		snprintf(msg, sizeof(msg), "%d -1", getpid());
		MV1(host, "statusChanged:", id, STR(msg));
		CFRelease(host);
		objc_autoreleasePoolPop(pool);
	}
	{
		void *pool = objc_autoreleasePoolPush();
		id host = MSG2(id, MID((id)ensure_sched_fixture(), "alloc"),
		               "initWithRoot:configuration:", id, root, id,
		               MID(CLS("NSDictionary"), "dictionary"));
		id arg0 = STR("0.2");
		id transient =
			MSG2(id, CLS("NSTask"),
			     "launchedTaskWithLaunchPath:arguments:", id,
			     STR("/bin/sleep"), id, arr_of(&arg0, 1));
		pid_t gone = MSG(pid_t, transient, "processIdentifier");
		id surf = dict_new_mut(), tp = dict_new_mut();
		id mp = dict_new_mut(), tray, menus, watches;
		struct gone_ctx gc;

		MV1(host, "setCoordinatesStatus:", BOOL, YES);
		mak4_put(surf, "window", mak4_integer(125));
		mak4_put(surf, "context", mak4_integer(0));
		mak4_put(surf, "x", mak4_integer(-32));
		mak4_put(surf, "y", mak4_integer(0));
		mak4_put(surf, "width", mak4_integer(32));
		mak4_put(surf, "height", mak4_integer(48));
		mak4_put(tp, "pid", mak4_integer(gone));
		mak4_put(tp, "surfaces", arr_of(&surf, 1));
		MV2(host, "remoteChanged:kind:", id, mak4_remote_encode(tp),
		    id, STR("tray"));

		mak4_put(mp, "pid", mak4_integer(gone));
		mak4_put(mp, "end", mak4_integer(100));
		mak4_put(mp, "surfaces", MID(CLS("NSArray"), "array"));
		MV2(host, "remoteChanged:kind:", id, mak4_remote_encode(mp),
		    id, STR("menu"));

		tray = kvc_get(host, "traySurfaces");
		menus = kvc_get(host, "menuSurfaces");
		watches = kvc_get(host, "ownerExits");
		check_that(dict_obj(tray, mak4_integer(gone)) &&
		                   dict_obj(menus, mak4_integer(gone)) &&
		                   dict_obj(watches, mak4_integer(gone)),
		           "A publishing owner's tray and menu content is "
		           "held and watched");
		MV(transient, "waitUntilExit");
		gc = (struct gone_ctx){ tray, menus, gone };
		test_pump_app_until(owner_gone_pred, &gc, 2);
		check_that(!dict_obj(tray, mak4_integer(gone)) &&
		                   !dict_obj(menus, mak4_integer(gone)) &&
		                   !dict_obj(watches, mak4_integer(gone)),
		           "An owner's tray and menu content leaves with "
		           "its process");
		MV1(host, "setCoordinatesStatus:", BOOL, NO);
		CFRelease(host);
		objc_autoreleasePoolPop(pool);
	}
	test_pump_app_for(.04);
	loaded = objc_loadWeakRetained(&released);
	check_that(loaded == nil,
	           "Exit watcher callbacks do not retain the host after "
	           "teardown");
	if (loaded)
		CFRelease(loaded);
	objc_destroyWeak(&released);
	{
		void *pool = objc_autoreleasePoolPush();
		id host = MSG2(id, MID((id)mak4_panel_host_class(), "alloc"),
		               "initWithRoot:configuration:", id, root, id,
		               MID(CLS("NSDictionary"), "dictionary"));
		struct mak4_window_events *ev = mak4_window_events_start(
			^(uint32_t type, uint32_t window) {
			  (void)type;
			  (void)window;
			});
		Ivar field = class_getInstanceVariable(mak4_panel_host_class(),
		                                       "_windowEvents");

		check_that(ev && field,
		           "Coverage watcher can belong to an unstarted host");
		if (ev && field)
			memcpy((char *)host + ivar_getOffset(field), &ev,
			       sizeof(ev));
		else
			mak4_window_events_stop(ev);
		CFRelease(host);
		objc_autoreleasePoolPop(pool);
	}
	events = mak4_window_events_start(^(uint32_t type, uint32_t window) {
	  (void)type;
	  (void)window;
	});
	check_that(events != NULL,
	           "Host deallocation releases coverage subscriptions "
	           "without an explicit stop");
	mak4_window_events_stop(events);
	return check_finish("Panel owner watcher");
}

static int
status_startup(id root)
{
	unsigned mode;

	check_that(class_getInstanceVariable(mak4_panel_host_class(),
	                                     "_statusScanTimer") == NULL,
	           "Periodic 5s status scan timer removed");
	{
		char tmp_root[PATH_MAX];
		const char *prev_tmp = getenv("TMPDIR");
		char *saved_tmp = prev_tmp ? strdup(prev_tmp) : NULL;
		id empty = MID(CLS("NSDictionary"), "dictionary");
		id ev, coalesce;

		test_mkdtemp(tmp_root, sizeof(tmp_root), "status-startup");
		setenv("TMPDIR", tmp_root, 1);
		ev = MSG3(id, MID((id)ensure_ss_fixture(), "alloc"),
		          "initWithRoot:configuration:menubarOnly:", id, root,
		          id, empty, BOOL, YES);
		MV1(ev, "handleApplicationLaunched:", id, nil);
		MV1(ev, "handleApplicationTerminated:", pid_t, 0);
		check_that(ss_state(ev)->completions == 2,
		           "Launch and termination events trigger status "
		           "owner discovery");
		coalesce = MSG3(id, MID((id)mak4_panel_host_class(), "alloc"),
		                "initWithRoot:configuration:menubarOnly:", id,
		                root, id, empty, BOOL, YES);
		MV1(coalesce, "setOwnsSessionEndpoint:", BOOL, YES);
		MV1(coalesce, "setCoordinatesStatus:", BOOL, YES);
		kvc_set(coalesce, "_running", mak4_boolean(1));
		kvc_set(coalesce, "_statusScanPending", mak4_boolean(1));
		MV(coalesce, "statusItemsChanged");
		check_that(mak4_flag(kvc_get(coalesce, "_statusScanQueued")),
		           "In-flight status discovery coalesces subsequent "
		           "events");
		kvc_set(coalesce, "_running", mak4_boolean(0));
		MV(coalesce, "stop");
		kvc_set(ev, "_running", mak4_boolean(0));
		MV(ev, "stop");
		CFRelease(coalesce);
		CFRelease(ev);
		test_pump_app_for(.05);
		if (saved_tmp) {
			setenv("TMPDIR", saved_tmp, 1);
			free(saved_tmp);
		} else {
			unsetenv("TMPDIR");
		}
		test_rmtree(tmp_root);
	}
	for (mode = 0; mode < 2; mode++) {
		pid_t controller = fork();
		char token[64], notice[128];
		id host;

		check_that(controller >= 0,
		           "Startup controller fixture starts");
		if (controller < 0)
			return check_finish("Panel initial status setup");
		if (!controller)
			for (;;)
				pause();
		snprintf(token, sizeof(token), "%d.%llu", controller,
		         (unsigned long long)mak4_status_owner_birth(
				 controller));
		setenv("MAK4_STATUS_SETUP", token, 1);
		host = MSG2(id, MID((id)ensure_ss_fixture(), "alloc"),
		            "initWithRoot:configuration:", id, root, id,
		            MID(CLS("NSDictionary"), "dictionary"));
		MV(host, "beginStatusStartup");
		test_pump_app_for(.02);
		check_that(ss_state(host)->completions == 0,
		           "Initial controller owns discovery before "
		           "completion");
		if (!mode) {
			snprintf(notice, sizeof(notice),
			         "org.mak4.panel.status-setup.%s", token);
			notify_post(notice);
			test_pump_app_for(.05);
			check_that(ss_state(host)->completions == 1,
			           "Setup completion resumes deferred "
			           "discovery");
			notify_post(notice);
			test_pump_app_for(.02);
			check_that(ss_state(host)->completions == 1,
			           "Repeated completion does not rediscover "
			           "owners");
		}
		kill(controller, SIGTERM);
		waitpid(controller, NULL, 0);
		test_pump_app_for(.05);
		check_that(
			ss_state(host)->completions == 1,
			mode ? "Controller exit resumes deferred discovery" :
			       "Controller exit after completion does not "
			       "rediscover owners");
		MV(host, "stop");
		CFRelease(host);
	}
	unsetenv("MAK4_STATUS_SETUP");
	return check_finish("Panel initial status setup");
}

int
main(int argc, char **argv)
{
	void *pool = objc_autoreleasePoolPush();
	int rc = 2;

	if (argc == 3) {
		id root = STR(argv[1]);

		test_app_init(0);
		if (!strcmp(argv[2], "--docking-state-only"))
			rc = docking_state(root);
		else if (!strcmp(argv[2], "--owner-watch-only"))
			rc = owner_watch(root);
		else if (!strcmp(argv[2], "--update-schedule-only"))
			rc = update_schedule(root);
		else if (!strcmp(argv[2], "--status-startup-only"))
			rc = status_startup(root);
	}
	objc_autoreleasePoolPop(pool);
	return rc;
}
