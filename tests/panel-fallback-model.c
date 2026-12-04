#define TEST_APPKIT
#define TEST_MACH
#include "helpers.h"
#include <ApplicationServices/ApplicationServices.h>
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurfaceRef.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/menubar/remote.h"
#include "../src/menubar/status-pixels.h"
#include "../src/objc-class.h"
#include "../src/panel/ax-menu-view.h"
#include "../src/panel/menu-query.h"
#include "../src/panel/panel-host.h"
#include "../src/panel/remote-view.h"
#include "../src/panel/tray-layout.h"
#include "check.h"

#define MID(o, s) MSG(id, (o), (s))
#define MV(o, s) MSG(void, (o), (s))
#define MV1(o, s, T, a) MSG1(void, (o), (s), T, (a))
#define MV2(o, s, T1, a, T2, b) MSG2(void, (o), (s), T1, (a), T2, (b))

extern id NSFontAttributeName;

static id fixture_items;
static unsigned title_reads, enabled_reads, geometry_reads;

struct reveal_data {
	unsigned long measures;
	unsigned long signals;
	uint64_t signaled_space;
};

static Class reveal_cls;
static ptrdiff_t reveal_off;

static struct reveal_data *
reveal_state(id self)
{
	return (struct reveal_data *)((char *)self + reveal_off);
}

static void
rf_schedule_reveal(id self, SEL cmd)
{
	(void)cmd;
	reveal_state(self)->measures++;
}

static void
rf_reveal_space(id self, SEL cmd, uint64_t space)
{
	struct reveal_data *d = reveal_state(self);

	(void)cmd;
	d->signals++;
	d->signaled_space = space;
}

static Class
ensure_reveal_fixture(void)
{
	Class type;

	if (reveal_cls)
		return reveal_cls;
	type = mak4_class_allocate(mak4_panel_host_class(),
	                           "RevealNoticeFixture_", &reveal_cls);
	if (!type ||
	    !mak4_class_ivar(type, "data", sizeof(struct reveal_data),
	                     "{RevealNotice=}") ||
	    !mak4_class_method(type, "scheduleRevealMeasure",
	                       (IMP)rf_schedule_reveal, "v@:") ||
	    !mak4_class_method(type, "revealSpace:", (IMP)rf_reveal_space,
	                       "v@:Q"))
		return Nil;
	objc_registerClassPair(type);
	reveal_off = ivar_getOffset(class_getInstanceVariable(type, "data"));
	reveal_cls = type;
	return type;
}

static id
arr_of(id *objs, unsigned long n)
{
	return MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *, objs,
	            unsigned long, n);
}

static id
dict_mut(void)
{
	return MID(CLS("NSMutableDictionary"), "dictionary");
}

static id
dict_obj(id d, id k)
{
	return (d && k) ? MSG1(id, d, "objectForKey:", id, k) : nil;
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
num_uint(unsigned int v)
{
	return MSG1(id, CLS("NSNumber"),
	            "numberWithUnsignedInt:", unsigned int, v);
}

static AXError
fixture_attribute(AXUIElementRef element, CFStringRef attribute,
                  CFTypeRef *value)
{
	id result = nil;

	if (CFEqual(attribute, kAXMenuBarAttribute)) {
		result = MID(CLS("NSDictionary"), "dictionary");
	} else if (CFEqual(attribute, kAXChildrenAttribute)) {
		result = fixture_items;
	} else if (CFEqual(attribute, kAXTitleAttribute)) {
		title_reads++;
		result = mak4_get((id)element, "title");
	} else if (CFEqual(attribute, kAXEnabledAttribute)) {
		enabled_reads++;
		result = mak4_get((id)element, "enabled");
	} else if (CFEqual(attribute, kAXPositionAttribute) ||
	           CFEqual(attribute, kAXSizeAttribute)) {
		geometry_reads++;
	}
	*value = result ? CFRetain((CFTypeRef)result) : NULL;
	return result ? kAXErrorSuccess : kAXErrorAttributeUnsupported;
}

static id
make_surf(long win, int has_x, double x, int has_w, double w, int has_h,
          double h, int has_len, double len, int has_pos, long pos,
          int has_seq, long seq, const char *applet, const char *port)
{
	id d = dict_mut();

	mak4_put(d, "window", mak4_integer(win));
	if (has_x)
		mak4_put(d, "x", mak4_number(x));
	if (has_w)
		mak4_put(d, "width", mak4_number(w));
	if (has_h)
		mak4_put(d, "height", mak4_number(h));
	if (has_len)
		mak4_put(d, "length", mak4_number(len));
	if (has_pos)
		mak4_put(d, "position", mak4_integer(pos));
	if (has_seq)
		mak4_put(d, "sequence", mak4_integer(seq));
	if (applet)
		mak4_put(d, "applet", STR(applet));
	if (port)
		mak4_put(d, "port", STR(port));
	return d;
}

static id
make_group(long pid, id *surfs, unsigned long n)
{
	id g = dict_mut();

	mak4_put(g, "pid", mak4_integer(pid));
	mak4_put(g, "surfaces", arr_of(surfs, n));
	return g;
}

static int
status_total_zero(void *ctx)
{
	return MSG(double, (id)ctx, "statusTotal") == 0.0;
}

static int
port_dead(void *ctx)
{
	mach_port_t receive = *(mach_port_t *)ctx;
	mach_port_type_t cur = 0;

	return mach_port_type(mach_task_self(), receive, &cur) != KERN_SUCCESS;
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	id notices, cfg, ws, front_app, ordered, windows, queried, items;
	id copies, kb_groups, view, other, host, pid, metadata, cache, pixels;
	id slot, bg, cwd, font_attrs, fdict[3];
	pid_t front;
	double width = 0;
	AXUIElementRef app;
	CGRect first, second, copied;
	mach_port_t port;
	IOSurfaceRef surface;
	BOOL launched;
	char msg[64], chan[64];
	int do_stop;

	mak4_panel_host_ax_copy = fixture_attribute;
	test_app_init(0);

	cfg = dict_mut();
	mak4_put(cfg, "integrated", mak4_boolean(1));
	notices =
		MSG2(id, MID((id)ensure_reveal_fixture(), "alloc"),
		     "initWithRoot:configuration:", id, STR("/tmp"), id, cfg);
	ws = MID(CLS("NSWorkspace"), "sharedWorkspace");
	front_app = MID(ws, "frontmostApplication");
	front = front_app ? MSG(pid_t, front_app, "processIdentifier") : 0;

	snprintf(msg, sizeof(msg), "%d 400", front);
	MV1(notices, "menuChanged:", id, STR(msg));
	MV1(notices, "menuChanged:", id, STR(msg));
	check_that(reveal_state(notices)->measures == 1,
	           "Unchanged menu bounds do not schedule a full measure");
	snprintf(msg, sizeof(msg), "%d 400 0.37 716", front);
	MV1(notices, "menuChanged:", id, STR(msg));
	check_that(reveal_state(notices)->signals == 0,
	           "Obsolete reveal amounts are rejected");
	snprintf(msg, sizeof(msg), "%d r717", front);
	MV1(notices, "menuChanged:", id, STR(msg));
	check_that(reveal_state(notices)->measures == 1 &&
	                   reveal_state(notices)->signals == 0,
	           "Retired owner reveal notices cannot wake the host");
	snprintf(msg, sizeof(msg), "%d r718", front);
	MV1(notices, "menuChanged:", id, STR(msg));
	check_that(reveal_state(notices)->measures == 1 &&
	                   reveal_state(notices)->signals == 0,
	           "Retired owner wake-ups cannot change menu bounds or "
	           "measure layout");
	snprintf(msg, sizeof(msg), "%d r-1", front);
	MV1(notices, "menuChanged:", id, STR(msg));
	check_that(reveal_state(notices)->signals == 0,
	           "Malformed reveal identity cannot wake the host");
	snprintf(msg, sizeof(msg), "%d 410", front);
	MV1(notices, "menuChanged:", id, STR(msg));
	check_that(reveal_state(notices)->measures == 2,
	           "A changed title width still schedules layout");
	CFRelease(notices);

	{
		id s1[1] = { make_surf(1, 1, -20, 1, 20, 1, 48, 1, 20, 0, 0, 0,
		                       0, NULL, NULL) };
		id s2[3] = { make_surf(2, 1, -30, 1, 30, 1, 48, 1, 22, 0, 0, 0,
		                       0, "wifi", NULL),
		             make_surf(3, 1, -60, 1, 30, 1, 48, 1, 22, 0, 0, 0,
			               0, "controlcenter", "fixture"),
		             STR("malformed") };
		id gs[2] = { make_group(10, s1, 1), make_group(20, s2, 3) };

		ordered = mak4_tray_layout(arr_of(gs, 2), 48, &width);
		check_that(mak4_count(ordered) == 3 && width == 86 &&
		                   mak4_double(mak4_get(mak4_at(ordered, 2),
		                                        "x")) == -22 &&
		                   mak4_double(mak4_get(mak4_at(ordered, 2),
		                                        "width")) == 22 &&
		                   mak4_double(mak4_get(mak4_at(ordered, 0),
		                                        "x")) == -54 &&
		                   mak4_double(mak4_get(mak4_at(ordered, 1),
		                                        "x")) == -84 &&
		                   mak4_double(mak4_get(mak4_at(ordered, 0),
		                                        "width")) == 30 &&
		                   mak4_double(mak4_get(mak4_at(ordered, 1),
		                                        "width")) == 30,
		           "Every owner's items take Plasma's tray cells; "
		           "Control Centre's expander is nearest the clock");
		check_that(MSG(int, mak4_get(mak4_at(ordered, 2), "pid"),
		               "intValue") == 20 &&
		                   MSG(int,
		                       mak4_get(mak4_at(ordered, 2), "window"),
		                       "intValue") == 3 &&
		                   MSG1(BOOL,
		                        mak4_get(mak4_at(ordered, 2), "port"),
		                        "isEqual:", id, STR("fixture")),
		           "Reordered slots retain their owner and input "
		           "destination");
	}

	{
		id s[1] = { make_surf(4, 0, 0, 0, 0, 1, 48, 1, 38, 0, 0, 0, 0,
		                      NULL, NULL) };
		id g = make_group(20, s, 1);

		ordered = mak4_tray_layout(arr_of(&g, 1), 48, &width);
		check_that(width == 42 &&
		                   mak4_double(mak4_get(mak4_at(ordered, 0),
		                                        "width")) == 38,
		           "Content wider than a cell expands its column");
	}

	{
		id s1[3] = { make_surf(50, 0, 0, 0, 0, 0, 0, 1, 22, 0, 0, 0, 0,
		                       NULL, NULL),
		             make_surf(7, 0, 0, 0, 0, 0, 0, 1, 22, 1, 300, 0,
			               0, NULL, NULL),
		             make_surf(60, 0, 0, 0, 0, 0, 0, 1, 22, 0, 0, 1, 5,
			               NULL, NULL) };
		id s2[3] = { make_surf(8, 0, 0, 0, 0, 0, 0, 1, 22, 1, 451, 0,
		                       0, NULL, NULL),
		             make_surf(9, 0, 0, 0, 0, 0, 0, 1, 22, 1, 158, 0,
			               0, NULL, NULL),
		             make_surf(40, 0, 0, 0, 0, 0, 0, 1, 22, 0, 0, 0, 0,
			               NULL, NULL) };
		id gs[2] = { make_group(10, s1, 3), make_group(20, s2, 3) };
		id exp[6] = { mak4_integer(9),  mak4_integer(7),
		              mak4_integer(8),  mak4_integer(60),
		              mak4_integer(40), mak4_integer(50) };

		ordered = mak4_tray_layout(arr_of(gs, 2), 48, &width);
		windows = kvc_get(ordered, "window");
		check_that(
			MSG1(BOOL, windows, "isEqual:", id, arr_of(exp, 6)) &&
				mak4_double(mak4_get(mak4_at(ordered, 0),
				                     "x")) == -32 &&
				mak4_double(mak4_get(mak4_at(ordered, 5),
				                     "x")) == -182,
			"Items of every owner follow Apple's saved "
			"positions, then unsaved items oldest first, a "
			"hosted one by its own identity");
	}

	ordered = mak4_tray_layout(MID(CLS("NSArray"), "array"), 48, &width);
	check_that(mak4_count(ordered) == 0 && width == 0,
	           "An empty tray takes no width");

	{
		id s1[1] = { make_surf(8, 0, 0, 0, 0, 0, 0, 1, 22, 0, 0, 0, 0,
		                       NULL, NULL) };
		id s2[1] = { make_surf(8, 0, 0, 0, 0, 0, 0, 1, 22, 0, 0, 0, 0,
		                       NULL, NULL) };
		id gs[2] = { make_group(20, s1, 1), make_group(10, s2, 1) };

		ordered = mak4_tray_layout(arr_of(gs, 2), 48, &width);
		check_that(MSG(int, mak4_get(mak4_at(ordered, 0), "pid"),
		               "intValue") == 20 &&
		                   MSG(int,
		                       mak4_get(mak4_at(ordered, 1), "pid"),
		                       "intValue") == 10,
		           "Equal unsaved identities retain owner arrival "
		           "order");
	}

	{
		id s[1] = { make_surf(4, 0, 0, 1, 38, 0, 0, 0, 0, 0, 0, 0, 0,
		                      NULL, NULL) };
		id g = make_group(20, s, 1);

		ordered = mak4_tray_layout(arr_of(&g, 1), 48, &width);
		check_that(!mak4_count(ordered) && !width,
		           "Obsolete metadata without content length is "
		           "rejected");
	}

	kb_groups = MID(CLS("NSMutableArray"), "array");
	mak4_tray_add_keyboard(kb_groups, 0);
	check_that(!mak4_count(kb_groups),
	           "Keyboard tray item is not produced when only one layout "
	           "is available");
	mak4_tray_add_keyboard(kb_groups, 1);
	check_that(
		mak4_count(kb_groups) == 1 &&
			MSG1(BOOL,
			     mak4_get(mak4_at(mak4_get(mak4_at(kb_groups, 0),
			                               "surfaces"),
			                      0),
			              "applet"),
			     "isEqual:", id, STR("keyboard")),
		"Keyboard tray item is produced when multiple layouts are "
		"available");
	mak4_tray_add_keyboard(kb_groups, 1);
	check_that(mak4_count(kb_groups) == 1,
	           "Keyboard tray item is not duplicated when already "
	           "present");

	fdict[0] = dict_mut();
	mak4_put(fdict[0], "title", STR("Apple"));
	mak4_put(fdict[0], "enabled", mak4_boolean(1));
	fdict[1] = dict_mut();
	mak4_put(fdict[1], "title", STR("File"));
	mak4_put(fdict[1], "enabled", mak4_boolean(1));
	fdict[2] = dict_mut();
	mak4_put(fdict[2], "title", STR("Edit"));
	mak4_put(fdict[2], "enabled", mak4_boolean(0));
	fixture_items = arr_of(fdict, 3);

	view = MSG1(id, MID((id)mak4_ax_menu_view_class(), "alloc"),
	            "initWithFrame:", CGRect, CGRectMake(0, 0, 800, 48));
	MV1(view, "setFont:", id,
	    MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, 14.0));
	MV1(view, "setContentLeft:", CGFloat, 10.0);
	app = AXUIElementCreateApplication(getpid());
	queried = MID((id)mak4_menu_query_items(app, fixture_attribute),
	              "autorelease");
	CFRelease(app);
	MV1(view, "showItems:", id, queried);
	items = kvc_get(view, "_items");
	check_that(mak4_count(items) == 2 &&
	                   MSG1(BOOL, mak4_get(mak4_at(items, 0), "title"),
	                        "isEqual:", id, STR("File")) &&
	                   MSG1(BOOL, mak4_get(mak4_at(items, 1), "title"),
	                        "isEqual:", id, STR("Edit")),
	           "Fallback keeps application menu order and excludes the "
	           "Apple menu");
	check_that(mak4_flag(mak4_get(mak4_at(items, 0), "enabled")) &&
	                   !mak4_flag(mak4_get(mak4_at(items, 1), "enabled")),
	           "Fallback preserves native enabled states");
	first = MSG(CGRect, mak4_get(mak4_at(items, 0), "rect"), "rectValue");
	second = MSG(CGRect, mak4_get(mak4_at(items, 1), "rect"), "rectValue");
	font_attrs = MSG2(id, CLS("NSDictionary"),
	                  "dictionaryWithObject:forKey:", id,
	                  MID(view, "font"), id, NSFontAttributeName);
	check_that(first.origin.x == 10 && first.size.height == 48 &&
	                   first.size.width == ceil(MSG1(CGSize, STR("File"),
	                                                 "sizeWithAttributes:",
	                                                 id, font_attrs)
	                                                    .width) +
	                                               12 &&
	                   second.origin.x == CGRectGetMaxX(first) &&
	                   MSG(CGFloat, view, "menuEnd") ==
	                           CGRectGetMaxX(second),
	           "Fallback uses its own font metrics, margins and "
	           "contiguous hitboxes");
	check_that(title_reads == 3 && enabled_reads == 3 &&
	                   geometry_reads == 0,
	           "Fallback reads title and state without native geometry "
	           "IPC");

	other = MSG1(id, MID((id)mak4_ax_menu_view_class(), "alloc"),
	             "initWithFrame:", CGRect, CGRectMake(0, 0, 800, 32));
	MV1(other, "setFont:", id,
	    MSG1(id, CLS("NSFont"), "menuBarFontOfSize:", CGFloat, 18.0));
	MV1(other, "setContentLeft:", CGFloat, 24.0);
	MV1(other, "showItems:", id, MID(view, "menuItems"));
	copies = MID(other, "menuItems");
	copied =
		MSG(CGRect, mak4_get(mak4_at(copies, 0), "rect"), "rectValue");
	font_attrs = MSG2(id, CLS("NSDictionary"),
	                  "dictionaryWithObject:forKey:", id,
	                  MID(other, "font"), id, NSFontAttributeName);
	check_that(title_reads == 3 && enabled_reads == 3 &&
	                   copied.origin.x == 24 && copied.size.height == 32 &&
	                   copied.size.width ==
	                           ceil(MSG1(CGSize, STR("File"),
	                                     "sizeWithAttributes:", id,
	                                     font_attrs)
	                                        .width) +
	                                   12,
	           "Another Space reuses native items without AX reads and "
	           "computes its own geometry");
	check_that(mak4_get(mak4_at(copies, 0), "element") ==
	                           mak4_get(mak4_at(items, 0), "element") &&
	                   !mak4_flag(mak4_get(mak4_at(copies, 1), "enabled")),
	           "Space copies retain the exact action target and disabled "
	           "state");
	MV(view, "clear");
	check_that(MSG(CGFloat, view, "menuEnd") == 0 &&
	                   !mak4_count(MID(view, "trackingAreas")),
	           "Clearing the fallback releases its menu slots and "
	           "tracking areas");
	check_that(mak4_count(MID(other, "menuItems")) == 2 &&
	                   MSG(CGFloat, other, "menuEnd") > 24,
	           "Clearing one Space preserves another Space's menu "
	           "snapshot");
	MV1(other, "showItems:", id, MID(other, "menuItems"));
	check_that(mak4_count(MID(other, "menuItems")) == 2,
	           "Relayout can safely reuse the same view's snapshot");
	CFRelease(other);
	CFRelease(view);

	cwd = MID(MID(CLS("NSFileManager"), "defaultManager"),
	          "currentDirectoryPath");
	host = MSG2(id, MID((id)mak4_panel_host_class(), "alloc"),
	            "initWithRoot:configuration:", id, cwd, id,
	            MID(CLS("NSDictionary"), "dictionary"));
	pid = mak4_integer(getpid());
	snprintf(msg, sizeof(msg), "%d 30", getpid());
	MV1(host, "statusChanged:", id, STR(msg));
	{
		id s = dict_mut(), m = dict_mut();

		mak4_put(s, "window", mak4_integer(4321));
		mak4_put(s, "raster", mak4_boolean(1));
		mak4_put(m, "pid", pid);
		mak4_put(m, "surfaces", arr_of(&s, 1));
		metadata = mak4_remote_encode(m);
	}
	MV2(host, "remoteChanged:kind:", id, metadata, id, STR("tray"));
	port = test_mach_alloc_recv(1);
	check_that(port != MACH_PORT_NULL,
	           "Own receive port is available for panel pixel delivery");
	kvc_set(host, "_trayPixelPort", num_uint(port));
	surface = mak4_status_pixels_create(44, 96);
	check_that(surface && mak4_status_send_pixels(port, 4321, surface,
	                                              MACH_PORT_NULL) ==
	                              KERN_SUCCESS,
	           "Changed frame reaches the panel's C transport");
	MV(host, "readTrayPixels");
	cache = kvc_get(host, "_trayPixels");
	pixels = dict_obj(dict_obj(cache, pid), mak4_integer(4321));
	check_that(pixels && CFGetTypeID((CFTypeRef)pixels) ==
	                             IOSurfaceGetTypeID(),
	           "Panel admits pixels only for an announced raster item");
	slot = MSG1(id, MID((id)mak4_remote_surface_view_class(), "alloc"),
	            "initWithFrame:", CGRect, CGRectMake(0, 0, 22, 48));
	MV1(slot, "setPixels:", id, pixels);
	MV1(slot, "setPixelsScale:", CGFloat, 2.0);
	MV1(slot, "setPixels:", id, pixels);
	check_that(!MID(slot, "window") &&
	                   MID(MID(slot, "layer"), "contents") == pixels &&
	                   MSG(CGFloat, MID(slot, "layer"), "contentsScale") ==
	                           2.0,
	           "Panel slot uses IOSurface layer contents without a source "
	           "window");
	{
		id m = dict_mut();

		mak4_put(m, "pid", pid);
		mak4_put(m, "surfaces", MID(CLS("NSArray"), "array"));
		MV2(host, "remoteChanged:kind:", id, mak4_remote_encode(m), id,
		    STR("tray"));
	}
	check_that(mak4_count(dict_obj(cache, pid)) == 0,
	           "Retiring item metadata releases its cached surface");
	check_that(mak4_status_send_pixels(port, 4321, surface,
	                                   MACH_PORT_NULL) == KERN_SUCCESS,
	           "Late frame queued for retired item");
	MV(host, "readTrayPixels");
	check_that(mak4_count(dict_obj(cache, pid)) == 0,
	           "Late frame cannot resurrect a retired item");
	snprintf(msg, sizeof(msg), "%d -1", getpid());
	MV1(host, "statusChanged:", id, STR(msg));
	check_that(dict_obj(cache, pid) == nil,
	           "Owner retirement releases its raster cache");
	MV1(slot, "setPixels:", id, nil);
	CFRelease(slot);
	CFRelease(surface);
	mak4_status_pixels_close(port);
	kvc_set(host, "_trayPixelPort", mak4_integer(0));

	bg = mak4_panel_host_class() ? MID(CLS("NSTask"), "new") : nil;
	MV1(bg, "setExecutableURL:", id,
	    MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, STR("/bin/sleep")));
	{
		id a0 = STR("1");

		MV1(bg, "setArguments:", id, arr_of(&a0, 1));
	}
	launched = MSG1(BOOL, bg, "launchAndReturnError:", id *, NULL);
	check_that(launched,
	           "Background-process exit fixture launches without an app "
	           "or status window");
	if (launched) {
		snprintf(msg, sizeof(msg), "%d 180",
		         MSG(pid_t, bg, "processIdentifier"));
		MV1(host, "statusChanged:", id, STR(msg));
		MV(bg, "waitUntilExit");
		test_pump_runloop_until(status_total_zero, host, 2);
		check_that(MSG(double, host, "statusTotal") == 0 &&
		                   !mak4_count(kvc_get(host, "_ownerExits")),
		           "Kernel process-exit notification removes phantom "
		           "tray widths and releases its watcher");
	}
	CFRelease(bg);
	CFRelease(host);

	snprintf(chan, sizeof(chan), "cancel-%d", getpid());
	setenv("MAK4_PANEL_CHANNEL", chan, 1);
	for (do_stop = 0; do_stop <= 1; do_stop++) {
		void *inner = objc_autoreleasePoolPush();
		id receiver =
			MSG2(id, MID((id)mak4_panel_host_class(), "alloc"),
			     "initWithRoot:configuration:", id, cwd, id,
			     MID(CLS("NSDictionary"), "dictionary"));
		mach_port_t receive;
		mach_port_type_t type = 0;

		MV(receiver, "startTrayPixels");
		receive =
			MSG(unsigned int, kvc_get(receiver, "_trayPixelPort"),
			    "unsignedIntValue");
		if (do_stop)
			MV(receiver, "stop");
		CFRelease(receiver);
		check_that(mach_port_type(mach_task_self(), receive, &type) ==
		                           KERN_SUCCESS &&
		                   (type & MACH_PORT_TYPE_RECEIVE),
		           "Cancel leaves the receive right alive until "
		           "dispatch unregisters it");
		test_pump_runloop_until(port_dead, &receive, 2);
		check_that(mach_port_type(mach_task_self(), receive, &type) !=
		                   KERN_SUCCESS,
		           "Cancel handler closes the status-pixel port after "
		           "stop or deallocation");
		objc_autoreleasePoolPop(inner);
	}
	objc_autoreleasePoolPop(pool);
	return check_finish("Fallback menu model");
}
