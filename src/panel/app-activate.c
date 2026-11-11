#include <ApplicationServices/ApplicationServices.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dlfcn.h>
#include <mach-o/loader.h>
#include <string.h>

#include "../menubar/skylight-build.h"
#include "app-activate.h"

static int
dict_int(CFDictionaryRef dict, CFStringRef key, int *out)
{
	CFTypeRef value;

	value = CFDictionaryGetValue(dict, key);
	if (!value || CFGetTypeID(value) != CFNumberGetTypeID())
		return 0;
	return CFNumberGetValue((CFNumberRef)value, kCFNumberIntType, out);
}

static int
dict_double(CFDictionaryRef dict, CFStringRef key, double *out)
{
	CFTypeRef value;

	value = CFDictionaryGetValue(dict, key);
	if (!value || CFGetTypeID(value) != CFNumberGetTypeID())
		return 0;
	return CFNumberGetValue((CFNumberRef)value, kCFNumberDoubleType, out);
}

static int
normal_window_id(CFDictionaryRef info, pid_t pid, uint32_t *wid_out)
{
	CFTypeRef bounds_ref;
	CGRect bounds;
	double alpha = 1.0;
	int owner = 0, layer = -1, wid = 0;

	if (!info || CFGetTypeID(info) != CFDictionaryGetTypeID())
		return 0;
	if (!dict_int(info, kCGWindowOwnerPID, &owner) || owner != (int)pid)
		return 0;
	if (!dict_int(info, kCGWindowLayer, &layer) || layer != 0)
		return 0;
	if (dict_double(info, kCGWindowAlpha, &alpha) && alpha <= 0.0)
		return 0;
	bounds_ref = CFDictionaryGetValue(info, kCGWindowBounds);
	if (!bounds_ref || CFGetTypeID(bounds_ref) != CFDictionaryGetTypeID())
		return 0;
	if (!CGRectMakeWithDictionaryRepresentation(
	    (CFDictionaryRef)bounds_ref, &bounds))
		return 0;
	if (bounds.size.width <= 0.0 || bounds.size.height <= 0.0)
		return 0;
	if (!dict_int(info, kCGWindowNumber, &wid) || wid <= 0)
		return 0;
	if (wid_out)
		*wid_out = (uint32_t)wid;
	return 1;
}

static int
window_in_managed_space(uint32_t wid, void *ctx)
{
	typedef uint32_t (*Connection)(void);
	typedef CFArrayRef (*SpacesFor)(uint32_t, uint32_t, CFArrayRef);
	static Connection connection;
	static SpacesFor spaces_for;
	static int looked;
	CFNumberRef num;
	CFArrayRef query, spaces;
	int found = 0;

	(void)ctx;
	if (!looked) {
		void *c = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
		void *s = dlsym(RTLD_DEFAULT, "SLSCopySpacesForWindows");

		if (mak4_skylight_build(c) && mak4_skylight_build(s)) {
			connection = (Connection)c;
			spaces_for = (SpacesFor)s;
		}
		looked = 1;
	}
	if (!connection || !spaces_for)
		return 1;
	num = CFNumberCreate(NULL, kCFNumberSInt32Type, &wid);
	if (!num)
		return 0;
	query = CFArrayCreate(NULL, (const void **)&num, 1,
	    &kCFTypeArrayCallBacks);
	CFRelease(num);
	if (!query)
		return 0;
	spaces = spaces_for(connection(), 7, query);
	CFRelease(query);
	if (spaces) {
		found = CFArrayGetCount(spaces) > 0;
		CFRelease(spaces);
	}
	return found;
}

enum mak4_app_window_state
mak4_app_window_state_from_lists(pid_t pid, CFArrayRef onscreen,
    CFArrayRef all, int (*in_space)(uint32_t wid, void *ctx), void *ctx)
{
	CFIndex i, count;
	uint32_t wid;

	if (pid <= 0)
		return MAK4_APP_WINDOWS_NONE;
	if (onscreen) {
		count = CFArrayGetCount(onscreen);
		for (i = 0; i < count; i++) {
			CFDictionaryRef info =
			    (CFDictionaryRef)CFArrayGetValueAtIndex(
			        onscreen, i);

			if (normal_window_id(info, pid, NULL))
				return MAK4_APP_WINDOWS_ONSCREEN;
		}
	}
	if (!in_space)
		in_space = window_in_managed_space;
	if (all) {
		count = CFArrayGetCount(all);
		for (i = 0; i < count; i++) {
			CFDictionaryRef info =
			    (CFDictionaryRef)CFArrayGetValueAtIndex(all, i);

			if (normal_window_id(info, pid, &wid) &&
			    in_space(wid, ctx))
				return MAK4_APP_WINDOWS_OFFSCREEN;
		}
	}
	return MAK4_APP_WINDOWS_NONE;
}

enum mak4_app_window_state
mak4_app_window_state(pid_t pid)
{
	CFArrayRef onscreen, all;
	enum mak4_app_window_state state;

	if (pid <= 0)
		return MAK4_APP_WINDOWS_NONE;
	onscreen = CGWindowListCopyWindowInfo(
	    kCGWindowListOptionOnScreenOnly |
	        kCGWindowListExcludeDesktopElements,
	    kCGNullWindowID);
	all = CGWindowListCopyWindowInfo(
	    kCGWindowListOptionAll | kCGWindowListExcludeDesktopElements,
	    kCGNullWindowID);
	state = mak4_app_window_state_from_lists(pid, onscreen, all,
	    NULL, NULL);
	if (onscreen)
		CFRelease(onscreen);
	if (all)
		CFRelease(all);
	return state;
}

int
mak4_app_needs_window_fallback(int dock_running,
    enum mak4_app_window_state state)
{
	return !dock_running && state == MAK4_APP_WINDOWS_OFFSCREEN;
}

static int
unminimize_first_window(AXUIElementRef app)
{
	CFTypeRef windows_ref = NULL;
	CFArrayRef windows;
	CFIndex i, count;
	int restored = 0;

	if (AXUIElementCopyAttributeValue(app, kAXWindowsAttribute,
	    &windows_ref) != kAXErrorSuccess || !windows_ref)
		return 0;
	if (CFGetTypeID(windows_ref) != CFArrayGetTypeID()) {
		CFRelease(windows_ref);
		return 0;
	}
	windows = (CFArrayRef)windows_ref;
	count = CFArrayGetCount(windows);
	for (i = 0; i < count; i++) {
		AXUIElementRef win =
		    (AXUIElementRef)CFArrayGetValueAtIndex(windows, i);
		CFTypeRef min_ref = NULL;

		if (AXUIElementCopyAttributeValue(win, kAXMinimizedAttribute,
		    &min_ref) == kAXErrorSuccess && min_ref) {
			int is_min = CFGetTypeID(min_ref) ==
			    CFBooleanGetTypeID() &&
			    CFBooleanGetValue((CFBooleanRef)min_ref);

			CFRelease(min_ref);
			if (is_min && AXUIElementSetAttributeValue(win,
			    kAXMinimizedAttribute, kCFBooleanFalse) ==
			    kAXErrorSuccess) {
				AXUIElementPerformAction(win, kAXRaiseAction);
				restored = 1;
				break;
			}
		}
	}
	CFRelease(windows_ref);
	return restored;
}

static int
is_cmd_n_item(AXUIElementRef item)
{
	CFTypeRef cmd_ref = NULL, mods_ref = NULL, enabled_ref = NULL;
	int mods = -1, matched = 0;

	if (AXUIElementCopyAttributeValue(item, kAXMenuItemCmdCharAttribute,
	    &cmd_ref) != kAXErrorSuccess || !cmd_ref)
		return 0;
	if (CFGetTypeID(cmd_ref) == CFStringGetTypeID() &&
	    CFStringCompare((CFStringRef)cmd_ref, CFSTR("N"), 0) ==
	        kCFCompareEqualTo) {
		if (AXUIElementCopyAttributeValue(item,
		    kAXMenuItemCmdModifiersAttribute, &mods_ref) ==
		        kAXErrorSuccess && mods_ref) {
			if (CFGetTypeID(mods_ref) == CFNumberGetTypeID() &&
			    CFNumberGetValue((CFNumberRef)mods_ref,
			        kCFNumberIntType, &mods) && mods == 0) {
				if (AXUIElementCopyAttributeValue(item,
				    kAXEnabledAttribute, &enabled_ref) ==
				        kAXErrorSuccess && enabled_ref) {
					matched = CFGetTypeID(enabled_ref) ==
					    CFBooleanGetTypeID() &&
					    CFBooleanGetValue(
					        (CFBooleanRef)enabled_ref);
					CFRelease(enabled_ref);
				}
			}
			CFRelease(mods_ref);
		}
	}
	CFRelease(cmd_ref);
	return matched;
}

static int
press_new_window_menu_item(AXUIElementRef app)
{
	CFTypeRef bar_ref = NULL, menus_ref = NULL;
	CFArrayRef menus;
	CFIndex i, mcount;
	int pressed = 0;

	if (AXUIElementCopyAttributeValue(app, kAXMenuBarAttribute,
	    &bar_ref) != kAXErrorSuccess || !bar_ref)
		return 0;
	if (AXUIElementCopyAttributeValue((AXUIElementRef)bar_ref,
	    kAXChildrenAttribute, &menus_ref) != kAXErrorSuccess ||
	    !menus_ref) {
		CFRelease(bar_ref);
		return 0;
	}
	if (CFGetTypeID(menus_ref) != CFArrayGetTypeID()) {
		CFRelease(menus_ref);
		CFRelease(bar_ref);
		return 0;
	}
	menus = (CFArrayRef)menus_ref;
	mcount = CFArrayGetCount(menus);
	/* Skip index 0 (Apple menu). */
	for (i = 1; i < mcount && !pressed; i++) {
		AXUIElementRef menu_item =
		    (AXUIElementRef)CFArrayGetValueAtIndex(menus, i);
		CFTypeRef subs_ref = NULL;
		CFArrayRef subs;
		CFIndex s, scount;

		if (AXUIElementCopyAttributeValue(menu_item,
		    kAXChildrenAttribute, &subs_ref) != kAXErrorSuccess ||
		    !subs_ref)
			continue;
		if (CFGetTypeID(subs_ref) != CFArrayGetTypeID()) {
			CFRelease(subs_ref);
			continue;
		}
		subs = (CFArrayRef)subs_ref;
		scount = CFArrayGetCount(subs);
		for (s = 0; s < scount && !pressed; s++) {
			AXUIElementRef sub =
			    (AXUIElementRef)CFArrayGetValueAtIndex(subs, s);
			CFTypeRef items_ref = NULL;
			CFArrayRef items;
			CFIndex k, icount;

			if (AXUIElementCopyAttributeValue(sub,
			    kAXChildrenAttribute, &items_ref) !=
			        kAXErrorSuccess || !items_ref)
				continue;
			if (CFGetTypeID(items_ref) != CFArrayGetTypeID()) {
				CFRelease(items_ref);
				continue;
			}
			items = (CFArrayRef)items_ref;
			icount = CFArrayGetCount(items);
			for (k = 0; k < icount; k++) {
				AXUIElementRef entry =
				    (AXUIElementRef)CFArrayGetValueAtIndex(
				        items, k);

				if (is_cmd_n_item(entry)) {
					pressed = AXUIElementPerformAction(
					    entry, kAXPressAction) ==
					    kAXErrorSuccess;
					break;
				}
			}
			CFRelease(items_ref);
		}
		CFRelease(subs_ref);
	}
	CFRelease(menus_ref);
	CFRelease(bar_ref);
	return pressed;
}

int
mak4_app_present_window(pid_t pid)
{
	AXUIElementRef app;
	int result = 0;

	if (pid <= 0)
		return 0;
	if (mak4_app_window_state(pid) == MAK4_APP_WINDOWS_ONSCREEN)
		return 0;
	app = AXUIElementCreateApplication(pid);
	if (!app)
		return 0;
	AXUIElementSetMessagingTimeout(app, 0.5f);
	if (unminimize_first_window(app))
		result = 1;
	else if (press_new_window_menu_item(app))
		result = 2;
	CFRelease(app);
	return result;
}
