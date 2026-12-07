#include <ApplicationServices/ApplicationServices.h>
#include <Block.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <objc/message.h>
#include <objc/runtime.h>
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
#include "../objc-class.h"
#include "../objc.h"
#include "app-activate.h"
#include "app-windows.h"
#include "dock-options.h"
#include "dock-spaces.h"
#include "launch-environment.h"
#include "task-model.h"
#include "dock-items.h"

#define MSG5(R, o, s, T1, a1, T2, a2, T3, a3, T4, a4, T5, a5) \
        ((R (*)(id, SEL, T1, T2, T3, T4, T5))objc_msgSend)(   \
                (id)(o), sel_registerName(s), (a1), (a2), (a3), (a4), (a5))
#define MSG6(R, o, s, T1, a1, T2, a2, T3, a3, T4, a4, T5, a5, T6, a6)       \
        ((R (*)(id, SEL, T1, T2, T3, T4, T5, T6))objc_msgSend)(             \
                (id)(o), sel_registerName(s), (a1), (a2), (a3), (a4), (a5), \
                (a6))

enum {
	MOD_SHIFT = 1UL << 17,
	MOD_CONTROL = 1UL << 18,
	MOD_OPTION = 1UL << 19,
	MOD_COMMAND = 1UL << 20
};

extern id objc_initWeak(id *location, id val);
extern void objc_destroyWeak(id *location);

extern id NSHomeDirectory(void);
extern id NSFileTypeForHFSTypeCode(uint32_t hfs_code);
extern const double NSFontWeightBold;
extern id NSLocalizedDescriptionKey;
extern id NSWorkspaceDidLaunchApplicationNotification;
extern id NSWorkspaceDidTerminateApplicationNotification;
extern id NSWorkspaceDidActivateApplicationNotification;
extern id NSWorkspaceDidDeactivateApplicationNotification;
extern id NSWorkspaceDidHideApplicationNotification;
extern id NSWorkspaceDidUnhideApplicationNotification;

struct items_weak {
	id target;
	unsigned refs;
};

struct dock_items_state {
	id items;
	id workspace_observers;
	id prefs_observer;
	dispatch_source_t prefs_dir;
	struct stat prefs_stat;
	id prefs_path;
	int started;
	int pending;
	int prefs_dirty;
	int bookmarks_dirty;
	int manual_start;
	id subscribers;
	id bookmarks;
	id cached_prefs;
	id resolved_prefs;
	unsigned long revision;
	unsigned long generation;
	id badges;
	struct mak4_task_model_state model_state;
	void (^changed_blk)(id, unsigned long);
	struct items_weak *weak_self;
};

struct obs_data {
	struct items_weak *weak;
	int kind;
};

struct try_hdr {
	const char *where;
};

struct publish_try_ctx {
	struct try_hdr hdr;
	struct dock_items_state *s;
};

struct sched_try_ctx {
	struct try_hdr hdr;
	id owner;
};

struct note_try_ctx {
	struct try_hdr hdr;
	id owner;
	id name;
};

struct vnode_try_ctx {
	struct try_hdr hdr;
	id owner;
};

struct menu_try_ctx {
	struct try_hdr hdr;
	id self;
	id identity;
	CGDirectDisplayID display_id;
	id result;
};

struct sender_try_ctx {
	struct try_hdr hdr;
	id self;
	id sender;
};

struct dispatch_weak_ctx {
	struct items_weak *weak;
	id obj;
	unsigned long generation;
	MAK4DockAction action;
	void (^done)(id);
	pid_t pid;
};

struct vnode_ctx {
	struct items_weak *weak;
	int fd;
};

struct objc_class_stub {
	uintptr_t isa;
	Class (*initializer)(void *, uintptr_t);
};

static Class dock_items_class;
static ptrdiff_t dock_items_offset;
static Class obs_class;
static ptrdiff_t obs_offset;

static struct dock_items_state *
items_state(id self)
{
	return *(struct dock_items_state **)((char *)self + dock_items_offset);
}

static struct obs_data *
obs_state(id self)
{
	return (struct obs_data *)((char *)self + obs_offset);
}

static struct items_weak *
weak_create(id obj)
{
	struct items_weak *w = calloc(1, sizeof(*w));

	if (!w)
		return NULL;
	w->refs = 1;
	objc_initWeak(&w->target, obj);
	return w;
}

static struct items_weak *
weak_retain(struct items_weak *w)
{
	if (w)
		__atomic_add_fetch(&w->refs, 1, __ATOMIC_RELAXED);
	return w;
}

static void
weak_release(struct items_weak *w)
{
	if (!w)
		return;
	if (__atomic_sub_fetch(&w->refs, 1, __ATOMIC_ACQ_REL) == 0) {
		objc_destroyWeak(&w->target);
		free(w);
	}
}

static id
weak_load(struct items_weak *w)
{
	return w ? objc_loadWeakRetained(&w->target) : nil;
}

static void
log_exception(id exc, void *arg)
{
	struct try_hdr *h = arg;
	id reason = exc ? MSG(id, exc, "reason") : nil;
	const char *text =
		reason ? MSG(const char *, reason, "UTF8String") : NULL;

	fprintf(stderr, "Panel exception (%s): %s\n", h->where,
	        text ? text : "unknown");
}

static id
str_val(id v)
{
	id copy;

	if (!mak4_kind(v, "NSString"))
		return nil;
	copy = MSG(id, v, "copy");
	return MSG(id, copy, "autorelease");
}

static id
arr_val(id v)
{
	return mak4_kind(v, "NSArray") ? v : MSG(id, CLS("NSArray"), "array");
}

static id
dict_val(id v)
{
	return mak4_kind(v, "NSDictionary") ?
	               v :
	               MSG(id, CLS("NSDictionary"), "dictionary");
}

static id
normalized_url(id value)
{
	id text = str_val(value), url, scheme, std, path, fu;

	if (!mak4_length(text))
		return nil;
	url = MSG1(id, CLS("NSURL"), "URLWithString:", id, text);
	scheme = url ? MSG(id, url, "scheme") : nil;
	if (!mak4_length(scheme))
		return nil;
	if (MSG(BOOL, url, "isFileURL")) {
		std = MSG(id, url, "URLByStandardizingPath");
		path = std ? MSG(id, std, "path") : nil;
		if (!path)
			return nil;
		fu = MSG2(id, CLS("NSURL"), "fileURLWithPath:isDirectory:", id,
		          path, BOOL, NO);
		return fu ? MSG(id, fu, "absoluteString") : nil;
	}
	return MSG(id, url, "absoluteString");
}

static id
bookmark_target(id bookmark)
{
	CFURLRef resolved;
	id res;

	if (!mak4_kind(bookmark, "NSData"))
		return nil;
	resolved = CFURLCreateByResolvingBookmarkData(
		NULL, (CFDataRef)bookmark,
		kCFURLBookmarkResolutionWithoutUIMask |
			kCFURLBookmarkResolutionWithoutMountingMask,
		NULL, NULL, NULL, NULL);
	if (!resolved)
		return nil;
	res = normalized_url(MSG(id, (id)resolved, "absoluteString"));
	CFRelease(resolved);
	return res;
}

static id
target_url(id data)
{
	id u;

	if ((u = bookmark_target(mak4_get(data, "book"))))
		return u;
	if ((u = normalized_url(mak4_get(dict_val(mak4_get(data, "file-data")),
	                                 "_CFURLString"))))
		return u;
	return normalized_url(
		mak4_get(dict_val(mak4_get(data, "url")), "_CFURLString"));
}

static id
prepared_preferences(id preferences, id bookmarks)
{
	static const CFStringRef regions[3] = { CFSTR("persistent-apps"),
	                                        CFSTR("recent-apps"),
	                                        CFSTR("persistent-others") };
	id prepared, rows, src, row, data, book, url, resolved, fd, copy;
	unsigned long r, i, n;

	prepared = preferences ? MSG(id, preferences, "mutableCopy") :
	                         MSG(id, CLS("NSMutableDictionary"), "new");
	MSG(void, bookmarks, "removeAllObjects");
	for (r = 0; r < 3; r++) {
		rows = MSG(id, CLS("NSMutableArray"), "new");
		src = arr_val(mak4_get_key(preferences, regions[r]));
		n = mak4_count(src);
		for (i = 0; i < n; i++) {
			row = dict_val(mak4_at(src, i));
			data = dict_val(mak4_get(row, "tile-data"));
			book = mak4_get(data, "book");
			if (!mak4_kind(book, "NSData")) {
				MSG1(void, rows, "addObject:", id, row);
				continue;
			}
			url = target_url(data);
			if (url)
				MSG2(void, bookmarks, "setObject:forKey:", id,
				     book, id, url);
			resolved = MSG(id, data, "mutableCopy");
			MSG1(void, resolved, "removeObjectForKey:", id,
			     (id)CFSTR("book"));
			if (url) {
				fd = MSG(id, CLS("NSMutableDictionary"),
				         "new");
				mak4_put(fd, "_CFURLString", url);
				mak4_put(resolved, "file-data", fd);
				CFRelease(fd);
			}
			copy = MSG(id, row, "mutableCopy");
			mak4_put(copy, "tile-data", resolved);
			CFRelease(resolved);
			MSG1(void, rows, "addObject:", id, copy);
			CFRelease(copy);
		}
		MSG2(void, prepared, "setObject:forKey:", id, rows, id,
		     (id)regions[r]);
		CFRelease(rows);
	}
	return MSG(id, prepared, "autorelease");
}

static id
scaled_menu_icon(id source)
{
	id copy;

	if (!source)
		return nil;
	copy = MSG(id, source, "copy");
	MSG1(void, copy, "setSize:", CGSize, CGSizeMake(16.0, 16.0));
	return MSG(id, copy, "autorelease");
}

static void
ensure_menu_item_image_visible(id item)
{
	SEL sel;

	if (!item || !MSG(id, item, "image"))
		return;
	sel = sel_registerName("setPreferredImageVisibility:");
	if (MSG1(BOOL, item, "respondsToSelector:", SEL, sel))
		((void (*)(id, SEL, long))objc_msgSend)(item, sel, 1);
}

static void
ensure_menu_images_visible(id menu)
{
	id arr, item;
	unsigned long i, n;

	if (!menu)
		return;
	arr = MSG(id, menu, "itemArray");
	n = mak4_count(arr);
	for (i = 0; i < n; i++) {
		item = mak4_at(arr, i);
		ensure_menu_item_image_visible(item);
		if (MSG(BOOL, item, "hasSubmenu"))
			ensure_menu_images_visible(MSG(id, item, "submenu"));
	}
}

static id
icon_for_system_type(uint32_t code)
{
	id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	id ft = NSFileTypeForHFSTypeCode(code);

	return ft ? MSG1(id, ws, "iconForFileType:", id, ft) : nil;
}

static id
window_menu_icon(void)
{
	static id icon;
	id img;

	if (!icon &&
	    (img = scaled_menu_icon(icon_for_system_type(0x6777696e))))
		mak4_assign(&icon, img);
	return icon;
}

static id
minimized_diamond_image(void)
{
	static id icon;
	id img;

	if (!icon &&
	    (img = MSG2(id, CLS("NSImage"),
	                "imageWithSystemSymbolName:accessibilityDescription:",
	                id, STR("diamond.fill"), id, STR("Minimized"))))
		mak4_assign(&icon, img);
	return icon;
}

static id
edited_bullet_image(void)
{
	static id icon;
	id dot, cfg, styled;

	if (icon)
		return icon;
	dot = MSG2(id, CLS("NSImage"),
	           "imageWithSystemSymbolName:accessibilityDescription:", id,
	           STR("circle.fill"), id, STR("Edited"));
	if (!dot)
		return nil;
	if (CLS("NSImageSymbolConfiguration") != Nil) {
		cfg = MSG2(id, CLS("NSImageSymbolConfiguration"),
		           "configurationWithPointSize:weight:", double, 6.0,
		           double, NSFontWeightBold);
		styled = cfg ? MSG1(id, dot,
		                    "imageWithSymbolConfiguration:", id, cfg) :
		               nil;
		if (styled)
			dot = styled;
	}
	mak4_assign(&icon, dot);
	return icon;
}

static id
menu_section_header(id title)
{
	id t = title ? title : STR("");
	id item;

	if (MSG1(BOOL, CLS("NSMenuItem"), "respondsToSelector:", SEL,
	         sel_registerName("sectionHeaderWithTitle:")))
		return MSG1(id, CLS("NSMenuItem"),
		            "sectionHeaderWithTitle:", id, t);
	item = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	            "initWithTitle:action:keyEquivalent:", id, t, SEL, NULL,
	            id, STR(""));
	MSG1(void, item, "setEnabled:", BOOL, NO);
	return MSG(id, item, "autorelease");
}

static uint32_t
carbon_modifier_flags(unsigned long flags)
{
	uint32_t carbon = 0;

	if (flags & MOD_COMMAND)
		carbon |= 0x100u;
	if (flags & MOD_SHIFT)
		carbon |= 0x200u;
	if (flags & MOD_OPTION)
		carbon |= 0x800u;
	if (flags & MOD_CONTROL)
		carbon |= 0x1000u;
	return carbon;
}

static int
array_has_window_command(id items)
{
	unsigned long i, n = mak4_count(items);
	id entry, cmd;

	for (i = 0; i < n; i++) {
		entry = mak4_at(items, i);
		if (!mak4_kind(entry, "NSDictionary"))
			continue;
		cmd = mak4_get(entry, "command");
		if (mak4_kind(cmd, "NSNumber") &&
		    MSG(unsigned int, cmd, "unsignedIntValue") == 1)
			return 1;
	}
	return 0;
}

static id
merge_insert(id items, id by_url, id url, const char *role, id label,
             id bundle, int persistent, int recent, id fallback)
{
	id item = url ? MSG1(id, by_url, "objectForKey:", id, url) : nil;

	if (!item) {
		item = MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_put(item, "id", url ? url : fallback);
		mak4_put(item, "role", STR(role));
		mak4_put(item, "label", label ? label : STR(""));
		mak4_put(item, "pids",
		         MSG(id, CLS("NSMutableArray"), "array"));
		mak4_put(item, "running", mak4_boolean(0));
		mak4_put(item, "active", mak4_boolean(0));
		mak4_put(item, "hidden", mak4_boolean(0));
		mak4_put(item, "persistent", mak4_boolean(0));
		mak4_put(item, "recent", mak4_boolean(0));
		if (url) {
			mak4_put(item, "url", url);
			MSG2(void, by_url, "setObject:forKey:", id, item, id,
			     url);
		}
		if (mak4_length(bundle))
			mak4_put(item, "bundleIdentifier", bundle);
		MSG1(void, items, "addObject:", id, item);
		CFRelease(item);
	}
	if (persistent)
		mak4_put(item, "persistent", mak4_boolean(1));
	if (recent)
		mak4_put(item, "recent", mak4_boolean(1));
	return item;
}

static id
fmt_spacer_id(CFStringRef prefix, id guid, unsigned long index)
{
	CFStringRef s;
	id id_obj =
		guid ? guid :
		       MSG1(id, CLS("NSNumber"),
		            "numberWithUnsignedLong:", unsigned long, index);

	s = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@:spacer:%@"), prefix,
	                             (CFStringRef)id_obj);
	return s ? MSG(id, (id)s, "autorelease") : STR("");
}

static id
fmt_bundle_id(id bundle)
{
	CFStringRef s = CFStringCreateWithFormat(
		NULL, NULL, CFSTR("bundle:%@"),
		bundle ? (CFStringRef)bundle : CFSTR(""));

	return s ? MSG(id, (id)s, "autorelease") : STR("bundle:");
}

id
mak4_dock_merge(id preferences, id applications)
{
	static const CFStringRef app_regions[2] = { CFSTR("persistent-apps"),
	                                            CFSTR("recent-apps") };
	static const char *const stack_keys[4] = { "arrangement", "displayas",
	                                           "showas",
	                                           "preferreditemsize" };
	id items = MSG(id, CLS("NSMutableArray"), "new");
	id by_url = MSG(id, CLS("NSMutableDictionary"), "new");
	id show_recents, src, row, data, type, url, bundle, app, pid, item;
	id cand, cbid, pids, badge, snapshot, copy, pcopy, lbl, val;
	unsigned long r, i, j, n, m;
	int was_running;
	const char *role;

	merge_insert(
		items, by_url,
		normalized_url(STR(
			"file:///System/Library/CoreServices/Finder.app/")),
		"application", STR("Finder"), STR("com.apple.finder"), 1, 0,
		STR("finder"));
	for (r = 0; r < 2; r++) {
		if (r == 1) {
			show_recents = mak4_get(preferences, "show-recents");
			if (mak4_kind(show_recents, "NSNumber") &&
			    !mak4_flag(show_recents))
				continue;
		}
		src = arr_val(mak4_get_key(preferences, app_regions[r]));
		n = mak4_count(src);
		for (i = 0; i < n; i++) {
			row = dict_val(mak4_at(src, i));
			data = dict_val(mak4_get(row, "tile-data"));
			type = str_val(mak4_get(row, "tile-type"));
			if (!type || !MSG1(BOOL, type, "isEqual:", id,
			                   (id)CFSTR("trash-tile"))) {
				url = target_url(data);
				bundle = str_val(
					mak4_get(data, "bundle-identifier"));
				if (type &&
				    (MSG1(BOOL, type, "isEqual:", id,
				          (id)CFSTR("spacer-tile")) ||
				     MSG1(BOOL, type, "isEqual:", id,
				          (id)CFSTR("small-spacer-tile"))))
					merge_insert(
						items, by_url, nil, "spacer",
						STR(""), nil, r == 0, 0,
						fmt_spacer_id(
							app_regions[r],
							mak4_get(row, "GUID"),
							i));
				else if (url || mak4_length(bundle))
					merge_insert(
						items, by_url, url,
						"application",
						str_val(mak4_get(
							data, "file-label")),
						bundle, r == 0, r == 1,
						fmt_bundle_id(bundle));
			}
		}
	}
	n = mak4_count(applications);
	for (i = 0; i < n; i++) {
		app = dict_val(mak4_at(applications, i));
		url = normalized_url(mak4_get(app, "url"));
		bundle = str_val(mak4_get(app, "bundleIdentifier"));
		pid = mak4_get(app, "pid");
		if (!mak4_kind(pid, "NSNumber") ||
		    MSG(int, pid, "intValue") <= 0 ||
		    (!url && !mak4_length(bundle)))
			continue;
		item = url ? MSG1(id, by_url, "objectForKey:", id, url) : nil;
		if (!url) {
			m = mak4_count(items);
			for (j = 0; j < m; j++) {
				cand = mak4_at(items, j);
				cbid = mak4_get(cand, "bundleIdentifier");
				if (cbid &&
				    MSG1(BOOL, cbid, "isEqual:", id, bundle)) {
					if (item) {
						item = nil;
						break;
					}
					item = cand;
				}
			}
		}
		if (!item)
			item = merge_insert(items, by_url, url, "application",
			                    str_val(mak4_get(app, "label")),
			                    bundle, 0, 0,
			                    fmt_bundle_id(bundle));
		pids = mak4_get(item, "pids");
		if (!MSG1(BOOL, pids, "containsObject:", id, pid))
			MSG1(void, pids, "addObject:", id, pid);
		was_running = mak4_flag(mak4_get(item, "running"));
		mak4_put(item, "running", mak4_boolean(1));
		mak4_put(item, "active",
		         mak4_boolean(mak4_flag(mak4_get(item, "active")) ||
		                      mak4_flag(mak4_get(app, "active"))));
		mak4_put(item, "hidden",
		         mak4_boolean((!was_running ||
		                       mak4_flag(mak4_get(item, "hidden"))) &&
		                      mak4_flag(mak4_get(app, "hidden"))));
		badge = str_val(mak4_get(app, "badge"));
		if (mak4_length(badge) && !mak4_get(item, "badge"))
			mak4_put(item, "badge", badge);
	}
	src = arr_val(mak4_get(preferences, "persistent-others"));
	n = mak4_count(src);
	for (i = 0; i < n; i++) {
		row = dict_val(mak4_at(src, i));
		data = dict_val(mak4_get(row, "tile-data"));
		type = str_val(mak4_get(row, "tile-type"));
		url = target_url(data);
		if (type &&
		    MSG1(BOOL, type, "isEqual:", id, (id)CFSTR("trash-tile")))
			continue;
		if (type && (MSG1(BOOL, type, "isEqual:", id,
		                  (id)CFSTR("spacer-tile")) ||
		             MSG1(BOOL, type, "isEqual:", id,
		                  (id)CFSTR("small-spacer-tile")))) {
			merge_insert(items, by_url, nil, "spacer", STR(""),
			             nil, 1, 0,
			             fmt_spacer_id(CFSTR("other"),
			                           mak4_get(row, "GUID"), i));
		} else if (url) {
			if (type && MSG1(BOOL, type, "isEqual:", id,
			                 (id)CFSTR("directory-tile")))
				role = "directory";
			else if (type && MSG1(BOOL, type, "isEqual:", id,
			                      (id)CFSTR("url-tile")))
				role = "url";
			else
				role = "file";
			lbl = str_val(mak4_get(data, "file-label"));
			if (!lbl)
				lbl = str_val(mak4_get(data, "label"));
			item = merge_insert(items, by_url, url, role, lbl, nil,
			                    1, 0, STR(""));
			for (j = 0; j < 4; j++) {
				val = mak4_get_string(data, stack_keys[j]);
				if (mak4_kind(val, "NSNumber"))
					mak4_put(item, stack_keys[j], val);
			}
		}
	}
	snapshot = MSG(id, CLS("NSMutableArray"), "new");
	n = mak4_count(items);
	for (i = 0; i < n; i++) {
		item = mak4_at(items, i);
		pcopy = MSG(id, mak4_get(item, "pids"), "copy");
		mak4_put(item, "pids", pcopy);
		CFRelease(pcopy);
		copy = MSG(id, item, "copy");
		MSG1(void, snapshot, "addObject:", id, copy);
		CFRelease(copy);
	}
	copy = MSG(id, snapshot, "copy");
	CFRelease(snapshot);
	CFRelease(by_url);
	CFRelease(items);
	return MSG(id, copy, "autorelease");
}

id
mak4_dock_preferences(void)
{
	CFStringRef raw_keys[4] = { CFSTR("persistent-apps"),
	                            CFSTR("persistent-others"),
	                            CFSTR("recent-apps"),
	                            CFSTR("show-recents") };
	CFArrayRef keys;
	CFDictionaryRef prefs;

	CFPreferencesSynchronize(CFSTR("com.apple.dock"),
	                         kCFPreferencesCurrentUser,
	                         kCFPreferencesAnyHost);
	keys = CFArrayCreate(NULL, (const void **)raw_keys, 4,
	                     &kCFTypeArrayCallBacks);
	prefs = keys ? CFPreferencesCopyMultiple(keys, CFSTR("com.apple.dock"),
	                                         kCFPreferencesCurrentUser,
	                                         kCFPreferencesAnyHost) :
	               NULL;
	if (keys)
		CFRelease(keys);
	return prefs ? MSG(id, (id)prefs, "autorelease") :
	               MSG(id, CLS("NSDictionary"), "dictionary");
}

static long
compare_app_pid(id a, id b, void *ctx)
{
	int pa = MSG(int, mak4_get(a, "pid"), "intValue");
	int pb = MSG(int, mak4_get(b, "pid"), "intValue");

	(void)ctx;
	return (pa > pb) - (pa < pb);
}

id
mak4_dock_applications(void)
{
	id apps = MSG(id, CLS("NSMutableArray"), "new");
	id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	id front = MSG(id, ws, "frontmostApplication");
	pid_t active = front ? MSG(pid_t, front, "processIdentifier") : 0;
	id running = MSG(id, ws, "runningApplications");
	id app, record, name, burl, bid;
	pid_t pid;
	unsigned long i, n = mak4_count(running);

	for (i = 0; i < n; i++) {
		app = mak4_at(running, i);
		if (MSG(long, app, "activationPolicy") != 0 ||
		    MSG(BOOL, app, "isTerminated"))
			continue;
		pid = MSG(pid_t, app, "processIdentifier");
		name = MSG(id, app, "localizedName");
		record = MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_put(
			record, "pid",
			MSG1(id, CLS("NSNumber"), "numberWithInt:", int, pid));
		mak4_put(record, "label", name ? name : STR(""));
		mak4_put(record, "active", mak4_boolean(pid == active));
		mak4_put(record, "hidden",
		         mak4_boolean(MSG(BOOL, app, "isHidden")));
		if ((burl = MSG(id, app, "bundleURL")))
			mak4_put(record, "url",
			         MSG(id, burl, "absoluteString"));
		if ((bid = MSG(id, app, "bundleIdentifier")))
			mak4_put(record, "bundleIdentifier", bid);
		MSG1(void, apps, "addObject:", id, record);
		CFRelease(record);
	}
	MSG2(void, apps,
	     "sortUsingFunction:context:", long (*)(id, id, void *),
	     compare_app_pid, void *, NULL);
	return MSG(id, apps, "autorelease");
}

/* Forward declarations for internal dispatch helpers */
static void di_remove_observers(id self, SEL cmd);
static void di_set_badges(id self, SEL cmd, id badges);
static void di_publish(id self, SEL cmd);
static void di_unsubscribe(id self, SEL cmd, id token);
static void di_end_observing(id self, SEL cmd);
static void di_perform_action(id self, SEL cmd, MAK4DockAction action,
                              id identity, void (^completion)(id));

static void
obs_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct obs_data *d = obs_state(self);

	weak_release(d->weak);
	d->weak = NULL;
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static void
workspace_note_try(void *arg)
{
	struct note_try_ctx *c = arg;
	struct dock_items_state *s = items_state(c->owner);

	if (c->name && (MSG1(BOOL, c->name, "isEqual:", id,
	                     NSWorkspaceDidLaunchApplicationNotification) ||
	                MSG1(BOOL, c->name, "isEqual:", id,
	                     NSWorkspaceDidTerminateApplicationNotification)))
		s->bookmarks_dirty = 1;
	mak4_task_model_notice(&s->model_state, c->name);
	MSG(void, c->owner, "schedule");
}

static void
pref_note_try(void *arg)
{
	struct note_try_ctx *c = arg;

	MSG(void, c->owner, "preferencesChanged");
}

static void
deliver_note_main(void *arg)
{
	struct dispatch_weak_ctx *c = arg;
	id owner = weak_load(c->weak);
	struct note_try_ctx tc;

	if (owner) {
		tc.hdr.where = c->action ? "dock pref observer" :
		                           "workspace observer";
		tc.owner = owner;
		tc.name = c->obj;
		mak4_try_catch(c->action ? pref_note_try : workspace_note_try,
		               &tc, log_exception);
		CFRelease(owner);
	}
	if (c->obj)
		CFRelease(c->obj);
	weak_release(c->weak);
	free(c);
}

static void
obs_handle(id self, SEL cmd, id note)
{
	struct obs_data *d = obs_state(self);
	struct dispatch_weak_ctx *c;
	struct note_try_ctx tc;
	id name = note ? MSG(id, note, "name") : nil;
	id owner;

	(void)cmd;
	if (!mak4_mainthread()) {
		if (!(c = calloc(1, sizeof(*c))))
			return;
		c->weak = weak_retain(d->weak);
		c->action = (MAK4DockAction)d->kind;
		if (name) {
			CFRetain(name);
			c->obj = name;
		}
		dispatch_async_f(dispatch_get_main_queue(), c,
		                 deliver_note_main);
		return;
	}
	if (!(owner = weak_load(d->weak)))
		return;
	tc.hdr.where = d->kind ? "dock pref observer" : "workspace observer";
	tc.owner = owner;
	tc.name = name;
	mak4_try_catch(d->kind ? pref_note_try : workspace_note_try, &tc,
	               log_exception);
	CFRelease(owner);
}

static Class
ensure_obs_class(void)
{
	Class type;

	if (obs_class)
		return obs_class;
	type = mak4_class_allocate(objc_getClass("NSObject"), "MAK4DockObs_",
	                           &obs_class);
	if (!type)
		return Nil;
	if (!mak4_class_ivar(type, "data", sizeof(struct obs_data),
	                     "{Mak4DockObs=}") ||
	    !mak4_class_method(type, "dealloc", (IMP)obs_dealloc, NULL) ||
	    !mak4_class_method(type, "handle:", (IMP)obs_handle, "v@:@")) {
		objc_disposeClassPair(type);
		return Nil;
	}
	objc_registerClassPair(type);
	obs_offset = ivar_getOffset(class_getInstanceVariable(type, "data"));
	obs_class = type;
	return type;
}

static id
obs_create(struct items_weak *w, int kind)
{
	Class cls = ensure_obs_class();
	id obj;
	struct obs_data *d;

	if (!cls || !(obj = MSG(id, MSG(id, (id)cls, "alloc"), "init")))
		return nil;
	d = obs_state(obj);
	d->weak = weak_retain(w);
	d->kind = kind;
	return obj;
}

static id
di_init(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct dock_items_state *s;

	self = ((id (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super,
	                                                             cmd);
	if (!self)
		return nil;
	if (!(s = calloc(1, sizeof(*s)))) {
		CFRelease(self);
		return nil;
	}
	*(struct dock_items_state **)((char *)self + dock_items_offset) = s;
	mak4_assign(&s->items, MSG(id, CLS("NSArray"), "array"));
	s->subscribers = MSG(id, CLS("NSMutableDictionary"), "new");
	s->weak_self = weak_create(self);
	return self;
}

static void
di_dealloc(id self, SEL cmd)
{
	struct objc_super super = { self, objc_getClass("NSObject") };
	struct dock_items_state *s = items_state(self);

	if (s) {
		di_remove_observers(self, NULL);
		mak4_assign(&s->items, nil);
		mak4_assign(&s->prefs_path, nil);
		mak4_assign(&s->subscribers, nil);
		mak4_assign(&s->bookmarks, nil);
		mak4_assign(&s->cached_prefs, nil);
		mak4_assign(&s->resolved_prefs, nil);
		mak4_assign(&s->badges, nil);
		if (s->changed_blk)
			Block_release(s->changed_blk);
		weak_release(s->weak_self);
		free(s);
		*(struct dock_items_state **)((char *)self +
		                              dock_items_offset) = NULL;
	}
	((void (*)(struct objc_super *, SEL))objc_msgSendSuper)(&super, cmd);
}

static id
di_items(id self, SEL cmd)
{
	(void)cmd;
	return items_state(self)->items;
}

static unsigned long
di_revision(id self, SEL cmd)
{
	(void)cmd;
	return items_state(self)->revision;
}

static id
di_read_preferences(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return mak4_dock_preferences();
}

static id
di_running_applications(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return mak4_dock_applications();
}

static id
di_active_application(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	           "frontmostApplication");
}

static id
di_badges(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);

	(void)cmd;
	return s->badges ? s->badges :
	                   MSG(id, CLS("NSDictionary"), "dictionary");
}

static void (^di_changed(id self, SEL cmd))(id, unsigned long)
{
	(void)cmd;
	return items_state(self)->changed_blk;
}

static void
di_set_changed(id self, SEL cmd, void (^blk)(id, unsigned long))
{
	struct dock_items_state *s = items_state(self);
	void (^copy)(id, unsigned long) = blk ? Block_copy(blk) : NULL;

	(void)cmd;
	if (s->changed_blk)
		Block_release(s->changed_blk);
	s->changed_blk = copy;
}

static id
di_item_with_id(id self, SEL cmd, id identity)
{
	struct dock_items_state *s = items_state(self);
	unsigned long i, n = mak4_count(s->items);
	id c, cid;

	(void)cmd;
	if (!identity)
		return nil;
	for (i = 0; i < n; i++) {
		c = mak4_at(s->items, i);
		cid = mak4_get(c, "id");
		if (cid && MSG1(BOOL, cid, "isEqual:", id, identity))
			return c;
	}
	return nil;
}

static id
di_snapshot(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);
	id applications, badged, app, badge, copy, res;
	unsigned long i, n;

	(void)cmd;
	if (s->prefs_dirty || !s->cached_prefs) {
		mak4_assign(&s->cached_prefs,
		            MSG(id, self, "readPreferences"));
		s->prefs_dirty = 0;
		s->bookmarks_dirty = 1;
	}
	if (s->bookmarks_dirty || !s->resolved_prefs) {
		if (!s->bookmarks)
			s->bookmarks =
				MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_assign(
			&s->resolved_prefs,
			prepared_preferences(s->cached_prefs, s->bookmarks));
		s->bookmarks_dirty = 0;
	}
	applications = MSG(id, self, "runningApplications");
	if (mak4_count(s->badges)) {
		n = mak4_count(applications);
		badged = MSG1(id, CLS("NSMutableArray"),
		              "arrayWithCapacity:", unsigned long, n);
		for (i = 0; i < n; i++) {
			app = mak4_at(applications, i);
			badge = MSG1(id, s->badges, "objectForKey:", id,
			             mak4_get(app, "pid"));
			if (!badge) {
				MSG1(void, badged, "addObject:", id, app);
				continue;
			}
			copy = MSG(id, app, "mutableCopy");
			mak4_put(copy, "badge", badge);
			MSG1(void, badged, "addObject:", id, copy);
			CFRelease(copy);
		}
		applications = badged;
	}
	res = mak4_dock_merge(s->resolved_prefs, applications);
	return res;
}

static void
dispatch_set_badges(void *arg)
{
	struct dispatch_weak_ctx *c = arg;
	id owner = weak_load(c->weak);

	if (owner) {
		MSG1(void, owner, "setBadges:", id, c->obj);
		CFRelease(owner);
	}
	if (c->obj)
		CFRelease(c->obj);
	weak_release(c->weak);
	free(c);
}

static void
di_set_badges(id self, SEL cmd, id badges)
{
	struct dock_items_state *s = items_state(self);
	struct dispatch_weak_ctx *c;
	id copy;

	(void)cmd;
	if (!mak4_mainthread()) {
		fprintf(stderr, "Panel: setBadges called off main thread; "
		                "dispatching\n");
		if (!(c = calloc(1, sizeof(*c))))
			return;
		c->weak = weak_retain(s->weak_self);
		c->obj = badges ? MSG(id, badges, "copy") : nil;
		dispatch_async_f(dispatch_get_main_queue(), c,
		                 dispatch_set_badges);
		return;
	}
	if (badges && s->badges &&
	    MSG1(BOOL, badges, "isEqual:", id, s->badges))
		return;
	copy = badges ? MSG(id, badges, "copy") : nil;
	mak4_assign(&s->badges, copy);
	if (copy)
		CFRelease(copy);
	mak4_task_model_changed(&s->model_state);
	MSG(void, self, "schedule");
}

static void
di_refresh(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);

	(void)cmd;
	s->prefs_dirty = 1;
	mak4_task_model_changed(&s->model_state);
	MSG(void, self, "publish");
}

static void
dispatch_publish(void *arg)
{
	struct dispatch_weak_ctx *c = arg;
	id owner = weak_load(c->weak);

	if (owner) {
		MSG(void, owner, "publish");
		CFRelease(owner);
	}
	weak_release(c->weak);
	free(c);
}

static void
publish_notify_try(void *arg)
{
	struct publish_try_ctx *c = arg;
	struct dock_items_state *s = c->s;
	id keys, token;
	void (^cb)(id, unsigned long);
	unsigned long i, n;

	if (s->changed_blk)
		s->changed_blk(s->items, s->revision);
	keys = MSG(id, MSG(id, s->subscribers, "allKeys"), "copy");
	n = mak4_count(keys);
	for (i = 0; i < n; i++) {
		token = mak4_at(keys, i);
		cb = (void (^)(id, unsigned long))MSG1(
			id, s->subscribers, "objectForKey:", id, token);
		if (cb)
			cb(s->items, s->revision);
	}
	CFRelease(keys);
}

static void
di_publish(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);
	struct dispatch_weak_ctx *c;
	struct publish_try_ctx tc;
	id next = nil;

	(void)cmd;
	if (!mak4_mainthread()) {
		fprintf(stderr, "Panel: publish called off main thread; "
		                "dispatching\n");
		if (!(c = calloc(1, sizeof(*c))))
			return;
		c->weak = weak_retain(s->weak_self);
		dispatch_async_f(dispatch_get_main_queue(), c,
		                 dispatch_publish);
		return;
	}
	if (!mak4_task_model_prepare(&s->model_state, self, &next))
		return;
	mak4_assign(&s->items, next);
	++s->revision;
	tc.hdr.where = "dock-items publish";
	tc.s = s;
	mak4_try_catch(publish_notify_try, &tc, log_exception);
}

static void
schedule_publish_try(void *arg)
{
	struct sched_try_ctx *c = arg;

	if (items_state(c->owner)->started)
		MSG(void, c->owner, "publish");
}

static void
dispatch_schedule(void *arg)
{
	struct dispatch_weak_ctx *c = arg;
	id owner = weak_load(c->weak);
	struct dock_items_state *s;
	struct sched_try_ctx tc;

	if (owner) {
		s = items_state(owner);
		if (s->generation == c->generation) {
			s->pending = 0;
			tc.hdr.where = "dock-items schedule";
			tc.owner = owner;
			mak4_try_catch(schedule_publish_try, &tc,
			               log_exception);
		}
		CFRelease(owner);
	}
	weak_release(c->weak);
	free(c);
}

static void
di_schedule(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);
	struct dispatch_weak_ctx *c;

	(void)cmd;
	if (!s->started || s->pending)
		return;
	s->pending = 1;
	if (!(c = calloc(1, sizeof(*c)))) {
		s->pending = 0;
		return;
	}
	c->weak = weak_retain(s->weak_self);
	c->generation = s->generation;
	dispatch_async_f(dispatch_get_main_queue(), c, dispatch_schedule);
}

static void
di_preferences_changed(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);

	(void)cmd;
	s->prefs_dirty = 1;
	mak4_task_model_changed(&s->model_state);
	MSG(void, self, "schedule");
}

static BOOL
di_preferences_file_changed(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);
	struct stat cur;
	const char *path;
	int changed;

	(void)cmd;
	memset(&cur, 0, sizeof(cur));
	path = s->prefs_path ? MSG(const char *, s->prefs_path,
	                           "fileSystemRepresentation") :
	                       NULL;
	if (path)
		stat(path, &cur);
	changed =
		cur.st_ino != s->prefs_stat.st_ino ||
		cur.st_size != s->prefs_stat.st_size ||
		cur.st_mtimespec.tv_sec != s->prefs_stat.st_mtimespec.tv_sec ||
		cur.st_mtimespec.tv_nsec !=
			s->prefs_stat.st_mtimespec.tv_nsec ||
		cur.st_ctimespec.tv_sec != s->prefs_stat.st_ctimespec.tv_sec ||
		cur.st_ctimespec.tv_nsec != s->prefs_stat.st_ctimespec.tv_nsec;
	s->prefs_stat = cur;
	return changed != 0;
}

static id
di_subscribe(id self, SEL cmd, void (^callback)(id, unsigned long))
{
	struct dock_items_state *s = items_state(self);
	id token;
	void (^copy)(id, unsigned long);

	(void)cmd;
	if (!mak4_mainthread()) {
		fprintf(stderr, "Panel: subscribe called off main thread\n");
		return nil;
	}
	MSG(void, self, "beginObserving");
	token = MSG(id, MSG(id, CLS("NSUUID"), "UUID"), "UUIDString");
	if (callback) {
		copy = Block_copy(callback);
		MSG2(void, s->subscribers, "setObject:forKey:", id, (id)copy,
		     id, token);
		Block_release(copy);
		callback(s->items, s->revision);
	}
	return token;
}

static void
dispatch_unsubscribe(void *arg)
{
	struct dispatch_weak_ctx *c = arg;
	id owner = weak_load(c->weak);

	if (owner) {
		MSG1(void, owner, "unsubscribe:", id, c->obj);
		CFRelease(owner);
	}
	if (c->obj)
		CFRelease(c->obj);
	weak_release(c->weak);
	free(c);
}

static void
di_unsubscribe(id self, SEL cmd, id token)
{
	struct dock_items_state *s = items_state(self);
	struct dispatch_weak_ctx *c;

	(void)cmd;
	if (!mak4_mainthread()) {
		fprintf(stderr, "Panel: unsubscribe called off main thread; "
		                "dispatching\n");
		if (!(c = calloc(1, sizeof(*c))))
			return;
		c->weak = weak_retain(s->weak_self);
		if (token) {
			CFRetain(token);
			c->obj = token;
		}
		dispatch_async_f(dispatch_get_main_queue(), c,
		                 dispatch_unsubscribe);
		return;
	}
	if (token)
		MSG1(void, s->subscribers, "removeObjectForKey:", id, token);
	if (!s->manual_start && !mak4_count(s->subscribers))
		MSG(void, self, "endObserving");
}

static void
di_start(id self, SEL cmd)
{
	(void)cmd;
	items_state(self)->manual_start = 1;
	MSG(void, self, "beginObserving");
}

static void
di_stop(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);

	(void)cmd;
	s->manual_start = 0;
	if (!mak4_count(s->subscribers))
		MSG(void, self, "endObserving");
}

static void
vnode_check_try(void *arg)
{
	struct vnode_try_ctx *c = arg;

	if (MSG(BOOL, c->owner, "preferencesFileChanged"))
		MSG(void, c->owner, "preferencesChanged");
}

static void
on_vnode_event(void *arg)
{
	struct vnode_ctx *vc = arg;
	id owner = weak_load(vc->weak);
	struct vnode_try_ctx tc;

	if (!owner)
		return;
	tc.hdr.where = "dock pref vnode";
	tc.owner = owner;
	mak4_try_catch(vnode_check_try, &tc, log_exception);
	CFRelease(owner);
}

static void
on_vnode_cancel(void *arg)
{
	struct vnode_ctx *vc = arg;

	if (vc->fd >= 0)
		close(vc->fd);
	weak_release(vc->weak);
	free(vc);
}

static void
di_begin_observing(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);
	id ws_names[6];
	id center, dcenter, dir, obs;
	struct vnode_ctx *vc;
	const char *dpath;
	int i, fd;

	(void)cmd;
	if (!mak4_mainthread()) {
		fprintf(stderr,
		        "Panel: beginObserving called off main thread\n");
		return;
	}
	if (s->started)
		return;
	s->started = 1;
	++s->generation;
	ws_names[0] = NSWorkspaceDidLaunchApplicationNotification;
	ws_names[1] = NSWorkspaceDidTerminateApplicationNotification;
	ws_names[2] = NSWorkspaceDidActivateApplicationNotification;
	ws_names[3] = NSWorkspaceDidDeactivateApplicationNotification;
	ws_names[4] = NSWorkspaceDidHideApplicationNotification;
	ws_names[5] = NSWorkspaceDidUnhideApplicationNotification;
	s->workspace_observers = MSG(id, CLS("NSMutableArray"), "new");
	center = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	             "notificationCenter");
	for (i = 0; i < 6; i++) {
		if (!(obs = obs_create(s->weak_self, 0)))
			continue;
		MSG4(void, center, "addObserver:selector:name:object:", id,
		     obs, SEL, sel_registerName("handle:"), id, ws_names[i],
		     id, nil);
		MSG1(void, s->workspace_observers, "addObject:", id, obs);
		CFRelease(obs);
	}
	dcenter = MSG(id, CLS("NSDistributedNotificationCenter"),
	              "defaultCenter");
	if ((obs = obs_create(s->weak_self, 1))) {
		MSG4(void, dcenter, "addObserver:selector:name:object:", id,
		     obs, SEL, sel_registerName("handle:"), id,
		     STR("com.apple.dock.prefchanged"), id, nil);
		s->prefs_observer = obs;
	}
	dir = MSG1(id, NSHomeDirectory(),
	           "stringByAppendingPathComponent:", id,
	           STR("Library/Preferences"));
	mak4_assign(&s->prefs_path,
	            MSG1(id, dir, "stringByAppendingPathComponent:", id,
	                 STR("com.apple.dock.plist")));
	MSG(BOOL, self, "preferencesFileChanged");
	dpath = MSG(const char *, dir, "fileSystemRepresentation");
	fd = dpath ? open(dpath, O_EVTONLY | O_CLOEXEC) : -1;
	if (fd >= 0) {
		s->prefs_dir = dispatch_source_create(
			DISPATCH_SOURCE_TYPE_VNODE, (uintptr_t)fd,
			DISPATCH_VNODE_WRITE, dispatch_get_main_queue());
		if (s->prefs_dir && (vc = malloc(sizeof(*vc)))) {
			vc->weak = weak_retain(s->weak_self);
			vc->fd = fd;
			dispatch_set_context(s->prefs_dir, vc);
			dispatch_source_set_event_handler_f(s->prefs_dir,
			                                    on_vnode_event);
			dispatch_source_set_cancel_handler_f(s->prefs_dir,
			                                     on_vnode_cancel);
			dispatch_resume(s->prefs_dir);
		} else {
			if (s->prefs_dir) {
				dispatch_release(s->prefs_dir);
				s->prefs_dir = NULL;
			}
			close(fd);
		}
	}
	MSG(void, self, "refresh");
}

static void
di_remove_observers(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);
	id center, dcenter;
	unsigned long i, n;

	(void)cmd;
	if (s->workspace_observers) {
		center =
			MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
			    "notificationCenter");
		n = mak4_count(s->workspace_observers);
		for (i = 0; i < n; i++)
			MSG1(void, center, "removeObserver:", id,
			     mak4_at(s->workspace_observers, i));
		mak4_assign(&s->workspace_observers, nil);
	}
	if (s->prefs_observer) {
		dcenter = MSG(id, CLS("NSDistributedNotificationCenter"),
		              "defaultCenter");
		MSG1(void, dcenter, "removeObserver:", id, s->prefs_observer);
		mak4_assign(&s->prefs_observer, nil);
	}
	if (s->prefs_dir) {
		dispatch_source_cancel(s->prefs_dir);
		dispatch_release(s->prefs_dir);
		s->prefs_dir = NULL;
	}
}

static void
dispatch_end_observing(void *arg)
{
	struct dispatch_weak_ctx *c = arg;
	id owner = weak_load(c->weak);

	if (owner) {
		MSG(void, owner, "endObserving");
		CFRelease(owner);
	}
	weak_release(c->weak);
	free(c);
}

static void
di_end_observing(id self, SEL cmd)
{
	struct dock_items_state *s = items_state(self);
	struct dispatch_weak_ctx *c;

	(void)cmd;
	if (!mak4_mainthread()) {
		fprintf(stderr, "Panel: endObserving called off main thread; "
		                "dispatching\n");
		if (!(c = calloc(1, sizeof(*c))))
			return;
		c->weak = weak_retain(s->weak_self);
		dispatch_async_f(dispatch_get_main_queue(), c,
		                 dispatch_end_observing);
		return;
	}
	s->started = 0;
	s->pending = 0;
	++s->generation;
	mak4_assign(&s->cached_prefs, nil);
	mak4_assign(&s->resolved_prefs, nil);
	mak4_assign(&s->bookmarks, nil);
	MSG(void, self, "removeObservers");
}

static void
di_open_item(id self, SEL cmd, id identity, void (^done)(id))
{
	(void)cmd;
	MSG3(void, self, "performAction:item:completion:", MAK4DockAction,
	     MAK4DockActionOpen, id, identity, void (^)(id), done);
}

/* Overridable system & dispatch seams for direct actions and unit tests. */
static id
di_app_menu_entries(id self, SEL cmd, pid_t pid)
{
	mach_port_t port = mak4_app_menu_port_for_pid(pid);
	CFAbsoluteTime start;
	CFArrayRef own;

	(void)self;
	(void)cmd;
	if (!port)
		return nil;
	start = CFAbsoluteTimeGetCurrent();
	own = mak4_app_menu_copy(port, 300);
	if (own || (CFAbsoluteTimeGetCurrent() - start) >= 0.05)
		return own ? MSG(id, (id)own, "autorelease") : nil;
	mak4_app_menu_invalidate_pid(pid);
	port = mak4_app_menu_port_for_pid(pid);
	own = port ? mak4_app_menu_copy(port, 300) : NULL;
	return own ? MSG(id, (id)own, "autorelease") : nil;
}

static id
di_fallback_windows(id self, SEL cmd, pid_t pid, BOOL active)
{
	struct mak4_app_window wins[64];
	size_t n = mak4_app_window_list(pid, active ? 1 : 0, wins, 64);
	id list = MSG1(id, CLS("NSMutableArray"),
	               "arrayWithCapacity:", unsigned long, (unsigned long)n);
	id entry;
	size_t i;

	(void)self;
	(void)cmd;
	for (i = 0; i < n && i < 64; i++) {
		entry = MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_put(entry, "wid",
		         MSG1(id, CLS("NSNumber"), "numberWithUnsignedInt:",
		              unsigned int, wins[i].wid));
		mak4_put(
			entry, "space",
			MSG1(id, CLS("NSNumber"),
			     "numberWithUnsignedLongLong:", unsigned long long,
			     (unsigned long long)wins[i].space_id));
		mak4_put(entry, "minimized",
		         mak4_boolean(wins[i].minimized != 0));
		mak4_put(entry, "active", mak4_boolean(wins[i].active != 0));
		mak4_put(entry, "title", STR(wins[i].title));
		MSG1(void, list, "addObject:", id, entry);
		CFRelease(entry);
	}
	return list;
}

static BOOL
di_is_pid_unresponsive(id self, SEL cmd, pid_t pid)
{
	(void)self;
	(void)cmd;
	return mak4_app_is_unresponsive(pid) != 0;
}

static id
di_recent_documents(id self, SEL cmd, id bundle)
{
	(void)self;
	(void)cmd;
	return mak4_dock_recent_documents(bundle, 10);
}

static id
di_plugin_items(id self, SEL cmd, id app)
{
	(void)self;
	(void)cmd;
	return mak4_dock_plugin_items(app);
}

static BOOL
di_opens_at_login(id self, SEL cmd, id app)
{
	(void)self;
	(void)cmd;
	return mak4_dock_opens_at_login(app) != 0;
}

static CFArrayRef
di_copy_managed_display_spaces(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return mak4_dock_copy_display_spaces();
}

static id
di_space_binding(id self, SEL cmd, id bundle)
{
	(void)self;
	(void)cmd;
	return mak4_dock_space_binding(bundle);
}

static unsigned long
di_current_modifier_flags(id self, SEL cmd)
{
	(void)self;
	(void)cmd;
	return MSG(unsigned long, CLS("NSEvent"), "modifierFlags");
}

static unsigned long
di_visible_other_app_count(id self, SEL cmd, id item)
{
	id own = MSG1(id, CLS("NSSet"), "setWithArray:", id,
	              arr_val(mak4_get(item, "pids")));
	id apps = MSG(id, MSG(id, CLS("NSWorkspace"), "sharedWorkspace"),
	              "runningApplications");
	unsigned long i, n = mak4_count(apps), count = 0;
	id app;

	(void)self;
	(void)cmd;
	for (i = 0; i < n; i++) {
		app = mak4_at(apps, i);
		if (MSG(long, app, "activationPolicy") != 0 ||
		    MSG(BOOL, app, "isTerminated") ||
		    MSG(BOOL, app, "isHidden"))
			continue;
		if (!MSG1(BOOL, own, "containsObject:", id,
		          MSG1(id, CLS("NSNumber"), "numberWithInt:", int,
		               MSG(pid_t, app, "processIdentifier"))))
			++count;
	}
	return count;
}

static CGDirectDisplayID
di_resolved_display_id(id self, SEL cmd, CGDirectDisplayID display_id)
{
	CGPoint loc;
	id screens, scr, desc, num;
	CGRect r;
	unsigned long i, n;

	(void)self;
	(void)cmd;
	if (display_id)
		return display_id;
	loc = MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
	screens = MSG(id, CLS("NSScreen"), "screens");
	n = mak4_count(screens);
	for (i = 0; i < n; i++) {
		scr = mak4_at(screens, i);
		r = MSG(CGRect, scr, "frame");
		if (loc.x >= r.origin.x && loc.x < r.origin.x + r.size.width &&
		    loc.y >= r.origin.y &&
		    loc.y < r.origin.y + r.size.height) {
			desc = MSG(id, scr, "deviceDescription");
			num = mak4_get(desc, "NSScreenNumber");
			return num ? MSG(unsigned int, num,
			                 "unsignedIntValue") :
			             0;
		}
	}
	scr = MSG(id, CLS("NSScreen"), "mainScreen");
	desc = scr ? MSG(id, scr, "deviceDescription") : nil;
	num = desc ? mak4_get(desc, "NSScreenNumber") : nil;
	return num ? MSG(unsigned int, num, "unsignedIntValue") : 0;
}

static void
di_perform_app_menu(id self, SEL cmd, pid_t pid, uint32_t command,
                    uint64_t tag, uint32_t mods, int32_t display, id title)
{
	mach_port_t port = mak4_app_menu_port_for_pid(pid);

	(void)self;
	(void)cmd;
	if (port && mak4_app_menu_perform_with_display(port, command, tag,
	                                               mods, display) != 0) {
		mak4_app_menu_invalidate_pid(pid);
		port = mak4_app_menu_port_for_pid(pid);
		if (port)
			mak4_app_menu_perform_with_display(port, command, tag,
			                                   mods, display);
	}
	if (command == 1 && mak4_length(title))
		mak4_app_focus_window_by_title(
			pid, MSG(const char *, title, "UTF8String"));
}

static void
di_focus_window(id self, SEL cmd, pid_t pid, uint32_t wid)
{
	(void)self;
	(void)cmd;
	mak4_app_focus_window(pid, wid);
}

static void
di_set_other_option(id self, SEL cmd, id key, id value, id url)
{
	(void)self;
	(void)cmd;
	mak4_dock_set_other_option(url, key, value);
}

static void
di_remove_other_url(id self, SEL cmd, id url)
{
	(void)self;
	(void)cmd;
	mak4_dock_remove_other(url);
}

static void
di_set_space_binding(id self, SEL cmd, id space_uuid, id bundle, id pids)
{
	(void)self;
	(void)cmd;
	mak4_dock_set_space_binding_for_pids(bundle, space_uuid, pids);
}

static void
di_set_kept(id self, SEL cmd, BOOL keep, id app, id bundle, id label)
{
	(void)self;
	(void)cmd;
	mak4_dock_set_kept(app, bundle, label, keep ? 1 : 0);
}

static void
di_set_opens_at_login(id self, SEL cmd, BOOL on, id app)
{
	(void)self;
	(void)cmd;
	mak4_dock_set_opens_at_login(app, on ? 1 : 0);
}

static void
di_hide_others(id self, SEL cmd, id pids)
{
	(void)self;
	(void)cmd;
	mak4_dock_hide_others(pids);
}

static void
di_relaunch_finder(id self, SEL cmd, pid_t pid)
{
	id proc = MSG1(id, CLS("NSRunningApplication"),
	               "runningApplicationWithProcessIdentifier:", pid_t, pid);

	(void)self;
	(void)cmd;
	mak4_dock_relaunch_finder(proc);
}

static void
di_force_quit(id self, SEL cmd, pid_t pid)
{
	id proc = MSG1(id, CLS("NSRunningApplication"),
	               "runningApplicationWithProcessIdentifier:", pid_t, pid);

	(void)self;
	(void)cmd;
	if (proc && !MSG(BOOL, proc, "forceTerminate"))
		kill(pid, SIGKILL);
}

static void
di_show_all_windows(id self, SEL cmd, id app)
{
	(void)self;
	(void)cmd;
	mak4_dock_show_all_windows(app);
}

static id
add_menu_entry(id self, id into, id identity, id title, const char *action,
               int on, id extra, int url_as_doc)
{
	id entry, payload;

	entry = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
	             "initWithTitle:action:keyEquivalent:", id,
	             title ? title : STR(""), SEL,
	             sel_registerName("contextAction:"), id, STR(""));
	payload = MSG(id, CLS("NSMutableDictionary"), "new");
	if (identity)
		mak4_put(payload, "id", identity);
	mak4_put(payload, "action", STR(action));
	if (extra) {
		if (url_as_doc && mak4_kind(extra, "NSURL"))
			mak4_put(payload, "document", extra);
		else
			mak4_put(payload, "extra", extra);
	}
	MSG1(void, entry, "setTarget:", id, self);
	MSG1(void, entry, "setState:", long, on ? 1L : 0L);
	MSG1(void, entry, "setRepresentedObject:", id, payload);
	CFRelease(payload);
	MSG1(void, into, "addItem:", id, entry);
	CFRelease(entry);
	return entry;
}

static void
add_separator(id into)
{
	id arr, last;

	if (!MSG(long, into, "numberOfItems"))
		return;
	arr = MSG(id, into, "itemArray");
	last = MSG(id, arr, "lastObject");
	if (!last || !MSG(BOOL, last, "isSeparatorItem"))
		MSG1(void, into, "addItem:", id,
		     MSG(id, CLS("NSMenuItem"), "separatorItem"));
}

static void
di_add_options_section(id self, SEL cmd, id options, id item, id app,
                       id bundle, BOOL is_finder)
{
	id identity = mak4_get(item, "id");
	int persistent = mak4_flag(mak4_get(item, "persistent"));
	CFArrayRef spaces;
	id bound, hdr, entry;
	struct mak4_space_choice choices[16];
	int visible = 0;
	size_t n, i;

	(void)cmd;
	if (!is_finder && app) {
		if (persistent)
			add_menu_entry(self, options, identity,
			               STR("Remove from Dock"), "remove", 0,
			               nil, 0);
		else
			add_menu_entry(self, options, identity,
			               STR("Keep in Panel"), "keep", 0, nil,
			               0);
		add_menu_entry(
			self, options, identity, STR("Open at Login"), "login",
			MSG1(BOOL, self, "opensAtLoginForURL:", id, app) != 0,
			nil, 0);
		add_menu_entry(self, options, identity, STR("Show in Finder"),
		               "reveal", 0, nil, 0);
	}
	if (mak4_length(bundle)) {
		spaces = MSG(CFArrayRef, self, "copyManagedDisplaySpaces");
		bound = MSG1(id, self, "spaceBindingForBundle:", id, bundle);
		n = spaces ?
		            mak4_dock_space_menu_build(spaces,
		                                       (CFStringRef)bound,
		                                       choices, 16, &visible) :
		            0;
		if (spaces)
			CFRelease(spaces);
		if (visible && n > 0) {
			if (MSG(long, options, "numberOfItems"))
				MSG1(void, options, "addItem:", id,
				     MSG(id, CLS("NSMenuItem"),
				         "separatorItem"));
			hdr = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
			           "initWithTitle:action:keyEquivalent:", id,
			           STR("Assign To"), SEL, NULL, id, STR(""));
			MSG1(void, hdr, "setEnabled:", BOOL, NO);
			MSG1(void, options, "addItem:", id, hdr);
			CFRelease(hdr);
			for (i = 0; i < n && i < 16; i++) {
				entry = add_menu_entry(
					self, options, identity,
					STR(choices[i].title), "assign-space",
					choices[i].checked != 0,
					STR(choices[i].space_uuid), 0);
				MSG1(void, entry, "setIndentationLevel:", long,
				     1L);
			}
		}
	}
}

static id
other_option_extra(const char *key, long val)
{
	id d = MSG(id, CLS("NSMutableDictionary"), "new");

	mak4_put(d, "key", STR(key));
	mak4_put(d, "value", mak4_integer(val));
	return MSG(id, d, "autorelease");
}

static id
di_context_menu_for_other(id self, SEL cmd, id item, id role)
{
	static const struct {
		const char *title;
		long val;
	} sorts[5] = { { "Name", 1 },
	               { "Date Added", 2 },
	               { "Date Modified", 3 },
	               { "Date Created", 4 },
	               { "Kind", 5 } },
	  displays[2] = { { "Folder", 1 }, { "Stack", 0 } },
	  views[4] = { { "Fan", 1 },
	               { "Grid", 2 },
	               { "List", 3 },
	               { "Automatic", 0 } };
	id identity = mak4_get(item, "id");
	id label = str_val(mak4_get(item, "label"));
	id menu, options, mi, url, v, open_title;
	CFStringRef fmt;
	long cur_sort, cur_disp, cur_show;
	int i;

	(void)cmd;
	if (!label)
		label = STR("");
	menu = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"), "initWithTitle:", id,
	            label);
	MSG1(void, menu, "setAutoenablesItems:", BOOL, NO);
	if (MSG1(BOOL, role, "isEqual:", id, (id)CFSTR("directory"))) {
		v = mak4_get(item, "arrangement");
		cur_sort = mak4_kind(v, "NSNumber") ?
		                   MSG(long, v, "integerValue") :
		                   1;
		v = mak4_get(item, "displayas");
		cur_disp = mak4_kind(v, "NSNumber") ?
		                   MSG(long, v, "integerValue") :
		                   0;
		v = mak4_get(item, "showas");
		cur_show = mak4_kind(v, "NSNumber") ?
		                   MSG(long, v, "integerValue") :
		                   0;
		options = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"),
		               "initWithTitle:", id, STR("Options"));
		MSG1(void, options, "setAutoenablesItems:", BOOL, NO);
		MSG1(void, menu, "addItem:", id,
		     menu_section_header(STR("Sort by")));
		for (i = 0; i < 5; i++)
			add_menu_entry(self, menu, identity,
			               STR(sorts[i].title), "other-option",
			               sorts[i].val == cur_sort,
			               other_option_extra("arrangement",
			                                  sorts[i].val),
			               0);
		add_separator(menu);
		MSG1(void, menu, "addItem:", id,
		     menu_section_header(STR("Display as")));
		for (i = 0; i < 2; i++)
			add_menu_entry(self, menu, identity,
			               STR(displays[i].title), "other-option",
			               displays[i].val == cur_disp,
			               other_option_extra("displayas",
			                                  displays[i].val),
			               0);
		add_separator(menu);
		MSG1(void, menu, "addItem:", id,
		     menu_section_header(STR("View content as")));
		for (i = 0; i < 4; i++)
			add_menu_entry(
				self, menu, identity, STR(views[i].title),
				"other-option", views[i].val == cur_show,
				other_option_extra("showas", views[i].val), 0);
		add_separator(menu);
		add_menu_entry(self, options, identity,
		               STR("Remove from Dock"), "other-remove", 0, nil,
		               0);
		add_menu_entry(self, options, identity, STR("Show in Finder"),
		               "reveal", 0, nil, 0);
		mi = MSG3(id, menu,
		          "addItemWithTitle:action:keyEquivalent:", id,
		          STR("Options"), SEL, NULL, id, STR(""));
		MSG1(void, mi, "setSubmenu:", id, options);
		CFRelease(options);
	} else if (MSG1(BOOL, role, "isEqual:", id, (id)CFSTR("file"))) {
		v = mak4_get(item, "url");
		url = MSG1(id, CLS("NSURL"), "URLWithString:", id,
		           v ? v : STR(""));
		options = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"),
		               "initWithTitle:", id, STR("Options"));
		MSG1(void, options, "setAutoenablesItems:", BOOL, NO);
		add_menu_entry(self, options, identity,
		               STR("Remove from Dock"), "other-remove", 0, nil,
		               0);
		if (url && MSG(BOOL, url, "isFileURL"))
			add_menu_entry(self, options, identity,
			               STR("Open at Login"), "login",
			               MSG1(BOOL, self, "opensAtLoginForURL:",
			                    id, url) != 0,
			               nil, 0);
		add_menu_entry(self, options, identity, STR("Show in Finder"),
		               "reveal", 0, nil, 0);
		mi = MSG3(id, menu,
		          "addItemWithTitle:action:keyEquivalent:", id,
		          STR("Options"), SEL, NULL, id, STR(""));
		MSG1(void, mi, "setSubmenu:", id, options);
		CFRelease(options);
	} else {
		add_menu_entry(self, menu, identity, STR("Remove from Dock"),
		               "other-remove", 0, nil, 0);
		add_separator(menu);
		add_menu_entry(self, menu, identity, STR("Open"), "open", 0,
		               nil, 0);
		return MSG(id, menu, "autorelease");
	}
	add_separator(menu);
	if (mak4_length(label)) {
		fmt = CFStringCreateWithFormat(
			NULL, NULL, CFSTR("Open \xe2\x80\x9c%@\xe2\x80\x9d"),
			(CFStringRef)label);
		open_title =
			fmt ? MSG(id, (id)fmt, "autorelease") : STR("Open");
	} else {
		open_title = STR("Open");
	}
	add_menu_entry(self, menu, identity, open_title, "open", 0, nil, 0);
	return MSG(id, menu, "autorelease");
}

static id
di_context_menu(id self, SEL cmd, id identity)
{
	(void)cmd;
	return MSG2(id, self, "contextMenuForItem:displayID:", id, identity,
	            CGDirectDisplayID, 0);
}

static void
build_menu_try(void *arg)
{
	struct menu_try_ctx *c = arg;

	c->result = MSG2(id, c->self, "buildContextMenuForItem:displayID:", id,
	                 c->identity, CGDirectDisplayID, c->display_id);
}

static id
di_context_menu_display(id self, SEL cmd, id identity,
                        CGDirectDisplayID display_id)
{
	struct menu_try_ctx tc;

	(void)cmd;
	tc.hdr.where = "contextMenuForItem";
	tc.self = self;
	tc.identity = identity;
	tc.display_id = display_id;
	tc.result = nil;
	if (mak4_try_catch(build_menu_try, &tc, log_exception))
		return nil;
	return tc.result;
}

static unsigned long
add_fallback_windows(id self, id menu, id item, id pid, id identity, id lbl)
{
	id fb, w, title, extra, win_item, wid;
	unsigned long j, m;

	fb = MSG2(id, self, "fallbackWindowsForPID:active:", pid_t,
	          MSG(pid_t, pid, "intValue"), BOOL,
	          mak4_flag(mak4_get(item, "active")) != 0);
	m = mak4_count(fb);
	for (j = 0; j < m; j++) {
		w = mak4_at(fb, j);
		title = str_val(mak4_get(w, "title"));
		if (!mak4_length(title)) {
			title = str_val(lbl);
			if (!title)
				title = STR("Window");
		}
		extra = MSG(id, CLS("NSMutableDictionary"), "new");
		mak4_put(extra, "pid", pid);
		wid = mak4_get(w, "wid");
		mak4_put(extra, "wid", wid ? wid : mak4_integer(0));
		win_item = add_menu_entry(
			self, menu, identity, title, "focus-window",
			mak4_flag(mak4_get(w, "active")), extra, 1);
		CFRelease(extra);
		MSG1(void, win_item, "setImage:", id, window_menu_icon());
		ensure_menu_item_image_visible(win_item);
		if (mak4_flag(mak4_get(w, "minimized"))) {
			MSG1(void, win_item, "setState:", long, -1L);
			MSG1(void, win_item, "setMixedStateImage:", id,
			     minimized_diamond_image());
		}
	}
	return m;
}

static id
di_build_context_menu(id self, SEL cmd, id identity,
                      CGDirectDisplayID display_id)
{
	id item = MSG1(id, self, "itemWithID:", id, identity);
	id role, menu, app, bundle, pids, pid, anr, own;
	id plugins, entry, recents, doc, dpath, fm, ws, options, mi;
	id hide_entry, hide_others, quit_entry, force, ustr, lbl;
	int running, is_finder, unresponsive = 0, hidden, has_windows, has_oth;
	CGDirectDisplayID target_display;
	unsigned long i, n, m, mod_flags;
	BOOL dummy;

	(void)cmd;
	if (!item)
		return nil;
	role = mak4_get(item, "role");
	if (role && MSG1(BOOL, role, "isEqual:", id, (id)CFSTR("spacer")))
		return nil;
	role = str_val(role);
	if (!role)
		role = STR("application");
	if (MSG1(BOOL, role, "isEqual:", id, (id)CFSTR("directory")) ||
	    MSG1(BOOL, role, "isEqual:", id, (id)CFSTR("file")) ||
	    MSG1(BOOL, role, "isEqual:", id, (id)CFSTR("url")))
		return MSG2(id, self, "contextMenuForOtherItem:role:", id,
		            item, id, role);
	lbl = mak4_get(item, "label");
	menu = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"), "initWithTitle:", id,
	            lbl ? lbl : STR(""));
	MSG1(void, menu, "setAutoenablesItems:", BOOL, NO);
	ustr = mak4_get(item, "url");
	app = MSG1(id, CLS("NSURL"), "URLWithString:", id,
	           ustr ? ustr : STR(""));
	if (app && !MSG(BOOL, app, "isFileURL"))
		app = nil;
	bundle = str_val(mak4_get(item, "bundleIdentifier"));
	running = mak4_flag(mak4_get(item, "running"));
	is_finder = bundle && MSG1(BOOL, bundle, "isEqual:", id,
	                           (id)CFSTR("com.apple.finder"));
	hidden = mak4_flag(mak4_get(item, "hidden"));
	target_display =
		MSG1(CGDirectDisplayID, self,
		     "resolvedDisplayID:", CGDirectDisplayID, display_id);
	if (running) {
		pids = arr_val(mak4_get(item, "pids"));
		n = mak4_count(pids);
		for (i = 0; i < n; i++) {
			pid = mak4_at(pids, i);
			if (MSG1(BOOL, self, "isPIDUnresponsive:", pid_t,
			         MSG(pid_t, pid, "intValue"))) {
				unresponsive = 1;
				break;
			}
		}
		if (unresponsive) {
			anr = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
			           "initWithTitle:action:keyEquivalent:", id,
			           STR("Application Not Responding"), SEL,
			           NULL, id, STR(""));
			MSG1(void, anr, "setEnabled:", BOOL, NO);
			MSG1(void, menu, "addItem:", id, anr);
			CFRelease(anr);
		} else {
			for (i = 0; i < n; i++) {
				pid = mak4_at(pids, i);
				own = MSG1(id, self,
				           "appMenuEntriesForPID:", pid_t,
				           MSG(pid_t, pid, "intValue"));
				has_windows = array_has_window_command(own);
				if (!has_windows) {
					m = add_fallback_windows(
						self, menu, item, pid,
						identity, lbl);
					if (m && mak4_count(own))
						add_separator(menu);
				}
				if (mak4_count(own)) {
					dummy = NO;
					MSG6(void, self,
					     "addAppItems:to:pid:identity:"
					     "displayID:hasWindowsOut:",
					     id, own, id, menu, id, pid, id,
					     identity, CGDirectDisplayID,
					     target_display, BOOL *, &dummy);
				}
			}
		}
	} else {
		plugins = MSG1(id, self, "pluginItemsForURL:", id, app);
		n = mak4_count(plugins);
		for (i = 0; i < n; i++) {
			entry = mak4_at(plugins, i);
			ensure_menu_item_image_visible(entry);
			if (MSG(BOOL, entry, "hasSubmenu"))
				ensure_menu_images_visible(
					MSG(id, entry, "submenu"));
			MSG1(void, menu, "addItem:", id, entry);
		}
	}
	recents = (!is_finder && mak4_length(bundle)) ?
	                  MSG1(id, self, "recentDocumentsForBundle:", id,
	                       bundle) :
	                  MSG(id, CLS("NSArray"), "array");
	n = mak4_count(recents);
	if (n) {
		add_separator(menu);
		fm = MSG(id, CLS("NSFileManager"), "defaultManager");
		ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
		for (i = 0; i < n; i++) {
			doc = mak4_at(recents, i);
			dpath = MSG(id, doc, "path");
			if (!mak4_length(dpath))
				continue;
			entry = add_menu_entry(
				self, menu, identity,
				MSG1(id, fm, "displayNameAtPath:", id, dpath),
				"recent", 0, doc, 1);
			MSG1(void, entry, "setImage:", id,
			     scaled_menu_icon(
				     MSG1(id, ws, "iconForFile:", id, dpath)));
			ensure_menu_item_image_visible(entry);
		}
	}
	options = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"),
	               "initWithTitle:", id, STR("Options"));
	MSG1(void, options, "setAutoenablesItems:", BOOL, NO);
	MSG5(void, self, "addOptionsSectionTo:item:app:bundle:isFinder:", id,
	     options, id, item, id, app, id, bundle, BOOL, is_finder != 0);
	if (MSG(long, options, "numberOfItems")) {
		add_separator(menu);
		mi = MSG3(id, menu,
		          "addItemWithTitle:action:keyEquivalent:", id,
		          STR("Options"), SEL, NULL, id, STR(""));
		MSG1(void, mi, "setSubmenu:", id, options);
	}
	CFRelease(options);
	add_separator(menu);
	if (running) {
		add_menu_entry(self, menu, identity, STR("Show All Windows"),
		               "windows", 0, nil, 1);
		if (hidden) {
			add_menu_entry(self, menu, identity, STR("Show"),
			               "show", 0, nil, 1);
		} else {
			has_oth = MSG1(unsigned long, self,
			               "visibleOtherApplicationCountForItem:",
			               id, item) > 0;
			hide_entry =
				add_menu_entry(self, menu, identity,
				               STR("Hide"), "hide", 0, nil, 1);
			MSG1(void, hide_entry,
			     "setKeyEquivalentModifierMask:", unsigned long,
			     0UL);
			MSG1(void, hide_entry, "setEnabled:", BOOL, YES);
			hide_others = add_menu_entry(self, menu, identity,
			                             STR("Hide Others"),
			                             "hide-others", 0, nil, 1);
			MSG1(void, hide_others, "setAlternate:", BOOL, YES);
			MSG1(void, hide_others,
			     "setKeyEquivalentModifierMask:", unsigned long,
			     (unsigned long)MOD_OPTION);
			MSG1(void, hide_others, "setEnabled:", BOOL,
			     has_oth != 0);
		}
		mod_flags = MSG(unsigned long, self, "currentModifierFlags");
		if (is_finder) {
			if (unresponsive || (mod_flags & MOD_OPTION))
				add_menu_entry(self, menu, identity,
				               STR("Relaunch"), "relaunch", 0,
				               nil, 1);
		} else if (unresponsive) {
			add_menu_entry(self, menu, identity, STR("Force Quit"),
			               "force-quit", 0, nil, 1);
		} else {
			quit_entry =
				add_menu_entry(self, menu, identity,
				               STR("Quit"), "quit", 0, nil, 1);
			MSG1(void, quit_entry,
			     "setKeyEquivalentModifierMask:", unsigned long,
			     0UL);
			force = add_menu_entry(self, menu, identity,
			                       STR("Force Quit"), "force-quit",
			                       0, nil, 1);
			MSG1(void, force, "setAlternate:", BOOL, YES);
			MSG1(void, force,
			     "setKeyEquivalentModifierMask:", unsigned long,
			     (unsigned long)MOD_OPTION);
		}
	} else {
		add_menu_entry(self, menu, identity, STR("Open"), "open", 0,
		               nil, 1);
	}
	ensure_menu_images_visible(menu);
	return MSG(id, menu, "autorelease");
}

static void
di_add_app_items(id self, SEL cmd, id items, id menu, id pid, id identity,
                 CGDirectDisplayID display_id, BOOL *has_windows_out)
{
	int in_dynamic = 0, has_sub, parent_sel, icon_enabled, mark;
	unsigned long i, n = mak4_count(items);
	id item, name, entry, sub, submenu, cmd_num, rep, tag, en, ind, mk;
	id icon, ipath, fm, ws, sicon, ficon, dyn_num;
	uint32_t cval, dyn, mask;
	long indent;

	(void)cmd;
	for (i = 0; i < n; i++) {
		item = mak4_at(items, i);
		if (!mak4_kind(item, "NSDictionary"))
			continue;
		if (mak4_flag(mak4_get(item, "separator"))) {
			MSG1(void, menu, "addItem:", id,
			     MSG(id, CLS("NSMenuItem"), "separatorItem"));
			in_dynamic = 0;
			continue;
		}
		name = str_val(mak4_get(item, "name"));
		if (!name)
			name = STR("");
		if (mak4_flag(mak4_get(item, "header"))) {
			entry = menu_section_header(name);
			ind = mak4_get(item, "indent");
			if (mak4_kind(ind, "NSNumber") &&
			    (indent = MSG(long, ind, "integerValue")) > 0)
				MSG1(void, entry, "setIndentationLevel:", long,
				     indent);
			MSG1(void, menu, "addItem:", id, entry);
			in_dynamic = 0;
			continue;
		}
		if (mak4_flag(mak4_get(item, "dynamic-break")))
			in_dynamic = 0;
		entry = MSG3(id, MSG(id, CLS("NSMenuItem"), "alloc"),
		             "initWithTitle:action:keyEquivalent:", id, name,
		             SEL, NULL, id, STR(""));
		sub = mak4_get(item, "sub");
		has_sub = mak4_kind(sub, "NSArray");
		parent_sel = mak4_flag(mak4_get(item, "parent-selectable"));
		if (has_sub) {
			submenu = MSG1(id, MSG(id, CLS("NSMenu"), "alloc"),
			               "initWithTitle:", id, name);
			MSG1(void, submenu, "setAutoenablesItems:", BOOL, NO);
			MSG6(void, self,
			     "addAppItems:to:pid:identity:displayID:"
			     "hasWindowsOut:",
			     id, sub, id, submenu, id, pid, id, identity,
			     CGDirectDisplayID, display_id, BOOL *,
			     has_windows_out);
			MSG1(void, entry, "setSubmenu:", id, submenu);
			CFRelease(submenu);
		}
		cmd_num = mak4_get(item, "command");
		if (mak4_kind(cmd_num, "NSNumber") &&
		    (!has_sub || parent_sel)) {
			cval = MSG(unsigned int, cmd_num, "unsignedIntValue");
			if (cval == 1 && has_windows_out)
				*has_windows_out = YES;
			MSG1(void, entry, "setTarget:", id, self);
			MSG1(void, entry, "setAction:", SEL,
			     sel_registerName("appMenuAction:"));
			rep = MSG(id, CLS("NSMutableDictionary"), "new");
			mak4_put(rep, "id", identity ? identity : STR(""));
			mak4_put(rep, "pid", pid);
			mak4_put(rep, "command",
			         MSG1(id, CLS("NSNumber"),
			              "numberWithUnsignedInt:", unsigned int,
			              cval));
			tag = mak4_get(item, "tag");
			mak4_put(rep, "tag",
			         mak4_kind(tag, "NSNumber") ? tag :
			                                      mak4_integer(0));
			mak4_put(rep, "display",
			         MSG1(id, CLS("NSNumber"),
			              "numberWithUnsignedInt:", unsigned int,
			              display_id));
			mak4_put(rep, "title", name);
			MSG1(void, entry, "setRepresentedObject:", id, rep);
			CFRelease(rep);
		}
		en = mak4_get(item, "enabled");
		MSG1(void, entry, "setEnabled:", BOOL,
		     (!en || mak4_flag(en)) != 0);
		ind = mak4_get(item, "indent");
		if (mak4_kind(ind, "NSNumber") &&
		    (indent = MSG(long, ind, "integerValue")) > 0)
			MSG1(void, entry, "setIndentationLevel:", long,
			     indent);
		mk = mak4_get(item, "mark");
		if (mak4_kind(mk, "NSNumber")) {
			mark = MSG(int, mk, "intValue");
			if (mark == 1) {
				MSG1(void, entry, "setState:", long, -1L);
			} else if (mark == 2) {
				MSG1(void, entry, "setState:", long, 1L);
			} else if (mark == 3) {
				MSG1(void, entry, "setState:", long, -1L);
				MSG1(void, entry, "setMixedStateImage:", id,
				     minimized_diamond_image());
			} else if (mark == 4) {
				MSG1(void, entry, "setState:", long, -1L);
				MSG1(void, entry, "setMixedStateImage:", id,
				     edited_bullet_image());
			}
		} else if (mak4_kind(mk, "NSString")) {
			if (MSG1(BOOL, mk, "isEqual:", id,
			         (id)CFSTR("\xe2\x9c\x93")))
				MSG1(void, entry, "setState:", long, 1L);
			else if (mak4_length(mk))
				MSG1(void, entry, "setState:", long, -1L);
		}
		en = mak4_get(item, "icon-enabled");
		icon_enabled = !en || mak4_flag(en);
		if (icon_enabled) {
			icon = nil;
			ipath = mak4_get(item, "icon-path");
			sicon = mak4_get(item, "system-icon");
			ficon = mak4_get(item, "flat-icon");
			if (mak4_kind(ipath, "NSString") &&
			    mak4_length(ipath)) {
				icon = MSG1(
					id, MSG(id, CLS("NSImage"), "alloc"),
					"initWithContentsOfFile:", id, ipath);
				if (icon)
					icon = MSG(id, icon, "autorelease");
				fm = MSG(id, CLS("NSFileManager"),
				         "defaultManager");
				if (!icon &&
				    MSG1(BOOL, fm, "fileExistsAtPath:", id,
				         ipath)) {
					ws = MSG(id, CLS("NSWorkspace"),
					         "sharedWorkspace");
					icon = MSG1(id, ws, "iconForFile:", id,
					            ipath);
				}
			} else if (mak4_kind(sicon, "NSNumber")) {
				icon = icon_for_system_type(
					MSG(unsigned int, sicon,
					    "unsignedIntValue"));
			} else if (mak4_kind(ficon, "NSData")) {
				icon = MSG1(id,
				            MSG(id, CLS("NSImage"), "alloc"),
				            "initWithData:", id, ficon);
				if (icon)
					icon = MSG(id, icon, "autorelease");
			}
			if (icon) {
				MSG1(void, entry, "setImage:", id,
				     scaled_menu_icon(icon));
				ensure_menu_item_image_visible(entry);
			}
		}
		dyn_num = mak4_get(item, "dynamic");
		if (mak4_kind(dyn_num, "NSNumber")) {
			dyn = MSG(unsigned int, dyn_num, "unsignedIntValue");
			mask = mak4_app_menu_decode_dynamic_modifiers(dyn);
			if (mask != 0 && in_dynamic) {
				MSG1(void, entry, "setAlternate:", BOOL, YES);
				MSG1(void, entry, "setKeyEquivalent:", id,
				     STR(""));
				MSG1(void, entry,
				     "setKeyEquivalentModifierMask:",
				     unsigned long, (unsigned long)mask);
			} else {
				MSG1(void, entry,
				     "setKeyEquivalentModifierMask:",
				     unsigned long, 0UL);
				in_dynamic = 1;
			}
		} else {
			in_dynamic = 0;
		}
		MSG1(void, menu, "addItem:", id, entry);
		CFRelease(entry);
	}
}

static void
app_menu_action_try(void *arg)
{
	struct sender_try_ctx *c = arg;
	id payload = MSG(id, c->sender, "representedObject");
	id identity = mak4_get(payload, "id");
	uint32_t mods;

	if (mak4_length(identity) &&
	    !MSG1(id, c->self, "itemWithID:", id, identity))
		return;
	mods = carbon_modifier_flags(
		MSG(unsigned long, c->self, "currentModifierFlags"));
	MSG6(void, c->self,
	     "performAppMenuPID:command:tag:modifiers:display:title:", pid_t,
	     MSG(pid_t, mak4_get(payload, "pid"), "intValue"), uint32_t,
	     MSG(unsigned int, mak4_get(payload, "command"),
	         "unsignedIntValue"),
	     uint64_t,
	     MSG(unsigned long long, mak4_get(payload, "tag"),
	         "unsignedLongLongValue"),
	     uint32_t, mods, int32_t,
	     MSG(int, mak4_get(payload, "display"), "intValue"), id,
	     str_val(mak4_get(payload, "title")));
}

static void
di_app_menu_action(id self, SEL cmd, id sender)
{
	struct sender_try_ctx tc;

	(void)cmd;
	tc.hdr.where = "appMenuAction";
	tc.self = self;
	tc.sender = sender;
	mak4_try_catch(app_menu_action_try, &tc, log_exception);
}

static void
context_action_try(void *arg)
{
	struct sender_try_ctx *c = arg;

	MSG1(void, c->self, "handleContextAction:", id, c->sender);
}

static void
di_context_action(id self, SEL cmd, id sender)
{
	struct sender_try_ctx tc;

	(void)cmd;
	tc.hdr.where = "contextAction";
	tc.self = self;
	tc.sender = sender;
	mak4_try_catch(context_action_try, &tc, log_exception);
}

static void
di_handle_context_action(id self, SEL cmd, id sender)
{
	struct dock_items_state *s = items_state(self);
	id payload = MSG(id, sender, "representedObject");
	id item = MSG1(id, self, "itemWithID:", id, mak4_get(payload, "id"));
	id action, bundle, btarget, ustr, target_url_obj, app, extra, doc,
		urls;
	id ws, cfg, suuid, pids, pid, proc, pbid, pburl, n1, n2;
	unsigned long i, n;
	int is_finder;

	(void)cmd;
	if (!item)
		return;
	action = mak4_get(payload, "action");
	if (!action)
		return;
	bundle = mak4_get(item, "bundleIdentifier");
	btarget = s->bookmarks ? bookmark_target(MSG1(id, s->bookmarks,
	                                              "objectForKey:", id,
	                                              mak4_get(item, "id"))) :
	                         nil;
	ustr = btarget ? btarget : mak4_get(item, "url");
	target_url_obj = MSG1(id, CLS("NSURL"), "URLWithString:", id,
	                      ustr ? ustr : STR(""));
	app = (target_url_obj && MSG(BOOL, target_url_obj, "isFileURL")) ?
	              target_url_obj :
	              nil;
	if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("focus-window"))) {
		extra = dict_val(mak4_get(payload, "extra"));
		MSG2(void, self, "focusWindowPID:wid:", pid_t,
		     MSG(pid_t, mak4_get(extra, "pid"), "intValue"), uint32_t,
		     MSG(unsigned int, mak4_get(extra, "wid"),
		         "unsignedIntValue"));
		return;
	}
	if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("recent")) && app &&
	    mak4_kind((doc = mak4_get(payload, "document")), "NSURL")) {
		urls = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, doc);
		ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
		cfg = MSG(id, CLS("NSWorkspaceOpenConfiguration"),
		          "configuration");
		MSG4(void, ws,
		     "openURLs:withApplicationAtURL:configuration:"
		     "completionHandler:",
		     id, urls, id, app, id, cfg, id, nil);
		return;
	}
	if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("keep"))) {
		MSG4(void, self, "setKept:forURL:bundle:label:", BOOL, YES, id,
		     app, id, bundle, id, mak4_get(item, "label"));
		return;
	}
	if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("remove"))) {
		MSG4(void, self, "setKept:forURL:bundle:label:", BOOL, NO, id,
		     app, id, bundle, id, mak4_get(item, "label"));
		return;
	}
	if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("login"))) {
		MSG2(void, self, "setOpensAtLogin:forURL:", BOOL,
		     MSG(long, sender, "state") != 1L, id, app);
		return;
	}
	if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("assign-space"))) {
		suuid = str_val(mak4_get(payload, "extra"));
		MSG3(void, self, "setSpaceBinding:forBundle:pids:", id,
		     mak4_length(suuid) ? suuid : nil, id, bundle, id,
		     arr_val(mak4_get(item, "pids")));
		return;
	}
	if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("other-option"))) {
		extra = dict_val(mak4_get(payload, "extra"));
		MSG3(void, self, "setOtherOption:value:forURL:", id,
		     str_val(mak4_get(extra, "key")), id,
		     mak4_get(extra, "value"), id, target_url_obj);
		return;
	}
	if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("other-remove"))) {
		MSG1(void, self, "removeOtherURL:", id, target_url_obj);
		return;
	}
	if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("hide-others"))) {
		MSG1(void, self, "hideOthersKeepingPIDs:", id,
		     arr_val(mak4_get(item, "pids")));
		return;
	}
	if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("open")) ||
	    MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("reveal"))) {
		MAK4DockAction act = MSG1(BOOL, action, "isEqual:", id,
		                          (id)CFSTR("reveal")) ?
		                             MAK4DockActionReveal :
		                             MAK4DockActionOpen;
		MSG3(void, self,
		     "performAction:item:completion:", MAK4DockAction, act, id,
		     mak4_get(item, "id"), void (^)(id), ^(id err) {
		       id desc;
		       const char *txt;
		       if (err) {
			       desc = MSG(id, err, "localizedDescription");
			       txt = desc ? MSG(const char *, desc,
				                "UTF8String") :
				            "unknown";
			       fprintf(stderr, "Panel action: %s\n", txt);
		       }
		     });
		return;
	}
	is_finder = bundle && MSG1(BOOL, bundle, "isEqual:", id,
	                           (id)CFSTR("com.apple.finder"));
	pids = arr_val(mak4_get(item, "pids"));
	n = mak4_count(pids);
	for (i = 0; i < n; i++) {
		pid = mak4_at(pids, i);
		proc = MSG1(id, CLS("NSRunningApplication"),
		            "runningApplicationWithProcessIdentifier:", pid_t,
		            MSG(pid_t, pid, "intValue"));
		if (MSG1(BOOL, action, "isEqual:", id,
		         (id)CFSTR("relaunch")) &&
		    is_finder) {
			MSG1(void, self, "relaunchFinderPID:", pid_t,
			     MSG(pid_t, pid, "intValue"));
			return;
		}
		if (MSG1(BOOL, action, "isEqual:", id,
		         (id)CFSTR("force-quit")) &&
		    !is_finder) {
			MSG1(void, self, "forceQuitPID:", pid_t,
			     MSG(pid_t, pid, "intValue"));
			continue;
		}
		if (!proc || MSG(BOOL, proc, "isTerminated"))
			continue;
		if (mak4_get(item, "url")) {
			pburl = MSG(id, proc, "bundleURL");
			n1 = pburl ? normalized_url(MSG(id, pburl,
			                                "absoluteString")) :
			             nil;
			n2 = normalized_url(mak4_get(item, "url"));
			if (!n1 || !n2 || !MSG1(BOOL, n1, "isEqual:", id, n2))
				continue;
		}
		if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("windows"))) {
			MSG1(void, self, "showAllWindowsForApp:", id, proc);
			return;
		}
		if (MSG1(BOOL, action, "isEqual:", id, (id)CFSTR("hide"))) {
			MSG(BOOL, proc, "hide");
		} else if (MSG1(BOOL, action, "isEqual:", id,
		                (id)CFSTR("show"))) {
			MSG(BOOL, proc, "unhide");
			MSG1(BOOL, proc, "activateWithOptions:", unsigned long,
			     2UL);
		} else if (MSG1(BOOL, action, "isEqual:", id,
		                (id)CFSTR("quit"))) {
			pbid = MSG(id, proc, "bundleIdentifier");
			if (!pbid || !MSG1(BOOL, pbid, "isEqual:", id,
			                   (id)CFSTR("com.apple.finder")))
				MSG(BOOL, proc, "terminate");
		}
	}
}

static id
panel_error(long code, const char *msg)
{
	id info = MSG(id, CLS("NSMutableDictionary"), "new");
	id err;

	MSG2(void, info, "setObject:forKey:", id, STR(msg), id,
	     NSLocalizedDescriptionKey);
	err = MSG3(id, CLS("NSError"), "errorWithDomain:code:userInfo:", id,
	           STR("mak4.panel"), long, code, id, info);
	CFRelease(info);
	return err;
}

static void
dispatch_perform_action(void *arg)
{
	struct dispatch_weak_ctx *c = arg;
	id owner = weak_load(c->weak);

	if (owner) {
		MSG3(void, owner,
		     "performAction:item:completion:", MAK4DockAction,
		     c->action, id, c->obj, void (^)(id), c->done);
		CFRelease(owner);
	} else if (c->done) {
		c->done(nil);
	}
	if (c->done)
		Block_release(c->done);
	if (c->obj)
		CFRelease(c->obj);
	weak_release(c->weak);
	free(c);
}

static void
present_win_bg(void *arg)
{
	struct dispatch_weak_ctx *c = arg;
	id owner = weak_load(c->weak);

	if (owner) {
		MSG1(void, owner, "presentWindowForPID:", pid_t, c->pid);
		CFRelease(owner);
	}
	weak_release(c->weak);
	free(c);
}

static void
finish_action_fg(void *arg)
{
	struct dispatch_weak_ctx *c = arg;

	if (c->done) {
		c->done(c->obj);
		Block_release(c->done);
	}
	if (c->obj)
		CFRelease(c->obj);
	free(c);
}

static void
di_perform_action(id self, SEL cmd, MAK4DockAction action, id identity,
                  void (^completion)(id))
{
	struct dock_items_state *s = items_state(self);
	struct dispatch_weak_ctx *c;
	id item, btarget, ustr, url, cfg, env_in, pids, entry, role;
	CFDictionaryRef env_out;
	pid_t fallback_pid, pid;
	int dock_running;
	enum mak4_app_window_state st;
	unsigned long i, n;
	void (^done_copy)(id);
	struct items_weak *w;

	(void)cmd;
	if (!mak4_mainthread()) {
		fprintf(stderr, "Panel: performAction called off main thread; "
		                "dispatching\n");
		if (!(c = calloc(1, sizeof(*c))))
			return;
		c->weak = weak_retain(s->weak_self);
		c->action = action;
		c->obj = identity ? MSG(id, identity, "copy") : nil;
		c->done = completion ? Block_copy(completion) : NULL;
		dispatch_async_f(dispatch_get_main_queue(), c,
		                 dispatch_perform_action);
		return;
	}
	if (action != MAK4DockActionOpen && action != MAK4DockActionReveal) {
		if (completion)
			completion(panel_error(3, "Unsupported panel action"));
		return;
	}
	item = MSG1(id, self, "itemWithID:", id, identity);
	role = item ? mak4_get(item, "role") : nil;
	if (!item ||
	    (role && MSG1(BOOL, role, "isEqual:", id, (id)CFSTR("spacer")))) {
		if (completion)
			completion(
				panel_error(1, "Panel target is unavailable"));
		return;
	}
	btarget =
		(s->bookmarks && identity) ?
			bookmark_target(MSG1(id, s->bookmarks,
			                     "objectForKey:", id, identity)) :
			nil;
	ustr = btarget ? btarget : mak4_get(item, "url");
	url = MSG1(id, CLS("NSURL"), "URLWithString:", id,
	           ustr ? ustr : STR(""));
	if (!url) {
		if (completion)
			completion(panel_error(
				2, "Panel target has no resolved URL"));
		return;
	}
	if (action == MAK4DockActionReveal) {
		if (!MSG(BOOL, url, "isFileURL")) {
			if (completion)
				completion(panel_error(
					4,
					"Only file targets can be revealed in "
					"Finder"));
			return;
		}
		MSG1(void, self, "revealURL:", id, url);
		if (completion)
			completion(nil);
		return;
	}
	cfg = MSG(id, CLS("NSWorkspaceOpenConfiguration"), "configuration");
	env_in = MSG(id, MSG(id, CLS("NSProcessInfo"), "processInfo"),
	             "environment");
	env_out = mak4_launch_environment((CFDictionaryRef)env_in);
	if (env_out) {
		MSG1(void, cfg, "setEnvironment:", id, (id)env_out);
		CFRelease(env_out);
	}
	MSG1(void, cfg, "setCreatesNewApplicationInstance:", BOOL, NO);
	done_copy = completion ? Block_copy(completion) : NULL;
	if (role &&
	    MSG1(BOOL, role, "isEqual:", id, (id)CFSTR("application"))) {
		fallback_pid = 0;
		MSG1(void, cfg,
		     "setAllowsRunningApplicationSubstitution:", BOOL, NO);
		if (mak4_flag(mak4_get(item, "running")) &&
		    !mak4_flag(mak4_get(item, "hidden"))) {
			dock_running = MSG(int, self, "nativeDockRunning");
			pids = arr_val(mak4_get(item, "pids"));
			n = mak4_count(pids);
			for (i = 0; i < n; i++) {
				entry = mak4_at(pids, i);
				pid = MSG(pid_t, entry, "intValue");
				if (pid <= 0)
					continue;
				st = MSG1(enum mak4_app_window_state, self,
				          "windowStateForPID:", pid_t, pid);
				if (st == MAK4_APP_WINDOWS_ONSCREEN) {
					fallback_pid = 0;
					break;
				}
				if (!fallback_pid &&
				    mak4_app_needs_window_fallback(
					    dock_running, st))
					fallback_pid = pid;
			}
		}
		w = weak_retain(s->weak_self);
		{
			void (^app_done)(id, id) = ^(id app, id err) {
			  pid_t target_pid =
				  app ? MSG(pid_t, app, "processIdentifier") :
					0;
			  struct dispatch_weak_ctx *bg;
			  struct dispatch_weak_ctx *fg;

			  if (!target_pid)
				  target_pid = fallback_pid;
			  if (!err && fallback_pid > 0 && target_pid > 0 &&
			      (bg = calloc(1, sizeof(*bg)))) {
				  bg->weak = weak_retain(w);
				  bg->pid = target_pid;
				  dispatch_async_f(
					  dispatch_get_global_queue(
						  QOS_CLASS_USER_INITIATED, 0),
					  bg, present_win_bg);
			  }
			  weak_release(w);
			  if ((fg = calloc(1, sizeof(*fg)))) {
				  fg->done = done_copy;
				  if (err) {
					  CFRetain(err);
					  fg->obj = err;
				  }
				  dispatch_async_f(dispatch_get_main_queue(),
					           fg, finish_action_fg);
			  } else if (done_copy) {
				  Block_release(done_copy);
			  }
			};
			MSG3(void, self,
			     "openApplication:configuration:completion:", id,
			     url, id, cfg, void (^)(id, id), app_done);
		}
	} else {
		void (^url_done)(id, id) = ^(id app, id err) {
		  struct dispatch_weak_ctx *fg;

		  (void)app;
		  if ((fg = calloc(1, sizeof(*fg)))) {
			  fg->done = done_copy;
			  if (err) {
				  CFRetain(err);
				  fg->obj = err;
			  }
			  dispatch_async_f(dispatch_get_main_queue(), fg,
				           finish_action_fg);
		  } else if (done_copy) {
			  Block_release(done_copy);
		  }
		};
		MSG3(void, self, "openURL:configuration:completion:", id, url,
		     id, cfg, void (^)(id, id), url_done);
	}
}

static int
di_native_dock_running(id self, SEL cmd)
{
	id apps = MSG1(id, CLS("NSRunningApplication"),
	               "runningApplicationsWithBundleIdentifier:", id,
	               STR("com.apple.dock"));

	(void)self;
	(void)cmd;
	return mak4_count(apps) > 0;
}

static enum mak4_app_window_state
di_window_state_for_pid(id self, SEL cmd, pid_t pid)
{
	(void)self;
	(void)cmd;
	return mak4_app_window_state(pid);
}

static void
di_present_window_for_pid(id self, SEL cmd, pid_t pid)
{
	(void)self;
	(void)cmd;
	mak4_app_present_window(pid);
}

static void
di_reveal_url(id self, SEL cmd, id url)
{
	id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");
	id arr = MSG1(id, CLS("NSArray"), "arrayWithObject:", id, url);

	(void)self;
	(void)cmd;
	MSG1(void, ws, "activateFileViewerSelectingURLs:", id, arr);
}

static void
di_open_application(id self, SEL cmd, id url, id cfg, void (^done)(id, id))
{
	id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");

	(void)self;
	(void)cmd;
	MSG3(void, ws,
	     "openApplicationAtURL:configuration:completionHandler:", id, url,
	     id, cfg, void (^)(id, id), done);
}

static void
di_open_url(id self, SEL cmd, id url, id cfg, void (^done)(id, id))
{
	id ws = MSG(id, CLS("NSWorkspace"), "sharedWorkspace");

	(void)self;
	(void)cmd;
	MSG3(void, ws, "openURL:configuration:completionHandler:", id, url, id,
	     cfg, void (^)(id, id), done);
}

static Class
init_dock_items_class(void *stub, uintptr_t arg)
{
	Class cls;
	Protocol *proto;

	(void)stub;
	(void)arg;
	if (dock_items_class)
		return dock_items_class;
	if ((cls = objc_lookUpClass("MAK4DockItems"))) {
		dock_items_offset =
			ivar_getOffset(class_getInstanceVariable(cls, "data"));
		dock_items_class = cls;
		return cls;
	}
	cls = objc_allocateClassPair(objc_getClass("NSObject"),
	                             "MAK4DockItems", 0);
	if (!cls)
		return Nil;
	if (!mak4_class_ivar(cls, "data", sizeof(struct dock_items_state *),
	                     "^v") ||
	    !mak4_class_method(cls, "init", (IMP)di_init, "@@:") ||
	    !mak4_class_method(cls, "dealloc", (IMP)di_dealloc, "v@:") ||
	    !mak4_class_method(cls, "items", (IMP)di_items, "@@:") ||
	    !mak4_class_method(cls, "revision", (IMP)di_revision, "Q@:") ||
	    !mak4_class_method(cls, "readPreferences",
	                       (IMP)di_read_preferences, "@@:") ||
	    !mak4_class_method(cls, "runningApplications",
	                       (IMP)di_running_applications, "@@:") ||
	    !mak4_class_method(cls, "activeApplication",
	                       (IMP)di_active_application, "@@:") ||
	    !mak4_class_method(cls, "badges", (IMP)di_badges, "@@:") ||
	    !mak4_class_method(cls, "setBadges:", (IMP)di_set_badges,
	                       "v@:@") ||
	    !mak4_class_method(cls, "changed", (IMP)di_changed, "@?@:") ||
	    !mak4_class_method(cls, "setChanged:", (IMP)di_set_changed,
	                       "v@:@?") ||
	    !mak4_class_method(cls, "itemWithID:", (IMP)di_item_with_id,
	                       "@@:@") ||
	    !mak4_class_method(cls, "snapshot", (IMP)di_snapshot, "@@:") ||
	    !mak4_class_method(cls, "refresh", (IMP)di_refresh, "v@:") ||
	    !mak4_class_method(cls, "publish", (IMP)di_publish, "v@:") ||
	    !mak4_class_method(cls, "schedule", (IMP)di_schedule, "v@:") ||
	    !mak4_class_method(cls, "preferencesChanged",
	                       (IMP)di_preferences_changed, "v@:") ||
	    !mak4_class_method(cls, "preferencesFileChanged",
	                       (IMP)di_preferences_file_changed, "B@:") ||
	    !mak4_class_method(cls, "subscribe:", (IMP)di_subscribe,
	                       "@@:@?") ||
	    !mak4_class_method(cls, "unsubscribe:", (IMP)di_unsubscribe,
	                       "v@:@") ||
	    !mak4_class_method(cls, "start", (IMP)di_start, "v@:") ||
	    !mak4_class_method(cls, "stop", (IMP)di_stop, "v@:") ||
	    !mak4_class_method(cls, "beginObserving", (IMP)di_begin_observing,
	                       "v@:") ||
	    !mak4_class_method(cls, "removeObservers",
	                       (IMP)di_remove_observers, "v@:") ||
	    !mak4_class_method(cls, "endObserving", (IMP)di_end_observing,
	                       "v@:") ||
	    !mak4_class_method(cls, "openItem:completion:", (IMP)di_open_item,
	                       "v@:@@?") ||
	    !mak4_class_method(cls, "appMenuEntriesForPID:",
	                       (IMP)di_app_menu_entries, "@@:i") ||
	    !mak4_class_method(cls, "fallbackWindowsForPID:active:",
	                       (IMP)di_fallback_windows, "@@:iB") ||
	    !mak4_class_method(cls, "isPIDUnresponsive:",
	                       (IMP)di_is_pid_unresponsive, "B@:i") ||
	    !mak4_class_method(cls, "recentDocumentsForBundle:",
	                       (IMP)di_recent_documents, "@@:@") ||
	    !mak4_class_method(cls, "pluginItemsForURL:", (IMP)di_plugin_items,
	                       "@@:@") ||
	    !mak4_class_method(cls, "opensAtLoginForURL:",
	                       (IMP)di_opens_at_login, "B@:@") ||
	    !mak4_class_method(cls, "copyManagedDisplaySpaces",
	                       (IMP)di_copy_managed_display_spaces,
	                       "^{__CFArray=}@:") ||
	    !mak4_class_method(cls, "spaceBindingForBundle:",
	                       (IMP)di_space_binding, "@@:@") ||
	    !mak4_class_method(cls, "currentModifierFlags",
	                       (IMP)di_current_modifier_flags, "Q@:") ||
	    !mak4_class_method(cls, "visibleOtherApplicationCountForItem:",
	                       (IMP)di_visible_other_app_count, "Q@:@") ||
	    !mak4_class_method(cls, "resolvedDisplayID:",
	                       (IMP)di_resolved_display_id, "I@:I") ||
	    !mak4_class_method(
		    cls,
		    "performAppMenuPID:command:tag:modifiers:display:title:",
		    (IMP)di_perform_app_menu, "v@:iIQIi@") ||
	    !mak4_class_method(cls, "focusWindowPID:wid:",
	                       (IMP)di_focus_window, "v@:iI") ||
	    !mak4_class_method(cls, "setOtherOption:value:forURL:",
	                       (IMP)di_set_other_option, "v@:@@@") ||
	    !mak4_class_method(cls, "removeOtherURL:",
	                       (IMP)di_remove_other_url, "v@:@") ||
	    !mak4_class_method(cls, "setSpaceBinding:forBundle:pids:",
	                       (IMP)di_set_space_binding, "v@:@@@") ||
	    !mak4_class_method(cls, "setKept:forURL:bundle:label:",
	                       (IMP)di_set_kept, "v@:B@@@") ||
	    !mak4_class_method(cls, "setOpensAtLogin:forURL:",
	                       (IMP)di_set_opens_at_login, "v@:B@") ||
	    !mak4_class_method(cls, "hideOthersKeepingPIDs:",
	                       (IMP)di_hide_others, "v@:@") ||
	    !mak4_class_method(cls, "relaunchFinderPID:",
	                       (IMP)di_relaunch_finder, "v@:i") ||
	    !mak4_class_method(cls, "forceQuitPID:", (IMP)di_force_quit,
	                       "v@:i") ||
	    !mak4_class_method(cls, "showAllWindowsForApp:",
	                       (IMP)di_show_all_windows, "v@:@") ||
	    !mak4_class_method(cls, "contextMenuForItem:",
	                       (IMP)di_context_menu, "@@:@") ||
	    !mak4_class_method(cls, "contextMenuForItem:displayID:",
	                       (IMP)di_context_menu_display, "@@:@I") ||
	    !mak4_class_method(cls,
	                       "addOptionsSectionTo:item:app:bundle:isFinder:",
	                       (IMP)di_add_options_section, "v@:@@@@B") ||
	    !mak4_class_method(cls, "contextMenuForOtherItem:role:",
	                       (IMP)di_context_menu_for_other, "@@:@@") ||
	    !mak4_class_method(cls, "buildContextMenuForItem:displayID:",
	                       (IMP)di_build_context_menu, "@@:@I") ||
	    !mak4_class_method(
		    cls,
		    "addAppItems:to:pid:identity:displayID:hasWindowsOut:",
		    (IMP)di_add_app_items, "v@:@@@@I^B") ||
	    !mak4_class_method(cls, "appMenuAction:", (IMP)di_app_menu_action,
	                       "v@:@") ||
	    !mak4_class_method(cls, "contextAction:", (IMP)di_context_action,
	                       "v@:@") ||
	    !mak4_class_method(cls, "handleContextAction:",
	                       (IMP)di_handle_context_action, "v@:@") ||
	    !mak4_class_method(cls, "performAction:item:completion:",
	                       (IMP)di_perform_action, "v@:Q@@?") ||
	    !mak4_class_method(cls, "nativeDockRunning",
	                       (IMP)di_native_dock_running, "i@:") ||
	    !mak4_class_method(cls, "windowStateForPID:",
	                       (IMP)di_window_state_for_pid, "I@:i") ||
	    !mak4_class_method(cls, "presentWindowForPID:",
	                       (IMP)di_present_window_for_pid, "v@:i") ||
	    !mak4_class_method(cls, "revealURL:", (IMP)di_reveal_url,
	                       "v@:@") ||
	    !mak4_class_method(cls,
	                       "openApplication:configuration:completion:",
	                       (IMP)di_open_application, "v@:@@@?") ||
	    !mak4_class_method(cls, "openURL:configuration:completion:",
	                       (IMP)di_open_url, "v@:@@@?")) {
		objc_disposeClassPair(cls);
		return Nil;
	}
	if ((proto = objc_getProtocol("MAK4TaskModelSource")))
		class_addProtocol(cls, proto);
	objc_registerClassPair(cls);
	dock_items_offset =
		ivar_getOffset(class_getInstanceVariable(cls, "data"));
	dock_items_class = cls;
	return cls;
}

__attribute__((constructor)) static void
dock_items_ctor(void)
{
	if (objc_getClass("NSObject"))
		init_dock_items_class(NULL, 0);
}

Class
mak4_dock_items_class(void)
{
	return init_dock_items_class(NULL, 0);
}

const struct objc_class_stub mak4_dock_items_stub __asm(
	"_OBJC_CLASS_$_MAK4DockItems") = { 1, init_dock_items_class };

id
mak4_dock_items_create(void)
{
	id obj =
		MSG(id, MSG(id, (id)mak4_dock_items_class(), "alloc"), "init");

	return obj ? MSG(id, obj, "autorelease") : nil;
}
