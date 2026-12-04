#include <ApplicationServices/ApplicationServices.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/types.h>
#include <unistd.h>

#include "../objc.h"
#include "app-windows.h"
#include "dock-options.h"
#include "dock-spaces.h"

extern id NSHomeDirectory(void);
extern id NSWorkspaceDidActivateApplicationNotification;
extern id NSWorkspaceApplicationKey;

struct plugin_ctx {
	CFMutableDictionaryRef plugins;
	id bundle;
	id app;
	id name;
	id items;
};

struct show_win_ctx {
	id center;
	id token;
	pid_t pid;
	int fired;
};

struct relaunch_ctx {
	id finder;
	id url;
};

static id
resolve_bookmark(id b)
{
	CFURLRef url;

	if (!mak4_kind(b, "NSData"))
		return nil;
	url = CFURLCreateByResolvingBookmarkData(
		NULL, (CFDataRef)b,
		kCFURLBookmarkResolutionWithoutUIMask |
			kCFURLBookmarkResolutionWithoutMountingMask,
		NULL, NULL, NULL, NULL);
	return url ? MSG(id, (id)url, "autorelease") : nil;
}

static id
read_pref(CFStringRef app, CFStringRef key)
{
	CFPropertyListRef val;

	CFPreferencesAppSynchronize(app);
	val = CFPreferencesCopyAppValue(key, app);
	return val ? MSG(id, (id)val, "autorelease") : nil;
}

static void
write_pref(CFStringRef app, CFStringRef key, id val, int notify)
{
	id center;

	CFPreferencesSetAppValue(key, (CFPropertyListRef)val, app);
	CFPreferencesAppSynchronize(app);
	if (notify) {
		center = MSG(id, CLS("NSDistributedNotificationCenter"),
		             "defaultCenter");
		MSG4(void, center,
		     "postNotificationName:object:userInfo:"
		     "deliverImmediately:",
		     id, STR("com.apple.dock.prefchanged"), id, nil, id, nil,
		     BOOL, YES);
	}
}

static void
open_app(id u)
{
	id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	id cfg = MSG(id, CLS("NSWorkspaceOpenConfiguration"), "configuration");

	MSG3(void, ws,
	     "openApplicationAtURL:configuration:completionHandler:", id, u,
	     id, cfg, id, nil);
}

id
mak4_dock_recent_documents_at(id dir, id bundle, unsigned long limit)
{
	static const char *const classes[] = { "NSDictionary", "NSArray",
	                                       "NSString",     "NSData",
	                                       "NSNumber",     "NSUUID" };
	CFStringRef path;
	id low, data, cls, root, items, urls, fm, it, vis, url;
	unsigned long i, n;

	if (!mak4_length(dir) || !mak4_length(bundle))
		return MSG(id, CLS("NSArray"), "array");
	low = MSG(id, bundle, "lowercaseString");
	path = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@/%@.sfl4"),
	                                (CFStringRef)dir, (CFStringRef)low);
	data = path ? MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id,
	                   (id)path) :
	              nil;
	if (path)
		CFRelease(path);
	if (!data) {
		path = CFStringCreateWithFormat(
			NULL, NULL, CFSTR("%@/%@.sfl3"), (CFStringRef)dir,
			(CFStringRef)low);
		data = path ? MSG1(id, CLS("NSData"),
		                   "dataWithContentsOfFile:", id, (id)path) :
		              nil;
		if (path)
			CFRelease(path);
	}
	if (!data)
		return MSG(id, CLS("NSArray"), "array");
	cls = MSG(id, CLS("NSMutableSet"), "new");
	for (i = 0; i < sizeof(classes) / sizeof(classes[0]); i++) {
		id c = CLS(classes[i]);
		if (c)
			MSG1(void, cls, "addObject:", id, c);
	}
	root = MSG3(id, CLS("NSKeyedUnarchiver"),
	            "unarchivedObjectOfClasses:fromData:error:", id, cls, id,
	            data, id *, NULL);
	CFRelease(cls);
	if (!mak4_kind(root, "NSDictionary") ||
	    !mak4_kind((items = mak4_get(root, "items")), "NSArray"))
		return MSG(id, CLS("NSArray"), "array");
	urls = MSG(id, CLS("NSMutableArray"), "new");
	fm = MSG(id, CLS("NSFileManager"), "defaultManager");
	n = mak4_count(items);
	for (i = 0; i < n; i++) {
		if (mak4_count(urls) >= limit)
			break;
		it = mak4_at(items, i);
		if (!mak4_kind(it, "NSDictionary"))
			continue;
		vis = mak4_get(it, "visibility");
		if (vis && MSG(int, vis, "intValue"))
			continue;
		url = resolve_bookmark(mak4_get(it, "Bookmark"));
		if (url && MSG(BOOL, url, "isFileURL") &&
		    MSG1(BOOL, fm, "fileExistsAtPath:", id,
		         MSG(id, url, "path")))
			MSG1(void, urls, "addObject:", id, url);
	}
	return MSG(id, urls, "autorelease");
}

id
mak4_dock_recent_documents(id bundle, unsigned long limit)
{
	CFStringRef dir;
	id res;

	dir = CFStringCreateWithFormat(
		NULL, NULL,
		CFSTR("%@/Library/Application Support/"
		      "com.apple.sharedfilelist/"
		      "com.apple.LSSharedFileList.ApplicationRecentDocuments"),
		(CFStringRef)NSHomeDirectory());
	if (!dir)
		return MSG(id, CLS("NSArray"), "array");
	res = mak4_dock_recent_documents_at((id)dir, bundle, limit);
	CFRelease(dir);
	return res;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

static LSSharedFileListItemRef
login_item(LSSharedFileListRef list, id app, CFArrayRef *keep)
{
	UInt32 seed = 0;
	CFArrayRef items = LSSharedFileListCopySnapshot(list, &seed);
	CFIndex i, n;
	id want = MSG(id, app, "URLByStandardizingPath");
	CFURLRef url;
	LSSharedFileListItemRef item;
	int same;

	*keep = items;
	if (!items)
		return NULL;
	n = CFArrayGetCount(items);
	for (i = 0; i < n; i++) {
		item = (LSSharedFileListItemRef)CFArrayGetValueAtIndex(items,
		                                                       i);
		url = LSSharedFileListItemCopyResolvedURL(
			item,
			kLSSharedFileListNoUserInteraction |
				kLSSharedFileListDoNotMountVolumes,
			NULL);
		same = url &&
		       MSG1(BOOL, MSG(id, (id)url, "URLByStandardizingPath"),
		            "isEqual:", id, want);
		if (url)
			CFRelease(url);
		if (same)
			return item;
	}
	return NULL;
}

int
mak4_dock_opens_at_login(id app)
{
	LSSharedFileListRef list;
	CFArrayRef keep = NULL;
	int found;

	list = app ? LSSharedFileListCreate(
			     NULL, kLSSharedFileListSessionLoginItems, NULL) :
	             NULL;
	if (!list)
		return 0;
	found = login_item(list, app, &keep) != NULL;
	if (keep)
		CFRelease(keep);
	CFRelease(list);
	return found;
}

void
mak4_dock_set_opens_at_login(id app, int on)
{
	LSSharedFileListRef list;
	CFArrayRef keep = NULL;
	LSSharedFileListItemRef ex, add;

	list = app ? LSSharedFileListCreate(
			     NULL, kLSSharedFileListSessionLoginItems, NULL) :
	             NULL;
	if (!list)
		return;
	ex = login_item(list, app, &keep);
	if (on && !ex &&
	    (add = LSSharedFileListInsertItemURL(
		     list, kLSSharedFileListItemLast, NULL, NULL,
		     (CFURLRef)app, NULL, NULL)))
		CFRelease(add);
	else if (!on && ex)
		LSSharedFileListItemRemove(list, ex);
	if (keep)
		CFRelease(keep);
	CFRelease(list);
}

#pragma clang diagnostic pop

id
mak4_dock_current_space(void)
{
	CFArrayRef ds = mak4_dock_copy_display_spaces();
	id main_scr, desc, num, d, ident, cur, u, res = nil;
	CFUUIDRef uuid;
	CFStringRef want = NULL;
	unsigned long i, n;

	if (!ds)
		return nil;
	main_scr = MSG(id, CLS("NSScreen"), "mainScreen");
	if (main_scr) {
		desc = MSG(id, main_scr, "deviceDescription");
		num = mak4_get(desc, "NSScreenNumber");
		uuid = CGDisplayCreateUUIDFromDisplayID(
			num ? MSG(unsigned int, num, "unsignedIntValue") : 0);
		if (uuid) {
			want = CFUUIDCreateString(NULL, uuid);
			CFRelease(uuid);
		}
	}
	n = mak4_count((id)ds);
	for (i = 0; i < n; i++) {
		d = mak4_at((id)ds, i);
		if (!mak4_kind(d, "NSDictionary"))
			continue;
		if (want && n > 1) {
			ident = mak4_get(d, "Display Identifier");
			if (!ident ||
			    (!MSG1(BOOL, ident, "isEqual:", id, (id)want) &&
			     !MSG1(BOOL, ident, "isEqual:", id,
			           (id)CFSTR("Main"))))
				continue;
		}
		cur = mak4_get(d, "Current Space");
		u = mak4_kind(cur, "NSDictionary") ? mak4_get(cur, "uuid") :
		                                     nil;
		if (mak4_kind(u, "NSString")) {
			CFRetain(u);
			res = MSG(id, u, "autorelease");
			break;
		}
	}
	if (want)
		CFRelease(want);
	CFRelease(ds);
	return res;
}

id
mak4_dock_space_binding(id bundle)
{
	id b, v;

	if (!mak4_length(bundle))
		return nil;
	b = read_pref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"));
	v = mak4_kind(b, "NSDictionary") ?
	            MSG1(id, b, "objectForKey:", id,
	                 MSG(id, bundle, "lowercaseString")) :
	            nil;
	return mak4_kind(v, "NSString") ? v : nil;
}

void
mak4_dock_set_space_binding_for_pids(id bundle, id value, id pids)
{
	id old, b, key;
	pid_t pbuf[64];
	unsigned long i, count;
	size_t n = 0;
	pid_t pid;

	if (!mak4_length(bundle))
		return;
	key = MSG(id, bundle, "lowercaseString");
	old = read_pref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"));
	b = mak4_kind(old, "NSDictionary") ?
	            MSG(id, old, "mutableCopy") :
	            MSG(id, CLS("NSMutableDictionary"), "new");
	if (mak4_length(value))
		MSG2(void, b, "setObject:forKey:", id, value, id, key);
	else
		MSG1(void, b, "removeObjectForKey:", id, key);
	write_pref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"), b, 0);
	count = mak4_count(pids);
	for (i = 0; i < count; i++) {
		pid = MSG(int, mak4_at(pids, i), "intValue");
		if (pid > 0 && n < 64)
			pbuf[n++] = pid;
	}
	mak4_dock_spaces_push_live(
		(CFDictionaryRef)b,
		mak4_length(value) ? (CFStringRef)value : NULL, pbuf, n);
	CFRelease(b);
}

void
mak4_dock_set_space_binding(id bundle, id value)
{
	id pids, low, apps, a, bid;
	unsigned long i, n;
	pid_t pid;

	if (!mak4_length(bundle))
		return;
	low = MSG(id, bundle, "lowercaseString");
	pids = MSG(id, CLS("NSMutableArray"), "new");
	apps = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	           "runningApplications");
	n = mak4_count(apps);
	for (i = 0; i < n; i++) {
		a = mak4_at(apps, i);
		pid = MSG(pid_t, a, "processIdentifier");
		bid = MSG(id, a, "bundleIdentifier");
		if (!MSG(BOOL, a, "isTerminated") && pid > 0 && bid &&
		    MSG1(BOOL, MSG(id, bid, "lowercaseString"), "isEqual:", id,
		         low))
			MSG1(void, pids, "addObject:", id,
			     MSG1(id, CLS("NSNumber"), "numberWithInt:", int,
			          pid));
	}
	mak4_dock_set_space_binding_for_pids(bundle, value, pids);
	CFRelease(pids);
}

static id
norm_url_key(id u)
{
	id std, path, fu;

	if (!u)
		return nil;
	if (MSG(BOOL, u, "isFileURL")) {
		std = MSG(id, u, "URLByStandardizingPath");
		path = std ? MSG(id, std, "path") : nil;
		if (!path)
			return nil;
		fu = MSG2(id, CLS("NSURL"), "fileURLWithPath:isDirectory:", id,
		          path, BOOL, NO);
		return fu ? MSG(id, fu, "absoluteString") : nil;
	}
	return MSG(id, u, "absoluteString");
}

static int
same_tile(id row, id target, id bundle)
{
	static const CFStringRef keys[2] = { CFSTR("file-data"),
	                                     CFSTR("url") };
	id d, bid, want, res, sub, str, rk;
	int i;

	if (!mak4_kind(row, "NSDictionary") ||
	    !mak4_kind((d = mak4_get(row, "tile-data")), "NSDictionary"))
		return 0;
	bid = mak4_get(d, "bundle-identifier");
	if (mak4_length(bundle) && bid &&
	    MSG1(BOOL, bid, "isEqual:", id, bundle))
		return 1;
	if (!(want = norm_url_key(target)))
		return 0;
	res = resolve_bookmark(mak4_get(d, "book"));
	for (i = 0; i < 2 && !res; i++) {
		sub = mak4_get_key(d, keys[i]);
		if (mak4_kind(sub, "NSDictionary") &&
		    mak4_kind((str = mak4_get(sub, "_CFURLString")),
		              "NSString"))
			res = MSG1(id, CLS("NSURL"), "URLWithString:", id,
			           str);
	}
	rk = norm_url_key(res);
	return rk && MSG1(BOOL, rk, "isEqual:", id, want);
}

static long
find_tile(id rows, id target, id bundle)
{
	unsigned long i, n = mak4_count(rows);

	for (i = 0; i < n; i++) {
		if (same_tile(mak4_at(rows, i), target, bundle))
			return (long)i;
	}
	return -1;
}

void
mak4_dock_set_kept(id app, id bundle, id label, int keep)
{
	id old, rows, d, fd, entry, lbl;
	CFDataRef book;
	long found;

	if (!app)
		return;
	old = read_pref(CFSTR("com.apple.dock"), CFSTR("persistent-apps"));
	rows = mak4_kind(old, "NSArray") ?
	               MSG(id, old, "mutableCopy") :
	               MSG(id, CLS("NSMutableArray"), "new");
	found = find_tile(rows, app, bundle);
	if (keep && found < 0) {
		fd = MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_put(fd, "_CFURLString", MSG(id, app, "absoluteString"));
		mak4_put(fd, "_CFURLStringType", mak4_integer(15));
		d = MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_put(d, "file-data", fd);
		CFRelease(fd);
		lbl = label ? label :
		              MSG(id,
		                  MSG(id, app, "URLByDeletingPathExtension"),
		                  "lastPathComponent");
		mak4_put(d, "file-label", lbl ? lbl : STR(""));
		mak4_put(d, "file-type", mak4_integer(41));
		book = CFURLCreateBookmarkData(NULL, (CFURLRef)app, 0, NULL,
		                               NULL, NULL);
		if (mak4_length(bundle))
			mak4_put(d, "bundle-identifier", bundle);
		if (book) {
			mak4_put(d, "book", (id)book);
			CFRelease(book);
		}
		entry = MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_put(entry, "GUID",
		         MSG1(id, CLS("NSNumber"), "numberWithUnsignedInt:",
		              unsigned int, arc4random()));
		mak4_put(entry, "tile-data", d);
		mak4_put(entry, "tile-type", STR("file-tile"));
		CFRelease(d);
		MSG1(void, rows, "addObject:", id, entry);
		CFRelease(entry);
	} else if (!keep && found >= 0) {
		MSG1(void, rows, "removeObjectAtIndex:", unsigned long,
		     (unsigned long)found);
	} else {
		CFRelease(rows);
		return;
	}
	write_pref(CFSTR("com.apple.dock"), CFSTR("persistent-apps"), rows, 1);
	CFRelease(rows);
}

id
mak4_dock_update_other_rows(id rows, id target, id key, id value, int remove)
{
	id next, rc, td, dc, res;
	long found;

	if (!target || !mak4_kind(rows, "NSArray"))
		return nil;
	next = MSG(id, rows, "mutableCopy");
	if ((found = find_tile(next, target, nil)) < 0) {
		CFRelease(next);
		return nil;
	}
	if (remove) {
		MSG1(void, next, "removeObjectAtIndex:", unsigned long,
		     (unsigned long)found);
		res = MSG(id, next, "copy");
		CFRelease(next);
		return MSG(id, res, "autorelease");
	}
	if (!mak4_length(key) || !value) {
		CFRelease(next);
		return nil;
	}
	rc = MSG(id, mak4_at(next, (unsigned long)found), "mutableCopy");
	td = mak4_get(rc, "tile-data");
	dc = mak4_kind(td, "NSDictionary") ?
	             MSG(id, td, "mutableCopy") :
	             MSG(id, CLS("NSMutableDictionary"), "new");
	MSG2(void, dc, "setObject:forKey:", id, value, id, key);
	mak4_put(rc, "tile-data", dc);
	CFRelease(dc);
	MSG2(void, next, "replaceObjectAtIndex:withObject:", unsigned long,
	     (unsigned long)found, id, rc);
	CFRelease(rc);
	res = MSG(id, next, "copy");
	CFRelease(next);
	return MSG(id, res, "autorelease");
}

static void
mutate_other(id target, id key, id val, int rem)
{
	id u;

	if (!target || (!rem && (!mak4_length(key) || !val)))
		return;
	u = mak4_dock_update_other_rows(
		read_pref(CFSTR("com.apple.dock"), CFSTR("persistent-others")),
		target, key, val, rem);
	if (u)
		write_pref(CFSTR("com.apple.dock"), CFSTR("persistent-others"),
		           u, 1);
}

void
mak4_dock_set_other_option(id target, id key, id value)
{
	mutate_other(target, key, value, 0);
}

void
mak4_dock_remove_other(id target)
{
	mutate_other(target, nil, nil, 1);
}

static void
plugin_work(void *arg)
{
	struct plugin_ctx *c = arg;
	id path = MSG(id, c->app, "path");
	id plugin, base, u, cb, menu, arr, it, copy;
	Class type;
	Protocol *proto;
	unsigned long i, n;
	int conforms;

	if (!path)
		return;
	plugin = (id)CFDictionaryGetValue(c->plugins, (const void *)path);
	if (!plugin) {
		base = MSG(id, c->bundle, "builtInPlugInsURL");
		u = base ? MSG1(id, base, "URLByAppendingPathComponent:", id,
		                c->name) :
		           nil;
		cb = u ? MSG1(id, CLS("NSBundle"), "bundleWithURL:", id, u) :
		         nil;
		type = cb && MSG(BOOL, cb, "load") ?
		               MSG(Class, cb, "principalClass") :
		               Nil;
		if (!type)
			return;
		proto = objc_getProtocol("NSDockTilePlugIn");
		conforms = proto ? class_conformsToProtocol(type, proto) :
		                   class_getInstanceMethod(
					   type,
					   sel_registerName("setDockTile:")) !=
		                           NULL;
		if (!conforms)
			return;
		plugin = MSG(id, (id)type, "new");
		MSG1(void, plugin, "setDockTile:", id,
		     MSG(id,
		         MSG(id, CLS("NSApplication"), "sharedApplication"),
		         "dockTile"));
		CFDictionarySetValue(c->plugins, (const void *)path,
		                     (const void *)plugin);
		CFRelease(plugin);
	}
	menu = nil;
	if (MSG1(BOOL, plugin, "respondsToSelector:", SEL,
	         sel_registerName("dockMenu")))
		menu = MSG(id, plugin, "dockMenu");
	arr = menu ? MSG(id, menu, "itemArray") : nil;
	n = mak4_count(arr);
	for (i = 0; i < n; i++) {
		it = mak4_at(arr, i);
		copy = MSG(id, it, "copy");
		MSG1(void, c->items, "addObject:", id, copy);
		CFRelease(copy);
	}
}

id
mak4_dock_plugin_items(id app)
{
	static CFMutableDictionaryRef plugins;
	struct plugin_ctx ctx;
	id bundle, info, name;

	bundle = app ? MSG1(id, CLS("NSBundle"), "bundleWithURL:", id, app) :
	               nil;
	info = bundle ? MSG(id, bundle, "infoDictionary") : nil;
	name = info ? mak4_get(info, "NSDockTilePlugIn") : nil;
	if (!mak4_kind(name, "NSString") || !mak4_length(name))
		return MSG(id, CLS("NSArray"), "array");
	if (!plugins)
		plugins = CFDictionaryCreateMutable(
			NULL, 0, &kCFTypeDictionaryKeyCallBacks,
			&kCFTypeDictionaryValueCallBacks);
	ctx.plugins = plugins;
	ctx.bundle = bundle;
	ctx.app = app;
	ctx.name = name;
	ctx.items = MSG(id, CLS("NSMutableArray"), "new");
	if (mak4_try(plugin_work, &ctx)) {
		CFRelease(ctx.items);
		return MSG(id, CLS("NSArray"), "array");
	}
	return MSG(id, ctx.items, "autorelease");
}

static void
show_win_done(struct show_win_ctx *c, int trigger)
{
	if (c->fired)
		return;
	c->fired = 1;
	if (c->token) {
		MSG1(void, c->center, "removeObserver:", id, c->token);
		CFRelease(c->token);
		c->token = nil;
	}
	if (trigger && !mak4_app_trigger_expose_hotkey())
		mak4_app_focus_window(c->pid, 0);
}

static void
show_win_timeout(void *arg)
{
	struct show_win_ctx *c = arg;

	show_win_done(c, 0);
	CFRelease(c->center);
	free(c);
}

void
mak4_dock_show_all_windows(id app)
{
	struct show_win_ctx *c;
	id ws, center, mainq, token;
	pid_t pid;

	if (!app || MSG(BOOL, app, "isTerminated"))
		return;
	pid = MSG(pid_t, app, "processIdentifier");
	if (MSG(BOOL, app, "isActive")) {
		if (!mak4_app_trigger_expose_hotkey())
			mak4_app_focus_window(pid, 0);
		return;
	}
	ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	center = MSG(id, ws, "notificationCenter");
	if (!(c = calloc(1, sizeof(*c))))
		return;
	c->center = center;
	CFRetain(c->center);
	c->pid = pid;
	mainq = MSG(id, CLS("NSOperationQueue"), "mainQueue");
	token = MSG4(
		id, center, "addObserverForName:object:queue:usingBlock:", id,
		NSWorkspaceDidActivateApplicationNotification, id, nil, id,
		mainq, void (^)(id), ^(id note) {
		  id info = MSG(id, note, "userInfo");
		  id act = info ? MSG1(id, info, "objectForKey:", id,
		                       NSWorkspaceApplicationKey) :
		                  nil;
		  if (act && MSG(pid_t, act, "processIdentifier") == c->pid)
			  show_win_done(c, 1);
		});
	if (token) {
		CFRetain(token);
		c->token = token;
	}
	dispatch_after_f(dispatch_time(DISPATCH_TIME_NOW,
	                               (int64_t)(1500 * NSEC_PER_MSEC)),
	                 dispatch_get_main_queue(), c, show_win_timeout);
	if (MSG(BOOL, app, "isHidden"))
		MSG(BOOL, app, "unhide");
	MSG1(BOOL, app, "activateWithOptions:", unsigned long, 2UL);
}

void
mak4_dock_hide_others(id keep_pids)
{
	id keep, apps, a;
	unsigned long i, n;

	keep = keep_pids ?
	               MSG1(id, CLS("NSSet"), "setWithArray:", id, keep_pids) :
	               MSG(id, CLS("NSSet"), "set");
	apps = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	           "runningApplications");
	n = mak4_count(apps);
	for (i = 0; i < n; i++) {
		a = mak4_at(apps, i);
		if (MSG(long, a, "activationPolicy") == 0 &&
		    !MSG(BOOL, a, "isTerminated") &&
		    !MSG(BOOL, a, "isHidden") &&
		    !MSG1(BOOL, keep, "containsObject:", id,
		          MSG1(id, CLS("NSNumber"), "numberWithInt:", int,
		               MSG(pid_t, a, "processIdentifier"))))
			MSG(BOOL, a, "hide");
	}
}

static void
relaunch_fg(void *arg)
{
	struct relaunch_ctx *c = arg;

	open_app(c->url);
	CFRelease(c->url);
	if (c->finder)
		CFRelease(c->finder);
	free(c);
}

static void
relaunch_bg(void *arg)
{
	struct relaunch_ctx *c = arg;
	int i;

	for (i = 0; i < 20 && !MSG(BOOL, c->finder, "isTerminated"); i++) {
		if (i == 10)
			MSG(BOOL, c->finder, "forceTerminate");
		usleep(50000);
	}
	dispatch_async_f(dispatch_get_main_queue(), c, relaunch_fg);
}

void
mak4_dock_relaunch_finder(id finder)
{
	struct relaunch_ctx *c;
	id u;

	u = finder ? MSG(id, finder, "bundleURL") : nil;
	if (!u)
		u = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id,
		         STR("/System/Library/CoreServices/Finder.app"));
	if (!finder || MSG(BOOL, finder, "isTerminated")) {
		open_app(u);
		return;
	}
	if (mak4_app_is_unresponsive(MSG(pid_t, finder, "processIdentifier")))
		MSG(BOOL, finder, "forceTerminate");
	else
		MSG(BOOL, finder, "terminate");
	if (!(c = malloc(sizeof(*c))))
		return;
	c->finder = finder;
	c->url = u;
	CFRetain(c->finder);
	CFRetain(c->url);
	dispatch_async_f(
		dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), c,
		relaunch_bg);
}
