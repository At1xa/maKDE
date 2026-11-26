#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../lru.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../util.h"
#include "dock-recent.h"

extern id NSHomeDirectory(void);
extern char **environ;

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

static void plugin_helper_close(int kill_now);

void
mkd_dock_recent_trim(void)
{
	while (recent_cache_count > 0)
		recent_cache_drop(recent_cache_count - 1);
	plugin_helper_close(0);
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

static int dock_plugins_enabled = 1;

struct plugin_helper {
	pid_t pid;
	int write_fd;
	uint64_t gen;
};

static struct plugin_helper active_helper = { 0, -1, 0 };
static Class plugin_proxy_cls;

void
mkd_dock_plugins_set_enabled(int enabled)
{
	dock_plugins_enabled = enabled != 0;
	if (!dock_plugins_enabled)
		plugin_helper_close(0);
}

static void
reap_helper_async(pid_t pid, int kill_now)
{
	if (pid <= 0)
		return;
	if (kill_now)
		kill(pid, SIGTERM);
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
	  if (!kill_now && !mkd_exit_wait(pid, 2000))
		  return;
	  if (!kill_now)
		  kill(pid, SIGTERM);
	  if (!mkd_exit_wait(pid, 500))
		  return;
	  kill(pid, SIGKILL);
	  (void)mkd_wait(pid, NULL);
	});
}

static void
plugin_helper_close(int kill_now)
{
	pid_t pid = active_helper.pid;

	if (active_helper.write_fd >= 0) {
		close(active_helper.write_fd);
		active_helper.write_fd = -1;
	}
	active_helper.pid = 0;
	active_helper.gen++;
	reap_helper_async(pid, kill_now);
}

/* A Dock tile plug-in's principal class, when it is one (helper process). */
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
	if (!proto && !class_getInstanceMethod(type, MKD_SEL("setDockTile:")))
		return Nil;
	return type;
}

static id
serialize_menu_items(id list, id flat, int depth)
{
	id arr = mkd_arr();
	size_t i, n = mkd_count(list);

	if (depth > 4)
		return arr;
	for (i = 0; i < n; i++) {
		id item = mkd_at(list, i), rec, sub, title;
		unsigned long idx;

		if (!item || MB(item, "isHidden"))
			continue;
		rec = mkd_dict();
		if (MB(item, "isSeparatorItem")) {
			mkd_put(rec, "sep", mkd_boolean(1));
			mkd_add(arr, rec);
			continue;
		}
		idx = mkd_count(flat);
		mkd_add(flat, item);
		title = MID(item, "title");
		mkd_put(rec, "idx", mkd_num_u(idx));
		mkd_put(rec, "title", mkd_kind(title, "NSString") ? title :
		                                                    STR(""));
		mkd_put(rec, "enabled", mkd_boolean(MB(item, "isEnabled")));
		mkd_put(rec, "state", mkd_integer(ML(item, "state")));
		mkd_put(rec, "indent",
		        mkd_integer(ML(item, "indentationLevel")));
		if ((sub = MID(item, "submenu")))
			mkd_put(rec, "sub",
			        serialize_menu_items(MID(sub, "itemArray"),
			                             flat, depth + 1));
		mkd_add(arr, rec);
	}
	return arr;
}

int
mkd_dock_plugin_helper_main(const char *app_path)
{
	__block id flat = mkd_arr(), out_json = nil;
	id url, bundle, info, name;
	struct pollfd pfd;
	char buf[128];
	ssize_t nr;
	int pr;

	if (!app_path || !*app_path)
		return 1;
	url = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, STR(app_path));
	bundle = url ? MSG1(id, CLS("NSBundle"), "bundleWithURL:", id, url) :
	               nil;
	info = bundle ? MID(bundle, "infoDictionary") : nil;
	name = info ? mkd_get(info, "NSDockTilePlugIn") : nil;
	if (!mkd_kind(name, "NSString") || !mkd_length(name)) {
		fputs("[]\n", stdout);
		fflush(stdout);
		return 0;
	}
	(void)MC("NSApplication", "sharedApplication");
	mkd_try_block(
		^{
		  Class type = plugin_class(bundle, name);
		  id plugin, menu, list, arr;
		  if (!type)
			  return;
		  plugin = MID((id)type, "new");
		  if (!plugin)
			  return;
		  MV1(plugin, "setDockTile:", id,
		      MID(MC("NSApplication", "sharedApplication"),
		          "dockTile"));
		  menu = mkd_responds(plugin, "dockMenu") ?
		                 MID(plugin, "dockMenu") :
		                 nil;
		  list = menu ? MID(menu, "itemArray") : nil;
		  arr = serialize_menu_items(list, flat, 0);
		  out_json = mkd_json_encode(arr, 0);
		  if (out_json)
			  CFRetain(out_json);
		},
		0);
	if (out_json && mkd_length(out_json)) {
		fwrite(MSG(const void *, out_json, "bytes"), 1,
		       mkd_length(out_json), stdout);
		fputc('\n', stdout);
		CFRelease(out_json);
	} else {
		fputs("[]\n", stdout);
	}
	fflush(stdout);
	if (!mkd_count(flat))
		return 0;
	pfd.fd = STDIN_FILENO;
	pfd.events = POLLIN;
	pfd.revents = 0;
	while ((pr = poll(&pfd, 1, 120000)) < 0 && errno == EINTR)
		;
	if (pr <= 0)
		return 0;
	nr = read(STDIN_FILENO, buf, sizeof(buf) - 1);
	if (nr <= 0)
		return 0;
	buf[nr] = 0;
	if (!strncmp(buf, "invoke ", 7)) {
		unsigned long idx = strtoul(buf + 7, NULL, 10);
		if (idx < mkd_count(flat)) {
			id item = mkd_at(flat, idx);
			mkd_try_block(
				^{
				  SEL act = MSG(SEL, item, "action");
				  id tgt = MID(item, "target");
				  if (act)
					  MSG3(BOOL,
					       MC("NSApplication",
					          "sharedApplication"),
					       "sendAction:to:from:", SEL, act,
					       id, tgt, id, item);
				},
				0);
			CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.15, false);
		}
	}
	return 0;
}

static void
plugin_proxy_invoke(id self, SEL cmd, id sender)
{
	id rep;
	char line[64];
	int n;

	(void)self;
	(void)cmd;
	if (!sender || active_helper.write_fd < 0)
		return;
	rep = MID(sender, "representedObject");
	if (!rep ||
	    MSG(uint64_t, rep, "unsignedLongLongValue") != active_helper.gen)
		return;
	n = snprintf(line, sizeof(line), "invoke %ld\n", ML(sender, "tag"));
	if (n > 0)
		(void)write(active_helper.write_fd, line, (size_t)n);
	plugin_helper_close(0);
}

static id
plugin_proxy_target(void)
{
	static id shared;
	static const struct mkd_method_desc methods[] = {
		{ "invokePluginItem:", (IMP)plugin_proxy_invoke, "v@:@" }
	};

	if (!plugin_proxy_cls)
		plugin_proxy_cls = mkd_define_class("NSObject",
		                                    "MKDDockPluginProxy", 0,
		                                    methods, 1, NULL);
	if (!shared && plugin_proxy_cls)
		shared = MID((id)plugin_proxy_cls, "new");
	return shared;
}

static id
build_proxy_items(id arr, int depth)
{
	id out = mkd_arr();
	size_t i, n = mkd_count(arr);
	id target = plugin_proxy_target();

	if (depth > 4)
		return out;
	for (i = 0; i < n; i++) {
		id rec = mkd_at(arr, i), item, title, sub;

		if (!mkd_kind(rec, "NSDictionary"))
			continue;
		if (mkd_flag(mkd_get(rec, "sep"))) {
			mkd_add(out, MC("NSMenuItem", "separatorItem"));
			continue;
		}
		title = mkd_get(rec, "title");
		item = mkd_ar(
			MSG3(id, MID(CLS("NSMenuItem"), "alloc"),
			     "initWithTitle:action:keyEquivalent:", id,
			     mkd_kind(title, "NSString") ? title : STR(""),
			     SEL, MKD_SEL("invokePluginItem:"), id, STR("")));
		MV1(item, "setTarget:", id, target);
		MV1(item, "setTag:", long, mkd_int(mkd_get(rec, "idx")));
		MV1(item, "setRepresentedObject:", id,
		    mkd_u64(active_helper.gen));
		MV1(item, "setEnabled:", BOOL,
		    mkd_flag(mkd_get(rec, "enabled")));
		MV1(item, "setState:", long, mkd_int(mkd_get(rec, "state")));
		MV1(item, "setIndentationLevel:", long,
		    mkd_int(mkd_get(rec, "indent")));
		sub = mkd_get(rec, "sub");
		if (mkd_kind(sub, "NSArray") && mkd_count(sub)) {
			id sm = mkd_ar(MSG1(id, MID(CLS("NSMenu"), "alloc"),
			                    "initWithTitle:", id,
			                    mkd_kind(title, "NSString") ?
			                            title :
			                            STR("")));
			id sitems = build_proxy_items(sub, depth + 1);
			size_t j, sn = mkd_count(sitems);
			MV1(sm, "setAutoenablesItems:", BOOL, NO);
			for (j = 0; j < sn; j++)
				MV1(sm, "addItem:", id, mkd_at(sitems, j));
			MV1(item, "setSubmenu:", id, sm);
		}
		mkd_add(out, item);
	}
	return out;
}

static int
spawn_plugin_helper(const char *app_path, char **out_line, size_t *out_len)
{
	char exe[PATH_MAX], rbuf[4096];
	uint32_t exesz = sizeof(exe);
	int to_c[2] = { -1, -1 }, from_c[2] = { -1, -1 };
	posix_spawn_file_actions_t fa;
	posix_spawnattr_t attr;
	char *argv[4];
	pid_t pid = -1;
	struct mkd_sb sb = { 0 };
	uint64_t deadline;
	int err, got_nl = 0;

	if (_NSGetExecutablePath(exe, &exesz) != 0)
		return -1;
	if (pipe(to_c) != 0 || pipe(from_c) != 0)
		goto fail;
	fcntl(to_c[1], F_SETFD, FD_CLOEXEC);
	fcntl(from_c[0], F_SETFD, FD_CLOEXEC);
	if (posix_spawn_file_actions_init(&fa) != 0)
		goto fail;
	if (posix_spawnattr_init(&attr) != 0) {
		posix_spawn_file_actions_destroy(&fa);
		goto fail;
	}
	posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
	posix_spawn_file_actions_adddup2(&fa, to_c[0], STDIN_FILENO);
	posix_spawn_file_actions_adddup2(&fa, from_c[1], STDOUT_FILENO);
	posix_spawn_file_actions_addopen(&fa, STDERR_FILENO, "/dev/null",
	                                 O_WRONLY, 0);
	argv[0] = exe;
	argv[1] = "dock-plugin";
	argv[2] = (char *)app_path;
	argv[3] = NULL;
	err = posix_spawn(&pid, exe, &fa, &attr, argv, environ);
	posix_spawnattr_destroy(&attr);
	posix_spawn_file_actions_destroy(&fa);
	close(to_c[0]);
	to_c[0] = -1;
	close(from_c[1]);
	from_c[1] = -1;
	if (err != 0 || pid <= 0)
		goto fail;
	deadline = mkd_now_ms() + 1500;
	while (!got_nl && sb.len < 262144) {
		uint64_t now = mkd_now_ms();
		struct pollfd pfd = { from_c[0], POLLIN, 0 };
		ssize_t nr;
		int pr;

		if (now >= deadline)
			break;
		pr = poll(&pfd, 1, (int)(deadline - now));
		if (pr < 0 && errno == EINTR)
			continue;
		if (pr <= 0)
			break;
		nr = read(from_c[0], rbuf, sizeof(rbuf));
		if (nr < 0 && errno == EINTR)
			continue;
		if (nr <= 0)
			break;
		mkd_sb_add(&sb, rbuf, (size_t)nr);
		if (memchr(rbuf, '\n', (size_t)nr))
			got_nl = 1;
	}
	close(from_c[0]);
	from_c[0] = -1;
	if (!got_nl || !sb.data) {
		close(to_c[1]);
		reap_helper_async(pid, 1);
		mkd_sb_free(&sb);
		return -1;
	}
	active_helper.pid = pid;
	active_helper.write_fd = to_c[1];
	active_helper.gen++;
	{
		uint64_t my_gen = active_helper.gen;
		dispatch_after(
			dispatch_time(DISPATCH_TIME_NOW,
			              60LL * NSEC_PER_SEC),
			dispatch_get_main_queue(), ^{
			  if (active_helper.gen == my_gen)
				  plugin_helper_close(0);
			});
	}
	*out_line = sb.data;
	*out_len = sb.len;
	return 0;
fail:
	if (to_c[0] >= 0)
		close(to_c[0]);
	if (to_c[1] >= 0)
		close(to_c[1]);
	if (from_c[0] >= 0)
		close(from_c[0]);
	if (from_c[1] >= 0)
		close(from_c[1]);
	mkd_sb_free(&sb);
	return -1;
}

id
mkd_dock_plugin_items(id app)
{
	id bundle, info, name, path, data, arr, items;
	char *json = NULL;
	size_t jlen = 0;

	if (!dock_plugins_enabled)
		return MC("NSArray", "array");
	bundle = app ? MSG1(id, CLS("NSBundle"), "bundleWithURL:", id, app) :
	               0;
	info = bundle ? MID(bundle, "infoDictionary") : 0;
	name = info ? mkd_get(info, "NSDockTilePlugIn") : 0;
	path = app ? MID(app, "path") : 0;
	if (!mkd_kind(name, "NSString") || !mkd_length(name) ||
	    !mkd_kind(path, "NSString") || !mkd_length(path))
		return MC("NSArray", "array");
	plugin_helper_close(0);
	if (spawn_plugin_helper(mkd_fsrep(path), &json, &jlen) != 0)
		return MC("NSArray", "array");
	data = MSG2(id, CLS("NSData"), "dataWithBytes:length:", const void *,
	            json, unsigned long, (unsigned long)jlen);
	free(json);
	arr = mkd_json_decode(data, 0);
	if (!mkd_kind(arr, "NSArray") || !mkd_count(arr)) {
		plugin_helper_close(0);
		return MC("NSArray", "array");
	}
	items = build_proxy_items(arr, 0);
	if (!mkd_count(items))
		plugin_helper_close(0);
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
		if (!login_ready && login_loading)
			return login_urls ? CFSetContainsValue(
						    login_urls,
						    (const void *)want) != 0 :
			                    0;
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
