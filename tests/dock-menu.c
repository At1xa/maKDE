#define TEST_APPKIT
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include "helpers.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

#include "../src/dock/app-menu.h"
#include "../src/objc-hook.h"
#include "../src/objc.h"
#include <ImageIO/ImageIO.h>
#include "../src/image.h"
#include "../src/panel/dock-items.h"
#include "../src/panel/icon-task-manager.h"

int mkd_app_all_minimized_from_cg(
	pid_t pid, int active, int hidden, CFArrayRef cg_windows,
	int (*any_in_space)(const uint32_t *, size_t, void *), void *ctx);

enum {
	MOD_SHIFT = 1UL << 17,
	MOD_CONTROL = 1UL << 18,
	MOD_OPTION = 1UL << 19,
	MOD_COMMAND = 1UL << 20
};

struct dm_data {
	id prefs;
	id app_menus;
	id windows;
	id recents;
	id plugins;
	id space_bindings;
	id apps;
	id last_space_pids;
	id last_hide_keep;
	id unresp_pids;
	id login_paths;
	id managed_spaces;
	unsigned long mod_flags;
	unsigned long visible_other_apps;
	pid_t last_app_menu_pid;
	pid_t last_focused_pid;
	pid_t last_relaunch_pid;
	pid_t last_force_quit_pid;
	pid_t last_expose_pid;
	uint32_t last_app_menu_cmd;
	uint32_t last_app_menu_mods;
	uint32_t last_focused_wid;
	uint64_t last_app_menu_tag;
	int32_t last_app_menu_display;
	id last_app_menu_title;
	id last_other_key;
	id last_space_uuid;
	id last_space_bundle;
	id last_other_val;
	id last_other_url;
	id last_removed_other_url;
	id last_kept_url;
	id last_login_url;
	id last_revealed_url;
	id last_action_item;
	MKDDockAction last_action;
	int action_count;
	int last_kept_flag;
	int last_login_flag;
};

static Class dm_class;
static ptrdiff_t dm_offset;

static struct dm_data *
dm_state(id self)
{
	return (struct dm_data *)((char *)self + dm_offset);
}

static void
dm_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, mkd_dock_items_class() };
	struct dm_data *d = dm_state(self);

	mkd_assign(&d->prefs, nil);
	mkd_assign(&d->app_menus, nil);
	mkd_assign(&d->windows, nil);
	mkd_assign(&d->recents, nil);
	mkd_assign(&d->plugins, nil);
	mkd_assign(&d->space_bindings, nil);
	mkd_assign(&d->apps, nil);
	mkd_assign(&d->last_space_pids, nil);
	mkd_assign(&d->last_hide_keep, nil);
	mkd_assign(&d->unresp_pids, nil);
	mkd_assign(&d->login_paths, nil);
	mkd_assign(&d->managed_spaces, nil);
	mkd_assign(&d->last_app_menu_title, nil);
	mkd_assign(&d->last_other_key, nil);
	mkd_assign(&d->last_space_uuid, nil);
	mkd_assign(&d->last_space_bundle, nil);
	mkd_assign(&d->last_other_val, nil);
	mkd_assign(&d->last_other_url, nil);
	mkd_assign(&d->last_removed_other_url, nil);
	mkd_assign(&d->last_kept_url, nil);
	mkd_assign(&d->last_login_url, nil);
	mkd_assign(&d->last_revealed_url, nil);
	mkd_assign(&d->last_action_item, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
dm_read_prefs(id self, SEL cmd)
{
	id p = dm_state(self)->prefs;

	(void)cmd;
	return p ? p : MSG(id, CLS("NSDictionary"), "dictionary");
}

static id
dm_running_apps(id self, SEL cmd)
{
	id a = dm_state(self)->apps;

	(void)cmd;
	return a ? a : MSG(id, CLS("NSArray"), "array");
}

static id
dm_app_menu_entries(id self, SEL cmd, pid_t p)
{
	id m = dm_state(self)->app_menus;

	(void)cmd;
	return m ? MSG1(id, m, "objectForKey:", id,
	                MSG1(id, CLS("NSNumber"), "numberWithInt:", int, p)) :
	           nil;
}

static id
dm_fallback_windows(id self, SEL cmd, pid_t p, BOOL a)
{
	id m = dm_state(self)->windows, r;

	(void)cmd;
	(void)a;
	r = m ? MSG1(id, m, "objectForKey:", id,
	             MSG1(id, CLS("NSNumber"), "numberWithInt:", int, p)) :
	        nil;
	return r ? r : MSG(id, CLS("NSArray"), "array");
}

static BOOL
dm_is_unresp(id self, SEL cmd, pid_t p)
{
	id s = dm_state(self)->unresp_pids;

	(void)cmd;
	return s && MSG1(BOOL, s, "containsObject:", id,
	                 MSG1(id, CLS("NSNumber"), "numberWithInt:", int, p));
}

static id
dm_recents(id self, SEL cmd, id b)
{
	id m = dm_state(self)->recents, r;

	(void)cmd;
	r = (m && b) ? MSG1(id, m, "objectForKey:", id, b) : nil;
	return r ? r : MSG(id, CLS("NSArray"), "array");
}

static id
dm_plugins(id self, SEL cmd, id a)
{
	id m = dm_state(self)->plugins, path, r;

	(void)cmd;
	path = a ? MSG(id, a, "path") : nil;
	r = (m && path) ? MSG1(id, m, "objectForKey:", id, path) : nil;
	return r ? r : MSG(id, CLS("NSArray"), "array");
}

static BOOL
dm_opens_login(id self, SEL cmd, id a)
{
	id s = dm_state(self)->login_paths, path;

	(void)cmd;
	path = a ? MSG(id, a, "path") : nil;
	return path && s && MSG1(BOOL, s, "containsObject:", id, path);
}

static CFArrayRef
dm_copy_spaces(id self, SEL cmd)
{
	id s = dm_state(self)->managed_spaces;

	(void)cmd;
	return s ? (CFArrayRef)CFRetain(s) : NULL;
}

static id
dm_space_binding(id self, SEL cmd, id b)
{
	id m = dm_state(self)->space_bindings;

	(void)cmd;
	return (m && b) ? MSG1(id, m, "objectForKey:", id, b) : nil;
}

static unsigned long
dm_mod_flags(id self, SEL cmd)
{
	(void)cmd;
	return dm_state(self)->mod_flags;
}

static unsigned long
dm_vis_others(id self, SEL cmd, id item)
{
	(void)cmd;
	(void)item;
	return dm_state(self)->visible_other_apps;
}

static void
dm_perform_app_menu(id self, SEL cmd, pid_t p, uint32_t c, uint64_t t,
                    uint32_t m, int32_t disp, id ti)
{
	struct dm_data *d = dm_state(self);

	(void)cmd;
	d->last_app_menu_pid = p;
	d->last_app_menu_cmd = c;
	d->last_app_menu_tag = t;
	d->last_app_menu_mods = m;
	d->last_app_menu_display = disp;
	mkd_assign(&d->last_app_menu_title, ti);
}

static void
dm_focus_window(id self, SEL cmd, pid_t p, uint32_t w)
{
	struct dm_data *d = dm_state(self);

	(void)cmd;
	d->last_focused_pid = p;
	d->last_focused_wid = w;
}

static void
dm_set_other_opt(id self, SEL cmd, id k, id v, id u)
{
	struct dm_data *d = dm_state(self);

	(void)cmd;
	mkd_assign(&d->last_other_key, k);
	mkd_assign(&d->last_other_val, v);
	mkd_assign(&d->last_other_url, u);
}

static void
dm_remove_other(id self, SEL cmd, id u)
{
	(void)cmd;
	mkd_assign(&dm_state(self)->last_removed_other_url, u);
}

static void
dm_set_space_bind(id self, SEL cmd, id u, id b, id p)
{
	struct dm_data *d = dm_state(self);

	(void)cmd;
	mkd_assign(&d->last_space_uuid, u);
	mkd_assign(&d->last_space_bundle, b);
	mkd_assign(&d->last_space_pids, p);
}

static void
dm_set_kept(id self, SEL cmd, BOOL k, id a, id b, id l)
{
	struct dm_data *d = dm_state(self);

	(void)cmd;
	(void)b;
	(void)l;
	d->last_kept_flag = k != 0;
	mkd_assign(&d->last_kept_url, a);
}

static void
dm_set_login(id self, SEL cmd, BOOL on, id a)
{
	struct dm_data *d = dm_state(self);

	(void)cmd;
	d->last_login_flag = on != 0;
	mkd_assign(&d->last_login_url, a);
}

static void
dm_hide_others(id self, SEL cmd, id p)
{
	(void)cmd;
	mkd_assign(&dm_state(self)->last_hide_keep, p);
}

static void
dm_relaunch(id self, SEL cmd, pid_t p)
{
	(void)cmd;
	dm_state(self)->last_relaunch_pid = p;
}

static void
dm_force_quit(id self, SEL cmd, pid_t p)
{
	(void)cmd;
	dm_state(self)->last_force_quit_pid = p;
}

static void
dm_show_all(id self, SEL cmd, id a)
{
	(void)cmd;
	dm_state(self)->last_expose_pid =
		a ? MSG(pid_t, a, "processIdentifier") : 0;
}

static void
dm_reveal(id self, SEL cmd, id u)
{
	(void)cmd;
	mkd_assign(&dm_state(self)->last_revealed_url, u);
}

static void
dm_perform_action(id self, SEL cmd, MKDDockAction action, id ident,
                  void (^done)(id))
{
	struct dm_data *d = dm_state(self);

	(void)cmd;
	d->last_action = action;
	d->action_count++;
	mkd_assign(&d->last_action_item, ident);
	if (done)
		done(nil);
}

static id
dm_create(void)
{
	Class type;
	id obj;

	if (!dm_class) {
		static const struct {
			const char *sel;
			IMP imp;
		} dm_methods[] = {
			{ "dealloc", (IMP)dm_dealloc },
			{ "readPreferences", (IMP)dm_read_prefs },
			{ "runningApplications", (IMP)dm_running_apps },
			{ "appMenuEntriesForPID:", (IMP)dm_app_menu_entries },
			{ "fallbackWindowsForPID:active:",
			  (IMP)dm_fallback_windows },
			{ "isPIDUnresponsive:", (IMP)dm_is_unresp },
			{ "recentDocumentsForBundle:", (IMP)dm_recents },
			{ "pluginItemsForURL:", (IMP)dm_plugins },
			{ "opensAtLoginForURL:", (IMP)dm_opens_login },
			{ "copyManagedDisplaySpaces", (IMP)dm_copy_spaces },
			{ "spaceBindingForBundle:", (IMP)dm_space_binding },
			{ "currentModifierFlags", (IMP)dm_mod_flags },
			{ "visibleOtherApplicationCountForItem:",
			  (IMP)dm_vis_others },
			{ "performAppMenuPID:command:tag:modifiers:"
			  "display:title:",
			  (IMP)dm_perform_app_menu },
			{ "focusWindowPID:wid:", (IMP)dm_focus_window },
			{ "setOtherOption:value:forURL:",
			  (IMP)dm_set_other_opt },
			{ "removeOtherURL:", (IMP)dm_remove_other },
			{ "setSpaceBinding:forBundle:pids:",
			  (IMP)dm_set_space_bind },
			{ "setKept:forURL:bundle:label:", (IMP)dm_set_kept },
			{ "setOpensAtLogin:forURL:", (IMP)dm_set_login },
			{ "hideOthersKeepingPIDs:", (IMP)dm_hide_others },
			{ "relaunchFinderPID:", (IMP)dm_relaunch },
			{ "forceQuitPID:", (IMP)dm_force_quit },
			{ "showAllWindowsForApp:", (IMP)dm_show_all },
			{ "revealURL:", (IMP)dm_reveal },
			{ "performAction:item:completion:",
			  (IMP)dm_perform_action },
		};
		size_t mi;

		type = mkd_class_allocate(mkd_dock_items_class(),
		                          "DockMenuTestModel_", &dm_class);
		REQUIRE(type != Nil, "allocate DockMenuTestModel");
		REQUIRE(mkd_class_ivar(type, "dmdata", sizeof(struct dm_data),
		                       "{DockMenuTestData=}"),
		        "add dmdata ivar");
		for (mi = 0; mi < TEST_LEN(dm_methods); mi++)
			REQUIRE(mkd_class_method(type, dm_methods[mi].sel,
			                         dm_methods[mi].imp, NULL),
			        dm_methods[mi].sel);
		objc_registerClassPair(type);
		dm_offset = ivar_getOffset(
			class_getInstanceVariable(type, "dmdata"));
		dm_class = type;
	}
	obj = MSG(id, MSG(id, (id)dm_class, "alloc"), "init");
	return MSG(id, obj, "autorelease");
}

static id
arr_of(int n, ...)
{
	id a = MSG(id, CLS("NSMutableArray"), "new");
	va_list ap;
	int i;

	va_start(ap, n);
	for (i = 0; i < n; i++)
		MSG1(void, a, "addObject:", id, va_arg(ap, id));
	va_end(ap);
	return MSG(id, a, "autorelease");
}

static id
dict_of(int pairs, ...)
{
	id d = MSG(id, CLS("NSMutableDictionary"), "new");
	va_list ap;
	int i;
	id k, v;

	va_start(ap, pairs);
	for (i = 0; i < pairs; i++) {
		k = va_arg(ap, id);
		v = va_arg(ap, id);
		MSG2(void, d, "setObject:forKey:", id, v, id, k);
	}
	va_end(ap);
	return MSG(id, d, "autorelease");
}

static id
num_i(int v)
{
	return MSG1(id, CLS("NSNumber"), "numberWithInt:", int, v);
}

static id
num_u(unsigned int v)
{
	return MSG1(id, CLS("NSNumber"),
	            "numberWithUnsignedInt:", unsigned int, v);
}

static id
num_ull(uint64_t v)
{
	return MSG1(id, CLS("NSNumber"),
	            "numberWithUnsignedLongLong:", unsigned long long,
	            (unsigned long long)v);
}

static id
file_url(const char *p)
{
	return MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, STR(p));
}

static int
eq(id a, id b)
{
	return a && b && MSG1(BOOL, a, "isEqual:", id, b);
}

static int
eq_str(id a, const char *s)
{
	return a != nil && MSG1(BOOL, a, "isEqual:", id, STR(s));
}

static void
invoke(id it)
{
	id target;
	SEL action;
	void (*fn)(id, SEL, id);

	if (!it)
		return;
	target = MSG(id, it, "target");
	action = MSG(SEL, it, "action");
	if (!target || !action)
		return;
	fn = (void (*)(id, SEL, id))MSG1(IMP, target,
	                                 "methodForSelector:", SEL, action);
	fn(target, action, it);
}

static id
mi(id m, const char *t)
{
	return m ? MSG1(id, m, "itemWithTitle:", id, STR(t)) : nil;
}

static id
mk_sp(const char *u, int t, uint64_t sid)
{
	return dict_of(3, STR("uuid"), STR(u), STR("type"), num_i(t),
	               STR("id64"), num_ull(sid));
}

static id
mk_disp(id cur, id sp)
{
	return dict_of(2, STR("Current Space"), cur, STR("Spaces"), sp);
}

static id
mk_app(pid_t pid, const char *lbl, const char *bid, id url, int act, int hid)
{
	id d = MSG(id, CLS("NSMutableDictionary"), "new");

	mkd_put(d, "pid", num_i((int)pid));
	mkd_put(d, "label", STR(lbl));
	mkd_put(d, "bundleIdentifier", STR(bid));
	mkd_put(d, "active", mkd_boolean(act));
	mkd_put(d, "hidden", mkd_boolean(hid));
	if (url)
		mkd_put(d, "url", url);
	return MSG(id, d, "autorelease");
}

static id
sample_bitmap_rep(long w, long h)
{
	id rep;
	unsigned char *px;
	long i, n = w * h;

	rep = ((id (*)(id, SEL, unsigned char **, long, long, long, long, BOOL,
	               BOOL, id, long, long))objc_msgSend)(
		MSG(id, CLS("NSBitmapImageRep"), "alloc"),
		sel_registerName("initWithBitmapDataPlanes:pixelsWide:"
		                 "pixelsHigh:bitsPerSample:samplesPerPixel:"
		                 "hasAlpha:isPlanar:colorSpaceName:"
		                 "bytesPerRow:bitsPerPixel:"),
		NULL, w, h, 8L, 4L, YES, NO, STR("NSDeviceRGBColorSpace"),
		w * 4L, 32L);
	px = MSG(unsigned char *, rep, "bitmapData");
	for (i = 0; px && i < n; i++) {
		px[i * 4 + 0] = 200;
		px[i * 4 + 1] = 80;
		px[i * 4 + 2] = 40;
		px[i * 4 + 3] = 255;
	}
	return rep;
}

static id
sample_tiff_sized(long w, long h)
{
	id rep = sample_bitmap_rep(w, h), tiff;

	tiff = MSG(id, rep, "TIFFRepresentation");
	CFRelease(rep);
	return tiff;
}

static id
sample_tiff(void)
{
	return sample_tiff_sized(8L, 8L);
}

static int
write_sample_png(const char *path, long w, long h)
{
	id rep = sample_bitmap_rep(w, h), png;
	BOOL ok;

	png = MSG2(id, rep,
	           "representationUsingType:properties:", unsigned long, 4UL,
	           id, MSG(id, CLS("NSDictionary"), "dictionary"));
	CFRelease(rep);
	ok = png && MSG2(BOOL, png, "writeToFile:atomically:", id, STR(path),
	                 BOOL, YES);
	return ok != 0;
}

/* A 16 pt menu icon holding exactly one square bitmap per scale: 16 px for
 * 1x and 32 px for 2x, each sized 16 pt (no full-size representation). */
static int
is_exact_menu_icon(id img)
{
	CGSize sz;
	id reps, rep;
	long pw[2], ph[2];
	size_t i;

	if (!img)
		return 0;
	sz = MSG(CGSize, img, "size");
	if (sz.width != 16.0 || sz.height != 16.0)
		return 0;
	reps = MSG(id, img, "representations");
	if (mkd_count(reps) != 2)
		return 0;
	for (i = 0; i < 2; i++) {
		rep = mkd_at(reps, i);
		sz = MSG(CGSize, rep, "size");
		pw[i] = MSG(long, rep, "pixelsWide");
		ph[i] = MSG(long, rep, "pixelsHigh");
		if (sz.width != 16.0 || sz.height != 16.0 || pw[i] != ph[i])
			return 0;
	}
	return pw[0] == 16 && pw[1] == 32;
}

/* Alpha of the 2x representation at pixel (x, y), top-down. */
static int
menu_icon_alpha(id img, long x, long y)
{
	id rep = mkd_at(MSG(id, img, "representations"), 1);
	CGImageRef cg = MSG(CGImageRef, rep, "CGImage");
	unsigned char px[4] = { 0 };
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef ctx = CGBitmapContextCreate(
		px, 1, 1, 8, 4, cs,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);

	CGColorSpaceRelease(cs);
	CGContextDrawImage(ctx, CGRectMake(-x, y - 31, 32, 32), cg);
	CGContextRelease(ctx);
	return px[3];
}

/* Whether a menu icon's 2x representation equals the Dock's render of the
 * file's icon at 16 pt @2x: ISImageDescriptor size and scale, prepared,
 * the ISImage CGImage drawn with copy compositing into {0, 0, 16, 16}
 * under a 2x CTM (Dock sub_10003dfc8 and block 0x10000da48). */
static int
menu_icon_is_dock_render(id img, const char *path)
{
	id u = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, STR(path));
	id icon = MSG1(id, MSG(id, CLS("ISIcon"), "alloc"), "initWithURL:", id,
	               u);
	id desc = MSG(id, MSG(id, CLS("ISImageDescriptor"), "alloc"), "init");
	id is, rep = mkd_at(MSG(id, img, "representations"), 1);
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	unsigned char a[32 * 32 * 4] = { 0 }, b[32 * 32 * 4] = { 0 };
	CGContextRef ca = CGBitmapContextCreate(
		a, 32, 32, 8, 128, cs,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGContextRef cb = CGBitmapContextCreate(
		b, 32, 32, 8, 128, cs,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);

	CGColorSpaceRelease(cs);
	MSG1(void, desc, "setSize:", CGSize, CGSizeMake(16, 16));
	MSG1(void, desc, "setScale:", CGFloat, 2.0);
	MSG1(void, icon, "prepareImagesForImageDescriptors:", id,
	     MSG1(id, CLS("NSArray"), "arrayWithObject:", id, desc));
	is = MSG1(id, icon, "imageForImageDescriptor:", id, desc);
	CGContextSetBlendMode(ca, kCGBlendModeCopy);
	CGContextScaleCTM(ca, 2, 2);
	CGContextDrawImage(ca, CGRectMake(0, 0, 16, 16),
	                   MSG(CGImageRef, is, "CGImage"));
	CGContextDrawImage(cb, CGRectMake(0, 0, 32, 32),
	                   MSG(CGImageRef, rep, "CGImage"));
	CGContextRelease(ca);
	CGContextRelease(cb);
	CFRelease(desc);
	CFRelease(icon);
	return !memcmp(a, b, sizeof(a));
}

static CFStringRef
test_title(uint32_t w, void *ctx)
{
	id t = MSG1(id, (id)ctx, "objectForKey:", id, num_u(w));

	return t ? (CFStringRef)CFRetain(t) : NULL;
}

static uint64_t
test_space(uint32_t w, void *ctx)
{
	id n = MSG1(id, (id)ctx, "objectForKey:", id, num_u(w));

	return n ? MSG(unsigned long long, n, "unsignedLongLongValue") : 0;
}

static id
cg_w(pid_t pid, int lyr, int wid, const char *name, int on, int w, int h)
{
	id d = MSG(id, CLS("NSMutableDictionary"), "new");
	id bounds = dict_of(4, STR("X"), num_i(0), STR("Y"), num_i(0),
	                    STR("Width"), num_i(w), STR("Height"), num_i(h));

	MSG2(void, d, "setObject:forKey:", id, num_i((int)pid), id,
	     (id)kCGWindowOwnerPID);
	MSG2(void, d, "setObject:forKey:", id, num_i(lyr), id,
	     (id)kCGWindowLayer);
	MSG2(void, d, "setObject:forKey:", id, num_i(wid), id,
	     (id)kCGWindowNumber);
	MSG2(void, d, "setObject:forKey:", id, mkd_boolean(on), id,
	     (id)kCGWindowIsOnscreen);
	MSG2(void, d, "setObject:forKey:", id, bounds, id,
	     (id)kCGWindowBounds);
	if (name)
		MSG2(void, d, "setObject:forKey:", id, STR(name), id,
		     (id)kCGWindowName);
	return MSG(id, d, "autorelease");
}

static void
test_app_menu_c_helpers(void)
{
	static const struct {
		uint64_t s, a, b, exp;
		const char *m;
	} sl[4] = { { 0x110000000ULL, 0x10000000ULL, 0x20000000ULL,
	              0x120000000ULL, "positive ASLR slide delta" },
	            { 0x120000000ULL, 0x20000000ULL, 0x10000000ULL,
		      0x110000000ULL, "negative ASLR slide delta" },
	            { 0x123450000ULL, 0x4000ULL, 0x4000ULL, 0x123450000ULL,
		      "equal ASLR slide keeps address" },
	            { 0, 0x1000ULL, 0x2000ULL, 0, "zero slot stays zero" } };
	static const uint64_t vals[] = { 0ULL,
		                         1ULL,
		                         0x4000ULL,
		                         0x10000000ULL,
		                         0x20000000ULL,
		                         0x110000000ULL,
		                         0x7fffffffffffffffULL,
		                         0x8000000000000000ULL,
		                         UINT64_MAX - 1ULL,
		                         UINT64_MAX };
	size_t i, j, k;
	uint32_t d;
	unsigned b;
	int inv_ok = 1, mod_ok = 1, high_ok = 1;

	check_section("app-menu C99 helpers");
	for (i = 0; i < 4; i++)
		check_equal_ull(
			mkd_app_menu_adjust_slot(sl[i].s, sl[i].a, sl[i].b),
			sl[i].exp, sl[i].m);

	/* Algebraic inverse adjust(adjust(s, a, b), b, a) == s. */
	for (i = 0; i < TEST_LEN(vals); i++) {
		uint64_t s = vals[i];

		for (j = 0; j < TEST_LEN(vals); j++) {
			uint64_t a = vals[j];

			if (mkd_app_menu_adjust_slot(s, a, a) != s)
				inv_ok = 0;
			for (k = 0; k < TEST_LEN(vals); k++) {
				uint64_t bv = vals[k];
				uint64_t mid =
					mkd_app_menu_adjust_slot(s, a, bv);
				uint64_t want = s ? (uint64_t)(s - a + bv) :
				                    0ULL;

				if (mid != want)
					inv_ok = 0;
				if (s == 0 && mid != 0)
					inv_ok = 0;
				if (s != 0 && mid != 0 &&
				    mkd_app_menu_adjust_slot(mid, bv, a) != s)
					inv_ok = 0;
			}
		}
	}
	check_that(inv_ok,
	           "adjust_slot identity, zero preservation, and algebraic "
	           "inverse over 1000 boundary triples");

	/* Exhaust all 16 low-nibble combos (0x0..0xF) + high bits 0x10..0xFF.
	 */
	for (d = 0; d < 256u; d++) {
		uint32_t want = ((d & 1u) ? (uint32_t)MOD_OPTION : 0u) |
		                ((d & 2u) ? (uint32_t)MOD_COMMAND : 0u) |
		                ((d & 4u) ? (uint32_t)MOD_CONTROL : 0u) |
		                ((d & 8u) ? (uint32_t)MOD_SHIFT : 0u);
		if (mkd_app_menu_decode_dynamic_modifiers(d) != want)
			mod_ok = 0;
	}
	for (b = 4; b < 32; b++) {
		for (d = 0; d < 16u; d++) {
			uint32_t base =
				mkd_app_menu_decode_dynamic_modifiers(d);
			if (mkd_app_menu_decode_dynamic_modifiers(
				    d | (1u << b)) != base)
				high_ok = 0;
		}
	}
	for (d = 0; d < 16u; d++) {
		if (mkd_app_menu_decode_dynamic_modifiers(d | 0xfffffff0u) !=
		    mkd_app_menu_decode_dynamic_modifiers(d))
			high_ok = 0;
	}
	check_that(mod_ok,
	           "decode_dynamic_modifiers exact across all 0x00..0xFF");
	check_that(high_ok,
	           "decode_dynamic_modifiers ignores all high bits 4..31");
}

static void
check_space_menu_topologies(void)
{
	static const struct {
		size_t ndisp;
		size_t nuser[3];
		int has_fs;
		int cur_fs;
	} topos[] = {
		{ 0, { 0, 0, 0 }, 0, 0 }, { 1, { 0, 0, 0 }, 1, 1 },
		{ 1, { 1, 0, 0 }, 0, 0 }, { 1, { 1, 0, 0 }, 1, 0 },
		{ 1, { 1, 0, 0 }, 1, 1 }, { 1, { 2, 0, 0 }, 0, 0 },
		{ 1, { 2, 0, 0 }, 1, 1 }, { 1, { 3, 0, 0 }, 1, 0 },
		{ 2, { 1, 1, 0 }, 0, 0 }, { 2, { 1, 2, 0 }, 1, 0 },
		{ 2, { 2, 1, 0 }, 1, 1 }, { 2, { 2, 2, 0 }, 0, 0 },
		{ 2, { 3, 2, 0 }, 1, 0 }, { 3, { 1, 1, 1 }, 0, 0 },
		{ 3, { 2, 1, 2 }, 1, 1 },
	};
	size_t ti, di, si, bi, k, checked_cases = 0;
	int inv_ok = 1;

	for (ti = 0; ti < TEST_LEN(topos); ti++) {
		id ds = MSG(id, CLS("NSMutableArray"), "new");
		char uuids[12][24];
		size_t nuuid = 0, total_user = 0;
		const char *bind_list[16];
		size_t nbind = 0;
		int expect_vis;

		for (di = 0; di < topos[ti].ndisp; di++) {
			id sp = MSG(id, CLS("NSMutableArray"), "new");
			id cur = nil;

			for (si = 0; si < topos[ti].nuser[di]; si++) {
				id entry;

				snprintf(uuids[nuuid], sizeof(uuids[nuuid]),
				         "D%zu-U%zu", di + 1, si + 1);
				entry = mk_sp(uuids[nuuid], 0,
				              (uint64_t)(di * 10 + si + 1));
				MSG1(void, sp, "addObject:", id, entry);
				if (!cur && !topos[ti].cur_fs)
					cur = entry;
				nuuid++;
				total_user++;
			}
			if (topos[ti].has_fs) {
				id fs = mk_sp(di == 0 ? "FS-0" : "FS-N", 4,
				              (uint64_t)(100 + di));

				MSG1(void, sp, "addObject:", id, fs);
				if (topos[ti].cur_fs)
					cur = fs;
			}
			if (!cur)
				cur = mk_sp("EMPTY-CUR", 4, 999);
			MSG1(void, ds, "addObject:", id, mk_disp(cur, sp));
			CFRelease(sp);
		}
		expect_vis = topos[ti].ndisp >= 2 ||
		             (topos[ti].ndisp == 1 && total_user >= 2);
		bind_list[nbind++] = NULL;
		bind_list[nbind++] = "AllSpaces";
		bind_list[nbind++] = "allspaces";
		bind_list[nbind++] = "FS-0";
		bind_list[nbind++] = "UNKNOWN-UUID";
		for (si = 0; si < nuuid; si++)
			bind_list[nbind++] = uuids[si];

		for (bi = 0; bi < nbind; bi++) {
			struct mkd_space_choice ch[16], small[2];
			int vis = -1;
			size_t m, checked_cnt = 0;
			CFStringRef bstr =
				bind_list[bi] ?
					CFStringCreateWithCString(
						NULL, bind_list[bi],
						kCFStringEncodingUTF8) :
					NULL;

			memset(ch, 0, sizeof(ch));
			m = mkd_dock_space_menu_build((CFArrayRef)ds, bstr, ch,
			                               TEST_LEN(ch), &vis);
			if (vis != expect_vis)
				inv_ok = 0;
			if (!expect_vis) {
				if (m != 0)
					inv_ok = 0;
			} else {
				if (m < 2 || m > TEST_LEN(ch) ||
				    ch[0].kind != MKD_SPACE_CHOICE_ALL ||
				    ch[m - 1].kind != MKD_SPACE_CHOICE_NONE)
					inv_ok = 0;
				for (k = 0; k < m && k < TEST_LEN(ch); k++)
					if (ch[k].checked)
						checked_cnt++;
				if (checked_cnt != 1)
					inv_ok = 0;
				/* Verify small cap reports full count safely.
				 */
				memset(small, 0xa5, sizeof(small));
				if (mkd_dock_space_menu_build((CFArrayRef)ds,
				                               bstr, small, 1,
				                               NULL) != m ||
				    small[1].kind !=
					    (enum mkd_space_choice_kind)
						    0xa5a5a5a5u)
					inv_ok = 0;
			}
			if (bstr)
				CFRelease(bstr);
			checked_cases++;
		}
		CFRelease(ds);
	}
	check_that(inv_ok && checked_cases >= 100,
	           "single-checkmark invariant across display/space/binding "
	           "topologies");
}

static void
test_window_and_space_c_helpers(void)
{
	id cg, spaces, ws, one_sp, two_sp, two_d, dir_a, dir_b, rows, upd, rem;
	id titles, binds;
	struct mkd_app_window out[8];
	struct mkd_space_choice ch[16];
	int vis = 1;
	size_t n, m;
	CFDictionaryRef ws_ref;

	cg = arr_of(7, cg_w(200, 0, 10, "Other", 1, 400, 300),
	            cg_w(100, 3, 11, "Float", 1, 400, 300),
	            cg_w(100, 0, 12, "Zero", 1, 0, 300),
	            cg_w(100, 0, 13, "ActiveDoc", 1, 800, 600),
	            cg_w(100, 0, 14, "OtherSpaceDoc", 0, 800, 600),
	            cg_w(100, 0, 15, NULL, 0, 800, 600),
	            cg_w(100, 0, 16, NULL, 0, 800, 600));
	spaces = dict_of(2, num_i(13), num_i(101), num_i(14), num_i(102));
	titles = dict_of(1, num_i(15), STR("MinimizedDoc"));
	one_sp = arr_of(
		1, mk_disp(mk_sp("S1", 0, 1),
		           arr_of(2, mk_sp("S1", 0, 1), mk_sp("FS1", 4, 2))));
	two_sp = arr_of(
		1, mk_disp(mk_sp("S1", 0, 11),
		           arr_of(2, mk_sp("S1", 0, 11), mk_sp("S2", 0, 12))));
	two_d = arr_of(
		2,
		mk_disp(mk_sp("D1S1", 0, 21), arr_of(1, mk_sp("D1S1", 0, 21))),
		mk_disp(mk_sp("D2S1", 0, 31),
		        arr_of(1, mk_sp("D2S1", 0, 31))));
	dir_a = file_url("/tmp/dirA");
	dir_b = file_url("/tmp/dirB");
	rows = arr_of(
		2,
		dict_of(2, STR("tile-type"), STR("directory-tile"),
		        STR("tile-data"),
		        dict_of(2, STR("file-data"),
		                dict_of(1, STR("_CFURLString"),
		                        MSG(id, dir_a, "absoluteString")),
		                STR("arrangement"), num_i(1))),
		dict_of(2, STR("tile-type"), STR("directory-tile"),
		        STR("tile-data"),
		        dict_of(2, STR("file-data"),
		                dict_of(1, STR("_CFURLString"),
		                        MSG(id, dir_b, "absoluteString")),
		                STR("displayas"), num_i(0))));

	check_section("app-windows & dock-spaces C99 helpers");
	n = mkd_app_windows_from_cg(100, (CFArrayRef)cg, test_title, NULL,
	                             (void *)titles, out, 8);
	check_equal_ull(n, 3,
	                "only PID 100, layer 0, sized, titled windows kept");
	n = mkd_app_windows_from_cg(
		100,
		(CFArrayRef)arr_of(
			3, cg_w(100, 0, 13, "ActiveDoc", 1, 800, 600),
			cg_w(100, 0, 14, "OtherSpaceDoc", 0, 800, 600),
			cg_w(100, 0, 15, "MinimizedDoc", 0, 800, 600)),
		NULL, test_space, (void *)spaces, out, 2);
	check_equal_ull(n, 3, "reports total matched windows beyond cap");
	check_that(out[0].wid == 13 && out[0].active == 1 &&
	                   !out[0].minimized && out[0].space_id == 101 &&
	                   !strcmp(out[0].title, "ActiveDoc"),
	           "onscreen window marked active with space ID");
	check_that(out[1].wid == 14 && !out[1].active && !out[1].minimized &&
	                   out[1].space_id == 102,
	           "offscreen window with space ID is not marked minimized");
	n = mkd_app_windows_from_cg(
		100,
		(CFArrayRef)arr_of(
			1, cg_w(100, 0, 15, "MinimizedDoc", 0, 800, 600)),
		NULL, test_space, (void *)spaces, out, 4);
	check_that(n == 1 && out[0].minimized == 1 && !out[0].active,
	           "offscreen window with space 0 is marked minimized");

	m = mkd_dock_space_menu_build((CFArrayRef)one_sp, NULL, ch, 16, &vis);
	check_that(
		!vis && !m,
		"single display with 1 user space (+ fullscreen tile) hides "
		"Assign To");
	m = mkd_dock_space_menu_build((CFArrayRef)two_sp, CFSTR("S1"), ch, 16,
	                               &vis);
	check_that(vis == 1 && m == 3,
	           "1 display with 2 user spaces builds All/This/None");
	check_that(ch[0].kind == MKD_SPACE_CHOICE_ALL &&
	                   !strcmp(ch[0].title, "All Desktops") &&
	                   !ch[0].checked,
	           "All Desktops unchecked when S1 bound");
	check_that(ch[1].kind == MKD_SPACE_CHOICE_THIS_DESKTOP &&
	                   !strcmp(ch[1].title, "This Desktop") &&
	                   ch[1].checked,
	           "This Desktop checked for S1");
	check_that(ch[2].kind == MKD_SPACE_CHOICE_NONE &&
	                   !strcmp(ch[2].title, "None") && !ch[2].checked,
	           "None unchecked when S1 bound");
	m = mkd_dock_space_menu_build((CFArrayRef)two_sp, CFSTR("S2"), ch, 16,
	                               &vis);
	check_that(m == 4 && ch[2].kind == MKD_SPACE_CHOICE_OTHER_DESKTOP &&
	                   !strcmp(ch[2].title, "Desktop 2") && ch[2].checked,
	           "non-current bound user space adds checked Desktop 2");
	m = mkd_dock_space_menu_build((CFArrayRef)two_sp, NULL, ch, 16, &vis);
	check_that(m == 3 && ch[2].checked == 1, "NULL binding checks None");
	m = mkd_dock_space_menu_build((CFArrayRef)two_d, CFSTR("D2S1"), ch,
	                               16, &vis);
	check_that(vis == 1 && m == 4 &&
	                   !strcmp(ch[1].title, "Desktop on Display 1") &&
	                   !strcmp(ch[2].title, "Desktop on Display 2") &&
	                   ch[2].checked == 1,
	           "multi-display uses Desktop on Display N labels");
	binds = dict_of(3, STR("com.a"), STR("AllSpaces"), STR("com.b"),
	                STR("S2"), STR("com.c"), STR("MISSING"));
	ws_ref = mkd_dock_ws_bindings_build((CFDictionaryRef)binds,
	                                     (CFArrayRef)two_sp);
	ws = ws_ref ? MSG(id, (id)ws_ref, "autorelease") : nil;
	check_that(eq_str(mkd_get(ws, "com.a"), "Sticky") &&
	                   eq(mkd_get(ws, "com.b"), num_i(12)) &&
	                   !mkd_get(ws, "com.c"),
	           "WS bindings map AllSpaces->Sticky, UUID->id64, skip "
	           "unknown");

	upd = mkd_dock_update_other_rows(rows, dir_a, STR("showas"), num_i(3),
	                                  0);
	rem = mkd_dock_update_other_rows(rows, dir_a, nil, nil, 1);
	check_that(mkd_count(upd) == 2 &&
	                   eq(mkd_get(mkd_get(mkd_at(upd, 0), "tile-data"),
	                               "showas"),
	                      num_i(3)) &&
	                   eq(mkd_get(mkd_get(mkd_at(upd, 0), "tile-data"),
	                               "arrangement"),
	                      num_i(1)) &&
	                   eq(mkd_get(mkd_get(mkd_at(upd, 1), "tile-data"),
	                               "displayas"),
	                      num_i(0)),
	           "mkd_dock_update_other_rows updates matching row only");
	check_that(mkd_count(rem) == 1 &&
	                   eq(mkd_get(mkd_get(mkd_get(mkd_at(rem, 0),
	                                                 "tile-data"),
	                                        "file-data"),
	                               "_CFURLString"),
	                      MSG(id, dir_b, "absoluteString")),
	           "mkd_dock_update_other_rows removes matching row");
	check_space_menu_topologies();
}

static id
menu_entry(const char *name, long cmd, long tag, const char *k1, id v1,
           const char *k2, id v2)
{
	id d = dict_of(3, STR("name"), STR(name), STR("command"), num_i(cmd),
	               STR("tag"), num_i(tag));

	if (k1)
		mkd_put(d, k1, v1);
	if (k2)
		mkd_put(d, k2, v2);
	return d;
}

static void
test_copy_app_menu_decoding_and_dispatch(void)
{
	static const struct {
		const char *t;
		long st;
		int mix;
		const char *m;
	} mks[5] = {
		{ "DashItem", -1, 0, "mark 1 sets mixed dash" },
		{ "CheckedItem", 1, 0, "mark 2 sets checkmark" },
		{ "MinimizedItem", -1, 1, "mark 3 sets minimized diamond" },
		{ "EditedItem", -1, 1, "mark 4 sets edited bullet" },
		{ "UnicodeCheck", 1, 0, "unicode checkmark string sets On" }
	};
	static const struct {
		const char *t;
		int alt;
		unsigned long mask;
		const char *m;
	} dyns[4] = {
		{ "DynBase", 0, 0,
		  "dynamic base not alternate with 0 modifiers" },
		{ "DynOpt", 1, MOD_OPTION,
		  "dynamic 1 inside group becomes Option alternate" },
		{ "DynCmd", 1, MOD_COMMAND,
		  "dynamic 2 inside group becomes Command alternate" },
		{ "AfterBreak", 0, 0,
		  "dynamic-break starts a new primary item even when dynamic "
		  "!= 0" }
	};
	id m = dm_create();
	struct dm_data *d = dm_state(m);
	id entries, menu, opts, sub, it, d1, d2, app_url, img;
	char tmpdir[PATH_MAX], png_path[PATH_MAX];
	CGSize sz;
	size_t i;
	int has_hdr, png_ok;

	test_mkdtemp(tmpdir, sizeof(tmpdir), "mkd-dock-menu");
	CHECK(snprintf(png_path, sizeof(png_path), "%s/icon.png", tmpdir) <
	      (int)sizeof(png_path));
	png_ok = write_sample_png(png_path, 256L, 256L);
	entries = arr_of(
		21, dict_of(1, STR("separator"), mkd_boolean(1)),
		dict_of(3, STR("header"), mkd_boolean(1), STR("name"),
		        STR("SectionHdr"), STR("indent"), num_i(1)),
		menu_entry("DashItem", 2, 10, "mark", num_i(1), NULL, nil),
		menu_entry("CheckedItem", 2, 11, "mark", num_i(2), NULL, nil),
		menu_entry("MinimizedItem", 1, 12, "mark", num_i(3), NULL,
		           nil),
		menu_entry("EditedItem", 2, 13, "mark", num_i(4), NULL, nil),
		menu_entry("UnicodeCheck", 2, 14, "mark", STR("\xe2\x9c\x93"),
		           NULL, nil),
		menu_entry("DisabledItem", 2, 15, "enabled", mkd_boolean(0),
		           "indent", num_i(2)),
		menu_entry("ParentNoClick", 2, 16, "sub",
		           arr_of(1, menu_entry("SubLeaf", 2, 17, NULL, nil,
		                                NULL, nil)),
		           NULL, nil),
		menu_entry("ParentClickable", 2, 18, "parent-selectable",
		           mkd_boolean(1), "sub",
		           arr_of(1, menu_entry("SubLeaf2", 2, 19, NULL, nil,
		                                NULL, nil))),
		menu_entry("DynBase", 2, 20, "dynamic", num_i(0),
		           "dynamic-break", mkd_boolean(1)),
		menu_entry("DynOpt", 2, 21, "dynamic", num_i(1), NULL, nil),
		menu_entry("DynCmd", 2, 22, "dynamic", num_i(2), NULL, nil),
		menu_entry("AfterBreak", 2, 23, "dynamic", num_i(1),
		           "dynamic-break", mkd_boolean(1)),
		menu_entry("SuppressedIcon", 2, 24, "system-icon",
		           num_u(0x6777696e), "icon-enabled", mkd_boolean(0)),
		menu_entry("FlatIconItem", 2, 25, "flat-icon", sample_tiff(),
		           NULL, nil),
		menu_entry("SysIconItem", 2, 26, "system-icon",
		           num_u(0x6777696e), NULL, nil),
		menu_entry("LargeFlatIcon", 2, 27, "flat-icon",
		           sample_tiff_sized(256L, 256L), NULL, nil),
		menu_entry("LargePathIcon", 2, 28, "icon-path", STR(png_path),
		           NULL, nil),
		menu_entry("AppBundlePathIcon", 2, 29, "icon-path",
		           STR("/System/Applications/TextEdit.app"), NULL,
		           nil),
		menu_entry("WideFlatIcon", 2, 30, "flat-icon",
		           sample_tiff_sized(64L, 16L), NULL, nil));

	d1 = file_url("/tmp/DocOne.txt");
	d2 = file_url("/tmp/DocTwo.txt");
	app_url = file_url("/Applications/TestApp.app");

	check_section("Running app full CopyAppMenu decoding & standard menu");
	mkd_assign(
		&d->apps,
		arr_of(1, mk_app(555, "TestApp", "com.example.testapp",
		                 MSG(id, app_url, "absoluteString"), 1, 0)));
	mkd_assign(&d->app_menus, dict_of(1, num_i(555), entries));
	mkd_assign(&d->windows,
	            dict_of(1, num_i(555),
	                    arr_of(1, dict_of(2, STR("wid"), num_i(999),
	                                      STR("title"),
	                                      STR("ShouldNotAppear")))));
	mkd_assign(&d->recents,
	            dict_of(1, STR("com.example.testapp"), arr_of(2, d1, d2)));
	mkd_assign(&d->login_paths, MSG1(id, CLS("NSSet"), "setWithObject:",
	                                  id, MSG(id, app_url, "path")));
	mkd_assign(&d->managed_spaces,
	            arr_of(1, mk_disp(mk_sp("SP-CUR", 0, 10),
	                              arr_of(2, mk_sp("SP-CUR", 0, 10),
	                                     mk_sp("SP-2", 0, 11)))));
	mkd_assign(&d->space_bindings,
	            dict_of(1, STR("com.example.testapp"), STR("AllSpaces")));
	d->visible_other_apps = 2;
	MSG(void, m, "refresh");
	menu = MSG2(id, m, "contextMenuForItem:displayID:", id,
	            MSG(id, app_url, "absoluteString"), CGDirectDisplayID, 42);
	check_that(menu != nil, "context menu created");
	check_that(!mi(menu, "ShouldNotAppear"),
	           "fallback windows suppressed when CopyAppMenu has command "
	           "== 1");
	check_that(MSG(BOOL, MSG1(id, menu, "itemAtIndex:", long, 0L),
	               "isSeparatorItem"),
	           "leading separator preserved");
	it = mi(menu, "SectionHdr");
	has_hdr = MSG1(BOOL, CLS("NSMenuItem"), "respondsToSelector:", SEL,
	               sel_registerName("sectionHeaderWithTitle:"));
	check_that(it != nil && MSG(long, it, "indentationLevel") == 1 &&
	                   (has_hdr ? MSG(BOOL, it, "isSectionHeader") :
	                              !MSG(BOOL, it, "isEnabled")),
	           "CopyAppMenu header item formatted as section header");
	for (i = 0; i < 5; i++) {
		it = mi(menu, mks[i].t);
		check_that(MSG(long, it, "state") == mks[i].st &&
		                   (!mks[i].mix ||
		                    MSG(id, it, "mixedStateImage") != nil),
		           mks[i].m);
	}
	it = mi(menu, "DisabledItem");
	check_that(!MSG(BOOL, it, "isEnabled") &&
	                   MSG(long, it, "indentationLevel") == 2,
	           "disabled and indent preserved");
	it = mi(menu, "ParentNoClick");
	sub = MSG(id, it, "submenu");
	check_that(sub &&
	                   MSG(SEL, it, "action") !=
	                           sel_registerName("appMenuAction:") &&
	                   !MSG(id, it, "representedObject") &&
	                   MSG(SEL, mi(sub, "SubLeaf"), "action") ==
	                           sel_registerName("appMenuAction:"),
	           "non-parent-selectable submenu parent does not run "
	           "appMenuAction");
	it = mi(menu, "ParentClickable");
	check_that(
		MSG(id, it, "submenu") &&
			MSG(SEL, it, "action") ==
				sel_registerName("appMenuAction:") &&
			eq(mkd_get(MSG(id, it, "representedObject"), "tag"),
			   num_i(18)),
		"parent-selectable submenu parent retains action and tag");
	for (i = 0; i < 4; i++) {
		it = mi(menu, dyns[i].t);
		check_that(MSG(BOOL, it, "isAlternate") == dyns[i].alt &&
		                   MSG(unsigned long, it,
		                       "keyEquivalentModifierMask") ==
		                           dyns[i].mask,
		           dyns[i].m);
	}
	check_that(!MSG(id, mi(menu, "SuppressedIcon"), "image"),
	           "icon-enabled false suppresses icon");
	it = mi(menu, "FlatIconItem");
	img = MSG(id, it, "image");
	sz = img ? MSG(CGSize, img, "size") : CGSizeZero;
	check_that(img && sz.width == 16.0 && sz.height == 16.0 &&
	                   is_exact_menu_icon(img),
	           "flat-icon scaled to exact 16 px + 32 px reps");
	it = mi(menu, "SysIconItem");
	img = MSG(id, it, "image");
	sz = img ? MSG(CGSize, img, "size") : CGSizeZero;
	check_that(img && sz.width == 16.0 && sz.height == 16.0 &&
	                   is_exact_menu_icon(img),
	           "system-icon scaled to exact 16 px + 32 px reps");
	check_that(is_exact_menu_icon(
			   MSG(id, mi(menu, "LargeFlatIcon"), "image")),
	           "256x256 flat-icon decodes to exact 16 px + 32 px reps");
	check_that(
		png_ok && is_exact_menu_icon(
				  MSG(id, mi(menu, "LargePathIcon"), "image")),
		"256x256 icon-path PNG decodes to exact 16 px + 32 px reps");
	img = MSG(id, mi(menu, "WideFlatIcon"), "image");
	check_that(is_exact_menu_icon(img) &&
	                   menu_icon_alpha(img, 16, 16) >= 250 &&
	                   menu_icon_alpha(img, 1, 16) >= 250 &&
	                   menu_icon_alpha(img, 16, 4) == 0 &&
	                   menu_icon_alpha(img, 16, 27) == 0,
	           "4:1 flat-icon keeps its aspect centred in the square "
	           "reps instead of being squashed");
	check_that(is_exact_menu_icon(
			   MSG(id, mi(menu, "AppBundlePathIcon"), "image")),
	           "app bundle icon-path uses exact 16 px + 32 px reps");
	check_that(menu_icon_is_dock_render(
			   MSG(id, mi(menu, "AppBundlePathIcon"), "image"),
			   "/System/Applications/TextEdit.app"),
	           "app bundle icon-path 2x rep equals the Dock's ISIcon "
	           "render at 16 pt @2x");
	test_rmtree(tmpdir);

	d->mod_flags = MOD_OPTION | MOD_SHIFT;
	invoke(mi(sub, "SubLeaf"));
	check_that(d->last_app_menu_pid == 555 && d->last_app_menu_cmd == 2 &&
	                   d->last_app_menu_tag == 17 &&
	                   d->last_app_menu_mods == (0x800u | 0x200u) &&
	                   d->last_app_menu_display == 42 &&
	                   eq_str(d->last_app_menu_title, "SubLeaf"),
	           "CopyAppMenu dispatch forwards PID, command, tag, Carbon "
	           "modifiers, displayID, title");
	d->mod_flags = 0;

	it = MSG1(id, menu, "itemWithTitle:", id,
	          MSG(id, d1, "lastPathComponent"));
	check_that(it && is_exact_menu_icon(MSG(id, it, "image")) &&
	                   MSG1(id, menu, "itemWithTitle:", id,
	                        MSG(id, d2, "lastPathComponent")),
	           "recent documents get exact 16 px + 32 px rep icons");
	opts = MSG(id, mi(menu, "Options"), "submenu");
	check_that(opts != nil, "Options submenu exists");
	it = mi(opts, "Keep in Panel");
	check_that(it != nil, "non-persistent app has Keep in Panel");
	invoke(it);
	check_that(d->last_kept_flag && eq(d->last_kept_url, app_url),
	           "Keep in Panel invokes setKept:YES");
	it = mi(opts, "Open at Login");
	check_that(it && MSG(long, it, "state") == 1,
	           "Open at Login reflects current login state");
	invoke(it);
	check_that(!d->last_login_flag && eq(d->last_login_url, app_url),
	           "Open at Login toggles off");
	it = mi(opts, "Show in Finder");
	check_that(it != nil, "Show in Finder present in Options");
	invoke(it);
	check_that(eq(d->last_revealed_url, app_url),
	           "Show in Finder calls revealURL");
	it = mi(opts, "Assign To");
	check_that(it && !MSG(BOOL, it, "isEnabled"),
	           "Assign To disabled header present");
	it = mi(opts, "All Desktops");
	check_that(it && MSG(long, it, "indentationLevel") == 1 &&
	                   MSG(long, it, "state") == 1,
	           "All Desktops checked when bound to AllSpaces");
	it = mi(opts, "This Desktop");
	check_that(it && MSG(long, it, "indentationLevel") == 1,
	           "This Desktop present");
	invoke(it);
	check_that(
		eq_str(d->last_space_uuid, "SP-CUR") &&
			eq_str(d->last_space_bundle, "com.example.testapp") &&
			eq(d->last_space_pids, arr_of(1, num_i(555))),
		"Assign To space click forwards UUID, bundle, and pids");

	check_that(mi(menu, "Show All Windows") != nil,
	           "Show All Windows present");
	it = mi(menu, "Hide");
	check_that(
		it && !MSG(BOOL, it, "isAlternate") &&
			!MSG(unsigned long, it, "keyEquivalentModifierMask"),
		"Hide primary item present with 0 modifiers");
	it = mi(menu, "Hide Others");
	check_that(it && MSG(BOOL, it, "isAlternate") &&
	                   MSG(unsigned long, it,
	                       "keyEquivalentModifierMask") == MOD_OPTION &&
	                   MSG(BOOL, it, "isEnabled"),
	           "Hide Others Option alternate enabled when other apps "
	           "visible");
	invoke(it);
	check_that(eq(d->last_hide_keep, arr_of(1, num_i(555))),
	           "Hide Others forwards item pids to keep visible");
	it = mi(menu, "Quit");
	check_that(
		it && !MSG(BOOL, it, "isAlternate") &&
			!MSG(unsigned long, it, "keyEquivalentModifierMask"),
		"Quit primary item present with 0 modifiers");
	it = mi(menu, "Force Quit");
	check_that(it && MSG(BOOL, it, "isAlternate") &&
	                   MSG(unsigned long, it,
	                       "keyEquivalentModifierMask") == MOD_OPTION,
	           "Force Quit Option alternate present");
	invoke(it);
	check_that(d->last_force_quit_pid == 555,
	           "Force Quit dispatches forceQuitPID");
}

static void
test_fallback_windows_and_hidden_and_unresponsive(void)
{
	id m = dm_create();
	struct dm_data *d = dm_state(m);
	id menu, it;
	pid_t me = getpid();

	check_section("Fallback windows, hidden app, unresponsive app, "
	              "Hide Others disabled");
	mkd_assign(&d->apps,
	            arr_of(1, mk_app(me, "FallbackApp", "com.example.fallback",
	                             nil, 1, 0)));
	mkd_assign(
		&d->windows,
		dict_of(1, num_i((int)me),
		        arr_of(2,
		               dict_of(4, STR("wid"), num_i(71), STR("title"),
		                       STR("Active Win"), STR("active"),
		                       mkd_boolean(1), STR("minimized"),
		                       mkd_boolean(0)),
		               dict_of(4, STR("wid"), num_i(72), STR("title"),
		                       STR("Min Win"), STR("active"),
		                       mkd_boolean(0), STR("minimized"),
		                       mkd_boolean(1)))));
	MSG(void, m, "refresh");
	menu = MSG1(id, m, "contextMenuForItem:", id,
	            STR("bundle:com.example.fallback"));
	it = mi(menu, "Active Win");
	check_that(it && MSG(long, it, "state") == 1 &&
	                   is_exact_menu_icon(MSG(id, it, "image")),
	           "fallback active window has checkmark and single-rep "
	           "<=32x32 px window icon");
	invoke(it);
	check_that(d->last_focused_pid == me && d->last_focused_wid == 71,
	           "clicking fallback window dispatches focusWindowPID:wid:");
	it = mi(menu, "Min Win");
	check_that(it && MSG(long, it, "state") == -1 &&
	                   MSG(id, it, "mixedStateImage"),
	           "fallback minimized window has mixed diamond state");
	check_that(!MSG(BOOL, mi(menu, "Hide Others"), "isEnabled"),
	           "Hide Others disabled when no other visible apps");
	invoke(mi(menu, "Show All Windows"));
	check_that(d->last_expose_pid == me,
	           "Show All Windows invokes showAllWindowsForApp:");

	mkd_assign(&d->apps,
	            arr_of(1, mk_app(888, "HiddenApp", "com.example.hidden",
	                             STR("file:///Applications/Hidden.app"), 0,
	                             1)));
	MSG(void, m, "refresh");
	menu = MSG1(id, m, "contextMenuForItem:", id,
	            STR("file:///Applications/Hidden.app"));
	check_that(menu && mi(menu, "Show") && !mi(menu, "Hide") &&
	                   !mi(menu, "Hide Others"),
	           "hidden app replaces Hide/Hide Others with Show");

	mkd_assign(
		&d->apps,
		arr_of(1, mk_app(777, "HungApp", "com.example.hung",
		                 STR("file:///Applications/Hung.app"), 0, 0)));
	mkd_assign(&d->unresp_pids,
	            MSG1(id, CLS("NSSet"), "setWithObject:", id, num_i(777)));
	mkd_assign(
		&d->app_menus,
		dict_of(1, num_i(777),
		        arr_of(1, dict_of(2, STR("name"), STR("ShouldSkip"),
		                          STR("command"), num_i(2)))));
	mkd_assign(&d->windows,
	            dict_of(1, num_i(777),
	                    arr_of(1, dict_of(2, STR("wid"), num_i(77),
	                                      STR("title"), STR("SkipWin")))));
	MSG(void, m, "refresh");
	menu = MSG1(id, m, "contextMenuForItem:", id,
	            STR("file:///Applications/Hung.app"));
	it = mi(menu, "Application Not Responding");
	check_that(menu && it && !MSG(BOOL, it, "isEnabled"),
	           "unresponsive app shows disabled Application Not "
	           "Responding");
	check_that(menu && !mi(menu, "ShouldSkip") && !mi(menu, "SkipWin"),
	           "unresponsive app skips app menu and window fallback "
	           "entries");
	it = mi(menu, "Force Quit");
	check_that(menu && !mi(menu, "Quit") && it &&
	                   !MSG(BOOL, it, "isAlternate"),
	           "unresponsive app replaces Quit with non-alternate Force "
	           "Quit");
}

static void
test_finder_options_and_relaunch(void)
{
	id m = dm_create();
	struct dm_data *d = dm_state(m);
	id fid = STR("file:///System/Library/CoreServices/Finder.app");
	id menu, opts, it;

	check_section("Finder menu parity (Assign To only, no Quit, "
	              "conditional Relaunch)");
	mkd_assign(&d->apps,
	            arr_of(1, mk_app(101, "Finder", "com.apple.finder", fid, 0,
	                             0)));
	mkd_assign(&d->managed_spaces,
	            arr_of(1, mk_disp(mk_sp("SP1", 0, 1),
	                              arr_of(1, mk_sp("SP1", 0, 1)))));
	MSG(void, m, "refresh");
	menu = MSG1(id, m, "contextMenuForItem:", id, fid);
	check_that(menu && !mi(menu, "Options") && !mi(menu, "Quit") &&
	                   !mi(menu, "Relaunch"),
	           "Finder hides Options on 1 space, omits Quit, hides "
	           "Relaunch without Option");
	mkd_assign(&d->managed_spaces,
	            arr_of(1, mk_disp(mk_sp("SP1", 0, 1),
	                              arr_of(2, mk_sp("SP1", 0, 1),
	                                     mk_sp("SP2", 0, 2)))));
	d->mod_flags = MOD_OPTION;
	menu = MSG1(id, m, "contextMenuForItem:", id, fid);
	opts = MSG(id, mi(menu, "Options"), "submenu");
	check_that(opts && mi(opts, "Assign To") &&
	                   !mi(opts, "Remove from Dock") &&
	                   !mi(opts, "Keep in Panel") &&
	                   !mi(opts, "Open at Login") &&
	                   !mi(opts, "Show in Finder"),
	           "Finder Options contains only Assign To across multiple "
	           "spaces");
	it = mi(menu, "Relaunch");
	check_that(it && !mi(menu, "Quit"),
	           "Finder shows Relaunch (never Quit) when Option held");
	invoke(it);
	check_that(d->last_relaunch_pid == 101,
	           "Finder Relaunch dispatches relaunchFinderPID");
}

static void
test_non_running_and_other_items(void)
{
	id m = dm_create();
	struct dm_data *d = dm_state(m);
	id pinned_url = file_url("/Applications/Pinned.app");
	id dir_url = file_url("/tmp/DocsFolder");
	id file_url_obj = file_url("/tmp/ReadMe.txt");
	id web_url = MSG1(id, CLS("NSURL"), "URLWithString:", id,
	                  STR("https://example.org/"));
	id menu, opts, it, plug;

	check_section("Non-running app & directory/file/url/spacer tiles");
	mkd_assign(
		&d->prefs,
		dict_of(2, STR("persistent-apps"),
		        arr_of(2,
		               dict_of(2, STR("tile-type"), STR("file-tile"),
		                       STR("tile-data"),
		                       dict_of(3, STR("bundle-identifier"),
		                               STR("com.example.pinned"),
		                               STR("file-label"),
		                               STR("Pinned"), STR("file-data"),
		                               dict_of(1, STR("_CFURLString"),
		                                       MSG(id, pinned_url,
		                                           "absoluteStrin"
		                                           "g")))),
		               dict_of(2, STR("tile-type"), STR("spacer-tile"),
		                       STR("GUID"), num_i(1234))),
		        STR("persistent-others"),
		        arr_of(3,
		               dict_of(2, STR("tile-type"),
		                       STR("directory-tile"), STR("tile-data"),
		                       dict_of(5, STR("file-label"),
		                               STR("DocsFolder"),
		                               STR("file-data"),
		                               dict_of(1, STR("_CFURLString"),
		                                       MSG(id, dir_url,
		                                           "absoluteString")),
		                               STR("arrangement"), num_i(2),
		                               STR("displayas"), num_i(1),
		                               STR("showas"), num_i(3))),
		               dict_of(2, STR("tile-type"), STR("file-tile"),
		                       STR("tile-data"),
		                       dict_of(2, STR("file-label"),
		                               STR("ReadMe"), STR("file-data"),
		                               dict_of(1, STR("_CFURLString"),
		                                       MSG(id, file_url_obj,
		                                           "absoluteStrin"
		                                           "g")))),
		               dict_of(2, STR("tile-type"), STR("url-tile"),
		                       STR("tile-data"),
		                       dict_of(2, STR("label"), STR("Example"),
		                               STR("url"),
		                               dict_of(1, STR("_CFURLString"),
		                                       MSG(id, web_url,
		                                           "absoluteStrin"
		                                           "g")))))));
	plug = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	            "initWithTitle:action:keyEquivalent:", id,
	            STR("PluginAction"), SEL, NULL, id, STR(""));
	mkd_assign(&d->plugins,
	            dict_of(1, MSG(id, pinned_url, "path"), arr_of(1, plug)));
	CFRelease(plug);
	mkd_assign(&d->recents,
	            dict_of(1, STR("com.example.pinned"),
	                    arr_of(1, file_url("/tmp/RecentPinned.txt"))));
	mkd_assign(&d->managed_spaces,
	            arr_of(1, mk_disp(mk_sp("S1", 0, 1),
	                              arr_of(2, mk_sp("S1", 0, 1),
	                                     mk_sp("S2", 0, 2)))));
	MSG(void, m, "refresh");

	menu = MSG1(id, m, "contextMenuForItem:", id,
	            MSG(id, pinned_url, "absoluteString"));
	check_that(
		mi(menu, "PluginAction") && mi(menu, "RecentPinned.txt") &&
			mi(menu, "Options") && mi(menu, "Open") &&
			!mi(menu, "Show All Windows") && !mi(menu, "Hide") &&
			!mi(menu, "Quit"),
		"non-running app shows plugin items, recents, Options, Open "
		"only");
	opts = MSG(id, mi(menu, "Options"), "submenu");
	it = mi(opts, "Remove from Dock");
	check_that(it != nil, "persistent app has Remove from Dock");
	invoke(it);
	check_that(!d->last_kept_flag && eq(d->last_kept_url, pinned_url),
	           "Remove from Dock calls setKept:NO");
	check_that(MSG1(id, m, "contextMenuForItem:", id,
	                STR("persistent-apps:spacer:1234")) == nil,
	           "spacer returns nil menu");

	menu = MSG1(id, m, "contextMenuForItem:", id,
	            MSG(id, dir_url, "absoluteString"));
	check_that(
		mi(menu, "Sort by") &&
			MSG(long, mi(menu, "Date Added"), "state") == 1 &&
			MSG(long, mi(menu, "Name"), "state") == 0 &&
			mi(menu, "Display as") &&
			MSG(long, mi(menu, "Folder"), "state") == 1 &&
			mi(menu, "View content as") &&
			MSG(long, mi(menu, "List"), "state") == 1 &&
			mi(menu, "Open \xe2\x80\x9c"
			         "DocsFolder\xe2\x80\x9d"),
		"directory tile exposes Sort by / Display as / View content "
		"as / Open");
	invoke(mi(menu, "Name"));
	check_that(eq_str(d->last_other_key, "arrangement") &&
	                   eq(d->last_other_val, num_i(1)) &&
	                   eq(d->last_other_url, dir_url),
	           "directory sort click calls setOtherOption:value:forURL:");
	opts = MSG(id, mi(menu, "Options"), "submenu");
	check_that(
		opts && mi(opts, "Show in Finder") &&
			mi(opts, "Remove from Dock"),
		"directory Options has Remove from Dock and Show in Finder");
	invoke(mi(opts, "Remove from Dock"));
	check_that(eq(d->last_removed_other_url, dir_url),
	           "directory Remove from Dock calls removeOtherURL:");

	menu = MSG1(id, m, "contextMenuForItem:", id,
	            MSG(id, file_url_obj, "absoluteString"));
	opts = MSG(id, mi(menu, "Options"), "submenu");
	check_that(opts && mi(opts, "Remove from Dock") &&
	                   mi(opts, "Open at Login") &&
	                   mi(opts, "Show in Finder") &&
	                   mi(menu, "Open \xe2\x80\x9c"
	                            "ReadMe\xe2\x80\x9d"),
	           "file tile has Options submenu and Open item");

	menu = MSG1(id, m, "contextMenuForItem:", id,
	            MSG(id, web_url, "absoluteString"));
	it = mi(menu, "Remove from Dock");
	check_that(it && !mi(menu, "Options") && mi(menu, "Open"),
	           "url tile has top-level Remove from Dock and Open");
	invoke(it);
	check_that(eq(d->last_removed_other_url, web_url),
	           "url Remove from Dock calls removeOtherURL:");
}

struct space_batch_ctx {
	id spaces;
	unsigned calls;
	size_t last_count;
};

static int
test_any_in_space(const uint32_t *wids, size_t nwids, void *ctx)
{
	struct space_batch_ctx *sc = ctx;
	size_t i;

	sc->calls++;
	sc->last_count = nwids;
	for (i = 0; i < nwids; i++) {
		id v = MSG1(id, sc->spaces, "objectForKey:", id,
		            num_i((int)wids[i]));
		if (v && MSG(long long, v, "longLongValue") > 0)
			return 1;
	}
	return 0;
}

static id
make_gray_nsimage(void)
{
	unsigned char px[32 * 32 * 4];
	CGContextRef ctx;
	CGImageRef cg;
	id img;
	size_t i;

	for (i = 0; i < 32 * 32; i++) {
		px[i * 4 + 0] = 120;
		px[i * 4 + 1] = 120;
		px[i * 4 + 2] = 120;
		px[i * 4 + 3] = 255;
	}
	ctx = mkd_image_rgba_ctx(px, 32, 32);
	CHECK(ctx != NULL);
	cg = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	CHECK(cg != NULL);
	img = MSG2(id, MID(CLS("NSImage"), "alloc"),
	           "initWithCGImage:size:", CGImageRef, cg, CGSize,
	           CGSizeMake(32, 32));
	CGImageRelease(cg);
	return MSG(id, img, "autorelease");
}

static id
make_task_item(const char *url, int running, int active, int hidden,
               int minimized, int attention)
{
	id d = mkd_dict();

	mkd_put(d, "id", STR(url));
	mkd_put(d, "url", STR(url));
	mkd_put(d, "role", STR("application"));
	mkd_put(d, "label", STR("App"));
	mkd_put(d, "running", mkd_boolean(running));
	mkd_put(d, "active", mkd_boolean(active));
	mkd_put(d, "hidden", mkd_boolean(hidden));
	mkd_put(d, "minimized", mkd_boolean(minimized));
	mkd_put(d, "attention", mkd_boolean(attention));
	mkd_put(d, "pids", running ? arr_of(1, num_i(42)) : mkd_arr());
	return d;
}

static id
btn_frame_contents(id btn)
{
	return MID(mkd_at(MID(MID(btn, "layer"), "sublayers"), 0), "contents");
}

static void
test_minimized_and_task_glints(void)
{
	struct space_batch_ctx sc = { 0 };
	id cg_all_min, cg_mixed, cg_other_sp, cg_empty;
	id m, app_url, a1, a2, it, applet, items, btns;
	id b_min, b_hid, b_att, b_stop, b_stop_att, b_norm, b_foc;
	id subs, f0, i0, f1, i1;
	struct dm_data *d;
	unsigned char *px;
	size_t pw = 0, ph = 0, x;
	unsigned peak67 = 0, max8 = 0, mid_a = 0;

	check_section("Minimized classification & task manager glints");
	sc.spaces = dict_of(1, num_i(22), num_i(102));
	cg_all_min = arr_of(3, cg_w(100, 0, 20, NULL, 0, 800, 600),
	                    cg_w(100, 0, 21, NULL, 0, 640, 480),
	                    cg_w(100, 3, 25, "Float", 1, 200, 200));
	cg_mixed = arr_of(2, cg_w(100, 0, 20, NULL, 1, 800, 600),
	                  cg_w(100, 0, 21, NULL, 0, 640, 480));
	cg_other_sp = arr_of(2, cg_w(100, 0, 21, NULL, 0, 640, 480),
	                     cg_w(100, 0, 22, NULL, 0, 640, 480));
	cg_empty = arr_of(2, cg_w(200, 0, 30, NULL, 0, 800, 600),
	                  cg_w(100, 0, 31, NULL, 0, 0, 480));

	check_that(!mkd_app_all_minimized_from_cg(100, 1, 0,
	                                          (CFArrayRef)cg_all_min,
	                                          test_any_in_space, &sc) &&
	                   sc.calls == 0,
	           "active app is never marked minimized");
	check_that(!mkd_app_all_minimized_from_cg(100, 0, 1,
	                                          (CFArrayRef)cg_all_min,
	                                          test_any_in_space, &sc) &&
	                   sc.calls == 0,
	           "hidden app skips minimized check");
	check_that(!mkd_app_all_minimized_from_cg(100, 0, 0,
	                                          (CFArrayRef)cg_empty,
	                                          test_any_in_space, &sc) &&
	                   sc.calls == 0,
	           "app with 0 valid windows is not minimized");
	check_that(!mkd_app_all_minimized_from_cg(100, 0, 0,
	                                          (CFArrayRef)cg_mixed,
	                                          test_any_in_space, &sc) &&
	                   sc.calls == 0,
	           "1 onscreen + 1 minimized is not minimized (0 space IPCs)");
	check_that(mkd_app_all_minimized_from_cg(
			   100, 0, 0, (CFArrayRef)cg_all_min,
			   test_any_in_space, &sc) == 1 &&
	                   sc.calls == 1 && sc.last_count == 2,
	           "all-minimized batches candidate wids and returns 1");
	sc.calls = 0;
	check_that(!mkd_app_all_minimized_from_cg(100, 0, 0,
	                                          (CFArrayRef)cg_other_sp,
	                                          test_any_in_space, &sc) &&
	                   sc.calls == 1,
	           "other Space + minimized returns 0");

	/* Multi-PID conjunction for minimized and disjunction for attention.
	 */
	m = dm_create();
	d = dm_state(m);
	app_url = STR("file:///Applications/Multi.app/");
	a1 = dict_of(6, STR("pid"), num_i(101), STR("label"), STR("Multi"),
	             STR("url"), app_url, STR("active"), mkd_boolean(0),
	             STR("minimized"), mkd_boolean(1), STR("attention"),
	             mkd_boolean(0));
	a2 = dict_of(6, STR("pid"), num_i(102), STR("label"), STR("Multi"),
	             STR("url"), app_url, STR("active"), mkd_boolean(0),
	             STR("minimized"), mkd_boolean(0), STR("attention"),
	             mkd_boolean(1));
	mkd_assign(&d->apps, arr_of(2, a1, a2));
	MV(m, "refresh");
	it = mkd_at(MID(m, "items"), 1);
	check_that(!mkd_flag(mkd_get(it, "minimized")) &&
	                   mkd_flag(mkd_get(it, "attention")),
	           "multi-PID merges minimized by AND and attention by OR");
	a2 = dict_of(6, STR("pid"), num_i(102), STR("label"), STR("Multi"),
	             STR("url"), app_url, STR("active"), mkd_boolean(0),
	             STR("minimized"), mkd_boolean(1), STR("attention"),
	             mkd_boolean(0));
	mkd_assign(&d->apps, arr_of(2, a1, a2));
	MV(m, "refresh");
	it = mkd_at(MID(m, "items"), 1);
	check_that(mkd_flag(mkd_get(it, "minimized")) &&
	                   !mkd_flag(mkd_get(it, "attention")),
	           "multi-PID sets minimized when every PID is minimized");

	/* MKDIconTaskManager precedence & menu-open hover retention. */
	applet = MSG2(id, MID((id)mkd_icon_task_manager_class(), "alloc"),
	              "initWithAssets:model:", id, STR("build/assets/tasks"),
	              id, m);
	MV1(applet, "setTopEdge:", BOOL, YES);
	MV1(applet, "setRenderingScale:", CGFloat, 2.0);
	MV1(applet, "setFrame:", CGRect, CGRectMake(0, 0, 420, 48));
	items = arr_of(7, make_task_item("file:///A/Min.app", 1, 0, 0, 1, 0),
	               make_task_item("file:///A/HidAct.app", 1, 1, 1, 0, 0),
	               make_task_item("file:///A/AttAll.app", 1, 1, 1, 1, 1),
	               make_task_item("file:///A/Stopped.app", 0, 0, 1, 1, 0),
	               make_task_item("file:///A/StopAtt.app", 0, 0, 0, 0, 1),
	               make_task_item("file:///A/Normal.app", 1, 0, 0, 0, 0),
	               make_task_item("file:///A/Focus.app", 1, 1, 0, 0, 0));
	MV1(applet, "setItems:", id, items);
	MV(applet, "layoutSubtreeIfNeeded");
	btns = MID(applet, "taskButtons");
	check_that(mkd_count(btns) == 7, "task manager builds 7 test buttons");
	b_min = mkd_at(btns, 0);
	b_hid = mkd_at(btns, 1);
	b_att = mkd_at(btns, 2);
	b_stop = mkd_at(btns, 3);
	b_stop_att = mkd_at(btns, 4);
	b_norm = mkd_at(btns, 5);
	b_foc = mkd_at(btns, 6);
	MV1(b_norm, "setIconImage:", id, make_gray_nsimage());
	for (x = 0; x < 7; x++)
		MV(mkd_at(btns, x), "updateLayer");

	f0 = btn_frame_contents(b_min);
	px = mkd_image_pixels((CGImageRef)f0, &pw, &ph);
	if (px && pw > 0 && ph >= 16) {
		for (x = 0; x < pw; x++) {
			unsigned a6 = px[(6 * pw + x) * 4 + 3];
			unsigned a7 = px[(7 * pw + x) * 4 + 3];
			unsigned a8 = px[(8 * pw + x) * 4 + 3];
			unsigned am = px[((ph / 2) * pw + x) * 4 + 3];
			if (a6 > peak67)
				peak67 = a6;
			if (a7 > peak67)
				peak67 = a7;
			if (a8 > max8)
				max8 = a8;
			if (am > mid_a)
				mid_a = am;
		}
	}
	free(px);
	check_that(f0 != nil && peak67 >= 163 && max8 == 0 && mid_a == 0,
	           "minimized task renders Oxygen north-minimized with top "
	           "glint at y=6..7, y=8 == 0, and transparent center");
	check_that(mkd_image_equal((CGImageRef)f0,
	                           (CGImageRef)btn_frame_contents(b_hid)),
	           "hidden overrides active and renders minimized glint");
	f1 = btn_frame_contents(b_att);
	check_that(f1 != nil &&
	                   !mkd_image_equal((CGImageRef)f1, (CGImageRef)f0) &&
	                   !mkd_image_equal(
				   (CGImageRef)f1,
				   (CGImageRef)btn_frame_contents(b_foc)),
	           "attention overrides hidden, minimized and active");
	check_that(
		btn_frame_contents(b_stop) == nil &&
			mkd_image_equal(
				(CGImageRef)f1,
				(CGImageRef)btn_frame_contents(b_stop_att)),
		"non-running launcher uses state 0 unless attention is set");

	/* Mismatch #5: menu_open keeps hover frame & highlighted icon. */
	subs = MID(MID(b_norm, "layer"), "sublayers");
	f0 = MID(mkd_at(subs, 0), "contents");
	i0 = MID(mkd_at(subs, 1), "contents");
	MV1(b_norm, "mouseEntered:", id, nil);
	MV(b_norm, "updateLayer");
	f1 = MID(mkd_at(subs, 0), "contents");
	i1 = MID(mkd_at(subs, 1), "contents");
	check_that(f1 != nil && f1 != f0 && i1 != nil && i1 != i0,
	           "hover switches task button to hover frame and gamma icon");
	MV1(applet, "setMenuOpenButton:", id, b_norm);
	MV1(b_norm, "mouseExited:", id, nil);
	MV(b_norm, "updateLayer");
	check_that(MID(mkd_at(subs, 0), "contents") == f1 &&
	                   MID(mkd_at(subs, 1), "contents") == i1,
	           "setMenuOpenButton: keeps hover frame and gamma icon "
	           "across mouseExited:");
	MV1(applet, "setMenuOpenButton:", id, nil);
	MV(b_norm, "updateLayer");
	check_that(MID(mkd_at(subs, 0), "contents") == f0 &&
	                   MID(mkd_at(subs, 1), "contents") == i0,
	           "clearing setMenuOpenButton: reverts frame and icon");
	MV1(applet, "setMenuOpenButton:", id, b_norm);
	MV(b_norm, "updateLayer");
	check_that(MID(mkd_at(subs, 0), "contents") == f1 &&
	                   MID(mkd_at(subs, 1), "contents") == i1,
	           "setMenuOpenButton: populates hover frame without prior "
	           "hover");
	MV1(applet, "setMenuOpenButton:", id, nil);
	CFRelease(applet);
}

static void
test_task_manager_kde_options(void)
{
	id m = dm_create();
	struct dm_data *d = dm_state(m);
	id a_cur, a_other, a_min, items, applet, btns, b0, b1, subs;
	CGSize sz0, sz2;
	double min0, min2;
	CGEventRef cg;
	id ev;

	check_section("KDE taskManager filters, spacing, badges, tooltips and "
	              "middle-click");
	a_cur = dict_of(7, STR("pid"), num_i(201), STR("label"), STR("Cur"),
	                STR("url"), STR("file:///Applications/Cur.app/"),
	                STR("active"), mkd_boolean(0), STR("minimized"),
	                mkd_boolean(0), STR("hidden"), mkd_boolean(0),
	                STR("onCurrentDesktop"), mkd_boolean(1));
	a_other =
		dict_of(7, STR("pid"), num_i(202), STR("label"), STR("Other"),
		        STR("url"), STR("file:///Applications/Other.app/"),
		        STR("active"), mkd_boolean(0), STR("minimized"),
		        mkd_boolean(0), STR("hidden"), mkd_boolean(0),
		        STR("onCurrentDesktop"), mkd_boolean(0));
	a_min = dict_of(7, STR("pid"), num_i(203), STR("label"), STR("Min"),
	                STR("url"), STR("file:///Applications/Min.app/"),
	                STR("active"), mkd_boolean(0), STR("minimized"),
	                mkd_boolean(1), STR("hidden"), mkd_boolean(0),
	                STR("onCurrentDesktop"), mkd_boolean(0));
	mkd_assign(&d->apps, arr_of(3, a_cur, a_other, a_min));
	MV(m, "refresh");
	check_that(mkd_count(MID(m, "items")) == 4,
	           "default task model keeps Finder and all 3 running apps");

	MV1(m, "setShowOnlyCurrentDesktop:", BOOL, YES);
	MV(m, "refresh");
	items = MID(m, "items");
	check_that(mkd_count(items) == 2 &&
	                   eq(mkd_get(mkd_at(items, 0), "bundleIdentifier"),
	                      STR("com.apple.finder")) &&
	                   eq(mkd_get(mkd_at(items, 1), "label"), STR("Cur")),
	           "showOnlyCurrentDesktop keeps persistent Finder and "
	           "current-Space apps");

	MV1(m, "setShowOnlyCurrentDesktop:", BOOL, NO);
	MV1(m, "setShowOnlyMinimized:", BOOL, YES);
	MV(m, "refresh");
	items = MID(m, "items");
	check_that(mkd_count(items) == 2 &&
	                   eq(mkd_get(mkd_at(items, 0), "bundleIdentifier"),
	                      STR("com.apple.finder")) &&
	                   eq(mkd_get(mkd_at(items, 1), "label"), STR("Min")),
	           "showOnlyMinimized keeps persistent Finder and minimized "
	           "apps");
	MV1(m, "setShowOnlyMinimized:", BOOL, NO);

	applet = MSG2(id, MID((id)mkd_icon_task_manager_class(), "alloc"),
	              "initWithAssets:model:", id, STR("build/assets/tasks"),
	              id, m);
	MV1(applet, "setTopEdge:", BOOL, YES);
	MV1(applet, "setRenderingScale:", CGFloat, 2.0);
	MV1(applet, "setFrame:", CGRect, CGRectMake(0, 0, 420, 48));
	items = arr_of(2,
	               dict_of(5, STR("id"), STR("file:///A/One.app"),
	                       STR("url"), STR("file:///A/One.app"),
	                       STR("label"), STR("AppOne"), STR("running"),
	                       mkd_boolean(1), STR("badge"), STR("3")),
	               dict_of(5, STR("id"), STR("file:///A/Two.app"),
	                       STR("url"), STR("file:///A/Two.app"),
	                       STR("label"), STR("AppTwo"), STR("running"),
	                       mkd_boolean(1), STR("badge"), STR("7")));
	MV1(applet, "setItems:", id, items);
	MV(applet, "layoutSubtreeIfNeeded");
	btns = MID(applet, "taskButtons");
	b0 = mkd_at(btns, 0);
	b1 = mkd_at(btns, 1);
	MV(b0, "updateLayer");
	sz0 = MSG(CGSize, applet, "intrinsicContentSize");
	min0 = MD(applet, "minimumContentWidth");
	subs = MID(MID(b0, "layer"), "sublayers");
	check_that(fabs(mkd_frame(b1).origin.x -
	                CGRectGetMaxX(mkd_frame(b0))) < 0.5 &&
	                   MID(mkd_at(subs, 2), "contents") != nil &&
	                   eq(MID(b0, "toolTip"), STR("AppOne")),
	           "default taskManager renders 0pt gap, badges and tooltips");

	MV1(applet, "setIconSpacing:", int, 2);
	MV(applet, "layoutSubtreeIfNeeded");
	sz2 = MSG(CGSize, applet, "intrinsicContentSize");
	min2 = MD(applet, "minimumContentWidth");
	check_that(fabs((sz2.width - sz0.width) - 8.0) < 0.5 &&
	                   fabs((min2 - min0) - 8.0) < 0.5 &&
	                   fabs((mkd_frame(b1).origin.x -
	                         CGRectGetMaxX(mkd_frame(b0))) -
	                        8.0) < 0.5,
	           "iconSpacing=2 adds 8pt gap between task buttons");

	MV1(applet, "setShowBadges:", BOOL, NO);
	MV1(applet, "setShowToolTips:", BOOL, NO);
	MV(b0, "updateLayer");
	check_that(MID(mkd_at(subs, 2), "contents") == nil &&
	                   MID(b0, "toolTip") == nil &&
	                   eq(MID(b0, "accessibilityLabel"), STR("AppOne")),
	           "showBadges=false and showToolTips=false hide badges and "
	           "tooltips while keeping AX label");

	cg = CGEventCreateMouseEvent(NULL, kCGEventOtherMouseDown, CGPointZero,
	                             kCGMouseButtonCenter);
	ev = cg ? MSG1(id, CLS("NSEvent"), "eventWithCGEvent:", CGEventRef,
	               cg) :
	          nil;
	if (cg)
		CFRelease(cg);
	d->action_count = 0;
	MV1(b0, "otherMouseDown:", id, ev);
	check_that(d->action_count == 1 &&
	                   d->last_action == MKDDockActionNewInstance &&
	                   eq(d->last_action_item, STR("file:///A/One.app")),
	           "default middle-click dispatches MKDDockActionNewInstance");

	MV1(applet, "setMiddleClickAction:", int, 2);
	MV1(b0, "otherMouseDown:", id, ev);
	check_that(d->action_count == 2 &&
	                   d->last_action == MKDDockActionClose,
	           "middleClickAction=close dispatches MKDDockActionClose");

	MV1(applet, "setMiddleClickAction:", int, 3);
	MV1(b0, "otherMouseDown:", id, ev);
	check_that(d->action_count == 3 &&
	                   d->last_action == MKDDockActionToggleMinimized,
	           "middleClickAction=toggleMinimized dispatches "
	           "MKDDockActionToggleMinimized");

	MV1(applet, "setMiddleClickAction:", int, 0);
	MV1(b0, "otherMouseDown:", id, ev);
	check_that(d->action_count == 3,
	           "middleClickAction=none ignores middle-click");

	CFRelease(applet);
}

static int
run_dock_menu(void)
{
	void *pool = objc_autoreleasePoolPush();

	test_app_menu_c_helpers();
	test_window_and_space_c_helpers();
	test_copy_app_menu_decoding_and_dispatch();
	test_fallback_windows_and_hidden_and_unresponsive();
	test_finder_options_and_relaunch();
	test_non_running_and_other_items();
	test_minimized_and_task_glints();
	test_task_manager_kde_options();
	objc_autoreleasePoolPop(pool);
	return check_finish("dock-menu");
}

int
test_dock_menu(void)
{
	return run_dock_menu();
}
