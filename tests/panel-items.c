/*
 * Task model (src/panel/dock-items.c): pinned Dock preferences merged with
 * running applications, event coalescing and bookmark resolution, on fixture
 * inputs.
 */
#define TEST_APPKIT
#include "helpers.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <unistd.h>

#include "../src/dock/app-menu.h"
#include "../src/objc-class.h"
#include "../src/panel/app-activate.h"
#include "../src/panel/dock-items.h"
#include "../src/panel/dock-options.h"
#include "check.h"

extern id NSTemporaryDirectory(void);
extern id NSWorkspaceDidLaunchApplicationNotification;
extern id NSWorkspaceDidTerminateApplicationNotification;
extern id NSWorkspaceDidActivateApplicationNotification;

struct fix_data {
	id fixture;
	id source_apps;
	id last_kind;
	id source_prefs;
	unsigned long pref_reads;
	id last_url;
	id last_cfg;
	int fake_dock_running;
	enum mak4_app_window_state fake_win_state;
	pid_t presented_pid;
};

static Class fix_class;
static ptrdiff_t fix_offset;

static struct fix_data *
fix_state(id self)
{
	return (struct fix_data *)((char *)self + fix_offset);
}

static void
fix_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, mak4_dock_items_class() };
	struct fix_data *f = fix_state(self);

	mak4_assign(&f->fixture, nil);
	mak4_assign(&f->source_apps, nil);
	mak4_assign(&f->last_kind, nil);
	mak4_assign(&f->source_prefs, nil);
	mak4_assign(&f->last_url, nil);
	mak4_assign(&f->last_cfg, nil);
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
fix_snapshot(id self, SEL cmd)
{
	struct objc_super super = { self, mak4_dock_items_class() };
	id f = fix_state(self)->fixture;

	if (f)
		return f;
	return ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super,
	                                                             cmd);
}

static id
fix_read_prefs(id self, SEL cmd)
{
	struct fix_data *f = fix_state(self);

	(void)cmd;
	++f->pref_reads;
	return f->source_prefs ? f->source_prefs :
	                         MSG(id, CLS("NSDictionary"), "dictionary");
}

static id
fix_running_apps(id self, SEL cmd)
{
	id a = fix_state(self)->source_apps;

	(void)cmd;
	return a ? a : MSG(id, CLS("NSArray"), "array");
}

static int
fix_dock_running(id self, SEL cmd)
{
	(void)cmd;
	return fix_state(self)->fake_dock_running;
}

static enum mak4_app_window_state
fix_win_state(id self, SEL cmd, pid_t pid)
{
	(void)cmd;
	(void)pid;
	return fix_state(self)->fake_win_state;
}

static void
fix_present_win(id self, SEL cmd, pid_t pid)
{
	(void)cmd;
	__atomic_store_n(&fix_state(self)->presented_pid, pid,
	                 __ATOMIC_RELEASE);
}

static pid_t
loaded_presented_pid(id self)
{
	return __atomic_load_n(&fix_state(self)->presented_pid,
	                       __ATOMIC_ACQUIRE);
}

static void
fix_reveal_url(id self, SEL cmd, id url)
{
	struct fix_data *f = fix_state(self);

	(void)cmd;
	mak4_assign(&f->last_kind, STR("reveal"));
	mak4_assign(&f->last_url, url);
	mak4_assign(&f->last_cfg, nil);
}

static void
fix_open_app(id self, SEL cmd, id url, id cfg, void (^done)(id, id))
{
	struct fix_data *f = fix_state(self);

	(void)cmd;
	mak4_assign(&f->last_kind, STR("application"));
	mak4_assign(&f->last_url, url);
	mak4_assign(&f->last_cfg, cfg);
	done(nil, nil);
}

static void
fix_open_url(id self, SEL cmd, id url, id cfg, void (^done)(id, id))
{
	struct fix_data *f = fix_state(self);

	(void)cmd;
	mak4_assign(&f->last_kind, STR("url"));
	mak4_assign(&f->last_url, url);
	mak4_assign(&f->last_cfg, cfg);
	done(nil, nil);
}

static id
fix_create(void)
{
	Class type;
	id obj;

	if (!fix_class) {
		type = mak4_class_allocate(mak4_dock_items_class(),
		                           "FixtureItems_", &fix_class);
		REQUIRE(type != Nil, "allocate FixtureItems");
		REQUIRE(mak4_class_ivar(type, "fixdata",
		                        sizeof(struct fix_data),
		                        "{FixtureItemsData=}"),
		        "add fixdata ivar");
		REQUIRE(mak4_class_method(type, "dealloc", (IMP)fix_dealloc,
		                          NULL),
		        "add dealloc");
		REQUIRE(mak4_class_method(type, "snapshot", (IMP)fix_snapshot,
		                          NULL),
		        "add snapshot");
		REQUIRE(mak4_class_method(type, "readPreferences",
		                          (IMP)fix_read_prefs, NULL),
		        "add readPreferences");
		REQUIRE(mak4_class_method(type, "runningApplications",
		                          (IMP)fix_running_apps, NULL),
		        "add runningApplications");
		REQUIRE(mak4_class_method(type, "nativeDockRunning",
		                          (IMP)fix_dock_running, NULL),
		        "add nativeDockRunning");
		REQUIRE(mak4_class_method(type, "windowStateForPID:",
		                          (IMP)fix_win_state, NULL),
		        "add windowStateForPID");
		REQUIRE(mak4_class_method(type, "presentWindowForPID:",
		                          (IMP)fix_present_win, NULL),
		        "add presentWindowForPID");
		REQUIRE(mak4_class_method(
				type, "revealURL:", (IMP)fix_reveal_url, NULL),
		        "add revealURL");
		REQUIRE(mak4_class_method(
				type,
				"openApplication:configuration:completion:",
				(IMP)fix_open_app, NULL),
		        "add openApplication");
		REQUIRE(mak4_class_method(type,
		                          "openURL:configuration:completion:",
		                          (IMP)fix_open_url, NULL),
		        "add openURL");
		objc_registerClassPair(type);
		fix_offset = ivar_getOffset(
			class_getInstanceVariable(type, "fixdata"));
		fix_class = type;
	}
	obj = MSG(id, MSG(id, (id)fix_class, "alloc"), "init");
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

static int
eq(id a, id b)
{
	return a && b && MSG1(BOOL, a, "isEqual:", id, b);
}

static int
eq_str(id a, const char *s)
{
	return a && MSG1(BOOL, a, "isEqual:", id, STR(s));
}

static id
row_typed(const char *url, const char *bundle, const char *type)
{
	return dict_of(2, STR("tile-type"), STR(type), STR("tile-data"),
	               dict_of(3, STR("file-data"),
	                       dict_of(1, STR("_CFURLString"), STR(url)),
	                       STR("bundle-identifier"), STR(bundle),
	                       STR("file-label"), STR(bundle)));
}

static id
row(const char *url, const char *bundle)
{
	return row_typed(url, bundle, "file-tile");
}

static id
app_state(const char *url, const char *bundle, int pid, int active, int hidden)
{
	return dict_of(5, STR("url"), STR(url), STR("bundleIdentifier"),
	               STR(bundle), STR("pid"), num_i(pid), STR("active"),
	               mak4_boolean(active), STR("hidden"),
	               mak4_boolean(hidden));
}

static id
app_entry(const char *url, const char *bundle, int pid)
{
	return app_state(url, bundle, pid, 0, 0);
}

static id
find_by_url(id items, id url)
{
	unsigned long i, n = mak4_count(items);
	id item;

	for (i = 0; i < n; i++) {
		item = mak4_at(items, i);
		if (eq(mak4_get(item, "url"), url))
			return item;
	}
	return nil;
}

static void
pump(void)
{
	REQUIRE(test_drain_main_queue(2.0),
	        "Task model main queue did not drain");
}

static int
open_item(id m, id item_id, int do_pump)
{
	__block int ok = 0;

	MSG2(void, m, "openItem:completion:", id, item_id, void (^)(id),
	     ^(id e) {
	       ok = (e == nil);
	     });
	if (do_pump)
		pump();
	return ok;
}

static int
do_action(id m, MAK4DockAction act, id item_id)
{
	__block int ok = 0;

	MSG3(void, m, "performAction:item:completion:", MAK4DockAction, act,
	     id, item_id, void (^)(id), ^(id e) {
	       ok = (e == nil);
	     });
	return ok;
}

static void
write_sfl(id path, id doc, const char *text)
{
	CFDataRef bm;
	id root, arch;

	MSG4(BOOL, STR(text), "writeToURL:atomically:encoding:error:", id, doc,
	     BOOL, YES, unsigned long, 4UL, id *, NULL);
	bm = CFURLCreateBookmarkData(NULL, (CFURLRef)doc, 0, NULL, NULL, NULL);
	root = dict_of(1, STR("items"),
	               arr_of(1, dict_of(2, STR("visibility"), num_i(0),
	                                 STR("Bookmark"), (id)bm)));
	if (bm)
		CFRelease(bm);
	arch = MSG3(id, CLS("NSKeyedArchiver"),
	            "archivedDataWithRootObject:requiringSecureCoding:error:",
	            id, root, BOOL, NO, id *, NULL);
	MSG2(BOOL, arch, "writeToFile:atomically:", id, path, BOOL, YES);
}

int
main(void)
{
	void *pool = objc_autoreleasePoolPush();
	id prefs, running, items, a, native_url, folder_data, settings, native;
	id stack, no_recents, stopped, spacers, spaced, model, previous;
	id temporary, original, moved, again, files, file_error = nil, ws_nc;
	id recent_dir, doc4, doc3, sfl4, sfl3, found, proc_env;
	CFDataRef bookmark;
	struct fix_data *fm;
	__block unsigned long changes = 0;
	unsigned long revision;
	int made, i;

	prefs = dict_of(
		3, STR("persistent-apps"),
		arr_of(2, row("file:///Apps/A.app/", "test.a"),
		       row("file:///Apps/B.app", "test.b")),
		STR("recent-apps"),
		arr_of(2, row("file:///Apps/A.app", "test.a"),
		       row("file:///Apps/C.app/", "test.c")),
		STR("persistent-others"),
		arr_of(3,
		       row_typed("file:///tmp/folder", "", "directory-tile"),
		       row_typed("https://example.org/", "", "url-tile"),
		       row_typed("file:///tmp/trash", "", "trash-tile")));
	running =
		arr_of(4, app_state("file:///Apps/A.app", "test.a", 101, 0, 1),
		       app_state("file:///Apps/A.app/", "test.a", 102, 1, 0),
		       app_entry("file:///Other/A.app", "test.a", 103),
		       app_entry("file:///Apps/D.app", "test.d", 104));
	items = mak4_dock_merge(prefs, running);
	a = find_by_url(items, STR("file:///Apps/A.app"));
	files = MSG(id, CLS("NSFileManager"), "defaultManager");
	ws_nc = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	            "notificationCenter");

	check_that(mak4_count(items) == 8,
	           "Finder, pinned/recent/transient apps and other items "
	           "retain region ordering");
	check_that(
		eq(mak4_get(a, "pids"), arr_of(2, num_i(101), num_i(102))) &&
			mak4_flag(mak4_get(a, "persistent")) &&
			mak4_flag(mak4_get(a, "recent")),
		"Trailing slash and recent/pinned duplicates share one app "
		"identity");
	check_that(mak4_flag(mak4_get(a, "active")) &&
	                   !mak4_flag(mak4_get(a, "hidden")),
	           "Multi-process activation and hidden state are aggregated");
	check_that(eq(mak4_get(find_by_url(items, STR("file:///Other/A.app")),
	                       "pids"),
	              arr_of(1, num_i(103))),
	           "Same bundle ID at another URL stays separate");
	check_that(eq_str(mak4_get(mak4_at(items, 1), "url"),
	                  "file:///Apps/A.app") &&
	                   eq_str(mak4_get(mak4_at(items, 2), "url"),
	                          "file:///Apps/B.app") &&
	                   eq_str(mak4_get(mak4_at(items, 6), "role"),
	                          "directory"),
	           "Native pinned order precedes transient apps and folders");
	check_that(!find_by_url(items, STR("file:///tmp/trash")),
	           "Trash is excluded");

	native_url =
		dict_of(2, STR("tile-type"), STR("url-tile"), STR("tile-data"),
		        dict_of(2, STR("url"),
		                dict_of(1, STR("_CFURLString"),
		                        STR("https://example.org/native")),
		                STR("label"), STR("Native link")));
	folder_data =
		MSG(id, row_typed("file:///tmp/stack", "", "directory-tile"),
		    "mutableCopy");
	settings = MSG(id, mak4_get(folder_data, "tile-data"), "mutableCopy");
	mak4_put(settings, "showas", num_i(1));
	mak4_put(settings, "displayas", num_i(2));
	mak4_put(settings, "arrangement", num_i(3));
	mak4_put(settings, "preferreditemsize", num_i(64));
	mak4_put(folder_data, "tile-data", settings);
	CFRelease(settings);
	native = mak4_dock_merge(dict_of(1, STR("persistent-others"),
	                                 arr_of(2, native_url, folder_data)),
	                         MSG(id, CLS("NSArray"), "array"));
	CFRelease(folder_data);
	check_that(
		eq_str(mak4_get(find_by_url(native, STR("https://example.org/"
		                                        "native")),
		                "label"),
		       "Native link"),
		"URL tiles use native url/label property-list fields");
	stack = find_by_url(native, STR("file:///tmp/stack"));
	check_that(eq(mak4_get(stack, "showas"), num_i(1)) &&
	                   eq(mak4_get(stack, "displayas"), num_i(2)) &&
	                   eq(mak4_get(stack, "arrangement"), num_i(3)) &&
	                   eq(mak4_get(stack, "preferreditemsize"), num_i(64)),
	           "All four native folder stack settings survive the model "
	           "boundary");

	no_recents = MSG(id, prefs, "mutableCopy");
	mak4_put(no_recents, "show-recents", mak4_boolean(0));
	check_that(!find_by_url(mak4_dock_merge(no_recents, running),
	                        STR("file:///Apps/C.app")),
	           "Disabled recent apps do not reserve a slot");
	CFRelease(no_recents);
	stopped = mak4_dock_merge(prefs, MSG(id, CLS("NSArray"), "array"));
	check_that(!mak4_flag(mak4_get(
			   find_by_url(stopped, STR("file:///Apps/A.app")),
			   "running")) &&
	                   !find_by_url(stopped, STR("file:///Apps/D.app")),
	           "Termination clears running state and removes transient "
	           "apps");
	check_that(eq(mak4_get(find_by_url(items, STR("file:///Apps/A.app")),
	                       "pids"),
	              arr_of(2, num_i(101), num_i(102))),
	           "Published snapshots stay unchanged after subsequent "
	           "merges");
	check_that(eq(mak4_dock_merge(prefs, running), items),
	           "Unchanged input yields an equal snapshot");

	spacers =
		dict_of(1, STR("persistent-apps"),
		        arr_of(2,
		               dict_of(2, STR("tile-type"), STR("spacer-tile"),
		                       STR("GUID"), num_i(11)),
		               dict_of(2, STR("tile-type"), STR("spacer-tile"),
		                       STR("GUID"), num_i(12))));
	spaced = mak4_dock_merge(spacers, MSG(id, CLS("NSArray"), "array"));
	check_that(mak4_count(spaced) == 3 &&
	                   !eq(mak4_get(mak4_at(spaced, 1), "id"),
	                       mak4_get(mak4_at(spaced, 2), "id")),
	           "Native spacer identities remain distinct");
	check_that(mak4_count(mak4_dock_merge(
			   dict_of(2, STR("persistent-apps"),
			           arr_of(3, num_i(1),
			                  MSG(id, CLS("NSNull"), "null"),
			                  dict_of(1, STR("tile-data"),
			                          num_i(42))),
			           STR("persistent-others"),
			           MSG(id, CLS("NSNull"), "null")),
			   MSG(id, CLS("NSArray"), "array"))) == 1,
	           "Malformed preference records are ignored safely");

	model = fix_create();
	fm = fix_state(model);
	mak4_assign(&fm->fixture, items);
	MSG1(void, model, "setChanged:", void (^)(id, unsigned long),
	     ^(id u, unsigned long r) {
	       (void)u;
	       (void)r;
	       ++changes;
	     });
	MSG(void, model, "refresh");
	revision = MSG(unsigned long, model, "revision");
	MSG(void, model, "refresh");
	check_that(MSG(unsigned long, model, "revision") == revision &&
	                   changes == 1,
	           "Unchanged refresh does not publish or increment revision");
	check_that(!open_item(model, STR("missing:identity"), 0),
	           "Stale/unknown activation targets fail without opening an "
	           "app");
	check_that(open_item(model, mak4_get(a, "id"), 1) &&
	                   eq_str(fm->last_kind, "application") &&
	                   eq_str(MSG(id, fm->last_url, "absoluteString"),
	                          "file:///Apps/A.app"),
	           "Running app clicks use application open/reopen delivery");
	check_that(!MSG(BOOL, fm->last_cfg, "createsNewApplicationInstance") &&
	                   !MSG(BOOL, fm->last_cfg,
	                        "allowsRunningApplicationSubstitution"),
	           "Activation reuses the selected installation and cannot "
	           "substitute another version");

	fm->fake_dock_running = 0;
	fm->fake_win_state = MAK4_APP_WINDOWS_OFFSCREEN;
	__atomic_store_n(&fm->presented_pid, 0, __ATOMIC_RELEASE);
	check_that(open_item(model, mak4_get(a, "id"), 1),
	           "Off-screen open succeeded");
	for (i = 0; i < 50 && !loaded_presented_pid(model); ++i)
		usleep(10000);
	check_that(
		loaded_presented_pid(model) == 101,
		"Dock-absent activation presents a window when the app only "
		"has off-screen windows");

	fm->fake_dock_running = 1;
	__atomic_store_n(&fm->presented_pid, 0, __ATOMIC_RELEASE);
	check_that(open_item(model, mak4_get(a, "id"), 1),
	           "Dock-running open succeeded");
	usleep(50000);
	check_that(loaded_presented_pid(model) == 0,
	           "Native Dock running skips the off-screen window fallback");

	fm->fake_dock_running = 0;
	fm->fake_win_state = MAK4_APP_WINDOWS_ONSCREEN;
	__atomic_store_n(&fm->presented_pid, 0, __ATOMIC_RELEASE);
	check_that(open_item(model, mak4_get(a, "id"), 1),
	           "On-screen open succeeded");
	usleep(50000);
	check_that(loaded_presented_pid(model) == 0,
	           "On-screen windows skip the off-screen window fallback");

	fm->fake_win_state = MAK4_APP_WINDOWS_NONE;
	proc_env = MSG(id, MSG(id, CLS("NSProcessInfo"), "processInfo"),
	               "environment");
	check_that(
		eq_str(mak4_get(MSG(id, fm->last_cfg, "environment"),
		                "ELECTRON_RUN_AS_NODE"),
		       ""),
		"Application launches override an inherited Electron worker "
		"mode");
	check_that(
		eq(mak4_get(MSG(id, fm->last_cfg, "environment"), "PATH"),
		   mak4_get(proc_env, "PATH")),
		"Application launches preserve the user's executable search "
		"path");
	check_that(open_item(model, STR("https://example.org/"), 1) &&
	                   eq_str(fm->last_kind, "url") &&
	                   MSG(BOOL, fm->last_cfg,
	                       "allowsRunningApplicationSubstitution"),
	           "Non-application targets retain the native URL-opening "
	           "policy");

	check_that(do_action(model, MAK4DockActionReveal, mak4_get(a, "id")) &&
	                   eq_str(fm->last_kind, "reveal") &&
	                   eq(MSG(id, fm->last_url, "absoluteString"),
	                      mak4_get(a, "url")) &&
	                   !fm->last_cfg,
	           "Reveal selects the exact application installation without "
	           "launching it");
	check_that(do_action(model, MAK4DockActionReveal,
	                     STR("file:///tmp/folder")) &&
	                   eq_str(MSG(id, fm->last_url, "absoluteString"),
	                          "file:///tmp/folder"),
	           "Folder reveal selects the folder itself");

	previous = fm->last_url;
	check_that(!do_action(model, MAK4DockActionReveal,
	                      STR("https://example.org/")) &&
	                   fm->last_url == previous,
	           "Non-file reveal fails without invoking Finder or a URL "
	           "handler");
	check_that(!do_action(model, MAK4DockActionReveal,
	                      STR("missing:identity")) &&
	                   fm->last_url == previous,
	           "Removed targets cannot be revealed");
	check_that(!do_action(model, (MAK4DockAction)999, mak4_get(a, "id")) &&
	                   fm->last_url == previous,
	           "Unknown actions cannot accidentally open an application");

	MSG(void, model, "start");
	MSG(void, model, "start");
	mak4_assign(&fm->fixture, stopped);
	for (i = 0; i < 5; ++i)
		MSG2(void, ws_nc, "postNotificationName:object:", id,
		     NSWorkspaceDidTerminateApplicationNotification, id, nil);
	pump();
	check_that(MSG(unsigned long, model, "revision") == revision + 1 &&
	                   changes == 2,
	           "Workspace event bursts publish one updated snapshot");

	mak4_assign(&fm->fixture, items);
	MSG2(void, ws_nc, "postNotificationName:object:", id,
	     NSWorkspaceDidLaunchApplicationNotification, id, nil);
	MSG(void, model, "stop");
	MSG(void, model, "stop");
	pump();
	check_that(MSG(unsigned long, model, "revision") == revision + 1 &&
	                   changes == 2,
	           "Queued notifications cannot publish after stop");
	MSG(void, model, "start");
	check_that(MSG(unsigned long, model, "revision") == revision + 2 &&
	                   changes == 3,
	           "Restart reads the current state once");
	MSG(void, model, "stop");

	temporary =
		MSG1(id,
		     MSG(id, NSTemporaryDirectory(),
		         "stringByResolvingSymlinksInPath"),
		     "stringByAppendingPathComponent:", id,
		     MSG(id, MSG(id, CLS("NSUUID"), "UUID"), "UUIDString"));
	original =
		MSG2(id, CLS("NSURL"), "fileURLWithPath:isDirectory:", id,
		     MSG1(id, temporary, "stringByAppendingPathComponent:", id,
		          STR("Original.app")),
		     BOOL, NO);
	moved = MSG2(id, CLS("NSURL"), "fileURLWithPath:isDirectory:", id,
	             MSG1(id, temporary, "stringByAppendingPathComponent:", id,
	                  STR("Moved.app")),
	             BOOL, NO);
	again = MSG2(id, CLS("NSURL"), "fileURLWithPath:isDirectory:", id,
	             MSG1(id, temporary, "stringByAppendingPathComponent:", id,
	                  STR("Again.app")),
	             BOOL, NO);
	made = MSG4(BOOL, files,
	            "createDirectoryAtURL:withIntermediateDirectories:"
	            "attributes:error:",
	            id, original, BOOL, YES, id, nil, id *, &file_error);
	bookmark = CFURLCreateBookmarkData(NULL, (CFURLRef)original, 0, NULL,
	                                   NULL, NULL);
	check_that(made && bookmark && CFDataGetLength(bookmark) > 0 &&
	                   !file_error,
	           "Real filesystem bookmark fixture is available");
	if (bookmark) {
		id book_row, book_prefs, book_items, book_item, book_model;
		id identity, bad_data;
		struct fix_data *bm;
		unsigned long reads, version;
		int renamed, moved_again;

		book_row = dict_of(
			2, STR("tile-type"), STR("file-tile"),
			STR("tile-data"),
			dict_of(4, STR("file-data"),
			        dict_of(1, STR("_CFURLString"),
			                MSG(id, original, "absoluteString")),
			        STR("book"), (id)bookmark,
			        STR("bundle-identifier"), STR("test.moved"),
			        STR("file-label"), STR("Moved app")));
		book_prefs = dict_of(1, STR("persistent-apps"),
		                     arr_of(1, book_row));
		renamed = MSG3(BOOL, files, "moveItemAtURL:toURL:error:", id,
		               original, id, moved, id *, &file_error);
		book_items = mak4_dock_merge(
			book_prefs,
			arr_of(1,
			       app_entry(MSG(const char *,
			                     MSG(id, moved, "absoluteString"),
			                     "UTF8String"),
			                 "test.moved", 123)));
		book_item = find_by_url(book_items,
		                        MSG(id, moved, "absoluteString"));
		check_that(renamed && book_item &&
		                   eq(mak4_get(book_item, "pids"),
		                      arr_of(1, num_i(123))) &&
		                   !find_by_url(book_items,
		                                MSG(id, original,
		                                    "absoluteString")),
		           "Bookmark follows a moved app and merges its "
		           "running process");
		book_model = fix_create();
		bm = fix_state(book_model);
		mak4_assign(&bm->source_prefs, book_prefs);
		MSG(void, book_model, "start");
		identity =
			mak4_get(find_by_url(MSG(id, book_model, "items"),
			                     MSG(id, moved, "absoluteString")),
			         "id");
		check_that(identity != nil,
		           "Persistent model resolves a bookmark before "
		           "publishing its first snapshot");
		moved_again =
			MSG3(BOOL, files, "moveItemAtURL:toURL:error:", id,
			     moved, id, again, id *, &file_error);
		reads = bm->pref_reads;
		version = MSG(unsigned long, book_model, "revision");
		MSG2(void, ws_nc, "postNotificationName:object:", id,
		     NSWorkspaceDidActivateApplicationNotification, id, nil);
		pump();
		check_that(moved_again && bm->pref_reads == reads &&
		                   MSG(unsigned long, book_model,
		                       "revision") == version,
		           "Focus events reuse prepared preferences without "
		           "resolving bookmarks again");
		check_that(open_item(book_model, identity, 1) &&
		                   eq(bm->last_url, again),
		           "Explicit opening re-resolves a moved target "
		           "without waiting for preference changes");
		check_that(do_action(book_model, MAK4DockActionReveal,
		                     identity) &&
		                   eq_str(bm->last_kind, "reveal") &&
		                   eq(bm->last_url, again),
		           "Explicit Finder reveal also follows the current "
		           "bookmark target");
		MSG2(void, ws_nc, "postNotificationName:object:", id,
		     NSWorkspaceDidLaunchApplicationNotification, id, nil);
		pump();
		check_that(find_by_url(MSG(id, book_model, "items"),
		                       MSG(id, again, "absoluteString")) !=
		                           nil &&
		                   bm->pref_reads == reads,
		           "Launch events refresh bookmark locations without "
		           "rereading preferences");
		MSG(void, book_model, "stop");
		bad_data = MSG(id, mak4_get(book_row, "tile-data"),
		               "mutableCopy");
		mak4_put(bad_data, "book",
		         MSG2(id, CLS("NSData"),
		              "dataWithBytes:length:", const void *,
		              "invalid bookmark", unsigned long, 16UL));
		check_that(
			find_by_url(
				mak4_dock_merge(
					dict_of(1, STR("persistent-apps"),
					        arr_of(1, dict_of(2,
					                          STR("tile-"
					                              "type"),
					                          STR("file-"
					                              "tile"),
					                          STR("tile-"
					                              "data"),
					                          bad_data))),
					MSG(id, CLS("NSArray"), "array")),
				MSG(id, original, "absoluteString")) != nil,
			"Invalid bookmark data falls back to the serialized "
			"URL");
		CFRelease(bad_data);
		CFRelease(bookmark);
	}

	recent_dir = MSG1(id, temporary, "stringByAppendingPathComponent:", id,
	                  STR("recent"));
	doc4 = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id,
	            MSG1(id, recent_dir, "stringByAppendingPathComponent:", id,
	                 STR("doc4.txt")));
	doc3 = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id,
	            MSG1(id, recent_dir, "stringByAppendingPathComponent:", id,
	                 STR("doc3.txt")));
	sfl4 = MSG1(id, recent_dir, "stringByAppendingPathComponent:", id,
	            STR("test.bundle.sfl4"));
	sfl3 = MSG1(id, recent_dir, "stringByAppendingPathComponent:", id,
	            STR("test.bundle.sfl3"));
	check_that(mak4_app_menu_client_port_slot() != NULL,
	           "HIServices Dock client port slot resolves on this macOS "
	           "build");
	MSG4(BOOL, files,
	     "createDirectoryAtPath:withIntermediateDirectories:attributes:"
	     "error:",
	     id, recent_dir, BOOL, YES, id, nil, id *, NULL);
	write_sfl(sfl4, doc4, "four");
	write_sfl(sfl3, doc3, "three");
	found = mak4_dock_recent_documents_at(recent_dir, STR("Test.Bundle"),
	                                      10);
	check_that(mak4_count(found) == 1 &&
	                   eq(MSG(id, mak4_at(found, 0),
	                          "URLByStandardizingPath"),
	                      MSG(id, doc4, "URLByStandardizingPath")),
	           "Recent documents prefer .sfl4 over .sfl3 when both exist");
	MSG2(BOOL, files, "removeItemAtPath:error:", id, sfl4, id *, NULL);
	found = mak4_dock_recent_documents_at(recent_dir, STR("Test.Bundle"),
	                                      10);
	check_that(mak4_count(found) == 1 &&
	                   eq(MSG(id, mak4_at(found, 0),
	                          "URLByStandardizingPath"),
	                      MSG(id, doc3, "URLByStandardizingPath")),
	           "Recent documents fall back to .sfl3 when .sfl4 is absent");
	MSG2(BOOL, files, "removeItemAtPath:error:", id, recent_dir, id *,
	     NULL);
	MSG2(BOOL, files, "removeItemAtPath:error:", id, temporary, id *,
	     NULL);
	objc_autoreleasePoolPop(pool);
	return check_finish("Task model");
}
