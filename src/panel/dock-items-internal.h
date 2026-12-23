/* Internal shared state between dock-items.c, dock-windows.c and dock-menu.c.
 * Requires ApplicationServices, CoreFoundation, CoreGraphics, dispatch,
 * objc/message, objc/runtime, stddef, stdint, sys/types, ../objc.h,
 * dock-items.h. */

typedef void (^ChangeHandler)(id, unsigned long);
typedef void (^ErrorHandler)(id);

#define MAX_WINDOWS 64
#define MAX_SPACE_CHOICES 16

/* Context-menu item tags, read back by run_context_action. */
enum {
	ACTION_OPEN = 1,
	ACTION_SHOW_IN_FINDER = 2,
	ACTION_KEEP_IN_PANEL = 3,
	ACTION_REMOVE_FROM_DOCK = 4,
	ACTION_OPEN_AT_LOGIN = 5,
	ACTION_ASSIGN_SPACE = 6,
	ACTION_SET_OTHER_OPTION = 7,
	ACTION_REMOVE_OTHER = 8,
	ACTION_FOCUS_WINDOW = 9,
	ACTION_OPEN_RECENT = 10,
	ACTION_SHOW_ALL_WINDOWS = 11,
	ACTION_SHOW = 12,
	ACTION_HIDE = 13,
	ACTION_HIDE_OTHERS = 14,
	ACTION_RELAUNCH = 15,
	ACTION_QUIT = 16,
	ACTION_FORCE_QUIT = 17
};

/* Indices into skylight[], in the order load_skylight names them. */
enum {
	SLS_COPY_WINDOW_PROPERTY,
	SLS_COPY_MANAGED_DISPLAY_SPACES,
	SLS_SET_CURRENT_SPACE,
	SLPS_SET_FRONT_PROCESS,
	SLPS_POST_EVENT_RECORD,
	SLS_EVENT_IS_APP_UNRESPONSIVE,
	SLS_SET_APP_BINDINGS,
	SLS_ASSIGN_TO_SPACE,
	SLS_ASSIGN_TO_ALL_SPACES,
	SLS_COUNT
};

/* What app_window_state finds among an app's normal windows. */
enum {
	WINDOWS_NONE,
	WINDOWS_ON_SCREEN,
	WINDOWS_ON_OTHER_SPACE
};

/* Error codes of performAction:item:completion:. */
enum {
	PERFORM_UNAVAILABLE = 1,
	PERFORM_NO_URL = 2,
	PERFORM_UNSUPPORTED = 3,
	PERFORM_NOT_FILE = 4
};

#define MODIFIER_SHIFT (1UL << 17)
#define MODIFIER_CONTROL (1UL << 18)
#define MODIFIER_OPTION (1UL << 19)
#define MODIFIER_COMMAND (1UL << 20)

struct mkd_task_model_state {
	uint64_t generation;
	int structural;
};

struct running_app_desc {
	pid_t pid;
	unsigned char active, hidden, minimized, on_current_desktop;
	CFStringRef label, url, bundle;
	CFTypeRef aux; /* LaunchServices dict or owned CFURLRef */
};

struct dock_items {
	id items;
	id workspace_observers;
	id screen_observer;
	id pref_observer;
	id pref_path;
	id pref_dir_path;
	/* Subscription token -> ChangeHandler. */
	id subscribers;
	/* Normalized tile URL -> bookmark data from the Dock preferences. */
	id bookmarks;
	id prefs;
	id cached_pref_apps;
	id cached_pref_others;
	CFArrayRef cached_spaces;
	CFArrayRef cg_windows_snap;
	int cg_windows_scoped;
	dispatch_source_t pref_source;
	int started;
	int pending;
	int prefs_dirty;
	int manual;
	int show_only_current_desktop;
	int show_only_minimized;
	size_t revision;
	/* Bumped by start and stop so stale callbacks do nothing. */
	size_t epoch;
	struct mkd_task_model_state model;
	mkd_wbox weak;
	int paused;
	int dirty_while_paused;
};

extern ptrdiff_t dock_items_offset;

static inline struct dock_items *
dock_items_data(id items)
{
	return mkd_class_data(items, dock_items_offset);
}

static inline int
cf_is(CFTypeRef v, CFTypeID (*type_id)(void))
{
	return v && CFGetTypeID(v) == type_id();
}

/* Case-insensitive, as Spaces compares its UUIDs and binding names. */
static inline int
same_string(CFStringRef a, CFStringRef b)
{
	return a && b && !CFStringCompare(a, b, 1);
}

static inline int
cf_number(CFTypeRef v, CFNumberType type, void *out)
{
	return cf_is(v, CFNumberGetTypeID) &&
	       CFNumberGetValue((void *)v, type, out);
}

static inline int
dict_number(CFTypeRef d, const void *key, CFNumberType type, void *out)
{
	return d && cf_number(CFDictionaryGetValue(d, key), type, out);
}

static inline int
cf_utf8(CFTypeRef s, char *buf, size_t size)
{
	buf[0] = 0;
	return cf_is(s, CFStringGetTypeID) &&
	       CFStringGetCString(s, buf, (CFIndex)size, 0x8000100);
}

static inline int
cf_true(CFTypeRef v)
{
	return cf_is(v, CFBooleanGetTypeID) && CFBooleanGetValue(v);
}

static inline int
string_is(id a, CFStringRef s)
{
	return a && mkd_eq(a, (id)s);
}

static inline id
array_or_empty(id v)
{
	if (mkd_kind(v, "NSArray"))
		return v;
	return MC("NSArray", "array");
}

static inline id
dictionary_or_empty(id v)
{
	if (mkd_kind(v, "NSDictionary"))
		return v;
	return MC("NSDictionary", "dictionary");
}

static inline id
string_or_nil(id v)
{
	if (mkd_kind(v, "NSString"))
		return mkd_ar(mkd_copy(v));
	return nil;
}

static inline id
url_from_string(id s)
{
	return MSG1(id, CLS("NSURL"), "URLWithString:", id, (s ? s : STR("")));
}

/* Replace array[i] with value and drop the caller's reference to it. */
static inline void
replace_owned(id array, size_t i, id value)
{
	MV2(array, "replaceObjectAtIndex:withObject:", size_t, i, id, value);
	CFRelease(value);
}

static inline id
read_pref(CFStringRef app, CFStringRef key)
{
	CFPreferencesAppSynchronize(app);
	return mkd_ar((id)CFPreferencesCopyAppValue(key, app));
}

static inline void
write_pref(CFStringRef app, CFStringRef key, id value, int notify)
{
	CFPreferencesSetAppValue(key, (CFPropertyListRef)value, app);
	CFPreferencesAppSynchronize(app);
	if (notify)
		mkd_dnc_post(STR("com.apple.dock.prefchanged"), 0, 0);
}

static inline id
format_string(CFStringRef fmt, id a, id b)
{
	CFStringRef s = CFStringCreateWithFormat(0, 0, fmt, a, b);

	if (!s)
		return STR("");
	return mkd_ar((id)s);
}

/* dock-windows.c */
void *dock_skylight_sym(int idx);
void cg_classify_minimized(CFArrayRef cg_windows,
                           struct running_app_desc *rows, size_t nr);
CFArrayRef copy_cg_windows(void);
size_t app_window_list(pid_t pid, CFArrayRef cg_snap,
                       struct mkd_app_window *out, size_t cap);
CFArrayRef copy_display_spaces(void);
void switch_to_space(int cid, uint64_t space);
int is_app_unresponsive(pid_t pid);
void activate_window(pid_t pid, uint32_t wid);
void focus_window_async(pid_t pid, uint32_t wid);
void expose_or_focus(pid_t pid);
int app_window_state_in(CFArrayRef windows, pid_t pid);
void present_window(pid_t pid);
uint64_t space_id_for_uuid(CFArrayRef displays, CFStringRef uuid);

/* dock-items.c */
id normalized_url(id url);
id normalized_url_string(id v);
long find_tile_row(id rows, id target, id bundle);
void remove_observer(id center, id *slot);
void open_url_ws(int is_app, id url, id cfg, void (^cb)(id, id));
id item_by_id(id self, id ident);
id item_url(struct dock_items *s, id item);
void items_perform_action(id self, SEL cmd, MKDDockAction action, id ident,
                          ErrorHandler done);

/* dock-menu.c */
id items_context_menu_for_item(id self, SEL cmd, id ident);
id items_space_binding(id self, SEL cmd, id bundle);
size_t items_visible_other_count(id self, SEL cmd, id item);
void items_perform_app_menu(id self, SEL cmd, pid_t pid, uint32_t command,
                            uint64_t tag, uint32_t mods, int32_t display,
                            id title);
void items_set_other_option(id self, SEL cmd, id key, id value, id url);
void items_set_space_binding(id self, SEL cmd, id value, id bundle, id pids);
void items_set_kept(id self, SEL cmd, BOOL keep, id app, id bundle, id label);
void items_force_quit(id self, SEL cmd, pid_t pid);
void items_relaunch_finder(id self, SEL cmd, pid_t pid);
void items_show_all_windows(id self, SEL cmd, id app);
void items_focus_window(id self, SEL cmd, pid_t pid, uint32_t wid);
void items_set_opens_at_login(id self, SEL cmd, BOOL on, id app);
id items_context_menu(id self, SEL cmd, id ident, CGDirectDisplayID display);
void items_hide_others(id self, SEL cmd, id keep_pids);
void items_remove_other_url(id self, SEL cmd, id url);
void items_reveal_url(id self, SEL cmd, id url);
void items_context_action(id self, SEL cmd, id sender);
void items_app_menu_action(id self, SEL cmd, id sender);
