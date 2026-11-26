/* Dock item context menus, space assignments, options and actions. */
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

extern id NSWorkspaceDidActivateApplicationNotification,
	NSWorkspaceApplicationKey;

static void
add_submenu(id menu, const char *title, id sub)
{
	MV1(MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	         STR(title), SEL, 0, id, STR("")),
	    "setSubmenu:", id, sub);
}

static void
set_mixed_mark(id item, int edited)
{
	MV1(item, "setState:", long, -1L);
	MV1(item, "setMixedStateImage:", id, mkd_dock_mark_image(edited));
}

static id
new_menu_item(id title, SEL action)
{
	return mkd_ar(MSG3(id, MID(CLS("NSMenuItem"), "alloc"),
	                   "initWithTitle:action:keyEquivalent:", id,
	                   (title ? title : STR("")), SEL, action, id,
	                   STR("")));
}

static id
new_menu(id title)
{
	id menu = MSG1(id, MID(CLS("NSMenu"), "alloc"), "initWithTitle:", id,
	               (title ? title : STR("")));

	MV1(menu, "setAutoenablesItems:", BOOL, NO);
	return mkd_ar(menu);
}

static id
section_header(id title)
{
	id s = title ? title : STR("");
	id item;

	if (mkd_responds(CLS("NSMenuItem"), "sectionHeaderWithTitle:"))
		return MSG1(id, CLS("NSMenuItem"),
		            "sectionHeaderWithTitle:", id, s);
	item = new_menu_item(s, 0);
	MV1(item, "setEnabled:", BOOL, NO);
	return item;
}

id
items_context_menu_for_item(id self, SEL cmd, id ident)
{
	(void)cmd;
	return MSG2(id, self, "contextMenuForItem:displayID:", id, ident,
	            CGDirectDisplayID, 0);
}

id
items_space_binding(id self, SEL cmd, id bundle)
{
	id bindings = 0, binding = 0;

	(void)self;
	(void)cmd;
	if (mkd_length(bundle)) {
		CFPreferencesAppSynchronize(CFSTR("com.apple.spaces"));
		bindings = mkd_ar((id)CFPreferencesCopyAppValue(
			CFSTR("app-bindings"), CFSTR("com.apple.spaces")));
	}
	if (mkd_kind(bindings, "NSDictionary"))
		binding = MSG1(id, bindings, "objectForKey:", id,
		               MID(bundle, "lowercaseString"));
	if (!mkd_kind(binding, "NSString"))
		return 0;
	return binding;
}

/* Whether a visible regular app outside keep_pids runs; with hide, hide
 * every such app instead. */
static size_t
other_visible_apps(id keep_pids, int hide)
{
	size_t nkeep = mkd_count(keep_pids), i, n;
	pid_t only = 0, pid;
	id keep = 0, apps, app;

	if (nkeep == 1)
		only = MSG(int, mkd_at(keep_pids, 0), "intValue");
	if (nkeep > 1)
		keep = MSG1(id, CLS("NSSet"), "setWithArray:", id, keep_pids);
	apps = MID(mkd_ws(), "runningApplications");
	n = mkd_count(apps);
	for (i = 0; i < n; i++) {
		app = mkd_at(apps, i);
		if (ML(app, "activationPolicy") != 0 ||
		    MB(app, "isTerminated") || MB(app, "isHidden"))
			continue;
		pid = MSG(pid_t, app, "processIdentifier");
		if (nkeep == 1 && pid == only)
			continue;
		if (keep && mkd_has(keep, mkd_integer(pid)))
			continue;
		if (!hide)
			return 1;
		MB(app, "hide");
	}
	return 0;
}

size_t
items_visible_other_count(id self, SEL cmd, id item)
{
	(void)self;
	(void)cmd;
	return other_visible_apps(array_or_empty(mkd_get(item, "pids")), 0);
}

/* Run an app menu command, retrying once on a fresh port; a window item
 * (command 1) also switches to and activates the window of that title. */
void
items_perform_app_menu(id self, SEL cmd, pid_t pid, uint32_t command,
                       uint64_t tag, uint32_t mods, int32_t display, id title)
{
	mach_port_t port = mkd_app_menu_port_for_pid(pid);
	struct mkd_app_window windows[MAX_WINDOWS];
	const char *name;
	size_t n, i;
	int attempt;

	(void)self;
	(void)cmd;
	for (attempt = 0; attempt < 2 && port; attempt++) {
		if (!mkd_app_menu_perform_with_display(port, command, tag,
		                                        mods, display))
			break;
		if (!attempt) {
			mkd_app_menu_invalidate_pid(pid);
			port = mkd_app_menu_port_for_pid(pid);
		}
	}
	if (command != 1 || !mkd_length(title))
		return;
	if (!(name = mkd_utf8(title)) || !*name)
		return;
	n = app_window_list(pid, NULL, windows, MAX_WINDOWS);
	for (i = 0; i < n && i < MAX_WINDOWS; i++) {
		if (strcmp(windows[i].title, name))
			continue;
		if (windows[i].space_id)
			switch_to_space(mkd_skylight_conn(),
			                windows[i].space_id);
		activate_window(pid, windows[i].wid);
		break;
	}
}

/* Set key to value on the right-side tile for url, or remove the tile. */
static void
update_other_tile(id url, id key, id value, int remove)
{
	id rows;

	if (!url || (!remove && (!mkd_length(key) || !value)))
		return;
	rows = mkd_dock_update_other_rows(
		read_pref(CFSTR("com.apple.dock"), CFSTR("persistent-others")),
		url, key, value, remove);
	if (rows)
		write_pref(CFSTR("com.apple.dock"), CFSTR("persistent-others"),
		           rows, 1);
}

void
items_set_other_option(id self, SEL cmd, id key, id value, id url)
{
	(void)self;
	(void)cmd;
	update_other_tile(url, key, value, 0);
}

/* Store the Spaces binding of bundle (a Space UUID, "AllSpaces" or none)
 * and apply it to the session and the running pids. */
void
items_set_space_binding(id self, SEL cmd, id value, id bundle, id pids)
{
	int (*set_bindings)(int, CFDictionaryRef);
	int (*assign)(int, int32_t, uint64_t);
	int (*assign_all)(int, int32_t);
	id old, bindings, key;
	int cid, all;
	CFArrayRef displays;
	CFDictionaryRef session_bindings;
	uint64_t space;
	size_t i, count;
	pid_t pid;

	(void)self;
	(void)cmd;
	set_bindings = dock_skylight_sym(SLS_SET_APP_BINDINGS);
	assign = dock_skylight_sym(SLS_ASSIGN_TO_SPACE);
	assign_all = dock_skylight_sym(SLS_ASSIGN_TO_ALL_SPACES);
	count = mkd_count(pids);
	if (!mkd_length(bundle))
		return;
	key = MID(bundle, "lowercaseString");
	old = read_pref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"));
	if (mkd_kind(old, "NSDictionary"))
		bindings = MID(old, "mutableCopy");
	else
		bindings = MC("NSMutableDictionary", "new");
	if (mkd_length(value))
		mkd_set(bindings, key, value);
	else
		mkd_del(bindings, key);
	write_pref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"), bindings,
	           0);
	if ((cid = mkd_skylight_conn()) &&
	    (displays = copy_display_spaces())) {
		all = mkd_length(value) &&
		      same_string((CFStringRef)value, CFSTR("AllSpaces"));
		space = 0;
		if (!all && mkd_length(value))
			space = space_id_for_uuid(displays,
			                          (CFStringRef)value);
		if (set_bindings &&
		    (session_bindings = mkd_dock_ws_bindings_build(
			     (CFDictionaryRef)bindings, displays))) {
			set_bindings(cid, session_bindings);
			CFRelease(session_bindings);
		}
		for (i = 0; i < count && i < 64; i++) {
			pid = MSG(int, mkd_at(pids, i), "intValue");
			if (pid <= 0)
				continue;
			if (all && assign_all)
				assign_all(cid, pid);
			else if (assign)
				assign(cid, pid, space);
		}
		CFRelease(displays);
	}
	CFRelease(bindings);
}

/* A persistent-apps row for app, as the Dock writes one. */
static id
new_app_tile(id app, id bundle, id label)
{
	id file, tile, row, name;
	CFDataRef book;

	file = mkd_dict();
	mkd_put(file, "_CFURLString", MID(app, "absoluteString"));
	mkd_put(file, "_CFURLStringType", mkd_integer(15));
	tile = mkd_dict();
	mkd_put(tile, "file-data", file);
	name = label;
	if (!name)
		name = MID(MID(app, "URLByDeletingPathExtension"),
		           "lastPathComponent");
	mkd_put(tile, "file-label", (name ? name : STR("")));
	mkd_put(tile, "file-type", mkd_integer(41));
	if (mkd_length(bundle))
		mkd_put(tile, "bundle-identifier", bundle);
	if ((book = CFURLCreateBookmarkData(0, (CFURLRef)app, 0, 0, 0, 0))) {
		mkd_put(tile, "book", (id)book);
		CFRelease(book);
	}
	row = mkd_dict();
	mkd_put(row, "GUID", mkd_num_u(arc4random()));
	mkd_put(row, "tile-data", tile);
	mkd_put(row, "tile-type", STR("file-tile"));
	return row;
}

void
items_set_kept(id self, SEL cmd, BOOL keep, id app, id bundle, id label)
{
	id old, rows;
	long found;

	(void)self;
	(void)cmd;
	if (!app)
		return;
	old = read_pref(CFSTR("com.apple.dock"), CFSTR("persistent-apps"));
	if (mkd_kind(old, "NSArray"))
		rows = MID(old, "mutableCopy");
	else
		rows = MC("NSMutableArray", "new");
	found = find_tile_row(rows, app, bundle);
	if (keep && found < 0) {
		mkd_add(rows, new_app_tile(app, bundle, label));
	} else if (!keep && found >= 0) {
		MV1(rows, "removeObjectAtIndex:", size_t, (size_t)found);
	} else {
		CFRelease(rows);
		return;
	}
	write_pref(CFSTR("com.apple.dock"), CFSTR("persistent-apps"), rows, 1);
	CFRelease(rows);
}

void
items_force_quit(id self, SEL cmd, pid_t pid)
{
	id app = MSG1(id, CLS("NSRunningApplication"),
	              "runningApplicationWithProcessIdentifier:", pid_t, pid);

	(void)self;
	(void)cmd;
	if (app && !MB(app, "forceTerminate"))
		kill(pid, SIGKILL);
}

static void
open_finder(id url)
{
	open_url_ws(1, url,
	            MC("NSWorkspaceOpenConfiguration", "configuration"), 0);
}

/* Quit Finder (forcing it after 500 ms) and open it again. */
void
items_relaunch_finder(id self, SEL cmd, pid_t pid)
{
	id finder =
		MSG1(id, CLS("NSRunningApplication"),
		     "runningApplicationWithProcessIdentifier:", pid_t, pid);
	id url;
	pid_t finder_pid;

	(void)self;
	(void)cmd;
	url = finder ? MID(finder, "bundleURL") : 0;
	if (!url)
		url = MSG1(id, CLS("NSURL"), "fileURLWithPath:", id,
		           STR("/System/Library/CoreServices/Finder.app"));
	if (!finder || MB(finder, "isTerminated")) {
		open_finder(url);
		return;
	}
	finder_pid = MSG(pid_t, finder, "processIdentifier");
	if (is_app_unresponsive(finder_pid))
		MB(finder, "forceTerminate");
	else
		MB(finder, "terminate");
	CFRetain(finder);
	CFRetain(url);
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0),
	               ^{
			 if (!MB(finder, "isTerminated") &&
			     !mkd_exit_wait(finder_pid, 500) &&
			     !MB(finder, "isTerminated")) {
				 MB(finder, "forceTerminate");
				 mkd_exit_wait(finder_pid, 500);
			 }
			 dispatch_async(dispatch_get_main_queue(), ^{
			   open_finder(url);
			   CFRelease(url);
			   CFRelease(finder);
			 });
		       });
}

/* Show the app's windows with App Exposé, activating it first and waiting
 * up to 1.5 s for the activation when it is in the background. */
void
items_show_all_windows(id self, SEL cmd, id app)
{
	pid_t pid;
	id center;
	__block id token = 0;
	__block dispatch_source_t timer = 0;
	__block int fired = 0;
	void (^finish)(void);

	(void)self;
	(void)cmd;
	if (!app || MB(app, "isTerminated"))
		return;
	pid = MSG(pid_t, app, "processIdentifier");
	if (MB(app, "isActive")) {
		expose_or_focus(pid);
		return;
	}
	center = (id)CFRetain(mkd_ws_nc());
	timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                               dispatch_get_main_queue());
	finish = ^{
	  fired = 1;
	  remove_observer(center, &token);
	  mkd_cancel_source(&timer);
	};
	token = mkd_addobs(
		center, NSWorkspaceDidActivateApplicationNotification, 0,
		MC("NSOperationQueue", "mainQueue"), ^(id note) {
		  id info = MID(note, "userInfo");
		  id activated = info ? MSG1(id, info, "objectForKey:", id,
		                             NSWorkspaceApplicationKey) :
		                        0;

		  if (fired || !activated ||
		      MSG(pid_t, activated, "processIdentifier") != pid)
			  return;
		  finish();
		  expose_or_focus(pid);
		});
	if (token)
		CFRetain(token);
	if (timer) {
		dispatch_source_set_timer(
			timer,
			dispatch_time(0, (int64_t)(1500 * NSEC_PER_MSEC)),
			DISPATCH_TIME_FOREVER, 50 * NSEC_PER_MSEC);
		dispatch_source_set_event_handler(timer, ^{
		  if (!fired)
			  finish();
		});
		dispatch_source_set_cancel_handler(timer, ^{
		  CFRelease(center);
		});
		dispatch_resume(timer);
	} else {
		remove_observer(center, &token);
		CFRelease(center);
	}
	if (MB(app, "isHidden"))
		MB(app, "unhide");
	MSG1(BOOL, app, "activateWithOptions:", size_t, 2UL);
}

void
items_focus_window(id self, SEL cmd, pid_t pid, uint32_t wid)
{
	(void)self;
	(void)cmd;
	focus_window_async(pid, wid);
}

void
items_set_opens_at_login(id self, SEL cmd, BOOL on, id app)
{
	(void)self;
	(void)cmd;
	mkd_dock_login_item(app, 1, on != 0);
}

static void
add_label(id menu, const char *title)
{
	id item = new_menu_item(STR(title), 0);

	MV1(item, "setEnabled:", BOOL, NO);
	MV1(menu, "addItem:", id, item);
}

static void
set_indent(id item, id entry)
{
	id v = mkd_get(entry, "indent");
	long indent;

	if (mkd_kind(v, "NSNumber") && (indent = mkd_int(v)) > 0)
		MV1(item, "setIndentationLevel:", long, indent);
}

/* Add a contextAction: item; its represented object is ident, or the pair
 * (ident, extra). */
static id
add_entry(id self, id menu, id ident, id title, int action, int on, id extra)
{
	id item = new_menu_item(title, MKD_SEL("contextAction:")), rep = ident;

	if (extra) {
		id pair[2] = { ident ? ident : STR(""), extra };

		rep = MSG2(id, CLS("NSArray"), "arrayWithObjects:count:", id *,
		           pair, size_t, 2UL);
	}
	MV1(item, "setTarget:", id, self);
	MV1(item, "setTag:", long, (long)action);
	MV1(item, "setState:", long, (on ? 1L : 0L));
	MV1(item, "setRepresentedObject:", id, rep);
	MV1(menu, "addItem:", id, item);
	return item;
}

/* A separator, unless the menu is empty or already ends with one. */
static void
add_separator(id menu)
{
	id last;

	if (!ML(menu, "numberOfItems"))
		return;
	last = MID(MID(menu, "itemArray"), "lastObject");
	if (last && MB(last, "isSeparatorItem"))
		return;
	MV1(menu, "addItem:", id, MC("NSMenuItem", "separatorItem"));
}

/* An item and its Option-key alternate. */
static void
add_alternate_pair(id self, id menu, id ident, const char *title, int action,
                   const char *alt_title, int alt_action, int alt_enabled)
{
	id item = add_entry(self, menu, ident, STR(title), action, 0, 0);

	MV1(item, "setKeyEquivalentModifierMask:", size_t, 0UL);
	item = add_entry(self, menu, ident, STR(alt_title), alt_action, 0, 0);
	MV1(item, "setAlternate:", BOOL, YES);
	MV1(item, "setKeyEquivalentModifierMask:", size_t, MODIFIER_OPTION);
	if (!alt_enabled)
		MV1(item, "setEnabled:", BOOL, NO);
}

static void
add_options_tail(id self, id options, id ident, id url)
{
	if (url && MB(url, "isFileURL"))
		add_entry(self, options, ident, STR("Open at Login"),
		          ACTION_OPEN_AT_LOGIN,
		          MSG1(BOOL, self, "opensAtLoginForURL:", id, url) !=
		                  0,
		          0);
	add_entry(self, options, ident, STR("Show in Finder"),
	          ACTION_SHOW_IN_FINDER, 0, 0);
}

/* Add the "value-digit title|" choices of one stack option group up to its
 * closing '|'; return the text after it. */
static const char *
add_option_group(id self, id menu, id ident, const char *key,
                 const char *choices, long current)
{
	const char *end;
	char title[32];
	long value;
	id choice;

	while (*choices && *choices != '|') {
		value = *choices++ - '0';
		end = strchr(choices, '|');
		snprintf(title, 32, "%.*s", (int)(end - choices), choices);
		choice = mkd_dict();
		mkd_put(choice, "key", STR(key));
		mkd_put(choice, "value", mkd_integer(value));
		add_entry(self, menu, ident, STR(title),
		          ACTION_SET_OTHER_OPTION, value == current, choice);
		choices = end + 1;
	}
	return choices + 1;
}

/* The menu of a file, folder or URL tile on the right side of the Dock. */
static id
other_tile_menu(id self, id item, id role)
{
	static const char *const headers[3] = { "Sort by", "Display as",
	                                        "View content as" };
	static const char *const keys[3] = { "arrangement", "displayas",
	                                     "showas" };
	const char *choices =
		"1Name|2Date Added|3Date Modified|4Date Created|5Kind||"
		"1Folder|0Stack||1Fan|2Grid|3List|0Automatic|";
	id ident = mkd_get(item, "id");
	id label = string_or_nil(mkd_get(item, "label"));
	id menu = new_menu(label), options, v, title;
	int group, is_dir = string_is(role, CFSTR("directory"));
	long current;

	if (!is_dir && !string_is(role, CFSTR("file"))) {
		add_entry(self, menu, ident, STR("Remove from Dock"),
		          ACTION_REMOVE_OTHER, 0, 0);
		add_separator(menu);
		add_entry(self, menu, ident, STR("Open"), ACTION_OPEN, 0, 0);
		return menu;
	}
	if (is_dir) {
		for (group = 0; group < 3; group++) {
			v = mkd_get_string(item, keys[group]);
			/* Unset: sort by name, display as stack, automatic. */
			current = mkd_kind(v, "NSNumber") ? mkd_int(v) :
			                                     !group;
			if (group)
				add_separator(menu);
			MV1(menu, "addItem:", id,
			    section_header(STR(headers[group])));
			choices = add_option_group(self, menu, ident,
			                           keys[group], choices,
			                           current);
		}
		add_separator(menu);
	}
	options = new_menu(STR("Options"));
	add_entry(self, options, ident, STR("Remove from Dock"),
	          ACTION_REMOVE_OTHER, 0, 0);
	add_options_tail(self, options, ident,
	                 is_dir ? 0 : url_from_string(mkd_get(item, "url")));
	add_submenu(menu, "Options", options);
	add_separator(menu);
	if (mkd_length(label))
		title = format_string(CFSTR("Open \xe2\x80\x9c%@\xe2\x80\x9d"),
		                      label, 0);
	else
		title = STR("Open");
	add_entry(self, menu, ident, title, ACTION_OPEN, 0, 0);
	return menu;
}

/* The represented object of an app menu item: what appMenuAction: needs
 * to run its command. */
static id
app_entry_target(id entry, id command, id pid, id ident,
                 CGDirectDisplayID display, id name)
{
	id rep = mkd_dict(), tag;

	mkd_put(rep, "id", (ident ? ident : STR("")));
	mkd_put(rep, "pid", pid);
	mkd_put(rep, "command",
	         mkd_num_u(MSG(unsigned int, command, "unsignedIntValue")));
	tag = mkd_get(entry, "tag");
	mkd_put(rep, "tag",
	         (mkd_kind(tag, "NSNumber") ? tag : mkd_integer(0)));
	mkd_put(rep, "display", mkd_num_u(display));
	mkd_put(rep, "title", name);
	return rep;
}

/* Marks 1 and 2 are mixed and on; 3 and 4 the minimized and edited marks;
 * a string mark is on when it is a check mark. */
static void
set_app_entry_mark(id item, id entry)
{
	id mark = mkd_get(entry, "mark");
	int kind;

	if (mkd_kind(mark, "NSNumber")) {
		kind = MSG(int, mark, "intValue");
		if (kind == 1 || kind == 2)
			MV1(item, "setState:", long, (kind == 2 ? 1L : -1L));
		if (kind == 3 || kind == 4)
			set_mixed_mark(item, kind - 3);
	} else if (mkd_kind(mark, "NSString") && mkd_length(mark)) {
		MV1(item, "setState:", long,
		    (string_is(mark, CFSTR("\xe2\x9c\x93")) ? 1L : -1L));
	}
}

static id
app_entry_icon(id entry)
{
	id v = mkd_get(entry, "icon-path");

	if (mkd_kind(v, "NSString") && mkd_length(v))
		return mkd_dock_menu_icon(MKD_DOCK_ICON_PATH, 0, v);
	v = mkd_get(entry, "system-icon");
	if (mkd_kind(v, "NSNumber"))
		return mkd_dock_menu_icon(
			MKD_DOCK_ICON_HFS_TYPE,
			MSG(unsigned int, v, "unsignedIntValue"), 0);
	v = mkd_get(entry, "flat-icon");
	if (mkd_kind(v, "NSData"))
		return mkd_dock_menu_icon(MKD_DOCK_ICON_DATA, 0, v);
	return 0;
}

/* Add an app's own menu entries. Within a dynamic run, an entry whose
 * modifiers differ becomes the alternate of the one before it. */
static void
add_app_items(id self, id entries, id menu, id pid, id ident,
              CGDirectDisplayID display)
{
	int dynamic = 0, has_sub;
	size_t i, n = mkd_count(entries);
	id entry, name, item, sub, submenu, command, v;
	uint32_t mask;

	for (i = 0; i < n; i++) {
		entry = mkd_at(entries, i);
		if (!mkd_kind(entry, "NSDictionary"))
			continue;
		if (mkd_flag(mkd_get(entry, "separator"))) {
			MV1(menu, "addItem:", id,
			    MC("NSMenuItem", "separatorItem"));
			dynamic = 0;
			continue;
		}
		name = string_or_nil(mkd_get(entry, "name"));
		if (!name)
			name = STR("");
		if (mkd_flag(mkd_get(entry, "header"))) {
			item = section_header(name);
			dynamic = 0;
			set_indent(item, entry);
			MV1(menu, "addItem:", id, item);
			continue;
		}
		if (mkd_flag(mkd_get(entry, "dynamic-break")))
			dynamic = 0;
		item = new_menu_item(name, 0);
		sub = mkd_get(entry, "sub");
		if ((has_sub = mkd_kind(sub, "NSArray"))) {
			submenu = new_menu(name);
			add_app_items(self, sub, submenu, pid, ident, display);
			MV1(item, "setSubmenu:", id, submenu);
		}
		command = mkd_get(entry, "command");
		if (mkd_kind(command, "NSNumber") &&
		    (!has_sub ||
		     mkd_flag(mkd_get(entry, "parent-selectable")))) {
			MV1(item, "setTarget:", id, self);
			MV1(item, "setAction:", SEL,
			    MKD_SEL("appMenuAction:"));
			MV1(item, "setRepresentedObject:", id,
			    app_entry_target(entry, command, pid, ident,
			                     display, name));
		}
		v = mkd_get(entry, "enabled");
		MV1(item, "setEnabled:", BOOL, (!v || mkd_flag(v)));
		set_indent(item, entry);
		set_app_entry_mark(item, entry);
		v = mkd_get(entry, "icon-enabled");
		if (!v || mkd_flag(v))
			mkd_dock_set_item_image(item, app_entry_icon(entry));
		v = mkd_get(entry, "dynamic");
		if (!mkd_kind(v, "NSNumber")) {
			dynamic = 0;
		} else {
			mask = mkd_app_menu_decode_dynamic_modifiers(
				MSG(unsigned int, v, "unsignedIntValue"));
			if (mask && dynamic) {
				MV1(item, "setAlternate:", BOOL, YES);
				MV1(item, "setKeyEquivalent:", id, STR(""));
				MV1(item,
				    "setKeyEquivalentModifierMask:", size_t,
				    mask);
			} else {
				MV1(item,
				    "setKeyEquivalentModifierMask:", size_t,
				    0UL);
				dynamic = 1;
			}
		}
		MV1(menu, "addItem:", id, item);
	}
}

/* The display under the mouse, else the main screen's. */
static CGDirectDisplayID
display_under_mouse(void)
{
	CGPoint loc = MSG(CGPoint, CLS("NSEvent"), "mouseLocation");
	id screen = mkd_screen_for_rect(CGRectMake(loc.x, loc.y, 1, 1));
	id number;

	if (!screen)
		screen = MC("NSScreen", "mainScreen");
	number = screen ? mkd_get(MID(screen, "deviceDescription"),
	                          "NSScreenNumber") :
	                  0;
	return number ? MSG(unsigned int, number, "unsignedIntValue") : 0;
}

/* Whether the app's own menu lists its windows (command 1). */
static int
has_window_entries(id entries)
{
	size_t i, n = mkd_count(entries);
	id entry, command;

	for (i = 0; i < n; i++) {
		entry = mkd_at(entries, i);
		command = 0;
		if (mkd_kind(entry, "NSDictionary"))
			command = mkd_get(entry, "command");
		if (mkd_kind(command, "NSNumber") &&
		    MSG(unsigned int, command, "unsignedIntValue") == 1)
			return 1;
	}
	return 0;
}

/* Window items found by the panel itself; returns how many. */
static size_t
add_fallback_windows(id self, id menu, id ident, id item, id pid)
{
	id windows, w, title, target, entry, wid;
	size_t i, n;

	windows = MSG2(id, self, "fallbackWindowsForPID:active:", pid_t,
	               MSG(int, pid, "intValue"), BOOL,
	               mkd_flag(mkd_get(item, "active")));
	n = mkd_count(windows);
	for (i = 0; i < n; i++) {
		w = mkd_at(windows, i);
		title = string_or_nil(mkd_get(w, "title"));
		if (!mkd_length(title))
			title = string_or_nil(mkd_get(item, "label"));
		target = mkd_dict();
		mkd_put(target, "pid", pid);
		wid = mkd_get(w, "wid");
		mkd_put(target, "wid", (wid ? wid : mkd_integer(0)));
		entry = add_entry(self, menu, ident,
		                  (title ? title : STR("Window")),
		                  ACTION_FOCUS_WINDOW,
		                  mkd_flag(mkd_get(w, "active")), target);
		/* 'gwin', the generic window icon. */
		mkd_dock_set_item_image(
			entry, mkd_dock_menu_icon(MKD_DOCK_ICON_HFS_TYPE,
			                          0x6777696e, 0));
		if (mkd_flag(mkd_get(w, "minimized")))
			set_mixed_mark(entry, 0);
	}
	return n;
}

static void
cg_snap_scope_end(struct dock_items **sp)
{
	struct dock_items *s = sp ? *sp : NULL;

	if (!s)
		return;
	s->cg_windows_scoped = 0;
	if (s->cg_windows_snap) {
		CFRelease(s->cg_windows_snap);
		s->cg_windows_snap = NULL;
	}
}

/* Each process's windows and own menu, or a not-responding label;
 * returns whether a process does not respond. */
static int
add_running_entries(id self, id menu, id item, id ident,
                    CGDirectDisplayID display)
{
	struct dock_items *s = dock_items_data(self);
	struct dock_items *__attribute__((
		cleanup(cg_snap_scope_end))) snap_guard = NULL;
	id pids = array_or_empty(mkd_get(item, "pids")), pid, own;
	size_t i, n = mkd_count(pids), windows;
	int unresponsive = 0;

	for (i = 0; i < n && !unresponsive; i++)
		unresponsive = MSG1(BOOL, self, "isPIDUnresponsive:", pid_t,
		                    MSG(int, mkd_at(pids, i), "intValue"));
	if (unresponsive) {
		add_label(menu, "Application Not Responding");
		return 1;
	}
	if (s) {
		if (s->cg_windows_snap) {
			CFRelease(s->cg_windows_snap);
			s->cg_windows_snap = NULL;
		}
		s->cg_windows_scoped = 1;
		snap_guard = s;
	}
	for (i = 0; i < n; i++) {
		pid = mkd_at(pids, i);
		own = MSG1(id, self, "appMenuEntriesForPID:", pid_t,
		           MSG(int, pid, "intValue"));
		if (!has_window_entries(own)) {
			windows = add_fallback_windows(self, menu, ident, item,
			                               pid);
			if (windows && mkd_count(own))
				add_separator(menu);
		}
		if (mkd_count(own))
			add_app_items(self, own, menu, pid, ident, display);
	}
	return 0;
}

static void
add_recent_documents(id self, id menu, id ident, id bundle)
{
	id docs, names, fm, doc, path, title, entry;
	size_t i, n;

	docs = MSG1(id, self, "recentDocumentsForBundle:", id, bundle);
	if (!(n = mkd_count(docs)))
		return;
	add_separator(menu);
	names = mkd_dock_recent_cached_names(docs);
	fm = MC("NSFileManager", "defaultManager");
	for (i = 0; i < n; i++) {
		doc = mkd_at(docs, i);
		path = MID(doc, "path");
		if (!mkd_length(path))
			continue;
		if (names && i < mkd_count(names))
			title = mkd_at(names, i);
		else
			title = MSG1(id, fm, "displayNameAtPath:", id, path);
		entry = add_entry(self, menu, ident, title, ACTION_OPEN_RECENT,
		                  0, doc);
		mkd_dock_set_item_image(
			entry,
			mkd_dock_menu_icon(MKD_DOCK_ICON_FILE, 0, path));
	}
}

/* The "Assign To" Space choices of the options menu. */
static void
add_space_choices(id self, id options, id ident, id bundle)
{
	struct mkd_space_choice choices[MAX_SPACE_CHOICES];
	CFArrayRef spaces;
	id binding;
	size_t i, n = 0;
	int visible = 0;

	spaces = MSG(CFArrayRef, self, "copyManagedDisplaySpaces");
	binding = MSG1(id, self, "spaceBindingForBundle:", id, bundle);
	if (spaces) {
		n = mkd_dock_space_menu_build(spaces, (CFStringRef)binding,
		                               choices, MAX_SPACE_CHOICES,
		                               &visible);
		CFRelease(spaces);
	}
	if (!visible || !n)
		return;
	add_separator(options);
	add_label(options, "Assign To");
	for (i = 0; i < n && i < MAX_SPACE_CHOICES; i++)
		MV1(add_entry(self, options, ident, STR(choices[i].title),
		              ACTION_ASSIGN_SPACE, choices[i].checked,
		              STR(choices[i].space_uuid)),
		    "setIndentationLevel:", long, 1L);
}

static void
add_running_tail(id self, id menu, id item, id ident, int finder,
                 int unresponsive)
{
	add_entry(self, menu, ident, STR("Show All Windows"),
	          ACTION_SHOW_ALL_WINDOWS, 0, 0);
	if (mkd_flag(mkd_get(item, "hidden")))
		add_entry(self, menu, ident, STR("Show"), ACTION_SHOW, 0, 0);
	else
		add_alternate_pair(self, menu, ident, "Hide", ACTION_HIDE,
		                   "Hide Others", ACTION_HIDE_OTHERS,
		                   MSG1(size_t, self,
		                        "visibleOtherApplicationCountForItem:",
		                        id, item) > 0);
	if (finder) {
		if (unresponsive ||
		    (MSG(size_t, self, "currentModifierFlags") &
		     MODIFIER_OPTION))
			add_entry(self, menu, ident, STR("Relaunch"),
			          ACTION_RELAUNCH, 0, 0);
	} else if (unresponsive) {
		add_entry(self, menu, ident, STR("Force Quit"),
		          ACTION_FORCE_QUIT, 0, 0);
	} else {
		add_alternate_pair(self, menu, ident, "Quit", ACTION_QUIT,
		                   "Force Quit", ACTION_FORCE_QUIT, 1);
	}
}

/* The Dock-style menu of an application tile. */
static id
build_context_menu(id self, id ident, CGDirectDisplayID display)
{
	id item = item_by_id(self, ident), role, menu, app, bundle, own,
	   options;
	int running, finder, unresponsive = 0, persistent;
	size_t i, n;

	if (!item || string_is(mkd_get(item, "role"), CFSTR("spacer")))
		return 0;
	role = string_or_nil(mkd_get(item, "role"));
	if (!role)
		role = STR("application");
	if (string_is(role, CFSTR("directory")) ||
	    string_is(role, CFSTR("file")) || string_is(role, CFSTR("url")))
		return other_tile_menu(self, item, role);
	menu = new_menu(mkd_get(item, "label"));
	app = url_from_string(mkd_get(item, "url"));
	if (app && !MB(app, "isFileURL"))
		app = 0;
	bundle = string_or_nil(mkd_get(item, "bundleIdentifier"));
	running = mkd_flag(mkd_get(item, "running"));
	finder = string_is(bundle, CFSTR("com.apple.finder"));
	if (!display)
		display = display_under_mouse();
	if (running) {
		unresponsive =
			add_running_entries(self, menu, item, ident, display);
	} else {
		own = MSG1(id, self, "pluginItemsForURL:", id, app);
		n = mkd_count(own);
		for (i = 0; i < n; i++)
			MV1(menu, "addItem:", id, mkd_at(own, i));
	}
	if (!finder && mkd_length(bundle))
		add_recent_documents(self, menu, ident, bundle);
	options = new_menu(STR("Options"));
	if (!finder && app) {
		persistent = mkd_flag(mkd_get(item, "persistent"));
		add_entry(
			self, options, ident,
			STR(persistent ? "Remove from Dock" : "Keep in Panel"),
			persistent ? ACTION_REMOVE_FROM_DOCK :
				     ACTION_KEEP_IN_PANEL,
			0, 0);
		add_options_tail(self, options, ident, app);
	}
	if (mkd_length(bundle))
		add_space_choices(self, options, ident, bundle);
	if (ML(options, "numberOfItems")) {
		add_separator(menu);
		add_submenu(menu, "Options", options);
	}
	add_separator(menu);
	if (running)
		add_running_tail(self, menu, item, ident, finder,
		                 unresponsive);
	else
		add_entry(self, menu, ident, STR("Open"), ACTION_OPEN, 0, 0);
	return menu;
}

id
items_context_menu(id self, SEL cmd, id ident, CGDirectDisplayID display)
{
	__block id menu = 0;

	(void)cmd;
	mkd_try_log("contextMenuForItem", ^{
	  menu = build_context_menu(self, ident, display);
	});
	return menu;
}

/* Hide, show, quit or show the windows of each process of item whose
 * bundle matches the tile; Relaunch and Force Quit act on every pid. */
static void
run_process_action(id self, id item, id bundle, long action)
{
	int finder = string_is(bundle, CFSTR("com.apple.finder"));
	id pids = array_or_empty(mkd_get(item, "pids")), proc;
	size_t i, n = mkd_count(pids);
	pid_t pid;

	for (i = 0; i < n; i++) {
		pid = MSG(int, mkd_at(pids, i), "intValue");
		proc = MSG1(id, CLS("NSRunningApplication"),
		            "runningApplicationWithProcessIdentifier:", pid_t,
		            pid);
		if (action == ACTION_RELAUNCH && finder) {
			MV1(self, "relaunchFinderPID:", pid_t, pid);
			return;
		}
		if (action == ACTION_FORCE_QUIT && !finder) {
			MV1(self, "forceQuitPID:", pid_t, pid);
			continue;
		}
		if (!proc || MB(proc, "isTerminated"))
			continue;
		if (mkd_get(item, "url") &&
		    !mkd_eq(normalized_url(MID(proc, "bundleURL")),
		             normalized_url_string(mkd_get(item, "url"))))
			continue;
		if (action == ACTION_SHOW_ALL_WINDOWS) {
			MV1(self, "showAllWindowsForApp:", id, proc);
			return;
		}
		if (action == ACTION_HIDE) {
			MB(proc, "hide");
		} else if (action == ACTION_SHOW) {
			MB(proc, "unhide");
			MSG1(BOOL, proc, "activateWithOptions:", size_t, 2UL);
		} else if (action == ACTION_QUIT &&
		           !string_is(MID(proc, "bundleIdentifier"),
		                      CFSTR("com.apple.finder"))) {
			MB(proc, "terminate");
		}
	}
}

static void
open_recent_document(id app, id doc)
{
	if (!app || !mkd_kind(doc, "NSURL"))
		return;
	MSG4(void, mkd_ws(),
	     "openURLs:withApplicationAtURL:configuration:completionHandler:",
	     id, MSG1(id, CLS("NSArray"), "arrayWithObject:", id, doc), id,
	     app, id, MC("NSWorkspaceOpenConfiguration", "configuration"), id,
	     0);
}

static void
run_context_action(id self, id sender)
{
	struct dock_items *s = dock_items_data(self);
	id rep = MID(sender, "representedObject");
	id ident = mkd_kind(rep, "NSArray") ? mkd_at(rep, 0) : rep;
	id extra = mkd_kind(rep, "NSArray") ? mkd_at(rep, 1) : 0;
	id item = item_by_id(self, ident), bundle, url, app;
	long action = ML(sender, "tag");

	if (!item)
		return;
	bundle = mkd_get(item, "bundleIdentifier");
	url = item_url(s, item);
	app = url && MB(url, "isFileURL") ? url : 0;
	switch (action) {
	case ACTION_FOCUS_WINDOW:
		MV2(self, "focusWindowPID:wid:", pid_t,
		    MSG(int, mkd_get(extra, "pid"), "intValue"), uint32_t,
		    MSG(unsigned int, mkd_get(extra, "wid"),
		        "unsignedIntValue"));
		break;
	case ACTION_OPEN_RECENT:
		open_recent_document(app, extra);
		break;
	case ACTION_KEEP_IN_PANEL: /* FALLTHROUGH */
	case ACTION_REMOVE_FROM_DOCK:
		MSG4(void, self, "setKept:forURL:bundle:label:", BOOL,
		     action == ACTION_KEEP_IN_PANEL, id, app, id, bundle, id,
		     mkd_get(item, "label"));
		break;
	case ACTION_OPEN_AT_LOGIN:
		MV2(self, "setOpensAtLogin:forURL:", BOOL,
		    ML(sender, "state") != 1L, id, app);
		break;
	case ACTION_ASSIGN_SPACE:
		MSG3(void, self, "setSpaceBinding:forBundle:pids:", id,
		     mkd_length(extra) ? extra : 0, id, bundle, id,
		     array_or_empty(mkd_get(item, "pids")));
		break;
	case ACTION_SET_OTHER_OPTION:
		MSG3(void, self, "setOtherOption:value:forURL:", id,
		     string_or_nil(mkd_get(extra, "key")), id,
		     mkd_get(extra, "value"), id, url);
		break;
	case ACTION_REMOVE_OTHER:
		MV1(self, "removeOtherURL:", id, url);
		break;
	case ACTION_HIDE_OTHERS:
		MV1(self, "hideOthersKeepingPIDs:", id,
		    array_or_empty(mkd_get(item, "pids")));
		break;
	case ACTION_OPEN: /* FALLTHROUGH */
	case ACTION_SHOW_IN_FINDER:
		items_perform_action(self, 0,
		                     action == ACTION_SHOW_IN_FINDER ?
		                             MKDDockActionReveal :
		                             MKDDockActionOpen,
		                     mkd_get(item, "id"), 0);
		break;
	default:
		run_process_action(self, item, bundle, action);
		break;
	}
}

void
items_hide_others(id self, SEL cmd, id keep_pids)
{
	(void)self;
	(void)cmd;
	other_visible_apps(keep_pids, 1);
}

void
items_remove_other_url(id self, SEL cmd, id url)
{
	(void)self;
	(void)cmd;
	update_other_tile(url, 0, 0, 1);
}

void
items_reveal_url(id self, SEL cmd, id url)
{
	(void)self;
	(void)cmd;
	MV1(mkd_ws(), "activateFileViewerSelectingURLs:", id,
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, url));
}

void
items_context_action(id self, SEL cmd, id sender)
{
	(void)cmd;
	mkd_try_log("contextAction", ^{
	  run_context_action(self, sender);
	});
}

/* AppKit modifier flags as the Carbon modifiers the app menu expects. */
static uint32_t
carbon_modifiers(size_t flags)
{
	uint32_t mods = 0;

	if (flags & MODIFIER_COMMAND)
		mods |= 0x100u;
	if (flags & MODIFIER_SHIFT)
		mods |= 0x200u;
	if (flags & MODIFIER_OPTION)
		mods |= 0x800u;
	if (flags & MODIFIER_CONTROL)
		mods |= 0x1000u;
	return mods;
}

void
items_app_menu_action(id self, SEL cmd, id sender)
{
	(void)cmd;
	mkd_try_log("appMenuAction", ^{
	  id target = MID(sender, "representedObject");
	  id ident = mkd_get(target, "id");
	  uint32_t mods;

	  if (mkd_length(ident) && !item_by_id(self, ident))
		  return;
	  mods = carbon_modifiers(MSG(size_t, self, "currentModifierFlags"));
	  MSG6(void, self,
	       "performAppMenuPID:command:tag:modifiers:display:title:", pid_t,
	       MSG(int, mkd_get(target, "pid"), "intValue"), uint32_t,
	       MSG(unsigned int, mkd_get(target, "command"),
		   "unsignedIntValue"),
	       uint64_t, mkd_u64v(mkd_get(target, "tag")), uint32_t, mods,
	       int32_t, MSG(int, mkd_get(target, "display"), "intValue"), id,
	       string_or_nil(mkd_get(target, "title")));
	});
}
