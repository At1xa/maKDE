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
#include <ptrauth.h>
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
#include "app-windows.h"
#include "dock-items.h"
#include "dock-options.h"
#include "exit-wait.h"
#include "window-spaces.h"

extern id NSHomeDirectory(void),
	NSFileTypeForHFSTypeCode(uint32_t), NSLocalizedDescriptionKey,
	NSWorkspaceApplicationKey, NSWorkspaceDidLaunchApplicationNotification,
	NSWorkspaceDidTerminateApplicationNotification,
	NSWorkspaceDidActivateApplicationNotification,
	NSWorkspaceDidDeactivateApplicationNotification,
	NSWorkspaceDidHideApplicationNotification,
	NSWorkspaceDidUnhideApplicationNotification,
	NSWorkspaceActiveSpaceDidChangeNotification,
	NSApplicationDidChangeScreenParametersNotification;
extern const double NSFontWeightBold;

typedef void (^ChangeHandler)(id, unsigned long);
typedef void (^ErrorHandler)(id);

#define MENU_ICON_PT 16
#define RECENT_CACHE_CAP 32
#define ICON_CACHE_CAP 64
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

/* The sources cached_icon renders a menu image from. */
enum {
	ICON_PATH,
	ICON_FILE,
	ICON_HFS_TYPE,
	ICON_DATA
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
	/* Process identifier -> badge text. */
	id badges;
	CFArrayRef cached_spaces;
	dispatch_source_t pref_source;
	int started;
	int pending;
	int prefs_dirty;
	int manual;
	size_t revision;
	/* Bumped by start and stop so stale callbacks do nothing. */
	size_t epoch;
	struct mak4_task_model_state model;
	ChangeHandler changed;
	mak4_wbox weak;
};

static void publish_items(id self);
static void schedule_publish(id self);
static void login_refresh_async(void);
static void items_perform_action(id self, SEL cmd, MAK4DockAction action,
                                 id ident, ErrorHandler done);

static Class dock_items_type;
static ptrdiff_t dock_items_offset;
static void *skylight[SLS_COUNT];
static int skylight_loaded;

static inline struct dock_items *
dock_items_data(id items)
{
	return mak4_class_data(items, dock_items_offset);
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
	return a && mak4_eq(a, (id)s);
}

static inline id
array_or_empty(id v)
{
	if (mak4_kind(v, "NSArray"))
		return v;
	return MC("NSArray", "array");
}

static inline id
dictionary_or_empty(id v)
{
	if (mak4_kind(v, "NSDictionary"))
		return v;
	return MC("NSDictionary", "dictionary");
}

static inline id
string_or_nil(id v)
{
	if (mak4_kind(v, "NSString"))
		return mak4_ar(mak4_copy(v));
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
	if (!mak4_kind(data, "NSData"))
		return 0;
	return mak4_ar((id)CFURLCreateByResolvingBookmarkData(
		0, (CFDataRef)data, 0x300UL, 0, 0, 0, 0));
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
	return mak4_ar((id)CFPreferencesCopyAppValue(key, app));
}

static inline void
write_pref(CFStringRef app, CFStringRef key, id value, int notify)
{
	CFPreferencesSetAppValue(key, (CFPropertyListRef)value, app);
	CFPreferencesAppSynchronize(app);
	if (notify)
		mak4_dnc_post(STR("com.apple.dock.prefchanged"), 0, 0);
}

static void
load_skylight(void)
{
	const char *name =
		"SLSCopyWindowProperty\0SLSCopyManagedDisplaySpaces\0"
		"SLSManagedDisplaySetCurrentSpace\0"
		"_SLPSSetFrontProcessWithOptions\0"
		"SLPSPostEventRecordTo\0SLSEventIsAppUnresponsive\0"
		"SLSSessionSetCurrentSessionWorkspaceApplicationBindings\0"
		"SLSProcessAssignToSpace\0SLSProcessAssignToAllSpaces";
	int i;

	if (skylight_loaded)
		return;
	skylight_loaded = 1;
	for (i = 0; i < SLS_COUNT; i++) {
		skylight[i] = mak4_skylight_sym(name);
		name += strlen(name) + 1;
	}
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

static uint32_t
ax_window_id(AXUIElementRef window)
{
	static AXError (*get_window)(AXUIElementRef, CGWindowID *);
	CGWindowID wid = 0;

	if (!get_window)
		get_window = dlsym(RTLD_DEFAULT, "_AXUIElementGetWindow");
	if (!get_window || !window || get_window(window, &wid))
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
	spaces = wid ? mak4_window_spaces(wid) : 0;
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
                         struct mak4_app_window *out, size_t cap,
                         const uint32_t *skip, size_t nskip)
{
	CFIndex i;
	size_t n = 0;

	if (pid <= 0 || !cg_windows)
		return 0;
	for (i = 0; i < CFArrayGetCount(cg_windows); i++) {
		CFDictionaryRef info =
			(void *)CFArrayGetValueAtIndex(cg_windows, i);
		struct mak4_app_window e = { 0 };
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
mak4_app_windows_from_cg(pid_t pid, CFArrayRef cgw,
                         CFStringRef (*ct)(uint32_t, void *),
                         uint64_t (*sf)(uint32_t, void *), void *ctx,
                         struct mak4_app_window *out, size_t cap)
{
	return app_windows_from_cg_skip(pid, cgw, ct, sf, ctx, out, cap, 0, 0);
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
ax_window_entry(AXUIElementRef w, int *cid, struct mak4_app_window *e)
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
app_window_list(pid_t pid, struct mak4_app_window *out, size_t cap)
{
	int cid = mak4_skylight_conn(), any_active = 0;
	CFArrayRef windows, cg;
	struct mak4_app_window buf[MAX_WINDOWS], cg_buf[MAX_WINDOWS];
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
			struct mak4_app_window e = { 0 };

			if (!ax_window_entry(w, &cid, &e))
				continue;
			any_active |= e.active;
			e.space_id = e.wid ? window_space(e.wid, 0) : 0;
			buf[n++] = e;
		}
		CFRelease(windows);
	}
	if ((cg = copy_cg_windows())) {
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
		CFRelease(cg);
	}
	if (out && cap)
		memcpy(out, buf, (n < cap ? n : cap) * sizeof(*out));
	return n;
}

static CFArrayRef
copy_display_spaces(void)
{
	int cid = mak4_skylight_conn();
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
	cid = mak4_skylight_conn();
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
	int cid = mak4_skylight_conn();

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

/* Press the App Exposé shortcut (symbolic hot key 33) when one is set,
 * else focus the app's first window. */
static void
expose_or_focus(pid_t pid)
{
	int (*enabled)(int) =
		dlsym(RTLD_DEFAULT, "CGSIsSymbolicHotKeyEnabled");
	int (*hotkey)(int, uint16_t *, uint16_t *, uint32_t *) =
		dlsym(RTLD_DEFAULT, "CGSGetSymbolicHotKeyValue");
	uint16_t ch = 0, key = 0;
	uint32_t mods = 0;
	CGEventSourceRef src;
	CGEventRef down = 0, up = 0;

	if (enabled && hotkey && enabled(33) &&
	    !hotkey(33, &ch, &key, &mods) && key != 0xFFFF) {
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
		if (!elsewhere && (spaces = mak4_window_spaces(wid))) {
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
push_space_choice(struct mak4_space_choice *out, size_t cap, size_t *count,
                  int kind, int checked, int display, int desktop,
                  uint64_t space, CFStringRef uuid)
{
	static const char *const formats[6] = { "All Desktops",
	                                        "This Desktop",
	                                        "Desktop on Display %d",
	                                        "Desktop %d on Display %d",
	                                        "None",
	                                        "Desktop %d" };
	struct mak4_space_choice it = { kind,  checked, display, desktop,
	                                space, "",      "" };
	size_t format;

	if (uuid)
		cf_utf8(uuid, it.space_uuid, sizeof(it.space_uuid));
	if (kind == MAK4_SPACE_CHOICE_OTHER_DESKTOP && display <= 0)
		format = 5;
	else if (kind >= MAK4_SPACE_CHOICE_ALL &&
	         kind <= MAK4_SPACE_CHOICE_NONE)
		format = (size_t)(kind - 1);
	else
		format = 4;
	snprintf(it.title, sizeof(it.title), formats[format],
	         kind == MAK4_SPACE_CHOICE_DISPLAY_DESKTOP ? display : desktop,
	         display);
	if (*count < cap && out)
		out[*count] = it;
	(*count)++;
}

size_t
mak4_dock_space_menu_build(CFArrayRef ds, CFStringRef bu,
                           struct mak4_space_choice *out, size_t cap, int *vo)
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
	push_space_choice(out, cap, &count, MAK4_SPACE_CHOICE_ALL, any, 0, 0,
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
					MAK4_SPACE_CHOICE_THIS_DESKTOP :
					MAK4_SPACE_CHOICE_DISPLAY_DESKTOP,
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
				MAK4_SPACE_CHOICE_OTHER_DESKTOP, 1,
				displays == 1 ? 0 : display, index,
				space_id64(CFArrayGetValueAtIndex(spaces, j)),
				uuid);
			any = 1;
			bu = 0;
		}
		base = index;
	}
	push_space_choice(out, cap, &count, MAK4_SPACE_CHOICE_NONE, !any, 0, 0,
	                  0, 0);
	return count;
}

CFDictionaryRef
mak4_dock_ws_bindings_build(CFDictionaryRef ab, CFArrayRef ds)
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

	if (!mak4_length(s))
		return 0;
	if (!(url = url_from_string(s)))
		return 0;
	if (!mak4_length(MID(url, "scheme")))
		return 0;
	return normalized_url(url);
}

void
mak4_task_model_changed(struct mak4_task_model_state *s)
{
	s->generation++;
	s->structural = 1;
}

void
mak4_task_model_notice(struct mak4_task_model_state *s, id n)
{
	if (!n ||
	    (!mak4_eq(n, NSWorkspaceDidActivateApplicationNotification) &&
	     !mak4_eq(n, NSWorkspaceDidDeactivateApplicationNotification)))
		mak4_task_model_changed(s);
}

/* Whether some item of prev with pid in "pids" has the app at path. */
static int
is_known_app(id prev, id pid, id path)
{
	size_t i, n = mak4_count(prev);
	id it, url;

	for (i = 0; i < n; i++) {
		it = mak4_at(prev, i);
		if (!mak4_has(mak4_get(it, "pids"), pid))
			continue;
		url = url_from_string(mak4_get(it, "url"));
		return url &&
		       mak4_eq(MID(MID(url, "URLByStandardizingPath"), "path"),
		               path);
	}
	return 0;
}

/* Copy prev with "active" moved to the items holding active_pid, or nil
 * when no item changes. */
static id
copy_with_active(id prev, pid_t active_pid)
{
	id next = 0, pid = mak4_integer(active_pid), it, copy;
	size_t i, n = mak4_count(prev);
	int active, selected;

	for (i = 0; i < n; i++) {
		if (!(it = mak4_at(prev, i)))
			continue;
		active = mak4_flag(mak4_get(it, "active"));
		selected =
			active_pid > 0 && mak4_has(mak4_get(it, "pids"), pid);
		if (active == selected)
			continue;
		if (!next)
			next = MID(prev, "mutableCopy");
		copy = MID(it, "mutableCopy");
		mak4_put(copy, "active", mak4_boolean(selected));
		replace_owned(next, i, copy);
	}
	return next;
}

/* An activation alone only moves "active"; a structural change or an
 * unknown active app takes a full snapshot. */
static int
prepare_model(struct mak4_task_model_state *s, id src, id prev,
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
			pid = mak4_integer(active_pid);
			url = MID(app, "bundleURL");
			path = url ? MID(MID(url, "URLByStandardizingPath"),
			                 "path") :
			             0;
			if (!path || !is_known_app(prev, pid, path))
				mak4_task_model_changed(s);
		}
	}
	structural = s->structural;
	generation = s->generation;
	if (structural) {
		next = MID(src, "snapshot");
	} else if ((next = copy_with_active(prev, active_pid))) {
		copy = mak4_copy(next);
		CFRelease(next);
		next = mak4_ar(copy);
	} else {
		next = prev;
	}
	if (!next || MSG(size_t, src, "revision") != revision)
		return 0;
	if (s->generation == generation)
		s->structural = 0;
	if (next == prev)
		return 0;
	if (structural && mak4_eq(next, prev))
		return 0;
	*out = next;
	return 1;
}

int
mak4_task_model_prepare(struct mak4_task_model_state *s, id src, id *out)
{
	id prev = MID(src, "items");
	size_t revision = MSG(size_t, src, "revision");
	__block int ok = 0;

	if (mak4_try_block(
		    ^{
		      ok = prepare_model(s, src, prev, revision, out);
		    },
		    0)) {
		mak4_task_model_changed(s);
		return 0;
	}
	return ok;
}

/* The URL a Dock tile row points at: its bookmark, else a stored string. */
static id
tile_url(id tile)
{
	static const CFStringRef keys[2] = { CFSTR("file-data"),
	                                     CFSTR("url") };
	id url = resolve_bookmark(mak4_get(tile, "book")), sub, s;
	int j;

	for (j = 0; j < 2 && !url; j++) {
		sub = mak4_get_key(tile, keys[j]);
		if (!mak4_kind(sub, "NSDictionary"))
			continue;
		s = mak4_get(sub, "_CFURLString");
		if (mak4_kind(s, "NSString"))
			url = url_from_string(s);
	}
	return url;
}

static long
find_tile_row(id rows, id target, id bundle)
{
	id want = normalized_url(target), row, tile;
	size_t i, n = mak4_count(rows);

	for (i = 0; i < n; i++) {
		row = mak4_at(rows, i);
		if (!mak4_kind(row, "NSDictionary"))
			continue;
		tile = mak4_get(row, "tile-data");
		if (!mak4_kind(tile, "NSDictionary"))
			continue;
		if (mak4_length(bundle) &&
		    mak4_eq(mak4_get(tile, "bundle-identifier"), bundle))
			return (long)i;
		if (!want)
			continue;
		if (mak4_eq(normalized_url(tile_url(tile)), want))
			return (long)i;
	}
	return -1;
}

id
mak4_dock_update_other_rows(id rows, id target, id k, id val, int rem)
{
	id next, row, tile, tile_copy, res;
	long found;

	if (!target || !mak4_kind(rows, "NSArray"))
		return 0;
	next = MID(rows, "mutableCopy");
	found = find_tile_row(next, target, 0);
	if (found < 0 || (!rem && (!mak4_length(k) || !val))) {
		CFRelease(next);
		return 0;
	}
	if (rem) {
		MV1(next, "removeObjectAtIndex:", size_t, (size_t)found);
	} else {
		row = MID(mak4_at(next, (size_t)found), "mutableCopy");
		tile = mak4_get(row, "tile-data");
		if (mak4_kind(tile, "NSDictionary"))
			tile_copy = MID(tile, "mutableCopy");
		else
			tile_copy = MC("NSMutableDictionary", "new");
		mak4_set(tile_copy, k, val);
		mak4_put(row, "tile-data", tile_copy);
		CFRelease(tile_copy);
		replace_owned(next, (size_t)found, row);
	}
	res = mak4_copy(next);
	CFRelease(next);
	return mak4_ar(res);
}

static void
on_main(mak4_wbox w, void (^fn)(id))
{
	dispatch_async(dispatch_get_main_queue(), ^{
	  id o = mak4_wbox_load(w);

	  if (!o)
		  return;
	  fn(o);
	  CFRelease(o);
	});
}

static void
fire_observer(mak4_wbox w, const char *tag, void (^fn)(id))
{
	id o = mak4_wbox_load(w);

	if (!o)
		return;
	mak4_try_log(tag, ^{
	  fn(o);
	});
	CFRelease(o);
}

static size_t
menu_source_best_index(CGImageSourceRef src, size_t want)
{
	size_t n = CGImageSourceGetCount(src), i, best = 0;
	size_t best_ge = SIZE_MAX, best_lt = 0, best_ge_i = 0, best_lt_i = 0;

	if (n <= 1)
		return 0;
	for (i = 0; i < n; i++) {
		CFDictionaryRef p =
			CGImageSourceCopyPropertiesAtIndex(src, i, 0);
		CFNumberRef nw, nh;
		int iw = 0, ih = 0;
		size_t side;

		if (!p)
			continue;
		nw = CFDictionaryGetValue(p, kCGImagePropertyPixelWidth);
		nh = CFDictionaryGetValue(p, kCGImagePropertyPixelHeight);
		if (nw)
			CFNumberGetValue(nw, kCFNumberIntType, &iw);
		if (nh)
			CFNumberGetValue(nh, kCFNumberIntType, &ih);
		CFRelease(p);
		if (iw <= 0 || ih <= 0)
			continue;
		side = (size_t)(iw > ih ? iw : ih);
		if (side >= want && side < best_ge) {
			best_ge = side;
			best_ge_i = i;
		} else if (side < want && side > best_lt) {
			best_lt = side;
			best_lt_i = i;
		}
	}
	if (best_ge != SIZE_MAX)
		best = best_ge_i;
	else if (best_lt > 0)
		best = best_lt_i;
	return best;
}

/* The smallest representation covering a 16 pt icon at 2x, decoded whole
 * rather than through ImageIO's subsampling thumbnail path. */
static CGImageRef
menu_source_image(CGImageSourceRef src)
{
	CGImageRef cg;

	if (!src)
		return 0;
	cg = CGImageSourceCreateImageAtIndex(
		src, menu_source_best_index(src, MENU_ICON_PT * 2), 0);
	CFRelease(src);
	return cg;
}

static CGContextRef
menu_bitmap_context(size_t w, size_t h)
{
	CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
	CGContextRef ctx;

	if (!cs)
		return 0;
	ctx = CGBitmapContextCreate(
		0, w, h, 8, w * 4, cs,
		(CGBitmapInfo)kCGImageAlphaPremultipliedLast);
	CGColorSpaceRelease(cs);
	return ctx;
}

/* Dock sub_10003dfc8: set size and scale on a descriptor, prepare it,
 * take imageForImageDescriptor:'s CGImage, and skip placeholders. */
static CGImageRef
menu_isicon_image(id icon, double pt, double sc)
{
	Class dc = objc_getClass("ISImageDescriptor");
	id desc, img;
	CGImageRef raw, cg = 0;

	if (!icon || !dc || !(desc = MID(MID((id)dc, "alloc"), "init")))
		return 0;
	MV1(desc, "setSize:", CGSize, CGSizeMake(pt, pt));
	MV1(desc, "setScale:", CGFloat, sc);
	MV1(icon, "prepareImagesForImageDescriptors:", id,
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, desc));
	img = MSG1(id, icon, "imageForImageDescriptor:", id, desc);
	if (img && !MB(img, "placeholder") &&
	    (raw = MSG(CGImageRef, img, "CGImage")))
		cg = CGImageRetain(raw);
	CFRelease(desc);
	return cg;
}

/* Dock block 0x10000da48 on a (pt * sc)-pixel square bitmap: copy
 * compositing, CTM scaled by sc, the image drawn into {0, 0, pt, pt}.
 * Images that are not square keep their aspect centred in that square. */
static CGImageRef
menu_render(CGImageRef cg, id ns, double pt, double sc)
{
	size_t px = (size_t)(pt * sc);
	CGRect r = CGRectMake(0, 0, pt, pt);
	CGContextRef ctx;
	CGImageRef out;
	CGSize sz;
	double f;
	id gc;

	if ((!cg && !ns) || !px || !(ctx = menu_bitmap_context(px, px)))
		return 0;
	sz = cg ? CGSizeMake(CGImageGetWidth(cg), CGImageGetHeight(cg)) :
	          MSG(CGSize, ns, "size");
	if (sz.width > 0 && sz.height > 0 && sz.width != sz.height) {
		f = pt / fmax(sz.width, sz.height);
		r = CGRectMake((pt - sz.width * f) / 2,
		               (pt - sz.height * f) / 2, sz.width * f,
		               sz.height * f);
	}
	CGContextSetBlendMode(ctx, kCGBlendModeCopy);
	CGContextScaleCTM(ctx, sc, sc);
	if (cg) {
		CGContextDrawImage(ctx, r, cg);
	} else {
		gc = CLS("NSGraphicsContext");
		MV(gc, "saveGraphicsState");
		MV1(gc, "setCurrentContext:", id,
		    MSG2(id, gc, "graphicsContextWithCGContext:flipped:",
		         CGContextRef, ctx, BOOL, NO));
		MSG4(void, ns,
		     "drawInRect:fromRect:operation:fraction:", CGRect, r,
		     CGRect, CGRectZero, size_t, 1, CGFloat, 1.0);
		MV(gc, "restoreGraphicsState");
	}
	out = CGBitmapContextCreateImage(ctx);
	CGContextRelease(ctx);
	return out;
}

/* A 16 pt NSImage holding one exact bitmap per scale, 1x and 2x, the way
 * ECSizedIconImageCache keeps one render per size and scale factor. */
static id
menu_image(id icon, CGImageRef cg, id ns)
{
	static const double scs[2] = { 1, 2 };
	CGSize sz = CGSizeMake(MENU_ICON_PT, MENU_ICON_PT);
	CGImageRef src, out;
	id img = 0, rep;
	size_t i;

	for (i = 0; i < 2; i++) {
		if (icon)
			src = menu_isicon_image(icon, MENU_ICON_PT, scs[i]);
		else if (cg)
			src = CGImageRetain(cg);
		else
			src = 0;
		out = menu_render(src, src ? 0 : ns, MENU_ICON_PT, scs[i]);
		if (src)
			CGImageRelease(src);
		if (!out)
			continue;
		if (!img)
			img = MSG1(id, MID(CLS("NSImage"), "alloc"),
			           "initWithSize:", CGSize, sz);
		rep = MSG1(id, MID(CLS("NSBitmapImageRep"), "alloc"),
		           "initWithCGImage:", CGImageRef, out);
		CGImageRelease(out);
		MV1(rep, "setSize:", CGSize, sz);
		MV1(img, "addRepresentation:", id, rep);
		CFRelease(rep);
	}
	return img;
}

static id
menu_file_image(id path)
{
	Class ic = objc_getClass("ISIcon");
	id u = path ? MSG1(id, CLS("NSURL"), "fileURLWithPath:", id, path) : 0;
	id icon = ic && u ? MSG1(id, MID((id)ic, "alloc"), "initWithURL:", id,
	                         u) :
	                    0;
	id img = menu_image(
		icon, 0,
		icon || !path ? 0 :
				MSG1(id, mak4_ws(), "iconForFile:", id, path));

	if (icon)
		CFRelease(icon);
	return img;
}

static id
menu_hfs_image(uint32_t hfs)
{
	Class ic = objc_getClass("ISIcon");
	char tag[5];
	id ut, tid, icon = 0, type, fallback, img;
	int k;

	for (k = 0; k < 4; k++)
		tag[k] = (char)((hfs >> (24 - 8 * k)) & 0xff);
	tag[4] = 0;
	for (k = 0; k < 4; k++) {
		if ((unsigned char)tag[k] < 0x20 ||
		    (unsigned char)tag[k] >= 0x7f)
			break;
	}
	if (ic && k == 4 && CLS("UTType")) {
		ut = MSG3(id, CLS("UTType"),
		          "typeWithTag:tagClass:conformingToType:", id,
		          STR(tag), id, STR("com.apple.ostype"), id, 0);
		if (ut && !MB(ut, "isDynamic") &&
		    (tid = MID(ut, "identifier")))
			icon = MSG1(id, MID((id)ic, "alloc"),
			            "initWithType:", id, tid);
	}
	fallback = 0;
	if (!icon && (type = NSFileTypeForHFSTypeCode(hfs)))
		fallback = MSG1(id, mak4_ws(), "iconForFileType:", id, type);
	img = menu_image(icon, 0, fallback);
	if (icon)
		CFRelease(icon);
	return img;
}

/* Image data or file: decoded whole, else drawn by NSImage (ns is +1). */
static id
menu_decoded_image(CGImageSourceRef src, id ns)
{
	CGImageRef cg = menu_source_image(src);
	id img;

	if (cg) {
		img = menu_image(0, cg, 0);
		CGImageRelease(cg);
		if (ns)
			CFRelease(ns);
		return img;
	}
	if (!ns)
		return 0;
	img = menu_image(0, 0, ns);
	CFRelease(ns);
	return img;
}

static id
menu_data_image(id data)
{
	return menu_decoded_image(
		CGImageSourceCreateWithData((CFDataRef)data, 0),
		MSG1(id, MID(CLS("NSImage"), "alloc"), "initWithData:", id,
		     data));
}

static id
menu_path_image(id path)
{
	const char *p = mak4_fsrep(path);
	CFURLRef url =
		p && *p ? CFURLCreateFromFileSystemRepresentation(
				  0, (const UInt8 *)p, (CFIndex)strlen(p), 0) :
			  0;
	CGImageSourceRef src = url ? CGImageSourceCreateWithURL(url, 0) : 0;
	id img;

	if (url)
		CFRelease(url);
	if ((img = menu_decoded_image(
		     src, MSG1(id, MID(CLS("NSImage"), "alloc"),
		               "initWithContentsOfFile:", id, path))))
		return img;
	return MSG1(BOOL, MC("NSFileManager", "defaultManager"),
	            "fileExistsAtPath:", id, path) ?
	               menu_file_image(path) :
	               0;
}

struct icon_entry {
	int kind;
	uint32_t hfs;
	uint64_t hash;
	size_t len;
	id path, img;
};

static int
icon_entry_matches(const struct icon_entry *e, int kind, uint32_t hfs,
                   uint64_t hash, size_t len, id obj)
{
	if (e->kind != kind)
		return 0;
	if (kind == ICON_HFS_TYPE)
		return e->hfs == hfs;
	if (kind == ICON_DATA)
		return e->hash == hash && e->len == len;
	return mak4_eq(e->path, obj);
}

static id
render_icon(int kind, uint32_t hfs, id obj)
{
	if (kind == ICON_HFS_TYPE)
		return menu_hfs_image(hfs);
	if (kind == ICON_DATA)
		return menu_data_image(obj);
	if (kind == ICON_PATH)
		return menu_path_image(obj);
	return menu_file_image(obj);
}

/* A menu image for a path, a file's icon, an HFS type or image data, kept
 * in a small LRU keyed by path, type code or an FNV-1a hash of the data. */
static id
cached_icon(int kind, uint32_t hfs, id obj)
{
	static struct icon_entry lru[ICON_CACHE_CAP];
	static size_t count;
	struct icon_entry tmp;
	uint64_t hash = 14695981039346656037ULL;
	size_t len = 0, i;
	const unsigned char *bytes;
	id img = 0, path;
	void *pool;

	if (kind == ICON_DATA) {
		bytes = MSG(const unsigned char *, obj, "bytes");
		if (!bytes || !(len = mak4_length(obj)))
			return 0;
		for (i = 0; i < len; i++)
			hash = (hash ^ bytes[i]) * 1099511628211ULL;
	} else if (kind < ICON_HFS_TYPE && !obj) {
		return 0;
	}
	for (i = count; i-- > 0;) {
		if (!icon_entry_matches(&lru[i], kind, hfs, hash, len, obj))
			continue;
		img = lru[i].img;
		mak4_lru_promote(lru, sizeof(tmp), count, i, &tmp);
		return img;
	}
	pool = objc_autoreleasePoolPush();
	img = render_icon(kind, hfs, obj);
	objc_autoreleasePoolPop(pool);
	if (!img)
		return 0;
	if (count == ICON_CACHE_CAP) {
		mak4_rel(lru[0].path);
		mak4_rel(lru[0].img);
		mak4_lru_shift(lru, sizeof(*lru), ICON_CACHE_CAP);
		count--;
	}
	path = 0;
	if (kind < ICON_HFS_TYPE)
		path = mak4_copy(obj);
	tmp = (struct icon_entry){ kind, hfs, hash, len, path, img };
	lru[count++] = tmp;
	return img;
}

static void
set_item_image(id item, id img)
{
	static int checked, has_visibility;

	if (!img)
		return;
	MV1(item, "setImage:", id, img);
	if (!checked) {
		checked = 1;
		has_visibility =
			mak4_responds(item, "setPreferredImageVisibility:");
	}
	if (has_visibility)
		MV1(item, "setPreferredImageVisibility:", long, 1);
}

static void
remove_observer(id center, id *slot)
{
	if (!*slot)
		return;
	MV1(center, "removeObserver:", id, *slot);
	mak4_assign(slot, 0);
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
	MSG3_SEL(void, mak4_ws(),
	         is_app ? MAK4_SEL("openApplicationAtURL:configuration:"
	                           "completionHandler:") :
	                  MAK4_SEL("openURL:configuration:completionHandler:"),
	         id, url, id, cfg, void (^)(id, id), cb);
}

/* The mixed-state mark of a window item: a diamond for minimized, a small
 * bold dot for edited. */
static id
mark_image(int edited)
{
	static id cache[2];
	id img, cfg, sized;

	if (cache[edited])
		return cache[edited];
	img = MSG2(id, CLS("NSImage"),
	           "imageWithSystemSymbolName:accessibilityDescription:", id,
	           STR(edited ? "circle.fill" : "diamond.fill"), id,
	           STR(edited ? "Edited" : "Minimized"));
	if (img && edited && CLS("NSImageSymbolConfiguration") &&
	    (cfg = MSG2(id, CLS("NSImageSymbolConfiguration"),
	                "configurationWithPointSize:weight:", double, 6.0,
	                double, NSFontWeightBold)) &&
	    (sized = MSG1(id, img, "imageWithSymbolConfiguration:", id, cfg)))
		img = sized;
	if (!img)
		return 0;
	mak4_assign(&cache[edited], img);
	return cache[edited];
}

static void
set_mixed_mark(id item, int edited)
{
	MV1(item, "setState:", long, -1L);
	MV1(item, "setMixedStateImage:", id, mark_image(edited));
}

static id
new_menu_item(id title, const char *action)
{
	return mak4_ar(MSG3(id, MID(CLS("NSMenuItem"), "alloc"),
	                    "initWithTitle:action:keyEquivalent:", id,
	                    (title ? title : STR("")), SEL,
	                    (action ? sel_registerName(action) : 0), id,
	                    STR("")));
}

static id
new_menu(id title)
{
	id menu = MSG1(id, MID(CLS("NSMenu"), "alloc"), "initWithTitle:", id,
	               (title ? title : STR("")));

	MV1(menu, "setAutoenablesItems:", BOOL, NO);
	return mak4_ar(menu);
}

static id
section_header(id title)
{
	id s = title ? title : STR("");
	id item;

	if (mak4_responds(CLS("NSMenuItem"), "sectionHeaderWithTitle:"))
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
	return mak4_ar((id)s);
}

/* The item for url, made with these fields when new; fallback_id names
 * items without a URL. */
static id
insert_item(id items, id by_url, id url, const char *role, id label, id bundle,
            int persistent, int recent, id fallback_id)
{
	static const char *const flags[5] = { "running", "active", "hidden",
	                                      "persistent", "recent" };
	id it = url ? MSG1(id, by_url, "objectForKey:", id, url) : 0;
	int i;

	if (!it) {
		it = mak4_dict();
		mak4_put(it, "id", (url ? url : fallback_id));
		mak4_put(it, "role", STR(role));
		mak4_put(it, "label", (label ? label : STR("")));
		mak4_put(it, "pids", mak4_arr());
		for (i = 0; i < 5; i++)
			mak4_put(it, flags[i], mak4_boolean(0));
		if (url) {
			mak4_put(it, "url", url);
			mak4_set(by_url, url, it);
		}
		if (mak4_length(bundle))
			mak4_put(it, "bundleIdentifier", bundle);
		mak4_add(items, it);
	}
	if (persistent)
		mak4_put(it, "persistent", mak4_boolean(1));
	if (recent)
		mak4_put(it, "recent", mak4_boolean(1));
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
	size_t i, j, n = mak4_count(src);
	id row, tile, type, book, url, bundle, label, it, v;

	for (i = 0; i < n; i++) {
		row = dictionary_or_empty(mak4_at(src, i));
		tile = dictionary_or_empty(mak4_get(row, "tile-data"));
		type = string_or_nil(mak4_get(row, "tile-type"));
		if (string_is(type, CFSTR("trash-tile")))
			continue;
		book = mak4_get(tile, "book");
		url = normalized_url(resolve_bookmark(book));
		if (url && bookmarks && mak4_kind(book, "NSData"))
			mak4_set(bookmarks, url, book);
		if (!url)
			url = normalized_url_string(
				mak4_get(dictionary_or_empty(
						 mak4_get(tile, "file-data")),
				         "_CFURLString"));
		if (!url)
			url = normalized_url_string(mak4_get(
				dictionary_or_empty(mak4_get(tile, "url")),
				"_CFURLString"));
		if (string_is(type, CFSTR("spacer-tile")) ||
		    string_is(type, CFSTR("small-spacer-tile"))) {
			v = mak4_get(row, "GUID");
			insert_item(items, by_url, 0, "spacer", STR(""), 0,
			            persistent, 0,
			            format_string(CFSTR("%@:spacer:%@"),
			                          prefix,
			                          v ? v : mak4_num_u(i)));
			continue;
		}
		if (!other) {
			bundle = string_or_nil(
				mak4_get(tile, "bundle-identifier"));
			if (!url && !mak4_length(bundle))
				continue;
			insert_item(
				items, by_url, url, "application",
				string_or_nil(mak4_get(tile, "file-label")),
				bundle, persistent, recent,
				format_string(CFSTR("bundle:%@"),
				              bundle ? bundle : STR(""), 0));
			continue;
		}
		if (!url)
			continue;
		label = string_or_nil(mak4_get(tile, "file-label"));
		if (!label)
			label = string_or_nil(mak4_get(tile, "label"));
		it = insert_item(items, by_url, url, other_tile_role(type),
		                 label, 0, 1, 0, STR(""));
		for (j = 0; j < 4; j++) {
			v = mak4_get_string(tile, options[j]);
			if (mak4_kind(v, "NSNumber"))
				mak4_put(it, options[j], v);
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
	return mak4_ar((id)prefs);
}

static long
compare_pids(id a, id b, void *ctx)
{
	(void)ctx;
	return (MSG(int, mak4_get(a, "pid"), "intValue") >
	        MSG(int, mak4_get(b, "pid"), "intValue")) -
	       (MSG(int, mak4_get(a, "pid"), "intValue") <
	        MSG(int, mak4_get(b, "pid"), "intValue"));
}

/* Regular running applications as dictionaries, sorted by pid. */
static id
items_running_applications(id self, SEL cmd)
{
	id apps = mak4_arr(), front = MID(mak4_ws(), "frontmostApplication");
	id running = MID(mak4_ws(), "runningApplications"), app, rec, name,
	   url, bundle;
	pid_t active = front ? MSG(pid_t, front, "processIdentifier") : 0, pid;
	size_t i, n = mak4_count(running);

	(void)self;
	(void)cmd;
	for (i = 0; i < n; i++) {
		app = mak4_at(running, i);
		if (ML(app, "activationPolicy") != 0 ||
		    MB(app, "isTerminated"))
			continue;
		pid = MSG(pid_t, app, "processIdentifier");
		name = MID(app, "localizedName");
		rec = mak4_dict();
		mak4_put(rec, "pid", mak4_integer(pid));
		mak4_put(rec, "label", (name ? name : STR("")));
		mak4_put(rec, "active", mak4_boolean(pid == active));
		mak4_put(rec, "hidden", mak4_boolean(MB(app, "isHidden")));
		if ((url = MID(app, "bundleURL")))
			mak4_put(rec, "url", MID(url, "absoluteString"));
		if ((bundle = MID(app, "bundleIdentifier")))
			mak4_put(rec, "bundleIdentifier", bundle);
		mak4_add(apps, rec);
	}
	MV2(apps, "sortUsingFunction:context:", long (*)(id, id, void *),
	    compare_pids, void *, 0);
	return apps;
}

static id
item_by_id(id self, id ident)
{
	id items = dock_items_data(self)->items, it;
	size_t i, n = ident ? mak4_count(items) : 0;

	for (i = 0; i < n; i++) {
		it = mak4_at(items, i);
		if (mak4_eq(mak4_get(it, "id"), ident))
			return it;
	}
	return 0;
}

static void
publish_items(id self)
{
	struct dock_items *s = dock_items_data(self);
	id next = 0;

	if (!mak4_mainthread()) {
		on_main(s->weak, ^(id o) {
		  publish_items(o);
		});
		return;
	}
	if (!mak4_task_model_prepare(&s->model, self, &next))
		return;
	mak4_assign(&s->items, next);
	s->revision++;
	mak4_try_log("dock-items publish", ^{
	  id tokens = mak4_copy(MID(s->subscribers, "allKeys"));
	  ChangeHandler handler;
	  size_t i, n;

	  if (s->changed)
		  s->changed(s->items, s->revision);
	  n = mak4_count(tokens);
	  for (i = 0; i < n; i++) {
		  handler = (ChangeHandler)MSG1(id, s->subscribers,
			                        "objectForKey:", id,
			                        mak4_at(tokens, i));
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
	  mak4_try_log("dock-items schedule", ^{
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
	mak4_task_model_changed(&s->model);
	schedule_publish(self);
}

/* Watch the Dock preferences file, or its directory until the file
 * exists, and re-arm when the file is replaced. */
static void
watch_prefs_vnode(id self)
{
	struct dock_items *s = dock_items_data(self);
	mak4_wbox w = s->weak;
	size_t epoch = s->epoch;
	const char *file = mak4_fsrep(s->pref_path),
		   *dir = mak4_fsrep(s->pref_dir_path);
	int fd = -1, is_file = 0;
	unsigned long mask;
	dispatch_source_t src;

	mak4_cancel_source(&s->pref_source);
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
			  const char *path = mak4_fsrep(os->pref_path);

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

	if (full && !mak4_mainthread()) {
		on_main(s->weak, ^(id o) {
		  stop_observing(o, 1);
		});
		return;
	}
	if (full) {
		s->started = s->pending = 0;
		s->epoch++;
		mak4_assign(&s->prefs, 0);
		mak4_assign(&s->bookmarks, 0);
	}
	if (s->workspace_observers) {
		center = mak4_ws_nc();
		n = mak4_count(s->workspace_observers);
		for (i = 0; i < n; i++)
			MV1(center, "removeObserver:", id,
			    mak4_at(s->workspace_observers, i));
		mak4_assign(&s->workspace_observers, 0);
	}
	remove_observer(mak4_nc(), &s->screen_observer);
	remove_observer(mak4_dnc(), &s->pref_observer);
	if (s->cached_spaces)
		CFRelease(s->cached_spaces);
	s->cached_spaces = 0;
	mak4_cancel_source(&s->pref_source);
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
	id queue = MC("NSOperationQueue", "mainQueue"), center = mak4_ws_nc(),
	   dir, token;
	mak4_wbox w = s->weak;
	int i;
	void (^workspace_changed)(id) = ^(id note) {
	  id name = note ? MID(note, "name") : 0;

	  fire_observer(w, "workspace observer", ^(id o) {
	    mak4_task_model_notice(&dock_items_data(o)->model, name);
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

	if (!mak4_mainthread() || s->started)
		return;
	s->started = 1;
	s->epoch++;
	mak4_assign(&s->workspace_observers, mak4_arr());
	/* The active Space change only invalidates the Spaces cache. */
	for (i = 0; i < 7; i++) {
		token = mak4_addobs(center, names[i], 0, queue,
		                    i < 6 ? workspace_changed :
		                            spaces_changed);
		if (token)
			mak4_add(s->workspace_observers, token);
	}
	mak4_assign(
		&s->screen_observer,
		mak4_addobs(mak4_nc(),
		            NSApplicationDidChangeScreenParametersNotification,
		            0, queue, spaces_changed));
	mak4_assign(&s->pref_observer,
	            mak4_addobs(mak4_dnc(), STR("com.apple.dock.prefchanged"),
	                        0, queue, ^(id note) {
				  (void)note;
				  fire_observer(w, "dock pref observer",
				                ^(id o) {
						  mark_prefs_changed(o);
						});
				}));
	dir = mak4_path_join(NSHomeDirectory(), "Library/Preferences");
	mak4_assign(&s->pref_dir_path, dir);
	mak4_assign(&s->pref_path,
	            mak4_path_join(dir, "com.apple.dock.plist"));
	watch_prefs_vnode(self);
	login_refresh_async();
	MV(self, "refresh");
}

static id
items_init(id self, SEL cmd)
{
	static int login_loaded;
	struct dock_items *s;

	if (!(self = MSUPER(id, self, objc_getClass("NSObject"), cmd)))
		return 0;
	s = dock_items_data(self);
	mak4_assign(&s->items, MC("NSArray", "array"));
	s->subscribers = MC("NSMutableDictionary", "new");
	s->weak = mak4_wbox_new(self);
	if (!login_loaded) {
		login_loaded = 1;
		login_refresh_async();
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
	return MID(mak4_ws(), "frontmostApplication");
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
	mak4_task_model_changed(&s->model);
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
	if (!mak4_count(s->subscribers))
		stop_observing(self, 1);
}

static void
items_dealloc(id self, SEL cmd)
{
	struct dock_items *s = dock_items_data(self);
	id *fields[7] = { &s->items,       &s->pref_path, &s->pref_dir_path,
	                  &s->subscribers, &s->bookmarks, &s->prefs,
	                  &s->badges };
	int i;

	stop_observing(self, 0);
	for (i = 0; i < 7; i++)
		mak4_assign(fields[i], 0);
	if (s->cached_spaces)
		CFRelease(s->cached_spaces);
	s->cached_spaces = 0;
	mak4_assign_block(&s->changed, 0);
	if (s->weak) {
		mak4_rel((id)s->weak);
		s->weak = 0;
	}
	MSUPER(void, self, objc_getClass("NSObject"), cmd);
}

/* The one item with this bundle identifier, or nil when none or several
 * have it. */
static id
unique_item_with_bundle(id items, id bundle)
{
	id found = 0, it;
	size_t i, n = mak4_count(items);

	for (i = 0; i < n; i++) {
		it = mak4_at(items, i);
		if (!mak4_eq(mak4_get(it, "bundleIdentifier"), bundle))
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

	url = normalized_url_string(mak4_get(app, "url"));
	bundle = string_or_nil(mak4_get(app, "bundleIdentifier"));
	pid = mak4_get(app, "pid");
	if (!mak4_kind(pid, "NSNumber") || MSG(int, pid, "intValue") <= 0 ||
	    (!url && !mak4_length(bundle)))
		return;
	if (url)
		it = MSG1(id, by_url, "objectForKey:", id, url);
	else
		it = unique_item_with_bundle(items, bundle);
	if (!it)
		it = insert_item(items, by_url, url, "application",
		                 string_or_nil(mak4_get(app, "label")), bundle,
		                 0, 0,
		                 format_string(CFSTR("bundle:%@"),
		                               bundle ? bundle : STR(""), 0));
	pids = mak4_get(it, "pids");
	if (!mak4_has(pids, pid))
		mak4_add(pids, pid);
	was_running = mak4_flag(mak4_get(it, "running"));
	mak4_put(it, "running", mak4_boolean(1));
	mak4_put(it, "active",
	         mak4_boolean(mak4_flag(mak4_get(it, "active")) ||
	                      mak4_flag(mak4_get(app, "active"))));
	mak4_put(it, "hidden",
	         mak4_boolean(
			 (!was_running || mak4_flag(mak4_get(it, "hidden"))) &&
			 mak4_flag(mak4_get(app, "hidden"))));
	badge = 0;
	if (s->badges)
		badge = MSG1(id, s->badges, "objectForKey:", id, pid);
	if (!mak4_length(badge))
		badge = string_or_nil(mak4_get(app, "badge"));
	if (mak4_length(badge) && !mak4_get(it, "badge"))
		mak4_put(it, "badge", badge);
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
	if (s->prefs_dirty || !s->prefs) {
		mak4_assign(&s->prefs, MID(self, "readPreferences"));
		s->prefs_dirty = 0;
	}
	if (!s->bookmarks)
		s->bookmarks = MC("NSMutableDictionary", "new");
	MV(s->bookmarks, "removeAllObjects");
	apps = MID(self, "runningApplications");
	items = mak4_arr();
	by_url = mak4_dict();
	insert_item(
		items, by_url,
		normalized_url_string(STR(
			"file:///System/Library/CoreServices/Finder.app/")),
		"application", STR("Finder"), STR("com.apple.finder"), 1, 0,
		STR("finder"));
	merge_tile_rows(items, by_url, s->bookmarks,
	                array_or_empty(mak4_get(s->prefs, "persistent-apps")),
	                0, 1, 0, STR("persistent-apps"));
	v = mak4_get(s->prefs, "show-recents");
	if (!mak4_kind(v, "NSNumber") || mak4_flag(v))
		merge_tile_rows(
			items, by_url, s->bookmarks,
			array_or_empty(mak4_get(s->prefs, "recent-apps")), 0,
			0, 1, STR("recent-apps"));
	n = mak4_count(apps);
	for (i = 0; i < n; i++)
		merge_running_app(s, items, by_url,
		                  dictionary_or_empty(mak4_at(apps, i)));
	merge_tile_rows(
		items, by_url, s->bookmarks,
		array_or_empty(mak4_get(s->prefs, "persistent-others")), 1, 1,
		0, STR("other"));
	return items;
}

static id
items_subscribe(id self, SEL cmd, ChangeHandler handler)
{
	struct dock_items *s = dock_items_data(self);
	id token;
	ChangeHandler copy;

	(void)cmd;
	if (!mak4_mainthread())
		return 0;
	start_observing(self);
	token = MID(MC("NSUUID", "UUID"), "UUIDString");
	if (handler) {
		copy = Block_copy(handler);
		mak4_set(s->subscribers, token, (id)copy);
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
	mach_port_t port = mak4_app_menu_port_for_pid(pid);
	CFAbsoluteTime start;
	CFArrayRef entries;

	(void)self;
	(void)cmd;
	if (!port)
		return 0;
	start = CFAbsoluteTimeGetCurrent();
	entries = mak4_app_menu_copy(port, 80);
	if (entries || CFAbsoluteTimeGetCurrent() - start >= 0.05)
		return mak4_ar((id)entries);
	mak4_app_menu_invalidate_pid(pid);
	port = mak4_app_menu_port_for_pid(pid);
	if (!port)
		return mak4_ar(0);
	return mak4_ar((id)mak4_app_menu_copy(port, 80));
}

static id
items_fallback_windows(id self, SEL cmd, pid_t pid, BOOL active)
{
	struct mak4_app_window windows[MAX_WINDOWS];
	size_t n = app_window_list(pid, windows, MAX_WINDOWS), i;
	id list = mak4_arr(), e;

	(void)self;
	(void)cmd;
	(void)active;
	for (i = 0; i < n && i < MAX_WINDOWS; i++) {
		e = mak4_dict();
		mak4_put(e, "wid", mak4_num_u(windows[i].wid));
		mak4_put(e, "space", mak4_u64(windows[i].space_id));
		mak4_put(e, "minimized", mak4_boolean(windows[i].minimized));
		mak4_put(e, "active", mak4_boolean(windows[i].active));
		mak4_put(e, "title", STR(windows[i].title));
		mak4_add(list, e);
	}
	return list;
}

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

static void
recent_cache_drop(size_t i)
{
	mak4_rel(recent_cache[i].bundle);
	mak4_rel(recent_cache[i].urls);
	mak4_rel(recent_cache[i].names);
	mak4_lru_shift(&recent_cache[i], sizeof(*recent_cache),
	               recent_cache_count - i);
	recent_cache_count--;
}

/* The display names cached with the URL list urls, or nil. */
static id
recent_cached_names(id urls)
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
		             mak4_fsrep(NSHomeDirectory()), mak4_utf8(bundle),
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
	       mak4_eq(e->bundle, bundle);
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
			mak4_add(classes, CLS(name));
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
	size_t i, n = mak4_count(items);

	for (i = 0; i < n && mak4_count(urls) < 10; i++) {
		it = mak4_at(items, i);
		if (!mak4_kind(it, "NSDictionary"))
			continue;
		visibility = mak4_get(it, "visibility");
		if (visibility && MSG(int, visibility, "intValue"))
			continue;
		url = resolve_bookmark(mak4_get(it, "Bookmark"));
		if (!url || !MB(url, "isFileURL"))
			continue;
		path = MID(url, "path");
		if (!path || !MSG1(BOOL, fm, "fileExistsAtPath:", id, path))
			continue;
		mak4_add(urls, url);
		mak4_add(names, MSG1(id, fm, "displayNameAtPath:", id, path));
	}
}

static id
items_recent_documents(id self, SEL cmd, id bundle)
{
	char path[PATH_MAX];
	id lower, data, root, items, urls, names, out;
	struct recent_entry *e, tmp;
	struct stat st;
	int version;
	size_t i;

	(void)self;
	(void)cmd;
	if (!mak4_length(bundle))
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
		mak4_lru_promote(recent_cache, sizeof(tmp), recent_cache_count,
		                 i, &tmp);
		return out;
	}
	if (!(data = MSG1(id, CLS("NSData"), "dataWithContentsOfFile:", id,
	                  STR(path))))
		return MC("NSArray", "array");
	root = MSG3(id, CLS("NSKeyedUnarchiver"),
	            "unarchivedObjectOfClasses:fromData:error:", id,
	            recent_archive_classes(), id, data, id *, 0);
	if (!mak4_kind(root, "NSDictionary"))
		return MC("NSArray", "array");
	items = mak4_get(root, "items");
	if (!mak4_kind(items, "NSArray"))
		return MC("NSArray", "array");
	urls = mak4_arr();
	names = mak4_arr();
	read_recent_items(items, urls, names);
	for (i = 0; i < recent_cache_count; i++) {
		if (mak4_eq(recent_cache[i].bundle, lower)) {
			recent_cache_drop(i);
			break;
		}
	}
	if (recent_cache_count == RECENT_CACHE_CAP)
		recent_cache_drop(0);
	recent_cache[recent_cache_count++] = (struct recent_entry){
		mak4_copy(lower), version,         st.st_ino,       st.st_size,
		st.st_mtimespec,  mak4_copy(urls), mak4_copy(names)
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
	if (mak4_responds(plugin, "dockMenu"))
		menu = MID(plugin, "dockMenu");
	list = menu ? MID(menu, "itemArray") : 0;
	n = mak4_count(list);
	for (i = 0; i < n; i++) {
		copy = mak4_copy(mak4_at(list, i));
		mak4_add(items, copy);
		CFRelease(copy);
	}
}

static id
items_plugin_items(id self, SEL cmd, id app)
{
	static CFMutableDictionaryRef plugins;
	id bundle =
		app ? MSG1(id, CLS("NSBundle"), "bundleWithURL:", id, app) : 0;
	id info = bundle ? MID(bundle, "infoDictionary") : 0;
	id name = info ? mak4_get(info, "NSDockTilePlugIn") : 0;
	id items;

	(void)self;
	(void)cmd;
	if (!mak4_kind(name, "NSString") || !mak4_length(name))
		return MC("NSArray", "array");
	if (!plugins)
		plugins = CFDictionaryCreateMutable(
			0, 0, &kCFTypeDictionaryKeyCallBacks,
			&kCFTypeDictionaryValueCallBacks);
	items = mak4_arr();
	if (mak4_try_block(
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
		login_refresh_async();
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
		if (want && mak4_eq(standard, want))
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

static void
login_refresh_async(void)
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
				   login_refresh_async();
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
static int
login_item(id app, int set, int on)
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
	return login_item(app, 0, 0) != 0;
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
	if (mak4_length(bundle))
		bindings = mak4_ar((id)CFPreferencesCopyAppValue(
			CFSTR("app-bindings"), CFSTR("com.apple.spaces")));
	if (mak4_kind(bindings, "NSDictionary"))
		binding = MSG1(id, bindings, "objectForKey:", id,
		               MID(bundle, "lowercaseString"));
	if (!mak4_kind(binding, "NSString"))
		return 0;
	return binding;
}

/* Whether a visible regular app outside keep_pids runs; with hide, hide
 * every such app instead. */
static size_t
other_visible_apps(id keep_pids, int hide)
{
	size_t nkeep = mak4_count(keep_pids), i, n;
	pid_t only = 0, pid;
	id keep = 0, apps, app;

	if (nkeep == 1)
		only = MSG(int, mak4_at(keep_pids, 0), "intValue");
	if (nkeep > 1)
		keep = MSG1(id, CLS("NSSet"), "setWithArray:", id, keep_pids);
	apps = MID(mak4_ws(), "runningApplications");
	n = mak4_count(apps);
	for (i = 0; i < n; i++) {
		app = mak4_at(apps, i);
		if (ML(app, "activationPolicy") != 0 ||
		    MB(app, "isTerminated") || MB(app, "isHidden"))
			continue;
		pid = MSG(pid_t, app, "processIdentifier");
		if (nkeep == 1 && pid == only)
			continue;
		if (keep && mak4_has(keep, mak4_integer(pid)))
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
	return other_visible_apps(array_or_empty(mak4_get(item, "pids")), 0);
}

/* Run an app menu command, retrying once on a fresh port; a window item
 * (command 1) also switches to and activates the window of that title. */
static void
items_perform_app_menu(id self, SEL cmd, pid_t pid, uint32_t command,
                       uint64_t tag, uint32_t mods, int32_t display, id title)
{
	mach_port_t port = mak4_app_menu_port_for_pid(pid);
	struct mak4_app_window windows[MAX_WINDOWS];
	const char *name;
	size_t n, i;
	int attempt;

	(void)self;
	(void)cmd;
	for (attempt = 0; attempt < 2 && port; attempt++) {
		if (!mak4_app_menu_perform_with_display(port, command, tag,
		                                        mods, display))
			break;
		if (!attempt) {
			mak4_app_menu_invalidate_pid(pid);
			port = mak4_app_menu_port_for_pid(pid);
		}
	}
	if (command != 1 || !mak4_length(title))
		return;
	if (!(name = mak4_utf8(title)) || !*name)
		return;
	n = app_window_list(pid, windows, MAX_WINDOWS);
	for (i = 0; i < n && i < MAX_WINDOWS; i++) {
		if (strcmp(windows[i].title, name))
			continue;
		if (windows[i].space_id)
			switch_to_space(mak4_skylight_conn(),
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

	if (!url || (!remove && (!mak4_length(key) || !value)))
		return;
	rows = mak4_dock_update_other_rows(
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
	count = mak4_count(pids);
	if (!mak4_length(bundle))
		return;
	key = MID(bundle, "lowercaseString");
	old = read_pref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"));
	if (mak4_kind(old, "NSDictionary"))
		bindings = MID(old, "mutableCopy");
	else
		bindings = MC("NSMutableDictionary", "new");
	if (mak4_length(value))
		mak4_set(bindings, key, value);
	else
		mak4_del(bindings, key);
	write_pref(CFSTR("com.apple.spaces"), CFSTR("app-bindings"), bindings,
	           0);
	if ((cid = mak4_skylight_conn()) &&
	    (displays = copy_display_spaces())) {
		all = mak4_length(value) &&
		      same_string((CFStringRef)value, CFSTR("AllSpaces"));
		space = 0;
		if (!all && mak4_length(value))
			space = space_id_for_uuid(displays,
			                          (CFStringRef)value);
		if (set_bindings &&
		    (session_bindings = mak4_dock_ws_bindings_build(
			     (CFDictionaryRef)bindings, displays))) {
			set_bindings(cid, session_bindings);
			CFRelease(session_bindings);
		}
		for (i = 0; i < count && i < 64; i++) {
			pid = MSG(int, mak4_at(pids, i), "intValue");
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

	file = mak4_dict();
	mak4_put(file, "_CFURLString", MID(app, "absoluteString"));
	mak4_put(file, "_CFURLStringType", mak4_integer(15));
	tile = mak4_dict();
	mak4_put(tile, "file-data", file);
	name = label;
	if (!name)
		name = MID(MID(app, "URLByDeletingPathExtension"),
		           "lastPathComponent");
	mak4_put(tile, "file-label", (name ? name : STR("")));
	mak4_put(tile, "file-type", mak4_integer(41));
	if (mak4_length(bundle))
		mak4_put(tile, "bundle-identifier", bundle);
	if ((book = CFURLCreateBookmarkData(0, (CFURLRef)app, 0, 0, 0, 0))) {
		mak4_put(tile, "book", (id)book);
		CFRelease(book);
	}
	row = mak4_dict();
	mak4_put(row, "GUID", mak4_num_u(arc4random()));
	mak4_put(row, "tile-data", tile);
	mak4_put(row, "tile-type", STR("file-tile"));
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
	if (mak4_kind(old, "NSArray"))
		rows = MID(old, "mutableCopy");
	else
		rows = MC("NSMutableArray", "new");
	found = find_tile_row(rows, app, bundle);
	if (keep && found < 0) {
		mak4_add(rows, new_app_tile(app, bundle, label));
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
			     !mak4_exit_wait(finder_pid, 500) &&
			     !MB(finder, "isTerminated")) {
				 MB(finder, "forceTerminate");
				 mak4_exit_wait(finder_pid, 500);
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
	center = (id)CFRetain(mak4_ws_nc());
	timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0,
	                               dispatch_get_main_queue());
	finish = ^{
	  fired = 1;
	  remove_observer(center, &token);
	  mak4_cancel_source(&timer);
	};
	token = mak4_addobs(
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
	login_item(app, 1, on != 0);
}

/* The item's URL, preferring the one its Dock bookmark resolves to. */
static id
item_url(struct dock_items *s, id item)
{
	id ident = mak4_get(item, "id"), bookmarked = 0;

	if (s->bookmarks && ident)
		bookmarked = normalized_url(resolve_bookmark(
			MSG1(id, s->bookmarks, "objectForKey:", id, ident)));
	return url_from_string(bookmarked ? bookmarked :
	                                    mak4_get(item, "url"));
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
	id v = mak4_get(entry, "indent");
	long indent;

	if (mak4_kind(v, "NSNumber") && (indent = mak4_int(v)) > 0)
		MV1(item, "setIndentationLevel:", long, indent);
}

/* Add a contextAction: item; its represented object is ident, or the pair
 * (ident, extra). */
static id
add_entry(id self, id menu, id ident, id title, int action, int on, id extra)
{
	id item = new_menu_item(title, "contextAction:"), rep = ident;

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
		choice = mak4_dict();
		mak4_put(choice, "key", STR(key));
		mak4_put(choice, "value", mak4_integer(value));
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
	id ident = mak4_get(item, "id");
	id label = string_or_nil(mak4_get(item, "label"));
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
			v = mak4_get_string(item, keys[group]);
			/* Unset: sort by name, display as stack, automatic. */
			current = mak4_kind(v, "NSNumber") ? mak4_int(v) :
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
	                 is_dir ? 0 : url_from_string(mak4_get(item, "url")));
	add_submenu(menu, "Options", options);
	add_separator(menu);
	if (mak4_length(label))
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
	id rep = mak4_dict(), tag;

	mak4_put(rep, "id", (ident ? ident : STR("")));
	mak4_put(rep, "pid", pid);
	mak4_put(rep, "command",
	         mak4_num_u(MSG(unsigned int, command, "unsignedIntValue")));
	tag = mak4_get(entry, "tag");
	mak4_put(rep, "tag",
	         (mak4_kind(tag, "NSNumber") ? tag : mak4_integer(0)));
	mak4_put(rep, "display", mak4_num_u(display));
	mak4_put(rep, "title", name);
	return rep;
}

/* Marks 1 and 2 are mixed and on; 3 and 4 the minimized and edited marks;
 * a string mark is on when it is a check mark. */
static void
set_app_entry_mark(id item, id entry)
{
	id mark = mak4_get(entry, "mark");
	int kind;

	if (mak4_kind(mark, "NSNumber")) {
		kind = MSG(int, mark, "intValue");
		if (kind == 1 || kind == 2)
			MV1(item, "setState:", long, (kind == 2 ? 1L : -1L));
		if (kind == 3 || kind == 4)
			set_mixed_mark(item, kind - 3);
	} else if (mak4_kind(mark, "NSString") && mak4_length(mark)) {
		MV1(item, "setState:", long,
		    (string_is(mark, CFSTR("\xe2\x9c\x93")) ? 1L : -1L));
	}
}

static id
app_entry_icon(id entry)
{
	id v = mak4_get(entry, "icon-path");

	if (mak4_kind(v, "NSString") && mak4_length(v))
		return cached_icon(ICON_PATH, 0, v);
	v = mak4_get(entry, "system-icon");
	if (mak4_kind(v, "NSNumber"))
		return cached_icon(ICON_HFS_TYPE,
		                   MSG(unsigned int, v, "unsignedIntValue"),
		                   0);
	v = mak4_get(entry, "flat-icon");
	if (mak4_kind(v, "NSData"))
		return cached_icon(ICON_DATA, 0, v);
	return 0;
}

/* Add an app's own menu entries. Within a dynamic run, an entry whose
 * modifiers differ becomes the alternate of the one before it. */
static void
add_app_items(id self, id entries, id menu, id pid, id ident,
              CGDirectDisplayID display)
{
	int dynamic = 0, has_sub;
	size_t i, n = mak4_count(entries);
	id entry, name, item, sub, submenu, command, v;
	uint32_t mask;

	for (i = 0; i < n; i++) {
		entry = mak4_at(entries, i);
		if (!mak4_kind(entry, "NSDictionary"))
			continue;
		if (mak4_flag(mak4_get(entry, "separator"))) {
			MV1(menu, "addItem:", id,
			    MC("NSMenuItem", "separatorItem"));
			dynamic = 0;
			continue;
		}
		name = string_or_nil(mak4_get(entry, "name"));
		if (!name)
			name = STR("");
		if (mak4_flag(mak4_get(entry, "header"))) {
			item = section_header(name);
			dynamic = 0;
			set_indent(item, entry);
			MV1(menu, "addItem:", id, item);
			continue;
		}
		if (mak4_flag(mak4_get(entry, "dynamic-break")))
			dynamic = 0;
		item = new_menu_item(name, 0);
		sub = mak4_get(entry, "sub");
		if ((has_sub = mak4_kind(sub, "NSArray"))) {
			submenu = new_menu(name);
			add_app_items(self, sub, submenu, pid, ident, display);
			MV1(item, "setSubmenu:", id, submenu);
		}
		command = mak4_get(entry, "command");
		if (mak4_kind(command, "NSNumber") &&
		    (!has_sub ||
		     mak4_flag(mak4_get(entry, "parent-selectable")))) {
			MV1(item, "setTarget:", id, self);
			MV1(item, "setAction:", SEL,
			    sel_registerName("appMenuAction:"));
			MV1(item, "setRepresentedObject:", id,
			    app_entry_target(entry, command, pid, ident,
			                     display, name));
		}
		v = mak4_get(entry, "enabled");
		MV1(item, "setEnabled:", BOOL, (!v || mak4_flag(v)));
		set_indent(item, entry);
		set_app_entry_mark(item, entry);
		v = mak4_get(entry, "icon-enabled");
		if (!v || mak4_flag(v))
			set_item_image(item, app_entry_icon(entry));
		v = mak4_get(entry, "dynamic");
		if (!mak4_kind(v, "NSNumber")) {
			dynamic = 0;
		} else {
			mask = mak4_app_menu_decode_dynamic_modifiers(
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
	id screens = mak4_screens(), screen, number;
	size_t i, n = mak4_count(screens);

	for (i = 0; i <= n && !display; i++) {
		if (i < n)
			screen = mak4_at(screens, i);
		else
			screen = MC("NSScreen", "mainScreen");
		if (!screen)
			continue;
		if (i < n && !CGRectContainsPoint(mak4_frame(screen), loc))
			continue;
		number = mak4_get(MID(screen, "deviceDescription"),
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
	size_t i, n = mak4_count(entries);
	id entry, command;

	for (i = 0; i < n; i++) {
		entry = mak4_at(entries, i);
		command = 0;
		if (mak4_kind(entry, "NSDictionary"))
			command = mak4_get(entry, "command");
		if (mak4_kind(command, "NSNumber") &&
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
	               mak4_flag(mak4_get(item, "active")));
	n = mak4_count(windows);
	for (i = 0; i < n; i++) {
		w = mak4_at(windows, i);
		title = string_or_nil(mak4_get(w, "title"));
		if (!mak4_length(title))
			title = string_or_nil(mak4_get(item, "label"));
		target = mak4_dict();
		mak4_put(target, "pid", pid);
		wid = mak4_get(w, "wid");
		mak4_put(target, "wid", (wid ? wid : mak4_integer(0)));
		entry = add_entry(self, menu, ident,
		                  (title ? title : STR("Window")),
		                  ACTION_FOCUS_WINDOW,
		                  mak4_flag(mak4_get(w, "active")), target);
		/* 'gwin', the generic window icon. */
		set_item_image(entry,
		               cached_icon(ICON_HFS_TYPE, 0x6777696e, 0));
		if (mak4_flag(mak4_get(w, "minimized")))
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
	id pids = array_or_empty(mak4_get(item, "pids")), pid, own;
	size_t i, n = mak4_count(pids), windows;
	int unresponsive = 0;

	for (i = 0; i < n && !unresponsive; i++)
		unresponsive = MSG1(BOOL, self, "isPIDUnresponsive:", pid_t,
		                    MSG(int, mak4_at(pids, i), "intValue"));
	if (unresponsive) {
		add_label(menu, "Application Not Responding");
		return 1;
	}
	for (i = 0; i < n; i++) {
		pid = mak4_at(pids, i);
		own = MSG1(id, self, "appMenuEntriesForPID:", pid_t,
		           MSG(int, pid, "intValue"));
		if (!has_window_entries(own)) {
			windows = add_fallback_windows(self, menu, ident, item,
			                               pid);
			if (windows && mak4_count(own))
				add_separator(menu);
		}
		if (mak4_count(own))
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
	if (!(n = mak4_count(docs)))
		return;
	add_separator(menu);
	names = recent_cached_names(docs);
	fm = MC("NSFileManager", "defaultManager");
	for (i = 0; i < n; i++) {
		doc = mak4_at(docs, i);
		path = MID(doc, "path");
		if (!mak4_length(path))
			continue;
		if (names && i < mak4_count(names))
			title = mak4_at(names, i);
		else
			title = MSG1(id, fm, "displayNameAtPath:", id, path);
		entry = add_entry(self, menu, ident, title, ACTION_OPEN_RECENT,
		                  0, doc);
		set_item_image(entry, cached_icon(ICON_FILE, 0, path));
	}
}

/* The "Assign To" Space choices of the options menu. */
static void
add_space_choices(id self, id options, id ident, id bundle)
{
	struct mak4_space_choice choices[MAX_SPACE_CHOICES];
	CFArrayRef spaces;
	id binding;
	size_t i, n = 0;
	int visible = 0;

	spaces = MSG(CFArrayRef, self, "copyManagedDisplaySpaces");
	binding = MSG1(id, self, "spaceBindingForBundle:", id, bundle);
	if (spaces) {
		n = mak4_dock_space_menu_build(spaces, (CFStringRef)binding,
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
	if (mak4_flag(mak4_get(item, "hidden")))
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

	if (!item || string_is(mak4_get(item, "role"), CFSTR("spacer")))
		return 0;
	role = string_or_nil(mak4_get(item, "role"));
	if (!role)
		role = STR("application");
	if (string_is(role, CFSTR("directory")) ||
	    string_is(role, CFSTR("file")) || string_is(role, CFSTR("url")))
		return other_tile_menu(self, item, role);
	menu = new_menu(mak4_get(item, "label"));
	app = url_from_string(mak4_get(item, "url"));
	if (app && !MB(app, "isFileURL"))
		app = 0;
	bundle = string_or_nil(mak4_get(item, "bundleIdentifier"));
	running = mak4_flag(mak4_get(item, "running"));
	finder = string_is(bundle, CFSTR("com.apple.finder"));
	if (!display)
		display = display_under_mouse();
	if (running) {
		unresponsive =
			add_running_entries(self, menu, item, ident, display);
	} else {
		own = MSG1(id, self, "pluginItemsForURL:", id, app);
		n = mak4_count(own);
		for (i = 0; i < n; i++)
			MV1(menu, "addItem:", id, mak4_at(own, i));
	}
	if (!finder && mak4_length(bundle))
		add_recent_documents(self, menu, ident, bundle);
	options = new_menu(STR("Options"));
	if (!finder && app) {
		persistent = mak4_flag(mak4_get(item, "persistent"));
		add_entry(
			self, options, ident,
			STR(persistent ? "Remove from Dock" : "Keep in Panel"),
			persistent ? ACTION_REMOVE_FROM_DOCK :
				     ACTION_KEEP_IN_PANEL,
			0, 0);
		add_options_tail(self, options, ident, app);
	}
	if (mak4_length(bundle))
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
	mak4_try_log("contextMenuForItem", ^{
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
	id pids = array_or_empty(mak4_get(item, "pids")), proc;
	size_t i, n = mak4_count(pids);
	pid_t pid;

	for (i = 0; i < n; i++) {
		pid = MSG(int, mak4_at(pids, i), "intValue");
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
		if (mak4_get(item, "url") &&
		    !mak4_eq(normalized_url(MID(proc, "bundleURL")),
		             normalized_url_string(mak4_get(item, "url"))))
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
	if (!app || !mak4_kind(doc, "NSURL"))
		return;
	MSG4(void, mak4_ws(),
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
	id ident = mak4_kind(rep, "NSArray") ? mak4_at(rep, 0) : rep;
	id extra = mak4_kind(rep, "NSArray") ? mak4_at(rep, 1) : 0;
	id item = item_by_id(self, ident), bundle, url, app;
	long action = ML(sender, "tag");

	if (!item)
		return;
	bundle = mak4_get(item, "bundleIdentifier");
	url = item_url(s, item);
	app = url && MB(url, "isFileURL") ? url : 0;
	switch (action) {
	case ACTION_FOCUS_WINDOW:
		MV2(self, "focusWindowPID:wid:", pid_t,
		    MSG(int, mak4_get(extra, "pid"), "intValue"), uint32_t,
		    MSG(unsigned int, mak4_get(extra, "wid"),
		        "unsignedIntValue"));
		break;
	case ACTION_OPEN_RECENT:
		open_recent_document(app, extra);
		break;
	case ACTION_KEEP_IN_PANEL: /* FALLTHROUGH */
	case ACTION_REMOVE_FROM_DOCK:
		MSG4(void, self, "setKept:forURL:bundle:label:", BOOL,
		     action == ACTION_KEEP_IN_PANEL, id, app, id, bundle, id,
		     mak4_get(item, "label"));
		break;
	case ACTION_OPEN_AT_LOGIN:
		MV2(self, "setOpensAtLogin:forURL:", BOOL,
		    ML(sender, "state") != 1L, id, app);
		break;
	case ACTION_ASSIGN_SPACE:
		MSG3(void, self, "setSpaceBinding:forBundle:pids:", id,
		     mak4_length(extra) ? extra : 0, id, bundle, id,
		     array_or_empty(mak4_get(item, "pids")));
		break;
	case ACTION_SET_OTHER_OPTION:
		MSG3(void, self, "setOtherOption:value:forURL:", id,
		     string_or_nil(mak4_get(extra, "key")), id,
		     mak4_get(extra, "value"), id, url);
		break;
	case ACTION_REMOVE_OTHER:
		MV1(self, "removeOtherURL:", id, url);
		break;
	case ACTION_HIDE_OTHERS:
		MV1(self, "hideOthersKeepingPIDs:", id,
		    array_or_empty(mak4_get(item, "pids")));
		break;
	case ACTION_OPEN: /* FALLTHROUGH */
	case ACTION_SHOW_IN_FINDER:
		items_perform_action(self, 0,
		                     action == ACTION_SHOW_IN_FINDER ?
		                             MAK4DockActionReveal :
		                             MAK4DockActionOpen,
		                     mak4_get(item, "id"), 0);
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
	mak4_assign_block(&s->changed, handler);
}

static void
items_set_badges(id self, SEL cmd, id badges)
{
	struct dock_items *s = dock_items_data(self);
	mak4_wbox copy;

	(void)cmd;
	if (!mak4_mainthread()) {
		copy = (mak4_wbox)mak4_copy(badges);
		on_main(s->weak, ^(id o) {
		  MV1(o, "setBadges:", id, (id)copy);
		});
		mak4_rel((id)copy);
		return;
	}
	if (badges && s->badges && mak4_eq(badges, s->badges))
		return;
	mak4_assign_copy(&s->badges, badges);
	mak4_task_model_changed(&s->model);
	schedule_publish(self);
}

static void
items_unsubscribe(id self, SEL cmd, id token)
{
	struct dock_items *s = dock_items_data(self);
	mak4_wbox pending;

	(void)cmd;
	if (!mak4_mainthread()) {
		pending = (mak4_wbox)token;
		on_main(s->weak, ^(id o) {
		  MV1(o, "unsubscribe:", id, (id)pending);
		});
		return;
	}
	if (token)
		mak4_del(s->subscribers, token);
	if (!s->manual && !mak4_count(s->subscribers))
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
	MV1(mak4_ws(), "activateFileViewerSelectingURLs:", id,
	    MSG1(id, CLS("NSArray"), "arrayWithObject:", id, url));
}

static void
items_context_action(id self, SEL cmd, id sender)
{
	(void)cmd;
	mak4_try_log("contextAction", ^{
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
	mak4_try_log("appMenuAction", ^{
	  id target = MID(sender, "representedObject");
	  id ident = mak4_get(target, "id");
	  uint32_t mods;

	  if (mak4_length(ident) && !item_by_id(self, ident))
		  return;
	  mods = carbon_modifiers(MSG(size_t, self, "currentModifierFlags"));
	  MSG6(void, self,
	       "performAppMenuPID:command:tag:modifiers:display:title:", pid_t,
	       MSG(int, mak4_get(target, "pid"), "intValue"), uint32_t,
	       MSG(unsigned int, mak4_get(target, "command"),
		   "unsignedIntValue"),
	       uint64_t, mak4_u64v(mak4_get(target, "tag")), uint32_t, mods,
	       int32_t, MSG(int, mak4_get(target, "display"), "intValue"), id,
	       string_or_nil(mak4_get(target, "title")));
	});
}

/* Why item cannot be opened or revealed, or 0 with its URL in url. */
static int
perform_error(struct dock_items *s, MAK4DockAction action, id item, id role,
              id *url)
{
	if (action != MAK4DockActionOpen && action != MAK4DockActionReveal)
		return PERFORM_UNSUPPORTED;
	if (!item || string_is(role, CFSTR("spacer")))
		return PERFORM_UNAVAILABLE;
	if (!(*url = item_url(s, item)))
		return PERFORM_NO_URL;
	if (action == MAK4DockActionReveal && !MB(*url, "isFileURL"))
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
	info = mak4_dict();
	mak4_set(info, NSLocalizedDescriptionKey, STR(messages[code - 1]));
	done(MSG3(id, CLS("NSError"), "errorWithDomain:code:userInfo:", id,
	          STR("mak4.panel"), long, (long)code, id, info));
}

/* The panel's environment for launched apps, without MAK4_ variables and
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
		n = mak4_count(keys);
		for (i = 0; i < n; i++) {
			if ((key = mak4_at(keys, i)) &&
			    (name = mak4_cstr(key)) &&
			    !strncmp(name, "MAK4_", 5))
				MV1(copy, "removeObjectForKey:", id, key);
		}
	}
	mak4_put(copy, "ELECTRON_RUN_AS_NODE", STR(""));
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

	dock_running =
		mak4_count(MSG1(id, CLS("NSRunningApplication"),
		                "runningApplicationsWithBundleIdentifier:", id,
		                STR("com.apple.dock"))) > 0;
	pids = array_or_empty(mak4_get(item, "pids"));
	n = mak4_count(pids);
	CFArrayRef windows;
	if (dock_running || !n)
		return 0;
	if (!(windows = copy_cg_windows()))
		return 0;
	for (i = 0; i < n; i++) {
		pid = MSG(int, mak4_at(pids, i), "intValue");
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
items_perform_action(id self, SEL cmd, MAK4DockAction action, id ident,
                     ErrorHandler done)
{
	struct dock_items *s = dock_items_data(self);
	id item, role, url = 0, cfg;
	pid_t fallback = 0;
	int error, is_app;
	ErrorHandler done_copy;
	void (^finished)(id, id);

	(void)cmd;
	if (!mak4_mainthread()) {
		id ident_copy = mak4_copy(ident);
		ErrorHandler pending = done ? Block_copy(done) : 0;
		mak4_wbox w = s->weak;

		dispatch_async(dispatch_get_main_queue(), ^{
		  id o = mak4_wbox_load(w);

		  if (o) {
			  items_perform_action(o, 0, action, ident_copy,
				               pending);
			  CFRelease(o);
		  } else if (pending) {
			  pending(0);
		  }
		  if (pending)
			  Block_release(pending);
		  mak4_rel(ident_copy);
		});
		return;
	}
	item = item_by_id(self, ident);
	role = item ? mak4_get(item, "role") : 0;
	if ((error = perform_error(s, action, item, role, &url))) {
		report_perform_error(done, error);
		return;
	}
	if (action == MAK4DockActionReveal) {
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
		if (mak4_flag(mak4_get(item, "running")) &&
		    !mak4_flag(mak4_get(item, "hidden")))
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
	    mak4_rel(err);
	  });
	};
	open_url_ws(is_app, url, cfg, finished);
}

Class
mak4_dock_items_class(void)
{
	static const struct mak4_method_desc methods[] = {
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
		dock_items_type = mak4_define_class(
			"NSObject", "MAK4DockItems", sizeof(struct dock_items),
			methods, sizeof(methods) / sizeof(*methods),
			&dock_items_offset);
	return dock_items_type;
}

id
mak4_dock_items_create(void)
{
	return mak4_ar(MID(MID((id)mak4_dock_items_class(), "alloc"), "init"));
}
