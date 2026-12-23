#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreServices/CoreServices.h>
#include <ImageIO/ImageIO.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/loader.h>
#include <math.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "../dock/app-menu.h"
#include "../lru.h"
#include "../menubar/skylight-build.h"
#include "../objc-hook.h"
#include "../objc.h"
#include "../util.h"
#include "dock-items.h"
#include "dock-menu-icons.h"
#include "dock-recent.h"
#include "window-query.h"
#include "dock-items-internal.h"

extern id NSHomeDirectory(void), NSLocalizedDescriptionKey,
	NSWorkspaceApplicationKey, NSWorkspaceDidLaunchApplicationNotification,
	NSWorkspaceDidTerminateApplicationNotification,
	NSWorkspaceDidActivateApplicationNotification,
	NSWorkspaceDidDeactivateApplicationNotification,
	NSWorkspaceDidHideApplicationNotification,
	NSWorkspaceDidUnhideApplicationNotification,
	NSWorkspaceActiveSpaceDidChangeNotification,
	NSApplicationDidChangeScreenParametersNotification;

static void publish_items(id self);
static void schedule_publish(id self);

static Class dock_items_type;
ptrdiff_t dock_items_offset;

/* File URLs as standardized absolute strings; other URLs unchanged. */
id
normalized_url(id url)
{
	id path, file;

	if (!url)
		return 0;
	if (!MB(url, "isFileURL"))
		return MID(url, "absoluteString");
	path = MID(MID(url, "URLByStandardizingPath"), "path");
	if (!path)
		return 0;
	file = MSG2(id, CLS("NSURL"), "fileURLWithPath:isDirectory:", id, path,
	            BOOL, NO);
	if (!file)
		return 0;
	return MID(file, "absoluteString");
}

id
normalized_url_string(id v)
{
	id s = string_or_nil(v);
	id url;

	if (!mkd_length(s))
		return 0;
	if (!(url = url_from_string(s)))
		return 0;
	if (!mkd_length(MID(url, "scheme")))
		return 0;
	return normalized_url(url);
}

static void
mkd_task_model_changed(struct mkd_task_model_state *s)
{
	s->generation++;
	s->structural = 1;
}

static void
mkd_task_model_notice(struct mkd_task_model_state *s, id n)
{
	if (!n ||
	    (!mkd_eq(n, NSWorkspaceDidActivateApplicationNotification) &&
	     !mkd_eq(n, NSWorkspaceDidDeactivateApplicationNotification)))
		mkd_task_model_changed(s);
}

/* Whether some item of prev with pid in "pids" has the app at path. */
static int
is_known_app(id prev, id pid, id path)
{
	size_t i, n = mkd_count(prev);
	id it, url;

	for (i = 0; i < n; i++) {
		it = mkd_at(prev, i);
		if (!mkd_has(mkd_get(it, "pids"), pid))
			continue;
		url = url_from_string(mkd_get(it, "url"));
		return url &&
		       mkd_eq(MID(MID(url, "URLByStandardizingPath"), "path"),
		               path);
	}
	return 0;
}

/* Copy prev with "active" moved to the items holding active_pid, or nil
 * when no item changes. */
static id
copy_with_active(id prev, pid_t active_pid)
{
	id next = 0, pid = mkd_integer(active_pid), it, copy;
	size_t i, n = mkd_count(prev);
	int active, selected;

	for (i = 0; i < n; i++) {
		if (!(it = mkd_at(prev, i)))
			continue;
		active = mkd_flag(mkd_get(it, "active"));
		selected =
			active_pid > 0 && mkd_has(mkd_get(it, "pids"), pid);
		if (active == selected)
			continue;
		if (!next)
			next = MID(prev, "mutableCopy");
		copy = MID(it, "mutableCopy");
		mkd_put(copy, "active", mkd_boolean(selected));
		replace_owned(next, i, copy);
	}
	return next;
}

/* An activation alone only moves "active"; a structural change or an
 * unknown active app takes a full snapshot. */
static int
prepare_model(struct mkd_task_model_state *s, id src, id prev,
              size_t revision, id *out)
{
	id app, next, pid, url, path, copy;
	uint64_t generation;
	pid_t active_pid = 0;
	int structural;

	if (!s->structural) {
		app = MID(src, "activeApplication");
		if (app && ML(app, "activationPolicy") == 0) {
			active_pid = MSG(pid_t, app, "processIdentifier");
			pid = mkd_integer(active_pid);
			url = MID(app, "bundleURL");
			path = url ? MID(MID(url, "URLByStandardizingPath"),
			                 "path") :
			             0;
			if (!path || !is_known_app(prev, pid, path))
				mkd_task_model_changed(s);
		}
	}
	structural = s->structural;
	generation = s->generation;
	if (structural) {
		next = MID(src, "snapshot");
	} else if ((next = copy_with_active(prev, active_pid))) {
		copy = mkd_copy(next);
		CFRelease(next);
		next = mkd_ar(copy);
	} else {
		next = prev;
	}
	if (!next || MSG(size_t, src, "revision") != revision)
		return 0;
	if (s->generation == generation)
		s->structural = 0;
	if (next == prev)
		return 0;
	if (structural && mkd_eq(next, prev))
		return 0;
	*out = next;
	return 1;
}

static int
mkd_task_model_prepare(struct mkd_task_model_state *s, id src, id *out)
{
	id prev = MID(src, "items");
	size_t revision = MSG(size_t, src, "revision");
	__block int ok = 0;

	if (mkd_try_block(
		    ^{
		      ok = prepare_model(s, src, prev, revision, out);
		    },
		    0)) {
		mkd_task_model_changed(s);
		return 0;
	}
	return ok;
}

static id
existing_file_url(id v)
{
	id s = string_or_nil(v), url, path;
	const char *fs;

	if (!mkd_length(s) || !(url = url_from_string(s)))
		return 0;
	if (!MB(url, "isFileURL"))
		return mkd_length(MID(url, "scheme")) ? url : 0;
	path = MID(MID(url, "URLByStandardizingPath"), "path");
	fs = mkd_fsrep(path);
	return fs && *fs && access(fs, F_OK) == 0 ? url : 0;
}

/* The URL a Dock tile row points at: existing file-data first, bookmark
 * fallback. */
static id
tile_url_resolved(id tile, int *resolved_out)
{
	static const CFStringRef keys[2] = { CFSTR("file-data"),
	                                     CFSTR("url") };
	id sub = mkd_get_key(tile, keys[0]), s, url = 0;
	int j;

	if (mkd_kind(sub, "NSDictionary"))
		url = existing_file_url(mkd_get(sub, "_CFURLString"));
	if (!url)
		url = mkd_dock_resolve_bookmark(mkd_get(tile, "book"));
	if (resolved_out)
		*resolved_out = url != 0;
	for (j = 0; j < 2 && !url; j++) {
		sub = mkd_get_key(tile, keys[j]);
		if (!mkd_kind(sub, "NSDictionary"))
			continue;
		s = mkd_get(sub, "_CFURLString");
		if (mkd_kind(s, "NSString"))
			url = url_from_string(s);
	}
	return url;
}

static id
tile_url(id tile)
{
	return tile_url_resolved(tile, NULL);
}

long
find_tile_row(id rows, id target, id bundle)
{
	id want = normalized_url(target), row, tile;
	size_t i, n = mkd_count(rows);

	for (i = 0; i < n; i++) {
		row = mkd_at(rows, i);
		if (!mkd_kind(row, "NSDictionary"))
			continue;
		tile = mkd_get(row, "tile-data");
		if (!mkd_kind(tile, "NSDictionary"))
			continue;
		if (mkd_length(bundle) &&
		    mkd_eq(mkd_get(tile, "bundle-identifier"), bundle))
			return (long)i;
		if (!want)
			continue;
		if (mkd_eq(normalized_url(tile_url(tile)), want))
			return (long)i;
	}
	return -1;
}

id
mkd_dock_update_other_rows(id rows, id target, id k, id val, int rem)
{
	id next, row, tile, tile_copy, res;
	long found;

	if (!target || !mkd_kind(rows, "NSArray"))
		return 0;
	next = MID(rows, "mutableCopy");
	found = find_tile_row(next, target, 0);
	if (found < 0 || (!rem && (!mkd_length(k) || !val))) {
		CFRelease(next);
		return 0;
	}
	if (rem) {
		MV1(next, "removeObjectAtIndex:", size_t, (size_t)found);
	} else {
		row = MID(mkd_at(next, (size_t)found), "mutableCopy");
		tile = mkd_get(row, "tile-data");
		if (mkd_kind(tile, "NSDictionary"))
			tile_copy = MID(tile, "mutableCopy");
		else
			tile_copy = MC("NSMutableDictionary", "new");
		mkd_set(tile_copy, k, val);
		mkd_put(row, "tile-data", tile_copy);
		CFRelease(tile_copy);
		replace_owned(next, (size_t)found, row);
	}
	res = mkd_copy(next);
	CFRelease(next);
	return mkd_ar(res);
}

static void
on_main(mkd_wbox w, void (^fn)(id))
{
	dispatch_async(dispatch_get_main_queue(), ^{
	  id o = mkd_wbox_load(w);

	  if (!o)
		  return;
	  fn(o);
	  CFRelease(o);
	});
}

static void
fire_observer(mkd_wbox w, const char *tag, void (^fn)(id))
{
	id o = mkd_wbox_load(w);

	if (!o)
		return;
	mkd_try_log(tag, ^{
	  fn(o);
	});
	CFRelease(o);
}

void
remove_observer(id center, id *slot)
{
	if (!*slot)
		return;
	MV1(center, "removeObserver:", id, *slot);
	mkd_assign(slot, 0);
}

void
open_url_ws(int is_app, id url, id cfg, void (^cb)(id, id))
{
	MSG3_SEL(void, mkd_ws(),
	         is_app ? MKD_SEL("openApplicationAtURL:configuration:"
	                          "completionHandler:") :
	                  MKD_SEL("openURL:configuration:completionHandler:"),
	         id, url, id, cfg, void (^)(id, id), cb);
}

/* The item for url, made with these fields when new; fallback_id names
 * items without a URL. */
static id
insert_item(id items, id by_url, id url, const char *role, id label, id bundle,
            int persistent, int recent, id fallback_id)
{
	static const char *const flags[7] = { "running",   "active",
	                                      "hidden",    "minimized",
	                                      "attention", "persistent",
	                                      "recent" };
	id it = url ? MSG1(id, by_url, "objectForKey:", id, url) : 0;
	int i;

	if (!it) {
		it = mkd_dict();
		mkd_put(it, "id", (url ? url : fallback_id));
		mkd_put(it, "role", STR(role));
		mkd_put(it, "label", (label ? label : STR("")));
		mkd_put(it, "pids", mkd_arr());
		for (i = 0; i < 7; i++)
			mkd_put(it, flags[i], mkd_boolean(0));
		if (url) {
			mkd_put(it, "url", url);
			mkd_set(by_url, url, it);
		}
		if (mkd_length(bundle))
			mkd_put(it, "bundleIdentifier", bundle);
		mkd_add(items, it);
	}
	if (persistent)
		mkd_put(it, "persistent", mkd_boolean(1));
	if (recent)
		mkd_put(it, "recent", mkd_boolean(1));
	return it;
}

static const char *
other_tile_role(id type)
{
	if (string_is(type, CFSTR("directory-tile")))
		return "directory";
	if (string_is(type, CFSTR("url-tile")))
		return "url";
	return "file";
}

/* Add the Dock preference rows of src to items: applications, or with
 * other set the files, folders and URLs of the right side. */
static void
merge_tile_rows(id items, id by_url, id bookmarks, id src, int other,
                int persistent, int recent, id prefix)
{
	static const char *const options[4] = { "arrangement", "displayas",
	                                        "showas",
	                                        "preferreditemsize" };
	size_t i, j, n = mkd_count(src);
	id row, tile, type, book, url, bundle, label, it, v;

	for (i = 0; i < n; i++) {
		row = dictionary_or_empty(mkd_at(src, i));
		tile = dictionary_or_empty(mkd_get(row, "tile-data"));
		type = string_or_nil(mkd_get(row, "tile-type"));
		if (string_is(type, CFSTR("trash-tile")))
			continue;
		book = mkd_get(tile, "book");
		{
			int resolved = 0;
			url = normalized_url(
				tile_url_resolved(tile, &resolved));
			if (resolved && url && bookmarks &&
			    mkd_kind(book, "NSData"))
				mkd_set(bookmarks, url, book);
		}
		if (string_is(type, CFSTR("spacer-tile")) ||
		    string_is(type, CFSTR("small-spacer-tile"))) {
			v = mkd_get(row, "GUID");
			insert_item(items, by_url, 0, "spacer", STR(""), 0,
			            persistent, 0,
			            format_string(CFSTR("%@:spacer:%@"),
			                          prefix,
			                          v ? v : mkd_num_u(i)));
			continue;
		}
		if (!other) {
			bundle = string_or_nil(
				mkd_get(tile, "bundle-identifier"));
			if (!url && !mkd_length(bundle))
				continue;
			insert_item(
				items, by_url, url, "application",
				string_or_nil(mkd_get(tile, "file-label")),
				bundle, persistent, recent,
				format_string(CFSTR("bundle:%@"),
				              bundle ? bundle : STR(""), 0));
			continue;
		}
		if (!url)
			continue;
		label = string_or_nil(mkd_get(tile, "file-label"));
		if (!label)
			label = string_or_nil(mkd_get(tile, "label"));
		it = insert_item(items, by_url, url, other_tile_role(type),
		                 label, 0, 1, 0, STR(""));
		for (j = 0; j < 4; j++) {
			v = mkd_get_string(tile, options[j]);
			if (mkd_kind(v, "NSNumber"))
				mkd_put(it, options[j], v);
		}
	}
}

static id
items_read_preferences(id self, SEL cmd)
{
	CFStringRef names[4] = { CFSTR("persistent-apps"),
	                         CFSTR("persistent-others"),
	                         CFSTR("recent-apps"), CFSTR("show-recents") };
	CFArrayRef keys = CFArrayCreate(0, (const void **)names, 4,
	                                &kCFTypeArrayCallBacks);
	CFDictionaryRef prefs;

	(void)self;
	(void)cmd;
	CFPreferencesSynchronize(CFSTR("com.apple.dock"),
	                         kCFPreferencesCurrentUser,
	                         kCFPreferencesAnyHost);
	prefs = 0;
	if (keys)
		prefs = CFPreferencesCopyMultiple(
			keys, CFSTR("com.apple.dock"),
			kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
	if (keys)
		CFRelease(keys);
	if (!prefs)
		return MC("NSDictionary", "dictionary");
	return mkd_ar((id)prefs);
}

static int
compare_running_apps(const void *a, const void *b)
{
	pid_t pa = ((const struct running_app_desc *)a)->pid;
	pid_t pb = ((const struct running_app_desc *)b)->pid;

	return (pa > pb) - (pa < pb);
}

static CFMutableArrayRef
build_running_app_records(struct running_app_desc *rows, size_t nr)
{
	CFMutableArrayRef out;
	CFArrayRef cg_snap = NULL;
	size_t i;

	if (!(out = CFArrayCreateMutable(NULL, (CFIndex)nr,
	                                 &kCFTypeArrayCallBacks)))
		return NULL;
	if (!nr)
		return out;
	qsort(rows, nr, sizeof(*rows), compare_running_apps);
	cg_snap = copy_cg_windows();
	cg_classify_minimized(cg_snap, rows, nr);
	if (cg_snap)
		CFRelease(cg_snap);
	for (i = 0; i < nr; i++) {
		CFMutableDictionaryRef rec = CFDictionaryCreateMutable(
			NULL, 8, &kCFTypeDictionaryKeyCallBacks,
			&kCFTypeDictionaryValueCallBacks);
		int pid = (int)rows[i].pid;
		CFNumberRef pn;

		if (!rec)
			continue;
		if ((pn = CFNumberCreate(NULL, kCFNumberIntType, &pid))) {
			CFDictionarySetValue(rec, CFSTR("pid"), pn);
			CFRelease(pn);
		}
		CFDictionarySetValue(rec, CFSTR("label"),
		                     rows[i].label ? rows[i].label :
		                                     CFSTR(""));
		CFDictionarySetValue(rec, CFSTR("active"),
		                     rows[i].active ? kCFBooleanTrue :
		                                      kCFBooleanFalse);
		CFDictionarySetValue(rec, CFSTR("hidden"),
		                     rows[i].hidden ? kCFBooleanTrue :
		                                      kCFBooleanFalse);
		CFDictionarySetValue(rec, CFSTR("minimized"),
		                     rows[i].minimized ? kCFBooleanTrue :
		                                         kCFBooleanFalse);
		CFDictionarySetValue(rec, CFSTR("onCurrentDesktop"),
		                     rows[i].on_current_desktop ?
		                             kCFBooleanTrue :
		                             kCFBooleanFalse);
		if (rows[i].url)
			CFDictionarySetValue(rec, CFSTR("url"), rows[i].url);
		if (rows[i].bundle)
			CFDictionarySetValue(rec, CFSTR("bundleIdentifier"),
			                     rows[i].bundle);
		CFArrayAppendValue(out, rec);
		CFRelease(rec);
	}
	return out;
}

static pthread_mutex_t pre_run_lock = PTHREAD_MUTEX_INITIALIZER;
static CFArrayRef pre_run_apps;
static dispatch_group_t pre_run_grp;

static void
fill_prewarm_row(struct running_app_desc *row, pid_t pid, CFDictionaryRef d,
                 CFTypeRef asn, CFTypeRef fasn, CFStringRef k_hid,
                 CFStringRef k_name)
{
	CFTypeRef hid = CFDictionaryGetValue(d, k_hid);
	CFTypeRef name = CFDictionaryGetValue(d, k_name);
	CFTypeRef bid = CFDictionaryGetValue(d, kCFBundleIdentifierKey);

	row->pid = pid;
	row->active = (unsigned char)(fasn && CFEqual(asn, fasn));
	row->hidden = (unsigned char)(hid && cf_is(hid, CFBooleanGetTypeID) &&
	                              CFBooleanGetValue((CFBooleanRef)hid));
	row->label = name && cf_is(name, CFStringGetTypeID) ?
	                     (CFStringRef)name :
	                     NULL;
	row->bundle = bid && cf_is(bid, CFStringGetTypeID) &&
	                              CFStringGetLength((CFStringRef)bid) > 0 ?
	                      (CFStringRef)bid :
	                      NULL;
	row->aux = d;
}

static void
mkd_dock_items_prewarm_running(void)
{
	void *h;
	CFArrayRef (*apps_fn)(int);
	CFDictionaryRef (*info_fn)(int, CFTypeRef, CFArrayRef);
	CFTypeRef (*front_fn)(void);
	CFStringRef *p_type, *p_fg, *p_pid, *p_name, *p_hid, *p_bpath;
	CFStringRef k_type, k_fg, k_pid, k_name, k_hid, k_bpath;
	const void *ak[6];
	CFArrayRef aka = NULL, list = NULL;
	CFTypeRef fasn = NULL;
	CFMutableArrayRef out = NULL;
	struct running_app_desc stack_rows[64], *rows = stack_rows;
	CFURLRef *urls = NULL;
	CFIndex i, n;
	__block size_t nr = 0;

	h = dlopen("/System/Library/Frameworks/CoreServices.framework/"
	           "Frameworks/LaunchServices.framework/LaunchServices",
	           RTLD_LAZY);
	if (!h)
		return;
	apps_fn = dlsym(h, "_LSCopyRunningApplicationArray");
	info_fn = dlsym(h, "_LSCopyApplicationInformation");
	front_fn = dlsym(h, "_LSCopyFrontApplication");
	p_type = dlsym(h, "_kLSApplicationTypeKey");
	p_fg = dlsym(h, "_kLSApplicationForegroundTypeKey");
	p_pid = dlsym(h, "_kLSPIDKey");
	p_name = dlsym(h, "_kLSDisplayNameKey");
	p_hid = dlsym(h, "_kLSApplicationIsHiddenKey");
	p_bpath = dlsym(h, "_kLSBundlePathKey");
	if (!apps_fn || !info_fn || !front_fn || !p_type || !p_fg || !p_pid ||
	    !p_name || !p_hid || !p_bpath)
		return;
	k_type = *p_type;
	k_fg = *p_fg;
	k_pid = *p_pid;
	k_name = *p_name;
	k_hid = *p_hid;
	k_bpath = *p_bpath;
	ak[0] = k_pid;
	ak[1] = k_type;
	ak[2] = k_name;
	ak[3] = k_hid;
	ak[4] = k_bpath;
	ak[5] = kCFBundleIdentifierKey;
	aka = CFArrayCreate(NULL, ak, 6, &kCFTypeArrayCallBacks);
	list = apps_fn(-2);
	fasn = front_fn();
	if (!aka || !list)
		goto out;
	n = CFArrayGetCount(list);
	if (n > 64 && !(rows = calloc((size_t)n, sizeof(*rows))))
		goto out;
	if (rows == stack_rows && n > 0)
		memset(rows, 0, (size_t)n * sizeof(*rows));
	{
		pthread_mutex_t rlk = PTHREAD_MUTEX_INITIALIZER;
		pthread_mutex_t *rlkp = &rlk;
		struct running_app_desc *rbuf = rows;
		size_t chunks = n > 16 ? 4 : 1;
		dispatch_apply(
			chunks,
			dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
			^(size_t c) {
			  CFIndex s = (CFIndex)(((size_t)n * c) / chunks);
			  CFIndex e =
				  (CFIndex)(((size_t)n * (c + 1)) / chunks);
			  CFIndex j;
			  for (j = s; j < e; j++) {
				  CFTypeRef asn =
					  CFArrayGetValueAtIndex(list, j);
				  CFDictionaryRef d = info_fn(-2, asn, aka);
				  CFTypeRef ty;
				  CFNumberRef pn;
				  int pid = 0;
				  if (!d)
					  continue;
				  ty = CFDictionaryGetValue(d, k_type);
				  pn = CFDictionaryGetValue(d, k_pid);
				  if (ty && CFEqual(ty, k_fg) && pn &&
				      CFNumberGetValue(pn, kCFNumberIntType,
				                       &pid) &&
				      pid > 0) {
					  pthread_mutex_lock(rlkp);
					  fill_prewarm_row(
						  &rbuf[nr++], (pid_t)pid, d,
						  asn, fasn, k_hid, k_name);
					  pthread_mutex_unlock(rlkp);
				  } else {
					  CFRelease(d);
				  }
			  }
			});
		pthread_mutex_destroy(&rlk);
	}
	if (nr && (urls = calloc(nr, sizeof(*urls)))) {
		for (i = 0; i < (CFIndex)nr; i++) {
			CFTypeRef bp = CFDictionaryGetValue(
				(CFDictionaryRef)rows[i].aux, k_bpath);
			if (bp && cf_is(bp, CFStringGetTypeID) &&
			    CFStringGetLength((CFStringRef)bp) > 0 &&
			    (urls[i] = CFURLCreateWithFileSystemPath(
				     NULL, (CFStringRef)bp,
				     kCFURLPOSIXPathStyle, true)))
				rows[i].url = CFURLGetString(urls[i]);
		}
	}
	if ((out = build_running_app_records(rows, nr))) {
		pthread_mutex_lock(&pre_run_lock);
		if (pre_run_apps)
			CFRelease(pre_run_apps);
		pre_run_apps = out;
		out = NULL;
		pthread_mutex_unlock(&pre_run_lock);
	}
out:
	for (i = 0; i < (CFIndex)nr; i++) {
		if (urls && urls[i])
			CFRelease(urls[i]);
		if (rows[i].aux)
			CFRelease(rows[i].aux);
	}
	free(urls);
	if (out)
		CFRelease(out);
	if (rows != stack_rows)
		free(rows);
	if (fasn)
		CFRelease(fasn);
	if (list)
		CFRelease(list);
	if (aka)
		CFRelease(aka);
}

void
mkd_dock_items_prewarm_running_async(void)
{
	dispatch_group_t g;

	pthread_mutex_lock(&pre_run_lock);
	if (pre_run_grp) {
		pthread_mutex_unlock(&pre_run_lock);
		return;
	}
	g = dispatch_group_create();
	if (!g) {
		pthread_mutex_unlock(&pre_run_lock);
		return;
	}
	dispatch_group_enter(g);
	dispatch_retain(g);
	pre_run_grp = g;
	pthread_mutex_unlock(&pre_run_lock);
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	               ^{
			 mkd_dock_items_prewarm_running();
			 dispatch_group_leave(g);
			 dispatch_release(g);
		       });
}

/* Regular running applications as dictionaries, sorted by pid. */
static id
items_running_applications(id self, SEL cmd)
{
	CFArrayRef pre = NULL;
	CFMutableArrayRef out;
	dispatch_group_t g;
	id front, running, app, url;
	pid_t active;
	size_t i, n, nr = 0;
	struct running_app_desc stack_rows[64], *rows = stack_rows;

	(void)self;
	(void)cmd;
	pthread_mutex_lock(&pre_run_lock);
	g = pre_run_grp;
	pre_run_grp = NULL;
	pthread_mutex_unlock(&pre_run_lock);
	if (g) {
		dispatch_group_wait(g, DISPATCH_TIME_FOREVER);
		dispatch_release(g);
	}
	pthread_mutex_lock(&pre_run_lock);
	pre = pre_run_apps;
	pre_run_apps = NULL;
	pthread_mutex_unlock(&pre_run_lock);
	if (pre)
		return mkd_ar((id)pre);
	front = MID(mkd_ws(), "frontmostApplication");
	running = MID(mkd_ws(), "runningApplications");
	active = front ? MSG(pid_t, front, "processIdentifier") : 0;
	n = mkd_count(running);
	if (n > 64 && !(rows = calloc(n, sizeof(*rows))))
		return mkd_arr();
	if (rows == stack_rows && n > 0)
		memset(rows, 0, n * sizeof(*rows));
	for (i = 0; i < n; i++) {
		app = mkd_at(running, i);
		if (ML(app, "activationPolicy") != 0 ||
		    MB(app, "isTerminated"))
			continue;
		rows[nr].pid = MSG(pid_t, app, "processIdentifier");
		rows[nr].active = (unsigned char)(rows[nr].pid == active);
		rows[nr].hidden = (unsigned char)(MB(app, "isHidden") != 0);
		rows[nr].label = (CFStringRef)MID(app, "localizedName");
		if ((url = MID(app, "bundleURL")))
			rows[nr].url = (CFStringRef)MID(url, "absoluteString");
		rows[nr].bundle = (CFStringRef)MID(app, "bundleIdentifier");
		nr++;
	}
	out = build_running_app_records(rows, nr);
	if (rows != stack_rows)
		free(rows);
	return out ? mkd_ar((id)out) : mkd_arr();
}

id
item_by_id(id self, id ident)
{
	id items = dock_items_data(self)->items, it;
	size_t i, n = ident ? mkd_count(items) : 0;

	for (i = 0; i < n; i++) {
		it = mkd_at(items, i);
		if (mkd_eq(mkd_get(it, "id"), ident))
			return it;
	}
	return 0;
}

static void
publish_items(id self)
{
	struct dock_items *s = dock_items_data(self);
	id next = 0;

	if (!mkd_mainthread()) {
		on_main(s->weak, ^(id o) {
		  publish_items(o);
		});
		return;
	}
	if (!mkd_task_model_prepare(&s->model, self, &next))
		return;
	mkd_assign(&s->items, next);
	s->revision++;
	mkd_try_log("dock-items publish", ^{
	  id tokens = mkd_copy(MID(s->subscribers, "allKeys"));
	  ChangeHandler handler;
	  size_t i, n;

	  n = mkd_count(tokens);
	  for (i = 0; i < n; i++) {
		  handler = (ChangeHandler)MSG1(id, s->subscribers,
			                        "objectForKey:", id,
			                        mkd_at(tokens, i));
		  if (handler)
			  handler(s->items, s->revision);
	  }
	  CFRelease(tokens);
	});
}

/* Publish once on the next main-queue turn, however often this is called
 * before then. */
static void
schedule_publish(id self)
{
	struct dock_items *s = dock_items_data(self);
	size_t epoch = s->epoch;

	if (!s->started || s->pending)
		return;
	s->pending = 1;
	on_main(s->weak, ^(id o) {
	  if (dock_items_data(o)->epoch != epoch)
		  return;
	  dock_items_data(o)->pending = 0;
	  mkd_try_log("dock-items schedule", ^{
	    if (dock_items_data(o)->started)
		    publish_items(o);
	  });
	});
}

static void
mark_prefs_changed(id self)
{
	struct dock_items *s = dock_items_data(self);

	s->prefs_dirty = 1;
	if (s->paused) {
		s->dirty_while_paused = 1;
		return;
	}
	mkd_task_model_changed(&s->model);
	schedule_publish(self);
}

static int
items_have_pid(id items, pid_t pid)
{
	id key;
	size_t i, n;

	if (pid <= 0)
		return 0;
	key = mkd_integer(pid);
	n = mkd_count(items);
	for (i = 0; i < n; i++)
		if (mkd_has(mkd_get(mkd_at(items, i), "pids"), key))
			return 1;
	return 0;
}

static void watch_prefs_vnode(id self);
static void watch_prefs_observer(id self);

void
mkd_dock_items_set_paused(id self, int paused)
{
	struct dock_items *s;

	if (!self || !dock_items_type ||
	    !MSG1(BOOL, self, "isKindOfClass:", id, (id)dock_items_type))
		return;
	s = dock_items_data(self);
	paused = paused != 0;
	if (s->paused == paused)
		return;
	s->paused = paused;
	if (paused) {
		mkd_cancel_source(&s->pref_source);
		remove_observer(mkd_dnc(), &s->pref_observer);
		return;
	}
	if (s->started) {
		watch_prefs_observer(self);
		watch_prefs_vnode(self);
		s->prefs_dirty = 1;
		if (s->dirty_while_paused) {
			s->dirty_while_paused = 0;
			mkd_task_model_changed(&s->model);
			schedule_publish(self);
		}
	}
}

static void
watch_prefs_observer(id self)
{
	struct dock_items *s = dock_items_data(self);
	mkd_wbox w = s->weak;

	if (s->pref_observer || !s->started)
		return;
	mkd_assign(&s->pref_observer,
	           mkd_addobs(mkd_dnc(), STR("com.apple.dock.prefchanged"), 0,
	                      MC("NSOperationQueue", "mainQueue"), ^(id note) {
				(void)note;
				fire_observer(w, "dock pref observer",
				              ^(id o) {
						mark_prefs_changed(o);
					      });
			      }));
}

/* Watch the Dock preferences file, or its directory until the file
 * exists, and re-arm when the file is replaced. */
static void
watch_prefs_vnode(id self)
{
	struct dock_items *s = dock_items_data(self);
	mkd_wbox w = s->weak;
	size_t epoch = s->epoch;
	const char *file = mkd_fsrep(s->pref_path),
		   *dir = mkd_fsrep(s->pref_dir_path);
	int fd = -1, is_file = 0;
	unsigned long mask;
	dispatch_source_t src;

	mkd_cancel_source(&s->pref_source);
	if (!s->started)
		return;
	if (file && (fd = open(file, O_EVTONLY | O_CLOEXEC)) >= 0)
		is_file = 1;
	else if (!dir || (fd = open(dir, O_EVTONLY | O_CLOEXEC)) < 0)
		return;
	if (is_file)
		mask = DISPATCH_VNODE_DELETE | DISPATCH_VNODE_RENAME |
		       DISPATCH_VNODE_WRITE | DISPATCH_VNODE_ATTRIB;
	else
		mask = DISPATCH_VNODE_WRITE;
	if (!(src = dispatch_source_create(DISPATCH_SOURCE_TYPE_VNODE,
	                                   (uintptr_t)fd, mask,
	                                   dispatch_get_main_queue()))) {
		close(fd);
		return;
	}
	s->pref_source = src;
	dispatch_source_set_event_handler(src, ^{
	  unsigned long events = dispatch_source_get_data(src);

	  fire_observer(w, is_file ? "dock pref vnode" : "dock pref dir",
		        ^(id o) {
			  struct dock_items *os = dock_items_data(o);
			  const char *path = mkd_fsrep(os->pref_path);

			  if (os->epoch != epoch || !os->started)
				  return;
			  if (!is_file && (!path || access(path, F_OK)))
				  return;
			  if (!is_file || (events & (DISPATCH_VNODE_DELETE |
			                             DISPATCH_VNODE_RENAME)))
				  watch_prefs_vnode(o);
			  mark_prefs_changed(o);
			});
	});
	dispatch_source_set_cancel_handler(src, ^{
	  close(fd);
	});
	dispatch_resume(src);
}

/* Drop the observers; full also ends this start and its caches. */
static void
stop_observing(id self, int full)
{
	struct dock_items *s = dock_items_data(self);
	id center;
	size_t i, n;

	if (full && !mkd_mainthread()) {
		on_main(s->weak, ^(id o) {
		  stop_observing(o, 1);
		});
		return;
	}
	if (full) {
		s->started = s->pending = s->paused = s->dirty_while_paused =
			0;
		s->epoch++;
		mkd_assign(&s->prefs, 0);
		mkd_assign(&s->cached_pref_apps, 0);
		mkd_assign(&s->cached_pref_others, 0);
		mkd_assign(&s->bookmarks, 0);
	}
	if (s->workspace_observers) {
		center = mkd_ws_nc();
		n = mkd_count(s->workspace_observers);
		for (i = 0; i < n; i++)
			MV1(center, "removeObserver:", id,
			    mkd_at(s->workspace_observers, i));
		mkd_assign(&s->workspace_observers, 0);
	}
	remove_observer(mkd_nc(), &s->screen_observer);
	remove_observer(mkd_dnc(), &s->pref_observer);
	if (s->cached_spaces)
		CFRelease(s->cached_spaces);
	s->cached_spaces = 0;
	mkd_cancel_source(&s->pref_source);
}

static void
start_observing(id self)
{
	struct dock_items *s = dock_items_data(self);
	id names[7] = { NSWorkspaceDidLaunchApplicationNotification,
	                NSWorkspaceDidTerminateApplicationNotification,
	                NSWorkspaceDidActivateApplicationNotification,
	                NSWorkspaceDidDeactivateApplicationNotification,
	                NSWorkspaceDidHideApplicationNotification,
	                NSWorkspaceDidUnhideApplicationNotification,
	                NSWorkspaceActiveSpaceDidChangeNotification };
	id queue = MC("NSOperationQueue", "mainQueue"), center = mkd_ws_nc(),
	   dir, token;
	mkd_wbox w = s->weak;
	int i;
	void (^workspace_changed)(id) = ^(id note) {
	  id name = note ? MID(note, "name") : 0;
	  id info = note ? MID(note, "userInfo") : 0;
	  id app = info ? MSG1(id, info, "objectForKey:", id,
		               NSWorkspaceApplicationKey) :
		          0;
	  long pol = app ? ML(app, "activationPolicy") : -1;
	  pid_t pid = app ? MSG(pid_t, app, "processIdentifier") : 0;

	  fire_observer(w, "workspace observer", ^(id o) {
	    struct dock_items *os = dock_items_data(o);

	    if (os->paused) {
		    os->dirty_while_paused = 1;
		    return;
	    }
	    if (pol > 0 && name) {
		    id term = NSWorkspaceDidTerminateApplicationNotification;
		    if (mkd_eq(name,
			       NSWorkspaceDidLaunchApplicationNotification) ||
			mkd_eq(name,
			       NSWorkspaceDidHideApplicationNotification) ||
			mkd_eq(name,
			       NSWorkspaceDidUnhideApplicationNotification))
			    return;
		    if (mkd_eq(name, term) && !items_have_pid(os->items, pid))
			    return;
	    }
	    if (os->show_only_current_desktop || os->show_only_minimized)
		    mkd_task_model_changed(&os->model);
	    else
		    mkd_task_model_notice(&os->model, name);
	    schedule_publish(o);
	  });
	};
	void (^spaces_changed)(id) = ^(id note) {
	  (void)note;
	  fire_observer(w, "spaces cache invalidate", ^(id o) {
	    struct dock_items *os = dock_items_data(o);

	    if (os->cached_spaces)
		    CFRelease(os->cached_spaces);
	    os->cached_spaces = 0;
	    if (os->paused) {
		    if (os->show_only_current_desktop)
			    os->dirty_while_paused = 1;
		    return;
	    }
	    if (os->show_only_current_desktop) {
		    mkd_task_model_changed(&os->model);
		    schedule_publish(o);
	    }
	  });
	};

	if (!mkd_mainthread() || s->started)
		return;
	s->started = 1;
	s->epoch++;
	mkd_assign(&s->workspace_observers, mkd_arr());
	/* The active Space change only invalidates the Spaces cache. */
	for (i = 0; i < 7; i++) {
		token = mkd_addobs(center, names[i], 0, queue,
		                    i < 6 ? workspace_changed :
		                            spaces_changed);
		if (token)
			mkd_add(s->workspace_observers, token);
	}
	mkd_assign(
		&s->screen_observer,
		mkd_addobs(mkd_nc(),
		           NSApplicationDidChangeScreenParametersNotification,
		           0, queue, spaces_changed));
	watch_prefs_observer(self);
	dir = mkd_path_join(NSHomeDirectory(), "Library/Preferences");
	mkd_assign(&s->pref_dir_path, dir);
	mkd_assign(&s->pref_path,
	            mkd_path_join(dir, "com.apple.dock.plist"));
	watch_prefs_vnode(self);
	mkd_dock_login_refresh_async();
	MV(self, "refresh");
}

static id
items_init(id self, SEL cmd)
{
	static int login_loaded;
	struct dock_items *s;

	if (!(self = MSUPER(id, self, CLS("NSObject"), cmd)))
		return 0;
	s = dock_items_data(self);
	mkd_assign(&s->items, MC("NSArray", "array"));
	s->subscribers = MC("NSMutableDictionary", "new");
	s->weak = mkd_wbox_new(self);
	if (!login_loaded) {
		login_loaded = 1;
		mkd_dock_login_refresh_async();
	}
	return self;
}

static id
items_items(id self, SEL cmd)
{
	(void)cmd;
	return dock_items_data(self)->items;
}

static id
items_active_application(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return MID(mkd_ws(), "frontmostApplication");
}

static size_t
items_revision(id self, SEL cmd)
{
	(void)cmd;
	return dock_items_data(self)->revision;
}

static size_t
items_current_modifier_flags(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return MSG(size_t, CLS("NSEvent"), "modifierFlags");
}

static void
items_set_show_only_current_desktop(id self, SEL cmd, BOOL on)
{
	struct dock_items *s = dock_items_data(self);
	int v = on != 0;

	(void)cmd;
	if (s->show_only_current_desktop == v)
		return;
	s->show_only_current_desktop = v;
	mkd_task_model_changed(&s->model);
	if (s->started)
		schedule_publish(self);
}

static void
items_set_show_only_minimized(id self, SEL cmd, BOOL on)
{
	struct dock_items *s = dock_items_data(self);
	int v = on != 0;

	(void)cmd;
	if (s->show_only_minimized == v)
		return;
	s->show_only_minimized = v;
	mkd_task_model_changed(&s->model);
	if (s->started)
		schedule_publish(self);
}

static void
items_refresh(id self, SEL cmd)
{
	struct dock_items *s = dock_items_data(self);

	(void)cmd;
	s->prefs_dirty = 1;
	mkd_task_model_changed(&s->model);
	publish_items(self);
}

static void
items_start(id self, SEL cmd)
{
	struct dock_items *s = dock_items_data(self);

	(void)cmd;
	s->manual = 1;
	start_observing(self);
}

static void
items_stop(id self, SEL cmd)
{
	struct dock_items *s = dock_items_data(self);

	(void)cmd;
	s->manual = 0;
	if (!mkd_count(s->subscribers))
		stop_observing(self, 1);
}

static void
items_dealloc(id self, SEL cmd)
{
	struct dock_items *s = dock_items_data(self);
	stop_observing(self, 0);
	mkd_assign(&s->items, 0);
	mkd_assign(&s->pref_path, 0);
	mkd_assign(&s->pref_dir_path, 0);
	mkd_assign(&s->subscribers, 0);
	mkd_assign(&s->bookmarks, 0);
	mkd_assign(&s->prefs, 0);
	mkd_assign(&s->cached_pref_apps, 0);
	mkd_assign(&s->cached_pref_others, 0);
	if (s->cached_spaces)
		CFRelease(s->cached_spaces);
	s->cached_spaces = 0;
	if (s->cg_windows_snap)
		CFRelease(s->cg_windows_snap);
	s->cg_windows_snap = NULL;
	s->cg_windows_scoped = 0;
	if (s->weak) {
		mkd_rel((id)s->weak);
		s->weak = 0;
	}
	MSUPER(void, self, CLS("NSObject"), cmd);
}

/* The one item with this bundle identifier, or nil when none or several
 * have it. */
static id
unique_item_with_bundle(id items, id bundle)
{
	id found = 0, it;
	size_t i, n = mkd_count(items);

	for (i = 0; i < n; i++) {
		it = mkd_at(items, i);
		if (!mkd_eq(mkd_get(it, "bundleIdentifier"), bundle))
			continue;
		if (found)
			return 0;
		found = it;
	}
	return found;
}

/* Fold a running application record into its item. */
static void
merge_running_app(id items, id by_url, id app)
{
	id url, bundle, pid, it, pids, badge;
	int was_running;

	url = normalized_url_string(mkd_get(app, "url"));
	bundle = string_or_nil(mkd_get(app, "bundleIdentifier"));
	pid = mkd_get(app, "pid");
	if (!mkd_kind(pid, "NSNumber") || MSG(int, pid, "intValue") <= 0 ||
	    (!url && !mkd_length(bundle)))
		return;
	if (url)
		it = MSG1(id, by_url, "objectForKey:", id, url);
	else
		it = unique_item_with_bundle(items, bundle);
	if (!it)
		it = insert_item(items, by_url, url, "application",
		                 string_or_nil(mkd_get(app, "label")), bundle,
		                 0, 0,
		                 format_string(CFSTR("bundle:%@"),
		                               bundle ? bundle : STR(""), 0));
	pids = mkd_get(it, "pids");
	if (!mkd_has(pids, pid))
		mkd_add(pids, pid);
	was_running = mkd_flag(mkd_get(it, "running"));
	mkd_put(it, "running", mkd_boolean(1));
	mkd_put(it, "active",
	         mkd_boolean(mkd_flag(mkd_get(it, "active")) ||
	                      mkd_flag(mkd_get(app, "active"))));
	mkd_put(it, "hidden",
	        mkd_boolean(
			(!was_running || mkd_flag(mkd_get(it, "hidden"))) &&
			mkd_flag(mkd_get(app, "hidden"))));
	mkd_put(it, "minimized",
	        mkd_boolean(
			(!was_running || mkd_flag(mkd_get(it, "minimized"))) &&
			mkd_flag(mkd_get(app, "minimized"))));
	mkd_put(it, "attention",
	        mkd_boolean(mkd_flag(mkd_get(it, "attention")) ||
	                    mkd_flag(mkd_get(app, "attention"))));
	{
		id cd = mkd_get(app, "onCurrentDesktop");
		int on_cur =
			cd ? mkd_flag(cd) : mkd_flag(mkd_get(app, "active"));

		mkd_put(it, "onCurrentDesktop",
		        mkd_boolean(
				mkd_flag(mkd_get(it, "onCurrentDesktop")) ||
				on_cur));
	}
	badge = string_or_nil(mkd_get(app, "badge"));
	if (mkd_length(badge) && !mkd_get(it, "badge"))
		mkd_put(it, "badge", badge);
}

static void
merge_cached_tiles(id items, id by_url, id cached, int merge_existing)
{
	static const char *const options[4] = { "arrangement", "displayas",
	                                        "showas",
	                                        "preferreditemsize" };
	size_t i, j, n = mkd_count(cached);

	for (i = 0; i < n; i++) {
		id src = mkd_at(cached, i);
		id url = mkd_get(src, "url");
		id existing =
			merge_existing && url ?
				MSG1(id, by_url, "objectForKey:", id, url) :
				0;
		id copy;

		if (existing) {
			if (mkd_flag(mkd_get(src, "persistent")))
				mkd_put(existing, "persistent",
				        mkd_boolean(1));
			for (j = 0; j < 4; j++) {
				id v = mkd_get_string(src, options[j]);
				if (mkd_kind(v, "NSNumber"))
					mkd_put(existing, options[j], v);
			}
			continue;
		}
		copy = mkd_ar(MID(src, "mutableCopy"));
		mkd_put(copy, "pids", mkd_arr());
		if (url)
			mkd_set(by_url, url, copy);
		mkd_add(items, copy);
	}
}

static id
filter_task_items(const struct dock_items *s, id items)
{
	id out = mkd_arr();
	size_t i, n = mkd_count(items);

	for (i = 0; i < n; i++) {
		id it = mkd_at(items, i);
		id role = mkd_get(it, "role");

		if (!string_is(role, CFSTR("application")) ||
		    mkd_flag(mkd_get(it, "persistent"))) {
			mkd_add(out, it);
			continue;
		}
		if (!mkd_flag(mkd_get(it, "running")))
			continue;
		if (s->show_only_current_desktop &&
		    !mkd_flag(mkd_get(it, "onCurrentDesktop")))
			continue;
		if (s->show_only_minimized &&
		    !mkd_flag(mkd_get(it, "minimized")) &&
		    !mkd_flag(mkd_get(it, "hidden")))
			continue;
		mkd_add(out, it);
	}
	return out;
}

/* Finder, the kept and recent applications, running applications, then
 * the right side of the Dock. */
static id
items_snapshot(id self, SEL cmd)
{
	struct dock_items *s = dock_items_data(self);
	id apps, items, by_url, v;
	size_t i, n;

	(void)cmd;
	if (s->prefs_dirty || !s->prefs || !s->cached_pref_apps) {
		id app_by_url = mkd_dict();
		id other_by_url = mkd_dict();
		id apps_cache = mkd_arr();
		id others_cache = mkd_arr();

		mkd_assign(&s->prefs, MID(self, "readPreferences"));
		s->prefs_dirty = 0;
		if (!s->bookmarks)
			s->bookmarks = MC("NSMutableDictionary", "new");
		MV(s->bookmarks, "removeAllObjects");
		insert_item(apps_cache, app_by_url,
		            normalized_url_string(
				    STR("file:///System/Library/CoreServices/"
				        "Finder.app/")),
		            "application", STR("Finder"),
		            STR("com.apple.finder"), 1, 0, STR("finder"));
		merge_tile_rows(
			apps_cache, app_by_url, s->bookmarks,
			array_or_empty(mkd_get(s->prefs, "persistent-apps")),
			0, 1, 0, STR("persistent-apps"));
		v = mkd_get(s->prefs, "show-recents");
		if (!mkd_kind(v, "NSNumber") || mkd_flag(v))
			merge_tile_rows(apps_cache, app_by_url, s->bookmarks,
			                array_or_empty(mkd_get(s->prefs,
			                                       "recent-apps")),
			                0, 0, 1, STR("recent-apps"));
		merge_tile_rows(
			others_cache, other_by_url, s->bookmarks,
			array_or_empty(mkd_get(s->prefs, "persistent-others")),
			1, 1, 0, STR("other"));
		mkd_assign(&s->cached_pref_apps, apps_cache);
		mkd_assign(&s->cached_pref_others, others_cache);
	}
	apps = MID(self, "runningApplications");
	items = mkd_arr();
	by_url = mkd_dict();
	merge_cached_tiles(items, by_url, s->cached_pref_apps, 0);
	n = mkd_count(apps);
	for (i = 0; i < n; i++)
		merge_running_app(items, by_url,
		                  dictionary_or_empty(mkd_at(apps, i)));
	merge_cached_tiles(items, by_url, s->cached_pref_others, 1);
	if (s->show_only_current_desktop || s->show_only_minimized)
		return filter_task_items(s, items);
	return items;
}

static id
items_subscribe(id self, SEL cmd, ChangeHandler handler)
{
	struct dock_items *s = dock_items_data(self);
	id token;
	ChangeHandler copy;

	(void)cmd;
	if (!mkd_mainthread())
		return 0;
	start_observing(self);
	token = MID(MC("NSUUID", "UUID"), "UUIDString");
	if (handler) {
		copy = Block_copy(handler);
		mkd_set(s->subscribers, token, (id)copy);
		Block_release(copy);
		handler(s->items, s->revision);
	}
	return token;
}

/* The app's own menu entries; a slow-free failure retries once on a fresh
 * port. */
static id
items_app_menu_entries(id self, SEL cmd, pid_t pid)
{
	mach_port_t port = mkd_app_menu_port_for_pid(pid);
	CFAbsoluteTime start;
	CFArrayRef entries;

	(void)self;
	(void)cmd;
	if (!port)
		return 0;
	start = CFAbsoluteTimeGetCurrent();
	entries = mkd_app_menu_copy(port, 80);
	if (entries || CFAbsoluteTimeGetCurrent() - start >= 0.05)
		return mkd_ar((id)entries);
	mkd_app_menu_invalidate_pid(pid);
	port = mkd_app_menu_port_for_pid(pid);
	if (!port)
		return mkd_ar(0);
	return mkd_ar((id)mkd_app_menu_copy(port, 80));
}

static id
items_fallback_windows(id self, SEL cmd, pid_t pid, BOOL active)
{
	struct dock_items *s = dock_items_data(self);
	struct mkd_app_window windows[MAX_WINDOWS];
	CFArrayRef snap = NULL;
	size_t n, i;
	id list = mkd_arr(), e;

	(void)cmd;
	(void)active;
	if (s && s->cg_windows_scoped) {
		if (!s->cg_windows_snap)
			s->cg_windows_snap = copy_cg_windows();
		snap = s->cg_windows_snap;
	}
	n = app_window_list(pid, snap, windows, MAX_WINDOWS);
	for (i = 0; i < n && i < MAX_WINDOWS; i++) {
		e = mkd_dict();
		mkd_put(e, "wid", mkd_num_u(windows[i].wid));
		mkd_put(e, "space", mkd_u64(windows[i].space_id));
		mkd_put(e, "minimized", mkd_boolean(windows[i].minimized));
		mkd_put(e, "active", mkd_boolean(windows[i].active));
		mkd_put(e, "title", STR(windows[i].title));
		mkd_add(list, e);
	}
	return list;
}

void
mkd_dock_items_trim_caches(void)
{
	CFArrayRef pre = NULL;

	pthread_mutex_lock(&pre_run_lock);
	pre = pre_run_apps;
	pre_run_apps = NULL;
	pthread_mutex_unlock(&pre_run_lock);
	if (pre)
		CFRelease(pre);
	mkd_dock_menu_icons_trim();
	mkd_dock_recent_trim();
}

static id
items_recent_documents(id self, SEL cmd, id bundle)
{
	(void)self;
	(void)cmd;
	return mkd_dock_recent_documents(bundle);
}

static id
items_plugin_items(id self, SEL cmd, id app)
{
	(void)self;
	(void)cmd;
	return mkd_dock_plugin_items(app);
}

static BOOL
items_is_pid_unresponsive(id self, SEL cmd, pid_t pid)
{
	(void)self;
	(void)cmd;
	return is_app_unresponsive(pid) != 0;
}

static BOOL
items_opens_at_login(id self, SEL cmd, id app)
{
	(void)self;
	(void)cmd;
	return mkd_dock_login_item(app, 0, 0) != 0;
}

/* +1; cached while observing, until Spaces or screens change. */
static CFArrayRef
items_copy_managed_display_spaces(id self, SEL cmd)
{
	struct dock_items *s = dock_items_data(self);

	(void)cmd;
	if (!s->started)
		return copy_display_spaces();
	if (!s->cached_spaces)
		s->cached_spaces = copy_display_spaces();
	if (!s->cached_spaces)
		return 0;
	return (CFArrayRef)CFRetain(s->cached_spaces);
}

/* The item's URL, fast-pathing an existing cached file path before
 * resolving its Dock bookmark. */
id
item_url(struct dock_items *s, id item)
{
	id ident = mkd_get(item, "id"), cached, path, bookmarked = 0;

	cached = url_from_string(mkd_get(item, "url"));
	if (cached && MB(cached, "isFileURL") &&
	    (path = MID(cached, "path")) && mkd_length(path) &&
	    access(mkd_fsrep(path), F_OK) == 0)
		return cached;
	if (s->bookmarks && ident)
		bookmarked = normalized_url(mkd_dock_resolve_bookmark(
			MSG1(id, s->bookmarks, "objectForKey:", id, ident)));
	return bookmarked ? url_from_string(bookmarked) : cached;
}

static void
items_unsubscribe(id self, SEL cmd, id token)
{
	struct dock_items *s = dock_items_data(self);
	mkd_wbox pending;

	(void)cmd;
	if (!mkd_mainthread()) {
		pending = (mkd_wbox)token;
		on_main(s->weak, ^(id o) {
		  MV1(o, "unsubscribe:", id, (id)pending);
		});
		return;
	}
	if (token)
		mkd_del(s->subscribers, token);
	if (!s->manual && !mkd_count(s->subscribers))
		stop_observing(self, 1);
}

/* Why item cannot be opened or revealed, or 0 with its URL in url. */
static int
perform_error(struct dock_items *s, MKDDockAction action, id item, id role,
              id *url)
{
	if (action < MKDDockActionOpen ||
	    action > MKDDockActionToggleMinimized)
		return PERFORM_UNSUPPORTED;
	if (!item || string_is(role, CFSTR("spacer")))
		return PERFORM_UNAVAILABLE;
	if (action == MKDDockActionClose ||
	    action == MKDDockActionToggleMinimized) {
		*url = item_url(s, item);
		return 0;
	}
	if (!(*url = item_url(s, item)))
		return PERFORM_NO_URL;
	if (action == MKDDockActionReveal && !MB(*url, "isFileURL"))
		return PERFORM_NOT_FILE;
	return 0;
}

static void
items_act_on_pids(id item, int mode)
{
	id pids = array_or_empty(mkd_get(item, "pids"));
	size_t i, n = mkd_count(pids);

	for (i = 0; i < n; i++) {
		pid_t pid = MSG(int, mkd_at(pids, i), "intValue");
		id proc;

		if (pid <= 0)
			continue;
		proc = MSG1(id, CLS("NSRunningApplication"),
		            "runningApplicationWithProcessIdentifier:", pid_t,
		            pid);
		if (!proc || MB(proc, "isTerminated"))
			continue;
		if (mode == 0) {
			if (!string_is(MID(proc, "bundleIdentifier"),
			               CFSTR("com.apple.finder")))
				MB(proc, "terminate");
		} else if (mode == 1) {
			MB(proc, "hide");
		} else {
			MB(proc, "unhide");
			MSG1(BOOL, proc, "activateWithOptions:", size_t, 2UL);
		}
	}
}

static void
report_perform_error(ErrorHandler done, int code)
{
	static const char *const messages[4] = {
		"Panel target is unavailable",
		"Panel target has no resolved URL", "Unsupported panel action",
		"Only file targets can be revealed in Finder"
	};
	id info;

	if (!done)
		return;
	info = mkd_dict();
	mkd_set(info, NSLocalizedDescriptionKey, STR(messages[code - 1]));
	done(MSG3(id, CLS("NSError"), "errorWithDomain:code:userInfo:", id,
	          STR("makde.panel"), long, (long)code, id, info));
}

/* The panel's environment for launched apps, without MKD_ variables and
 * with ELECTRON_RUN_AS_NODE emptied. */
static void
set_launch_environment(id cfg)
{
	id env, copy, keys, key;
	const char *name;
	size_t i, n;

	env = MID(MC("NSProcessInfo", "processInfo"), "environment");
	if (env)
		copy = MID(env, "mutableCopy");
	else
		copy = MC("NSMutableDictionary", "new");
	if ((keys = env ? MID(copy, "allKeys") : 0)) {
		n = mkd_count(keys);
		for (i = 0; i < n; i++) {
			if ((key = mkd_at(keys, i)) &&
			    (name = mkd_cstr(key)) &&
			    !strncmp(name, "MKD_", sizeof("MKD_") - 1))
				MV1(copy, "removeObjectForKey:", id, key);
		}
	}
	mkd_put(copy, "ELECTRON_RUN_AS_NODE", STR(""));
	MV1(cfg, "setEnvironment:", id, copy);
	CFRelease(copy);
}

/* When the Dock is not running and a visible running app has windows only
 * on other Spaces, the pid to give a window after opening it. */
static pid_t
window_fallback_pid(id item)
{
	int dock_running, state;
	id pids;
	size_t i, n;
	pid_t pid, fallback = 0;
	CFArrayRef windows;

	dock_running =
		mkd_count(MSG1(id, CLS("NSRunningApplication"),
		               "runningApplicationsWithBundleIdentifier:", id,
		               STR("com.apple.dock"))) > 0;
	pids = array_or_empty(mkd_get(item, "pids"));
	n = mkd_count(pids);
	if (dock_running || !n)
		return 0;
	if (!(windows = copy_cg_windows()))
		return 0;
	for (i = 0; i < n; i++) {
		pid = MSG(int, mkd_at(pids, i), "intValue");
		if (pid <= 0)
			continue;
		state = app_window_state_in(windows, pid);
		if (state == WINDOWS_ON_SCREEN) {
			CFRelease(windows);
			return 0;
		}
		if (!fallback && state == WINDOWS_ON_OTHER_SPACE)
			fallback = pid;
	}
	CFRelease(windows);
	return fallback;
}

void
items_perform_action(id self, SEL cmd, MKDDockAction action, id ident,
                     ErrorHandler done)
{
	struct dock_items *s = dock_items_data(self);
	id item, role, url = 0, cfg;
	pid_t fallback = 0;
	int error, is_app;
	ErrorHandler done_copy;
	void (^finished)(id, id);

	(void)cmd;
	if (!mkd_mainthread()) {
		id ident_copy = mkd_copy(ident);
		ErrorHandler pending = done ? Block_copy(done) : 0;
		mkd_wbox w = s->weak;

		dispatch_async(dispatch_get_main_queue(), ^{
		  id o = mkd_wbox_load(w);

		  if (o) {
			  items_perform_action(o, 0, action, ident_copy,
				               pending);
			  CFRelease(o);
		  } else if (pending) {
			  pending(0);
		  }
		  if (pending)
			  Block_release(pending);
		  mkd_rel(ident_copy);
		});
		return;
	}
	item = item_by_id(self, ident);
	role = item ? mkd_get(item, "role") : 0;
	if ((error = perform_error(s, action, item, role, &url))) {
		report_perform_error(done, error);
		return;
	}
	if (action == MKDDockActionReveal) {
		MV1(self, "revealURL:", id, url);
		if (done)
			done(0);
		return;
	}
	is_app = string_is(role, CFSTR("application"));
	if (action == MKDDockActionClose) {
		if (is_app && mkd_flag(mkd_get(item, "running")))
			items_act_on_pids(item, 0);
		if (done)
			done(0);
		return;
	}
	if (action == MKDDockActionToggleMinimized) {
		if (!is_app || !mkd_flag(mkd_get(item, "running"))) {
			if (done)
				done(0);
			return;
		}
		if (!mkd_flag(mkd_get(item, "hidden")) &&
		    !mkd_flag(mkd_get(item, "minimized"))) {
			items_act_on_pids(item, 1);
			if (done)
				done(0);
			return;
		}
		items_act_on_pids(item, 2);
		if (!url) {
			if (done)
				done(0);
			return;
		}
	}
	cfg = MC("NSWorkspaceOpenConfiguration", "configuration");
	set_launch_environment(cfg);
	MV1(cfg, "setCreatesNewApplicationInstance:", BOOL,
	    action == MKDDockActionNewInstance ? YES : NO);
	done_copy = done ? Block_copy(done) : 0;
	if (is_app) {
		MV1(cfg, "setAllowsRunningApplicationSubstitution:", BOOL, NO);
		if (action != MKDDockActionNewInstance &&
		    mkd_flag(mkd_get(item, "running")) &&
		    !mkd_flag(mkd_get(item, "hidden")))
			fallback = window_fallback_pid(item);
	}
	finished = ^(id app, id err) {
	  pid_t target = app ? MSG(pid_t, app, "processIdentifier") : fallback;

	  if (!err && fallback > 0 && target > 0)
		  dispatch_async(dispatch_get_global_queue(
					 QOS_CLASS_USER_INITIATED, 0),
			         ^{
				   present_window(target);
				 });
	  if (err)
		  CFRetain(err);
	  dispatch_async(dispatch_get_main_queue(), ^{
	    if (done_copy) {
		    done_copy(err);
		    Block_release(done_copy);
	    }
	    mkd_rel(err);
	  });
	};
	open_url_ws(is_app, url, cfg, finished);
}

Class
mkd_dock_items_class(void)
{
	static const struct mkd_method_desc methods[] = {
		{ "init", (IMP)items_init, "@@:" },
		{ "items", (IMP)items_items, "@@:" },
		{ "activeApplication", (IMP)items_active_application, "@@:" },
		{ "revision", (IMP)items_revision, "Q@:" },
		{ "currentModifierFlags", (IMP)items_current_modifier_flags,
		  "Q@:" },
		{ "readPreferences", (IMP)items_read_preferences, "@@:" },
		{ "runningApplications", (IMP)items_running_applications,
		  "@@:" },
		{ "snapshot", (IMP)items_snapshot, "@@:" },
		{ "dealloc", (IMP)items_dealloc, "v@:" },
		{ "refresh", (IMP)items_refresh, "v@:" },
		{ "setShowOnlyCurrentDesktop:",
		  (IMP)items_set_show_only_current_desktop, "v@:B" },
		{ "setShowOnlyMinimized:", (IMP)items_set_show_only_minimized,
		  "v@:B" },
		{ "start", (IMP)items_start, "v@:" },
		{ "stop", (IMP)items_stop, "v@:" },
		{ "subscribe:", (IMP)items_subscribe, "@@:@?" },
		{ "appMenuEntriesForPID:", (IMP)items_app_menu_entries,
		  "@@:i" },
		{ "fallbackWindowsForPID:active:", (IMP)items_fallback_windows,
		  "@@:iB" },
		{ "isPIDUnresponsive:", (IMP)items_is_pid_unresponsive,
		  "B@:i" },
		{ "recentDocumentsForBundle:", (IMP)items_recent_documents,
		  "@@:@" },
		{ "pluginItemsForURL:", (IMP)items_plugin_items, "@@:@" },
		{ "opensAtLoginForURL:", (IMP)items_opens_at_login, "B@:@" },
		{ "copyManagedDisplaySpaces",
		  (IMP)items_copy_managed_display_spaces, "^{__CFArray=}@:" },
		{ "spaceBindingForBundle:", (IMP)items_space_binding, "@@:@" },
		{ "contextMenuForItem:", (IMP)items_context_menu_for_item,
		  "@@:@" },
		{ "visibleOtherApplicationCountForItem:",
		  (IMP)items_visible_other_count, "Q@:@" },
		{ "performAppMenuPID:command:tag:modifiers:display:title:",
		  (IMP)items_perform_app_menu, "v@:iIQIi@" },
		{ "focusWindowPID:wid:", (IMP)items_focus_window, "v@:iI" },
		{ "setOtherOption:value:forURL:", (IMP)items_set_other_option,
		  "v@:@@@" },
		{ "setSpaceBinding:forBundle:pids:",
		  (IMP)items_set_space_binding, "v@:@@@" },
		{ "setKept:forURL:bundle:label:", (IMP)items_set_kept,
		  "v@:B@@@" },
		{ "setOpensAtLogin:forURL:", (IMP)items_set_opens_at_login,
		  "v@:B@" },
		{ "unsubscribe:", (IMP)items_unsubscribe, "v@:@" },
		{ "removeOtherURL:", (IMP)items_remove_other_url, "v@:@" },
		{ "hideOthersKeepingPIDs:", (IMP)items_hide_others, "v@:@" },
		{ "revealURL:", (IMP)items_reveal_url, "v@:@" },
		{ "appMenuAction:", (IMP)items_app_menu_action, "v@:@" },
		{ "contextAction:", (IMP)items_context_action, "v@:@" },
		{ "relaunchFinderPID:", (IMP)items_relaunch_finder, "v@:i" },
		{ "forceQuitPID:", (IMP)items_force_quit, "v@:i" },
		{ "showAllWindowsForApp:", (IMP)items_show_all_windows,
		  "v@:@" },
		{ "contextMenuForItem:displayID:", (IMP)items_context_menu,
		  "@@:@I" },
		{ "performAction:item:completion:", (IMP)items_perform_action,
		  "v@:Q@@?" }
	};

	if (!dock_items_type)
		dock_items_type = mkd_define_class(
			"NSObject", "MKDDockItems", sizeof(struct dock_items),
			methods, sizeof(methods) / sizeof(*methods),
			&dock_items_offset);
	return dock_items_type;
}

id
mkd_dock_items_create(void)
{
	return mkd_ar(MID(MID((id)mkd_dock_items_class(), "alloc"), "init"));
}
