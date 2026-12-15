#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <limits.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "../lru.h"
#include "../objc.h"
#include "dock-recent.h"

extern id NSHomeDirectory(void);

#define RECENT_CACHE_CAP 32

/* A parsed recent-documents list, valid while its file is unchanged. */
struct recent_entry {
	id bundle;
	int version;
	ino_t ino;
	off_t size;
	struct timespec mtime;
	id urls, names;
};

static struct recent_entry recent_cache[RECENT_CACHE_CAP];
static size_t recent_cache_count;

id
mkd_dock_resolve_bookmark(id data)
{
	if (!mkd_kind(data, "NSData"))
		return 0;
	return mkd_ar((id)CFURLCreateByResolvingBookmarkData(
		0, (CFDataRef)data, 0x300UL, 0, 0, 0, 0));
}

static void
recent_cache_drop(size_t i)
{
	mkd_rel(recent_cache[i].bundle);
	mkd_rel(recent_cache[i].urls);
	mkd_rel(recent_cache[i].names);
	mkd_lru_shift(&recent_cache[i], sizeof(*recent_cache),
	              recent_cache_count - i);
	recent_cache_count--;
}

void
mkd_dock_recent_trim(void)
{
	while (recent_cache_count > 0)
		recent_cache_drop(recent_cache_count - 1);
}

/* The display names cached with the URL list urls, or nil. */
id
mkd_dock_recent_cached_names(id urls)
{
	size_t i;

	for (i = recent_cache_count; i-- > 0;) {
		if (recent_cache[i].urls == urls)
			return recent_cache[i].names;
	}
	return 0;
}

/* Find bundle's .sfl4 or .sfl3 recent-documents file; its version or 0. */
static int
recent_documents_file(id bundle, char *path, size_t size, struct stat *st)
{
	int version;

	for (version = 4; version >= 3; version--) {
		if (snprintf(path, size,
		             "%s/Library/Application Support/"
		             "com.apple.sharedfilelist/"
		             "com.apple.LSSharedFileList."
		             "ApplicationRecentDocuments/%s.sfl%d",
		             mkd_fsrep(NSHomeDirectory()), mkd_utf8(bundle),
		             version) < (int)size &&
		    !stat(path, st))
			return version;
	}
	return 0;
}

static int
recent_entry_is_current(const struct recent_entry *e, int version,
                        const struct stat *st, id bundle)
{
	return e->version == version && e->ino == st->st_ino &&
	       e->size == st->st_size &&
	       e->mtime.tv_sec == st->st_mtimespec.tv_sec &&
	       e->mtime.tv_nsec == st->st_mtimespec.tv_nsec &&
	       mkd_eq(e->bundle, bundle);
}

static id
recent_archive_classes(void)
{
	static id classes;
	const char *name =
		"NSDictionary\0NSArray\0NSString\0NSData\0NSNumber\0NSUUID";
	int i;

	if (classes)
		return classes;
	classes = MC("NSMutableSet", "new");
	for (i = 0; i < 6; i++) {
		if (CLS(name))
			mkd_add(classes, CLS(name));
		name += strlen(name) + 1;
	}
	return classes;
}

/* Add the first ten visible, existing file URLs of an archived
 * recent-documents list to urls and their display names to names. */
static void
read_recent_items(id items, id urls, id names)
{
	id fm = MC("NSFileManager", "defaultManager"), it, visibility, url,
	   path;
	size_t i, n = mkd_count(items);

	for (i = 0; i < n && mkd_count(urls) < 10; i++) {
		it = mkd_at(items, i);
		if (!mkd_kind(it, "NSDictionary"))
			continue;
		visibility = mkd_get(it, "visibility");
		if (visibility && MSG(int, visibility, "intValue"))
			continue;
		url = mkd_dock_resolve_bookmark(mkd_get(it, "Bookmark"));
		if (!url || !MB(url, "isFileURL"))
			continue;
		path = MID(url, "path");
		if (!path || !MSG1(BOOL, fm, "fileExistsAtPath:", id, path))
			continue;
		mkd_add(urls, url);
		mkd_add(names, MSG1(id, fm, "displayNameAtPath:", id, path));
	}
}

id
mkd_dock_recent_documents(id bundle)
{
	char path[PATH_MAX];
	id lower, data, root, items, urls, names, out;
	struct recent_entry *e, tmp;
	struct stat st;
	int version;
	size_t i;

	if (!mkd_length(bundle))
		return MC("NSArray", "array");
	lower = MID(bundle, "lowercaseString");
	version = recent_documents_file(lower, path, sizeof(path), &st);
	if (!version)
		return MC("NSArray", "array");
	for (i = recent_cache_count; i-- > 0;) {
		e = &recent_cache[i];
		if (!recent_entry_is_current(e, version, &st, lower))
			continue;
		out = e->urls;
		mkd_lru_promote(recent_cache, sizeof(tmp), recent_cache_count,
		                i, &tmp);
		return out;
	}
	if (!(data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id,
	                  STR(path))))
		return MC("NSArray", "array");
	root = MSG3(id, CLS("NSKeyedUnarchiver"),
	            "unarchivedObjectOfClasses:fromData:error:", id,
	            recent_archive_classes(), id, data, id *, 0);
	if (!mkd_kind(root, "NSDictionary"))
		return MC("NSArray", "array");
	items = mkd_get(root, "items");
	if (!mkd_kind(items, "NSArray"))
		return MC("NSArray", "array");
	urls = mkd_arr();
	names = mkd_arr();
	read_recent_items(items, urls, names);
	for (i = 0; i < recent_cache_count; i++) {
		if (mkd_eq(recent_cache[i].bundle, lower)) {
			recent_cache_drop(i);
			break;
		}
	}
	if (recent_cache_count == RECENT_CACHE_CAP)
		recent_cache_drop(0);
	recent_cache[recent_cache_count++] = (struct recent_entry){
		mkd_copy(lower), version,        st.st_ino,      st.st_size,
		st.st_mtimespec, mkd_copy(urls), mkd_copy(names)
	};
	return recent_cache[recent_cache_count - 1].urls;
}

/* A Dock tile plug-in's principal class, when it is one. */
static Class
plugin_class(id bundle, id name)
{
	id base, url, plugin;
	Class type;
	Protocol *proto;

	base = MID(bundle, "builtInPlugInsURL");
	url = 0;
	if (base)
		url = MSG1(id, base, "URLByAppendingPathComponent:", id, name);
	plugin = 0;
	if (url)
		plugin = MSG1(id, CLS("NSBundle"), "bundleWithURL:", id, url);
	if (!plugin || !MB(plugin, "load"))
		return Nil;
	type = MSG(Class, plugin, "principalClass");
	if (!type)
		return Nil;
	proto = objc_getProtocol("NSDockTilePlugIn");
	if (proto && !class_conformsToProtocol(type, proto))
		return Nil;
	if (!proto &&
	    !class_getInstanceMethod(type, sel_registerName("setDockTile:")))
		return Nil;
	return type;
}

/* Copy the dock menu items of app's tile plug-in into items, loading the
 * plug-in once per app path. */
static void
load_plugin_items(CFMutableDictionaryRef plugins, id bundle, id app, id name,
                  id items)
{
	id path = MID(app, "path"), plugin, menu, list, copy;
	Class type;
	size_t i, n;

	if (!path)
		return;
	if (!(plugin = (id)CFDictionaryGetValue(plugins, path))) {
		if (!(type = plugin_class(bundle, name)))
			return;
		plugin = MID((id)type, "new");
		MV1(plugin, "setDockTile:", id,
		    MID(MC("NSApplication", "sharedApplication"), "dockTile"));
		CFDictionarySetValue(plugins, path, plugin);
		CFRelease(plugin);
	}
	menu = 0;
	if (mkd_responds(plugin, "dockMenu"))
		menu = MID(plugin, "dockMenu");
	list = menu ? MID(menu, "itemArray") : 0;
	n = mkd_count(list);
	for (i = 0; i < n; i++) {
		copy = mkd_copy(mkd_at(list, i));
		mkd_add(items, copy);
		CFRelease(copy);
	}
}

id
mkd_dock_plugin_items(id app)
{
	static CFMutableDictionaryRef plugins;
	id bundle =
		app ? MSG1(id, CLS("NSBundle"), "bundleWithURL:", id, app) : 0;
	id info = bundle ? MID(bundle, "infoDictionary") : 0;
	id name = info ? mkd_get(info, "NSDockTilePlugIn") : 0;
	id items;

	if (!mkd_kind(name, "NSString") || !mkd_length(name))
		return MC("NSArray", "array");
	if (!plugins)
		plugins = CFDictionaryCreateMutable(
			0, 0, &kCFTypeDictionaryKeyCallBacks,
			&kCFTypeDictionaryValueCallBacks);
	items = mkd_arr();
	if (mkd_try_block(
		    ^{
		      load_plugin_items(plugins, bundle, app, name, items);
		    },
		    0))
		return MC("NSArray", "array");
	return items;
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
/* Login items: a URL set refreshed off the main thread and invalidated by
 * the shared file list's observer. */
static CFMutableSetRef login_urls;
static LSSharedFileListRef login_list;
static int login_ready, login_loading, login_dirty;

static void
login_changed(LSSharedFileListRef list, void *ctx)
{
	(void)list;
	(void)ctx;
	login_ready = 0;
	if (login_loading)
		login_dirty = 1;
	else
		mkd_dock_login_refresh_async();
}

static LSSharedFileListRef
login_create(void)
{
	return LSSharedFileListCreate(0, kLSSharedFileListSessionLoginItems,
	                              0);
}

static void
login_ensure_list(void)
{
	if (login_list)
		return;
	if (!(login_list = login_create()))
		return;
	LSSharedFileListAddObserver(login_list, CFRunLoopGetMain(),
	                            kCFRunLoopCommonModes, login_changed, 0);
}

/* Add each login item's URL to dst and return the item for want; the
 * snapshot holding it goes to keep or is released. */
static LSSharedFileListItemRef
login_scan(LSSharedFileListRef list, CFMutableSetRef dst, id want,
           CFArrayRef *keep)
{
	UInt32 seed = 0;
	CFArrayRef items =
		list ? LSSharedFileListCopySnapshot(list, &seed) : 0;
	CFIndex i, n = items ? CFArrayGetCount(items) : 0;
	LSSharedFileListItemRef found = 0, it;
	CFURLRef url;
	id standard;

	for (i = 0; i < n && (!want || !found); i++) {
		it = (void *)CFArrayGetValueAtIndex(items, i);
		if (!(url = LSSharedFileListItemCopyResolvedURL(it, 3, 0)))
			continue;
		standard = MID((id)url, "URLByStandardizingPath");
		if (dst && standard)
			CFSetAddValue(dst, (const void *)standard);
		if (want && mkd_eq(standard, want))
			found = it;
		CFRelease(url);
	}
	if (keep)
		*keep = items;
	else if (items)
		CFRelease(items);
	return found;
}

static CFMutableSetRef
login_copy_urls_sync(LSSharedFileListRef list)
{
	CFMutableSetRef set = 0;

	if (list)
		set = CFSetCreateMutable(0, 0, &kCFTypeSetCallBacks);
	if (set)
		login_scan(list, set, 0, 0);
	return set;
}

void
mkd_dock_login_refresh_async(void)
{
	if (login_loading)
		return;
	login_loading = 1;
	login_dirty = 0;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	               ^{
			 void *pool = objc_autoreleasePoolPush();
			 LSSharedFileListRef list = login_create();
			 CFMutableSetRef set = login_copy_urls_sync(list);

			 if (list)
				 CFRelease(list);
			 objc_autoreleasePoolPop(pool);
			 dispatch_async(dispatch_get_main_queue(), ^{
			   login_loading = 0;
			   login_ensure_list();
			   if (login_dirty) {
				   if (set)
					   CFRelease(set);
				   login_dirty = 0;
				   login_ready = 0;
				   mkd_dock_login_refresh_async();
				   return;
			   }
			   if (!set)
				   return;
			   if (login_urls)
				   CFRelease(login_urls);
			   login_urls = set;
			   login_ready = 1;
			 });
		       });
}

/* Whether app is a login item; with set, also add it (on) or remove it. */
int
mkd_dock_login_item(id app, int set, int on)
{
	LSSharedFileListRef list;
	CFArrayRef items = 0;
	id want;
	LSSharedFileListItemRef found, added;
	CFMutableSetRef urls;

	if (!app)
		return 0;
	want = MID(app, "URLByStandardizingPath");
	if (!set && want) {
		login_ensure_list();
		if (!login_ready && login_list &&
		    (urls = login_copy_urls_sync(login_list))) {
			if (login_urls)
				CFRelease(login_urls);
			login_urls = urls;
			login_ready = 1;
		}
		if (login_ready && login_urls)
			return CFSetContainsValue(login_urls,
			                          (const void *)want) != 0;
	}
	if (!(list = login_create()))
		return 0;
	found = login_scan(list, 0, want, &items);
	if (set && on && !found &&
	    (added = LSSharedFileListInsertItemURL(
		     list, kLSSharedFileListItemLast, 0, 0, (CFURLRef)app, 0,
		     0))) {
		CFRelease(added);
		if (login_urls && want)
			CFSetAddValue(login_urls, (const void *)want);
	} else if (set && !on && found) {
		LSSharedFileListItemRemove(list, found);
		if (login_urls && want)
			CFSetRemoveValue(login_urls, (const void *)want);
	}
	if (items)
		CFRelease(items);
	CFRelease(list);
	return found != 0;
}

#pragma clang diagnostic pop
