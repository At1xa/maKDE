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
#include "app-windows.h"
#include "dock-items.h"
#include "dock-menu-icons.h"
#include "dock-options.h"
#include "dock-recent.h"
#include "window-query.h"

extern id NSHomeDirectory(void), NSLocalizedDescriptionKey,
	NSWorkspaceApplicationKey, NSWorkspaceDidLaunchApplicationNotification,
	NSWorkspaceDidTerminateApplicationNotification,
	NSWorkspaceDidActivateApplicationNotification,
	NSWorkspaceDidDeactivateApplicationNotification,
	NSWorkspaceDidHideApplicationNotification,
	NSWorkspaceDidUnhideApplicationNotification,
	NSWorkspaceActiveSpaceDidChangeNotification,
	NSApplicationDidChangeScreenParametersNotification;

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
	SLS_COPY_SPACES_FOR_WINDOWS,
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
	/* Process identifier -> badge text. */
	id badges;
	CFArrayRef cached_spaces;
	CFArrayRef cg_windows_snap;
	int cg_windows_scoped;
	dispatch_source_t pref_source;
	int started;
	int pending;
	int prefs_dirty;
	int manual;
	size_t revision;
	/* Bumped by start and stop so stale callbacks do nothing. */
	size_t epoch;
	struct mkd_task_model_state model;
	ChangeHandler changed;
	mkd_wbox weak;
};

static void publish_items(id self);
static void schedule_publish(id self);
static void items_perform_action(id self, SEL cmd, MKDDockAction action,
                                 id ident, ErrorHandler done);

static Class dock_items_type;
static ptrdiff_t dock_items_offset;
static void *skylight[SLS_COUNT];
static pthread_once_t skylight_once = PTHREAD_ONCE_INIT;
static AXError (*ax_get_window_fn)(AXUIElementRef, CGWindowID *);
static pthread_once_t ax_get_window_once = PTHREAD_ONCE_INIT;
static int (*cgs_hotkey_enabled)(int);
static int (*cgs_hotkey_value)(int, uint16_t *, uint16_t *, uint32_t *);
static pthread_once_t hotkey_syms_once = PTHREAD_ONCE_INIT;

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

static inline id
resolve_bookmark(id data)
{
	return mkd_dock_resolve_bookmark(data);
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

static void
load_skylight_once(void)
{
	const char *name =
		"SLSCopyWindowProperty\0SLSCopyManagedDisplaySpaces\0"
		"SLSManagedDisplaySetCurrentSpace\0"
		"_SLPSSetFrontProcessWithOptions\0"
		"SLPSPostEventRecordTo\0SLSEventIsAppUnresponsive\0"
		"SLSSessionSetCurrentSessionWorkspaceApplicationBindings\0"
		"SLSProcessAssignToSpace\0SLSProcessAssignToAllSpaces\0"
		"SLSCopySpacesForWindows";
	int i;

	for (i = 0; i < SLS_COUNT; i++) {
		skylight[i] = mkd_skylight_sym(name);
		name += strlen(name) + 1;
	}
}

static void
load_skylight(void)
{
	pthread_once(&skylight_once, load_skylight_once);
}

static uint64_t
space_id64(CFTypeRef space)
{
	int64_t v = 0;

	if (!cf_is(space, CFDictionaryGetTypeID))
		return 0;
	if (!dict_number(space, CFSTR("id64"), kCFNumberSInt64Type, &v))
		return 0;
	if (v <= 0)
		return 0;
	return (uint64_t)v;
}

static CFTypeRef
ax_copy_attribute(AXUIElementRef el, CFStringRef attr, CFTypeID type)
{
	CFTypeRef v = 0;

	if (AXUIElementCopyAttributeValue(el, attr, &v) || !v)
		return 0;
	if (type && CFGetTypeID(v) != type) {
		CFRelease(v);
		return 0;
	}
	return v;
}

static int
ax_flag(AXUIElementRef el, CFStringRef attr)
{
	CFTypeRef r = ax_copy_attribute(el, attr, CFBooleanGetTypeID());
	int v = r && CFBooleanGetValue(r);

	if (r)
		CFRelease(r);
	return v;
}

static void
load_ax_get_window(void)
{
	ax_get_window_fn = dlsym(RTLD_DEFAULT, "_AXUIElementGetWindow");
}

static uint32_t
ax_window_id(AXUIElementRef window)
{
	CGWindowID wid = 0;

	pthread_once(&ax_get_window_once, load_ax_get_window);
	if (!ax_get_window_fn || !window || ax_get_window_fn(window, &wid))
		return 0;
	return (uint32_t)wid;
}

/* The app's AX windows; the app element goes to app_out or is released. */
static CFArrayRef
ax_copy_windows(pid_t pid, float timeout, AXUIElementRef *app_out)
{
	AXUIElementRef app = AXUIElementCreateApplication(pid);
	CFArrayRef windows;

	if (!app)
		return 0;
	AXUIElementSetMessagingTimeout(app, timeout);
	windows = (CFArrayRef)ax_copy_attribute(app, kAXWindowsAttribute,
	                                        CFArrayGetTypeID());
	if (app_out)
		*app_out = app;
	else
		CFRelease(app);
	return windows;
}

/* A visible layer-0 window of pid at least min_size points on each side. */
static int
cg_is_app_window(CFDictionaryRef info, pid_t pid, double min_size,
                 uint32_t *wid_out, int *onscreen_out)
{
	CFTypeRef bounds, onscreen;
	CGRect b;
	double alpha = 1;
	int owner = 0, layer = -1, wid = 0;

	if (!cf_is(info, CFDictionaryGetTypeID))
		return 0;
	if (!dict_number(info, kCGWindowOwnerPID, kCFNumberIntType, &owner) ||
	    owner != (int)pid)
		return 0;
	if (!dict_number(info, kCGWindowLayer, kCFNumberIntType, &layer) ||
	    layer)
		return 0;
	if (dict_number(info, kCGWindowAlpha, kCFNumberDoubleType, &alpha) &&
	    alpha <= 0)
		return 0;
	bounds = CFDictionaryGetValue(info, kCGWindowBounds);
	if (!cf_is(bounds, CFDictionaryGetTypeID) ||
	    !CGRectMakeWithDictionaryRepresentation(bounds, &b))
		return 0;
	if (b.size.width < min_size || b.size.height < min_size ||
	    b.size.width <= 0 || b.size.height <= 0)
		return 0;
	if (!dict_number(info, kCGWindowNumber, kCFNumberIntType, &wid) ||
	    wid <= 0)
		return 0;
	if (wid_out)
		*wid_out = (uint32_t)wid;
	if (onscreen_out) {
		onscreen = CFDictionaryGetValue(info, kCGWindowIsOnscreen);
		*onscreen_out = cf_is(onscreen, CFBooleanGetTypeID) &&
		                CFBooleanGetValue(onscreen);
	}
	return 1;
}

/* The first Space a window is on, or 0; ctx is unused. */
static uint64_t
window_space(uint32_t wid, void *ctx)
{
	CFArrayRef spaces;
	int64_t v = 0;
	uint64_t sid = 0;

	(void)ctx;
	spaces = wid ? mkd_window_spaces(wid) : 0;
	if (!spaces)
		return 0;
	if (CFArrayGetCount(spaces) > 0 &&
	    cf_number(CFArrayGetValueAtIndex(spaces, 0), kCFNumberSInt64Type,
	              &v) &&
	    v > 0)
		sid = (uint64_t)v;
	CFRelease(spaces);
	return sid;
}

/* ctx points to the SkyLight connection. */
static CFStringRef
copy_window_title(uint32_t wid, void *ctx)
{
	int cid = ctx ? *(int *)ctx : 0;
	int (*copy_property)(int, uint32_t, CFStringRef, CFTypeRef *);
	CFTypeRef title = 0;

	load_skylight();
	copy_property = skylight[SLS_COPY_WINDOW_PROPERTY];
	if (!copy_property || !cid || !wid)
		return 0;
	if (copy_property(cid, wid, CFSTR("kCGSWindowTitle"), &title) ||
	    !title)
		return 0;
	if (!cf_is(title, CFStringGetTypeID)) {
		CFRelease(title);
		return 0;
	}
	return title;
}

static int
contains_wid(const uint32_t *list, size_t n, uint32_t wid)
{
	size_t i;

	for (i = 0; i < n; i++) {
		if (list[i] == wid)
			return 1;
	}
	return 0;
}

static size_t
app_windows_from_cg_skip(pid_t pid, CFArrayRef cg_windows,
                         CFStringRef (*copy_title)(uint32_t, void *),
                         uint64_t (*space_of)(uint32_t, void *), void *ctx,
                         struct mkd_app_window *out, size_t cap,
                         const uint32_t *skip, size_t nskip)
{
	CFIndex i;
	size_t n = 0;

	if (pid <= 0 || !cg_windows)
		return 0;
	for (i = 0; i < CFArrayGetCount(cg_windows); i++) {
		CFDictionaryRef info =
			(void *)CFArrayGetValueAtIndex(cg_windows, i);
		struct mkd_app_window e = { 0 };
		CFStringRef alt;
		int onscreen = 0;

		if (!cg_is_app_window(info, pid, 1, &e.wid, &onscreen))
			continue;
		if (contains_wid(skip, nskip, e.wid))
			continue;
		cf_utf8(CFDictionaryGetValue(info, kCGWindowName), e.title,
		        sizeof(e.title));
		if (!e.title[0] && copy_title) {
			alt = copy_title(e.wid, ctx);
			if (alt) {
				cf_utf8(alt, e.title, sizeof(e.title));
				CFRelease(alt);
			}
		}
		if (!e.title[0])
			continue;
		e.space_id = space_of ? space_of(e.wid, ctx) : 0;
		e.minimized = !onscreen && !e.space_id;
		e.active = onscreen;
		if (n < cap)
			out[n] = e;
		n++;
	}
	return n;
}

size_t
mkd_app_windows_from_cg(pid_t pid, CFArrayRef cgw,
                        CFStringRef (*ct)(uint32_t, void *),
                        uint64_t (*sf)(uint32_t, void *), void *ctx,
                        struct mkd_app_window *out, size_t cap)
{
	return app_windows_from_cg_skip(pid, cgw, ct, sf, ctx, out, cap, 0, 0);
}

static int
wids_have_any_space(const uint32_t *wids, size_t nwids, void *ctx)
{
	int cid = ctx ? *(int *)ctx : 0;
	CFArrayRef (*spaces_fn)(int, uint32_t, CFArrayRef);
	CFMutableArrayRef arr;
	CFArrayRef spaces;
	size_t i;
	int has = 0;

	load_skylight();
	spaces_fn = skylight[SLS_COPY_SPACES_FOR_WINDOWS];
	if (!spaces_fn || !cid || !wids || !nwids)
		return 1;
	arr = CFArrayCreateMutable(NULL, (CFIndex)nwids,
	                           &kCFTypeArrayCallBacks);
	if (!arr)
		return 1;
	for (i = 0; i < nwids; i++) {
		int32_t v = (int32_t)wids[i];
		CFNumberRef num =
			CFNumberCreate(NULL, kCFNumberSInt32Type, &v);
		if (num) {
			CFArrayAppendValue(arr, num);
			CFRelease(num);
		}
	}
	spaces = CFArrayGetCount(arr) ? spaces_fn(cid, 7, arr) : NULL;
	CFRelease(arr);
	if (spaces) {
		CFIndex j, ns = CFArrayGetCount(spaces);
		for (j = 0; j < ns; j++) {
			int64_t sv = 0;
			if (cf_number(CFArrayGetValueAtIndex(spaces, j),
			              kCFNumberSInt64Type, &sv) &&
			    sv > 0) {
				has = 1;
				break;
			}
		}
		CFRelease(spaces);
	}
	return has;
}

int
mkd_app_all_minimized_from_cg(
	pid_t pid, int active, int hidden, CFArrayRef cg_windows,
	int (*any_in_space)(const uint32_t *, size_t, void *), void *ctx)
{
	uint32_t stack_wids[64], *wids = stack_wids;
	size_t nw = 0, cap = 64;
	CFIndex i, n;
	int res = 0;

	if (pid <= 0 || active || hidden || !cg_windows)
		return 0;
	n = CFArrayGetCount(cg_windows);
	for (i = 0; i < n; i++) {
		CFDictionaryRef info =
			(void *)CFArrayGetValueAtIndex(cg_windows, i);
		uint32_t wid = 0;
		int onscreen = 0;

		if (!cg_is_app_window(info, pid, 1, &wid, &onscreen))
			continue;
		if (onscreen) {
			nw = 0;
			break;
		}
		if (nw == cap) {
			size_t ncap = cap * 2;
			uint32_t *g = wids == stack_wids ?
			                      malloc(ncap * sizeof(*g)) :
			                      realloc(wids, ncap * sizeof(*g));
			if (!g) {
				nw = 0;
				break;
			}
			if (wids == stack_wids)
				memcpy(g, stack_wids, nw * sizeof(*g));
			wids = g;
			cap = ncap;
		}
		wids[nw++] = wid;
	}
	if (nw > 0)
		res = any_in_space ? !any_in_space(wids, nw, ctx) : 1;
	if (wids != stack_wids)
		free(wids);
	return res;
}

struct cg_min_state {
	int onscreen;
	uint32_t *wids;
	size_t nw, cap;
};

/* Classify minimized state for nr apps sorted by pid in one pass over
 * cg_windows instead of scanning cg_windows once per app. */
static void
cg_classify_minimized(CFArrayRef cg_windows, int cid, const pid_t *pids,
                      const unsigned char *skip, unsigned char *min_out,
                      size_t nr)
{
	struct cg_min_state stack_st[64], *st = stack_st;
	CFIndex i, n;
	size_t k;

	if (!nr || !min_out)
		return;
	memset(min_out, 0, nr);
	if (!cg_windows)
		return;
	if (nr > 64 && !(st = calloc(nr, sizeof(*st))))
		return;
	if (st == stack_st)
		memset(st, 0, nr * sizeof(*st));
	n = CFArrayGetCount(cg_windows);
	for (i = 0; i < n; i++) {
		CFDictionaryRef info =
			(void *)CFArrayGetValueAtIndex(cg_windows, i);
		CFTypeRef bounds, onscreen;
		CGRect b;
		double alpha = 1;
		int owner = 0, layer = -1, wid = 0, onscr;
		size_t lo = 0, hi = nr, mid;

		if (!cf_is(info, CFDictionaryGetTypeID) ||
		    !dict_number(info, kCGWindowOwnerPID, kCFNumberIntType,
		                 &owner) ||
		    owner <= 0)
			continue;
		while (lo < hi) {
			mid = lo + (hi - lo) / 2;
			if (pids[mid] < (pid_t)owner)
				lo = mid + 1;
			else
				hi = mid;
		}
		if (lo >= nr || pids[lo] != (pid_t)owner || skip[lo] ||
		    st[lo].onscreen)
			continue;
		if (!dict_number(info, kCGWindowLayer, kCFNumberIntType,
		                 &layer) ||
		    layer)
			continue;
		if (dict_number(info, kCGWindowAlpha, kCFNumberDoubleType,
		                &alpha) &&
		    alpha <= 0)
			continue;
		bounds = CFDictionaryGetValue(info, kCGWindowBounds);
		if (!cf_is(bounds, CFDictionaryGetTypeID) ||
		    !CGRectMakeWithDictionaryRepresentation(bounds, &b) ||
		    b.size.width < 1 || b.size.height < 1)
			continue;
		if (!dict_number(info, kCGWindowNumber, kCFNumberIntType,
		                 &wid) ||
		    wid <= 0)
			continue;
		onscreen = CFDictionaryGetValue(info, kCGWindowIsOnscreen);
		onscr = cf_is(onscreen, CFBooleanGetTypeID) &&
		        CFBooleanGetValue(onscreen);
		if (onscr) {
			st[lo].onscreen = 1;
			st[lo].nw = 0;
			continue;
		}
		if (st[lo].nw == st[lo].cap) {
			size_t ncap = st[lo].cap ? st[lo].cap * 2 : 8;
			uint32_t *g = realloc(st[lo].wids, ncap * sizeof(*g));
			if (!g) {
				st[lo].nw = 0;
				st[lo].onscreen = 1;
				continue;
			}
			st[lo].wids = g;
			st[lo].cap = ncap;
		}
		st[lo].wids[st[lo].nw++] = (uint32_t)wid;
	}
	for (k = 0; k < nr; k++) {
		if (!skip[k] && !st[k].onscreen && st[k].nw > 0)
			min_out[k] = !wids_have_any_space(st[k].wids, st[k].nw,
			                                  &cid);
		free(st[k].wids);
	}
	if (st != stack_st)
		free(st);
}

static CFArrayRef
ax_window_attributes(void)
{
	static CFArrayRef attrs;
	const void *names[5] = { kAXSubroleAttribute, kAXTitleAttribute,
	                         kAXMinimizedAttribute, kAXMainAttribute,
	                         kAXFocusedAttribute };

	if (!attrs)
		attrs = CFArrayCreate(0, names, 5, &kCFTypeArrayCallBacks);
	return attrs;
}

static int
is_skipped_subrole(CFTypeRef subrole)
{
	return cf_is(subrole, CFStringGetTypeID) &&
	       (CFEqual(subrole, CFSTR("AXDesktop")) ||
	        CFEqual(subrole, kAXSystemDialogSubrole) ||
	        CFEqual(subrole, kAXFloatingWindowSubrole));
}

static CFArrayRef
copy_cg_windows(void)
{
	return CGWindowListCopyWindowInfo(
		kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements,
		kCGNullWindowID);
}

/* The Spaces of display i of a managed-display-spaces list, or 0. */
static CFArrayRef
display_spaces(CFArrayRef displays, CFIndex i, CFDictionaryRef *display_out)
{
	CFDictionaryRef display = (void *)CFArrayGetValueAtIndex(displays, i);
	CFTypeRef spaces = 0;

	if (cf_is(display, CFDictionaryGetTypeID))
		spaces = CFDictionaryGetValue(display, CFSTR("Spaces"));
	if (display_out)
		*display_out = display;
	if (!cf_is(spaces, CFArrayGetTypeID))
		return 0;
	return spaces;
}

/* Fill e from AX window w; 0 when the window is not listed. */
static int
ax_window_entry(AXUIElementRef w, int *cid, struct mkd_app_window *e)
{
	CFArrayRef vals = 0;
	CFTypeRef subrole = 0, title = 0;
	int skip = 0, batched = 0;

	if (!AXUIElementCopyMultipleAttributeValues(w, ax_window_attributes(),
	                                            0, &vals) &&
	    vals && CFArrayGetCount(vals) == 5) {
		batched = 1;
		skip = is_skipped_subrole(CFArrayGetValueAtIndex(vals, 0));
		if (!skip) {
			cf_utf8(CFArrayGetValueAtIndex(vals, 1), e->title,
			        sizeof(e->title));
			e->minimized =
				cf_true(CFArrayGetValueAtIndex(vals, 2));
			e->active =
				!e->minimized &&
				(cf_true(CFArrayGetValueAtIndex(vals, 3)) ||
				 cf_true(CFArrayGetValueAtIndex(vals, 4)));
		}
		CFRelease(vals);
	} else {
		if (vals)
			CFRelease(vals);
		subrole = ax_copy_attribute(w, kAXSubroleAttribute,
		                            CFStringGetTypeID());
		if (subrole) {
			skip = is_skipped_subrole(subrole);
			CFRelease(subrole);
		}
		if (!skip) {
			title = ax_copy_attribute(w, kAXTitleAttribute,
			                          CFStringGetTypeID());
			if (title) {
				cf_utf8(title, e->title, sizeof(e->title));
				CFRelease(title);
			}
		}
	}
	if (skip)
		return 0;
	e->wid = ax_window_id(w);
	if (!e->title[0] && e->wid) {
		title = copy_window_title(e->wid, cid);
		if (title) {
			cf_utf8(title, e->title, sizeof(e->title));
			CFRelease(title);
		}
	}
	if (!e->title[0] && !e->wid)
		return 0;
	if (!batched) {
		e->minimized = ax_flag(w, kAXMinimizedAttribute);
		e->active = !e->minimized && (ax_flag(w, kAXMainAttribute) ||
		                              ax_flag(w, kAXFocusedAttribute));
	}
	return 1;
}

/* AX windows first, then CG windows AX did not report; one stays active. */
static size_t
app_window_list(pid_t pid, CFArrayRef cg_snap, struct mkd_app_window *out,
                size_t cap)
{
	int cid = mkd_skylight_conn(), any_active = 0;
	CFArrayRef windows, cg;
	struct mkd_app_window buf[MAX_WINDOWS], cg_buf[MAX_WINDOWS];
	uint32_t seen[MAX_WINDOWS];
	size_t n = 0, cg_n, nseen = 0, i;
	CFIndex j;

	if (pid <= 0)
		return 0;
	if ((windows = ax_copy_windows(pid, 0.25f, 0))) {
		for (j = 0; j < CFArrayGetCount(windows) && n < MAX_WINDOWS;
		     j++) {
			AXUIElementRef w =
				(void *)CFArrayGetValueAtIndex(windows, j);
			struct mkd_app_window e = { 0 };

			if (!ax_window_entry(w, &cid, &e))
				continue;
			any_active |= e.active;
			e.space_id = e.wid ? window_space(e.wid, 0) : 0;
			buf[n++] = e;
		}
		CFRelease(windows);
	}
	cg = cg_snap ? cg_snap : copy_cg_windows();
	if (cg) {
		for (i = 0; i < n; i++) {
			if (buf[i].wid)
				seen[nseen++] = buf[i].wid;
		}
		cg_n = app_windows_from_cg_skip(pid, cg, copy_window_title,
		                                window_space, &cid, cg_buf,
		                                MAX_WINDOWS, seen, nseen);
		if (cg_n > MAX_WINDOWS)
			cg_n = MAX_WINDOWS;
		for (i = 0; i < cg_n && n < MAX_WINDOWS; i++) {
			if (!any_active && cg_buf[i].active) {
				any_active = 1;
				cg_buf[i].active = 1;
			} else {
				cg_buf[i].active = 0;
			}
			buf[n++] = cg_buf[i];
		}
		if (!cg_snap)
			CFRelease(cg);
	}
	if (out && cap)
		memcpy(out, buf, (n < cap ? n : cap) * sizeof(*out));
	return n;
}

static CFArrayRef
copy_display_spaces(void)
{
	int cid = mkd_skylight_conn();
	CFArrayRef (*copy_spaces)(int);

	load_skylight();
	copy_spaces = skylight[SLS_COPY_MANAGED_DISPLAY_SPACES];
	if (!copy_spaces || !cid)
		return 0;
	return copy_spaces(cid);
}

/* Make space the current Space of the display that has it. */
static void
switch_to_space(int cid, uint64_t space)
{
	int (*set_current)(int, CFStringRef, uint64_t);
	CFArrayRef displays, spaces;
	CFDictionaryRef display;
	CFTypeRef display_id;
	CFIndex i, j;
	int found;

	load_skylight();
	set_current = skylight[SLS_SET_CURRENT_SPACE];
	if (!cid || !space || !set_current)
		return;
	if (!(displays = copy_display_spaces()))
		return;
	for (i = 0; i < CFArrayGetCount(displays); i++) {
		if (!(spaces = display_spaces(displays, i, &display)))
			continue;
		found = 0;
		for (j = 0; j < CFArrayGetCount(spaces) && !found; j++)
			found = space_id64(CFArrayGetValueAtIndex(spaces,
			                                          j)) == space;
		if (!found)
			continue;
		display_id = CFDictionaryGetValue(display,
		                                  CFSTR("Display Identifier"));
		if (space_id64(CFDictionaryGetValue(
			    display, CFSTR("Current Space"))) != space &&
		    cf_is(display_id, CFStringGetTypeID))
			set_current(cid, display_id, space);
		break;
	}
	CFRelease(displays);
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
/* Bring wid's process forward and post the window-activation event
 * records that make wid key. */
static void
activate_window(pid_t pid, uint32_t wid)
{
	int (*set_front)(const ProcessSerialNumber *, uint32_t, uint32_t);
	int (*post_record)(const ProcessSerialNumber *, const uint8_t *);
	ProcessSerialNumber psn = { 0, 0 };
	uint8_t record[0xf8] = { 0 };

	load_skylight();
	set_front = skylight[SLPS_SET_FRONT_PROCESS];
	post_record = skylight[SLPS_POST_EVENT_RECORD];
	if (GetProcessForPID(pid, &psn))
		return;
	if (set_front)
		set_front(&psn, wid, 0x200u);
	if (!post_record || !wid)
		return;
	record[4] = 0xf8;
	record[0x3a] = 0x10;
	memcpy(record + 0x3c, &wid, 4);
	memset(record + 0x20, 0xff, 0x10);
	record[8] = 1;
	post_record(&psn, record);
	record[8] = 2;
	post_record(&psn, record);
}

static int
is_app_unresponsive(pid_t pid)
{
	int (*is_unresponsive)(int, const ProcessSerialNumber *);
	ProcessSerialNumber psn = { 0, 0 };
	int cid;

	load_skylight();
	is_unresponsive = skylight[SLS_EVENT_IS_APP_UNRESPONSIVE];
	cid = mkd_skylight_conn();
	if (pid <= 0 || !cid || !is_unresponsive)
		return 0;
	if (GetProcessForPID(pid, &psn))
		return 0;
	return is_unresponsive(cid, &psn) != 0;
}

#pragma clang diagnostic pop

/* Switch to wid's Space, unminimize and raise it (or the first window when
 * wid is 0), then activate it. */
static void
focus_window(pid_t pid, uint32_t wid)
{
	CFArrayRef windows;
	CFIndex i;
	uint64_t space;
	int cid = mkd_skylight_conn();

	if (pid <= 0)
		return;
	if (wid) {
		space = window_space(wid, 0);
		if (space && cid)
			switch_to_space(cid, space);
	}
	if ((windows = ax_copy_windows(pid, 0.35f, 0))) {
		for (i = 0; i < CFArrayGetCount(windows); i++) {
			AXUIElementRef w =
				(void *)CFArrayGetValueAtIndex(windows, i);

			if ((wid && ax_window_id(w) != wid) || (!wid && i))
				continue;
			if (ax_flag(w, kAXMinimizedAttribute))
				AXUIElementSetAttributeValue(
					w, kAXMinimizedAttribute,
					kCFBooleanFalse);
			AXUIElementSetAttributeValue(w, kAXMainAttribute,
			                             kCFBooleanTrue);
			AXUIElementPerformAction(w, kAXRaiseAction);
			break;
		}
		CFRelease(windows);
	}
	activate_window(pid, wid);
}

static void
load_hotkey_syms(void)
{
	cgs_hotkey_enabled = dlsym(RTLD_DEFAULT, "CGSIsSymbolicHotKeyEnabled");
	cgs_hotkey_value = dlsym(RTLD_DEFAULT, "CGSGetSymbolicHotKeyValue");
}

/* Press the App Exposé shortcut (symbolic hot key 33) when one is set,
 * else focus the app's first window. */
static void
expose_or_focus(pid_t pid)
{
	uint16_t ch = 0, key = 0;
	uint32_t mods = 0;
	CGEventSourceRef src;
	CGEventRef down = 0, up = 0;

	pthread_once(&hotkey_syms_once, load_hotkey_syms);
	if (cgs_hotkey_enabled && cgs_hotkey_value && cgs_hotkey_enabled(33) &&
	    !cgs_hotkey_value(33, &ch, &key, &mods) && key != 0xFFFF) {
		src = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
		down = CGEventCreateKeyboardEvent(src, (CGKeyCode)key, 1);
		up = CGEventCreateKeyboardEvent(src, (CGKeyCode)key, 0);
		if (down && up) {
			CGEventSetFlags(down, mods);
			CGEventSetFlags(up, mods);
			CGEventPost(kCGHIDEventTap, down);
			CGEventPost(kCGHIDEventTap, up);
		}
		if (down)
			CFRelease(down);
		if (up)
			CFRelease(up);
		if (src)
			CFRelease(src);
	}
	if (!down || !up)
		focus_window(pid, 0);
}

static int
app_window_state_in(CFArrayRef windows, pid_t pid)
{
	CFArrayRef spaces;
	CFIndex i;
	uint32_t wid;
	int onscreen, elsewhere = 0;

	if (pid <= 0 || !windows)
		return WINDOWS_NONE;
	for (i = 0; i < CFArrayGetCount(windows); i++) {
		if (!cg_is_app_window(
			    (void *)CFArrayGetValueAtIndex(windows, i), pid, 0,
			    &wid, &onscreen))
			continue;
		if (onscreen)
			return WINDOWS_ON_SCREEN;
		if (!elsewhere && (spaces = mkd_window_spaces(wid))) {
			elsewhere = CFArrayGetCount(spaces) > 0;
			CFRelease(spaces);
		}
	}
	return elsewhere ? WINDOWS_ON_OTHER_SPACE : WINDOWS_NONE;
}

static int
app_window_state(pid_t pid)
{
	CFArrayRef windows;
	int state;

	if (pid <= 0 || !(windows = copy_cg_windows()))
		return WINDOWS_NONE;
	state = app_window_state_in(windows, pid);
	CFRelease(windows);
	return state;
}

/* Press the enabled, unmodified ⌘N item depth levels below el; at the
 * menu bar (depth 3) the Apple menu is skipped. */
static int
press_new_window_item(AXUIElementRef el, int depth)
{
	CFArrayRef children;
	CFTypeRef key, mods_ref;
	CFIndex i;
	int ok = 0, mods = -1;

	if (!depth) {
		if (!(key = ax_copy_attribute(el, kAXMenuItemCmdCharAttribute,
		                              CFStringGetTypeID())))
			return 0;
		if (!CFStringCompare(key, CFSTR("N"), 0) &&
		    (mods_ref = ax_copy_attribute(
			     el, kAXMenuItemCmdModifiersAttribute,
			     CFNumberGetTypeID()))) {
			if (cf_number(mods_ref, kCFNumberIntType, &mods) &&
			    !mods && ax_flag(el, kAXEnabledAttribute))
				ok = !AXUIElementPerformAction(el,
				                               kAXPressAction);
			CFRelease(mods_ref);
		}
		CFRelease(key);
		return ok;
	}
	if (!(children = (CFArrayRef)ax_copy_attribute(
		      el, kAXChildrenAttribute, CFArrayGetTypeID())))
		return 0;
	for (i = (depth == 3); i < CFArrayGetCount(children) && !ok; i++)
		ok = press_new_window_item(
			(void *)CFArrayGetValueAtIndex(children, i),
			depth - 1);
	CFRelease(children);
	return ok;
}

/* Give an app without an on-screen window one: unminimize a window, else
 * choose File > New. */
static void
present_window(pid_t pid)
{
	AXUIElementRef app = 0;
	CFArrayRef windows;
	CFTypeRef bar;
	CFIndex i;
	int done = 0;

	if (pid <= 0 || app_window_state(pid) == WINDOWS_ON_SCREEN)
		return;
	if ((windows = ax_copy_windows(pid, 0.5f, &app))) {
		for (i = 0; i < CFArrayGetCount(windows) && !done; i++) {
			AXUIElementRef w =
				(void *)CFArrayGetValueAtIndex(windows, i);

			if (ax_flag(w, kAXMinimizedAttribute) &&
			    !AXUIElementSetAttributeValue(
				    w, kAXMinimizedAttribute,
				    kCFBooleanFalse)) {
				AXUIElementPerformAction(w, kAXRaiseAction);
				done = 1;
			}
		}
		CFRelease(windows);
	}
	if (app && !done &&
	    (bar = ax_copy_attribute(app, kAXMenuBarAttribute, 0))) {
		press_new_window_item((void *)bar, 3);
		CFRelease(bar);
	}
	if (app)
		CFRelease(app);
}

/* The UUID of a user Space (type 0), or 0 for other Spaces. */
static CFStringRef
user_space_uuid(CFTypeRef space)
{
	int type = 0;
	CFTypeRef uuid;

	if (!cf_is(space, CFDictionaryGetTypeID))
		return 0;
	if (dict_number(space, CFSTR("type"), kCFNumberIntType, &type) && type)
		return 0;
	uuid = CFDictionaryGetValue(space, CFSTR("uuid"));
	if (!cf_is(uuid, CFStringGetTypeID))
		return 0;
	return uuid;
}

static uint64_t
space_id_for_uuid(CFArrayRef displays, CFStringRef uuid)
{
	CFIndex i, j;
	CFArrayRef spaces;
	CFDictionaryRef space;
	CFTypeRef u;

	if (!displays || !uuid || !CFStringGetLength(uuid))
		return 0;
	for (i = 0; i < CFArrayGetCount(displays); i++) {
		if (!(spaces = display_spaces(displays, i, 0)))
			continue;
		for (j = 0; j < CFArrayGetCount(spaces); j++) {
			space = (void *)CFArrayGetValueAtIndex(spaces, j);
			u = 0;
			if (cf_is(space, CFDictionaryGetTypeID))
				u = CFDictionaryGetValue(space, CFSTR("uuid"));
			if (cf_is(u, CFStringGetTypeID) &&
			    same_string(u, uuid))
				return space_id64(space);
		}
	}
	return 0;
}

static void
push_space_choice(struct mkd_space_choice *out, size_t cap, size_t *count,
                  int kind, int checked, int display, int desktop,
                  uint64_t space, CFStringRef uuid)
{
	static const char *const formats[6] = { "All Desktops",
	                                        "This Desktop",
	                                        "Desktop on Display %d",
	                                        "Desktop %d on Display %d",
	                                        "None",
	                                        "Desktop %d" };
	struct mkd_space_choice it = { kind, checked, space, "", "" };
	size_t format;

	if (uuid)
		cf_utf8(uuid, it.space_uuid, sizeof(it.space_uuid));
	if (kind == MKD_SPACE_CHOICE_OTHER_DESKTOP && display <= 0)
		format = 5;
	else if (kind >= MKD_SPACE_CHOICE_ALL &&
	         kind <= MKD_SPACE_CHOICE_NONE)
		format = (size_t)(kind - 1);
	else
		format = 4;
	snprintf(it.title, sizeof(it.title), formats[format],
	         kind == MKD_SPACE_CHOICE_DISPLAY_DESKTOP ? display : desktop,
	         display);
	if (*count < cap && out)
		out[*count] = it;
	(*count)++;
}

size_t
mkd_dock_space_menu_build(CFArrayRef ds, CFStringRef bu,
                           struct mkd_space_choice *out, size_t cap, int *vo)
{
	CFIndex i, j;
	size_t displays = 0, user_spaces = 0, count = 0;
	int any = 0, base = 0, display = 0;

	if (vo)
		*vo = 0;
	if (!ds)
		return 0;
	for (i = 0; i < CFArrayGetCount(ds); i++) {
		CFArrayRef spaces = display_spaces(ds, i, 0);

		if (!spaces)
			continue;
		displays++;
		for (j = 0; j < CFArrayGetCount(spaces); j++)
			user_spaces += user_space_uuid(CFArrayGetValueAtIndex(
					       spaces, j)) != 0;
	}
	if (!displays || (displays == 1 && user_spaces <= 1))
		return 0;
	if (vo)
		*vo = 1;
	any = same_string(bu, CFSTR("AllSpaces"));
	push_space_choice(out, cap, &count, MKD_SPACE_CHOICE_ALL, any, 0, 0,
	                  0, CFSTR("AllSpaces"));
	for (i = 0; i < CFArrayGetCount(ds); i++) {
		CFDictionaryRef d;
		CFArrayRef spaces = display_spaces(ds, i, &d);
		CFTypeRef current;
		CFStringRef current_uuid, uuid;
		int index = base, checked;

		if (!spaces)
			continue;
		display++;
		current = CFDictionaryGetValue(d, CFSTR("Current Space"));
		if ((current_uuid = user_space_uuid(current))) {
			checked = same_string(bu, current_uuid);
			any |= checked;
			push_space_choice(
				out, cap, &count,
				displays == 1 ?
					MKD_SPACE_CHOICE_THIS_DESKTOP :
					MKD_SPACE_CHOICE_DISPLAY_DESKTOP,
				checked, display, 0, space_id64(current),
				current_uuid);
		}
		/* The bound Space, when it is not a display's current one. */
		for (j = 0; j < CFArrayGetCount(spaces); j++) {
			uuid = user_space_uuid(
				CFArrayGetValueAtIndex(spaces, j));
			if (!uuid)
				continue;
			index++;
			if (!bu || !same_string(uuid, bu) ||
			    same_string(uuid, current_uuid))
				continue;
			push_space_choice(
				out, cap, &count,
				MKD_SPACE_CHOICE_OTHER_DESKTOP, 1,
				displays == 1 ? 0 : display, index,
				space_id64(CFArrayGetValueAtIndex(spaces, j)),
				uuid);
			any = 1;
			bu = 0;
		}
		base = index;
	}
	push_space_choice(out, cap, &count, MKD_SPACE_CHOICE_NONE, !any, 0, 0,
	                  0, 0);
	return count;
}

CFDictionaryRef
mkd_dock_ws_bindings_build(CFDictionaryRef ab, CFArrayRef ds)
{
	CFMutableDictionaryRef out =
		CFDictionaryCreateMutable(0, 0, &kCFTypeDictionaryKeyCallBacks,
		                          &kCFTypeDictionaryValueCallBacks);
	CFIndex n, i;
	const void **keys, **values;
	int64_t space;
	CFNumberRef num;

	if (!out || !cf_is(ab, CFDictionaryGetTypeID) || !ds)
		return out;
	if (!(n = CFDictionaryGetCount(ab)))
		return out;
	if (!(keys = malloc((size_t)n * 2 * sizeof(*keys))))
		return out;
	values = keys + n;
	CFDictionaryGetKeysAndValues(ab, keys, values);
	for (i = 0; i < n; i++) {
		if (!cf_is(keys[i], CFStringGetTypeID) ||
		    !cf_is(values[i], CFStringGetTypeID))
			continue;
		if (same_string(values[i], CFSTR("AllSpaces"))) {
			CFDictionarySetValue(out, keys[i], CFSTR("Sticky"));
			continue;
		}
		space = (int64_t)space_id_for_uuid(ds, values[i]);
		if (space <= 0)
			continue;
		if (!(num = CFNumberCreate(0, kCFNumberSInt64Type, &space)))
			continue;
		CFDictionarySetValue(out, keys[i], num);
		CFRelease(num);
	}
	free(keys);
	return out;
}

/* File URLs as standardized absolute strings; other URLs unchanged. */
static id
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

static id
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
tile_url(id tile)
{
	static const CFStringRef keys[2] = { CFSTR("file-data"),
	                                     CFSTR("url") };
	id sub = mkd_get_key(tile, keys[0]), s, url = 0;
	int j;

	if (mkd_kind(sub, "NSDictionary"))
		url = existing_file_url(mkd_get(sub, "_CFURLString"));
	if (!url)
		url = resolve_bookmark(mkd_get(tile, "book"));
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

static long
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

static void
remove_observer(id center, id *slot)
{
	if (!*slot)
		return;
	MV1(center, "removeObserver:", id, *slot);
	mkd_assign(slot, 0);
}

static void
add_submenu(id menu, const char *title, id sub)
{
	MV1(MSG3(id, menu, "addItemWithTitle:action:keyEquivalent:", id,
	         STR(title), SEL, 0, id, STR("")),
	    "setSubmenu:", id, sub);
}

static void
open_url_ws(int is_app, id url, id cfg, void (^cb)(id, id))
{
	MSG3_SEL(void, mkd_ws(),
	         is_app ? MKD_SEL("openApplicationAtURL:configuration:"
	                          "completionHandler:") :
	                  MKD_SEL("openURL:configuration:completionHandler:"),
	         id, url, id, cfg, void (^)(id, id), cb);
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

static id
format_string(CFStringRef fmt, id a, id b)
{
	CFStringRef s = CFStringCreateWithFormat(0, 0, fmt, a, b);

	if (!s)
		return STR("");
	return mkd_ar((id)s);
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
		v = mkd_get(dictionary_or_empty(mkd_get(tile, "file-data")),
		            "_CFURLString");
		url = normalized_url(existing_file_url(v));
		if (!url)
			url = normalized_url(resolve_bookmark(book));
		if (url && bookmarks && mkd_kind(book, "NSData"))
			mkd_set(bookmarks, url, book);
		if (!url)
			url = normalized_url_string(v);
		if (!url)
			url = normalized_url_string(mkd_get(
				dictionary_or_empty(mkd_get(tile, "url")),
				"_CFURLString"));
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

struct run_app_row {
	pid_t pid;
	id app;
};

static int
compare_run_apps(const void *a, const void *b)
{
	pid_t pa = ((const struct run_app_row *)a)->pid;
	pid_t pb = ((const struct run_app_row *)b)->pid;

	return (pa > pb) - (pa < pb);
}

static pthread_mutex_t pre_run_lock = PTHREAD_MUTEX_INITIALIZER;
static CFArrayRef pre_run_apps;
static dispatch_group_t pre_run_grp;

static void
mkd_dock_items_prewarm_running(void)
{
	void *h;
	CFArrayRef (*apps_fn)(int);
	CFDictionaryRef (*info_fn)(int, CFTypeRef, CFArrayRef);
	CFTypeRef (*front_fn)(void);
	CFStringRef *p_type, *p_fg, *p_pid, *p_name, *p_hid, *p_bpath;
	CFStringRef k_type, k_fg, k_pid, k_name, k_hid, k_bpath;
	const void *fk[2], *ak[5];
	CFArrayRef fka = NULL, aka = NULL, list = NULL, cg_snap = NULL;
	CFTypeRef fasn = NULL;
	CFMutableArrayRef out = NULL;
	struct run_app_row stack_rows[64], *rows = stack_rows;
	CFIndex i, n;
	int cid = 0;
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
	fk[0] = k_pid;
	fk[1] = k_type;
	ak[0] = k_pid;
	ak[1] = k_name;
	ak[2] = k_hid;
	ak[3] = k_bpath;
	ak[4] = kCFBundleIdentifierKey;
	fka = CFArrayCreate(NULL, fk, 2, &kCFTypeArrayCallBacks);
	aka = CFArrayCreate(NULL, ak, 5, &kCFTypeArrayCallBacks);
	list = apps_fn(-2);
	fasn = front_fn();
	if (!fka || !aka || !list)
		goto out;
	n = CFArrayGetCount(list);
	if (n > 64 && !(rows = malloc((size_t)n * sizeof(*rows))))
		goto out;
	{
		__block pthread_mutex_t rlk = PTHREAD_MUTEX_INITIALIZER;
		struct run_app_row *rbuf = rows;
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
				  CFDictionaryRef d = info_fn(-2, asn, fka);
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
					  pthread_mutex_lock(&rlk);
					  rbuf[nr].pid = (pid_t)pid;
					  rbuf[nr].app = (id)asn;
					  nr++;
					  pthread_mutex_unlock(&rlk);
				  }
				  CFRelease(d);
			  }
			});
	}
	qsort(rows, nr, sizeof(*rows), compare_run_apps);
	if (!(out = CFArrayCreateMutable(NULL, (CFIndex)nr,
	                                 &kCFTypeArrayCallBacks)))
		goto out;
	if (nr) {
		cg_snap = copy_cg_windows();
		if (cg_snap)
			cid = mkd_skylight_conn();
	}
	{
		pid_t stack_pids[64], *pids = stack_pids;
		unsigned char stack_skip[64], *skip = stack_skip;
		unsigned char stack_min[64], *mins = stack_min;
		CFDictionaryRef stack_ds[64], *ds = stack_ds;
		unsigned char stack_act[64], *acts = stack_act;
		unsigned char stack_hid[64], *hids = stack_hid;

		if (nr > 64) {
			pids = malloc(nr * sizeof(*pids));
			skip = malloc(nr);
			mins = malloc(nr);
			ds = calloc(nr, sizeof(*ds));
			acts = malloc(nr);
			hids = malloc(nr);
		}
		if (!pids || !skip || !mins || !ds || !acts || !hids) {
			if (nr > 64) {
				free(pids);
				free(skip);
				free(mins);
				free(ds);
				free(acts);
				free(hids);
			}
			goto out;
		}
		for (i = 0; i < (CFIndex)nr; i++) {
			CFTypeRef asn = (CFTypeRef)rows[i].app, hid;
			int is_act = fasn && CFEqual(asn, fasn);
			int is_hid = 0;
			ds[i] = info_fn(-2, asn, aka);
			if (ds[i]) {
				hid = CFDictionaryGetValue(ds[i], k_hid);
				if (hid &&
				    CFGetTypeID(hid) == CFBooleanGetTypeID())
					is_hid = CFBooleanGetValue(
						(CFBooleanRef)hid);
			}
			pids[i] = rows[i].pid;
			acts[i] = (unsigned char)is_act;
			hids[i] = (unsigned char)is_hid;
			skip[i] = (unsigned char)(!ds[i] || is_act || is_hid);
		}
		cg_classify_minimized(cg_snap, cid, pids, skip, mins, nr);
		for (i = 0; i < (CFIndex)nr; i++) {
			CFDictionaryRef d = ds[i];
			CFMutableDictionaryRef rec;
			CFNumberRef pn;
			CFTypeRef name, bp, bid;
			int pid = (int)rows[i].pid;
			if (!d)
				continue;
			rec = CFDictionaryCreateMutable(
				NULL, 7, &kCFTypeDictionaryKeyCallBacks,
				&kCFTypeDictionaryValueCallBacks);
			if (!rec) {
				CFRelease(d);
				continue;
			}
			pn = CFNumberCreate(NULL, kCFNumberIntType, &pid);
			if (pn) {
				CFDictionarySetValue(rec, CFSTR("pid"), pn);
				CFRelease(pn);
			}
			name = CFDictionaryGetValue(d, k_name);
			CFDictionarySetValue(
				rec, CFSTR("label"),
				name && CFGetTypeID(name) ==
							CFStringGetTypeID() ?
					name :
					CFSTR(""));
			CFDictionarySetValue(rec, CFSTR("active"),
			                     acts[i] ? kCFBooleanTrue :
			                               kCFBooleanFalse);
			CFDictionarySetValue(rec, CFSTR("hidden"),
			                     hids[i] ? kCFBooleanTrue :
			                               kCFBooleanFalse);
			CFDictionarySetValue(rec, CFSTR("minimized"),
			                     mins[i] ? kCFBooleanTrue :
			                               kCFBooleanFalse);
			bp = CFDictionaryGetValue(d, k_bpath);
			if (bp && CFGetTypeID(bp) == CFStringGetTypeID() &&
			    CFStringGetLength((CFStringRef)bp) > 0) {
				CFURLRef u = CFURLCreateWithFileSystemPath(
					NULL, (CFStringRef)bp,
					kCFURLPOSIXPathStyle, true);
				if (u) {
					CFDictionarySetValue(
						rec, CFSTR("url"),
						CFURLGetString(u));
					CFRelease(u);
				}
			}
			bid = CFDictionaryGetValue(d, kCFBundleIdentifierKey);
			if (bid && CFGetTypeID(bid) == CFStringGetTypeID() &&
			    CFStringGetLength((CFStringRef)bid) > 0)
				CFDictionarySetValue(
					rec, CFSTR("bundleIdentifier"), bid);
			CFArrayAppendValue(out, rec);
			CFRelease(rec);
			CFRelease(d);
		}
		if (nr > 64) {
			free(pids);
			free(skip);
			free(mins);
			free(ds);
			free(acts);
			free(hids);
		}
	}
	pthread_mutex_lock(&pre_run_lock);
	if (pre_run_apps)
		CFRelease(pre_run_apps);
	pre_run_apps = out;
	out = NULL;
	pthread_mutex_unlock(&pre_run_lock);
out:
	if (cg_snap)
		CFRelease(cg_snap);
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
	if (fka)
		CFRelease(fka);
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
	pre_run_grp = g;
	pthread_mutex_unlock(&pre_run_lock);
	if (!g)
		return;
	dispatch_group_async(
		g, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		  mkd_dock_items_prewarm_running();
		});
}

/* Regular running applications as dictionaries, sorted by pid. */
static id
items_running_applications(id self, SEL cmd)
{
	CFArrayRef pre = NULL, cg_snap = NULL;
	dispatch_group_t g;
	id apps, front, running, app, rec, name, url, bundle;
	pid_t active;
	size_t i, n, nr = 0;
	int cid = 0;
	struct run_app_row stack_rows[64], *rows = stack_rows;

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
	apps = mkd_arr();
	front = MID(mkd_ws(), "frontmostApplication");
	running = MID(mkd_ws(), "runningApplications");
	active = front ? MSG(pid_t, front, "processIdentifier") : 0;
	n = mkd_count(running);
	if (n > 64 && !(rows = malloc(n * sizeof(*rows))))
		return apps;
	for (i = 0; i < n; i++) {
		app = mkd_at(running, i);
		if (ML(app, "activationPolicy") != 0 ||
		    MB(app, "isTerminated"))
			continue;
		rows[nr].pid = MSG(pid_t, app, "processIdentifier");
		rows[nr].app = app;
		nr++;
	}
	qsort(rows, nr, sizeof(*rows), compare_run_apps);
	if (nr) {
		pid_t stack_pids[64], *pids = stack_pids;
		unsigned char stack_skip[64], *skip = stack_skip;
		unsigned char stack_min[64], *mins = stack_min;
		unsigned char stack_hid[64], *hids = stack_hid;

		cg_snap = copy_cg_windows();
		if (cg_snap)
			cid = mkd_skylight_conn();
		if (nr > 64) {
			pids = malloc(nr * sizeof(*pids));
			skip = malloc(nr);
			mins = malloc(nr);
			hids = malloc(nr);
		}
		if (pids && skip && mins && hids) {
			for (i = 0; i < nr; i++) {
				int is_act = rows[i].pid == active;
				int is_hid = MB(rows[i].app, "isHidden") != 0;
				pids[i] = rows[i].pid;
				hids[i] = (unsigned char)is_hid;
				skip[i] = (unsigned char)(is_act || is_hid);
			}
			cg_classify_minimized(cg_snap, cid, pids, skip, mins,
			                      nr);
			for (i = 0; i < nr; i++) {
				pid_t pid = rows[i].pid;
				int is_act = pid == active;
				app = rows[i].app;
				name = MID(app, "localizedName");
				rec = mkd_dict();
				mkd_put(rec, "pid", mkd_integer(pid));
				mkd_put(rec, "label", (name ? name : STR("")));
				mkd_put(rec, "active", mkd_boolean(is_act));
				mkd_put(rec, "hidden", mkd_boolean(hids[i]));
				mkd_put(rec, "minimized",
				        mkd_boolean(mins[i]));
				if ((url = MID(app, "bundleURL")))
					mkd_put(rec, "url",
					        MID(url, "absoluteString"));
				if ((bundle = MID(app, "bundleIdentifier")))
					mkd_put(rec, "bundleIdentifier",
					        bundle);
				mkd_add(apps, rec);
			}
		}
		if (nr > 64) {
			free(pids);
			free(skip);
			free(mins);
			free(hids);
		}
	}
	if (cg_snap)
		CFRelease(cg_snap);
	if (rows != stack_rows)
		free(rows);
	return apps;
}

static id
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

	  if (s->changed)
		  s->changed(s->items, s->revision);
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
	mkd_task_model_changed(&s->model);
	schedule_publish(self);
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
		s->started = s->pending = 0;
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

	  fire_observer(w, "workspace observer", ^(id o) {
	    mkd_task_model_notice(&dock_items_data(o)->model, name);
	    schedule_publish(o);
	  });
	};
	void (^spaces_changed)(id) = ^(id note) {
	  (void)note;
	  fire_observer(w, "spaces cache invalidate", ^(id o) {
	    if (dock_items_data(o)->cached_spaces)
		    CFRelease(dock_items_data(o)->cached_spaces);
	    dock_items_data(o)->cached_spaces = 0;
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
	mkd_assign(&s->pref_observer,
	            mkd_addobs(mkd_dnc(), STR("com.apple.dock.prefchanged"),
	                        0, queue, ^(id note) {
				  (void)note;
				  fire_observer(w, "dock pref observer",
				                ^(id o) {
						  mark_prefs_changed(o);
						});
				}));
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
	mkd_assign(&s->badges, 0);
	if (s->cached_spaces)
		CFRelease(s->cached_spaces);
	s->cached_spaces = 0;
	mkd_assign_block(&s->changed, 0);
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
merge_running_app(struct dock_items *s, id items, id by_url, id app)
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
	badge = 0;
	if (s->badges)
		badge = MSG1(id, s->badges, "objectForKey:", id, pid);
	if (!mkd_length(badge))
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
		merge_running_app(s, items, by_url,
		                  dictionary_or_empty(mkd_at(apps, i)));
	merge_cached_tiles(items, by_url, s->cached_pref_others, 1);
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

static id
items_context_menu_for_item(id self, SEL cmd, id ident)
{
	(void)cmd;
	return MSG2(id, self, "contextMenuForItem:displayID:", id, ident,
	            CGDirectDisplayID, 0);
}

static id
items_space_binding(id self, SEL cmd, id bundle)
{
	id bindings = 0, binding = 0;

	(void)self;
	(void)cmd;
	if (mkd_length(bundle))
		bindings = mkd_ar((id)CFPreferencesCopyAppValue(
			CFSTR("app-bindings"), CFSTR("com.apple.spaces")));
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

static size_t
items_visible_other_count(id self, SEL cmd, id item)
{
	(void)self;
	(void)cmd;
	return other_visible_apps(array_or_empty(mkd_get(item, "pids")), 0);
}

/* Run an app menu command, retrying once on a fresh port; a window item
 * (command 1) also switches to and activates the window of that title. */
static void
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

static void
items_set_other_option(id self, SEL cmd, id key, id value, id url)
{
	(void)self;
	(void)cmd;
	update_other_tile(url, key, value, 0);
}

/* Store the Spaces binding of bundle (a Space UUID, "AllSpaces" or none)
 * and apply it to the session and the running pids. */
static void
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
	load_skylight();
	set_bindings = skylight[SLS_SET_APP_BINDINGS];
	assign = skylight[SLS_ASSIGN_TO_SPACE];
	assign_all = skylight[SLS_ASSIGN_TO_ALL_SPACES];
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

static void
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

static void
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
static void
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
static void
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

static void
items_focus_window(id self, SEL cmd, pid_t pid, uint32_t wid)
{
	(void)self;
	(void)cmd;
	focus_window(pid, wid);
}

static void
items_set_opens_at_login(id self, SEL cmd, BOOL on, id app)
{
	(void)self;
	(void)cmd;
	mkd_dock_login_item(app, 1, on != 0);
}

/* The item's URL, preferring the one its Dock bookmark resolves to. */
static id
item_url(struct dock_items *s, id item)
{
	id ident = mkd_get(item, "id"), bookmarked = 0;

	if (s->bookmarks && ident)
		bookmarked = normalized_url(resolve_bookmark(
			MSG1(id, s->bookmarks, "objectForKey:", id, ident)));
	return url_from_string(bookmarked ? bookmarked :
	                                    mkd_get(item, "url"));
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
	CGDirectDisplayID display = 0;
	id screens = mkd_screens(), screen, number;
	size_t i, n = mkd_count(screens);

	for (i = 0; i <= n && !display; i++) {
		if (i < n)
			screen = mkd_at(screens, i);
		else
			screen = MC("NSScreen", "mainScreen");
		if (!screen)
			continue;
		if (i < n && !CGRectContainsPoint(mkd_frame(screen), loc))
			continue;
		number = mkd_get(MID(screen, "deviceDescription"),
		                  "NSScreenNumber");
		if (number)
			display =
				MSG(unsigned int, number, "unsignedIntValue");
	}
	return display;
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

/* Each process's windows and own menu, or a not-responding label;
 * returns whether a process does not respond. */
static int
add_running_entries(id self, id menu, id item, id ident,
                    CGDirectDisplayID display)
{
	struct dock_items *s = dock_items_data(self);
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
		s->cg_windows_scoped = 1;
		s->cg_windows_snap = NULL;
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
	if (s) {
		s->cg_windows_scoped = 0;
		if (s->cg_windows_snap) {
			CFRelease(s->cg_windows_snap);
			s->cg_windows_snap = NULL;
		}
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

static id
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

static void
items_set_changed(id self, SEL cmd, id handler)
{
	struct dock_items *s = dock_items_data(self);

	(void)cmd;
	mkd_assign_block(&s->changed, handler);
}

static void
items_set_badges(id self, SEL cmd, id badges)
{
	struct dock_items *s = dock_items_data(self);
	mkd_wbox copy;

	(void)cmd;
	if (!mkd_mainthread()) {
		copy = (mkd_wbox)mkd_copy(badges);
		on_main(s->weak, ^(id o) {
		  MV1(o, "setBadges:", id, (id)copy);
		});
		mkd_rel((id)copy);
		return;
	}
	if (badges && s->badges && mkd_eq(badges, s->badges))
		return;
	mkd_assign_copy(&s->badges, badges);
	mkd_task_model_changed(&s->model);
	schedule_publish(self);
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

static void
items_hide_others(id self, SEL cmd, id keep_pids)
{
	(void)self;
	(void)cmd;
	other_visible_apps(keep_pids, 1);
}

static void
items_remove_other_url(id self, SEL cmd, id url)
{
	(void)self;
	(void)cmd;
	update_other_tile(url, 0, 0, 1);
}

static void
items_reveal_url(id self, SEL cmd, id url)
{
	(void)self;
	(void)cmd;
	MV1(mkd_ws(), "activateFileViewerSelectingURLs:", id,
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, url));
}

static void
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

static void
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

/* Why item cannot be opened or revealed, or 0 with its URL in url. */
static int
perform_error(struct dock_items *s, MKDDockAction action, id item, id role,
              id *url)
{
	if (action != MKDDockActionOpen && action != MKDDockActionReveal)
		return PERFORM_UNSUPPORTED;
	if (!item || string_is(role, CFSTR("spacer")))
		return PERFORM_UNAVAILABLE;
	if (!(*url = item_url(s, item)))
		return PERFORM_NO_URL;
	if (action == MKDDockActionReveal && !MB(*url, "isFileURL"))
		return PERFORM_NOT_FILE;
	return 0;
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

static void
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
	cfg = MC("NSWorkspaceOpenConfiguration", "configuration");
	set_launch_environment(cfg);
	MV1(cfg, "setCreatesNewApplicationInstance:", BOOL, NO);
	done_copy = done ? Block_copy(done) : 0;
	is_app = string_is(role, CFSTR("application"));
	if (is_app) {
		MV1(cfg, "setAllowsRunningApplicationSubstitution:", BOOL, NO);
		if (mkd_flag(mkd_get(item, "running")) &&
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
		{ "setChanged:", (IMP)items_set_changed, "v@:@?" },
		{ "setBadges:", (IMP)items_set_badges, "v@:@" },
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
